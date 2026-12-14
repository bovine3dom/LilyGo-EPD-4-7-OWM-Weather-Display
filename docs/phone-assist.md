<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Short GPS requests from the badge

[Rail Sidecar 1.2](../android/rail-sidecar/README.md#test-short-gps-requests) can measure short GPS requests on the phone.
The [replay](../tools/ridebook/phone_assist.py) checks earlier recordings.
The Bluetooth link and the delayed position update below are a design for the next field test.
The installed badge uses its own receiver.

## What the recordings show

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
| Seconds with two GPS L1 code measurements and earlier matching broadcasts | 817 | 7,631 |
| Of these, seconds after 30 s without a phone fix rated 100 m or better | 35 | 0 |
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

At the same request times, 45 seconds of listening gave six morning and 19 afternoon windows with a 100 m fix.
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
For the 15-second requests with a 25 m limit, four morning and seven afternoon misses had a raw pair.
With all earlier broadcasts available, two and seven respectively had orbits for both signals.
With broadcasts from the short requests alone, **zero** of those misses had a complete pair of orbits.
Every window with a pair also had a fix rated 100 m or better.

The [GPS navigation message](https://gssc.esa.int/navipedia/index.php/GPS_Navigation_Message) has three relevant six-second subframes.
The satellite repeats them every 30 seconds. A 15-second window can miss part of the set.
The replay admits a subframe after six seconds in a window. It combines matching issues across windows.
The satellite health, orbit age, clock age and week checks apply at the measurement epoch.
The reader checks the callbacks in receipt order. The [full-line experiment](../android/rail-sidecar/README.md#replay-gps-ranges-from-the-phone-alone) also permits later broadcasts for retrospective analysis.

For live use, collect broadcast data when the phone already has a suitable receiver session.
Test an occasional longer collection in good sky against the same hourly energy budget.
Keep the recent orbit and clock data on the phone. The offline terrain horizon and long-range sky forecast serve a different purpose.

When a full fix is poor or missing, use the [range factor](rail-fusion.md#use-partial-satellite-ranges-as-evidence-for-track-positions).
The phone can send corrected range differences, satellite coordinates and their uncertainties for one epoch.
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

## Proposed offline link

1. Start **Assist** on the phone while the app is visible. Keep a location and connected-device [foreground service](https://developer.android.com/develop/background-work/services/fgs/service-types) with a stop control.
2. Pair once with the badge. Check the pairing code on both displays. Store the peer key in protected app storage. Permit a request only on an authenticated, encrypted link. Check the ride session, request number and energy budget before starting GPS.
3. While armed, let the phone send a short [low-frequency BLE advertisement](https://developer.android.com/reference/android/bluetooth/le/AdvertisingSetParameters#INTERVAL_HIGH) about once per second. Use a random session identifier. Keep the name, position and service details private. Check [advertiser support](https://developer.android.com/reference/android/bluetooth/BluetoothAdapter#isMultipleAdvertisementSupported()) on the Pixel. Request [Nearby devices](https://developer.android.com/develop/connectivity/bluetooth/bt-permissions) access when the user selects Assist.
4. At a useful observation deadline, let the badge scan for up to three seconds. Connect to the [phone's GATT server](https://developer.android.com/reference/android/bluetooth/BluetoothManager) and ask for evidence since the most recent accepted epoch. Give the phone the time budget and desired accuracy. Use the existing [endurance planner](endurance.md) for the sky, stop and uncertainty inputs. Keep each display deadline independent of GPS and Bluetooth.
5. Return useful [cached positions](https://developer.android.com/reference/android/location/LocationManager#getLastKnownLocation(java.lang.String)) first. Use a small history of [passive observations](https://developer.android.com/reference/android/location/LocationManager#PASSIVE_PROVIDER) if the test shows a benefit. Distinguish GPS, network and fused providers. Keep earlier observations out of the measured dwell counter.
6. If the badge still needs evidence, request GPS for up to 15 seconds. Release early on a useful observation. Apply the limit on the phone even after a disconnect. Stop the radio on the badge after a reply or timeout. Ordinary [ESP32-S3 light sleep](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/sleep_modes.html) can then resume.
7. On a miss, lengthen the retry interval. Stop automatic requests when the phone is unavailable or either device needs its battery reserve. The badge continues its normal offline estimate.

Start with a limit of 90 seconds of active phone requests per rolling hour. This limit permits six full windows.
The badge can save the budget on a well-constrained leg. Give priority to a route fork, a departure, a large surprise or a likely tunnel exit.
A weak badge signal alone can occur beside a window with good phone reception.

The [badge battery test](field-power.md#overnight-results-11-december-2026) measured an extra 292 mW during continuous BLE scanning.
At that rate six three-second searches add about 1.46 mW averaged over an hour.
Measure controller startup, the connected interval and the extra time awake separately.
Compare the phone advertiser with the reverse arrangement: a [filtered low-power phone scan](https://developer.android.com/reference/android/bluetooth/le/BluetoothLeScanner) and a badge advertisement only on demand.
Measure both devices with the screen locked, the phone absent and the phone in a bag.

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
