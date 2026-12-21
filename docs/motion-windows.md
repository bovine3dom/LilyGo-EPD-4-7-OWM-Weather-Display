<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Test stops and starts during a GPS gap

Use the [field replay procedure](field-twin.md#replay-the-installed-model) for the controls.
These two experiments use the badge estimator on a host. The live Assist request policy stays the same.
Use [the scores by fix age](motion-coverage.md) with the [diagnosis of the large errors](field-twin.md#identify-errors-during-a-gap).

## Keep one clock for braking and recovery

The [interruption model](../tools/ridebook/rail_episode.hpp) gives each motion rank a possible start time and a delay.
The same rank determines position and speed throughout a gap. Each call to the estimator uses the same event.
A rank can continue at normal speed, slow down, wait and accelerate again.
The available distance limits the reduction on a short run. The platform clock still controls public departures.

* `timed-cycle` uses the disruption probability on a timetable route. The onset time scale is 90 s.
* `local-cycle` uses the local track model. The onset time scale is 900 s.
* [`search-cycle`](graph-motion.md) uses the same local clock until the timetable supplies a route.
  The local alternatives then use the field settings.
* [`split-cycle`](interruption-clocks.md) uses `search-cycle` during search. Each dated service then uses `timed-cycle`.
* `cycle` uses both changes at the same time. The hold time scale is 60 s. The extra acceleration limit is 0.35 m/s².
  A single rank links early braking with a longer wait. Check this assumption with more delays.

```sh
replay --field-regimes "$WORK/checked.ride" < "$WORK/refs" > "$WORK/clocks"
python3 tests/fusion_lab.py report "$WORK/clocks"
replay --field-regimes < "$WORK/automatic" > "$WORK/auto.0"
```

On IC 641, the combined change reduced the partial mean energy score from 1363 to 1315 map m.
Coverage at 90% rose from 78.6% to 82.7%. The recorded Nice–Shanklin complete pairs also improved.
The recorded partial pairs gave a higher score. At 300–599 s it increased from 3546 to 3698 map m.
Coverage at 90% rose from 43.7% to 47.1%. Use `split-cycle` for the badge build. Keep `cycle` for comparison.

## Compare motion samples

Use [Rail Sidecar 1.19 with continuous GPS and motion at 25 Hz](offline-flight.md#collect-a-paired-train-recording).
Keep the phone still relative to the carriage for part of the trip. Use it normally for another part.
Use a full recording for calibration. The replay can select short intervals from that recording.
Use requests-only sessions to measure acquisition time and battery use separately.
See [the accelerometer-only test](imu-events.md) for measured stops, departures, handling, contact delay and power.

[Phone sensor processing](../tools/ridebook/phone_sensors.py) uses intervals of up to three seconds.
It measures vibration from the differences between adjacent acceleration vectors.
It removes the gravity direction before it averages horizontal acceleration.
The [likelihood](../tools/ridebook/rail_activity.hpp) uses the magnitude of the average.
Braking and acceleration of the same size give the same response.
A large tilt, strong handling or a gap reduces trust in both measurements.
A time constant of nine seconds reduces the influence of correlated samples.

On a timetable route, compare speeds for the same departure phase and motion rank at both ends.
If a GPS update changes the grid inside the interval, use vibration for the remaining time.
On an undated railway, use vibration with the speed on each possible path.
The observation changes the weights in the position distribution. A still phone can be on a moving train.

### Use actual Assist times

```sh
python3 tests/fusion_lab.py motion "$WORK/checked.ride" "$PHONE" \
    --window "$FROM" "$UNTIL" --sync-receipts --activity --in-search > "$WORK/samples"
LILY_FIELD_ACTIVITY="$WORK/samples" replay --field-replay "$WORK/checked.ride" accelerometer \
    < "$WORK/refs" > "$WORK/observed"
python3 tests/fusion_lab.py report "$WORK/observed"
```

Repeat the train windows in UTC order. Omit `--in-search` to test the full recording.
Check `applied`, `graph_applied`, `anchor`, `overlap` and `transfer` on standard error.
The graph count is part of the applied count. The host waits for all required sensor callbacks.
For a search it also waits for the phone reply time. The first subsequent forecast supplies the delivery slot.
This simulates a transfer. The app records the samples on the phone.

A phone reply with GPS uses GPS time. Other replies use the Android wall clock.
For motion, `--sync-receipts` uses the reply ID to put both on the same elapsed clock.
It keeps the transport delay and the boundaries between trips and wakes.
The reference file stays fixed. On 20 December, the two clocks differed by about three seconds.
The correction restored 42 of 74 search samples from 00:00 to 06:30 UTC.
The graph accepted 58 of 74 search samples and 7,788 of 7,804 segments from the full recording.
Each run had 16 segments without a graph update. The files retain those segments.
Use this stationary run to check timing. Use the next train recording to check the motion likelihood.

### Simulate different request times

Prepare one automatic input per offset. Repeat `--leg` for each train. Use a separate directory for each recording.
The command below uses measured motion. For a recording with GPS only, replace `--phone "$PHONE"` with `--synthetic`.

```sh
for offset in 0 60 120 180 240 300 360 420 480 540; do
    python3 tests/assist_timing.py extract "$PHONE" --leg "$FROM" "$UNTIL" - \
        --automatic "$offset" > "$WORK/automatic"
    python3 tests/motion_windows.py --phone "$PHONE" < "$WORK/automatic" > "$WORK/motion"
    replay --field-activity < "$WORK/motion" > "$WORK/test.$offset"
done
python3 tests/fusion_lab.py report --pool "$WORK"/test.*
```

The [simulator](../tests/motion_windows.py) reserves the first second in each 15 s interval for reference positions.
In synthetic mode it removes seconds 1 and 4 of each five-second interval from every GPS input stream.
It uses only the speed from those seconds to generate vibration and acceleration.
The simulation adds random vibration and handling. A missing speed pair leaves a gap in this test.
Real motion data can cover a GPS blackout. Use the same input split within each comparison.

The [request test](../tests/motion_trial.h) runs a 15 s GPS search every 600 s with a 5 s warm-up.
The control uses GPS alone. Each comparison uses the same GPS measurements and delivery times.

| Test | Motion input |
|---|---|
| `in-search` | Use samples that start, finish and reach the app inside the GPS search. |
| `one-burst` | Also allow one extra nine-second motion request per search interval. |
| `probe-only` | Use only the extra motion requests. |
| `continuous-imu` | Use all available samples. |
| `burst-control` | Run the extra request policy with neutral evidence. Require equal scores and coverage. |
| `arrival-order` | Apply all motion in a search before its GPS fix. Check the effect of late GPS. |

In the simulation, the badge reviews the service speed distribution every 30 s. Each review uses the existing estimate.
For each cell, compute a movement probability `v²/(v² + 2.5²)` from the mean speed in m/s.
The test requests motion when four times the weighted variance exceeds 0.25.
This selects times when the hypotheses disagree about movement. The review itself uses zero phone requests.

### Development results, 20 December 2026

These counts cover ten offsets. The time column gives the extra recording time per simulated hour.
The cost of Bluetooth setup and the energy use of the sensors require a separate measurement.

| Recording | GPS searches | Extra requests | Extra seconds per hour |
|---|---:|---:|---:|
| Nice–Shanklin | 975 | 253 | 13.9 |
| IC 641 | 243 | 182 | 40.4 |
| Other trains on 13 December | 184 | 94 | 27.3 |

On IC 641, the partial score changed from 1376 to 1372 map m with motion in existing searches.
Extra requests gave 1367 map m. The 90% coverage changed from 78.85% to 78.84% and 79.14%.
Continuous synthetic motion gave 933 map m and 85.25%. On complete Nice–Shanklin pairs it increased the score.
Check these results with measured motion before changing the phone policy.

Measurement order mattered more than the extra requests.
On complete Nice–Shanklin pairs, motion before GPS gave 1105 map m and 66.7% coverage at 90%.
Measurement order gave 1066 map m and 90.7%. Keep the arrival-order test as a control.
