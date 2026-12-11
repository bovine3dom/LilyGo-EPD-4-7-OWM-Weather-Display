#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check a Europe-sized RNS2 against the source calls and dates at selected passenger stations."""
import argparse
from collections import Counter
import csv
from datetime import date
from itertools import zip_longest
import json
from pathlib import Path
import subprocess
from check_station_region import SITES, iso, original_trip, reference, sources, zero

# Longitude, latitude. The same 450 m circle goes to the spatial oracle and the card reader.
FIELD = ('Zürich', 'Lugano', 'Chiasso', 'Como S Giovanni', 'Milano Centrale', 'Genova PP', 'Ventimiglia', 'Nice Ville')
POINTS = {**{s:SITES[s] for s in FIELD}, 'Berlin Hbf':(13.36940,52.52510),
          'Paris Gare de Lyon':(2.37350,48.84480), 'London St Pancras':(-0.12600,51.53100),
          'Wien Hbf':(16.37610,48.18500), 'Praha hl.n.':(14.43530,50.08300),
          'Stockholm Central':(18.05825,59.33060), 'Madrid Atocha':(-3.68900,40.40500),
          'Amsterdam Centraal':(4.90040,52.37910), 'Oslo S':(10.75290,59.91090),
          'Warszawa Centralna':(21.00340,52.22870)}
ISLES = {
    'St Pancras / Kings Cross':(-.126,51.531), 'London Euston':(-.13459,51.53023),
    'Manchester Piccadilly':(-2.230,53.4773),'Birmingham New Street':(-1.90021,52.47782),
    'Cardiff Central':(-3.18074,51.47587),'Swansea':(-3.93999,51.62631),
    'Edinburgh Waverley':(-3.1883,55.9520),'Glasgow Central':(-4.25767,55.85836),'Inverness':(-4.2225,57.4803),
    'York':(-1.0930,53.9583),'Newcastle':(-1.6172,54.9683),'Berwick-upon-Tweed':(-2.01097,55.77434),
    'Belfast Grand Central':(-5.94001,54.59493),'Derry-Londonderry':(-7.31277,54.99324),'Portrush':(-6.65338,55.20311),
    'Newry':(-6.36253,54.18866),'Dundalk Clarke':(-6.41252,54.00114),'Drogheda':(-6.3355,53.7120),
    'Dublin Connolly':(-6.2480,53.3524),'Cork Kent':(-8.4573,51.9019)}
EARLY, LATE = 300, 900

def through_cases(by,active,stops,day,title):
    # Join the actual calling sequence. Keep one dated through run for a synthetic seven-minute-late replay.
    chain=None
    for s in stops:
        nxt={}
        for c in by[s]:
            k=(c.vehicle,c.section,c.calendar)
            if chain is None:nxt[k]=[c]
            elif k in chain and chain[k][-1].ordinal<c.ordinal:nxt[k]=[*chain[k],c]
        chain=nxt
    choices=[v for k,v in chain.items() if active(k[2],day)]
    if not choices:return []
    run=min(choices,key=lambda v:(abs(v[-1].arr-12*3600),v[-1].vehicle,v[-1].section))
    ride=[(s,iso(zero(day)+c.arr+420),'arr') for s,c in zip(stops,run)]
    return [(f'{title} last {n}',ride[-n:]) for n in range(1,len(stops)+1)]



def display(s):
    v = (' '.join(s.split()) or '?').encode()
    return v.decode() if len(v)<=95 else v[:92].decode('utf-8','ignore')+'…'


def check_calendars(region, source, ids):
    """Compare all original base and exception rows for the services seen at the test stations."""
    wanted = {str(c) for c in ids}
    def selected(path):
        if path.exists():
            with path.open(newline='',encoding='utf-8-sig') as f:
                rows = csv.reader(f); head = next(rows); col = head.index('service_id')
                yield head
                yield from (r for r in rows if r[col] in wanted)
    counts = {}
    for name in ('calendar.txt','calendar_dates.txt'):
        count = 0
        for a,b in zip_longest(selected(region/name),selected(source/name)):
            if a!=b:raise ValueError(f'Original planet {name} differs: regional {a}, original {b}')
            count += 1
        counts[name] = max(0,count-1)
    return dict(service_ids=len(wanted),rows=counts)


