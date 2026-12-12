# SPDX-License-Identifier: GPL-3.0-only
import json
from pathlib import Path
import struct
import tempfile
import unittest
from test_flight_report import row
from test_raw_gnss import chunks, BOOT, TOW, UTC, WEEK_NO
from acquisition import ROW, clock_check, load, packets, pdop, report, segments


def rf(t, state='strong', q=0, kind=2, **kw):
    n = {'unknown': 0, 'weak': 1, 'strong': 6}[state]
    return row(kind, t, boot=BOOT, quality=q, systems=int(state != 'unknown'), listed=n,
               signals=n, good_signals=n, **kw)


def sample(t, rx=None, p=3, v=0, sys='gps', orbit=0xc0, offset=0, skew=0, flags=7, split=False):
    tick = (rx if rx is not None else t) & 0xffffffff
    tow = TOW + t / 1000 + offset
    sol, clock = bytearray(72), bytearray(64)
    struct.pack_into('<IBB', sol, 0, tick, p, v)
    struct.pack_into('<Hd', sol, 14, WEEK_NO, tow + skew)
    struct.pack_into('<ddd', sol, 24, 1234567., 2222222., 5000000.)
    struct.pack_into('<I', clock, 0, tick)
    struct.pack_into('<dfHbB', clock, 16, tow * 1000, 0., WEEK_NO, 18, flags)
    sats = [(1, 0, 0), (2, 0x40, 1), (3, orbit, 1), (4, 0xd0, 1), (5, 0xc0, 1), (5, 0xc0, 1)]
    nav = struct.pack('<IBBBx', (tick + split) & 0xffffffff, len(sats), 0, 0 if sys == 'gps' else 2)
    for sv, pred, quality in sats:
        nav += struct.pack('<BBBBBbhf', 1, sv, pred, quality, 30, 45, 70, 5.)
    def raw(part, data):
        # Installed field recorder has no separate type 9 ACK row.
        return chunks(part, data, ms=t, tag=t)[:-ROW.size]
    return rf(t, kind=11, receiver_tod_ms=t) + raw('sol', sol) + raw('clock', clock) + raw(sys, nav)


