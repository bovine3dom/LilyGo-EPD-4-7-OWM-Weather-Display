<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Separate the track from the train number

At Newport two trains took the same track towards Cardiff. A position on that track gave strong evidence for the direction.
The two trains had different timetables. Each clock gave a different chance of reaching that point at that time.
A delay on the line could affect both clocks.

**Decision: remove shared timing and the zero count-weight switch.** The extra timing mixture increased the Newport position score.
A zero direct weight also removed the distinction between two different routes. The badge still uses satellite counts.
This report records the [combined boarding control](boarding-recovery.md#test-three-changes-separately) and the results at revision `4f59053`.
Use that revision for the source links and commands below.

## Share part of the timing evidence

See the [later check of the two Cardiff trains](rolling-replay.md#check-trains-on-the-same-track). It traces how a speed measurement can change the motion grid of only one train.

`CommonTrack` in `tools/ridebook/common_track.hpp` at that revision acts on the likelihood of each new GPS measurement.
[CardPassage](../firmware/atlas_pro/src/card_passage.h) keeps the full position and motion update within each train.
Use a forward measurement with a resolved location on each route. Keep the existing rules for late measurements,
initial search observations, cold clocks and ambiguous matches.

1. Get two points on each route, 120 m before and after the match. Limit the distance at a route end.
   Compare the points in travel order. Opposite directions then give a large separation.
2. For separations `a` and `b` in metres, use `Kᵢⱼ = exp(−(a² + b²) / (4 × 35²))`. Set `Kᵢᵢ = 1`.
3. Use the same lateral likelihood `Gᵢ` as the existing shared running time model.
   Set `qᵢ = priorᵢ × Gᵢ` and `dᵢ = Σⱼ Kᵢⱼ qⱼ`.
4. For different trains, set `Pᵢⱼ = f Kᵢⱼ qⱼ / max(dᵢ, dⱼ)`. Set the diagonal so each row sums to one.
   Use `f = 0.5` for `half-common` and `0.9` for `common-track`. The field value is zero.
5. For the service odds, replace each GPS likelihood `Lᵢ` with `Gᵢ Σⱼ Pᵢⱼ (Lⱼ / Gⱼ)`.
   Apply this step after the existing shared running time adjustment. Use the same operation on the position-only audit values.

The relation `qᵢ Pᵢⱼ = qⱼ Pⱼᵢ` preserves the total prior-weighted likelihood. If all conditional timing likelihoods agree,
the track likelihood ratio stays the same. A service can recover when its route separates from the others.
The [evidence tests](../tests/test_evidence_contract.cpp) also cover a weak adjustment, a change of slot order and very small priors.

## Check the automatic choice

Use the later rider selection of `GW632100` as a label. The table gives service probability in percent at receipt of each phone position.
The times identify the GPS measurements. The 13:29:50 measurement arrived about 40 s late.

| GPS time UTC | Control: selected / other | Common track: selected / other | Common track, GPS only: selected / other |
|---|---:|---:|---:|
| 13:29:27 | 1.68 / 1.68 | 1.43 / 1.43 | 1.62 / 1.62 |
| 13:29:50 | 8.48 / 36.99 | 5.60 / 36.59 | 5.85 / 5.60 |
| 13:30:37 | 0.28 / 99.40 | 5.11 / 94.62 | 45.46 / 52.88 |
| 13:37:32 | 0.10 / 99.90 | 4.80 / 95.20 | 43.65 / 56.35 |

At 13:30:37 the two westbound trains retained 99.73% together. The model still favoured `GW850400` too strongly.
The half adjustment gave the selected train 3.43%. The GPS-only run shows the sensitivity to other sources.
A single known service supplies one identity test. The next table measures position accuracy.

## Compare position distributions

Use the [same reference observations, receiver errors, departure starts and fix ages](boarding-recovery.md#compare-matched-forecasts).
Each result gives the mean energy score in map metres, then observed coverage in percent at 50/80/90/95%.
Lower scores and coverage near the specified levels are preferable. All runs supplied a forecast at each paired time.
On 21 December, 87 forecasts lacked a reference and 15 shared a measurement with the receiver.

The complete pairs gave the same results to the precision shown in the boarding tables, including each fix age group.
See [21 December](boarding-recovery.md#all-three-rail-legs-on-21-december) and [the earlier journeys](boarding-recovery.md#earlier-journeys).

| Complete pairs | Count | Control and common track |
|---|---:|---|
| 21 December | 930 | 521.67 · 48.2/71.1/77.3/84.2 |
| Nice–Shanklin | 693 | 786.74 · 42.9/66.2/80.2/88.3 |
| 23 automatic starts | 82 | 3861.68 · 35.4/37.8/39.0/40.2 |

| Partial pairs | Fix age | Count | Control | Common track |
|---|---|---:|---|---|
| 21 December | Under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.42 · 55.6/70.4/74.1/77.8 |
| | 10–59 s | 24 | 53.57 · 50.0/87.5/87.5/87.5 | 53.70 · 50.0/87.5/87.5/87.5 |
| | 60–299 s | 79 | 272.28 · 50.6/79.7/82.3/86.1 | 277.17 · 50.6/79.7/82.3/86.1 |
| | 300–599 s | 55 | 1201.20 · 25.5/60.0/63.6/63.6 | 1213.09 · 25.5/60.0/63.6/63.6 |
| | 600 s or more | 1 | 2929.89 · 0/0/0/0 | 2929.74 · 0/0/0/0 |
| | All | 186 | 500.68 · 43.5/73.1/75.8/78.0 | 506.29 · 43.5/73.1/75.8/78.0 |
| Nice–Shanklin | 10–59 s | 8 | 58.19 · 75/87.5/100/100 | 57.66 · 75/87.5/100/100 |
| | 60–299 s | 58 | 966.54 · 22.4/44.8/51.7/84.5 | 959.63 · 22.4/44.8/53.4/84.5 |
| | 300–599 s | 87 | 3565.80 · 16.1/27.6/43.7/69.0 | 3547.10 · 16.1/27.6/43.7/69.0 |
| | 600 s or more | 15 | 3440.83 · 6.7/26.7/60.0/73.3 | 3440.83 · 6.7/26.7/60.0/73.3 |
| | All | 168 | 2490.25 · 20.2/36.3/50.6/76.2 | 2478.16 · 20.2/36.3/51.2/76.2 |
| 23 automatic starts | Under 10 s | 9 | 45.79 · 66.7/66.7/77.8/77.8 | 41.42 · 66.7/66.7/77.8/77.8 |
| | 10–59 s | 59 | 307.38 · 13.6/32.2/45.8/49.2 | 294.89 · 13.6/35.6/49.2/52.5 |
| | 60–299 s | 267 | 1622.65 · 18.7/35.2/51.3/64.0 | 1491.10 · 18.7/35.6/57.7/70.0 |
| | 300–599 s | 245 | 4341.62 · 29.8/38.4/46.9/55.9 | 4289.64 · 29.8/38.8/46.9/56.7 |
| | All | 580 | 2612.91 · 23.6/36.7/49.3/59.3 | 2529.06 · 23.6/37.4/52.6/62.8 |

The 28 Newport forecasts share one gap. The score rose from 794.89 to 832.11 m. Coverage stayed at 53.6/100/100/100%.
In the automatic starts the gain came from Nice–Shanklin. Its partial score fell from 1855.64 to 1710.44 m.
The IC 641 score rose from 3756.74 to 3779.38 m. The single IC21 667 start gave 6042.51 and 6053.85 m.

## Trace the extra service confidence

A count of visible satellites can support an open section or a covered section. It can change progress within a train's clock.
The integral over that clock can also change the odds between trains. A position error at the entrance to a covered section
can have a large effect on these odds.

Use `clock-counts` to set `BranchNoise::radioPower` to zero in the [host replay](../tests/recorded_replay.h).
This removes the **direct** badge count likelihood ratio between timetable branches.
Keep the count evidence on the motion cells of each train. Keep the phone surveys, terrain, range and rate updates.
Later observations can still distinguish the changed motion distributions.
Use `no-counts` to remove both badge and phone count likelihoods throughout the filter.

The table gives probabilities at the 13:30:37 measurement. Each row starts with the combined boarding trial.
The two services share the Cardiff direction. Their sum gives support for those two trains in the loaded set.

| Additional change | Selected `GW632100` | Other `GW850400` | Sum |
|---|---:|---:|---:|
| Control | 0.28% | 99.40% | 99.68% |
| `clock-counts` | 1.36% | 97.84% | 99.20% |
| `common-track` | 5.11% | 94.62% | 99.73% |
| `common-track+clock-counts` | **27.41%** | **71.87%** | **99.28%** |
| `common-track+no-counts` | 28.93% | 70.38% | 99.30% |
| `common-track+no-shadows` | 5.11% | 94.62% | 99.73% |
| `common-track+no-network` | 5.12% | 94.61% | 99.73% |
| `common-track+no-rate` | 5.30% | 94.42% | 99.72% |
| `common-track+no-ranges` | 9.29% | 90.10% | 99.38% |

With shared GPS timing, most of the count effect on service identity came from the direct badge ratio.
At 13:29:50 the selected and other trains had 5.60% and 36.59%. Removing that ratio gave 7.10% and 6.79%.
The count evidence had already separated the trains before the faster GPS measurement.
The effects interact. Use the source removal tests to locate the effect. Keep the original data for the estimate.

### Check the position cost on 21 December

The same 930 complete and 186 partial pairs had zero missing forecasts. The two `clock-counts` tests gave the control
score and coverage on complete pairs in every age group to the precision above. Removing both count sources gave
514.12 · 48.9/70.9/77.5/84.3 on complete pairs. Its complete results by age were:

| Fix age | Count | Common track + no counts |
|---|---:|---|
| Under 10 s | 42 | 30.25 · 50.0/71.4/76.2/85.7 |
| 10–59 s | 165 | 103.35 · 50.9/73.3/78.2/87.9 |
| 60–299 s | 552 | 505.79 · 48.4/69.0/75.0/81.0 |
| 300–599 s | 171 | 1056.20 · 48.5/74.3/85.4/91.2 |

| Partial fix age | Count | Clock counts | Common track + clock counts | Common track + no counts |
|---|---:|---|---|---|
| Under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.41 · 55.6/70.4/74.1/77.8 | 49.39 · 55.6/70.4/74.1/77.8 |
| 10–59 s | 24 | 53.51 · 50.0/87.5/87.5/87.5 | 53.57 · 50.0/87.5/87.5/87.5 | 53.55 · 50.0/87.5/87.5/87.5 |
| 60–299 s | 79 | 271.94 · 50.6/79.7/82.3/86.1 | 305.71 · 55.7/79.7/82.3/86.1 | 305.97 · 55.7/79.7/82.3/86.1 |
| 300–599 s | 55 | 1177.52 · 25.5/60.0/63.6/63.6 | 1255.37 · 25.5/60.0/63.6/63.6 | 1258.57 · 25.5/60.0/63.6/63.6 |
| 600 s or more | 1 | 2809.54 · 0/0/0/0 | 2809.31 · 0/0/0/0 | 2805.81 · 0/0/0/0 |
| All | 186 | 492.87 · 43.5/73.1/75.8/78.0 | 530.24 · 45.7/73.1/75.8/78.0 | 531.28 · 45.7/73.1/75.8/78.0 |

With both changes the Newport score rose to 1057.84 · 67.9/100/100/100 on its 28 pairs.
The other 158 partial pairs improved from 448.54 to 436.75 m with coverage of 41.8/68.4/71.5/74.1%.
A service label that fits better can still move a forecast away from the reference.
The next test should compare the predicted positions and cover of each train at the survey time.

## Repeat the comparison

Use a separate checkout at `4f59053` and [the same card generation and input files](boarding-recovery.md#repeat-the-tests).
Check the `StationMass` rows for runs `843667` and `844502`.
For the GPS-only test on 21 December, add `,$base+common-track+no-network+no-rf+no-ranges` to `arms`.
For the count test, add `,$base+clock-counts,$base+common-track+clock-counts,$base+common-track+no-counts`.

```sh
base=renew+refresh+station-bank
arms=$base,$base+half-common,$base+common-track
replay --field-replay "$WORK/checked.ride" "$arms" < "$WORK/refs" > "$WORK/track"
python3 tests/fusion_lab.py report --baseline "$base" "$WORK/track"
replay --field-platforms < "$WORK/input" > "$WORK/platforms.1"
python3 tests/fusion_lab.py report --baseline "$base" --pool "$WORK"/platforms.*
```
