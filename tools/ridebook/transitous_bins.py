#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fetch one Transitous timetable and its source shape mapping on the build host."""
import argparse
import datetime
import email.utils
import hashlib
import http.client
import json
from pathlib import Path
import shutil
import time
import urllib.error
import urllib.request

BASE = 'https://api.transitous.org/gtfs/data/'
FILES = ('tt.bin', 'shape_trip_offsets.bin', 'shape_offsets_idx.bin',
         'shape_offsets_data.bin', 'shapes_idx.bin', 'shapes_data.bin')
CHUNK = 64*1024*1024


def request(name, headers, method):
    req = urllib.request.Request(BASE+name, method=method, headers={
        'User-Agent': 'LilyGo-offline-rail/1.0', 'Accept-Encoding': 'identity', **headers})
    return urllib.request.urlopen(req, timeout=120)


def snapshot():
    entries = {}
    for name in FILES:
        with request(name, {}, 'HEAD') as response:
            h = response.headers
            etag = h['ETag']
            if not etag or not etag.startswith('"') or int(h['Content-Length']) <= 0:
                raise ValueError(f'Check version and size of {name}')
            entries[name] = dict(etag=etag, bytes=int(h['Content-Length']), modified=h['Last-Modified'])
    dates = [email.utils.parsedate_to_datetime(e['modified']) for e in entries.values()]
    if max(dates)-min(dates) > datetime.timedelta(minutes=15):
        raise ValueError('Wait for a complete timetable and shape import')
    return entries


def fetch(root, name, entry):
    size = entry['bytes']
    path = root/(name+'.part')
    dest = root/name
    if dest.exists():
        if dest.stat().st_size != size:
            raise ValueError(f'Check existing {name}')
        return
    with path.open('ab') as out:
        if out.tell() > size:
            raise ValueError(f'Check partial {name}')
        while out.tell() < size:
            first = out.tell()
            if shutil.disk_usage(root).free < (8 << 30)+CHUNK:
                raise OSError('Reserve 8 GiB for other jobs')
            for attempt in range(6):
                a, b = out.tell(), min(size, first+CHUNK)-1
                if a > b:
                    break
                try:
                    headers = {'If-Match': entry['etag'], 'Range': f'bytes={a}-{b}'}
                    with request(name, headers, 'GET') as body:
                        h = body.headers
                        if (body.status != 206 or h['ETag'] != entry['etag'] or
                                h['Last-Modified'] != entry['modified'] or
                                h['Content-Range'] != f'bytes {a}-{b}/{size}' or
                                int(h['Content-Length']) != b-a+1):
                            raise ValueError(f'Check snapshot identity and range for {name}')
                        while out.tell() <= b:
                            data = body.read(min(1024*1024, b+1-out.tell()))
                            if not data:
                                raise EOFError('Short transfer')
                            out.write(data)
                    break
                except (urllib.error.URLError, http.client.HTTPException, EOFError, TimeoutError, ConnectionError) as err:
                    if attempt == 5 or getattr(err, 'code', 0) in (403, 404, 412, 416):
                        raise
                    time.sleep(2**attempt)
            if out.tell() >> 30 != first >> 30 or out.tell() == size:
                print(name, out.tell(), '/', size, flush=True)
    path.rename(dest)


def stage(root):
    root.mkdir(exist_ok=True, parents=True)
    path = root/'snapshot.json'
    current = snapshot()
    print(json.dumps(current, indent=2), flush=True)
    if path.exists():
        if json.loads(path.read_text()) != current:
            raise ValueError('Use a new directory for the new import')
    elif any(root.iterdir()):
        raise ValueError('Choose an empty staging directory')
    else:
        path.write_text(json.dumps(current, indent=2)+'\n')
    for name, entry in current.items():
        fetch(root, name, entry)
    if snapshot() != current:
        raise ValueError('Check for a newer import before publishing')
    checks = []
    for name in current:
        with (root/name).open('rb') as src:
            checks.append(hashlib.file_digest(src, 'sha256').hexdigest()+'  '+name+'\n')
    manifest = root/'SHA256SUMS'
    if manifest.exists():
        if manifest.read_text() != ''.join(checks):
            raise ValueError('Local checksum mismatch. Use a clean staging directory.')
        return
    (root/'SHA256SUMS.partial').write_text(''.join(checks))
    (root/'SHA256SUMS.partial').replace(manifest)


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('destination', type=Path)
    stage(args.parse_args().destination)
