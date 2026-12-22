# SPDX-License-Identifier: GPL-3.0-only
import gzip
from io import BytesIO
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools/ridebook'))
from overnight_power import LINK, PHONE, S, report


def recording(plan=PHONE):
    start = dict(type='start', bootNs=0, powerPlan=plan)
    t, uah, remaining = 100, 4_000_000, 1350
    rows = [start]
    for i, mode in enumerate('-'+plan):
        seconds = (2400 if plan == LINK else 3600) if i else 0
        if plan == PHONE and i == 2:
            seconds += 360
        t += seconds
        uah -= {'-': 0, 'A': 20, 'B': 24, 'C': 27, 'D': 30}[mode]*seconds*1000//3600
        r = dict(type='nightBoundary', index=i, bootNs=t*S, chargeUah=uah, uptimeMs=t*100,
                 screenMs=0, interactive=False, charging=False, saver=False)
        if plan == LINK:
            used = {'-': 0, 'B': 60, 'C': 62, 'D': 64}[mode]
            remaining -= used
            n = {'-': 0, 'B': 0, 'C': 20, 'D': 40}[mode]
            r.update(run=12, badgeMah=remaining, badgeUsedMah=used, badgeSeconds=seconds,
                     polls=n, replies=n, withMotion=n)
        else:
            r.update(lateMs=max(0, (seconds-3600)*1000))
        rows.append(r)
    rows += [dict(type='nightEnd', reason='Complete'), dict(type='stop', bootNs=(t+1)*S)]
    return rows


def member(rows):
    return gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in rows))


def read(rows):
    return report(BytesIO(member(rows)))


class Night(unittest.TestCase):
    def test_locked_until_auto_stop_and_delayed_fifo(self):
        rows = recording()
        cut = rows[3]['bootNs']
        rows.insert(4, dict(type='rolling', startNs=cut-S, readyNs=cut+7*S))
        result = read(rows)
        self.assertTrue(result['complete'])
        _, first, last, _ = result['phases']
        self.assertEqual((first['covered_s'], last['covered_s'], first['median_lag_s']), (1, 2, 5))
        self.assertEqual((first['screen_off_s'], first['awake_s'], first['alarm_late_s']), (3960, 396, 360))
        self.assertEqual(result['comparisons']['B-A']['phone']['change_mA'], 4)

    def test_issues_preserve_measurements(self):
        for extra in [dict(type='listeners'), dict(type='power', edge='android.intent.action.SCREEN_ON'),
                      dict(type='power', edge='android.intent.action.ACTION_POWER_CONNECTED'),
                      dict(type='assistStart'), dict(type='power', edge='android.os.action.POWER_SAVE_MODE_CHANGED')]:
            rows = recording()
            rows.insert(2, dict(extra, bootNs=1000*S))
            result = read(rows)
            self.assertIsNone(result['comparisons']['B-A']['phone'])
            self.assertEqual(result['phases'][1]['mA'], 24)
        for value in [None, 0, -2147483648, 4_000_000, 4_020_000]:
            rows = recording()
            del rows[2]['chargeUah']
            if value is not None:
                rows[2]['chargeUah'] = value
            self.assertIsNone(read(rows)['comparisons']['B-A']['phone'])

    def test_interrupted_and_duplicate_boundary(self):
        rows = recording()
        partial = report(BytesIO(member(rows[:4])+member(rows[4:])[:-5]))
        self.assertEqual(partial['missing'], 2)
        self.assertFalse(partial['complete'] or partial['comparisons'])
        with self.assertRaises(ValueError):
            read(rows[:4]+rows[3:])
        with self.assertRaises(ValueError):
            read([dict(type='start')])

    def test_linked_phone_and_badge(self):
        rows = recording(LINK)
        result = read(rows)
        self.assertFalse(result['issues'])
        self.assertEqual(result['comparisons']['C-B']['phone']['change_mA'], 3)
        self.assertEqual(result['comparisons']['D-B']['badge']['change_mA'], 6)
        rows[3]['withMotion'] -= 1
        rows[1]['chargeUah'] = 0
        result = read(rows)
        self.assertIn('missing delivery', result['issues'])
        self.assertIsNone(result['comparisons']['D-B']['phone'])
        self.assertEqual(result['comparisons']['C-B']['badge']['change_mA'], 3)
        rows[5]['run'] = 42
        with self.assertRaises(ValueError):
            read(rows)

    @unittest.skipUnless(all(shutil.which(c) for c in ('g++', 'javac', 'java')), 'Requires C++ and Java')
    def test_locked_schedule_and_interoperability(self):
        java = ROOT/'android/rail-sidecar'
        src = java/'src/org/railbadge/sidecar'
        with tempfile.TemporaryDirectory() as work:
            badge = Path(work)/'badge'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            ROOT/'tests/test_phone_power.cpp', '-o', badge], check=True)
            subprocess.run(['javac', '--release', '11', '-d', work, src/'PowerRun.java', src/'AssistPacket.java',
                            java/'test/PowerProbe.java'], check=True)
            requests = subprocess.check_output([badge, 'wire'])
            replies = subprocess.check_output(['java', '-ea', '-cp', work, 'org.railbadge.sidecar.PowerProbe'],
                                              input=requests)
            subprocess.run([badge, 'verify'], input=replies, check=True)


if __name__ == '__main__':
    unittest.main()
