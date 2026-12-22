#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check Sidecar continuity, receiver exchange and SD evidence without printing locations."""
import argparse
import base64
from collections import Counter, defaultdict
import json
from math import floor
import struct
from pathlib import Path
from statistics import median

from decode_flight import ROW, motion_quality, slots
from phone_gnss import badge_sessions, read_session
from phone_link import AssistLog
import route_audit


class Positions:
    """Keep the measurement UTC separate from the nonce of each GPS delivery."""
    def __init__(self):
        self.samples, self.dated, self.burst, self.acks = set(), set(), set(), set()
        self.packets, self.final, self.original = {}, {}, {}

    def observe(self, r):
        kind = r['type']
        if kind == 'fix' and 'id' in r and not r['mock']:
            self.samples.add(r['utcMs'])
        elif kind == 'assistHistoryAck':
            key = r['id'], r['utcMs']
            self.acks.add(key)
            if key not in self.packets and r['utcMs'] in self.original:
                # A retry changes the nonce and keeps the original sample.
                self.packets[key] = self.original[r['utcMs']]
                self.dated.add(key)
                if r.get('burst'):
                    self.burst.add(key)
        elif kind == 'assistEnd' and r['ack'] and r['id'] in self.final:
            self.acks.add((r['id'], self.final[r['id']]))
        elif kind in ('assistHistory', 'assistReply') and r.get('position'):
            old = kind == 'assistHistory'
            p = base64.b64decode(r['position'], validate=True)
            # Sidecar before 1.22 archived only the second history frame.
            h = base64.b64decode(r.get('header', '') if old else r['clock'], validate=True)
            if (len(p) != (18 if old else 20) or len(h) not in ((0, 15, 17) if old else (15, 17, 18, 20))
                    or (h and h[0] != (0x2a if old else 0x11)) or p[0] not in ((0x2b,) if old else (0x12, 0x13))
                    or any(int.from_bytes(b[1:5], 'little') != r['id'] for b in (h, p) if b)):
                raise ValueError('Invalid Assist GPS frames')
            # The final reply clock includes the elapsed age. A dated
            # header already contains the original measurement UTC.
            stamp = r['utcMs'] if old else r['utcMs']-int.from_bytes(p[18:20], 'little')
            key = r['id'], stamp
            if old:
                self.dated.add(key)
                if r.get('burst'):
                    self.burst.add(key)
            else:
                self.final[r['id']] = stamp
            lat, lon, radius = struct.unpack_from('<iiH', p, 5)
            radius_bits = radius << 16 if p[0] != 0x12 else int.from_bytes(struct.pack('<f', radius), 'little')
            codes = h[-2:] if len(h) in (17, 20) else (0, 0)
            self.packets[key] = (lon, lat, radius_bits, tuple((c-1)**2/256 if c else None for c in codes))
            self.original[stamp] = self.packets[key]

    def summary(self, requests_only):
        epochs = {t for _, t in self.packets}
        result = dict(offers=len(self.packets), distinct=len(epochs), dated=len(self.dated),
                      burst=len(self.burst), burst_acks=len(self.burst & self.acks),
                      final_acks=len(self.acks & set(self.final.items())))
        # A continuous reference trace has a different listener. Only a
        # requests-only recording enumerates the callbacks in the search.
        if requests_only:
            result.update(search_samples=len(self.samples), offered_samples=len(self.samples & epochs),
                          missing_samples=len(self.samples - epochs))
        return result

    def journal(self, rows):
        received, accepted, stored = set(), set(), set()
        pending = None
        errors = Counter()
        for r in rows:
            if r is None:
                pending = None
            elif r.kind == 19:
                pending = None
                key = r.receiver_tod_ms, r.utc*1000+r.measured_chain_or_unused_m
                if not r.flags & 8 or key not in self.packets:
                    continue
                received.add(key)
                if (r.x_m, r.y_m, r.prior_chain_m) != self.packets[key][:3]:
                    errors['position_or_radius'] += 1
                if r.flags & 16:
                    accepted.add(key)
                    pending = r.boot, key
            elif pending and r.kind == 1 and r.flags & 64:
                boot, key = pending
                pending = None
                if r.boot == boot and r.utc*1000+r.receiver_tod_ms % 1000 == key[1]:
                    stored.add(key)
                    if motion_quality(r) != self.packets[key][3]:
                        errors['motion_uncertainty'] += 1
        return dict(deliveries=len(received), accepted=len(accepted), saved_fixes=len(stored),
                    acknowledged_without_delivery=len((self.acks & self.packets.keys())-received),
                    accepted_without_fix=len(accepted-stored), distinct_saved=len({t for _, t in stored}),
                    differences=dict(errors))


