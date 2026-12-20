#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay Assist epochs with the current encoder and acknowledged orbit pages.

Restrict the input to raw measurements that have an Assist callback. Compare
availability at receipt and after a forecast arrives. Print aggregate counts.
"""
import argparse
from collections import deque
from pathlib import Path
import subprocess
import tempfile

from check_phone_orbits import ROOT, encoder
from phone_gnss import checkpoints
from range_replay import forecast, locked_epoch


def replay(path, work):
    events, inputs, pages = [], [], {}
    recent = deque(maxlen=32)
    callbacks = deque(maxlen=32)
    missing = locks = 0

    def include(sample, callback):
        nonlocal locks
        utc = callback['utcMs']
        _, rows = locked_epoch(sample)
        mask = sum(1 << (m['sv']-1) for m in rows)
        if mask != callback['locks']:
            raise ValueError('Mismatch between the raw measurements and the Assist lock mask')
        locks += len(rows)
        inputs.append(f'epoch {len(rows)} {utc}')
        events.append(len(rows)+1)
        for m in rows:
            inputs.append('code {sv} {txNs} {offsetNs} {txSigmaNs} {cn0} {rateMps} {rateSigmaMps} {state}'.format(**m))

    # The logger and the Assist service receive separate Android callbacks.
    with path.open('rb') as f:
        for r in checkpoints(f):
            if not r:
                continue
            if r['type'] == 'assistReply' and 'forecastCasic' in r:
                pages[r['id']] = forecast(r)
            elif r['type'] == 'assistEnd' and r.get('ack') and r['id'] in pages:
                events.append(pages.pop(r['id'])[4:])  # zero length + page
            elif r['type'] == 'raw':
                callback = next((p for p in callbacks if p['timeNs'] == r['clock']['timeNs']), None)
                if callback:
                    callbacks.remove(callback)
                    include(r, callback)
                else:
                    recent.append(r)
            elif r['type'] == 'assistCodes' and r['locks']:
                sample = next((p for p in reversed(recent) if p['clock']['timeNs'] == r['timeNs']), None)
                if sample:
                    recent.remove(sample)
                    include(sample, r)
                else:
                    missing += len(callbacks) == callbacks.maxlen
                    callbacks.append(r)
    wire = subprocess.run(encoder(work), input='\n'.join(inputs).encode(), check=True, stdout=subprocess.PIPE).stdout
    payload, pos = bytearray(), 0
    for event in events:
        if isinstance(event, bytes):
            payload.extend(event)
        else:
            for _ in range(event):
                end = pos+wire[pos]+1
                payload.extend(wire[pos:end])
                pos = end
    assert pos == len(wire)
    print(f'{locks} GPS L1 locks, {missing+len(callbacks)} unmatched Assist callbacks', flush=True)
    reader = work / 'locks'
    subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                    ROOT / 'tests/test_phone_orbits.cpp', '-o', reader], check=True)
    subprocess.run([reader, 'locks'], input=payload, check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    with tempfile.TemporaryDirectory() as work:
        replay(parser.parse_args().log, Path(work))
