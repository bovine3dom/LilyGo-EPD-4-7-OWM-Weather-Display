# SPDX-License-Identifier: GPL-3.0-only
"""Replay measured station events through the two independent stages of the pilot."""
import argparse
import json
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory
from bundle import load
from match import Event, Position, infer, example_train

def run(folder,observer):
    data=load(folder/'raw.gtb',folder/'ride.idx'); base=data['days'][1];chain=data['chains']
    key,train=example_train(data)[0]; selected=train['calls'][1:4]; durations=[83,47,112][:len(selected)]
    if len(selected)<2:raise ValueError('the proof ride needs two station stops')
    # Only the synthetic signal generator sees this schedule. Stop lengths are independent inputs.
    stops=[(k,dep+180-d,dep+180) for (k,_,dep,_),d in zip(selected,durations)]
    origin=stops[0][1]-60; finish=stops[-1][2]+10; gap=(stops[0][2]+stops[1][1])//2
    def signal(t):
        k,arr,_=stops[0]
        if t<arr:return chain[k]+20*(t-arr),72
        for i,(k,arr,dep) in enumerate(stops):
            if arr<=t<dep:return chain[k],0
            if i+1<len(stops):
                nk,na,_=stops[i+1]
                if dep<=t<na:
                    speed=(chain[nk]-chain[k])/(na-dep)
                    return chain[k]+speed*(t-dep),abs(speed)*3.6
        k,_,dep=stops[-1];return chain[k]+14*(t-dep),50.4
    with TemporaryDirectory() as work:
        geometry=Path(work)/'anchors.txt'
        # Straighten the corridor to one metre axis for this timing test. No personal coordinates.
        geometry.write_text(''.join(f'{k} {s} {s} 0\n' for k,s in chain.items()))
        fixes=[]
        for t in range(origin,finish+1):
            if gap<=t<gap+20:continue
            s,v=signal(t);fixes.append(f'{(t-origin)*1000} {v:.4f} {s:.2f} {s:.2f} 0 7\n')
        rows=subprocess.check_output([observer,geometry],input=''.join(fixes),text=True).splitlines()
    history=[];visits=[];summary=None
    for row in rows:
        kind,*fields=row.split();values=list(map(int,fields))
        if kind=='summary':
            summary=dict(zip(['elapsed_ms','observed_ms','moving_ms','missing_ms','moving_p50_kmh_bin','moving_p90_kmh_bin','moving_p95_kmh_bin'],values,strict=True))
        else:
            k,start,end,arr_ok,dep_ok=values;arrival=base+origin+start//1000;dep=base+origin+end//1000
            if arr_ok:history.append(Event(k,'arrival',arrival))
            if dep_ok:history.append(Event(k,'departure',dep))
            result=infer(data,history,Position(chain[k],1,dep))
            if result['state']=='matched' and (result['trip']!=key or result['delay_s']!=180):raise ValueError('wrong confident match')
            visits.append(dict(station=data['names'][k],observed_dwell_s=(end-start)//1000,complete=bool(arr_ok and dep_ok),
                               candidates=result['candidates'],match=result['state'],departure_delay_s=result.get('delay_s')))
    if [v['observed_dwell_s'] for v in visits]!=durations or not all(v['complete'] for v in visits):raise ValueError('measured dwell mismatch')
    return dict(scenario='Synthetic one-Hz measurements on a straightened real corridor; 20 missing fixes, three minutes late.',
                source='https://opentransportdata.swiss',service_day=data['meta']['first'],simulated_line=train['line'],simulated_train=train['number'],
                summary=summary,visits=visits)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('folder',type=Path);p.add_argument('observer',type=Path);p.add_argument('--output',type=Path);a=p.parse_args()
    s=json.dumps(run(a.folder,a.observer),indent=2,ensure_ascii=False)+'\n';print(s,end='')
    if a.output:a.output.write_text(s)
