# SPDX-License-Identifier: GPL-3.0-only
"""Headless pack, matcher, camera and damage-restore tests. No downloads."""
import csv
import io
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from collections import defaultdict

ROOT=Path(__file__).resolve().parents[1]
TOOLS=ROOT/'tools/field_atlas';sys.path.insert(0,str(TOOLS))
import pack
from simulate import Trip
PILOT=ROOT/'examples/field-atlas/zurich-chur/trip.atlas'


def fixture(path,nodes,edges,route=None):
    bins=defaultdict(list)
    for i,(a,b,_) in enumerate(edges):
        x,y=nodes[a];u,v=nodes[b]
        for k in range(min(x,u)//512,max(x,u)//512+1):
            for j in range(min(y,v)//512,max(y,v)//512+1):bins[k,j].append(i)
    refs=[];idx=[]
    for (x,y),es in bins.items():idx.append((x,y,len(refs),len(es)));refs.extend(es)
    pack.write(path,{'RIDE':pack.records('<I',((i,) for i in route or [])),'VERT':pack.records('<ii',nodes),'EDGE':pack.records('<IIB',edges),
                     'PROJ':struct.pack('<dddd',0,0,100000,100000),'BINS':pack.records('<hhII',idx),
                     'EIDS':pack.records('<I',((i,) for i in refs))})


class FieldAtlasTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory();cls.dir=Path(cls.tmp.name)
        cls.runner=os.getenv('FIELD_ATLAS_RUNNER')
        if not cls.runner:
            cls.runner=cls.dir/'atlas';subprocess.run(['g++','-std=c++17','-O2',TOOLS/'replay.cpp','-lz','-o',cls.runner],check=True)

    @classmethod
    def tearDownClass(cls):cls.tmp.cleanup()

    def poses(self,nodes,edges,fixes,hz=10,route=None):
        atlas=self.dir/'tiny.atlas';trace=self.dir/'input.csv';fixture(atlas,nodes,edges,route)
        with trace.open('w') as f:
            f.write('t,lon,lat,speed,course,sigma\n')
            for t,x,y,v,b in fixes:f.write(f'{t},{x/100000},{y/100000},{v},{b},3\n')
        data=subprocess.check_output([self.runner,'replay',atlas,trace,str(hz)]+(['--itinerary'] if route else []),text=True)
        return [{k:float(v) for k,v in row.items()} for row in csv.DictReader(io.StringIO(data))]

    def test_pilot(self):
        a=pack.Atlas(PILOT);trip=Trip(a);rev=Trip(a,True)
        self.assertAlmostEqual(trip.s[-1],rev.s[-1],places=5)
        self.assertTrue(115000<trip.s[-1]<123000);self.assertEqual(len(set(a.ride)),len(a.ride))
        for point,expected in [(trip.points[0],(8.54,47.378)),(trip.points[-1],(9.530,46.854))]:
            lon,lat=a.meta['origin_lon_lat'];mx,my=a.meta['metres_per_degree'];x,y=point
            self.assertLess(math.dist((x,y),((expected[0]-lon)*mx,(expected[1]-lat)*my)),220)
        self.assertGreater(max(b-a for a,b in trip.gaps),8000)
        self.assertIn('Walensee',[n for _,_,k,_,n in a.labels if k==2]); self.assertLess(PILOT.stat().st_size,2*1024**2)
        self.assertTrue(all(len(a.terrain(key))==1024 for key in a.tiles))

    def test_bad_pack(self):
        blob=bytearray(PILOT.read_bytes());blob[-1]^=1;bad=self.dir/'bad.atlas';bad.write_bytes(blob)
        with self.assertRaises(ValueError):pack.Atlas(bad)
        proc=subprocess.run([self.runner,'replay',bad,'/unused','10'],capture_output=True)
        self.assertNotEqual(proc.returncode,0);self.assertIn(b'checksum',proc.stderr)
        with self.assertRaises(ValueError):pack.decode_tile(1,b'\x08')

    def test_parallel_tracks_and_overpass(self):
        nodes=[(0,0),(100,0),(200,0),(0,8),(200,8),(70,-50),(70,50)]
        fixes=[(0,20,0,20,90),(1,40,0,20,90),(2,60,6,20,90),(3,70,2,15,90)]
        r=self.poses(nodes,[(0,1,0),(1,2,0),(3,4,0),(5,6,0)],fixes)
        self.assertEqual((r[20]['edge'],r[20]['nearest']),(0,2));self.assertEqual((r[30]['edge'],r[30]['nearest']),(0,3))
        self.assertLessEqual(max(p['visits'] for p in r),64)

    def test_curve_prediction_and_free_fix(self):
        r=self.poses([(0,0),(100,0),(100,150)],[(0,1,0),(1,2,0)],[(0,95,0,10,90),(8,440,440,1,0)])
        self.assertEqual((r[20]['x'],r[20]['y']),(100,15)); self.assertEqual((r[50]['state'],r[50]['y']),(4,45))
        self.assertEqual((r[-1]['state'],r[-1]['edge']),(3,-1))

    def test_long_rail_gap_both_directions(self):
        nodes=[(10*i,0) for i in range(41)]+[(400,10*i) for i in range(1,41)]+[(600,400)]
        edges=[(j,j+1,0) for j in range(81)]
        for first,heading,mid,end,returned in [
                ((20,0),90,(400,270),(400,400),(400,160)),
                ((400,380),180,(130,0),(0,0),(230,0))]:
            r=self.poses(nodes,edges,[(0,*first,10,heading),(100,*returned,10,0 if heading==90 else 270)],route=list(range(81)))
            for tick,p in ((650,mid),(950,end),(1000,returned)):
                self.assertEqual((r[tick]['x'],r[tick]['y']),p)
            self.assertEqual([r[t]['state'] for t in (650,950,1000)],[4,2,0])
        free=self.poses([(0,0),(400,0)],[(0,1,0)],[(0,50,400,10,90),(60,450,400,0,0)])
        self.assertEqual((free[400]['x'],free[400]['y'],free[400]['state']),(80,400,2))
        stopped=self.poses(nodes,edges,[(0,50,0,10,90),(1,60,0,0,0),(60,61,0,0,0)],route=list(range(81)))
        self.assertEqual(stopped[20]['x'],stopped[590]['x'])

    def test_fork_and_gap(self):
        r=self.poses([(0,0),(100,0),(200,0),(100,100)],[(0,1,0),(1,2,0),(1,3,0)],
                     [(0,80,0,10,90),(1,90,0,10,90),(8,100,50,10,0)])
        for t in (3,5,7):self.assertEqual((r[10*t]['x'],r[10*t]['y']),(100,0))
        self.assertEqual((r[30]['state'],r[70]['state'],r[-1]['edge']),(1,2,2))

    def test_camera_and_stop(self):
        r=self.poses([(0,0),(5000,0)],[(0,1,0)],[(t,100+30*min(t,95),0,30 if t<95 else 0,90) for t in range(140)])
        pans=[p['t'] for p in r if p['pan']];self.assertTrue(all(29<=b-a<=35 for a,b in zip(pans,pans[1:])))
        self.assertEqual(len(pans),3);self.assertLess(pans[-1],95)
        self.assertEqual(len({(p['x'],p['y']) for p in r if p['t']>=98}),1)

    def test_station_reversal(self):
        r=self.poses([(0,0),(500,0)],[(0,1,0)],[(0,140,0,10,90),(1,150,0,0,90),
                     (2,150,0,0,0),(3,150,0,0,0),(4,140,0,10,270),(5,130,0,10,270)])
        self.assertEqual(r[-1]['heading'],32);self.assertLess(r[-1]['x'],r[40]['x']);self.assertEqual(r[-1]['edge'],0)

    def test_train_window_bias_and_walk_away(self):
        track=[(0,0),(1500,0)];rail=[(0,1,0)]
        def run(ys,courses=None):
            return self.poses(track,rail,[(t,100+20*t,y,20,(courses or [90]*len(ys))[t]) for t,y in enumerate(ys)])
        kept=run([0,44,74,90,35]);self.assertTrue(all(kept[t*10]['y']==0 for t in range(5)))
        cold=run([54,54,54]);self.assertEqual((cold[0]['state'],cold[10]['state']),(3,0))
        crossing=run([60,60,60],[0,0,0]);self.assertTrue(all(crossing[10*t]['state']==3 for t in range(3)))
        outlier=run([0,140,150,155]);self.assertEqual([outlier[10*t]['state'] for t in range(4)],[0,4,4,3])
        walk=self.poses(track,rail,[(t,150,55+t,1.3,0) for t in range(4)])
        self.assertTrue(all(walk[10*t]['edge']==-1 for t in range(4)))

    def test_itinerary_lock_and_real_branch(self):
        # Biased train-window fixes. Only a declared line qualifies for the long reach.
        nodes=[(0,0),(800,0),(1600,0),(800,650)]
        edges=[(0,1,0),(1,2,0),(1,3,0)]
        fixes=[(t,80+t*25,y,25,90) for t,y in enumerate([125,125,170,205,225,230])]
        known=self.poses(nodes,edges,fixes,route=[0,1,2]);blind=self.poses(nodes,edges,fixes)
        self.assertEqual(known[0]['state'],3);self.assertEqual({known[t*10]['y'] for t in range(1,6)},{0})
        self.assertTrue(all(blind[t*10]['edge']==-1 for t in range(6)))
        # A predicted itinerary fork stays on rail; genuine observations on a branch win.
        fixes=[(0,755,0,20,90),(1,775,0,20,90),(3,800,18,19,0),(4,800,40,22,0),(5,800,62,22,0)]
        r=self.poses(nodes,edges,fixes,route=[0,1,2])
        self.assertEqual((r[29]['edge'],r[29]['state']),(1,4))
        self.assertEqual((r[-1]['edge'],r[-1]['x']),(2,800))
        parallel=[(0,0),(1500,0),(0,800),(1500,800)]
        jump=[(t,150+20*t,y,20,90) for t,y in enumerate((0,0,800,0))]
        r=self.poses(parallel,[(0,1,0),(2,3,0)],jump,route=[0,1])
        self.assertEqual((r[20]['edge'],r[20]['state'],r[30]['edge']),(0,4,0))

    def test_biased_stop_then_leave_train(self):
        fixes=[(0,100,0,20,90),(1,120,90,20,90),(2,137,150,14,90),(3,146,153,4,90)]
        fixes.extend((t,147,153+t%3,0,0) for t in range(4,45))
        fixes.extend((t,147,158+1.4*(t-45),1.4,0) for t in range(45,50))
        r=self.poses([(0,0),(1500,0)],[(0,1,0)],fixes,route=[0,1])
        self.assertEqual({(r[10*t]['edge'],r[10*t]['y']) for t in range(1,45)},{(0,0)})
        self.assertEqual(len({r[10*t]['x'] for t in range(4,45)}),1)
        self.assertEqual(r[-1]['state'],3)  # a disembarking walker is free to leave the line

    def test_pointer_orientations(self):
        path=self.dir/'blank';path.write_bytes(bytes(64800))
        cmd=''.join(f'70 70 {i} 0\n' for i in range(64))
        data=subprocess.check_output([self.runner,'ink',path],input=cmd.encode())
        self.assertEqual(len(data),64*64800)
        self.assertEqual(len({data[i*64800:(i+1)*64800] for i in range(64)}),64)

    def test_restored_bytes(self):
        base=b'\x69\x96'*(64800//2);path=self.dir/'base';path.write_bytes(base)
        def ink(commands):return subprocess.check_output([self.runner,'ink',path],input=commands)
        first=b'9 498 0 0\n';second=b'40 482 7 1\n';data=ink(first+second)
        self.assertNotEqual(data[:64800],base);self.assertEqual(data[64800:],ink(second))
        self.assertEqual(data[504*120:64800],base[504*120:])

    def test_label_bounds(self):
        try:from render import Renderer,intersects
        except ImportError:self.skipTest('preview dependencies are optional')
        a=pack.Atlas(PILOT);r=Renderer(a)
        self.assertNotEqual(r.small.mask('ü').tobytes(),r.small.mask('?').tobytes())
        for name,x,y in a.meta['via']:
            _,rects=r.page(x,y,4)
            self.assertTrue(all(0<=l<rr<960 and 0<=t<b<504 for l,t,rr,b in rects),name)
            self.assertFalse(any(intersects(a,b) for i,a in enumerate(rects) for b in rects[i+1:]),name)
        empty,rects=r.page(200000,230000,4)
        self.assertFalse(rects); self.assertEqual(empty.crop((0,0,960,504)).getextrema(),(255,255))


if __name__=='__main__':unittest.main()
