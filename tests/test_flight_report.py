# SPDX-License-Identifier: GPL-3.0-only
import io
from contextlib import redirect_stderr
from pathlib import Path
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from decode_flight import Reading, ROW, FIELDS, slots, records, motion_quality
from flight_report import report, stationary, U32, MISSING_XY
from replay_flight import ASSETS, ENERGY_ASSETS, packed_year, summarize, verify
from fit_energy import fit


def row(kind, ms, **kwargs):
    fields = dict.fromkeys(FIELDS, 0)
    fields.update(tag=0x31474c52, boot=42, kind=kind, ms=ms & U32, receiver_tod_ms=ms % 86400000,
                  x_m=MISSING_XY, y_m=MISSING_XY, line=-1, run=65535, prior_chain_m=-1,
                  measured_chain_or_unused_m=-1, age_ms=U32, spread_m=65535, sigma_m=255,
                  predicted_dmps=-1, measured_dmps=-1, scheduled_dmps=-1, signals=-1, good_signals=-1,
                  listed=255, quality=-1)
    fields.update(kwargs)
    raw = ROW.pack(*Reading(**fields))[:-4]
    return raw + zlib.crc32(raw).to_bytes(4, 'little')


def rf(t, state, **kw):
    data = {'strong': (5, 5, 3, 1), 'zero': (0, 0, 0, 0), 'lost fix': (7, 5, 1, 0),
            'missing': (255, -1, -1, -1)}[state]
    return row(2, t, systems=int(state != 'missing'), listed=data[0], signals=data[1], good_signals=data[2], quality=data[3], **kw)


