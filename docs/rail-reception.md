<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Learn reception on each train

18 December 2026. Target: `h752_europe`. Use the same filter during a live ride and a saved ride.

## Estimate reception on open track

The baseline describes the receiver, seat, windows, antenna and local sky together.
The badge keeps one baseline for its antenna and one for the phone.
A receiver gap or a new position keeps the estimates.
**Change trains**, **Between trains** and a trip reset start new estimates.
On USB, send `k` to read the time and the two weighted totals for each receiver.

1. Before each survey, integrate the mapped open fraction of each motion cell.
   Include station waits, portal error, survey time, both phases and both resident routes.
   Unmapped areas and the local diversion hypothesis give zero training mass.
2. Decay the previous totals with an exponential time constant of 1,800 seconds.
   Predict the count on open track from the earlier surveys.
3. Calculate the tunnel likelihood for this survey. Keep its contrast and time weight.
4. Add the survey to the baseline once. Use the square of the prior open probability.
   A 50% chance of open track gives 25% of a clear survey's weight.
   Reduce the weight for correlated reports. A missing survey adds zero observations.
5. Apply the saved likelihood to the joint route and motion distribution.
   A badge survey with a position solution trains the baseline. The position supplies the location update.

[SurfaceReception](../tools/ridebook/rail_radio.hpp) uses a Gamma prior on the open-track signal rate.
Use the effective count `x` from the signal, strong-signal and GLONASS totals.
Use a Poisson model with a fractional count approximation. A tunnel multiplies the rate by `b`.
For shape `a` and rate `r`, the predictive log likelihood ratio is:

```text
log(P(x | tunnel) / P(x | open)) = (a + x) log((r + 1)/(r + b)) + x log(b)
P(empty | open) = (r / (r + 1)) ^ a
```

The first survey uses the original slope and intercept. Set `priorLooks` to zero for that fixed control.
Tune the prior strength, `learnSeconds`, `openPower` and `blankMix` separately.
The blank probability sets the share of a neutral response as the baseline gains support.
This reduces the effect of both a blackout and an isolated signal on a receiver with poor reception.
[PortalFactor](../tools/ridebook/portal_factor.hpp) still tracks short changes in screening on each trajectory.

## Apply a delayed position

A position from the phone can arrive after a later badge survey.
The old update retained the coarse motion cells even when a report had zero weight.
A likelihood that is constant across the possible cells can change route odds.
It leaves progress within that route unconstrained.

[CardPassage](../firmware/atlas_pro/src/card_passage.h) keeps two blocks of 96 events in PSRAM.
Each block starts with a checkpoint of the route odds and the conditional motion and reception laws.
The blocks hold badge counts and up to eight directional surveys.
For a position inside that sequence, restore the preceding checkpoint and apply the inputs in measurement order.
Use the original reception weights. Recalculate the portal exposure on the new cells.
Use the stored directional contrasts at the surveyed sites. Reduce their effect with distance from a site.
This approximation uses the original terrain samples and requires zero additional SD reads.

A change to the posterior from another source closes the sequence.
For example, a phone range update stays on its original cells.
For earlier observations, keep the accumulated likelihoods and use the retrospective position update.
The [Europe test](../tests/test_europe_badge.cpp) checks a 388-second delay across a block rotation.
It compares the complete cell distributions, checks a shadow update and checks the fallback after 201 reports.

## Nice to Shanklin: development replay

The marked Channel Tunnel interval had 218 empty badge surveys out of 274.
The preceding 15 minutes had 143 out of 180. The following 22 minutes had 199 out of 264.
The marks supplied a check only. In the 15 minutes before entry, the mean empty-survey contrast
fell from 0.787 to 0.035 before the correlation and screening adjustments.
Of 1,549 Eurostar reports, 394 now favoured open track. The fixed control favoured a tunnel on every report.

