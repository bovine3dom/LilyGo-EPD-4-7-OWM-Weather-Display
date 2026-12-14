<!-- SPDX-License-Identifier: GPL-3.0-only -->
# OpenTrailPaper: tests for the rail badge

Review date: 14 December 2026. [OpenTrailPaper](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/README.md#hardware) uses the same LilyGO T5S3 Pro.
The project supports two GPS modules. The results below apply to the L76K where specified.

## 1. Put the measured speed in the correct receiver epoch

OpenTrailPaper [detects the receiver speed and selects 115,200 bit/s](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/gps_service.cpp#L320-L353).
Its [output profile](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/gps_output_profile.h) requests satellite visibility every fifth epoch.
Keep the badge's full cadence for tunnel and skyline evidence. Test the serial speed separately.

The [14 December RAM capture](field-gnss.md#outdoor-result-14-december-2026) has 20 seconds of steady data during the alternative ID check.
The two phases contain 16,796 bytes, including 40 binary frames of 14 bytes each.
The 300 complete NMEA sentences occupy 16,236 bytes. Each second starts with GGA (position and quality).
RMC (date, position, speed and course) follows the satellite reports.

| Mean per epoch | Bytes | Wire time at 9,600 bit/s | Wire time at 115,200 bit/s |
| --- | ---: | ---: | ---: |
| All NMEA | 811.8 | 845.6 ms | 70.5 ms |
| From end of GGA to end of RMC | 571 | 594.8 ms | 49.6 ms |

These times use ten bits per byte (8N1). The capture used 115,200 bit/s.
The calculation excludes receiver processing, spaces between messages and firmware scheduling.
Measure actual arrival times and battery discharge on the board.

The [parser](../firmware/atlas_pro/src/nmea.h) releases a pending GGA after 320 ms.
Before the change, it derived motion from displacement and the time between publications.
For example, set the previous RMC at 672 ms. Set the next GGA at 1,078 ms and release it at 1,398 ms.
A 25 m displacement in one GPS second then uses a 726 ms interval. This gives 124 km/h for a 90 km/h train.
The corresponding RMC arrives at 1,672 ms.

The host replay showed 90 km/h in the train model at both line rates.
The [epoch collector](../firmware/atlas_pro/src/ride_fix.h#L86-L114) waits for measured speed.
Only an explicit speed sets `hasSpeed`. The erroneous value was in the fallback motion vector.

The parser now uses receiver time for displacement. It keeps the measured course and speed when available.
The [epoch test](../tests/test_gps_epochs.cpp) includes a 90 km/h displacement and a measured speed of 74 km/h.
It checks both line rates, split and buffered reads, missing RMC, midnight, the speed display and the model input.

## 2. Measure the gaps between GPS transmissions

### Sleep during acquisition

Their [receive guard](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/gps_rx_guard.cpp#L17-L93) checks the RX pin, UART FIFO and receiver state.
It holds off light sleep through the burst and a quiet interval.
Their [audit](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/gps_service.cpp#L916-L965) counts missing seconds as well as corrupt sentences.
It can disable the experiment for the rest of the boot.

The [road test](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/investigations/ride-battery-2026-09-11.md#what-the-ride-validates) counted 16,161 valid sentences and one missing GGA/RMC epoch.
Two watchdog resets occurred. The later [I²C investigation](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/investigations/iwdt-light-sleep-2026-09-19.md#2026-10-03-one-more-on-the-sleep-hold-build--and-the-real-mechanism) found a failure with sleep held off.
Our [Wire failure](field-power.md#restart-during-the-stationary-test-13-december-2026) had a different stack.

The badge uses Serial1. The Europe application identifies CASIC with a checked CFG-NAVX reply.
It sends the volatile `PCAS01,5` command once per supply cycle and checks the new stream.
Startup, wake and the battery test search 9,600, 115,200 and 38,400 bit/s.
The diagnostic image retains the fixed-sky rate test. The Europe application keeps GSV running during a fix.
Both images check the pending restore record on restart.

On 14 December the badge selected 115,200 bit/s indoors.
The application observed RMC about 510 ms after GGA at the old rate and 46–48 ms after the burst started at the new rate.
The receiver kept this speed across an application flash. The next boot recovered it by listening.
A USB sample after restart contained 115 GGA and 115 RMC reports, 1,725 valid sentences and zero checksum errors.
The receiver reported satellites without a position fix.

In one sample of 99 complete intervals, the [receive guard](../firmware/atlas_pro/src/receiver_link.h) counted 94 regular intervals.
It identified 87 possible naps totalling 58,065 ms. The latest burst took 57 ms.
Some intervals include display work, card access or extra binary replies.
These timestamps measure the application drains. Use a logic analyser for wire timing.

At 20:14 UTC the badge acquired a 3D fix outdoors with six satellites.
Over the next 90 seconds it received 90 GGA reports, 90 RMC reports and 1,260 valid sentences.
All 90 fixes reached the parser. The error, missing pair and incomplete sky counters stayed constant.
The guard identified 79 windows totalling 52,011 ms. USB kept the CPU awake.
The phone authenticated. Its separate orbit request returned the clock alone after 3.54 seconds on Bluetooth.
Two partial GPS broadcasts from earlier requests remained in the cache.

[Endurance](endurance.md#acquisition-naps) uses the timer for the next burst.
[UART wake consumes the trigger character](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/sleep_modes.html#uart-wakeup-light-sleep-only).
Measure actual sleep, sky group integrity and discharge on battery.
Use ordinary animation as the control.

### Current while parked

OpenTrailPaper reports [about 32 mA after panel shutdown](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/ui_dashboard.cpp#L454-L482).
They [check the panel enable lines](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/epd_compat.cpp#L963-L1016) and sample current around the GPS and LoRa supply change.
Use that measurement sequence for our [40.5 mA BOOT sleep result](field-power.md#overnight-discharge-12-december-2026).
Their test uses deep sleep. BOOT uses light sleep with PSRAM retention.

Our [one-bit driver](https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/EPD_Painter_1bit.cpp#L316-L343) raises CKV and SPV.
Its [power-off path](https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/epd1b_power.cpp#L105-L122) requests shutdown at the panel controller and expander.
Measure the actual pad levels, expander outputs, power-good signal and current after the last waveform.
Repeat with the card present and absent. Change one variable per run.
Their log still showed excess current after they parked the panel pins. The cause on this badge remains open.

## 3. Prepare the next map along the railway

Their [H3 shim](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/companion-ios/Sources/H3/h3shim.c#L39-L74) calculates resolution 6 cells on the device.
Their [selector](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/map_select.h#L40-L92) orders cells by distance to the nearest point of each bounding box.
The [renderer](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/ui_dashboard.cpp#L1666-L1753) can abandon a frame on touch.
It keeps complete layers and prepares adjacent zoom levels while idle.

The badge uses [H3-ordered square blocks](atlas-accelerators.md#chunk-placement-and-prefetch) and a [second underlay](../firmware/atlas_pro/src/card_terrain.h).
Each sheet includes a 64,800-byte ink plane, label candidates, shoreline masks and a railway sketch.
Their [cache](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/map_base_cache.h#L25-L41) allows 1.5 degrees of rotation.
That angle moves a point 480 pixels from the centre by 12.6 pixels.
The [planner](../firmware/atlas_pro/src/next_camera.h) looks 6.5 seconds ahead on the current railway.
It bisects the predicted time of the page crossing. It then uses the usual 25-second look ahead to choose the rotation.
The [renderer](../firmware/atlas_pro/src/next_camera_device.inc) prepares the new page while the current marker and band move.
Touch, BOOT or a time limit can cancel the job. The card stays with one owner.
At the boundary the badge checks the service, age, parent page, framing, bearing, zoom and sheet.
It uses one exact transform for all layers. It adds current labels, the probability band and marker at display time.
A miss uses the ordinary redraw. Endurance skips speculative work.
See the [on-device comparison](europe-performance.md#next-camera-replay).

The [parked test](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/investigations/modos-hybrid-update.md#map-speed) also shows the cost of evicting current tiles during prefetch.
Check two details before adapting the cache:

- A [cached-only miss](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/map_store.cpp#L585-L593) can call `tileExists`, which can access the card.
- The [presence table](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/map_store.cpp#L139-L167) uses `cell % 256`.
  [H3 fills unused digits with 7](https://h3geo.org/docs/library/index/cell/).
  At resolution 6 the low 27 bits are all ones. Every such ID selects slot 255.
  This affects presence lookups, separate from the tile LRU. Our [compact key](../tools/field_atlas/h3_chunks.py) removes the padding.

## 4. Tests for long offline journeys

- **Display:** [OpenTrailPaper's optional scan mode](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/ui_dashboard.cpp#L4324-L4342) targets water after zoom.
  Test a local clean after release over dense hatching, including white holes. Keep the footer still.
  Photograph the same pan sequence. Our [one-bit driver](../firmware/atlas_pro/platformio.ini) needs its own waveform test.
- **USB:** their [mass storage mode](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/usb_storage.cpp#L18-L54) gives the laptop direct access to the card.
  Offer an explicit transfer mode for small updates and log export. Close the ride files before handover.
  Require eject or disconnect before remount. A silent laptop can still have pending writes.
- **Phone:** adapt their [feature negotiation and priority queues](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/docs/ble-link.md#session) to our short Assist exchanges.
  Report a declined orbit check separately from a completed check with zero observations. Keep the Bluetooth controller off between requests.
- **Recovery:** their [simulator](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/sim/README.md#what-runs-and-what-is-simulated) combines real firmware with delayed storage, radio back-pressure and resets.
  Replay a train entering a tunnel during a phone reply and a slow card write.
  Check the trip, clock, evidence count and marker after wake. Keep a small [reset history](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/docs/crash-reports.md) free of coordinates.
- **Atlas:** their [border pass](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/docs/prebuilt-tiles.md#regions-ownership-and-borders) merges strips from adjacent extracts before publication.
  For regional builds, compare tracks, portals and coastlines with the same window from the continental source.
  Keep the [last complete offline edition](offline-card.md#optional-physical-updates) until all dependent objects verify.
