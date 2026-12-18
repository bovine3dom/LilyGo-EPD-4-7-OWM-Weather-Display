#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Index a saved flash journey against a local copy of its original FIELDLOG files."""
import argparse
from pathlib import Path
import re
import secrets
import struct
import zlib

from decode_flight import ROW, slots
from export_rides import decode
from score_cloud import unpack

HEADER = 4096
REF = struct.Struct('<4I')
SOURCES = 2664  # offsetof(history::Header, sources)
SPAN = struct.Struct('<5I')


def summary(lines, sequence):
    for line in lines:
        match = re.search(r'TRP1 ([0-9a-fA-F]+)\s*$', line)
        if match and len(match[1]) >= 128:
            raw = bytes.fromhex(match[1])
            if decode(raw, {})['sequence'] == sequence:
                return raw
    raise ValueError('Missing TRP1 summary in serial j capture')


def segments(folders):
    for folder in folders:
        if not re.fullmatch('[0-9a-fA-F]{8}', folder.name) or not int(folder.name, 16):
            raise ValueError('Supply the original eight-digit FIELDLOG folder name')
        files = sorted(p for p in folder.iterdir() if re.fullmatch(r'[0-9a-fA-F]{8}\.RID', p.name, re.I))
        if not files:
            raise ValueError(f'No recorder files in {folder}')
        for seq, path in enumerate(files, 1):
            if int(path.stem, 16) != seq:
                raise ValueError(f'Missing or repeated recorder segment before {path.name}')
            yield int(folder.name, 16), seq, path.read_bytes()


def make_index(raw, number, sources, split, token):
    """Use an explicit split in recorder order. Wall time can drift across sleep."""
    info = decode(raw, {})
    if not 0 < number <= 0xffffffff or split < 1:
        raise ValueError('Use positive ride and split numbers')
    start = struct.unpack_from('<Q', raw, 12)[0]
    if not start:
        raise ValueError('A dated summary is required to select the first forecast')
    refs = bytearray()
    spans = []
    visible = resets = 0
    for folder, seq, data in sources:
        for i, row in enumerate(slots(data)):
            if row is None:
                raise ValueError(f'Damaged recorder row: {folder:08X}/{seq:08X}.RID at {i}')
            if row.kind == 5:
                resets += 1
                if resets == split:
                    if row.flags & 64 or (row.utc and row.utc < start):
                        raise ValueError('This boundary cannot belong to the saved summary')
                    break
                continue
            if resets != split-1 or (not spans and row.utc < start):
                continue
            if not spans or spans[-1][0] != folder:
                if len(spans) == 60:
                    raise ValueError('This ride needs more than 60 recorder sessions')
                spans.append([folder, seq, i*ROW.size, seq, 0])
            spans[-1][3:] = seq, (i+1)*ROW.size
            if row.kind != 24 or (not visible and not row.flags & 4):
                continue
            if unpack(data, i, row) is None:
                raise ValueError(f'Damaged probability snapshot: {folder:08X}/{seq:08X}.RID at {i}')
            refs.extend(REF.pack(folder, seq, i*ROW.size, row.crc))
            visible += bool(row.flags & 4)
        if resets == split:
            break
    if resets != split or not visible:
        raise ValueError('Check the split number, session files and start time')
    # Match the checked RTJ1 layout in journey_archive.h. The index position
    # differs from the original NVS sequence, so renew the inner checksum.
    record = bytearray(raw)
    struct.pack_into('<I', record, 8, number)
    struct.pack_into('<I', record, len(record)-4, zlib.crc32(record[:-4]))
    header = bytearray(HEADER)
    struct.pack_into('<4s5I', header, 0, b'RTJ1', number, token, len(refs)//REF.size, visible, 0)
    header[24:24+len(record)] = record
    for i, visit in enumerate(info['stations']):
        name = f"Station {visit['station_id']}".encode('ascii')
        offset = 24+719+40*i
        header[offset:offset+len(name)] = name
    struct.pack_into('<I', header, SOURCES, len(spans))
    for i, span in enumerate(spans):
        SPAN.pack_into(header, SOURCES+12+SPAN.size*i, *span)
    struct.pack_into('<I', header, HEADER-4, zlib.crc32(header[:-4]))
    return bytes(header+refs)


def usb_request(raw, folder, split):
    """Use a local checksum to identify the same summary and SD session on the badge."""
    if not 1 <= split <= 99:
        raise ValueError('USB supports split numbers 1 to 99')
    sequence = decode(raw, {})['sequence']
    crc = zlib.crc32(raw)
    seen = 0
    for session, _, data in segments([folder]):
        for i, row in enumerate(slots(data)):
            if not row:
                raise ValueError('Damaged recorder row')
            if row.kind == 5:
                seen += 1
                if seen == split:
                    if row.flags & 64:
                        raise ValueError('This boundary skips the saved ride')
                    crc = zlib.crc32(data[:(i+1)*ROW.size], crc)
                    return f'!j{(sequence-1)%8}{split:02}{session:08X}{crc:08X}'
        crc = zlib.crc32(data, crc)
    raise ValueError('Missing reset boundary')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('folders', type=Path, nargs='+', help='FIELDLOG session folders in recording order')
    p.add_argument('--summaries', type=Path, required=True, help='serial j text capture')
    p.add_argument('--sequence', type=int, required=True, help='original flash sequence')
    p.add_argument('--split', type=int, required=True, help='one-based type 5 boundary in these sessions')
    p.add_argument('--number', type=int, help='unused SD journey number, in decimal')
    p.add_argument('--output', type=Path, help='local staging directory')
    p.add_argument('--usb-request', action='store_true', help='print the verified import command for the Saved rides page')
    a = p.parse_args()
    raw = summary(a.summaries.read_text().splitlines(), a.sequence)
    if a.usb_request:
        if len(a.folders) != 1:
            p.error('supply one session folder for a USB import')
        print(usb_request(raw, a.folders[0], a.split))
        return
    if not a.number or not a.output:
        p.error('supply --usb-request or both --number and --output')
    data = make_index(raw, a.number, segments(a.folders), a.split, secrets.randbits(32))
    path = a.output / 'RAILTRIP' / f'{a.number:08X}.TRJ'
    path.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
    with path.open('xb') as f:
        f.write(data)
    count, visible = struct.unpack_from('<2I', data, 12)
    print(f'{path}: {count} snapshots, {visible} recorded positions, {len(data)} bytes')


if __name__ == '__main__':
    main()