class Rolling:
    """Follow individual accelerometer blocks through regrouped retries and SD replay."""
    def __init__(self):
        self.samples, self.offers, self.acks = {}, {}, set()
        self.polls = set()
        self.starts = self.dropped = 0

    def observe(self, r):
        kind = r['type']
        if kind == 'rolling':
            end = r['startNs']//1_000_000 + 3000
            self.samples[end] = floor(127*r['score']+.5)
        elif kind == 'assistRequest' and r.get('rollingOnly'):
            self.polls.add(r['id'])
        elif kind == 'assistReply' and r['id'] in self.polls:
            self.starts += 'startNs' in r
        elif kind in ('assistRolling', 'assistRollingAck'):
            n, end = r['blocks'], r['endMs']
            key = r['id'], end & 0xffffffff
            if kind == 'assistRollingAck':
                self.acks.add(key)
                return
            p = base64.b64decode(r['packet'], validate=True)
            if not 1 <= n <= 9 or len(p) != 11+n or struct.unpack_from('<BII', p) != (20, *key) or 128 in p[11:]:
                raise ValueError('Invalid rolling packet')
            self.dropped = max(self.dropped, r['dropped'])
            self.offers[key] = end, 4*int.from_bytes(p[9:11], 'little'), p[11:]

    def summary(self):
        offered = [(end-3000*i, score) for end, _, p in self.offers.values()
                   for i, score in enumerate(reversed(p))]
        distinct = {t for t, _ in offered}
        return dict(samples=len(self.samples), packets=len(self.offers), acks=len(self.acks),
                    distinct=len(distinct), repeated=len(offered)-len(distinct),
                    unoffered=len(self.samples.keys()-distinct), queue_drops=self.dropped,
                    score_errors=sum(t not in self.samples or self.samples[t] % 256 != s for t, s in offered),
                    motion_checks=len(self.polls), gps_starts=self.starts)

    def journal(self, rows):
        received, saved, applied, ages = set(), set(), Counter(), []
        differences = 0
        for r in rows:
            if not r or r.kind != 37:
                continue
            key = r.receiver_tod_ms, r.date
            if key not in self.offers:
                continue
            end, age, scores = self.offers[key]
            received.add(key)
            if (r.flags != 1 or r.listed != len(scores) or r.station != age or r.age_ms < age
                    or r.systems > r.listed or r.candidates >> r.listed or r.candidates & ((1 << r.systems)-1)
                    or ROW.pack(*r)[28:28+r.listed] != scores):
                differences += 1
                continue
            for i in range(r.listed):
                stamp = end-3000*(r.listed-1-i)
                saved.add(stamp)
                ages.append(r.age_ms+end-stamp)
                if r.candidates & (1 << i):
                    applied[stamp] += 1
        return dict(packets=len(received), acknowledged_without_sd=len(self.acks-received),
                    sd_without_ack=len(received-self.acks), differences=differences,
                    distinct_saved=len(saved), applied=len(applied), repeated_applications=sum(applied.values())-len(applied),
                    median_age_ms=median(ages) if ages else None, maximum_age_ms=max(ages, default=None))


