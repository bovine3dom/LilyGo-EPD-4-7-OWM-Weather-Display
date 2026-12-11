#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run three stationary GNSS observations on the USB laptop. Default: read-only preflight."""
import argparse
import json
from pathlib import Path
import re
import shutil
import statistics
import struct
import subprocess
import time

ARMS=('old1','current','old2','restore')
WINDOW=300
BUDGET=25*60       # reserve five more minutes of the rider's half hour for recovery
FLASH_ALLOW=100    # both previous app-only writes took 61 s
ALLOWED={'firmware.bin','partitions.bin','boot_app0.bin'}
POWER=re.compile(r'^POWER boot=([0-9a-f]{8}) reset=\d+ resumes=(\d+) uptime_ms=(\d+)')
GNSS=re.compile(r'^GNSS baud=(\d+) rail=(\d+) bytes=\d+ valid=(\d+) bad=(\d+) rmc=\d+ gga=(\d+) fix=\d+ used=(-?\d+) view=-?\d+ q=(\d+) age_ms=-?\d+')

def jsonfile(path):return json.loads(path.read_text())
def store(path,value):
    tmp=path.with_suffix('.tmp');tmp.write_text(json.dumps(value,indent=2)+'\n');tmp.replace(path)

def records(log,start,stop):
    # The serial daemon owns USB. Read its append-only records, including split lines.
    data=log.read_bytes();pos=4;pending=b''
    if not data.startswith(b'LGS1'):raise ValueError('Unknown laptop log format')
    while pos+10<=len(data):
        stamp,n=struct.unpack_from('<QH',data,pos);pos+=10
        if pos+n>len(data):break
        chunk=data[pos:pos+n];pos+=n;t=stamp/1000
        if t<start:continue
        if t>stop:break
        *parts,pending=(pending+chunk).split(b'\n')
        for line in parts:yield t,line.rstrip(b'\r').decode('ascii','replace')

def measure(source,elapsed=WINDOW):
    start=boot=None;issues=set();samples=[];last_epoch=None
    for t,s in source:
        m=POWER.match(s)
        if m:
            if boot is None:boot=m[1];start=t-int(m[3])/1000
            if m[1]!=boot:issues.add('second boot')
            if int(m[2]):issues.add('sleep or resume')
        if not boot or t-start>elapsed:continue
        if s.startswith(('GPS source=Walensee','BENCH armed','POWER light sleep')):issues.add('observation interrupted')
        m=GNSS.match(s)
        if not m:continue
        baud,rail,valid,bad,gga,used,q=map(int,m.groups())
        if not rail:issues.add('rail off')
        if last_epoch is not None and gga<last_epoch:issues.add('receiver counter reset')
        if gga and gga!=last_epoch:samples.append([round(t-start,2),gga,q,used,baud,bad]);last_epoch=gga
    if not boot:issues.add('missing boot clock')
    if not samples or len(samples)<elapsed/5*.85:issues.add('missing reports')
    gaps=[b[0]-a[0] for a,b in zip(samples,samples[1:])];ages=[s[0] for s in samples]
    if ages and max([ages[0],elapsed-ages[-1],*gaps])>11:issues.add('log gap')
    good=[s for s in samples if 1<=s[2]<=5];run=None;best=0
    for i,(age,_,q,*_) in enumerate(samples):
        if 1<=q<=5:
            if run is None or (i and gaps[i-1]>11):run=age
            best=max(best,age-run)
        else:run=None
    return {'boot':boot,'issues':sorted(issues),'reports':len(samples),'measured':len(good),
            'first_measured_report_s':good[0][0] if good else None,'longest_observed_lock_s':round(best,1),
            'measured_percent':round(100*len(good)/len(samples),1) if samples else None,
            'median_used_while_fixed':statistics.median(s[3] for s in good) if good else None,
            'last_checksum_errors':samples[-1][5] if samples else None,
            'sample_columns':['seconds_since_boot','gga_epoch','gga_quality','used','baud','bad'],'samples':samples}

