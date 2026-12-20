#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Test timetable packs without the Europe staging directory."""
import hashlib
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/field_atlas'))
from pack_times import pack, PAGE, WIDTHS, MOTION_WIDTHS
from card import install, editions


def selection(tmp):
    # The normal card preparation must include discovery as well as station lookups.
    stage = tmp/'stage'
    stage.mkdir()
    tables = {'europe-stations', 'great-britain-times'}
    spatial = {'europe-motion', 'great-britain-motion'}
    files = {}
    for key in tables | spatial | {'europe-geometry', 'ride-index'}:
        files[key] = tmp/key
        files[key].write_bytes(key.encode().ljust(PAGE, b'\0'))
    install(stage, files)
    entries = editions(stage/'FIELDATLAS')[0][2]['layers']
    for flag, keys in [([], tables | spatial), (['--motion'], spatial), (['--stations'], tables)]:
        out = tmp/(flag[0] if flag else 'both')
        subprocess.run([sys.executable, ROOT/'tools/field_atlas/pack_times.py', stage, out, *flag],
                       check=True, stdout=subprocess.DEVNULL)
        actual = {f.stem for f in (out/'FIELDATLAS/fast').glob('*.lz4')}
        assert actual == {entries[key]['sha256'] for key in keys}


def test(tmp):
    selection(tmp)
    source, dest = tmp/'source', tmp/'pack'
    rng = random.Random(12)
    with source.open('wb') as out:
        for i in range(1037):
            motion = i % 2
            widths = MOTION_WIDTHS if motion else WIDTHS
            table = (i // 2) % len(widths)
            if not i % 17:
                out.write(rng.randbytes(PAGE))
            else:
                width = widths[table]
                rows = b''.join(struct.pack('<I', rng.getrandbits(24)).ljust(width, b'\0')[:width]
                                for _ in range(4080//width))
                out.write(struct.pack('<4sIHH', b'MVP1' if motion else b'RNP1', i, table, 0) + rows + bytes(4))
    entry = dict(sha256=hashlib.sha256(source.read_bytes()).hexdigest(), bytes=source.stat().st_size)
    exe = tmp/'packed'
    flags = ['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-DH752_EUROPE',
             '-Itests/atlas_fake', '-Itests/h752_fake', '-Itests/atlas_sd']
    subprocess.run([*flags, 'tests/test_motion_build.cpp', '-llz4', '-lcrypto', '-o', tmp/'builder'],
                   cwd=ROOT, check=True)
    subprocess.run([tmp/'builder'], cwd=tmp, check=True)
    subprocess.run([*flags, 'tests/test_packed_times.cpp', '-llz4', '-o', exe], cwd=ROOT, check=True)
    for shuffle in (False, True):
        s = pack(source, dest, entry, shuffle)
        assert s['raw'] and bool(s.get('shuffled')) == shuffle
        subprocess.run([exe, source, dest, entry['sha256'], str(s['raw'])], check=True)
    saved = dest.read_bytes()
    try:
        pack(source, dest, {**entry, 'sha256': '0'*64})
        raise AssertionError('Check the input digest')
    except ValueError:
        assert dest.read_bytes() == saved


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as d:
        test(Path(d))
