#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Estimate aligned SD reads for independent 4 KiB pages in a local atlas staging directory."""
import argparse
from collections import Counter
import json
from pathlib import Path
import zlib
from card import editions, object_at
from field_codec_trial import Encoders

PAGE, SECTOR = 4096, 512
LAYERS = ('europe-track', 'europe-stations', 'europe-curves', 'great-britain-times')


def sample_indices(pages, limit):
    n = min(pages, limit)
    if n < 1:
        raise ValueError('Select at least one complete page')
    return [(2*i+1)*pages//(2*n) for i in range(n)]


def measure(path, limit, enc):
    pages, remainder = divmod(path.stat().st_size, PAGE)
    if remainder:
        raise ValueError('Expected complete atlas pages')
    indices = sample_indices(pages, limit)
    totals = {key: Counter() for key in ('raw', 'lz4hc12', 'libdeflate12', 'zstd19')}
    wins = ties = 0
    with path.open('rb') as f:
        for i in indices:
            f.seek(i*PAGE); raw = f.read(PAGE)
            if len(raw) != PAGE:
                raise ValueError('Short page read')
            checked, streams = enc.encode(zlib.compress(raw, 1))
            if checked != raw:
                raise ValueError('Page round trip')
            counts = {}
            for key, size in [('raw', PAGE), ('lz4hc12', len(streams[4])), ('libdeflate12', len(streams[1])),
                              ('zstd19', len(streams[3]))]:
                size = min(PAGE, size)  # choose a plain page when the encoding grows
                n = (size + SECTOR - 1)//SECTOR; counts[key] = n
                totals[key]['stored_bytes'] += size
                totals[key]['sectors'] += n
            wins += counts['lz4hc12'] < counts['raw']
            ties += counts['lz4hc12'] == counts['libdeflate12']
    return dict(pages=pages, sampled=len(indices), totals=totals, lz4_fewer_sectors_than_raw=wins,
                lz4_same_sectors_as_deflate=ties)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('stage', type=Path, help='local host directory containing FIELDATLAS')
    p.add_argument('--samples', type=int, default=128)
    a = p.parse_args(); root = a.stage/'FIELDATLAS'; available = editions(root, check=False)
    if not available or not 1 <= a.samples <= 4096:
        p.error('Select a complete staging directory and 1 to 4096 samples')
    generation, _, m = available[0]; enc = Encoders(); layers = {}
    try:
        for key in LAYERS:
            h = m['layers'][key]['sha256']
            layers[key] = dict(object_sha256=h, **measure(object_at(root, h), a.samples, enc))
    finally:
        enc.close()
    print(json.dumps(dict(generation=generation, page_bytes=PAGE, sector_bytes=SECTOR,
                          sampling='midpoint of equal page-count intervals', layers=layers), indent=2))


if __name__ == '__main__':
    main()
