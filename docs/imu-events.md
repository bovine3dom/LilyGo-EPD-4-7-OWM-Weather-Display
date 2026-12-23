<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Detect a train stop from phone motion

**Development replay, 21 December 2026.** The phone accelerometer detected changes in rolling motion.
It gave useful evidence of a departure. It also responded to the slow approach to a stop.
The phone now shows these changes. The badge uses GPS for speed, position and direction.

This test used [the continuous recording and three train intervals](rail-trial-1221.md#compare-sensors).
The detector used acceleration alone. GPS supplied the reference events after detection.
The trial used this journey to select the measurements and settings. Reserve a new complete journey for validation.
The phone kept the motion data in the recording. The badge ran its existing estimator.

## Train motion in Sidecar 1.24

Tap **Record with Assist → Requests only → Train motion · batched → Record**.
[The monitor](../android/rail-sidecar/src/org/railbadge/sidecar/TrainMotion.java) starts one non-wake-up accelerometer.
It requests a 20 ms period and up to 12 s of [batching](https://developer.android.com/reference/android/hardware/SensorManager).
It uses the phone's existing recording service. It lets the processor sleep. GPS searches keep their usual budget.
Version 1.24 stores the summaries on the phone.
[Version 1.25](phone-assist.md#share-train-motion-with-sidecar-125) also sends the selected scores to a compatible badge.

[The detector](../android/rail-sidecar/src/org/railbadge/sidecar/RollingDetector.java) uses the adjusted signal below.
It needs seven complete blocks (21 s). A mean above +0.3 gives **Rolling**. A mean below −0.3 gives **Quiet**.
Intermediate values give **Motion unclear**. A gap over 100 ms starts a new series.
The first clear result sets the state. Each later change between clear states updates the notification.
A long quiet approach can start before the train stops. A moving phone can also give a rolling signal.

Each `rolling` row keeps the sensor start time (`startNs`), time available (`readyNs`), sample count,
largest sample interval, minimum Android accuracy status, the three measurements, score and available mean.
The direction is +1 for rolling, −1 for quiet and 0 during initialization or uncertainty. `change` gives a transition.
Use `startNs + 3000000000` for the end of the measurement. Use `readyNs` to test response time.
The summaries preserve the detector inputs after aggregation. The original vectors, individual sample times
and motion inside a bin are lost. Use **Whole recording · 25 Hz** to keep raw vectors for other analyses.

### Check the phone with the screen off

Use the [automatic overnight test](overnight-power.md) in Sidecar 1.26 to measure motion monitoring alone.
Use the manual steps below to keep Assist scanning during both measurements.

1. Unplug the phone. Start Assist. Keep the badge out of range for a first idle test.
2. Select **Record with Assist → Requests only**. Leave phone motion **Off**. Tap **Record**.
3. Lock the screen for at least 30 minutes. Unlock it, tap **Stop & save** and export the recording.
4. Repeat with **Train motion · batched**. Keep the phone position, other apps and radio conditions the same.
   Repeat both runs in the opposite order. Use longer intervals if the charge counter changes by few steps.
5. Check each file:

```sh
python3 tools/ridebook/imu_events.py "$PHONE"
```

Compare the `screen_off` intervals. Each starts at a screen-off callback and ends at the next screen-on callback.
A plug or unplug event splits the pair. Compare `mAh`, `mA` for the whole phone, `awake_s` from Android uptime,
and `covered_s` from complete motion blocks. A missing charge reading or a charging indication gives null.
`assist_gps_s` counts overlapping search time from recorded replies. Check request counts and interrupted exchanges too.
Use the difference between matched runs to estimate the extra cost.

Check `monitor.sensor` for registration, FIFO capacity, reserved space and rated current.
A FIFO with 600 available slots can hold 12 s at 50 Hz. Other apps can change the rate and available space.
Android can [lose buffered measurements during suspend](https://source.android.com/docs/core/interaction/sensors/suspend-mode).
The phone can also deliver samples early or in a large group after wake-up.
Check the actual sample rate, callback lags, gaps, uncovered seconds and final flush.
A missing sensor leaves the GPS recorder available. A zero FIFO gives **No sensor buffer**.
Use `counts_match`, `changes_match` and `score_errors` to check the file.

For independent validation, use **Continuous GPS** with **Train motion · batched** for a new journey.
Add the UTC `--window` pairs below. The replay starts each leg with an empty history.
The monitor check uses the whole recording, including transfers.

### Android 16 checks

A headless emulator ran the recorder with continuous GPS and the screen off for 46.445 s.
A second test simulated active Assist with zero requests. The control recorded only the start, power events and stop.
With train motion active, the app received 3,972 samples. It saved 26 blocks and counted 72 samples in the final partial block.
The blocks covered all 69.918 screen-off seconds. The score and change checks agreed. The monitor released the sensor
after a successful flush. Both requests-only files had zero GPS starts and zero raw motion rows.
The emulator reported zero FIFO capacity. Its processor stayed awake. Use the phone to measure suspend behaviour and charge.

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
For the initial replay, average the last seven scores. Change to rolling above +0.2 or to quiet below −0.2.
The phone uses the stronger ±0.3 thresholds in the comparison below.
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
For a lower-rate check keep the first observation per 20, 40 or 80 ms bin in each block. This simulates thinning the recording.
Hardware filtering, sensor response and wake times need a separate phone test.

| Period | History | Threshold | AUC | Stops / departures matched | Extra alerts / uncertain |
|---|---:|---:|---:|---:|---:|
| Recorded | 12 s | 0.2 | 0.932 | 12 / 23 | 51 / 11 |
| Recorded | 21 s | 0.2 | 0.932 | 16 / 22 | 21 / 3 |
| Recorded | 30 s | 0.2 | 0.932 | 18 / 21 | 15 / 2 |
| Recorded | 21 s | 0.3 | 0.932 | 17 / 23 | 11 / 3 |
| 20 ms | 21 s | 0.3 | 0.929 | 16 / 20 | 14 / 2 |
| 40 ms | 21 s | 0.2 | 0.891 | 12 / 19 | 19 / 1 |
| 80 ms | 21 s | 0.2 | 0.783 | 8 / 10 | 5 / 5 |

### Replay the phone implementation

The [Java probe](../android/rail-sidecar/test/RollingProbe.java) processed all 1,790,906 recorded samples.
It also processed the 990,022 samples after thinning to one per occupied 20 ms bin.
Both runs reproduced all 7,847 Python blocks, scores and change events. Thinning gave about 42 samples/s.
The sensor rate on the phone can differ.

For a delivery check, round each callback time up to the next 12 s boundary from the first measurement.
This simulates a fixed batch schedule. Actual Android delivery depends on the phone and its sleep state.
Use the same GPS transitions, seven blocks and threshold 0.3 throughout.

| Input | Delivery | Matched stops / 24 | Matched departures / 25 | Extra / uncertain | Median matched lag, stop / departure (s) |
|---|---|---:|---:|---:|---:|
| Recorded | Original | 17 | 23 | 11 / 3 | 3.1 / 35.1 |
| Recorded | 12 s grid | 17 | 16 | 19 / 2 | 9.3 / 38.2 |
| 20 ms bins | Original | 16 | 20 | 14 / 2 | 4.4 / 28.7 |
| 20 ms bins | 12 s grid | 18 | 15 | 18 / 1 | 9.8 / 31.2 |

A delay moves some early warnings into the matching window. It also moves some restarts past the 45 s limit.
At both holds between calls the thinned, batched detector gave an early quiet signal and a late rolling signal.
The rolling times were 11:28:11 and 12:22:35. At Newport the simulated rolling signal arrived about 45 s after departure.
The monitor tests a change in motion. Use an available GPS observation for immediate position and speed.

## Check delivery and power separately

The [delivery replay](rolling-replay.md#check-the-delivery-time) compares prompt batches, timed contacts, state changes and the actual Assist schedule.
It scores the position distributions during each hold and restart.

There were 68 Assist requests with a reply. For each of the 38 matched alerts, find the next such request in the same leg.
The median time from the GPS transition to that request was **176.61 s**. Only five requests came within 60 s.
The first hold occurred between requests at 11:22:59 and 11:30:00. The second had a request at 12:20:55, near its end.
These are opportunities to send a summary. Actual transmission adds delay.

The [motion link](rolling-delivery.md) adds short requests in GPS gaps. It uses each three-second measurement once.
The overlapping 21 s averages control the phone alert. Measure the extra radio cost separately from the sensor cost.
Compare full position distributions and coverage on a new journey.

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
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" --period-ms 20 --threshold .3 --batch-s 12 > "$WORK/batched.json"
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" --blocks 10 > "$WORK/longer.json"
python3 tools/ridebook/imu_events.py "$PHONE" "${windows[@]}" --threshold .3 > "$WORK/stronger.json"
```

Each reference event has its leg index and UTC estimate. `lag_s` measures time from the GPS crossing to the matched alert.
`request_lag_s` measures time from that crossing to the first later request with a reply after detection.
