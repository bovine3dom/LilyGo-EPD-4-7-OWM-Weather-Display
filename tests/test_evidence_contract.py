#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the badge evidence checks with a host compiler and synthetic inputs."""
from pathlib import Path
import subprocess
import tempfile
import unittest


def check(directory):
    for name in ('test_evidence_contract', 'test_assist_value', 'test_phone_orbits', 'test_rail_fan',
                 'test_wide_network', 'test_rail_turn', 'test_darwin_prior'):
        exe = directory / name
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        Path(__file__).with_name(name+'.cpp'), '-o', exe], check=True)
        subprocess.run([exe], check=True)


class EvidenceContract(unittest.TestCase):
    def test_badge(self):
        with tempfile.TemporaryDirectory() as work:
            check(Path(work))


if __name__ == '__main__':
    unittest.main()
