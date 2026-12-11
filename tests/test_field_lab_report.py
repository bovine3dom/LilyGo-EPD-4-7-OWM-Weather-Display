# SPDX-License-Identifier: GPL-3.0-only
import json
from pathlib import Path
import struct
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/gnss_wire'))
from field_lab_report import LabReport,from_ride

class FieldReport(unittest.TestCase):
    def data(self,r,round,part,p,boot='f46b1389',take=None):
        for off in range(0,len(p),64):
            if take is None or take==off:r.line(7,f'RXLABDATA boot={boot} ms={round+10} round={round} part={part} n={len(p)} off={off} hex={p[off:off+64].hex()}')
    def tuple(self,r,ms,tick,offset=0,clock_tick=None,state=3):
        s=bytearray(72);struct.pack_into('<IB',s,0,tick,state);struct.pack_into('<ddd',s,24,2800000.1,1300000.,5473462.2)
        c=bytearray(64);struct.pack_into('<I',c,0,tick if clock_tick is None else clock_tick);c[31]=7
        g=struct.pack('<IBBBB',tick,2,0,0,0)+b''.join(struct.pack('<BBBBBbhf',i,i+1,0xc0,1,16,19,90,x) for i,x in enumerate((0.,-17.+offset)))
        self.data(r,ms,'sol',s);self.data(r,ms,'clock',c);self.data(r,ms,'gps',g)
    def test_exact_stale_and_changed(self):
        r=LabReport();r.line(0,'GNSS supply requested=1 observed=1 read_ok=1');r.line(0,'POWER boot=f46b1389 reset=0');r.line(0,'RFEDGE ms=900 q=0')
        self.tuple(r,1000,7000);self.tuple(r,2000,8000);self.tuple(r,3000,9000,3);self.tuple(r,4000,10000,clock_tick=11000)
        out=r.result();self.assertEqual(out['same_tick'],{'gps':3});self.assertEqual(out['solutions_by_nearby_gga'],{'gps:q0:sol3':3})
        self.assertEqual((out['comparable_residual_pairs'],out['changing_residual_pairs'],out['flagged_numeric_pseudoranges']),(2,1,0));self.assertEqual(out['malformed'],0)
        self.assertNotIn('5473462',json.dumps(out))
        r.line(8,'RXLABSAVE boot=01 ms=44000 complete=1 ctrl=3 ranges=0 valid_pr=0 geom=0 fixed=3/3,7/7,7/7');self.assertEqual(r.result()['saved_test']['fixed_over_seen'],'3/3,7/7,7/7')
    def test_unplugged_ride(self):
        from test_raw_gnss import chunks,row,rxm
        ctx=row(11,7000,boot=12,receiver_tod_ms=7000,quality=1);s=bytearray(72);s[4]=7;s[8]=5
        g=struct.pack('<IBBBB',4000,1,1,0,0)+struct.pack('<BBBBBbhf',0,1,0xc1,1,26,40,120,-6.)
        def packet(part,b,ms):
            d=bytearray(b);struct.pack_into('<I',d,0,4000);return chunks(part,d,ms=ms,tag=7000,boot=12)[:-80] # Field lab records original payloads without survey ACK rows.
        start=row(2,5000);blob=start+ctx+packet('sol',s,7010)+packet('clock',bytes(64),7020)+packet('gps',g,7040)
        out=from_ride(blob,1);self.assertEqual(out['solutions_by_nearby_gga'],{'gps:q1:sol7':1});self.assertEqual(out['max_orbit_channels'],1);self.assertEqual(out['raw_range_frames'],0)
        extra=chunks('ranges',rxm(True))[:-80];self.assertEqual(from_ride(blob+extra,len(blob)//80)['flagged_numeric_pseudoranges'],2)
        damaged=bytearray(blob);damaged[2*80+20]^=1;out=from_ride(damaged);self.assertEqual(out['same_tick'],{});self.assertEqual(out['fragment_checks']['damaged_slots'],1)
        with self.assertRaises(ValueError):from_ride(blob,1000)
    def test_unknown_reference_and_chunks(self):
        r=LabReport();self.tuple(r,1000,1000);self.tuple(r,3000,2000,state=2);self.data(r,4000,'sol',bytearray(72),take=0)
        p=bytearray(80);p[11]=2;p[46]=1;p[78]=1;struct.pack_into('<d',p,16,22200000.4);struct.pack_into('<d',p,48,float('nan'));self.data(r,4000,'ranges',p)
        self.data(r,4000,'sv-before',bytearray(16));out=r.result();self.assertEqual(out['incomplete_chunks'],1);self.assertEqual(out['flagged_numeric_pseudoranges'],1)
        self.assertEqual(out['geometry_frames'],1);self.assertEqual(out['comparable_residual_pairs'],0)
if __name__=='__main__':unittest.main()
