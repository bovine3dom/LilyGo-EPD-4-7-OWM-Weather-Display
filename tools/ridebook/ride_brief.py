#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Inspect a private ride locally. Emit at most 8 KiB of counts, elapsed times and battery statistics."""
import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import zipfile

from acquisition import clock_check, load, nav, packets, radio, segments
from channel_residuals import ResidualAudit
from decode_flight import ROW, slots
from flight_report import stationary
from endurance_report import report as power
from shadow_report import report as shadows
from sky_trace import channel_stats, device


def bundle(path):
    """Package the read-only, standard-library analysis code. Include only the named source files."""
    names = ('acquisition','card_ride','channel_residuals','decode_flight','endurance_report','flight_report','nav_health',
             'rail_shadows','raw_gnss','shadow_report','sky_trace','tunnel_windows','ride_brief')
    root = Path(__file__).parent
    with zipfile.ZipFile(path,'x') as out:
        for name in names:
            target = ('__main__' if name == 'ride_brief' else name)+'.py'
            out.writestr(zipfile.ZipInfo(target), (root/(name+'.py')).read_bytes(), zipfile.ZIP_DEFLATED)


def latest(data, image):
    """Select the contiguous suffix from boots marked by the supplied ELF hash prefix."""
    if len(image)<208 or image[0]!=0xe9 or image[32:36]!=bytes.fromhex('3254cdab'):
        raise ValueError('check the recording application image')
    first = current = None
    for i,r in enumerate(slots(data)):
        if r is None:
            continue
        if r.kind == 3:
            current = r.boot if struct.pack('<ii',r.x_m,r.y_m)==image[176:184] else None
            if current is not None and first is None:
                first = i
        if current != r.boot:
            current = first = None
    if first is None:
        raise ValueError('latest boot has no matching firmware marker; check the image or select a known slot')
    return first


def select_boot(data, boot):
    """Keep the original slot boundaries within a single run, including torn records."""
    first = last = None
    finished = False
    for i, r in enumerate(slots(data)):
        if r is None:
            continue
        if r.boot != boot:
            finished = first is not None
            continue
        if finished:
            raise ValueError('boot occurs in separate runs; select one recording')
        if first is None:
            first = i
        last = i
    if first is None:
        raise ValueError('boot absent from recording')
    return data[first*ROW.size:(last+1)*ROW.size]


def inspect(s):
    rf, events = radio(s)
    epochs, counts = packets(s)
    clock, _ = clock_check(s,epochs)
    info = nav(epochs,False)
    fixes = [r for r in s.rows if r.kind==1]
    return dict(start_slot=s.start, span_s=round(max(s.elapsed(r.ms) for r in s.rows),1),
                fixes=len(fixes), first_fix_s=round(s.elapsed(fixes[0].ms),1) if fixes else None,
                rf=rf['radio'], fades=len(events), peak_at25=rf['max_at_least_25'],
                strong_without_fix_s=round(rf['longest_observed_four_at_25_without_fix_s'],1),
                clock_candidate=clock['consistent_candidate'], sol=info['position'],
                clock_step_s=clock.get('largest_step', {}).get('change_s'),
                badge_conflict=clock.get('badge_clock', {}).get('conflict'),
                paired_max={k:v['max_both'] for k,v in info['channels'].items()},
                raw_range_frames=counts['ranges_frames'], geometry_frames=counts['sv-before_frames']+counts['sv-after_frames'])


