# SPDX-License-Identifier: GPL-3.0-only
"""Check the application writer and the desktop report with the same samples."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from sd_power_report import report
from test_flight_report import row

capture = None


class Power(unittest.TestCase):
    def test_versions_and_units(self):
        def activity(**changes):
            values = dict(systems=1, date=60000, predicted_dmps=-110, measured_chain_or_unused_m=0,
                          prior_chain_m=0, x_m=1, y_m=60, flags=5, spread_m=0)
            values.update(changes)
            return row(14, 60000, **values)
        self.assertEqual(report(b"")["all"], {})
        self.assertEqual(report(row(1, 0) + row(13, 1000))["all"], {})
        result = report(activity() + activity(systems=2) + activity(y_m=66000))
        self.assertEqual(result["unknown_windows"], 2)
        self.assertEqual(result["all"]["write_fault_windows"], 1)
        self.assertEqual(result["all"]["session_percent"], 0.1)

    def test_windows(self):
        if capture is None:
            self.skipTest("Run tests/check_unified_map.py for the C++ fixture")
        blob = capture.read_bytes()
        self.assertEqual(len(blob), 3 * 80)
        r = report(blob)
        a = r["all"]
        self.assertEqual((a["seconds"], a["gauge_seconds"], a["gauge_drop_mAh"]), (180, 60, 2))
        self.assertEqual(a["mean_badge_mA"], 132.67)
        self.assertEqual((a["atlas_bytes"], a["verified_rows"], a["session_percent"]), (4096, 50, 0.4))
        groups = r["by_activity"]
        self.assertEqual(groups["mixed log"]["log_ms"], 120)
        self.assertEqual(groups["Rail light=0 gps=1 quiet"]["mean_badge_mA"], 140)
        self.assertEqual(groups["Rail light=0 gps=1 atlas"]["panel_frames_s"], 8)
        bad = report(blob[:80] + bytes(80) + blob[160:])
        self.assertEqual((bad["damaged_slots"], bad["all"]["windows"]), (1, 2))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1].endswith(".ride"):
        capture = Path(sys.argv.pop(1))
    unittest.main()
