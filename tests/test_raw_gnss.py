# SPDX-License-Identifier: GPL-3.0-only
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from test_flight_report import row
from raw_gnss import GPS_EPOCH, WEEK, PARTS, WIDTH, epoch_data, parse, report

BOOT, ROUND, MS = 13, 51300, 64000
WEEK_NO,TOW,LEAP=2448,12345.,18
UTC=int(GPS_EPOCH+WEEK*WEEK_NO+TOW-LEAP)

def chunks(part, buf, ms=MS, boot=BOOT, tag=ROUND, ack=True, status=0):
    p=PARTS.index(part);out=b'';n=(len(buf)+WIDTH-1)//WIDTH
    for i in range(n):
        data=buf[i*WIDTH:(i+1)*WIDTH];record=bytearray(row(10,ms,boot=boot,utc=tag,flags=p,sigma_m=i,systems=n,listed=len(data),view=1))
        record[16:16+len(data)]=data;record[76:]=struct.pack('<I',zlib.crc32(record[:76]));out+=record
    return out+row(9,ms+5,boot=boot,station=tag,flags=p+int(ack)*128+(status<<4),age_ms=len(buf),sigma_m=1)


def rxm(ranges,svs=(3,8),tow=TOW,week=WEEK_NO,flags=1,pr=21_000_000.,shift=0.):
    stride=32 if ranges else 48
    out=bytearray(16+stride*len(svs));struct.pack_into('<dh',out,0,tow,week);out[11 if ranges else 10]=len(svs)
    if ranges:out[10]=LEAP;out[12]=flags
    for i,sv in enumerate(svs):
        system=0 if sv<40 else 2;at=16+i*stride
        if ranges:
            struct.pack_into('<ddfBBBBHB',out,at,pr+i,12345.,-1740.,system,sv,0,8,15732,33);out[at+30]=1
        else:struct.pack_into('<dddffffBBB',out,at,21_000_000.+sv*11000+shift,10_000_000.,13_000_000.,-300.25,-.01,2.1,4.2,sv,8,system)
    return out


def label(utc=UTC,ms=MS,boot=BOOT):return row(1,ms,boot=boot,utc=utc,receiver_tod_ms=utc%86400*1000,x_m=222,y_m=333,sigma_m=6)

def private(blob):
    f=io.StringIO();s=report(blob,f);return s,[json.loads(line) for line in f.getvalue().splitlines()]


