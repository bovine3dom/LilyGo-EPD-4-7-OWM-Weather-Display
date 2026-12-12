#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stage public GPS almanacs and independent final orbit solutions for a historical trial."""
import argparse
from datetime import date
import gzip
from hashlib import sha256
import json
from pathlib import Path
import re
from time import sleep
from urllib.request import urlopen

EPOCH = date(1980, 1, 6)
DATES = [date(y, m, 15) for y in (2024, 2025) for m in (1, 4, 7, 10)]
AGES = (0, 7, 30, 182, 365, 1826)
WEEK = 604800
YUMA = 'https://celestrak.org/GPS/almanac/Yuma/'
IGS = 'https://igs.bkg.bund.de/root_ftp/IGS/products/'


def start(day):
    return (day - EPOCH).days * 86400


def fetch(folder, url, hashes):
    path = folder / url.removesuffix('/').split('/')[-1]
    if url.endswith('/'):
        path = path.with_suffix('.html')
    if not path.exists():
        sleep(.7)
        with urlopen(url, timeout=30) as f:
            if f.geturl() != url:
                raise ValueError(f'check redirect for {url}')
            data = f.read(1024 * 1024)
        if not 1024 < len(data) < 1024 * 1024:
            raise ValueError(f'check size: {url}')
        path.write_bytes(data)
    data = path.read_bytes()
    hashes[path.name] = dict(url=url, sha256=sha256(data).hexdigest())
    return data


def index(year, listing):
    # Resolve the transmitted 10-bit week against the archive year, never the computer clock.
    week = start(date(year, 7, 1)) // WEEK
    for short, seconds in re.findall(r'almanac\.yuma\.week(\d{4})\.(\d{6})\.txt', listing):
        full = int(short) + 1024 * round((week - int(short)) / 1024)
        if abs(full-week) <= 28 and int(seconds) < WEEK:
            yield full * WEEK + int(seconds), f'{year}/almanac.yuma.week{short}.{seconds}.txt'


def stage(folder):
    folder.mkdir(parents=True, exist_ok=True)
    hashes, catalogue, cases = {}, {}, []
    for y in (2019, 2020, 2023, 2024, 2025):
        catalogue.update(index(y, fetch(folder, f'{YUMA}{y}/', hashes).decode('ascii')))
    for day in DATES:
        print(day, flush=True)
        t = start(day)
        url = f'{IGS}{t//WEEK}/IGS0OPSFIN_{day:%Y%j}0000_01D_15M_ORB.SP3.gz'
        if not gzip.decompress(fetch(folder, url, hashes)).startswith(b'#'):
            raise ValueError('final orbit file')
        for age in AGES:
            cutoff = t - age * 86400
            toa = max(k for k in catalogue if k <= cutoff)
            if cutoff - toa > 2 * 86400:
                raise ValueError(f'almanac gap: {day} minus {age} days')
            src = YUMA + catalogue[toa]
            if b'Mean Anom' not in fetch(folder, src, hashes):
                raise ValueError(f'almanac: {src}')
            cases.append(dict(day=day.isoformat(), age=age, toa=toa, seed=Path(src).name, truth=Path(url).name))
    (folder / 'orbits.json').write_text(json.dumps(dict(files=hashes, cases=cases), indent=2) + '\n')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder', type=Path)
    stage(p.parse_args().folder)
