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
A future trial needs the actual phone observation payloads and a separate journey for validation.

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
