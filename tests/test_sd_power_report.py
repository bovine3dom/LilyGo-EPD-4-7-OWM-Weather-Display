# SPDX-License-Identifier: GPL-3.0-only
"""Check the application writer and the desktop report with the same samples."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from sd_power_report import report


class Power(unittest.TestCase):
    def test_windows(self):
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
        self.assertEqual(report(b"")["all"], {})


if __name__ == "__main__":
    capture = Path(sys.argv.pop(1))
    unittest.main()
