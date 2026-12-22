<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measure railway turns with a phone

Use this experiment to test whether a series of bends can locate a train during a GPS gap.
The [phone](../android/rail-sidecar/README.md#record-with-assist) records the measurements.
The host replay uses the badge estimator and the Europe SD edition. Live Assist keeps its usual packets.
See the [21 December field results](rail-trial-1221.md) for measured turns, train stops and position scores.

## Record a trial

The [paired replay](rolling-replay.md#check-long-gps-outages) uses the recorded gyro and accelerometer on the same intervals.
It includes a 30-minute test with the train stopped between calls.

1. Install Rail Sidecar 1.18 or later. Start Assist. Tap **Record with Assist**.
2. Select **Continuous GPS** and **Network location**.
3. Under **Phone motion**, select **Whole recording · 25 Hz**. Tap **Record**.
4. Lock the screen for one minute. Check that **Gyro + gravity** increased by about one minute.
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

The phone shows the duration of overlapping gyroscope and gravity measurements.
The timer uses sensor time. It excludes gaps of three seconds or more on either stream.
The recording notification identifies a paused or unavailable stream.
The live timer is a capture check. Replay also checks that each gyroscope sample has gravity measurements on both sides.

For an interrupted capture, use the exported file with the same replay commands.
The motion and GPS simulations use the complete gzip checkpoints and report an incomplete tail on standard error.
A failed checksum stops the simulation.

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

## Test bearings that reach the badge

The continuous phone file contains many more bearings than the badge receives.
Both receivers already give speed and course. The badge uses direction to find trains.
These tests change only the evidence for progress on a timed path.

Use the [recorded replay setup](fusion-lab.md#replay-the-evidence-that-reached-the-badge).
Repeat `--window` for the same train intervals used to prepare the references.

```sh
python3 tests/fusion_lab.py vectors "$RIDE" --window "$FROM" "$UNTIL"
replay --recorded-vectors "$WORK/checked.ride" < "$WORK/refs" > "$WORK/vectors"
python3 tests/fusion_lab.py report "$WORK/vectors"
```

For the inventory, count distinct epochs by receiver, boot, train interval and change of mode.
Sort by measurement time. Count a vector when it has a bearing and a positive speed.
Count gaps between adjacent vectors. Two gaps can share a vector.

| Journey | Receiver | Fixes | Vectors | Gaps ≤5 s | >5 to 15 s | >15 s |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Nice–Shanklin, five train intervals | Phone | 102 | 94 | 14 | 9 | 67 |
| Nice–Shanklin, same intervals | Badge | 0 | 0 | 0 | 0 | 0 |
| IC21 | Badge | 542 | 470 | 446 | 14 | 6 |
| IC 641 | Badge | 287 | 273 | 255 | 5 | 9 |

Test two uses of the same velocities separately. Keep the existing GPS positions and scalar speeds in each test.

* **Course.** Use the [direction law](../tools/ridebook/position_factor.hpp) conditional on measured speed.
  Use a wrapped Cauchy distribution mixed with uniform noise. Its concentration is
  `0.8 × speed / hypot(speed, 4 m/s)`. The concentration approaches zero at rest.
  Integrate the likelihood ratio with position on each directed rail segment, including for delayed fixes.
  Apply the existing GPS correlation weight once. Use a mixture weight of 0.35, then 0.8 for `strong`.
  Reverse the expected direction for `opposite`.
* **Bends.** Form [disjoint pairs](../tests/velocity_course.h) of advancing measurements on each receiver.
  Compare their signed change with the change in track direction on the same trajectory.
  Use a 24 m chord at each end. A reversal changes velocity direction by 180 degrees.
  Apply the bend just before the second GPS position, while the first grid is still available.
  Use the product of the two concentrations times `exp(−gap / 30 s)`. Use mixture weight 0.8
  and likelihood power `1 − exp(−gap / 6 s)`. The `mirror` trial swaps left and right.
  The `neutral` trial processes the pairs with a constant likelihood.
  Count a pair as applied when the grid permits the comparison. A long gap can give almost zero influence.

The recorded replay keeps the original delivery sequence, including late arrivals.
Use the [same withheld references and receiver uncertainty](fusion-lab.md#nice-to-shanklin-1617-december-2026).
Each row shows mean energy score and coverage at 50, 80, 90 and 95 percent.
There were 729 complete and 132 partial forecasts. Every reference time had a forecast.

| Nice–Shanklin | Complete (m) | Coverage (%) | Partial (m) | Coverage (%) |
| --- | ---: | --- | ---: | --- |
| Field | 854.48 | 40.9 / 63.6 / 73.8 / 81.6 | 3,515.55 | 23.5 / 34.8 / 40.9 / 42.4 |
| Course | 857.85 | 40.7 / 63.2 / 73.8 / 81.5 | 3,498.92 | 23.5 / 34.8 / 40.9 / 42.4 |
| Strong | 860.22 | 40.7 / 63.2 / 73.7 / 81.3 | 3,494.95 | 23.5 / 34.8 / 40.9 / 42.4 |
| Opposite | 853.91 | 40.6 / 63.6 / 73.8 / 81.5 | 3,515.57 | 23.5 / 34.8 / 40.9 / 42.4 |
| Bends | 854.60 | 40.9 / 63.6 / 73.8 / 81.6 | 3,514.91 | 23.5 / 34.8 / 40.9 / 42.4 |
| Mirror | 854.37 | 40.9 / 63.6 / 73.8 / 81.6 | 3,514.91 | 23.5 / 34.8 / 40.9 / 42.4 |

| Forecast and fix age | Pairs | Field → bends (m) | Field and bends coverage (%) |
| --- | ---: | --- | --- |
| Complete, <10 s | 8 | 35.43 → 35.44 | 37.5 / 62.5 / 87.5 / 100 |
| Complete, 10–59 s | 113 | 99.99 → 100.02 | 46.0 / 73.5 / 84.1 / 91.2 |
| Complete, 60–299 s | 361 | 585.75 → 585.85 | 41.3 / 62.1 / 72.0 / 81.4 |
| Complete, 300–599 s | 188 | 1,453.82 → 1,454.02 | 46.3 / 62.8 / 70.2 / 77.1 |
| Complete, ≥600 s | 59 | 2,145.04 → 2,145.29 | 11.9 / 57.6 / 74.6 / 76.3 |
| Partial, 10–59 s | 8 | 79.59 → 79.50 | 75 / 87.5 / 100 / 100 |
| Partial, 60–299 s | 46 | 1,569.78 → 1,569.33 | 26.1 / 37.0 / 41.3 / 41.3 |
| Partial, 300–599 s | 65 | 5,292.93 → 5,291.97 | 18.5 / 30.8 / 30.8 / 32.3 |
| Partial, ≥600 s | 13 | 3,628.08 → 3,628.08 | 7.7 / 15.4 / 53.8 / 61.5 |

The first neutral run changed 248 complete and 15 partial score rows.
A turn could advance the trip revision and close the radio history before the delayed GPS fix arrived.
The replay now inserts the turn at its measurement time and reapplies later radio observations.
An identity likelihood leaves the observation clock intact.
After this change the neutral control reproduced all 861 field score rows.
The report checks this condition on every such replay.

### Separate the receivers

Use the [timing replay](assist-timing.md#reproduce-the-test) with `--gps-vectors badge`.
Supply each badge recording with `--reference`. In this mode the local fixes are inputs.
The phone supplies withheld positions. For a service label, the first usable search can shorten the test interval.
Use `--gps-vectors phone --budget 60` for scheduled phone inputs instead.
Repeat with the other four initial search offsets. These runs share the same journeys.

The badge-only tests used 541 inputs for IC21 and 287 for IC 641.
RE80 and C3 lacked a local seed. All forecasts on the two seeded legs were complete.
The table shows mean energy scores in metres. Coverage at all four levels stayed the same for field and bends.

| Service, fix age | Pairs | Field | Course | Bends | Mirror | Field and bends coverage (%) |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| IC21, all | 135 | 232.40 | 225.98 | 229.82 | 228.77 | 68.1 / 77.0 / 83.7 / 88.1 |
| IC21, <10 s | 106 | 28.26 | 28.46 | 28.27 | 28.29 | 67.0 / 78.3 / 82.1 / 84.9 |
| IC21, 300–599 s | 16 | 691.77 | 639.88 | 670.06 | 661.19 | 100 / 100 / 100 / 100 |
| IC 641, all | 707 | 10,864.55 | 10,865.52 | 10,864.56 | 10,864.51 | 12.9 / 35.1 / 48.7 / 53.9 |
| IC 641, <10 s | 58 | 48.67 | 48.66 | 48.66 | 48.67 | 43.1 / 63.8 / 72.4 / 86.2 |
| IC 641, ≥600 s | 573 | 13,307.57 | 13,308.77 | 13,307.59 | 13,307.53 | 9.1 / 32.3 / 45.7 / 49.4 |

The scheduled phone tests gave field and bend scores within 0.01 m on each journey.
A successful search supplied one position. Successive searches were about ten minutes apart.
The mirror control also scored better than bends on IC21.
Keep the extra direction weight at zero in live use. Test rotations recorded inside reception gaps on a new journey.

## Simulate GPS loss with a synthetic gyroscope

Use the [host setup](fusion-lab.md#prepare-a-private-work-directory). Keep the service fixed for all comparisons.
Use the same train intervals and references as for the delivery test. Supply `--choices` for `@pin` services.

```sh
python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" "$TRAIN" \
    --gap-stride 300 --course-proxy --gyro-seed 1219 > "$WORK/synthetic"
replay --blackouts < "$WORK/synthetic" > "$WORK/turn-gaps"
python3 tests/blackouts.py trial "$WORK/turn-gaps"
```

The [gap replay](../tests/blackout_replay.h) uses up to three recent GPS observations.
After the cutoff it receives only signed changes of course, sensor quality and timestamps.
Use the disjoint GPS pairs above. The seed adds a constant bias with standard deviation 0.15°/s
and independent integrated noise of 0.35° per square root second. Each draw belongs to the recording.
Overlapping tests get identical observations. Add `--handling FILE` for measured phone movement.
For real motion, replace the course and noise options with `--motion`.

The first interval must start at or after the cutoff. Use only callbacks delivered by each forecast horizon.
The report checks the reference times, paired inputs and neutral control.
`turn` uses the initial likelihood power. `weak` uses one tenth of that power.
The mirror controls reverse the turns. The neutral control traverses the same motion grids with unit likelihood.
Scores include all reference times, including gaps in the simulated sensor stream.
This test needs GPS reception at the two endpoints of a synthetic turn.
A train trial with actual phone motion can check conditions inside tunnels.

### Let the train change pace

A series of turns can select one narrow group of possible speeds. A train can then stop or change speed.
With a fixed motion rank, an early bend can constrain the speed half an hour later.
Compare the following options in the same [gap replay](../tests/blackout_replay.h):

* `fade`: divide each new turn's power by `1 + (age / 300)²`. Age is the time in seconds from the cutoff to the turn endpoint.
  This reduces the influence of a new comparison as uncertainty about the route position grows.
* `mix`: allow probability to flow between adjacent motion cells over time.
  Use the distribution after the GPS inputs as the equilibrium in each departure phase.
  Apply the [implicit diffusion step](../tools/ridebook/rail_kinematics.hpp) at each delivery and forecast time.
  Use elapsed seconds divided by 300 as the step size.
  This lets an earlier turn gradually lose influence on speed. It keeps the evidence for the route and departure phase.
* `mix-fade`: apply both changes. `mix-neutral` checks the same transitions with unit likelihood.
  Each mirror trial changes only the sign of the measured rotation.

This test isolates turns after a fixed observation history. A live implementation must also account for later radio observations,
new GPS anchors and late deliveries. Keep the two 300 s parameters separate for calibration.

### Synthetic results, 19 December 2026

Use seed 1219, a 300 s stride on Nice–Shanklin and 60 s on the 13 December journeys.
The comparison uses disjoint course and reference epochs. Nearby samples from the same receiver can share errors.
A reference in the first second of each 15 s block is for scoring only.
The tests use overlapping intervals. The counts give paired forecasts, with repeated observations on the same train.

| Complete phone forecasts | Pairs | Field score (m) | Turn | Fade | Mix | Mix + fade | Mirror of mix + fade |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Nice–Shanklin | 301 | 1,116.64 | 1,130.46 | 998.58 | 1,245.26 | 1,045.06 | 1,140.16 |
| Same, with recorded phone motion | 301 | 1,116.64 | 1,156.08 | 1,024.10 | 1,248.90 | 1,066.75 | 1,130.74 |
| IC 641 | 818 | 1,986.10 | 1,946.65 | 1,954.35 | 1,962.62 | 1,972.63 | 1,981.99 |
| IC21, RE80 and C3 | 238 | 321.74 | 309.06 | 313.70 | 320.09 | 320.49 | 323.83 |

Scores are mean energy scores for the full position distribution with receiver error. Lower is better.
The second row adds repeated three-second motion intervals from the 18–19 December overnight phone log.
Use a new trip to check actual hand movement and carriage vibration.

On Nice–Shanklin, `fade` alone had the lowest mean score. Its central 50% coverage fell from 38.9% to 33.6%.
`mix-fade` improved overall coverage at all four levels. The sleeper supplied 260 of the 301 complete forecasts.
Its score changed from 1,257.03 to 1,173.77 m. On the final leg the score increased from 134.63 to 139.42 m.

| Nice–Shanklin, complete | Pairs | Field → mix-fade (m) | Field coverage 50/80/90/95 (%) | Mix-fade coverage (%) |
| --- | ---: | ---: | --- | --- |
| All | 301 | 1,116.64 → 1,045.06 | 38.9 / 60.8 / 71.4 / 78.4 | 39.9 / 62.8 / 72.4 / 79.7 |
| 30 s | 56 | 72.76 → 71.12 | 48.2 / 67.9 / 87.5 / 91.1 | 50.0 / 73.2 / 87.5 / 92.9 |
| 60 s | 54 | 150.98 → 142.44 | 42.6 / 64.8 / 75.9 / 83.3 | 40.7 / 66.7 / 74.1 / 85.2 |
| 120 s | 56 | 328.53 → 281.05 | 41.1 / 66.1 / 75.0 / 78.6 | 48.2 / 67.9 / 76.8 / 80.4 |
| 300 s | 50 | 794.96 → 684.88 | 36.0 / 68.0 / 76.0 / 80.0 | 36.0 / 66.0 / 78.0 / 82.0 |
| 600 s | 45 | 1,932.44 → 1,775.31 | 33.3 / 44.4 / 51.1 / 66.7 | 31.1 / 48.9 / 55.6 / 66.7 |
| 1,800 s | 40 | 4,469.41 → 4,325.39 | 27.5 / 47.5 / 55.0 / 65.0 | 27.5 / 47.5 / 55.0 / 65.0 |

The horizons start at the cutoff. The age of the last measurement can be up to ten seconds greater.
The program also lists the actual age groups. The initial `turn` method scored 1,547.64 m at 600 s.
Its 50% and 95% coverage fell to 17.8% and 55.6%. At 1,800 s the mean score rose to 5,368.36 m.

| Other pairs | Pairs | Field → mix-fade (m) | Field coverage (%) | Mix-fade coverage (%) |
| --- | ---: | ---: | --- | --- |
| Nice–Shanklin, partial | 453 | 2,806.28 → 2,796.87 | 36.0 / 53.6 / 64.9 / 72.0 | 34.7 / 52.3 / 64.9 / 73.7 |
| IC 641, complete | 818 | 1,986.10 → 1,972.63 | 34.7 / 58.2 / 68.0 / 72.5 | 35.1 / 58.9 / 68.0 / 73.0 |
| IC 641, partial | 37 | 567.70 → 533.45 | 43.2 / 75.7 / 81.1 / 89.2 | 51.4 / 81.1 / 83.8 / 91.9 |
| Other legs, complete | 238 | 321.74 → 320.49 | 45.0 / 60.5 / 68.5 / 76.1 | 44.5 / 61.9 / 68.5 / 76.5 |
| IC 641, badge receiver | 9 | 120.98 → 129.15 | 33.3 / 55.6 / 66.7 / 66.7 | 33.3 / 55.6 / 55.6 / 66.7 |
| Other legs, badge receiver | 5 | 368.10 → 368.14 | 0 / 20 / 20 / 20 | 0 / 20 / 20 / 20 |

All targets paired. Both neutral controls matched the field results.
Of 189 Nice–Shanklin starts, 49 lacked a recent fix and one lacked a target. The test used 139.
For IC 641, 58 of 242 lacked a fix and one lacked a target. For the other legs, the counts were 94 and 10 of 175.
The independent badge sample is small. Its results support a trial on a separate journey with real gyro data.
Keep `mix-fade` fixed for that check. Use the same field, mirror and neutral comparisons.

## Check gyro bias and phone handling

Use seed 1219, a 300 s stride on each recording and the `mix-fade` settings above.
Apply each change to the sensor stream before the replay. This keeps the same movement in overlapping trials.
[The simulator](../tests/imu_stress.py) integrates only the part of a movement inside each available sample.

```sh
python3 tests/imu_stress.py --bias 1 < "$WORK/synthetic" |
    replay --blackouts > "$WORK/bias"
python3 tests/blackouts.py trial "$WORK/bias"
```

Use `--bias` for a signed rate in degrees per second, in addition to the noise from the seed.
Test both signs of 0.1, 0.5 and 1°/s. Use `--yaw 90` for a three-second rotation once a minute.
Add `--tilt 45` for a simultaneous tilt. Use `--yaw 30 --period 15` for frequent phone use.
Each movement reverses the sign of the preceding yaw. A gap retains its original duration.

| Nice–Shanklin | Complete, 301 pairs | Coverage 50/80/90/95 (%) | Partial, 453 pairs | Coverage (%) |
|---|---:|---|---:|---|
| GPS only | 1,117 | 39/61/71/78 | 2,806 | 36/54/65/72 |
| Synthetic turns | 1,045 | 40/63/72/80 | 2,797 | 35/52/65/74 |
| Extra −1°/s | 1,044 | 41/62/72/79 | 2,796 | 34/53/65/74 |
| Extra +1°/s | 1,059 | 40/63/72/79 | 2,795 | 36/53/66/74 |
| 90° per minute | 1,050 | 40/62/72/80 | 2,799 | 34/53/65/74 |
| 90° with tilt | 1,050 | 40/62/72/80 | 2,799 | 34/53/65/74 |
| 30° every 15 s | 1,063 | 39/62/72/78 | 2,800 | 35/53/65/74 |

Values are mean energy scores in metres. All targets had paired forecasts.
For complete forecasts with frequent phone use, the results by actual fix age were:

| Age (s) | Pairs | GPS only → frequent movement (m) | Coverage 50/80/90/95 (%) |
|---|---:|---|---|
| 10–59 | 56 | 73 → 72 | 48/68/88/91 → 46/71/88/91 |
| 60–299 | 110 | 241 → 222 | 42/65/75/81 → 45/68/76/81 |
| 300–599 | 50 | 795 → 718 | 36/68/76/80 → 32/64/76/80 |
| 600+ | 85 | 3,126 → 3,008 | 31/46/53/66 → 31/47/55/66 |

On IC 641 the complete phone score changed from 1,981 to 1,972 m with frequent movement.
Coverage on 171 forecasts stayed at 37/58/68/75%. The eight partial scores averaged 725 → 741 m.
Their coverage was 50/75/88/100% with both methods.
On IC21, RE80 and C3, 39 complete phone scores averaged 520 m with both methods. Coverage was 38/41/49/59%.
Only two independent badge targets were available. Keep the next journey for the measured-motion comparison.

## Implementation checks, 19 December 2026

The signed Android build recorded all three sensors under screen lock in an emulator.
A separate build with simulated Assist requests checked that a whole-journey recording continued across a GPS search.
Both GPS modes preserved the start and end of the sensor stream.

The host test used 66 minutes of earlier phone GPS data on a real railway with synthetic rotation.
All four runs had seven searches and three GPS replies with positions. The whole run applied 1,320 turn intervals.
The search run applied 28 intervals. The GPS baseline matched the existing replay at all 135 reference times.
With zero rotation, the two full motion runs gave identical forecasts. Reversing nonzero rotation changed the forecasts.
These checks cover timing, sign and data flow. Accuracy and calibration require a train recording with measured rotation.
