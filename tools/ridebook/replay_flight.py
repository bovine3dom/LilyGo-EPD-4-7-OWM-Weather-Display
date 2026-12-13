#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Hide real GPS samples and score the badge's service forecast. Run offline on a matching firmware edition."""
import argparse
import hashlib
import json
from statistics import fmean
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

from decode_flight import ROW, slots
from utc_windows import excluded, parse_with_windows

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ('book_flash.bin', 'travel.bin', 'year.bin')
ENERGY_ASSETS = ASSETS + ('swiss.bin', 'speeds.bin', 'tracks.bin', 'portals.bin')


def packed_year(book, calendar):
    if len(book) < 8 or book[:6] != b'FATL\x01\0':
        return False
    count, = struct.unpack_from('<H', book, 6)
    if count > 64 or len(book) < 8 + 16 * count:
        return False
    sections = [(pos, size, crc) for key, pos, size, crc in struct.iter_unpack('<4sIII', book[8:8+16*count])
                if key == b'ZYER']
    if len(sections) != 1:
        return False
    pos, size, crc = sections[0]
    part = book[pos:pos+size]
    if len(part) != size or zlib.crc32(part) != crc or part[:4] != struct.pack('<I', len(calendar)):
        return False
    arc = zlib.decompressobj()
    try:
        return arc.decompress(part[4:], len(calendar)+1) == calendar and arc.eof and not arc.unused_data
    except zlib.error:
        return False


def verify(image, capture, assets, required=ASSETS):
    # ESP application descriptor at the start of the first image segment. Type 3 contains this ELF hash prefix.
    if len(image) < 208 or image[0] != 0xe9 or image[32:36] != bytes.fromhex('3254cdab'):
        raise ValueError('Supply the application image from the recording build.')
    fingerprint = image[176:184]
    boot = None
    marked = False
    count = 0
    for r in slots(capture):
        count += 1
        if r is None:
            continue  # The numerical replay also breaks every open window here.
        if r.boot != boot:
            boot, marked = r.boot, False
        if r.kind == 3:
            if struct.pack('<ii', r.x_m, r.y_m) != fingerprint:
                raise ValueError('The capture contains another firmware edition. Select a capture from one build.')
            marked = True
        elif not marked:
            raise ValueError('Missing firmware fingerprint for a boot in this capture.')
    if not marked:
        raise ValueError('The capture has no recorder fingerprint.')
    if len(capture) != count * ROW.size or count > 52377:
        raise ValueError('Supply the trimmed USB ride export.')
    blobs = {key: (assets / key).read_bytes() for key in required}
    for key, data in blobs.items():
        if key == 'year.bin' and data and data not in image and packed_year(blobs['book_flash.bin'], data):
            continue
        if not data or image.count(data) != 1:
            raise ValueError(f'{key} differs from the recording firmware.')
    return blobs


def summarize(report, data):
    # A boot may occur in multiple exports. Mark those overlaps without
    # exporting positions, dates, receiver tracks or service identities.
    report['boots'] = sorted({hashlib.sha256(struct.pack('<I', r.boot)).hexdigest()[:16]
                              for r in slots(data) if r and r.kind == 3})
    for name, g in report['groups'].items():
        pairs = g.pop('pairs')
        g.update(n=len(pairs), manual=sum(p['manual'] for p in pairs),
                 sharp=sum(p['sharp'] for p in pairs), with_radio=sum(p['reports'] > 0 for p in pairs))
        if not pairs:
            continue
        cols = ('energy_m', 'raw_m', 'spread_m', 'predictive_spread_m')
        g['means'] = {key: {col: fmean(p['scores'][key][i] for p in pairs) for i, col in enumerate(cols)}
                      for key in pairs[0]['scores']}
        for trial, result in [('opposing_traffic', 'traffic_test'), ('opposing_timing', 'timing_test')]:
            if trial not in g['means']:
                continue
            # Select on prior spread alone. The returned GPS position plays
            # no part in deciding which windows could test this model.
            changed = [p['scores'] for p in pairs
                       if p['scores'][trial][2] != p['scores']['default'][2]]
            g[result] = dict(changed_spread=len(changed), energy_delta_m=fmean(
                row[trial][0]-row['default'][0] for row in changed) if changed else None)
        if name.endswith('_return'):
            g['returns'] = [dict(seconds=p['ms'] * .001, reports=p['reports'], sharp=bool(p['sharp']),
                                 energy_m={k: v[0] for k, v in p['scores'].items()}) for p in pairs]
    return report


