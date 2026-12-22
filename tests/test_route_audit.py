# SPDX-License-Identifier: GPL-3.0-only
import io
import json
from pathlib import Path
import struct
import sys
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from route_audit import report


RUN = (3 << 26) | 987654


def row(seq, kind, flags, payload, *, query=1, sigma=0, groups=0, listed=0, view=0):
    b = bytearray(80)
    struct.pack_into('<6I', b, 0, 0x31474c52, 18, 123, 1700000000, seq, query)
    b[24:24+len(payload)] = payload
    b[70:76] = bytes([kind, flags, sigma, groups, listed, view])
    struct.pack_into('<I', b, 76, zlib.crc32(b[:76]))
    return bytes(b)


def offer(seq, role, query=1):
    payload = struct.pack('<IiiHB', RUN, 20200, -27, 8, 7 if role == 2 and query == 1 else 3)
    return row(seq, 32, role, payload, listed=1, query=query)


def summary(seq, query=1, start=False):
    auto = query == 1
    p = struct.pack('<IIIiiI3hIiIi', 98, 0xfedcba01, 7, 0, 1, int(auto), 123, 0, 0, RUN+1, 20200, 0, 0)
    return row(seq, 31, (1 if auto else 64 | 5) | (128 if start else 0), p, query=query, listed=1,
               groups=1, view=int(auto))


def gain(seq, before=1, after=2, branches=2, source=3, flags=0, view=0):
    p = struct.pack('<III8fH', 7, 95, 0xfedcba01, before, 0.75, after, -3, -5, .25, float('nan'), .1, 241)
    return row(seq, 34, source, p, sigma=branches | flags, view=view)


def decode(*rows):
    out = io.StringIO()
    result = report(b''.join(rows), out)
    return result, [json.loads(line) for line in out.getvalue().splitlines()]


class ServiceJournal(unittest.TestCase):
    def test_choice_and_coverage(self):
        start = [offer(1, 1), offer(2, 2), summary(3), offer(4, 2, 2)]
        result, events = decode(*start, summary(5, 2))
        self.assertEqual(events[0]['trains'][0], dict(table=3, run=987654, day=20200, score=-27, call=8,
                                                     repeated=True, basis='usual', shadow=False, shared_with=None))
        self.assertEqual(events[2]['request'], 0xfedcba01)
        self.assertEqual(events[2]['utc_ms'], 1700000000123)
        self.assertEqual(events[2]['resident'][0]['run'], 987655)
        self.assertEqual(events[-1]['comparison'], dict(query=1, stage='published', rank=1, shadow=True))
        self.assertEqual(result['counts']['incomplete_lists'], 0)
        self.assertFalse(decode(*start, summary(5, 2, start=True))[0]['later_choices'])
        self.assertFalse(decode(*start, summary(7, 2))[0]['later_choices'])

    def test_second_publisher_keeps_its_own_key(self):
        # The second row shares the first departure. Its rider selection
        # refers to a different dated service in the other publication.
        page = struct.pack('<IiiHB', RUN+1, 20200, -27, 8, 4) + struct.pack('<IiiHB', RUN, 20200, 0, 8, 16)
        p = struct.pack('<IIIiiI3hIiIi', 98, 1, 7, 0, 2, 0, 0, 0, 0, RUN+1, 20200, 0, 0)
        _, events = decode(row(1, 32, 2, page, listed=2), row(2, 31, 1, p, groups=1, listed=2, view=1),
                           offer(3, 2, 2), summary(4, 2))
        self.assertEqual(events[-1]['comparison'], dict(query=1, stage='published', rank=2, shadow=False,
                                                       shared_with=1, proxy_shadow=True, proxy_resident=True))

    def test_vertex_budget_and_missing_geometry(self):
        p = struct.pack('<Iiiiii', RUN, 20200, 50, 49, 16, 4021)
        result, events = decode(row(1, 33, 24, p, groups=1, view=1), row(2, 33, 9, p, sigma=1, view=2))
        self.assertEqual(result['windows'], {'loaded:vertex_limit': 1, 'failed:missing': 1})
        self.assertTrue(events[0]['context_fallback'] and events[1]['read_error'])
        self.assertEqual(result['counts']['unfinished_queries'], 1)

    def test_prior_speed_and_retroactive_update(self):
        result, (a, b, c) = decode(gain(1, flags=64 | 8), gain(2, before=2, source=11),
                                   gain(3, before=2, source=5, flags=16))
        self.assertEqual((a['request'], a['utc_ms']), (0xfedcba01, 1700000000241))
        self.assertTrue(a['competing'] and a['late'] and c['replay'])
        self.assertEqual((a['transition'], a['position'], a['speed']), (-.25, .25, 1))
        self.assertEqual(a['before'] + a['transition'] + a['position'] + a['speed'], b['before'])
        self.assertIsNone(a['local_before'])
        self.assertEqual(result['counts']['broken_odds_chains'], 0)
        self.assertEqual(decode(gain(1), gain(2))[0]['counts']['broken_odds_chains'], 1)
        single = decode(gain(1, branches=1))[1][0]
        self.assertEqual(single['first_probability'], 1)
        self.assertIsNone(single['second'])

    def test_wide_roster_and_joint_likelihood(self):
        p = struct.pack('<IIIiiI3hIiIi', 98, 1, 7, 0, 0, 0, 0, 0, 0, RUN, 20200, RUN+1, 20200)
        roster = row(1, 35, 1, struct.pack('<IIi', 7, RUN+2, 20200), listed=1)
        search = row(2, 31, 1, p, groups=3)
        first = gain(3, before=0, after=1000, view=0x31)
        last = gain(4, before=0, after=-1000, view=0x32)
        result, events = decode(roster, search, first, last)
        self.assertTrue(events[1]['list_complete'])
        self.assertEqual([x['run'] for x in events[1]['resident']], [987654, 987655, 987656])
        self.assertIsNone(events[2]['first_probability'])
        self.assertEqual(events[3]['before_probabilities'], [1/3]*3)
        self.assertEqual(events[3]['after_probabilities'], [0, 0, 1])
        self.assertEqual(result['counts']['unfinished_comparisons'], 0)
        self.assertEqual(decode(first)[0]['counts']['unfinished_comparisons'], 1)
        self.assertFalse(decode(search)[1][0]['list_complete'])
        with self.assertRaises(ValueError):
            decode(gain(1, view=0x33))

    def test_damage_and_truncation(self):
        result, _ = decode(offer(1, 1), bytes(80), summary(3), offer(4, 1, 2))
        for field in ('damaged_or_boundary', 'incomplete_lists', 'missing_rows', 'unfinished_queries'):
            self.assertEqual(result['counts'][field], 1)
        self.assertEqual(decode(row(1, 1, 0, b''))[0]['counts']['boots'], 0)
        self.assertEqual(decode(gain(1, source=12))[1][0]['source'], 'rolling')
        for bad in (gain(1)+gain(1), gain(1)[:-1], row(1, 32, 1, b'', listed=4), gain(1, source=13)):
            with self.assertRaises(ValueError):
                report(bad)


if __name__ == '__main__':
    unittest.main()
