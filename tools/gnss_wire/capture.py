#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Capture the fixed RAM experiment on the attached laptop. Keep the receiver bytes private."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import fcntl
import hashlib
import json
from math import isfinite
import os
from pathlib import Path
import re
import struct
import subprocess as sp
import time

MAGIC=b'H752WIRE'; END=b'ENDWIRE1'
PHASES=('baseline','text-version','binary-version','rate-table','gps-control-1','once-ranges','once-geometry','poll-ranges','poll-geometry','gps-control-2')


QUIET=('baseline','initial-table','quiet-gsv','quiet-table','periodic-control','control-off','once-ranges','once-geometry','periodic-ranges','ranges-table','ranges-off','periodic-geometry','geometry-table','geometry-off','restore','restore-table','restore-retry','final-table','gps-control')
FAST=('baseline','initial-port','select-fast','host-fast','fast-port','fast-gps-control','fast-ranges-1','fast-geometry-1','fast-sol-control','fast-ranges-2','fast-geometry-2','select-original','host-original','restored-port','guard','restore-retry','host-retry','final-port')
LEGACY=FAST[:5]+('initial-table','fast-gps-control','once-meas-1','poll-meas','once-meas-2',
                 'periodic-meas','meas-table','meas-off','restore-table','meas-retry','final-table',
                 'fast-sol-control')+FAST[11:]
FULL=FAST[:5]+('initial-table','fast-gps-control','version','once-meas','periodic-meas','meas-table',
               'meas-off','between-table','once-ranges','periodic-ranges','ranges-table','ranges-off',
               'restore-table','restore-retry-rates','final-table','fast-sol-control')+FAST[11:]
ALIAS=FULL[:7]+('poll-status','periodic-status','status-table','status-off','between-table',
                'poll-alias','once-alias','periodic-alias','alias-table','alias-off')+FULL[17:]
def header(data):
    phases={b'1':PHASES,b'2':QUIET,b'3':FAST,b'4':LEGACY,b'5':FULL,b'6':ALIAS}.get(bytes(data[8:9]))
    if not data.startswith(MAGIC) or not phases:raise ValueError('wire version')
    return phases,struct.Struct(f'<{3+len(phases)+(4 if phases in (FULL,ALIAS) else 0)}I')

def capacity(phases):
    return 152*1024 if phases in (FULL,ALIAS) else 65536

def legacy_meas(payload):
    """CASIC 2017 §2.12.1. Preserve all 32 channels, including code lock alone."""
    if len(payload)!=1040:
        raise ValueError('legacy MEAS payload length')
    tow,week,bds,gps,glo=struct.unpack_from('<di3B',payload)
    rows=[]
    for pr,rate,tdcp,valid,cn,sv,system,channel in struct.iter_unpack('<ddd5B3x',payload[16:]):
        rows.append(dict(pr_m=pr,rate_mps=rate,tdcp_cycles=tdcp,valid=valid,cn=cn,
                         sv=sv,system=system,channel=channel))
    return dict(week=week,tow_s=tow,available=dict(bds=bds,gps=gps,glo=glo),channels=rows)


def legacy_summary(payloads):
    """Return counts only. Keep the epoch and measurements in the private capture."""
    valid=Counter();sizes=Counter();numeric=Counter();paired=set();epochs=set();decoded=0
    for payload in payloads:
        sizes[len(payload)]+=1
        if len(payload)!=1040:continue
        row=legacy_meas(payload);decoded+=1
        gps=set()
        for channel in row['channels']:
            flag=channel['valid'];valid[flag]+=1
            if flag<=8 or not 1e6<channel['pr_m']<1e8:continue
            system,sv=channel['system'],channel['sv']
            numeric[system]+=1
            if system==0 and 1<=sv<=32:gps.add(sv)
        epoch=row['week'],row['tow_s']
        if epoch[0]>0 and 0<=epoch[1]<604800:
            epochs.add(epoch)
            # Never pool two singletons, even when timestamps appear equal.
            if len(gps)>=2:paired.add(epoch)
    return dict(frames=len(payloads),sizes=sizes,decoded=decoded,validity=valid,numeric_by_system=numeric,
                distinct_epochs=len(epochs),two_gps_epochs=len(paired))


