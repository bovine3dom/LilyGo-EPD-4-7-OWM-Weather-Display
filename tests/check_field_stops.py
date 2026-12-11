# SPDX-License-Identifier: GPL-3.0-only
"""Run the station recorder and Trip details on the field data without a connected badge."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'firmware/atlas_pro'


def main():
    with tempfile.TemporaryDirectory() as output:
        out = Path(output)
        subprocess.run(['ld', '-r', '-b', 'binary', 'book.bin', '-o', out / 'book.o'], cwd=APP, check=True)
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-Itests/atlas_fake', '-Itests/h752_fake', 'tests/test_field_stops.cpp', out / 'book.o',
                        '-Wl,-z,noexecstack', '-lz', '-o', out / 'replay'], cwd=ROOT, check=True)
        subprocess.run([out / 'replay', APP / 'places.bin', APP / 'travel.bin'], check=True)


if __name__ == '__main__':
    main()
