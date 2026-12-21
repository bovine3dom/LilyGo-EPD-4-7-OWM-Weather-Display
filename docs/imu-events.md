<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Detect a train stop from phone motion

**Development replay, 21 December 2026.** The phone accelerometer detected changes in rolling motion.
It gave useful evidence of a departure. It also responded to the slow approach to a stop.
Use this signal to change the odds of slow travel, a hold and a restart. Keep GPS for speed, position and direction.

This test used [the continuous recording and three train intervals](rail-trial-1221.md#compare-sensors).
The detector used acceleration alone. GPS supplied the reference events after detection.
The trial used this journey to select the measurements and settings. Reserve a new complete journey for validation.
The phone kept the motion data in the recording. The badge ran its existing estimator.

## Check the changes of state

Use [imu_events.py](../tools/ridebook/imu_events.py). Run the detector throughout each train interval, including GPS gaps.
Initialize from the first clear motion state. Use the callback time of the first sample across a block boundary for the alert.
Keep the elapsed times of the measurements for the comparison.

1. Omit mock positions, fixes shared with Assist and invalid speeds. Split the reference at gaps over three seconds.
2. Confirm a stop with at least 12 s below 1 m/s. Confirm travel with at least 8 s at 5 m/s or more.
   Allow less than 90 s between the two sustained states.
3. Date the stop at the start of the confirmed low speeds. Date the departure at the last rise to 1 m/s before confirmed travel.
   These times are GPS estimates. Near rest, the reported speed error can exceed 1 m/s.
4. Match one alert to one reference of the same type, from 15 s early to 45 s late.
   Count other alerts separately. Mark an extra alert as uncertain if its possible reference interval crosses a GPS gap or a leg boundary.

| Method | Stops matched / 24 | Extra stop alerts / uncertain | Departures matched / 25 | Extra departure alerts / uncertain |
|---|---:|---:|---:|---:|
| Raw vibration | 5 | 0 / 0 | 5 | 1 / 0 |
| Change in magnitude | 11 | 27 / 3 | 22 | 19 / 2 |
| With handling adjustment | **16** | **12 / 2** | **22** | **9 / 1** |

For the adjusted detector the median matched stop alert was 0.8 s early. The median matched departure alert was 28.7 s late.
The detector missed eight stop times and three departure times. The 21 extra alerts with GPS coverage include early warnings and false alarms.
The three uncertain alerts are additional. The reference rules can miss a real event, particularly in poor reception.

### Two holds between calls

The phone positions lay close to the route. The distances below are to the nearest public call in the loaded timetable window.
Use the `Gap` rows from `--field-reference` to check them. The reason for each hold is unknown. All times are UTC.

| Distance | Quiet alert | GPS stop | GPS restart | Rolling alert |
|---|---|---|---|---|
| 1.22 km | 11:23:32 | 11:24:46 | 11:27:10 | 11:27:47 |
| 720 m | 12:19:26 | 12:19:55 | 12:21:13 | 12:21:41 |

Both quiet alerts came during the slow approach, 74 and 29 s early. Both count as extra alerts and both stop times count as misses.
The detector stayed in the quiet state through each hold. It detected both restarts within the timing window.
A model that sets speed to zero at the first quiet alert would lose the remaining distance to the stop.

### The two departures at Newport

At the [false departure](boarding-recovery.md#trace-the-recorded-decision) the badge speed reached 12.6 m/s.
In the three-second intervals ending near 13:02:35, :38 and :41, the gyro measured 292°, 205° and 256° of accumulated tilt.
The accelerometer alone gave large changes in vector direction. The adjusted evidence stayed close to zero.
A separate replay from 13:01:00 to 13:04:30 gave zero departure alerts. This transfer interval is outside the scoring windows.

At the real departure, the GPS crossing was 13:29:02. The alert came at 13:29:32.
The phone already had a measurement of 11.8 m/s towards the southwest at 13:29:27.
Use a fresh reliable fix immediately. Give the motion detector its own uncertainty when GPS is sparse.

## Measure the signal

Use consecutive three-second blocks on the accelerometer clock. Start a new series after a sample gap over 100 ms.
Keep the first sample of the next block out of the preceding measurement. The recording gave 7,847 complete blocks.
Each block has twelve bins of 250 ms. Average the magnitudes and the three-axis vectors separately in each bin.

- `B` is the median absolute change between adjacent mean magnitudes. Rotation of a stationary phone preserves the magnitude of gravity.
- `H` is the median distance between adjacent mean vectors. A change of phone orientation can make this distance large.
- `V` is the square root of half the mean squared distance between adjacent raw acceleration vectors.

Use m/s². Limit each log ratio to the range −1 to +1. The raw control uses `log(V / 0.037)`. The second control uses `log(B / 0.032)`.
For the adjusted signal, use `log(B / (0.15 × (0.1 + H)))`. After limiting, multiply by `1 / (1 + (H / 0.6)²)`.
These scores express relative evidence. They need calibration before use as likelihoods.
For the alert test, average the last seven scores. Change to rolling above +0.2 or to quiet below −0.2.
The first state after a break only initializes the detector.

For the block check use the [full GPS brackets](../tools/ridebook/imu_check.py) with gaps up to two seconds.
The 6,115 rail blocks included 3,925 moving, 882 stopped and 694 slow blocks. Another 134 shared GPS inputs and 480 crossed GPS gaps.
The previous gyro analysis used different block boundaries. Compare all three signals here on the same blocks.
AUC measures how often a moving block ranks above a stopped block. A value of 0.5 means chance. This is a ranking test.

| Signal | All | Island Line | Portsmouth–Newport | Newport–Neath |
|---|---:|---:|---:|---:|
| Raw vibration | 0.778 | 0.964 | 0.724 | 0.761 |
| Change in magnitude | 0.887 | 0.976 | 0.864 | 0.863 |
| With handling adjustment | 0.932 | 0.978 | 0.919 | 0.923 |

### Change the alert settings and the sample rate

The requested period was 40 ms. The 1,790,906 accelerometer observations averaged about 76 per second.
For a lower-rate check keep the first observation per 40 or 80 ms bin in each block. This simulates thinning the recording.
Hardware filtering, sensor response and wake times need a separate phone test.

| Period | History | Threshold | AUC | Stops / departures matched | Extra alerts / uncertain |
|---|---:|---:|---:|---:|---:|
| Recorded | 12 s | 0.2 | 0.932 | 12 / 23 | 51 / 11 |
| Recorded | 21 s | 0.2 | 0.932 | 16 / 22 | 21 / 3 |
| Recorded | 30 s | 0.2 | 0.932 | 18 / 21 | 15 / 2 |
| Recorded | 21 s | 0.3 | 0.932 | 17 / 23 | 11 / 3 |
| 40 ms | 21 s | 0.2 | 0.891 | 12 / 19 | 19 / 1 |
| 80 ms | 21 s | 0.2 | 0.783 | 8 / 10 | 5 / 5 |

## Check delivery and power separately

There were 68 Assist requests with a reply. For each of the 38 matched alerts, find the next such request in the same leg.
The median time from the GPS transition to that request was **176.61 s**. Only five requests came within 60 s.
The first hold occurred between requests at 11:22:59 and 11:30:00. The second had a request at 12:20:55, near its end.
These are opportunities to send a summary. Actual transmission adds delay.

The phone can retain timestamped evidence for the next contact. A prompt change on the badge needs a faster contact mechanism.
Test the cost of this separately. For a future filter, use the three-second measurements once each. Account for correlations over time.
The overlapping 21 s averages are for the alert test only. Compare full position distributions and coverage on a new journey before deployment.

During 7,274.638 s of screen-off time the phone used 425 mAh, an average **210.32 mA for the whole phone**.
Use adjacent heartbeats up to 13 s apart. Both must show a positive charge counter, screen off and charging inactive.
The [recorder](../android/rail-sidecar/src/org/railbadge/sidecar/Recorder.java) held a partial wake lock.
The [sensor listener](../android/rail-sidecar/src/org/railbadge/sidecar/SearchSensors.java) delivered motion callbacks during continuous GPS,
raw satellite logging, compression, Bluetooth and normal phone use. The recording gives the combined cost.

The [automatic GPS allowance](phone-assist.md#automatic-searches-in-version-112) can cover six 15 s searches per hour.
A continuous motion detector that saved all six would break even at 2.5% of the extra current during a GPS search.
Saving one search gives a limit of 0.42%. These examples assume a constant search current and omit startup, shutdown and radio costs.
An observation during GPS loss can also have value when it saves zero searches.

For the power test, repeat matched screen-off periods in different orders on the same phone:

1. Run Assist with the same contact schedule in each period. Measure the baseline first.
2. Add [batched acceleration](https://source.android.com/docs/core/interaction/sensors/batching) and compact summaries.
   Check the hardware buffer and [delivery during suspend](https://source.android.com/docs/core/interaction/sensors/suspend-mode).
3. Repeat with the gyro, then measure GPS bursts separately. Match signal conditions, temperature and phone placement.
4. Compare extra charge per hour, missing samples, alert latency, useful updates and false alarms.
   Include processor wakes, the link and badge charge. Android's [sensor power figure](https://source.android.com/docs/core/interaction/sensors/power-use)
   covers a different measurement from the full app cost.

## Repeat the test

Set `PHONE` and the `windows` array as in [the journey report](rail-trial-1221.md#compare-sensors).

```sh
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" > "$WORK/events.json"
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" --period-ms 40 > "$WORK/thinned.json"
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" --blocks 10 > "$WORK/longer.json"
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" --threshold .3 > "$WORK/stronger.json"
```

Each reference event has its leg index and UTC estimate. `lag_s` measures time from the GPS crossing to the matched alert.
`request_lag_s` measures time from that crossing to the first later request with a reply after detection.
