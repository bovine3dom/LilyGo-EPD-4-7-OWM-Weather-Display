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
