# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from ride_hint_trial import DelayHint,travel_times,choice
from station_hint import Station
from coarse_passage import Fix,delay_windows
from types import SimpleNamespace


class RiderHints(unittest.TestCase):
    def test_intermediate_stops_and_loops(self):
        seq=[(1,90,100,0),(2,200,215,0),(3,290,300,0),None,(1,400,410,0),(4,500,500,2),(5,600,620,0)]
        self.assertEqual(travel_times(seq,2,3,(100,600)),[(215,290)])
        self.assertEqual(travel_times(seq,1,5,(100,600)),[(100,600),(410,600)])
        self.assertEqual(travel_times(seq,3,2,(100,600)),[]);self.assertEqual(travel_times(seq,2,4,(100,600)),[])
        self.assertEqual(travel_times(seq,None,3,(100,600)),[(100,290)]);self.assertEqual(travel_times(seq,3,None,(100,600)),[(300,600)])
    def test_late_hint_can_be_revised(self):
        w=[(3400,4000)];late=DelayHint(3600,10000);usual=DelayHint(0,10000)
        self.assertEqual(late.distance(w,10000),0);self.assertGreater(usual.distance(w,10000),usual.distance(w,13600))
        self.assertEqual(usual.distance([(0,50)],13600),0);self.assertEqual(late.seconds,3600)
        with self.assertRaises(ValueError):late.distance(w,9999)
    def test_hour_late_with_one_rough_fix(self):
        path=SimpleNamespace(xy=[(0,0),(40000,0)],d=[0,40000]);fix=Fix(14050,20000,0,1000);report=DelayHint(3600,13800)
        # Both candidates serve the rider's stops. One is an hour late and one is five minutes late.
        scores=[]
        for start in (10000,13300):
            end=start+900;self.assertTrue(travel_times([(1,start,start,0),(2,end,end,0)],1,2,(start,end)))
            windows=delay_windows(path,[(0,start,start,0),(40000,end,end,0)],fix)
            scores.append(report.distance(windows,fix.utc))
        self.assertEqual(scores[0],0);self.assertGreater(scores[1],20)
    def test_station_ambiguity_is_visible(self):
        index={1:Station(1,'Arth-Goldau',()),2:Station(2,'Arth am See',())};weights={'arth am see':100,'arth-goldau':900}
        self.assertEqual(choice('arthgold',index,weights),1);self.assertEqual(choice('2',index,weights),2)
        with self.assertRaisesRegex(ValueError,'Arth-Goldau .*Arth am See'):choice('arth',index,weights)


if __name__=='__main__':unittest.main()
