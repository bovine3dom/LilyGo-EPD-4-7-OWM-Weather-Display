<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measured train motion, 21 December 2026

The gyro measured the direction of bends through long GPS gaps. The current turn model helped in controlled gaps of two to ten minutes.
With the full set of recorded inputs, it made the complete forecasts worse. Keep the IMU in the recorder during development.

This journey was the held-out test for the [turn model](rail-turns.md), [activity model](motion-windows.md)
and [interruption clocks](interruption-clocks.md). All settings came from earlier work. The Newport diagnosis is retrospective.
Reserve another full journey for changes that use these findings.

## Check the recording

Use the [paired recording check](field-twin.md#check-a-recording). The same badge boot contains the night and the ride.
Use all 12 segments in order. All 148,803 rows passed the checks. The next boot has 2,253 rows.
The phone files closed correctly. Match deliveries by request ID and measurement time. The badge counters for a whole boot span both files.

| Observation | Overnight | Journey |
|---|---:|---:|
| Phone sightings / acknowledged replies | 88 / 86 | 72 / 68 |
| Position deliveries on SD / distinct accepted fixes | 115 / 35 | 86 / 86 |
| Satellite groups offered / recorded | 469 / 469 | 149 / 149 |
| Groups with two or more GPS satellites / immediate updates | 408 / 408 | 147 / 147 |
| Updates that needed partial code phase | 275 | 11 |

Every accepted position had a matching fix. Coordinates, reported radius and both motion error fields agreed.
The night included 103 satellite pairs from eleven searches that gave zero GPS positions.
The SD file confirms that all 103 reached the estimator. The 408 updates also include two pairs absent from the separate phone raw stream.
The 1.23 encoder replay of the night produced 96 dated and 29 final samples. The field logs contain zero `burst` events.
Use a new field recording to check intermediate positions from 1.23.

During the journey, all 34 cache checks and 34 position replies reached the badge. Four other sightings ended before connection (GATT 147).
The 86 position deliveries include 52 dated positions. The 22,122 continuous GPS observations form a separate stream.
The screen-off heartbeats covered 7,274.638 s. Motion covered 7,274.619 s of that time.

## Compare sensors

The recording lasted 23,542.56 s. It contained 700,999 gyro, 1,043,692 gravity and 1,790,906 accelerometer samples.
The reader integrated 23,542.43 s. The longest gyro or gravity gap was 70.1 ms.
The 25 Hz setting requests a callback rate. Actual sample intervals vary. Use sensor times for integration.

Use these UTC intervals for Shanklin to Ryde, Portsmouth to Newport and Newport to Neath.
Keep the ferry and the transfer at Newport separate. The intervals include station stops.

```sh
windows=(--window 2026-12-21T08:07:00Z 2026-12-21T08:35:55Z
         --window 2026-12-21T09:22:00Z 2026-12-21T13:01:00Z
         --window 2026-12-21T13:28:00Z 2026-12-21T14:26:00Z)
python3 tools/ridebook/imu_check.py "$PHONE" "${windows[@]}" > "$WORK/imu.json"
```

[The sensor check](../tools/ridebook/imu_check.py) compares three-second intervals on the elapsed clock.
It interpolates the GPS bearing through north. It uses GPS samples on both sides of each endpoint.
Of 7,852 intervals, 1,733 fell outside the rail windows, 305 were short and 450 crossed a GPS gap over two seconds.
Another 124 shared GPS inputs with Assist. Two crossed a boundary. This left 5,238 pairs.
The replay below uses motion through GPS gaps and during searches too.

* All GPS speeds were at least 5 m/s in 3,737 intervals. Median absolute turn difference was 1.14°. The 90th percentile was 5.18°.
* GPS indicated at least 5° of turn in 512 intervals. The gyro agreed on direction in 448 (87.5%).
  The counts by leg were 18/18, 360/413 and 70/81. Adjacent intervals can belong to one bend.
* The gyro covered all 14 rail gaps of at least 30 s. From 10:59:32 to 11:08:24, GPS had gaps of 159, 176, 35 and 94 s.
  The integrated turn was −18.6°. The end bearings differed by −16.1°. Only the first bearing set the initial direction.
* In the 227 s gap near the Severn Tunnel, the gyro gave −37.9° and the end bearings gave −27.6°.
  In a later 48 s gap the gyro gave −83.8° and GPS gave −4.4°. All 48 s had high tilt.
  The endpoint check uses time fractions for the first and last intervals. It flags shared endpoints.
  Bearings at the two ends measure the net change. The path inside the gap remains uncertain.

### Vibration and changes of speed

Low tilt means at most 6° of accumulated rotation about horizontal axes in three seconds.
For the stop comparison, all speeds in a bracket must be below 1 m/s. Moving brackets use the 5 m/s limit above.
AUC is the probability that a random moving sample has more vibration than a random stopped sample. Ties count half.

| Low tilt | Moving / stopped | Median vibration, moving / stopped (m/s²) | AUC |
|---|---:|---:|---:|
| Island Line | 126 / 160 | 0.225 / 0.018 | 0.990 |
| Portsmouth–Newport | 973 / 284 | 0.190 / 0.136 | 0.781 |
| Newport–Neath | 185 / 77 | 0.152 / 0.075 | 0.896 |
| Combined | 1,284 / 521 | 0.189 / 0.093 | 0.855 |

For high tilt, the combined AUC fell to 0.601. The [fixed vibration likelihood](../tools/ridebook/rail_activity.hpp)
uses 0.018 m/s² at rest and about 0.075 m/s² at 30 m/s. Vibration alone favoured 30 m/s over rest
in 716 of 839 stopped intervals, including all 668 on the two mainland trains. The handling probability reduces its weight.
The [follow-up stop and departure test](imu-events.md) uses slower changes in acceleration and a separate handling adjustment.

For a moving train, compare the magnitude of mean horizontal acceleration with the GPS speed change.
Use at least 0.35 m/s² for braking or acceleration and up to 0.10 m/s² for steady speed.
Against 1,524 steady intervals, AUC was 0.574 for 298 braking intervals and 0.488 for 226 acceleration intervals.
This measurement gives little separation. It also loses the sign of the acceleration.

## Score the position distributions

All tables use the [mean energy score and calibration](offline-flight.md#score-the-position-distribution).
Each cell gives the score in map metres and coverage at 50/80/90/95% in percent. Lower scores are better.
The comparisons include the reference receiver error in the distribution. Samples from one receiver can share errors.
A partial pair has incomplete support in at least one forecast. Each test uses matched references for all its models.

### What the badge saved

Use `score_cloud.py` on the rail intervals with the original sampling clock. Exclude the other intervals as in the
[SD scoring procedure](offline-flight.md). Of 1,218 forecasts, 81 lacked a nearby phone reference and 14 shared an input.
All had a forecast. The stored distributions contain the inputs available to the badge, including the rider choices.

| Fix age | Complete: count · score and coverage | Partial: count · score and coverage |
|---|---|---|
| Under 10 s | 41 · 40.56 · 68.3/85.4/90.2/92.7 | 27 · 91.30 · 51.9/66.7/70.4/77.8 |
| 10–59 s | 164 · 148.97 · 51.8/72.0/78.1/89.6 | 24 · 284.34 · 41.7/79.2/79.2/79.2 |
| 60–299 s | 559 · 515.57 · 48.3/68.3/73.7/79.8 | 79 · 1771.81 · 36.7/59.5/60.8/63.3 |
| 300–599 s | 173 · 1068.49 · 48.0/74.0/85.0/90.8 | 55 · 3827.64 · 23.6/45.5/49.1/49.1 |
| 600 s or more | — | 1 · 3092.63 · 0/0/0/0 |
| All | 937 · 532.71 · 49.7/70.8/77.3/84.1 | 186 · 1950.94 · 36.0/59.1/61.8/62.9 |

### Add IMU data to the recorded inputs

Use the [field replay](field-twin.md#replay-the-installed-model) with build `15c6901` and `--sync-receipts`.
Use the three windows above in both `prepare` and `motion`. The host completes pending reads between inputs.
Compare host results with the host control. The receipt clock gave 1,116 pairs, 87 missing references and 15 shared observations.
Every model supplied every forecast.

**Check the card generation first.** Edition 19 used generation 1 on this card. Its manifest SHA-256 is
`cee34734f591fd52cdf0d5a54fa931a700b753338bb3faed3a6773bd11400898`.
The installer changes the generation field. The recorded service keys include a checksum of the resulting digest.
Check `choices=2 unresolved=0` in every run. The generation 19 source manifest gives `unresolved=2` and automatic mode throughout.

The host delivered 6,102 motion intervals. It applied 5,847 signed turns. A change of anchor affected 209 intervals.
Another 46 lacked a timed path. The activity test applied 5,939 intervals. The search-only test applied 33 of 37 intervals.
Use [the activity commands](motion-windows.md#use-actual-assist-times) for both tests.

| Inputs | Complete, 930 | Partial, 186 |
|---|---|---|
| Installed model | 521.68 · 48.2/71.1/77.4/84.2 | 1951.61 · 35.5/58.1/60.8/62.4 |
| Add turns | 572.12 · 42.3/64.7/76.8/86.2 | 1592.09 · 35.5/57.5/61.3/64.0 |
| Add reversed turns | 794.22 · 33.2/56.6/70.1/83.9 | 1700.72 · 39.8/58.1/60.8/62.4 |
| Add accelerometer | 550.79 · 46.7/67.0/74.6/80.7 | 2182.77 · 30.1/53.2/59.1/61.3 |
| Add accelerometer during searches | 522.02 · 48.2/71.0/77.4/84.2 | 1962.15 · 35.5/58.1/60.8/62.4 |
| Remove phone GPS positions | 2991.89 · 26.8/42.7/51.4/56.5 | 2923.52 · 19.9/36.6/41.4/47.3 |
| Remove satellite ranges and rates | 523.30 · 48.7/70.8/77.4/84.4 | 2112.94 · 39.8/59.1/60.8/62.4 |
| Remove network location | 513.06 · 50.0/71.1/77.3/83.7 | 1937.24 · 35.5/59.1/60.8/62.4 |
| Earlier interruption clocks | 478.93 · 47.4/69.0/74.7/82.3 | 1924.13 · 32.3/52.7/58.1/62.4 |

The last row uses `--field-regimes` with `all`. Its `split-cycle` result matched the field control at every reference.
The installed clocks improved coverage at every level. Both mean scores increased.

| Pair | Fix age | Count | Control | Add turns |
|---|---|---:|---|---|
| Complete | Under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.35 · 50.0/71.4/76.2/85.7 |
| Complete | 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 103.84 · 44.9/69.1/77.0/86.7 |
| Complete | 60–299 s | 552 | 509.39 · 48.4/69.9/75.4/81.0 | 527.84 · 41.7/61.2/77.4/86.2 |
| Complete | 300–599 s | 171 | 1084.64 · 46.2/73.7/84.8/91.2 | 1299.98 · 39.8/70.2/74.9/86.0 |
| Partial | Under 10 s | 27 | 96.08 · 51.9/66.7/70.4/77.8 | 93.84 · 51.9/66.7/70.4/77.8 |
| Partial | 10–59 s | 24 | 288.15 · 37.5/75.0/75.0/75.0 | 273.84 · 45.8/75.0/75.0/75.0 |
| Partial | 60–299 s | 79 | 1771.78 · 36.7/59.5/62.0/65.8 | 1449.91 · 40.5/57.0/62.0/68.4 |
| Partial | 300–599 s | 55 | 3825.92 · 25.5/45.5/49.1/49.1 | 3079.78 · 16.4/47.3/50.9/50.9 |
| Partial | 600 s or more | 1 | 3092.41 · 0/0/0/0 | 3092.42 · 0/0/0/0 |

### Check the departure from Newport

At 13:30:37 the phone supplied 22.3 m/s on a bearing of 200°, with reported errors of 1 m/s and 1°.
The next SD forecast still gave almost all its mass to `GW643400` towards Bristol Parkway.
The train went towards Cardiff. All 28 paired SD forecasts from 13:30:38 through 13:37:28 gave at least 94.98% to that eastbound train.
Their mean score was 10,349 m. Every reference fell outside the 95% disk.
A phone position at 13:37:32 restored local rail support. Recovery preceded the rider selection of `GW632100` at 13:38:12.

The matching host interval scored 10,346 m with the control and 7,964 m with turns.
Coverage was 0/0/0/0% and 0/0/3.6/10.7% respectively.
For the other 158 partial pairs the score changed from 464.00 to 462.92 m.
Coverage changed from 41.8/68.4/71.5/73.4% to 41.8/67.7/71.5/73.4%.

Over all 1,116 pairs the control scored 760.00 · 46.1/68.9/74.6/80.6. Turns gave 742.12 · 41.1/63.5/74.2/82.5.
As a sensitivity check, remove the 28 Newport pairs. The scores on the other 1,088 references were
513.30 · 47.2/70.7/76.6/82.6 and 556.26 · 42.2/65.2/76.0/84.4.
The [boarding recovery trial](boarding-recovery.md) traces this error to an apparent departure during the wait.
It tests the service odds and the choice of routes to keep in memory. This later work uses the journey for development.

## Isolate measured turns during controlled gaps

Use the two selected services after the rider selections. Use the same [blackout settings](rail-turns.md#let-the-train-change-pace)
as the earlier synthetic test. Start every five minutes. Supply up to three recent GPS observations and the dated service.
After each cutoff the motion tests receive only sensor observations available by each horizon.

```sh
python3 tests/assist_timing.py extract "$PHONE" --choices "$RIDE" --reference "$RIDE" \
  --leg 2026-12-21T09:22:00Z 2026-12-21T13:01:00Z @pin \
  --leg 2026-12-21T13:28:00Z 2026-12-21T14:26:00Z @pin \
  --gap-stride 300 --motion > "$WORK/black.in"
replay --blackouts < "$WORK/black.in" > "$WORK/black.out"
python3 tests/blackouts.py trial "$WORK/black.out"
```

Four of 52 starts lacked a recent fix. The 48 usable starts gave 254 complete phone pairs. All targets had forecasts.
The test had zero partial pairs. Two independent badge targets gave 247.56 · 50/50/50/100 for GPS and 188.32 · 50/100/100/100 with turns.
The phone targets use separate seconds from inputs. Overlapping gaps can share a target. Both neutral controls reproduced GPS scores.

| Gap | Pairs | GPS | Turn | Mix + fade |
|---|---:|---|---|---|
| 30 s | 47 | 52.40 · 55.3/83.0/93.6/95.7 | 51.92 · 51.1/83.0/93.6/95.7 | 52.07 · 48.9/83.0/93.6/95.7 |
| 60 s | 43 | 136.85 · 41.9/65.1/83.7/88.4 | 129.67 · 41.9/65.1/81.4/88.4 | 130.34 · 39.5/65.1/81.4/88.4 |
| 120 s | 46 | 377.43 · 28.3/41.3/58.7/69.6 | 318.59 · 28.3/45.7/71.7/76.1 | 337.34 · 28.3/45.7/69.6/73.9 |
| 300 s | 44 | 989.27 · 15.9/34.1/38.6/47.7 | 755.20 · 15.9/43.2/50.0/61.4 | 889.96 · 22.7/38.6/43.2/52.3 |
| 600 s | 40 | 1836.16 · 27.5/40.0/47.5/47.5 | 1427.28 · 22.5/50.0/52.5/60.0 | 1756.15 · 27.5/42.5/47.5/50.0 |
| 1800 s | 34 | 5284.76 · 23.5/32.4/44.1/50.0 | 6015.16 · 14.7/26.5/41.2/50.0 | 5280.90 · 23.5/32.4/44.1/50.0 |
| All | 254 | 1269.15 · 32.7/50.4/62.2/67.7 | 1250.03 · 29.9/53.5/66.5/73.2 | 1230.41 · 32.3/52.4/64.6/69.7 |

The actual fix age was up to ten seconds greater than the horizon. For ages 10–59 and 300–599 s use the 30 and 300 s rows.
For ages 60–299 s the 89 pairs scored 261.20 · 34.8/52.8/70.8/78.7 with GPS and 227.32 · 34.8/55.1/76.4/82.0 with turns.
At 600 s or more the 74 pairs scored 3420.65 · 25.7/36.5/46.0/48.6 and 3535.23 · 18.9/39.2/47.3/55.4.

Reversing the turns gave 1360.83 · 26.8/51.2/64.2/71.7 across all 254 pairs.
Reversing them with `mix-fade` gave 1242.34 · 30.3/51.2/63.0/70.1. The sign matters most with the original turn weight.
Treat nearby turns as a sequence with shared errors. Test the ability to change pace after a bend on new data.
