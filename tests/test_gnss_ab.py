# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import struct
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/field_atlas'))
from gnss_ab import measure,records,sequence,BUDGET
from gnss_arm_rf import levels

def gga(epoch,q=1):
    return f'GNSS baud=9600 rail=1 bytes=90 valid=9 bad=0 rmc=1 gga={epoch} fix=3 used=5 view=11 q={q} age_ms=200'
def log(qs):
    return [(1001,'POWER boot=12345678 reset=0 resumes=0 uptime_ms=1000')]+[(1000+5*(i+1),gga(i+1,q)) for i,q in enumerate(qs)]

class Stationary(unittest.TestCase):
    def test_metrics_same_fields(self):
        points=log([6,0,1,1,1,0,1,1]);points.insert(4,(1015.4,gga(3))) # same epoch twice
        v=measure(points,40);self.assertEqual(v['issues'],[]);self.assertEqual(v['first_measured_report_s'],15)
        self.assertEqual((v['longest_observed_lock_s'],v['reports'],v['measured_percent']),(10,8,62.5))
        v=measure(log([0]*60));self.assertFalse(v['issues']);self.assertIsNone(v['first_measured_report_s'])
        self.assertIn('missing boot clock',measure(points[1:],40)['issues'])
        self.assertIn('log gap',measure(points[:6],40)['issues'])
        self.assertIn('second boot',measure(log([1]*60)+[(1299,'POWER boot=deadbeef reset=0 resumes=0 uptime_ms=1000')])['issues'])
    def test_rf_window(self):
        def line(ms,fourth,groups='01'):return f'RF ms={ms} fourth={fourth} ge25=7 groups={groups} usb=1 light=0 frames={ms//1000}'
        points=[s for _,s in log([])]+['RFEDGE ms=900 q=6','RFEDGE ms=1700 q=1',line(5000,33),line(5000,33),
              line(10000,-1),line(15000,-1,'00'),line(20000,31),line(301000,45),'POWER boot=deadbeef reset=0 resumes=0 uptime_ms=0',line(900,40)]
        r=levels(enumerate(points),'12345678');self.assertEqual((r['reports'],r['with_satellite_report'],r['fewer_than_four'],r['median_fourth_dbhz']),(4,3,1,32))
        self.assertEqual((r['first_measured_edge_ms'],r['median_at_least_25_dbhz'],r['frames_first'],r['frames_last']),(1700,7,5,20))
        self.assertIsNone(levels(log([1]*60),'12345678'))
    def test_framed_laptop_log(self):
        with tempfile.TemporaryDirectory() as d:
            f=Path(d)/'serial.log'
            def record(t,p):return struct.pack('<QH',1000*t,len(p))+p
            f.write_bytes(b'LGS1'+record(1,b'old\n')+record(2,b'GN')+record(3,b'SS line\r\n')+record(4,b'p\n')[:-1])
            self.assertEqual(list(records(f,2,4)),[(3,'GNSS line')])
    def test_restore_and_deadline(self):
        writes=[];clock=[0]
        def obs(_): clock[0]+=305;return True
        def flash(arm):writes.append(arm);clock[0]+=61
        self.assertEqual(sequence(flash,obs,lambda:False,lambda:clock[0]),'complete')
        self.assertEqual(writes,['old1','current','old2','restore']);self.assertLess(clock[0],BUDGET)
        writes.clear();self.assertEqual(sequence(flash,lambda _:False,lambda:False,lambda:0),'stopped early');self.assertEqual(writes,['old1','restore'])
        writes.clear();sequence(flash,obs,lambda:len(writes)>=2,lambda:0);self.assertEqual(writes,['old1','current'])
        writes.clear();sequence(flash,lambda _:True,lambda:False,lambda:0 if not writes else BUDGET-5);self.assertEqual(writes,['old1','restore'])
        def failed(arm):writes.append(arm);raise RuntimeError('USB lost')
        writes.clear()
        with self.assertRaises(RuntimeError):sequence(failed,obs,lambda:False,lambda:0)
        self.assertEqual(writes,['old1'])

if __name__=='__main__':unittest.main()
