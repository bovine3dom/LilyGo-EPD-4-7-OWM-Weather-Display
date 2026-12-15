<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Offline field atlas on the H752-01 GPS Pro

**Tap and release BOOT to sleep. Tap BOOT to wake.** The board leaves the map, **Asleep**, the battery percentage and **BOOT to wake** on the e-paper.

## Map and GPS replay build

**Prepared 12 December:** [Europe edition 8](../../docs/europe-badge.md) uses the card for the map and station search. The matching `h752_gnss` app keeps the receiver survey and the field routes. The installed badge uses the [standby and endurance build](../../handoff.md).

**Earlier image, installed 11 December at 20:09:18 UTC:** `rail-card-20261211-da561bc2`, source `7a2ebed`. The app write passed its hash check. The field image started on live GPS with all 23 timetables and the raw receiver recorder. The [read-only card check](../../docs/offline-card.md#check-a-card-already-in-the-badge) read the root of the rider’s existing 31.3 GB FAT32 card in 65 ms. The map, timetables and recorder still use internal flash. The app uses **6,497,936 bytes** and leaves **55,664 bytes** in `app0`. SHA-256: `da561bc241d9b9e7861caa34475e0980fd13e288d5d2b598b3ff17e790cf0f12`. The separate [codec trial](../../docs/field-codecs.md#decode-time-on-the-esp32-s3) checked 220 real tile decodes on this badge before the field image was restored with the card probe.

**Earlier Engelberg field image, installed 11 December at 19:45:43 UTC:** `rail-raw-20261211-9a21c277`, source `d8525d8`. The badge started on live GPS with all 23 timetables. It saves [satellite measurements](../../docs/field-gnss.md#estimate-a-track-interval-with-fewer-satellites) during a ride. The laptop read six complete receiver packets from flash. Indoors, the requests for raw distances and satellite coordinates received acknowledgements only. The app uses **6,487,296 bytes** and leaves **66,304 bytes** in `app0`. SHA-256: `9a21c2778421c1b8d438eb0068c5fd33d63b032c8dc8de44f15ea3935862d5bd`.

**Earlier image, installed on 11 December at 18:54:24 UTC:** `gnss-orbits-20261211-1195c120`, source `5644047`. The app write passed its hash check. The badge started on live GPS with all 23 timetables, including Luzern–Engelberg. The [GPS acquisition recorder](../../docs/field-gnss.md#check-why-a-receiver-has-signals-but-no-position) returned its first satellite orbit and distance reports. The laptop saved 433 ride records before the updates. The app uses **6,551,792 bytes** and leaves **1,808 bytes** in `app0`. SHA-256: `1195c12022cafc687b893637d661b89a365fc5e277011cfccd7bbeeb04a2a2f7`.

**Engelberg timetable for 12 December:** The laptop installed and verified `engelberg-20261211-16c2c884` at 18:47:55 UTC. Source: `47775e3`. The host checked all 19 Luzern → Engelberg and 19 return trains against the published calls. The picker found a train in each direction after a simulated ten-minute GPS gap. The other 22 field paths and timetables match the preceding edition byte for byte. The GPS replay uses lossless compression. The image uses **6,550,000 bytes** and leaves **3,600 bytes** in `app0`. SHA-256: `16c2c884e444cf968343121855d108a242272a9aaae7160e6967519ce21b0110`. See the [map and timetable coverage](../../examples/field-atlas/switzerland/README.md).

The laptop installed **`feedback-20261211-c641e260`** on 11 December 2026 at **18:24:47 UTC**. Source: `53d4a00`. The app write passed its hash check. The image uses **6,549,152 bytes** and leaves **4,448 bytes** in `app0`. The badge booted in live GPS mode, detected touch, passed both font checks and loaded 22 field timetables and 446 fine terrain tiles. The laptop exported the [Luzern ride](../../docs/field-gnss.md#luzern-open-air-walk-11-december-2026) before the app write. The second slot and fine terrain stayed in place.

The laptop installed and verified **`davos-log-20261211-7087eae6`** on 11 December 2026 at **16:31:38 UTC**. Source: `d8210c1bb7fd90a67196de68d58cee022f937934`. App SHA-256: `7087eae61232bcd0929ac5c2c0f626682e6298e6d32bf63bcde0783da8e447e8`. The image uses **6,550,768 bytes** and leaves **2,832 bytes** in `app0`. The badge loaded 22 timetables and 446 fine terrain tiles. It verified that the entire second slot was erased before it started the [offline ride log](../../docs/offline-flight.md). The first USB export contained 18 records, including 13 GPS fixes. All 18 passed their checksum checks. After the export, the badge restarted and continued the same log. A second check found 80 records and a valid GPS record at the end.

**Main menu → GPS replay** switches the position source. Both sources use the same railway map, tracker and offline timetable. See the [map comparison, data sizes and coverage](../../examples/field-atlas/switzerland/README.md#explore-the-scenery).

The laptop installed **`junctions-20261211-a94e290a`** on 11 December 2026 at **15:50:56 UTC**. The app hash matched after the write. Source: `852fd74b6a3473739169a047368cb1081b1dab12`. App SHA-256: `a94e290a09aaa239f4ce90585014e82120573d38c814b2e26ab290c112e56a12`. The image uses **6,552,896 bytes** and leaves **704 bytes** in the app slot. The badge loaded 22 timetable sections, passed both font checks and drew the live map. The [shared-track picker](../../docs/rail-fusion.md#find-trains-on-shared-track) searches nearby sections from the measured ride history. Send `y` to read its choices over serial. On the northbound IC21, the first measured fix at 15:58:18 UTC selected the Gotthard north table. Its local guess was IR46 2430. The picker also offered IC21 684 to Basel SBB. The rider selected it 10.2 seconds after the last measured fix. The badge switched to the base-tunnel timetable and continued its scheduled motion during the signal gap.

The laptop installed and verified **`picker-ends-20261211-ce2c4c4f`** on 11 December 2026 at **13:56:37 UTC**, after the [Locarno GPS comparison](../../docs/field-gnss.md#locarno-lakeside-11-december-2026). Source: `1ebcda27a746f4c1d59ce86eb6469deda9fa7832`. App SHA-256: `ce2c4c4f67f20f3246e1f16c73331373bec8d86fc143d0c87d59e095e9c96a2c`. The image uses **6,546,928 bytes** and leaves **6,672 bytes** in the app slot. The badge loaded 22 field timetables and 446 fine terrain tiles. Both font checks passed. The first measured receiver epoch arrived at 3.034 seconds. The panel drew the live GPS map. The [train picker](../../examples/field-atlas/switzerland/picker-ir26.png) shows each train's initial departure and final arrival. The [rail estimator](../../docs/rail-fusion.md) uses dated timetable calls and observed tunnel passages during signal gaps.

The preceding signal-logging image was **`gnss-map-20261211T1118Z-bcb0afb3`**, installed on 11 December 2026 at 11:25 UTC. The app uses **6,496,832 of 6,553,600 bytes**, with **56,768 bytes free**. The fine terrain occupies **3,538,885 of 3,538,944 bytes** in the separate data partition. Readback matched the complete padded map. The badge loaded 904 base tiles, 446 fine tiles, 735 close shade tiles, 390 lake rings and 22 timetable sections. Both font checks passed. The second app slot and the NVS data remain in place. Source commit: `248258648e358197676d16e0692bbcbce8c485f9`. App SHA-256: `bcb0afb371082f1bd05359d307dd017d204e5fb6ab31e0b9dad86e93eabe9c2d`.

The 21 min 19 s host replay used the release assets. The matcher had one candidate (**S17 12341**) at 1 min 41 s and confirmed it at 4 min 46 s. The recorder measured 28 s at Murg. The marker advanced 331 m during the test signal gap. These are replay measurements.

## GPS reception

The host verified the [wide rail acquisition candidate](../../docs/rail-fusion.md#acquire-a-railway-from-a-sequence-of-offset-fixes) from source `e834230`. Its image uses **6,551,712 bytes** and leaves **1,888 bytes** in `app0`. SHA-256: `6a29431a5b2a8c59143ae74cdbd49878ed80c33a072e710074a8c53f2103cc01`. The Luzern field recording used image `7087eae6`. The feedback image includes the wider search.

See [receiver signal strength, startup timing and scheduled tunnel passages](../../docs/field-gnss.md). The host can compare a ride with tunnel portals using the same offline map and timetable as the badge. Send `k` over serial to export the signal history. Uppercase `K` makes a read-only query of the live receiver.

## Installation history

The earlier unified-map candidate `399d578d4d43582d08db2772e575f67bd1c7d27314b1e78aa7555479a2a5b049` was staged on the laptop. For the receiver comparison, the laptop installed the archived 16:19 and 16:32 field images in succession, then installed the signal-logging unified map above.

On 11 December 2026 at 09:21 UTC the laptop verified **`scenic-20261211T092002Z-de744dc1`** on the H752-01. The image uses **6,488,816 bytes** of the **6,553,600-byte** app slot. It leaves **64,784 bytes**. The badge loaded the scenery layer and 22 field timetables. **Walensee demo** opened printed page 139 at 40 m/pixel. The panel counter advanced from 15 to 27 on that view. See the [map comparison](../../examples/field-atlas/switzerland/walensee-compare.png). SHA-256: `de744dc155bb13bc14253c73f605dc9e18d10b63247f110f4bd31dc961819d40`.

The preceding build was **`batterytrial-20261210T231248Z-9821b40c`**, installed on 10 December 2026 at 23:13 UTC. It verified the **6,248,368-byte** app write and restored the serial logger. The badge booted, loaded 70,709 rail edges, 22 field timetables and 1,959 station points, detected touch and passed both font checks. Open **Main menu → Battery test**. On battery, select **Full: ~2 h 10** to start the [overnight test](../../docs/field-power.md#run-the-overnight-test).

The preceding image is **`coastmeter-20261210T153144Z-80ffbdd5`**. The laptop verified its **6,425,888-byte** write on 10 December 2026 at 15:32 UTC. The live matcher found six candidates on the Mittelland fast line. During a BOOT test the same running app resumed after 20.5 seconds and projected 677 m along the railway before its next GPS fix. See [battery measurement and the GPS benchmark](../../docs/field-power.md) and [reverse tunnel recovery](../../docs/badge-tunnel.md).

The laptop installed **`fieldride-20261210T151802Z-200b4a34`** on 10 December 2026 at 15:19 UTC. The flash tool verified the **6,423,312-byte** write. At startup the badge loaded **70,709 rail edges** and **22 local timetables**, detected touch, passed both font checks and acquired the Hauenstein line with live GPS. The gauge reported 80% and +393 mA on USB. See the [map, field dates and data credits](../../examples/field-atlas/switzerland/README.md).

**[Battery reserve](../../docs/endurance.md#battery-reserve):** On battery, the badge selects Endurance at 15%. At 5%, it saves the ride and switches off. Connect USB to start charging.

**BOOT pauses the ride. Power off saves and closes it.** A BOOT wake resumes the running program in RAM. GPS starts again, and the time asleep counts as a GPS gap. The **Power off** menu replaces the old font sample page. The font pixel checks still run at startup.

### Earlier field builds

The laptop installed **`fieldch-20261210T143647Z-77f3086d`** at 14:37 UTC. It displayed the Swiss rail map and supported drag, pinch and rotate. This image is the rollback copy for the field journey.

The laptop installed **`rideclock-20261210T134425Z-d5e423`** at 13:45 UTC on 10 December 2026. The installer verified the 5,570,448-byte write and restarted the serial logger. The badge detected the GT911, passed both font checks and drew the overview. Tap the map footer to select a train from the current ride log.

The laptop previously installed `cockpit-20261210T131537Z-16aab1` on 10 December 2026 at 13:16 UTC. The flash tool verified the application hash. At startup the badge detected its GT911 touch controller at `0x5d` (540 × 960), restored the frontlight, passed both font checks and drew the overview while it acquired GPS. The gauge reported 31% and +397 mA on USB. The previous open ride was cleared for an automatic identification test. The first dated fix on the railway arrived 36.711 seconds after boot. Sixteen services fit that first position. During a later signal gap the log showed a coasting marker and a fix age of 9.3 seconds. Touches on the two light controls set and saved the corresponding PWM levels. Saved rides and preferences stay in NVS.

The previous build added automatic train identification. The laptop installed that image on 10 December 2026 at 12:46 UTC. Operation: `identify-20261210T124519Z-03d9a4`. The flash tool verified the written image. The badge started in live GPS mode, passed both [font checks](../../docs/h752-font-check.md) and drew a GPS map page. The first 25 seconds gave 338 valid GNSS messages and zero checksum errors. The battery gauge showed 18% and about +395 mA on USB. Check the menu on the display and compare the automatic match with the train during a ride.

The previous portrait image, `portrait-20261210T093755Z-f4cbff`, is available for rollback. On that image the first automatic pan with live GPS took 33.8 seconds.

## Controls

**Page feedback.** Touch a row to see its border flash. Release to open it. A [small wheel at the upper left](../../examples/field-atlas/switzerland/loading-terrain.png) turns while the map or the train list loads. The wheel disappears when the new page settles. A slow automatic map redraw also shows the wheel. The train marker and map gestures keep their usual updates.

The [input task](src/panel_ui.h) reads the touch controller and S3. It runs above the map and timetable task in the [ESP32-S3 scheduler](https://docs.espressif.com/projects/esp-idf/en/v4.4.4/esp32s3/api-reference/system/freertos.html). It draws feedback on a copy of the last complete page. The application opens the selected page after the panel driver reports that the first flash has settled. The input task checks the wheel every 200 ms during a load. An active full clear finishes its waveform first. Input received during that clear takes priority when the waveform ends.

To check the physical display after the Davos ride export:

1. Open the main menu. Touch **Terrain map**. Check the row border, the wheel, then the finished terrain. Tap the round touch key to return.
2. Open **Matching trains**. Check that the wheel turns during the search. Return to the map and drag it. Lift your finger to keep the new position. Tap the crosshair to resume tracking.
3. Send `v` over serial. `ink_idle_ms` measures the time from the accepted input to the first driver idle report. `page_submit_ms` measures the time from acceptance to the completed page submission. `spinner_steps` counts animation steps since boot.

| Action | Result |
| --- | --- |
| Start the board | See the map sources, then the live GPS map. The receiver can acquire a fix during startup. |
| Tap S3 on a map, the startup card or Trip details | Open the [main menu](../../examples/field-atlas/switzerland/scenic-menu.png). |
| Tap the round touch key | Switch between the main menu and the last map. |
| Drag the map or use two fingers | Pan, pinch to zoom, or rotate. Touch the crosshair in the upper right to follow the train again. |
| Touch either live map footer row | Open **Matching trains**. Touch a train to select it and return to the same map. On the Europe badge, touch **Change trains** to match the next train and keep the trip open. |
| Touch the map above the footer, then touch a menu item | Open the menu and select that item. Touch the back arrow on a trip card to return. |
| Touch **−** or **+** beside the sun | Set the frontlight to off, low, medium or high. The badge saves each change in NVS and restores the level at wake, boot and after an app-only flash. |
| In the menu, tap S3 | Move the outline to the next item. After the last item it returns to Zoom map. |
| In the menu, hold S3 for about one second and release | Open the selected item. **Zoom map** follows the train at the local rail scale. Touching the map footer opens the picker from any live map. **Overview map** shows the full route. **Terrain map** shows the valley and summits. |
| Select **Matching trains** | See only the services that still fit this ride. The badge continues to identify the train as you travel. To use the individual estimate for a known train, hold its row. Select **Change trains** to resume automatic matching. The flash pilot uses **Use automatic**. |
| Select **Trip details** | See your estimated delay here, last measured station delay, trip time, moving time, GPS gaps, speed percentiles and measured stops. If the stops fill more than one page, hold S3 for the next page. |
| Select **Reset trip** | Review the whole trip. Touch **Save and reset**, or hold S3 again and release, to save it and start another. Touch **Cancel**, tap S3 or wait 15 seconds to keep the current ride open. The GPS receiver and rail filter keep running. |
| Select **Saved rides** | Review up to eight saved summaries, newest first. Tap S3 for the next page. Hold S3 to return to the menu. |
| Select **GPS replay** | Switch between the receiver and a dated Murg–Sargans ride. The switch returns to the last map. Trip details, measured dwell, matching trains and the footer follow the selected source. The badge pauses the real ride during replay and restores it when you switch back. |
| Select **Battery test** or **Sources** | Run the [battery experiment](../../docs/field-power.md) on battery, or read the map credits. |
| Tap and release BOOT | The map shows **Asleep** and **BOOT to wake**. The app turns off GPS, touch, frontlight and panel power. Tap BOOT again to resume the last map and brightness. |
| Select **Power off** | On battery power, touch **Power off** again to save and switch off. The power key or a USB cable starts the board. On USB, unplug the cable and wait for the confirmation button. **Cancel** keeps the ride open. |

The first row contains the scale, measured speed, battery percentage and battery time. The [local clock](../../docs/world-clock.md) is immediately left of the north pointer. GPS supplies UTC and location. The badge selects the zone offline and keeps time through a signal gap. **⚡** marks time to full; **left** marks time to empty. The lower eight pixel rows stay clear of the case. See [four sample footers](../../examples/field-atlas/zurich-chur/instruments.png). Speed comes from the last measured receiver speed. Position-only messages leave it in place. After three seconds, `~` marks a speed from rail prediction. A dash means a speed estimate is unavailable. A hollow marker shows an uncertain position. A dot shows a stopped train or a free position. A small notice on the map identifies acquisition or a battery-saving GPS pause. The [map sources](../../examples/field-atlas/zurich-chur/map-sources.png) stay accessible through S3.

### Trip recording and storage

The station recorder starts the trip with the first real GPS fix. It records on the map and in the menu. A stop can appear on Trip details before the badge identifies a train. The recorder uses the [physical station index](../../docs/offline-rides.md#measure-the-ride-independently) and can use a group of stationary positions when GPS speed is missing. The battery test pauses the ride and records a GPS gap. Only receiver observations enter the ride. [Trip details](../../examples/field-atlas/zurich-chur/rides/trip-details.png) shows the moving median, 90th and 95th percentiles. A `+` after a dwell means the receiver observed part of the stop. Up to 48 station visits fit in each summary. The page also shows the count of additional visits.

The first corridor build used a **40,058-byte** offline timetable for Zürich–Chur, valid **10–26 December 2026**. The current build uses the [long calendar](../../docs/offline-card.md) and [dated field timetables](../../examples/field-atlas/switzerland/README.md#field-timetable-915-december-2026). It checks travel direction, movement along the track, measured stops and stations passed at speed. A single remaining run can appear as **Likely train** on the first leg. Measured calls at two distinct stations can confirm that run. The [live comparison](../../examples/field-atlas/zurich-chur/rides/express-progress.png) shows **Est. 5 min late** at your current position. It places each fresh GPS fix between the train’s scheduled departure from one station and arrival at the next, in proportion to distance along the track. **Plan: ~10:35 here; Sargans 11:02** distinguishes the estimated passage time from the published next arrival. The line starting with **Last** keeps the measured station delay.

During ambiguity, Trip details shows how many services fit. [This express replay](../../examples/field-atlas/zurich-chur/rides/auto-express.png) shows three trains and a range of **2 to 32 min late**. [Matching trains](../../examples/field-atlas/zurich-chur/rides/matching-trains.png) lists those three. The Europe badge keeps the selection until you select **Change trains**, choose another train or start a new trip. The station footprints and ride recorder also work after the timetable expires. A matched train adds a [second row to the map](../../examples/field-atlas/zurich-chur/rides/matched-map.png): **IC3 765  > Sargans  11:02  ~2m late**. The time is the published arrival. `~` marks a delay estimate between stops. `last` marks the most recent measured comparison, or `last ~` the last running estimate when there is no measured stop. A signal gap can move the map marker; only new receiver observations update the timetable comparison. An [ambiguous map row](../../examples/field-atlas/zurich-chur/rides/map-guess.png) shows the candidate count. **Guess** marks the run that best fits the observed ride history. Equal best scores leave the count on its own. Touch the footer to correct a guess, including during a GPS gap. A selected run gets its own comparison. Automatic identification continues independently.

[Reset trip](../../examples/field-atlas/zurich-chur/rides/reset-trip.png) writes one summary to the existing NVS partition and reads it back before clearing the counters. A failed save keeps the ride open. On the ninth save the new summary replaces the oldest. [Saved rides](../../examples/field-atlas/zurich-chur/rides/saved-ride.png) shows the archive. To export it, send `j` over serial. Pass the captured text to `python3 tools/ridebook/export_rides.py < serial.txt > rides.json`. Keep the file private: it contains station names and times.

BOOT light sleep keeps the open ride, selected train and camera in RAM. The marker coasts along the known railway from the last measured motion. A fresh GPS fix replaces the estimate. Sleep time counts as a GPS gap. A cold start begins a new ride. **Power off** first commits and reads back the current ride summary in flash. A failed save keeps the ride open. The trip summary uses data in RAM. The [offline ride log](../../docs/offline-flight.md) separately saves sampled fixes, forecast errors, receiver signal, service choices and station events in internal flash. See the [data and test notes](../../docs/offline-rides.md).

### Battery time

The [BQ27220 gauge](https://www.ti.com/product/BQ27220) reports [time to empty][tte] and [time to full][ttf] in minutes. The app uses the net battery current and charger state to select the estimate. The gauge accounts for the slower charge near full. Give the gauge time to settle after a USB change. A dash in the time field means the gauge has yet to supply a usable estimate. During steady discharge, a leading `~` identifies an estimate from remaining capacity and average current. The sleep screen shows the last battery percentage before sleep. These register reads preserve the [USB charge policy](../charge_check/README.md).

### Full panel refresh

The driver [recommends a periodic clear after long animation][driver]. The app uses the preset [whole-panel clear][clear] and then paints the complete map, marker and footer. This clears residual ink. The [ED047TC1 panel data sheet][panel] gives panel drive specifications. The thresholds below are application settings for a ghosting test.

- Clear at startup or on the manual `c` command. During use, allow at least **10 minutes** between automatic clears. After 12 page targets, clean on a page change. Continuous changes on the same page can trigger a clean after **20 minutes of accumulated activity**. A long idle interval contributes at most 1.5 seconds on the next change.
- The first portrait build cleared at startup and every 12 page changes. The preceding identification build also counted 96 local marker edits, 1,200 moves, 180 seconds of motion or 128 footer edits. It allowed one clear per minute. Its field log contains two full clears 61 seconds apart.
- A static image stays on the glass. The panel supply times out after about five idle seconds. GPS and the CPU can still be awake. BOOT wakes the ESP32-S3 from light sleep. An active charger watchdog can also wake the CPU briefly for charger service.

## Maps and motion

**Zoom map** changes scale with train speed. **Terrain map** shows **21.6 km** across, with 200 m contours, shaded slopes and named summits. Gonzen (1,830 m) lies about 2.6 km from Sargans station. It fits on the terrain view even when it falls beyond the rail page.

The current camera uses the predicted railway position 25 seconds ahead. It keeps the background still until the train reaches the inner boundary. The foreground marker checks for movement every 40 ms.

For the original host reference, the host samples the line at 50 m intervals. It selects a portrait page angle that keeps the longest continuous railway ahead on screen. It makes pages for each travel direction. The page and its names stay still until the train reaches the inner boundary. The app checks for a changed marker every 40 ms. A host ride at 120 km/h had median page intervals of 29 s toward Chur and 30 s toward Zürich. Both directions showed a median 2.2 km of continuous line ahead after a pan.

The matcher uses connectivity, course, speed and a declared itinerary. For aligned train motion, it can acquire the planned line from up to 150 m away and retain it out to 240 m. A wide acquisition needs two consistent fixes. Ordinary rails use shorter distances. Sidings need a close fix. Recent train motion also helps retain a match during braking and a biased stop. After loss of GPS, the marker follows connected track at the last filtered speed. After three seconds the marker is hollow. At a switch the predictor follows the unique itinerary branch. A measured stop, an unresolved junction or the end of mapped track holds the marker. The first fix after a gap places it back at the measured location. A 300-second replay in each direction covered 9 km and 10 pages. The separate recorder counted the missing time as a GPS gap. The marker has 64 headings.

Send one USB command at a time. Leave at least 20 ms of silence after each command and wait for its response. The badge accepts an optional line ending. It rejects a burst of console text as one unit. The `v` report includes the count of rejected bursts (`USBINPUT dropped`).

Serial controls: `w` GPS replay switch, `v` read-only flash and panel report, `m` menu, `j` export saved rides, `d` battery test menu, `g` live GPS, `t` terrain, `o` overview, `i` sources, `p` power confirmation, `z` three-second sleep test, `b` export the saved battery test and live power trace, `B` arm the shared-supply test, `x` cancel bench, `?` wake and receiver counters, `c` full clear and repaint. Serial diagnostics include raw gauge times, fix age and lateral correction in metres. `RIDE auto` reports boot uptime, the time of the first dated corridor fix, time from that fix to the first automatic match, remaining candidates and the service label. `-1` means the event is pending. To read the buffered result from the laptop, run `device-logs --since 1800 --tail 3000 --json | jaq -j .data | rg "RIDE auto"`. The test can continue with the menu open.

## Storage

The application contains route geometry, fonts, timetables, lake polygons and elevation tiles. The separate fine map uses the data partition at `0xc90000`. NVS retains preferences, trips and battery measurements. The optional [ride recorder](../../docs/offline-flight.md) uses the last 4 MiB of the second application slot. Export the log before using that slot for a recovery image.

### Previous scenery edition

The [scenery edition](../../examples/field-atlas/switzerland/README.md#explore-the-scenery) adds lake shores, river lines, summits and contours to the field map. The original paper-style views occupy 293 separately compressed pages. A drag reuses one 64,800-byte plane in PSRAM for the existing ink. The device draws exposed ground from the field data and places the text again when the gesture ends.

The [compression comparison](../../examples/field-atlas/switzerland/scenic-codecs.json) uses the same page boundaries with DEFLATE and Zstandard level 19. The host decoded and compared every byte. Zstandard saves **672,191 bytes** across the tested blocks. The printed pages account for **435,247 bytes** and the new scenery lines for **889 bytes**. The totals cover data only. Benchmark the linked [decoder](https://github.com/facebook/zstd/tree/dev/build/single_file_libs), workspace and page latency on the S3 before changing the device format. To reproduce the comparison, run `python3 tools/field_atlas/compare_map_codecs.py firmware/atlas_pro` with libzstd installed.

The board has two 6.25 MiB application slots and a separate 3.375 MiB data partition. The 8 MiB PSRAM holds working data while the badge has power. Serial `v` reports flash, PSRAM, the active slot and fully erased data sectors, in bytes. It reads raw sectors while the filesystem stays unmounted. This badge reported **16,777,216 bytes of flash and 8,388,608 bytes of PSRAM**. All **3,538,944 bytes** of the data partition read as erased on 11 December. That reading came from the previous scenery build.

The preceding battery-test and station-recorder image uses **6,248,368 bytes** of the **6,553,600-byte** application slot. **305,232 bytes** remain. The Swiss and Riviera map uses **788,194 bytes**, the 22 field timetables and their rail paths use **221,756 bytes**, and the Zürich–Chur long calendar uses **47,395 bytes**. All three stay in internal flash. The build compresses three pilot graph tables, saves **687,872 bytes** of flash and expands **1,210,942 bytes** into PSRAM at boot. The [image check](../../tests/check_battery_image.py) verifies all 20 original book sections and the embedded field data. The preceding coastmeter image leaves **127,712 bytes** in its slot.

### Earlier builds

| Bytes | Previous portrait | Terrain build | Menu and ride build |
| --- | ---: | ---: | ---: |
| Compressed map page images | 2,099,352 (305 pages) | 3,127,857 (341 pages) | 3,127,857 (341 pages) |
| Embedded book, including graph, fonts and indexes | 3,393,865 | 4,429,608 | 4,471,607 |
| Complete application image | 3,772,128 | 4,813,520 | 4,890,384 |
| Space left in the 6.25 MiB application slot | 2,781,472 | 1,740,080 | 1,663,216 |

The live-delay build uses the same book as the menu build. Its application image uses **4,896,144 bytes**, an increase of **5,760 bytes**. The application slot has **1,657,456 bytes** free in that build. The automatic identification image uses **4,902,272 bytes**, with **1,651,328 bytes** free. Both use the same flash timetable. The active lookup index takes **4,508 bytes of RAM**.

The preceding touch build has 341 page images (3,107,611 bytes) and a 4,451,078-byte book. The full application uses **4,896,000 bytes** of the 6,553,600-byte slot. **1,657,600 bytes** remain.

The world-clock and ride-history image uses **5,570,448 bytes**, including the **667,073-byte** world time-zone table. The slot has **983,152 bytes** free. The open ride state takes **4,384 bytes** in the host build.

The board has 16 MiB flash, with two application slots and a separate 3.375 MiB filesystem. The installer writes one application and preserves the other slot and filesystem. The 1.89 MiB elevation grid in the example directory is a **host build input**. The device stores compressed pages from that grid.

The 1 January 2026 Swiss extract contains 447,161 unique rail vertices and 454,799 edges across 53,275 active rail, light rail, narrow gauge and tram ways. At the corridor's record sizes their geometry alone takes 7,670,479 bytes. One spatial reference per edge adds at least 1,819,196 bytes. Reproduce the count with [swiss_budget.py](../../tools/field_atlas/swiss_budget.py). For detailed national coverage, use a geographically indexed vector atlas and relief tiles on microSD. Read nearby tiles into PSRAM and render on each pan. A simplified national overview can have its own flash budget.

## Build and installation

Install the [host replay dependencies](../../tools/field_atlas/README.md#replay-the-supplied-pack). The example directory supplies both map inputs. From the repository root:

```sh
P="$HOME/.cache/lily-field-atlas/venv/bin/python"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 12 -- \
  env OPENBLAS_NUM_THREADS=1 "$P" firmware/atlas_pro/make_book.py
sogotf --wait --cpu shared --approx-execution-time 130 -- sh -ec '
  export CCACHE_DIR=/home/olie/.cache/ccache PATH=/usr/lib/ccache/bin:$PATH
  pio run -d firmware/atlas_pro -e h752_rail -j "$SOGOTF_THREADS"'
```

The output is `firmware/atlas_pro/.pio/build/h752_rail/firmware.bin`. A normal build creates route data and fonts. Use `make_book.py --reference-pages` for the optional, host-only comparison file. To install the fine terrain on this board, add `--terrain-detail examples/field-atlas/switzerland/terrain-detail.bin` to the staging command. The worker backs up the whole data partition and checks that it is empty or already contains this exact pack. It writes and reads back the pack before installing the app. A different filesystem or map stops the operation before any write. The [guarded installer](../../tools/field_atlas/stage_app.py) copies the complete image and verifies the hashes on the laptop. The `--start` option starts the detached flash. For this laptop use `--rsync-path /home/olie/.cache/lily-atlas-helper/rsync`. The previous portrait image has SHA-256 `927fd81375540ea6c39c441c6fb0f5c4ac4dcea4680eb2c7afbf4a9d0588306c`. Keep that image available for rollback.

The local terrain candidate is `~/.cache/lily-field-atlas/candidates/terrain-59ec75f5f4ab/firmware.bin`. Its SHA-256 is `59ec75f5f4abd8554e35b869b94e2605edadc382c05216f7d5aaea5dbfa36854`.

The menu candidate is `~/.cache/lily-field-atlas/candidates/menu-08f0b42d01ec/firmware.bin`. SHA-256: `08f0b42d01ec6b5e103d3c6dc6a52d92f4f140ba8373edf4e07b88497f5d1586`. The directory also contains the checked partition table and checksums.

The live-delay candidate is `~/.cache/lily-field-atlas/candidates/progress-a310278569ea/firmware.bin`. SHA-256: `a310278569ea5f462ed392a278537b5d6cd3ceda64fc88881d9125cdc837c048`. The ESP32-S3 build and offline image check passed. The [55-minute-leg replay](../../tests/test_rail_passage.cpp) uses the same route projection, timetable and Trip details renderer.

The previous automatic identification image is `~/.cache/lily-field-atlas/candidates/identify-03d9a4098928/firmware.bin`. SHA-256: `03d9a40989282eb890d5ca38dbfd2b94f3c7d54dd39f5d6b0015e135ae68522c`. The directory includes the checked partition table and checksums.

The preceding [Riviera field image](../../examples/field-atlas/switzerland/README.md) is `~/.cache/lily-field-atlas/candidates/riviera-14250acbbc1b/firmware.bin` (6,426,080 bytes). SHA-256: `14250acbbc1b970bf9cdff84e700e28e4f853c5786f8d4a27d77a8c67254bcd7`. The host checked the embedded timetable and all 168 Chiasso–Milano EuroCity run/dates in the source feed. The battery candidate includes these field timetables.

The installed station-recorder image is `~/.cache/lily-field-atlas/candidates/station-stops-9821b40cd202/firmware.bin`. SHA-256: `9821b40cd20230ad39d120ca1df2d6c333fba0f35880418c0adead70dbbcbfc9`. The app uses **6,248,368 bytes** and leaves **305,232 bytes** in the application slot. It includes the [overnight battery test](../../docs/field-power.md), the Riviera timetables and the [independent station recorder](../../docs/offline-rides.md#measure-the-ride-independently). The guarded app-only write preserved the partition layout and the NVS data.

The preceding local [battery-test candidate](../../docs/field-power.md) is `~/.cache/lily-field-atlas/candidates/battery-lab-d5de4923ed3e/firmware.bin`. SHA-256: `d5de4923ed3e64daf2317f56cf9eae2c723e3cb354506d00cb450201e06c5176`. It includes the Riviera field timetables and the original partition table. Check touch, wake, radio startup and checkpoint export on the connected badge before the overnight run.

The verified rollback image for this installation is `~/.cache/lily-field-atlas/candidates/coastmeter-80ffbdd57af4/firmware.bin`. SHA-256: `80ffbdd57af406c5a51ef8e786eae40d741d7ab62405f343ec6e1a5d80cf143e`.

The preceding application is `~/.cache/lily-field-atlas/candidates/fieldride-200b4a3451d9/firmware.bin`. SHA-256: `200b4a3451d90dd6fa183a5a7b79ca76cfaae64038cf55f9c05b4da7fa6cb700`.

The preceding clock application is `~/.cache/lily-field-atlas/candidates/rideclock-d5e4236ffa3c/firmware.bin`. SHA-256: `d5e4236ffa3cd83a3205df87b92b6586b1c3431e980e65b088ef9e053ec458af`. The app embeds both the map book and the [time-zone index](../../docs/world-clock.md).

The previous touch and trip-footer application is `~/.cache/lily-field-atlas/candidates/cockpit-16aab1ee0977/firmware.bin`. SHA-256: `16aab1ee0977e97f686d9afd7bb635f5f9a597f2f8b01a7ca00820550c2dbc37`.

### Checks on the reconnected board

1. Check the bottom margin, scale bar, speed, battery and north pointer on the glass. Touch the map, then the brightness controls. Open a map again and read the matched train row. Compare the gauge time and net current with USB power, then on battery power.
2. Run the battery test on battery. Check the track behind the marker during the close passes. Use `c` to compare the same view after a whole-panel clear. Look for `PANEL full clear + repaint` in the serial log during automatic cleaning.
3. Leave identification on automatic. After a surface station stop, open **Trip details**. Check the station name and measured dwell. A `+` marks a partial observation. Check that the row stays on screen after departure and through a tunnel. For a missed stop, capture the serial `DWELL` line at the platform with `?`. It shows the receiver epochs and station lookup result. Compare the candidate count and delay range in **Matching trains**.
4. On the Europe badge, open the train picker from the map footer. Touch **Change trains**. Check the trip clock, speed statistics and measured stops. Try Reset trip on a test ride. Tap to cancel. Compare the counters. Repeat and wait 15 seconds. Finally confirm with a second hold. Open Saved rides and compare the stored summary.
5. Tap and release BOOT on Trip details. Check the retained **Asleep** map and measure the sleep current on battery power. Tap BOOT. Check the open ride, the GPS gap and the saved history. Check that the selected frontlight level returns.

[tte]: https://www.ti.com/document-viewer/lit/html/SLUUBD4A/GUID-EDF7A3EC-27FF-485F-B8A6-CDAB19833C9B
[ttf]: https://www.ti.com/document-viewer/lit/html/SLUUBD4A/GUID-F47D83EC-820D-4643-BBD9-C8469B100936
[driver]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/README.md#tuning
[clear]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/EPD_Painter_1bit.cpp#L1039-L1079
[panel]: https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/hardware/ED047TC1.pdf
