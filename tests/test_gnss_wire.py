# SPDX-License-Identifier: GPL-3.0-only
import io
import struct
import sys
import tempfile
import time
import zlib
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/gnss_wire'))
import capture as c
from stage_field_debug import embedded

def cas(g,m,p):
    body=struct.pack('<HBB',len(p),g,m)+p
    return b'\xba\xce'+body+struct.pack('<I',sum(a for a, in struct.iter_unpack('<I',body))&0xffffffff)
def wire(raw,phases,rev=b'1'):
    return c.MAGIC+rev+struct.pack('<'+'I'*(len(phases)+4),len(raw),0,0,0,*phases)+raw+c.END

class Wire(unittest.TestCase):
    def test_annual_book_identity(self):
        annual=b'calendar '*500
        chunk=len(annual).to_bytes(4,'little')+zlib.compress(annual,9)
        image=b'ZYER'+chunk
        self.assertTrue(embedded(annual,'year',annual))
        self.assertTrue(embedded(image,'year',annual))
        self.assertFalse(embedded(image,'travel',annual))
        self.assertFalse(embedded(chunk,'year',annual))
        self.assertFalse(embedded(image,'year',annual+b'!'))
        self.assertFalse(embedded(image[:-1],'year',annual))
        self.assertFalse(embedded(image,'year',b''))

    def test_read_only_session_export(self):
        boot=0x8f996af5
        row=struct.pack('<II68x',0x31474c52,boot)
        row+=struct.pack('<I',zlib.crc32(row))
        header=struct.pack('<III',boot,1,len(row))
        def receive(folder,body):
            s=io.BytesIO(b'rom'+c.RIDE_MAGIC+body+bytes(12))
            return c.receive_rides(s,folder,time.monotonic()+1)
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            for bad in (header+row[:-1]+bytes([row[-1]^1]),struct.pack('<III',boot+1,1,80)+row,
                        struct.pack('<III',boot,2,80)+row,struct.pack('<III',0,0,4),b''):
                with self.assertRaises(ValueError):receive(root,bad)
            self.assertFalse(list(root.iterdir()))
            summary=receive(root,header+row)
            self.assertEqual(summary,{'sessions':{'8f996af5':{'segments':1,'rows':1}}})
            self.assertEqual((root/'8f996af5'/'00000001.RID').read_bytes(),row)
            with self.assertRaises(FileExistsError):receive(root,header+row)

    def test_long_ride(self):
        boot=0x96aabbcc
        row=struct.pack('<II68x',0x31474c52,boot)
        row+=struct.pack('<I',zlib.crc32(row))
        for parts in (8,9):
            data=c.RIDE_MAGIC+b''.join(struct.pack('<III',boot,i+1,80)+row for i in range(parts))+bytes(12)
            with tempfile.TemporaryDirectory() as d:
                def read():return c.receive_rides(io.BytesIO(data),Path(d),time.monotonic()+1)
                if parts==8:self.assertEqual(read()['sessions']['96aabbcc'],dict(segments=8,rows=8))
                else:self.assertRaises(ValueError,read)
                self.assertEqual(len(list(Path(d).glob('*/*.RID'))),8)

    def test_restart_window(self):
        def session(boot):
            row=struct.pack('<II68x',0x31474c52,boot)
            return struct.pack('<III',boot,1,80)+row+struct.pack('<I',zlib.crc32(row))
        for magic,n,ok in ((c.RIDE_MAGIC,3,False),(c.WINDOW_MAGIC,8,True),(c.WINDOW_MAGIC,9,False)):
            data=magic+b''.join(session(i+1) for i in range(n))+bytes(12)
            with tempfile.TemporaryDirectory() as d:
                def read():return c.receive_rides(io.BytesIO(data),Path(d),time.monotonic()+1)
                if ok:self.assertEqual(len(read()['sessions']),n)
                else:self.assertRaises(ValueError,read)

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
    def test_legacy_meas_keeps_all_channels_and_separates_epochs(self):
        def message(week,tow,*channels):
            p=bytearray(1040)
            struct.pack_into('<di3B',p,0,tow,week,2,3,4)
            for i,(sv,system,valid,pr) in enumerate(channels):
                struct.pack_into('<ddd5B3x',p,16+32*i,pr,-567.25,4.125,valid,29,sv,system,i)
            return p
        r=21995207.0
        data=message(2300,40.5,(2,0,9,r),(6,0,10,r+15),(13,0,3,r),(14,0,5,r),
                     (15,0,8,r),(20,0,9,float('nan')),(22,2,9,r),(23,1,10,r))
        self.assertRaises(ValueError,c.legacy_meas,data[:-1])
        item=c.legacy_meas(data)
        self.assertEqual((item['week'],item['tow_s'],len(item['channels'])),(2300,40.5,32))
        self.assertEqual(item['available'],dict(gps=3,bds=2,glo=4))
        self.assertEqual(item['channels'][3],dict(pr_m=r,rate_mps=-567.25,tdcp_cycles=4.125,
                                                  valid=5,cn=29,sv=14,system=0,channel=3))
        one=c.legacy_summary([data])
        self.assertEqual(one['numeric_by_system'],{0:2,1:1,2:1})
        self.assertEqual(one['validity'],{0:24,3:1,5:1,8:1,9:3,10:2})
        other=[message(2300,41,(1,0,9,r),(3,2,9,r)),message(2300,41,(2,0,9,r)),
               message(2300,42,(3,0,9,r),(3,0,9,r)),message(2300,43,(4,0,9,r),(5,0,5,r)),
               message(2300,float('nan'),(6,0,9,r),(7,0,9,r))]
        raw=b''.join(cas(7,0,p) for p in [data,data,*other,bytes(16)])
        raw+=cas(7,1,data)+cas(3,0,data)
        corrupt=bytearray(cas(7,0,data));corrupt[40]^=1
        report=c.report(wire(raw+corrupt,[0]*6+[123]+[len(raw)]*(len(c.LEGACY)-8),b'4'))
        result=report['legacy_meas']
        self.assertEqual((result['frames'],result['decoded'],result['distinct_epochs'],
                          result['two_gps_epochs']),(8,7,4,1))
        self.assertEqual(report['casic_bad_checksum'],1)
        self.assertEqual(report['ranges'],[])
        self.assertNotIn(str(int(r)),str(result))
        self.assertFalse(report['legacy_ready'])

    def test_legacy_controls_and_recovery(self):
        def ports(baud):
            return cas(6,0,struct.pack('<BBHI',0,255,2240,baud))+cas(6,0,struct.pack('<BBHI',1,7,2240,115200))
        def table(rate,ack=True):
            rows=[(7,0,rate),(1,32,0),(3,16,0),(3,17,0),(78,3,1)]+[(8,i,0) for i in range(33)]
            return b''.join(cas(6,1,struct.pack('<BBH',*r)) for r in rows)+(cas(5,1,bytes([6,1,0,0])) if ack else b'')
        def check(**changes):
            rows={'initial-port':ports(9600),'fast-port':ports(38400),'final-port':ports(9600),
                  'initial-table':table(0),'meas-table':table(4),'final-table':table(0),
                  'poll-meas':cas(5,0,bytes([7,0,0,0]))}
            rows.update(changes)
            chunks=[rows.get(k,b'') for k in c.LEGACY]
            return c.report(wire(b''.join(chunks),[sum(map(len,chunks[:i])) for i in range(1,len(chunks))],b'4'))
        v=check()
        self.assertTrue(v['legacy_ready'] and v['periodic_verified'] and v['rates_restored'] and v['port_restored'])
        self.assertEqual(v['phases']['poll-meas']['05/00 for 07/00'],1)
        self.assertEqual(v['legacy_meas']['frames'],0)
        self.assertFalse(check(**{'initial-table':table(1)})['legacy_ready'])
        self.assertFalse(check(**{'meas-table':table(4,False)})['periodic_verified'])
        self.assertFalse(check(**{'meas-table':table(0)})['periodic_verified'])
        self.assertFalse(check(**{'final-table':table(4)})['rates_restored'])
        self.assertFalse(check(**{'final-port':ports(38400)})['port_restored'])

    def test_full_transport_and_separate_rate_windows(self):
        def ports(baud):
            return cas(6,0,struct.pack('<BBHI',1,7,2240,115200))+cas(6,0,struct.pack('<BBHI',0,255,2240,baud))
        def table(legacy=0,ranges=0):
            rows=[(7,0,legacy),(1,32,0),(3,16,ranges),(3,17,0),(78,3,1)]+[(8,i,0) for i in range(33)]
            return b''.join(cas(6,1,struct.pack('<BBH',*r)) for r in rows)+cas(5,1,bytes([6,1,0,0]))
        payload=bytearray(1040);payload[11]=32
        payload[46]=1;payload[78]=4
        def check(**changes):
            rows={'initial-port':ports(9600),'fast-port':ports(115200),'final-port':ports(9600),
                  'initial-table':table(),'meas-table':table(1),'between-table':table(),
                  'ranges-table':table(0,1),'final-table':table(),
                  'periodic-meas':cas(7,0,bytes(1040))*60,'periodic-ranges':cas(3,16,payload),
                  'fast-sol-control':cas(9,8,bytes(4096))}
            rows.update(changes)
            chunks=[rows.get(k,b'') for k in c.FULL]
            offsets=[sum(map(len,chunks[:i])) for i in range(1,len(chunks))]
            return c.report(wire(b''.join(chunks),offsets+[0,0,0,0],b'5'))
        v=check()
        self.assertTrue(all(v[k] for k in ('fast_verified','legacy_ready','periodic_verified',
                                           'between_verified','ranges_verified','port_restored','rates_restored')))
        self.assertGreater(v['fast_bytes'],65536)
        self.assertEqual((v['fast_unclassified'],v['valid_lengths']['09/08:4096']),(0,1))
        self.assertEqual(v['legacy_meas']['frames'],60)
        self.assertEqual(v['range_flags'],{1:1,4:1,0:30})
        self.assertEqual(v['ranges'],[{'reported':32,'values':[]}])
        self.assertFalse(check(**{'between-table':table(1)})['ranges_verified'])
        self.assertFalse(check(**{'fast-port':ports(38400)})['fast_verified'])
        v=check(**{'periodic-meas':cas(7,0,bytes(1040))[:-7]})
        self.assertEqual(v['candidate_lengths']['07/00:1040'],1)
        self.assertGreater(v['fast_unclassified'],0)
        self.assertFalse(v['legacy_meas']['frames'])

    def test_alias_needs_recent_local_solution(self):
        rf=[(t,f'RF ms={1000*t} q=1 used=7 rmc=A usb=1') for t in (40,45,50,55)]
        self.assertTrue(c.measured(rf,58))
        self.assertFalse(c.measured(rf,65))
        for line in ('RF q=0 used=0 rmc=V usb=1','RF q=6 used=7 rmc=A usb=1',
                     'RF q=1 used=6 rmc=A usb=0','PHONE radio on','RFEDGE q=0'):
            self.assertFalse(c.measured(rf+[(57,line)],58))
        self.assertFalse(c.measured([(55,'PHONE reply accepted=1')],58))

    def test_unlisted_measurement_id(self):
        def port(baud):
            return cas(6,0,struct.pack('<BBHI',0,255,2240,baud))
        ack=cas(5,1,bytes([6,1,0,0]))
        def table(status=0):
            rows=[(7,0,0),(1,32,0),(3,16,0),(3,17,0),(78,3,1),(1,0,status)]+[(8,i,0) for i in range(32)]
            return b''.join(cas(6,1,struct.pack('<BBH',*r)) for r in rows)+ack
        status=lambda t:cas(1,0,struct.pack('<I76x',t))
        def check(**changes):
            rows={'initial-port':port(9600),'fast-port':port(115200),'final-port':port(9600),
                  'initial-table':table(),'status-table':table(1),'between-table':table(),
                  'periodic-status':ack+status(10)+status(1010),'once-alias':ack,
                  'periodic-alias':ack,'alias-table':table(),'final-table':table()}
            rows.update(changes)
            chunks=[rows.get(k,b'') for k in c.ALIAS]
            self.assertEqual(len(chunks),28)
            offsets=[sum(map(len,chunks[:i])) for i in range(1,len(chunks))]
            return c.report(wire(b''.join(chunks),offsets+[0]*4,b'6'))
        v=check()
        self.assertTrue(v['status_verified'] and v['rates_restored'] and v['between_verified'])
        self.assertEqual(v['status_epochs'],2)
        self.assertIsNone(v['alias_rate'])
        self.assertEqual(v['alias_candidates'],[])
        for frames in (ack,ack+status(10)*2,ack+status(10)+status(11)[:-1]):
            self.assertFalse(check(**{'periodic-status':frames})['status_verified'])
        p=bytearray(80);p[11]=2
        for i,flag in enumerate([1,2]):
            struct.pack_into('<d',p,16+i*32,21000000+i)
            p[37+i*32]=i+1;p[46+i*32]=flag
        v=check(**{'periodic-alias':cas(3,0,p)+cas(3,0,bytes(12))+cas(3,16,p)})
        self.assertEqual(v['candidate_lengths']['03/00:12'],1)
        self.assertEqual(v['alias_flags'],{1:1,2:1})
        self.assertEqual(v['alias_candidates'],[dict(reported=2,values=[dict(system=0,sv=1,metres=21000000)])])
        self.assertEqual(v['ranges'],v['alias_candidates'])
        self.assertEqual(v['late_frames'],0)
        late=check(**{'fast-sol-control':cas(3,0,p)})
        self.assertTrue(late['rates_restored'])
        self.assertEqual(late['late_frames'],1)
        self.assertFalse(check(**{'final-table':table(1)})['rates_restored'])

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
