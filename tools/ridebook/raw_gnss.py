#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read private CASIC field observations. The default report contains counts only."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
from dataclasses import dataclass, field
import json
from math import dist, hypot, isfinite
import os
from pathlib import Path
import struct

from decode_flight import ROW, slots
from nav_health import PARTS, RESULTS, U32

WIDTH=54
LIMIT=1552
WEEK=604800
GPS_EPOCH=315964800


def num(fmt,p,at):return struct.unpack_from('<'+fmt,p,at)[0]


def tick_delta(a,b):return ((a-b+2**31)&U32)-2**31


def time_tag(d):
    w,t=d['week'],d['tow_s']
    if 0<w<8192 and isfinite(t) and 0<=t<WEEK:return w*WEEK+t
    return None


def decode(part,p):
    """Keep the original payload even when a particular receiver uses a different layout."""
    n=len(p)
    if part in ('ranges','sv-before','sv-after'):
        m=part=='ranges';stride=32 if m else 48
        if n<16:raise ValueError('RXM header')
        count=p[11 if m else 10]
        if count>32 or n!=16+stride*count:raise ValueError('RXM length')
        d=dict(week=num('h',p,8),tow_s=num('d',p,0),satellites=[])
        if m:d.update(leap_s=num('b',p,10),receiver_flags=p[12])
        for i in range(count):
            at=16+i*stride
            if m:
                pr,cp,doppler,system,sv,_,freq,lock,cn=struct.unpack_from('<ddfBBBBHB',p,at)
                s=dict(system=system,sv=sv,freq_code=freq,pseudorange_m=pr,carrier_cycles=cp,doppler_hz=doppler,
                       lock_ms=lock,cn_dbhz=cn,tracking=p[at+30])
            else:
                x,y,z,clk,drift,trop,iono,sv,freq,system=struct.unpack_from('<dddffffBBB',p,at)
                s=dict(system=system,sv=sv,freq_code=freq,ecef_m=[x,y,z],clock_m=clk,clock_drift_mps=drift,trop_m=trop,iono_m=iono)
            d['satellites'].append(s)
        return d
    if part in ('gps','glo'):
        if n<8 or p[4]>32 or p[5]>p[4] or n!=8+12*p[4] or p[6]!=(0 if part=='gps' else 2):raise ValueError('channel list')
        d=dict(rx_ms=num('I',p,0),used=p[5],system=p[6],satellites=[])
        for row in struct.iter_unpack('<BBBBBbhf',p[8:]):
            d['satellites'].append(dict(zip(('channel','sv','prediction_flags','tracking','cn_dbhz','elevation_deg','azimuth_deg','residual_m'),row)))
        return d
    if part=='orbits' and n==80:return dict(rx_ms=num('I',p,0),interval_ms=num('H',p,4),position_state=p[6],velocity_state=p[7],
        gps_flags=list(p[8:40]),glo_flags=list(p[40:64]),bds_flags=list(p[64:78]),utc_iono_flags=list(p[78:80]))
    if part=='pv' and n==80:return dict(rx_ms=num('I',p,0),position_state=p[4],velocity_state=p[5],systems=p[6],used=p[7],
        dop=num('f',p,12),lon=num('d',p,16),lat=num('d',p,24),ellipsoid_m=num('f',p,32),geoid_separation_m=num('f',p,36),
        horizontal_variance_m2=num('f',p,40),vertical_variance_m2=num('f',p,44),velocity_neu_mps=struct.unpack_from('<fff',p,48),
        speed_3d_mps=num('f',p,60),speed_2d_mps=num('f',p,64),course_deg=num('f',p,68),speed_variance=num('f',p,72),course_variance=num('f',p,76))
    if part=='sol' and n==72:return dict(rx_ms=num('I',p,0),position_state=p[4],velocity_state=p[5],time_source=p[6],systems=p[7],used=p[8],
        week=num('H',p,14),tow_s=num('d',p,16),ecef_m=struct.unpack_from('<ddd',p,24),position_variance_m2=num('f',p,48),
        velocity_ecef_mps=struct.unpack_from('<fff',p,52),speed_variance=num('f',p,64),dop=num('f',p,68))
    if part=='clock' and n==64:return dict(rx_ms=num('I',p,0),frequency_bias_raw=num('f',p,4),time_variance_raw=num('f',p,8),
        frequency_variance_raw=num('f',p,12),clocks=[dict(zip(('tow_raw','dt_utc_s','week','leap_s','valid'),r)) for r in struct.iter_unpack('<dfHbB',p[16:])])
    if part=='gps-eph' and n==72:return dict(sv=p[68],validity=p[69],week=num('H',p,50),iodc=num('H',p,64),health=p[67])
    if part=='glo-eph' and n==68:return dict(sv=p[62],validity=p[64],frequency_code=p[63],reference_slot=p[51],health=p[50])
    raise ValueError('receiver layout')


