<!-- SPDX-License-Identifier: GPL-3.0-only -->
# When to ask the phone for a position

## Decision from the 18 December 2026 replay

Give extra priority to a station approach when the badge can use a new observation.
Keep useful requests that are already due. Check for disagreement even when the predicted position range is small.
Treat 90 seconds before projected arrival as a candidate time for a test.
The tests below show two costs: poor coverage after a new observation and missed opportunities at later stops.

On Nice–Shanklin, **191 of 237** separate phone reference times near a station fell within 600 seconds of a recorded Assist reply.
Of these 191 times, 178 followed a reply with a position. The other 13 followed a reply with other data or a clock only.
These are samples of time near stations. A long wait can give many samples at one stop.
The other 46 samples can include radio retries, sleep and screen changes.
The badge waits 600 seconds after a completed search. Android also limits automatic start times and total GPS time.
A new station trigger alone can affect only some of these times.

### Scheduler test

See [Assist value and calibration](assist-value.md) for the station model, surprise calculation and full-leg comparison.
The badge records both request values, the selected action and both cooldowns.
See [GPS confidence](gps-confidence.md) for the separate badge and phone likelihood tests.

## Recordings and measures

* NS: Nice–Shanklin, 16–17 December. Use the five train intervals from the sleeper to the Island Line.
  Start each interval at the rider's service selection. Reserve the walks and ferry for a separate test.
* IC: IC 641, 13 December, 15:04–19:07 UTC. Use this separate journey for the first check after choosing 90 seconds on NS.
  Start at the first successful moving service lookup. Keep badge fixes as a separate reference stream.
  The two receivers have different periods of reception.
* Use the Europe SD edition from 13 December. Supply the selected service to the badge estimator.
  Keep phone positions in the first second of each 15-second UTC interval for scoring only.
  Use the remaining positions for simulation. Adjacent phone measurements can share errors.
* Give each search 15 seconds. Allow five seconds for startup. Use the first available radius at or below 25 m,
  or the smallest reported radius available in the window. Apply the result when the window closes.
  A failed search still consumes its window. Use the measurement time and the recorded delivery delay.
* The continuous recording kept the phone receiver warm. These tests measure timing with position reports only.
  Real acquisition, Bluetooth discovery, adaptive extensions, caches, network locations, raw signals and badge radio observations
  need separate tests. A real request can help through satellite measurements alone.

