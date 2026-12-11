# SPDX-License-Identifier: GPL-3.0-only
"""Compare the packed device table with the host's independently clipped GTFS rows."""
import json
import os
from pathlib import Path
import struct
import unittest
import zlib

ROOT=Path(__file__).resolve().parents[1]
TABLE=ROOT/'examples/field-atlas/zurich-chur/rides/corridor.rdt'
CACHE=Path(os.environ.get('RIDEBOOK_CACHE',Path.home()/'.cache/lily-field-atlas/schedule'))


class DeviceTable(unittest.TestCase):
    def setUp(self):
        p=TABLE.read_bytes()
        magic,crc,self.first,self.until,_,nd,ns,nr,nc,nstr=struct.unpack_from('<4sIIIQ5H',p)
        self.assertEqual((magic,crc),(b'RDT1',zlib.crc32(p[8:])))
        off=34
        def rows(fmt,n):
            nonlocal off
            size=struct.calcsize(fmt)*n;data=list(struct.iter_unpack(fmt,p[off:off+size]));off+=size;return data
        self.days=rows('<II',nd);self.stops=rows('<IiiiH',ns);self.runs=rows('<IIHHB',nr);self.calls=rows('<BBHH',nc)
        self.strings=p[off:];self.assertEqual(len(self.strings),nstr)

    def label(self,off):
        return self.strings[off:self.strings.index(0,off)].decode('latin1')

    def test_device_sections(self):
        self.assertLess(self.first,self.until)
        self.assertEqual(len({s[0] for s in self.stops}),len(self.stops))
        self.assertTrue(all(self.label(s[-1]) for s in self.stops))
        for mask,start,at,label,n in self.runs:
            self.assertTrue(0<mask<1<<len(self.days) and 0<=start<=172800 and self.label(label))
            self.assertTrue(n>=2 and at+n<=len(self.calls))
            self.assertTrue(all(k<len(self.stops) and flag<=7 and a<=b for k,flag,a,b in self.calls[at:at+n]))

    @unittest.skipUnless(all((CACHE/y/'oracle.json').is_file() for y in ('2026','2027')),'build the dated Swiss extracts for the source comparison')
    def test_every_published_call_and_day(self):
        sources=[json.loads((CACHE/y/'oracle.json').read_text()) for y in ('2026','2027')]
        i=0;count=0
        for source in sources:
            lo,hi=source['meta']['feed_span']
            for r in source['runs']:
                expected={utc for bit,utc in enumerate(source['days']) if r['mask']&(1<<bit) and
                          any(utc==zero and lo<=str(day)<=hi for zero,day in self.days)}
                if not expected:continue
                mask,start,at,label,n=self.runs[i];i+=1
                self.assertEqual(self.label(label),' '.join(x for x in (r['line'],r['number']) if x))
                self.assertEqual({utc for j,(utc,day) in enumerate(self.days) if mask&(1<<j)},expected)
                calls=[[str(self.stops[k][0]),start+a,start+b,flag] for k,flag,a,b in self.calls[at:at+n]]
                self.assertEqual(calls,[[k,a,b,ap|((pk==1 and dr==1)<<1)|((pk in (2,3) or dr in (2,3))<<2)] for k,a,b,pk,dr,ap in r['calls']])
                count+=n
        self.assertEqual(i,len(self.runs));self.assertEqual(count,sum(len(r['calls']) for b in sources for r in b['runs']))
        print(f'{i} device runs and {count} calls agree with the source, including service days and passenger flags.')


if __name__=='__main__':unittest.main()
