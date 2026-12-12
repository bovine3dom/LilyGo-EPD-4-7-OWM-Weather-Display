# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter
import json
import os
from pathlib import Path
import tempfile
import unittest
from test_flight_report import row
from acquisition import segments
from sky_trace import analyze, channel_stats, device, serial, snapshots


def radio(t, gp=1, gl=1, **change):
    fields = dict(receiver_tod_ms=gp+(gl<<8)+(gp<<16)+(gl<<24), signals=gp+gl, good_signals=gp+gl,
                  systems=3, quality=0, listed=17)
    fields.update(change)
    return row(2, t, **fields)


def fragment(t, i=0, n=1, **kwargs):
    # Synthetic vehicle words: distinct IDs, 36 dB-Hz, 30 degree elevations, 40 degree azimuth.
    import struct
    import zlib
    data = bytearray(row(16, t, flags=1, sigma_m=i, systems=(n+12)//13, listed=n, view=n, **kwargs))
    for j in range(min(n-i*13, 13)):
        struct.pack_into('<I', data, 16+4*j, 1+j+i*13 | 40<<8 | 30<<17 | 36<<24)
    return data[:76]+zlib.crc32(data[:76]).to_bytes(4, 'little')


class SkyTrace(unittest.TestCase):
    def test_persistent_gl_even_when_gp_disappears(self):
        def event(i):
            return radio(2**32-30000+10000*i, gp=int(i<2 or i>=10))
        rows = [event(i) for i in range(13)]
        groups = list(device(segments(b''.join(rows)), Counter()))
        self.assertEqual(groups[0][3].gl25, 1)
        result = analyze(groups)
        self.assertEqual(result['reception']['all']['gl_only_at25'], 8)
        self.assertEqual(result['complete_loss_bounds_s'], dict(GP=[(70, 90)], GL=[], combined=[]))
        for gap in (row(12, 15000), row(13, 15000), bytes(80), radio(15000, systems=2),
                    radio(15000, receiver_tod_ms=0xffffffff), radio(15000, gp=2, signals=1),
                    radio(15000, gp=2, good_signals=1)):
            data = b''.join(rows[:5]+[gap]+rows[5:])
            groups = list(device(segments(data), Counter()))
            self.assertFalse(analyze(groups)['complete_loss_bounds_s']['GP'])

    def test_partial_and_empty(self):
        blob = (fragment(100, n=14) + radio(110) + fragment(100, 1, 14) + fragment(300, n=14) +
                fragment(400) + fragment(400) + fragment(600, n=14) + bytes(80) + fragment(600, 1, 14))
        counts = channel_stats(segments(blob))
        self.assertEqual(counts['counts']['invalid_or_partial'], 4)
        self.assertEqual(counts['counts']['snapshots'], 1)
        self.assertEqual(counts['by_talker']['GP']['at25'], 14)
        self.assertEqual(analyze([])['reception'], {})

    def test_recovery_before_fix_and_serial_fragmentation(self):
        samples = []
        for i in range(11):
            n, q = int(i>=4), int(i>=9)
            line = f'RF ms={10000*i} listed=17 cn={1+n} ge25=1 gp={n} gl=1 groups=03 q={q}\n'
            samples.extend([dict(time=10000+10*i,data=line[:10]), dict(time=10000+10*i,data=line[10:])])
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'test.jsonl'
            p.write_text('\n'.join(json.dumps(s) for s in samples))
            groups = list(serial(p,Counter()))
        a = analyze(groups)
        self.assertEqual(a['initial_recoveries'],[dict(initial_gp_zero_s=40, next_measured_gga_s=50)])
        self.assertFalse(a['complete_loss_bounds_s']['GP'])
        self.assertEqual(a['reception']['all']['gp_zero'],4)

    @unittest.skipUnless('SHADOW_FIXTURE' in os.environ, 'set SHADOW_FIXTURE to the device test output')
    def test_device_encoding(self):
        runs = list(segments(Path(os.environ['SHADOW_FIXTURE']).read_bytes()))
        values, = [v for s in runs for _, v in snapshots(s, Counter())]
        self.assertEqual(len(values), 14)
        self.assertEqual(values['GP', 2].az, 360)
        self.assertEqual(values['GP', 2].power, 35)
        self.assertIsNone(values['GL', 65].power)
        self.assertIsNone(values['GL', 65].el)
        self.assertEqual(values['GP', 14].power, 0)
        self.assertEqual(values['GP', 14].el, 14)


if __name__ == '__main__':
    unittest.main()
