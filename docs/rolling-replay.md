<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Test rolling motion and turns together

**21 December 2026 · development replay.** Use the [recording and card edition](rail-trial-1221.md#add-imu-data-to-the-recorded-inputs)
with [boarding recovery](boarding-recovery.md). The phone recorded continuous motion. The badge received the usual Assist packets.
The host can now use [Sidecar rolling summaries](imu-events.md#train-motion-in-sidecar-124) or the raw motion recording.
The next complete journey is for independent validation.

**Result.** With prompt delivery, rolling motion gave the largest gain from one sensor. Adding the gyro improved the complete forecasts.
Rolling motion alone gave better partial forecasts and better scores after the two restarts.
The existing Assist schedule missed the first hold. The next contact during the second came 18 s before the restart.
Keep the [phone monitor](imu-events.md) running in the selected recording mode. Use the host to compare actual batches from the next ride.
The recorded badge used its normal radio schedule. The comparisons below simulate delivery.
The [Sidecar 1.25 wire replay](rolling-delivery.md) uses the new badge input and scheduler limits.

The [new station calculation](#check-trains-on-the-same-track) uses data already in the GPS packet.
It let the correct Cardiff train start moving before the rider selected it. The [final comparison](#use-the-phone-course-during-boarding)
includes the cost on an earlier journey.

## Use one measurement per interval

1. Use three-second intervals on the phone sensor clock. Keep each measurement time and its callback time.
   For a recorded `rolling` row, use the stored bounce and swing. For raw data, take the first acceleration sample in each 20 ms bin.
   This simulates the requested sample period. A phone can use a different hardware filter at a different rate.
2. For the joint comparison, use [the gyro boundaries](../tools/ridebook/phone_sensors.py) for both signals.
   Use the last callback required for the measurement, including gravity interpolation. Preserve receipt order.
   A short final interval or an acceleration gap over 100 ms can still give a turn.
3. Calculate the [handling-adjusted score](../tools/ridebook/imu_events.py) `s` between −1 and +1.
   Use each block once. The seven-block average and the phone notification describe the same samples.
4. For each train, departure phase and motion cell, get its conditional mean speed `v` in m/s at the end of the block.
   Use the [rolling factor](../tools/ridebook/rail_activity.hpp) `exp(0.35 × s × (v² / (16 + v²) − 0.5))`.
   The 4 m/s scale allows quiet approaches. The fractional weight limits the effect of correlated blocks.
   A score of +1 multiplies the odds of 20 m/s versus a stop by 1.40. A score of −1 reverses that change.
5. Multiply by [the turn likelihood](rail-turns.md) on the **same cell**. Use acceleration magnitude in the turn model only for coupling confidence.
   [Integrate once](../firmware/atlas_pro/src/card_turn.h) to update the service odds. Use the resulting distribution for the next forecast.
   The measurement supplies zero GPS fixes, station visits or rider selections.

The host uses the timed service paths. A new anchor can give the same cell index a different meaning.
The replay counts intervals that cross this boundary, lack a timed path, overlap an earlier block or fall during a transfer.
It preserves the original measurements for the audit. Delivery between two flight samples takes effect at the next sampling tick.

## Check the recorded journey

Use the same 1,116 withheld positions in each run. Include the receiver error in the energy score and the coverage calculation.
Of 1,218 forecast times, 87 lacked a nearby reference and 15 shared an input.
Each table entry gives **mean energy score in map metres · observed coverage in percent at 50/80/90/95%**.
Prefer lower scores and coverage close to each specified level. The times in each outage share observations and errors.

All forecasts were available. The comparison has 930 complete and 186 partial pairs.
A partial forecast uses the probability distribution that the badge can project onto the loaded rail network.
The full replay uses all recorded sources. The control column uses the code at `2bcb267` with the original inputs.
The other columns add prompt motion delivery. Each age is the time since the most recent position fix.

| Group | Pairs | Control | Rolling | Turns | Both |
|---|---:|---|---|---|---|
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 364.53 · 41.8/69.9/83.2/87.6 | 572.14 · 42.3/64.7/76.7/86.2 | 287.64 · 48.4/74.7/82.5/87.8 |
| Complete, under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 29.73 · 52.4/73.8/78.6/88.1 | 30.35 · 50.0/71.4/76.2/85.7 | 29.87 · 52.4/73.8/78.6/88.1 |
| Complete, 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 96.66 · 49.1/74.5/80.0/87.3 | 103.84 · 44.8/69.1/77.0/86.7 | 93.15 · 49.1/74.5/80.0/87.3 |
| Complete, 60–299 s | 552 | 509.41 · 48.4/69.9/75.2/81.0 | 367.80 · 40.4/66.7/83.3/87.5 | 527.86 · 41.7/61.2/77.2/86.2 | 281.56 · 50.0/73.9/82.6/87.0 |
| Complete, 300–599 s | 171 | 1084.57 · 46.2/73.7/84.8/91.2 | 694.68 · 36.8/74.9/87.1/88.3 | 1300.05 · 39.8/70.2/74.9/86.0 | 558.24 · 41.5/77.8/85.4/91.2 |
| Partial | 186 | 500.68 · 43.5/73.1/75.8/78.0 | 306.59 · 54.3/78.5/85.5/90.9 | 610.03 · 40.9/63.4/69.9/75.8 | 379.86 · 44.1/66.1/76.9/84.9 |
| Partial, under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.33 · 55.6/70.4/74.1/77.8 | 49.52 · 55.6/70.4/74.1/77.8 | 49.48 · 55.6/70.4/74.1/77.8 |
| Partial, 10–59 s | 24 | 53.57 · 50.0/87.5/87.5/87.5 | 46.24 · 66.7/87.5/87.5/87.5 | 52.30 · 58.3/87.5/87.5/87.5 | 45.74 · 66.7/87.5/87.5/87.5 |
| Partial, 60–299 s | 79 | 272.28 · 50.6/79.7/82.3/86.1 | 206.25 · 59.5/74.7/83.5/92.4 | 364.44 · 48.1/65.8/78.5/86.1 | 217.37 · 51.9/70.9/79.7/88.6 |
| Partial, 300–599 s | 55 | 1201.20 · 25.5/60.0/63.6/63.6 | 673.74 · 40.0/83.6/92.7/96.4 | 1436.56 · 16.4/47.3/49.1/56.4 | 879.25 · 18.2/49.1/70.9/83.6 |
| Partial, 600 s+ | 1 | 2929.89 · 0.0/0.0/0.0/0.0 | 1234.99 · 100.0/100.0/100.0/100.0 | 3071.45 · 0.0/0.0/0.0/0.0 | 2688.22 · 0.0/0.0/0.0/0.0 |
| Newport | 28 | 794.89 · 53.6/100.0/100.0/100.0 | 589.73 · 64.3/100.0/100.0/100.0 | 1458.65 · 35.7/46.4/60.7/85.7 | 664.74 · 50.0/71.4/100.0/100.0 |

The host received 6,102 joint intervals. It applied 5,847, found 46 without a timed path and counted 209 across an anchor.
Rolling motion alone applied 5,844. The intervals available to a train can change when a different clock wins.
On complete forecasts the two sensors together reduced the score by 45%. At 90% the coverage rose by 5.2 percentage points.
On partial forecasts the extra turn measurement raised the score from 307 to 380 m and reduced 90% coverage from 85.5% to 76.9%.

### Check the controls

The reversed control changes the sign of each gyro turn. The inverse control changes the sign of each rolling score.
Both controls keep the sample times and the handling information. The last three rows cover the two stops between calls.

| Group | Pairs | Control | Reversed turns | Inverse rolling | Rolling + reversed turns |
|---|---:|---|---|---|---|
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 794.26 · 33.1/56.6/70.1/83.9 | 2093.81 · 21.0/37.2/46.2/53.4 | 405.87 · 41.4/70.5/81.4/88.6 |
| Complete, under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.96 · 50.0/71.4/76.2/85.7 | 30.78 · 50.0/71.4/76.2/88.1 | 30.26 · 52.4/73.8/78.6/88.1 |
| Complete, 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 108.71 · 44.8/70.9/79.4/86.7 | 124.58 · 43.0/70.9/75.8/81.8 | 96.79 · 49.7/76.4/81.8/87.9 |
| Complete, 60–299 s | 552 | 509.41 · 48.4/69.9/75.2/81.0 | 695.03 · 31.9/55.6/71.7/85.1 | 1708.85 · 17.6/32.6/45.5/52.5 | 366.19 · 42.9/71.4/82.2/88.6 |
| Complete, 300–599 s | 171 | 1084.57 · 46.2/73.7/84.8/91.2 | 1963.54 · 21.6/42.1/54.4/76.6 | 5743.31 · 3.5/11.1/12.9/20.5 | 924.47 · 25.7/61.4/78.9/89.5 |
| Partial | 186 | 500.68 · 43.5/73.1/75.8/78.0 | 688.45 · 44.6/64.0/70.4/75.8 | 1443.05 · 27.4/46.2/55.9/63.4 | 376.51 · 45.2/67.2/75.8/85.5 |
| Partial, under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.24 · 59.3/70.4/74.1/74.1 | 49.42 · 55.6/70.4/74.1/74.1 | 49.21 · 55.6/70.4/74.1/77.8 |
| Partial, 10–59 s | 24 | 53.57 · 50.0/87.5/87.5/87.5 | 51.79 · 54.2/87.5/87.5/87.5 | 52.04 · 62.5/87.5/87.5/87.5 | 46.97 · 66.7/87.5/87.5/87.5 |
| Partial, 60–299 s | 79 | 272.28 · 50.6/79.7/82.3/86.1 | 482.42 · 43.0/65.8/79.7/86.1 | 1250.06 · 22.8/48.1/58.2/65.8 | 238.47 · 48.1/65.8/74.7/83.5 |
| Partial, 300–599 s | 55 | 1201.20 · 25.5/60.0/63.6/63.6 | 1532.61 · 36.4/49.1/49.1/58.2 | 3002.02 · 5.5/14.5/29.1/43.6 | 838.49 · 27.3/60.0/74.5/92.7 |
| Partial, 600 s+ | 1 | 2929.89 · 0.0/0.0/0.0/0.0 | 3073.69 · 0.0/0.0/0.0/0.0 | 1958.42 · 0.0/0.0/100.0/100.0 | 2618.88 · 0.0/0.0/0.0/0.0 |
| Approach | 8 | 888.63 · 0.0/50.0/50.0/62.5 | 1391.56 · 0.0/0.0/100.0/100.0 | 3748.37 · 0.0/0.0/0.0/0.0 | 170.36 · 62.5/75.0/100.0/100.0 |
| Hold | 15 | 584.03 · 33.3/46.7/60.0/60.0 | 660.07 · 13.3/46.7/66.7/93.3 | 1936.06 · 13.3/20.0/33.3/40.0 | 134.84 · 60.0/86.7/100.0/100.0 |
| Restart | 16 | 162.67 · 12.5/50.0/68.8/75.0 | 214.34 · 12.5/12.5/62.5/68.8 | 263.75 · 6.2/31.2/50.0/62.5 | 129.77 · 31.2/50.0/62.5/81.2 |

A delayed block can reach the replay after a newer radio survey. The filter can restore an earlier state,
apply the block and repeat the radio updates. This operation shortens the history available to the next late GPS fix.
The old order changed 184 of 1,116 forecasts in the 12 s batch test even with a zero rolling weight.
The largest score change was 1,513 m. [CardTurn](../firmware/atlas_pro/src/card_turn.h) now checks the likelihood before it restores a state.
The neutral run reproduced every control score and coverage rank in each of the three main delivery tests.

## Check a stop and the next departure

The [two holds between calls](imu-events.md#two-holds-between-calls) were 1.22 km and 720 m from the nearest loaded public call.
Use independent phone GPS to date the stops after the replay. The approach starts 60 s before the stop.
The restart interval lasts 120 s from the return to motion. The label times enter the report only.

The independent reference needs 12 s below 1 m/s for a stand and 8 s at 5 m/s or more for running.
Split the reference at gaps over three seconds. Omit the epochs shared with Assist.
On the two selected services, 15 stop and restart pairs had continuous references. Two occurred between public calls.
The earlier Nice–Shanklin replay had ten pairs. Zero met the same route and call tests at the scored times.
Use median route distance below 100 m and nearest loaded call over 500 m for this check.

| Group | Pairs | Control | Rolling | Turns | Both |
|---|---:|---|---|---|---|
| Approach | 8 | 888.63 · 0.0/50.0/50.0/62.5 | 200.71 · 37.5/75.0/100.0/100.0 | 1107.80 · 0.0/25.0/87.5/100.0 | 181.24 · 62.5/75.0/100.0/100.0 |
| Hold | 15 | 584.03 · 33.3/46.7/60.0/60.0 | 253.29 · 13.3/60.0/73.3/80.0 | 560.51 · 20.0/46.7/60.0/86.7 | 178.43 · 53.3/66.7/80.0/86.7 |
| Restart | 16 | 162.67 · 12.5/50.0/68.8/75.0 | 116.06 · 37.5/50.0/75.0/81.2 | 200.56 · 12.5/18.8/62.5/68.8 | 124.87 · 37.5/50.0/68.8/81.2 |
| 11:24:46 hold | 10 | 470.09 · 10.0/20.0/40.0/40.0 | 177.23 · 10.0/80.0/100.0/100.0 | 377.11 · 10.0/20.0/40.0/80.0 | 113.82 · 60.0/80.0/100.0/100.0 |
| 11:24:46 restart | 8 | 206.91 · 12.5/25.0/37.5/50.0 | 143.98 · 25.0/37.5/50.0/62.5 | 251.60 · 12.5/25.0/25.0/37.5 | 149.32 · 25.0/37.5/37.5/62.5 |
| 12:19:55 hold | 5 | 811.91 · 80.0/100.0/100.0/100.0 | 405.42 · 20.0/20.0/20.0/40.0 | 927.30 · 40.0/100.0/100.0/100.0 | 307.66 · 40.0/40.0/40.0/60.0 |
| 12:19:55 restart | 8 | 118.42 · 12.5/75.0/100.0/100.0 | 88.14 · 50.0/62.5/100.0/100.0 | 149.51 · 12.5/12.5/100.0/100.0 | 100.42 · 50.0/62.5/100.0/100.0 |

The first hold gained coverage. At the second hold the joint score fell from 812 to 308 m,
but the 90% region contained only two of the five targets. Five forecasts during one hold share the same history.
The detector can report quiet running during the approach. Treat that signal as evidence for several speeds.

A separate test changed the [interruption clock](interruption-clocks.md) from 90 s onset and 60 s hold to 180 s and 30 s.
With the original sensors, the stop score fell from 584 to 459 m. Coverage stayed at 33.3/46.7/60/60%.
The restart score rose from 163 to 170 m. Coverage changed from 12.5/50/68.8/75% to 12.5/50/62.5/75%.
On Nice–Shanklin the complete score rose from 787 to 793 m. Retain the original time scales.

## Check the delivery time

For this comparison use the accelerometer alone. Start the blocks on the first acceleration sample.
This changes the block boundaries relative to the joint test. Round each receipt up to a 12 s grid.
For the existing Assist schedule, use the next answered request and add one second for delivery.
This is a simulation of contact opportunities. The recording supplies the request times.

For the other schedules, allow three seconds from the trigger to delivery. Use the first trigger after each block becomes available.
At a change, use the Sidecar alert from seven blocks with thresholds of ±0.3. Keep the last ten minutes of blocks.
For **Recent**, keep the last 30 s. For **Either**, use both a five-minute timer and state changes.
The timer starts with the first sensor interval. Assume successful contacts. These simulations measure forecast value.
Use [separate power tests](imu-events.md#check-delivery-and-power-separately) for the sensor, radio and processor.

| Group | Pairs | Control | 12 s batches | 60 s timer | Existing Assist |
|---|---:|---|---|---|---|
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 379.31 · 41.2/68.1/80.9/86.9 | 380.66 · 42.4/70.1/80.5/86.3 | 524.93 · 48.2/69.9/76.2/83.8 |
| Complete, under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.87 · 50.0/73.8/78.6/88.1 | 30.64 · 50.0/73.8/78.6/88.1 | 30.22 · 50.0/71.4/76.2/85.7 |
| Complete, 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 98.49 · 47.9/75.8/80.6/87.9 | 103.63 · 47.9/75.8/80.0/88.5 | 104.61 · 49.1/72.1/77.0/87.3 |
| Complete, 60–299 s | 552 | 509.41 · 48.4/69.9/75.2/81.0 | 380.67 · 40.8/64.1/80.1/85.7 | 386.37 · 42.6/66.5/79.3/84.8 | 511.06 · 48.4/69.2/74.6/81.0 |
| Complete, 300–599 s | 171 | 1084.57 · 46.2/73.7/84.8/91.2 | 731.48 · 33.9/71.9/84.2/89.5 | 715.52 · 34.5/75.4/85.4/88.9 | 1096.78 · 46.2/69.6/80.7/88.9 |
| Partial | 186 | 500.68 · 43.5/73.1/75.8/78.0 | 299.19 · 50.5/79.0/84.9/91.4 | 310.87 · 48.4/78.0/84.9/90.3 | 498.41 · 39.8/67.7/74.2/78.0 |
| Partial, under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.40 · 55.6/70.4/74.1/77.8 | 49.39 · 55.6/70.4/74.1/77.8 | 49.41 · 55.6/70.4/74.1/77.8 |
| Partial, 10–59 s | 24 | 53.57 · 50.0/87.5/87.5/87.5 | 48.46 · 54.2/83.3/87.5/87.5 | 50.92 · 50.0/83.3/87.5/87.5 | 60.91 · 50.0/75.0/75.0/87.5 |
| Partial, 60–299 s | 79 | 272.28 · 50.6/79.7/82.3/86.1 | 198.63 · 57.0/77.2/82.3/92.4 | 222.85 · 54.4/73.4/82.3/89.9 | 268.03 · 49.4/70.9/82.3/86.1 |
| Partial, 300–599 s | 55 | 1201.20 · 25.5/60.0/63.6/63.6 | 657.71 · 36.4/83.6/92.7/98.2 | 661.39 · 34.5/85.5/92.7/98.2 | 1196.43 · 14.5/60.0/63.6/63.6 |
| Partial, 600 s+ | 1 | 2929.89 · 0.0/0.0/0.0/0.0 | 1285.86 · 100.0/100.0/100.0/100.0 | 1283.46 · 100.0/100.0/100.0/100.0 | 2929.89 · 0.0/0.0/0.0/0.0 |
| Approach | 8 | 888.63 · 0.0/50.0/50.0/62.5 | 231.87 · 50.0/50.0/87.5/100.0 | 258.21 · 37.5/50.0/62.5/100.0 | 888.63 · 0.0/50.0/50.0/62.5 |
| Hold | 15 | 584.03 · 33.3/46.7/60.0/60.0 | 283.12 · 13.3/33.3/80.0/86.7 | 307.49 · 13.3/26.7/73.3/93.3 | 584.03 · 33.3/46.7/60.0/60.0 |
| Restart | 16 | 162.67 · 12.5/50.0/68.8/75.0 | 121.60 · 43.8/62.5/68.8/75.0 | 147.90 · 43.8/62.5/68.8/75.0 | 162.67 · 12.5/50.0/68.8/75.0 |

| Group | Pairs | 300 s timer | Change | Recent | Either |
|---|---:|---|---|---|---|
| Complete | 930 | 454.94 · 45.9/70.6/78.6/86.2 | 501.34 · 46.1/69.2/77.0/84.2 | 534.65 · 46.2/69.7/76.1/83.5 | 446.28 · 43.7/70.5/77.7/85.2 |
| Complete, under 10 s | 42 | 30.32 · 50.0/71.4/76.2/85.7 | 30.22 · 50.0/71.4/76.2/85.7 | 30.23 · 50.0/71.4/76.2/85.7 | 30.33 · 50.0/71.4/76.2/85.7 |
| Complete, 10–59 s | 165 | 107.20 · 47.9/72.7/76.4/87.3 | 103.83 · 49.1/72.7/77.0/87.9 | 104.09 · 49.1/72.7/77.0/87.3 | 106.10 · 47.9/72.7/77.0/87.9 |
| Complete, 60–299 s | 552 | 493.31 · 47.5/70.3/77.5/84.6 | 491.48 · 47.1/67.6/75.2/81.2 | 521.48 · 45.7/68.3/74.5/80.6 | 492.85 · 45.3/68.3/76.1/83.2 |
| Complete, 300–599 s | 171 | 770.93 · 38.0/69.6/84.8/90.6 | 1032.45 · 39.2/70.8/83.0/90.1 | 1116.50 · 44.4/70.8/80.7/88.9 | 726.35 · 32.7/75.4/84.2/88.9 |
| Partial | 186 | 383.75 · 38.7/75.8/83.9/87.1 | 361.03 · 45.7/76.3/83.3/87.1 | 528.43 · 37.1/61.8/69.4/72.0 | 349.92 · 44.6/76.3/83.3/87.1 |
| Partial, under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.39 · 55.6/70.4/74.1/77.8 | 49.39 · 55.6/70.4/74.1/77.8 | 49.39 · 55.6/70.4/74.1/77.8 |
| Partial, 10–59 s | 24 | 52.59 · 50.0/87.5/87.5/87.5 | 52.17 · 54.2/87.5/87.5/87.5 | 53.90 · 50.0/87.5/87.5/87.5 | 52.23 · 50.0/87.5/87.5/87.5 |
| Partial, 60–299 s | 79 | 262.76 · 51.9/69.6/81.0/86.1 | 271.43 · 48.1/70.9/79.7/84.8 | 272.14 · 48.1/75.9/81.0/84.8 | 265.56 · 49.4/70.9/79.7/84.8 |
| Partial, 300–599 s | 55 | 837.62 · 7.3/81.8/90.9/92.7 | 758.45 · 32.7/81.8/90.9/94.5 | 1297.02 · 7.3/27.3/43.6/45.5 | 729.30 · 29.1/81.8/90.9/94.5 |
| Partial, 600 s+ | 1 | 1954.33 · 0.0/100.0/100.0/100.0 | 1407.95 · 100.0/100.0/100.0/100.0 | 2825.66 · 0.0/0.0/0.0/0.0 | 1407.27 · 100.0/100.0/100.0/100.0 |
| Approach | 8 | 508.73 · 50.0/50.0/50.0/87.5 | 768.81 · 0.0/50.0/50.0/75.0 | 864.55 · 12.5/50.0/50.0/75.0 | 472.15 · 37.5/50.0/50.0/87.5 |
| Hold | 15 | 422.58 · 26.7/46.7/60.0/60.0 | 413.47 · 13.3/20.0/33.3/40.0 | 549.62 · 33.3/46.7/60.0/60.0 | 395.65 · 13.3/20.0/33.3/40.0 |
| Restart | 16 | 169.75 · 12.5/56.2/62.5/68.8 | 132.86 · 31.2/56.2/68.8/81.2 | 141.86 · 31.2/56.2/68.8/75.0 | 137.60 · 31.2/56.2/68.8/75.0 |

| Schedule | Blocks supplied | Used | Across anchor | Missing path |
|---|---:|---:|---:|---:|
| 12 s batches | 6,093 | 5,722 | 329 | 42 |
| 60 s timer | 6,021 | 5,173 | 810 | 38 |
| Existing Assist | 5,841 | 1,295 | 4,546 | 0 |
| 300 s timer | 5,840 | 3,300 | 2,540 | 0 |
| Change | 4,598 | 2,020 | 2,548 | 30 |
| Recent | 424 | 394 | 14 | 16 |
| Either | 5,972 | 3,924 | 2,018 | 30 |

The 60 s timer gave 303 delivery times in the replay. The 300 s timer gave 60. The change detector gave 53.
The one-minute schedule came close to the 12 s score on the complete forecasts. During the holds its 90% region covered 11 of 15 positions.
Sending on changes alone reduced this to five. Waiting for the 68 answered Assist requests gave the same predictions as the control during both holds and restarts.

## Check long GPS outages

Start a fresh replay every five minutes on the two services with a recorded rider selection.
Give each test up to three prior observations. Use the measured speed and bearing uncertainty and the current service interruption clock.
Withhold GPS after the cutoff. Advance the sensor clock even when the reference receiver loses signal.
Use identical sensor intervals for each motion comparison. The reversed-turn control changes only the yaw sign.
The inverse control changes only the sign of the rolling score. The neutral control supplies zero contrast.

Start at the rider selections, 09:32:04 and 13:38:12 UTC. Four of 52 cutoffs lacked a recent fix.
The other 48 gave 254 complete phone targets. All runs had zero partial and zero missing forecasts for these targets.
Separate the two badge targets. Each gap is the time from the cutoff. The age of the last fix includes the time before the cutoff.
This test uses the [service interruption clock](interruption-clocks.md). The [earlier gyro test](rail-trial-1221.md) used the earlier clock.

| Gap | Pairs | GPS | Turns | Rolling | Both |
|---|---:|---|---|---|---|
| 30 s | 47 | 53.08 · 57.4/80.9/95.7/95.7 | 52.37 · 51.1/83.0/95.7/95.7 | 50.54 · 55.3/83.0/95.7/95.7 | 50.09 · 48.9/83.0/95.7/95.7 |
| 60 s | 43 | 136.23 · 41.9/65.1/83.7/88.4 | 129.38 · 39.5/65.1/81.4/88.4 | 121.11 · 46.5/67.4/83.7/88.4 | 117.01 · 51.2/67.4/81.4/88.4 |
| 120 s | 46 | 375.56 · 28.3/41.3/60.9/69.6 | 314.84 · 28.3/47.8/71.7/76.1 | 293.06 · 32.6/50.0/67.4/73.9 | 262.00 · 34.8/52.2/65.2/76.1 |
| 300 s | 44 | 969.82 · 18.2/36.4/38.6/50.0 | 765.68 · 15.9/45.5/50.0/59.1 | 712.21 · 27.3/36.4/47.7/54.5 | 646.37 · 22.7/43.2/45.5/54.5 |
| 600 s | 40 | 1819.13 · 30.0/40.0/47.5/52.5 | 1565.56 · 20.0/42.5/45.0/57.5 | 1413.97 · 20.0/35.0/47.5/55.0 | 1232.42 · 20.0/47.5/52.5/60.0 |
| 1800 s | 34 | 5251.77 · 23.5/35.3/44.1/50.0 | 6432.10 · 20.6/29.4/41.2/44.1 | 4167.51 · 14.7/35.3/44.1/52.9 | 3205.84 · 26.5/38.2/50.0/50.0 |
| All | 254 | 1258.37 · 33.9/50.8/63.0/68.9 | 1328.78 · 29.9/53.5/65.7/71.7 | 986.83 · 33.9/52.4/65.7/71.3 | 811.71 · 34.6/56.3/66.1/72.0 |

| Gap | Pairs | Reversed turns | Inverse rolling | Rolling + reversed turns |
|---|---:|---|---|---|
| 30 s | 47 | 53.91 · 51.1/80.9/93.6/95.7 | 59.46 · 51.1/80.9/93.6/95.7 | 51.40 · 51.1/80.9/93.6/95.7 |
| 60 s | 43 | 139.14 · 32.6/62.8/83.7/88.4 | 172.71 · 30.2/58.1/74.4/86.0 | 123.70 · 44.2/65.1/83.7/88.4 |
| 120 s | 46 | 363.22 · 21.7/45.7/60.9/76.1 | 647.36 · 17.4/32.6/43.5/56.5 | 295.58 · 32.6/50.0/63.0/73.9 |
| 300 s | 44 | 913.82 · 22.7/40.9/45.5/54.5 | 2305.90 · 9.1/22.7/34.1/45.5 | 723.53 · 29.5/38.6/45.5/52.3 |
| 600 s | 40 | 1982.15 · 10.0/40.0/50.0/55.0 | 5202.00 · 5.0/17.5/25.0/30.0 | 1362.53 · 17.5/37.5/52.5/62.5 |
| 1800 s | 34 | 7003.13 · 17.6/32.4/41.2/55.9 | 15383.94 · 2.9/14.7/20.6/26.5 | 2716.69 · 29.4/41.2/52.9/64.7 |
| All | 254 | 1507.19 · 26.8/51.6/63.8/72.0 | 3435.41 · 20.5/39.4/50.4/58.7 | 787.54 · 34.6/53.1/66.1/73.6 |

The 30 s row also gives the 10–59 s fix ages. The 300 s row gives the 300–599 s fix ages.
The two other age groups each span two forecast times:

| Fix age | Pairs | GPS | Turns | Rolling | Both |
|---|---:|---|---|---|---|
| 60–299 s | 89 | 259.93 · 34.8/52.8/71.9/78.7 | 225.24 · 33.7/56.2/76.4/82.0 | 209.98 · 39.3/58.4/75.3/80.9 | 191.95 · 42.7/59.6/73.0/82.0 |
| 600 s or more | 74 | 3396.29 · 27.0/37.8/46.0/51.4 | 3801.54 · 20.3/36.5/43.2/51.4 | 2679.11 · 17.6/35.1/46.0/54.1 | 2139.13 · 23.0/43.2/51.4/55.4 |

### Trace a large error

The 10:55:00 start followed a stand. The 11:25:00 target came 14 s into the first hold. Its measured speed was 0.98 m/s.
The GPS forecast put 0.1% of its mass at platforms. With turns alone that rose to **56.2%**.
The position was ahead of almost all the forecast mass along the track. The energy score rose from 797 to 33,414 m.
Reversing the turns gave 32,945 m. This single case explains 81% of the mean score increase at 30 minutes.

A straight run and a stand can both give close to zero turn. A succession of such measurements can favour an earlier stand.
Rolling evidence distinguishes the two. It gave 448 m alone, 195 m with turns and 695 m with reversed turns in this case.
The combined test improved on GPS at 25 of the 34 half-hour targets. It beat reversed turns with rolling motion at 15 of 34.
The better mean score at 30 minutes still came with low coverage.

### Move the start times

Change the stride to 150 s. Verify the original rows and score only the additional 51 starts.
One lacked a recent fix. For the start at 12:22:30 all runs missed all six forecasts.
The other 252 phone targets had complete forecasts. The two sets share sections of the same journey.

| Gap | Pairs | GPS | Turns | Rolling | Both |
|---|---:|---|---|---|---|
| 30 s | 47 | 70.01 · 48.9/70.2/83.0/89.4 | 65.66 · 51.1/72.3/83.0/89.4 | 63.46 · 53.2/72.3/83.0/89.4 | 59.96 · 51.1/72.3/83.0/91.5 |
| 60 s | 46 | 162.94 · 37.0/67.4/76.1/84.8 | 143.02 · 34.8/69.6/80.4/84.8 | 129.99 · 45.7/69.6/78.3/84.8 | 121.45 · 43.5/69.6/80.4/84.8 |
| 120 s | 45 | 359.41 · 35.6/57.8/64.4/68.9 | 310.35 · 42.2/53.3/66.7/73.3 | 271.04 · 44.4/57.8/64.4/71.1 | 244.09 · 48.9/57.8/64.4/68.9 |
| 300 s | 42 | 961.39 · 35.7/57.1/59.5/71.4 | 921.14 · 26.2/52.4/71.4/73.8 | 735.09 · 33.3/52.4/61.9/73.8 | 620.84 · 31.0/57.1/64.3/76.2 |
| 600 s | 40 | 1732.86 · 27.5/47.5/60.0/67.5 | 1834.94 · 27.5/55.0/60.0/70.0 | 1386.49 · 25.0/40.0/52.5/62.5 | 1263.59 · 17.5/45.0/57.5/62.5 |
| 1800 s | 32 | 4791.28 · 12.5/37.5/43.8/50.0 | 7820.75 · 12.5/18.8/28.1/31.2 | 4243.06 · 21.9/37.5/43.8/46.9 | 3364.16 · 18.8/37.5/43.8/43.8 |
| All | 252 | 1150.69 · 34.1/57.5/65.9/73.4 | 1531.67 · 33.7/55.6/67.1/72.6 | 965.36 · 38.5/56.3/65.5/73.0 | 808.18 · 36.5/57.9/67.1/73.0 |

| Gap | Pairs | Reversed turns | Inverse rolling | Rolling + reversed turns |
|---|---:|---|---|---|
| 30 s | 47 | 67.76 · 48.9/72.3/83.0/89.4 | 77.70 · 55.3/70.2/78.7/87.2 | 62.00 · 51.1/72.3/83.0/89.4 |
| 60 s | 46 | 154.46 · 34.8/69.6/78.3/82.6 | 209.99 · 34.8/56.5/67.4/76.1 | 130.58 · 43.5/69.6/78.3/82.6 |
| 120 s | 45 | 361.90 · 33.3/55.6/64.4/73.3 | 591.50 · 17.8/42.2/62.2/66.7 | 280.10 · 40.0/55.6/64.4/68.9 |
| 300 s | 42 | 1203.22 · 14.3/47.6/59.5/66.7 | 3177.26 · 9.5/11.9/26.2/38.1 | 762.07 · 23.8/50.0/66.7/69.0 |
| 600 s | 40 | 2503.74 · 7.5/37.5/50.0/57.5 | 6914.93 · 0.0/7.5/10.0/20.0 | 1320.18 · 17.5/45.0/57.5/72.5 |
| 1800 s | 32 | 8679.62 · 6.2/21.9/28.1/31.2 | 16596.12 · 0.0/6.2/6.2/6.2 | 3331.64 · 15.6/34.4/46.9/50.0 |
| All | 252 | 1805.59 · 25.8/52.8/62.7/69.0 | 3893.04 · 21.4/34.9/44.8/52.4 | 845.05 · 33.3/56.0/67.5/73.4 |

Moving the cutoffs reproduced the large losses with turns alone. The three largest increases started at 11:42:30,
11:47:30 and 11:52:30. Adding both measurements improved on GPS at 26 of 32 half-hour targets.
The correct turn sign beat the reversed sign at 16 of 32. The 90% region covered only 43.8% with both measurements.

### Separate turn size from direction

In a copy of the replay, split the [turn likelihood ratio](../tools/ridebook/rail_turn.hpp) into two parts.
Let `L(a)` be the original ratio for predicted angle `a`. Use `M = (L(a) + L(−a))/2` for the size of the turn.
Use `L(a)/M` for the sign given the size. Calculate both before the cell average and the fractional power.
The handling distribution is symmetric. Keep the same gyro readings, coupling confidence, timing and controls.
The tables below use all the paired positions in the field and the five-minute cutoff tests.

| Field group | Pairs | Magnitude | Sign given magnitude | Rolling + magnitude | Rolling + sign |
|---|---:|---|---|---|---|
| Complete under 10 s | 42 | 30.57 · 50.0/71.4/76.2/85.7 | 30.17 · 50.0/71.4/76.2/85.7 | 29.94 · 52.4/73.8/78.6/88.1 | 29.97 · 52.4/73.8/78.6/88.1 |
| Complete 10–59 s | 165 | 105.16 · 44.8/71.5/78.8/87.3 | 102.35 · 49.1/72.1/77.0/87.9 | 94.51 · 49.1/74.5/80.6/87.3 | 94.94 · 49.1/75.2/80.0/87.9 |
| Complete 60–299 s | 552 | 582.05 · 40.8/62.1/76.6/87.5 | 474.07 · 50.2/68.7/75.4/81.5 | 306.21 · 50.2/74.6/82.8/87.5 | 335.91 · 43.7/68.3/80.8/85.7 |
| Complete 300–599 s | 171 | 1497.88 · 31.6/67.3/75.4/90.1 | 1003.20 · 46.2/71.9/81.9/90.6 | 648.11 · 38.0/76.6/87.1/93.6 | 568.09 · 43.3/79.5/86.5/88.3 |
| Complete | 930 | 640.93 · 40.2/65.2/76.8/87.8 | 485.37 · 49.2/70.0/76.9/84.5 | 319.04 · 47.8/74.9/83.0/88.6 | 322.03 · 44.9/71.8/81.6/86.7 |
| Partial under 10 s | 27 | 49.45 · 55.6/70.4/74.1/74.1 | 49.45 · 55.6/70.4/74.1/77.8 | 49.41 · 55.6/70.4/74.1/77.8 | 49.40 · 55.6/70.4/74.1/77.8 |
| Partial 10–59 s | 24 | 52.16 · 54.2/87.5/87.5/87.5 | 52.85 · 54.2/87.5/87.5/87.5 | 45.86 · 66.7/87.5/87.5/87.5 | 45.54 · 66.7/87.5/87.5/87.5 |
| Partial 60–299 s | 79 | 402.51 · 46.8/70.9/79.7/86.1 | 339.84 · 45.6/73.4/82.3/86.1 | 220.76 · 49.4/69.6/81.0/89.9 | 203.79 · 58.2/75.9/82.3/92.4 |
| Partial 300–599 s | 55 | 1462.55 · 18.2/49.1/49.1/60.0 | 1381.73 · 12.7/38.2/60.0/63.6 | 854.67 · 36.4/58.2/74.5/87.3 | 692.80 · 38.2/80.0/90.9/94.5 |
| Partial 600 s or more | 1 | 3072.37 · 0.0/0.0/0.0/0.0 | 2913.48 · 0.0/0.0/0.0/0.0 | 2655.33 · 0.0/0.0/0.0/0.0 | 1260.87 · 100.0/100.0/100.0/100.0 |
| Partial | 186 | 633.86 · 40.3/66.1/70.4/76.3 | 582.58 · 38.2/64.0/74.7/78.0 | 373.85 · 48.4/68.3/78.5/86.6 | 311.24 · 53.2/78.0/84.4/90.3 |
| hold | 15 | 586.23 · 20.0/46.7/60.0/86.7 | 511.43 · 26.7/46.7/60.0/60.0 | 158.66 · 53.3/66.7/86.7/100.0 | 287.35 · 13.3/60.0/73.3/73.3 |
| restart | 16 | 204.75 · 12.5/12.5/62.5/68.8 | 159.70 · 12.5/50.0/68.8/75.0 | 125.69 · 31.2/50.0/68.8/81.2 | 115.51 · 37.5/50.0/75.0/81.2 |

| Gap | Pairs | Magnitude | Sign given magnitude | Rolling + magnitude | Rolling + sign |
|---|---:|---|---|---|---|
| 30 s | 47 | 52.99 · 51.1/83.0/93.6/95.7 | 52.47 · 55.3/80.9/95.7/95.7 | 50.62 · 51.1/83.0/93.6/95.7 | 50.03 · 53.2/83.0/95.7/95.7 |
| 60 s | 43 | 133.33 · 39.5/65.1/81.4/88.4 | 132.88 · 41.9/65.1/81.4/88.4 | 119.73 · 48.8/67.4/83.7/88.4 | 118.67 · 46.5/67.4/83.7/88.4 |
| 120 s | 46 | 334.07 · 26.1/45.7/65.2/76.1 | 358.15 · 28.3/41.3/60.9/69.6 | 275.27 · 34.8/50.0/67.4/73.9 | 280.46 · 34.8/50.0/67.4/71.7 |
| 300 s | 44 | 837.08 · 15.9/40.9/45.5/59.1 | 905.21 · 18.2/38.6/47.7/54.5 | 679.36 · 29.5/40.9/47.7/56.8 | 670.86 · 25.0/45.5/50.0/56.8 |
| 600 s | 40 | 1697.01 · 20.0/42.5/55.0/57.5 | 1713.93 · 22.5/40.0/47.5/57.5 | 1266.67 · 17.5/45.0/57.5/62.5 | 1366.32 · 10.0/37.5/50.0/57.5 |
| 1800 s | 34 | 6767.78 · 17.6/41.2/50.0/52.9 | 5176.02 · 11.8/20.6/32.4/38.2 | 3035.91 · 26.5/38.2/52.9/58.8 | 4320.12 · 17.6/26.5/35.3/44.1 |
| All | 254 | 1411.05 · 29.1/53.9/66.1/72.8 | 1216.64 · 30.7/49.2/62.6/68.9 | 803.03 · 35.4/55.1/68.1/73.6 | 989.80 · 32.3/53.1/65.4/70.5 |

For the 10:55:00 start, magnitude alone gave **32,921 m**. Sign alone gave **476 m**.
The magnitude term reproduced the large error even after averaging the two signs.
At 30 minutes, rolling plus magnitude did better than rolling plus sign.
At five and ten minutes, the full turn likelihood with rolling gave the best mean of these combinations.
In the field, either part added to rolling improved the complete score. The full turn gave another gain there.
For partial forecasts, rolling alone still had the best mean score of these comparisons.
These results support separate checks of the speed evidence and the information in a turn.

## Check trains on the same track

[Boarding recovery](boarding-recovery.md) gave the two westbound trains 99.68% of the service probability by 13:30:37.
It gave only 0.28% to `GW632100`, the train that the rider selected at 13:38:12. The other train, `GW850400`, terminated at Cardiff.
Both were still in memory. The [earlier timing test](common-track.md) changed the service odds.
Here the test follows the motion hypotheses that produced those odds.

1. At 13:29:27 both clocks used an anchor from 13:24:14. The phone measured 11.8 m/s.
   The motion cells that carried the posterior gave 0 m/s on both trains. The position error scale was 14.8 m.
   The effective cell resolution was 12.0 m. [The position update](../firmware/atlas_pro/src/card_passage.h) kept the cells.
   A speed likelihood can change their weights. It needs a moving cell to support the observed speed.
2. At 13:29:50 the phone measured 13.8 m/s. The position error scale was 45.8 m.
   The clock for `GW632100` gave the observation a likelihood of 0.000350. A new path gave 0.000292.
   The clock kept its cells. `GW850400` gave 0.000119. The new path won for this train alone.
3. At 13:30:37 the phone measured 22.3 m/s, 1,217 m along the leg. The forecast for `GW632100` was at 74 m and 0 m/s.
   `GW850400` was at 1,075 m and 18.3 m/s. Their log likelihoods were −8.90 and −3.79.
   The worse fit at the preceding observation gave `GW850400` the advantage here.
4. After the new fix both anchors were at 1,217 m with the same speed. The probability of the disrupted running state
   was 94.4% on `GW632100` and 4.9% on `GW850400`. With this information alone, the two clocks predicted
   8,162 m and 11,620 m along the leg six minutes later. The same position and speed can start very different forecasts.

### Keep the wait and a running interruption separate

The station model keeps one distribution over services, departure phases and progress. Slow motion ranks can represent a long wait.
Previously the weight on these ranks also set the chance of an interruption during the run, after each measurement.
The next update used the new probability to set the ranks on the same grid. The effect of the wait could grow at each update.

The [first station update](../firmware/atlas_pro/src/card_passage.h) at `abfcdad` does three things together:

1. Keep the interruption prior fixed while the motion grid stays in use. Each fix updates the motion cells and the train odds once.
   When a new anchor takes over, transfer the interruption probability from the weighted cells.
2. Use the [platform exposure](../tools/ridebook/position_factor.hpp) `p` from the preceding fix. Let `q` be the interruption prior at the new time.
   For total likelihood `L` and disrupted part `D`, transfer `(1 − p) D + p q L` as the disrupted part.
   The [recovery likelihood](../tools/ridebook/rail_density.hpp) retains `q`. This allows the rider to wait for a train that then runs normally.
3. A phone measurement with a unique location can resolve motion even when the location uncertainty exceeds the cell width.
   At this revision, use a new grid if `w v² > σ²`. Here `v` is measured speed, `σ` includes the receiver uncertainty and speed noise floor,
   and `w` is the effective speed weight after correlation. This comparison selects a representation.
   Every valid speed still has its likelihood. Keep the existing rules for ambiguous locations and later evidence.

The changes apply to automatic station choices. Moving discovery and explicit selections use their existing clocks.
The combined test uses the recorded inputs, with zero extra sensor packets.

### Check the combined change

Compare `5f55ecf` with `abfcdad` at the same times. The control in the next table is the same as the field control above.
The [recorded badge](boarding-recovery.md#trace-the-recorded-decision) had an earlier build. Both replays resolved both rider choices.
Use the later choice of service as a label. It enters the replay at the recorded selection time.

| Test at 13:30:37 | Probability of later selection | Disruption probability on that train | Newport score, 28 partial pairs |
|---|---:|---:|---|
| Before | 0.28% | 94.4% | 794.89 · 53.6/100/100/100 |
| Use phone speed to resolve departure | 97.69% | 95.1% | 2185.2 · 39.3/50/75/100 |
| Also transfer the interruption state only at the next anchor | 97.15% | 76.6% | 1587.0 · 50/67.9/100/100 |
| Also account for the previous platform exposure | **96.88%** | **14.3%** | **638.54 · 71.4/100/100/100** |

At 13:37:32 the selected service retained 97.39%, with 2.61% on the other Cardiff train.
The rider selected the service 40 s later. This is one service label. It can identify a failure.
Use more departures to check the reliability of the reported probabilities.

| Pair and fix age | Count | Before | Station update |
|---|---:|---|---|
| Complete under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.20 · 50.0/71.4/76.2/85.7 |
| Complete 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 104.44 · 49.1/72.1/77.0/87.3 |
| Complete 60–299 s | 552 | 509.41 · 48.4/69.9/75.2/81.0 | 509.41 · 48.4/69.9/75.2/81.0 |
| Complete 300–599 s | 171 | 1084.57 · 46.2/73.7/84.8/91.2 | 1084.57 · 46.2/73.7/84.8/91.2 |
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 521.67 · 48.2/71.1/77.3/84.2 |
| Partial under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.35 · 55.6/70.4/74.1/74.1 |
| Partial 10–59 s | 24 | 53.57 · 50.0/87.5/87.5/87.5 | 53.83 · 50.0/79.2/87.5/87.5 |
| Partial 60–299 s | 79 | 272.28 · 50.6/79.7/82.3/86.1 | 245.19 · 58.2/78.5/82.3/86.1 |
| Partial 300–599 s | 55 | 1201.20 · 25.5/60.0/63.6/63.6 | 1173.57 · 12.7/47.3/54.5/63.6 |
| Partial 600 s or more | 1 | 2929.89 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 |
| Partial | 186 | 500.68 · 43.5/73.1/75.8/78.0 | 480.94 · 43.0/67.7/73.1/77.4 |

The score gain comes from the Newport interval. On the other 158 partial cases the score rose from 448.54 to 453.01 m.
Coverage fell from 41.8/68.4/71.5/74.1% to 38.0/62.0/68.4/73.4%.
The largest loss of coverage occurred 300–599 s after a fix. Use the complete and partial tables separately.

### Check the earlier journeys

On Nice–Shanklin all 861 score rows agreed. See the [earlier table by age](boarding-recovery.md#earlier-journeys).
That replay used five explicit choices. It had 693 complete, 168 partial and zero missing forecasts.
To exercise automatic selection, repeat the [23 starts at slow position clusters](boarding-recovery.md#earlier-journeys)
with IC 641, IC21 667 and Nice–Shanklin. Both versions supplied all 662 forecasts.

| Pair and fix age | Count | Before | Station update |
|---|---:|---|---|
| Complete 10–59 s | 9 | 337.24 · 44.4/55.6/55.6/55.6 | 337.24 · 44.4/55.6/55.6/55.6 |
| Complete 60–299 s | 39 | 2009.39 · 38.5/41.0/41.0/41.0 | 2009.39 · 38.5/41.0/41.0/41.0 |
| Complete 300–599 s | 34 | 6919.32 · 29.4/29.4/32.4/35.3 | 6919.32 · 29.4/29.4/29.4/35.3 |
| Complete | 82 | 3861.68 · 35.4/37.8/39.0/40.2 | 3861.68 · 35.4/37.8/37.8/40.2 |
| Partial under 10 s | 9 | 45.79 · 66.7/66.7/77.8/77.8 | 18.89 · 66.7/88.9/100.0/100.0 |
| Partial 10–59 s | 59 | 307.38 · 13.6/32.2/45.8/49.2 | 313.34 · 28.8/47.5/55.9/61.0 |
| Partial 60–299 s | 267 | 1622.65 · 18.7/35.2/51.3/64.0 | 1468.12 · 41.2/61.4/68.5/70.4 |
| Partial 300–599 s | 245 | 4341.62 · 29.8/38.4/46.9/55.9 | 3896.15 · 55.5/63.7/69.8/76.7 |
| Partial | 580 | 2612.91 · 23.6/36.7/49.3/59.3 | 2353.79 · 46.4/61.4/68.3/72.6 |

| Journey and forecast | Pairs | Before | Station update |
|---|---:|---|---|
| IC 641 complete | 53 | 5791.70 · 0.0/3.8/5.7/7.5 | 5791.71 · 0.0/3.8/3.8/7.5 |
| IC 641 partial | 198 | 3756.74 · 13.6/35.4/54.5/73.2 | 4635.06 · 13.6/34.3/46.5/57.6 |
| IC21 667 partial | 15 | 6042.51 · 0.0/0.0/0.0/0.0 | 5385.56 · 0.0/0.0/0.0/0.0 |
| Nice–Shanklin complete | 29 | 334.40 · 100.0/100.0/100.0/100.0 | 334.40 · 100.0/100.0/100.0/100.0 |
| Nice–Shanklin partial | 367 | 1855.64 · 30.0/39.0/48.5/54.2 | 999.11 · 65.9/78.5/82.8/83.7 |

The large gain on Nice–Shanklin accounts for most of the overall change. IC 641 lost coverage at the three highest levels.
The first three starts on IC 641 account for almost all the score increase there.
At 28 s into the first gap, the reference was 696 m from the nearest loaded route.
At 29 s into the third gap, it was 609 m away. A speed estimate on one of these routes has limited value.
The second start still had a nearby route. Check route selection and progress separately.

### Use the phone course during boarding

The first station change let a speed measurement start a moving grid on a train going the other way.
The final change uses the [reported course](../tools/ridebook/position_factor.hpp) on an automatic station search.
Moving discovery and manual selection keep their existing models. For a forward update from the phone:

1. Integrate the course likelihood with position and speed on each directed segment. Use the existing
   [wrapped Cauchy law](rail-turns.md#test-bearings-that-reach-the-badge) with weight 0.8.
   Multiply the weight by `a = exp(−σ²/2)` for bearing uncertainty `σ` in radians.
   A missing course gives a constant likelihood. Apply the usual time correlation to the joint likelihood once.
2. For a unique projection, use the local tangent at the observation to estimate forward motion.
   Let `d` be the angle between this tangent and the measured course. Multiply the speed resolution weight by
   `(1 + a cos(d))/2`. Use 0.5 for an unknown direction. This changes when the grid can move.
   The service odds still use the one integrated likelihood. A later fix can change both the odds and the grid.
3. For the reversed control, rotate the course in the likelihood by 180°. Keep the same grid rule and the original observations.
   The paired GPS bend test uses separate bearings for its own likelihood. It switches off the absolute course likelihood.

A separate test required a stationary anchor before it used the speed resolution rule.
This reduced the IC 641 partial score to 4,255 m. Its 90% region covered 46.0%.
Across the 580 partial positions the score was 2,283 m and coverage was 34.7/53.6/64.7/72.2%.
With the direction adjustment to the grid alone, the score was 2,190 m and coverage was 46.4/61.4/69.8/75.7%.
The final version also used the course likelihood. Each run supplied all 662 forecasts.

In the next tables **Before** is `5f55ecf`, **Speed** is `abfcdad` and **Final** is `da56591`.
The earlier Nice–Shanklin field replay gave the same 861 forecasts. Each comparison kept the same target times, fix ages and partial status.
All forecasts were available.

**21 December, recorded inputs.** At 13:30:37 the service probability was 96.96% for the train the rider later selected.
At 13:37:32 it was 97.50%. The other Cardiff train ran on the same track. The course had little effect on this choice.
The score at Newport rose by 13 m relative to the speed update. The 28 targets still had full coverage at 80%, 90% and 95%.
Reversing the course likelihood also gave a good score on this one gap.

| Group | Pairs | Before | Speed | Final | Reversed likelihood |
|---|---:|---|---|---|---|
| Complete under 10 s | 42 | 30.20 · 50.0/71.4/76.2/85.7 | 30.20 · 50.0/71.4/76.2/85.7 | 30.20 · 50.0/71.4/76.2/85.7 | 30.20 · 50.0/71.4/76.2/85.7 |
| Complete 10–59 s | 165 | 104.44 · 49.1/72.1/77.0/87.3 | 104.44 · 49.1/72.1/77.0/87.3 | 104.44 · 49.1/72.1/77.0/87.3 | 104.44 · 49.1/72.1/77.0/87.3 |
| Complete 60–299 s | 552 | 509.41 · 48.4/69.9/75.2/81.0 | 509.41 · 48.4/69.9/75.2/81.0 | 509.41 · 48.4/69.9/75.2/81.0 | 509.41 · 48.4/69.9/75.2/81.0 |
| Complete 300–599 s | 171 | 1084.57 · 46.2/73.7/84.8/91.2 | 1084.57 · 46.2/73.7/84.8/91.2 | 1084.57 · 46.2/73.7/84.8/91.2 | 1084.57 · 46.2/73.7/84.8/91.2 |
| Partial under 10 s | 27 | 49.41 · 55.6/70.4/74.1/77.8 | 49.35 · 55.6/70.4/74.1/74.1 | 49.35 · 55.6/70.4/74.1/74.1 | 49.35 · 55.6/70.4/74.1/74.1 |
| Partial 10–59 s | 24 | 53.57 · 50.0/87.5/87.5/87.5 | 53.83 · 50.0/79.2/87.5/87.5 | 51.43 · 50.0/79.2/87.5/91.7 | 55.32 · 50.0/79.2/87.5/87.5 |
| Partial 60–299 s | 79 | 272.28 · 50.6/79.7/82.3/86.1 | 245.19 · 58.2/78.5/82.3/86.1 | 246.54 · 58.2/78.5/82.3/86.1 | 243.83 · 58.2/78.5/82.3/86.1 |
| Partial 300–599 s | 55 | 1201.20 · 25.5/60.0/63.6/63.6 | 1173.57 · 12.7/47.3/54.5/63.6 | 1178.13 · 12.7/47.3/54.5/63.6 | 1170.67 · 12.7/47.3/54.5/63.6 |
| Partial 600 s or more | 1 | 2929.89 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 | 2913.40 · 0.0/0.0/0.0/0.0 |
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 521.67 · 48.2/71.1/77.3/84.2 | 521.67 · 48.2/71.1/77.3/84.2 | 521.67 · 48.2/71.1/77.3/84.2 |
| Partial | 186 | 500.68 · 43.5/73.1/75.8/78.0 | 480.94 · 43.0/67.7/73.1/77.4 | 482.55 · 43.0/67.7/73.1/78.0 | 479.69 · 43.0/67.7/73.1/77.4 |
| Newport | 28 | 794.89 · 53.6/100.0/100.0/100.0 | 638.54 · 71.4/100.0/100.0/100.0 | 651.31 · 71.4/100.0/100.0/100.0 | 629.02 · 71.4/100.0/100.0/100.0 |
| Other partial | 158 | 448.54 · 41.8/68.4/71.5/74.1 | 453.01 · 38.0/62.0/68.4/73.4 | 452.64 · 38.0/62.0/68.4/74.1 | 453.23 · 38.0/62.0/68.4/73.4 |

**Earlier automatic starts.** Across 23 starts the course and grid changes improved the score and all four coverage levels on partial forecasts.
The reversed likelihood lost most of that gain. On complete forecasts the mean score stayed the same to two decimal places.
One fewer position fell inside the 90% region.

| Group | Pairs | Before | Speed | Final | Reversed likelihood |
|---|---:|---|---|---|---|
| Complete 10–59 s | 9 | 337.24 · 44.4/55.6/55.6/55.6 | 337.24 · 44.4/55.6/55.6/55.6 | 337.24 · 44.4/55.6/55.6/55.6 | 337.24 · 44.4/55.6/55.6/55.6 |
| Complete 60–299 s | 39 | 2009.39 · 38.5/41.0/41.0/41.0 | 2009.39 · 38.5/41.0/41.0/41.0 | 2009.39 · 38.5/41.0/41.0/41.0 | 2009.39 · 38.5/41.0/41.0/41.0 |
| Complete 300–599 s | 34 | 6919.32 · 29.4/29.4/32.4/35.3 | 6919.32 · 29.4/29.4/29.4/35.3 | 6919.32 · 29.4/29.4/29.4/35.3 | 6919.32 · 29.4/29.4/29.4/35.3 |
| Partial under 10 s | 9 | 45.79 · 66.7/66.7/77.8/77.8 | 18.89 · 66.7/88.9/100.0/100.0 | 25.10 · 66.7/88.9/88.9/88.9 | 25.95 · 66.7/88.9/88.9/88.9 |
| Partial 10–59 s | 59 | 307.38 · 13.6/32.2/45.8/49.2 | 313.34 · 28.8/47.5/55.9/61.0 | 268.08 · 33.9/52.5/64.4/66.1 | 300.10 · 22.0/40.7/55.9/61.0 |
| Partial 60–299 s | 267 | 1622.65 · 18.7/35.2/51.3/64.0 | 1468.12 · 41.2/61.4/68.5/70.4 | 1240.53 · 44.6/64.8/75.7/80.5 | 1447.83 · 35.2/55.4/71.2/76.0 |
| Partial 300–599 s | 245 | 4341.62 · 29.8/38.4/46.9/55.9 | 3896.15 · 55.5/63.7/69.8/76.7 | 3609.07 · 56.7/64.9/72.2/82.4 | 4360.09 · 47.3/55.5/62.0/78.0 |
| Complete | 82 | 3861.68 · 35.4/37.8/39.0/40.2 | 3861.68 · 35.4/37.8/37.8/40.2 | 3861.68 · 35.4/37.8/37.8/40.2 | 3861.68 · 35.4/37.8/37.8/40.2 |
| Partial | 580 | 2612.91 · 23.6/36.7/49.3/59.3 | 2353.79 · 46.4/61.4/68.3/72.6 | 2123.25 · 49.0/64.0/73.3/80.0 | 2539.19 · 39.5/54.5/66.0/75.5 |

| Group | Pairs | Before | Speed | Final | Reversed likelihood |
|---|---:|---|---|---|---|
| IC 641 complete | 53 | 5791.70 · 0.0/3.8/5.7/7.5 | 5791.71 · 0.0/3.8/3.8/7.5 | 5791.71 · 0.0/3.8/3.8/7.5 | 5791.71 · 0.0/3.8/3.8/7.5 |
| IC 641 partial | 198 | 3756.74 · 13.6/35.4/54.5/73.2 | 4635.06 · 13.6/34.3/46.5/57.6 | 4092.14 · 13.6/34.3/54.0/72.2 | 4172.99 · 13.6/34.3/51.5/66.7 |
| IC21 667 partial | 15 | 6042.51 · 0.0/0.0/0.0/0.0 | 5385.56 · 0.0/0.0/0.0/0.0 | 3816.39 · 100.0/100.0/100.0/100.0 | 6495.82 · 0.0/0.0/0.0/0.0 |
| Nice–Shanklin complete | 29 | 334.40 · 100.0/100.0/100.0/100.0 | 334.40 · 100.0/100.0/100.0/100.0 | 334.40 · 100.0/100.0/100.0/100.0 | 334.40 · 100.0/100.0/100.0/100.0 |
| Nice–Shanklin partial | 367 | 1855.64 · 30.0/39.0/48.5/54.2 | 999.11 · 65.9/78.5/82.8/83.7 | 991.82 · 65.9/78.5/82.6/83.4 | 1496.03 · 55.0/67.6/76.6/83.4 |

The first and third IC 641 starts returned close to their original scores. The remaining loss came from the second start,
13 December at 16:23:39 UTC. It had 33 partial targets. At 576 s the phone was 7.8 m from a loaded route.
The measured speed was 6.7 m/s. The along-track rank was 0.108. Most of the probability was ahead of the train.
The score for this target rose from 5,429 to 8,337 m. A correct choice of direction still needs an accurate speed forecast.
Treat the 15 IC21 667 positions as one gap. Its 100% coverage at every level also indicates a calibration problem.

**Final station model with prompt motion.** Repeat the joint test with the final code. The complete results and the two stops
agreed with the earlier motion table to the precision shown. The neutral control matched all positions.
The changes in the partial group confirm the advantage of rolling motion alone there.

| Group | Pairs | Control | Rolling | Turns | Both | Rolling + reversed turns |
|---|---:|---|---|---|---|---|
| Partial under 10 s | 27 | 49.35 · 55.6/70.4/74.1/74.1 | 49.27 · 55.6/70.4/74.1/74.1 | 49.49 · 55.6/70.4/74.1/74.1 | 49.43 · 55.6/70.4/74.1/74.1 | 49.16 · 55.6/70.4/74.1/74.1 |
| Partial 10–59 s | 24 | 51.43 · 50.0/79.2/87.5/91.7 | 41.21 · 66.7/87.5/87.5/91.7 | 50.07 · 58.3/79.2/87.5/91.7 | 40.72 · 66.7/87.5/87.5/91.7 | 41.42 · 66.7/87.5/87.5/91.7 |
| Partial 60–299 s | 79 | 246.54 · 58.2/78.5/82.3/86.1 | 171.11 · 63.3/70.9/83.5/92.4 | 230.00 · 57.0/73.4/81.0/86.1 | 177.55 · 55.7/70.9/79.7/91.1 | 189.88 · 54.4/70.9/83.5/91.1 |
| Partial 300–599 s | 55 | 1178.13 · 12.7/47.3/54.5/63.6 | 617.55 · 10.9/72.7/89.1/96.4 | 1188.46 · 20.0/41.8/52.7/61.8 | 805.54 · 16.4/58.2/70.9/83.6 | 770.44 · 9.1/56.4/76.4/94.5 |
| Partial 600 s or more | 1 | 2913.40 · 0.0/0.0/0.0/0.0 | 788.47 · 100.0/100.0/100.0/100.0 | 3072.22 · 0.0/0.0/0.0/0.0 | 2424.48 · 0.0/0.0/0.0/100.0 | 2443.10 · 0.0/0.0/0.0/100.0 |
| Complete | 930 | 521.67 · 48.2/71.1/77.3/84.2 | 364.53 · 41.8/69.9/83.2/87.6 | 572.14 · 42.3/64.7/76.7/86.2 | 287.64 · 48.4/74.7/82.5/87.8 | 405.87 · 41.4/70.5/81.4/88.6 |
| Partial | 186 | 482.55 · 43.0/67.7/73.1/78.0 | 271.99 · 47.3/73.7/84.4/90.9 | 479.28 · 45.7/64.0/72.0/77.4 | 339.07 · 45.2/68.8/76.9/86.6 | 334.08 · 42.5/68.3/80.1/89.8 |
| Newport | 28 | 651.31 · 71.4/100.0/100.0/100.0 | 370.19 · 71.4/100.0/100.0/100.0 | 570.35 · 57.1/100.0/100.0/100.0 | 398.25 · 57.1/100.0/100.0/100.0 | 426.89 · 60.7/100.0/100.0/100.0 |
| Other partial | 158 | 452.64 · 38.0/62.0/68.4/74.1 | 254.59 · 43.0/69.0/81.6/89.2 | 463.14 · 43.7/57.6/67.1/73.4 | 328.59 · 43.0/63.3/72.8/84.2 | 317.63 · 39.2/62.7/76.6/88.0 |

The new station calculation runs in the badge code and the host. The next complete journey should include a long change of train,
followed by a departure on a track shared by several services. Keep the rider selection time for a separate service probability check.

## Repeat the comparison

Use revision `5f55ecf` for the initial motion and delivery tables. This revision added the schedule commands to the `2bcb267` estimator.
For the station comparison, build the host at each of the three revisions. Run the [same automatic starts](boarding-recovery.md#repeat-the-tests).
Compare the `all` rows across builds. The `prior-boarding` rows reproduce the earlier installed model.
Repeat the paired motion run at `da56591` for the final table.
Use the [host setup](fusion-lab.md#prepare-a-private-work-directory) and the [installed card generation](rail-trial-1221.md#add-imu-data-to-the-recorded-inputs).
Set `PHONE` to the continuous recording and `RIDE` to the checked boot. Keep motion data and replay files private.

```sh
umask 077
day=2026-12-21T
windows=(--window ${day}08:07:00Z ${day}08:35:55Z --window ${day}09:22:00Z ${day}13:01:00Z
         --window ${day}13:28:00Z ${day}14:26:00Z)
holds=(--hold ${day}11:24:46Z ${day}11:27:10Z --hold ${day}12:19:55Z ${day}12:21:13Z)
python3 tests/fusion_lab.py prepare "$RIDE" "$WORK/checked.ride" --phone "$PHONE" \
  --sync-receipts "${windows[@]}" > "$WORK/refs"
compare() {
  name=$1; arms=$2; shift 2
  python3 tests/fusion_lab.py motion "$RIDE" "$PHONE" --sync-receipts "${windows[@]}" "$@" > "$WORK/$name.in"
  LILY_FIELD_ROLLING="$WORK/$name.in" replay --field-replay "$WORK/checked.ride" "$arms" \
    < "$WORK/refs" > "$WORK/$name.out"
  python3 tests/fusion_lab.py report "$WORK/$name.out" "${holds[@]}"
}
controls=rolling,inverse,motion-neutral
compare paired "$controls,turns,reverse-turns,rolling+turns,rolling+reverse-turns" --joint
compare batched "$controls" --rolling --batch-s 12
compare contacts "$controls" --rolling --batch-s 12 --contacts
compare minute rolling --rolling --batch-s 12 --timer-s 60
compare five rolling --rolling --batch-s 12 --timer-s 300
compare change rolling --rolling --batch-s 12 --on-change
compare recent rolling --rolling --batch-s 12 --on-change --backlog-s 30
compare either rolling --rolling --batch-s 12 --on-change --timer-s 300
legs=(--leg ${day}09:22:00Z ${day}13:01:00Z @pin --leg ${day}13:28:00Z ${day}14:26:00Z @pin)
python3 tests/assist_timing.py extract "$PHONE" "${legs[@]}" --choices "$RIDE" --reference "$RIDE" \
  --joint --motion-quality --gap-stride 300 > "$WORK/gaps.in"
replay --blackouts < "$WORK/gaps.in" > "$WORK/gaps.out"
python3 tests/blackouts.py trial "$WORK/gaps.out"
```

For a new Sidecar recording with **Train motion · batched**, use `--rolling` alone to keep its actual callback times.
For the combined test, select **Whole recording · 25 Hz**. Use continuous GPS for independent reference observations in either case.
