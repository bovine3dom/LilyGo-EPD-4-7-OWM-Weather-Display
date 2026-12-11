# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the forward-only filter on a complete DEFLATED ZIP64 copy of a real Nigiri release."""
import argparse
import json
from pathlib import Path
import sys
import tempfile
import time
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools/ridebook'))
from planet_rail import build


def check(source, reference, work, edition):
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.zip-test-', dir=work) as directory:
        tmp = Path(directory)
        path = tmp/'planet.zip'
        start = time.monotonic()
        with ZipFile(path, 'x', compression=ZIP_DEFLATED, compresslevel=1, allowZip64=True) as z:
            for p in sorted(source.glob('*.txt')):
                print(f'Packing {p.name} for input parity test', file=sys.stderr, flush=True)
                z.write(p, p.name)
        pack_seconds = round(time.monotonic()-start, 2)
        with ZipFile(path) as z:
            large = [i.filename for i in z.infolist() if i.file_size > 0xffffffff]
        report = build(path, tmp/'filtered', edition, progress=True)
        a = json.loads((reference/'rail-manifest.json').read_text())
        b = json.loads((tmp/'filtered/rail-manifest.json').read_text())
        if a != b:
            raise ValueError('Different rail files or counts between ZIP and directory builds')
        return dict(zip_bytes=path.stat().st_size, large_members=large, zip_creation_s=pack_seconds,
                    filter_s=report['wall_seconds'], peak_rss_kib=report['peak_rss_kib'],
                    range_seeks=report['range_seeks'], skipped_in_decompressed_blocks=report['forward_skipped_bytes'],
                    identical_gtfs_tables=len(a['files']), identical_manifest=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'reference', 'work'):
        p.add_argument(name, type=Path)
    p.add_argument('--edition', required=True)
    a = p.parse_args()
    print(json.dumps(check(a.source, a.reference, a.work, a.edition), indent=2))