def train_segments(data, windows):
    """Split even a GPS outage that spans an entire omitted interval."""
    if not windows:
        yield data
        return
    part = bytearray()
    section = None
    for i, row in enumerate(slots(data)):
        # Only these three kinds supply dated input to the forecast. Other
        # records can hold private payload bytes in the UTC field.
        if row and row.kind in (1, 2, 6):
            ms = row.utc * 1000
            if not ms or excluded(windows, ms):
                if section is not None:
                    yield part
                part = bytearray()
                section = None
                continue
            index = sum(end <= ms for _, end in windows)
            if section is not None and index != section:
                yield part
                part = bytearray()
            section = index
        elif section is None:
            continue
        part.extend(data[i * ROW.size:(i + 1) * ROW.size])
    if section is not None:
        yield part


def run(capture, firmware, assets, energy=False, windows=(), signals=None, meets=None):
    data = capture.read_bytes()
    blobs = verify(firmware.read_bytes(), data, assets, ENERGY_ASSETS if energy else ASSETS)
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        # Use the same verified bytes for the scorer. The output only contains aggregate results.
        copies = []
        for i, part in enumerate(train_segments(data, windows)):
            copy = work / f'checked-{i}.ride'
            copy.write_bytes(part)
            copy.chmod(0o600)
            copies.append(copy)
        if not copies:
            raise ValueError('the exclusions cover the recording')
        for name, blob in blobs.items():
            (work / name).write_bytes(blob)
        for option, sheet in [('signals', signals), ('meets', meets)]:
            if sheet is not None:
                if not energy:
                    raise ValueError(f'Use --{option} with --energy')
                (work / f'{option}.bin').write_bytes(sheet.read_bytes())
        obj, exe = work / 'book.o', work / 'flight-mask'
        subprocess.run(['ld', '-r', '-b', 'binary', 'book_flash.bin', '-o', obj], cwd=work, check=True)
        source = 'tools/ridebook/flight_energy.cpp' if energy else 'tools/ridebook/flight_mask.cpp'
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-DH752_RAIL_BOOK',
                        '-Itests/atlas_fake', '-Itests/h752_fake', source, obj,
                        '-Wl,-z,noexecstack', '-lz', '-o', exe], cwd=ROOT, check=True)
        if energy:
            return summarize(json.loads(subprocess.check_output([exe, *copies], cwd=work)), data)
        return json.loads(subprocess.check_output([exe, work / 'travel.bin', work / 'year.bin', *copies]))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    p.add_argument('--firmware', required=True, type=Path, help='archived firmware.bin for this ride')
    p.add_argument('--assets', type=Path, default=ROOT / 'firmware/atlas_pro', help='directory of matching map and timetable assets')
    p.add_argument('--energy', action='store_true', help='score 2D forecast distributions on GPS returns and fixed masks')
    p.add_argument('--signals', type=Path, help='test a directional FSG1 signal sheet against the same returns')
    p.add_argument('--meets', type=Path, help='test a dated MET1 or MET2 opposing traffic sheet against the same returns')
    args = parse_with_windows(p)
    try:
        result = run(args.capture, args.firmware, args.assets.resolve(), args.energy, args.exclude_utc, args.signals, args.meets)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        p.exit(2, f'{exc}\n')
    print(json.dumps(result, indent=2, allow_nan=False))
