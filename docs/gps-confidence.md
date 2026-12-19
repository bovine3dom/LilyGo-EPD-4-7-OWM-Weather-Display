<!-- SPDX-License-Identifier: GPL-3.0-only -->
# GPS confidence, 19 December 2026

## Decision

Use a 20 m receiver-to-track error scale and a 15 s correlation time for the onboard receiver.
Keep 12 m and 6 s for phone GPS. Keep the recorded measurement time and accuracy for each fix.
The [rail filter](../firmware/atlas_pro/src/card_passage.h) uses the source for current fixes, delayed fixes and route comparisons.

The [position model](../tools/ridebook/position_factor.hpp) adds the squared track scale to the reported position variance.
It also uses the scale to decide when a fix can refine the position grid.
For observations on the grid, the likelihood exponent includes `1 − exp(−gap / correlation time)`.
Use the nearest measurement time from the same receiver in the recent history.
At one second, this factor changes from 0.154 to 0.064. An isolated fix gets full weight.
The phone, network provider and satellite range models keep their previous settings.

## Badge fixes on a selected train

Feed the recorded badge position, accuracy, speed and course to the badge estimator at each measurement time.
Use the known service and timetable. Exclude phone observations from the position updates.
Use the first second of each 15 s UTC interval for phone reference samples.
For a named service, a separate phone sample identifies the timetable run at the start.
Compare the same forecasts with the same references and include the reference uncertainty.
The [energy score](offline-flight.md#score-the-position-distribution) uses the full position distribution.

Each cell gives **mean energy score in metres · observed coverage in percent at 50/80/90/95%**.
A smaller score is better. Compare coverage with each nominal percentage.
Age is time since the last input fix. The station group uses references within 500 m of a call.
All 842 eligible forecasts were complete. Missing and partial counts were zero.
IC 641 had 287 badge observations. IC 21 had 541. RE80 and C3 lacked a badge seed in the selected intervals.

| Train | Age or group | Pairs | 12 m, 6 s | 20 m, 15 s |
|---|---|---:|---|---|
| IC 641 | all | 707 | 11908.68 · 7.4/15.8/32.0/42.3 | 10864.55 · 12.9/35.1/48.7/53.9 |
| IC 641 | &lt;10s | 58 | 52.74 · 36.2/53.4/58.6/82.8 | 48.67 · 43.1/63.8/72.4/86.2 |
| IC 641 | 10-59s | 15 | 158.78 · 20.0/33.3/33.3/40.0 | 137.20 · 20.0/33.3/33.3/53.3 |
| IC 641 | 60-299s | 41 | 1005.18 · 17.1/19.5/22.0/24.4 | 719.06 · 17.1/19.5/36.6/48.8 |
| IC 641 | 300-599s | 20 | 1558.58 · 0.0/0.0/30.0/40.0 | 1081.68 · 20.0/65.0/100.0/100.0 |
| IC 641 | 600s+ | 573 | 14557.79 · 3.7/11.9/30.0/39.6 | 13307.57 · 9.1/32.3/45.7/49.4 |
| IC 641 | station | 291 | 12742.43 · 9.3/23.0/32.3/36.4 | 11632.00 · 17.9/36.4/39.9/43.3 |
| IC 21 | all | 135 | 417.55 · 58.5/66.7/73.3/83.0 | 232.40 · 68.1/77.0/83.7/88.1 |
| IC 21 | &lt;10s | 106 | 28.66 · 67.9/76.4/79.2/83.0 | 28.26 · 67.0/78.3/82.1/84.9 |
| IC 21 | 10-59s | 7 | 58.36 · 42.9/42.9/85.7/85.7 | 64.21 · 42.9/42.9/57.1/100.0 |
| IC 21 | 60-299s | 2 | 371.22 · 0.0/0.0/100.0/100.0 | 213.14 · 100.0/100.0/100.0/100.0 |
| IC 21 | 300-599s | 16 | 1121.68 · 25.0/37.5/43.8/100.0 | 691.77 · 100.0/100.0/100.0/100.0 |
| IC 21 | 600s+ | 4 | 8558.18 · 0.0/0.0/0.0/0.0 | 4108.74 · 0.0/0.0/100.0/100.0 |
| IC 21 | station | 24 | 53.53 · 20.8/20.8/33.3/37.5 | 54.89 · 20.8/20.8/25.0/41.7 |

Both journeys gave lower mean scores overall and for the freshest observations.
The IC 21 station score rose. Its 90% region contained six of 24 samples, down from eight.
On IC 641, 573 of 707 samples followed gaps of at least ten minutes.
The long outage and delays dominate that score. The test isolates one receiver.
A real journey can also use phone, satellite and rider evidence.

## Phone observations

Repeat the [fixed search test](assist-timing.md#recordings-and-measures) with five initial cooldowns.
Withhold the same reference epochs before scheduling. Use IC 641 badge fixes as a second reference.
NS is Nice–Shanklin. Other includes IC 21, RE80 and C3. Repeated runs share observations.
The table shows selected ages and totals. All eligible targets had forecasts.
Group a target as partial if any variant gives a partial forecast.

| Journey / reference / forecast | Age | Pairs | Phone settings | Add 20 m in quadrature to phone uncertainty |
|---|---|---:|---|---|
| IC 641 / badge / complete | all | 1435 | 494.87 · 45.7/70.7/77.8/81.5 | 488.37 · 45.9/71.7/78.2/82.0 |
| IC 641 / badge / complete | &lt;10s | 9 | 31.51 · 22.2/55.6/100.0/100.0 | 31.50 · 22.2/77.8/100.0/100.0 |
| IC 641 / badge / complete | 10-59s | 130 | 61.41 · 60.0/80.0/84.6/87.7 | 61.75 · 60.8/80.8/84.6/87.7 |
| IC 641 / phone / complete | all | 3545 | 1426.95 · 38.8/63.1/73.3/78.8 | 1425.30 · 38.9/63.5/73.7/79.2 |
| IC 641 / phone / complete | 10-59s | 273 | 77.37 · 57.5/76.9/82.4/85.7 | 78.48 · 59.0/78.4/83.5/86.4 |
| NS / phone / complete | all | 11937 | 1236.97 · 36.8/63.9/76.0/81.5 | 1236.36 · 37.0/64.0/76.1/81.7 |
| NS / phone / complete | &lt;10s | 65 | 44.08 · 83.1/96.9/98.5/98.5 | 45.82 · 83.1/96.9/98.5/100.0 |
| NS / phone / complete | 10-59s | 1237 | 131.21 · 53.5/79.1/86.8/90.9 | 131.48 · 56.3/81.2/88.3/92.2 |
| NS / phone / complete | 300-599s | 5119 | 1839.51 · 31.4/58.3/71.6/76.8 | 1839.19 · 31.1/58.0/71.5/76.6 |
| NS / phone / partial | all | 1883 | 3558.02 · 44.3/63.6/67.3/72.2 | 3573.07 · 44.3/62.1/66.0/69.9 |
| NS / phone / partial | &lt;10s | 1 | 40.63 · 100.0/100.0/100.0/100.0 | 40.98 · 100.0/100.0/100.0/100.0 |
| NS / phone / partial | 10-59s | 61 | 181.29 · 75.4/85.2/88.5/96.7 | 186.94 · 75.4/85.2/88.5/96.7 |
| NS / phone / partial | 300-599s | 1062 | 2530.21 · 41.8/62.1/64.4/68.8 | 2567.09 · 42.3/60.2/62.5/66.1 |
| Other / phone / complete | all | 1455 | 648.41 · 55.8/79.7/84.9/89.2 | 645.59 · 55.9/79.6/85.1/88.9 |

A wider phone estimate improved some complete scores. It increased the mean score for partial NS forecasts and reduced their coverage.
Applying the badge track scale and correlation time to phone data also increased both NS scores.
Keep the previous phone settings. The [overnight test](assist-value.md#repeatability-at-rest) measured repeatability on one stationary receiver.
That test and the walk use a different position model from a selected train.
Keep the area model unchanged. A smaller area spread reduced coverage on the walk.

See the [controlled GPS gaps](fusion-lab.md#create-controlled-gps-gaps-and-fit-the-motion-parameters)
for separate tests of the motion model after a measured fix.

## Reproduce the tests

Use the [timing replay instructions](assist-timing.md#reproduce-the-test) and the December 13 Europe edition.
For the first table, replace `--live` with `--gps-noise badge`. Supply each badge recording with `--reference`.
For the second table, use `--gps-noise phone --budget SECONDS`. Combine the five results with `report`.
Select the NS and IC 641 intervals from the timing test. For the other trains use these UTC intervals on December 13:

* `IC21 667`: 09:50 to 10:56.
* `RE80 25519`: 11:03 to 12:15.
* `C3 86076`: 19:17 to 20:05.

Compare `raw` with `map20m15` for the first table. Compare `raw` with `add20` for the second table.
The `device` row uses the current firmware settings. Use a new whole journey for independent validation.
These recordings informed the choice of settings.