class Capture(AssistLog):
    def __init__(self):
        super().__init__()
        self.settings = {}
        self.positions = Positions()
        self.rolling = Rolling()
        self.beats = []
        self.ids, self.codes, self.ack = set(), set(), set()
        self.wire = Counter()
        self.sightings, self.links, self.scan_errors = {}, {}, Counter()

    def observe(self, r):
        super().observe(r)
        self.positions.observe(r)
        self.rolling.observe(r)
        t = r['type']
        if t == 'start':
            self.settings = {k: r.get(k) for k in ('requestsOnly', 'networkTrial', 'continuousMotion',
                                                    'trainMotion', 'shareRolling', 'codeAudit', 'transportAudit', 'phaseAudit')}
        if t == 'assistSeen':
            self.sightings[r['callbackNs']] = r
        elif t == 'assistTransport':
            self.links[r['callbackNs']] = r
        elif t == 'assistScanFailed':
            self.scan_errors[r['code']] += 1
        if t in ('beat', 'stop'):
            self.beats.append(r)
        if t == 'assistRequest':
            self.ids.add(r['id'])
        if t in ('assistCodes', 'assistCodesAck'):
            sv = r['sv']
            if not 0 <= sv < 2**32:
                raise ValueError('Invalid satellite mask')
            self.ids.add(r['id'])
            key = r['utcMs'], sv
            if t == 'assistCodesAck':
                self.ack.add(key)
                self.wire['retry_acks'] += int(r['retry'])
            else:
                locks = r['locks']
                if not 0 <= locks < 2**32:
                    raise ValueError('Invalid lock mask')
                if sv & ~locks:
                    raise ValueError('Code without lock')
                phase, coarse = r.get('phase', 0), r.get('coarse', 0)
                if phase & ~sv or coarse & ~phase:
                    raise ValueError('Invalid phase mask')
                # Count simultaneous locks before the Sidecar time checks.
                # A missing second code here precedes the Bluetooth queue.
                self.wire['phase_signals'] += phase.bit_count()
                self.wire['coarse_signals'] += coarse.bit_count()
                self.wire['pair_needs_phase'] += int(sv.bit_count() >= 2 and (sv & ~phase).bit_count() < 2)
                self.wire['receiver_epochs'] += 1
                self.wire['locked_signals'] += locks.bit_count()
                self.wire['lock_pair_epochs'] += int(locks.bit_count() >= 2)
                self.wire['lock_pair_without_codes'] += int(locks.bit_count() >= 2 and sv.bit_count() < 2)
                if sv:
                    self.codes.add(key)
                    self.wire['deferred_or_skipped'] += int(not r['queued'])
                else:
                    self.wire['no_code'] += 1

    def transport(self):
        """Keep sightings and pre-read failures independent of request IDs."""
        if not (self.settings.get('transportAudit') or self.sightings or self.links or self.scan_errors):
            return {}
        states, outcomes, errors = defaultdict(Counter), Counter(), Counter()
        samples = defaultdict(list)

        def timing(key, a, b):
            if a is None or b is None:
                return
            if b >= a:
                samples[key].append((b-a)/1e6)
            else:
                errors['clock_order'] += 1

        for callback in self.sightings.keys() | self.links.keys():
            sight = self.sightings.get(callback)
            link = self.links.get(callback)
            state = 'unknown'
            if sight:
                state = 'idle' if sight['idle'] else 'awake' if sight['interactive'] else 'screen_off'
                timing('callback', sight['seenNs'], callback)
            if link:
                timing('connect', callback, link.get('connectNs'))
                timing('services', link.get('connectNs'), link.get('servicesNs'))
                timing('read', link.get('servicesNs'), link.get('readNs'))
                if link.get('gatt'):
                    errors['gatt_'+str(link['gatt'])] += 1
                if link.get('timeout'):
                    errors['timeout'] += 1
                if link.get('ack'):
                    outcome = 'acknowledged'
                else:
                    outcome = next((name for key, name in (('readNs', 'after_read'),
                                    ('servicesNs', 'after_services'), ('connectNs', 'after_connect'))
                                    if key in link), 'before_connect')
            else:
                outcome = 'incomplete'
            states[state][outcome] += 1
            outcomes[outcome] += 1
        return dict(sightings=len(self.sightings), outcomes=dict(outcomes),
                    by_phone_state={k: dict(v) for k, v in states.items()},
                    scan_errors=dict(self.scan_errors), errors=dict(errors),
                    stage_ms={k: dict(n=len(v), median=round(median(v), 2), maximum=round(max(v), 2))
                              for k, v in samples.items()})

    def continuity(self):
        # Android reports interactivity at a heartbeat, not each sensor
        # event. Count only intervals with both endpoints screen-off.
        last, total, gap, motion, active, raw, observed = None, 0, 0, 0, 0, 0, False
        for r in self.beats:
            if last:
                dt = (r['bootNs']-last['bootNs'])/1e9
                gap = max(gap, dt)
                if last.get('interactive') is False and r.get('interactive') is False:
                    total += dt
                    if last.get('assist') and r.get('assist'):
                        active += dt
                    raw += r.get('epochs', 0)-last.get('epochs', 0)
                    if 'motionOverlapMs' in last and 'motionOverlapMs' in r:
                        observed = True
                        motion += r['motionOverlapMs']-last['motionOverlapMs']
            last = r
        return dict(heartbeats=len(self.beats), max_beat_gap_s=round(gap, 3), screen_off_s=round(total, 3),
                    assist_offscreen_s=round(active, 3), raw_offscreen=raw,
                    motion_offscreen_s=motion/1000 if observed else None)