def report(data):
    phases,h=header(data)
    if len(data)<9+h.size:raise ValueError('capture header')
    n,over,frame,drop,*offset=h.unpack_from(data,9);raw=data[9+h.size:-8]
    if phases in (FULL,ALIAS):
        cut,steady_over,steady_frame,steady_drop=offset[-4:];offset=offset[:-4]
    if n!=len(raw) or n>capacity(phases) or not data.endswith(END) or offset!=sorted(offset) or offset[-1]>n:raise ValueError('incomplete capture')
    out=dict(phase_bytes=dict(zip(phases,[b-a for a,b in zip([0]+offset,offset+[n])])),gsv=Counter(),tables=defaultdict(dict),gps_controls=[],uart_bytes=n,fifo_overflows=over,uart_framing_errors=frame,buffer_drops=drop,phases={},gga_quality=Counter(),software=[],rates={},ports={},port_rows=defaultdict(list),gga_by_phase=defaultdict(Counter),ranges=[],svpos_frames=0)
    legacy=[];table_rows=Counter();control_ticks=set();alias=[];alias_flags=Counter()
    headers=Counter();lengths=Counter();range_flags=Counter();covered=bytearray(n)
    out['version_replies']=0
    frames=defaultdict(Counter);nmea=bad_nmea=bad_sync=bad_sum=0;i=0
    while i<n:
        phase=phases[bisect_right(offset,i)]
        if raw.startswith(b'\xba\xce',i):
            if i+10>n:bad_sync+=1;i+=2;continue
            size,g,m=struct.unpack_from('<HBB',raw,i+2);end=i+10+size
            label=f'{g:02x}/{m:02x}:{size}';headers[label]+=1
            if size%4 or end>n:bad_sync+=1;i+=2;continue
            if sum(v[0] for v in struct.iter_unpack('<I',raw[i+2:end-4]))&0xffffffff!=int.from_bytes(raw[end-4:end],'little'):bad_sum+=1;i+=2;continue
            lengths[label]+=1;covered[i:end]=b'\1'*(end-i)
            p=raw[i+6:end-4];i=end;k=f'{g:02x}/{m:02x}'
            if g==5 and len(p)==4:k+=f' for {p[0]:02x}/{p[1]:02x}'
            frames[phase][k]+=1
            if (g,m,size)==(6,0,8):
                port,mask,mode,baud=struct.unpack('<BBHI',p);row=dict(port=port,mask=mask,mode=mode,baud=baud);out['ports'][phase]=row;out['port_rows'][phase].append(row)
            if (g,m)==(7,0):legacy.append(p)
            if g==6 and m==1 and size and size%4==0:
                table_rows[phase]+=size//4
                for c,d,rate in struct.iter_unpack('<BBH',p):
                    key=f'{c:02x}/{d:02x}';out['rates'][key]=rate;out['tables'][phase][key]=rate
            if (g,m)==(1,0x20) and size>=8 and size==8+12*p[4]:
                flags=[(p[8+12*j+3],p[8+12*j+2]) for j in range(p[4])]
                residuals=[]
                for j,(tracking,orbit) in enumerate(flags):
                    residual=struct.unpack_from('<f',p,16+j*12)[0]
                    if tracking&1 and orbit&0xd0==0xc0 and isfinite(residual):
                        residuals.append(dict(sv=p[9+j*12],residual_m=round(residual,2)))
                out['gps_controls'].append(dict(phase=phase,listed=p[4],used=p[5],valid=sum(1 for a,_ in flags if a&1),with_orbit=sum(1 for a,b in flags if a&1 and b&0xd0==0xc0),residuals=residuals))
            if g==10 and m==4 and size==64:
                v=p[:32].split(b'\0')[0].decode('ascii','ignore');out['software'].append(re.sub('[^ -~]','',v))
            if g==3 and m==0x11:out['svpos_frames']+=1
            if (g,m,size)==(1,0,80) and phase in ('periodic-status','status-table'):
                control_ticks.add(struct.unpack_from('<I',p)[0])
            if g==3 and m in (0,0x10) and size>=16 and p[11]<=32 and size==16+32*p[11]:
                # Keep the speculative ID separate, even when it fits the MEASX schema.
                target,flags=(alias,alias_flags) if m==0 else (out['ranges'],range_flags)
                vals=[]
                for j in range(p[11]):
                    row=p[16+32*j:48+32*j];metres=struct.unpack_from('<d',row)[0]
                    flags[row[30]]+=1
                    if row[30]&1 and isfinite(metres) and 1e6<metres<1e8:vals.append(dict(system=row[20],sv=row[21],metres=round(metres,1)))
                target.append(dict(reported=p[11],values=vals))
            continue
        if raw[i:i+1]==b'$':
            m=re.match(rb'\$([^$*\r\n\x80-\xff]{1,248})\*([0-9A-Fa-f]{2})\r?\n',raw[i:i+254]);
            if m:
                v=0
                for c in m[1]:v^=c
                if v!=int(m[2],16):bad_nmea+=1;i+=1;continue
                covered[i:i+len(m[0])]=b'\1'*len(m[0])
                nmea+=1;i+=len(m[0]);f=m[1].decode('ascii',errors='replace').split(',');kind=f[0][-3:]
                if kind=='GGA' and len(f)>6:out['gga_quality'][f[6]]+=1;out['gga_by_phase'][phase][f[6]]+=1
                if kind=='GSV':out['gsv'][phase]+=1
                if f[0]=='PQVERNO':out['version_replies']+=1
                if kind=='TXT':
                    for tok in f[4:]:
                        if tok.startswith('SW='):out['software'].append(tok[3:64])
                        elif re.fullmatch(r'V\d+(?:\.\d+){1,5}',tok):out['software'].append(tok)
                continue
        i+=1
    out.update(candidate_lengths=headers,valid_lengths=lengths,range_flags=range_flags)
    if legacy or phases in (LEGACY,FULL):out['legacy_meas']=legacy_summary(legacy)
    if phases in (FAST,LEGACY,FULL,ALIAS):
        def ports(phase):return sorted((r['port'],r['mask'],r['mode'],r['baud']) for r in out['port_rows'].get(phase,[]))
        initial=ports('initial-port');fast=ports('fast-port');final=ports('final-port')
        high=115200 if phases in (FULL,ALIAS) else 38400
        out['fast_verified']=(len(initial)==len(fast) and initial!=fast and
                              all(a==b or (a[:3]==b[:3] and a[1]&0x33==0x33 and
                                  (a[3],b[3])==(9600,high)) for a,b in zip(initial,fast)))
        start,stop=offset[3],offset[phases.index('select-original')-1]
        out.update(fast_bytes=stop-start,fast_unclassified=covered[start:stop].count(0))
        if phases in (FULL,ALIAS):
            out.update(cut_ms=cut,fast_overflows=steady_over,fast_framing_errors=steady_frame,fast_drops=steady_drop)
        out['port_restored']=any(r[3]==9600 for r in initial) and final==initial
    if phases in (QUIET,LEGACY,FULL,ALIAS):
        initial=out['tables'].get('initial-table',{});final=out['tables'].get('final-table',{})
        out['rates_restored']=len(initial)>=4 and initial==final
        if phases in (LEGACY,FULL,ALIAS):
            def complete(phase):
                return (len(out['tables'].get(phase,{}))==table_rows[phase]==38
                        and frames[phase]['05/01 for 06/01']>0)
            expected={'07/00':0,'01/20':0,'03/10':0,'03/11':0,'4e/03':1}
            idle=out['fast_verified'] and complete('initial-table') and all(initial.get(k)==v for k,v in expected.items())
            if phases in (FULL,ALIAS):
                out['between_verified']=complete('between-table') and out['tables']['between-table']==initial
            if phases==ALIAS:
                out['status_epochs']=len(control_ticks)
                out['status_verified']=(idle and initial.get('01/00')==0 and '03/00' not in initial and
                                        complete('status-table') and out['tables']['status-table']=={**initial,'01/00':1}
                                        and len(control_ticks)>=2)
                out['alias_rate']=out['tables'].get('alias-table',{}).get('03/00')
                out['alias_candidates']=alias
                out['alias_flags']=alias_flags
                # A table can omit an undocumented periodic stream. Check the
                # wire again two seconds after the second disable command.
                out['late_frames']=sum(frames[name][key] for name in phases[phases.index('final-table'):]
                                       for key in ('01/00','03/00','03/10'))
            else:
                out['legacy_ready']=idle
                rate=1 if phases==FULL else 4
                out['periodic_verified']=(idle and complete('meas-table')
                                          and out['tables']['meas-table']=={**initial,'07/00':rate})
                if phases==FULL:
                    out['ranges_verified']=(idle and out['between_verified'] and complete('ranges-table') and
                                            out['tables']['ranges-table']=={**initial,'03/10':1})
            out['rates_restored'] &= complete('initial-table') and complete('final-table')
    out.update(phases={s:frames[s] for s in phases},software=sorted(set(out['software'])),nmea_valid=nmea,nmea_bad_checksum=bad_nmea,
               casic_bad_header=bad_sync,casic_bad_checksum=bad_sum)
    return out


