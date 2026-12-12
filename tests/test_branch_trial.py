# SPDX-License-Identifier: GPL-3.0-only
import os
from pathlib import Path
from types import SimpleNamespace
import unittest

from test_flight_report import row, rf
from branch_trial import (ROOT, Leg, RailPath, batches, candidate, comparison, field_lines,
                          lateral, network, options, search, select, stretch, timing,
                          consensus, contrasts, offset_trial, SURFACE, TUNNEL)


class BranchTrial(unittest.TestCase):
    def setUp(self):
        self.leg = Leg(RailPath('test',[(0,0,0),(4000,0,4000)]),3500,500,1000,150)

    def test_reverse_clipping_and_clock(self):
        self.assertEqual(stretch(self.leg),[(3500,0),(500,0)])
        self.assertEqual(lateral((3600,0),stretch(self.leg)),100)
        p = candidate('second',[(3500,0),(3500,0),(2000,0),(500,0)],self.leg)
        self.assertEqual(stretch(p),[(3500,0),(2000,0),(500,0)])
        self.assertEqual((timing(p,{}).time(1500),p.duration,p.utc),(75,150,1000))

    def test_incoming_edge_matters(self):
        # The cheap approach through 1 would reverse at 3. The route through 2 can continue.
        graph = SimpleNamespace(pos=[(0,-2),(0,0),(4,-2),(4,0),(1,0)],
                                adj=[[(1,2),(2,4)],[(3,4)],[(3,2)],[(4,3)],[]])
        chosen = search(graph,{((0,-2),(0,0)):160},{0:0},{4:0})
        self.assertEqual(chosen,[graph.pos[n] for n in (0,2,3,4)])
        self.assertFalse(search(graph,{}, {1:0},{4:0}))

    def test_propose_detour_without_a_fix(self):
        graph = SimpleNamespace(pos=[(0,0),(2,0),(2,1),(4,0)],adj=[[(1,2),(2,2.25)],[(3,2)],[(3,2.25)],[]])
        self.assertEqual(search(graph,{}, {0:0},{3:0})[1],(2,0))
        self.assertEqual(search(graph,{}, {0:0},{3:0},lambda p:p[1]==0)[1],(2,1))
        self.assertEqual(search(graph,{((0,0),(2,1)):160}, {0:0},{3:0})[1],(2,1))

    def test_ignore_predictor_and_split_on_boundaries(self):
        def fix(t):
            return row(1,t*1000,utc=1000+t,x_m=3500-20*t,y_m=205,measured_dmps=200)
        buf = fix(0)+row(2,10000,utc=1010,x_m=0,y_m=0)+fix(30)+fix(60)+fix(90)+fix(120)+fix(150)
        def run(blob):
            groups = list(batches(blob,self.leg,0,0))
            return comparison(self.leg,timing(self.leg,{}),groups)
        stats = run(buf)
        self.assertEqual(stats['within_300m'],6)
        self.assertEqual(stats['median_lateral_m'],205)
        self.assertEqual(stats['uniform']['median_position_m'],205)
        self.assertEqual(stats['profile']['median_speed_mps'],0)
        self.assertEqual(stats['profile']['motion_30s'],dict(pairs=5,median_error_m=0))
        self.assertEqual(stats['profile']['motion_120s']['pairs'],1)
        for boundary in (bytes(80),row(5,61000),row(3,61000),row(12,61000),row(13,61000)):
            stats = run(buf[:320]+boundary+buf[320:])
            self.assertEqual(stats['profile']['motion_120s']['pairs'],0)
        self.assertIsNone(run(row(2,10))['median_lateral_m'])

    @unittest.skipUnless('BRANCH_CACHE' in os.environ, 'set BRANCH_CACHE to the local field map build')
    def test_alternate_corridor_from_actual_graph(self):
        from corridor import xy
        line = next(p for p in field_lines(ROOT/'travel.bin',ROOT/'swiss.bin') if p.path.title=='Rigi')
        leg = select(line,20261211,'IC21 684','Arth-Goldau','Luzern')
        graph,rates = network(Path(os.environ['BRANCH_CACHE']),False)
        paths = list(options(graph,rates,leg))
        self.assertIs(paths[0],leg)
        # Query the sites only after the search. Either route can be a valid passenger railway.
        via = [xy(8.4354,47.0824),xy(8.431,47.142)]
        hits = [tuple(lateral(site,stretch(p))<400 for site in via) for p in paths]
        self.assertIn((True,False),hits)
        self.assertIn((False,True),hits)
        for p in paths:
            clock = timing(p,rates)
            self.assertEqual((clock.time(p.start),clock.time(p.end)),(0,leg.duration))

    def test_freeze_offset_before_scoring_later_fixes(self):
        points = stretch(self.leg)
        start = [(t,(3500-20*t,205),20) for t in range(0,37,3)]
        later = [(65,(2200,200),20),(70,(2100,230),20),(75,(2000,0),20)]
        a = offset_trial(points,[start,later])
        self.assertEqual((a['training_fixes'],a['later_fixes'],a['magnitude_m']),(13,3,205))
        self.assertEqual((a['worse'],a['translated_median_m'],a['translated_under_50m']),(1,25,2))
        # Change only the returns. The learnt value must stay frozen even for a return on the track.
        b = offset_trial(points,[start,[(250,(1000,0),0),(700,(500,400),5)]])
        self.assertEqual((b['later_fixes'],b['magnitude_m'],b['worse']),(1,205,1))
        self.assertEqual(offset_trial(points,[start[:3]])['status'],'insufficient motion')
        self.assertEqual(offset_trial(points,[start])['status'],'awaiting later fixes')
        self.assertEqual(offset_trial([(500,1000),(3500,1000)],[start])['status'],'outside search')
        self.assertEqual(offset_trial(points,[start+[(39,(2800,0),20)]])['status'],'small or inconsistent offset')

    def test_require_both_clocks_and_both_paths(self):
        points = [(3500,0),(2500,0),(1500,0),(500,0)]
        p = candidate('second',points,self.leg)
        # Reverse orientation of each geometry key. The bore lies at 50..100 s on the uniform clock.
        edges = {(b,a):k for a,b,k in zip(points,points[1:],(SURFACE,TUNNEL,SURFACE))}
        q = SimpleNamespace(time=lambda x:{0:0,1000:60,2000:110,3000:150}[x])
        spans = consensus(p,q,edges)
        self.assertIn((60,100,TUNNEL),spans)
        paths = dict(tube=spans,coast=[(0,150,SURFACE)],gap=[(0,150,'unknown')])
        buf = (row(1,1,utc=1069)+row(1,2,utc=1070)+rf(3,'strong',utc=1080,receiver_tod_ms=0xffffffff)+
               row(2,4,utc=1085,quality=0,systems=3,listed=5,signals=1,good_signals=0,receiver_tod_ms=256)+
               row(1,5,utc=1090))
        self.assertEqual(contrasts(paths,10,buf,0,1000),[
            dict(tunnel='tube',surface='coast',windows=[
                dict(begin_s=70,end_s=90,evidence=dict(fixes=1,strong=1,weak=1,gp_zero=1))])])
        self.assertFalse(contrasts(paths,20,buf,0,1000))
        self.assertFalse(contrasts(paths,10,buf,0,2000)[0]['windows'][0]['evidence'])

    def test_same_calls_and_real_schedule(self):
        lines = field_lines(ROOT/'travel.bin',ROOT/'swiss.bin')
        line = next(p for p in lines if p.path.title=='Rigi')
        leg = select(line,20261211,'IC21 684','Arth-Goldau','Luzern')
        self.assertEqual(leg.duration,1560)
        self.assertGreater(leg.start,leg.end)
        with self.assertRaises(ValueError):
            select(line,20261211,'IC21 684','Luzern','Arth-Goldau')
        with self.assertRaises(ValueError):
            select(line,20350101,'IC21 684','Arth-Goldau','Luzern')


if __name__ == '__main__':
    unittest.main()
