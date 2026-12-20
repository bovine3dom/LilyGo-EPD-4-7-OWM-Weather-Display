<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Check track choice and progress separately

The 13 long-gap badge comparisons on IC 641 cover one approach to Ventimiglia.
The control retained a path near the later fix in 10 of the 11 misses.
In nine misses, most of the probability was farther along the railway.
The speed at the start of the gap had too much influence on progress.

## Repeat the test

Use the [local graph replay inputs](graph-ranges.md#blinded-experiment).

```sh
python3 tests/check_europe_badge.py "$EDITION" --cache "$CACHE" --fast "$FAST" \
    --graph-motion "$PHONE" "$START" "$END" --ride "$RIDE"
```

Repeat `--ride` for each badge session. Omit it to use phone fixes as references.
Use [reference build 2](estimator-limits.md) with the same `--graph-motion` input to test a larger graph.
This build increases the path limit from six to twelve. It also increases storage and the search limits.

The control uses the local departure clock. A train at rest can start again.
For a moving train, the initial speed sets the centre of the progress distribution.
The second model adds a possible [running interruption](motion-windows.md#keep-one-clock-for-braking-and-recovery).
Each motion rank can brake, wait and accelerate again. The same clock supplies distance and speed for the satellite measurements.
The onset scale is 900 s. The hold scale is 60 s. The acceleration limit for the interruption is 0.35 m/s².

Both models start with the same phone fix. Each loads the track it can reach.
The model gets the raw phone signals from 120 to 135 s after the fix.
The test also scores both models with that burst withheld. All four scores use the same targets.
The report separates seeds with zero usable signals. It also shows the subset with signals and zero phone fixes during the burst.

The [probe](../tests/graph_support.h) reads the forecast after scoring. It groups targets outside the 90% region:

* **Loaded**: a track in memory passes near the target.
* **Path**: a retained path passes near it. The check includes the approach from the initial fix.
* **Cell**: a distance interval with positive probability reaches the area. A stationary point can carry probability too.
* **Ahead**: over half of the total mass lies beyond the last passage near the target on the respective paths.
  **Behind** uses the first passage. A path that misses the area contributes to neither count.

Use the [field gap](field-twin.md#identify-errors-during-a-gap) reporting radius of 100 m plus three receiver standard deviations.
The probe samples each path at intervals of two metres near the boundary. The radius applies only to the report.
Parallel tracks can pass through the same area. Proximity alone gives limited information about the exact track.
The omitted fraction measures prior mass lost during projection. The forecast distributes probability across the retained paths.

## Results from 20 December 2026

The badge supplied the withheld observations on 13 December: IC 641 from 15:04 to 19:07 UTC and IC 21 from 09:50 to 10:56 UTC.
The sleeper and UK tests use the phone as the reference. These tests share receiver errors with the inputs.
The sleeper interval was 18:00 UTC on 16 December to 05:55 UTC on 17 December.
The UK interval was 15:00 to 16:36 UTC on 17 December.

Each cell gives the mean energy score in map metres and coverage at 50/80/90/95% in percent.
The scores include receiver uncertainty. Age is the time since the seed. Each interval spans 30 s.
A partial pair has incomplete track support in at least one model.
The control missed one sleeper forecast at 600 s. All other missing counts were zero.

| Train | Age (s) | Pairs | Partial | Control with burst | Interruption with burst |
|---|---:|---:|---:|---|---|
| IC 641 | 150 | 25 | 24 | 645.89 · 16/40/52/60 | 373.91 · 36/72/80/84 |
| IC 641 | 300 | 23 | 22 | 1306.43 · 21.7/30.4/52.2/60.9 | 928.59 · 21.7/56.5/73.9/91.3 |
| IC 641 | 600 | 13 | 13 | 4480.16 · 0/7.7/15.4/15.4 | 2367.62 · 23.1/69.2/84.6/84.6 |
| IC 21 | 150 | 38 | 34 | 834.75 · 44.7/63.2/65.8/71.1 | 727.59 · 50/68.4/73.7/81.6 |
| IC 21 | 300 | 28 | 28 | 1604.07 · 17.9/42.9/46.4/60.7 | 1132.46 · 42.9/71.4/89.3/92.9 |
| IC 21 | 600 | 21 | 21 | 4310.98 · 4.8/38.1/57.1/76.2 | 2340.13 · 14.3/71.4/76.2/100 |
| Sleeper | 150 | 1246 | 551 | 192.77 · 36.5/71.8/82.2/87.4 | 151.79 · 41.4/77.2/86.4/90.7 |
| Sleeper | 300 | 1232 | 787 | 896.27 · 38.4/65.6/75.1/80.3 | 803.34 · 39.4/72.9/84.7/91.5 |
| Sleeper | 600 | 1206 | 1109 | 2768.11 · 41/61.5/68.5/72.4 | 2730.20 · 45.5/73.8/81.2/84.8 |
| UK | 150 | 76 | 69 | 412.58 · 43.4/55.3/68.4/72.4 | 353.11 · 50/61.8/77.6/85.5 |
| UK | 300 | 66 | 66 | 1703.89 · 21.2/48.5/54.5/60.6 | 1420.20 · 33.3/65.2/80.3/83.3 |
| UK | 600 | 49 | 49 | 6121.93 · 18.4/51/51/53.1 | 5631.04 · 24.5/59.2/71.4/75.5 |

### Withhold the burst on the same seeds

These controls use the badge references in the first table. The phone supplied fixes during each burst.
The replays use only its raw signals after the seed.

| Train | Age (s) | Pairs | Control, burst withheld | Interruption, burst withheld |
|---|---:|---:|---|---|
| IC 641 | 150 | 25 | 952.99 · 20/20/28/32 | 875.07 · 20/24/36/76 |
| IC 641 | 300 | 23 | 1620.39 · 8.7/26.1/34.8/34.8 | 1303.89 · 13/52.2/87/87 |
| IC 641 | 600 | 13 | 5400.46 · 0/0/15.4/15.4 | 3698.49 · 0/0/15.4/53.8 |
| IC 21 | 150 | 38 | 1102.27 · 39.5/55.3/65.8/65.8 | 1088.33 · 39.5/60.5/68.4/76.3 |
| IC 21 | 300 | 28 | 1786.62 · 35.7/57.1/60.7/60.7 | 1510.32 · 50/82.1/89.3/92.9 |
| IC 21 | 600 | 21 | 4447.57 · 33.3/61.9/76.2/85.7 | 3189.12 · 23.8/61.9/71.4/100 |

At 600 s on IC 641, each change alone kept two targets inside the 90% region. Together they covered 11.
The raw signals can favour a slower path only if that path has probability at measurement time.
At 300 s, adding the burst to the interruption model reduced the score and reduced 90% coverage from 87% to 74%.
Check both measures at each age.

### Use signals during a position outage

These sleeper trials use later phone positions. The phone supplied zero fixes during each 15 s burst.
Both columns use the interruption model. Each model supplied every forecast in this subset.

| Age (s) | Pairs | Partial | Burst withheld | Burst used |
|---|---:|---:|---|---|
| 150 | 12 | 8 | 716.39 · 33.3/66.7/66.7/100 | 460.66 · 66.7/75/83.3/100 |
| 300 | 18 | 16 | 1076.11 · 66.7/94.4/94.4/94.4 | 838.05 · 72.2/94.4/94.4/94.4 |
| 600 | 18 | 18 | 2975.14 · 61.1/88.9/94.4/94.4 | 2776.54 · 44.4/83.3/88.9/94.4 |

Each burst uses all available signals. The satellite count can vary within a burst.
Use the [two-satellite control](graph-ranges.md#blinded-experiment) to test a single pair separately.

### Diagnose the 600–629 s forecasts

The counts below refer to control forecasts outside the 90% region. The omitted fraction is the mean over all paired forecasts.

| Train | Omitted | Outside | Loaded | Path | Cell | Ahead | Behind |
|---|---:|---:|---:|---:|---:|---:|---:|
| IC 641 | 22.09% | 11 | 11 | 10 | 5 | 9 | 1 |
| IC 21 | 78.48% | 9 | 8 | 8 | 7 | 8 | 0 |
| Sleeper | 29.46% | 380 | 269 | 227 | 160 | 116 | 55 |
| UK | 79.99% | 24 | 12 | 9 | 8 | 1 | 3 |

On IC 641 the seeds ran from 18:50:22 to 18:56:00 UTC. The targets ran from 19:00:25 to 19:06:01 UTC.
One seed reported 152 km/h with 253 m horizontal accuracy. It accounted for 38% of the score reduction.
A sensitivity check used the other 12 partial pairs. The scores were 3679.78 · 0/8.3/16.7/16.7 and 2266.65 · 16.7/66.7/83.3/83.3.
The main comparison retains every seed.

The larger graph reduced the mean omitted fraction on IC 641 to 10.30%. The same 11 targets remained outside the 90% region.
On IC 21 it recovered five misses. In the UK, the loaded tracks passed near the target in 12 of 24 misses.
Check the graph frontier and competing exits separately on that route.

| Larger graph, control | Age (s) | Pairs | Partial | Mean score and coverage |
|---|---:|---:|---:|---|
| IC 641 | 150 | 25 | 17 | 640.45 · 16/40/52/60 |
| IC 641 | 300 | 23 | 21 | 1321.94 · 21.7/30.4/47.8/60.9 |
| IC 641 | 600 | 13 | 12 | 4526.45 · 0/0/15.4/15.4 |
| IC 21 | 150 | 38 | 34 | 828.69 · 44.7/65.8/68.4/73.7 |
| IC 21 | 300 | 28 | 28 | 1588.84 · 25/46.4/57.1/60.7 |
| IC 21 | 600 | 21 | 21 | 3928.10 · 19.0/76.2/81.0/85.7 |

## Check the initial speed

At 18:52:36 UTC the phone reported 42.23 m/s with a speed uncertainty of 7.31 m/s.
It reported a bearing uncertainty of 11.4°. One second later it reported 28.14 m/s with a speed uncertainty of 8.03 m/s.
The speed difference exceeds the braking capacity of the train. The second sample stays outside the forecast inputs.

Across all 13 seeds, reported speed uncertainty ranged from 0.59 to 7.31 m/s. Bearing uncertainty ranged from 0.5° to 180°.
The 18:56:00 UTC seed had the smallest uncertainties for speed and bearing. The control still put most probability beyond the target.
A good measurement of 80 km/h at departure can precede a slow approach to the next station.

[Sidecar](../android/rail-sidecar/src/org/railbadge/sidecar/Events.java) records both uncertainties.
The [Assist packet](../android/rail-sidecar/src/org/railbadge/sidecar/AssistPacket.java) sends position accuracy, speed and bearing.
The [local tracker](../tools/field_atlas/tracker.hpp) starts a new track hypothesis with speed variance 4 m²/s².
Its initial speed standard deviation is 2 m/s for both precise and uncertain measurements.

Test receiver uncertainty and a possible change in train speed separately.
One describes the measurement at the start of the gap. The other describes motion during the gap.
Keep the measured speed and bearing. Compare a range of possible initial speeds and headings using the reported uncertainties.
Use the same withheld observations and the same raw signals to score the change.

## Check the full journey

Use `search-cycle` in the [field motion replay](motion-windows.md). This comparison changes the local motion law only while the badge searches for a route.
The service clock and the local alternatives after identification keep their field settings.
The recorded Nice–Shanklin replay uses the actual Assist replies and rider choices.
The journal supplied zero local graph range updates on this ride. The graph tests above simulate a new Assist exchange.

| Recorded pair | Fix age | Count | Control | Search cycle |
|---|---|---:|---|---|
| Complete | All | 693 | 804.79 · 42.7/65.4/76.3/84.1 | 804.79 · 42.7/65.4/76.3/84.1 |
| Partial | 10–59 s | 8 | 58.06 · 75/87.5/100/100 | 58.06 · 75/87.5/100/100 |
| Partial | 60–299 s | 58 | 957.85 · 20.7/44.8/51.7/84.5 | 957.47 · 20.7/44.8/51.7/84.5 |
| Partial | 300–599 s | 87 | 3546.03 · 16.1/27.6/43.7/69.0 | 3544.56 · 16.1/27.6/43.7/69.0 |
| Partial | 600 s+ | 15 | 3442.66 · 6.7/26.7/60/66.7 | 3442.24 · 6.7/26.7/60/66.7 |
| Partial | All | 168 | 2477.17 · 19.6/36.3/50.6/75.6 | 2476.24 · 19.6/36.3/50.6/75.6 |

Both models supplied all 861 forecasts. Only 65 scores or ranks changed at the recorded precision.
The complete results agreed in every age group.

The [automatic replay](motion-coverage.md) used ten search offsets on IC 641. Each model missed 188 forecasts.
Only 39 of 6,922 partial pairs changed at the recorded precision. At 600 s and above, all 979 pairs agreed.
Their score and coverage were 3175.17 · 21.1/49.0/63.0/75.4 for both models.

The overlapping windows measure the local motion law. Several windows share the same stop.
Keep this change in replay. Use the next whole journey to test progress with actual Assist bursts before and after identification.
