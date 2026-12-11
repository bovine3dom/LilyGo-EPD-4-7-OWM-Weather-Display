#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Wait on the VM and submit ready regions to sogotf. The queue opens only local files and scheduler jobs."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import subprocess
import time
from terrain_detail_plan import plan
from detail_region import write_json

HERE=Path(__file__).resolve().parent

def state(job):return json.loads(subprocess.check_output(['sogotf','status',str(job)]))['status']

def submit(argv,threads,memory,seconds):
    env=['env','OPENBLAS_NUM_THREADS=1','OMP_NUM_THREADS=1','PYTHONPATH='+os.environ.get('PYTHONPATH','')]
    s=subprocess.check_output(['sogotf','--cpu','shared','--threads',str(threads),'--memory-mib',str(memory),'--approx-execution-time',str(seconds),'--',*env,*argv],text=True)
    m=re.search(r'\bjob (\d+):',s);print(s.strip(),flush=True)
    if not m:raise RuntimeError('Check the scheduler response')
    return int(m[1])

def queue(work,py,phase,source_job,threads,stage_from=None,probe=None):
    work=work.resolve();work.mkdir(parents=True,exist_ok=True);p=plan();record=work/('queue-'+phase+'.json');ids=json.loads(record.read_text()) if record.exists() else {}
    with (work/('queue-'+phase+'.lock')).open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        until=time.monotonic()+3*86400;needed='source/source.json' if phase=='height' else 'height.json'
        while time.monotonic()<until:
            if all((work/f'r{i:02d}'/(phase+'.json')).is_file() for i in range(p['regions'])):
                if stage_from:
                    stage=work/'queue-stage.json'
                    if not (work/'sources-complete.json').exists():
                        if state(source_job) not in ('running','queued'):raise RuntimeError('Check the source completion record')
                        time.sleep(10);continue
                    if not stage.exists():
                        argv=[str(py),'-u',str(HERE/'detail_stage.py'),str(work),str(stage_from.resolve())]
                        if probe:argv+=['--probe',str(probe.resolve())]
                        job=submit(argv,1,768,150)
                        write_json(stage,{'stage':job})
                return
            ready=[];active=0;failed=[]
            for i in range(p['regions']):
                d=work/f'r{i:02d}';k=str(i)
                if (d/(phase+'.json')).is_file():continue
                if k in ids:
                    s=state(ids[k]);active+=s in ('queued','running');
                    if s not in ('queued','running'):failed.append((i,s,ids[k]))
                elif (d/needed).is_file():ready.append(i)
            if ready and not active:
                i=ready[0];ids[str(i)]=submit([str(py),'-u',str(HERE/'detail_region.py'),str(work),str(i),phase],threads,2300 if phase=='height' else 3800,150 if phase=='height' else 660)
                write_json(record,ids);continue
            if not active and not ready:
                upstream=state(source_job)
                if upstream not in ('running','queued','succeeded'):raise RuntimeError(f'Source job {source_job}: {upstream}; resume the source queue')
                if upstream=='succeeded' and (phase=='height' or all((work/f'r{i:02d}'/'height.json').exists() for i in range(p['regions']))) and failed:raise RuntimeError(f'Region jobs need attention: {failed}')
            time.sleep(10)
        raise TimeoutError('Check region and source job status')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('work',type=Path);p.add_argument('python',type=Path);p.add_argument('phase',choices=['height','paint']);p.add_argument('source_job',type=int);p.add_argument('threads',type=int);p.add_argument('--stage-from',type=Path,help='Stage a new VM edition after the last paint job');p.add_argument('--verify-with',type=Path,help='Host build of regional_relief_probe');a=p.parse_args()
    if a.stage_from and a.phase!='paint':p.error('Use --stage-from with paint')
    queue(a.work,a.python,a.phase,a.source_job,a.threads,a.stage_from,a.verify_with)