def prepare(region, source, isles=False):
    m = json.loads((region/'region.json').read_text())
    points=ISLES if isles else POINTS
    by,active,through = sources(region,points)
    dates = [date.fromisoformat(d) for d in ('2026-12-10','2026-12-13','2027-07-04')]
    coverage = {}
    for site in points:
        calendars = Counter(cal for _,_,cal in {(c.vehicle,c.section,c.calendar) for c in by[site]})
        coverage[site] = {d.isoformat():sum(n for cal,n in calendars.items() if active(cal,d)) for d in dates}
    specs = [(s,[(s,'2026-12-10T12:05:00Z','present')]) for s in points]
    summer=('London Euston','Belfast Grand Central','Dublin Connolly') if isles else ('Berlin Hbf','Genova PP','Ventimiglia','Nice Ville')
    specs += [(s+' summer',[(s,'2027-07-04T12:05:00Z','present')]) for s in summer]
    if isles:
        for stops,title in [(('Newry','Dundalk Clarke','Drogheda'),'Enterprise'),(('York','Newcastle','Berwick-upon-Tweed','Edinburgh Waverley'),'East Coast')]:
            specs+=through_cases(by,active,stops,date(2026,12,10),title)
    # Exercise an actual late service-day call, rather than assuming a maximum of 24 or 48 hours.
    night = max(((c.arr,site,c.vehicle,c.section,d) for site in points for c in by[site] if c.arr>=86400
                 for d in dates if active(c.calendar,d)),default=None)
    if night:
        elapsed,site,v,seg,d = night
        specs.append(('overnight service day',[(site,iso(zero(d)+elapsed+420),'arr')]))
    d = date(2026,12,13)
    cross = [ss for ss in through if 'Lugano' in ss and ss['Lugano'].ordinal < ss['Chiasso'].ordinal
             and active(ss['Chiasso'].calendar,d) and ('RE' in ss['Chiasso'].label or 'S' in ss['Chiasso'].label)]
    if cross:
        train = min(cross,key=lambda k:abs(k['Chiasso'].arr-10*3600))
        ride = [(s,iso(zero(d)+train[s].arr+420),'arr') for s in ('Lugano','Chiasso','Como S Giovanni')]
        specs.extend((f'TILO last {n}',ride[-n:]) for n in (1,2,3))
    calendars_checked = check_calendars(region,source,{c.calendar for cs in by.values() for c in cs}) if source else None
    checked = set(); cases = []
    for title,obs in specs:
        expected = []
        for score,(v,seg,d),choices in reference(by,active,obs,EARLY,LATE):
            r = dict(vehicle=v,section=seg,service_day=d.isoformat(),score=score)
            if len(choices)>1:
                r['occurrence'] = None
            else:
                c,delta = next(iter(choices.values()))
                k = v,seg,c.ordinal
                if k not in checked and source is not None:
                    try:
                        original_trip(source,c)
                    except AssertionError as e:
                        raise ValueError(f'Original planet call differs at {title}: {k}') from e
                    checked.add(k)
                r.update(call=c.ordinal,label=display(c.label),station=display(c.here),delta_s=delta,
                         arrival_utc=iso(zero(d)+c.arr),departure_utc=iso(zero(d)+c.dep),
                         next=display(c.onward) if c.onward else None,
                         next_arrival_utc=iso(zero(d)+c.next_arr) if c.onward else None)
            expected.append(r)
        row = dict(name=title,evidence=obs,candidates=expected,has_source_station=bool(by[obs[-1][0]]))
        if title=='overnight service day':
            elapsed,site,v,seg,d = night
            assert any(r['vehicle']==v and r['section']==seg and r['service_day']==d.isoformat() for r in expected)
            row['night_call'] = dict(service_day=d.isoformat(),service_seconds=elapsed,vehicle=v,section=seg)
        cases.append(row)
    return dict(edition=m['edition'],query_points=points,overlap_sites=list(points if isles else FIELD),
                bbox=[x/1e5 for x in m['box']],original_planet_calls_checked=len(checked),
                original_calendars_checked=calendars_checked,distinct_source_runs_by_service_date=coverage,cases=cases)


def check(oracle,reader,card,overlap):
    points=oracle.get('query_points',POINTS);overlap_sites=set(oracle.get('overlap_sites',FIELD))
    report = {k:v for k,v in oracle.items() if k not in ('cases','overlap_sites')}
    rows = []; total = overlaps = 0
    for case in oracle['cases']:
        obs = case['evidence']; want = case['candidates']; name = case['name']
        def run(path,option='--all'):
            cmd = [str(reader),str(path),oracle['edition'],'450',str(EARLY),str(LATE)]
            for s,t,mode in obs:
                lon,lat = points[s];cmd.extend([str(lat),str(lon),t,mode])
            return json.loads(subprocess.check_output([*cmd,option]))
        got = run(card)
        if got['status']!='ok':
            if case['has_source_station'] or got['status']!='no nearby rail station':
                raise ValueError(f'{name}: reader status {got["status"]}')
        elif got['total']!=len(want):
            raise ValueError(f'{name}: reader returned {got["total"]} runs; source has {len(want)}')
        if got['candidates']!=want:
            unexpected = [r for r in got['candidates'] if r not in want][:2]
            missing = [r for r in want if r not in got['candidates']][:2]
            raise ValueError(f'{name}: candidate detail or order differs: unexpected={unexpected}, missing={missing}')
        if overlap and all(s in overlap_sites for s,_,_ in obs):
            other = run(overlap)
            if (other['status'],other['candidates'])!=(got['status'],want):
                raise ValueError(f'{name}: overlapping regional file disagrees')
            overlaps += 1
        top = run(card,'--top')
        if (top['status'],top['total'],top['candidates']) != (got['status'],got['total'],want[:1]):
            raise ValueError(f'{name}: footer and picker disagree')
        row = dict(name=name,evidence=obs,status=got['status'],candidates=len(want),
                   cold_search_pages=top['search_reads'],first_suggestion_pages=top['detail_reads'])
        if 'night_call' in case:row['night_call'] = case['night_call']
        if name.startswith(('TILO','Enterprise','East Coast')) and want and 'label' in want[0]:
            row['best'] = {k:want[0][k] for k in ('label','station','delta_s','next')}
        rows.append(row);total += len(want)
    report.update(card_bytes=card.stat().st_size,queries=len(rows),checked_candidate_results=total,
                  matching_regional_queries=overlaps,cases=rows)
    return report


if __name__=='__main__':
    p = argparse.ArgumentParser(description=__doc__);cmd = p.add_subparsers(dest='command',required=True)
    make = cmd.add_parser('prepare');make.add_argument('region',type=Path);make.add_argument('--source',type=Path)
    make.add_argument('--isles',action='store_true',help='check Great Britain, Northern Ireland and the Republic of Ireland')
    test = cmd.add_parser('check')
    for n in ('oracle','reader','card'):test.add_argument(n,type=Path)
    test.add_argument('--overlap',type=Path)
    a = p.parse_args()
    result = prepare(a.region,a.source,a.isles) if a.command=='prepare' else check(json.loads(a.oracle.read_text()),a.reader,a.card,a.overlap)
    print(json.dumps(result,ensure_ascii=False,indent=2))
