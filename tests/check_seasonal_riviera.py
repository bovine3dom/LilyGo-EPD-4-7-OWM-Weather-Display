#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Blind check of a past month's recurrent Riviera services against a later SNCF publication."""
import argparse
import calendar
from collections import Counter, defaultdict
import csv
from datetime import date, datetime, time, timedelta, timezone
import hashlib
import io
import json
from pathlib import Path
import subprocess
from zipfile import ZipFile
from zoneinfo import ZoneInfo

DAY=timedelta(days=1)
EPOCH=date(1970,1,1)
# Source station families in travel order: Ventimiglia, Menton, Monaco, Nice-Ville.
IDS=('StopArea:OCE83045013','StopArea:OCE87756486','StopArea:OCE87756403','StopArea:OCE87756056')
WEEK='monday tuesday wednesday thursday friday saturday sunday'.split()


def rows(z,name):
    with z.open(name+'.txt') as raw,io.TextIOWrapper(raw,encoding='utf-8-sig',newline='') as f:
        yield from csv.DictReader(f)


def sec(t):
    h,m,s=map(int,t.split(':'));return h*3600+m*60+s


def source(path,dates):
    """Independent oracle: four original station IDs, original service dates, local elapsed times."""
    with ZipFile(path) as z:
        info=next(rows(z,'feed_info'));days={d.strftime('%Y%m%d'):i for i,d in enumerate(dates)}
        assert min(days)>=info['feed_start_date'] and max(days)<=info['feed_end_date']
        stops=list(rows(z,'stops'));platform={r['stop_id']:IDS.index(r['parent_station']) for r in stops if r.get('parent_station') in IDS}
        pos={r['stop_id']:(round(float(r['stop_lat'])*100000),round(float(r['stop_lon'])*100000)) for r in stops if r['stop_id'] in IDS}
        coords=[pos[k] for k in IDS]
        rail={r['route_id']:r['route_short_name'] for r in rows(z,'routes') if r['route_type']=='2'} # SNCF rail in this source
        trips={t['trip_id']:(t['service_id'],t.get('trip_short_name') or t['trip_headsign'],rail[t['route_id']]) for t in rows(z,'trips') if t['route_id'] in rail}
        assert 'frequencies.txt' not in z.namelist()
        by=defaultdict(list)
        for r in rows(z,'stop_times'):
            if r['stop_id'] not in platform or r['trip_id'] not in trips or (r.get('pickup_type'),r.get('drop_off_type'))==('1','1'):continue
            by[r['trip_id']].append((int(r['stop_sequence']),platform[r['stop_id']],sec(r['arrival_time']),sec(r['departure_time'])))
        calls=defaultdict(list)
        for t,st in by.items():
            ordered=sorted(st);order=[s[1] for s in ordered]
            if order not in ([0,1,2,3],[3,2,1,0]):continue
            cal,num,line=trips[t];label=(line+' '+num).strip() if num.isdecimal() and num not in line.split() else (num or line)
            calls[cal].append(('F' if order[0]==0 else 'R',label,tuple(x for s in ordered for x in s[2:])))
        active=defaultdict(set)
        if 'calendar.txt' in z.namelist():
            for r in rows(z,'calendar'):
                for key,i in days.items():
                    if r['start_date']<=key<=r['end_date'] and r[WEEK[dates[i].weekday()]]=='1':active[r['service_id']].add(i)
        if 'calendar_dates.txt' in z.namelist():
            for r in rows(z,'calendar_dates'):
                i=days.get(r['date']);cal=r['service_id']
                if i is not None and cal in calls:
                    if r['exception_type']=='1':active[cal].add(i)
                    elif r['exception_type']=='2':active[cal].discard(i)
                    else:raise ValueError('Unknown exception')
        result=[[] for d in dates]
        for cal,values in calls.items():
            for i in active[cal]:result[i].extend(values)
        return coords,result


def number(label):
    # Compare public numbers even if the display line prefix changed. Keep an unnumbered row distinct.
    v=label.split()[-1];return v if v.isdecimal() else None


def max_pairs(pred,actual,seconds,numbered):
    """Maximum one-to-one pairing: one proposed train can explain one published train that day."""
    pairs={};allowed=[]
    for dr,label,clock in pred:
        choices=[]
        for j,(d2,l2,times) in enumerate(actual):
            if dr!=d2 or (numbered and (number(label) is None or number(label)!=number(l2))):continue
            if max(abs(x-y) for x,y in zip(clock,times))<=seconds:choices.append(j)
        allowed.append(choices)
    def fit(i,seen):
        for j in allowed[i]:
            if j in seen:continue
            seen.add(j)
            if j not in pairs or fit(pairs[j],seen):pairs[j]=i;return True
        return False
    for i in range(len(allowed)):fit(i,set())
    return len(pairs)


def day_zero(d):return int(datetime.combine(d,time(12),ZoneInfo('Europe/Paris')).timestamp())-43200

def read_day(exe,pack,key,d,coords,basis):
    cmd=[str(exe),str(pack),key,str((d-EPOCH).days),*[str(v) for p in coords for v in p]]
    out=subprocess.check_output(cmd,text=True).splitlines();header=out[0].split('\t')
    assert header==['Europe/Paris',str(day_zero(d)),basis],header
    result=[]
    for line in out[1:]:
        _,dr,label,yes,total,*times=line.split('\t');yes=int(yes);total=int(total)
        if basis=='usual':assert yes>=3 and total in (4,5) and 4*yes>=3*total
        else:assert yes==total==0
        result.append((dr,label,tuple(map(int,times))))
    return result


