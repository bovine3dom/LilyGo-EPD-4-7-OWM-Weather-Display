#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Host experiment: score existing track hypotheses with one epoch of GPS ranges. No standalone position solver."""
import argparse
import json
from math import cos, dist, exp, fsum, hypot, isfinite, log, sin
import os
from pathlib import Path

C=299792458.;OMEGA=7.2921151467e-5


def geometric(receiver,satellite,frame):
    if frame=='as-reported':return dist(receiver,satellite)
    if frame!='transmit-ecef':raise ValueError('Specify the satellite ECEF convention')
    # Express transmit-frame satellite coordinates in the receive-time frame. One additional iteration is adequate here.
    x,y,z=satellite;rho=dist(receiver,satellite)
    for _ in range(2):
        a=OMEGA*rho/C;c,s=cos(a),sin(a);rho=dist(receiver,(c*x+s*y,c*y-s*x,z))
    return rho


def update(states,epoch,*,sigma_m,max_odds,frame):
    """Apply one capped likelihood to prior probability masses. Each SV contributes exactly one observation."""
    if not isfinite(sigma_m) or sigma_m<=0 or not isfinite(max_odds) or max_odds<1 or frame not in ('as-reported','transmit-ecef'):
        raise ValueError('Supply the error scale, the evidence cap and the ECEF convention')
    weights=[s['prior'] for s in states];total=fsum(weights)
    if not states or not all(isfinite(w) and w>=0 for w in weights) or not isfinite(total) or total<=0:raise ValueError('Supply prior probability masses')
    prior=[w/total for w in weights]
    def neutral(why):return dict(status=why,posterior=prior,rms_m=[None]*len(states))
    def real(v):return isinstance(v,(int,float)) and isfinite(v)
    if any(len(s.get('ecef_m') or ())!=3 or not all(map(real,s['ecef_m'])) or not 6.1e6<hypot(*s['ecef_m'])<6.6e6 for s in states):return neutral('incomplete-track-geometry')
    z=[];ids=set()
    for m in (epoch or {}).get('matched_gps',()):
        obs,g=m['observation'],m['geometry'];sv=obs['sv']
        if m['source'] not in ('exact','bracket') or obs['system'] or not 1<=sv<=32 or sv!=m['sv'] or not obs['tracking']&1:continue
        if g.get('system',0)!=0 or g.get('sv',sv)!=sv:continue
        if sv in ids:return neutral('duplicate-satellite')
        ids.add(sv);pr=obs['pseudorange_m'];xyz=g['ecef_m']
        if not (real(pr) and 1e6<pr<1e8 and len(xyz)==3 and all(map(real,xyz)) and 1.5e7<hypot(*xyz)<5e7 and all(real(g[k]) for k in ('clock_m','trop_m','iono_m'))):continue
        z.append((pr+g['clock_m']-g['trop_m']-g['iono_m'],xyz))
    if len(z)<2:return neutral('insufficient-ranges')
    scores=[];rms=[]
    for state in states:
        delta=[p-geometric(state['ecef_m'],sv,frame) for p,sv in z];bias=fsum(delta)/len(z)
        sq=fsum((v-bias)**2 for v in delta);rms.append((sq/len(z))**.5)
        # A multipath or model error can make all supplied locations a poor fit. Give them the same bounded penalty.
        scores.append(max(-log(max_odds),-.5*sq/sigma_m**2))
    peak=max(scores);weights=[w*exp(ll-peak) for w,ll in zip(prior,scores)];total=fsum(weights)
    return dict(status='scored',posterior=[w/total for w in weights],rms_m=rms)


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('epochs',type=Path,help='private JSONL from raw_gnss.py');p.add_argument('priors',type=Path,help='JSONL: boot, round_ms and states with prior mass and WGS84 ecef_m');p.add_argument('output',type=Path,help='new private JSONL')
    p.add_argument('--sigma-m',required=True,type=float);p.add_argument('--max-odds',required=True,type=float);p.add_argument('--frame',required=True,choices=('as-reported','transmit-ecef'));a=p.parse_args()
    priors={}
    with a.priors.open() as f:
        for line in f:
            r=json.loads(line);key=r['boot'],r['round_ms']
            if key in priors:raise ValueError('Repeated prior')
            priors[key]=r['states']
    with a.epochs.open() as f,open(a.output,'x',opener=lambda path,flags:os.open(path,flags,0o600)) as out:
        for line in f:
            r=json.loads(line);key=r['boot'],r['round_ms'];states=priors.pop(key,None)
            if states is None:continue
            v=update(states,r['epoch'],sigma_m=a.sigma_m,max_odds=a.max_odds,frame=a.frame)
            out.write(json.dumps(dict(boot=key[0],round_ms=key[1],states=states,**v),allow_nan=False)+'\n')
    print(f'{len(priors)} prior epochs had no matching survey round.')


if __name__=='__main__':main()
