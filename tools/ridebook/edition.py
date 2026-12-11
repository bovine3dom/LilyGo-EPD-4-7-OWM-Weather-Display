# SPDX-License-Identifier: GPL-3.0-only
"""Extract every published service date for one edition of the pilot railway."""
import argparse
from datetime import date,timedelta
import json
from pathlib import Path
from zipfile import ZipFile
from clip import ROOT,table,station_aliases,collect,day_zero
from bundle import digest

def collect_year(feed,output,atlas):
    with ZipFile(feed) as z:
        info=next(table(z,'feed_info'))
        first,last=[date.fromisoformat(info[k][:4]+'-'+info[k][4:6]+'-'+info[k][6:]) for k in ('feed_start_date','feed_end_date')]
        if not 14<=(last-first).days<=370:raise ValueError('check edition dates')
        dates=[first+timedelta(days=i) for i in range((last-first).days+1)]
        aliases,points=station_aliases(z,atlas)
        runs,_,_,report=collect(z,dates,aliases,points,info)
    meta=dict(first=first.isoformat(),last=last.isoformat(),feed=info['feed_version'],timezone='Europe/Zurich',
              source_file=feed.name,source_sha256=digest(feed),**report)
    output.parent.mkdir(exist_ok=True,parents=True);tmp=output.with_suffix('.tmp')
    tmp.write_text(json.dumps(dict(meta=meta,days=[day_zero(d) for d in dates],points=points,runs=runs),separators=(',',':'),ensure_ascii=False))
    tmp.replace(output);print(f'{len(dates)} dates; {len(runs)} corridor run variants; {report}',flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('feed',type=Path);p.add_argument('output',type=Path)
    p.add_argument('--atlas',type=Path,default=ROOT/'examples/field-atlas/zurich-chur/trip.atlas')
    a=p.parse_args();collect_year(a.feed,a.output,a.atlas)
