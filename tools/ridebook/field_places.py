# SPDX-License-Identifier: GPL-3.0-only
"""Index passenger rail stop places for the ride recorder. Use the same IDs as the field timetable."""
import argparse
from collections import defaultdict
import gzip
import json
import math
from pathlib import Path
import struct
import unicodedata
import zlib

from corridor import xy
from field_book import MILANO_IDS, uid

ROW = struct.Struct('<iiIH')
ALIAS = struct.Struct('<II')
HEAD = struct.Struct('<4sHHI')


def norm(s):
    s = ''.join(c for c in unicodedata.normalize('NFKD', s).casefold() if c.isalnum())
    return {'vintimille': 'ventimiglia'}.get(s, s)


# A parent station can lie near the concourse of a long platform.
HUBS = set(map(norm, ('Zürich HB', 'Basel SBB', 'Bern', 'Olten', 'Luzern', 'Arth-Goldau',
                      'Chur', 'Bellinzona', 'Lugano', 'Chiasso', 'Milano Centrale',
                      'Genova Piazza Principe', 'Genova Brignole', 'Ventimiglia', 'Nice-Ville')))


def build(directory, output):
    points = {}
    codes = {}
    for path in sorted(directory.glob('calls-*.json.gz')):
        with gzip.open(path, 'rt') as f:
            src = json.load(f)
        pub = src['publisher']
        passenger = {c[0] for _, _, seq in src['trips'] for c in seq if c and not c[3] & 2}
        for key in sorted(passenger):
            x, y, name = src['stations'][key]
            if pub == 'IT' and key == 'IT::StopPlace:railTRENITALIA:830004505':
                platform = xy(7.7840193, 43.826132)  # OSM halt 4995455516, as in field_book.section
                if math.dist((x, y), platform) < 650:
                    x, y = platform
            ident = uid(pub, key)
            if codes.setdefault(ident, (pub, key)) != (pub, key):
                raise ValueError(f'ID collision: {pub} {key}')
            points[ident] = (pub, norm(name), x, y)
    if not points:
        raise ValueError('Supply the dated passenger rail extractions in the journey directory')
    # Only link editions/providers with geographical evidence. A nearby rail halt with another
    # name remains a separate candidate even if its catchment overlaps this one.
    groups = {}
    names = defaultdict(list)
    for ident, (pub, name, x, y) in sorted(points.items(), key=lambda it: (it[1][0] != 'CH', it[0])):
        verified = int(MILANO_IDS.get(codes[ident][1], 0)) if pub == 'IT' else 0
        near = {other for other in names[name] if points[other][0] != pub
                and math.dist((x, y), points[other][2:]) <= 200}
        if verified in groups and math.dist((x, y), points[verified][2:]) <= 400:
            near = {verified}
        roots = {groups[k] for k in near}
        groups[ident] = roots.pop() if len(roots) == 1 else ident
        names[name].append(ident)

    # Keep both providers' physical points for a linked station. Store its name once in travel.bin.
    rows = sorted({(x, y, groups[i], 385 if name in HUBS else 250)
                   for i, (_, name, x, y) in points.items()})
    aliases = sorted((i, root) for i, root in groups.items() if i != root)
    body = b''.join(ROW.pack(*r) for r in rows) + b''.join(ALIAS.pack(*a) for a in aliases)
    output.write_bytes(HEAD.pack(b'PLS1', len(rows), len(aliases), zlib.crc32(body)) + body)
    print(f'{len(set(groups.values()))} passenger stations, {len(rows)} points, {len(aliases)} linked IDs; '
          f'{output.stat().st_size:,} bytes in flash')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('journey', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    build(args.journey, args.output)
