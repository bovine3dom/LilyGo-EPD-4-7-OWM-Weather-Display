# SPDX-License-Identifier: GPL-3.0-only
from contextlib import redirect_stdout
from datetime import date
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from test_station_card import fixture, ED
from nearby_extract import box_e5, extract
from nearby_pack import build, Postings


class Spill(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        feed = self.root/'src'
        fixture(feed)
        self.region = self.root/'region'
        with redirect_stdout(io.StringIO()):
            extract(feed,self.region,box_e5([7.9999,46.99,8.07,47.05]),ED)
        self.scratch = self.root/'scratch'

    def test_external_merge_matches_every_page(self):
        for day in (date(2026,12,10),date(2042,3,5),date(2030,7,1)):
            a = self.root/'memory.rns2'; b = self.root/'disk.rns2'
            old = build(self.region,a,day,day,writer='memory')
            new = build(self.region,b,day,day,writer='disk',sort_rows=3,scratch=self.scratch)
            self.assertEqual(a.read_bytes(),b.read_bytes())
            self.assertEqual(new['table_bytes'],old['table_bytes'])
            self.assertEqual(new['writer'],'disk')
            if day.year == 2026:
                self.assertGreater(new['sort_spills'],32)
                self.assertGreater(new['peak_raw_scratch_bytes'],0)
            if day.year == 2030:
                self.assertEqual(new['runs'],0)
                self.assertGreater(new['searchable_sites'],0)
            self.assertEqual(list(self.scratch.iterdir()),[])

    def test_oversize_fails_before_sort_merge(self):
        dst=self.root/'previous.rns2';dst.write_bytes(b'old')
        day=date(2026,12,10)
        with patch('nearby_pack.CARD_LIMIT',10000),patch.object(Postings,'ordered',side_effect=AssertionError('unexpected merge')):
            with self.assertRaisesRegex(ValueError,'regional card objects'):
                build(self.region,dst,day,day,writer='disk',sort_rows=100,scratch=self.scratch)
        self.assertEqual(dst.read_bytes(),b'old');self.assertEqual(list(self.scratch.iterdir()),[])
        # A world-scale grid is too wide for this file format. Fail before reading even one run.
        p=self.region/'region.json';m=json.loads(p.read_bytes());m['outer']=[-17900000,-8000000,17900000,8000000]
        p.write_text(json.dumps(m));(self.region/'runs.jsonl.gz').write_bytes(b'not a gzip')
        with self.assertRaisesRegex(ValueError,'grid'):
            build(self.region,dst,day,day,writer='disk',scratch=self.scratch)
        self.assertEqual(dst.read_bytes(),b'old')

    def test_failed_scratch_leaves_previous_edition(self):
        d = self.root/'kept.rns2';d.write_bytes(b'previous edition')
        with patch.object(Postings,'save',side_effect=OSError('scratch is full')):
            with self.assertRaises(OSError):
                build(self.region,d,date(2026,12,10),date(2026,12,10),writer='disk',sort_rows=3,scratch=self.scratch)
        self.assertEqual(d.read_bytes(),b'previous edition')
        self.assertEqual(list(self.scratch.iterdir()),[])


if __name__ == '__main__':
    unittest.main()
