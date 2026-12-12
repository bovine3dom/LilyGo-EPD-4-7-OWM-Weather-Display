# SPDX-License-Identifier: GPL-3.0-only
import json
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import unittest
import numpy as np


@unittest.skipUnless('SKY_BIN' in os.environ, 'set SKY_BIN to the host tools directory')
class Horizon(unittest.TestCase):
    def test_surface_tunnel_and_missing_data(self):
        pack = Path(os.environ['SKY_BIN'])/'sky_pack'
        check = pack.with_name('sky_check')
        with tempfile.TemporaryDirectory() as d:
            grid, edges, out = (Path(d)/n for n in ('topo', 'edges', 'sky'))
            heights = np.zeros((384, 384), dtype='<i2')
            heights[202, :] = 250  # a one kilometre wall north of the railway
            heights[180, :] = -32768
            grid.write_bytes(struct.pack('<4siiII', b'SGR1', -192, -192, 384, 384) + heights.tobytes())
            surface = struct.pack('<QQiiiiB', 1, 2, 899700, 4710000, 900300, 4710000, 0)
            bore = struct.pack('<QQiiiiB', 2, 3, 900300, 4710000, 910000, 4710000, 8)
            edges.write_bytes(surface + surface + bore)
            result = json.loads(subprocess.check_output([pack, grid, edges, out]))
            self.assertEqual((result['sites'], result['partial']), (5, 5))
            self.assertEqual(json.loads(subprocess.check_output([check, out]))['checked_sites'], 5)
            profiles = json.loads(subprocess.check_output([check, out, '--points'], input=b'centre 9 47.1\n'))
            angles = profiles['centre']
            self.assertTrue(44 <= angles[0] <= 50)
            self.assertEqual((angles[18], angles[36]), (0, 255))
            out.write_bytes(out.read_bytes()[:-2])
            self.assertNotEqual(subprocess.run([check, out], capture_output=True).returncode, 0)


if __name__ == '__main__':
    unittest.main()
