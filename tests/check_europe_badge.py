#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the badge SD reader with only the UI and zone tree in flash."""
from pathlib import Path
import argparse
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'firmware/atlas_pro'
sys.path.insert(0, str(APP))


def check(edition, tmp, cache=None, fast=None):
    from compress_zones import build
    import make_ui
    from test_evidence_contract import check as check_evidence
    check_evidence(tmp)
    build(APP)
    make_ui.build(tmp / 'ui.bin')
    if (tmp / 'ui.bin').read_bytes() != (APP / 'ui.bin').read_bytes():
        raise ValueError('Regenerate firmware/atlas_pro/ui.bin with make_ui.py')
    (tmp / 'replay.bin').write_bytes((APP / 'replay.bin').read_bytes())
    (tmp / 'zones_flash.bin').write_bytes((APP / 'zones_flash.bin').read_bytes())
    subprocess.run(['ld', '-r', '-b', 'binary', 'ui.bin', '-o', 'ui.o'], cwd=tmp, check=True)
    exe = tmp / 'europe'
    subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-pthread',
                    '-DH752_EUROPE', '-Itests/atlas_fake', '-Itests/h752_fake', '-Itests/atlas_sd',
                    'tests/test_europe_badge.cpp', tmp / 'ui.o', '-Wl,-z,noexecstack', '-lz', '-lcrypto',
                    *(['-DH752_SD_FAST', '-llz4'] if fast else []),
                    '-o', exe], cwd=ROOT, check=True)
    env = os.environ.copy()
    if fast:
        env['LILY_TEST_FAST'] = str(fast.resolve())
    subprocess.run([exe, edition.resolve(), tmp, tmp] + ([cache.resolve()] if cache else []),
                   cwd=tmp, env=env, check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('edition', type=Path)
    parser.add_argument('--preview-dir', type=Path)
    parser.add_argument('--cache', type=Path)
    parser.add_argument('--fast', type=Path, help='Root of the optional FIELDATLAS/fast tree')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as d:
        check(args.edition, Path(d), args.cache, args.fast)
        if args.preview_dir:
            from PIL import Image
            args.preview_dir.mkdir(exist_ok=True, parents=True)
            for image in Path(d).glob('*.pbm'):
                Image.open(image).save(args.preview_dir / (image.stem + '.png'))
