#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read service searches, window loads and changes in conditional route odds from FIELDLOG."""
import argparse
from collections import Counter, defaultdict
import json
from math import exp, isfinite
import os
from pathlib import Path
import struct

from card_ride import collect
from decode_flight import ROW, slots

# firmware/atlas_pro/src/route_audit.h. The row kind identifies the wire layout.
SEARCH = ('', 'moving', 'station', 'page', 'pin', 'select')
RESULT = ('ok', 'no_match', 'search_read', 'motion_read', 'detail_read', 'station_read', 'interrupted')
STATUS = ('ok', 'outside_area', 'outside_dates', 'no_station', 'too_dense', 'invalid', 'bad_input')
ROLE = ('', 'proposal', 'published', 'capacity_drop')
WINDOW = ('complete', 'chronology', 'no_layer', 'terminal', 'call_read', 'unmapped', 'open', 'identity',
          'header', 'missing', 'uncertain', 'invalid', 'outside_leg', 'seam', 'retain', 'second_fork',
          'alternative', 'alt_retain', 'too_short', 'clock', 'profile', 'bind', 'call_limit', 'lookup',
          'vertex_limit', 'memory')
SOURCE = ('', 'launch', 'badge_fix', 'phone_fix', 'network', 'satellites', 'terrain', 'ranges',
          'phone_sky', 'phone_terrain', 'turn', 'rollback', 'rolling')
KEY = struct.Struct('<Ii')
OFFER = struct.Struct('<IiiHB')
CHANGE = struct.Struct('<III8fH')
U32 = (1 << 32) - 1


def name(labels, value):
    if not 0 <= value < len(labels) or not labels[value]:
        raise ValueError(f'unknown journal value: {value}')
    return labels[value]


def key(run, day):
    return dict(table=run >> 26, run=run & ((1 << 26) - 1), day=day)


def probability(ratio):
    small = exp(-abs(ratio))
    return (small if ratio < 0 else 1) / (1 + small)


def event(r):
    raw = ROW.pack(*r)
    e = dict(boot=r.boot, sequence=r.receiver_tod_ms, query=r.date, ms=r.ms)
    if r.kind == 31:
        if r.systems > 6 or r.listed > 12 or r.view > min(6, r.listed) or not 0 <= r.measured_dmps < 1000:
            raise ValueError('bad search summary')
        return dict(e, type='search', origin=name(SEARCH, r.flags & 63), result=name(RESULT, r.sigma_m),
                    first_query=bool(r.flags & 128), manual=bool(r.flags & 64),
                    status=None if r.sigma_m else name(STATUS, r.predicted_dmps),
                    tick=r.station, utc_ms=r.utc * 1000 + r.measured_dmps if r.utc else None,
                    request=r.x_m & U32, generation=r.y_m & U32, proposals=r.age_ms,
                    capacity_drops=r.measured_chain_or_unused_m, total=r.prior_chain_m,
                    skipped=r.scheduled_dmps, published=r.listed, shadow_width=r.view,
                    branches=r.systems,
                    resident=[key(*KEY.unpack_from(raw, 54 + i * KEY.size)) for i in range(min(2, r.systems))])
    if r.kind == 35:
        if r.flags != 1 or not 1 <= r.listed <= 4:
            raise ValueError('bad roster extension')
        return dict(e, type='roster', generation=r.station,
                    trains=[key(*KEY.unpack_from(raw, 28 + i * KEY.size)) for i in range(r.listed)])
    if r.kind == 32:
        if not 1 <= r.listed <= 3:
            raise ValueError('bad proposal count')
        trains = []
        for i in range(r.listed):
            run, day, score, call, flags = OFFER.unpack_from(raw, 24 + i * OFFER.size)
            if flags & 8 or flags >> 4 > 12 or (flags > 3 and r.flags != 2):
                raise ValueError('bad timetable flags')
            trains.append(dict(key(run, day), score=score, call=call, repeated=bool(flags & 1), shadow=bool(flags & 4),
                               shared_with=flags >> 4 or None, basis='usual' if flags & 2 else 'published'))
        return dict(e, type='offers', role=name(ROLE, r.flags), trains=trains)
    if r.kind == 33:
        if r.sigma_m >= 6 or r.sigma_m + r.systems > 6 or r.systems > 2 or r.view > 3:
            raise ValueError('bad window slot')
        return dict(e, type='window', train=key(r.station, r.x_m), call=r.y_m, slot=r.sigma_m,
                    first=r.measured_chain_or_unused_m, calls=r.prior_chain_m, vertices=r.age_ms,
                    branches=r.systems, reason=name(WINDOW, r.flags), context_fallback=bool(r.view & 1),
                    read_error=bool(r.view & 2))
    if r.kind != 34:
        raise ValueError('unknown journal row')
    source = name(SOURCE, r.flags)
    flags = r.sigma_m
    generation, tick, request, before, predicted, after, a, b, pos, local, updated, fraction = CHANGE.unpack_from(raw, 24)
    count = flags & 3
    if count not in (1, 2) or fraction >= 1000 or not all(map(isfinite, (before, predicted, after))):
        raise ValueError('bad route odds')
    # The single-branch wire value is a placeholder. It cannot represent a 50:50 choice.
    if count == 1:
        before = predicted = after = 0
        pos = float('nan')
    branches, peer = divmod(r.view, 16) if r.view else (count, count - 1)
    if r.view and (count != 2 or not 3 <= branches <= 6 or not 1 <= peer < branches):
        raise ValueError('bad comparison slot')
    delta = after - predicted
    return dict(e, type='odds', source=source, generation=generation, tick=tick, request=request, peer=peer,
                utc_ms=r.utc * 1000 + fraction if r.utc else None, samples=r.systems,
                branches=branches, bootstrap=bool(flags & 4), late=bool(flags & 8), replay=bool(flags & 16),
                cold=bool(flags & 32), competing=bool(flags & 64), partial=bool(flags & 128),
                before=before if count == 2 else None, predicted=predicted if count == 2 else None,
                after=after if count == 2 else None,
                first_probability=probability(after) if branches == 2 else 1 if branches == 1 else None,
                transition=predicted - before, change=delta, first=a if isfinite(a) else None,
                second=b if count == 2 and isfinite(b) else None, position=pos if isfinite(pos) else None,
                speed=delta - pos if isfinite(pos) else None, local_before=local if isfinite(local) else None,
                local_after=updated if isfinite(updated) else None)