@dataclass
class Round:
    context: dict=field(default_factory=dict)
    replies: dict=field(default_factory=dict)
    packets: dict=field(default_factory=lambda:defaultdict(list))

    def trusted(self,part):
        a=self.packets.get(part,[]);r=self.replies.get(part,{})
        if len(a)==1 and r.get('result')=='ok' and r.get('ack') and r.get('bytes')==a[0]['bytes'] and 0<=tick_delta(r['ms'],a[0]['ms'])<=5500:
            if a[0]['data'] is not None:return a[0]
        return None


def parse(data):
    rounds=defaultdict(Round);fixes=defaultdict(list);counts=Counter();key=None;buf=bytearray();index=0
    for r in slots(data):
        if r is None:counts['damaged_slots']+=1
        frag=None
        if r is not None and r.kind==10:frag=(r.boot,r.utc,r.ms,r.flags,r.systems,r.view)
        if key is not None and (frag!=key or r.sigma_m!=index):counts['incomplete_frames']+=1;key=None
        if r is None:continue
        if frag is not None:
            if r.sigma_m==0:key=frag;buf=bytearray();index=0
            if key is None:counts['orphan_fragments']+=1;continue
            k,total=r.sigma_m,r.systems
            if r.view!=1 or not 1<=total<=(LIMIT+WIDTH-1)//WIDTH or not 0<=k<total or not 0<=r.flags<len(PARTS) or not 1<=r.listed<=WIDTH or (k+1<total and r.listed!=WIDTH):
                counts['invalid_fragments']+=1;key=None;continue
            buf+=ROW.pack(*r)[16:16+r.listed];index+=1
            if index==total:
                key=None
                if len(buf)>LIMIT:counts['invalid_fragments']+=1;continue
                part=PARTS[r.flags]
                try:d=decode(part,buf)
                except ValueError:d=None;counts['unknown_layouts']+=1
                rounds[r.boot,r.utc].packets[part].append(dict(ms=r.ms,bytes=len(buf),data=d,payload_hex=buf.hex()))
                counts['complete_packets']+=1
        elif r.kind==9 and r.sigma_m==1 and (r.flags&15)<len(PARTS) and ((r.flags>>4)&7)<len(RESULTS):
            part=PARTS[r.flags&15]
            if part!='identity':rounds[r.boot,r.station].replies[part]=dict(ms=r.ms,utc=r.utc,bytes=r.age_ms,result=RESULTS[(r.flags>>4)&7],
                ack=bool(r.flags&128),nearby_gga_quality=r.quality,nearby_gga_used=r.sats_used)
        elif r.kind==11:
            rounds[r.boot,r.receiver_tod_ms].context=dict(ms=r.ms,utc=r.utc,section=r.line,run=r.run,service_date=r.date,station=r.station,
                candidates=r.candidates,flags=r.flags,x_m=r.x_m,y_m=r.y_m,chain_m=r.prior_chain_m,speed_dmps=r.predicted_dmps,
                scheduled_dmps=r.scheduled_dmps,delay_s=r.delay_s,spread_m=r.spread_m,last_fix_age_ms=r.age_ms,gga_quality=r.quality)
        elif r.kind==1 and r.utc and r.receiver_tod_ms<86400000 and r.utc%86400==r.receiver_tod_ms//1000:
            fixes[r.boot].append((r.utc+(r.receiver_tod_ms%1000)/1000,r))
    if key is not None:counts['incomplete_frames']+=1
    for a in fixes.values():a.sort(key=lambda i:i[0])
    return rounds,fixes,counts


def geometry(s):
    if not (1.5e7<hypot(*s['ecef_m'])<5e7) or not all(isfinite(s[k]) for k in ('clock_m','clock_drift_mps','trop_m','iono_m')):return False
    return True


def unique(rows):
    result={}
    for r in rows:
        key=r['system'],r['sv'];result[key]=None if key in result else r
    return result


def match(epoch,when,brackets):
    """Pair by satellite and GNSS time within one boot and survey. GPS L1 only in the first experiment."""
    matched=[]
    for (sys,sv),s in unique(epoch['satellites']).items():
        if sys!=0 or not 1<=sv<=32 or not s or not s['tracking']&1 or not 1e6<s['pseudorange_m']<1e8:continue
        available=[(t,g[0,sv]) for t,g in brackets if g.get((0,sv)) and geometry(g[0,sv])]
        exact=next((v for t,v in available if abs(t-when)<1e-6),None)
        if exact:matched.append(dict(sv=sv,source='exact',observation=s,geometry=exact));continue
        if len(available)!=2 or epoch['receiver_flags']&2:continue
        (lo,a),(hi,b)=available
        if not lo<when<hi or hi-lo>8:continue
        if dist(a['ecef_m'],b['ecef_m'])>6500*(hi-lo) or abs(a['clock_m']-b['clock_m'])>25+5*(hi-lo):continue
        f=(when-lo)/(hi-lo);lerp=lambda x,y:x+(y-x)*f
        g={k:lerp(a[k],b[k]) for k in ('clock_m','clock_drift_mps','trop_m','iono_m')};g['ecef_m']=list(map(lerp,a['ecef_m'],b['ecef_m']))
        matched.append(dict(sv=sv,source='bracket',span_s=hi-lo,observation=s,geometry=g))
    return matched


