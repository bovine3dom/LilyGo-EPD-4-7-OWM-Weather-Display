#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Hide real GPS samples and score the badge's service forecast. Run offline on a matching firmware edition."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

from decode_flight import ROW, slots

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ('book_flash.bin', 'travel.bin', 'year.bin')


def verify(image, capture, assets):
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
    blobs = {key: (assets / key).read_bytes() for key in ASSETS}
    for key, data in blobs.items():
        if not data or image.count(data) != 1:
            raise ValueError(f'{key} differs from the recording firmware.')
    return blobs


def run(capture, firmware, assets):
    data = capture.read_bytes()
    blobs = verify(firmware.read_bytes(), data, assets)
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        # Use the same verified bytes for the scorer. The output only contains aggregate results.
        copy = work / 'checked.ride'
        copy.write_bytes(data)
        copy.chmod(0o600)
        for name, blob in blobs.items():
            (work / name).write_bytes(blob)
        obj, exe = work / 'book.o', work / 'flight-mask'
        subprocess.run(['ld', '-r', '-b', 'binary', 'book_flash.bin', '-o', obj], cwd=work, check=True)
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-DH752_RAIL_BOOK',
                        '-Itests/atlas_fake', '-Itests/h752_fake', 'tools/ridebook/flight_mask.cpp', obj,
                        '-Wl,-z,noexecstack', '-lz', '-o', exe], cwd=ROOT, check=True)
        return json.loads(subprocess.check_output([exe, work / 'travel.bin', work / 'year.bin', copy]))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    p.add_argument('--firmware', required=True, type=Path, help='archived firmware.bin for this ride')
    p.add_argument('--assets', type=Path, default=ROOT / 'firmware/atlas_pro', help='directory of matching map and timetable assets')
    args = p.parse_args()
    try:
        result = run(args.capture, args.firmware, args.assets.resolve())
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        p.exit(2, f'{exc}\n')
    print(json.dumps(result, indent=2, allow_nan=False))
