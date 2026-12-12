#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Join local 96 m Mapterhorn elevation regions into temporary rows for the railway horizon builder."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import struct
import tempfile
import numpy as np
import detail_paint as detail


def stage(root, output):
    regions = []
    for path in sorted(root.glob('r[0-9][0-9]/height.egd')):
        folder = path.parent
        report = json.loads((folder / 'height.json').read_bytes())
        source = sha256((folder / 'source/source.json').read_bytes()).digest()
        if source.hex() != report['source'] or detail.sha(path) != report['files']['height.egd']['sha256']:
            raise ValueError(f'check source identity for {path}')
        with path.open('rb') as f:
            h = detail.HEAD.unpack(f.read(detail.HEAD.size))
        if h[8] != 11 or [h[3], h[4], h[3]+h[5], h[4]+h[6]] != report['grid']:
            raise ValueError('zoom or region mismatch')
        regions.append((path, source, report['grid']))
    if not regions:
        raise ValueError('supply the Z11 region directory')
    x, y, e, n = zip(*(box for _, _, box in regions))
    west, south = min(x), min(y)
    width, height = max(e)-west, max(n)-south
    if width*height > 250000:
        raise ValueError('check the Europe grid bounds')
    done = np.zeros((height, width), dtype=bool)
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as f:
        tmp = Path(f.name)
        f.write(struct.pack('<4siiII', b'SGR1', west*128, south*128, width*128, height*128))
    try:
        grid = np.memmap(tmp, dtype='<i2', mode='r+', offset=20, shape=(height*128, width*128))
        for path, source, (x, y, e, n) in regions:
            detail.init(path.parent/'source', path, source)
            for j in range(y, n):
                for i in range(x, e):
                    if done[j-south, i-west]:
                        raise ValueError('overlapping height regions')
                    done[j-south, i-west] = True
                    tile = detail.elevations(i, j)
                    u, v = (i-west)*128, (j-south)*128
                    grid[v:v+128, u:u+128] = tile if np.isscalar(tile) else tile[:128, :128]
            detail.G.pop('mm').close()
        if not done.all():
            raise ValueError('missing height region')
        grid.flush()
        del grid
        tmp.replace(output)
    finally:
        tmp.unlink(missing_ok=True)
    print(dict(regions=len(regions), grid=[west, south, width, height], bytes=output.stat().st_size))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('regions', type=Path)
    p.add_argument('rows', type=Path)
    args = p.parse_args()
    stage(args.regions, args.rows)
