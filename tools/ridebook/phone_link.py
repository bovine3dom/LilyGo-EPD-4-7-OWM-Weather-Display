# SPDX-License-Identifier: GPL-3.0-only
"""Summarise the phone's receiver windows separately from Bluetooth requests."""
from collections import Counter


class AssistLog:
    def __init__(self):
        self.counts = Counter()
        self.windows = []
        self.active = None
        self.sent = set()
        self.replies = {}
        self.requests_only = False

    def observe(self, row):
        kind, t = row['type'], row['bootNs']
        if kind == 'start':
            self.requests_only = bool(row.get('requestsOnly'))
        elif kind == 'assistRequest':
            self.counts['position_requests' if row['kind'] == 2 else 'clock_requests'] += 1
        elif kind == 'assistEarly':
            self.sent.add(row['fixNs'])
            self.counts['early_positions'] += 1
        elif kind == 'assistCollect':
            self.counts['orbit_extensions'] += 1
        elif kind == 'assistReply':
            self.counts['replies'] += 1
            if 'writes' in row:
                self.counts['signal_frames'] += row['writes']
                self.counts['skipped_groups'] += row['skipped']
            self.replies[row['id']] = row['utcMs']
            if 'fixNs' in row:
                self.sent.add(row['fixNs'])
                self.counts['positions'] += 1
                self.counts['from_cache'] += bool(row.get('cached'))
            if 'startNs' in row:
                self.counts['gps_starts'] += 1
                self.counts['gps_ms'] += (row['endNs'] - row['startNs']) // 1000000
                # Assist times the actual location request. Its raw listener
                # can start and stop a few milliseconds later on the writer.
                if self.windows and self.windows[-1].get('id') == row['id']:
                    self.windows[-1].update(start=row['startNs'], end=row['endNs'])
            elif row['kind'] == 2:
                self.counts['without_search'] += 1
        elif kind == 'assistEnd':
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
        delivered, accepted = set(), set()
        for r in rows:
            if r is None or r.kind != 19 or r.receiver_tod_ms not in self.replies:
                continue
            ident = r.receiver_tod_ms
            age = self.replies[ident] - (r.utc * 1000 + r.measured_chain_or_unused_m)
            if not 0 <= age <= r.age_ms:
                continue
            delivered.add(ident)
            if r.flags & 16:
                accepted.add(ident)
        return dict(delivered=len(delivered), positions_forwarded=len(accepted))
