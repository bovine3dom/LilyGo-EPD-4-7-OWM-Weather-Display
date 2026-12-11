#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check the directed field fallback for the dated Sunday legs in the route survey."""
import argparse
import json
from pathlib import Path

def check(replay,align):
    assert replay['edition']==align['edition']
    table={(r['vehicle'],r['section'],r['call']):r for r in align['selected']}
    field=replay['field_sunday'];assert len(field)==5
    lines=[]
    for row in field:
        key=row['vehicle'],row['run_start'],row['call'];w=table[key]
        assert row['label'].startswith(w['label']+' ') and w['status']=='field rail'
        assert w['field_start_m']!=w['field_end_m'] and w['worst_platform_to_rail_m']<=450
        a=w['field_line'];assert a==('Ponente' if 'Sanremo' in row['label'] else 'Milano' if 'Como' in row['label'] else 'Cote dAzur')
        row['field_match']={k:w[k] for k in ('label','field_label','start','end','departure_utc','arrival_utc','field_line','field_start_m','field_end_m','worst_platform_to_rail_m','midpoint_latlon')}
        lines.append(a)
    assert sorted(lines)==['Cote dAzur','Cote dAzur','Milano','Ponente','Ponente']
    coast=[r for r in field if r['field_match']['field_line']=='Cote dAzur']
    a,b=sorted(coast,key=lambda r:r['call'])
    assert a['vehicle']==b['vehicle'] and a['run_start']==b['run_start']
    via=[table[a['vehicle'],a['run_start'],i] for i in range(a['call'],b['call']+1)]
    assert via[0]['start'].upper()=='VENTIMIGLIA' and via[-1]['end'].upper()=='NICE-VILLE'
    assert all(r['status']=='field rail' and r['field_line']=='Cote dAzur' and r['field_start_m']<r['field_end_m'] for r in via)
    assert all(l['end']==r['start'] and l['field_end_m']==r['field_start_m'] and l['arrival_utc']<=r['departure_utc'] for l,r in zip(via,via[1:]))
    replay['field_comparison']={k:align[k] for k in ('source_service_day','field_sha256','match_rule','counts','matched_runs','matched_legs_by_field_line')}
    replay['field_comparison']['coast']={'service':via[0]['field_label'],'legs':len(via),'stations':[via[0]['start'],*(r['end'] for r in via)],'field_rail_metres':via[-1]['field_end_m']-via[0]['field_start_m']}
    return replay

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('replay',type=Path);p.add_argument('field',type=Path);a=p.parse_args()
    print(json.dumps(check(json.loads(a.replay.read_text()),json.loads(a.field.read_text())),indent=2,ensure_ascii=False))
