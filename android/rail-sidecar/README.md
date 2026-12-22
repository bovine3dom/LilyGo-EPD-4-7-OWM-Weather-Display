<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Rail Sidecar

Use an Android phone as a second receiver on a train. Use **Assist** to send a fix to a paired badge. Use **Start recording** for a separate log.
The app supports Android 14 or later. Assist and recording work offline.

## Pair a badge

1. Switch on Bluetooth and Location on the phone.
2. On the badge, select **Settings → Bluetooth → Pair**.
3. On the phone, tap **Pair badge → Find badge**. Allow Nearby devices and notifications.
4. Choose **Rail S3**. Compare the six digits. If they match, tap **Match** on the badge and confirm on the phone.
5. Check for **Clock synced** on the badge. The first exchange sends the time and time zone.

## Start Assist

1. Tap **Start Assist** on the phone. Allow precise location while you use the app.
   With version 1.14, select **Share network location with the badge** to include Wi-Fi and cell tower positions.
   This option starts clear. Assist keeps your choice for the next start. **Forget** clears it.
   The phone can send an older position from its cache. A current lookup can use mobile data.
2. To check the link, tap **Sync clock** on the badge. Check the reply count on the phone.
3. To test reception, tap **Request GPS fix** on the badge. Use a place with a view of the sky.
4. You can lock the phone. The notification has a **Stop** button.

With version 1.16 and the updated badge, Assist works while you use the menus.
The phone tells the badge when it saves battery by skipping a search.
The badge uses completed searches to estimate the chance of a GPS fix.

Assist listens for the paired badge until you tap **Stop**. The badge switches Bluetooth off between requests.
Check the Assist notification after a phone restart, an app update or a Bluetooth interruption.
If Android stopped the service, open Rail Sidecar and tap **Start Assist** again.
Each position request checks the phone GPS cache.
Version 1.10 sends older cached positions with their measurement times to a compatible badge.
This includes the last GPS position from before you started Assist.
A cached observation can help the badge during a GPS pause. The notification counts these transfers as **historical**.
For daily use, start **Assist** alone. GPS runs only during a search. Automatic searches start at least ten minutes apart.
Each search normally lasts up to 15 seconds. A good fix ends it early.
With version 1.12 and a compatible badge, saved time can give a developing satellite pair up to ten extra seconds.
**Request GPS fix** can start immediately. It uses up to 45 seconds.
Both modes share a limit of 90 seconds per rolling hour. The phone measures the search time in milliseconds. Each start costs at least one second.

Sidecar 1.23 sends each distinct valid GPS position from an Assist search to a badge that supports dated positions.
It sends the newest sample in the final reply. The earlier samples keep their measurement times and uncertainties.
The GPS budget stays the same. A separate continuous recording stays on the phone.

If Bluetooth stops during a transfer, Assist keeps up to 128 unsent positions or groups of simultaneous GPS measurements in memory.
It can send them during the next automatic search. The badge uses the original measurement time.
Stopping Assist clears the queue. Use **Requests only** to keep a separate file for analysis.