def acquiring(rows,now):
    # Use the running field lab for the fixed test. A separate serial-speed test may take the port during acquisition.
    rf=[];last_lab=None
    for t,line in rows:
        k,_,s=line.partition(' ');v=dict(re.findall(r'(\w+)=([^ ]+)',s))
        if k=='RFEDGE' and v.get('q')!='0':return False
        if k=='RXLAB':
            if v.get('dirty')!='0' or v.get('stage') not in ('nav-pair','waiting') or v.get('usb')!='1':return False
            last_lab=t
        if k=='RF':
            if v.get('q')!='0' or v.get('usb')!='1' or v.get('rmc')=='A':return False
            rf.append((t,int(v.get('ms',-1))))
    return (len(rf)>=11 and last_lab is not None and now-last_lab<35 and now-rf[-1][0]<7 and rf[-1][0]-rf[0][0]>=55 and
            55000<=rf[-1][1]-rf[0][1]<=75000 and all(0<b[1]-a[1]<=8000 and 0<=b[0]-a[0]<=12 for a,b in zip(rf,rf[1:])))

def measured(rows,now):
    # The phone can locate the map while the badge receiver has no solution.
    # Require local GGA quality and active RMC over several recent reports.
    fixed=[]
    for t,line in rows:
        k,_,s=line.partition(' ')
        if k in ('POWER','RFEDGE','PHONE'):
            fixed.clear()
        if k!='RF':continue
        v=dict(re.findall(r'(\w+)=([^ ]+)',s))
        if (v.get('usb')!='1' or v.get('rmc')!='A' or v.get('q') not in ('1','2','4','5')
                or not v.get('used','').isdigit() or int(v['used'])<4):
            fixed.clear();continue
        if fixed and not 0<t-fixed[-1]<8:fixed.clear()
        fixed.append(t)
    return len(fixed)>=4 and fixed[-1]-fixed[0]>=14 and 0<=now-fixed[-1]<7


