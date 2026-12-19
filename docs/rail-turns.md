<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measure railway turns with a phone

Use this experiment to test whether a series of bends can locate a train during a GPS gap.
The [phone](../android/rail-sidecar/README.md#record-with-assist) records the measurements.
The host replay uses the badge estimator and the Europe SD edition. Live Assist keeps its usual packets.

## Record a trial

1. Install Rail Sidecar 1.17 or later. Start Assist. Tap **Record with Assist**.
2. Select **Continuous GPS** and **Network location**.
3. Under **Phone motion**, select **Whole recording · 25 Hz**. Tap **Record**.
4. Lock the screen for a minute. Check that the motion count increased.
5. Put the phone on a stable surface for part of the ride. Use the phone normally for another part.
   A mark at each change helps with analysis. The phone can face any direction.
6. Tap **Stop & save**. Export the file. Keep the corresponding badge recording and the timetable edition.

Allow for higher battery use. This mode keeps the phone processor awake and requests continuous GPS.
Use ordinary Assist for daily travel. Select **Requests only** and **During Assist searches**
for short motion recordings with the usual GPS budget.

## Turn the sensor samples into an observation

The private file keeps the three axes, sensor status, measurement time and callback time for each sample.
[The reader](../tools/ridebook/phone_sensors.py) interpolates the gravity vector at each gyroscope measurement.
It integrates angular velocity about the vertical. A positive angle means a turn to the right.
The phone can lie upside down. A change of viewing angle can still look like a real bend.

Each interval lasts up to three seconds. The reader also measures rotation about horizontal axes,
acceleration after gravity removal, and the longest gyroscope and gravity gaps.
A full interval without one of the two required sensors starts a new integral.
The reader processes about a minute of raw samples at a time. Adjacent blocks share one integration endpoint.
The last interval of a block can be shorter. Two opposite bends inside one interval can cancel.
Keep the raw file to test other interval lengths.

Use the first GPS time outside the reference set to relate the elapsed clock to UTC.
Apply each interval only after the callbacks for both endpoints and all other contributing samples.
The measurement time and delivery time stay separate.

## Predict a signed turn

[CardTurn](../firmware/atlas_pro/src/card_turn.h) reads the two resident route alternatives when both are available.
For each departure phase, query the existing motion cells at the start and end of the observation.
Pair the same cell and fraction at both times. This keeps a broad, stationary platform distribution stationary.
Independent draws from the two positions would invent a journey across the platform.

[TurnModel](../tools/ridebook/rail_turn.hpp) uses a 24 m chord along the railway to estimate the carriage axis.
Sample the axis every 12 m or less, up to 64 steps. Add the signed angles between adjacent axes.
A reversal at a terminal keeps the carriage axis. Small steps preserve the sign through north and around loops.
A missing chord or backward displacement on a directed path gives a neutral factor for that sample.

Use three quadrature points per motion cell. Let `y` be the measured right turn and `r` the predicted right turn.
Angles are in degrees. Use seconds for time and m/s² for acceleration. The initial trial settings are:

```text
activity = (tilt / 6)² + (longest gap / 0.2)² + (acceleration RMS / 1.5)²
coupling = 0.85 / (1 + activity)
sigma²   = 2.5² + 0.35² × duration + (0.15 × duration)²
T(x,s)   = 1 / (s × (1 + (x/s)² / 3)²)
ratio    = 1 − coupling + coupling × T(y − r, sigma) / T(y, 35)
power    = 0.5 × (1 − exp(−duration / 6))
```

The two Student distributions describe phone handling and travel with the carriage.
A missing accelerometer adds one to activity. Tilt, vibration and short gaps reduce the influence of a turn.
Raise the cell average of the ratio to the given power. This limits the influence of adjacent observations with shared errors.
Use the [same update as the position factors](../tools/ridebook/position_factor.hpp) for cell, phase and route odds.
The GPS anchor and station records stay intact. The raw samples remain available for tuning.

## Compare four replays

Follow the [replay setup](assist-timing.md#reproduce-the-test). Use a continuous recording.
Supply UTC endpoints for each train interval. Exclude transfers and walks.
Use this extraction command in the setup:

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" "$TRAIN" \
    --motion --budget 60 --reference "$RIDE" > "$WORK/input"
```

For a recorded selection, use `@pin` as the train and supply `--choices FILE`.
Use `--reference` for an independent badge receiver. A phone-only test can omit that option.
Repeat with first-search offsets of 180, 300, 420 and 540 seconds. Pass the result files together to `report`.

| Run | Input in addition to the same seed, service and GPS search results |
| --- | --- |
| `gps` | GPS only |
| `searches` | Turn intervals fully inside a 15-second search |
| `whole` | All available turn intervals after the seed |
| `mirrored` | The same intervals with the turn sign reversed |

The last run tests whether the direction of each bend matters. It preserves still periods, vibration and hand movement magnitude.
The fixed search times isolate the effect of motion. The test simulates availability on the phone clock.
Actual Bluetooth latency, live request choices and energy use require a field test.

Read the count of applied intervals. Check `no_path` for missing trajectories and `grid_change` for a new position anchor.
The latter can change the meaning of a cell during an interval. Check `overlap` for repeats and `invalid` for bad measurements.
The replay keeps these counts separate from missing and partial position forecasts.

Compare the [full distribution energy score and calibration](offline-flight.md#score-the-position-distribution)
at identical withheld times. Include receiver uncertainty. Check coverage at 50, 80, 90 and 95 percent by fix age.
Separate the phone and badge references. Nearby phone fixes can share errors.
Check both stable and hand-held periods. Reserve complete journeys for validation before using motion in live positioning.

## Test the delivery order

Add `--order-test` to the motion extraction command. The first four comparisons stay the same.
The extra runs hold turns that arrive during a search until the search ends.
Apply turns that end before or at the GPS measurement, then the GPS report, then the remaining turns.
A search with an empty reply releases its turns at the same deadline. Count any interval that crosses a new position grid.

| Run | Evidence and delivery |
| --- | --- |
| `s-batch` | Only turns inside the 15-second search, in a batch |
| `batch` | All turns, with a batch during each search |
| `b-mirror` | Same as `batch`, with the sign reversed |
| `b-weak` | Same as `batch`, with one tenth of the likelihood power |
| `neutral` | Immediate delivery of all turns, with constant likelihood |

A GPS measurement can arrive after a later turn has changed the probabilities of the old motion cells.
In that case the badge can apply the GPS likelihood to those cells. With ordered delivery, the GPS fix can first
supply a new position grid. The turns after the fix then act on the new grid.

### Use GPS bearings for an earlier journey

Use `--course-proxy` in place of `--motion` for a continuous GPS file.
[The reader](../tests/course_proxy.py) reserves the first second of every 15-second block for position checks.
It uses seconds 1 and 4, 6 and 9, and 11 and 14 for disjoint pairs of bearings.
Other seconds supply GPS inputs. Each pair gives a signed heading change with the combined bearing uncertainty.
The turn becomes available after both callbacks. Add `--handling FILE` to superimpose three-second rotations,
tilt, vibration and sample gaps from a separate stationary phone recording. The short recording repeats in order.

GPS bearings and adjacent positions share receiver errors. A pair also needs reception at both ends.
This test checks geometry and delivery order. Measure tunnel performance with actual phone motion.
See the [other replay tests](fusion-lab.md) for controlled gaps and the recorded delivery history.

### GPS course results, 19 December 2026

Repeat the same journeys with first searches at 60, 180, 300, 420 and 540 seconds.
The figures include the five schedules. They share reference positions.
The neutral comparison gave identical score rows at all 18,800 test times. Every run gave a forecast.
The table shows mean energy score and coverage at 50, 80, 90 and 95 percent.

| Journey and reference | Run | Mean score (m) | Coverage (%) |
| --- | --- | ---: | --- |
| Nice–Shanklin, phone, 12,040 complete | GPS | 1,238 | 37.3 / 63.9 / 75.9 / 81.2 |
| | searches | 1,321 | 25.9 / 45.2 / 54.3 / 59.0 |
| | s-batch | 1,241 | 37.3 / 63.5 / 75.6 / 81.7 |
| | whole | 1,266 | 23.1 / 44.3 / 54.8 / 62.2 |
| | batch | 1,125 | 29.4 / 55.7 / 69.0 / 78.9 |
| | b-mirror | 1,665 | 21.5 / 41.5 / 55.4 / 66.9 |
| | b-weak | 1,222 | 35.7 / 62.0 / 75.4 / 82.9 |
| Nice–Shanklin, phone, 1,780 partial | GPS | 3,709 | 44.4 / 63.0 / 66.2 / 71.4 |
| | batch | 3,604 | 44.9 / 64.8 / 69.4 / 74.1 |
| IC 641, phone, 3,545 complete | GPS | 1,459 | 38.2 / 62.2 / 73.6 / 79.2 |
| | batch | 1,452 | 37.3 / 61.4 / 72.8 / 79.4 |
| | b-mirror | 1,588 | 36.2 / 58.7 / 69.3 / 77.2 |
| IC 641, badge, 1,435 complete | GPS | 520 | 43.4 / 70.4 / 79.1 / 83.7 |
| | batch | 564 | 42.4 / 67.4 / 78.3 / 82.0 |
| | b-mirror | 652 | 41.6 / 68.2 / 77.1 / 84.0 |

On Nice–Shanklin, the largest calibration loss came from older fixes.
At ages 300–599 seconds, the 5,148 complete pairs gave 1,845 m with GPS and 1,644 m with `batch`.
Coverage fell from 31.7 / 58.2 / 71.3 / 76.4 to 21.7 / 46.8 / 59.7 / 70.1%.
The sign of a bend carries information. Repeated turns can also concentrate too much probability on one trajectory.

Use the 60-second start for a separate handling test. Add rotations from the indoor recording of 18–19 December.
On 2,472 complete Nice–Shanklin pairs, `batch` gave 1,121 m with course alone and 1,120 m with added movement.
Coverage changed from 32.4 / 55.1 / 66.8 / 77.7 to 33.4 / 57.0 / 69.4 / 79.9%.
The short indoor sample represents one handling pattern. Keep live turn weighting off until a train trial tests measured rotation.
Compare batched delivery first.

## Implementation checks, 19 December 2026

The signed Android build recorded all three sensors under screen lock in an emulator.
A separate build with simulated Assist requests checked that a whole-journey recording continued across a GPS search.
Both GPS modes preserved the start and end of the sensor stream.

The host test used 66 minutes of earlier phone GPS data on a real railway with synthetic rotation.
All four runs had seven searches and three GPS replies with positions. The whole run applied 1,320 turn intervals.
The search run applied 28 intervals. The GPS baseline matched the existing replay at all 135 reference times.
With zero rotation, the two full motion runs gave identical forecasts. Reversing nonzero rotation changed the forecasts.
These checks cover timing, sign and data flow. Accuracy and calibration require a train recording with measured rotation.
