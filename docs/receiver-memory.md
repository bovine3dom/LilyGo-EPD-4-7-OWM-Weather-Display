<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measure the persistence of receiver errors

Keep the [field settings](gps-confidence.md) for Monday. Reserve the complete journey for validation.
The 13 December tests suggest separate time scales for position and speed.
A 40 s position time and a 6 s speed time increased the mean energy score on both legs.
This setting improved the score during some short gaps on IC 641. One long outage dominates this leg.

## Measure dependence

```sh
python3 tools/ridebook/receiver_memory.py --phone "$PHONE" --badge "$RIDE" \
    --window "$START" "$END" > "$WORK/memory.json"
```

Supply the badge files in order. Repeat `--window` for separate legs. Use `--stationary` for a fixed site.
The analysis stores counts and correlations. Keep the recordings in a private directory.

* Use the measurement time. Count a cached location once. Pair receivers within 0.5 s.
  Convert horizontal offsets to ground metres. Correct small time differences with the phone velocity.
  Both receivers contribute to the observed disagreement.
* For GPS L1, select valid broadcasts from the full recording. Keep each satellite pair in a fixed order.
  Subtract the predicted range and rate. Difference the two residuals to remove the clock and drift.
  Give the pairs together one unit of weight per epoch. Keep separate series across clock discontinuities.
  The phone solution shares errors with its raw measurements. Use the horizontal velocity and assume zero vertical speed.
* Bound signed residuals smoothly. Divide a vector by the square root of its squared length plus the squared error scale.
  For code use 30 m. For rate use 2 m/s.
* For visibility, use one bit per constellation and satellite. Use the empty set for an empty complete callback.
  A missing report leaves a gap. Satellite geometry, terrain, tunnels and carriage shielding all contribute to persistence.
* Subtract each channel mean within a leg. For each lag, divide the weighted dot product by the average squared length of both vectors.
  Allow 260 ms of timing error. Split at gaps over 6.5 s, or 16.5 s for badge sky reports.
  The block count measures the number of ten-minute intervals with pairs at that lag. Adjacent pairs can share observations.

### Observed correlations

The columns give the elapsed time between paired measurements.
The last column counts ten-minute blocks at 30 s. The last two rows use a fixed site.
The four rail windows on 13 December exclude the walk in Milan.

| Recording and signal | Epochs | 6 s | 12 s | 30 s | 60 s | Blocks |
|---|---:|---:|---:|---:|---:|---:|
| 13 Dec, position difference | 807 | .899 | .767 | .454 | .211 | 9 |
| 13 Dec, speed difference | 796 | .285 | .123 | .003 | −.029 | 9 |
| 13 Dec, velocity vector difference | 727 | .365 | .150 | −.016 | −.117 | 9 |
| 13 Dec, satellite code difference | 13990 | .479 | .315 | .162 | .089 | 38 |
| 13 Dec, satellite rate difference | 12394 | .260 | .070 | −.015 | −.005 | 38 |
| 13 Dec, phone satellite identities | 19786 | .814 | .711 | .593 | .515 | 44 |
| 13 Dec, phone satellite count | 19786 | .896 | .783 | .662 | .542 | 44 |
| 16–17 Dec, satellite code difference | 42526 | .562 | .419 | .213 | .093 | 82 |
| 16–17 Dec, satellite rate difference | 40741 | .407 | .189 | .033 | −.010 | 82 |
| 16–17 Dec, phone satellite identities | 47951 | .913 | .865 | .800 | .760 | 93 |
| 16–17 Dec, phone satellite count | 47951 | .948 | .890 | .793 | .712 | 93 |
| 18–19 Dec, fixed badge position | 9432 | .984 | .959 | .874 | .762 | 21 |
| 18–19 Dec, fixed badge speed | 9432 | .579 | .438 | .276 | .168 | 21 |

The two Android network recordings had 15 callbacks and ten distinct positions by measurement time.
One position had a badge comparison. The series had zero usable lag pairs. Keep the provider memory unchanged.
An empty sky report and a missing callback have different effects in the [field replay](field-twin.md).

## Compare candidate weights

