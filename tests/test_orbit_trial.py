# SPDX-License-Identifier: GPL-3.0-only
from datetime import date
import gzip
from pathlib import Path
import sys
import unittest
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from orbit_history import index, start, WEEK
from orbit_trial import clearance, final_positions, forecast, separation, sight, yuma

# CelesTrak Yuma, 2024 week 0249.061440. Independent IGS final position: 2024/015 00:00 GPST.
SEED = b'''******** Week 249 almanac for PRN-02 ********
ID: 02
Health: 000
Eccentricity: 0.1630544662E-001
Time of Applicability(s): 61440.0000
Orbital Inclination(rad): 0.9674708971
Rate of Right Ascen(r/s): -0.7851755629E-008
SQRT(A)  (m 1/2): 5153.853027
Right Ascen at Week(rad): -0.1963698017E+001
Argument of Perigee(rad): -1.263390472
Mean Anom(rad): -0.3454887257E+000
Af0(s): -0.5006790161E-003
Af1(s/s): 0.7275957614E-011
week: 249
'''


class Orbit(unittest.TestCase):
    def test_seed_and_prediction(self):
        toa = 2297*WEEK + 61440
        t = start(date(2024, 1, 15))
        seed = yuma(SEED, toa)
        state = forecast(seed, toa, [t, t + WEEK])
        ref = np.array([17347.533243, 5404.450392, 19958.707061]) * 1000
        self.assertLess(np.linalg.norm(state[0, 1]-ref), 10000)
        self.assertTrue(np.isnan(state[:, 0]).all())
        self.assertGreater(np.linalg.norm(state[1, 1]-state[0, 1]), 10000)
        for data, at in ((SEED, toa+1), (SEED+SEED, toa), (SEED.replace(b'000\nEcc', b'063\nEcc'), toa)):
            with self.assertRaises(ValueError):yuma(data, at)

    def test_week_and_geometry(self):
        k, = index(2019, 'almanac.yuma.week0001.061440.txt')
        self.assertEqual(k[0], 2049*WEEK + 61440)
        a, b = sight(np.array([[26e6, 0, 0], [6378137, 26e6, 0]]), (0, 0, 0))
        self.assertAlmostEqual(separation(a, b), 90.)
        mask = np.zeros(72);mask[18] = 37
        self.assertEqual(clearance(b, mask), -37)

    def test_incomplete_reference(self):
        raw = ['#cP'] + ['']*11 + ['%c G cc GPS', '*  2024 1 15 0 0 0']
        with self.assertRaises(ValueError):final_positions(gzip.compress('\n'.join(raw).encode()), date(2024, 1, 15))


if __name__ == '__main__':
    unittest.main()
