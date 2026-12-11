# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import struct
import sys
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/field_atlas'))
from lake_shapes import REC,PAIR,record
from riviera_water import Coast,clipped,strips,quantized

class CoastChart(unittest.TestCase):
    def test_closed_and_open(self):
        c=Coast((0,0,100,80));points=[(-4,20),(35,40),(50,35),(104,50)]
        for i in [2,0,1,1]:c.edge(i,points[i],i+1,points[i+1]) # arbitrary way order and duplicate border references
        island=[(25,15),(35,15),(30,24),(25,15)]
        for i,(a,b) in enumerate(zip(island,island[1:])):c.edge(10+i,a,10+(i+1)%3,b)
        main,inner=c.chains();self.assertEqual((main[0][0],main[-1][0]),(0,100));self.assertEqual(inner,[island])
        sections=list(strips(main,32));self.assertEqual(len(sections),4)
        for a,b in zip(sections,sections[1:]):self.assertEqual(a[-1],b[0])
        for p in sections:
            q=quantized(p,1);a,b=q[0],q[-1];q.extend([(b[0],0),(a[0],0),a]);raw=record(q,b'Sea',6)
            x,y,xx,yy,n,t,flag,anchors=REC.unpack_from(raw)
            self.assertEqual(flag,6);self.assertEqual(n,len(q));pts=list(PAIR.iter_unpack(raw[24+t+4*anchors:]))
            self.assertEqual(pts[0],pts[-1]);self.assertEqual(len(pts[:-3]),len(p) if len(p)<3 else len(q)-3)
            self.assertEqual((pts[-3][1],pts[-2][1]),(0,0));self.assertEqual(pts[-3][0],pts[-4][0])
        self.assertIsNone(clipped((-10,50),(-5,50),(0,0,100,80)))
    def test_gaps_and_branches(self):
        c=Coast((0,0,100,80));c.edge(1,(-5,40),2,(60,35))
        with self.assertRaises(ValueError):c.chains()
        c.edge(2,(60,35),3,(101,45))
        with self.assertRaises(ValueError):c.edge(2,(60,35),4,(95,10))
        p=[(0,20),(46,30),(25,35),(65,40),(100,35)]
        cuts=list(strips(p,32));self.assertNotIn(32,[a[-1][0] for a in cuts])
        self.assertEqual(cuts[0][-1],(64,40))
if __name__=='__main__':unittest.main()
