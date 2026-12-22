# SPDX-License-Identifier: GPL-3.0-only
import base64
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from journey_check import Capture, Positions, link_windows, reconcile
from test_route_audit import row
from fusion_lab import ReceiptClock
from decode_flight import slots


class Exchange(unittest.TestCase):
    def setUp(self):
        self.log = Capture()
        self.log.observe(dict(type='start', bootNs=0, codeAudit=1))
        self.epoch = dict(bootNs=1, id=22, utcMs=1700000000000, sv=(1 << 31) | 2)
        self.log.observe(dict(type='assistCodes', locks=self.epoch['sv'], queued=False, **self.epoch))
        self.log.observe(dict(type='assistCodesAck', source=22, **dict(self.epoch, id=23), retry=True))

    def codes(self, status=1):
        header = row(23, 27, status, b'', groups=2)
        return header + b''.join(row(0, 28, status, b'', groups=2, sigma=i, listed=(2, 32)[i//2]) for i in range(4))

    def test_discovery_and_encrypted_read_are_distinct(self):
        def attempt(request, result, milestones, usb=False):
            # Byte 65 is the signed result code. Byte 66 marks a USB trial.
            fields = bytearray(46)
            struct.pack_into('<Iiii', fields, 0, 100, *milestones)
            struct.pack_into('<I', fields, 20, 13200)
            fields[41] = result
            fields[42] = int(usb)
            return row(request, 36, 3, fields, query=9)
        data = (attempt(101, 2, (120, -1, -1)) + attempt(102, 4, (98, 10200, -1)) +
                attempt(22, 0, (110, 10800, 11500)) + attempt(24, 0, (85, 900, 1100), usb=True))
        t = link_windows(self.log, slots(data))
        self.assertEqual(t['usb_check']['read_ms']['median'], 1100)
        self.assertEqual(t['check']['failed_after'], {'advertised': 1, 'connected': 1})
        self.assertEqual(t['check']['outcomes']['matched_phone_request'], 1)
        self.assertEqual(t['check']['read_ms']['median'], 11500)
        self.assertEqual(t['check']['outcomes']['connected_after_9s'], 2)
        self.assertEqual(t['through_last_window'], {'graph_epochs': 9, 'graph_passes': 100})
        self.assertEqual(link_windows(self.log, slots(self.codes())), {})

    def test_motion_contact_retries_and_measurement_age(self):
        log = self.log
        for i, score in enumerate((-.5, 0, .5)):
            log.observe(dict(type='rolling', bootNs=1, startNs=(2**32-6000+3000*i)*10**6, score=score))
        log.observe(dict(type='assistRequest', bootNs=2, id=8, kind=1, rollingOnly=True))
        log.observe(dict(type='assistReply', bootNs=3, id=8, kind=1, utcMs=1700000000000))
        self.assertEqual(log.counts['motion_checks'], 1)
        self.assertFalse(log.windows)
        self.assertNotIn('clock_requests', log.counts)
        data = bytearray()
        for nonce, mask in ((7, 7), (8, 0)):
            packet = struct.pack('<BIIH3b', 0x14, nonce, 3000, 250, -63, 0, 64)
            fields = dict(bootNs=4, id=nonce, endMs=2**32+3000, blocks=3)
            log.observe(dict(type='assistRolling', packet=base64.b64encode(packet), dropped=0, **fields))
            if nonce == 8:
                log.observe(dict(type='assistRollingAck', **fields))
            payload = struct.pack('<I3b13xI12xH', 1000, -63, 0, 64, 1200, mask)
            data += row(nonce, 37, 1, payload, query=3000, listed=3)
        s = log.rolling.summary()
        self.assertEqual((s['distinct'], s['repeated'], s['acks'], s['score_errors'], s['gps_starts']), (3, 3, 1, 0, 0))
        saved = log.rolling.journal(slots(data))
        self.assertEqual((saved['distinct_saved'], saved['applied'], saved['repeated_applications']), (3, 3, 0))
        self.assertEqual((saved['maximum_age_ms'], saved['median_age_ms'], saved['sd_without_ack']), (7200, 4200, 1))
        self.assertEqual(log.rolling.journal(slots(data[:80]))['acknowledged_without_sd'], 1)
        self.assertEqual(log.rolling.journal(slots(data[:80]*2))['repeated_applications'], 3)
        bad = row(8, 37, 1, payload, query=3000, listed=2)
        self.assertEqual(log.rolling.journal(slots(bad))['differences'], 1)
        self.assertEqual(link_windows(log, slots(row(8, 36, 4, bytes(46))))['motion']['outcomes']['delivered'], 1)

    def test_failure_before_request_has_no_nonce(self):
        self.assertEqual(self.log.transport(), {})
        for ms in (120, 420, 820):
            self.log.observe(dict(type='assistSeen', bootNs=ms*10**6, callbackNs=ms*10**6,
                                  seenNs=(ms-20)*10**6, interactive=False, idle=ms == 120))
        self.log.observe(dict(type='assistTransport', bootNs=320000000, callbackNs=120000000,
                              gatt=133, timeout=True, ack=False))
        self.log.observe(dict(type='assistTransport', bootNs=720000000, callbackNs=420000000,
                              connectNs=520000000, servicesNs=600000000, readNs=630000000, id=22, ack=True))
        self.log.observe(dict(type='assistScanFailed', bootNs=900000000, code=2))
        t = self.log.transport()
        self.assertEqual(t['by_phone_state']['idle'], {'before_connect': 1})
        self.assertEqual(t['by_phone_state']['screen_off'], {'incomplete': 1, 'acknowledged': 1})
        self.assertEqual(t['stage_ms']['callback']['median'], 20)
        self.assertEqual(t['stage_ms']['read']['median'], 30)
        self.assertEqual(t['errors'], {'gatt_133': 1, 'timeout': 1})
        self.assertEqual(t['scan_errors'], {2: 1})
        self.assertEqual(self.log.ids, {22, 23})

    def test_position_burst_matches_measurements_across_retries(self):
        samples = Positions()
        for ms in (123, 456, 789):
            samples.observe(dict(type='fix', id=4, mock=False, utcMs=1700000000000+ms))

        def encode(fmt, *values):
            return base64.b64encode(struct.pack('<'+fmt, *values)).decode()

        dated = dict(type='assistHistory', burst=True, id=4, utcMs=1700000000123,
                     position=encode('BIiiH3x', 0x2b, 4, 45, -4, 0x42c8),
                     header=encode('BI10xBB', 0x2a, 4, 17, 81))
        samples.observe(dated)
        samples.observe(dict(type='assistHistoryAck', id=5, utcMs=dated['utcMs'], burst=True))
        samples.observe(dict(type='assistReply', id=4, utcMs=1700000001056,
                             position=encode('BIiiH3xH', 0x13, 4, 45, -4, 0x42c8, 600),
                             clock=encode('BI13xBB', 0x11, 4, 17, 81)))
        samples.observe(dict(type='assistEnd', id=4, ack=True))
        summary = samples.summary(True)
        self.assertEqual((summary['offers'], summary['distinct'], summary['missing_samples']), (3, 2, 1))
        self.assertEqual((summary['burst_acks'], summary['final_acks']), (1, 1))
        self.assertNotIn('missing_samples', samples.summary(False))

        def receipt(nonce, ms, flags):
            return row(nonce, 19, flags, struct.pack('<Iiiif', 0, -4, 45, ms, 100.))

        def gps(ms, bearing=81):
            return row(ms, 1, 68, struct.pack('<12xi', -1-17-256*bearing))

        blob = receipt(5, 123, 27) + gps(123) + receipt(4, 456, 26) + gps(456)
        result = samples.journal(slots(blob))
        self.assertEqual((result['distinct_saved'], result['acknowledged_without_delivery']), (2, 0))
        self.assertEqual(result['differences'], {})
        incomplete = receipt(5, 123, 27) + bytes(80) + gps(123)
        result = samples.journal(slots(incomplete))
        self.assertEqual((result['accepted_without_fix'], result['acknowledged_without_delivery']), (1, 1))
        result = samples.journal(slots(receipt(4, 456, 26) + gps(456, 80)))
        self.assertEqual(result['differences'], {'motion_uncertainty': 1})
        del dated['header']
        samples.observe(dated)
        with self.assertRaises(ValueError):
            samples.observe(dict(dated, id=7))

    def test_simultaneous_locks_before_code_selection(self):
        for i, (locks, sv) in enumerate(((3, 0), (7, 4), (8, 8), (1, 0)), 1):
            self.log.observe(dict(self.epoch, type='assistCodes', bootNs=i+1,
                                  locks=locks, sv=sv, queued=bool(sv), utcMs=self.epoch['utcMs']+i))
        result = reconcile(self.log, self.codes())
        self.assertEqual((result['lock_pair_epochs'], result['lock_pair_without_codes']), (3, 2))
        self.assertEqual((result['offered_pairs'], result['pair_without_sd']), (1, 0))
        for locks in (-1, 1 << 32):
            with self.assertRaises(ValueError):
                self.log.observe(dict(self.epoch, type='assistCodes', locks=locks, sv=0, queued=False))

    def test_partial_locks_and_resolved_pairs(self):
        log = Capture()
        log.observe(dict(type='start', bootNs=0, codeAudit=1, phaseAudit=1))
        sample = dict(self.epoch, type='assistCodes', locks=self.epoch['sv'], phase=2, coarse=2, queued=True)
        log.observe(sample)
        # One ambiguous time on satellite 2, one absolute time on satellite 32.
        data = row(self.epoch['id'], 27, 1, b'', groups=2)
        data += b''.join(row(0, 28, 1, b'', groups=2, sigma=i, listed=(2, 32)[i//2],
                             query=1 << 19 if i == 0 else 0) for i in range(4))
        result = reconcile(log, data+data)
        for key in ('phase_signals', 'coarse_signals', 'pair_needs_phase', 'recorded_with_phase', 'eligible_only_with_phase'):
            self.assertEqual(result[key], 1, key)
        self.assertEqual(result['lock_pair_without_codes'], 0)
        for change in (dict(phase=4), dict(coarse=1 << 31), dict(phase=-1)):
            with self.assertRaises(ValueError):
                log.observe(dict(sample, **change))

    def test_incomplete_and_duplicate_satellites(self):
        bad = row(0, 28, 1, b'', groups=2, sigma=2, listed=2)
        result = reconcile(self.log, self.codes()[:-160]+bad)
        self.assertEqual((result['fragmented_groups'], result['ack_without_sd'], result['eligible']), (1, 1, 0))

    def test_retry_and_later_orbit(self):
        result = reconcile(self.log, self.codes(3)+self.codes()+self.codes())
        self.assertEqual((result['later_resolved'], result['eligible'], result['retry_acks']), (1, 1, 1))
        self.assertEqual(result['pair_without_sd'], 0)
        self.assertEqual(result['still_unresolved'], 0)
        result = reconcile(self.log, self.codes(2))
        self.assertEqual((result['overlaps_solution'], result['eligible']), (1, 0))

    def test_older_phone_and_offscreen(self):
        log = Capture()
        for key in ('pair_without_sd', 'lock_pair_epochs', 'lock_pair_without_codes'):
            self.assertIsNone(reconcile(log, b'')[key])
        for i in range(4):
            log.observe(dict(type='beat', interactive=i == 2, assist=True, epochs=i*9,
                             bootNs=i*10**10, motionOverlapMs=i*9980))
        c = log.continuity()
        self.assertEqual((c['assist_offscreen_s'], c['raw_offscreen'], c['motion_offscreen_s']), (10., 9, 9.98))

    def test_clock_uses_only_prior_receipts_and_forgets_sleep(self):
        clock = ReceiptClock()
        def message(kind, flags=0):
            return next(slots(row(10, kind, flags, struct.pack('<IIIIII', 0, 0, 0, 400, 0, 700))))
        forecast = message(24)
        self.assertEqual(clock.time(forecast), 1700000000010)
        for flag in (3, 128):
            clock.observe(message(19, flag))
            self.assertIsNone(clock.offset)
        clock.observe(message(19, 2))
        self.assertEqual(clock.time(forecast), 1700000001100)
        clock.observe(message(13))
        self.assertIsNone(clock.offset)
