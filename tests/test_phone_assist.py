# SPDX-License-Identifier: GPL-3.0-only
import unittest

from test_phone_gnss import CLOCK, GPS_EPOCH_MS, SIGNAL, WEEK_NS, slot
from test_phone_lnav import message
from phone_assist import Request, plan, replay, trial


# A synthetic observation one minute into the GPS week used by test_phone_lnav.
T = GPS_EPOCH_MS + 2400*604800000 - 18000 + 60000


def fix(t, error=15, latency=100, **extra):
    row = dict(type='fix', wallMs=T+t+latency, bootNs=(60000+t+latency)*10**6,
               utcMs=T+t, elapsedNs=(60000+t)*10**6, accuracyM=error, mock=False)
    return dict(row, **extra)


def nav(start):
    for i in range(3):
        t = start+i*6000
        for sv in (1, 2):
            yield dict(message(i+1), sv=sv, wallMs=T+t, bootNs=(60000+t)*10**6)


def raw(t):
    stamp = (60000+t)*10**6
    sig = dict(SIGNAL, code='C', txNs=stamp-70000000)
    return dict(type='raw', wallMs=T+t+100, bootNs=stamp+10**8,
                clock=dict(CLOCK, timeNs=stamp, elapsedNs=stamp, fullBiasNs=-2400*WEEK_NS),
                signals=[sig, dict(sig, sv=2)])


