<!-- SPDX-License-Identifier: GPL-3.0-only -->
# GPS and motion from a paired phone

[Pair an Android phone](../android/rail-sidecar/README.md#pair-a-badge) and [start Assist](../android/rail-sidecar/README.md#start-assist) for occasional GPS fixes. To help identify stops and departures during GPS gaps, [share train motion](../android/rail-sidecar/README.md#record-with-assist).

## Assist on long journeys

Rail Sidecar listens for the paired badge until you stop Assist.
Each request has separate time limits for GPS and Bluetooth. The hourly GPS limit continues across midnight. Check the notification after a restart or an update.
The [Android service time limits](https://developer.android.com/develop/background-work/services/fgs/timeout)
apply to other service types. Assist uses [location and connected device](https://developer.android.com/develop/background-work/services/fgs/service-types).

The [station timing tests](assist-timing.md) measure the effect of the ten-minute wait between searches.

## Measure motion power with Sidecar 1.26

Run the [overnight comparison](overnight-power.md) on the phone first.
The second test uses the paired badge to measure motion delivery at two intervals.
The badge sets the schedule, saves each phase and sends the readings to the phone.

## Share train motion with Sidecar 1.25

1. Start Assist. Select **Record with Assist → Requests only → Train motion · batched → Record**.
2. Keep the phone in a stable position when possible. Check the motion age on the phone.
3. After the next GPS search or location check, look for **motion blocks** in the Assist status.
   This count advances when the badge acknowledges a packet. The phone can sleep between contacts.
4. Use **Stop & save** to stop the monitor. Assist can continue to answer ordinary requests.

Use **Continuous GPS** with the same motion option for an independent position trace.
The badge uses the [three-second scores](imu-events.md#train-motion-in-sidecar-124) to adjust the relative probabilities
of stopping and moving. A quiet interval can also mean slow travel. A change in the phone's orientation reduces the weight.
The batched option records summaries. Select **Whole recording · 25 Hz** to keep raw vectors on the phone.

### Request motion during a GPS gap

The badge offers motion delivery on ordinary searches and location checks. Bit 1 of the second encrypted read enables this option.
The phone sends blocks only for a shared recording with at least 15% indicated charge.
An older badge gets its usual packets. An older phone keeps its usual radio schedule.

A block less than 60 s old at link closure enables [extra contacts](../firmware/atlas_pro/src/phone_rolling.h).
Allow at least 120 s between closure and the next motion request. Use a timed route with a position gap of at least 15 s.
The existing battery, radio and interface limits apply. Endurance uses ordinary contacts only.
A search or cache check takes priority. Leave 20 s before a cooldown ends. Keep the reserved GPS window free.

The extra request is a zero-duration SYNC with profile 21. It uses the same bonded connection and filtered scan.
Allow 12 s for discovery and up to 16 s total with a connection. The phone sends available scores and a closing clock.
The badge uses this clock as a receipt. This request leaves the GPS budget and cooldown unchanged.
It uses only the queued scores and clock.
An empty successful reply ends extra contacts. After a lost link allow one retry after 240 s.
The permission for extra contacts expires after ten minutes. The next ordinary request can start the cycle again.

### Read the motion packets

Each encrypted write fits the default ATT payload. Read multi-byte fields in little-endian order.

| Bytes | Field |
|---|---|
| 0 | Type `0x14`. |
| 1–4 | Request ID. |
| 5–8 | Low 32 bits of the last block end in Android elapsed milliseconds. |
| 9–10 | Age of that end at the write, rounded up to 4 ms units. |
| 11–19 | One to nine consecutive signed scores, oldest first. Divide by 127. Code −128 is invalid. |

[The queue](../android/rail-sidecar/src/org/railbadge/sidecar/RollingOutbox.java) keeps up to 54 complete blocks (162 s).
A contact takes a snapshot at the read and sends up to six packets. A sensor gap starts a new packet.
The latest groups take priority at capacity. Blocks over 180 s old stay in the phone log.
Quantization changes a score by at most 1/254. Acknowledgement removes the group.
A retry can change the packet boundaries, age and request ID. Its original elapsed times identify the same blocks.
Radio transit adds timing error. The badge records the packet age separately from later processing time.

The badge turns off the radio before scoring. It processes one packet per loop during normal delivery.
Each score changes the probabilities of the possible speeds at measurement time.
During search the badge uses [local tracks](rolling-delivery.md#use-motion-before-train-selection).
After identification it uses the timetable of each candidate train.
A fix inside a block reduces the weight to the fraction after the fix.
The [likelihood](rolling-replay.md#use-one-measurement-per-interval) uses a fractional power for shared errors.
The 21 s display average and change alert stay on the phone.
The [type 37 input](offline-flight.md#read-phone-motion) keeps the measured scores for saved rides.

Check both logs with `python3 tools/ridebook/journey_check.py "$PHONE" "$RIDE"`.
Compare `rolling.distinct`, `badge.rolling.distinct_saved` and `badge.rolling.applied`.
Check `score_errors`, `differences`, `acknowledged_without_sd` and `repeated_applications`.
Use `badge.transport.motion` for the extra links. Expect zero `rolling.gps_starts`.
See [the wire replay](rolling-delivery.md) for the controls and coverage.

## Batched acceleration in version 1.24

Use [Record with Assist](../android/rail-sidecar/README.md#record-with-assist).
Select **Requests only** and **Phone motion → Train motion · batched**.
Version 1.24 runs the accelerometer between GPS searches and keeps its scores in the phone recording.
The [phone monitor](imu-events.md#train-motion-in-sidecar-124) shows quiet and rolling periods.
Use **Continuous GPS** with the same motion setting for a reference recording.

## GPS search sequences in version 1.23

The phone holds one GPS position for the final reply. Each newer measurement moves the preceding one to the dated queue.
Late measurements enter that queue directly. A repeated UTC millisecond identifies the same sample.
A callback can include several positions. The app processes the whole batch before the usual early stop.
Badges that support a single position receive the fix with the smallest reported radius.

Each intermediate position uses two writes, `0x2a` and `0x2b`, on the existing connection.
The queue sends complete position pairs in arrival order. It finishes an active satellite group first.
The badge applies dated observations to the distribution at their measurement times.
The final reply can advance the trip clock. The separate continuous reference recording stays on the phone.

Use the [paired recording check](field-twin.md#check-a-recording).

* In **Requests only**, check `positions.search_samples`, `offered_samples` and `missing_samples`.
  These counts use distinct measurement times. Offers include later cache reports.
* Check `positions.burst` against `burst_acks` and `final_acks`. Each retry uses a new request ID.
  `assistHistoryAck` confirms the second Bluetooth write. A lost acknowledgement can cause a repeat.
* Check `badge.positions` for received and accepted deliveries, saved fixes and missing records.
  Compare copies by request ID and measurement UTC. Count each saved UTC once in `distinct_saved`.
  `differences` checks the coordinates, horizontal radius and both motion uncertainty fields.

Run `python3 tests/check_phone_orbits.py "$PHONE"` on a requests-only log.
The test delays all writes to the end of each search and substitutes fixed coordinates.
The [overnight recording](field-twin.md#overnight-test-2021-december-2026-phone-recording) supplied 125 GPS samples.
Version 1.22 offered 35 distinct recorded samples. The 1.23 host replay decoded 96 dated samples and 29 final positions.
The replay tests the packet path. Measure Bluetooth latency and SD delivery during a live journey.

## Motion uncertainty in version 1.22

[Android](https://developer.android.com/reference/android/location/Location#getSpeedAccuracyMetersPerSecond())
gives 68% half-widths in m/s and degrees. These values describe speed and bearing separately.
The position accuracy describes a circle. Only the circle needs the conversion to a one-axis standard deviation.

Sidecar reads the encrypted request twice for a location search or a cache check.
The first read has the original eight bytes. The second can add a capability byte.
Bit 0 enables motion uncertainty. The first eight bytes, including the request ID, must agree.
An eight-byte repeat selects the original frames. Each request still starts at most one GPS search.

On a supported link, GPS headers `0x11` and `0x2a` can carry two extra bytes.
The first byte gives speed uncertainty. The second gives bearing uncertainty.
Header lengths are 17 bytes for an ordinary fix or a historical fix and 20 bytes for a fix with an acquisition report.
The position frame, receiver time, age and network location format stay the same.

* Code 0 means the field is absent. Code 1 represents a measured zero.
* Encode each half-width `s` as `min(255, 1 + ceil(16 sqrt(s)))`.
  Decode a positive code `c` as `(c - 1)² / 256`. Values above 252.015625 saturate.
* The phone log stores the header in `assistReply.clock` or `assistHistory.header`.
  For a historical position, the writer inserts the age at transmission. Use `ageMs` for the age at enqueue.
* The [badge log](offline-flight.md) keeps the two codes in the GPS record.
  [Compare the clock models](graph-motion.md) with the same observations.

## Acquisition reports in version 1.16

Install the update over the paired app. Start Assist. The badge can use Assist on each live screen, including the menu.
An active GPS search continues through a page change. Pairing and manual clock sync use the Bluetooth page.
Sleep, playback and hardware tests suspend automatic searches. Endurance uses the receiver retry windows.

An automatic position request sets bit 7 of the duration byte. The low seven bits give the original 15 or 25 second limit.
Sidecar 1.16 replies with an 18-byte clock. Byte 15 gives the acquisition result. Bytes 16 and 17 give the detail in little-endian order.
The badge records both in type 19, in `quality` and `candidates`. Type 0x11 still precedes a separate position.
For example, the phone can return a cached position with a low charge report.

| Code | Result | Effect on the GPS success estimate |
|---|---|---|
| 0 | Legacy clock, result unknown | Keep the estimate |
| 1, 2, 7 | Search completed with zero usable fresh fixes | Count a miss |
| 3, 4, 5, 6 | Budget pause, low charge, GPS off or service error | Keep the estimate |
| 8 | Immediate cache hit | Keep the estimate |
| 9 | Fresh GPS measurement received | Count a success |

A prior badge receives the previous reply format. Sidecar 1.15 uses the 15-second limit with a new badge.
The usual cooldown applies to each automatic request. Position updates use the original measurement time in each case.

## Short checks in version 1.15

Install Rail Sidecar 1.15 over the previous version. Select **Share network location with the badge** to include Android network reports.
Start **Assist**. The saved Bluetooth pairing still applies. Select **Requests only** if you want a log.

The badge can check the phone between GPS searches. The phone sends a dated position from its GPS cache if available.
With network sharing active, it also checks the network cache. At 15% phone charge or more it asks for one current network position.
That lookup can take up to three seconds. The phone keeps its GPS receiver budget for full searches.
Each check uses Bluetooth. The network provider can use mobile data.

The [badge scheduler](assist-value.md) gives these checks priority near a stop or after a surprising measurement.
A check can run during the ten-minute GPS cooldown. Empty checks increase the wait between checks.
Endurance mode uses existing retry periods. Normal mode can check on any live page.

The badge sends a clock request with duration zero and profile 22. An older phone sends the clock only.
Version 1.15 uses the final byte of a 16-byte clock reply for cache support (1) or cache and network support (2).
It sends dated observations before that reply. The phone log records `assistRequest.check`.
The analysis tool counts `cache_checks`, `check_gps_reports` and `check_network_reports` separately from GPS starts.

## Automatic searches in version 1.12

For daily use, start **Assist** alone. Each position request checks the Android GPS cache.
The GPS listeners run only during a search. The phone releases them at the end of the search.
The badge can start Bluetooth 6 to 10 seconds before a predicted tunnel exit.
It uses the exit in the direction of travel, the estimated speed and the position spread.
Good reception on the badge can also permit a request in a mapped tunnel.

The phone reserves time before it starts GPS. On a normal stop it charges the elapsed milliseconds, with a minimum of one second per start.
It keeps the charge for one hour after the end of the charged interval.
The phone keeps each reservation through an app restart on the same phone boot.
An update converts each active block from the previous version to a 15-second charge.

Automatic searches normally get 15 seconds. The phone allows for later searches before the next charge expires.
A fast fix or a skipped search can leave up to ten extra seconds.
At 15 seconds, the phone checks for a recent lock on at least two GPS L1 C/A signals.
The latest count must equal the highest count in the search.
If the phone still needs two usable transmit times, it can use the extra seconds.
A position with a reported radius of 25 m or less ends the search immediately.
The badge and phone negotiate this feature with duration 25 and raw profile 23 or 24.
An earlier version on either device keeps the 15-second automatic limit.

The [outbox](../android/rail-sidecar/src/org/railbadge/sidecar/SignalOutbox.java) keeps up to 128 unacknowledged observations in RAM during Assist.
It keeps positions and groups of two or more simultaneous GPS codes. Sky surveys and broadcast fragments use the live link only.
A later automatic search uses spare Bluetooth capacity after current measurements and the forecast.
Each search can retry up to eight groups within 33 writes. A retry sends a complete group with a new request ID.
The original UTC and elapsed age place the measurement on its trip. The badge checks the trip boundary and the measurement UTC.
It keeps 256 applied code times across Bluetooth connections. The nearest time sets the weight for correlated measurements.
Stopping Assist clears the phone outbox. Check `assistEnd.pending` and `assistEnd.dropped` for queue pressure.
Use `assistReply.reservedMs`, `extendedSearch` and `assistRetry` to check a recording.

### Eurostar replay, 17 December 2026

A budget replay kept the 57 recorded search starts and the original early stops.
The new rule extended one search. The total search time increased from about 681 to 691 seconds.
The longest reduction from a scheduled 15-second window was 77 milliseconds.

The search that qualified for an extension ended at about 10:07:26 UTC.
The continuous phone recording showed a second GPS code lock about 0.7 seconds before the deadline.
The preceding hour allowed a ten-second extension. Two pairs had usable transmit times at 10:07:30 and 10:07:31.
A replay used the saved orbit forecast, the badge reception history and the phone packet precision.
Against 19 later phone positions from 10:20:24 to 10:21:13 UTC, those two pairs reduced mean marker error from 3,970 m to 487 m.
Mean energy score fell from 3,414 m to 905 m. These positions cover one short interval after one outage.
The continuous recording kept the receiver warm. Use **Requests only** to measure acquisition with normal power management.

## Network sharing in version 1.14

Install the APK and start Assist. Select **Share network location with the badge**.
The badge sets bit 5 of request byte 3 to accept this source.
The phone checks the network cache during position requests, including during a GPS budget pause.
It can also request one current network position during a GPS search.
This uses the existing deadline. Ordinary clock sync uses zero position requests.

The authenticated writes use types `0x28` and `0x29`. Both carry the request ID.
The first contains UTC seconds, milliseconds, age, the low 32 bits of Android elapsed milliseconds and the cache flag.
The second carries latitude and longitude in E7 and the 68% radius in the GPS packet format.
The badge uses elapsed time for age. It checks the original sample token across retries.
Look for `PHONE network` on USB. The GPS counter counts GPS fixes only.

[ProviderBank](../firmware/atlas_pro/src/card_provider.h) retains 32 positions per leg in delivery order.
A new route geometry receives each retained observation once. An existing geometry keeps its accumulated likelihoods.
Start with 1.5 times the Android per-axis deviation and add 35 m in quadrature.
Use a maximum likelihood power of 0.4. Multiply it by `1 − exp(−gap / 180 s)` for the nearest previous network sample.
These initial settings require a moving trial. The trial below only measured timing at home.

On a timed route, integrate the heavy-tailed likelihood over each motion cell at the measurement time.
Compare the marginal likelihoods for the two resident routes. A network position leaves the GPS anchor and dwell counter intact.
Before a match, the graph can start from a network observation. With GPS available it scores the existing track alternatives.
In **Between trains**, use the horizontal position and its uncertainty. A distant disagreement reduces trust in a network estimate.
A location in the phone cache can predate the trip. The [ride file](offline-flight.md#replay-inputs) keeps the trip boundary.

## Whole-journey motion in version 1.17

Use [Record with Assist](../android/rail-sidecar/README.md#record-with-assist). Select **Whole recording · 25 Hz** under **Phone motion**.
Select **Continuous GPS** for reference positions. **Requests only** keeps the standard GPS schedule.
The motion listener has its own lifetime. A cache hit or an early GPS reply leaves it active.
The recorder renews a 60-second CPU wake lock at ten-second checkpoints. Stop and save to release it.
A log with `continuousMotion: true` has motion ID −1. The three sensor streams use Android elapsed nanoseconds.
Assist sends its usual radio packets. The motion samples stay in the private phone file.
Use the [railway turn experiment](rail-turns.md) to compare the same trip with four motion inputs.

## Phone observation trial in version 1.13

In [Record with Assist](../android/rail-sidecar/README.md#record-with-assist), choose **Requests only**.
Select **Network location** and **Phone motion** for the test. Tap **Record**.
Use **Continuous GPS** for a separate reference trip. Choose **During Assist searches** for the original short motion windows.
A position request reads the network cache even when a GPS budget pause applies.
A clock request leaves both optional sources idle. The app cancels a pending current lookup when a search ends.
Version 1.13 keeps both extra sources in the phone recording. Version 1.14 also offers the separate sharing option above.

Run `python3 tools/ridebook/phone_gnss.py /private/rail-test-requests.jsonl.gz`. Check `search_sensors`:

- `network_results` counts all outcomes. The reader counts each Android measurement time once in `positions`.
  Check the age and reported radius. The summary omits coordinates.
  `sample_s` and `delivery_s` use the start of the Assist request as zero. A negative sample time identifies an earlier observation.
  `lookup_ms` measures the time from the Android lookup to delivery. `predates_lookup` identifies an existing measurement.
  `before_first_gps_s` gives the lead over the first fresh GPS callback.
  `utc_minus_gps_ms` compares the network and GPS time stamps after alignment on the phone's elapsed clock.
  `new_network_with_no_gps_reply_fix` counts requests with a distinct network observation and a GPS miss in the reply.
  A network position can share errors with a later fix. Use separate observations to test calibration.
- `motion` lists each burst. [Sensor timestamps](https://developer.android.com/reference/android/hardware/SensorEvent#timestamp)
  use the elapsed clock. The phone requests 25 Hz. Inspect the sample spans and maximum gaps.
  The reader integrates the vertical component of angular velocity. Positive `right_deg` means a clockwise turn.
  `transverse_deg` measures accumulated rotation about horizontal axes. `acceleration_rms_mps2` uses acceleration with gravity removed.
  Read `segments` for the same measurements in three-second intervals. Check `span_s` for the last interval.
  These numbers describe the phone. A hand turn around the vertical can look exactly like a railway curve.

For a reference run, select **Continuous GPS** with both options. The analyser uses elapsed times from the same phone.
It skips GPS references shared with the badge. It also checks for excluded travel intervals.

- `network_reference` counts exact matches, GPS intervals by length and missing references.
  `network_radius_sensitivity` compares four multipliers of the Android 68% radius on the same samples.
  Each result gives the mean energy score in metres and the observed 50%, 80%, 90% and 95% coverage.
  The test uses an isotropic Gaussian for each sensor. It allows fully correlated errors between adjacent GPS fixes.
  For interpolation, it adds the uncertainty from a constant acceleration with a standard deviation of 1 m/s² per axis.
  Inspect `long_gap` separately. The straight chord across a GPS outage can miss a bend or a stop.
- `gps_turn_deg` integrates signed changes of GPS course over the gyro interval. Check `gps_max_gap_s` and `turn_difference_deg`.
  Turn the phone in your hand during a straight section to test handling errors.

The two phone providers can share errors. Use the results to select hypotheses for a full replay.
Use paired energy scores and calibration on held-out trips to evaluate each source.

### First home trial, 18 December 2026

The **Requests only** log covered 96 minutes and 41 seconds. Two manual searches used 44.96 seconds of GPS time.
The badge acknowledged both replies. The following times start at each Assist request. Age refers to the time of delivery.

| Search | Cache age | Current result delivered | Age of current result | Lead over first GPS callback | Network UTC relative to GPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 358 s | 0.377 s | 109.55 s | 8.38 s | +981 ms |
| 2 | 282 s | 0.242 s | 17.01 s | 18.17 s | +1,121 ms |

All four measurements had distinct times. Each measurement preceded its lookup. The four positions spanned 1.7 m.
This measures agreement. Two measurements lacked GPS coverage. The other two shared reference fixes with the badge.
Collect separate reference positions on a moving train to test the reported radii with energy scores and calibration.
Use the elapsed clock for age. At 300 km/h, a one-second time error moves the train 83 m.

The second search contained 12 seconds of steady motion between large phone rotations.
The first three seconds gave a turn of −35°. Seconds 18 to 21 gave +36°. The full search gave −12°.
Estimate how firmly the phone follows the train in each short interval. Keep the signs and times of the turns.

The second search also produced 19 sets of GPS range observations with forecast orbits on the badge.
The first two sets contained relative times from three satellites, about two seconds and one second before the first GPS callback.
The other 17 sets had a receiver time solution. The home trial lacked a timed rail route for position updates.

### Try network location first

1. At each existing Assist request, check the last known location from Android's
   [network provider](https://developer.android.com/reference/android/location/LocationManager#NETWORK_PROVIDER).
   A cache read starts no new search. The provider can use mobile towers and Wi-Fi.
   Availability depends on the phone, settings and coverage.
2. For the opt-in trial, request [one current network position](https://developer.android.com/reference/android/location/LocationManager#getCurrentLocation(java.lang.String,%20android.location.LocationRequest,%20android.os.CancellationSignal,%20java.util.concurrent.Executor,%20java.util.function.Consumer)) within the same window.
   Cancel at the existing deadline. Measure the extra energy and network use.
   Keep the location estimate and its accuracy. Leave access point and cell IDs on the phone.
3. Compare network positions with later independent evidence. Include busy stations, open line and tunnels.
   Initialise a separate error scale, outlier probability and correlation time for this provider.
   A train's own Wi-Fi can move. Several observations can share one position error.
4. Apply each result at its measurement time. Compare all candidate tracks at that time.
   A kilometre-scale observation can distinguish two corridors even when several tracks fit.

[Google Location Accuracy](https://support.google.com/android/answer/15157297?hl=en) can use several sensors.
The [fused provider](https://developers.google.com/android/reference/com/google/android/gms/location/FusedLocationProviderClient)
can also reuse GPS. Treat fused and GPS positions as correlated.
Measure the benefit of the network provider separately first. Keep automatic operation independent of Google Play services.

### Test a bend in the railway

The [compass](https://developer.android.com/develop/sensors-and-location/sensors/sensors_position) gives the phone's orientation.
A rider can face either way. A [gyroscope](https://developer.android.com/develop/sensors-and-location/sensors/sensors_motion)
can measure the turn while the phone stays fixed relative to the train.

- Record short, time-aligned bursts of rotation rate, gravity and acceleration during existing searches.
- Project rotation onto the local vertical. Compare the signed turn with the integral of route curvature times speed over the interval.
  Average the curvature over a carriage length. Test left and right branches and parallel straight tracks.
- Increase error for handling, vibration and gyro bias. Test acceleration and vibration as weak evidence for a stop or departure.
  Keep a separate model for a walk or ferry. Use the rail model for distance.
- Replay each source separately and together. Hold back entire journeys. Compare [energy score](offline-flight.md#score-a-frozen-european-forecast),
  route recall, extra bytes and battery use. Include the fraction of searches with a useful bend.
  If short bursts miss most bends, measure a low-rate batched trial before considering longer sessions.

## Measure an Assist search

Use [Record with Assist](../android/rail-sidecar/README.md#record-with-assist) in Rail Sidecar 1.9.
Select **Requests only** for acquisition tests. Select **Continuous** for a trip reference.
The badge gets the same packets in both modes. Continuous tracking can refresh the receiver state and the cache.
The requests-only recorder registers for raw signals, satellite status and navigation messages inside a real search.
It uses the Assist location listener and permits [receiver duty cycling](https://developer.android.com/reference/android/location/GnssMeasurementRequest.Builder#setFullTracking(boolean)).
It has no timer for the next search. Logging and the extra callbacks still cost energy.

A [cold start](https://gssc.esa.int/navipedia/index.php/TTFF) depends on the information available at startup.
The [GPS orbit fit interval](https://gssc.esa.int/navipedia/index.php/GPS_and_Galileo_Satellite_Coordinates_Computation) is typically about four hours.
An Android engine restart records a new search. The receiver can retain orbit data or get assistance.
Other apps can also use the receiver between searches.

On 14 December the last four samples in the twelve-window Pixel trial supplied fixes.
The first nonempty satellite reports arrived 1.17 to 1.25 seconds after the request.
Android set [hasEphemerisData](https://developer.android.com/reference/android/location/GnssStatus#hasEphemerisData(int)) for all 6, 4, 5 and 5 satellites in those reports.
The first of these searches followed a 1,023.7-second gap. Its first fix arrived at 7.16 seconds.
All five later indoor searches also showed orbit data in their first nonempty reports. They gave zero fixes.
The flag gives the receiver's reported availability. It leaves the age and source of the orbits open.

```sh
python3 tools/ridebook/phone_gnss.py /private/rail-test-requests.jsonl.gz --ride /private/badge.ride
```

- In `acquisition.searches`, compare `gap_s` with `sky_s`, `signal_s`, `fix_s` and `end_s`.
  These times use elapsed time since boot. The gap runs from one search end to the next start.
  A missing field means the recorder lacks that observation. The short GPS test has the same summary.
- Compare `first_with_ephemeris` with `first_listed`. The counters refer to the first nonempty satellite report.
  Android can report a separate time to first fix in `android_ttff_ms`.
- Check `acquisition.exchanges` for GPS starts, cache use, replies and Bluetooth acknowledgements.
  A search can end before a reply. Use the individual window records to check interruptions.
  With a matching ride, `badge_link` counts deliveries and positions forwarded to the badge estimator.
- Keep the original trace for replay. The reader marks shared measurements by the phone's elapsed timestamp.
  With signal frames, the reader marks all phone fixes in the search as shared.
  A position and a range from one callback can share errors even if the badge received only the range.
  The forecast checks reserve other phone observations as targets. Adjacent fixes can still have correlated errors.

## Rail Sidecar 1.4 field test

[Pair the badge and start Assist](../android/rail-sidecar/README.md#pair-a-badge).
Use **Sync clock** to test a round trip with the phone GPS idle.
Use **Request GPS fix** to test one position request. Then return to the map.

The [badge](../firmware/atlas_pro/src/phone_radio.h) advertises a service UUID and the name Rail S3.
The [phone](../android/rail-sidecar/src/org/railbadge/sidecar/Assist.java) uses the Android companion chooser for discovery.
The badge requires LE Secure Connections with numeric comparison and one bond.
The GATT characteristic requires authenticated encryption for reads and writes.
The Android service filters scans by the saved address and the service UUID.
It releases the connection and wake lock after each request. The badge stops its controller.

The cache check and the automatic GPS search each allow 12 s for discovery.
After connection, the cache check allows 16 s from controller startup or 6 s from the encrypted read, whichever ends later.
The phone can wait 3 s for a network location. The cache profile keeps the GPS duration at zero.

Use the [paired recording check](field-twin.md#check-a-recording) to inspect `badge.transport`.
Each type 36 record describes a search or a cache check, including attempts that ended before a phone read.
The result distinguishes startup failure, timeout, controller error, disconnection, cancellation and delivery.
The three times give milliseconds from radio startup to advertising, connection and request read.
A value of −1 means the stage was absent. Compare `matched_phone_request` with the attempts in the phone recording interval.
The attempt counts cover all supplied badge files. The graph counters cover work through the last recorded window of each boot.
The type 19 reply records give the separate receiver results.

With a paired phone, USB power and the wide trial build, send `!peek` for one cache check.
Allow at least 40 seconds between checks. A busy reply means the radio test stayed idle.
Read `PHONE link` for the stage times. The flight log uses byte 66 of type 36 to flag a USB check.
The report groups these attempts under `usb_check`. The badge keeps useful observations.
The scheduler learns from automatic checks only.

On 20 December, seven USB checks reached the phone. Two other commands returned busy.
The encrypted reads took 0.99–2.88 seconds from controller startup. Each request specified zero GPS seconds.
The preceding overnight capture had eleven phone requests for sixteen planned cache checks.
That build predates the stage log. The five missing requests still need a locked-phone test.
Use the paired badge near the phone for the first test. The clock comes from the device that sends the reply.

- A normal map keeps the badge GPS running. After one minute without a fix, ask for a missing estimate,
  a large surprise, or a spread of at least 300 m. After ten minutes, any spread qualifies.
- Endurance shares a receiver retry window after a miss. An accurate phone position can end that window
  on a trusted moving service. The phone measurement stays separate from the local receiver startup statistics.
- A trusted tunnel prediction can defer a request. Automatic requests can use an existing Endurance retry window down to 6% badge charge. The [5% reserve](endurance.md#battery-reserve) starts shutdown.
  After a position request gets a reply, the badge waits ten minutes from the end of the exchange.
  This accounts for changes in Bluetooth discovery time. A failed connection increases the interval
  to 20, 40 and then 80 minutes from the start of the attempt.
- The phone first checks the GPS provider cache. A good fix up to five seconds old can answer a position request immediately.
  Version 1.10 also sends older cached positions as separate [historical observations](#use-a-cached-position).
  A new GPS search needs 15% phone charge. Automatic requests use the [search budget](#automatic-searches-in-version-112).
  **Request GPS fix** on the Bluetooth page gets up to 45 seconds and skips the ten-minute interval.
  At 25 m or better the phone finishes the current batch and replies. The extended link can send the full search sequence.
  Legacy links use a 60 m maximum radius.
  The phone allows 90 seconds of GPS per rolling hour. It returns unused time after an early stop.
- The phone sends UTC, the time zone key and an optional position with age, accuracy, speed and bearing.
  Each exchange has a random request ID. The badge calculates measurement UTC from the phone clock and age.
  A late position updates the rail estimate. Only a new epoch advances the measured trip clock.
  Bit 6 in a type 1 ride record identifies a phone observation. The position stays out of the badge receiver survey.

The [Java codec](../android/rail-sidecar/src/org/railbadge/sidecar/AssistPacket.java) and the
[badge decoder](../firmware/atlas_pro/src/phone_assist.h) use little-endian fields.
The request has eight bytes. The time reply has 15 bytes. An optional position uses a second write of 20 bytes.
A manual request sets the duration byte to 45. This also signals support for an 18-byte clock reply on a miss.
Byte 15 gives the reason. Bytes 16–17 give the search duration in seconds, best radius in metres,
or next available minute of the phone day. The badge starts the GPS timeout at the authenticated read.
The 1.3 app limits a manual request to 15 seconds and sends the original 15-byte clock reply.
Badge build `7846735` sets bit 7 of the target byte for position requests.
Rail Sidecar 1.6 and later answer with frame `0x13`. The radius at bytes 13–14 uses the top 16 bits of a positive IEEE binary32 value, rounded up.
The badge also reads the earlier `0x12` whole-metre format.
These frames fit the default ATT payload. Check the console for `PHONE advertising`, `PHONE reply` and `PHONE radio off`.

On 14 December the Pixel and badge completed numeric pairing and five subsequent authenticated exchanges.
The first was a clock sync. Four requests asked for positions. Version 1.3 started GPS once for 15 seconds.
The next three requests fell in the automatic ten-minute interval. Version 1.4 separates manual and automatic timing.
At 13:32:31 UTC the badge accepted a fix from the 1.3 app after the manual firmware update.
The reported radius was 38 m. The age at delivery was 2,202 ms.
The badge confirmed the bond again after the flash. Check discovery with the screen locked, battery use and return from sleep.

`PHONE reply` reports delivery to the estimator. `FUSION source=no-fix` can also mean the rail estimate is empty.
On the live maps, **Finding railway** means the badge has a measured centre for the map.
A train marker requires a position distribution on the railway. With a first stationary observation
and a 38 m radius, the [tracker](../tools/field_atlas/tracker.hpp) considers tracks up to 65 m away.

### Use a cached position

Install Rail Sidecar 1.10 over the previous version and start Assist again.
On a position request, the phone checks the [last known GPS position](https://developer.android.com/reference/android/location/LocationManager#getLastKnownLocation(java.lang.String)).
This check reads the provider cache. It uses zero extra seconds of GPS.
An older sample can arrive during a GPS budget pause. A fresh search keeps its usual allowance.
The app sends the observation in two encrypted writes on the existing connection.
The position can predate the start of Assist. The phone sends it only to the paired badge.
A clock sync sends the clock, time zone and any requested orbit forecast. It keeps cached phone positions private.

The phone calculates age from [elapsed time since boot](https://developer.android.com/reference/android/location/Location#getElapsedRealtimeMillis()).
The badge uses the original measurement UTC and subtracts age from the receive tick.
The sample can predate badge startup. A trip reset separates earlier observations from the new trip.
The last trip tick, measured dwell, current time and time zone retain their values.
The notification counts cached pairs as **historical**. **Fixes** counts intermediate search positions and final position replies.
With recording active, match `assistHistory` to a type 19 row by request ID and measurement UTC.
The offline scorer excludes these phone positions from independent reference data.

### Follow the live evidence

1. [Assist](../android/rail-sidecar/src/org/railbadge/sidecar/Assist.java) requests a GPS provider position.
   During a GPS search, the phone also sends the [live signal frames](#collect-orbits-on-the-badge).
   A recording retains the full receiver data for offline analysis.
2. The [badge decoder](../firmware/atlas_pro/src/phone_assist.h) checks packet identity, UTC, coordinates and reported accuracy.
   A live reply holds 0–65,535 ms of age. A historical observation has a separate 32-bit age.
   The badge counts one observation per receiver and UTC millisecond.
   A repeat of the same Android position can have a different request ID and age.
   The [type 19 record](offline-flight.md#use-the-observations) retains the delivery result and full radius.
3. [Receive](../firmware/atlas_pro/src/phone_device.inc) subtracts the age from the clock and the badge tick.
   [observeFix](../firmware/atlas_pro/src/main.cpp) sends a new epoch to the rail tracker and ride history.
   For a late position, the [local tracker](../firmware/atlas_pro/src/card_network.h) restores a checkpoint and replays the following fixes.
   It keeps 80 epochs. Earlier samples update the odds in the first checkpoint.
   The trip and platform timers keep their current values.
   The tracker uses the course when available. The [timed route](../firmware/atlas_pro/src/card_passage.h)
   uses position, speed, radius and time. The [position factor](../tools/ridebook/position_factor.hpp)
   converts the Android 68% circle to an axis uncertainty. It integrates a likelihood with long tails over each motion cell.
   A broad observation can change the relative weights of departure phases and of alternative tracks.
   A unique fine observation can start a new motion forecast. Station events need separate evidence.
   For a late sample, the route estimator queries each trajectory at the measurement time.
   For times before the current anchor, it estimates the earlier distance along each track.
   Speed uncertainty and acceleration increase the range of possible distances.
   This approximation keeps the current tunnel and sky evidence. The revised median can move in either direction.
4. During a gap, [reception reports](../tools/ridebook/rail_radio.hpp) from the badge change the weights
   of paths through mapped tunnels. The [tunnel model](../tools/ridebook/portal_factor.hpp) also allows for antenna shielding.
   The [terrain check](../firmware/atlas_pro/src/flash_skyline_device.inc) compares received directions with horizons on exposed track.
   It uses a timed route at least 12 seconds after a fix. Endurance skips the terrain check.
   Both checks update the [same motion and departure probabilities](../tools/ridebook/rail_fusion.hpp).
5. A phone miss supplies a clock reply. The badge can use received ranges and sky reports during a miss.

### Collect orbits on the badge

Rail Sidecar 1.11 keeps a week of [predicted GPS orbits and clocks](https://github.com/badriram/open-extended-ephemeris).
[Android](../android/rail-sidecar/src/org/railbadge/sidecar/OrbitJob.java) schedules a daily download after pairing.
The [network constraint](https://developer.android.com/reference/android/app/job/JobInfo.Builder#setRequiredNetworkType(int)) permits Wi-Fi and mobile data.
The worldwide metadata and GPS binary use about 222 kB per update.
The phone verifies the dates, all 84 time slots, satellite IDs and both checksums of each record.
It replaces the previous file only after these checks. A failed transfer keeps the previous week available until expiry.
The phone uses the same public URLs for all riders. **Forget** cancels the scheduled jobs.

The phone listens for [live GPS broadcasts](https://gssc.esa.int/navipedia/index.php/GPS_Navigation_Message) during ordinary searches.
Allow up to 25 seconds per automatic search and 45 seconds per manual search.
The total allowance is 90 seconds per rolling hour. Orbit collection uses this same listening time.
**Sync clock** sends a cached forecast with the phone GPS idle.
A cold start on an ordinary map can request one such sync.
Subsequent position requests ask for a new slot when the existing slot has less than 50 minutes of coverage left.

The [phone](../android/rail-sidecar/src/org/railbadge/sidecar/AssistSignals.java) sends groups of encrypted writes.
Every write carries the request ID. The target byte uses bit 6 for measured signal frames.
The low five bits select the raw profile. Profile 25 uses the original position reply.
Profile 24 adds dated observations. Profile 23 also permits forecasts in a clock or position request.
The [forecast transport](../android/rail-sidecar/src/org/railbadge/sidecar/OrbitForecast.java) selects the closest two-hour reference.
The [badge](../firmware/atlas_pro/src/phone_forecast.h) installs a complete set as one unit.
A link with a 247-byte MTU needs 17 writes for 32 satellites. A default MTU needs 193 writes.
Measured signals have priority. A partial set leaves the previous set intact.

| Frame | Content |
| --- | --- |
| `20–22` hex | A [GPS L1 C/A message](https://developer.android.com/reference/android/location/GnssNavigationMessage) in three parts. The badge checks subframe, issue, health and age. |
| `23–24` | Measurement age, approximate UTC and one row per satellite. Each row has [transmit time](https://developer.android.com/reference/android/location/GnssMeasurement#getReceivedSvTimeNanos()), time offset, uncertainty, C/N₀, range rate and rate uncertainty. |
| `25–26` | A sky report from all constellations. Count each satellite once. Keep an explicit empty report separate from a missing report. |
| `27` | Retry header, 16 bytes: request ID, satellite count, 32-bit age in milliseconds, UTC seconds and milliseconds. Follow with `24` rows. |
| `27–29` | Earlier versions: 15-byte provisional header and extended collection. |
| `2A–2B` | Cached GPS sample. Header: UTC seconds, milliseconds, 32-bit age in ms. Body: latitude, longitude, radius, speed and bearing. |
| `2C` | Start of the forecast week and selection time in UTC seconds, then the record count. |
| `2D–32` | Six fragments of a CASIC GPS ephemeris for a small MTU. |
| `33` | One or two complete 82-byte CASIC GPS ephemerides. |

The [badge range model](../tools/ridebook/phone_orbits.hpp) uses a valid live issue first.
For a forecast, it checks absolute time, including the GPS week boundary.
Each satellite contributes its accuracy index and an allowance for clock drift.
Use `forecastScale` and `clockDrift` in `RangeNoise` to tune these contributions.
The code calculation adds both error variances to the measurement variance.
A forecast describes the satellite. The phone measurement supplies the evidence about the train.
Version 1.11.1 saves the forecast records in `assistReply.forecastCasic` during recording.
Use the paired `assistEnd` event to check delivery.

The [L76K startup aid](../firmware/atlas_pro/src/receiver_aid.h) requires a verified CASIC receiver and a valid clock.
It sends AID-INI with GPS time. A measured position, when available, includes an allowance for travel.
It waits 300 ms before the first orbit record. It sends subsequent records at intervals of at least 25 ms.
See the [cold and hot restart measurements](gnss-acquisition.md#l76k-restart-tests-15-december-2026).
A later position updates AID-INI once. The receiver keeps the same orbit records.
A local fix stops the transfer. Receiver configuration and stored settings stay unchanged.
Use USB command `v` to read `init_ack`, `eph_ack` and `nak`. Measure acquisition time separately.

The [badge decoder](../firmware/atlas_pro/src/phone_signals.h) retains matching subframes and complete orbits in PSRAM.
A controller shutdown or light sleep preserves them. After a reset, the badge restores valid broadcasts from device preferences.
With SD ride recording active, the [cache writer](../firmware/atlas_pro/src/phone_cache_device.inc) saves the current forecast during a log flush.
It alternates between `FIELDLOG/GPS0.EPH` and `FIELDLOG/GPS1.EPH`. This shares the card power cycle with the log.
At startup, the badge checks the CRC, orbit records and dates. It uses the newest valid slot.
The phone keeps all 84 slots for offline use.
The badge retains up to 64 raw epochs across requests in PSRAM. A later orbit can complete an earlier pair.
The [range bank](../firmware/atlas_pro/src/card_ranges.h) retains up to 64 complete epochs or 384 channels per leg.
It waits for a service and position prior, then scores the original measurements on the route.
A route rebuild uses each retained group once. An existing route keeps the effects of earlier groups.
A full buffer replaces its oldest group. Check `expired`, `evicted` and `unrecorded` on USB.
The [ride file](offline-flight.md#replay-inputs) retains the original inputs for a later replay.
The [orbit calculation](../tools/ridebook/phone_orbits.hpp) uses satellite time and Earth rotation.
It removes one receiver clock error and one drift for each simultaneous group.
One GPS signal alone gives zero range contrast. Two give one difference. Three give two.
The calculation also integrates a common height error and the error in the train velocity along the track.

The [rail update](../firmware/atlas_pro/src/phone_fusion.h) uses the current timed route cells, including dwell phases and alternative routes.
It integrates each range likelihood over each cell. The branch odds receive the same marginal likelihood.
The receiver uses GPS L1 C/A for ranges. Signals from all systems contribute to tunnel reception and terrain contrasts.
An explicitly listed satellite with zero strength gives weak evidence of a shadow when other satellites have reception.
The code reduces the weight of correlated samples.
For a known phone solution at a separation of t seconds, multiply the range power by `1 − exp(−0.5 (t / 0.75)²)`.
An exact repeat contributes zero additional weight. A network location has a separate error model.
A later position can still share errors with earlier updates. Check this dependence with independent observations.
For a time before the active anchor, the estimator uses the earlier position and speed range of each motion cell.

In **Between trains**, a GPS or network position supplies the horizontal prior.
Score the code differences on 144 points in the plane. Integrate the common height error.
A pair can move the centre in one direction. Keep the larger horizontal variance for the circular approximation.
Keep at least the prior width for two signals. Keep the growth clock tied to the last position.
Range rates remain available in the file. The train model uses them with a known track direction.

### Partial GPS code times

Sidecar 1.21 sends each locked GPS L1 C/A signal once per measurement.
The [Android time field](https://developer.android.com/reference/android/location/GnssMeasurement#getReceivedSvTimeNanos())
can contain only part of a millisecond or part of a navigation bit.
The `STATE_MSEC_AMBIGUOUS` flag can also occur with a time of week.
A code repeats every millisecond. Each possible whole millisecond adds 299,792.458 m to the range.

* Frame `24` keeps the original nanoseconds in bits 0–49. Bit 50 indicates a missing time of week.
  Bit 51 records the millisecond ambiguity flag. The other fields keep their previous format.
  Older firmware skips each tagged channel. An earlier app supplies complete times only.
* The badge uses complete times first. For partial signals it uses a common approximate transmit time
  to calculate satellite positions. The median comes from complete times, then from coarse times.
  The fallback uses phone UTC and 75 ms of signal travel. Bit 52 in the ride record identifies this fallback.
* The [phase calculation](../tools/ridebook/phase_fit.hpp) places range residuals on a circle.
  The circumference is one code period. The weighted spread stays the same for each possible whole cycle.
  A common receiver clock rotates all points together. The calculation integrates a shared height error and
  an error in orbit time. Each satellite's radial velocity converts the time error into a range error.
  Complete signals supply one reference with their remaining clock and height uncertainty.
  Range rates keep their own common drift. One signal alone supplies zero range contrast.
* Initial `RangeNoise` settings: `phaseM` adds 35 m in quadrature. `coarseSeconds` is 0.025 s and
  `wallSeconds` is 1 s. `phasePower` multiplies the extra code contribution by 0.5.
  The [common power and timing rules](../tools/ridebook/phone_orbits.hpp) apply to the group.
  Use held-out trips to check the settings.

Use the [paired recording check](field-twin.md#check-a-recording) for delivery.
To estimate availability with an earlier app, run `python3 tests/check_code_locks.py "$PHONE"`.
The test uses the recorded Assist callbacks and acknowledged forecast pages.
It separates immediate pairs from groups that need a later page. It checks the replay of each resolved group.
The simulation assumes delivery of each extra Bluetooth write and a single continuous leg.

### Verify the forecast link

Run the [wire test](../tests/check_gps_forecast.py) with a generated GPS week.
Add `--week` for each saved pair of publication files.
The test checks three Bluetooth packet sizes, interrupted transfers, satellite clocks, range uncertainty and receiver frames.

```sh
python3 tests/check_gps_forecast.py
python3 tests/check_gps_forecast.py --week gps-7d.json gps-7d-casic.bin
```

On 15 December 2026 the Pixel sent 32 orbit records to the badge over Bluetooth.
The L76K acknowledged the time and position hint and 31 records. It rejected one record.
After a badge restart, the L76K rejected all 32 repeats of the same slot.
At 09:00:17 UTC the badge restored 32 records from the SD card after a firmware update.
The L76K rejected the repeated slot again. At 09:00:50 UTC **Sync clock** delivered the next slot.
Bluetooth was active for 3.58 seconds. The L76K acknowledged the time hint and all 32 new records.
The CASIC acknowledgement identifies the message type. The reason for the first rejection remains unknown.
The badge uses its own copy for range calculations.

At 08:56 UTC a 15-second phone search supplied four groups of simultaneous code measurements and three sky reports.
The phone reported zero fixes and zero live broadcast fragments. All four groups gave range differences with the forecast.
The badge reported `ready=32 epochs=4 pairs=4 used=0`, `lost=0` and `predicted_pairs=4`.
The bench test had no active timed railway path. The `used` counter counts updates to such a path.
See the [outdoor startup times](gnss-acquisition.md#cold-starts) with this forecast and fresh broadcast data.

### Check the contribution of raw measurements

At 09:11 UTC on 15 December, a second indoor search supplied five more groups with usable range differences.
The two searches at 08:56 and 09:11 gave nine groups in total. Both returned a clock reply.
All nine groups used forecast orbits. The badge had zero active timed paths.
A timed path can come from automatic matching or a rider selection.

Use one continuous recording and one known service per run of the [range replay](../tests/range_replay.py).
Supply the [atlas and caches](europe-badge.md#build-the-flash-cache) for the service date.
The reader uses the first position with speed and direction in each 30-second UTC interval.
The badge's moving search checks the position and lists the possible services.
The replay selects the first occurrence of the specified service number.
Each comparison starts again from that one position. All cases share the same train and starting measurement.

```sh
sogotf --cpu shared --threads 1 --approx-execution-time 90 -- \
  env PATH=/usr/lib/ccache/bin:$PATH JAVA_TOOL_OPTIONS="-XX:ActiveProcessorCount=1 -XX:+UseSerialGC" \
  python3 tests/check_europe_badge.py "$EDITION" --cache "$CACHE" --fast "$FAST" \
  --ranges --journey "$LOG" 'IC 641' 2026-12-13T15:04:00Z 2026-12-13T19:07:00Z
```

The [test](../tests/rail_range_replay.h) withholds later positions from the train model.
After 120 seconds it gives the model one of four inputs:

1. Let the train model run on the initial measurement and the timetable.
2. Use the strongest two GPS L1 signals with valid orbits at the first available epoch.
3. Use all eligible GPS L1 signals at that epoch.
4. Use all eligible epochs for 15 seconds. The usual range model reduces the weight of correlated epochs.

The replay uses the Sidecar packet encoder, badge decoder and onboard range calculation.
It uses the broadcast orbits received in the selected interval up to each raw callback.
It also reads the CASIC forecast pages in the recorded Assist replies, including a valid page from before boarding.
A page becomes available at its reply. A valid broadcast orbit takes priority for that satellite.
The continuous receiver can collect more broadcasts than Assist. The replay measures the value of the available signals.
Use the [link counters](#measure-an-assist-search) to measure delivery during real requests.

Score each distribution against the first available reference from 150 to less than 180 seconds after the start.
The default reference is a later phone position with a reported radius up to 25 m.
For a separate receiver, add `--ride FILE` for each simultaneous badge boot.
The reader uses local measurements and excludes positions supplied by the phone.
Lower [energy scores](offline-flight.md#score-the-position-distribution) are better.
The score includes uncertainty in the reference measurement. Report results from complete sets of four predictions.
Nearby tests share part of the trip. A later phone position can share errors with earlier raw measurements.

#### IC 641, 13 December 2026

See the [paired calibration results](rail-reception.md#calibrate-running-speed-after-a-measured-position) for the current model.
The following table gives the earlier control.

The replay used the 15:04–19:07 UTC train interval. The movement search used edition 19.
The recording supplied 9,900 measurement epochs with at least two valid orbits.
Each input included code times and available range rates. The range calculation removed the common clock error and drift.
Each update used the same route branches, stop times and motion cells as the live map.

| Input after two minutes | Mean energy, badge (m) | Median marker error, badge (m) | Mean energy, phone (m) | Median marker error, phone (m) |
| --- | ---: | ---: | ---: | ---: |
| Initial position and timetable only | 216.9 | 183.8 | 480.0 | 424.4 |
| Two satellites, one epoch | 153.6 | 115.1 | 342.4 | 262.9 |
| All satellites, one epoch | 142.7 | 110.8 | 287.1 | 176.0 |
| All satellites over 15 s | 101.6 | 76.1 | 190.3 | 107.3 |

The badge supplied later references for 32 moving starts. Of these, 22 had usable range bursts.
All 22 matched the train and supplied four scores. One pair improved the score in 17 cases.
The 15-second burst improved it in 18 cases. The badge fixes came from short intervals near the ends of the selected train leg.

The phone supplied later references for 180 moving starts. Of these, 160 had range bursts and matched the train.
The scorer obtained four complete results in 145 cases. The burst improved the score in 119 cases.
Only one of these 145 bursts coincided with a complete loss of phone fixes.
In that case, the distance from the marker to the later phone reference fell from 1,031 m to 703 m.
Collect more cases during poor reception. Use a separate receiver for the reference when possible.

### Verify live broadcasts

Run this check on consecutive recordings from a single phone boot:

```sh
python3 tests/check_phone_orbits.py /private/open.jsonl.gz /private/short.jsonl.gz /private/indoor.jsonl.gz
```

On 14 December the Java encoder and C++ decoder matched the Python reference on 460 epochs and 2,612 signals.
The largest difference in computed satellite coordinates and clock correction was below 0.001 m.
This checks the numerical implementation. It measures satellite coordinates, separate from train position accuracy.
The European SD replay used simulated codes for a point 10,607 m along a real route.
The median moved from 7,283 m to 10,409 m. A second check changed the odds between two resident services.
Check `PHONE signals` and the [type 19 counters](offline-flight.md#use-the-observations) on the physical link.
At 17:25 UTC on 14 December the badge received two GPS subframes, six code epochs and three sky reports.
It accepted a position with a reported radius of 43.5 m. The orbit cache had zero complete sets.
The badge reported zero lost queue frames. This test confirms transport of partial data.
At 17:42 UTC an automatic request returned the phone clock alone. At 17:52 a second automatic request supplied one subframe,
seven code epochs and three sky reports. At 18:03 the badge accepted a fix with a reported radius of 49.5 m.
That exchange supplied one subframe, seven code epochs and three sky reports. The count of complete orbits stayed at zero.

The first two exchanges with broadcasts completed Bluetooth authentication near second 42 of a UTC minute.
With GPS 18 seconds ahead of UTC, this aligns with the start of the 30-second broadcast cycle.
Subframe 3 ends at second 00 or 30 of each minute. Both exchanges closed before second 00.
The third exchange with broadcasts also fell between these boundaries, from 18:03:07 to 18:03:24 UTC.
In the earlier Pixel recording, 256 GPS messages arrived 123 to 278 ms after their broadcast end.
This comparison uses elapsed time anchored to GPS fixes. The phone wall clock ran about 2.39 seconds ahead.
The alignment suggests a missed opportunity for subframe 3. The installed counters give only totals.

During the [outdoor receiver check](field-gnss.md#outdoor-result-14-december-2026), the badge had a local 3D fix.
At 18:18, 18:21 and 18:26 UTC the phone sent its clock within three seconds of authentication.
Each independent request ended before the 15-second reception check.
At 18:24 the manual request supplied a position with a reported radius of 17.88 m.
It also supplied one group of satellite times, two sky reports and zero broadcast subframes.
The badge kept its newer local fix. The phone session ended after 8.65 seconds including Bluetooth discovery.
These data establish a working measurement link.

At 19:23:08 UTC, the phone authenticated and started an orbit search.
At 19:23:24 the badge received the extension flag. At 19:24:10 the badge reported:

| Received by the badge | Count |
| --- | ---: |
| Broadcast subframes | 11 |
| Valid GPS orbits | 2 (G10 issue 75, G23 issue 214) |
| Code epochs with two or more observations | 53 |
| Epochs with usable satellite pairs | 12 |
| Epochs applied to a timetable path | 0 |
| Sky reports | 11 |
| Lost queue entries | 0 |

G18 supplied subframe 2 of issue 26. The phone supplied positions with reported radii of 12.25 m and 9.75 m.
The badge accepted both. The stationary test confirmed range preparation. A moving test needs a service with route geometry.
The application kept the orbits in PSRAM until a firmware flash.

The separate request at 20:14:13 and the manual request at 20:19:06 fell within the previous phone reservation.
The automatic request returned a clock. The manual request supplied a position with a reported radius of 23.50 m and one sky report.
A newer local measurement had reached the badge. The recorder kept the older phone fix in a type 19 row.
The next phone orbit allowance was due near 20:24:09 UTC. The badge has a separate timer for independent requests.

The reset at 20:25 UTC restarted that badge timer. The last recorder status before reset showed 1,203 verified SD rows
and 19 pending rows. Treat the tail of that stationary interval as incomplete.
Before a bench reset, send `l` and check the exact `pending` field of `SDRIDE`.
The separate `lost_pending` field counts earlier write losses.

At 20:25:55 the phone authenticated. It supplied an early fix at 20:26:03 and confirmed orbit collection at 20:26:10.
At 20:26:56 the badge had 16 subframes, 11 sky reports and three complete orbits.
G10 had issue 87, G23 had issue 215 and G27 had issue 15. G32 supplied subframe 1 of issue 74.
All 52 code epochs yielded two or more usable satellites in [range preparation](../tools/ridebook/phone_orbits.hpp).
The queue reported zero losses. The badge had local fixes and the train path was empty.
It recorded both phone positions, with reported radii of 23.00 m and 0.51 m.
Newer local measurements prevented both from entering the live motion update.
The recorder verified the next SD batch at 20:27 UTC.

### Cache and late position checks, 14 December 2026

At 20:44 UTC the upgrade read 18 broadcast records from the SD journal.
It saved three complete orbits and the first G32 subframe in 344 bytes.
At 20:51 UTC the second boot reported `PHONE cache restore=1 ready=3`.
All four satellites had the same issues and parts as before the upgrade.
The next request supplied one usable range pair and zero new broadcasts.
The badge had a newer local fix. It reported `radius=15.88 age_ms=1159 accepted=1` and `delayed=1`.
The stationary test had zero active train paths.

The [Europe replay](../tests/test_europe_badge.cpp) supplied a phone fix one second behind the latest badge fix.
The median moved from 1,117.66 m to 1,114.15 m. The trip clock stayed at 1,000 ms.
A second delivery of the same observation left the median unchanged.
A delayed set of satellite measurements then moved it to 1,113.95 m.
The same test applied a late satellite count once across two deliveries.

### Indoor overnight check, 14–15 December 2026

The USB log covered 21:57:40 to 06:00:00 UTC. The badge had USB power and the phone ran Assist.
Exclude the Walensee replay from 22:10:04 to 22:11:40 UTC from receiver results.

- The phone authenticated and replied in 40 of 44 automatic requests. Median authentication time was 2.14 seconds.
  Each of the four discovery timeouts had a successful next request. The last retry finished at 06:18:53 UTC, after the test.
- The badge recorded 895.2 seconds of Bluetooth activity (3.1% of elapsed time).
  All 44 windows ended with the controller off. The log showed zero restarts and zero signal queue losses.
  Radio time measures activity. A battery test needs a separate energy measurement.
- The 115,200 baud badge receiver reported zero live fixes and zero checksum errors.
  In 5,605 of 5,760 signal reports, at most one satellite reached 25 dB-Hz.
- At 00:39:04 UTC the badge accepted a phone fix with a 107 m radius.
  At 00:49:06 UTC it accepted a different cached observation with a 122.5 m radius and an age of 603 seconds.
  Both measurements came from the same short reception period. The other 39 history packets repeated known observations.
- The phone supplied 113 raw epochs, 96 sky reports and seven navigation subframes.
  The five complete orbits from the outdoor session expired between 23:57 and 00:08 UTC.
  One request extended to collect orbits. The new subframes supplied partial sets for three satellites.
  One epoch had a usable range pair. The stationary test had zero active train paths for a range update.

### Compare a seven-day forecast with the overnight broadcasts

The host used the [14 December forecast](https://github.com/badriram/open-extended-ephemeris/tree/1a90b9b056d20884a4cac6aacd2682fd260aeea1).
The forecast started at 10:14:42 UTC. Its inputs include [CODE orbit predictions](https://doi.org/10.48620/97774) and IGS broadcasts.
The GPS file (`gps-7d-casic.bin`) contained 84 sets of 32 records at two-hour intervals.
Both checksums passed for all 2,688 records (220,416 bytes).
The reference used [IGS broadcasts from BKG](https://igs.bkg.bund.de/root_ftp/IGS/BRDC/) for days 348 and 349 of 2026.

The host sampled every five minutes from 22:00 to 05:55 UTC.
Each site had an assumed ellipsoid height of 20 m.
For each source, select the closest valid orbit to the sample time less 75 ms.
Use the [L1 calculation](../tools/ridebook/phone_lnav.py) to subtract the satellite clock correction from the geometric range.
Take each pair of satellites at least 10° above the reference horizon.
Compare the range difference from the forecast with the range difference from the broadcasts.

| Site (latitude, longitude) | Pair samples | Median absolute difference | 95th percentile |
| --- | ---: | ---: | ---: |
| Nice (43.70, 7.26) | 3,398 | 0.51 m | 5.32 m |
| Paris (48.857, 2.352) | 3,301 | 0.48 m | 5.19 m |
| London (51.507, −0.127) | 3,309 | 0.47 m | 5.14 m |

All 665 differences above 5 m involved G03.
At 02:00 GPS time, the forecast gave G03 an accuracy index of 3. All other satellites had index 0.
Keep the accuracy index, forecast time and source for each satellite.
Include their effect in the range uncertainty. Pairs that share a satellite also share its forecast error.

This comparison measures agreement between two orbit and clock models.
It assumes a clear sky. The indoor reception counts above come from a separate test.

### Check an earlier short session

In Rail Sidecar 1.9.2 through 1.10, check the Assist notification for the reason for a short session.
Record with Assist to save an `assistOrbitPause` event during a pause.
The event has a reason and the remaining reservation in milliseconds.
The reader counts `orbit_pause_budget`, `orbit_pause_battery` and `orbit_pause_unknown` separately from position searches.

The host replay passed 257 GPS subframes from three Pixel recordings through the Java encoder and the badge decoder.
All 40 bytes of each message matched the original in the new ride records. The replay matched 2,612 signals in 460 epochs.

In the USB profile build, send `h` to open the Phone screen.
Send `Y` once to operate **Request GPS fix**. The phone must be paired and Assist must be enabled.
The request uses the standard phone position and orbit allowances.
Wait for `PHONE radio off` before changing screens. Send `g` to return to the live rail map.

After a change, the badge saves the [checked orbit cache](../firmware/atlas_pro/src/phone_cache.h) in device preferences.
It saves the active issue, incoming parts and remaining collection interval.
At boot, the badge uses UTC to restore the age of each part. It checks the issue, orbit time and clock time again.
With an empty preference store, the upgrade checks up to three recent SD sessions.
It reads the last 2,048 rows of the last segment in each session.
Broadcast recovery needs a valid phone clock record with the same boot ID and request ID.

Use USB `v` to read the current cache. For example,
`PHONE orbit G07 issue=32 parts=1-3 active_issue=31` means GPS satellite 7 supplied subframes 1 and 3 of issue 32.
Subframe 2 can complete this set in a later request. Issue 31 still supplies usable orbital parameters.
An active issue of `-1` means the badge needs a complete, valid orbit for this satellite.
With ride recording enabled, the badge saves the original 40 bytes of each complete subframe.
Use the [type 20 reader](offline-flight.md#use-the-observations) after a journey. Each saved subframe costs 80 bytes.
Use [short GPS tests](../android/rail-sidecar/README.md#test-short-gps-requests) to record raw data for the [replay](../tools/ridebook/phone_assist.py).

## Pixel 10a short requests, 14 December 2026

The recording closed normally after 2 h 18 min. The phone completed twelve 15-second requests.
The median interval between starts was 10 min 30 s. The longest interval was 17 min 19 s.
Android started the GPS engine for each request. The app used the elapsed clock to check delivery.

| Requests | Result |
| --- | --- |
| 1–6, 8 | The raw callbacks contained zero signals. |
| 7 | Two GPS satellites. Four simultaneous L1 C/A time differences. Zero fixes. |
| 9–12 | A fresh fix with a reported radius of 25 m or less in each request. |

The median first response was 6.58 s at 100 m and 7.58 s at 25 m.
All four requests with fixes met the 25 m limit within 8.86 s.
The badge serial log showed zero fixes in each of those four windows.
The serial log covers eleven of the twelve requests. Request 8 fell in a gap.
The phone cache held zero new fixes that met both the ten-minute and 100 m limits.

The phone wall clock ran about 2.27 s ahead of GPS after correction for delivery time.
Use GPS UTC and the elapsed clock for delivery. The median callback delay was 59 ms.
The 68 nonempty raw epochs had distinct receiver times.

### Check the energy budget

The test requested 180 s of GPS. Stopping at the first response rated 25 m or better
would have used 150.74 s. A second rule reduced this to **80.74 s** in replay:
stop at five seconds if the receiver has sent at least two empty measurement callbacks
and the app has received zero signals, zero listed satellites and zero fixes rated 1 km or better.
Keep listening when callbacks have yet to start. This retained all four 25 m successes
and the request with only two satellites. Test this rule on a moving train before deployment.

The gauge fell by 577.5 mAh in 8,206.71 s between the first and last starts.
Only two starts had the screen off. The gauge includes all phone activity.
Measure a matched screen-off interval with the app stopped to estimate the extra cost.
The replay measures request duration. Receiver startup and shutdown also use energy.

### Check the two-satellite request

The receiver supplied the time of transmission for both signals but omitted its full clock bias.
For simultaneous observations, subtract the two Android timing equations.
The common receiver time and bias cancel. Use the same frequency and code type.
For signals A and B the difference in metres is:

```text
c × ((transmit_B − transmit_A) + (offset_A − offset_B)) × 1e−9
```

All times in parentheses are in nanoseconds. Wrap the transmit difference at half a GPS week.
Add satellite clock correction A and subtract correction B. Compare with the difference of the
two geometric ranges, including Earth rotation during flight. The approximate 75 ms transit time
in the reader supplies a UTC label only. See Android
[transmit time](https://developer.android.com/reference/android/location/GnssMeasurement#getReceivedSvTimeNanos())
and [measurement offset](https://developer.android.com/reference/android/location/GnssMeasurement#getTimeOffsetNanos()).

The short samples supplied 21 GPS navigation messages. Zero satellites had complete orbit data.
For a retrospective check, use a local [BKG broadcast file](https://igs.bkg.bund.de/root_ftp/IGS/BRDC/2026/348/)
in [RINEX 3.05 format, table A6](https://files.igs.org/pub/data/format/rinex305.pdf).
The reader checks GPS health, issue, week and fit time. It keeps this source separate from phone reception.

```sh
python3 tools/ridebook/phone_lnav.py /private/rail-test-trial.jsonl.gz \
    --rinex BRDC00WRD_R_20263480000_01D_MN.rnx.gz --stationary --max-fix-accuracy-m 25
```

The stationary check assumes the phone stayed in one place. It uses the coordinate-wise
median of the 32 qualifying later fixes in Earth-centred coordinates.
Under that assumption, the four absolute range-difference residuals had a median of 25.34 m.
The second BKG file, with the `_S_` suffix, gave 25.58 m.
These are residuals along one measurement direction. Several railway positions can give the same value.
The four observations span three seconds and share the same two satellites.

### Pixel orbit cache check, 14 December 2026

The [open-sky recording](../android/rail-sidecar/README.md#test-a-local-orbit-cache) lasted 7 min 55 s.
The phone collected complete orbits for five GPS satellites in 32.44 s and a sixth in 86.44 s.
The short test started 2.84 s after the recording ended. It contained one 15.02 s request.
Android already had a cached position from 3.61 s before the request.
The first fresh fix arrived at 5.44 s. Android reported a horizontal radius of 16.84 m.

The short recording alone supplied zero complete orbits. The host replay added only the earlier navigation messages.
It used the orbits available at each callback. The first three sets of raw measurements lacked the receiver clock bias.
The solver started at the centre of the Earth and used range differences to cancel that bias.
It calculated each position from one set of signals, independently of the railway and all phone positions.

| Time after request | Matched satellites | Horizontal difference from first fresh fix | Absolute range-difference residual for strongest pair |
| --- | ---: | ---: | ---: |
| 1.85 s | 5 | 3.82 m | 4.67 m |
| 3.52 s | 6 | 31.00 m | 2.28 m |
| 4.52 s | 6 | 16.23 m | 5.72 m |

The first raw position preceded the fresh fix by 3.59 s. The comparison assumes the phone stayed still during the request.
The same receiver supplied both results. The table measures agreement. A pair constrains one difference in distance.
### Indoor test, 14 December 2026

The next recording lasted 61 min 22 s. Four of the five requests started with the display off.
Android supplied zero fixes. The 53 distinct measurement epochs included 11 sets of simultaneous GPS L1 times.
Four requests had a pair of times. The short recording supplied only two navigation messages.

The host used the six earlier orbits for the same phone boot. Three requests had at least one pair with valid orbits.
All six sets below arrived before the 15 s deadline. A 10 s limit would have lost all six.
The fifth request met the five-second stop rule for empty callbacks. This reduced the replay budget from 75 to 65 s.

| Request | First pair with orbits | Sets of measurements | Largest satellite count with orbits | Absolute range-difference residuals, m |
| --- | ---: | ---: | ---: | --- |
| 1 | 11.17 s | 3 | 4 | 14.67, 0.55, 0.46 |
| 2 | 12.73 s | 2 | 2 | 14.31, 3.64 |
| 3 | 14.02 s | 1 | 2 | 22.30 |

For a trial near the earlier recording site, run:

```sh
python3 tools/ridebook/phone_assist.py --trial /private/rail-test-trial.jsonl.gz \
    --seed /private/rail-open-sky.jsonl.gz --near-seed
```

The check uses the coordinate-wise median of earlier fixes with ellipsoid height and a reported radius of 25 m or less.
It scores the strongest available pair after the orbit match. The comparison includes any movement between recordings.
The local slope in the most sensitive horizontal direction was 378–461 m of range difference per kilometre.
Travel at right angles to that direction gives almost zero change. Compare all candidate track positions with the same observation.
Adjacent measurements often share both satellites. Count each request separately when you assess the benefit.

The median interval between starts was 14 min 51 s. The longest interval was 17 min 19 s.
The charge counter fell by 137.5 mAh in 57 min 30 s. This includes all activity on the phone.
A matched idle run and a test with the Bluetooth link are necessary to measure the cost of assistance.

## Continuous phone recordings, 13 December 2026

The 13 December check used ten badge boots and the long phone recording.
The morning window was 09:30:47–12:15 UTC. The afternoon window was 15:04–19:07 UTC.
These windows separate the train observations from the Milan walk and the initial unexpected delay.
Each window starts with an empty satellite orbit cache.

For this test the badge needs one minute of consecutive radio reports with GPS quality zero.
Ask if the marker is missing or the recorded spread reaches 300 m. After ten minutes of loss, ask at any spread.
A gap over 16 seconds, a clock step, a fix, sleep or a new trip restarts the loss interval.
Keep at least 600 seconds between requests across all boots. Give each request 15 seconds.
The request times depend only on previous badge observations. The recorded forecast stays fixed during this comparison.

| Observation | Morning | Afternoon |
| --- | ---: | ---: |
| Seconds between adjacent badge reports with quality zero | 6,004 | 11,675 |
| Of these, seconds with a phone fix rated 100 m or better | 1,227 | 8,264 |
| Seconds with two GPS L1 code measurements and earlier matching broadcasts | 1,169 | 7,839 |
| Of these, seconds with a pair during an unsolved receiver clock | 362 | 225 |
| Seconds with a usable pair after 30 s without a phone fix rated 100 m or better | 248 | 33 |
| Requests | 12 | 22 |
| Requests with a new fix rated 25 m or better | 0 | 12 |
| Requests with a new fix rated 100 m or better | 4 | 19 |
| Requests with a new fix rated 1 km or better | 5 | 19 |
| Requests with a new 100 m fix after masking the first 5 s | 4 | 17 |
| Requests with an earlier 100 m fix in the cache simulation | 9 | 22 |

The phone tracked continuously. These counts measure opportunities in that recording.
The accuracy limits use the reported horizontal radius. A second receiver or a known stop is necessary to measure the true error.
A new fix must have both its measurement and its delivery inside the request window.
The cache simulation uses an earlier fix from the current loss interval, after the previous request and at most ten minutes old.
The real cache depends on other apps and the receiver history.

In the initial timing replay, 45 seconds of listening gave six morning and 19 afternoon windows with a 100 m fix.
The longer requests used three times the receiver budget. Choose a short first request.
Test a longer one when the expected benefit is high and the sky is open.

### Age the measurement on its train

Use `--single-phone-fix` with the [phone forecast test](offline-flight.md#check-a-forecast-against-the-phone).
This adds a `single` group. It clears motion, stop and traffic history before each phone fix.
Both groups have the same dated train identity, starting measurement, timetable, line profile, subsequent radio reports and target.
The phone supplies the position and speed at the start. The next phone position serves as a held-out check.
This experiment measures the forecast after one input. It leaves service identification and the effect of Bluetooth delivery for separate tests.

The table gives median marker disagreement in map metres for the afternoon window.
The history column uses available phone observations at intervals of at least 2.5 seconds before the start.
Both the starting and target fixes need a reported radius of 25 m or less.

| Age at target | Pairs | One phone fix, m | Phone history, m |
| --- | ---: | ---: | ---: |
| 30 s | 200 | 71 | 65 |
| 2 min | 59 | 810 | 338 |
| 5 min | 28 | 1,255 | 1,247 |
| 10 min | 14 | 1,571 | 2,114 |

At ten minutes, the mean disagreement after one fix reached 3,972 m.
The long intervals have few independent samples. Keep useful past observations.
Set the next deadline from the train hypotheses and the precision needed for the map.

### Two satellites

The test uses the [GPS L1 code checks](../android/rail-sidecar/README.md#test-the-value-of-two-signals).
For the 15-second requests with a 25 m limit, seven morning and seven afternoon misses had a raw pair.
With all earlier broadcasts available, four and seven respectively had orbits for both signals.
With broadcasts from the short requests alone, **zero** of those misses had a complete pair of orbits.
At the 100 m limit, three morning misses had a pair. Earlier broadcasts supplied the orbits for two.

In the original replay, the reader required a solved receiver clock.
It counted 35 seconds with a matched pair after 30 s without a 100 m fix.
The revised replay counts **281 seconds** across both windows. Several epochs can fall in one second.
This measures availability. Check uncertainty and agreement before using a pair to move the marker.

The [GPS navigation message](https://gssc.esa.int/navipedia/index.php/GPS_Navigation_Message) has three relevant six-second subframes.
The satellite repeats them every 30 seconds. A 15-second window can miss part of the set.
The replay admits a subframe after six seconds in a window. It combines matching issues across windows.
The satellite health, orbit age, clock age and week checks apply at the measurement epoch.
The reader checks the callbacks in receipt order. The [full-line experiment](../android/rail-sidecar/README.md#replay-gps-ranges-from-the-phone-alone) also permits later broadcasts for retrospective analysis.

For live use, [keep the recent orbit and clock data on the badge](#collect-orbits-on-the-badge).
The offline terrain horizon and long-range sky forecast give direction information for the shadow model.

When a full fix is poor or missing, use the [range factor](rail-fusion.md#use-partial-satellite-ranges-as-evidence-for-track-positions).
The phone sends measurement times and uncertainties. The badge computes corrected range differences and satellite coordinates.
For two signals, compare the measured difference with the difference in geometric distances from **each** candidate railway position.
The common phone clock error cancels. A track almost perpendicular to the difference of the sight lines gives little information.
Keep all supported peaks. For more signals, fit one receiver clock term to all ranges together.
Use one observation factor for the epoch. A phone fix and the ranges that produced it share errors.
In the earlier full-line test, the strongest pair gave 25 m median disagreement but 98 of 506 estimates were at least 1 km away.

### Repeat the check

Use one `--ride` for each boot. Supply `.ride` files or individual SD session directories.
Use a separate command for each train interval. The end time is exclusive.

```sh
python3 tools/ridebook/phone_assist.py /private/rail-trip.jsonl.gz \
    --ride /private/first.ride --ride /private/second.ride \
    --window-utc 2026-12-13T15:04:00Z 2026-12-13T19:07:00Z \
    --spacing-s 600 --duration-s 15
```

Read `assist_60m` to check the former 60 m acceptance limit against a continuous recording.
The reader counts a new fix only if both measurement and delivery occur in the window and its age is at most five seconds.
For the remaining requests, the counts can overlap. A request can have a coarse position and two satellite signals.
The cache estimate uses the latest eligible GPS position since both the start of the outage and the previous request.
A continuous recording gives the receiver more time to acquire signals than a short request.

The `sky` counts use [Android satellite status](https://developer.android.com/reference/android/location/GnssStatus).
Count each constellation and satellite number once per callback. Keep positive signal levels.
Use directions with a valid azimuth and an elevation between the horizon and the zenith.
A missing report and a report with zero received signals have separate counts.
The short GPS test reports the same check in `sky_without_60m_fix`.

### Evidence in the 13 December train windows

The following counts use the same 34 short requests as the comparison above.
The receiver ran continuously. Each simulated request covers 15 seconds.

| Evidence | Morning | Afternoon |
| --- | ---: | ---: |
| New fix rated 60 m or better | 2 | 19 |
| Requests that missed this limit | 10 | 3 |
| Of these, a new fix rated above 60 m and up to 1 km | 3 | 0 |
| Latest eligible cache position rated 60 m or better, age 5 s to 10 min | 0 | 1 |
| Satellite directions with positive signal strength | 8 | 1 |
| Two or more directions in one report | 7 | 1 |
| A direction for Galileo or BeiDou | 5 | 1 |
| Two simultaneous GPS L1 code measurements | 5 | 0 |
| Pair with orbit messages from earlier short requests or the current request | 0 | 0 |
| Pair with orbit messages from all preceding reception in this interval | 3 | 0 |

The three broad fixes had best reported radii of 60.2, 60.7 and 143.4 m.
Four misses lacked a satellite status report. Treat missing reports as unknown reception.
In the real indoor test on 14 December, all five misses had at least two directions.
Four included Galileo or BeiDou. The earlier outdoor broadcast recording supplied orbits for three requests.
These counts measure the available inputs. The terrain must also differ between candidate positions.

### Use a partial reply on a timed route

For a field trial, keep one timestamped observation per request. Score each candidate trajectory at that time.
First calculate the distribution with the badge data alone. Then apply the phone likelihood to the same cells.
For a delayed observation, project those cells to the display time after the update.

- Give a broad position a likelihood from its horizontal error and the track geometry.
  Include a small probability of a large error. Keep these replies separate from measured station visits.
- With precise orbit data, compare simultaneous code ranges after removing the shared clock offset.
  Use the phone position or its underlying ranges once for that epoch.
- For a sky report, compare reception with tunnel cover and expected terrain visibility.
  Allow for a shielded carriage and for receiver startup. Use separate response models for the two antennas.
  Compare a direction only once per receiver and epoch. Reduce the weight for directions that both receivers see.
  Leave the weights unchanged when the phone only reports a timeout, a low battery or a budget limit.

Check the update against a later independent receiver position or a timed station observation.
Compare the position score with that for the same trajectory history and the phone observation held out.
Check interval coverage as well as marker error. Keep GPS duration fixed for this comparison.

### Select an orbit refresh opportunity

Add `--compare-refresh` to the command above. Run both train intervals separately.
The replay keeps the original 34 requests and the 15 s deadline for each position.
An extra minute can supply broadcasts for later measurements. A later message can only help later observations.
Each simulated receiver start needs six seconds before it can have a complete subframe.

The 13 December train recording supplied 407 complete one-minute blocks.
The test started a fresh GPS L1 decoder for each block.
The first 15 seconds gave this indication of reception:

| Satellites with a parity-checked navigation message | Blocks | Complete orbit data for 2+ satellites by 60 s | Complete orbit data for 4+ satellites by 60 s |
| --- | ---: | ---: | ---: |
| 0–1 | 328 | 6 (1.8%) | 0 |
| 2 or more | 79 | 39 (49%) | 14 |

All five subframe types can indicate reception. Subframes 1–3 supply the orbit and clock.
The phone was tracking continuously. The test measures opportunities in this recording.
A real start from sleep can take longer. Nearby blocks share reception conditions.

The replay also added a minute every two hours. It tested 120 start times across the first two hours.
The starts cover each second of the 30-second broadcast cycle.
In both train intervals the median number of short requests with a usable pair was zero.
The simple rule to extend a short request after two early broadcasts triggered once in 34 requests.
It supplied zero additional pairs. The badge usually needed help when reception was already poor.
In contrast, 23 of the 34 short requests included an Android position rated 100 m or better.
A position from Android can help even when the app has an empty orbit cache.

A second test added a minute each hour. It used 60 start phases and kept all ordinary requests.
The median number of short windows with a usable pair rose from 0 to 3 of 22 in the afternoon.
It stayed at 0 of 12 in the morning. The 95th percentiles across start phases were 12 and 3.
The median number of extra pairs during a miss at the 25 m target stayed at zero in both intervals.
A separate simulation started a probe at a local fix with four strong signals.
It varied the discovery delay from 0 to 29 seconds. Both intervals gave a median of zero usable pairs.
An open-sky start remains the most useful field test. Compare the real counters with the indoor trials.
[Full tracking](https://developer.android.com/reference/android/location/GnssMeasurementRequest.Builder) costs extra power.
Measure how often it improves broadcast collection before using it as the default.

## Design for the extended link

1. Pair once. Use the [Android companion device chooser](https://developer.android.com/develop/connectivity/bluetooth/companion-device-pairing)
   for discovery and a separate [Bluetooth bond](https://developer.android.com/reference/android/bluetooth/BluetoothDevice#createBond()) for security.
   Compare the digits on both displays and confirm on both devices. Require authenticated encryption and the saved peer.
   Allow either user interface to forget the pairing.
2. Start **Assist** on the phone [while the app is visible](https://developer.android.com/develop/background-work/services/fgs/restrictions-bg-start).
   Keep a location and connected-device [foreground service](https://developer.android.com/develop/background-work/services/fgs/service-types)
   with a stop control. Request [Nearby devices](https://developer.android.com/develop/connectivity/bluetooth/bt-permissions) access for this feature.
3. Let the badge advertise its GATT service briefly when it needs an observation.
   Use [filtered discovery](https://developer.android.com/develop/connectivity/bluetooth/ble/background) on the phone.
   Keep the position and train private. First test an authenticated request and acknowledgement with both GPS receivers idle.
   Measure discovery time, missed requests and charge on both devices.
4. After connection, check the ride session and request number. Ask for evidence since the most recent accepted epoch.
   Give the phone the time budget and desired accuracy. Keep display work independent of GPS and Bluetooth.
5. Return useful [cached positions](https://developer.android.com/reference/android/location/LocationManager#getLastKnownLocation(java.lang.String)) first. Keep the measurement time and source. Keep earlier observations out of the measured dwell counter.
6. If the badge still needs evidence, use the [automatic search budget](#automatic-searches-in-version-112). Release early on a useful observation. Apply the limit on the phone even after a disconnect. Stop the radio on the badge after a reply or timeout. Ordinary [ESP32-S3 light sleep](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/sleep_modes.html) can then resume.
7. On a miss, lengthen the retry interval. Stop automatic requests when the phone is unavailable or either device needs its battery reserve. The badge continues its normal offline estimate.

Use one observation planner for all maps. The phone enforces the same battery budget across mode changes.

- On the ordinary maps, keep live badge GPS and smooth local prediction. Ask for help when the distribution
  spans an important choice, such as a junction or a departure, or grows too wide for the view.
  A recent fix can still leave two routes. An old fix can still constrain a train in a long tunnel.
- On the [Endurance map](endurance.md), use a phone request in place of a local search when recent local reception was poor.
  Leave the badge receiver off during that request. Use the local planner alone when the phone is unavailable.

If the cache is stale, start with a 15-second search.
The [indoor trial](#indoor-test-14-december-2026) found its first usable pairs after 11–14 seconds.
Send the best available evidence once. Use the resulting position spread to schedule the next search.
If the phone is absent, apply the local retry policy and increase the delay between Bluetooth searches.
A marker update alone needs neither radio.

Start with a limit of 90 seconds of active phone requests per rolling hour. This limit permits six full windows.
The badge can save the budget on a well-constrained leg. Give priority to a route fork, a departure, a large surprise or a likely tunnel exit.
A weak badge signal alone can occur beside a window with good phone reception.

The [badge battery test](field-power.md#overnight-results-11-december-2026) measured an extra 292 mW during continuous BLE scanning.
At that rate six three-second searches add about 1.46 mW averaged over an hour.
Measure controller startup, the connected interval and the extra time awake separately.
Compare the badge advertiser with the reverse arrangement: a [low-frequency phone advertisement](https://developer.android.com/reference/android/bluetooth/le/AdvertisingSetParameters#INTERVAL_HIGH) and a short badge scan on demand.
Measure both devices with the screen locked, the phone absent and the phone in a bag.

### Check the badge flash budget

A link test on source `508210e` retained the ESP32-S3 Bluedroid host, [GAP pairing functions](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/bluetooth/esp_gap_ble.html)
and the GATT server entry points. The existing profile build with all caches exceeded the 6,553,600-byte slot by 88,877 bytes.
A second link test omitted only the optional `KIX1` station grid. The image used 6,283,264 bytes and left 270,336 bytes.
The [keyboard](../firmware/atlas_pro/src/card_keyboard.h) can build the 359,600-byte grid in PSRAM from the ranked names on first use.
Measure the first keyboard load and free internal RAM with Bluetooth active.
Both tests measure link size. The installed endurance image keeps the full cache.
The VM has the link script and both cache choices in `~/.cache/lily-field-atlas/orbit-budget/` and `~/.cache/lily-field-atlas/fixlab14/`.

### Apply a late observation once

Keep a short history of timestamped evidence and estimator checkpoints on the badge.
Send the phone boot session, monotonic observation age, UTC and its uncertainty, horizontal accuracy, provider and available speed and bearing errors.
Use the handshake timing to bound transfer delay. Deduplicate observations by source and epoch.

For a delayed fix, restore the checkpoint immediately before its observation time.
Update the joint train, route, position and speed distribution there. Replay subsequent evidence in time order.
Retain rider selections, timetable waits and tunnel evidence. Keep the predicted marker out of the observation history.
A fix from five minutes ago can still constrain the service and its delay. Its velocity belongs to the earlier epoch.
Reset the history at a trip boundary. Keep an observation outside the replay horizon for later analysis.
Score predictions made before each request against later independent evidence with the [existing forecast checks](offline-flight.md#check-a-forecast-against-the-phone).