def acquisition_log(path,check=acquiring):
    end=time.time();buf=b''
    with path.open('rb') as f:
        if f.read(4)!=b'LGS1':return False
        def rows():
            nonlocal buf
            limit=path.stat().st_size
            while f.tell()+10<=limit:
                ms,n=struct.unpack('<QH',f.read(10));t=ms*.001
                if f.tell()+n>limit:break
                if t<end-70:f.seek(n,1);continue
                lines=(buf+f.read(n)).split(b'\n');buf=lines.pop()[-2048:]
                for line in lines:yield t,line.rstrip(b'\r').decode('ascii','replace')
        return check(rows(),end)

RIDE_MAGIC=b'H752RID1'
WINDOW_MAGIC=b'H752RID2'

def receive_rides(port, folder, deadline):
    """Save each checked file on the attached laptop. Bound RAM and time separately."""
    import zlib
    def take(n):
        buf=bytearray()
        while len(buf)<n:
            if time.monotonic()>=deadline:raise TimeoutError('ride USB read')
            buf+=port.read(min(8192,n-len(buf)))
        return buf
    prefix=bytearray()
    while not prefix.endswith((RIDE_MAGIC,WINDOW_MAGIC)):
        if len(prefix)>=4096:raise ValueError('ride stream marker')
        prefix+=take(1)
    sessions={}
    limit=8 if prefix.endswith(WINDOW_MAGIC) else 2
    remaining=8<<20
    while True:
        boot,part,size=struct.unpack('<III',take(12))
        if not boot:
            if part or size:raise ValueError(f'card probe failed at step {size}')
            if not sessions:raise ValueError('requested ride sessions absent')
            return {'sessions':sessions}
        name=f'{boot:08x}'
        info=sessions.setdefault(name,dict(segments=0,rows=0))
        if len(sessions)>limit or part!=info['segments']+1 or part>4 or not 0<size<=min(1048576,remaining) or size%80:
            raise ValueError('ride stream boundary')
        remaining-=size
        rows=take(size)
        for i in range(0,size,80):
            if (struct.unpack_from('<II',rows,i)!=(0x31474c52,boot) or
                zlib.crc32(rows[i:i+76])!=struct.unpack_from('<I',rows,i+76)[0]):
                raise ValueError(f'ride identity or CRC in {name} part {part} slot {i//80}')
        dest=folder/name;dest.mkdir(exist_ok=True)
        with (dest/f'{part:08X}.RID').open('xb') as f:f.write(rows)
        info['segments']+=1
        info['rows']+=size//80