Use the [private host replay](fusion-lab.md#prepare-a-private-work-directory).
Select a known service. Repeat `--reference` for the other badge files.

```sh
python3 tests/assist_timing.py extract "$PHONE" --receiver-memory \
    --leg "$START" "$END" "$TRAIN" --reference "$RIDE" > "$WORK/inputs"
replay --assist-timing < "$WORK/inputs" > "$WORK/trial"
python3 tests/assist_timing.py report "$WORK/trial"
```

For a gap `g` between fixes from one receiver, raise each likelihood to `1 − exp(−g / time)`.
The first observation has full weight. The speed factor uses a separate time in the trials.
Setting both times to 15 s reproduced the original control.
Use the [badge input and phone reference split](gps-confidence.md#badge-fixes-on-a-selected-train).
Each row gives the mean energy score in metres and observed coverage at 50/80/90/95%, including receiver uncertainty.
The 842 paired forecasts were complete. Missing and partial counts were zero.
RE80 and C3 lacked a badge seed in the selected intervals.

| Leg | Position / speed (s) | Score · coverage |
|---|---|---|
| IC 641 | 15/15 | 10864.55 · 12.9/35.1/48.7/53.9 |
| IC 641 | 15/6 | 11114.76 · 22.3/43.3/49.6/52.3 |
| IC 641 | 40/6 | 10998.99 · 29.8/48.7/52.6/58.0 |
| IC 641 | 40/15 | 11081.00 · 32.1/46.5/52.3/55.0 |
| IC 641 | 40/40 | 11094.01 · 33.2/45.4/51.3/54.2 |
| IC 21 | 15/15 | 232.40 · 68.1/77.0/83.7/88.1 |
| IC 21 | 15/6 | 293.94 · 59.3/76.3/80.7/88.1 |
| IC 21 | 40/6 | 241.56 · 61.5/82.2/85.2/89.6 |
| IC 21 | 40/15 | 219.80 · 70.4/78.5/85.2/88.9 |
| IC 21 | 40/40 | 194.88 · 70.4/78.5/85.2/88.9 |

| Leg | Age | Count | On badge: 15/15 | Trial: 40/6 |
|---|---|---:|---|---|
| IC 641 | &lt;10s | 58 | 48.67 · 43.1/63.8/72.4/86.2 | 47.41 · 41.4/62.1/69.0/86.2 |
| IC 641 | 10–59s | 15 | 137.20 · 20.0/33.3/33.3/53.3 | 119.32 · 20.0/53.3/53.3/80.0 |
| IC 641 | 60–299s | 41 | 719.06 · 17.1/19.5/36.6/48.8 | 328.03 · 36.6/80.5/82.9/100.0 |
| IC 641 | 300–599s | 20 | 1081.68 · 20.0/65.0/100.0/100.0 | 605.32 · 100.0/100.0/100.0/100.0 |
| IC 641 | 600s+ | 573 | 13307.57 · 9.1/32.3/45.7/49.4 | 13518.65 · 26.0/43.1/47.1/50.1 |
| IC 641 | all | 707 | 10864.55 · 12.9/35.1/48.7/53.9 | 10998.99 · 29.8/48.7/52.6/58.0 |
| IC 21 | &lt;10s | 106 | 28.26 · 67.0/78.3/82.1/84.9 | 26.81 · 70.8/81.1/84.0/86.8 |
| IC 21 | 10–59s | 7 | 64.21 · 42.9/42.9/57.1/100.0 | 63.97 · 42.9/42.9/57.1/100.0 |
| IC 21 | 60–299s | 2 | 213.14 · 100.0/100.0/100.0/100.0 | 292.78 · 50.0/100.0/100.0/100.0 |
| IC 21 | 300–599s | 16 | 691.77 · 100.0/100.0/100.0/100.0 | 919.72 · 25.0/100.0/100.0/100.0 |
| IC 21 | 600s+ | 4 | 4108.74 · 0.0/0.0/100.0/100.0 | 3505.02 · 0.0/100.0/100.0/100.0 |
| IC 21 | all | 135 | 232.40 · 68.1/77.0/83.7/88.1 | 241.56 · 61.5/82.2/85.2/89.6 |

The 60–299 s group on IC 641 improved from 719 to 328 m. Coverage at 80% rose from 19.5% to 80.5%.
The 300–599 s group on IC 21 moved in the opposite direction. It contains only 16 forecasts.
Use multiple independent gaps on the next journey to check this difference.