def check(state,prefix,log):
    ops=[state/'incoming'/f'{prefix}-{arm}' for arm in ARMS];previous=None;targets=[];manifests=[]
    for folder in ops:
        m=jsonfile(folder/'manifest.json');manifests.append(m)
        if folder.name!=m['op_id'] or set(m['sha256'])!=ALLOWED or (folder/'started').exists():raise ValueError('Expected an unused app-only operation: '+folder.name)
        if previous is not None and (m['previous']!=previous.name or m['prior_app_sha256']!=targets[-1]):raise ValueError('App chain mismatch')
        subprocess.run(['sha256sum','-c','--status','SHA256SUMS'],cwd=folder,check=True)
        targets.append(m['sha256']['firmware.bin']);previous=folder
    first=manifests[0];active=jsonfile(state/'status.json');latest=first['prior_app_sha256']
    if active['state']!='succeeded' or active['op_id']!=first['previous'] or targets!=[targets[0],latest,targets[0],latest] or targets[0]==latest:raise ValueError('Unexpected current application or A/B sequence')
    if jsonfile(state/'incoming'/active['op_id']/'manifest.json')['sha256']['firmware.bin']!=latest:raise ValueError('Current app receipt mismatch')
    if any(m['port']!=first['port'] for m in manifests) or not Path(first['port']).exists():raise ValueError('Expected USB identity')
    if shutil.disk_usage(state).free<80*1024**2:raise ValueError('Allow 80 MiB for readbacks')
    subprocess.run(['systemctl','--user','is-active','--quiet','lilygo-serial.service'],check=True)
    t=time.time()
    if not any((g:=GNSS.match(s)) and g[2]=='1' and int(g[5]) for _,s in records(log,t-25,t)):raise ValueError('Wake the badge and check the receiver stream')
    return ops,latest,targets[0]

def sequence(flash,observe,stopping,now):
    start=now();old=False;result='complete'
    # A rejected or interrupted flash has unknown contents. Its own guarded worker starts
    # the serial service again. Let the operator inspect its durable readback before retry.
    for arm in ARMS[:3]:
        if stopping() or now()-start+2*FLASH_ALLOW+WINDOW+8>BUDGET:result='stopped early';break
        flash(arm);old=arm.startswith('old')
        try:valid=observe(arm)
        except Exception as exc:valid=False;result='observation failed: '+str(exc)
        if not valid or stopping():
            if result=='complete':result='stopped early'
            break
    if old:flash('restore')   # both old arms have identical bytes; installer checks the live app
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('prefix');mode=p.add_mutually_exclusive_group()
    for k in ('check','run','status','stop'):mode.add_argument('--'+k,action='store_true')
    a=p.parse_args()
    if not re.fullmatch('[A-Za-z0-9][A-Za-z0-9_-]{0,48}',a.prefix):p.error('Invalid campaign name')
    local=Path.home()/'.local/state';state=local/'lilygo-flash';log=local/'lilygo-serial/serial.log';d=state/'experiments'/a.prefix
    if a.status or a.stop:
        if a.stop and (d/'started').exists() and not (d/'finished').exists():(d/'stop').touch()
        print((d/'state.json').read_text() if (d/'state.json').exists() else 'waiting for start');return
    ops,latest,old=check(state,a.prefix,log)
    print('Verified four app-only operations. 3 × 300 s, then restore',latest,flush=True)
    if not a.run:return
    d.mkdir(mode=0o700,parents=True,exist_ok=True);(d/'started').touch(exist_ok=False)
    lookup=dict(zip(ARMS,ops));info={'current_sha':latest,'old_sha':old,'started':time.time(),'arms':{}}
    def phase(s):info['phase']=s;store(d/'state.json',info)
    def flash(arm):
        phase('writing '+arm);folder=lookup[arm]
        subprocess.run(['python3',str(folder/'flash_app_local.py'),str(folder)],check=True)
        status=jsonfile(folder/'status.json')
        if status['state']!='succeeded':raise RuntimeError('Check '+str(folder/'flash.log'))
    def observe(arm):
        phase('measuring '+arm);status=jsonfile(lookup[arm]/'status.json');end=time.monotonic()+WINDOW+5
        while time.monotonic()<end and not (d/'stop').exists():time.sleep(min(1,max(0,end-time.monotonic())))
        obs=measure(records(log,status['finished']-3,time.time()));store(d/(arm+'.json'),obs)
        info['arms'][arm]={k:v for k,v in obs.items() if k not in ('samples','sample_columns')};phase('recorded '+arm)
        return not obs['issues']
    try:
        result=sequence(flash,observe,lambda:(d/'stop').exists(),time.monotonic);phase(result+'; current map installed')
    except Exception as exc:phase('stopped; inspect last flash: '+str(exc));raise
    finally:(d/'finished').touch()

if __name__=='__main__':main()
