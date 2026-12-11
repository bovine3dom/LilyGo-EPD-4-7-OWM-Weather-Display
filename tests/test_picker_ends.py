#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check GTFS source boundaries, calendar conflicts, and scheduled times after midnight."""
from pathlib import Path
import sys
import unittest
from types import SimpleNamespace
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from gtfs_ends import observe, ends
from picker_ends import agree, normalized, Run, Encoder, HEAD, INDEX, SPAN, FLAG, UNKNOWN


class ServiceEndpointTests(unittest.TestCase):
    def test_scrambled_boundary_calls(self):
        limits = {}; names = {'A':'Outside North','B':'Inside','C':'Outside South'}
        for seq,stop,a,d in [(81,'C','25:02:09','25:04:00'),(54,'B','24:12:07','24:13:59'),(4,'A','22:57:04','23:03:11')]:
            observe(limits,'train',seq,stop,a,d)
        self.assertEqual(normalized(ends(limits['train'], names)),((b'Outside North',23*60+3),(b'Outside South',25*60+2)))
        # A supplied arrival at the origin cannot fill a missing initial departure.
        limits = {}; observe(limits,'train',1,'A','08:00:00',''); observe(limits,'train',2,'B','08:05:00','08:07:00')
        self.assertEqual(ends(limits['train'],names),[None,['Inside',29100]])

    def test_identical_sections_and_date_variants(self):
        run = Run('IR 5',((1,23*3600,23*3600+40,0),(2,25*3600,25*3600+120,0)),7,(b'Near A',b'Near B'))
        start = (b'Origin',21*60+51); a = (start,(b'End A',25*60+33)); b = (start,(b'End B',26*60+10))
        # Two trains share the same local calls on the third day. Only the common origin is certain.
        run.source = {a:5,b:6}; self.assertEqual(agree([a,b]),(start,None))
        enc = Encoder(); enc.add(SimpleNamespace(crc=1234,title='Test',runs=[run],dates=[20261211,20261212,20261213]))
        raw=enc.encode();self.assertEqual(HEAD.unpack_from(raw)[:5],(b'SEN1',1,1,4,3))
        self.assertEqual(INDEX.unpack_from(raw,HEAD.size),(1234,0,1)); self.assertEqual(enc.refs,[FLAG]);
        self.assertEqual([s[:2] for s in enc.spans],[(d,d) for d in (20261211,20261212,20261213)])
        pairs = list(enc.pairs); self.assertEqual([pairs[s[2]&~FLAG][1::2] for s in enc.spans],[(69,33),(69,70),(69,0)])
        self.assertEqual(pairs[enc.spans[2][2]&~FLAG][2],UNKNOWN); self.assertTrue(enc.spans[-1][-1]&FLAG)
        offset=HEAD.size+INDEX.size+2+8*len(pairs);self.assertEqual(SPAN.unpack_from(raw,offset+20),enc.spans[-1])

    def test_local_and_missing(self):
        r = Run('IR 5',((1,3600,3720,0),(2,8100,9000,0)),1,(b'A',b'B'))
        enc = Encoder(); ix=enc.pair(((b'A',62),(b'B',135)),r)
        self.assertEqual(list(enc.pairs)[ix],(0,0,0,0))  # Use departure at A and arrival at B.
        self.assertEqual(enc.pair((None,None),r),0)
        ix=enc.pair(((b'A',63),(b'B',135)),r); self.assertEqual(list(enc.pairs)[ix],(UNKNOWN,0,0,0))


if __name__ == '__main__': unittest.main()
