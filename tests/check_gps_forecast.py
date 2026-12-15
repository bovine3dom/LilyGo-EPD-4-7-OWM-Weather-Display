#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Send a generated GPS week and optional saved weeks through both wire codecs."""
from datetime import datetime
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def check(files):
    java = ROOT / 'android/rail-sidecar'
    with tempfile.TemporaryDirectory() as work:
        reader = Path(work) / 'forecast'
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        ROOT / 'tests/test_gps_forecast.cpp', '-o', reader], check=True)
        subprocess.run(['javac', '--release', '11', '-d', work,
                        java / 'src/org/railbadge/sidecar/OrbitForecast.java',
                        java / 'test/ForecastProbe.java'], check=True)
        command = ['java', '-ea', '-cp', work, 'org.railbadge.sidecar.ForecastProbe']

        def replay(*args):
            wire = subprocess.run([*command, *args], stdout=subprocess.PIPE, check=True).stdout
            subprocess.run([reader], input=wire, check=True)

        replay()
        for metadata, binary in files:
            info = json.loads(metadata.read_text())
            if binary.stat().st_size != info['casic_bytes']:
                raise ValueError('CASIC file length and publication metadata differ')
            start = datetime.fromisoformat(info['prediction_starts'].replace('Z', '+00:00'))
            replay(str(int(start.timestamp())), binary)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--week', nargs=2, type=Path, action='append', default=[], metavar=('JSON', 'CASIC'))
    check(parser.parse_args().week)