class Raw(unittest.TestCase):
    def test_exact_epoch_and_reference(self):
        rs=rxm(True,(3,8,9,65));rs[16+64+30]=0
        pv=bytearray(80);pv[4]=1;struct.pack_into('<dd',pv,16,8.35,47.02)
        context=row(11,ROUND+200,boot=BOOT,receiver_tod_ms=ROUND,line=5,run=44,flags=33,candidates=2,spread_m=1200)
        blob=context+chunks('pv',pv,ms=MS-2500)+chunks('sv-before',rxm(False,(65,9,8,3)),ms=MS-100)+chunks('ranges',rs)+label()+chunks('sv-after',rxm(False,tow=TOW+1),ms=MS+1000)
        s,rounds=private(blob);self.assertEqual((s['rounds'],s['counts']['complete_packets'],s['counts']['with_two_exact_gps'],s['counts']['pair_with_reference']),(1,4,1,1))
        self.assertEqual(rounds[0]['context']['section'],5);e=rounds[0]['epoch'];self.assertEqual(e['reference']['source'],'receiver-nmea')
        self.assertEqual(e['utc'],UTC);self.assertEqual([x['sv'] for x in e['matched_gps']],[3,8]);self.assertEqual(e['matched_gps'][0]['observation']['doppler_hz'],-1740)
        self.assertEqual(rounds[0]['packets']['ranges'][0]['payload_hex'],rs.hex());self.assertNotIn('lon',json.dumps(s))

    def test_bracket_week_rollover_and_missing_geometry(self):
        def make(lo,hi,flags=1,offset=3000,after_tag=ROUND,pr=21e6):
            return (chunks('sv-before',rxm(False,(3,8,12),WEEK-1+lo,WEEK_NO-1),ms=MS-1000)+
                chunks('ranges',rxm(True,(3,8,12,65),0.,flags=flags,pr=pr))+
                chunks('sv-after',rxm(False,(3,8),hi,shift=offset),ms=MS+1000,tag=after_tag))
        s,rounds=private(make(0,1));m=rounds[0]['epoch']['matched_gps'];self.assertEqual([x['source'] for x in m],['bracket']*2)
        self.assertEqual(m[0]['geometry']['ecef_m'][0],21_000_000+3*11000+1500);self.assertEqual(m[0]['span_s'],2)
        for blob in (make(0,1,flags=3),make(0,11),make(0,1,offset=30000),make(0,1,after_tag=ROUND+1),make(0,1,pr=float('nan'))):
            _,rounds=private(blob);self.assertFalse(rounds[0]['epoch']['matched_gps'])
        # The unknown leap does not change the in-week range geometry but precludes the UTC label.
        s,rounds=private(make(0,1,flags=0)+label());self.assertIsNone(rounds[0]['epoch']['reference']);self.assertNotIn('utc',rounds[0]['epoch'])

    def test_reference_provenance(self):
        def sol(state,tow,source=0):
            d=bytearray(72);d[4]=state;d[6]=source;d[8]=9;struct.pack_into('<Hdddd',d,14,WEEK_NO,tow,6.36e6,0.,0.);return d
        rs=chunks('ranges',rxm(True));geom=chunks('sv-before',rxm(False,(3,3,8)))
        for st,tow,src in ((1,TOW,0),(7,TOW+1,0),(7,TOW,1)):
            _,r=private(rs+geom+chunks('sol',sol(st,tow,src))+label(boot=99)+label(utc=UTC-1));e=r[0]['epoch']
            self.assertIsNone(e['reference']);self.assertEqual([x['sv'] for x in e['matched_gps']],[8])
        _,r=private(rs+chunks('sol',sol(7,TOW)));self.assertEqual(r[0]['epoch']['reference']['source'],'receiver-sol')

    def test_fragments_ack_and_corruption(self):
        b=chunks('ranges',rxm(True));assert len(b)==240
        for bad in (b[:80]+b[160:],b[80:],b[:-80],b+b,b[:80]+bytes(80)+b[160:],chunks('ranges',rxm(True),ack=False),chunks('ranges',rxm(True),status=2)):
            s,rows=private(bad);self.assertTrue(all(r['epoch'] is None for r in rows));self.assertEqual(s['counts'].get('range_epochs',0),0)
        s,rows=private(chunks('ranges',bytes(20)));self.assertEqual(s['counts']['unknown_layouts'],1);self.assertIsNone(rows[0]['epoch'])
        mixed=b[:80]+chunks('ranges',rxm(True),boot=99)[80:];s,rows=private(mixed);self.assertEqual(s['counts']['incomplete_frames'],1)
        self.assertIn('orphan_fragments',s['counts']);self.assertEqual(private(b[:80])[0]['counts']['incomplete_frames'],1)
        with self.assertRaises(ValueError):parse(b[:-1])

    def test_private_export_and_legacy_log(self):
        self.assertEqual(report(row(2,2000)+row(9,2020,flags=129))['rounds'],0)
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);src=d/'capture.ride';dst=d/'capture.jsonl';src.write_bytes(chunks('ranges',rxm(True)))
            cmd=[sys.executable,str(Path(__file__).resolve().parents[1]/'tools/ridebook/raw_gnss.py'),str(src),'--private-jsonl',str(dst)]
            subprocess.run(cmd,check=True,capture_output=True);self.assertEqual(dst.stat().st_mode&0o777,0o600)
            self.assertNotEqual(subprocess.run(cmd,capture_output=True).returncode,0)

    @unittest.skipUnless(os.environ.get('RAW_GNSS_FIXTURE'),'supply the C++ receiver fixture')
    def test_firmware_writer(self):
        r,_,c=parse(Path(os.environ['RAW_GNSS_FIXTURE']).read_bytes());self.assertEqual(len(r),1);self.assertFalse(c['damaged_slots']);packets=next(iter(r.values())).packets
        self.assertEqual([packets[k][0]['bytes'] for k in ('sv-before','ranges','sv-after')],[1552,1040,1552]);self.assertEqual(len(packets['ranges'][0]['data']['satellites']),32)


if __name__=='__main__':unittest.main()
