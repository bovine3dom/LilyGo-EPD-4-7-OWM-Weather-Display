<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Assist value and calibration

## Decision, 19 December 2026

Choose the highest positive net value among the available checks and searches. Waiting has value zero.
A due search can use its full estimated benefit. It still pays its estimated cost.
During the GPS cooldown, multiply the benefit of a check by `1 − exp(−remaining seconds / 20)`.
This reduces duplicate requests just before GPS becomes available. The [acquisition report](phone-assist.md#acquisition-reports-in-version-116)
separates the outcome of a GPS search from delivery of a cached observation.

In the five full-leg timing replays, the new rule kept all 414 NS and 114 IC searches in the aggregate counts.
The NS complete station score changed from 165.16 to 164.96 m. Its 50/80/90/95% coverage changed from
52.8/79.7/88.9/91.7 to 52.9/79.7/88.9/91.7% (1,185 samples). Across 12,010 complete NS forecasts the score
changed from 1,232.70 to 1,233.45 m. The 1,807 partial forecasts changed from 3,777.33 to 3,776.42 m.
Both versions missed the same three NS forecasts. All paired IC scores and coverage values stayed the same.
These trials simulate extended badge outages. The overnight requests below show the effect during short outages.

## Decision, 18 December 2026

Keep the usual GPS opportunities. Use a short [phone check](phone-assist.md#short-checks-in-version-115) for extra evidence at a station.
Advance a GPS search if a recent disagreement justifies the cost.
In the first full-leg test, an earlier GPS search for station priority alone increased the mean energy score on both journeys.

### Position at a stop

A timetable coordinate identifies a call. A carriage can stop some distance along the platform.
For routes with a measured anchor, give each trajectory a stopping position.
Use the same displacement on approach, during the stop and on departure.
The train stays still during the stop. Public departure times still apply.

The [motion model](../tools/ridebook/rail_fusion.hpp) uses a 30 m scale for this displacement.
It reduces the displacement towards the latest measured position and the adjacent calls.
It keeps the existing track distribution at stops with explicit platform alternatives.
The marker, map band, recorder and score all use the resulting distribution.
The 30 m scale is an initial estimate. Test it on a new journey.

### Surprise

Compare an incoming observation with the distribution at its measurement time **before** the update.
Include the observation uncertainty and the direction of the forecast spread.
A 100 m error across the tracks can be more surprising than the same error along them.
Use separate moments for each route and phase. Combine their support with their existing masses.
A position in a gap between two narrow routes can be surprising even if it is near the overall mean.
Compare speed with predicted speed when both are available. Use the stronger of the two discrepancies.

The [badge](../firmware/atlas_pro/src/assist_map.h) uses this signal to decide when to get more evidence.
Each observation enters the location update once. Old observations still enter fusion when the original prior is unavailable.
Surprise decays with a 120 s time constant. Agreement increases the decay rate.
A change of train or mode clears the conflict from the previous leg.

### Value of a request

The [scheduler](../firmware/atlas_pro/src/assist_value.h) compares waiting, a short check and a GPS search.
For a calibrated position law, expected energy score equals half the mean distance between two independent draws.
The scheduler estimates this distance from an ellipse fitted to the map points.
It integrates the projected standard deviation in four directions per quadrant.
For each axis variance `v` and measurement variance `r`, approximate the posterior variance by `v r / (v + r)`.
This approximation is for request selection only. The replay scores use the full distributions.

The scheduler estimates the reduction in risk from a GPS solution, partial satellite evidence or a network location.
It includes stop and departure uncertainty, route ambiguity, age and recent conflict.
A recent agreeing local fix reduces the need for another measurement.
A likely tunnel exit increases the value of waiting for open sky.
The scheduler updates the response rates separately for checks and GPS searches.
It discounts earlier outcomes by 0.9 per reply. It starts with four equivalent observations per channel.

Costs use the same units as energy scores. The initial costs are 14 m for a check and 50 m for GPS.
They express preferences for the test. Actual phone and badge energy use needs a field measurement.
For an early GPS search, the benefit of resolving conflict must also cover the cost of moving the next opportunity.
Keep the ten-minute GPS cooldown and the phone's 90-second rolling hour budget.
A check can run three minutes after a GPS reply. Wait at least eight minutes after a useful check.
Increase this to 16, 32 and 60 minutes after successive empty checks.
An older phone gets a one-hour interval. Endurance uses the existing retry periods.

## Indoor test, 18–19 December 2026

The phone ran **Requests only** from 22:14:55 to 08:16:00 UTC. The badge ran build `52cb960` with automatic train selection.
The seven SD files contained 84,742 records from one boot. All CRC checks passed.
The badge acknowledged all five exchanges. Match type 29 decisions to type 19 replies and the corresponding phone request IDs.
The values below use the scheduler's estimated benefit less cost, in equivalent metres. They describe the decision before each reply.

| UTC | Age of last fix | Action | Net value of action | Result |
|---|---:|---|---:|---|
| 22:34:19 | 59.7 s | Check | +0.3 | Cached GPS and network positions |
| 22:34:23 | 63.9 s | Search | −7.9 | Phone below 15% charge |
| 22:42:26 | 55.4 s | Check | +1.1 | Same two positions |
| 22:44:33 | 61.2 s | Search | −28.3 | Phone below 15% charge |
| 08:15:23 | 22,648 s | Search | +9,501.2 | GPS and nine groups of range observations |

The [scheduler](../firmware/atlas_pro/src/assist_value.h) gives a due search priority over its net value.
With an unassigned position, a fix age of 60 seconds can trigger this rule. The first check preceded the search by four seconds.
The phone log gives the reason for both evening refusals. The automatic clock reply omits this reason.
The badge therefore counts both refusals as misses when it estimates GPS yield. Separate phone availability from acquisition success in the next test.

The main menu stayed open from 23:22:12 to 08:15:20. The [Assist task](../firmware/atlas_pro/src/phone_device.inc) requires a map for automatic requests.
A [view change](../firmware/atlas_pro/src/main.cpp) also closes an active link. The local receiver continued to report satellite signals.
Its last fix was at 01:57:55. Its next fix was at 08:16:30. The badge drew 91.8 mA on average over 8.94 hours on battery.
The menu occupied most of this period. Use a separate run to measure power with Assist active throughout.

The morning search used 15.04 seconds of phone GPS time. A seven-second-old network position arrived 5.65 seconds before the first GPS callback.
The first GPS callback took 5.64 seconds from the start of GPS acquisition. The badge applied all nine eligible groups to the unassigned position distribution.
Each group contained five to seven satellite observations. This run measures delivery and processing. A test of two-satellite positioning needs a separate reference.

### Repeatability at rest

Assume the badge stayed still from 23:30 to 08:00 UTC. The [stationary report](offline-flight.md#measure-drift-at-rest) showed 171 local speed readings above 2 m/s.
Automatic train confirmations and recorded departures both totalled zero. The median change between local fixes grew from 2.2 m at five seconds to 43.5 m at ten minutes.
Successive reports share position errors.

Take the first type 24 forecast in each minute from 23:30 through 07:54 UTC. Match the closest later local fix to forecast time plus five minutes, within ten seconds.
Use the [full distribution scorer](../tools/ridebook/score_cloud.py) with the later fix's recorded `sigma_m` as the per-axis observation deviation.
Of 505 samples, 171 had complete forecasts, 334 had partial forecasts and zero had missing forecasts.
The 415 samples without a later fix included all 334 partial forecasts. The table covers the 90 complete pairs.

| Fix age at forecast | Pairs | Mean energy score (map m) | Observed coverage at 50 / 80 / 90 / 95% |
|---|---:|---:|---|
| Under 10 s | 66 | 41.2 | 19.7 / 33.3 / 39.4 / 45.5% |
| 10 to under 60 s | 2 | 118.5 | 0 / 0 / 0 / 0% |
| 60 to under 300 s | 10 | 113.5 | 60 / 90 / 100 / 100% |
| 300 s or more | 12 | 252.5 | 100 / 100 / 100 / 100% |
| All | 90 | 79.1 | 34.4 / 47.8 / 53.3 / 57.8% |

The short-age forecasts were too narrow for repeat observations. With five-minute sampling, six of 13 short-age pairs fell in the 90% region.
Both measurements came from the same receiver. The intervals overlap in the one-minute sample. The long outage supplied no reference fixes.
Test a slowly changing receiver bias and a stationary motion hypothesis against independent observations on a new journey before changing the train model.

## Replay results

Use the [recordings and reference split](assist-timing.md#recordings-and-measures) from the timing test.
NS is Nice–Shanklin. IC is IC 641. Use IC as a separate journey check.
Both recordings informed the final schedule choice. Reserve a new trip for independent validation.
Each cell gives **mean energy score in metres · observed coverage in percent at 50/80/90/95%**.
A smaller score is better. Compare coverage with each nominal percentage.
Group by age of the last measurement in the baseline. Use the same withheld observations and receiver uncertainty in each comparison.
Station and age rows subdivide the all-times row in different ways. A time with a partial forecast in any arm goes into the partial group.

### One search 90 seconds before projected arrival

Compare the earlier motion model with the new stopping positions. Keep the same phone search time.
All eligible references had forecasts. The complete station tests cover 14 NS calls and seven IC calls.
The 90% coverage rose on both journeys. IC still has poor coverage, especially in the partial group.
The 13 partial NS station samples had a higher mean score with the new model.

| Journey / receiver | Forecast | Group | Samples | Previous | New |
|---|---|---|---:|---|---|
| NS / phone | complete | station | 172 | 80.80 · 43/61.6/73.3/82.6 | 80.30 · 51.7/72.7/85.5/91.3 |
| NS / phone | partial | station | 13 | 28.17 · 23.1/53.8/69.2/76.9 | 36.01 · 23.1/46.2/69.2/76.9 |
| IC / badge | partial | station | 36 | 99.03 · 0/0/8.3/25 | 99.03 · 0/0/8.3/25 |
| IC / phone | complete | station | 81 | 189.75 · 13.6/46.9/64.2/70.4 | 185.35 · 17.3/60.5/75.3/79 |
| IC / phone | partial | station | 8 | 124.86 · 25/50/50/50 | 124.86 · 25/50/50/50 |
| NS / phone | complete | all | 236 | 134.06 · 46.2/64.4/76.3/84.7 | 133.71 · 52.5/72.5/85.2/91.1 |
| NS / phone | partial | all | 26 | 172.38 · 57.7/73.1/80.8/84.6 | 176.37 · 57.7/69.2/80.8/84.6 |
| IC / badge | partial | all | 105 | 308.51 · 0/0/11.4/33.3 | 308.51 · 0/0/11.4/33.3 |
| IC / phone | complete | all | 106 | 254.08 · 19.8/50/64.2/69.8 | 251.01 · 22.6/60.4/72.6/76.4 |
| IC / phone | partial | all | 21 | 308.87 · 14.3/23.8/42.9/47.6 | 308.87 · 14.3/23.8/42.9/47.6 |
| NS / phone | complete | &lt;300s | 47 | 94.58 · 57.4/83/87.2/95.7 | 95.33 · 59.6/83/89.4/95.7 |
| NS / phone | partial | &lt;300s | 5 | 24.00 · 40/80/100/100 | 25.13 · 40/80/100/100 |
| IC / phone | complete | &lt;300s | 4 | 210.76 · 0/50/50/75 | 210.76 · 0/50/50/75 |
| NS / phone | complete | 300-599s | 163 | 151.22 · 45.4/61.3/74.2/82.2 | 150.71 · 52.1/69.3/82.2/89 |
| NS / phone | partial | 300-599s | 21 | 207.71 · 61.9/71.4/76.2/81 | 212.38 · 61.9/66.7/76.2/81 |
| IC / badge | partial | 300-599s | 96 | 334.00 · 0/0/12.5/36.5 | 334.00 · 0/0/12.5/36.5 |
| IC / phone | complete | 300-599s | 75 | 181.62 · 20/53.3/66.7/68 | 177.85 · 24/68/76/77.3 |
| IC / phone | partial | 300-599s | 18 | 347.61 · 16.7/16.7/38.9/44.4 | 347.61 · 16.7/16.7/38.9/44.4 |
| NS / phone | complete | 600s+ | 26 | 97.92 · 30.8/50/69.2/80.8 | 96.56 · 42.3/73.1/96.2/96.2 |
| IC / badge | partial | 600s+ | 9 | 36.63 · 0/0/0/0 | 36.63 · 0/0/0/0 |
| IC / phone | complete | 600s+ | 27 | 461.78 · 22.2/40.7/59.3/74.1 | 460.19 · 22.2/40.7/66.7/74.1 |
| IC / phone | partial | 600s+ | 3 | 76.43 · 0/66.7/66.7/66.7 | 76.43 · 0/66.7/66.7/66.7 |

### Repeated searches with fixed timing

Use the same five initial cooldowns for both motion models. Search as soon as the cooldown expires.
All references had forecasts. The station coverage gain on NS persists.
For long gaps, the energy scores remain high. The IC badge and phone had different periods of reception.

| Journey / receiver | Forecast | Group | Samples | Previous | New |
|---|---|---|---:|---|---|
| NS / phone | complete | station | 1185 | 171.84 · 41.8/66.1/77.7/83.2 | 171.14 · 48.7/76.6/86.6/90.3 |
| IC / badge | complete | station | 545 | 81.92 · 26.1/62.4/70.1/75.8 | 81.96 · 26.2/62.4/70.1/75.8 |
| IC / phone | complete | station | 1465 | 1787.33 · 25.2/46.8/58.4/67 | 1786.30 · 26.8/48.3/59.4/68.1 |
| NS / phone | complete | all | 11691 | 1226.94 · 35.4/62.3/74.8/80.5 | 1227.29 · 36.2/63.4/75.6/81.2 |
| NS / phone | partial | all | 2129 | 3350.90 · 46.4/64.9/68.8/73.9 | 3350.90 · 46.4/64.9/68.8/73.9 |
| IC / badge | complete | all | 1435 | 490.79 · 45.6/70.2/74.6/78.3 | 490.71 · 45.6/70.2/74.6/78.3 |
| IC / phone | complete | all | 3545 | 1525.21 · 37.5/61.2/69.2/74.6 | 1529.04 · 37.3/61.1/69.9/75.2 |
| NS / phone | complete | &lt;300s | 5821 | 627.19 · 40.4/66.9/77.4/83.5 | 627.23 · 41/68/78.6/84.7 |
| NS / phone | partial | &lt;300s | 776 | 650.27 · 58.9/73.3/76.4/82.9 | 650.27 · 58.9/73.3/76.4/82.9 |
| IC / badge | complete | &lt;300s | 750 | 418.15 · 46.5/62.3/68.3/72 | 418.12 · 46.5/62.3/68.3/72 |
| IC / phone | complete | &lt;300s | 1520 | 597.83 · 42.6/64.5/72.7/78.4 | 600.69 · 42/64.7/73.6/79.1 |
| NS / phone | complete | 300-599s | 5058 | 1790.16 · 30.2/57/70.8/76.5 | 1790.82 · 31.2/58.1/71.4/76.8 |
| NS / phone | partial | 300-599s | 1123 | 2722.74 · 41.9/61.4/64.1/68.6 | 2722.74 · 41.9/61.4/64.1/68.6 |
| IC / badge | complete | 300-599s | 618 | 486.36 · 47.7/76.5/79.6/83.7 | 486.43 · 47.7/76.5/79.6/83.7 |
| IC / phone | complete | 300-599s | 1390 | 2285.14 · 35.2/56.8/64.1/68.8 | 2290.98 · 35.3/56.3/65/69.3 |
| NS / phone | complete | 600s+ | 812 | 2018.07 · 32/62.9/80.8/84 | 2018.68 · 32.4/63.7/80.9/84 |
| NS / phone | partial | 600s+ | 230 | 15529.63 · 26.5/53/66.1/69.6 | 15529.63 · 26.5/53/66.1/69.6 |
| IC / badge | complete | 600s+ | 67 | 1344.77 · 16.4/100/100/100 | 1342.68 · 16.4/100/100/100 |
| IC / phone | complete | 600s+ | 635 | 2081.61 · 30.6/62.7/72/78.4 | 2083.39 · 30.6/63/72.1/78.9 |

### Request schedule during a local receiver outage

Both policies use the new motion model. Compare the earlier GPS rule with the current scheduler.
The previous rule uses the same tunnel and spread checks as the earlier badge.
The replay keeps the selected service, the first observation and the initial cooldown identical.
The phone returns a position only during a 15-second search. Use five seconds for startup.
Each short check takes three seconds and returns an empty cache.
This prevents the simulated sleeping phone from using the continuous trace as a source of free fixes.
Network reports, satellite measurements, Bluetooth discovery and real power costs need a field test.

Repeat the same journeys with 60, 180, 300, 420 and 540 seconds left before the first opportunity.
Each journey contributes five runs. These are repeated measurements of the same trips.
Both rules used 414 NS searches with 333 positions and 112 IC searches with 92 positions.
The new scheduler also used 105 NS checks and 28 IC checks.
Both rules missed forecasts at the same three NS phone samples. All IC samples had forecasts.

The NS station scores were nearly equal. The IC phone score fell slightly at stations.
The IC badge station score rose from 81.93 to 88.84 m and 90% coverage fell from 76.5% to 76.1%.
The results give mixed evidence for the schedule. Measure the extra information and cost of actual checks on the next trip.

| Journey / receiver | Forecast | Group | Samples | Previous | New |
|---|---|---|---:|---|---|
| NS / phone | complete | station | 1185 | 169.96 · 51.6/78.8/87.6/91.1 | 169.99 · 51.6/78.8/87.6/91.1 |
| IC / badge | complete | station | 545 | 81.93 · 29.5/70.8/76.5/78.9 | 88.84 · 29.2/68.4/76.1/78.5 |
| IC / phone | complete | station | 1465 | 1885.98 · 24.8/47.5/58.8/66.1 | 1885.20 · 24.8/47.4/58.7/66.1 |
| NS / phone | complete | all | 12011 | 1234.82 · 36.7/62.4/75.2/81.2 | 1234.84 · 36.7/62.4/75.2/81.2 |
| NS / phone | partial | all | 1806 | 3775.99 · 41.4/62.8/69.2/75.6 | 3775.99 · 41.4/62.8/69.2/75.6 |
| IC / badge | complete | all | 1435 | 433.39 · 52.8/75.7/80.4/83.3 | 435.17 · 52.7/74.4/80.7/83.8 |
| IC / phone | complete | all | 3545 | 1808.06 · 36.2/60.7/70/74.3 | 1797.59 · 36.3/60.8/70/74.4 |
| NS / phone | complete | &lt;300s | 5966 | 606.02 · 41.9/67.6/78.9/85.4 | 606.04 · 41.9/67.6/78.9/85.4 |
| NS / phone | partial | &lt;300s | 525 | 790.79 · 61/76.2/79.8/82.1 | 790.79 · 61/76.2/79.8/82.1 |
| IC / badge | complete | &lt;300s | 736 | 387.46 · 46.5/66.2/70.4/74.9 | 392.47 · 46.7/63.3/70.9/76 |
| IC / phone | complete | &lt;300s | 1483 | 641.86 · 38/61.4/71.6/77.2 | 643.51 · 37.5/61.2/71.4/77.3 |
| NS / phone | complete | 300-599s | 5136 | 1779.05 · 31.8/56.7/70.5/76.6 | 1779.05 · 31.8/56.7/70.5/76.6 |
| NS / phone | partial | 300-599s | 999 | 2520.09 · 36.5/58.6/64.3/71.5 | 2520.09 · 36.5/58.6/64.3/71.5 |
| IC / badge | complete | 300-599s | 593 | 503.13 · 58/83.1/89.4/90.7 | 501.04 · 57.7/83.8/89.4/90.7 |
| IC / phone | complete | 300-599s | 1354 | 2335.09 · 37.9/62.9/70.3/71.8 | 2338.14 · 38/62.9/70.3/71.8 |
| NS / phone | complete | 600s+ | 909 | 2286.87 · 30.6/60.9/77.6/79.3 | 2286.88 · 30.6/60.9/77.6/79.3 |
| NS / phone | partial | 600s+ | 282 | 13782.64 · 22/52.8/66.7/78 | 13782.64 · 22/52.8/66.7/78 |
| IC / badge | complete | 600s+ | 106 | 362.14 · 67/100/100/100 | 363.19 · 66/98.1/100/100 |
| IC / phone | complete | 600s+ | 708 | 3242.90 · 29.2/55.2/66.2/73 | 3181.19 · 30.5/55.8/66.5/73.3 |

### Find the cause of station misses

In the outage replay, use `diagnose` for one arm. The age is time since that arm's last delivered measurement, measured from its original timestamp.
Use the probability of a platform dwell across all paths. The `wait` group has at least 80% at a stop.
The `run` group has at most 20%. The `mixed` group contains the other forecasts.
A stop at a signal can belong to the run group.

These rows use the current policy and the same five runs. All station forecasts were complete.
The three missing NS samples and all partial NS forecasts were away from the station group.
The station group uses the reference position for selection. Use the full-trip scores above to assess changes.

| Journey / receiver | Age or group | Samples | Score (m) · coverage (%) | Outside 90% |
|---|---|---:|---|---:|
| NS / phone | &lt;60s | 100 | 46.16 · 62.0/87.0/90.0/93.0 | 10 |
| IC / badge | &lt;60s | 87 | 57.30 · 19.5/35.6/49.4/59.8 | 44 |
| IC / phone | &lt;60s | 159 | 69.05 · 46.5/67.9/71.1/80.5 | 46 |
| NS / phone | 60-299s | 450 | 137.55 · 44.9/73.6/81.6/86.2 | 83 |
| IC / badge | 60-299s | 286 | 63.92 · 24.5/60.5/69.9/71.3 | 86 |
| IC / phone | 60-299s | 490 | 787.10 · 22.2/46.9/61.4/68.2 | 189 |
| NS / phone | 300-599s | 558 | 190.44 · 57.0/81.4/90.5/93.5 | 53 |
| IC / badge | 300-599s | 136 | 160.61 · 50.7/97.8/100.0/100.0 | 0 |
| IC / phone | 300-599s | 464 | 3804.70 · 17.5/38.8/43.1/46.6 | 264 |
| NS / phone | 600s+ | 77 | 372.12 · 37.7/80.5/98.7/98.7 | 1 |
| IC / badge | 600s+ | 36 | 91.90 · 8.3/100.0/100.0/100.0 | 0 |
| IC / phone | 600s+ | 352 | 1703.90 · 28.4/50.3/69.9/82.7 | 106 |
| NS / phone | run | 409 | 321.70 · 36.7/70.2/80.9/86.8 | 78 |
| IC / badge | run | 62 | 175.98 · 37.1/79.0/100.0/100.0 | 0 |
| IC / phone | run | 620 | 3439.77 · 12.1/31.5/39.7/44.5 | 374 |
| NS / phone | mixed | 434 | 126.28 · 63.1/89.4/97.0/98.8 | 13 |
| IC / badge | mixed | 216 | 132.42 · 31.5/96.3/98.1/100.0 | 4 |
| IC / phone | mixed | 490 | 1233.96 · 51.6/86.3/91.6/91.8 | 41 |
| NS / phone | wait | 342 | 44.01 · 54.7/75.7/83.6/86.3 | 56 |
| IC / badge | wait | 267 | 33.35 · 25.5/43.4/52.8/56.2 | 126 |
| IC / phone | wait | 355 | 69.05 · 10.1/21.7/46.5/68.5 | 190 |

Two IC calls account for 92.3% of the sum of station scores against the phone, and 40.0% of the full phone score sum.
Savona had 505 samples with a mean score of 3,761.99 m. Finale Ligure had 235 with a mean score of 2,767.19 m.
These waits are two events. Omitting Savona gives a mean station score of 898 m and 90% coverage of 60.0%.
Omitting Finale Ligure gives 1,717 m and 59.9%. Omitting both gives 292 m and 62.5%.

* The IC phone run group had 374 station misses. Of these, 306 had a reference speed below 1 m/s.
  In the Savona run with 180 s initial cooldown, a phone fix arrived near 17:02 UTC.
  Platform mass fell from 88.5% to less than 0.1% over 135 s. The phone still measured a stationary train.
  See the [station wait test](station-waits.md) for the later release model and the opposing traffic check.
* Of 190 misses in the IC phone wait group, 167 were ahead in the local direction of travel.
  For independent IC badge observations, 104 of 126 were ahead. These observations cluster at a few calls.
  The [station offset test](station-offsets.md) separates carriage position from uncertainty about departure.
* Only four of 605 IC phone station misses lay more than 100 m and three receiver standard deviations from every retained timetable curve.
  A nearby curve establishes geometric compatibility. Several tracks can still fit.

For the diagnostic, project each forecast point and the reference onto the tangent at the displayed position and its perpendicular.
Integrate the receiver noise into each one-dimensional rank.
Among radial misses, count ranks below 5% as behind and above 95% as ahead. Count either tail on the perpendicular as side.
A curved track can give both types of miss. The `far` count uses distance to the timetable curves.
The last two columns of the diagnostic report count phone speeds below 1 m/s and at least 5 m/s among misses.
The replay keeps all of these reference measurements separate from the estimator.

### Reproduce the comparison

Follow the [timing replay instructions](assist-timing.md#reproduce-the-test).
For the first two tables, compare the code before and after `f6521db`. Use `--live` and the `arr-90` row for the first table.
Use the five `--budget` runs and the `as-due` row for the second table.
For the third table use `0fc33cc` or later. Add `--policy` to each `--budget` run.
Supply all five output files to `report` for each journey.
Use `ede0051` for the first schedule experiment that allowed station priority to advance GPS.
Generate fresh outputs for the signed diagnostics. Pass the five policy outputs to
`python3 tests/assist_timing.py diagnose FILE...`. Use `--arm arr-90` with a single live timing replay.
Each diagnostic uses the selected arm's completion flag. The comparison tables use the common completion flag across arms.

## Read the decisions

Run `python3 tools/ridebook/flight_report.py FILE.ride --json` and inspect `assist`.
The badge records automatic requests before Bluetooth starts. It samples wait decisions at most once per minute.
The records apply when the badge can evaluate Assist. Compare these records with the actual type 19 replies.
Use `positive_gps_blocked` and `positive_check_blocked` to count opportunities during each cooldown.
Use `views` to check each screen. The main menu has ID 7.
The `lower_value` count shows decisions below the best available value after rounding.
The `acquisition` section counts automatic GPS replies by reason. It counts delivered positions separately.
A phone can refuse a search and still supply a position from its cache.

| Type 29 field | Meaning |
|---|---|
| Low two flag bits | 0 wait, 1 check, 2 GPS |
| Flags 4 and 8 | Retry and Endurance |
| `x_m`, `y_m` | Net GPS value and net check value in tenths of a metre |
| `measured_chain_or_unused_m`, `prior_chain_m` | Remaining GPS and check cooldowns in ms |
| `age_ms` | Age of last fix, or uptime during initial acquisition |
| `measured_dmps`, `scheduled_dmps`, `predicted_dmps` | Surprise, stop priority and opening weight, each multiplied by 1,000 |
| `spread_m` | Estimated spatial risk in metres, up to 65,534 |
| `delay_s` | Opportunity cost in tenths of a metre, up to 32,767 |