def quantiles(values):
    if not values:return {}
    v=sorted(values)
    # Nearest-rank percentiles. Signed error is (difference from usual) minus (simulated published delay).
    return {f'p{p}':v[(p*len(v)+99)//100-1] for p in (10,50,90,95,100)}


def whole_month(exe,pack,key,commands):
    lines=[]
    for number_,events in commands:
        for n in (1,3):
            values=[n,number_,*(x for e in events[:n] for x in e)]
            lines.append(' '.join(map(str,values)))
    out=subprocess.check_output([exe,pack,key],input='\n'.join(lines)+'\n',text=True).splitlines()
    assert len(out)==len(lines)
    results={}
    for i,name in enumerate(('first_station','three_stations')):
        counts=Counter();errors=[]
        for r in out[i::2]:
            total,correct,top,delta=map(int,r.split())
            kind='empty' if not total else ('single_' if total==1 else 'multiple_')+('with_number' if correct else 'other_number')
            counts[kind]+=1;counts['top_with_number']+=top
            if correct==1:errors.append(delta-420)
        results[name]=dict(outcomes=dict(counts),observations=len(commands),unambiguous_number_comparisons=len(errors),
                           signed_reference_error_s=quantiles(errors),absolute_reference_error_s=quantiles([abs(x) for x in errors]))
    return results


def check(args):
    month=date.fromisoformat(args.month+'-01');dates=[month+i*DAY for i in range(calendar.monthrange(month.year,month.month)[1])]
    p=json.loads(args.trained.with_suffix('.json').read_text());q=json.loads(args.control.with_suffix('.json').read_text())
    with args.source.open('rb') as f:digest=hashlib.file_digest(f,'sha256').hexdigest()
    assert date.fromisoformat(p['pack']['last'])<month and all(e['sha256']!=digest for e in p['manifest']['editions'])
    assert digest in {e['sha256'] for e in q['manifest']['editions']}
    coords,actual=source(args.source,dates);count=Counter();rides=Counter();cases=[];seen=set()
    commands=[];published_shifts=[];same_numbers=0
    for i,d in enumerate(dates):
        pred=read_day(args.day_exe,args.trained,p['pack']['edition'],d,coords,'usual')
        control=read_day(args.day_exe,args.control,q['pack']['edition'],d,coords,'published')
        assert Counter(control)==Counter(actual[i]),(str(d),(Counter(control)-Counter(actual[i])).most_common(1),(Counter(actual[i])-Counter(control)).most_common(1))
        count['proposed']+=len(pred);count['published']+=len(control)
        for tol,neednum,key in [(0,True,'number_and_times_exact'),(0,False,'times_exact'),(120,True,'number_and_times_2min'),(120,False,'times_2min'),(300,False,'times_5min')]:
            count[key]+=max_pairs(pred,control,tol,neednum)
        by_num=defaultdict(list);truth_num=Counter((dr,number(label)) for dr,label,_ in control)
        for dr,label,clock in pred:by_num[dr,number(label)].append(clock)
        for dr,label,clock in control:
            code=number(label);k=dr,code
            if code and len(by_num[k])==truth_num[k]==1:
                same_numbers+=1
                published_shifts.append(max(abs(x-y) for x,y in zip(clock,by_num[k][0])))
            if args.batch_exe:
                events=[]
                for j,idx in enumerate((0,1,2) if dr=='F' else (3,2,1)):
                    events.append((*coords[idx],day_zero(d)+clock[2*j+(j==0)]+420))
                commands.append((code or '?',events))
        # Sample morning and afternoon trips in both directions on the first instance of each weekday.
        if d.weekday() in seen:continue
        seen.add(d.weekday())
        for dr in ('F','R'):
            possible=[v for v in control if v[0]==dr]
            if not possible:continue
            for hour in (8,16):
                _,label,clock=min(possible,key=lambda v:abs(v[2][1]-hour*3600))
                cmd=[str(args.lookup),str(args.trained),p['pack']['edition'],'400','300','900']
                for j,idx in enumerate((0,1,2) if dr=='F' else (3,2,1)):
                    lat,lon=coords[idx];stamp=datetime.fromtimestamp(day_zero(d)+clock[2*j+(j==0)]+420,timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
                    cmd.extend([str(lat/100000),str(lon/100000),stamp,'dep' if j==0 else 'arr'])
                a=json.loads(subprocess.check_output([*cmd,'--all']));assert a['status']=='ok' and a['usual_total']==a['total']
                labels=[number(r['label']) for r in a['candidates'] if 'label' in r];right=number(label) in labels and number(label) is not None
                kind=('empty' if not a['total'] else ('single_' if a['total']==1 else 'multiple_')+('with_number' if right else 'other_number'))
                rides[kind]+=1
                if not any(c['result']==kind for c in cases):
                    cases.append(dict(date=d.isoformat(),direction=dr,actual=label,usual=[r.get('label') for r in a['candidates']],result=kind))
    return dict(period=args.month,training_end=p['pack']['last'],training_source=p['manifest']['editions'],truth_sha256=digest,travel_days=len(dates),
                comparisons=dict(count),unique_direction_and_number_agreements=same_numbers,
                same_number_max_shift_at_four_stations_s=quantiles(published_shifts),
                full_replay_plus_7min=whole_month(args.batch_exe,args.trained,p['pack']['edition'],commands) if args.batch_exe else None,
                sampled_three_stop_replays_plus_7min=dict(rides),examples=cases)

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__)
    for name in ('trained','control','source','day_exe','lookup'):a.add_argument(name,type=Path)
    a.add_argument('--batch-exe',type=Path);a.add_argument('--month',required=True);print(json.dumps(check(a.parse_args()),indent=2,ensure_ascii=False))