class FlightReport(unittest.TestCase):
    def test_assist_decision_limits(self):
        data = (row(29, 1000, x_m=250, y_m=-120, measured_chain_or_unused_m=5000, prior_chain_m=2000,
                    measured_dmps=785, scheduled_dmps=500) +
                row(29, 3000, flags=1, x_m=100, y_m=22, measured_chain_or_unused_m=3000, prior_chain_m=0) +
                row(29, 6000, flags=2|4|8, x_m=-52, y_m=12, measured_chain_or_unused_m=0, prior_chain_m=600000))
        out = report(data)['assist']
        self.assertEqual(out['wait']['positive_gps_blocked'], 1)
        self.assertEqual(out['wait']['positive_check_blocked'], 0)
        self.assertEqual(out['wait']['peak_surprise'], .785)
        self.assertEqual(out['check']['mean_check_value_m'], 2.2)
        self.assertEqual(out['gps']['endurance'], 1)
        self.assertEqual(out['gps']['positive_check_blocked'], 1)
        self.assertEqual([out[k]['lower_value'] for k in ('wait', 'check', 'gps')], [0, 0, 1])

    def test_reserved_search_has_one_review(self):
        data = (row(29, 1000, flags=16|32, course_deg=90, quality=30, signals=60, x_m=200,
                    measured_chain_or_unused_m=0, prior_chain_m=2000) +
                row(29, 61000, flags=16, course_deg=30, x_m=200,
                    measured_chain_or_unused_m=0, prior_chain_m=2000))
        out = report(data)['assist']['wait']
        self.assertEqual((out['reviews'], out['lower_value']), (1, 0))
        self.assertEqual(out['reservations_s'], {90: 1})
        self.assertEqual(out['departure_offers_s'], {30: 1})
        self.assertEqual(out['exit_offers_s'], {60: 1})

    def test_acquisition_is_independent_of_position_delivery(self):
        data = (row(29, 100, view=7, x_m=-80, y_m=-10) +
                row(19, 201, flags=2|8|16|32, quality=4) +  # low charge with a cached position
                row(19, 202, flags=2|8, quality=9) +        # already known
                row(19, 203, flags=2, quality=1) +
                row(19, 204, flags=2, quality=0) +          # earlier app
                row(19, 205, flags=3|8, quality=1) +        # history
                row(19, 206, flags=65, quality=1) +         # check
                row(19, 207, flags=2|4, quality=1))         # manual
        out = report(data)
        self.assertEqual(out['assist']['wait']['views'], {7: 1})
        self.assertEqual(out['acquisition'], dict(replies=4, positions=2, acquired=1, misses=1,
                         outcomes=dict(low_battery=1, acquired=1, no_fix=1, unknown=1)))

    def test_rf_updates_use_the_same_tick_and_rail_axis(self):
        data = (rf(10000, 'lost fix', flags=4) +
                rf(15000, 'zero', flags=20, measured_chain_or_unused_m=-130) +
                rf(20000, 'zero', flags=20, measured_chain_or_unused_m=78) +
                rf(25000, 'strong', flags=32, measured_chain_or_unused_m=-500))
        r = report(data)['radio_updates']
        self.assertEqual(r, dict(accepted=3, absolute_shift_m=dict(n=2, median=104, p95=130),
                                 back_over_25m=1, max_back_m=130))

    def test_stationary_window(self):
        data = (row(1, 2000, x_m=50000, y_m=-300, measured_dmps=500) +
                rf(10000, 'strong', x_m=45, y_m=29, flags=66, predicted_dmps=30) +
                row(1, 12400, x_m=31, y_m=17, measured_dmps=21) +
                row(1, 15400, x_m=37, y_m=25, measured_dmps=2) +
                rf(20000, 'zero') + rf(30000, 'zero') + rf(40000, 'zero') +
                row(6, 40100, flags=16) + rf(85000, 'strong', flags=3) +
                row(1, 90000, x_m=9000, y_m=700, measured_dmps=100))
        out = stationary(data, 10, 90)
        self.assertEqual((out['observed_s'], out['fix_s'], out['transitions']), (30, 5, 1))
        self.assertEqual(out['raw_scatter_m']['median'], 5)
        self.assertEqual(out['speed_mps']['maximum'], 2.1)
        self.assertEqual(out['predicted_mps']['maximum'], 3)
        self.assertIsNone(out['marker_scatter_m']['maximum'])
        self.assertEqual(out['marker_scatter_m']['n'], 0)
        self.assertEqual(out['zero_signal_span_s']['median'], 20)
        for key in ('raw_over_2mps', 'marker_over_2mps', 'auto_confirmed_samples', 'departures'):
            self.assertEqual(out[key], 1)
        for fail in (data+row(2, 10010, boot=43), b''):
            with self.assertRaises(ValueError):
                stationary(fail, 10, 90)

    def test_drift_at_different_intervals(self):
        def track(start, bias):
            return b''.join(row(1, start+t*1000, x_m=bias+t, y_m=-10) for t in range(0, 31, 5))
        data = track(0, 1000) + rf(34000, 'lost fix') + track(35000, 3000)
        drift = stationary(data, 0, 70)['raw_displacement_m']
        self.assertEqual(drift['5s'], dict(n=12, median=5, p95=5))
        self.assertEqual(drift['30s'], dict(n=2, median=30, p95=30))
        self.assertEqual(drift['120s']['n'], 0)
        self.assertEqual(drift['600s']['n'], 0)

    def test_stationary_motion_claims(self):
        def fix(i, *, x=1, tod=None, flags=0):
            return row(1, i*1000, x_m=x, y_m=-3, measured_dmps=19, sigma_m=5, flags=flags,
                       receiver_tod_ms=(86390000 + i*1000) % 86400000 if tod is None else tod)
        run = b''.join(fix(t, flags=32) for t in range(0, 60, 3))
        data = (run + row(6, 58000) + fix(60, x=2) + fix(63) + fix(66, tod=53000) +
                fix(69, tod=U32) + fix(72) + fix(81) + row(13, 82000) + fix(84) +
                b'?'*80 + fix(87) + rf(88000, 'lost fix') + fix(90))
        out = stationary(data, 0, 100)
        self.assertEqual(out['repeated_motion'], dict(runs=1, longest_s=57, max_implied_m=108.3))
        self.assertEqual(out['sigma_m']['median'], 5)
        self.assertEqual((out['arrivals'], out['departures'], out['departure_checks']), (1, 0, 20))

    def test_stationary_breaks(self):
        for gap in (row(5, 12000), row(13, 12000), b'?' * 80, rf(12000, 'missing')):
            data = rf(10000, 'zero') + gap + rf(20000, 'strong') + rf(30000, 'strong')
            out = stationary(data, 0, 40)
            self.assertEqual((out['observed_s'], out['fix_s'], out['transitions']), (10, 10, 0))
            self.assertEqual(out['zero_signal_span_s']['n'], 0)

    def test_format_compatibility_and_torn_write(self):
        a, b = row(1, 0), row(2, 10000)
        torn = a[:25] + b'\xff' * 55
        data = a + torn + b + b'\xff' * 80
        self.assertEqual([r.kind if r else None for r in slots(data)], [1, None, 2])
        with redirect_stderr(io.StringIO()) as err:
            self.assertEqual(list(records(data)), [ROW.unpack(a), ROW.unpack(b)])
        self.assertIn('damaged record 1', err.getvalue())
        self.assertEqual(report(data)['damaged_slots'], 1)
        with self.assertRaises(ValueError):
            report(data[:-1])
        self.assertEqual(report(b'')['gps']['epochs'], 0)

    def test_packed_year(self):
        import struct
        calendar = b'calendar' * 100
        part = struct.pack('<I', len(calendar)) + zlib.compress(calendar, 9)
        book = struct.pack('<4sHH4sIII', b'FATL', 1, 1, b'ZYER', 24, len(part), zlib.crc32(part)) + part
        self.assertTrue(packed_year(book, calendar))
        for bad in (book[1:], book[:-1], book[:-1] + b'x'):
            self.assertFalse(packed_year(bad, calendar))
        self.assertFalse(packed_year(book, calendar[::-1]))

    def test_mask_requires_the_recording_edition(self):
        with tempfile.TemporaryDirectory() as work:
            assets = Path(work)
            image = bytearray(256)
            image[0] = 0xe9
            image[32:36] = bytes.fromhex('3254cdab')
            image[176:184] = bytes.fromhex('0100000002000000')
            for i, name in enumerate(ASSETS):
                value = bytes([i + 91]) * 24
                (assets / name).write_bytes(value)
                image.extend(value)
            marker = row(3, 0, x_m=1, y_m=2)
            capture = marker + row(1, 2000)
            self.assertEqual(len(verify(image, capture, assets)), 3)
            for wrong in (capture + row(3, 0, x_m=3, y_m=4, boot=51), capture + row(1, 2000, boot=51),
                          row(1, 2000), capture + b'\xff' * 80):
                with self.assertRaises(ValueError):
                    verify(image, wrong, assets)
            for image2 in (bytes(256), image[:32], image + (assets / ASSETS[0]).read_bytes()):
                with self.assertRaises(ValueError):
                    verify(image2, capture, assets)
            for i, name in enumerate(ENERGY_ASSETS[len(ASSETS):]):
                value = bytes([i + 155]) * 24
                (assets / name).write_bytes(value)
                image.extend(value)
            self.assertEqual(len(verify(image, capture, assets, ENERGY_ASSETS)), 7)
            (assets / 'speeds.bin').write_bytes(b'different speeds')
            with self.assertRaises(ValueError):
                verify(image, capture, assets, ENERGY_ASSETS)
            (assets / 'year.bin').write_bytes(b'different calendar')
            with self.assertRaises(ValueError):
                verify(image, capture, assets)

    def test_live_energy(self):
        data = (row(18, 11000, x_m=6052, y_m=5764, measured_chain_or_unused_m=3010, prior_chain_m=3435,
                    flags=16|32|128, scheduled_dmps=7, predicted_dmps=2, sigma_m=6, receiver_tod_ms=3500) +
                row(18, 51000, flags=0, receiver_tod_ms=100) +
                row(18, 61000, x_m=448, y_m=512, measured_chain_or_unused_m=240, prior_chain_m=435,
                    flags=16|64, sigma_m=4, receiver_tod_ms=5200))
        out = report(data)
        self.assertEqual(out['gps']['epochs'], 0)
        e = out['live_energy']
        self.assertEqual(e['mean_energy_m'], 32.5)
        self.assertEqual(e['compute_ms']['median'], 3.5)
        self.assertEqual(e['n'], 2)
        for key in ('sharp', 'unavailable', 'service', 'graph', 'with_radio', 'with_shadow', 'timetable_start'):
            self.assertEqual(e[key], 1)

    def test_energy_blocks(self):
        def ride(boot, n, gain):
            def pair(i):
                return dict(ms=30000, manual=1, sharp=i == 0, reports=2,
                            scores={'default': [50, 40, 30, 35], 'trial': [50-gain, 44, 32, 34]})
            g = dict(pairs=[pair(i) for i in range(n)])
            return summarize(dict(groups={'first_return': g, 'provisional_return': dict(pairs=[pair(1)])}),
                             row(3, 0, boot=boot))
        one, two, later = ride(12, 100, -1), ride(54, 2, 5), ride(91, 8, -20)
        self.assertEqual(one['groups']['first_return']['sharp'], 1)
        self.assertEqual(one['groups']['first_return']['n'], 100)
        table = fit([one, two], [later])
        self.assertEqual(list(table), ['first_return'])
        s = table['first_return']
        self.assertEqual(s['candidate'], 'trial')
        self.assertEqual(s['training']['gain_m'], 2)
        self.assertAlmostEqual(s['training']['paired_se_m'], 3)
        self.assertEqual(s['holdout']['gain_m'], -20)
        self.assertIsNone(s['holdout']['paired_se_m'])
        self.assertIsNone(fit([one], [])['first_return']['holdout'])
        with self.assertRaises(ValueError):
            fit([one], [ride(12, 1, 0)])
        later['groups']['first_return']['means'].pop('trial')
        with self.assertRaises(ValueError):
            fit([one], [later])

    def test_motion_errors_on_each_receiver(self):
        both = row(1, 1000, flags=68, measured_chain_or_unused_m=-1-17-256*33)
        zero = row(1, 2000, flags=68, measured_chain_or_unused_m=-2)
        legacy = row(1, 3000, flags=64)
        self.assertEqual(list(map(motion_quality, records(both + zero + legacy))),
                         [(1, 4), (0, None), (None, None)])
        # Two receivers can report at the same UTC. A retry of one
        # measurement still counts once across the other receiver's fix.
        gps = report(both + row(1, 1000) + both + zero + legacy)['gps']
        self.assertEqual((gps['epochs'], gps['phone'], gps['repeated_epochs']), (4, 3, 1))
        self.assertEqual((gps['phone_speed_sigma'], gps['phone_bearing_sigma']), (2, 1))

    def test_forecast_precedes_measurement(self):
        a = dict(prior_chain_m=2000, measured_chain_or_unused_m=2020, flags=16, predicted_dmps=150,
                 measured_dmps=180, scheduled_dmps=230, spread_m=16, sigma_m=12)
        data = row(1, 10000, age_ms=9900, **a) + row(1, 20000, age_ms=10000, **a)
        data += row(1, 80000, age_ms=60000, **{**a, 'flags': 0})  # no aligned chain, still real Doppler
        data += row(1, 381000, age_ms=300000, **{**a, 'sigma_m': 255, 'measured_dmps': -1})
        data += row(1, 382000, receiver_tod_ms=381000, age_ms=1, **a)  # same epoch twice
        data += row(1, 383000) + row(2, 400000, flags=128 | 32, prior_chain_m=1234)
        out = report(data)
        self.assertEqual(out['gps']['epochs'], 5)
        self.assertEqual((out['gps']['repeated_epochs'], out['gps']['aligned'], out['gps']['without_projection']), (1, 3, 1))
        a = out['prior_errors']['10 to <60 s']
        self.assertEqual((a['abs_chain_m']['median'], a['abs_speed_mps']['median'], a['abs_schedule_speed_mps']['median']), (20, 3, 5))
        self.assertEqual((a['with_spread'], a['within_one_spread'], a['within_two_spreads']), (1, 1, 1))
        b = out['prior_errors']['1 to <5 min']
        self.assertEqual((b['priors'], b['abs_chain_m']['n'], b['abs_speed_mps']['n']), (1, 0, 1))
        self.assertEqual(out['prior_errors']['5 to <30 min']['with_spread'], 0)
        self.assertEqual(out['station_events'], {'arrivals': 0, 'departures': 0})

    def test_cross_branch_return_and_boundaries(self):
        before = rf(20000, 'zero', x_m=0, y_m=0, age_ms=19000, line=4, utc=900)
        after = row(1, 23000, x_m=30, y_m=40, line=7, flags=0, utc=903)
        out = report(before + after + row(1, 26000, x_m=300, y_m=400))['gap_returns']
        self.assertEqual((out['marker_to_next_raw_fix_m']['median'], out['time_between_points_s']['median'], out['prior_age_s']['n']), (50, 3, 1))
        for boundary in (row(5, 21000), row(4, 21000), b'bad!' * 20, rf(22000, 'strong', age_ms=300), row(2, 20500, boot=43)):
            self.assertEqual(report(before + boundary + after)['gap_returns']['prior_age_s']['n'], 0)
        for tick, utc in ((19500, 899), (20000, 900), (33000, 913), (23000, 7000)):
            self.assertEqual(report(before + row(1, tick, utc=utc, x_m=30, y_m=40))['gap_returns']['prior_age_s']['n'], 0)
        self.assertEqual(report(rf(20000, 'zero', age_ms=20000) + after)['gap_returns']['without_marker'], 1)
        self.assertEqual(report(rf(20000, 'zero') + after)['gap_returns']['prior_age_s']['n'], 0)
        wrapped = rf(U32 - 2000, 'zero', age_ms=21000, x_m=80, y_m=120) + row(1, 999, x_m=80, y_m=80)
        self.assertEqual(report(wrapped)['gap_returns']['time_between_points_s']['median'], 3)

    def test_radio_only_observed_zero_bounds(self):
        def seq(states, t=0):
            return b''.join(rf(t + i * 10000, s) for i, s in enumerate(states.split(',')))
        self.assertEqual(report(seq('strong,zero,zero,zero,strong'))['zero_signal_edges'], {'both': 1})
        partial = report(seq('zero,zero,zero,strong,zero,zero,zero'))
        self.assertEqual(partial['zero_signal_edges'], {'exit_only': 1, 'entry_only': 1})
        self.assertEqual(partial['observed_zero_span_s']['median'], 20)
        broken = seq('strong,zero,zero') + seq('zero,zero,strong', t=90000)
        self.assertEqual(report(broken)['observed_zero_span_s']['n'], 0)
        self.assertEqual(report(seq('strong,missing,missing,missing,strong'))['zero_signal_edges'], {})
        self.assertEqual(report(seq('strong,zero,zero,zero,lost fix'))['zero_signal_edges'], {'entry_only': 1})
        self.assertEqual(report(seq('zero,zero') + row(5, 15000) + seq('zero,zero,strong', 20000))['zero_signal_edges'], {})

    def test_rider_choice_uses_only_an_earlier_blind_list(self):
        def ranked(t, i):
            return row(8, t, x_m=i, line=i, run=2, date=20261212, candidates=12, utc=900)
        s = b''.join(ranked(5000, i) for i in range(3))
        def pick(t, **kw):
            return row(4, t, **dict(dict(line=1, run=2, date=20261212, flags=1, utc=8000), **kw))
        self.assertEqual(report(s + pick(60000))['choices'], {'rank_2': 1})
        self.assertEqual(report(s + pick(60000, line=7))['choices'], {'no_exact_section_key_in_logged_top_three': 1})
        for data in (s + pick(5000), pick(4000) + s, s + pick(200000), s[:-80] + pick(7000), s + row(5, 5500) + pick(6000)):
            self.assertEqual(report(data)['choices'], {'no_recent_blind_list': 1})
        self.assertEqual(report(s + pick(6000, flags=0))['choices'], {'return_to_automatic': 1})
        self.assertEqual(report(s + pick(6000, flags=32))['choices'], {'change_trains': 1})
        stations = row(6, 1000, station=13) + row(6, 5000, station=13, flags=16)
        self.assertEqual(report(stations)['station_events'], {'arrivals': 1, 'departures': 1})


if __name__ == '__main__':
    unittest.main()
