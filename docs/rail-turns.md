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

## Implementation checks, 19 December 2026

The signed Android build recorded all three sensors under screen lock in an emulator.
A separate build with simulated Assist requests checked that a whole-journey recording continued across a GPS search.
Both GPS modes preserved the start and end of the sensor stream.

The host test used 66 minutes of earlier phone GPS data on a real railway with synthetic rotation.
All four runs had seven searches and three GPS replies with positions. The whole run applied 1,320 turn intervals.
The search run applied 28 intervals. The GPS baseline matched the existing replay at all 135 reference times.
With zero rotation, the two full motion runs gave identical forecasts. Reversing nonzero rotation changed the forecasts.
These checks cover timing, sign and data flow. Accuracy and calibration require a train recording with measured rotation.
