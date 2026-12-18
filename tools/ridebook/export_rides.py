# SPDX-License-Identifier: GPL-3.0-only
"""Export verified ride summaries from the serial j output or an SD ride log."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import struct
import sys
import zlib

TABLE = Path(__file__).resolve().parents[2]/'examples/field-atlas/zurich-chur/rides/corridor.rdt'


def stations(table):
    p = Path(table).read_bytes()
    magic,crc,_,_,_,days,stops,runs,calls,strings = struct.unpack_from('<4sIIIQ5H',p)
    off = 34+8*days; s = off+18*stops+13*runs+6*calls
    if magic!=b'RDT1' or crc!=zlib.crc32(p[8:]) or len(p)!=s+strings: raise ValueError('station table checksum or length')
    result = {}
    for i in range(stops):
        k,_,_,_,name = struct.unpack_from('<IiiiH',p,off+18*i)
        result[k] = p[s+name:p.index(0,s+name)].decode('latin1')
    return result


def decode(raw,names):
    if len(raw)<64: raise ValueError('short ride')
    magic,n,visits,ls,seq,utc,date,run,feed = struct.unpack_from('<4sHBBIQIIQ',raw)
    if magic!=b'TRP1' or visits>48 or ls>31 or n!=len(raw) or n!=64+ls+13*visits or zlib.crc32(raw[:-4])!=int.from_bytes(raw[-4:],'little'):
        raise ValueError('ride checksum or length')
    elapsed,observed,moving,dwell,p50,p90,p95,extra = struct.unpack_from('<4I4H',raw,36)
    stops=[]
    for k,start,span,flags in struct.iter_unpack('<IIIB',raw[60+ls:-4]):
        stops.append(dict(station_id=k,name=names.get(k),start_s=start,observed_dwell_s=span,
                          arrival_seen=bool(flags&1),departure_seen=bool(flags&2)))
    return dict(sequence=seq,start_utc=datetime.fromtimestamp(utc,timezone.utc).isoformat() if utc else None,
                service_date=date or None,service=raw[60:60+ls].decode('latin1') or None,run=None if run==0xffffffff else run,
                timetable_tag=f'{feed:016x}',elapsed_s=elapsed,observed_s=observed,moving_s=moving,missing_s=elapsed-observed,
                station_dwell_s=dwell,moving_kmh_bins={k:(None if v==65535 else v) for k,v in zip(('p50','p90','p95'),(p50,p90,p95))},
                stations=stops,additional_visits=extra)


def export(lines,names):
    rides={}
    for line in lines:
        _,mark,value=line.strip().partition('TRP1 ')
        if mark and value!='end':
            r=decode(bytes.fromhex(value),names);rides[r['sequence']]=r
    return dict(station_and_timetable_source='https://opentransportdata.swiss',rides=[rides[k] for k in sorted(rides)])


def replay_window(data):
    """Use the badge's two Station records. Keep receiver coordinates private."""
    stops = []
    for name, lat, lon, utc, tick, source in struct.iter_unpack('<40siiIII', data):
        if (not name[0] or name[-1] or not utc or source not in (1, 2)
                or abs(lat) > 9000000 or abs(lon) > 18000000):
            return None
        stops.append(dict(name=name.partition(b'\0')[0].decode('latin1'), tick_ms=tick,
                          time_utc=datetime.fromtimestamp(utc, timezone.utc).isoformat(),
                          source='measured' if source == 1 else 'timetable'))
    start, end = stops
    if start['time_utc'] >= end['time_utc'] or not 0 < (end['tick_ms']-start['tick_ms']) % 2**32 < 2**31:
        return None
    return {'from': start, 'to': end}


def archive(path):
    """Read the immutable RTJ1 header and its optional checked station cache."""
    with path.open('rb') as f:
        header = f.read(4096)
    if len(header) != 4096:
        raise ValueError('short journey header')
    tag, seq, _, frames, visible = struct.unpack_from('<4s4I', header)
    crc, = struct.unpack_from('<I', header, 4092)
    if (tag != b'RTJ1' or not seq or visible > frames or path.stat().st_size != 4096 + frames*16
            or zlib.crc32(header[:-4]) != crc):
        raise ValueError('journey header checksum or length')
    size, = struct.unpack_from('<H', header, 28)
    ride = decode(header[24:24+size], {})
    if ride['sequence'] != seq:
        raise ValueError('journey sequence mismatch')
    for i, stop in enumerate(ride['stations']):
        offset = 24 + 719 + 40*i
        name = header[offset:offset+40]
        if name[-1]:
            raise ValueError('incomplete station name')
        stop['name'] = name.partition(b'\0')[0].decode('latin1') or None
    ride['between_trains_s'], = struct.unpack_from('<I', header, 2664+8)
    window = replay_window(header[3876:3996])
    cache = path.with_suffix('.BND')
    if window is None and cache.is_file():
        with cache.open('rb') as f:
            data = f.read(129)
        if (len(data) == 128 and struct.unpack_from('<I', data)[0] == crc and
                struct.unpack_from('<I', data, 124)[0] == zlib.crc32(data[:124])):
            window = replay_window(data[4:124])
    ride['replay'] = window
    return ride


def checkpoints(data):
    """Match complete TRP1 summaries to the preceding shutdown estimate."""
    from decode_flight import ROW, slots
    pose = None
    parts = []
    total = 0
    for row in slots(data):
        if row and row.kind == 22:
            pose, parts, total = row, [], 0
            continue
        if not pose:
            continue
        if (not row or row.kind != 23 or (row.boot, row.ms, row.utc) != (pose.boot, pose.ms, pose.utc)
                or row.sigma_m != len(parts) or not 1 <= row.systems <= 14
                or (total and row.systems != total) or not 1 <= row.listed <= 54):
            pose = None
            continue
        total = row.systems
        parts.append(ROW.pack(*row)[16:16+row.listed])
        if len(parts) == total:
            ride = decode(b''.join(parts), {})
            ride.update(boot=pose.boot, tick_ms=pose.ms, charge_pct=pose.receiver_tod_ms)
            yield ride
            pose = None


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--table',type=Path,default=TABLE)
    inputs=ap.add_mutually_exclusive_group()
    inputs.add_argument('--checkpoints',type=Path,nargs='+',help='Read power-down summaries from one or more .RID files')
    inputs.add_argument('--journeys',type=Path,nargs='+',help='Read saved .TRJ summaries and station replay times')
    args=ap.parse_args()
    try:
        if args.journeys:
            result=dict(rides=[archive(f) for f in args.journeys])
        elif args.checkpoints:
            result=dict(rides=[ride for f in args.checkpoints for ride in checkpoints(f.read_bytes())])
        else:
            result=export(sys.stdin,stations(args.table))
        print(json.dumps(result,indent=2,ensure_ascii=False))
    except (ValueError,OSError,struct.error) as e:ap.exit(1,f'Ride export: {e}\n')
