#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest
from types import SimpleNamespace
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from coarse_passage import Fix,inside,delay_windows


class RoughPassage(unittest.TestCase):
    def test_fast_train_without_speed_or_track_snap(self):
        path=SimpleNamespace(xy=[(0,0),(40000,0)],d=[0,40000]);calls=[(0,10000,10000,0),(40000,10900,10900,0)]
        # Synthetic 160 km/h run, five minutes late. The only measurement is a 1 km circle.
        for seq in (calls,[(40000,10000,10000,0),(0,10900,10900,0)]):
            self.assertEqual(delay_windows(path,seq,Fix(10750,20000,0,1000)),[(277.5,322.5)])
            self.assertEqual(delay_windows(path,seq,Fix(10750,20000,800,1000)),[(286.5,313.5)])
        self.assertEqual(delay_windows(path,calls,Fix(10750,20000,0,1000,False)),[])
        self.assertEqual(delay_windows(path,calls,Fix(10750,20000,1300,1000)),[])
    def test_parallel_tracks_keep_distinct_passages(self):
        path=SimpleNamespace(xy=[(0,0),(10000,0),(10000,100),(0,100)],d=[0,10000,10100,20100]);calls=[(0,1000,1000,0),(20100,2005,2005,0)]
        fix=Fix(2200,5000,50,100);self.assertEqual(len(inside(path,fix)),2)
        r=delay_windows(path,calls,fix);self.assertEqual(len(r),2);self.assertGreater(r[1][0]-r[0][1],490)
    def test_station_dwell_remains_an_interval(self):
        path=SimpleNamespace(xy=[(0,0),(1000,0),(2000,0)],d=[0,1000,2000]);calls=[(0,100,100,0),(1000,200,260,0),(2000,360,360,0)]
        self.assertEqual(delay_windows(path,calls,Fix(280,1000,1,1)),[(20,80)])
        self.assertEqual(delay_windows(path,[(s,a,d,1) for s,a,d,_ in calls],Fix(280,1000,1,1)),[])


if __name__=='__main__':unittest.main()