def groups(rows, ids, counts):
    """Reassemble both halves of each channel. Keep incomplete fragments visible."""
    header, part, mask, previous = None, 0, 0, None
    phase = resolved = 0
    for r in rows:
        if header is not None:
            if (r and r.kind == 28 and (r.boot, r.ms, r.utc, r.flags, r.systems) ==
                    (header.boot, header.ms, header.utc, header.flags, header.systems)
                    and r.sigma_m == part and 1 <= r.listed <= 32
                    and (r.listed == previous if part % 2 else not mask & (1 << (r.listed-1)))):
                previous = r.listed
                bit = 1 << (previous-1)
                mask |= bit
                # RangeRecord: the first half starts with the 64-bit time.
                # The last four bytes of the second half give the orbit type.
                if not part % 2 and (r.date >> 18) & 3:
                    phase |= bit
                if part % 2 and 0 <= r.line <= 16 and not (r.quality or r.signals or r.good_signals):
                    resolved |= bit
                part += 1
                if part == 2*header.systems:
                    yield (header.utc*1000+header.measured_chain_or_unused_m, mask), header.flags, phase, resolved
                    header = None
                continue
            counts['fragmented_groups'] += 1
            header = None
        if not r or r.kind != 27 or r.receiver_tod_ms not in ids:
            continue
        if (r.flags not in (1, 2, 3) or not 1 <= r.systems <= 32 or not r.utc
                or not 0 <= r.measured_chain_or_unused_m < 1000 or r.age_ms > 0x7fffffff
                or (r.flags == 1 and r.systems < 2)):
            counts['invalid_headers'] += 1
            continue
        header, part, mask = r, 0, 0
        phase = resolved = 0
    if header:
        counts['fragmented_groups'] += 1


def reconcile(log, data):
    counts = Counter()
    stages = defaultdict(set)
    phases, paired = set(), set()
    for key, status, phase, resolved in groups(slots(data), log.ids, counts):
        stages[key].add(status)
        if phase:
            phases.add(key)
            if status == 1 and resolved.bit_count() >= 2 and (resolved & ~phase).bit_count() < 2:
                paired.add(key)
    counts.update(recorded_with_phase=len(phases), eligible_only_with_phase=len(paired))
    # The same code can first lack ephemerides, then acquire them. A
    # retry can arrive even if the original acknowledgement was lost.
    received = set(stages)
    eligible = {k for k, s in stages.items() if 1 in s}
    shared = {k for k, s in stages.items() if 2 in s} - eligible
    counts.update(recorded=len(received), eligible=len(eligible), overlaps_solution=len(shared),
                  still_unresolved=len(received-eligible-shared), later_resolved=sum(3 in stages[k] for k in eligible))
    if log.settings.get('codeAudit'):
        counts.update(log.wire)
        counts.update(offered=len(log.codes), acknowledged=len(log.ack),
                      offered_pairs=sum(sv.bit_count() >= 2 for _, sv in log.codes),
                      offered_without_ack=len(log.codes-log.ack), ack_without_sd=len(log.ack-received),
                      sd_without_ack=len(received-log.ack), offered_without_sd=len(log.codes-received),
                      pair_without_sd=sum(sv.bit_count() >= 2 for _, sv in log.codes-received))
    else:
        counts['pair_without_sd'] = None
        counts['lock_pair_epochs'] = counts['lock_pair_without_codes'] = None
    return dict(counts)


def link_windows(log, rows):
    """Report transport attempts separately from receiver acquisitions.

    Include attempts outside the phone export. Only the request ID links
    an attempt to a phone read, even across badge clock adjustments.
    """
    outcomes = ('delivered', 'start_failed', 'timeout', 'radio_error', 'disconnected', 'cancelled')
    attempts, stages, delays = defaultdict(Counter), defaultdict(Counter), defaultdict(list)
    counters = {}
    for r in rows:
        if not r or r.kind != 36:
            continue
        if r.flags not in (2, 3, 4) or not 0 <= r.quality < len(outcomes):
            raise ValueError('Invalid Assist transport result')
        what = {2: 'search', 3: 'usb_check' if r.signals == 1 else 'check', 4: 'motion'}[r.flags]
        attempts[what][outcomes[r.quality]] += 1
        if r.quality != 1 and r.receiver_tod_ms in log.ids:
            attempts[what]['matched_phone_request'] += 1
        elapsed = (r.x_m, r.y_m, r.measured_chain_or_unused_m)
        if any(t < -1 or t > r.age_ms for t in elapsed):
            raise ValueError('Invalid Assist transport timing')
        if elapsed[1] >= 9000:
            attempts[what]['connected_after_9s'] += 1
        if elapsed[2] >= 0:
            delays[what].append(elapsed[2])
        if r.quality:
            stage = next((name for t, name in zip(reversed(elapsed), ('read', 'connected', 'advertised'))
                          if t >= 0), 'startup')
            stages[what][stage] += 1
        counters[r.boot] = r.date, r.station
    result = {}
    for what, counts in attempts.items():
        result[what] = dict(outcomes=dict(counts), failed_after=dict(stages[what]))
        if delays[what]:
            result[what]['read_ms'] = dict(median=median(delays[what]), maximum=max(delays[what]))
    if counters:
        result['through_last_window'] = dict(graph_epochs=sum(x for x, _ in counters.values()),
                                             graph_passes=sum(x for _, x in counters.values()))
    return result


