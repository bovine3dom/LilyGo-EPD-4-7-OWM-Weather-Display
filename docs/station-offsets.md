<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Does a stop predict the position of the carriage at the next stop?

Keep the position measurement at the current stop. Give the next stop its own uncertainty.
The two [journeys](assist-timing.md#recordings-and-measures) give weak evidence for a common offset along the train.
Each measured offset also includes the stopping point of the train, the map reference and receiver error.

## Measure one offset per call

Use the December 13 card, the recorded train intervals and the phone split from the Assist replay.
Use the incoming 60 m of the service route at each intermediate public call.
Measure the offset along that direction in ground metres. A positive offset is ahead of the mapped call.
Change the sign at a reversal before using the measurement for the next stop.

1. Use the input phone stream to identify visits. Select positions below 1 m/s within 300 m of the nearest mapped public call.
2. Group samples up to 15 seconds apart. Require three or more samples over at least five seconds.
3. Use the group with the most samples per call. Keep the median offset and the median single-fix uncertainty.
   Repeated measurements in one place can share the same error.
4. Pair successive public calls in time order on the same train. Require observations and track directions at both calls.
5. For each receiver, select the withheld observation closest in time to the middle of the second visit.
   Use only the time to select this observation within the visit. Keep its full position and reported uncertainty for scoring.

These selection rules apply to the diagnostic. The device keeps weak observations in the filter.
The test assumes that the train is at the call. The [full replay](station-waits.md#test-with-the-value-scheduler) also tests the probability of a stop.

## Test a shared position offset

Let `S` be the standard deviation at one stop (30 m). Let `f` be the fraction of variance shared between stops.
For a measured previous offset `x` with receiver standard deviation `r`, use the conditional Gaussian distribution:

```text
gain = f × S² / (S² + r²)
mean = gain × x
variance = S² × (1 − f × gain)
```

Distribute the result over the same possible tracks in each test. Give each track equal prior probability.
At a mapped platform, keep the full probability on the common ordered section of track. Put excess mass at the ends.
Use the [energy score](offline-flight.md#score-the-position-distribution) in two dimensions with receiver error.
Each cell gives **mean score in metres · coverage at 50/80/90/95%**. Lower scores are better.
The age is the time since the last input fix at the previous stop.

| Journey | Age | Pairs | Separate offsets | Half shared | All shared |
|---|---|---:|---|---|---|
| IC 641 | All | 7 | 49.81 · 0/43/57/57 | 48.66 · 29/29/43/43 | 65.58 · 14/14/29/29 |
| IC 641 | Below 300 s | 1 | 18.26 · 0/100/100/100 | 13.04 · 100/100/100/100 | 64.03 · 0/0/0/0 |
| IC 641 | 300–599 s | 2 | 90.43 · 0/0/0/0 | 74.31 · 0/0/0/0 | 67.99 · 0/0/50/50 |
| IC 641 | 600 s or more | 4 | 37.38 · 0/50/75/75 | 44.74 · 25/25/50/50 | 64.76 · 25/25/25/25 |
| Nice–Shanklin | All | 8 | 19.17 · 63/100/100/100 | 23.38 · 38/88/88/100 | 30.93 · 25/63/75/75 |
| Nice–Shanklin | Below 300 s | 4 | 14.90 · 75/100/100/100 | 24.59 · 50/75/75/100 | 40.10 · 25/25/50/50 |
| Nice–Shanklin | 300–599 s | 1 | 12.54 · 100/100/100/100 | 8.10 · 100/100/100/100 | 2.12 · 100/100/100/100 |
| Nice–Shanklin | 600 s or more | 3 | 27.06 · 33/100/100/100 | 26.85 · 0/100/100/100 | 28.31 · 0/100/100/100 |

IC had 10 observed calls and Nice–Shanklin had 13. All 15 pairs had a phone reference and a complete conditional forecast.
The independent IC badge receiver had zero references at these second visits.
Adjacent pairs can share a stop. A single stop can affect several rows.
The correlation between successive offsets was +0.30 on IC and −0.12 on Nice–Shanklin.
The IC offsets at Savona, Finale Ligure Marina and Albenga were −48, +59 and −28 m.

A stricter visit test (0.5 m/s, 200 m) kept all 15 pairs. Full sharing still raised both scores.
With a 60 m initial standard deviation, separate offsets scored 44.06 m on IC and 22.20 m on Nice–Shanklin.
Full sharing scored 70.04 and 33.00 m. Reserve a new journey for validation before tuning the fraction or the width.

## Separate the track choice from the stopping point

Keep every intermediate visit with mapped platform alternatives. Assume the train is at the call.
Use the same rail probabilities with a point on each rail and with 30 m of uncertainty along each rail.
This comparison uses the call alone, so the age of a previous fix has no effect.

| Journey / receiver | Calls | Point per rail | Spread along each rail |
|---|---:|---|---|
| IC phone | 3 | 77.50 · 0/0/33/33 | 69.03 · 0/33/67/67 |
| IC badge | 1 | 118.01 · 0/0/0/0 | 109.14 · 0/0/0/0 |
| Nice–Shanklin phone | 2 | 29.69 · 50/50/100/100 | 28.55 · 50/100/100/100 |

All five calls had complete conditional forecasts. Two IC calls lacked a badge reference.
The single badge observation at Voghera still lay outside the 95% region. It refers to the same visit as one phone sample.

## Repeat with the full train forecast

The host compares two projections of the same forecast. Keep the badge's service, dwell, running and track probabilities.
Run the [value scheduler](assist-value.md) once. The scheduler sees the current production forecast.
At each reference time, freeze the forecast. Score both projections before the next filter update.
Check the number of delivered positions and the age of the last measurement at every reference time.

* `point`: use the badge projection. A stop with several mapped tracks has one point on each track.
* `spread`: for a future stop on mapped tracks, use the same 30 m scale as other stops.
  Limit the scale to one tenth of the distance from the measured position along the route.
  Keep each measured stop at its observed location.
  Use five sections at −2, −1, 0, 1 and 2 times the scale with weights 1, 4, 6, 4 and 1 out of 16.
  Limit each section to the common length where [all rails remain in order](../tools/ridebook/platform_tracks.hpp).

Use five initial cooldowns for each journey. The station sample counts include the same times five times.
There were 293 distinct IC phone times, 109 IC badge times and 237 Nice–Shanklin phone times near stations.
Each table entry gives **mean energy score in map metres · coverage at 50/80/90/95%**.
The station group uses the reference within 500 m of a call. The age groups include the full route.
IC had 114 searches, 88 delivered positions and 27 cache checks. Nice–Shanklin had 414 searches, 333 positions and 105 checks.

| Journey / receiver | Group | Samples | Point | Spread |
|---|---|---:|---|---|
| IC phone | Stations | 1465 | 1814.84 · 26.3/49.0/62.3/70.6 | 1813.32 · 26.7/51.4/65.9/70.9 |
| IC badge | Stations | 545 | 92.01 · 24.0/74.7/81.7/84.2 | 91.08 · 44.6/81.3/87.2/89.4 |
| Nice–Shanklin phone | Stations | 1185 | 165.16 · 52.8/79.7/88.9/91.7 | 165.09 · 53.1/80.9/89.4/93.6 |
| IC phone | Below 300 s | 1475 | 592.28 · 38.6/63.6/73.9/79.5 | 591.74 · 39.1/64.1/75.4/79.7 |
| IC phone | 300–599 s | 1317 | 2121.91 · 41.9/62.1/72.1/80.3 | 2121.67 · 41.9/62.3/72.6/80.3 |
| IC phone | 600 s or more | 753 | 2135.88 · 30.0/54.7/71.8/81.4 | 2134.10 · 30.0/58.2/75.0/81.5 |
| IC badge | Below 300 s | 766 | 396.52 · 60.3/75.7/80.7/82.5 | 396.21 · 65.5/79.6/83.8/85.4 |
| IC badge | 300–599 s | 626 | 508.33 · 48.4/88.7/94.1/96.6 | 507.67 · 56.5/89.6/95.0/97.6 |
| IC badge | 600 s or more | 43 | 126.69 · 37.2/100/100/100 | 127.86 · 93.0/100/100/100 |
| Nice–Shanklin phone | Below 300 s | 5972 | 603.97 · 42.3/68.0/79.1/85.5 | 603.96 · 42.3/68.1/79.1/85.8 |
| Nice–Shanklin phone | 300–599 s | 5133 | 1777.53 · 31.9/56.9/70.9/76.7 | 1777.52 · 32.0/57.1/71.0/76.8 |
| Nice–Shanklin phone | 600 s or more | 906 | 2295.73 · 30.4/60.8/77.5/79.2 | 2295.73 · 30.5/60.9/77.5/79.2 |

All rows above use complete forecasts. Both projections lacked three Nice–Shanklin phone forecasts.
The 1,806 partial Nice–Shanklin forecasts scored 3775.99 · 41.4/62.8/69.2/75.6 with either projection.
All IC forecasts were complete. The oldest IC badge group had only 43 samples.
In that group, the wider forecast put 93% of observations inside its 50% region. The score also increased.

### Check the effect of individual stops

* Near Genova Piazza Principe, the IC phone score fell from 62.79 to 53.62 m. Coverage at 90% rose from 54.7 to 75.1%.
  The remaining IC phone station times scored 2132.75 and 2132.62 m. Coverage at 90% rose from 63.7 to 64.2%.
* Ventimiglia accounted for 435 of 545 IC badge station samples. The other 110 scored 182.27 and 180.91 m.
  Their coverage stayed at 46.4/73.6/75.5/75.5%.
* With Marseille Blancarde removed, the Nice–Shanklin station score rose from 150.60 to 150.81 m.
  Coverage changed from 56.6/84.4/92.7/95.7% to 56.9/84.4/92.7/95.7%.

Keep this second projection in the host test. Check a fresh journey with several large stations before a change to the badge.

## Reproduce the test

Keep all input and output files private. Follow the [Assist replay instructions](assist-timing.md#reproduce-the-test).
Replace `--live` with `--offsets` in `extract`. Pass the result through `tests/check_europe_badge.py` as usual.
Run these commands with the project job scheduler and compiler cache. Use one result file per journey.

```sh
python3 tests/station_offsets.py "$WORK/ic.offsets" "$WORK/nice.offsets"
python3 tests/station_offsets.py --speed .5 --radius 200 "$WORK/ic.offsets" "$WORK/nice.offsets"
python3 tests/station_offsets.py --scatter 60 "$WORK/ic.offsets" "$WORK/nice.offsets"
```

`P` identifies input phone measurements. `R` identifies withheld phone measurements. `B` identifies badge observations.

For the full replay, replace `--offsets` with `--platforms --budget SECONDS`.
Use 60, 180, 300, 420 and 540 seconds in turn. Pass the five outputs from each journey to `tests/assist_timing.py report`.
Use `diagnose --arm point` and `diagnose --arm spread` for the scores by call.