def identity(train):
    return train['table'], train['run'], train['day']


def compare_choice(search, trains, picked):
    """Hindsight only. Compare the rider's exact key with one earlier automatic search."""
    k = identity(picked)
    ranks = [identity(t) for t in trains['published']]
    resident = k in map(identity, search['resident'])
    shadow = k in map(identity, search['shadow'])
    if resident:
        stage = 'resident'
    elif k in map(identity, trains['failed']):
        stage = 'window_failed'
    elif k in ranks:
        stage = 'published'
    elif k in map(identity, trains['proposal']):
        stage = 'proposed'
    elif k in map(identity, trains['capacity_drop']):
        stage = 'capacity_drop'
    else:
        stage = 'absent'
    rank = ranks.index(k) + 1 if k in ranks else None
    comparison = dict(query=search['query'], stage=stage, rank=rank,
                      shadow=shadow if search['origin'] == 'moving' else None)
    if rank:
        shared = trains['published'][rank - 1]['shared_with']
        if shared:
            proxy = trains['published'][shared - 1]
            comparison.update(shared_with=shared, proxy_shadow=proxy['shadow'],
                              proxy_resident=identity(proxy) in map(identity, search['resident']))
    return comparison


def report(data, out=None):
    counts, results, windows, widths, choices = Counter(), Counter(), Counter(), Counter(), Counter()
    sources = defaultdict(Counter)
    previous, current, ratios, automatic, groups = {}, {}, {}, {}, {}
    for r in slots(data):
        if r is None:
            counts['damaged_or_boundary'] += 1
            continue
        if not 31 <= r.kind <= 35:
            continue
        e = event(r)
        seq = e['sequence']
        if r.boot in previous:
            if seq <= previous[r.boot]:
                raise ValueError('duplicate or out-of-order journal sequence')
            gap = seq - previous[r.boot] - 1
            counts['missing_rows'] += gap
            if gap:
                automatic.pop(r.boot, None)
        elif seq != 1:
            counts['starts_mid_log'] += 1
        previous[r.boot] = seq
        counts[e['type']] += 1
        if e['type'] == 'odds':
            generation = (r.boot, e['generation'], e['peer'])
            if e['source'] == 'launch':
                counts['launches'] += e['peer'] <= 1
            elif generation in ratios and ratios[generation] != e['before']:
                counts['broken_odds_chains'] += 1
            ratios[generation] = e['after']
            # A wide update writes K-1 comparisons against the same
            # reference. Only a complete group defines K probabilities.
            if e['branches'] > 2:
                signature = (r.boot, e['generation'], seq-e['peer'], e['source'], e['tick'], e['branches'])
                group = groups.setdefault(signature, [])
                group.append(e)
                if e['peer'] == e['branches'] - 1:
                    if [x['peer'] for x in group] == list(range(1, e['branches'])):
                        for field in ('before', 'predicted', 'after'):
                            scores = [0] + [-x[field] for x in group]
                            peak = max(scores)
                            weights = [exp(x-peak) for x in scores]
                            total = sum(weights)
                            e[field+'_probabilities'] = [w/total for w in weights]
                        e['first_probability'] = e['after_probabilities'][0]
                        del groups[signature]
            s = sources[e['source']]
            s['rows'] += 1
            s['updates'] += e['peer'] <= 1
            s['changes'] += bool(e['change'])
            s['replayed'] += e['replay']
            s['bootstrap'] += e['bootstrap']
            s['two_branches'] += e['branches'] == 2
            s['split'] += e['speed'] is not None
        else:
            q = current.setdefault((r.boot, e['query']), defaultdict(list))
            if e['type'] == 'offers':
                q[e['role']].extend(e['trains'])
                counts[e['role']] += len(e['trains'])
            elif e['type'] == 'roster':
                q['roster'].append(e)
            elif e['type'] == 'window':
                windows[('loaded:' if e['branches'] else 'failed:') + e['reason']] += 1
                if not e['branches']:
                    q['failed'].append(e['train'])
            else:
                del current[r.boot, e['query']]
                e['shadow'] = [dict(table=t['table'], run=t['run'], day=t['day'])
                               for t in q['published'] if t['shadow']]
                if len(q['roster']) == 1 and q['roster'][0]['generation'] == e['generation']:
                    e['resident'].extend(q['roster'][0]['trains'])
                e['list_complete'] = (len(q['roster']) == int(e['branches'] > 2)
                                      and len(e['resident']) == e['branches']
                                      and len(q['proposal']) == e['proposals'] and len(q['published']) == e['published']
                                      and len(q['capacity_drop']) == e['capacity_drops']
                                      and len(e['shadow']) == e['shadow_width']
                                      and all(not t['shared_with'] or t['shared_with'] < rank
                                              for rank, t in enumerate(q['published'], 1)))
                counts['incomplete_lists'] += not e['list_complete']
                results[e['origin'] + ':' + e['result']] += 1
                if e['origin'] == 'moving' and e['result'] == 'ok':
                    widths[e['shadow_width']] += 1
                if e['first_query'] or not e['list_complete']:
                    automatic.pop(r.boot, None)
                if e['manual']:
                    earlier = automatic.pop(r.boot, None)
                    if earlier and e['origin'] in ('select', 'pin') and len(q['published']) == 1:
                        e['comparison'] = compare_choice(*earlier, q['published'][0])
                        choices[e['comparison']['stage']] += 1
                elif e['origin'] in ('moving', 'station'):
                    if e['list_complete'] and e['result'] in ('ok', 'no_match'):
                        automatic[r.boot] = e, q
                    else:
                        automatic.pop(r.boot, None)
        if out is not None:
            print(json.dumps(e, allow_nan=False, separators=(',', ':')), file=out)
    for field in ('missing_rows', 'broken_odds_chains', 'incomplete_lists'):
        counts.setdefault(field, 0)
    counts['boots'] = len(previous)
    counts['unfinished_queries'] = len(current)
    counts['unfinished_comparisons'] = len(groups)
    return dict(counts=counts, searches=results, windows=windows, moving_widths=widths,
                later_choices=choices, sources=sources)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ride', type=Path, required=True, help='private .ride or one FIELDLOG session directory')
    parser.add_argument('--events', type=Path, help='new private JSONL file with row details')
    args = parser.parse_args()
    try:
        data = collect([args.ride])[0] if args.ride.is_dir() else args.ride.read_bytes()
        if args.events:
            with open(args.events, 'x', opener=lambda p, flags: os.open(p, flags, 0o600)) as out:
                result = report(data, out)
        else:
            result = report(data)
        print(json.dumps(result, indent=2, sort_keys=True))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