def epoch_data(item,fixes,times):
    p=item.trusted('ranges')
    if not p:return None
    epoch=p['data'];when=time_tag(epoch);out=dict(ms=p['ms'],matched_gps=[],valid_gps_flags=sum(s['system']==0 and bool(s['tracking']&1) for s in epoch['satellites']),reference=None)
    out['nearby_gga_quality']=item.replies['ranges']['nearby_gga_quality']
    if when is None:return out
    brackets=[]
    for key in ('sv-before','sv-after'):
        g=item.trusted(key)
        if g and abs(tick_delta(g['ms'],p['ms']))<=10000:
            t=time_tag(g['data'])
            if t is not None:brackets.append((t,unique(g['data']['satellites'])))
    out['matched_gps']=match(epoch,when,brackets)
    # Full receiver positions are labels for a masked replay. The model inputs exclude these labels.
    sol=item.trusted('sol')
    if sol:
        d=sol['data'];t=time_tag(d)
        if d['time_source']==0 and d['position_state'] in (6,7) and d['used']>0 and t is not None and abs(when-t)<1e-6 and 6.1e6<hypot(*d['ecef_m'])<6.6e6 and abs(tick_delta(p['ms'],sol['ms']))<=10000:
            out['reference']=dict(source='receiver-sol',ecef_m=d['ecef_m'],variance_m2=d['position_variance_m2'])
    if not epoch['receiver_flags']&1 or not 0<=epoch['leap_s']<=60:return out
    utc=GPS_EPOCH+when-epoch['leap_s'];out['utc']=utc;k=bisect_left(times,utc-.002)
    for t,r in fixes[k:k+3]:
        if t>utc+.002:break
        if abs(tick_delta(r.ms,p['ms']))<=8000 and r.x_m!=-2**31 and r.y_m!=-2**31:
            out['nmea_reference']=dict(source='receiver-nmea',utc=t,x_m=r.x_m,y_m=r.y_m,sigma_m=r.sigma_m)
            if out['reference'] is None:out['reference']=out['nmea_reference']
            break
    return out


def finite_json(x):
    if isinstance(x,float) and not isfinite(x):return None
    if isinstance(x,dict):return {k:finite_json(v) for k,v in x.items()}
    if isinstance(x,(list,tuple)):return [finite_json(v) for v in x]
    return x


def report(data,output=None):
    rounds,fixes,counts=parse(data);times={b:[t for t,_ in rows] for b,rows in fixes.items()};results=defaultdict(Counter);packets=Counter();positions=Counter()
    for k in ('damaged_slots','incomplete_frames','complete_packets','range_epochs','with_two_valid_gps_flags','with_two_gps_and_geometry','with_two_exact_gps','pair_with_reference','pair_near_no_fix'):
        counts.setdefault(k,0)
    for (boot,tag),r in rounds.items():
        for k,v in r.replies.items():results[k][v['result']]+=1
        packets.update({k:len(v) for k,v in r.packets.items()});pv=r.trusted('pv')
        if pv:positions[pv['data']['position_state']]+=1
        e=epoch_data(r,fixes.get(boot,[]),times.get(boot,[]))
        if e is not None:
            counts['range_epochs']+=1;counts['with_two_valid_gps_flags']+=e['valid_gps_flags']>=2
            m=e['matched_gps'];counts['with_two_gps_and_geometry']+=len(m)>=2
            counts['with_two_exact_gps']+=sum(z['source']=='exact' for z in m)>=2
            counts['pair_with_reference']+=len(m)>=2 and e['reference'] is not None
            counts['pair_near_no_fix']+=len(m)>=2 and e['nearby_gga_quality']==0
        if output is not None:
            row=dict(boot=boot,round_ms=tag,context=r.context,replies=r.replies,packets=r.packets,epoch=e)
            output.write(json.dumps(finite_json(row),allow_nan=False,separators=(',',':'))+'\n')
    return dict(rounds=len(rounds),counts=dict(counts),packets=dict(packets),replies=dict(results),receiver_pv_states=dict(positions))


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('ride',type=Path);p.add_argument('--private-jsonl',type=Path,help='create a new private file with times, positions and original receiver bytes')
    a=p.parse_args();data=a.ride.read_bytes()
    if a.private_jsonl:
        with open(a.private_jsonl,'x',opener=lambda path,flags:os.open(path,flags,0o600)) as f:out=report(data,f)
    else:out=report(data)
    print(json.dumps(out,indent=2,allow_nan=False))


if __name__=='__main__':main()
