# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import io
import sys
import unittest
from types import SimpleNamespace
from zipfile import ZipFile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from collections import Counter
from field_services import in_seat_links
from through_index import joins, pack, EDGE, CALL
from picker_ends import Run


class Through(unittest.TestCase):
    def test_links(self):
        index = {'a': 0, 'b': 1, 'c': 2, 'd': 3}
        trips = {k: (k, 7) for k in index}
        limits = {k: [0, '', '12:03:00', 1, '', '12:00:00'] for k in index}
        limits['d'][2] = '00:13:00'
        limits['c'][5] = '23:54:00'
        with ZipFile(io.BytesIO(), 'w') as z:
            self.assertFalse(in_seat_links(z, index, trips, limits, {}))
            z.writestr('transfers.txt', 'from_trip_id,to_trip_id,transfer_type,service_id\n'
                       'a,b,4,weekday\na,b,4,extra\na,b,5,exclude\na,c,4,extra\n'
                       'b,d,1,\nc,d,4,\na,z,4,\nb,c,4,unknown\nb,a,5,\n')
            actual = in_seat_links(z, index, trips, limits, {'weekday': 3, 'extra': 4, 'exclude': 2})
            self.assertEqual(actual, [[0, 1, 5, 0], [0, 2, 4, 0], [2, 3, 3, 1]])

    def test_packed(self):
        def row(label, seq, mask=7):
            return Run(label, tuple((s, t, t, 0) for s, t in seq), mask, ())
        a = row('First', [(1, 0), (2, 100)])
        b = row('First', [(2, 100), (3, 200)])
        c = row('New', [(3, 300), (4, 450)])
        # A different trip with the very same label and departure clock.
        d = row('First', [(2, 100), (5, 320)])
        tables = [SimpleNamespace(title='L', runs=[a]), SimpleNamespace(title='R', runs=[b, c, d])]
        def src(label, seq):
            return label, 7, [(str(s), *args) for s, *args in seq]
        feed = dict(publisher='CH', trips=[src('First', a.seq+b.seq[1:]), src('New', c.seq), src('First', d.seq)],
                    in_seat=[[0, 1, 3, 0]])
        edges = joins(tables, {'L': 'CH', 'R': 'CH'}, [feed], Counter())
        self.assertEqual(edges, {(0, 2048, 0): 7, (2048, 2049, 0): 3})
        n, m, payload = pack(tables, edges)
        data = bytearray(zlib.decompress(payload))
        self.assertEqual(len(data), n+m)
        for i in range(EDGE.size, n):
            data[i] = (data[i]+data[i-EDGE.size]) & 255
        first, second = EDGE.iter_unpack(data[:n])
        self.assertEqual(first, (0, 2048, 0, 7))
        self.assertEqual(CALL.unpack_from(data, n+1), (3, 100))
        self.assertEqual(CALL.unpack_from(data, n+second[2]+1), (4, 250))


if __name__ == '__main__':
    unittest.main()
