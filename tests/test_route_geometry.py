# SPDX-License-Identifier: GPL-3.0-only
from bisect import bisect_left
from contextlib import redirect_stdout
from datetime import date
import io
import json
import math
import struct
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_planet_rail import ROOT,ED,write
from planet_rail import build as cut
from nearby_extract import box_e5,extract
from nearby_pack import build as pack_stations
import route_anchors
import route_catalog
import route_pack
import route_fill
from route_speeds import match, SPEED
from rail_spool import EDGE

def feed(src):
    src.mkdir()
    write(src,'agency.txt','agency_id agency_timezone',[(1,'Etc/UTC')])
    write(src,'routes.txt','route_id agency_id route_type route_short_name',[(1,1,2,'R')])
    write(src,'calendar.txt','service_id monday tuesday wednesday thursday friday saturday sunday start_date end_date',
          [(1,1,1,1,1,1,1,1,20261201,20261231)])
    stations={1:(47,8),2:(47.002,8.003),3:(47,7.997),4:(47.02,8),5:(0,179.999),6:(0,-179.999),7:(47,8.00260),
              8:(47.04,8),9:(47.04,8.03),10:(47.04045,8.06),11:(47.065,8.03),12:(47.015,8.03)}
    write(src,'stops.txt','stop_id stop_name stop_lat stop_lon location_type parent_station',[(n,f'S{n}',*p,0,'') for n,p in stations.items()])
    curves={'loop':[(0,47,8),(200,47.002,8),(400,*stations[2]),(600,47,8.003),(800,47,8)],
            'west':[(0,47,8),(360,*stations[3])],'sparse':[(0,47,8),(2000,*stations[3])],
            'date':[(0,*stations[5]),(300,*stations[6])],
            'zig':[(i*100,47+(i%2)*.001,8+i*.00001) for i in range(261)]}
    write(src,'shapes.txt','shape_id shape_pt_lat shape_pt_lon shape_pt_sequence shape_dist_traveled',
          [(s,y,x,j,d) for s,pts in curves.items() for j,(d,y,x) in enumerate(pts)])
    trips=[];calls=[]
    def add(t,s,items,offset=0):
        trips.append((1,1,t,t.partition('_')[0],t.partition('_')[0] if '_' in t else '',s))
        for i,(k,d) in enumerate(items):
            v=offset+5*i;tm=f'{25+v//60:02}:{v%60:02}:00'
            calls.append((t,tm,tm,k,i,0,0,d))
    add('100_0','loop',[(1,0),(2,400),(1,800)]);add('100_2','west',[(1,0),(3,360)],10)
    add('101','loop',[(1,0),(2,400),(1,800)])
    add('103','loop',[(1,0),(1,800)])
    add('200','sparse',[(1,0),(3,2000)]);add('201','west',[(4,0),(3,360)])
    add('202','loop',[(1,0),(2,400),(1,900)]) # Good leg, followed by an anchor beyond the last point
    add('210','zig',[(1,0),(7,26000)]);add('300','',[(1,''),(2,'')]);add('301','west',[(1,''),(3,360)])
    add('302','west',[(1,42),(3,40)])
    for train,end in [('303',10),('304',8),('305',11),('306',12)]:
        add(train,'',[(8,''),(9,''),(end,'')])
    add('600_0','',[(1,''),(5,'')]);add('600_1','date',[(5,0),(6,300)],5)
    write(src,'trips.txt','route_id service_id trip_id trip_short_name block_id shape_id',trips)
    write(src,'stop_times.txt','trip_id arrival_time departure_time stop_id stop_sequence pickup_type drop_off_type shape_dist_traveled',calls)