def run(rows, duration=15000):
    return replay(rows, set(range(T//1000, T//1000+60)),
                  [Request(T, T-60000, T+duration)], T-60000, T+60000)


class Trial(unittest.TestCase):
    def test_use_only_earlier_orbit_messages(self):
        def event(kind, ms, **kwargs):
            return dict(type=kind, wallMs=T+ms, bootNs=(60000+ms)*10**6, **kwargs)

        seed = [event('start', -20000), *nav(-19000), event('stop', -2000)]
        pair = raw(1200)
        del pair['clock']['fullBiasNs']
        rows = [event('start', 0, windowMs=15000),
                event('windowStart', 0, requestNs=60000*10**6, interactive=False, charging=False),
                pair, event('windowEnd', 15000, charging=False), event('stop', 16000)]
        self.assertEqual(trial(rows)['pair_windows_with_prior_orbits'], 0)
        result = trial(rows, seed)
        self.assertEqual(result['seeded_satellites'], 2)
        self.assertEqual(result['seed_completion_s'], [13, 13])
        self.assertEqual(result['matched_epochs_before_100m_fix'], 1)
        self.assertEqual(result['lead_to_100m_fix_s']['n'], 0)
        self.assertNotIn('near_seed_pre_fix', result)
        # Both artificial satellites have the same orbit. The pair gives zero information.
        nearby = trial(rows, seed, nearby=(6378137, 0, 0))
        self.assertEqual(nearby.pop('near_seed_pre_fix'),
                         [dict(window=1, received_s=1.3, satellites=2, pair_residual_m=0,
                               max_horizontal_change_m_per_km=0)])
        self.assertEqual(nearby, result)
        ref = fix(4000, lon=0, lat=0, ellipsoidM=0)
        mixed = trial([*rows[:3], ref, raw(6000), *rows[3:]], seed, stationary=True)
        self.assertEqual(mixed['first_pair_before_100m_fix_s']['median'], 1.3)
        self.assertEqual(mixed['lead_to_100m_fix_s']['median'], 2.8)
        self.assertEqual(mixed['stationary_pre_fix'],
                         [dict(window=1, received_s=1.3, satellites=2, pair_residual_m=0)])
        # A later orbit must not rescue an earlier pair.
        later = trial([*rows[:3], *nav(2000), *rows[3:]], stationary=True)
        self.assertEqual(later['matched_epochs_before_100m_fix'], 0)
        self.assertEqual(later['stationary_pre_fix'], [])
        self.assertEqual(result['matched_pair_windows_without_100m_fix'], 1)
        for last in (event('stop', 1), dict(seed[-1], wallMs=T-100000)):
            with self.assertRaises(ValueError):
                trial(rows, [*seed[:-1], last])
        pair['clock']['elapsedNs'] = 1
        self.assertEqual(trial(rows, seed)['gps_l1_pair_windows'], 0)

    def test_request_budget_keeps_a_partial_sky(self):
        events = [dict(type='start', windowMs=15000)]
        for i in range(4):
            t = i*600000
            start = (60000+t)*10**6
            events.append(dict(type='windowStart', requestNs=start, interactive=False, charging=False))
            if i != 3:  # no callbacks: continue to wait for the receiver
                for ms in (1200, 2300):
                    events.append(dict(raw(t+ms), signals=[]))
            if i == 1:  # no fix, two satellites and an unsolved clock
                events.append(dict(type='sky', bootNs=start+4*10**9, satellites=[{}]))
                pair = raw(t+8500)
                del pair['clock']['fullBiasNs']
                events.extend([pair, pair])
            if i == 2:
                events.extend([raw(t+3000), fix(t+6000, wallMs=T+t+8400)])
            events.append(dict(type='windowEnd', bootNs=start+15*10**9, charging=False))
        result = trial(events)
        self.assertEqual(result['gps_l1_pair_windows'], 2)
        self.assertEqual(result['difference_only_epochs'], 1)
        self.assertEqual(result['sky_without_60m_fix']['no_status'], 2)
        self.assertEqual(result['sky_without_60m_fix']['status_without_signal'], 1)
        self.assertEqual(result['pair_windows_without_100m_fix'], 1)
        self.assertEqual(result['wall_minus_gps_ms']['median'], 2300)
        self.assertEqual(result['budget_replay'], dict(full_s=60, stop_on_25m_s=51.1,
                         also_stop_empty_at_5s_s=41.1, retained_25m_windows=1, empty_cut_pair_windows=0))

    def test_delivery_deadline_cache_age_and_gauge(self):
        def start(ms, charge):
            return dict(type='windowStart', requestNs=ms*10**6, interactive=False,
                        chargeUah=charge, charging=False)

        def stop(ms):
            return dict(type='windowEnd', bootNs=(ms+15000)*10**6, charging=False)

        header = dict(type='start', windowMs=15000)
        data = [header, dict(fix(-30000), type='lastKnown'), start(60000, 3001000),
                fix(-100), fix(1200, error=80), fix(10000), fix(12200, mock=True), stop(60000),
                dict(fix(10000), type='lastKnown'), start(660000, 2996000),
                fix(614950), stop(660000), start(1260000, 2990000), dict(type='stop')]
        result = trial(data)
        self.assertEqual(result['complete'], 2)
        self.assertTrue(result['partial'])
        self.assertTrue(result['closed'])
        self.assertEqual(result['spacing_s']['median'], 600)
        self.assertEqual(result['window_s']['median'], 15)
        self.assertEqual(result['cache_100m_age_s'], dict(n=1, median=30, p95=30))
        self.assertEqual(result['first_delivery_s_by_accuracy_m'][25], dict(n=1, median=10.1, p95=10.1))
        self.assertEqual(result['first_delivery_s_by_accuracy_m'][100]['median'], 1.3)
        self.assertEqual(result['whole_phone_delta_mah'], 5)
        next(r for r in data if r['type'] == 'windowEnd')['charging'] = True
        self.assertNotIn('whole_phone_delta_mah', trial(data))
        self.assertFalse(trial(data[:-1]+[None])['closed'])
        with self.assertRaises(ValueError):
            trial([dict(type='start')])
        with self.assertRaises(ValueError):
            trial([header, start(1, 0), start(2, 0)])


class Assist(unittest.TestCase):
    def test_partial_signals_only_on_a_miss(self):
        def sky(ms, *satellites):
            return dict(type='sky', wallMs=T+ms, bootNs=(60000+ms)*10**6, satellites=satellites)

        sv = dict(system=1, sv=7, cn0=19, azDeg=72, elDeg=23)
        dual = sky(3000, sv, dict(sv, hz=1176450000), dict(sv, sv=2, cn0=0))
        got = run([fix(-12000), raw(800), dual, fix(4000, 61), sky(15000, sv, dict(sv, sv=8))])['assist_60m']
        self.assertEqual(got['fresh'], 0)
        self.assertEqual(got['coarse_radius_m']['median'], 61)
        self.assertEqual(got['cache_older_s']['median'], 12)
        self.assertEqual(got['gps_pair'], 1)
        self.assertEqual(got['sky'], dict(misses=1, no_status=0, status_without_signal=0, with_signal=1,
                                           with_direction=1, with_two_directions=0, with_beidou_or_galileo=0))
        self.assertEqual(run([dual, fix(4000, 60)])['assist_60m']['sky']['misses'], 0)
        self.assertEqual(run([fix(-4999), sky(300)])['assist_60m']['cache_5s'], 1)
        self.assertEqual(run([fix(-4999), fix(-1200, 100)])['assist_60m']['cache_5s'], 0)
        self.assertEqual(run([sky(0)])['assist_60m']['sky']['status_without_signal'], 1)
        self.assertEqual(run([])['assist_60m']['sky']['no_status'], 1)
        extra = run([sky(300, sv, dict(sv, system=6))])['assist_60m']['sky']
        self.assertEqual(extra['with_two_directions'], 1)
        self.assertEqual(extra['with_beidou_or_galileo'], 1)
        late = run([fix(500, latency=5001)])['assist_60m']
        self.assertEqual(late['fresh'], 0)

    def test_requests_require_history_and_respect_budget_across_boots(self):
        def segment(t, boot=1, **change):
            return b''.join(slot(t+i, 2, boot=boot, **change) for i in range(0, 100, 10))
        data = (segment(100) + segment(200, 2) + segment(300, 2, quality=1)
                + segment(700, 3) + segment(1300, 4, flags=32, spread_m=6))
        gaps, asks = plan(data, 99000, 1400000)
        self.assertEqual([r.at for r in asks], [160500, 760500])
        self.assertIn(101, gaps)
        self.assertNotIn(100, gaps)
        self.assertNotIn(195, gaps)
        self.assertNotIn(301, gaps)
        for boundary in (slot(126, 1), slot(126, 3), slot(126, 5), slot(126, 12), bytes(80)):
            broken = segment(100)[:3*80] + boundary + segment(100)[3*80:9*80]
            self.assertFalse(plan(broken, 99000, 230000)[1])

    def test_causal_only_and_sparse_orbits(self):
        later = run([raw(200), *nav(1000)])
        self.assertEqual(later['l1_pair_s'], 1)
        self.assertEqual(later['pair_with_prior_orbits_s'], 0)
        earlier = run([*nav(-18000), raw(200), raw(200)])
        self.assertEqual(earlier['pair_with_prior_orbits_s'], 1)
        counts = earlier['by_accuracy_m'][25]
        self.assertEqual(counts['pair_after_30s_without_fix_s'], 1)
        self.assertEqual(counts['pair_windows_without_fix'],
                         dict(timing=1, continuous_orbits=1, burst_orbits=0))
        full = run([*nav(6000), raw(18800)], duration=30000)
        self.assertEqual(full['by_accuracy_m'][100]['pair_windows_without_fix']['burst_orbits'], 1)
        incomplete = run([*nav(5900), raw(18800)], duration=30000)
        self.assertEqual(incomplete['by_accuracy_m'][100]['pair_windows_without_fix']['burst_orbits'], 0)

    def test_refresh_uses_only_messages_already_received(self):
        requests = [Request(T, T, T+15000), Request(T+60000, T, T+75000)]
        # First two subframes arrive inside the first request. The last
        # one needs a longer window. Only request 2 can use the result.
        rows = [raw(5000), *nav(6000), raw(61000), fix(62500, 50)]
        outcome = replay(rows, set(), requests, T, T+120000, refresh=True)['orbit_refresh']
        self.assertEqual(outcome['short_only']['pair_windows'], 0)
        self.assertEqual(outcome['first_minute'], outcome['extend_on_nav'])
        self.assertEqual(outcome['hourly'], outcome['first_minute'])
        sun = replay(rows, set(), requests, T, T+120000, refresh=True,
                     sky=[(T, 4), (T+60000, 4)])['orbit_refresh']
        self.assertEqual(sun['local_probe']['extra_sessions']['median'], 1)
        self.assertEqual(sun['local_fix'][6]['extra_sessions']['median'], 0)
        self.assertEqual(outcome['first_minute'],
                         dict(active_s=75, extra_sessions=1, distinct_orbits=2, pair_windows=1,
                              pairs_without_25m_fix=1, pairs_without_100m_fix=0))
        self.assertEqual(outcome['minutes_by_early_nav']['two_or_more']['two_or_more'], 1)
        self.assertEqual(outcome['minutes_by_early_nav']['none']['empty'], 1)
        # Even two almanac subframes show reception. They cannot supply
        # precise orbit data on their own.
        almanac = [dict(message(5), sv=sv, wallMs=T+7000, bootNs=67000*10**6) for sv in (1, 2)]
        result = replay(almanac, set(), requests, T, T+120000, refresh=True)['orbit_refresh']
        self.assertEqual(result['extend_on_nav']['extra_sessions'], 1)
        self.assertEqual(result['extend_on_nav']['distinct_orbits'], 0)
        # Messages that start before the listener or arrive after its
        # deadline cannot trigger a retroactive extension.
        for first in (5999, 15000):
            messages = list(nav(first))
            if first < 6000:
                messages = messages[:2] + [dict(m, status=0) for m in messages[2:]]
            out = replay(messages+[raw(61000)], set(), requests, T, T+120000, refresh=True)
            self.assertEqual(out['orbit_refresh']['extend_on_nav']['extra_sessions'], 0)

    def test_fix_must_be_measured_and_received_in_time(self):
        rows = [fix(-61000), fix(-30000), fix(-100), fix(1200, mock=True),
                fix(2000, error=70), raw(2300), fix(8500, error=500), fix(14900), fix(15000)]
        m = run(rows)['by_accuracy_m']
        self.assertEqual(m[25]['continuous_cache_age_s']['median'], .1)
        self.assertEqual(m[25]['fresh_windows_by_startup_s'], {0: 0, 5: 0, 10: 0})
        self.assertEqual(m[100]['fresh_windows_by_startup_s'], {0: 1, 5: 0, 10: 0})
        self.assertEqual(m[1000]['fresh_windows_by_startup_s'], {0: 1, 5: 1, 10: 0})
        self.assertEqual(m[25]['pair_windows_without_fix']['timing'], 1)
        self.assertEqual(m[100]['pair_windows_without_fix']['timing'], 0)
        self.assertEqual(run([fix(-2000, elapsedNs=0)])['rejected_clock_fixes'], 1)

    def test_missing_bias_can_use_prior_broadcasts(self):
        pair = raw(1200)
        del pair['clock']['fullBiasNs']
        r = run([*nav(-18000), pair, pair])
        self.assertEqual((r['difference_only_s'], r['difference_only_with_prior_orbits_s']), (1, 1))
        self.assertEqual(r['by_accuracy_m'][100]['pair_windows_without_fix'],
                         dict(timing=1, continuous_orbits=1, burst_orbits=0))
        self.assertEqual(run([pair, *nav(2000)])['difference_only_with_prior_orbits_s'], 0)

    def test_elapsed_delivery_with_phone_clock_drift(self):
        row = fix(14000, wallMs=T+16400)
        self.assertEqual(run([row])['by_accuracy_m'][25]['fresh_windows_by_startup_s'][0], 1)
        late = fix(14000, latency=1100, wallMs=T+12800)
        self.assertEqual(run([late])['by_accuracy_m'][25]['fresh_windows_by_startup_s'][0], 0)
        self.assertEqual(run([fix(14000, wallMs=T+30000)])['rejected_clock_fixes'], 1)

    def test_previous_request_and_late_delivery(self):
        req = [Request(T, T-60000, T+15000), Request(T+600000, T-60000, T+615000)]
        m = replay([fix(5000), fix(599950)], set(), req, T-60000, T+640000)
        self.assertEqual(m['by_accuracy_m'][25]['continuous_cache_age_s']['n'], 0)
        self.assertEqual(m['by_accuracy_m'][25]['fresh_windows_by_startup_s'][0], 1)


if __name__ == '__main__':
    unittest.main()