Use the December card and the recorded delivery order of positions, rider actions, counts and satellite directions.
Run the host badge estimator at the stored forecast times inside the train windows.
Keep each withheld phone position once, within 750 ms of a forecast. Exclude positions shared through Assist.
Of 861 available reference times, 753 had a rider-selected train. All versions supplied forecasts for those 753 times.
The [score](offline-flight.md#score-the-position-distribution) includes the phone uncertainty on both axes.
The coverage columns give the observed percentage inside the 50%, 80%, 90% and 95% disks.

| Complete forecast, 695 pairs | Mean energy score (m) | Coverage (%) |
|---|---:|---|
| Original counts and directions | 882.82 | 27.5 / 47.1 / 57.4 / 67.6 |
| Positions and timetable only | 856.49 | 29.5 / 50.4 / 61.9 / 70.7 |
| Ordered, fixed reception | 854.81 | 29.5 / 49.9 / 61.6 / 70.8 |
| Ordered, learned reception, counts only | 855.80 | 29.5 / 50.1 / 61.9 / 70.7 |
| Ordered, learned reception and directions | 855.79 | 29.5 / 50.1 / 61.9 / 70.7 |

Compare the original and the final versions at the same times. Age starts at the last measured position.

| Status and age | Pairs | Mean score (m), original → final | Original coverage (%) | Final coverage (%) |
|---|---:|---:|---|---|
| Complete, <10 s | 8 | 35.75 → 35.79 | 25 / 62.5 / 75 / 87.5 | 25 / 62.5 / 75 / 87.5 |
| Complete, 10–59 s | 113 | 107.29 → 105.53 | 33.6 / 59.3 / 72.6 / 82.3 | 34.5 / 60.2 / 72.6 / 82.3 |
| Complete, 1–5 min | 351 | 655.35 → 654.75 | 25.4 / 43.0 / 54.1 / 63.3 | 27.6 / 45.6 / 57.0 / 65.2 |
| Complete, 5–30 min | 197 | 1,614.63 → 1,604.71 | 30.5 / 51.3 / 58.4 / 67.5 | 33.0 / 52.3 / 58.9 / 69.0 |
| Complete, ≥30 min | 26 | 2,039.96 → 1,408.54 | 7.7 / 11.5 / 23.1 / 57.7 | 7.7 / 46.2 / 100 / 100 |
| Partial, 10–59 s | 3 | 14.37 → 14.37 | 100 / 100 / 100 / 100 | 100 / 100 / 100 / 100 |
| Partial, 1–5 min | 17 | 412.70 → 412.70 | 52.9 / 64.7 / 64.7 / 64.7 | 52.9 / 64.7 / 64.7 / 64.7 |
| Partial, 5–30 min | 38 | 2,258.28 → 2,213.60 | 34.2 / 55.3 / 71.1 / 76.3 | 34.2 / 55.3 / 65.8 / 71.1 |
| Partial, all ages | 58 | 1,601.27 → 1,572.00 | 43.1 / 60.3 / 70.7 / 74.1 | 43.1 / 60.3 / 67.2 / 70.7 |

Most of the gain came from observation order. One position arrived 363 seconds late on the Portsmouth leg.
That leg supplied 23 of the 26 complete forecasts after 30 minutes. Eurostar supplied the other three.
For those three, the score changed from 4,445 m with fixed reception to 4,026 m with learned reception.
Both gave 66.7 / 100 / 100 / 100% coverage. The full sample still shows overconfidence.
Use independent journeys with different carriages to test the reception model.

## Check the two-satellite opportunity separately

The badge logged 251 applied phone range groups during the journey. Eurostar supplied zero groups.
The ride file contains summaries of phone surveys and ranges. The main comparison above uses only the replayable inputs.
For a separate test, start near the Channel Tunnel with the received phone positions, badge counts and orbit forecast.
The continuous phone log contains G12 and G24 at 10:07:30 and 10:07:31 UTC, just after the Assist request ended.
Insert those two epochs into the badge estimator at their original times.

On 19 withheld positions in a single gap, the mean score changed from 3,378 m to 893 m.
The last measured position was more than 47 minutes old. All 19 forecasts were complete.
Both runs gave 100% coverage at all four levels. Treat the results as one correlated example.
The [new records](offline-flight.md#replay-inputs) keep individual range groups and phone sky surveys.
Use a separate journey for validation.

## Calibrate running speed after a measured position

Use the same Nice–Shanklin replay for development. Keep the learned reception model in both runs.
Increase the two running scatter terms from 2 to 3 and the rate deviation from 0.36 to 0.54.
Keep the standing term, memory, station-only prior and acceleration limits fixed.
The [field configuration](../tools/ridebook/rail_fusion.hpp) applies to both the badge and the replay.

| Status and age | Pairs | Mean score (m), before → after | Before coverage (%) | After coverage (%) |
|---|---:|---:|---|---|
| Complete, all ages | 695 | 855.79 → 809.33 | 29.5 / 50.1 / 61.9 / 70.7 | 38.8 / 62.2 / 74.4 / 83.0 |
| Complete, <10 s | 8 | 35.79 → 35.42 | 25 / 62.5 / 75 / 87.5 | 25 / 62.5 / 87.5 / 100 |
| Complete, 10–59 s | 113 | 105.53 → 100.90 | 34.5 / 60.2 / 72.6 / 82.3 | 43.4 / 68.1 / 82.3 / 90.3 |
| Complete, 1–5 min | 351 | 654.75 → 607.36 | 27.6 / 45.6 / 57.0 / 65.2 | 38.2 / 57.3 / 70.1 / 80.3 |
| Complete, 5–30 min | 197 | 1,604.71 → 1,524.74 | 33.0 / 52.3 / 58.9 / 69.0 | 41.6 / 60.9 / 73.6 / 80.7 |
| Complete, ≥30 min | 26 | 1,408.54 → 1,432.40 | 7.7 / 46.2 / 100 / 100 | 7.7 / 96.2 / 100 / 100 |
| Partial, all ages | 58 | 1,572.00 → 1,549.13 | 43.1 / 60.3 / 67.2 / 70.7 | 43.1 / 62.1 / 70.7 / 74.1 |
| Partial, 10–59 s | 3 | 14.37 → 14.37 | 100 / 100 / 100 / 100 | 100 / 100 / 100 / 100 |
| Partial, 1–5 min | 17 | 412.70 → 412.70 | 52.9 / 64.7 / 64.7 / 64.7 | 52.9 / 64.7 / 64.7 / 64.7 |
| Partial, 5–30 min | 38 | 2,213.60 → 2,178.70 | 34.2 / 55.3 / 65.8 / 71.1 | 34.2 / 57.9 / 71.1 / 76.3 |

Both runs supplied all 753 forecasts. The sleeper supplied 486 complete pairs and most of the gain.
The longest gaps and three other services had higher mean scores with this change.
The 90% disks still cover too few references in the 1–30 minute groups.

Freeze this change and check it on a separate ride, IC 641 on 13 December.
Use the [range replay](../tests/rail_range_replay.h) with the same received orbits and phone uncertainty.
Use one position to start each trial. Supply the train number. Withhold the later phone position.
At 120 s, supply the specified raw observations. Score the prediction at 150–180 s.
Of 180 moving starts, 160 had a usable burst. All 160 had a match and a forecast in every arm.
Report a trial as partial if any arm had an incomplete distribution.

| Status and input | Pairs | Mean score (m), before → after | Before coverage (%) | After coverage (%) |
|---|---:|---:|---|---|
| Complete, position only | 145 | 480.03 → 468.25 | 28.3 / 50.3 / 60.0 / 65.5 | 39.3 / 60.7 / 70.3 / 73.1 |
| Complete, two satellites once | 145 | 342.41 → 296.22 | 35.9 / 63.4 / 69.7 / 73.1 | 51.0 / 71.7 / 74.5 / 76.6 |
| Complete, all once | 145 | 287.06 → 238.20 | 40.7 / 64.8 / 71.0 / 73.1 | 52.4 / 72.4 / 77.9 / 80.0 |
| Complete, all for 15 s | 145 | 190.29 → 147.37 | 39.3 / 64.1 / 73.1 / 75.2 | 40.7 / 71.0 / 75.9 / 79.3 |
| Partial, position only | 15 | 422.71 → 433.15 | 40 / 73.3 / 100 / 100 | 60 / 100 / 100 / 100 |
| Partial, two satellites once | 15 | 207.76 → 192.87 | 60 / 100 / 100 / 100 | 86.7 / 100 / 100 / 100 |
| Partial, all once | 15 | 174.63 → 169.48 | 60 / 93.3 / 100 / 100 | 60 / 100 / 100 / 100 |
| Partial, all for 15 s | 15 | 128.88 → 126.69 | 33.3 / 60 / 93.3 / 93.3 | 26.7 / 73.3 / 93.3 / 93.3 |

These trials share a ride and overlapping intervals. Only one complete trial had a burst without a phone position.
The two-satellite arm simulates restricted reception by selecting the strongest usable pair.

### Check with the other receiver

Repeat the IC 641 test with later positions from the badge receiver. Use the same frozen phone measurements.
Of 32 moving starts with a badge reference, 22 had a usable burst. All 22 matched.
There were 22 complete forecasts, zero partial forecasts and zero missing forecasts after matching.
The age was 150–180 s in each case. Most references came from short intervals near the ends of the leg.

| Input | Mean score (m), before → after | Before coverage (%) | After coverage (%) |
|---|---:|---|---|
| Position only | 216.84 → 213.12 | 27.3 / 45.5 / 63.6 / 72.7 | 31.8 / 59.1 / 77.3 / 77.3 |
| Two satellites once | 153.57 → 134.35 | 31.8 / 45.5 / 68.2 / 72.7 | 40.9 / 63.6 / 81.8 / 86.4 |
| All once | 142.60 → 125.85 | 36.4 / 54.5 / 68.2 / 72.7 | 40.9 / 63.6 / 81.8 / 81.8 |
| All for 15 s | 101.53 → 90.06 | 36.4 / 50 / 68.2 / 72.7 | 31.8 / 59.1 / 72.7 / 81.8 |

A single pair reduced the mean score by 37% relative to the new position-only control.
The full burst had the lowest mean score. Its 90% disk covered 16 of 22 references.
All 22 bursts also had a phone fix in the original recording. The experiment withheld those fixes.
Use another journey to evaluate real searches in poor reception, network locations and walking intervals.

## Automatic matching during a transfer

An automatic guess can be wrong. The [mobility factor](../tools/ridebook/position_factor.hpp)
compares two explanations of the observed distance to mapped rail. A train stays close to the track.
A person on a platform can also stand close to it. A large observation error reduces the contrast.
Speed contributes a separate term. The motion model gives a walking pace more support in the second case.
Each new measurement advances the transition clock. The six-second correlation scale reduces repeated evidence.

Within the rail share, the [local graph](../firmware/atlas_pro/src/card_network.h) can support an unlisted train.
The nearest physical rail supplies the lateral measurement. The last marker supplies zero measurements.
All resident tracks can compete for the six slots. The search uses the cost of the weakest retained proposal
to skip geometry that cannot enter the beam. A new measurement can change the set of six.
A manual selection associates all rail mass with that train, including a possible diversion.
**Between trains** assigns all mass to the area and pauses matching.

The [map](../firmware/atlas_pro/src/rail_display.h) retains the area as a separate path.
The marker uses the conditional median of the leading mode. The area rings show its conditional 68% and 95% limits.
The evidence page and [recording](offline-flight.md#score-the-position-distribution) retain the weights of both modes.
A code pair can condition the area before the service search finishes. Each rail reconstruction has its own cursor.
Reopening a timetable keeps the area cursor in place.

### Withhold badge positions

Use one SD segment and an interval in UTC. The end time is exclusive.

```sh
python3 tests/check_europe_badge.py "$EDITION" --cache "$CACHE" \
  --mobility "$RID" "$START" "$END"
```

The [host replay](../tests/mobility_replay.h) supplies the first 90 seconds of each 180-second block.
It withholds all observations in the second half. It uses only local GPS from the input half.
It scores the same later receiver observations in automatic and **Between trains** modes.
The receiver variance enters both the energy score and the coverage calculation.
The age is the time since the last supplied fix. Coverage columns give 50%, 80%, 90% and 95% disks.

**18 December 2026 development walk.** The badge recorded 5,661 local fixes in 5,763 seconds.
The single gap contained 102 missing seconds. Sidecar 1.13 recorded requests only.
All six requests in its file preceded the walk. The phone supplied zero independent walking references.
Adjacent badge observations can share errors. Use a separate walk for validation.

The previous automatic matcher returned 75 partial forecasts and missed 82 targets.
The revised matcher supplied all 157 forecasts. All 75 paired targets remained partial.
A partial forecast retains the resident trains and the area. Other services can exist outside memory.

| Age (s) | Paired partial | Score (m), before → after | Coverage before (%) | Coverage after (%) |
|---|---:|---|---|---|
| 5 | 15 | 370.43 → 5.34 | 0 / 0 / 0 / 0 | 100 / 100 / 100 / 100 |
| 15 | 15 | 380.85 → 8.56 | 0 / 0 / 0 / 0 | 86.7 / 100 / 100 / 100 |
| 30 | 15 | 395.66 → 14.30 | 0 / 0 / 0 / 6.7 | 80 / 100 / 100 / 100 |
| 60 | 15 | 421.60 → 29.62 | 0 / 6.7 / 26.7 / 26.7 | 80 / 93.3 / 100 / 100 |
| 90 | 15 | 436.79 → 47.64 | 6.7 / 26.7 / 26.7 / 26.7 | 66.7 / 93.3 / 93.3 / 100 |
| All | 75 | 401.07 → 21.09 | 1.3 / 6.7 / 10.7 / 12 | 82.7 / 97.3 / 98.7 / 100 |

| Age (s) | New complete | Score (m) | Coverage (%) |
|---|---:|---:|---|
| 5 | 17 | 4.48 | 100 / 100 / 100 / 100 |
| 15 | 17 | 8.70 | 82.4 / 88.2 / 94.1 / 100 |
| 30 | 16 | 17.27 | 62.5 / 75 / 93.8 / 93.8 |
| 60 | 16 | 35.25 | 56.3 / 75 / 75 / 81.3 |
| 90 | 16 | 56.37 | 56.3 / 75 / 81.3 / 87.5 |
| All | 82 | 23.98 | 72.0 / 82.9 / 89.0 / 92.7 |

Across all 157 targets, automatic mode scored 22.60 m with coverage 77.1 / 89.8 / 93.6 / 96.2.
**Between trains** supplied 157 complete forecasts in each version.
Its score changed from 49.49 to 22.56 m. Coverage changed from 100 at all four levels to 73.9 / 89.8 / 93.0 / 96.2.
The short forecasts remain too wide. At 60 and 90 seconds, the complete automatic forecasts cover too few observations.

One indoor gap gave a separate check of the network provider. The next local fix came 126 s after the previous fix.
A simulation with the last badge fix scored 57.98 m. With the current network report it scored 60.58 m.
With both cached and current network reports it scored 62.87 m. All three 50% disks contained the observation.
Keep the provider settings fixed until more trials are available.

### Hide the timetable

This test isolates the effect of early track admission. Both runs included the same area model before the final walking adjustment.
Start each trial with one phone observation of position, speed and direction. Keep the timetable closed.
Advance the SD graph every 5 s. Withhold all later observations. Score the first eligible reference at 150 to 180 s.
Include the reference uncertainty. Count a pair as partial if either search had a partial result.
All trials supplied a position distribution. A distribution can consist entirely of the area.

| Ride and reference | Pairs | Mean score (m), before → after | Coverage before (%) | Coverage after (%) |
|---|---:|---|---|---|
| Sleeper, phone, complete | 183 | 455.58 → 333.94 | 70.5 / 80.3 / 81.4 / 84.7 | 74.3 / 85.8 / 86.3 / 88.0 |
| Sleeper, phone, partial | 129 | 693.18 → 553.16 | 47.3 / 64.3 / 69.8 / 74.4 | 50.4 / 68.2 / 74.4 / 79.1 |
| Waterloo leg, phone, complete | 3 | 353.91 → 353.94 | 33.3 / 33.3 / 33.3 / 33.3 | 33.3 / 33.3 / 33.3 / 33.3 |
| Waterloo leg, phone, partial | 17 | 759.93 → 759.93 | 47.1 / 52.9 / 64.7 / 64.7 | 47.1 / 52.9 / 64.7 / 64.7 |
| IC 641, phone, complete | 93 | 810.71 → 810.71 | 15.1 / 29.0 / 38.7 / 44.1 | 15.1 / 29.0 / 38.7 / 44.1 |
| IC 641, phone, partial | 87 | 861.90 → 860.78 | 24.1 / 40.2 / 54.0 / 63.2 | 24.1 / 40.2 / 54.0 / 63.2 |
| IC 641, badge, complete | 4 | 546.63 → 546.63 | 50 / 50 / 75 / 75 | 50 / 50 / 75 / 75 |
| IC 641, badge, partial | 28 | 1025.31 → 1021.90 | 21.4 / 25 / 32.1 / 35.7 | 21.4 / 25 / 32.1 / 35.7 |

On the development sleeper, the area led in 22 of 312 forecasts before the change.
A railway now leads in all 312 forecasts. The mean score fell from 553.82 to 424.58 m.
More tracks competed for the six slots. Partial searches increased from 102 to 129.

On the separate IC 641 ride, a railway led at all starts in both versions.
The phone score changed from 835.45 to 834.91 m. The 90% disk covered only 46.1% of the 180 references.
The badge score changed from 965.47 to 962.49 m. Coverage at 90% was 37.5% for 32 references.
Trials overlap within each ride. The long forecasts for an unlisted train still give too much confidence.
