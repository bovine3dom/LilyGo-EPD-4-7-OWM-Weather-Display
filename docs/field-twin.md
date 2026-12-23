<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Test the badge with paired field recordings

Use the [private work directory and replay command](fusion-lab.md#prepare-a-private-work-directory).
Keep the firmware revision, timetable edition, terrain, orbits and recording files together.
Keep the next full journey for validation. Select the comparisons before you open that recording.

## Check a recording

Follow the [paired recording procedure](offline-flight.md#collect-a-paired-train-recording).
For a short test, use Rail Sidecar 1.19, **Continuous GPS**, **Network location** and **Whole recording · 25 Hz**.
Lock the screen for 10–15 minutes. Move the phone once. Keep the two receivers close together.
For a separate transition test, use **Change trains**, **Between trains**, **Resume matching** and one BOOT sleep interval.
Save the recording before you install an update.

```sh
python3 tools/ridebook/journey_check.py "$PHONE" "$RIDE" > "$WORK/check.json"
```

Supply the phone file alone for a continuity check. Add the badge sessions in order for the link check.
The report gives counts and time differences. Check these items:

1. Check `closed`, `incomplete_tail`, `max_beat_gap_s` and `clock_changes`.
   The screen-off counters cover intervals with two screen-off heartbeats. Compare `assist_offscreen_s`,
   `raw_offscreen` and `motion_offscreen_s` with `screen_off_s`. A null duration means unknown.
2. Compare the actions in `file_actions` with the actual changes and wakes. Check `journal` for missing rows.
   `clock_offset` gives phone UTC at receipt minus the previous badge clock projected to receipt.
3. For each Assist GPS L1 group, compare the receiver time and satellite mask at the phone, Bluetooth write and SD reader.
   `lock_pair_epochs` counts Assist epochs with simultaneous GPS L1 locks on at least two satellites.
   `lock_pair_without_codes` counts the subset with fewer than two accepted transmit times.
   This step comes before the Bluetooth queue. Check the raw tracking flags for millisecond ambiguity.
   With Sidecar 1.21, `pair_needs_phase` counts pairs that depend on partial times.
   Check `recorded_with_phase` for SD groups with a partial time. Check `eligible_only_with_phase`
   for distinct eligible groups with at least two resolved satellites and fewer than two complete times.
   The USB `phase_pairs` counter reports such groups during the latest request.
   Use `matched_model_epochs` and the graph counters to check application to a position distribution.
   `offered_pairs` counts distinct epochs with two or more usable codes during Assist. The continuous recording has a separate count.
   `pair_without_sd` includes deferred offers. `ack_without_sd` identifies a successful write with a missing SD group.
   An SD group can arrive before a retry acknowledgement. Check `fragmented_groups` and `invalid_headers` too.
4. Check `eligible`, `overlaps_solution`, `still_unresolved` and `later_resolved`.
   A later orbit can make an earlier group usable. Count a shared phone solution once.
   Compare `link.applied_epochs` with the matching journal updates and replay counters.
   The link counts immediate updates. A write receipt proves transport to the Bluetooth stack only.
   A missing `codeAudit` field gives unknown phone offer losses. `missing_replay_inputs` identifies an older summary-only file.

On 18 December the requests-only test gave five replies. All nine paired code epochs reached the SD file and the estimator.
Five network rows represented two distinct measurements. The replay restored both and all nine range updates.
The five motion segments covered 14.85 s. Each lacked a timed path at rest. This tests input handling only.
The earlier continuous journey recorded 50,016 raw epochs in 63,937 s of screen-off intervals with Assist active.
That file has the totals for 251 immediate range updates. It lacks individual code groups and gyroscope samples.
Use a new paired recording to measure their contribution.

### Stationary test, 20 December 2026

The phone ran in requests-only mode for 7 h 20 min. The badge used automatic matching on the live map.
All 81,912 badge records passed the CRC check. The session includes time before and after the phone recording.

* The badge planned 16 searches and 16 cache checks during the phone recording.
  The phone recorded 16 searches and 11 checks. All 27 replies reached the badge.
  Check the five missing exchanges at link setup. Count them separately from GPS failures.
* The searches used 283 s of phone GPS time. Thirteen gave a fix.
  In the other three searches, the phone supplied a new network observation each time.
  Those searches supplied zero usable code pairs.
* All 55 offered code groups reached the card. The estimator used 52 groups, including 11 with exactly two satellites.
  Three groups had one satellite each. The 49 network records represented 45 measurement times.
  All the network positions fit within one map metre on each axis. They can share a large common error.
* The motion log covered 26,039 s of screen-off intervals. The largest sample gap was 61 ms or less.
  From 00:00 to 06:30 UTC, the 7,804 segments gave 0.23° of net rotation about gravity.
  The largest absolute rotation in one segment was 0.014°. Motion was a separate recording for replay.
* In 430 discharge windows, the badge used 1,049 mAh in 7.22 h. Mean current was 145 mA with the light off.
  The SD operations took 0.20% of the time. This fraction measures access time only.

The badge recorded zero automatic confirmations and zero departures. One 584 s gap in local fixes exposed a mode error.
During the gap, two successive network measurements were 473 s apart. The reported position stayed in the same area.
The [mode calculation](../tools/ridebook/position_factor.hpp) moved the rail probability from 9.2% towards 80% with a 300 s time constant.
This gave 65.4% before the observation. The new network observation reduced the probability to 61.1%.
The marker moved 534 map metres to a railway. Two consecutive forecasts favoured that railway.
After GPS returned, the next forecast gave the railway 1.2%.
Test the probability of reaching a railway from the previous distribution during a gap. Keep the network observation and its uncertainty.

Use the [repeatability test](assist-value.md#repeatability-at-rest) from 00:00 to 06:30 UTC.
Use time since boot for the five-minute offset. Take the first forecast per minute through 06:24 UTC.
All 385 minutes had a forecast. Of 365 complete and 20 partial forecasts, 70 complete and four partial forecasts lacked a reference.
The receiver supplies both the inputs and the later reference. This check measures repeatability at one site.

| Forecast | Fix age | Pairs | Mean energy score (map m) | Coverage at 50 / 80 / 90 / 95% |
|---|---|---:|---:|---|
| Complete | Under 10 s | 256 | 43.72 | 21.9 / 30.5 / 38.3 / 44.9% |
| Complete | 10–59 s | 17 | 63.04 | 5.9 / 11.8 / 29.4 / 47.1% |
| Complete | 60–299 s | 19 | 72.82 | 57.9 / 84.2 / 100 / 100% |
| Complete | 300 s or more | 3 | 81.79 | 100 / 100 / 100 / 100% |
| Partial | 10–59 s | 7 | 40.57 | 71.4 / 85.7 / 100 / 100% |
| Partial | 60–299 s | 9 | 49.85 | 88.9 / 88.9 / 88.9 / 88.9% |
| Both | All | 311 | 47.03 | 27.0 / 36.3 / 45.0 / 51.4% |

As a separate check, take the last forecast at least 30 s before each phone GPS start.
Use the first fresh phone fix from each search in the same interval. Include the phone accuracy radius.
The 11 complete pairs with fix ages of 10–59 s gave 61.12 m and 45.5 / 63.6 / 81.8 / 81.8% coverage.
The one complete pair at 60–299 s gave 80.06 m and 0 / 100 / 100 / 100% coverage.
The remaining three searches lacked a reference. Keep the next full rail journey for validation.

### Recheck the stationary test with build `4ed3a9d`

Use the original inputs and the same withheld references. The 311 repeat observations,
12 phone observations and earlier walk helped select the noise settings.
Use a separate journey to assess accuracy after tuning.

* [Boarding](../tools/ridebook/position_factor.hpp): multiply the transition from the area to the railway by a reach probability.
  Use the previous distance to the nearest track, the accuracy, elapsed time and measured speed.
  Keep a 45 m platform scale and 0.85 m/s access scale. A fast rider can cover more distance.
  In the 584 s gap, rail probability at the two affected forecasts fell from 61.1% to 26.6%.
  The marker stayed in the area distribution.
* [Area motion](../firmware/atlas_pro/src/connection.h): estimate physical position and badge GPS bias together.
  A badge fix measures their sum. Phone GPS, network positions and code differences measure the physical position.
  Preserve the covariance through updates. The stand probability and duration control the bias size,
  its memory, velocity and the growth of position uncertainty. A change in the velocity vector speeds up the response to movement.
  The phone IMU remains a separate recording.
* [Graph updates](graph-ranges.md#check-the-esp32-s3): carry the likelihood of earlier code groups in the directed track hypotheses.
  Check the first application count separately from the computation count.
* [Transport](phone-assist.md): check `badge.transport` for attempts that ended before the phone read.
  The earlier recording has only the plans and replies. The exact cause of the five missing checks remains unknown.

The columns give mean energy score in map metres and coverage at 50 / 80 / 90 / 95%.
The host finishes pending work between inputs. Compare the two host runs.
A pair is partial when either forecast is partial. Every reference had both forecasts.
The seven additional gap queries check the rail transition only. They share a reference and stay outside the score.

| Reference | Forecast | Fix age | Pairs | Earlier | Updated |
|---|---|---|---:|---|---|
| Later badge | Complete | Under 10 s | 256 | 43.70 · 21.9/30.1/38.3/44.9 | 41.33 · 29.7/46.1/57.4/63.3 |
| Later badge | Complete | 10–59 s | 17 | 63.12 · 5.9/11.8/29.4/47.1 | 62.15 · 11.8/35.3/41.2/47.1 |
| Later badge | Complete | 60–299 s | 19 | 72.96 · 57.9/84.2/100/100 | 62.07 · 47.4/68.4/84.2/84.2 |
| Later badge | Complete | 300 s or more | 3 | 81.83 · 100/100/100/100 | 50.19 · 100/100/100/100 |
| Later badge | Partial | 10–59 s | 7 | 40.45 · 71.4/85.7/100/100 | 39.51 · 71.4/85.7/85.7/85.7 |
| Later badge | Partial | 60–299 s | 9 | 50.06 · 88.9/88.9/88.9/88.9 | 40.39 · 88.9/88.9/88.9/88.9 |
| Later badge | All | All | 311 | 47.03 · 27.0/36.0/45.0/51.4 | 43.75 · 33.1/49.5/60.1/65.3 |
| Later phone | Complete | All | 12 | 62.71 · 41.7/66.7/83.3/83.3 | 57.75 · 50.0/83.3/83.3/83.3 |
| Nice–Shanklin | Complete | All | 693 | 804.79 · 42.7/65.4/76.3/84.1 | 804.79 · 42.7/65.4/76.3/84.1 |
| Nice–Shanklin | Partial | All | 168 | 2480.58 · 19.6/36.3/50.6/75.6 | 2477.17 · 19.6/36.3/50.6/75.6 |

The [alternating 90 s walk test](fusion-lab.md) gave 157 reference pairs in each mode.
Automatic matching gave 82 complete pairs (23.98 → 23.08 m, 90% coverage 89.0 → 91.5%)
and 75 partial pairs (21.10 → 21.91 m, 98.7 → 100%).
Between trains gave 157 complete pairs (22.56 → 22.47 m, 93.0 → 95.5%).
The short-age stationary forecasts still have too little spread.
The short walking gaps often have too much spread. Keep the two tests separate.

### Walking test, 20 December 2026

Build `94185df` used **Between trains**. Sidecar 1.20 used **Requests only**, network location and motion during GPS searches.
The SD reader verified all 15,186 rows. Restrict the comparison to the phone recording window.
The badge also made requests outside that window.
The rider estimated the walk at 13:45–14:45 UTC. The indoor and outdoor boundaries are uncertain.

* All four cache checks, four GPS searches and one clock exchange reached the badge.
  Android reported two sightings with the screen off and two in idle mode. The slowest encrypted read took 9.46 s from badge startup of that request.
* The badge recorded 5,052 consecutive one-second fixes. All 83 sampled decisions during this interval selected **wait**.
  The next cache check started 51 s after the last local fix. The phone used 52.4 s of GPS in 113 minutes.
* The phone sent 13 network observations with ten distinct measurement times. The coordinates repeated within two map metres.
  The phone also sent a cached GPS fix about 66 minutes after measurement. At measurement time the two receivers differed by 17 map metres.
* Twelve Assist epochs had simultaneous GPS L1 locks. All twelve had fewer than two accepted transmit times.
  Check [Android's tracking flags](https://developer.android.com/reference/android/location/GnssMeasurement#getReceivedSvTimeNanos()) before interpreting these observations.
  A GPS L1 C/A code repeats each millisecond. An ambiguous time can constrain a range difference modulo 299,792.458 m.
  Keep the common receiver clock and the possible whole milliseconds in the observation model.

The [Sidecar 1.21 replay](../tests/check_code_locks.py) used the 57 recorded locks and the two acknowledged forecast transfers.
It matched every nonempty Assist callback. Seven groups had a pair at receipt.
The first five groups needed the page that arrived at 13:44:39 UTC. The replay then resolved all five.
Six of the twelve groups had a coarse time of week. Six used the phone wall clock.
Five other groups each had one satellite. Each resolved pair survived a ride record round trip.
The new packets would add 17 headers and 57 channel writes, or 1,378 bytes of Bluetooth payload before retries.
Both bursts were outside the estimated walk interval. Use these results for availability and transport planning.

Use the phone recording start and stop times, rounded down to seconds, for the alternating 90 s walk test.
The replay used the badge receiver alone. It included the uncertainty of each withheld reading.
All 138 forecasts in each mode were complete. Each mode had zero partial and zero missing forecasts.
The same receiver supplied the input and reference positions. Shared errors can increase short-gap coverage.

| Fix age | Pairs | Between trains: mean energy (map m) · coverage 50/80/90/95 (%) | Automatic: mean energy (map m) · coverage 50/80/90/95 (%) |
|---|---:|---|---|
| 5 s | 28 | 4.18 · 96.4/100/100/100 | 4.22 · 96.4/100/100/100 |
| 15 s | 28 | 7.91 · 85.7/92.9/92.9/96.4 | 7.97 · 85.7/89.3/92.9/96.4 |
| 30 s | 28 | 16.06 · 78.6/85.7/92.9/96.4 | 16.11 · 78.6/85.7/92.9/96.4 |
| 60 s | 27 | 34.47 · 55.6/81.5/92.6/96.3 | 34.53 · 70.4/81.5/92.6/100 |
| 90 s | 27 | 56.58 · 40.7/77.8/92.6/100 | 56.63 · 51.9/77.8/92.6/100 |
| All | 138 | 23.52 · 71.7/87.7/94.2/97.8 | 23.58 · 76.8/87.0/94.2/98.6 |

### Overnight test, 20–21 December 2026: phone recording

Sidecar 1.22 recorded **Requests only** from 21:41 to 06:45 UTC. The file closed with all gzip checksums correct.
The phone recorded 88 Bluetooth sightings. Of 86 sightings with the screen off, 84 led to a reply acknowledgement.
Both screen-on sightings succeeded. Android reported zero sightings in device idle mode.
At 23:28:19 UTC, GATT status 147 preceded a successful cache check three seconds later.
At 05:49:00 UTC, the phone saw the badge and waited 25 s for a connection. Both failures preceded the request read.
Use the badge transport records to count attempts, including advertisements the phone missed.

The 46 cache checks used zero GPS starts. The 40 searches used 586 s of GPS request time.
Each successful request read negotiated motion uncertainty. Decode the [two error fields](phone-assist.md#motion-uncertainty-in-version-122)
from `assistReply.clock` and `assistHistory.header`. Match `fixNs` to `fix.elapsedNs` before comparing values.
All 29 fresh position replies carried speed uncertainty. The 28 with a bearing also carried bearing uncertainty.
The 86 historical frames represented 29 distinct samples. Six added a sample from the recording that a final reply omitted.
One sample came from before recording. Of 125 GPS samples in the file, 90 stayed on the phone as positions.
Raw measurements from the same searches can share errors with those positions. Reserve independent targets for scoring.

Join `assistCodesAck` to `assistCodes` by measurement UTC and satellite mask. All 469 nonempty groups had an acknowledgement.
A pair means two or more GPS L1 satellites in one group. Count a pair as dependent on phase if `sv & ~phase` has fewer than two bits set.

| GPS result | Searches | Searches with a pair | Pairs | Exactly two satellites | Pairs dependent on phase |
|---|---:|---:|---:|---:|---:|
| Fresh fix | 29 | 29 | 305 | 47 | 189 |
| No fix | 11 | 11 | 103 | 42 | 86 |

In six of the eleven searches without a fix, every pair needed phase. Nine searches supplied a current network observation.
The [host replay](../tests/check_code_locks.py) started with an empty orbit cache and used the five acknowledged forecast transfers.
The separate raw recorder captured 406 of 408 paired callbacks. The replay resolved 394 at receipt and 12 after a forecast arrived.
The [paired SD check](rail-trial-1221.md#check-the-recording) found all 469 groups and 408 immediate updates.
This includes all 275 updates that needed partial phase. All 35 accepted positions had a matching fix record.

## Replay the installed model

Use one intact badge boot. Repeat `--window` for each train interval, in UTC order.
Match the card manifest generation to the [recorded choices](rail-trial-1221.md#add-imu-data-to-the-recorded-inputs).
Check the `choices` count and `unresolved=0` on standard error.
`--sync-receipts` uses the last available Assist clock sample for reference and turn timestamps.
A wake clears the adjustment. Use the same setting for both commands. Omit the option for the original reference times.

```sh
python3 tests/fusion_lab.py prepare "$RIDE" "$WORK/checked.ride" \
    --phone "$PHONE" --window "$FROM" "$UNTIL" --sync-receipts > "$WORK/refs"
replay --field-replay "$WORK/checked.ride" < "$WORK/refs" > "$WORK/field"
python3 tests/fusion_lab.py report "$WORK/field"
```

`all` uses the six-clock field settings and all recorded inputs available to the estimator.
The host finishes pending file reads between observations. Use the badge for display, radio and SD timings.
The scorer keeps reference positions separate from estimates. It excludes shared Assist samples.
Observations from the same phone can share errors. Use the same reference file for every comparison.

The default test varies each available source. Use commas to select tests. Use `+` to combine changes in one test.
Each named source must exist in the recording. The input counters show how often the estimator used it.

```sh
replay --field-replay "$WORK/checked.ride" no-velocity,no-rf,no-velocity+no-rf \
    < "$WORK/refs" > "$WORK/interactions"
python3 tests/fusion_lab.py report "$WORK/interactions"
```

| Test | Change to the input or forecast |
|---|---|
| `no-badge`, `no-phone` | Remove the specified GPS position stream. Keep separate providers and radio evidence. |
| `no-velocity` | Remove speed and course from both GPS streams. Keep positions. |
| `no-network` | Remove Android network positions. |
| `no-ranges`, `no-rate` | Remove phone codes and rates together, or remove only the rate likelihood. |
| `no-graph-ranges` | Remove code and rate updates on the local railway. Keep the service and walking updates. |
| `no-counts`, `no-shadows`, `no-rf` | Remove reception counts, directional terrain evidence, or both. |
| `no-queue` | Turn off shared running time and persistent disruption. Keep the other timetable and traffic terms. |
| `graph-only` | Score the local rail and walking distribution with departure and interruption clocks. Keep the same rider event boundaries. Pair with `graph-only+no-rolling` to [check motion](rolling-delivery.md#use-motion-before-train-selection). |
| `turns`, `reverse-turns` | Add recorded turns, or change the sign of each turn as a control. |
| `accelerometer` | Use [phone vibration and horizontal acceleration](motion-windows.md#use-actual-assist-times). |
| `no-rolling` | Omit the [accelerometer blocks received on the badge](rolling-delivery.md). |
| `prior-boarding` | Repeat boarding as in build `15c6901`. The current model [renews service odds, updates the query and loads up to six candidates](boarding-recovery.md). |
| `bearing`, `reverse-bearing` | Apply course to the service likelihood or reverse that term for a control. |

Use the [boarding recovery tests](boarding-recovery.md) for the Newport trace and the `--field-platforms` procedure.

The `all` control uses the recorded inputs, including type 37 motion. To compare external sensor data, first create a delivery file.
It respects wake and leg boundaries. Each external sensor test replaces the recorded rolling stream to count each interval once.

```sh
python3 tests/fusion_lab.py motion "$WORK/checked.ride" "$PHONE" \
    --window "$FROM" "$UNTIL" --sync-receipts > "$WORK/motion"
LILY_FIELD_MOTION="$WORK/motion" replay --field-replay "$WORK/checked.ride" turns,reverse-turns \
    < "$WORK/refs" > "$WORK/turns"
python3 tests/fusion_lab.py report "$WORK/turns"
```

For separate sensitivity tests, see [estimator limits](estimator-limits.md), [receiver memory](receiver-memory.md)
and [raw signals on local tracks](graph-ranges.md).

## Separate search, service weight and progress errors

Start each leg in automatic mode. Supply the train choice to the scoring script after the forecast run.
Use the same leg order in both commands. Use one explicit choice per `@pin` interval.

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - \
    --automatic 0 > "$WORK/automatic"
replay --field-bank < "$WORK/automatic" > "$WORK/bank.0"
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" @pin \
    --choices "$WORK/checked.ride" --pinned-offset 0 > "$WORK/diary"
python3 tests/service_attribution.py "$WORK/diary" "$WORK"/bank.*
```

The diary starts at the rider choice. Use `--alias LEG PACKED_RUN DAY` for a verified second publication of the same train.
The packed key is the timetable index times 2²⁶ plus the run number. The day is the service date in days since 1970-01-01.
A simultaneous match on two publications requires a joint score. The script stops in this case.

Check search availability, truncation and rank before interpreting mass.
The mass column is the probability on the train's dated geometry. Local railway and walking mass have separate support.
The conditional score uses the dated component alone. The full score includes the other hypotheses.
A low spatial weight can be correct when the recorded service takes a different route.

On Nice–Shanklin, 536 of 22,799 partial forecasts in the diary windows lacked the chosen service in the search.
Another 244 preceded a search and 40 had a ranked service with zero dated mass.
For 12,177 forecasts the chosen geometry had at least 90% of the mass.
The full mean energy score for this group was 1,124 m. Coverage was 42.9/68.1/80.8/87.4%.
The remaining overconfidence also occurs when the correct service dominates.

One sleeper forecast gave the train 95.5% identity probability. Its route still used a position 3½ hours old.
A second service ran close to a phone fix ten seconds old. Its good alignment raised trust in both routes.
The field model now computes local railway odds for each service. It sums those shares with their identity probabilities.
This preserves the sleeper identity and gives the fresh position a local route even when the baked route is wrong.

## Identify errors during a gap

Run `--field-reference` as in [the search budget test](estimator-limits.md).
The probe reads the resident rail graph, selected road prefixes and all loaded service curves after each forecast.
Supply the original `P` samples from `assist_timing.py extract --automatic 0` for speed on recorded runs.
Supply the dated choices separately. Omit the diary for journeys without confirmed train identities.

```sh
replay --field-reference "$WORK/checked.ride" < "$WORK/refs" > "$WORK/probe"
replay --field-replay "$WORK/checked.ride" wide-gps < "$WORK/refs" > "$WORK/wide"
python3 tests/gap_report.py "$WORK/probe" --samples "$WORK/automatic" --diary "$WORK/diary" \
    --compare "$WORK/wide" wide-gps
```

* `omitted` gives the mean known fraction outside the forecast. `agreement` sums the probability of each rail path
  times `1/(1+d²/(35²+sigma²))`. Use the shortest distance `d` in metres from the reference to the path.
  The local probe follows each retained prefix from its anchor. A close path establishes geometric compatibility only.
* `geometry` compares the retained path and loaded geometry with a reporting tolerance of 100 m plus three reference sigmas.
  The low-weight group has less than 10% agreement. `progress` uses the outer 5% tails along the marker tangent.
  Curves, wrong directions and parallel lines can affect this diagnostic.
* `service` groups the identity probabilities from the diary start. Sum both alignments of a service.
  A selected train can have high identity probability and use the local graph.
* `slow-near-call` uses a reference speed below 1 m/s within 250 m plus three sigmas of a resident public call.
  `low-platform-mass` selects those forecasts with less than 20% scheduled platform probability.
  A local graph can represent a stop without a timetable. These labels can overlap. They stay outside the filter.
* The anchor count groups forecasts by leg and last receiver time rounded to a second.
  Compare the full score and calibration before interpreting individual misses.

On build `4ed3a9d`, 87 partial Nice–Shanklin forecasts at 300–599 s came from 14 anchor times.
Two gaps on one UK leg supplied 39 of 49 misses at 90%. All 49 had phone speeds of at least 5 m/s.
Three lacked nearby resident geometry. One other had low agreement. The other 45 had a compatible retained path.
Doubling the input GPS sigmas changed the mean energy score from 3546 to 3788 map metres.
Coverage at 50/80/90/95% changed from 16.1/27.6/43.7/69.0 to 16.1/25.3/36.8/67.8%.
All 861 targets had both forecasts. The earlier forecasts matched the field control at the printed precision.

In the separate simulated IC 641 trial at offset zero, 42 of 95 misses in the same partial age group
had low platform mass near a call with a slow phone reference. Keep these tests separate.

Use the [motion trials](motion-windows.md) to compare braking, waiting and recovery.
Test the value of phone motion in existing searches and in short extra requests.

## Test long gaps

[Replay rolling motion and turns together](rolling-replay.md). Compare identical motion intervals. Check the control with zero motion contrast first.

Set `PRIORS` to the [Darwin table directory](darwin-progress.md) with `arrival-1.dp01` and `pass-1.dp01`.
Run the test with an actual recording and with each simulated request offset.

```sh
replay --field-gaps "$PRIORS" "$WORK/checked.ride" < "$WORK/refs" > "$WORK/gaps"
python3 tests/fusion_lab.py report --baseline tracks "$WORK/gaps"
replay --field-gaps "$PRIORS" < "$WORK/automatic" > "$WORK/sparse.0"
python3 tests/fusion_lab.py report --baseline tracks --pool "$WORK"/sparse.*
```

In this comparison `all` is the earlier shared alignment control. `tracks` is the installed model.
`relative` and `increment` use the empirical progress model at 35% weight with a 35% pass contribution.
`restriction` puts the same extra delay on one part of the current leg. It allows braking, a possible stand and acceleration.
The extra acceleration limit is 0.28 m/s². The arrival time and final speed stay the same.
A short leg can keep the distributed delay. This test adds zero extra delay observations.

See the [paired scores by fix age](field-twin-coverage.md). Keep the empirical changes in host tests.
They improved the 13 December long gaps. They increased the mean energy score for complete recorded Nice–Shanklin forecasts.

## Check the display budget

Use the [USB search benchmark](live-service-trial.md#badge-configuration) with the [joint clock flags](clock-and-assist-trial.md#repeat-the-trial).
The 19 December firmware keeps the 544-page search budget. It can retain up to 192 extra 4 KiB pages as free PSRAM permits.
The two cores evaluate independent Assist times. The main task combines them in the original order.

| Badge operation | Two clocks | Five clocks |
|---|---:|---:|
| First search | 2.46 s | 3.12–3.13 s |
| Repeat search | 0.39 s | 0.66–0.82 s |
| SD bytes on repeat | 0 | 0–94,208 |

The previous five-clock repeat took 3.03 s. The first search still blocks the caller.
The five-clock Assist review took 44.6–45.7 ms on one core and 27.7–30.8 ms on two.
All 12 passes gave equal forecasts and Assist plans. The live SD log passed verification with zero reported losses.
These measurements cover search and planning. Use a moving map test to measure frame intervals.