class Acquisition(unittest.TestCase):
    def test_geometry_includes_one_clock(self):
        def at(a, e):
            return dict(azimuth_deg=a, elevation_deg=e)
        horizon = [at(a, 30) for a in range(0, 360, 90)]
        self.assertIsNone(pdop(horizon))  # equal elevations: height and clock are inseparable
        self.assertIsNone(pdop(horizon[:2] + [at(0, 90)]))
        # Two horizontal variances of 2/3 and one vertical variance of 5.
        self.assertAlmostEqual(pdop(horizon + [at(0, 90)]), (19/3)**.5, places=2)

    def test_strong_without_position_and_velocity(self):
        blob = rf(0) + sample(1000, orbit=0x40) + rf(12000) + rf(27000) + sample(66000, v=7)
        s, = report(blob, timeline=True)['segments']
        self.assertEqual(s['strong_no_fix_window_s'], (0, 27))
        self.assertEqual(s['accepted_fixes'], 0)
        self.assertEqual(s['nav']['position'], {'held': 2})
        self.assertEqual(s['nav']['evidence']['velocity_only_candidates'], 1)
        c = s['nav']['channels']['gps']
        self.assertEqual((c['max_both'], c['strong_sv_samples'], c['repeat_strong_sv'], c['gained_ephemeris']), (1, 8, 4, 1))
        self.assertEqual((c['strong_without_range_flag'], c['strong_range_without_ephemeris'], c['strong_with_both']), (2, 5, 1))
        self.assertEqual(s['nav']['epochs'][1]['gps']['both'], 1)
        payload = json.dumps(s)
        for secret in ('1234567', 'ecef', 'payload_hex', 'receiver_tod', str(UTC)):
            self.assertNotIn(secret, payload)

    def test_different_ticks_and_constellations(self):
        data = sample(0, p=7, split=True) + sample(66000, p=2, sys='glo') + sample(132000, p=4)
        nav = report(data)['segments'][0]['nav']
        self.assertEqual(nav['evidence']['measured_sol_near_q0'], 1)
        self.assertEqual(nav['position'], {'3D': 1, 'coarse': 1, 'projected': 1})
        self.assertEqual(nav['channels']['gps']['with_sol_and_clock'], 1)
        self.assertEqual(nav['channels']['glo']['with_sol_and_clock'], 1)
        self.assertEqual(nav['channels']['gps']['max_both'], 1)

    def test_clock_without_position(self):
        def check(blob):
            s, = segments(blob)
            return clock_check(s, packets(s)[0])
        base = 2**32 - 20000
        first = sample(0, base) + sample(65000, base + 65000)
        self.assertIsNone(check(first)[1])
        stats, origin = check(first + sample(130000, base + 130000))
        self.assertEqual(origin, UTC)
        full = first + sample(130000, base + 130000)
        self.assertIsNone(check(full + row(1, 135000, boot=BOOT, utc=UTC + 86400))[1])
        self.assertEqual(check(full + row(1, 135000, boot=BOOT, utc=UTC + 135))[1], UTC)
        self.assertEqual(stats['comparisons']['uptime_discontinuities'], 0)
        for kw in (dict(flags=3), dict(rx=0), dict(skew=2), dict(offset=9), dict(offset=float('nan'))):
            last = sample(130000, **{'rx': base + 130000, **kw})
            self.assertIsNone(check(first + last)[1])

    def test_stale_clock_after_wake(self):
        def check(data):
            s, = segments(row(13, 0, boot=BOOT, age_ms=9056660) + data)
            return clock_check(s, packets(s)[0])
        def polls(offset, first=0, count=3):
            return b''.join(sample(i * 65000, offset=offset) for i in range(first, first + count))

        # SOL and CLOCK agree and advance normally for six polls, even with flag 7.
        badge = rf(1000, utc=UTC + 17)
        stale = polls(-4934, count=6)
        clock, start = check(badge + stale)
        self.assertIsNone(start)
        self.assertTrue(clock['badge_clock']['conflict'])
        self.assertEqual(clock['comparisons']['sol_time_disagreements'], 0)
        self.assertEqual(clock['offset_spread_s'], 0)
        # Keep the transition visible without exposing either absolute timestamp.
        clock, start = check(badge + stale + polls(0, first=6, count=9))
        self.assertIsNone(start)
        self.assertEqual(clock['largest_step'], dict(from_s=325, to_s=390, change_s=4934))
        self.assertTrue(clock['badge_clock']['conflict'])
        self.assertEqual(clock['badge_clock']['max_difference_s'], 4950)
        self.assertEqual(clock['badge_clock']['first_nav_delta_s'], -4950)
        self.assertEqual(clock['badge_clock']['last_nav_delta_s'], -16)
        self.assertNotIn(str(UTC), json.dumps(clock))
        self.assertEqual(check(badge + polls(0))[1], UTC)
        self.assertIsNone(check(rf(0, kind=11, utc=UTC) + polls(3600))[1])
        self.assertEqual(check(rf(0, utc=UTC + 120) + polls(0) + row(1, 135000, boot=BOOT, utc=UTC + 135))[1], UTC)

    def test_rf_wrap_gaps_sleep_and_endurance(self):
        def run(mid=b'', dt=0, start=0):
            def r(i, state):return rf(start + i * 15000 + (dt if i >= 3 else 0), state)
            return r(0,'strong') + r(1,'strong') + r(2,'weak') + mid + r(3,'weak') + r(4,'strong') + r(5,'strong')
        s, = report(run(start=2**32 - 40000))['segments']
        self.assertEqual(s['fades'], [dict(entry_s=(15, 30), exit_s=(45, 60))])
        for data in (run(dt=3000), run(rf(33000,'unknown')), run(bytes(80)),
                     run(row(13,33000,boot=BOOT)), run(row(12,33000,boot=BOOT,flags=4))):
            self.assertFalse(any(s['fades'] for s in report(data)['segments']))

    def test_receiver_power_boundary(self):
        blob = sample(10000) + row(12, 15000, boot=BOOT, flags=1) + row(12, 60000, boot=BOOT, flags=5)
        s, = report(blob + sample(65000, rx=5000) + sample(130000, rx=70000))['segments']
        self.assertTrue(s['clock']['consistent_candidate'])
        self.assertEqual(s['clock']['comparisons']['endurance_boundaries'], 1)
        self.assertEqual(s['clock']['comparisons']['uptime_discontinuities'], 0)
        self.assertEqual(s['nav']['channels']['gps']['repeat_strong_sv'], 4)

    def test_single_sample_flank_is_diagnostic_only(self):
        weak = b''.join(rf(i * 10000, 'weak') for i in range(1, 8))
        s, = report(rf(0) + weak + rf(80000) + rf(90000))['segments']
        self.assertFalse(s['fades'])
        self.assertEqual(s['brief_flank_only'], [dict(entry_s=(0, 10), exit_s=(70, 80))])
        s, = report(rf(0) + weak + rf(80000, 'unknown'))['segments']
        self.assertFalse(s['brief_flank_only'])

    def test_damage_card_and_slot_boundary(self):
        data = sample(5000, p=7)
        data = data[:2*ROW.size] + bytes(ROW.size) + data[3*ROW.size:]
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, '00000001.RID').write_bytes(data)
            out = report(load(Path(tmp)))
        self.assertEqual(out['damaged_slots'], 1)
        self.assertEqual(out['segments'][0]['packets']['incomplete_frames'], 1)
        self.assertTrue(all(not s['nav']['position'] for s in out['segments']))
        s, = report(rf(0, q=1) + rf(10000, q=6), first=1)['segments']
        self.assertEqual(s['radio']['receiver_estimate'], 1)
        self.assertNotIn('measured_fix', s['radio'])
        with self.assertRaises(ValueError):report(data, -1)


if __name__ == '__main__':
    unittest.main()
