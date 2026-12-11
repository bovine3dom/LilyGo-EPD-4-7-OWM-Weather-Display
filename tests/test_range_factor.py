# SPDX-License-Identifier: GPL-3.0-only
from copy import deepcopy
from math import dist
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from range_factor import geometric, update

STATES=[dict(ecef_m=(6378137.,y,z),prior=p) for y,z,p in ((0,500,.5),(0,-500,.2),(2500,0,.3))]
SV=[(21000000.,14000000.,0.),(22000000.,-14000000.,0.),(21600000.,5000000.,14000000.)]
def epoch(n=2,bias=500000.,frame='as-reported'):
    rows=[]
    for i,xyz in enumerate(SV[:n],1):
        clk=i*1260.;trop=i*3.;iono=11-i
        geom=dict(system=0,sv=i,ecef_m=xyz,clock_m=clk,trop_m=trop,iono_m=iono)
        pr=geometric(STATES[0]['ecef_m'],xyz,frame)+bias-clk+trop+iono
        rows.append(dict(sv=i,source='exact',geometry=geom,observation=dict(system=0,sv=i,tracking=1,pseudorange_m=pr)))
    return dict(matched_gps=rows,reference=dict(source='test-label',position=8000))

def apply(e,states=STATES,frame='as-reported'):
    return update(states,e,sigma_m=80,max_odds=4,frame=frame)

class Factor(unittest.TestCase):
    def test_two_solutions_and_prior(self):
        r=apply(epoch());p=r['posterior'];self.assertEqual(r['status'],'scored')
        self.assertAlmostEqual(r['rms_m'][0],0);self.assertEqual(r['rms_m'][0],r['rms_m'][1])
        self.assertAlmostEqual(p[0]/p[1],.5/.2);self.assertAlmostEqual((p[0]/.5)/(p[2]/.3),4)
        other=deepcopy(STATES);other[1]['prior']=.95
        self.assertGreater(apply(epoch(),other)['posterior'][1],apply(epoch(),other)['posterior'][0])
        self.assertEqual(p,apply(epoch(bias=-20000.))['posterior'])

    def test_geometry_and_single_use_of_measurements(self):
        e=epoch(3,frame='transmit-ecef');a=apply(e,frame='transmit-ecef')
        self.assertAlmostEqual(a['rms_m'][0],0);self.assertGreater(a['rms_m'][1],100)
        self.assertGreater(abs(geometric(STATES[0]['ecef_m'],SV[0],'transmit-ecef')-dist(STATES[0]['ecef_m'],SV[0])),10)
        e['reference']=None;self.assertEqual(apply(e,frame='transmit-ecef'),a)
        e['matched_gps'].append(e['matched_gps'][0]);self.assertEqual(apply(e)['status'],'duplicate-satellite')

    def test_weak_or_incompatible_evidence(self):
        prior=[.5,.2,.3];self.assertEqual(apply(epoch(1))['posterior'],prior)
        e=epoch();e['matched_gps'][1]['geometry']['clock_m']=None;self.assertEqual(apply(e)['posterior'],prior)
        e=epoch();e['matched_gps'][0]['observation']['pseudorange_m']+=100000;self.assertEqual(apply(e)['posterior'],prior)
        s=deepcopy(STATES);s[2]['ecef_m']=None;self.assertEqual(apply(epoch(),s)['status'],'incomplete-track-geometry')
        with self.assertRaises(ValueError):update(STATES,e,sigma_m=0,max_odds=4,frame='as-reported')

if __name__=='__main__':unittest.main()
