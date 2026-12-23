<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Live service trial, 19 December 2026

The [joint trial](clock-and-assist-trial.md) uses this wider filter as its control.
Keep the next complete journey for validation.
The recorded Nice–Shanklin journey (NS) shows better coverage before a rider choice.
The timed 13 December test shows a small loss. Both tests still show overconfidence.

## Badge configuration

The current [Europe SD build](europe-badge.md) includes the wider filter and the joint clock model.
For the original trial, use the trial revision with `PLATFORMIO_BUILD_FLAGS="-DH752_DEPARTURE_TRIAL -DH752_WIDE_TRIAL"`.
At that revision, use `-DH752_DEPARTURE_TRIAL` alone for the two-clock control.
The same SD edition and phone protocol serve both builds.

* During automatic motion, use the [effective count](route-odds.md#choose-a-service-budget) of the first six distinct departures.
  Each clock has its own schedule, motion cells, platforms and sensor likelihoods.
  A rider choice gives one dated service all the service probability. That service can have two alignments.
* Keep two windows available. Allocate each extra window in PSRAM when needed.
  Reserve space for a second journey, a rail graph and a map plane. An allocation failure records `memory` in type 33.
* Match dated keys across searches. Keep a clock while its retained calls cover the requested section.
  A smaller request can reuse a larger set. A strict expansion appends new clocks.
  Split the search mass of the old set in proportion to its existing probabilities.
  Replay the retained fixes, network positions and code observations on the added clocks.
  A replacement set starts a new generation from the search and retained observations.
  Earlier turns and terrain panels outside the buffers can then lose their effect.
* Use one distribution for the marker, ribbon, evidence page and stored forecast.
  Keep log odds relative to slot zero. Normalise all resident clocks together at query time.
  When some clocks lack a likelihood, assign them the mean likelihood of the supported clocks, weighted by prior probability.
  This preserves their combined mass. A missing projection makes the forecast partial.

Use the `h752_search` build for the [USB probe](../firmware/atlas_pro/src/wide_probe.inc).
The `h752_europe` travel build uses the same search algorithm.
The probe uses a private journey, synthetic measurements and a private journal.
Connect USB power. Wait for the SD map to load and for the phone radio to finish.
Send `l` and check `ROUTELOG` for the configured budget and current resident count.
Send `!win2` and `!win6` separately. Wait for `WIDEBENCH end` after each command.
With `h752_search`, `!win6` compares the original scan with the [time masks](atlas-accelerators.md#motion-page-time-masks).
Repeat in reverse order. A busy reply permits a retry.
Each run clears the software tile caches, does a moving search, then repeats the search with the cache warm.
It times 16 projections and a second GPS update per pass. The projection time excludes the display driver.
Check `loaded`, `mass_ppm`, `frames`, `lost`, free PSRAM and the stack watermark.

### Search responsiveness on 20 December

Send `!step` to repeat the six-clock budget test with application work between SD reads.
The search uses the private journey. The display continues to use the rider's live distribution.
`SLICE` reports the number of service calls, the longest gap outside those calls,
time to the first clock read, total service time, UART drains, map samples and frame submissions.

The Waterloo search selected five clocks from 256 candidates. All four passes
gave seven paths, equal sequential and dual-core distributions, and zero lost audit records.
The SD card had the station accelerator. The [motion files](atlas-accelerators.md#timetable-pages)
were on the build host.

| Badge test, two passes per state | Cold | Warm |
|---|---:|---:|
| Original search, `4ed3a9d` | 3.114–3.116 s | 0.819–0.822 s |
| Section cursor, `c54ae07` | 2.923–2.926 s | 0.603–0.605 s |
| Cursor and application work, `abb304c` | 3.379–3.433 s | 0.727–0.732 s |
| Live map samples during each search | 73–74 | 15 |
| Longest gap outside service calls | 55–59 ms | 36 ms |

The last two rows apply to `!step`. A sample can leave the ink unchanged.
The total search time includes the live map and receiver work.
A touch can interrupt a live lookup. The next lookup reuses the recorded measurement.
The picker holds the retry until the rider closes the list.
When a search adds clocks, the marker continues to use the previous complete set during reads.
When a replacement needs the storage of the old clocks, the display holds the last complete marker.
Receiver input continues in both cases. The private probe measures first acquisition.

### ESP32-S3 measurements

Build `9c444ad` ran on the badge with its Europe card. The same moving search proposed 256 services.
The adaptive plan requested five clocks. The two-clock control had two motion paths. Five clocks produced seven paths.
Run order was 2, 5, 5, 2, 2, 5 clocks. Each command gave one cold and one warm pass.
The table gives means of three searches per cache state, 96 projections and six GPS updates per build configuration.

| Measurement | Two clocks | Five clocks |
|---|---:|---:|
| Cold search time | 2.456 s | 3.118 s |
| Cold SD bytes | 2,474,496 | 2,933,248 |
| Warm search time | 2.379 s | 3.025 s |
| Warm SD bytes | 2,358,784 | 2,805,248 |
| Mean position projection | 7.94 ms | 36.76 ms |
| Slowest position projection | 11.99 ms | 49.03 ms |
| Second GPS update | 10.66 ms | 49.28 ms |
| Extra clock storage | 0 B | 538,080 B |

All 12 passes returned 16 visible projections and a total probability of one to six decimal places.
The smallest free PSRAM reading was 1,785,255 bytes with the live journey and the test journey allocated.
The stack watermark was 12,184 bytes. All test rows stayed in the private journal.
The live SD log passed verification after the tests. The live journal recorded zero synthetic queries.

The 40 ms map interval leaves little time for drawing when five clocks run.
In the timed trials, the last delivered fix left more than two clocks resident at 1,352 of 28,108 scored NS times.
The count on 13 December was 459 of 9,173. These counts describe the replay inputs.
Measure actual frame times during ambiguous sections of the next ride.

## Paired development results

Each pair uses the same held-out observation and receiver uncertainty.
The tables give the mean [energy score](offline-flight.md#score-the-position-distribution) in metres and observed radial coverage.
Read each arrow from two clocks to the adaptive filter. A single coverage value applies to both after rounding.
A partial pair includes at least one partial forecast.

| Input and scope | Pairs | Mean score (m) | Coverage at 50/80/90/95% |
|---|---:|---|---|
| Recorded NS, complete | 693 | 808.06 → 808.08 | 42.6/65.2/75.9/84.0 |
| Recorded NS, partial | 168 | 2950.62 → 2488.85 | 20.2/36.3/49.4/57.7 → 20.2/36.3/50.6/75.6 |
| Recorded NS, partial automatic only | 108 | 3738.61 → 3020.30 | 8.3/23.1/37.0/48.1 → 8.3/23.1/38.9/75.9 |
| Timed NS, complete | 4612 | 1069.52 → 1069.52 | 41.4/77.6/90.4/92.7 |
| Timed NS, partial | 23496 | 4548.14 → 4532.47 | 46.8/65.7/75.2/80.8 → 46.9/66.0/75.9/81.5 |
| Timed 13 Dec, complete | 46 | 177.71 → 177.71 | 54.4/78.3/80.4/84.8 |
| Timed 13 Dec, partial | 9127 | 1353.41 → 1363.63 | 41.5/67.5/79.2/86.8 → 40.6/66.9/79.0/86.7 |

* **Recorded NS:** 861 paired queries, zero missing in either build. The automatic row is a subset of the partial row.
  All 693 complete queries followed a rider choice. The replay uses the same five choices and the same observations.
  The two-clock control reproduced all earlier scores and ranks at their logged precision.
  The 71 partial queries on the Waterloo leg account for the large gain.
  The wider search loaded a publication of the later choice at rank seven. The rider chose the other publication at rank eight.
* **Timed NS:** 682 missing per build. **Timed 13 Dec:** 867 missing per build.
  Each leg starts in automatic mode. Each run uses a 15-second phone window every ten minutes with a five-second warm-up.
  Start the first window at offsets 0, 60, …, 540 seconds. Pool the ten offsets separately for each journey.
  Repeated reference times are correlated. The offsets measure sensitivity to request timing.
  These trials simulate delivery from continuous phone recordings. They exclude badge radio and rider input.

The first implementation rebuilt the clocks when the requested count fell from three to two.
On NS at a 300-second offset the mean partial score rose from 3,865 m to 4,210 m.
Keeping the clocks restored it to 3,865 m.
On 13 December an overconfident preference for a regional train survived an expansion on the IC leg.
This accounts for much of the loss on that journey. Check service odds after gaps on new data.

### Age of the last fix

| Input, scope, age (s) | Pairs | Mean score (m) | Coverage at 50/80/90/95% |
|---|---:|---|---|
| Recorded NS, complete, <10 | 8 | 35.43 → 35.43 | 37.5/62.5/87.5/100.0 |
| Recorded NS, complete, 10–59 | 113 | 99.99 → 99.99 | 46.0/73.5/84.1/91.2 |
| Recorded NS, complete, 60–299 | 349 | 602.74 → 602.74 | 42.4/61.6/71.9/81.4 |
| Recorded NS, complete, 300–599 | 166 | 1312.03 → 1312.03 | 51.2/69.9/78.3/86.1 |
| Recorded NS, complete, 600+ | 57 | 2109.63 → 2109.84 | 12.3/57.9/75.4/77.2 |
| Recorded NS, partial, 10–59 | 8 | 79.59 → 58.39 | 75.0/87.5/100.0/100.0 |
| Recorded NS, partial, 60–299 | 58 | 1230.32 → 966.22 | 22.4/44.8/48.3/65.5 → 22.4/44.8/51.7/84.5 |
| Recorded NS, partial, 300–599 | 87 | 4276.43 → 3562.75 | 16.1/27.6/43.7/47.1 → 16.1/27.6/43.7/69.0 |
| Recorded NS, partial, 600+ | 15 | 3443.94 → 3443.94 | 6.7/26.7/60.0/66.7 |
| Timed NS, complete, <10 | 58 | 55.99 → 55.99 | 60.3/98.3/98.3/100.0 |
| Timed NS, complete, 10–59 | 423 | 100.30 → 100.30 | 65.7/88.4/96.7/98.3 |
| Timed NS, complete, 60–299 | 1816 | 579.77 → 579.77 | 45.3/83.1/92.4/94.2 |
| Timed NS, complete, 300–599 | 2156 | 1385.19 → 1385.19 | 35.9/73.8/89.1/91.9 |
| Timed NS, complete, 600+ | 159 | 5330.87 → 5330.87 | 0.0/30.8/66.7/67.9 |
| Timed NS, partial, <10 | 249 | 1831.26 → 1831.25 | 81.1/94.8/96.0/96.4 |
| Timed NS, partial, 10–59 | 2096 | 3243.29 → 3242.55 | 64.3/83.1/89.9/93.3 → 64.3/83.3/90.3/93.5 |
| Timed NS, partial, 60–299 | 9074 | 3426.44 → 3416.13 | 48.8/67.9/77.6/82.8 → 48.7/68.1/78.6/83.7 |
| Timed NS, partial, 300–599 | 10914 | 4142.96 → 4099.74 | 42.2/59.5/70.3/77.0 → 42.2/60.0/70.9/77.7 |
| Timed NS, partial, 600+ | 1163 | 20035.49 → 20206.39 | 36.5/67.8/71.4/74.1 → 37.4/67.9/71.2/74.0 |
| Timed 13 Dec, complete, <10 | 5 | 15.70 → 15.70 | 100.0/100.0/100.0/100.0 |
| Timed 13 Dec, complete, 10–59 | 18 | 134.36 → 134.36 | 55.6/72.2/72.2/72.2 |
| Timed 13 Dec, complete, 60–299 | 23 | 246.87 → 246.87 | 43.5/78.3/82.6/91.3 |
| Timed 13 Dec, partial, <10 | 119 | 29.76 → 29.76 | 87.4/93.3/99.2/99.2 |
| Timed 13 Dec, partial, 10–59 | 791 | 69.94 → 70.32 | 61.4/81.7/91.5/96.1 → 60.9/81.7/91.5/96.1 |
| Timed 13 Dec, partial, 60–299 | 3196 | 546.43 → 557.72 | 41.5/67.7/79.9/88.0 → 40.4/67.1/79.3/87.6 |
| Timed 13 Dec, partial, 300–599 | 3483 | 1564.66 → 1579.98 | 36.6/65.0/77.7/84.9 → 35.3/64.2/77.6/85.0 |
| Timed 13 Dec, partial, 600+ | 1538 | 3314.43 → 3316.76 | 38.7/63.0/73.4/82.9 → 38.9/63.0/73.4/82.9 |

### Strength of the GPS service likelihood

Change only the strength of the GPS evidence between competing services.
Keep the position update within each service and the alignment likelihood for a rider choice unchanged.
The following table covers the same partial pairs. Keep the original strength for the trial.

| Input | Full / half / quarter, mean score (m) | Half coverage (%) | Quarter coverage (%) |
|---|---|---|---|
| Recorded NS | 2488.85 / 2488.93 / 2489.00 | 20.2/36.3/50.6/75.6 | 20.2/36.3/50.6/75.6 |
| Timed NS | 4532.47 / 4537.00 / 4708.79 | 47.1/66.2/75.9/81.4 | 47.3/66.1/76.0/81.5 |
| Timed 13 Dec | 1363.63 / 1366.48 / 1358.76 | 42.0/67.5/79.0/86.7 | 42.5/67.8/79.1/86.9 |

## Repeat the comparison

Follow the [private replay instructions](fusion-lab.md#prepare-a-private-work-directory).
Use a new journal filename on each run.

```sh
replay --wide-trace "$WORK/wide.ride" "$WORK/checked.ride" < "$WORK/refs" > "$WORK/wide"
python3 tests/fusion_lab.py report "$WORK/wide"
python3 tools/ridebook/route_audit.py --ride "$WORK/wide.ride" --events "$WORK/decisions.jsonl"
replay --clock-power "$WORK/checked.ride" < "$WORK/refs" > "$WORK/power"
python3 tests/fusion_lab.py report "$WORK/power"
```

Check the [journal sequence](offline-flight.md#inspect-service-decisions) before interpreting service odds.
The recorded NS replay had 12 searches, 19 loaded windows and 7,373 comparisons.
It had zero missing rows, incomplete lists or broken odds chains.

For the phone-only comparison, use [automatic extraction](fusion-lab.md) and repeat `--leg` for each interval.
Use `--live-bank` for the two primary builds. Use `--clock-power` for the additional sensitivity checks.

```sh
for offset in 0 60 120 180 240 300 360 420 480 540; do
    python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - \
        --automatic "$offset" | replay --live-bank > "$WORK/$NAME.timed.$offset"
done
python3 tests/fusion_lab.py report --pool "$WORK/$NAME".timed.*
```
