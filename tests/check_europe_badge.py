#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the badge SD reader with only the UI and zone tree in flash."""
from pathlib import Path
import argparse
from math import isfinite
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'firmware/atlas_pro'
sys.path.insert(0, str(APP))


def phone_samples(path, start, end):
    """Send only measurements from the selected ride through the host pipe."""
    sys.path.insert(0, str(ROOT / 'tools/ridebook'))
    from phone_gnss import checkpoints
    from utc_windows import instant
    lo, hi = instant(start), instant(end)
    if lo >= hi:
        raise ValueError('The end time must follow the start time')
    with Path(path).open('rb') as f:
        for fix in checkpoints(f):
            if not fix or fix['type'] != 'fix' or fix.get('mock'):
                continue
            t = fix['utcMs']
            if not lo <= t < hi:
                continue
            speed, angle, radius = (fix.get(k) for k in ('speedMps', 'bearingDeg', 'accuracyM'))
            if not all(x is not None and isfinite(x) for x in (speed, angle, radius)):
                continue
            if radius <= 0 or not 0 <= angle <= 360:
                continue
            fields = (t, round(fix['lat']*1e5), round(fix['lon']*1e5),
                      round(speed*100)*.036, radius, round(angle/2)*2)
            yield (' '.join(map(str, fields))+'\n').encode()


def mobility_samples(path, start, end):
    """Alternate 90 s of badge input and 90 s of withheld reference positions."""
    sys.path.insert(0, str(ROOT / 'tools/ridebook'))
    from decode_flight import slots
    from utc_windows import instant
    lo, hi = instant(start) // 1000, instant(end) // 1000
    if lo >= hi:
        raise ValueError('The end time must follow the start time')
    boot = last = prior = None
    for r in slots(Path(path).read_bytes()):
        if r is None:
            raise ValueError('Bad CRC in the recording')
        if r.kind != 1 or r.flags & 64 or not lo <= r.utc < hi:
            continue
        if boot is not None and (r.boot != boot or r.utc < prior):
            raise ValueError('Select one boot with increasing UTC')
        if r.utc == prior:
            continue
        boot, prior = r.boot, r.utc
        if (r.utc-lo) % 180 < 90:
            age = 0
            last = r.utc
        elif last is not None and r.utc-last in (5, 15, 30, 60, 90) and r.sigma_m:
            age = r.utc-last
        else:
            continue
        fields = (r.ms, r.utc, r.receiver_tod_ms, r.x_m, r.y_m, r.sigma_m, r.measured_dmps, r.course_deg, age)
        yield (' '.join(map(str, fields))+'\n').encode()


def check(edition, tmp, cache=None, fast=None, journey=None, ranges=False, rides=(), mobility=None, timing=None,
          build_only=False, hours=False):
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
                    *(['-DH752_READ_TRACE'] if hours else []),
                    '-o', exe], cwd=ROOT, check=True)
    if build_only:
        return
    env = os.environ.copy()
    if fast:
        env['LILY_TEST_FAST'] = str(fast.resolve())
    command = [exe, edition.resolve(), tmp, tmp, cache.resolve() if cache else '']
    payload = None
    if hours:
        command.append('--hours-trace')
    elif timing:
        command.append('--assist-timing')
        payload = timing.read_bytes()
    elif mobility:
        command.append('--mobility')
        payload = b''.join(mobility_samples(*mobility))
    elif journey:
        path, label, start, end = journey
        command.append(label)
        if ranges:
            from range_replay import experiment
            wire = tmp / 'signals.bin'
            payload = experiment(Path(path), start, end, wire, rides, graph=label.startswith('--graph-'),
                                 quality=label == '--graph-quality')
            command.append(wire)
        else:
            payload = b''.join(phone_samples(path, start, end))
    subprocess.run(command, cwd=tmp, env=env, check=True, input=payload)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('edition', type=Path)
    parser.add_argument('--preview-dir', type=Path)
    parser.add_argument('--lab-dir', type=Path, help='Build and keep a host estimator for repeated private replays')
    parser.add_argument('--cache', type=Path)
    parser.add_argument('--hours-trace', action='store_true', help='Compare moving searches with and without page masks')
    parser.add_argument('--fast', type=Path, help='Directory that contains the optional FIELDATLAS/fast tree')
    parser.add_argument('--journey', nargs=4, metavar=('LOG', 'TRAIN', 'START', 'END'),
                        help='Score the moving shortlist on one Rail Sidecar recording in [START, END)')
    parser.add_argument('--mobility', nargs=3, metavar=('RID', 'START', 'END'),
                        help='Withhold badge GPS in alternating blocks in [START, END)')
    parser.add_argument('--assist-timing', type=Path, help='Replay the station trials from tests/assist_timing.py')
    parser.add_argument('--ranges', action='store_true', help='Compare raw ranges with a fixed train and a withheld target')
    graph = parser.add_mutually_exclusive_group()
    graph.add_argument('--graph-ranges', nargs=3, metavar=('LOG', 'START', 'END'),
                       help='Compare raw ranges on local tracks with a withheld target and unknown train')
    graph.add_argument('--graph-motion', nargs=3, metavar=('LOG', 'START', 'END'),
                       help='Compare running and interruption forecasts and inspect track support')
    graph.add_argument('--graph-quality', nargs=3, metavar=('LOG', 'START', 'END'),
                       help='Compare both motion priors with and without Android motion uncertainty')
    parser.add_argument('--ride', type=Path, action='append', default=[],
                        help='Use local badge fixes as targets for --ranges. Repeat for separate boots.')
    args = parser.parse_args()
    if args.graph_ranges or args.graph_motion or args.graph_quality:
        if args.journey or args.ranges:
            parser.error('Choose the local graph or a specific train')
        path, start, end = args.graph_ranges or args.graph_motion or args.graph_quality
        label = '--graph-quality' if args.graph_quality else '--graph-motion' if args.graph_motion else '--graph-ranges'
        args.journey = (path, label, start, end)
        args.ranges = True
    if args.ranges and not args.journey:
        parser.error('Supply a known train and recording with --journey')
    if args.ride and not args.ranges:
        parser.error('Use --ride with --ranges')
    if args.hours_trace and not args.cache:
        parser.error('Supply a cache with --motion-hours')
    if sum(map(bool, (args.preview_dir, args.lab_dir, args.journey, args.mobility, args.assist_timing, args.hours_trace))) > 1:
        parser.error('Choose one preview or replay')
    if args.lab_dir:
        args.lab_dir.mkdir(parents=True, exist_ok=True)
        check(args.edition, args.lab_dir, args.cache, args.fast, build_only=True)
        sys.exit(0)
    with tempfile.TemporaryDirectory() as d:
        check(args.edition, Path(d), args.cache, args.fast, args.journey, args.ranges, args.ride, args.mobility,
              args.assist_timing, hours=args.hours_trace)
        if args.preview_dir:
            from PIL import Image
            args.preview_dir.mkdir(exist_ok=True, parents=True)
            for image in Path(d).glob('*.pbm'):
                Image.open(image).save(args.preview_dir / (image.stem + '.png'))
