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

## Replay the installed model

Use one intact badge boot. Repeat `--window` for each train interval, in UTC order.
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
| `graph-only` | Score the undated railway and walking distribution. Keep the same rider event boundaries. |
| `turns`, `reverse-turns` | Add recorded turns, or change the sign of each turn as a control. |

For motion, first create a delivery file. A turn must finish before use. The delivery file respects wake and leg boundaries.
The `all` control keeps the installed inputs. The host adds phone motion only to the named tests.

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

## Test long gaps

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
