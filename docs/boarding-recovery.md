<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Recover the direction after a long station wait

**Newport, 21 December 2026.** The badge detected a departure about 27 minutes early.
It kept two trains. Small differences in how well their routes fit the positions accumulated during the wait.
The phone then gave strong evidence for the other direction. Even that evidence left the wrong train in front.

The combined trial recovered the direction. It still gave too much probability to one of two trains on the same track.
The [later station calculation](rolling-replay.md#check-trains-on-the-same-track) uses the reported phone speed and course
to resolve a departure. It also accounts for time spent waiting on the platform.
The combined settings now run in the badge code and the host replay. The recorded badge used build `15c6901`.
Reserve a new complete journey for validation. Check the station read time and the receiver queue on the next badge run.

## Trace the recorded decision

All times are UTC. Use the [original field recording and card generation](rail-trial-1221.md#add-imu-data-to-the-recorded-inputs).
Read the SD evidence with [route_audit.py](../tools/ridebook/route_audit.py). Use the continuous phone recording as a separate check.

1. At 13:01:00 the rider selected a change of train. At 13:02:28 the station search found 19 services.
   The two loaded services started with equal probability.
2. From 13:02:35 to 13:02:42 the badge speed rose from 2.0 to 12.6 m/s. Its position moved about 76 m north.
   The phone stayed below 1 m/s. The badge reported a position uncertainty of about 4 m.
   At 13:02:37 the displacement and speed passed the departure test. The test dated the departure to 13:02:35.
3. The second search found 18 services. The same two remained in memory: `GW631900` to Cardiff and `GW643400` towards Bristol Parkway.
   The published departure of `GW632100` was 13:24. This was outside the five-minute early search window.
   The actual train was absent from all 18 proposals.
4. [StationRide](../tools/ridebook/station_ride.hpp) refreshes a boarding presence every 120 s. A departure ends this process.
   A new cluster at the same place kept the earlier visit. The visit also prevented a moving search.
   The badge kept the same service windows until the rider selection at 13:38:12.
5. The station clocks used the measured positions and speeds. The badge position model allows for shared errors over 15 s.
   Repeated small differences still accumulated during the long wait. The service odds had no transition back to a possible new choice.

Use the natural logarithm of the odds for Cardiff versus Bristol. A positive change favours Cardiff.
Route generation 10 in the SD journal has 1,507 distinct badge epochs from 13:02:10 to 13:29:18, including 19 initial epochs.
The initial epochs set the clocks. The net badge contribution was −85.02: −87.65 from position and +2.63 from speed.
Of these epochs, 1,479 came after the false departure confirmation at 13:02:37.
The input log has 1,503 badge fixes for the full interval. Four epochs at 13:09:23–24 and 13:20:16–17 have evidence rows only.
This is one difference between the replay inputs and the live filter.

| Phone measurement | Speed | Bearing | Before | Change | After |
|---|---:|---:|---:|---:|---:|
| 13:29:27 | 11.8 m/s | 214° | −85.59 | +1.57 | −84.02 |
| 13:29:50 | 13.8 m/s | 200° | −83.60 | +2.04 | −81.56 |
| 13:30:37 | 22.3 m/s | 200° | −77.88 | +14.99 | −62.89 |
| 13:37:32 | 32.6 m/s | 218° | −64.51 | +23.55 | −40.96 |

Other evidence and the replay of delayed reports change the odds between rows. The 13:29:50 report arrived about 40 s late.
The 13:30:37 observation multiplied the Cardiff odds by **3.22 million**. The resulting odds were still about 4.9 × 10⁻²⁸.
Position supplied +11.75 and speed supplied +3.24. The installed service model sets the absolute course weight to zero.
The local rail model and moving discovery have separate uses for course.

The badge also estimated the chance of a different track for each service. The local track share rose to 5.01% at 13:30:37.
It reached 99.998% at 13:37:32. This explains the return of the marker before the rider selected a train.
The service odds still favoured the eastbound train. At the last paired forecast before recovery the marker error was 28,248 m.

### Check the cause

In a copy of the input, omit the eight badge fixes at 13:02:35–42. Keep all other inputs and reference times.
The automatic list then refreshed through 13:29. The last two windows included a Cardiff train.
Changing only the eight speeds to zero gave another departure at 13:02:49 during a second burst.
Both interventions are diagnostic. The trials below keep every recorded input.

## Test three changes separately

Revision `2d67d74` tested each change separately. The [host replay](../tests/recorded_replay.h) now compares
the combined settings (`all`) with the earlier behaviour (`prior-boarding`).
The parameters apply at every station. The later rider choice supplies an audit label only for earlier observations.

- **`renew`** gives the rider a chance to choose another train while near a platform.
  [BoardingNoise](../tools/ridebook/position_factor.hpp) uses the **previous** position and speed to estimate exposure `h`.
  Average a Gaussian proximity kernel over the receiver error. Use scales of 150 m and 2 m/s.
  Average over the loaded station locations. For elapsed seconds `t`, set `k = h × (1 − exp(−t / 600))`.
  For `n` loaded services, predict `p′ᵢ = (1 − k) pᵢ + k / n`. Apply the next measurement likelihood once.
  A late fix can change the odds. Only a new forward epoch advances the transition.
  `slow-renew` uses 3,600 s. Pinned journeys and moving searches retain their existing models.
- **`refresh`** allows a new settled cluster at the same boarding stop to advance the timetable query.
  Use the existing 120 s interval and 200 m same-place test. Keep the measured departure and dwell in the visit log.
  Commit the new proposal after the card read succeeds. The model still has a bounded set of loaded clocks.
- **`station-bank`** applies the moving search width calculation to station proposals.
  [TrainPage](../firmware/atlas_pro/src/card_schedule.h) uses the effective number of candidates among the first six.
  [CardPassage](../firmware/atlas_pro/src/card_passage.h) keeps matching clocks on a reorder or a strict expansion.
  A replacement can lose earlier service evidence. The new clocks use the retained receiver history.
  Forecasts with omitted services remain partial.

The **combined** trial uses `renew+refresh+station-bank`. The `bearing` test adds the existing course likelihood at weight 0.35.
`reverse-bearing` reverses only this extra likelihood. The GPS measurement, speed and other course consumers stay the same.

## Compare matched forecasts

Use [mean energy score and calibration](offline-flight.md#score-the-position-distribution). Each table cell gives the score in map metres,
then observed coverage at 50/80/90/95% in percent. Lower scores and coverage near the specified levels are preferable.
The scores and coverage include the reference receiver uncertainty. A partial pair has incomplete support on at least one side.
All tests in these tables supplied a forecast at each paired time. Measure age from the last control fix.

### Newport, 13:30:38–13:37:28

These 28 partial forecasts share one GPS gap. The other column uses the remaining 158 partial pairs on 21 December.

| Trial | Newport | Other partial pairs |
|---|---|---|
| Installed model | 10345.97 · 0/0/0/0 | 464.00 · 41.8/68.4/71.5/73.4 |
| Bearing | 10375.14 · 0/0/0/0 | 463.52 · 42.4/68.4/71.5/73.4 |
| Reverse bearing | 9799.74 · 0/0/0/0 | 464.04 · 41.8/68.4/71.5/73.4 |
| Renew | 2298.53 · 35.7/50.0/75.0/100 | 448.52 · 41.8/68.4/71.5/74.1 |
| Slow renewal | 2298.54 · 35.7/50.0/75.0/100 | 461.47 · 41.8/68.4/71.5/74.1 |
| Refresh | 7732.81 · 0/0/0/3.6 | 463.96 · 41.8/68.4/71.5/73.4 |
| Station bank | 10385.53 · 0/0/0/0 | 463.97 · 41.8/68.4/71.5/73.4 |
| Renew + refresh | 7737.65 · 0/0/0/3.6 | 448.11 · 41.8/68.4/71.5/73.4 |
| Renew + station bank | 4545.84 · 3.6/7.1/10.7/32.1 | 448.08 · 41.8/68.4/71.5/73.4 |
| Refresh + station bank | 4139.49 · 100/100/100/100 | 464.39 · 41.8/68.4/71.5/74.1 |
| **Combined** | **794.89 · 53.6/100/100/100** | **448.54 · 41.8/68.4/71.5/74.1** |
| Combined + bearing | 1508.90 · 100/100/100/100 | 448.25 · 42.4/68.4/71.5/74.1 |
| Combined + reverse bearing | 1667.86 · 39.3/57.1/100/100 | 448.18 · 41.8/68.4/71.5/73.4 |

Renewal alone brought the probability of `GW631900` to 5.0% at 13:29:27 and 73.8% at 13:29:50.
The last refresh at 13:27:40 placed a terminating train first and an eastbound train second.
It placed `GW632100` fifth. A wider search kept it in memory. At 13:30:37 the combined trial gave 99.40% to `GW850400`
and 0.28% to `GW632100`. Both go to Cardiff. The selected train continues beyond Cardiff.

This distinction matters. GPS can resolve the direction much better than the service on a common section of line.
With GPS alone, the same trial gave `GW632100` 3.12% at 13:30:37. With all inputs and double GPS position sigmas,
it gave 32.89%. The wider sigmas raised the whole-journey partial score from 500.68 to 772.07 m.
See [the test of shared timing errors between trains on the same track](common-track.md).

| Newport fix age | Pairs | Installed model | Combined |
|---|---:|---|---|
| Under 10 s | 1 | 1267.51 · 0/0/0/0 | 8.15 · 100/100/100/100 |
| 10–59 s | 3 | 1949.52 · 0/0/0/0 | 53.34 · 100/100/100/100 |
| 60–299 s | 16 | 7963.82 · 0/0/0/0 | 574.03 · 68.8/100/100/100 |
| 300–599 s | 8 | 19393.75 · 0/0/0/0 | 1613.02 · 0/100/100/100 |

### All three rail legs on 21 December

The receipt clock gave 1,116 pairs, 87 missing references and 15 shared observations. Each run resolved both rider selections.
All 1,116 control score rows matched the earlier replay exactly.
The total score changed from 760.00 · 46.1/68.9/74.6/80.6 to 518.17 · 47.4/71.4/77.1/83.2.
Excluding the Newport gap gives 513.30 · 47.2/70.7/76.6/82.6 and 511.05 · 47.2/70.7/76.5/82.7.

| Pair | Fix age | Count | Installed model | Combined |
|---|---|---:|---|---|
| Complete | Under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.20 · 50.0/71.4/76.2/85.7 |
| Complete | 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 104.44 · 49.1/72.1/77.0/87.3 |
| Complete | 60–299 s | 552 | 509.39 · 48.4/69.9/75.4/81.0 | 509.41 · 48.4/69.9/75.2/81.0 |
| Complete | 300–599 s | 171 | 1084.64 · 46.2/73.7/84.8/91.2 | 1084.57 · 46.2/73.7/84.8/91.2 |
| Complete | All | 930 | 521.68 · 48.2/71.1/77.4/84.2 | 521.67 · 48.2/71.1/77.3/84.2 |
| Partial | Under 10 s | 27 | 96.08 · 51.9/66.7/70.4/70.4 | 49.41 · 55.6/70.4/74.1/77.8 |
| Partial | 10–59 s | 24 | 288.15 · 37.5/75.0/75.0/75.0 | 53.57 · 50.0/87.5/87.5/87.5 |
| Partial | 60–299 s | 79 | 1771.78 · 36.7/59.5/62.0/65.8 | 272.28 · 50.6/79.7/82.3/86.1 |
| Partial | 300–599 s | 55 | 3825.92 · 25.5/45.5/49.1/49.1 | 1201.20 · 25.5/60.0/63.6/63.6 |
| Partial | 600 s or more | 1 | 3092.41 · 0/0/0/0 | 2929.89 · 0/0/0/0 |
| Partial | All | 186 | 1951.61 · 35.5/58.1/60.8/62.4 | 500.68 · 43.5/73.1/75.8/78.0 |

In this host run the largest read count on an automatic station fix rose from 159,744 to 461,824 bytes.
Cache state affects this count. Check card latency, evidence queue capacity and receiver delivery on hardware before field use.

### Earlier journeys

On the recorded Nice–Shanklin journey, 753 targets followed an explicit choice. The other 108 had zero competing station clocks.
Both models gave identical scores and coverage in every age group. All five rider choices resolved.

| Fix age | Complete: count · score and coverage | Partial: count · score and coverage |
|---|---|---|
| Under 10 s | 8 · 35.43 · 37.5/62.5/87.5/100 | — |
| 10–59 s | 113 · 99.94 · 46.9/73.5/84.1/91.2 | 8 · 58.19 · 75/87.5/100/100 |
| 60–299 s | 349 · 591.40 · 42.1/63.6/76.8/86.3 | 58 · 966.54 · 22.4/44.8/51.7/84.5 |
| 300–599 s | 166 · 1271.32 · 52.4/69.9/84.9/91.6 | 87 · 3565.80 · 16.1/27.6/43.7/69.0 |
| 600 s or more | 57 · 2038.49 · 12.3/57.9/79.0/84.2 | 15 · 3440.83 · 6.7/26.7/60.0/73.3 |
| All | 693 · 786.74 · 42.9/66.2/80.2/88.3 | 168 · 2490.25 · 20.2/36.3/50.6/76.2 |

To exercise automatic boarding, [start the model again](../tests/platform_trial.h) at each slow cluster in earlier phone recordings.
Reserve the first second of every 15 s interval for scoring. Find 20 s at up to 2 km/h with gaps up to 3.5 s.
Supply the remaining phone positions in delivery order through the first measurement at 8 m/s or more.
Withhold the next ten minutes of inputs. Score the reserved phone positions after receipt of that last measurement.
The same receiver can share errors across epochs. Overlapping gaps can share targets.

There were 23 starts: nine on IC 641, one on IC21 667 and thirteen on Nice–Shanklin.
The 662 pairs include zero missing forecasts. The wider search supplied most of the gain.
Renewal alone gave 2742.07 · 23.8/37.1/49.0/55.3 on partial pairs. The wider search alone gave 2644.48 · 23.6/36.7/48.6/55.2.
The refresh switch had no measurable effect here. One 22-target start on Nice–Shanklin accounted for about 55% of the total score reduction.
The 90% regions still missed about half the partial targets. Treat this as a test of recovery after a stop.

| Pair | Fix age | Count | Installed model | Combined |
|---|---|---:|---|---|
| Complete | 10–59 s | 9 | 337.24 · 44.4/55.6/55.6/55.6 | 337.24 · 44.4/55.6/55.6/55.6 |
| Complete | 60–299 s | 39 | 2009.39 · 38.5/41.0/41.0/41.0 | 2009.39 · 38.5/41.0/41.0/41.0 |
| Complete | 300–599 s | 34 | 6919.32 · 29.4/29.4/32.4/35.3 | 6919.32 · 29.4/29.4/32.4/35.3 |
| Complete | All | 82 | 3861.68 · 35.4/37.8/39.0/40.2 | 3861.68 · 35.4/37.8/39.0/40.2 |
| Partial | Under 10 s | 9 | 65.14 · 66.7/66.7/77.8/77.8 | 45.79 · 66.7/66.7/77.8/77.8 |
| Partial | 10–59 s | 59 | 316.50 · 15.3/37.3/49.2/49.2 | 307.38 · 13.6/32.2/45.8/49.2 |
| Partial | 60–299 s | 267 | 1747.94 · 18.7/34.8/50.9/61.0 | 1622.65 · 18.7/35.2/51.3/64.0 |
| Partial | 300–599 s | 245 | 4506.77 · 29.8/38.4/45.7/49.8 | 4341.62 · 29.8/38.4/46.9/55.9 |
| Partial | All | 580 | 2741.58 · 23.8/37.1/49.0/55.3 | 2612.91 · 23.6/36.7/49.3/59.3 |

## Repeat the tests

Use [the field replay procedure](field-twin.md#replay-the-installed-model) with the original atlas for each recording.
For 21 December, use [the three rail windows](rail-trial-1221.md) and `--sync-receipts`.
Check `choices=2 unresolved=0`. Both train choices occur after the relevant automatic searches.

Use revision `5f55ecf` for the two settings in these tables. At `da56591` the same command compares the
installed version with the [new station model](rolling-replay.md#use-the-phone-course-during-boarding):

```sh
replay --field-replay "$WORK/checked.ride" prior-boarding < "$WORK/refs" > "$WORK/boarding"
python3 tests/fusion_lab.py report --baseline prior-boarding "$WORK/boarding"
```

All 2,639 paired forecasts in the two journeys and the earlier station tests reproduced the scores and coverage
of the original comparison. For the individual changes, use revision `2d67d74`:

```sh
arms=renew,slow-renew,refresh,renew+refresh,station-bank,renew+station-bank
arms=$arms,refresh+station-bank,renew+refresh+station-bank,bearing,reverse-bearing
arms=$arms,renew+refresh+station-bank+bearing,renew+refresh+station-bank+reverse-bearing
replay --field-replay "$WORK/checked.ride" "$arms" < "$WORK/refs" > "$WORK/boarding"
python3 tests/fusion_lab.py report "$WORK/boarding"
```

`StationMass` gives the trial, receiver delivery tick, generation, packed run, service probability and local track probability given that service.
Join the run to `Candidate` at the same tick. The candidate slot is one-based. Zero means the route is outside memory.
For the GPS sensitivity checks add `+wide-gps` or `+no-network+no-rf+no-ranges` to the combined trial.

For the earlier departures use the [automatic input files](fusion-lab.md#check-automatic-service-discovery) at offset zero.
The table uses the original `P` format, with position precision and fixed motion errors. The test also accepts `Q` with motion errors.
Use 09:50–10:56, 11:03–12:15, 15:04–19:07 and 19:17–20:05 UTC on 13 December.
On 16–17 December use 18:00–05:55, 08:12–10:30, 10:51–10:57:54, 15:00–16:36 and 18:03–18:31 UTC.
Use one `--leg` per interval. The test reads the time limits only. It starts with an empty badge each time.

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - --automatic 0 > "$WORK/input"
replay --field-platforms < "$WORK/input" > "$WORK/platforms.1"
python3 tests/fusion_lab.py report --baseline prior-boarding --pool "$WORK"/platforms.*
```

`Platform` gives the trial, start index, leg, first and last input UTC in ms, input count, visits, matches, loaded paths and target count.
`Received` checks that all trials used the same input and delivery epochs. Use separate output files for separate recordings.