class RouteGeometry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp=tempfile.TemporaryDirectory();cls.addClassCleanup(temp.cleanup);d=cls.d=Path(temp.name)
        cls.encoder=d/'encode';cls.probe=d/'probe';cls.fault=d/'fault';cls.router=d/'router'
        for path,out in [('tools/ridebook/route_curves.cpp',cls.encoder),('tools/ridebook/route_probe.cpp',cls.probe),('tests/test_route_fault.cpp',cls.fault),('tools/ridebook/route_fill.cpp',cls.router),('tests/test_rail_router.cpp',d/'test-router')]:
            subprocess.run([os.environ.get('CXX','g++'),'-O2','-Wall','-Wextra','-Werror','-std=c++17',ROOT/path,'-o',out],check=True)
        feed(d/'src');cut(d/'src',d/'rail',ED,shapes=True)
        with redirect_stdout(io.StringIO()):extract(d/'rail',d/'region',box_e5((7.9,46.9,8.1,47.1)),ED)
        cls.st=d/'stations';pack_stations(d/'region',cls.st,date(2026,12,10),date(2026,12,12))
        route_catalog.build(d/'rail',d/'catalog',cls.encoder);cls.anchors=route_anchors.build(d/'rail',cls.st,d/'anchors')
        cls.file=d/'routes';cls.report=route_pack.build(d/'rail',d/'catalog',d/'anchors',cls.file);cls.sha=route_catalog.sha(cls.st)
    def lookup(self,v,i=0,*bp,part=0):
        return json.loads(subprocess.check_output([self.probe,self.st,self.file,ED,self.sha,str(v),str(part),str(i),*map(str,bp or (0,5000,10000))]))
    def test_join_loop_cache_and_midnight(self):
        for call,positions in enumerate([[(47,8),(47.002,8),(47.002,8.003)],[(47.002,8.003),(47,8.003),(47,8)],[(47,8),(47,7.9985),(47,7.997)]]):
            r=self.lookup(100,call,0,5000,5000,10000);self.assertEqual(r['status'],'ok')
            p=r['points'];self.assertEqual(p[2]['page_reads'],0)
            for rec,expect in zip([p[0],p[1],p[3]],positions):
                self.assertEqual((rec['lat_e6'],rec['lon_e6']),tuple(round(v*1e6) for v in expect))
            # The two intermediate calls reserve 30 s at the platform.
            running=270 if call<2 else 300
            self.assertEqual(p[1]['reference_service_s'],25*3600+300*call+running//2)
        for args in [(100,3,'outside leg'),(999,0,'unknown dated run'),(301,0,'missing shape or anchors'),(302,0,'missing shape or anchors')]:
            self.assertEqual(self.lookup(*args[:2])['status'],args[2])
        self.assertEqual(self.lookup(100,part=2)['status'],'unknown dated run')
        self.assertEqual(self.lookup(101)['points'],self.lookup(100)['points'])
        self.assertEqual(self.anchors['source_sections']['anchored'],9)
        self.assertLess(self.anchors['patterns'],self.anchors['source_sections']['anchored'])
    def test_uncertain_and_antimeridian(self):
        for v,i,flag in [(200,0,2),(201,0,1),(202,1,4)]:
            r=self.lookup(v,i);self.assertEqual((r['status'],r['flags'],r['points']),('uncertain path',flag,[]))
        self.assertEqual(self.lookup(202,0)['status'],'ok')
        self.assertEqual(self.lookup(600,0)['status'],'missing shape or anchors')
        r=self.lookup(600,1);self.assertEqual(r['status'],'ok')
        self.assertEqual(abs(r['points'][1]['lon_e6']),180000000)
    def test_measured_progress_and_ambiguity(self):
        def fix(v,*args):
            r=json.loads(subprocess.check_output([self.probe,self.st,self.file,ED,self.sha,str(v),'0','0','--fix',*map(str,args)]))
            return r['fixes'][0]
        self.assertEqual(fix(103,47000000,8000000,0,80000,50)['status'],'ambiguous')
        self.assertEqual(fix(103,47000000,8000000,0,10000,50)['progress_cm'],0)
        self.assertEqual(fix(210,47000000,8000000,0,2600000,50)['status'],'window too wide')
        a=fix(100,47002020,8000000,0,40000,40)
        self.assertEqual(a['status'],'ok');self.assertAlmostEqual(a['reference_service_s'],25*3600+135,delta=1)
        self.assertLess(a['lateral_m'],3)
    def test_rail_junctions(self):
        subprocess.run([self.d/'test-router'],check=True)

    def test_learn_route_prior(self):
        import numpy as np
        from route_holdout import fit_prior, route_loss
        a=np.array([[0,0,0],[10000,0,120000]])
        b=np.array([[0,0,0],[5000,3000,70000],[10000,0,140000]])
        x=route_loss(a,b,a)
        y=route_loss(a,b,b)
        self.assertAlmostEqual(x[0],0)
        self.assertAlmostEqual(x[1],x[2])
        self.assertGreater(x[1],0)
        np.testing.assert_allclose(x,y[[1,0,2]],atol=1e-8)
        # One vote per unordered station pair. Reverse runs can have a different path.
        rows=[np.r_[x,x[0]]]*3+[np.r_[y,y[0]]]
        result=fit_prior({(i,i+1):rows for i in range(90)})
        self.assertEqual(result['training_pairs']+result['test_pairs'],90)
        self.assertEqual(result['fitted_short_prior'],.75)
        scores=result['held_out_energy_m']
        self.assertLess(scores['fitted'],scores['default'])
        self.assertLess(scores['fitted'],scores['short_only'])
        self.assertNotIn('fitted_short_prior',fit_prior({(1,2):rows}))

    def test_route_missing_and_sparse(self):
        # A bend, a reverse traversal, and an isolated platform. Keep good publisher legs.
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);spool=d/'spool';spool.mkdir();work=d/'build';work.mkdir()
            rows=[(1,2,800000,4700000,800100,4700100,0),(2,3,800100,4700100,800300,4700200,0),
                  (1,4,800000,4700000,799700,4700000,8)]
            # Station 9: two levels and a third rail crossing the same XY.
            # The first train needs the farther track. The second reverses.
            # The third has two valid legs with a gap in the source graph.
            rows.extend([(8,9,800000,4704000,801200,4704000,0),
                         (9,10,801200,4704000,803000,4704000,8),
                         (9,11,801200,4704000,803000,4704045,0),
                         (11,12,803000,4704045,806000,4704045,0),
                         (13,14,803000,4704000,803000,4706500,0)])
            # A fourth can only reach the direct southbound train by
            # switching levels. The long loop is a legal but spurious join.
            rows.extend([(13,15,803000,4704000,803000,4701500,0),
                         (11,16,803000,4704045,804200,4703800,0),
                         (16,17,804200,4703800,804850,4702850,0),
                         (17,18,804850,4702850,804200,4701610,0),
                         (15,18,803000,4701500,804200,4701610,0)])
            edges=spool/'edges.bin';edges.write_bytes(b''.join(EDGE.pack(*r) for r in rows))
            h=route_catalog.sha(edges);bounds=[790000,4690000,810000,4710000]
            m=dict(format='osm-rail-spool-v1',missing_allowed=False,sha256=h,pairs=len(rows),
                   bbox_e5=bounds,source_sha256=h,rail_input_sha256=h,attribution='synthetic')
            (spool/'spool.json').write_text(json.dumps(m))
            track=d/'map';blob=bytearray(4096);blob[:4]=b'RLT1'
            struct.pack_into('<4i',blob,40,*bounds);blob[132:164]=bytes.fromhex(h);track.write_bytes(blob)
            speed=d/'speed';speed.write_bytes(b'RSP1'+bytes.fromhex(h)+SPEED.pack(80,90,1)*len(rows))
            report=route_fill.bake(self.st,self.file,track,spool,speed,self.router,work)
            self.assertEqual(report['qualified_source'],self.report['eligible_legs'])
            self.assertGreater(report['routed'],3)
            def result(v,i=0):
                return json.loads(subprocess.check_output([self.probe,self.st,work/'curves.rgp',ED,self.sha,
                                                           str(v),'0',str(i),'0','5000','10000']))
            for v,i in [(200,0),(300,0),(301,0),(302,0),(202,1)]:
                r=result(v,i)
                self.assertEqual(r['status'],'ok')
                self.assertTrue(r['inferred'])
            forward=result(200)
            self.assertTrue(report['with_speed'] and report['with_tunnel'])
            self.assertEqual(forward['spans'][-1][0],forward['length_cm'])
            self.assertEqual(result(202,1)['spans'][-1][1:], [90,1])
            self.assertEqual(result(202)['spans'],[[result(202)['length_cm'],0,0]])
            self.assertFalse(result(202)['inferred'])
            self.assertEqual(result(202)['points'],self.lookup(202)['points'])
            self.assertEqual(result(201)['status'],'uncertain path')
            self.assertEqual(result(600)['status'],'missing shape or anchors')
            self.assertEqual(result(202,1)['points'][0]['lat_e6'],47002000)
            self.assertEqual(result(202,1)['points'][-1]['lat_e6'],47000000)
            self.assertEqual(report['joined_legs'],2)
            self.assertEqual(report['window_breaks'],2)
            self.assertGreater(report['detour_cuts'],0)
            self.assertTrue(result(306,1)['starts_window'])
            self.assertLess(result(306,1)['length_cm'],300000)
            for train,y in [(303,47040450),(304,47040000)]:
                inbound,outbound=result(train),result(train,1)
                self.assertEqual(inbound['points'][-1]['lat_e6'],y)
                self.assertEqual(outbound['points'][0]['lat_e6'],y)
                self.assertFalse(outbound['starts_window'])
            self.assertEqual(result(303)['spans'][-1][2],1)
            self.assertEqual(result(304)['spans'][-1][2],2)
            self.assertTrue(result(305,1)['starts_window'])
            self.assertEqual(result(305,1)['status'],'ok')

            # Hide the publisher loop on the two repeated services.
            # Score it once, against both independent legs and one window.
            from route_holdout import sample, hide, compare_windows
            masked=sample(work,1,True)
            self.assertEqual(len(masked),1)
            blind=d/'blind'
            hide(work,blind,masked)
            n=max(site for _,_,site in struct.iter_unpack('<iiI',(work/'platforms').read_bytes()))+1
            out=json.loads(subprocess.check_output([self.router,edges,speed,str(n),str(len(rows))],cwd=blind))
            self.assertEqual(out['routed'],4)
            metrics=compare_windows(work,blind,masked)
            self.assertEqual((metrics['common'],metrics['connected']),(1,1))
            self.assertEqual(metrics['waypoints']['station_gaps'],0)

    def test_speed_join_respects_direction_and_clipping(self):
        from types import SimpleNamespace
        way=SimpleNamespace(tags={'railway':'rail','maxspeed:forward':'60 mph','maxspeed:backward':'30'},
                            nodes=[SimpleNamespace(ref=i) for i in [3,2,1]])
        edge=(1,2,0,0,0,0,0)
        self.assertEqual(list(match(iter([edge]),[way])),[(30,97,0)])
        with self.assertRaises(ValueError):
            list(match(iter([edge,edge]),[way]))

    def test_copy_deterministic_and_faults(self):
        d=self.d;r=route_pack.build(d/'rail',d/'catalog',d/'anchors',d/'copy')
        self.assertEqual(r['sha256'],self.report['sha256'])
        subprocess.run([self.fault,self.file,ED,self.sha],check=True)
    def test_input_integrity(self):
        d=self.d;p=d/'rail/trips.txt';before=p.read_bytes()
        try:
            p.write_bytes(before.replace(b'loop',b'west',1))
            with self.assertRaisesRegex(ValueError,'manifest'):route_anchors.build(d/'rail',self.st,d/'different')
            self.assertFalse((d/'different').exists())
        finally:p.write_bytes(before)
        with self.assertRaisesRegex(ValueError,'outside'):route_pack.build(d/'rail',d/'catalog',d/'anchors',d/'rail/stops.txt')
    def test_window_measures_and_bound(self):
        d=self.d;p=d/'wiggle';idx=d/'wi';blob=d/'wb';raw=[];cm=0
        for i in range(411):
            cm+=0 if not i else (1500 if i%7 else 5500)
            raw.append((47+0.0015*math.sin(i*.27),8+0.001*math.cos(i*.13),cm))
        write(d,p.name,'shape_id shape_pt_lat shape_pt_lon shape_pt_sequence shape_dist_traveled',[(1,y,x,i,s/100) for i,(y,x,s) in enumerate(raw)])
        def run(tol):return json.loads(subprocess.check_output([self.encoder,p,idx,blob,str(tol)]))
        stats=run(8);gold=blob.read_bytes();self.assertLess(stats['kept_points'],len(raw));self.assertGreater(stats['kept_points'],20)
        pts=list(route_catalog.POINT.iter_unpack(gold));ds=[r[2] for r in pts]
        for y,x,s in raw:
            j=max(1,bisect_left(ds,s));a,b=pts[j-1:j+1];t=(s-a[2])/(b[2]-a[2]);ey,ex=[round(v*1e6)-(a[k]+t*(b[k]-a[k])) for k,v in enumerate((y,x))]
            self.assertLessEqual(math.hypot(ey,ex)*.1117,8.00001)
        for a,b in zip(pts,pts[1:]):
            self.assertEqual(b[3],max(q[2]-p[2] for p,q in zip(raw,raw[1:]) if a[2]<q[2]<=b[2]))
        run(8);self.assertEqual(blob.read_bytes(),gold)
        self.assertGreaterEqual(run(1)['kept_points'],len(pts))
if __name__=='__main__':unittest.main()
