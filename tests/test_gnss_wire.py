# SPDX-License-Identifier: GPL-3.0-only
import struct
import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/gnss_wire'))
import capture as c

def cas(g,m,p):
    body=struct.pack('<HBB',len(p),g,m)+p
    return b'\xba\xce'+body+struct.pack('<I',sum(a for a, in struct.iter_unpack('<I',body))&0xffffffff)
def wire(raw,phases,rev=b'1'):
    return c.MAGIC+rev+struct.pack('<'+'I'*(len(phases)+4),len(raw),0,0,0,*phases)+raw+c.END

class Wire(unittest.TestCase):
    def test_fragment_and_late(self):
        d=bytearray(16+64);struct.pack_into('<dhbBB',d,0,1234.5,2300,18,2,1)
        for k,r,sv,flags in [(0,22890001.75,18,1),(1,22812345.0,12,0)]:
            at=16+k*32;struct.pack_into('<d',d,at,r);d[at+21]=sv;d[at+30]=flags
        ack=cas(5,1,bytes([6,1,0,0]));bad=bytearray(cas(3,0x10,d));bad[-2]^=1;good=cas(3,0x10,d);raw=ack+bad+good
        # Place a command marker within a real packet. It must still be counted and decoded once.
        offsets=[0]*4+[len(ack),len(ack)+1,len(ack)+len(bad)+1]+[len(raw)]*2
        v=c.report(wire(raw,offsets));self.assertEqual(v['casic_bad_checksum'],1);self.assertEqual(v['ranges'][0],{'reported':2,'values':[dict(system=0,sv=18,metres=22890001.8)]});self.assertEqual(v['phases']['once-geometry']['03/10'],1)
        self.assertRaises(ValueError,c.report,wire(raw,offsets)[:-3])
    def test_channel_residual_is_not_a_pseudorange(self):
        channel=struct.pack('<IBBBB',4000,1,0,0,0)+struct.pack('<BBBBBbhf',0,1,0xc0,1,15,20,110,-83.07)
        raw=cas(1,0x20,channel);v=c.report(wire(raw,[len(raw)]*9))
        self.assertEqual(v['gps_controls'][0]['residuals'],[{'sv':1,'residual_m':-83.07}]);self.assertEqual(v['ranges'],[])
    def test_fast_yields_to_field_fix(self):
        rf=[(t,f'RF ms={1000*t} q=0 rmc=V usb=1') for t in range(10,76,5)]
        waiting=(60,'RXLAB stage=nav-pair dirty=0 usb=1');self.assertTrue(c.acquiring(sorted([*rf,waiting]),78))
        for extra in [(77,'RFEDGE q=1'),(77,'RXLAB stage=quiet dirty=1 usb=1'),(77,'RF ms=77000 q=1 rmc=A usb=1')]:
            self.assertFalse(c.acquiring(sorted([*rf,waiting,extra]),78))
        self.assertFalse(c.acquiring([*rf,waiting],120))
        batched=rf.copy();batched[6]=(batched[7][0],batched[6][1]);self.assertTrue(c.acquiring(sorted([*batched,waiting]),78))
    def test_fast_port_readback(self):
        def port(baud,mask=0x33,id=0):return cas(6,0,struct.pack('<BBHI',id,mask,0x8c0,baud))
        secondary=port(115200,7,1)
        def check(final,other=secondary):
            rows=[b'']*len(c.FAST)
            for k,v in [('initial-port',port(9600)+secondary),('fast-port',secondary+port(38400)),('final-port',other+final)]:rows[c.FAST.index(k)]=v
            return c.report(wire(b''.join(rows),[sum(map(len,rows[:j])) for j in range(1,len(rows))],b'3'))
        good=check(port(9600));self.assertTrue(good['fast_verified'] and good['port_restored']);self.assertFalse(check(port(9600,0x23))['port_restored']);self.assertFalse(check(port(9600),port(115200,3,1))['port_restored'])
    def test_rates_and_private_sentences(self):
        def table(gsv):return b''.join(cas(6,1,struct.pack('<BBH',a,b,k)) for a,b,k in [(3,16,0),(3,17,0),(1,32,0),(78,3,gsv)])
        def nmea(s):
            chk=0
            for b in s:chk^=b
            return b'$'+s+f'*{chk:02X}\r\n'.encode()
        rows=[nmea(b'GPTXT,01,01,02,SW=URANUS5,V5.3.0.0,UNIQUE_DEVICE_ID'),table(1)]+[b'']*15+[table(1),b''];assert len(rows)==len(c.QUIET)
        offs=[sum(map(len,rows[:j])) for j in range(1,len(rows))];data=wire(b''.join(rows),offs,b'2');v=c.report(data)
        self.assertEqual(v['software'],['URANUS5','V5.3.0.0']);self.assertTrue(v['rates_restored']);self.assertNotIn('UNIQUE',str(v));self.assertEqual(v['ranges'],[])
        rows[-2]=table(0);self.assertFalse(c.report(wire(b''.join(rows),offs,b'2'))['rates_restored'])
if __name__=='__main__':unittest.main()