def brief(data, first=0):
    runs = list(segments(data,first))
    if not runs:
        raise ValueError('no readable ride records in the selection')
    data = data[first*ROW.size:]
    kinds = Counter(r.kind if r else 0 for r in slots(data))
    summary = [inspect(s) for s in runs]
    end = power(data)
    spare = Counter()
    groups = list(device(runs,spare))
    sh = shadows(data)
    # Bound variable lists even if a damaged log contains thousands of short restarts.
    longest = sorted(summary,key=lambda v:-v['span_s'])[:6]
    return dict(first_slot=first, slots=sum(kinds.values()), damaged=kinds[0], segments=len(runs),
                fixes=kinds[1], rf=kinds[2], station_events=kinds[6], resets=kinds[5],
                solution_states=sum((Counter(item['sol']) for item in summary),Counter()),
                longest=sorted(longest,key=lambda v:v['start_slot']),
                endurance_sessions=len(end['sessions']), endurance=end['sessions'][-3:],
                sleeps=len(end['boot_sleeps']), before_restore=end['boot_sleeps'][-3:],
                sky=dict(epochs=sh['epochs'], invalid=sh['invalid_shadow_rows'], worst_step_us=sh['worst_step_us'],
                         by_source={k:v['epochs'] for k,v in sh['groups'].items()},
                         split_samples=sum(len(block) for block in groups),
                         gp_zero=sum(not s.gp for block in groups for s in block),
                         gl_zero=sum(not s.gl for block in groups for s in block),
                         vehicles=channel_stats(runs)))


def channel_report(data, first=0, still=None):
    """Select by badge ticks, independent of GPS lock, speed and marker drift."""
    if len(data) % ROW.size or not 0 <= first <= len(data)//ROW.size:
        raise ValueError('check the 80-byte slot boundary')
    data = data[first*ROW.size:]
    out = {}
    if still:
        start, end = still
        out['stationary'] = stationary(data, start, end)
        # Exclude each packet outside the window. Keep damaged slots as
        # boundaries so a torn frame cannot join otherwise disconnected runs.
        kept = bytearray()
        battery = sleeps = 0
        for i, r in enumerate(slots(data)):
            if r is None:
                if kept:
                    kept.extend(bytes(ROW.size))
            elif start*1000 <= r.ms < end*1000:
                kept.extend(data[i*ROW.size:(i+1)*ROW.size])
                battery += r.kind == 14 and r.systems == 1
                sleeps += r.kind == 13
        data = bytes(kept)
        observed = out['stationary']['observed_s']
        out.update(requested_s=end-start, battery_windows=battery, sleeps=sleeps,
                   receiver_coverage_pct=round(100*observed/(end-start), 2))
    audit, counts = ResidualAudit(), Counter()
    for s in segments(data):
        epochs, c = packets(s)
        audit.visit(epochs)
        counts.update(c)
    out.update(residuals=audit.summary(), raw_range_frames=counts['ranges_frames'],
               numeric_gps_ranges=counts['numeric_gps_ranges'], two_numeric_gps_frames=counts['two_numeric_gps_frames'],
               geometry_frames=counts['sv-before_frames']+counts['sv-after_frames'],
               damaged_slots=sum(r is None for r in slots(data)),
               errors={k: counts[k] for k in ('unknown_layouts','incomplete_frames','duplicate_parts','invalid_fragments')})
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture',nargs='?',type=Path,help='local .ride file or one FIELDLOG session')
    select = parser.add_mutually_exclusive_group()
    select.add_argument('--app',type=Path,help='select the latest run of the recording application')
    select.add_argument('--from-slot',type=int,default=0)
    select.add_argument('--boot',type=lambda x:int(x,16),metavar='HEX',help='select one recorded boot ID')
    select.add_argument('--bundle',type=Path,help='write a new offline Python archive')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--channels',action='store_true',help='check for distances and repeated satellite residuals')
    mode.add_argument('--still',type=int,nargs=2,metavar=('START','END'),
                      help='check channels and stationary drift in seconds since boot, including START only')
    a = parser.parse_args()
    if a.bundle:
        if a.capture or a.channels or a.still:
            parser.error('run the bundle step separately')
        bundle(a.bundle)
        return
    if not a.capture:
        parser.error('select a ride')
    data = load(a.capture)
    first = latest(data,a.app.read_bytes()) if a.app else a.from_slot
    try:
        if a.boot is not None:
            data = select_boot(data, a.boot)
        result = channel_report(data, first, a.still) if a.channels or a.still else brief(data, first)
    except ValueError as error:
        parser.error(str(error))
    output = json.dumps(result,allow_nan=False,separators=(',',':'))
    if len(output)+1 > 8192:
        parser.error('select a shorter recording')
    print(output)


if __name__ == '__main__':
    main()
