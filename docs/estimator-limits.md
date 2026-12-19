<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measure the cost of the badge limits

Use the [field replay inputs](field-twin.md) and the [original clock and request offsets](field-twin-coverage.md).
Use a separate host executable for each value of `-DH752_REFERENCE=N`. Supply this option to the C++ compiler.
Use a 64 MiB stack limit for the large trials. Each executable reads the same SD files and measurements.
The SD journal keeps the badge format. The test uses a text file for the larger forecasts.

| N | Change from the field build |
|---:|---|
| 0 | Badge limits |
| 1 | Load up to 12 distinct moving services from the first page. The field model uses up to six and adapts to their search weights. |
| 2 | Increase the graph beam from 6 to 12, visits from 64 to 256, graph windows from 24 to 96 and road storage by a factor of four. |
| 4 | Split each of the 24 motion cells in two. Keep the same linear prior between knots. |
| 8 | Retain four times the position and radio history. Keep the same time and service rules. |
| 15 | Apply all four changes. |

These models still have a bounded search, graph and history. Treat them as sensitivity tests.
The field control reproduced all 861 recorded scores and all 38,830 simulated score and missing rows at their logged precision.

```sh
replay --field-reference "$WORK/checked.ride" < "$WORK/refs" > "$WORK/$N.record"
replay --field-reference < "$WORK/automatic" > "$WORK/$N.auto"
python3 tests/reference_score.py --pair "$WORK/0.record" "$WORK/15.record"
```

Repeat `--pair` once per simulated start offset to pool the results for a journey.
The script checks the times, fix ages and rider choices. It reports changes in completeness and keeps the original groups.
`Support` stores the leg, time, variant, rider choice flag, generation, proposal count, resident clocks, dated axes,
projected path count, known omitted mass, local rail mass and area mass.
The omitted fraction covers known projection losses. The search can also omit services with unknown probabilities.
The local and area columns refer to the displayed conditional distribution.

## Findings

In 87 partial recorded forecasts with a fix age of 300–599 seconds, the mean known omitted fraction fell from 25.8% to 17.4%.
Across all ages, 23 forecasts changed from partial to complete. Coverage at 80% in the 300–599 s group fell from 27.6% to 25.3%.

* Local rail supplied more than half the retained mass in 68 cases. Mean energy score fell from 2638 to 2595 m.
  Coverage changed from 20.6/35.3/55.9/60.3% to 20.6/32.4/51.5/58.8%.
* The other 19 forecasts used five service clocks. The larger model used six.
  The mean score fell from 6817 to 6045 m. Coverage changed from 0/0/0/100% to 0/0/21.1/100%.
  The mean known omitted fraction was already below 1% in this group.

Several observations share the same gap. The tests show that more storage alone leaves substantial overconfidence.
Keep the badge limits. Check motion during departures and diversions separately from branch loss.

## Scores

Each cell gives mean energy score in metres and coverage at 50/80/90/95%. The trials use identical withheld positions and receiver uncertainty.
The tables show all variants together, then the combined change by fix age. The script gives every age for each individual change.

### Recorded Nice–Shanklin

Missing for each model: 0.

| N | Complete | Partial |
|---:|---|---|
| 0 | 804.79 · 42.7/65.4/76.3/84.1 | 2480.58 · 19.6/36.3/50.6/75.6 |
| 1 | 804.78 · 42.7/65.4/76.3/84.1 | 2370.40 · 20.2/36.3/54.8/75.6 |
| 2 | 804.79 · 42.7/65.4/76.3/84.1 | 2458.78 · 20.8/33.9/50.6/75.6 |
| 4 | 863.31 · 43.1/61.9/72.3/79.2 | 2484.33 · 19.6/36.3/47.6/75.6 |
| 8 | 808.74 · 42.7/65.4/76.3/84.1 | 2480.56 · 19.6/36.3/50.6/75.6 |
| 15 | 867.80 · 43.1/61.9/72.3/79.2 | 2354.59 · 21.4/33.3/55.4/73.2 |

| Control | Fix age | Count | N = 0 | N = 15 |
|---|---|---:|---|---|
| complete | &lt;10s | 8 | 35.43 · 37.5/62.5/87.5/100.0 | 35.39 · 37.5/62.5/87.5/100.0 |
| complete | 10–59s | 113 | 99.95 · 46.0/73.5/84.1/91.2 | 104.55 · 46.9/71.7/84.1/90.3 |
| complete | 60–299s | 349 | 597.26 · 42.7/61.9/72.8/81.7 | 628.90 · 43.3/61.9/72.2/79.9 |
| complete | 300–599s | 166 | 1309.53 · 51.2/69.9/78.3/86.1 | 1287.29 · 51.2/69.9/76.5/83.7 |
| complete | 600s+ | 57 | 2110.76 · 12.3/57.9/75.4/77.2 | 2738.82 · 12.3/19.3/35.1/36.8 |
| partial | 10–59s | 8 | 58.05 · 75.0/87.5/100.0/100.0 | 55.37 · 75.0/87.5/100.0/100.0 |
| partial | 60–299s | 58 | 960.90 · 20.7/44.8/51.7/84.5 | 898.29 · 24.1/43.1/67.2/82.8 |
| partial | 300–599s | 87 | 3550.36 · 16.1/27.6/43.7/69.0 | 3348.39 · 16.1/25.3/44.8/67.8 |
| partial | 600s+ | 15 | 3443.95 · 6.7/26.7/60.0/66.7 | 3447.84 · 13.3/13.3/46.7/53.3 |

