<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Check the effect of possible stops

The [Europe trial build](clock-and-assist-trial.md#repeat-the-trial) uses one interruption clock at a time.
The standard build includes `H752_DEPARTURE_TRIAL`, `H752_WIDE_TRIAL`, `H752_DUAL_CLOCKS` and `H752_JOINT_TRIAL`.
Use [Sidecar 1.22](phone-assist.md#motion-uncertainty-in-version-122) for the two motion error fields.
Earlier recordings retain the receiver noise floors.

See the [station clock update](rolling-replay.md#keep-the-wait-and-a-running-interruption-separate) for automatic boarding.
It keeps a platform wait separate from an interruption on the line. The tables here describe the earlier clock comparison.

## Predict a gap

* **During search**, give each moving trajectory a possible brake onset. The mean onset time is 900 s.
  For example, the probability of starting to brake within 120 s is about 12.5%.
  A stopped train has its own [possible departure](station-waits.md).
* **With a timetable**, use each service's probability of disruption. It starts at 8%.
  A speed and position report can change this probability. The memory time is 1,200 s.
  Within the disrupted part, the mean time to start braking is 90 s.
  The timetable controls public calls. Only running time advances the interruption clock.
  The alternative local tracks return to their ordinary speed law.
* Both cases use [the same brake, hold and recovery curve](../tools/ridebook/rail_episode.hpp).
  The hold scale is 60 s. Early brake onset and long holds share a rank.
  The added braking limit is 0.35 m/s². Short legs can absorb a partial speed reduction.
  Each trajectory can have one such event between anchors.
* A forecast, a satellite range rate and a speed measurement use the same motion ranks.
  On the local graph a satellite observation can move the median onto a stopped trajectory.
  The marker then uses that trajectory's speed. A later observation can favour a running rank again.
  A predicted hold contributes zero visits to the station log.

The [receiver model](../tools/field_atlas/motion_quality.hpp) treats speed and bearing uncertainty separately.
Add the scaled speed variance to the graph and service noise floors. Apply it at the measurement epoch, including for a delayed fix.
For a bearing standard deviation `s` in radians, scale direction contrast by `exp(-s²/2)`.
Track-axis alignment uses the second harmonic, `exp(-2s²)`, because either direction can fit.
The local search still has a finite set of directed paths. A weak heading can leave a valid exit outside this set.

For a speed contrast with scale `a`, multiply its log odds by `(v²+a²)/(v²+a²+σ²)`.
Use this rule for a stand and for the rail versus walking comparison.
Between trains, reduce the mean velocity vector with bearing uncertainty. Carry the remaining squared velocity in the position spread.
Position accuracy, speed accuracy and time correlation keep their separate roles.

## Isolate the local track model

Use [the graph replay](graph-motion.md#repeat-the-test) with `--graph-quality`.
The model gets one phone fix and the raw signals from 120 to 135 s later. It receives zero service labels.
The badge supplies independent reference fixes. Each cell gives mean energy score in map metres and coverage at 50/80/90/95% in percent.
The test uses the same references for all four arms. It includes reference receiver uncertainty.
The counts give pairs and partial pairs. All arms supplied every forecast in this table.

| Train | Age (s) | Pairs / partial | Control | Errors only | Stops only | Both |
|---|---:|---|---|---|---|---|
| IC 641 | 150–179 | 25 / 24 | 645.89 · 16/40/52/60 | 622.39 · 20/40/52/64 | 373.91 · 36/72/80/84 | 339.97 · 44/72/80/92 |
| IC 641 | 300–329 | 23 / 22 | 1306.43 · 21.7/30.4/52.2/60.9 | 1303.12 · 21.7/30.4/52.2/60.9 | 928.59 · 21.7/56.5/73.9/91.3 | 933.60 · 13/52.2/73.9/87 |
| IC 641 | 600–629 | 13 / 13 | 4480.16 · 0/7.7/15.4/15.4 | 4470.59 · 0/7.7/15.4/15.4 | 2367.62 · 23.1/69.2/84.6/84.6 | 2318.92 · 23.1/69.2/84.6/84.6 |
| IC 21 | 150–179 | 38 / 34 | 834.75 · 44.7/63.2/65.8/71.1 | 830.65 · 44.7/63.2/68.4/71.1 | 727.59 · 50/68.4/73.7/81.6 | 724.35 · 50/68.4/76.3/81.6 |
| IC 21 | 300–329 | 28 / 28 | 1604.07 · 17.9/42.9/46.4/60.7 | 1603.71 · 17.9/42.9/46.4/57.1 | 1132.46 · 42.9/71.4/89.3/92.9 | 1130.96 · 42.9/71.4/89.3/92.9 |
| IC 21 | 600–629 | 21 / 21 | 4310.98 · 4.8/38.1/57.1/76.2 | 4314.60 · 4.8/38.1/57.1/76.2 | 2340.13 · 14.3/71.4/76.2/100 | 2341.14 · 14.3/71.4/76.2/100 |

The 13 long IC 641 windows overlap on one approach. Withhold the burst on these same windows and the combined arm scores
3695.18 · 0/0/15.4/53.8. The 90% region covers two targets. With the burst it covers eleven.
For four other long IC 641 windows, the receiver supplied zero usable bursts. All four were partial.
The score rose from 1290.26 · 75/100/100/100 to 2273.47 · 100/100/100/100.
The extra stop mass can cost accuracy on an uninterrupted run. Check this case on the next journey.

## Replay the whole estimator

Use [the field replay environment](field-twin.md#replay-the-installed-model).
Repeat the automatic test at offsets 0, 60, …, 540 s. Repeat `--leg` for each rail interval.
Use a separate directory for each recording.

```sh
for offset in 0 60 120 180 240 300 360 420 480 540; do
    python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - \
        --automatic "$offset" --motion-quality > "$WORK/input"
    replay --field-clocks < "$WORK/input" > "$WORK/clocks.$offset"
done
python3 tests/fusion_lab.py report --pool "$WORK"/clocks.*
```

The simulator holds out the first second of every 15 s reference interval.
It supplies each model with the same sparse fixes from 15 s searches at ten-minute intervals.
It withholds train names, raw signals and rider choices. The report checks that all models received the same samples.

| Arm | Receiver errors | Interruption during search | Interruption on each service |
|---|---|---|---|
| `all` | Fixed | Off | Earlier instantaneous speed mixture |
| `quality` | Reported | Off | Earlier instantaneous speed mixture |
| `search` | Reported | On | Earlier instantaneous speed mixture |
| `split` | Reported | On | On |

For the recorded trip use `--field-regimes` and compare `all` with `split-cycle`.
This uses the original Assist deliveries, radio observations and rider selections.
The 16–17 December journal predates the motion error fields. It contains zero usable graph range updates.
Keep this comparison separate from the simulated searches.

## Results, 20 December 2026

Each entry gives mean energy score in map metres and coverage at 50/80/90/95% in percent.
Lower scores and coverage near the specified levels are preferable. The scores include reference receiver uncertainty.
A partial pair has incomplete support in at least one forecast.
The ten offsets reuse the same journeys. Keep the next whole rail journey for validation.
The [train windows](motion-coverage.md) exclude the walk in Milan.
Other trains are IC21 667, RE80 25519 and C3 86076.

On IC 641, the mean scores across the four arms were 1363.12, 1377.63, 1377.78 and 1325.53 m.
The improvement came from the timetable clock. For the other trains the partial scores were
1293.23, 1261.81, 1253.38 and 1265.28 m. There the search arm gave the lowest score.
On automatic Nice–Shanklin the split arm improved the partial pairs. The complete pairs had a higher score.
On the recorded trip the complete pairs improved. The partial pairs had a higher score.
Check both subsets on the next journey.

### IC 641

Missing per model: 188. Paired forecasts: 6922.

| Pair | Fix age | Count | Control | Badge build |
|---|---|---:|---|---|
| partial | all | 6922 | 1363.12 · 36.6/66.2/78.6/86.4 | 1325.53 · 41.1/70.5/83.0/89.6 |
| partial | &lt;10s | 65 | 21.97 · 87.7/90.8/100.0/100.0 | 21.25 · 90.8/93.8/100.0/100.0 |
| partial | 10–59s | 609 | 63.09 · 60.1/81.1/91.6/96.1 | 64.20 · 60.4/84.4/93.3/96.4 |
| partial | 60–299s | 2452 | 576.91 · 37.7/68.5/81.3/89.0 | 572.15 · 41.3/73.1/85.6/92.2 |
| partial | 300–599s | 2817 | 1729.71 · 34.9/66.2/78.3/85.5 | 1694.28 · 40.8/69.8/82.1/88.1 |
| partial | 600s+ | 979 | 3175.17 · 21.1/49.0/63.0/75.4 | 3022.66 · 26.3/55.8/72.0/82.8 |

### Other trains

Missing per model: 679. Paired forecasts: 2251.

| Pair | Fix age | Count | Control | Badge build |
|---|---|---:|---|---|
| complete | all | 44 | 137.67 · 56.8/81.8/84.1/88.6 | 131.77 · 59.1/81.8/88.6/97.7 |
| complete | &lt;10s | 5 | 15.70 · 100.0/100.0/100.0/100.0 | 15.59 · 100.0/100.0/100.0/100.0 |
| complete | 10–59s | 18 | 134.36 · 55.6/72.2/72.2/72.2 | 120.86 · 61.1/72.2/77.8/94.4 |
| complete | 60–299s | 21 | 169.55 · 47.6/85.7/90.5/100.0 | 168.78 · 47.6/85.7/95.2/100.0 |
| partial | all | 2207 | 1293.23 · 54.0/73.8/82.4/88.5 | 1265.28 · 55.4/74.5/85.0/91.9 |
| partial | &lt;10s | 54 | 38.97 · 87.0/96.3/98.2/98.2 | 35.60 · 92.6/96.3/98.2/100.0 |
| partial | 10–59s | 182 | 92.19 · 65.4/85.2/91.2/96.2 | 93.06 · 68.1/86.3/91.2/96.7 |
| partial | 60–299s | 746 | 450.88 · 50.4/69.0/77.2/85.3 | 444.70 · 52.1/69.6/79.2/89.5 |
| partial | 300–599s | 666 | 852.60 · 38.9/62.8/76.7/84.1 | 847.45 · 39.8/63.4/81.5/89.0 |
| partial | 600s+ | 559 | 3454.54 · 69.8/87.5/91.6/94.5 | 3358.61 · 70.5/88.4/93.7/96.1 |

### Nice–Shanklin

Missing per model: 682. Paired forecasts: 28108.

| Pair | Fix age | Count | Control | Badge build |
|---|---|---:|---|---|
| complete | all | 4612 | 1068.85 · 41.6/77.8/90.7/92.8 | 1081.19 · 42.2/79.2/92.2/93.9 |
| complete | &lt;10s | 58 | 55.94 · 58.6/98.3/98.3/100.0 | 55.83 · 58.6/98.3/98.3/100.0 |
| complete | 10–59s | 423 | 100.18 · 65.5/88.2/96.7/98.3 | 100.72 · 66.7/89.1/96.9/98.6 |
| complete | 60–299s | 1816 | 574.15 · 45.8/83.6/93.0/94.3 | 585.78 · 46.3/83.7/93.0/94.8 |
| complete | 300–599s | 2156 | 1385.43 · 36.1/73.8/89.2/92.1 | 1400.55 · 36.7/76.5/92.2/93.7 |
| complete | 600s+ | 159 | 5372.94 · 0.0/30.8/66.7/67.9 | 5391.54 · 0.0/30.8/67.9/71.1 |
| partial | all | 23496 | 1672.96 · 48.7/68.7/78.7/84.2 | 1634.57 · 49.9/72.5/83.3/87.6 |
| partial | &lt;10s | 249 | 34.42 · 83.1/96.8/98.0/98.4 | 38.92 · 83.9/96.8/97.6/98.0 |
| partial | 10–59s | 2096 | 97.37 · 67.6/87.2/93.9/97.1 | 99.09 · 68.6/88.5/95.3/97.8 |
| partial | 60–299s | 9074 | 730.13 · 50.8/70.9/81.1/86.4 | 710.61 · 52.0/74.9/85.5/89.4 |
| partial | 300–599s | 10914 | 2136.10 · 43.2/61.4/72.6/79.2 | 2063.97 · 44.4/66.0/78.7/83.7 |
| partial | 600s+ | 1163 | 7873.35 · 43.3/80.6/85.4/88.5 | 7922.79 · 43.0/80.0/85.6/88.9 |

### Recorded trip

Missing per model: 0. Paired forecasts: 861.

| Pair | Fix age | Count | Control | Badge build |
|---|---|---:|---|---|
| complete | all | 693 | 804.79 · 42.7/65.4/76.3/84.1 | 786.74 · 42.9/66.2/80.2/88.3 |
| complete | &lt;10s | 8 | 35.43 · 37.5/62.5/87.5/100.0 | 35.43 · 37.5/62.5/87.5/100.0 |
| complete | 10–59s | 113 | 99.95 · 46.0/73.5/84.1/91.2 | 99.94 · 46.9/73.5/84.1/91.2 |
| complete | 60–299s | 349 | 597.26 · 42.7/61.9/72.8/81.7 | 591.40 · 42.1/63.6/76.8/86.3 |
| complete | 300–599s | 166 | 1309.53 · 51.2/69.9/78.3/86.1 | 1271.32 · 52.4/69.9/84.9/91.6 |
| complete | 600s+ | 57 | 2110.76 · 12.3/57.9/75.4/77.2 | 2038.49 · 12.3/57.9/79.0/84.2 |
| partial | all | 168 | 2477.17 · 19.6/36.3/50.6/75.6 | 2490.25 · 20.2/36.3/50.6/76.2 |
| partial | 10–59s | 8 | 58.06 · 75.0/87.5/100.0/100.0 | 58.19 · 75.0/87.5/100.0/100.0 |
| partial | 60–299s | 58 | 957.85 · 20.7/44.8/51.7/84.5 | 966.54 · 22.4/44.8/51.7/84.5 |
| partial | 300–599s | 87 | 3546.03 · 16.1/27.6/43.7/69.0 | 3565.80 · 16.1/27.6/43.7/69.0 |
| partial | 600s+ | 15 | 3442.66 · 6.7/26.7/60.0/66.7 | 3440.83 · 6.7/26.7/60.0/73.3 |