def badge(log, data):
    delivery = log.deliveries(slots(data))
    times, actions, unique, offsets = {}, Counter(), defaultdict(set), []
    network_tokens = set()
    for r in slots(data):
        if r is None:
            times.clear()
            continue
        if r.kind == 13:
            times.pop(r.boot, None)
            actions['wake'] += 1
        elif r.kind == 4:
            if r.flags & 64:
                actions['resume' if r.flags & 32 else 'between'] += 1
            elif r.flags & 32:
                actions['change'] += 1
            elif r.flags & 1:
                actions['pick'] += 1
        elif r.kind == 5:
            actions['reset'] += 1
        elif r.kind == 24 and r.utc and r.receiver_tod_ms < 1000:
            times[r.boot] = r.utc*1000+r.receiver_tod_ms-r.ms
        elif r.kind == 19 and r.boot in times and r.receiver_tod_ms in log.replies and not r.flags & 128:
            # Compare receipt UTC from the phone and the previous badge
            # sampling clock. Exclude historical positions and early writes.
            if r.age_ms <= 0x7fffffff and r.flags & 3 != 3:
                utc = r.utc*1000 + r.measured_chain_or_unused_m + r.age_ms
                if 0 <= utc-log.replies[r.receiver_tod_ms] <= r.age_ms:
                    offsets.append(utc-(times[r.boot]+r.ms))
        elif r.kind == 26 and r.receiver_tod_ms in log.ids:
            actions['network_records'] += 1
            if r.flags & 2:
                actions['network_current_leg'] += 1
                network_tokens.add(r.station)
        elif r.kind == 34:
            e = route_audit.event(r)
            if e['request'] in log.ids:
                unique[e['source']].add((r.boot, e['request'], e['tick']))
    actions['network_distinct_tokens'] = len(network_tokens)
    clock = dict(samples=len(offsets))
    if offsets:
        clock.update(median_ms=median(offsets), range_ms=[min(offsets), max(offsets)])
    codes = reconcile(log, data)
    if delivery.get('matched_epochs') and codes['recorded'] == 0:
        codes['missing_replay_inputs'] = True
    return dict(link=delivery, transport=link_windows(log, slots(data)), clock_offset=clock,
                positions=log.positions.journal(slots(data)), rolling=log.rolling.journal(slots(data)),
                matched_model_epochs={k: len(v) for k, v in unique.items()},
                file_actions=dict(actions), journal=route_audit.report(data)['counts'], codes=codes)


def inspect(phone, rides):
    log = Capture()
    with phone.open('rb') as stream:
        report, _, _, _ = read_session(stream, link=log)
    chunks = report.get('search_sensors', {}).get('motion', [])
    motion = [s for c in chunks for s in c.get('segments', ())]
    result = dict(settings=log.settings, progress=log.continuity(), requests=dict(log.counts),
                  positions=log.positions.summary(log.requests_only), rolling=log.rolling.summary(),
                  session={k: report[k] for k in ('duration_s', 'closed', 'incomplete_tail', 'gps_fix_times',
                           'distinct_epochs', 'gps_l1_pair_epochs', 'gps_l1_difference_only_epochs', 'clock_changes')},
                  turns=dict(segments=len(motion), duration_s=round(sum(x['span_s'] for x in motion), 2),
                             max_gap_s=max((max(x['gyro_max_gap_s'], x['gravity_max_gap_s']) for x in motion), default=None)))
    if transport := log.transport():
        result['phone_transport'] = transport
    if rides:
        result['badge'] = badge(log, badge_sessions(rides))
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('phone', type=Path)
    p.add_argument('rides', type=Path, nargs='*')
    args = p.parse_args()
    print(json.dumps(inspect(args.phone, args.rides), indent=2, allow_nan=False))
