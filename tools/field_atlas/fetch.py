# SPDX-License-Identifier: GPL-3.0-only
"""Cache source files outside the firmware tree. Resume incomplete transfers."""
import argparse
import hashlib
from pathlib import Path
import subprocess
from zipfile import ZipFile
from corridor import GN
from pack import Atlas


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path)
    p.add_argument('--latest-places',action='store_true',help='accept the current daily GeoNames CH.zip')
    a=p.parse_args();a.cache.mkdir(parents=True,exist_ok=True)
    pilot=Path(__file__).resolve().parents[2]/'examples/field-atlas/zurich-chur/trip.atlas'
    for src in Atlas(pilot).meta['sources']:
        url=src['url'];dest=a.cache/url.rsplit('/',1)[1];tmp=dest.with_name(dest.name+'.part')
        if not dest.exists():
            subprocess.run(['curl','-fLsS','--retry','2','-C','-','-o',tmp,url],check=True)
        check=dest if dest.exists() else tmp
        with check.open('rb') as f:actual=hashlib.file_digest(f,'sha256').hexdigest()
        if actual!=src['sha256']:
            if url!=GN or not a.latest_places:
                raise SystemExit(f'Source hash changed: {check}. Check the file. For a new GeoNames dump use --latest-places.')
            with ZipFile(check) as z:
                if 'CH.txt' not in z.namelist() or z.testzip():raise ValueError('incomplete GeoNames dump')
            print('Using a new GeoNames snapshot:',actual)
        if check==tmp:tmp.replace(dest)
        print(dest.name,actual)
