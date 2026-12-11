# SPDX-License-Identifier: GPL-3.0-only
from dataclasses import replace
from pathlib import Path
import sys
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from field_alignment import number,field_index,choose

class FieldAlignment(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t=1797138660;cls.arr=1797139380
        cls.paths,cls.index=field_index(ROOT/'firmware/atlas_pro/travel.bin',cls.t-300,cls.arr+7200)
    def test_exact_published_leg_and_direction(self):
        a,b=(7.6096,43.7925),(7.51728,43.78519) # published platform at Menton Garavan
        possible=self.index['86006',self.t,self.arr];w,_=choose(possible,'86006',a,b)
        self.assertEqual(self.paths[w.line].title,'Cote dAzur');self.assertEqual(w.label,'C3 86006')
        self.assertLess(w.start,w.end);self.assertEqual(w.start,0)
        self.assertEqual(choose(possible,'86006',b,a),(None,'unmatched'))
        self.assertEqual(choose(possible,'IC 86006',a,b),(None,'unmatched'))
        self.assertEqual(choose(possible,'86009',a,b),(None,'unmatched'))
        self.assertEqual(choose(possible,'86006',a,(7.3,43.75)),(None,'unmatched'))
        self.assertFalse(self.index.get(('86006',self.t+60,self.arr)))
        self.assertFalse(self.index.get(('86006',self.t,self.arr+60)))
    def test_calendar_cutoff(self):
        late=self.t+366*86400
        _,wrong=field_index(ROOT/'firmware/atlas_pro/travel.bin',late,late+86400)
        self.assertFalse(wrong)
    def test_ambiguity_and_missing_public_number(self):
        possible=self.index['86006',self.t,self.arr];w=next(iter(possible));a,b=w.first,w.last
        self.assertIsNotNone(choose([w,w],'C3 86006',a,b)[0])
        self.assertEqual(choose([w,replace(w,line=w.line+1)],'C3 86006',a,b),(None,'ambiguous path'))
        for label in ('','S10','10','IC','C3 86'):self.assertFalse(number(label)[0])
if __name__=='__main__':unittest.main()