def read_crash(folder,port):
    """Check the badge layout before copying the fixed 64 KiB panic partition."""
    def read(address,size,name):
        dest=folder/name
        sp.run(['esptool','--chip','esp32s3','--port',port,'--baud','921600',
                '--before','default-reset','--after','no-reset','read-flash',
                hex(address),str(size),dest],check=True,timeout=24)
        if dest.stat().st_size!=size:raise ValueError('short partition read')
        return dest.read_bytes()
    table=read(0x8000,0xc00,'layout.bin')
    if hashlib.sha256(table).hexdigest()!='bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce':
        raise ValueError('ride partition map')
    read(0xff0000,65536,'private.core')


def run(folder,sha):
    import serial
    import esptool
    from esptool.targets import ESP32S3ROM
    os.umask(0o077);folder=folder.resolve();state=Path.home()/'.local/state/lilygo-flash';unit='lilygo-serial.service'
    if folder.parent!=state/'incoming':raise ValueError('operation directory')
    img=folder/'probe.bin';raw=img.read_bytes()
    if len(raw)>8192 or hashlib.sha256(raw).hexdigest()!=sha:raise ValueError('probe identity')
    lock=(state/'lock').open('a+');fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    ports=list(Path('/dev/serial/by-id').glob('*Espressif_USB_JTAG_serial_debug_unit*-if00'))
    if len(ports)!=1 or not ports[0].exists():raise ValueError('one H752 USB port required')
    port=str(ports[0]);sp.run(['systemctl','--user','is-active','--quiet',unit],check=True)
    with (folder/'started').open('x') as f:f.write(str(time.time()))
    if b'H752WIRE3' in raw and not acquisition_log(Path.home()/'.local/state/lilygo-serial/serial.log'):
        (folder/'skipped').write_text('Left the field lab and receiver running. A recent steady acquisition sample is required.\n');return
    if b'H752WIRE6' in raw and not acquisition_log(Path.home()/'.local/state/lilygo-serial/serial.log',measured):
        (folder/'skipped').write_text('Left the badge running. The alias test requires a steady local fix on USB.\n');return
    def esp(after,*args):sp.run(['esptool','--chip','esp32s3','--port',port,'--before','default-reset','--after',after,'--no-stub',*args],check=True,timeout=22)
    try:
        sp.run(['systemctl','--user','stop',unit],check=True,timeout=15)
        rides=RIDE_MAGIC in raw or WINDOW_MAGIC in raw
        if rides:read_crash(folder,port)
        s=serial.Serial(port=None,baudrate=115200,timeout=.25,exclusive=True);s.dtr=False;s.rts=False;s.port=port
        with s:
            link=ESP32S3ROM(s);link.connect(attempts=3);esptool.load_ram(link,raw);s.timeout=.25
            if rides:
                summary=receive_rides(s,folder,time.monotonic()+(154 if WINDOW_MAGIC in raw else 88))
                (folder/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
                return
            end=time.monotonic()+(212 if b'H752WIRE5' in raw else 110 if b'H752WIRE6' in raw else 84);b=bytearray();prefix=bytearray()
            while time.monotonic()<end:
                b+=s.read(4096);ix=b.find(MAGIC)
                if ix<0:
                    if len(b)>8:prefix+=b[:-8];b=b[-8:]
                    continue
                if ix:del b[:ix]
                if len(b)<9:continue
                phases,h=header(b)
                if len(b)<9+h.size:continue
                n=h.unpack_from(b,9)[0]
                if n>capacity(phases):raise ValueError('wire length')
                want=9+h.size+n+len(END)
                if len(b)>=want:
                    data=b[:want];(folder/'private.wire').write_bytes(data);summary=report(data)
                    (folder/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
                    if summary.get('rates_restored') is False:raise ValueError('Check the receiver rate readback')
                    if summary.get('port_restored') is False:raise ValueError('Check the receiver port readback')
                    if summary.get('late_frames'):raise ValueError('Check continuing receiver output after rate restoration')
                    break
            else:raise TimeoutError(f'no complete RAM capture (bytes={len(prefix)+len(b)} begin={prefix.count(b"H752BEGIN")} ticks={prefix.count(b"H752TICK")} rom={prefix.count(b"ESP-ROM")} field={prefix.count(b"ATLAS")})')
    finally:
        # The probe also returns to flash on its own. This local guard runs across a network outage.
        try:esp('hard-reset','read-mac')
        finally:sp.run(['systemctl','--user','start',unit],check=True,timeout=15)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('path',type=Path);p.add_argument('--run-ram-sha256',metavar='HASH');a=p.parse_args()
    if a.run_ram_sha256:run(a.path,a.run_ram_sha256)
    else:print(json.dumps(report(a.path.read_bytes()),indent=2))