Each cell gives **mean energy score in metres · observed coverage in percent at 50/80/90/95%**.
A smaller score is better. Compare coverage with each nominal percentage.
Use the [full position distribution and receiver uncertainty](offline-flight.md#score-the-position-distribution).
Compare the same times within each row. Group times by age of the last measurement in the baseline.
Keep a time in the partial group if any policy gives a partial distribution. All scored times had forecasts for all policies.
A reception gap can also leave a period without a reference. These periods stay outside the scores.

## One additional search

Use the previous public call and one measurement from the preceding minute.
Check once per minute from eight minutes before published arrival.
Freeze the projected arrival and departure at the first eligible check.
Compare a single search with the seed alone (`none`). Use times from 90 seconds before projected arrival
through the next 240 seconds after arrival, up to the end of the leg.
For overlapping intervals use the closest projected arrival. Use a 500 m radius around the call for the station score only.

The initial check stopped three minutes before published arrival.
NS had 15 eligible calls out of 27. In the complete station group, the score fell from 118.33 to 84.04 m
with a search 90 seconds before arrival. Coverage at 90% fell from 89.3% to 69.1% (149 samples).
The late IC train had only two eligible calls out of ten. Both had lower scores but poor coverage after the search.

The following sensitivity check (`--live`) allows late trains.
Keep checking until projected arrival is 150 to 480 seconds away.
NS had 17 eligible calls, including two with zero references. IC had nine, including one with zero references.
Use a new journey for independent validation of this change.

| Journey / receiver | Forecast | Scope | Samples | none | arr-90 |
|---|---|---|---:|---|---|
| NS / phone | complete | station | 172 | 128.39 · 40.7/70.9/89/94.8 | 80.80 · 43/61.6/73.3/82.6 |
| NS / phone | complete | all | 236 | 217.17 · 39.4/69.9/88.6/93.6 | 134.06 · 46.2/64.4/76.3/84.7 |
| NS / phone | partial | station | 13 | 48.45 · 30.8/76.9/84.6/92.3 | 28.17 · 23.1/53.8/69.2/76.9 |
| NS / phone | partial | all | 26 | 763.66 · 19.2/46.2/50/80.8 | 172.38 · 57.7/73.1/80.8/84.6 |
| IC / phone | complete | station | 81 | 261.55 · 21/86.4/95.1/100 | 189.75 · 13.6/46.9/64.2/70.4 |
| IC / phone | complete | all | 106 | 353.55 · 21.7/82.1/94.3/99.1 | 254.08 · 19.8/50/64.2/69.8 |
| IC / phone | partial | station | 8 | 138.02 · 25/50/50/50 | 124.86 · 25/50/50/50 |
| IC / phone | partial | all | 21 | 573.03 · 9.5/19/19/19 | 308.87 · 14.3/23.8/42.9/47.6 |
| IC / badge | partial | station | 36 | 117.73 · 0/0/0/0 | 99.03 · 0/0/8.3/25 |
| IC / badge | partial | all | 105 | 599.97 · 0/0/0/0 | 308.51 · 0/0/11.4/33.3 |

| Journey / receiver | Forecast | Age (s) | Samples | none | arr-90 |
|---|---|---|---:|---|---|
| NS / phone | complete | &lt;300 | 47 | 269.03 · 61.7/68.1/83/87.2 | 94.58 · 57.4/83/87.2/95.7 |
| NS / phone | complete | 300-599 | 163 | 210.79 · 34.4/71.8/92.6/96.9 | 151.22 · 45.4/61.3/74.2/82.2 |
| NS / phone | complete | 600+ | 26 | 163.43 · 30.8/61.5/73.1/84.6 | 97.92 · 30.8/50/69.2/80.8 |
| NS / phone | partial | &lt;300 | 5 | 50.98 · 100/100/100/100 | 24.00 · 40/80/100/100 |
| NS / phone | partial | 300-599 | 21 | 933.34 · 0/33.3/38.1/76.2 | 207.71 · 61.9/71.4/76.2/81 |
| IC / phone | complete | &lt;300 | 4 | 570.28 · 0/100/100/100 | 210.76 · 0/50/50/75 |
| IC / phone | complete | 300-599 | 75 | 252.96 · 26.7/93.3/98.7/100 | 181.62 · 20/53.3/66.7/68 |
| IC / phone | complete | 600+ | 27 | 600.87 · 11.1/48.1/81.5/96.3 | 461.78 · 22.2/40.7/59.3/74.1 |
| IC / phone | partial | 300-599 | 18 | 655.84 · 11.1/11.1/11.1/11.1 | 347.61 · 16.7/16.7/38.9/44.4 |
| IC / phone | partial | 600+ | 3 | 76.16 · 0/66.7/66.7/66.7 | 76.43 · 0/66.7/66.7/66.7 |
| IC / badge | partial | 300-599 | 96 | 652.79 · 0/0/0/0 | 334.00 · 0/0/12.5/36.5 |
| IC / badge | partial | 600+ | 9 | 36.53 · 0/0/0/0 | 36.63 · 0/0/0/0 |

For complete station forecasts, a search at projected arrival scored 94.98 m on NS and 226.93 m on IC.
A search 30 seconds after projected departure scored 101.23 m and 183.87 m.
The latter policy kept 90% coverage at 89.5% and 95.1%. Some departure searches occur after the last reference.
The single IC call with independent badge references had partial forecasts. A search at arrival scored 47.67 m
with 38.9/52.8/94.4/94.4% coverage on its 36 station samples.
Startup allowances of zero and ten seconds gave 81.77 and 80.38 m for NS at the 90-second lead.
IC gave 189.18 and 188.80 m. The data support a broad window, with different results by call.

## Repeated searches during a badge GPS outage

Start each leg with the same phone position across policies. Simulate a continuous need for assistance.
Search as soon as the cooldown expires (`as-due`). Compare this with waiting up to two minutes for a search
90 seconds before the next projected arrival (`hold-90`). Recalculate the future schedule from the evidence in each policy.
Start the next 600-second cooldown at the end of every search. This tests the cost of waiting.
The deployed scheduler also checks the map, power mode, receiver state and tunnel forecast.

Repeat each leg with 60, 180, 300, 420 and 540 seconds left before the first search.
Each station sample occurs five times: 237 distinct NS phone times, 293 IC phone times and 109 IC badge times.
Use proximity to any mapped public call on the service for this station group.
The replay totals count the same trips five times.

| Journey | As due: searches / positions | Hold 90: searches / positions | Deferred |
|---|---:|---:|---:|
| NS | 426 / 342 | 424 / 340 | 19 |
| IC | 118 / 92 | 117 / 85 | 16 |

| Journey / receiver | Forecast | Scope | Samples | as-due | hold-90 |
|---|---|---|---:|---|---|
| NS / phone | complete | station | 1185 | 171.84 · 41.8/66.1/77.7/83.2 | 169.74 · 42.8/64.8/78/84.2 |
| NS / phone | complete | all | 11691 | 1226.94 · 35.4/62.3/74.8/80.5 | 1233.14 · 35.4/61/74.7/81.3 |
| NS / phone | partial | all | 2129 | 3350.90 · 46.4/64.9/68.8/73.9 | 3626.38 · 44.3/62.5/67.4/72.1 |
| IC / phone | complete | station | 1465 | 1787.33 · 25.2/46.8/58.4/67 | 1995.61 · 22.3/47/58.8/66.3 |
| IC / phone | complete | all | 3545 | 1525.21 · 37.5/61.2/69.2/74.6 | 1655.23 · 35.1/58.6/67.5/73.8 |
| IC / badge | complete | station | 545 | 81.92 · 26.1/62.4/70.1/75.8 | 83.26 · 29.2/61.7/70.5/77.4 |
| IC / badge | complete | all | 1435 | 490.79 · 45.6/70.2/74.6/78.3 | 522.38 · 44.9/68.3/75.5/79.7 |

| Journey / receiver | Forecast | Age (s) | Samples | as-due | hold-90 |
|---|---|---|---:|---|---|
| NS / phone | complete | &lt;300 | 5821 | 627.19 · 40.4/66.9/77.4/83.5 | 783.20 · 39.7/65.1/77.4/84.3 |
| NS / phone | complete | 300-599 | 5058 | 1790.16 · 30.2/57/70.8/76.5 | 1648.08 · 31.2/56.9/71.4/78 |
| NS / phone | complete | 600+ | 812 | 2018.07 · 32/62.9/80.8/84 | 1873.94 · 30.3/57/76.4/80.4 |
| NS / phone | partial | &lt;300 | 776 | 650.27 · 58.9/73.3/76.4/82.9 | 1945.95 · 53.5/69.1/72.9/77.6 |
| NS / phone | partial | 300-599 | 1123 | 2722.74 · 41.9/61.4/64.1/68.6 | 2396.59 · 41.7/59.8/65/70 |
| NS / phone | partial | 600+ | 230 | 15529.63 · 26.5/53/66.1/69.6 | 15300.58 · 26.5/53.9/60.4/63.5 |
| IC / phone | complete | &lt;300 | 1520 | 597.83 · 42.6/64.5/72.7/78.4 | 1431.77 · 38.1/60.7/70.1/75.5 |
| IC / phone | complete | 300-599 | 1390 | 2285.14 · 35.2/56.8/64.1/68.8 | 1806.99 · 36.7/57.4/65.3/72.2 |
| IC / phone | complete | 600+ | 635 | 2081.61 · 30.6/62.7/72/78.4 | 1857.92 · 24.6/56.4/66.3/73.4 |
| IC / badge | complete | &lt;300 | 750 | 418.15 · 46.5/62.3/68.3/72 | 543.23 · 52.1/75.9/82.9/83.2 |
| IC / badge | complete | 300-599 | 618 | 486.36 · 47.7/76.5/79.6/83.7 | 519.06 · 39/60.2/66.7/74.6 |
| IC / badge | complete | 600+ | 67 | 1344.77 · 16.4/100/100/100 | 319.51 · 19.4/58.2/73.1/86.6 |

Waiting for a 30-second lead gave a similar trade-off. Complete station scores were 165.05 m on NS,
1983.26 m on IC phone references and 80.57 m on IC badge references.
This small set of trips gives weak support for changing the request schedule.

## Request a fix after a predicted departure

Use the [replay setup](fusion-lab.md#prepare-a-private-work-directory). Keep the selected service and seed identical for all runs.

```sh
for offset in 60 180 300 420 540; do
    python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" "$TRAIN" \
        --budget "$offset" --departure | replay --assist-timing > "$WORK/depart-$offset"
done
python3 tests/assist_timing.py report "$WORK"/depart-*
```

At the first eligible instant, read the predicted calls. Use the departure forecast at this instant only.
The `dep+90` test can defer the request for up to 120 seconds to reach 90 seconds after a projected departure.
The other tests request immediately, aim for 30 seconds before arrival or 30 seconds after departure,
or add 60 seconds to each wait. Each search uses 15 seconds. Wait 600 seconds after each reply, including empty replies.

### Results on 19 December 2026

The five offsets repeat the same journeys. Count each receiver separately.
The totals were 426 → 424 searches on Nice–Shanklin, 118 → 117 on IC 641 and 86 → 85 on the other legs.
These are simulated search counts. Battery use and the time to get a real fix require a device trial.

| Reference | Forecasts | Pairs | Mean energy (m), immediate → dep+90 | Coverage 50/80/90/95 (%) |
|---|---|---:|---|---|
| Nice–Shanklin, phone | complete | 11,155 | 1,217 → 1,151 | 36.5/64.5/77.0/82.3 → 38.6/66.4/78.0/83.1 |
| | partial | 2,665 | 2,962 → 2,642 | 43.3/61.2/65.9/71.8 → 44.9/61.2/68.0/71.9 |
| IC 641, phone | complete | 3,545 | 1,427 → 1,398 | 38.8/63.1/73.3/78.8 → 36.1/62.4/72.4/78.2 |
| IC 641, badge | complete | 1,435 | 495 → 554 | 45.7/70.7/77.8/81.5 → 34.1/64.3/78.5/81.8 |
| IC21, RE80 and C3, phone | complete | 1,455 | 648 → 617 | 55.8/79.7/84.9/89.2 → 55.6/79.6/85.8/89.8 |

All targets had forecasts. Use the age in the immediate run to keep the target times paired.
The phone inputs and phone references can share receiver errors. The badge reference uses a different receiver at different times.

| Nice–Shanklin, fix age (s) | Pairs | Mean energy (m), immediate → dep+90 | Coverage 50/80/90/95 (%) |
|---|---:|---|---|
| Complete, <300 | 5,468 | 627 → 709 | 41/69/80/86 → 42/70/80/85 |
| Complete, 300–599 | 4,883 | 1,751 → 1,590 | 32/59/73/78 → 34/62/74/80 |
| Complete, 600+ | 804 | 1,984 → 1,493 | 33/64/81/84 → 42/73/84/89 |
| Partial, <300 | 1,129 | 640 → 1,453 | 54/68/72/80 → 52/65/71/77 |
| Partial, 300–599 | 1,298 | 2,736 → 2,175 | 37/57/61/65 → 40/57/64/67 |
| Partial, 600+ | 238 | 15,202 → 10,836 | 26/53/66/69 → 37/66/75/78 |

The later requests moved some large errors to earlier parts of the trip.
Keep the current scheduler. Compare the expected value of a fix now with its value after departure.

## Reproduce the test

Keep recordings, inputs and score files private. Use a private directory for `$WORK`.
Use the timetable edition that matches the trip. Run the build and replay with the project job scheduler and compiler cache.

```sh
umask 077
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" "$TRAIN" \
    --reference "$RIDE" --live > "$WORK/input"
python3 tests/check_europe_badge.py "$EDITION" --cache "$CACHE" \
    --assist-timing "$WORK/input" > "$WORK/result"
python3 tests/assist_timing.py report "$WORK/result"
```

Use UTC for both endpoints. Repeat `--leg` in time order. Use `@pin` as the train with `--choices FILE` for a recorded selection.
Use `--reference` for each independent badge recording. Omit it for a phone-only test.
Use `--warmup` for the startup allowance in seconds. Omit `--live` for the initial check.
For repeated searches, replace `--live` with `--budget SECONDS`. Supply the five result files together to `report`.
Add `--dwell` to `extract` for the [four station wait models](station-waits.md#reproduce-the-tests) with fixed search times.
Add `--motion` to a fixed budget for the [railway turn experiment](rail-turns.md#compare-four-replays).
Use `--offsets` for the [station offset test](station-offsets.md#reproduce-the-test) with `tests/station_offsets.py`.
Add `--replies FILE` to compare distinct station times with actual type 19 replies.
Use a continuous ride file from the same trip. The comparison adds the recorded age to the measurement UTC to get delivery time.
