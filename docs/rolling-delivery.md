<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Send accelerometer evidence during GPS gaps

**Sidecar 1.25 and the Europe badge at `4b07d01`.** Select [Train motion · batched](phone-assist.md#share-train-motion-with-sidecar-125)
with **Requests only**. The first regular Assist contact can deliver the scores.
During a GPS gap the badge can ask for more scores every two minutes. Endurance uses the regular contacts only.

**Why two minutes?** In the 21 December development replay, this interval kept 87% of the one-minute gain on complete forecasts.
The extra radio time fell from 14.3 to 7.0 minutes. The average score during two unexpected stops changed from 310 to 313 m.
The one-minute schedule gave earlier updates and better complete forecasts. Both schedules still gave too little coverage at several levels.
The [Pixel 10a overnight test](overnight-power.md#pixel-10a-2223-december-2026) recorded continuous motion data during sleep.
Use the paired test to measure battery use and discovery time during delivery.

## Check the link

A headless Android 16 test used the recording service and the non-wake-up accelerometer with the screen off.
A separate test build simulated three Bluetooth requests. It replaced discovery and the GATT transport with callbacks.
Each request used the motion profile and a zero GPS duration. The test lost the first write acknowledgement on purpose.

* The phone recorded 2,672 samples in 53.66 s. It completed 17 blocks and flushed the sensor at the end.
* Four packets carried 17 distinct scores and six repeats. The retry changed the packet boundaries.
  The phone received three write acknowledgements. All 17 scores matched the detector output. The phone started GPS zero times.
* A host test passed the four captured packets through the badge decoder, SD format and retry filter.
  It recovered 17 distinct intervals. Each reached the test consumer once. One packet reached the consumer without an acknowledgement.
* The [separate encoder test](../tests/check_phone_orbits.py) covers elapsed clock wrap, sensor gaps, old versions,
  lost acknowledgements, new request IDs, age limits and queue capacity.
  The [evidence test](../tests/test_evidence_contract.cpp) checks a weak quiet score, a retry and recovery after a rolling score.

The emulator had zero sensor buffer capacity. Its test checks software delivery.
Use the [screen-off procedure](imu-events.md#check-the-phone-with-the-screen-off) for the sensor cost on the phone.
Repeat it with the badge in range on a timed service. Keep the screen, charge state and GPS settings comparable.
Measure both batteries. Use the actual phone callbacks and type 36 windows to check the extra connection time.

## Compare the contact schedules

The [recorded journey](rail-trial-1221.md) used continuous accelerometer sampling.
Use the [same rail windows and sensor processing](rolling-replay.md#check-the-delivery-time) for all tests.
Take the first acceleration sample in each 20 ms bin. Place the callbacks on a 12 s grid.
The real phone can use a different sensor filter, sample rate or buffer.

The [wire replay](../tests/rolling_delivery.py) fixes the original GPS and cache opportunities.
It keeps the 65 successful contacts and two failures between the first and last eligible batches.
At each contact, take only scores available at the read. Pass them through the Java queue, C++ decoder and SD input reader.
Use the type 37 rows before the next forecast. The control omits these rows.
The host applies the same likelihood as the badge. Both explicit service choices resolved.

For extra contacts, sample the last recorded timed-route status, Endurance flag and GPS age every two seconds.
Leave 20 s free before the next recorded request. Repeat the observed cache read delays in order.
Allow 100 ms for transmission and one second from the read to link closure.
Assume successful extra contacts, sufficient charge and an available interface.
These assumptions keep the comparison paired. A live search can change the next request time.
The simulated radio times exclude the extra writes within ordinary contacts.
They measure time in the radio window. Actual current depends on the radio state and the phone.

| Schedule | Extra contacts | Extra radio time | Packets | Blocks sent of 6,093 | Median age at closure |
|---|---:|---:|---:|---:|---:|
| Ordinary | 0 | 0 s | 347 | 3,106 | 90.9 s |
| 60 s | 228 | 857.2 s | 834 | 5,942 | 40.4 s |
| 120 s | 113 | 418.0 s | 733 | 5,932 | 62.8 s |

The oldest block at closure was 187.8 s old. The 180 s limit applies at the write.
The [bounded queue](phone-assist.md#read-the-motion-packets) can lose older scores when the connection is unavailable.
The recording preserves these scores. An interval can also arrive after a new GPS anchor or a change of train.

## Score the forecasts

Compare each full distribution with the same withheld phone position. Include the receiver uncertainty.
Use the [energy score and coverage](offline-flight.md#score-the-position-distribution).
Each entry gives **mean energy score in map metres · observed coverage in percent at 50/80/90/95%**.
Prefer smaller scores and coverage close to each specified level.

Of 1,218 forecast times, 87 lacked a nearby reference and 15 shared an input.
All schedules supplied all 1,116 paired forecasts: 930 complete and 186 partial. Missing forecasts: zero.
Partial forecasts use the distribution conditional on the retained geometry. Age is time since the last position fix.
The control includes the [updated boarding model](rolling-replay.md#use-the-phone-course-during-boarding) and all recorded sources.

| Group | Pairs | Control | Ordinary | 60 s | 120 s |
|---|---:|---|---|---|---|
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 524.96 · 48.2/69.9/76.1/83.8 | 380.91 · 42.3/70.2/78.6/85.9 | 399.19 · 44.9/69.9/77.6/84.7 |
| Complete, under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.21 · 50.0/71.4/76.2/85.7 | 31.08 · 50.0/73.8/78.6/88.1 | 31.19 · 50.0/73.8/78.6/88.1 |
| Complete, 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 104.59 · 49.1/72.1/77.0/87.3 | 107.45 · 47.3/71.5/75.2/86.1 | 106.63 · 47.9/73.3/77.0/87.9 |
| Complete, 60–299 s | 552 | 509.41 · 48.4/69.9/75.2/81.0 | 511.02 · 48.4/69.2/74.6/81.0 | 385.60 · 42.2/67.8/77.5/84.8 | 417.11 · 44.6/66.5/76.1/82.6 |
| Complete, 300–599 s | 171 | 1084.57 · 46.2/73.7/84.8/91.2 | 1097.09 · 46.2/69.6/80.1/88.9 | 715.55 · 35.7/76.0/85.4/88.9 | 714.03 · 42.1/76.6/83.0/87.7 |
| Partial | 186 | 482.55 · 43.0/67.7/73.1/78.0 | 482.28 · 43.0/67.7/73.1/78.0 | 432.73 · 41.9/64.5/71.5/76.9 | 435.83 · 40.9/64.5/71.5/75.3 |
| Partial, under 10 s | 27 | 49.35 · 55.6/70.4/74.1/74.1 | 49.35 · 55.6/70.4/74.1/74.1 | 49.35 · 55.6/70.4/74.1/74.1 | 49.34 · 55.6/70.4/74.1/74.1 |
| Partial, 10–59 s | 24 | 51.43 · 50.0/79.2/87.5/91.7 | 49.38 · 50.0/79.2/87.5/91.7 | 49.96 · 50.0/79.2/87.5/91.7 | 49.96 · 50.0/79.2/87.5/91.7 |
| Partial, 60–299 s | 79 | 246.54 · 58.2/78.5/82.3/86.1 | 246.33 · 58.2/78.5/82.3/86.1 | 218.36 · 59.5/70.9/78.5/86.1 | 221.04 · 55.7/70.9/79.7/86.1 |
| Partial, 300–599 s | 55 | 1178.13 · 12.7/47.3/54.5/63.6 | 1178.43 · 12.7/47.3/54.5/63.6 | 1050.78 · 7.3/47.3/54.5/60.0 | 1057.43 · 9.1/47.3/52.7/54.5 |
| Partial, 600 s or more | 1 | 2913.40 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 |

At 120 s the complete score fell by 23.5%. The largest gain came at fix ages of 300 to 599 s.
With a fix less than a minute old, the complete score rose slightly.
For partial forecasts the mean score fell by 9.7%. Coverage fell at all four levels.
The 55 partial cases at 300 to 599 s need particular attention. Only 54.5% fell inside the 95% region.

The 28 partial forecasts after Newport gave 651.31 m in the control and 430.95 m at 120 s.
Both gave 71.4/100/100/100% coverage. The updated course model already preferred the correct direction.
The accelerometer changes the probability of moving. The phone GPS provides the absolute heading.

### Check the stops between calls

Use the same [approach, hold and restart windows](rolling-replay.md#check-the-delivery-time) in all comparisons.
The two holds were 11:24:46–11:27:10 and 12:19:55–12:21:13 UTC. All these pairs were complete.

| Group | Pairs | Control | Ordinary | 60 s | 120 s |
|---|---:|---|---|---|---|
| Approach | 8 | 888.63 · 0.0/50.0/50.0/62.5 | 888.63 · 0.0/50.0/50.0/62.5 | 258.37 · 37.5/50.0/62.5/100.0 | 271.08 · 50.0/50.0/50.0/87.5 |
| Both holds | 15 | 584.03 · 33.3/46.7/60.0/60.0 | 584.03 · 33.3/46.7/60.0/60.0 | 310.39 · 13.3/26.7/73.3/93.3 | 313.25 · 13.3/33.3/73.3/80.0 |
| First hold | 10 | 470.09 · 10.0/20.0/40.0/40.0 | 470.09 · 10.0/20.0/40.0/40.0 | 313.41 · 10.0/30.0/80.0/100.0 | 321.61 · 10.0/30.0/80.0/80.0 |
| Second hold | 5 | 811.91 · 80.0/100.0/100.0/100.0 | 811.91 · 80.0/100.0/100.0/100.0 | 304.36 · 20.0/20.0/60.0/80.0 | 296.55 · 20.0/40.0/60.0/80.0 |
| Both restarts | 16 | 162.67 · 12.5/50.0/68.8/75.0 | 162.67 · 12.5/50.0/68.8/75.0 | 148.84 · 37.5/62.5/68.8/75.0 | 154.16 · 25.0/62.5/68.8/75.0 |
| First restart | 8 | 206.91 · 12.5/25.0/37.5/50.0 | 206.91 · 12.5/25.0/37.5/50.0 | 208.59 · 25.0/25.0/37.5/50.0 | 208.60 · 25.0/25.0/37.5/50.0 |
| Second restart | 8 | 118.42 · 12.5/75.0/100.0/100.0 | 118.42 · 12.5/75.0/100.0/100.0 | 89.10 · 50.0/100.0/100.0/100.0 | 99.71 · 25.0/100.0/100.0/100.0 |

Both holds improved in energy score. At 120 s, the 90% region covered 11 of 15 hold positions, up from nine.
The 50% region covered two, down from five. The first restart score rose slightly.
A short stop can finish before the next contact. These positions share observations and errors.
Keep the next complete journey for independent validation.

## Repeat the test

Use the [host setup](fusion-lab.md#prepare-a-private-work-directory) and the [installed card generation](rail-trial-1221.md#add-imu-data-to-the-recorded-inputs).
Set the rail windows, holds, checked ride and references as in [the paired comparison](rolling-replay.md#repeat-the-comparison).
Use a new private directory for each schedule. The simulator writes a synthetic ride and remaps only the reference row numbers.

```sh
umask 077
python3 tests/fusion_lab.py motion "$RIDE" "$PHONE" --sync-receipts "${windows[@]}" \
    --rolling --batch-s 12 > "$WORK/batched.in"
for seconds in 0 60 120; do
    out="$WORK/links-$seconds"
    python3 tests/rolling_delivery.py "$WORK/checked.ride" "$WORK/batched.in" "$WORK/refs" \
        "$out" --interval "$seconds"
    replay --field-replay "$out/wire.ride" no-rolling < "$out/wire.refs" > "$out/positions"
    python3 tests/fusion_lab.py report "$out/positions" "${holds[@]}"
done
```

For a new ride with [measured type 37 packets](offline-flight.md#read-phone-motion), use the original checked ride and references.
Compare `all` and `no-rolling` directly. Use **Continuous GPS** with **Train motion · batched** for the validation ride.
