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
It can derive speed from the distance between positions and the interval between **publications**.
The [epoch collector](../firmware/atlas_pro/src/ride_fix.h#L86-L114) commits the first finite speed.
A later RMC for that second can update the speed display while the [SD train model](../firmware/atlas_pro/src/card_device.inc#L54-L71) keeps the derived speed.
This requires separate UART drains and sufficient movement. The stationary test measures message sizes only.

For example, set the previous RMC at 672 ms. Set the next GGA at 1,078 ms and release it at 1,398 ms.
A 25 m displacement in one GPS second then uses a 726 ms interval. This gives 124 km/h for a 90 km/h train.
The corresponding RMC arrives at 1,672 ms.

- Carry speed source and receiver time through the batch. Use receiver time for displacement.
- Merge matching reports once. Prefer measured speed and course. Keep a position-only fallback if RMC is missing.
- Replay identical moves at both line rates, with delayed reads, missing sentences and midnight rollover.
  Check the model, ride log and footer against the same epochs.
- Add 115,200 to the [startup and recovery search](../firmware/atlas_pro/src/main.cpp#L1148-L1152) before an operating-speed trial.
  Include the battery test and wake paths. Use a volatile change first.

## 2. Measure the gaps between GPS transmissions

### Sleep during acquisition

Their [receive guard](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/gps_rx_guard.cpp#L17-L93) checks the RX pin, UART FIFO and receiver state.
It holds off light sleep through the burst and a quiet interval.
Their [audit](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/gps_service.cpp#L916-L965) counts missing seconds as well as corrupt sentences.
It can disable the experiment for the rest of the boot.

The [road test](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/investigations/ride-battery-2026-09-11.md#what-the-ride-validates) counted 16,161 valid sentences and one missing GGA/RMC epoch.
Two watchdog resets occurred. The later [I²C investigation](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/investigations/iwdt-light-sleep-2026-09-19.md#2026-10-03-one-more-on-the-sleep-hold-build--and-the-real-mechanism) found a failure with sleep held off.
Our [Wire failure](field-power.md#restart-during-the-stationary-test-13-december-2026) had a different stack.

Their guard reads UART2. The badge uses Serial1. First measure quiet intervals with the CPU awake.
Then try a timer wake before each expected burst in [Endurance](endurance.md). Keep the receiver powered during acquisition.
Track complete sky groups, lost epochs, earliest received byte, wake overhead and mAh.
Distinguish a missing report from a measured empty sky. Keep normal animation as the control.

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

Use our [H3-ordered square blocks](atlas-accelerators.md#chunk-placement-and-prefetch) and [existing underlay](../firmware/atlas_pro/src/card_terrain.h#L211-L270).
Try one extra 64,800-byte ink plane plus label candidates for the next likely camera.
Their [cache](https://github.com/RaemondBW/OpenTrailPaper/blob/52feb4ffbd7a90bddfe79275c614b2dde2afe464/src/map_base_cache.h#L25-L41) allows 1.5 degrees of rotation.
That angle moves a point 480 pixels from the centre by 12.6 pixels.
Project rail overlays and the base layer through the same camera.
Rank missing blocks by the probability of a visible track crossing and time to the page change.
Give priority to the current view. Cancel work on touch or a change of route.
Check the exact transform and edition before use. Add the current stops, probability band and marker at display time.
Compare cold reads, wasted bytes, energy and the longest marker gap against the [six-minute replay](europe-performance.md#live-marker-and-probability-band).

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
