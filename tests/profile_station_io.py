#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Count the actual 4 KiB file reads for station matches on a staged edition. Run on a local directory."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/field_atlas'))
import card


def replay(stage, reader):
    root=stage/'FIELDATLAS'; editions=card.editions(root,check=False)
    if not editions:raise ValueError('Select a complete local edition')
    gen,_,m=editions[0]; h=m['layers']['europe-stations']['sha256']; stations=card.object_at(root,h)
    if card.digest(stations)!=h:raise ValueError('Timetable checksum')
    records=ROOT/'examples/field-atlas/europe'
    europe=json.loads((records/'station-replay.json').read_bytes())
    isles=json.loads((records/'uk-ireland-station-replay.json').read_bytes())
    coords={**isles['query_points'],'Chiasso':[9.0318,45.8321],'Como S Giovanni':[9.0723,45.8090]}
    result=[]
    for ref,which in [(europe,'TILO last 2'),(isles,'St Pancras / Kings Cross'),(isles,'East Coast last 2'),(isles,'Enterprise last 3')]:
        c=next(x for x in ref['cases'] if x['name']==which)
        cmd=[reader,stations,ref['edition'],'450','300','900']
        for site,utc,kind in c['evidence']:
            lon,lat=coords[site];cmd.extend((str(lat),str(lon),utc,kind))
        ordinary=json.loads(subprocess.check_output([*cmd,'--top']))
        measured=json.loads(subprocess.check_output([*cmd,'--profile','--top']))
        profile=measured.pop('io_profile');assert measured==ordinary and measured['status']==c['status']=='ok'
        assert measured['total']==c['candidates']  # A faster reader can return the same answer with fewer pages.
        assert all(sum(profile[phase].values())==measured[old] for phase,old in [('open','header_reads'),('search','search_reads'),('detail','detail_reads')])
        search=profile['search']; spatial=sum(search[k] for k in ('grid','platform_points','station_records'))
        # Within search.query these three tables locate stations. describe() has a separate phase for names and onward times.
        assert not any(search[k] for k in ('runs','run_calls','names','header','unknown'))
        schedule=sum(search[k] for k in ('hours','station_calls','calendars'));assert spatial+schedule==measured['search_reads']
        pages=sum(sum(profile[key].values()) for key in ('open','search','detail'))
        assert profile['page_bytes']==4096 and 0<profile['unique_pages']<=pages and 0<profile['logical_spans']<=pages
        best=measured['candidates'][0]; expected=c.get('best',{})
        assert all(best[k]==v for k,v in expected.items())
        result.append(dict(fixture=which,observations=c['evidence'],candidates=measured['total'],first_suggestion=best['label'],delay_seconds=best['delta_s'],
                           nearby_station_pages=spatial,station_time_calendar_pages=schedule,first_suggestion_pages=measured['detail_reads'],header_pages=1,
                           total_pages=pages,distinct_pages=profile['unique_pages'],logical_file_spans=profile['logical_spans'],
                           search_by_table={k:v for k,v in search.items() if v}))
    return dict(scope='Cold host queries on the staged European timetable. Counts are application file reads.',
                generation=gen,station_file_sha256=h,station_file_bytes=stations.stat().st_size,page_bytes=4096,cases=result)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('stage',type=Path);p.add_argument('reader',type=Path);a=p.parse_args()
    print(json.dumps(replay(a.stage,a.reader),indent=2,ensure_ascii=False))