Version 1.11 downloads a worldwide [GPS forecast](https://github.com/badriram/open-extended-ephemeris) after pairing.
Android schedules a daily refresh over Wi-Fi or mobile data. The two files total about 222 kB.
Check **GPS forecast to** for the end of the cached week in local time.
To send the current satellite orbits immediately, use **Sync clock** on the badge.
The reply shows the number of orbits sent. The phone keeps the week across restarts.

Each ordinary GPS search also listens for live satellite broadcasts.
GPS stops at the usual position target or time limit. A clock sync uses the saved forecast alone.
The badge calculates satellite position and clock corrections and supplies startup data to its receiver.

**Replies** includes clock replies. **GPS starts** counts searches. **Fixes** counts positions sent.
The time counter measures GPS request duration. After a search the phone releases GPS.
If the search limit applies, the screen shows the next available minute in phone time.
For a first fix, keep the phone in a place with a view of the sky throughout the search.
Use **Stop Assist** before you start a short GPS test.

To clear the link, select **Forget** on both devices. In Android Bluetooth settings, forget **Rail S3**.
Then repeat the pairing steps. See [phone assistance](../../docs/phone-assist.md) for the packet and power checks.

## Record with Assist

Start Assist. Tap **Record with Assist**. Select a mode and any extra data. Tap **Record**.

- **Requests only** saves satellite measurements during the GPS searches that Assist starts.
  This mode uses the same search budget, early stop and cache as Assist. It permits receiver duty cycling.
  The phone releases the GPS listeners between searches. The file name ends in `-requests.jsonl.gz`.
- **Continuous GPS** requests full tracking once a second. Use this mode for a reference trace along the railway.
  Allow for higher battery use. The recorder can keep the receiver and its position cache ready for Assist.
  You can also start a continuous recording before you start Assist.

Each recording starts with both extra sources off.

- **Network location** saves Android's last network position at each position request. This can include a position from before the recording.
  During a GPS search, Android also gets one request for a current network position. Android can use mobile data.
- **Phone motion → Train motion · batched** checks for quiet and rolling periods through the recording.
  Use **Requests only** for low power. The phone can sleep. With Assist, version 1.25 shares three-second scores
  with a [compatible badge](../../docs/phone-assist.md#share-train-motion-with-sidecar-125).
  During a GPS gap the badge can request motion every two minutes. The Assist notification counts acknowledged blocks.
  The screen gives the age of the last result.
  After one minute it also gives the fraction of time with complete measurements.
  The notification gives the time of the last clear change. Quiet periods can include slow travel.
  See [the screen-off check](../../docs/imu-events.md#check-the-phone-with-the-screen-off).
- **Phone motion → During Assist searches** samples the gyroscope, gravity sensor and accelerometer during a GPS search.
- **Phone motion → Whole recording · 25 Hz** keeps these sensors active between searches and in tunnels.
  The app requests 25 samples per second from each sensor. This option keeps the CPU awake and increases battery use.
  It works with either GPS mode. For a separate continuous GPS log, tap **Start recording**, select the motion option and tap **Record**.

For a live motion check use **Continuous GPS**, **Network location** and **Train motion · batched**.
For a separate study of turns use **Whole recording · 25 Hz**.
Place the phone on a table for part of the trip. Use it normally for the rest.
For whole-recording motion, lock the screen for one minute.
Check that **Gyro + gravity** in the notification increased by about a minute.
This timer counts the overlap between the two sensor streams. A gap of at least three seconds interrupts the count.
The notification identifies a paused or unavailable stream. Other sensors and GPS continue to record.
The app saves the overlap as `motionOverlapMs` at each checkpoint. Raw motion stays on the phone until export.
Start a recording before Assist to keep the batched scores on the phone too.
Choose network sharing separately when you start Assist.
You can share network positions with the badge while the phone recorder is off.
The [phone log reader](../../docs/phone-assist.md#phone-observation-trial-in-version-113) reports the extra samples separately.

Lock the screen. Tap **Stop & save** to close the file and keep Assist active.
**Stop Assist** also saves a requests-only log. A continuous recording uses its own stop control.
Tap **Export** beside the saved file. Keep the corresponding badge logs.

Both modes save the request ID, phone times, reply bytes and Bluetooth write result.
During a search the phone sends GPS L1 code times, range rates, broadcast words and satellite directions to a compatible badge.
The badge calculates the orbits and tests the measurements on the railway.
The complete recording stays on the phone until export.
With ride recording enabled, the badge can save the GPS broadcast bytes in its [own log](../../docs/offline-flight.md#use-the-observations).
The [field test](../../docs/phone-assist.md#measure-an-assist-search) explains how to compare the logs.

## Check the phone before a trip

1. Install `rail-sidecar.apk` on the phone. Switch on Location. Turn Battery Saver off for the test.
2. Go outside. Open **Rail Sidecar**. Tap **Start recording**, then **Record**.
3. Select **Precise** and **While using the app**. Allow notifications. The notification has a stop control.
4. Check **Raw epochs**. The counter increases when the phone supplies measurements with a new receiver time. The **GPS fixes** counter shows position reports.
5. Lock the screen for two minutes. Unlock it and check that **Raw epochs** increased. At one update per second, expect about 120 more.
6. Tap **Stop & save**. Tap **Export** beside the recording. Select **Downloads** on the phone.

You can export as soon as the **Export** button appears. Wait for **Start recording** before you start another recording.

A rising fix count with zero raw epochs means that the phone supplies positions only during that interval. **Receiver time stalled** means that the phone repeats an earlier timestamp. Keep the file for diagnosis. A measurement can have weak or ambiguous timing. The offline reader checks the timing fields.

## Measure battery use overnight

Version 1.26 runs a complete test after one start. Use one test per night.
Keep Location on and allow recording notifications. Sidecar leaves the phone GPS idle during each test.

### Phone only

1. Charge the phone to at least 30%. Unplug it. Stop Assist and any recording.
2. Tap **Overnight battery test → Start**. Lock the screen. Leave the phone still.
3. In the morning, open **Recordings**. Check **Battery** and tap **Export** to save the `-power.jsonl.gz` file.

Allow ten minutes to settle. The phone then measures four periods of about one hour:
motion off, on, on, off. Android can delay the changes during sleep.
The result shows the change in phone current and the two separate estimates in brackets.
Check motion coverage with the current. A low current with many gaps can mean that the sensor paused.

### Phone and badge

Use a paired badge with the [overnight firmware](../../docs/overnight-power.md).
The badge runs the schedule on battery. It sends its readings to the phone.

1. Charge the badge to at least 70% and the phone to at least 30%. Unplug both devices.
2. Open **Settings → Bluetooth** on the badge. Leave it on this page.
3. On the phone, tap **Start Assist**, then **Overnight with badge → Start**.
4. Tap **Sync clock** on the badge. Check for **Badge ready** on the phone.
5. Lock the phone. Leave the devices together for about four hours.

The badge compares sends every 120 and 60 seconds with a period of local motion monitoring.
The phone shows the extra current for each device. The badge goes to sleep and the phone stops Assist.
In the morning, export the **Battery** recording from the phone.

Use **Stop & save** to end a test early. A charger connection ends the phone test.
For an early stop on the badge, leave the Bluetooth page or put the badge to sleep.
Keep partial recordings for the [battery report](../../docs/overnight-power.md#read-the-result).

## Test short GPS requests

Use the short GPS test to measure GPS acquisition on a locked phone.
The app simulates a badge request locally. It leaves Bluetooth and the badge alone.
The [link design and paired replay](../../docs/phone-assist.md) describe the next test.

1. Install the update over the existing app. Unplug the phone. Check its charge.
2. Tap **Test short GPS requests** and **Start test**. Allow precise location and notifications.
3. Lock the screen. Keep the phone beside the badge for an hour or more. Leave the badge on its ordinary live map.
4. To check the result, open the app. **Resting** means the app has released the receiver.
   The counter shows how many samples supplied a new fix rated 100 m or better.
5. Tap **Stop & save**. Export the **GPS test** file. The file name ends in `-trial.jsonl.gz`.
   Keep the corresponding badge recordings. Note any charging, phone navigation or other heavy use.
6. Read the file on the host:

   ```sh
   python3 tools/ridebook/phone_assist.py --trial /private/rail-test-trial.jsonl.gz
   python3 tools/ridebook/phone_gnss.py /private/rail-test-trial.jsonl.gz
   ```

The test requests GPS for 15 seconds per sample. Starts are at least ten minutes apart.
The [inexact alarm](https://developer.android.com/develop/background-work/services/alarms) can arrive later during sleep.
The app stops automatically after 72 completed samples. Each sampling period has a separate
[location expiry](https://developer.android.com/reference/android/location/LocationRequest.Builder#setDurationMillis(long))
and a [CPU wake lock](https://developer.android.com/reference/android/os/PowerManager.WakeLock#acquire(long)) with a 20-second limit.
The app releases the lock after each sample. It removes its GPS, measurement, sky and navigation listeners.
The test permits normal receiver duty cycling. Another app can request full tracking.

The first command reports the following quantities:

- `complete` counts finished samples. An early stop can leave a `partial` sample. `spacing_s` and `window_s` use the elapsed clock.
- `first_delivery_s_by_accuracy_m` gives the number, median and 95th percentile of first responses at each accuracy limit.
  Both the measurement and delivery must occur in the sample. The limits use the reported horizontal radius.
- `cache_100m_age_s` counts previously available GPS fixes rated 100 m or better and at most ten minutes old.
  Each must be newer than the end of the previous sample. The app reads the cache before it requests GPS.
- `whole_phone_delta_mah` is the change in the [phone charge counter](https://developer.android.com/reference/android/os/BatteryManager#BATTERY_PROPERTY_CHARGE_COUNTER)
  between the first and last complete sample starts. The report needs at least two samples with gauge data and a discharge indication.
  Compare this with a similar screen-off interval with the app stopped. Other apps, the display and the cellular modem also use the battery.

The second command checks the raw data. Expect long gaps between samples.
The `gps_l1_difference_only_epochs` counter includes usable timing pairs when Android omits
the full receiver clock bias. The `budget_replay` fields estimate active request time with two early stops.
See the [first Pixel trial](../../docs/phone-assist.md#pixel-10a-short-requests-14-december-2026).

### Test a local orbit cache

1. Under open sky, tap **Start recording**, then **Record**. Wait for the first fix and record for another 60 seconds.
2. Tap **Stop & save**. Start **Test short GPS requests** on the same phone.
3. Lock the screen. Include some areas with poor reception. Stop the test and export both files.
4. Compare the same trial with and without the first recording:

   ```sh
   python3 tools/ridebook/phone_assist.py --trial /private/rail-test-trial.jsonl.gz
   python3 tools/ridebook/phone_assist.py --trial /private/rail-test-trial.jsonl.gz \
       --seed /private/rail-open-sky.jsonl.gz
   ```

Use a seed recording from the same phone boot. Start the trial within four hours.
The replay imports navigation messages only. The receiver can also collect new messages during the trial.
The reader checks each observation with the messages available at that time.
Compare `seeded_satellites`, `pair_windows_with_prior_orbits` and `matched_pair_windows_without_100m_fix`.
The last count measures the extra opportunities when the phone has a poor fix or misses a fix.
This experiment uses the existing 1.2 app and the host reader.

For a stationary test, keep the phone still during each request. Add `--stationary` to the second command.
The reader checks measurements that arrived before the first fresh fix rated 100 m or better.
It compares the strongest pair with the first fresh fix rated 25 m or better with an ellipsoid height in that request.
With at least five satellites, the reader also uses NumPy to calculate a position from range differences.
See the [Pixel orbit cache check](../../docs/phone-assist.md#pixel-orbit-cache-check-14-december-2026).

## Record the train journey

- Start outside before boarding. Give both receivers a few minutes of open sky to set their clocks. Use the normal live map on the badge.
- Put the two devices side by side near the same window. Keep their antennas clear. Leave a small gap between the devices.
- Start one recording for the trip. Lock the phone. Keep the badge awake during the comparison.
- Optional: tap **Mark** at an identifiable event, such as the train starting to move. Keep a note of the event and mark number.
- After arrival, give the receivers another minute of open sky. Stop and export the recording. Keep the matching [badge files](../../docs/offline-flight.md#record-to-the-sd-card).

The phone requests full tracking once a second. This uses more battery than standard location tracking. Check free space and charge before a long trip. For a storage estimate, multiply the file size from a ten-minute outdoor test by six for each hour. Allow space for the original and the export.

The app uses a [location foreground service](https://developer.android.com/develop/background-work/services/fgs/service-types#location). Start it from the visible app. The recording continues when you switch apps. Android can stop the process. After a restart, export any **Interrupted** file and start a new session.

## Read the files

Run these commands from the repository root. Keep the files in a private folder. Each file can reveal positions, times and movements.

```sh
python3 tools/ridebook/phone_gnss.py /private/rail-test.jsonl.gz
python3 tools/ridebook/phone_gnss.py /private/rail-trip.jsonl.gz \
  --ride /private/trip.ride --epochs /private/trip.phone-epochs.jsonl
```

Use `--exclude-utc START END` for a walk or a transfer. For example, `--exclude-utc 2026-01-02T10:00:00Z 2026-01-02T10:15:00Z` removes 15 minutes. The first second at END stays in the test. You can use local times with offsets such as `+01:00`. Repeat the option for each break.

Use the same intervals with `phone_gnss.py`, `phone_lnav.py` and `replay_flight.py`. The phone tools omit the specified times from position comparisons, range tests and exported epochs. The recording health counts cover the full session. The badge replay verifies the original recording and starts a fresh forecast after each break. Keep both original recordings.

For `--ride`, you can also supply one session folder with `.RID` files from the SD card. Repeat `--ride` for each separate boot during one phone recording. Use `card_ride.py` to combine segments from the same boot. The terminal report contains counts and statistics. The optional `--epochs` file contains private measurements. The reader creates a new file for each export.

**Check these results:**

- `closed` means that the reader found the stop record. `incomplete_tail` means that a write ended before the last gzip member was complete. The reader keeps all earlier verified members.
- `distinct_epochs` counts each hardware time once per clock sequence. `repeated_clock_epochs` counts extra callbacks at the same time. `max_epoch_gap_s` includes the intervals at the ends of the recording. Check heartbeat and engine events to investigate a gap.
- `full_tracking_confirmed_epochs` counts explicit confirmations from the receiver. A receiver can omit this field.
- `epoch_timing` separates the UTC sources. The reader uses GNSS time with the receiver's leap seconds. If necessary, supply the verified GPS minus UTC value for that date with `--leap-seconds`. The fallback uses a GPS fix and elapsed time within 120 seconds. The reader keeps undated epochs and clock conflicts separate.
- `forecast_by_age` compares the displayed marker with phone fixes that report an accuracy of 25 m or better. It pairs each phone fix once, within 750 ms. It shows the distance between the receivers and the recorded spread along the railway. Bends can shorten the distance between positions. Check running and platform samples separately. `since_pick` measures time since a rider selection on the same train. A later badge fix starts `since_fix`. Newer records separate `since_here`, `since_previous` and `since_next`. These use the time of the station input. Earlier records identify the train only. The report skips intervals that cross a private break.
- `badge_outage_s` counts whole UTC seconds between consecutive LilyGO radio samples with fix quality zero. The reader requires the same boot, a stable dated clock and a gap of at most 16 seconds. Fixes, damaged records and sleep events split the intervals. `within_dated_phone_span_s` restricts the count to the first and last dated phone observations.
- During these outages, `phone_fix_s` and `phone_raw_s` count seconds with a phone fix or a raw measurement. `phone_fix_25m_s` counts the seconds with a phone fix that reports an accuracy of 25 m or better. `gps_l1_pair_s` counts seconds with candidate ranges to at least two distinct GPS satellites at one epoch.
- **`gps_l1_pair_without_nearby_phone_fix_s`** is the first result to check for partial reception. It counts seconds with a candidate pair and a gap of more than 1.5 seconds to the nearest recorded phone fix.
- `separation_grid_m` compares the badge receiver and the displayed marker separately with nearby phone positions. The reader uses the field atlas grid. It accepts phone accuracy estimates up to 25 m and time differences up to 750 ms. The badge radio sample time has one-second resolution. These distances include clock error, motion and error in both receivers.
- `receiver` compares the raw antenna fixes within 100 ms. It shows the distance, speed difference and agreement with the two error estimates. Check `lags` to see how long an error can persist. Each row gives the elapsed seconds, pair count and change in the difference between receivers. A positive dot product puts the two difference vectors in the same half-plane.
- Use the [phone forecast test](../../docs/offline-flight.md#check-a-forecast-against-the-phone) for a recording from the flash map. It scores the complete position distribution. Use `--exclude-utc` for walks. Use `--score-utc` to start the score after an unexpected delay. This keeps the earlier train observations available to the model.

### Test the value of two signals

The first pass uses GPS L1 only. It requires code lock, known or decoded time of week, unambiguous milliseconds and a plausible transit time. It keeps one signal per satellite. The original file retains all constellations and frequencies.

Use the same badge predictions for each replay. Compare three cases: badge alone, badge with phone fixes, and badge with raw ranges. For the range replay, obtain satellite positions and clock corrections for the time of transmission. Apply propagation corrections. Use the [range factor](../../tools/ridebook/range_factor.py) to remove the common receiver clock error and score the rail positions once per observation. Test on held-out badge fixes after gaps and on marked events. Compare the [mean energy score and calibration](../../docs/rail-reception.md#calibrate-running-speed-after-a-measured-position) of the distributions. The phone fixes share errors with its raw measurements. Use independent checks for the final score.

### Replay GPS ranges from the phone alone

Run the [broadcast reader](../../tools/ridebook/phone_lnav.py) to check the GPS L1 C/A messages in the recording. The second command also runs a known-line trial. It needs NumPy. Supply the field line name and an approximate constant WGS84 ellipsoid height in metres.

```sh
python3 tools/ridebook/phone_lnav.py /private/rail-trip.jsonl.gz
python3 tools/ridebook/phone_lnav.py /private/rail-trip.jsonl.gz --field-line Rigi --height-m 500
```

The reader uses [Android navigation messages](https://developer.android.com/reference/android/location/GnssNavigationMessage) with a successful parity status. It matches subframes 1, 2 and 3 by satellite and issue number. It checks satellite health, GPS week, clock age and orbit age. It can use messages recorded later in the trip. This measures retrospective availability. A live receiver needs the orbit before it uses the observation.

The calculation follows [IS-GPS-200N](https://www.gps.gov/sites/default/files/2025-07/IS-GPS-200N.pdf), figure 20-1 and tables 20-I to 20-IV. It includes the satellite clock, the relativistic term, the L1 group delay and Earth rotation during signal travel. The residuals include atmospheric delays and reflections. `clock_removed_rms_at_phone_fix_m` describes range consistency at the phone fix.

For each eligible epoch the trial searches the whole line on a 5 m grid. It ranks positions by residual variance after fitting the receiver clock. It tests the two strongest signals, the three strongest and all usable GPS signals with orbits. Signal strength is C/N₀. Each search starts with equal weights along the line. The trial uses the nearest phone fix within 750 ms only to measure disagreement. It projects the fix onto the same line. Vary the assumed height to check sensitivity.

A pair can fit several distant points equally well. The trial reports the single best point to expose large jumps. Keep all supported peaks for a probability update on the badge.

For a long ride, select one line and exclude the periods before and after that leg.
Use the matching `travel.bin` from the recording build. For example:

```sh
python3 tools/ridebook/phone_lnav.py /private/rail-trip.jsonl.gz \
  --book /private/travel.bin --field-line Ponente --height-m 70 \
  --max-fix-accuracy-m 25 --max-track-distance-m 120 --min-trial-interval-s 9.5 \
  --exclude-utc 2026-12-13T00:00:00Z 2026-12-13T16:28:00Z \
  --exclude-utc 2026-12-13T19:04:00Z 2026-12-14T00:00:00Z
```

The accuracy limit selects reference fixes for the clock and line checks.
The line check also requires a reference within 120 m of the line in three dimensions.
Each scored search starts at least 9.5 seconds after the previous scored search.
Each search uses the full line. The reference filters affect the score sample only.

On 13 December 2026, the trial covered a 139 km line. The recording supplied complete messages from 27 GPS satellites.
The table shows distances along the line between the range estimate and the phone fix.

| GPS L1 signals | Samples | Median | 95th percentile | At least 1 km apart |
| --- | ---: | ---: | ---: | ---: |
| Strongest two | 506 | 25 m | 24,650 m | 98 |
| Strongest three | 501 | 15 m | 55 m | 1 |
| All available | 506 | 15 m | 75 m | 3 |

The phone uses some of the same signals for its own fixes. This test measures agreement on the selected samples.
Use an independent observation to measure position accuracy.

## File format and privacy

The app requests location and notification access. The short GPS test also uses the CPU wake permission. For a paired badge, Android uses Internet access, network state and a persistent job to refresh the forecast. Each download uses the same public GitHub URLs for all locations. Each recording stays in private app storage. **Export** saves a copy at the location you select. Use the menu beside **Export** to delete the original. Android removes private files when you uninstall the app.

Each file contains concatenated gzip members with UTF-8 JSON Lines. Continuous GPS closes and syncs a member every ten seconds and at each mark.
**Requests only** saves at marks and the end of each exchange.
In this mode, **Train motion** also saves on the first summary or gap after each minute. It reserves 64 MiB of free space. Each event includes `type`, `bootNs` (elapsed time at receipt) and `wallMs` (phone wall time). Keep the nanosecond integers at full precision.

| Event | Contents |
| --- | --- |
| `start`, `listeners` | Schema 1, receiver capabilities, Android version and listener registration |
| `raw` | Receiver clock, elapsed time when available, discontinuity counter, measurements and gain control |
| `sky`, `nav` | Signal directions, strength, use in fixes and optional navigation messages |
| `fix` | GPS provider time, elapsed time, coordinates, accuracy and available motion fields |
| `networkLocation` | Request ID, cache or current lookup, result, provider, position and uncertainty when available |
| `motionStart`, `motion`, `motionEnd` | Request ID (−1 for the whole recording), registered sensors, raw axes, accuracy and sample time |
| `rollingStart`, `rollingEnd` | Sensor, buffer size, settings, accepted and partial samples, gaps and flush status |
| `rolling`, `rollingGap` | Three-second motion summaries, changes of state and timing of breaks |
| `power` | Screen and power events, charge counter and processor uptime for both test and control |
| `assistSeen` | Filtered advertisement time, callback time, signal level and phone power state |
| `assistTransport`, `assistScanFailed` | Connection, service discovery, encrypted read, reply status and Bluetooth errors |
| `assistHistory`, `assistHistoryAck` | Dated GPS offer and successful write. The `burst` flag identifies an intermediate fix from a search. |
| `assistRolling`, `assistRollingAck` | Motion packet and acknowledgement. Each has the request ID, last block end and block count. |
| `assistCodes` | Assist receiver time, GPS L1 locks, satellite masks and queue result |
| `assistCodesAck` | Last successful Bluetooth write for a code group, original and current request IDs, measurement UTC, satellite mask and retry flag |
| `beat`, `provider`, `engineOn`, `engineOff` | Recording health and receiver activity |
| `mark`, `stop` | User timing mark or final counters |
| `windowStart`, `windowEnd` | Short GPS test boundaries, screen state, power and battery readings |
| `lastKnown`, `otherFix` | Timing and quality only, for the cache and fixes outside the accepted sample |

Version 1.25 records `shareRolling` at the start of the session. In `assistRequest`, check `rolling` for badge support
and `rollingOnly` for a separate motion request. Use the [motion delivery check](../../docs/phone-assist.md#read-the-motion-packets)
to compare retries and SD inputs.

Version 1.23 provides a [position delivery check](../../docs/phone-assist.md#gps-search-sequences-in-version-123).
Compare each GPS sample with the offered positions, acknowledgements and SD records.

Version 1.22 sends [speed and bearing uncertainty](../../docs/phone-assist.md#motion-uncertainty-in-version-122)
with live and cached GPS positions. Check `motionQuality` in `assistRequest` for badge support.
The app reads the encrypted request twice on position and cache checks. The GPS budget stays the same.

Version 1.21 adds `phaseAudit: 1`. The `sv` mask includes GPS L1 C/A signals with a partial time.
The `phase` mask identifies these signals. Its `coarse` subset has a time of week with uncertain whole milliseconds.
The badge uses [code differences](../../docs/phone-assist.md#partial-gps-code-times) in the position distribution.
The GPS budget stays the same. A partial pair still permits a search extension.

Version 1.20 adds `transportAudit: 1`. Record the Assist requests with Assist active.
Use `callbackNs` to match sightings with connection attempts, even if the request read fails.
A successful encrypted read supplies the badge request ID. The paired recording report
shows the phone stages under `phone_transport` and the badge stages under `badge.transport`.
The scan filter, GPS budget and wake schedule stay the same.

Version 1.19 writes `codeAudit: 1` in the start record. Bit zero of each mask identifies GPS satellite 1.
The receipt confirms the Bluetooth write. Use the [paired recording check](../../docs/field-twin.md#check-a-recording)
to check the SD copy and the estimator separately. The extra rows use the existing recording and request windows.

See [Android raw GNSS](https://developer.android.com/develop/sensors-and-location/sensors/gnss), [GnssClock](https://developer.android.com/reference/android/location/GnssClock), [measurement time offsets](https://developer.android.com/reference/android/location/GnssMeasurement#getTimeOffsetNanos()) and [full tracking](https://developer.android.com/reference/android/location/GnssMeasurementRequest.Builder#setFullTracking(boolean)).

## Build and test

Install a JDK, OpenSSL, Android SDK Platform 36 and Build Tools 36.0.0. Set `ANDROID_HOME` to the SDK root. Run:

```sh
android/rail-sidecar/build.sh
python3 tests/test_phone_gnss.py
python3 tests/test_phone_sensors.py
python3 tests/test_phone_lnav.py
python3 tests/test_phone_assist.py
```

The build produces `android/rail-sidecar/build/rail-sidecar.apk` and verifies the signature. The first build creates a signing key and password under `${XDG_DATA_HOME:-$HOME/.local/share}/rail-sidecar`. Keep both files private. Use the same key for each update. Export recordings before changing signing keys.

### Android 16 emulator check

On 14 December 2026, version 1.2 completed a 15.01 s sample with the screen locked during reception.
Android reported duty cycling and released the GPS request, measurement callback and CPU wake lock.
The saved file contained 11 simulated GPS fixes. The test stopped during rest and cancelled the next alarm.
The continuous mode then recorded, marked, stopped and exported a separate file.
A second emulator build used a 30-second test interval. The inexact alarm started the second sample after 41.26 seconds.
The screen was off at that start. The exported log had zero raw, sky, fix or navigation events between samples.
Use the Pixel to measure real acquisition time and power.

On 13 December 2026, version 1.1 recorded with the screen locked. The test added a mark, stopped the service and exported the file. The reader counted 19 simulated GPS fixes and 27 raw callbacks. All 27 callbacks had the same receiver time. The app showed **Receiver time stalled**. The reader counted one distinct epoch.

A second test stopped the process during recording. After restart, the app exported the **Interrupted** file. The reader recovered the first ten seconds. Use the outdoor test to check live signals on the phone.

### Check the storage capacity

Run this command to simulate 30 hours of data with the app's Java file writer and the Python reader:

```sh
SIDECAR_TEST_SECONDS=108000 python3 tests/test_phone_gnss.py
```

The test writes 32 synthetic signals per second. It omits position reports for five minutes each hour. It checks every measurement time and the recovery of a separate interrupted recording. The Java writer uses a 48 MiB heap limit. The test removes the temporary files when it finishes.

On 14 December 2026, a host test simulated 30 hours of travel and 180 Assist requests.
The writer produced 275,891,609 compressed bytes. The reader recovered all 108,000 measurement times and 99,000 positions.
It marked the 180 live fixes and 180 older fixes sent to the badge as shared observations.
This leaves 98,640 candidate reference fixes. Adjacent fixes can share errors.
The interrupted file contained all ten observations from the last complete checkpoint.
Use an outdoor phone test to measure file size, battery use and Android service life.
