# SPDX-License-Identifier: GPL-3.0-only
"""Summarise the phone's receiver windows separately from Bluetooth requests."""
from collections import Counter


def acquisition_name(code):
    return {1: 'no_fix', 2: 'wide', 3: 'budget', 4: 'low_battery', 5: 'gps_off',
            6: 'fault', 7: 'stale', 8: 'cache', 9: 'acquired'}.get(code, 'unknown')


class AssistLog:
    def __init__(self):
        self.counts = Counter()
        self.windows = []
        self.active = None
        self.sent = set()
        self.retried_ms = set()
        self.replies = {}
        self.checks = set()
        self.early = {}
        self.history = set()
        self.exposed = {}
        self.requests_only = False

    def observe(self, row):
        kind, t = row['type'], row['bootNs']
        if kind == 'start':
            self.requests_only = bool(row.get('requestsOnly'))
        elif kind == 'assistRequest':
            if row.get('rawLink'):
                # Keep an interrupted burst out of independent labels even
                # if its final receipt is missing. Tighten this at the reply.
                self.exposed[row['id']] = (t, t + 70_000_000_000)
            if row.get('rollingOnly'):
                self.counts['motion_checks'] += 1
            elif row.get('check'):
                self.checks.add(row['id'])
                self.counts['cache_checks'] += 1
            elif row.get('seed'):
                self.counts['orbit_requests'] += 1
            else:
                self.counts['position_requests' if row['kind'] == 2 else 'clock_requests'] += 1
        elif kind == 'assistRetry':
            self.retried_ms.add(row['sampleMs'])
            if row['position']:
                self.history.add((row['id'], row['utcMs']))
            self.counts['retried_positions' if row['position'] else 'retried_epochs'] += 1
        elif kind == 'assistNetwork':
            self.counts['network_cached' if row['cached'] else 'network_current'] += 1
            if row['id'] in self.checks:
                self.counts['check_network_reports'] += 1
        elif kind == 'assistHistory':
            if row['id'] in self.checks:
                self.counts['check_gps_reports'] += 1
            self.sent.add(row['fixNs'])
            self.history.add((row['id'], row['utcMs']))
            self.counts['historical_positions'] += 1
        elif kind == 'assistEarly':
            self.sent.add(row['fixNs'])
            self.counts['early_positions'] += 1
            if 'utcMs' in row:
                self.early[row['id']] = row['utcMs']
        elif kind == 'assistOrbitPause':
            cause = {3: 'budget', 4: 'battery'}.get(row['reason'], 'unknown')
            self.counts['orbit_pause_' + cause] += 1
        elif kind == 'assistCollect':
            self.counts['orbit_extensions'] += 1
        elif kind == 'assistReply':
            self.counts['replies'] += 1
            if row.get('kind') == 2:
                # Earlier logs give explicit refusals, but reason zero
                # can mean either a cache hit or an actual acquisition.
                outcome = acquisition_name(row.get('acquisition', row.get('reason')))
                self.counts['acquisition_' + outcome] += 1
            if row.get('extendedSearch'):
                self.counts['extended_searches'] += 1
            if 'writes' in row:
                self.counts['signal_frames'] += row['writes']
                self.counts['skipped_groups'] += row['skipped']
            if row.get('writes') and 'startNs' in row:
                self.exposed[row['id']] = row['startNs'], row['endNs']
            else:
                self.exposed.pop(row['id'], None)
            self.replies[row['id']] = row['utcMs']
            if 'fixNs' in row:
                self.sent.add(row['fixNs'])
                self.counts['positions'] += 1
                self.counts['from_cache'] += bool(row.get('cached'))
            if 'startNs' in row:
                if row['id'] in self.checks:
                    self.counts['unexpected_check_starts'] += 1
                self.counts['gps_starts'] += 1
                self.counts['gps_ms'] += (row['endNs'] - row['startNs']) // 1000000
                # Assist times the actual location request. Its raw listener
                # can start and stop a few milliseconds later on the writer.
                if self.windows and self.windows[-1].get('id') == row['id']:
                    self.windows[-1].update(start=row['startNs'], end=row['endNs'])
            elif row['kind'] == 2:
                self.counts['without_search'] += 1
        elif kind == 'assistEnd':
            if row['id'] in self.exposed:
                start, end = self.exposed[row['id']]
                self.exposed[row['id']] = start, min(t, end)
            self.counts['acknowledged' if row['ack'] else 'interrupted'] += 1
        elif kind in ('windowStart', 'burstStart'):
            self.active = dict(start=row.get('requestNs', t), id=row.get('id'))
            self.windows.append(self.active)
        elif self.active is not None:
            w = self.active
            if kind in ('windowEnd', 'burstEnd'):
                w['end'] = t
                self.active = None
            elif kind == 'sky' and row['satellites'] and 'sky' not in w:
                sats = row['satellites']
                w.update(sky=t, listed=len(sats), orbits=sum(bool(s.get('ephemeris')) for s in sats))
            elif kind == 'fix' and not row['mock'] and row['elapsedNs'] >= w['start']:
                w.setdefault('fix', t)
            elif kind == 'raw' and row['signals']:
                w.setdefault('signal', t)
            elif kind == 'firstFix':
                w.setdefault('ttff_ms', row['ttffMs'])

    def shared(self, fix):
        # Even an unsent Android fix can use the codes behind a badge vote.
        t = fix.get('elapsedNs', fix.get('bootNs'))
        return t is not None and (t in self.sent or t // 1000000 in self.retried_ms or
                                  any(a <= t <= b for a, b in self.exposed.values()))

    def summary(self):
        previous = None
        searches = []
        for w in self.windows:
            s = {}
            if previous is not None:
                s['gap_s'] = round((w['start'] - previous) / 1e9, 3)
            for k in ('sky', 'signal', 'fix', 'end'):
                if k in w:
                    s[k + '_s'] = round((w[k] - w['start']) / 1e9, 3)
            if 'sky' in w:
                s.update(first_listed=w['listed'], first_with_ephemeris=w['orbits'])
            if 'ttff_ms' in w:
                s['android_ttff_ms'] = w['ttff_ms']
            searches.append(s)
            previous = w.get('end')
        return dict(requests_only=self.requests_only, exchanges=dict(self.counts), searches=searches)

    def deliveries(self, rows):
        # Type 19 keeps the measurement time. The clock frame, produced
        # at delivery, can refer to an earlier cached observation.
        delivered, accepted, signals = set(), set(), {}
        history, used = set(), set()
        for r in rows:
            if r is None or r.kind != 19:
                continue
            ident = r.receiver_tod_ms
            if r.flags & 3 == 3:
                key = ident, r.utc * 1000 + r.measured_chain_or_unused_m
                if key in self.history:
                    history.add(key)
                    if r.flags & 16:
                        used.add(key)
                continue
            # The first fix can precede the end-of-window clock reply.
            end = (self.early if r.flags & 128 else self.replies).get(ident)
            if end is None:
                continue
            age = end - (r.utc * 1000 + r.measured_chain_or_unused_m)
            if not 0 <= age <= r.age_ms:
                continue
            if r.flags & 32:
                signals[ident] = r
            delivered.add(ident)
            if r.flags & 16:
                accepted.add(ident)
        result = dict(delivered=len(delivered), positions_forwarded=len(accepted))
        if self.checks:
            result.update(checks_delivered=len(delivered & self.checks),
                          check_gps_forwarded=sum(ident in self.checks for ident, _ in used))
        if self.history:
            result.update(history_delivered=len(history), history_forwarded=len(used))
        if signals:
            result.update(signal_windows=len(signals),
                          subframes=sum(r.measured_dmps for r in signals.values()),
                          orbit_peak=max(r.scheduled_dmps for r in signals.values()),
                          code_epochs=sum(r.predicted_dmps for r in signals.values()),
                          matched_epochs=sum(r.course_deg for r in signals.values()),
                          applied_epochs=sum(r.delay_s for r in signals.values()),
                          sky_reports=sum(r.spread_m for r in signals.values()),
                          shadow_updates=sum(r.run for r in signals.values()),
                          queue_losses=sum(r.date for r in signals.values()),
                          peak_vote_us=max(r.station for r in signals.values()))
        return result