### Simulated Nice–Shanklin

Missing for each model: 682.

| N | Complete | Partial |
|---:|---|---|
| 0 | 1068.86 · 41.6/77.8/90.7/92.8 | 1672.97 · 48.7/68.7/78.7/84.2 |
| 1 | 1068.86 · 41.6/77.8/90.7/92.8 | 1796.18 · 48.5/67.9/78.7/83.7 |
| 2 | 1072.88 · 41.6/77.8/90.5/92.7 | 1618.08 · 48.4/69.4/79.2/84.5 |
| 4 | 1076.84 · 38.3/73.0/86.2/88.8 | 1667.73 · 48.8/68.2/78.3/83.8 |
| 8 | 1068.86 · 41.6/77.8/90.7/92.8 | 1672.97 · 48.7/68.7/78.7/84.2 |
| 15 | 1080.86 · 38.3/73.0/86.1/88.7 | 1768.20 · 48.3/68.1/78.7/83.6 |

| Control | Fix age | Count | N = 0 | N = 15 |
|---|---|---:|---|---|
| complete | &lt;10s | 58 | 55.94 · 58.6/98.3/98.3/100.0 | 55.80 · 53.5/94.8/96.5/100.0 |
| complete | 10–59s | 423 | 100.18 · 65.5/88.2/96.7/98.3 | 99.91 · 62.4/86.8/95.7/97.9 |
| complete | 60–299s | 1816 | 574.15 · 45.8/83.6/93.0/94.3 | 576.68 · 42.3/78.7/88.8/91.3 |
| complete | 300–599s | 2156 | 1385.43 · 36.1/73.8/89.2/92.1 | 1397.02 · 32.6/67.8/83.3/86.1 |
| complete | 600s+ | 159 | 5372.94 · 0.0/30.8/66.7/67.9 | 5535.87 · 0.0/32.7/62.3/64.8 |
| partial | &lt;10s | 249 | 34.42 · 83.1/96.8/98.0/98.4 | 34.59 · 82.7/96.8/98.0/98.4 |
| partial | 10–59s | 2096 | 97.37 · 67.6/87.2/93.9/97.1 | 101.25 · 66.6/86.4/93.0/96.7 |
| partial | 60–299s | 9074 | 730.13 · 50.8/70.9/81.1/86.4 | 741.07 · 51.0/70.1/81.3/86.0 |
| partial | 300–599s | 10914 | 2136.11 · 43.2/61.4/72.6/79.2 | 2182.96 · 43.0/61.8/73.3/79.1 |
| partial | 600s+ | 1163 | 7873.35 · 43.3/80.6/85.4/88.5 | 9265.18 · 38.0/73.3/78.8/80.6 |

### Simulated 13 December

Missing for each model: 867.

| N | Complete | Partial |
|---:|---|---|
| 0 | 177.71 · 54.4/78.3/80.4/84.8 | 1346.28 · 40.9/68.0/79.5/86.9 |
| 1 | 177.71 · 54.4/78.3/80.4/84.8 | 1308.33 · 42.3/69.8/82.0/88.6 |
| 2 | 177.54 · 54.4/78.3/80.4/84.8 | 1348.09 · 40.9/68.1/79.7/87.2 |
| 4 | 177.73 · 54.4/78.3/80.4/84.8 | 1350.32 · 41.2/68.1/79.7/87.7 |
| 8 | 177.71 · 54.4/78.3/80.4/84.8 | 1346.28 · 40.9/68.0/79.5/86.9 |
| 15 | 177.51 · 54.4/78.3/80.4/84.8 | 1313.82 · 42.4/70.0/82.1/89.5 |

| Control | Fix age | Count | N = 0 | N = 15 |
|---|---|---:|---|---|
| complete | &lt;10s | 5 | 15.70 · 100.0/100.0/100.0/100.0 | 15.74 · 100.0/100.0/100.0/100.0 |
| complete | 10–59s | 18 | 134.36 · 55.6/72.2/72.2/72.2 | 134.27 · 55.6/72.2/72.2/72.2 |
| complete | 60–299s | 23 | 246.87 · 43.5/78.3/82.6/91.3 | 246.51 · 43.5/78.3/82.6/91.3 |
| partial | &lt;10s | 119 | 29.69 · 87.4/93.3/99.2/99.2 | 29.43 · 86.5/93.3/99.2/100.0 |
| partial | 10–59s | 791 | 69.80 · 61.3/82.0/91.5/96.1 | 71.25 · 60.6/82.2/91.9/96.5 |
| partial | 60–299s | 3196 | 547.24 · 40.7/68.7/80.4/88.2 | 547.29 · 41.6/69.4/82.0/89.7 |
| partial | 300–599s | 3483 | 1561.94 · 35.7/65.6/78.0/85.3 | 1538.05 · 38.4/68.0/81.0/89.4 |
| partial | 600s+ | 1538 | 3276.70 · 38.8/63.0/73.4/82.3 | 3137.30 · 40.0/68.1/78.8/85.0 |
