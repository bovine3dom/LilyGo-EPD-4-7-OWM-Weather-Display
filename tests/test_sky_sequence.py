# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import numpy as np
from test_sky_trace import fragment
from acquisition import segments
from sky_sequence import (SURFACE, Window, contrast, horizons, observations, opportunities, visibility)


class Sequence(unittest.TestCase):
    def setUp(self):
        self.open = np.zeros((3,72),dtype=int)
        self.ridge = self.open.copy()
        self.ridge[:,[-1,0,1]] = 40
        self.plan = SimpleNamespace(state=lambda t,g: SURFACE if 0<=t<=300 else 'unknown',
                                    point=lambda t:(8+t*.0001,47.), calls=[(0,0),(5000,300)])

    def test_gate_and_neighbours(self):
        self.assertEqual(visibility(self.open,359,20),1)
        self.assertEqual(visibility(self.ridge,0,20),-1)
        self.assertEqual(visibility(self.ridge,4,20),0)
        self.assertEqual(visibility(self.ridge,0,35),0)
        self.assertEqual(visibility(self.ridge,0,4),0)
        self.ridge[0,71] = 255
        self.assertEqual(visibility(self.ridge,360,20),0)
        self.assertEqual(visibility(self.ridge,np.nan,np.nan),0)

    def test_causal_window_and_identity(self):
        pos = np.array([[True,False]])
        neg = ~pos
        empty = pos & neg
        w = Window()
        for i in range(9):
            w.feed(pos,pos,True)
        self.assertFalse(w.totals)
        w.feed(empty,neg,True)
        self.assertEqual(w.totals['instant'],0)
        self.assertEqual(w.totals['recent'],1)
        self.assertEqual(w.totals['distinct_two'],0)
        w.feed(neg,neg,True)
        self.assertEqual(w.totals['distinct_two'],1)
        for i in range(10):
            w.feed(empty,empty,False)
        w.feed(empty,empty,True)
        self.assertEqual(w.totals['samples'],3)
        self.assertEqual(w.totals['recent'],2)

    def test_missing_surface_position(self):
        import json
        with patch('sky_sequence.subprocess.check_output',return_value=json.dumps({'0':[0]*72,'1':None,'2':[5]*72})):
            self.assertEqual(horizons(self.plan,[-3,120],10,None,None),{})
        self.assertEqual(horizons(self.plan,[-1],0,None,None),{})

    def test_history(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d)/'gps.f32'
            f.write_bytes(b'bad')
            with self.assertRaises(ValueError):
                opportunities(self.plan,{},f,[-30,30])
            xyz = np.zeros((96,32,3),dtype='<f4')
            xyz[:,:,0] = 26000000
            xyz.tofile(f)
            points = {k:self.open for k in range(0,301,30)}
            v = opportunities(self.plan,points,f,[-30,30])
            self.assertEqual(v['shifts_s'][-30]['samples'],190)
            self.assertEqual(v['shifts_s'][30]['samples'],95)
            self.assertEqual(v['shifts_s'][-30]['recent'],0)

    def test_opposite_evidence_only(self):
        track = {50:self.ridge,170:self.open}
        obs = [(50,'GP',2,0,27,35),(50,'GP',3,0,25,None),(50,'GP',4,180,25,0),(50,'GL',4,0,25,10)]
        c = contrast(obs,track,[-120,120])
        self.assertEqual(c['GP:120s']['alternative_clear_at25'],1)
        self.assertEqual(c['GP:120s']['alternative_clear_blank'],1)
        self.assertEqual(c['GP:120s']['alternative_clear_vehicles'],2)
        self.assertEqual(c['GP:120s']['comparable'],3)
        self.assertEqual(c['GP:rotated']['centre_clear_zero'],1)
        self.assertEqual(c['GL:120s']['alternative_clear_weak'],1)
        self.assertNotIn('GP:-120s',c)

    def test_device_samples(self):
        seg, = segments(fragment(111)+fragment(30111))
        rows = list(observations(seg,[],25,Counter()))
        self.assertEqual(rows,[(-25,'GSV:GP',1,40,30,36),(5,'GSV:GP',1,40,30,36)])

    @unittest.skipUnless('SHADOW_FIXTURE' in os.environ,'set SHADOW_FIXTURE to the device test output')
    def test_roundtrip(self):
        data = Path(os.environ['SHADOW_FIXTURE']).read_bytes()
        rows = [r for s in segments(data) for r in observations(s,[],0,Counter())]
        self.assertIn((0,'GSV:GP',2,360,90,35),rows)
        self.assertEqual(len(rows),11)


if __name__ == '__main__':
    unittest.main()
