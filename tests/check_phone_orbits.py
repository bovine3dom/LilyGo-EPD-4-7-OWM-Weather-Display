#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Pass a Sidecar capture through the Java encoder and the badge decoder.

Use consecutive recordings from one boot in time order. Print aggregate
errors only. The reference sees the same navigation messages as the badge.
"""
import argparse
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/ridebook'))
from badge_orbits import navigation
from decode_flight import slots
from phone_gnss import checkpoints
from phone_lnav import Broadcasts, code_epoch, unpack


def encoder(directory):
    java = ROOT / 'android/rail-sidecar'
    subprocess.run(['javac', '--release', '11', '-d', directory,
                    java / 'src/org/railbadge/sidecar/AssistPacket.java',
                    java / 'src/org/railbadge/sidecar/SignalOutbox.java',
                    java / 'src/org/railbadge/sidecar/RollingOutbox.java', java / 'test/RollingWireProbe.java',
                    java / 'test/OutboxProbe.java', java / 'test/AssistProbe.java'], check=True)
    return ['java', '-ea', '-cp', directory, 'org.railbadge.sidecar.AssistProbe', 'wire']


def rolling_wire(bridge, reader, contacts):
    """Return SD rows. Use the accepted sample mask for the transport test."""
    inputs = bytearray()
    for boot, nonce, kind, now, at, delivered, acks, blocks in contacts:
        inputs.extend(struct.pack('>IqII', nonce, now, len(blocks), acks))
        for end, score in blocks:
            inputs.extend(struct.pack('>qd', end, score))
    wire = subprocess.run([*bridge[:-2], 'org.railbadge.sidecar.RollingWireProbe'], input=inputs,
                          check=True, stdout=subprocess.PIPE).stdout
    framed = bytearray()
    i = 0
    for boot, nonce, kind, now, at, delivered, acks, blocks in contacts:
        framed.extend(struct.pack('<5I', boot, nonce, kind, at, delivered))
        start = i
        while wire[i]:
            i += 1+wire[i]
        i += 1
        framed.extend(wire[start:i])
    assert i == len(wire)
    return subprocess.run([reader, 'rolling'], input=framed, check=True, stdout=subprocess.PIPE).stdout


def check_rolling(bridge, reader):
    t = 2**32-4000
    # The first write reached the badge. Its ACK went missing. Two new
    # blocks then join those original three under a different request ID.
    data = rolling_wire(bridge, reader, [
        (7, 4, 2, t+1000, 100000, 104500, 0, [(t-6000, -.5), (t-3000, 0), (t, .5)]),
        (7, 5, 3, t+7001, 106401, 107000, 6, [(t, .5), (t+3000, -1), (t+6000, 1)]),
        (7, 6, 4, t+23000, 122000, 122900, 6, [(t+9000, .1), (t+19000, -.1)]),
        (7, 7, 4, t+90000, 189000, 189900, 6, [])])
    rows = list(slots(data))
    assert all(r.kind == 37 and r.boot == 7 for r in rows)
    assert [r.receiver_tod_ms for r in rows] == [4, 5, 6, 6]
    assert [r.candidates for r in rows] == [7, 24, 1, 1]
    assert [r.ms-r.age_ms for r in rows] == [99000, 105397, 108000, 118000]
    assert [r.date for r in rows] == [t, 2000, 5000, 15000]
    assert struct.unpack_from('5b', data, 80+28) == (-63, 0, 64, -127, 127)
    print('Rolling: seven distinct scores, three retries, clock wrap, sensor gap and SD replay passed')


def check_bursts(path, bridge, reader):
    """Use Assist callbacks only. Continuous recording has an independent GPS listener."""
    windows = {}
    with path.open('rb') as src:
        for r in checkpoints(src):
            if not r:
                continue
            if r['type'] == 'start' and not r.get('requestsOnly'):
                return
            if r['type'] == 'fix' and 'id' in r and not r['mock'] and r.get('accuracyM', 0) > 0:
                windows.setdefault(r['id'], []).append(r)
    if not windows:
        return
    inputs, expected = [], []
    for batch in windows.values():
        unique = {}
        for r in batch:
            inputs.append(' '.join(str(r.get(k, 'NaN')) for k in ('utcMs', 'elapsedNs', 'accuracyM', 'speedMps',
                          'bearingDeg', 'speedSigmaMps', 'bearingSigmaDeg')) + '\n')
            unique.setdefault(r['utcMs'], r)
        inputs.append('\n')
        last = max(unique.values(), key=lambda r: r['elapsedNs'])
        now = last['elapsedNs']//1000000+300
        expected.extend((r, now-r['elapsedNs']//1000000, r is not last) for r in unique.values())
    wire = subprocess.run([*bridge[:-1], 'bursts'], input=''.join(inputs).encode(), check=True,
                          stdout=subprocess.PIPE).stdout
    lines = subprocess.run([reader, 'bursts'], input=wire, check=True, stdout=subprocess.PIPE).stdout.splitlines()
    assert len(lines) == len(expected)

    def code(v):
        return 0 if v is None else min(255, 1+math.ceil(16*math.sqrt(struct.unpack('f', struct.pack('f', v))[0])))

    for line, (r, age, dated) in zip(lines, expected):
        utc, history, received_age, speed, bearing, sv, sb, radius = line.split()
        assert (int(utc), int(history), int(received_age)) == (r['utcMs'], dated, age)
        assert int(sv) == code(r.get('speedSigmaMps')) and int(sb) == code(r.get('bearingSigmaDeg'))
        assert abs(float(radius)/r['accuracyM']-1) < .008
        assert abs(int(speed)/100-r['speedMps']) < .0051 if 'speedMps' in r else int(speed) == 65535
        assert abs((int(bearing)*2-r['bearingDeg']+180)%360-180) <= 1.001 if 'bearingDeg' in r else int(bearing) == 255
    print(f'{len(lines)} distinct positions: {len(windows)} final, {len(lines)-len(windows)} dated, {len(wire)} framed bytes')


def compare(paths, directory):
    reader = directory / 'probe'
    subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(ROOT / 'tests/test_phone_orbits.cpp'), '-o', reader], check=True)
    bridge = encoder(directory)
    check_rolling(bridge, reader)
    retry = subprocess.run([*bridge[:-2], 'org.railbadge.sidecar.OutboxProbe'], check=True, stdout=subprocess.PIPE)
    subprocess.run([reader, 'retry'], input=retry.stdout, check=True)
    for kind in ('history', 'check', 'outcomes', 'phase', 'quality'):
        dated = subprocess.run([*bridge[:-1], kind], check=True, stdout=subprocess.PIPE)
        subprocess.run([reader, kind], input=dated.stdout, check=True)
    reference = Broadcasts()
    for path in paths:
        check_bursts(path, bridge, reader)
        inputs, expected, broadcasts = [], {}, []
        for file in paths[:paths.index(path)+1]:
            with file.open('rb') as src:
                for r in checkpoints(src):
                    if not r:
                        continue
                    if r['type'] == 'nav' and unpack(r):
                        inputs.append('nav {sv} {subId} {status} {data}'.format(**r))
                        broadcasts.append({k: r[k] for k in ('messageType', 'sv', 'subId', 'status', 'data')})
                        if file == path:
                            reference.receive(r)
                    if file != path or r['type'] != 'raw':
                        continue
                    utc, week, rows = code_epoch(r)
                    if not rows or utc is None or week is None:
                        continue
                    inputs.append(f'epoch {len(rows)} {utc}')
                    svs = {}
                    for m in rows:
                        inputs.append('code {sv} {txNs} {offsetNs} {txSigmaNs} {cn0} {rateMps} {rateSigmaMps}'.format(**m))
                        tx = m['txNs'] / 1e9
                        matches = reference.orbits.get(m['sv'], [])
                        if matches and matches[-1].valid(week, tx):
                            xyz, clock = matches[-1].transmit(tx)
                            svs[m['sv']] = (*xyz, clock)
                    if len(svs) >= 2:
                        expected[utc] = svs
        wire = subprocess.run(bridge, input=('\n'.join(inputs)+'\n').encode() if inputs else b'',
                              check=True, stdout=subprocess.PIPE).stdout
        ride = directory / 'broadcasts.ride'
        result = subprocess.run([reader, 'wire', ride], input=wire, check=True, stdout=subprocess.PIPE)
        saved = list(slots(ride.read_bytes()))
        assert all(r and r.kind == 20 for r in saved)
        assert [navigation(r) for r in saved] == broadcasts
        print(f'{len(saved)} GPS broadcasts saved byte for byte, including partial sets')
        seen = set()
        error = 0
        signals = 0
        for line in result.stdout.splitlines():
            utc, n, *values = line.split()
            t = int(utc)
            svs = expected[t]
            seen.add(t)
            assert int(n) == len(svs) == len(values)//5
            for i in range(0, len(values), 5):
                ref = svs[int(values[i])]
                error = max(error, math.dist(ref, map(float, values[i+1:i+5])))
                signals += 1
        assert seen == expected.keys() and error < 1e-4, (len(seen), len(expected), error)
        print(f'{len(seen)} epochs with a pair, {signals} matched signals; max ECEF + clock error {error:.3g} m')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('logs', type=Path, nargs='+')
    with tempfile.TemporaryDirectory() as work:
        compare(p.parse_args().logs, Path(work))
