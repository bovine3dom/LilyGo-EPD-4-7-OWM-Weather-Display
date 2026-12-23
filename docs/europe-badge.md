<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Use the European atlas on the H752-01

The December build uses the 13 December 2026 [Transitous export](planet-rail.md#refresh-the-source-from-transitous).
**Edition 19** contains 120 objects. They use **4,413,543,175 bytes (4.11 GiB)**.
The European window includes Britain and Ireland. The badge uses the files offline.

The round Home key opens the main menu from a map. From a menu or a settings page it returns to the last map.
The header arrow goes back one level. On battery, [Endurance](endurance.md) powers down touch. Use BOOT to resume live terrain.
Open **Settings** for [Bluetooth](phone-assist.md), [Date & time](world-clock.md), Walensee replay, Sources and [USB drive](#usb-drive).
Use the [battery fixture](field-power.md#run-the-overnight-test) for a full power test.
**Position evidence** stays on the main menu.

## Overview and faster station lookup

Select **Overview** to see the full atlas. At rest, north is at the top.
Above 2 m/s, the badge uses the direction of travel if the estimate is current.
The map keeps its angle through small changes of direction (up to 15°).
Drag with one finger. Use two fingers to turn or scale the map.
Tap the crosshair to resume automatic control.

The [optional flash cache](../tools/field_atlas/fast_atlas.py) adds coastlines and cities
above 850 m/pixel. It also supplies name searches for **From / To**.
Start typing the destination as soon as the second keyboard appears.
The badge collects the keys while it reads the departure board.
The list then shows the destinations you can reach from this station on one train.

### Build the flash cache

Use the local atlas copy and a Python environment with Shapely and osmium.
Set `STAGE` to the directory that contains `FIELDATLAS`. Start in the project root.
Set `RAIL_PBF` to the filtered `rail.osm.pbf` from the [rail build](../tools/field_atlas/build_rail_region.sh).
The tool checks its SHA-256 against the track object. Keep the cache for this card edition.

```sh
export LILY_FAST_ATLAS="$PWD/firmware/atlas_pro/.pio/europe-fast.bin"
mkdir -p firmware/atlas_pro/.pio
python tests/check_wide_rails.py
python tools/field_atlas/fast_atlas.py "$STAGE/FIELDATLAS" "$LILY_FAST_ATLAS" --rail-pbf "$RAIL_PBF" --compact --motion-hours
python tests/check_europe_badge.py "$STAGE" --cache "$LILY_FAST_ATLAS"
(cd firmware/atlas_pro && pio run -e h752_europe)
python tests/check_battery_image.py --env h752_europe
```

The standard `h752_europe` build includes the local departure clock, up to six service clocks and the two-core worker.
Use [Train motion · batched](phone-assist.md#share-train-motion-with-sidecar-125) to share accelerometer scores.
The badge uses them [during search and on timed routes](rolling-delivery.md#use-motion-before-train-selection).

The compact edition 19 cache uses 3,861,485 bytes for names and maps.
The [time masks](atlas-accelerators.md#motion-page-time-masks) add 156,130 bytes. The total is 4,017,615 bytes.
The `h752_europe` travel image at `94185df` uses 6,326,512 bytes with this cache, both clock cores and the joint trial.
The application slot has 227,088 bytes free. The [search probe](live-service-trial.md#badge-configuration) uses a separate build.
The badge keeps the ranked search lists in flash and builds the latitude grid in PSRAM.
This saves 359,640 bytes of flash for Bluetooth. The badge submitted the first keyboard in 274 ms
and the second in 27 ms with the compact cache.
The build checks the station records, offsets, search lists, latitude grid and rail chains.
The badge compares each source digest with the mounted card manifest.
If the name table changes, the badge reads the new directory from the SD card.
The host publisher includes [compressed station tables and moving-train indexes](atlas-accelerators.md#timetable-pages)
for faster SD reads with the same cache. Use `LILY_SD_FAST=1` for the reader.

### Check the wide railway map

The left image shows the old grid at 5,600 m/pixel. In dense areas, almost every cell contained track.
The renderer joined adjacent cells along diagonals. The right image shows the same area with the new rail layer.

![Central Europe at the same angle and scale, grid and rail chains](../examples/field-atlas/europe/overview-rail-comparison.png)

Railways: [© OpenStreetMap contributors](https://www.openstreetmap.org/copyright).
Names and water: [GeoNames and Natural Earth](europe-scenery.md#what-the-sources-contribute).

The [builder](../tools/field_atlas/wide_rails.py) joins consecutive points on each mapped railway.
It keeps junctions when it simplifies the paths. The two layers use 391,040 bytes together.
At 1,400 m/pixel the display uses regional railways. At 4,200 m/pixel it switches to main and high-speed lines.
These layers affect drawing only. The estimator uses the detailed railway graph.
Omit `--rail-pbf` for the grid version. This version uses the finer card grid when it fits.
See the [speed checks](europe-performance.md) for measurements and test commands.

## What the badge can use

- Build `h752_europe` for the SD card. This image has the display resources, the zone tree and the Walensee GPS trace in flash. The trace and a live ride use the same maps and [train estimator](rail-fusion.md).
- For all regions, including Switzerland and the Riviera, the card supplies [railways](europe-rail-map.md), [terrain](europe-terrain.md), [water and names](europe-scenery.md) and [station times](station-card.md). The reader loads a small rail graph around each part of the journey. During a GPS gap it [splits the forecast at junctions](rail-model-audit.md#propagate-the-train-through-a-junction).
  The SD task can load up to 24 extra track windows ahead of the forecast.
- The automatic station search uses dated GPS measurements. The badge retains measured stops in RAM. After eight seconds of stillness, it looks for stations within 450 m. It distinguishes an observed arrival from a first fix on the platform. Slow departures require [measured displacement](station-card.md#how-a-lookup-works). **Trip details** shows measured dwell. A plus sign identifies a partial observation. Sleep and GPS gaps add zero measured dwell.
- The matcher keeps the first and the three most recent visits on the current train. It checks trains from five minutes early to one hour late. At the first platform, it updates the search every two minutes while the receiver measures a standstill. The list stays steady while the picker is open. The delay appears after a measured arrival, departure or passage. Tap the map footer to review the matches. Use **More matches** for the next group. A GPS gap preserves the results.
- At a connection, tap the map footer and select **Change trains**. The badge starts automatic matching for the next train. The GPS tracker, trip clock, speed statistics and measured stop list continue. A measured stop on the platform can help identify the next train.
- At the end of the journey, use **Reset trip → Save and reset**. The summary can identify the last train. The detailed card stop list stays in RAM until the reset.
- A single match or a rider selection can load a [directed path](route-geometry.md) from the dated planet table. The December table has geometry for 15,664,560 of 15,837,971 legs (98.91%). For inferred paths the router checks the approach and the exit at a station. The reader keeps up to 48 calls and 80 recent receiver measurements. A break in the geometry, a second fork or the vertex limit can shorten the route. A later measured station can start a new section. You can select a train during a GPS gap.
- Both timetable formats feed the same `RailFusion` estimator. For [eligible intermediate calls](planet-rail.md#check-the-13-december-2026-import) with equal times, the importer sets the arrival up to 30 seconds earlier. The published departure stays fixed. The first usable measurement can locate the train on its route. The marker, probability band, speed, next call and estimated delay use that result. The `~` sign identifies a forecast. Each path includes the running profile, braking and station waits. The marker can pass several stations during a GPS gap.
- All five timetables have route and moving-search indexes. A single moving fix with speed and course can suggest services between stations. A pair of positions can also supply direction. At a station, it uses the stop observations. Only a measured visit adds to the dwell log.
- The card includes tunnel boundaries, available speed limits, platform tracks, rail elevation and a terrain horizon. The estimator can retain several platform tracks for one train. The tunnel update includes [carriage shielding](rail-fusion.md#distinguish-a-tunnel-from-a-shielded-antenna). The endurance timer uses the active route, tunnel cover and next stop.

The [dated planet file](planet-rail.md) spans 1 December 2026 to 31 December 2027. [Coverage varies by operator and date](europe-rail-map.md#what-fits). The British, Irish and Italian supplements can supply a supported recurring weekday pattern. The display marks these results **Usual**. The map stays available after the timetable dates.

### Start a trip before the first fix

1. Tap the map footer. Select **From / To**.
2. Select **Previous**, **Here** or **Next**. Enter the station name. Select a delay if necessary. The initial setting is **0m**.
3. Select the station. If the badge requests the time, enter the date and local time at the station.
4. Type a destination or select **Any stop**. Select the train. The selection fixes its identity until you clear it or reset the trip.

The keyboard covers 53,933 station IDs from five tables. The fast build reads its 1,432,077-byte dictionary directly from flash. The plain build loads it into PSRAM. It uses 38,627 groups of names and locations. A station search checks the area within 450 m across all sources. The destination list includes names near an onward call. This lets you type a local name for a foreign operator's stop. Typing uses RAM. A departure search can use several card sessions. The list shows up to 30 choices.

**Here** records the observation time when you select the station. The running spread grows with travel time. A wait before departure adds zero running variance. A fresh fix can locate the platform. The next measurement can narrow the spread. Only measured visits add to the dwell log.

### Read cross-border times

The clock runs in UTC. Two distinct GPS epochs in a new zone within ten seconds confirm a change. In a GPS gap, the clock can follow the selected route. Every 15 seconds it samples the map probability cells. It changes the display offset when at least 97.5% of the weight agrees with the marker offset. The [display zone](world-clock.md#travel-across-a-time-zone-boundary) survives isolated fixes and trip changes. The GPS zone and UTC clock keep their measured values. The picker uses each station's local time, including the date of the call. A selected service keeps its original day across midnight. A later stop on that service can restore the next call after an unrelated observation.

### Check operator coverage

The [card audit](planet-rail.md#check-the-13-december-2026-import) compares every run with the regional export. The [Riviera test](../tests/check_riviera_coverage.py) also checks an independent publisher. On 13 December 2026, the planet file supplied seven of the 14 direct Genova Piazza Principe–Ventimiglia trains. IC 518 had a five-minute difference. The [Trenitalia file](../examples/field-atlas/europe/trenitalia.md) supplied all 14 with matching endpoint times. It adds 7,827,456 bytes and covers 15,704 run records with 191,501 calls.

The badge first checks the planet table. The rank score adds the absolute time differences and twice the changes in those differences, in seconds. A score above 900 or an empty result starts a check of the regional timetables. The best table supplies the list. This policy can hide a regional option while another planet service still fits. The **From / To** search checks all five tables together.

### Retirement checks

Keep the `h752_gnss` rollback image until the badge passes the physical checks.
Check the card reader, map, train search, trip replay, logging and sleep on the badge.
Use the same train estimator for both images.

## USB drive

Use a trusted computer. It can read the entire SD card, including location records.
Use the USB drive between journeys. A transfer ends the current ride.

1. Connect the badge with a USB data cable. Stop any replay.
2. Open **Settings → USB drive**. Select the access type:
   * **Read only**: copy [ride logs](offline-flight.md#export-after-the-ride) to the computer.
   * **Read & write**: [install an atlas](#install-after-the-unmetered-transfer) from the computer.
3. Wait for the computer to show **Rail Atlas SD**. The volume can show its original FAT32 label.
   The badge saves the ride and pauses recording. The drive replaces the USB serial port.
   If a save fails, the ride stays open. Check the card and open **USB drive** again.
4. Keep USB connected until the computer completes the transfer and all checks.
   Use **Eject** on the computer. If the badge still shows **USB drive**, disconnect the cable after ejection.
   The badge restarts, reads the card again and returns to the map.

The firmware shares a single FAT32 volume with 512-byte sectors. It protects the partition table.
Only a tap on **Read & write** gives the computer write access.
The ordinary firmware requires a local action for either access type.

### Check a new USB connection

1. Select **Read & write**. Copy a small file with a unique name to the root of the card.
2. Eject the drive. Wait for the map. Select **Read only**.
3. Compare the SHA-256 of the copy with the original on the computer. Eject the drive again.
4. Remove the test copy at the next write session. Keep the atlas and ride folders intact.

On 20 December 2026, Linux identified the H752-01 as a 29.2 GiB USB drive.
The disk and the FAT32 partition both reported read-only access.
The remote session required local permission to mount and eject the drive.
A 90-second read-only test ended automatically. The serial port returned and the badge verified a new ride log.
The ordinary firmware keeps the session open until ejection or cable removal.

## Install after the unmetered transfer

1. Use [USB drive](#usb-drive) with **Read & write**. For a large transfer, you can also use a separate reader.
   To use a reader, save the trip and put the badge to sleep before you remove the card.
   Copy `FIELDLOG` to private storage. Keep the original FAT32 filesystem. Allow **5 GiB free** for a first install.
2. Use the complete edition directory on the computer. The laptop copy is `~/.cache/lily-field-atlas/europe-20261213-19/`. It includes `card.py`, `SHA256SUMS` and `FIELDATLAS/`. Keep the source files on disk until you verify the card.
3. Go to the local edition directory. Set `CARD` to the actual mount point. Use Python 3.11 or later. Check the files and plan the copy.

   ```sh
   CARD=/media/card
   sha256sum -c SHA256SUMS
   python3 card.py from-edition . "$CARD" --generation 19
   ```

4. Check the destination and the data size. Then install and verify the edition.

   ```sh
   python3 card.py from-edition . "$CARD" --generation 19 --apply
   python3 card.py verify "$CARD"
   ```

   The installer verifies the objects, compressed timetable files and credit files before it publishes the new manifest.
   It copies the matching `FIELDATLAS/fast/*.lz4` files listed in `SHA256SUMS`.
   Each installer run reads an unchanged atlas object once across both manifest slots and the copy plan.
   The next run checks the objects again. A second installation can restore a missing compressed file and keep the same card generation.
   The destination assigns its own generation. An empty destination starts at 1. The installer preserves previous objects and ride logs. Source notices are under `FIELDATLAS/credits/`.
5. Eject the drive through the operating system. If you used a separate reader, insert the card in the sleeping badge.
   If the edition needs a new `h752_europe` image, use the guarded application-only update after the serial port returns.
   Keep the partition table, internal ride records and settings in place.

## Check the badge at a desk

On USB, let the live map start. Send uppercase `A` in the serial console. If `SDCHECK busy` appears, wait for the receiver survey to finish. Send `A` again.

The command checks a fixed Chiasso–Como example in a separate reader. Expect five matches. The first suggestion is **S10 25117**, **Como Camerlata**, **+7 minutes**. The detached map opens at Glenfinnan. Check the railway, water, names, map scale and return control. Repeat `A` and compare `SDCHECK` and `SDTERRAIN` for cold and warm reads. Send `v` for `SDUSE` and the panel counters. Tap the location control to return to the live map. The ride recorder continues to use the receiver.

Check **Trip details**, the picker, BOOT sleep and wake on a real journey. Check the [battery report](field-power.md#measure-card-activity-on-a-ride) after the ride.

### Check railway zoom

Connect USB. Wait for the live map. Send uppercase `Z` six times.
Wait for the map to finish after each command. Send `v` to check the panel frame count.
Send `g` to return to the live map.

Each command sets a rotated camera. Compare the `SDTRACK` checksum with the table.
The checksum covers the one-bit railway layer before the badge adds names and symbols.
The [host replay](../tests/test_europe_badge.cpp) exports the six maps as `zoom-0.png` through `zoom-5.png`.
It also compares a rotated pinch preview with a fresh draw at twice the magnification.

| Centre | m/pixel | Railway source | Host and badge CRC32, edition 19 | 13 Dec, ms | 14 Dec, ms |
| --- | ---: | --- | --- | ---: | ---: |
| Zürich HB | 1.6 | Edges | `b016425e` | 1,683 | 662 |
| London | 12 | Edges | `8ba75494` | 3,066 | 1,141 |
| London | 56.77 | Grid 0 | `10cd659b` | 1,708 | 892 |
| London | 184 | Grid 0 | `acc607ea` | 2,329 | 1,059 |
| Zürich HB | 515 | Grid 1 | `b319f777` | 1,997 | 909 |
| Frankfurt | 850 | Grid 1 | `62af1979` | 2,395 | 1,301 |

Each column gives the full map draw times for one sequence on the H752-01.
The 13 December build used 4 MHz reads. The 14 December build used 20 MHz reads and the flash cache.
The checksums apply to the current renderer. The original 850 m/pixel checksum was `aa22b12e`.
The current renderer calculates one reciprocal per camera.

The original east-up Overview used 8,280 m/pixel. The first draw took 400 ms and read 12,288 bytes.
With the rail chains, USB `o` opened the north-up Overview at 10,824 m/pixel.
The badge drew 29,292 rail segments, 24,243 water segments and 32 names in 273 ms.
It read 4,096 bytes from the atlas. The rail layer used zero card reads.
The rail CRC32 was `f056d2fb` on both the host and the badge.
The badge reported 2,922,147 bytes of free PSRAM after the Frankfurt draw.

During a pinch, the badge projects the saved rail strokes onto the new view.
The background comes from a separate image. Drag with one finger to move the labelled map.
Release the screen to load the new area and place the names.

### Badge checks on 14 December 2026

On the earlier grid image, USB `A` found five trains and selected S10 25117 as the first choice.
The first Chiasso–Como query took 414 ms. The repeat took 51 ms.
The Glenfinnan map took 315 ms and then 8 ms.
The repeat used zero card reads. USB `g` restored the live map.
The badge reported 2,905,939 bytes of free PSRAM.

### Badge checks on 13 December 2026

The H752-01 read edition 19 from card generation 1. The first Chiasso–Como query took 1,078 ms.
The repeat took 70 ms. The Glenfinnan map took 609 ms and then 290 ms.
The repeated query and map draw used zero card reads.

Use `w` to start the Walensee GPS replay from the live map.
At about 64 seconds, send `t` to open the terrain map.
At the first departure, compare `SDTIMES`, the next `SDTERRAIN` and `MAP mode=follow`.
Use `v` for the memory and frame times. Send `g` to resume live GPS. Use `l` to check the ride log.

| First departure | 384 KiB payload cache | 768 KiB payload cache |
| --- | ---: | ---: |
| Timetable lookup | 533 ms | 16 ms |
| Terrain redraw | 1,462 ms | 538 ms |
| Total bytes read for both steps | 389,706 | 0 |

Each column shows one replay on the same badge. Both views had 36 names, 18 summit symbols and 6,905 contour segments.
The first moving search still took 1,554 ms with the larger cache. That search read 377,856 bytes.
The badge reported 4,974,103 bytes of free PSRAM after the first departure.
The longer replay with the smaller cache found seven candidates in motion and two at the first stop.
At the second stop, one train remained. The marker and band switched to the timetable route.

## Host checks

The source manifest digest for edition 19 is `f3ba23b2cbb11fcffe940905b8bbfe38175cd52024216d9ca4b720b82e97f9a8`.
The host installer copied all 120 objects to a test directory and verified destination generation 1.
A second copy plan found zero changed objects. The test log stayed in place.

The following checks use simulated positions and the December timetables. The host supplies the filesystem and SPI functions. Counts refer to requested object bytes. FAT reads, panel waveforms and the independent ride writer have separate costs.

| Test | Result |
| --- | --- |
| Walensee at 40 m per pixel | The SD reader drew 2,343 rail segments, 35 names, 17 summit symbols, 6,474 contour segments and 56 water segments. |
| Walensee GPS replay | The SD reader gave 1,279 positions for 1,233 fixes and 46 missing seconds. S17 12341 ranked first on the first fix. It became the only match at 286 seconds. The same dated run changed to S4 11448 at Sargans. The reader counted six measured stops. |
| From / To, receiver off | The marker reached the last call of 5772, 9015, TL286700, SW162900 and LIX 2930. The test read the position once per minute. Each forecast used the retained route. The measured visit count stayed at zero. |
| Luzern to Interlaken Ost | The route for LIX 2930 retained all ten calls. A connected station siding supplied the missing link on Meiringen–Brienz. |
| London Waterloo, 10:58 UTC on 16 December | The search read 2,020,352 bytes for 294 departures. Filtering for Portsmouth gave six choices. The reader retained all 16 calls of SW162900. |
| Glenfinnan / Brighton close map | 46,055 / 52,402 bytes on first draw. A repeat and a 300 m pan each used zero further sessions. |
| ICE 602, Berlin Hbf to Spandau | 12.659 km in 8 minutes. 12,025 position requests, 16 map draws, 8 local graph loads, 10 SD sessions, 594,696 bytes. |
| ICE 602, middle third of the leg | Five retained calls. The marker followed 160 measured positions. The footer and marker used the same delay. Further SD reads: zero. |
| London at 12:05 UTC on 16 December | 84 candidate trains. Selection from the second group worked across a reception gap. |
| Chiasso to Como on 13 December | Two observations ranked S10 25117 first at +7 minutes. |
| Nice to Paris, 15–16 December | Two evening departures and the next morning's arrival matched the same dated run of 5772. |
| Two paths on 5772 | A shared section kept the initial weights of 84.58% and 15.42%. Two fixes on the second path gave that path 87.5%. The marker and ribbon followed it through a two-minute gap. During a separate gap, the simulated paths reached a separation of 143 km. |
| Paris to London on 16 December | The picker showed 09:12 and 10:30 in the local times of the stations. The elapsed time was 138 minutes. Service 9015 appeared at delays of 0, 20 and 60 minutes. With the receiver off, the map clock read 10:30 in London. Equal weight in both countries held the previous offset. |
| Four rides with a phone | The test sent positions at ten-minute intervals, with a 55-minute gap at the Channel. The clock changed from UTC+1 to UTC once. Three trip resets kept the last fix of each previous ride separate. |
| Start at each moving minute | The December test checked 691 positions on 5772, 137 on 9015, 3 on TL286700 and 81 on SW162900. Each search put the correct dated key on the first page. The full search near Waterloo had 526 keys across two sources and used 516 motion pages. |
| Ten-minute samples in sequence | With a new search at each moving fix, the correct public number ranked first in 38 of 83 searches. With delay history it ranked first in 81. With the [segment integral](rail-model-audit.md#integrate-a-gps-fix-along-the-railway), the active paths selected the correct service in 81 cases, up from 66. The short suburban ride had one fix before departure. |
| Moving search in Berlin | A single phone fix put ICE 602 on the first page. The same test passed with delivery ten minutes later. Two positions eight seconds apart also started a search. |
| Channel crossing | Two simulated fixes near the French end started a 57.4 km forecast. The marker moved each second for 1,473 seconds with the speed profile. The forecast used zero card reads. Actual running time needs field data. |
| Tunnel evidence | At the predicted exit of the 50.4 km tunnel, one simulated report with zero satellite signals increased the probability of being inside from 49.38% to 79.54%. A repeated read kept the same result. |
| IR26 storage comparison | The same raw dated calls, fixes and radio reports gave identical probability cells, speed, delay and station waits in 1,801 frames. The test included runs with and without line speed data. |
| Inferred paths | The reader recovered a simulated +5 minute delay on Marseille–Paris, Paris–London, St Pancras–Farringdon and Waterloo–Woking. The GPS updates used zero additional card reads. |
| London and Portsmouth on 16 December | TL286700 matched St Pancras and Farringdon. SW162900 matched Waterloo, Guildford, Havant and Portsmouth & Southsea. |
| York in February 2031 | 30 candidates from the usual weekday timetable. |

The reader reserves up to 32 KiB of small index blocks and 2,176 KiB of payload blocks in PSRAM, plus metadata. It allocates blocks on demand. A separate cache holds FAT sectors for one read-only session. In the host test at `63e699d`, the local rail graph uses 371,448 bytes. The journey state uses 516,672 bytes. The journey retains up to two paths of 4,097 vertices each. The time-zone tree uses 613,576 bytes in flash. Each page stores rows or byte columns. The reader uses seven 8 KiB pages in PSRAM. The reader reserves another 40 KiB for the time changes.

Use [the refresh tool](planet-rail.md#replace-the-dated-layers-of-an-atlas) for new timetables.
Run `tests/check_europe_badge.py` on the complete directory. Use the compiler settings below.

### Reproduce the earlier October test

For the input to edition 14, build [edition 13](route-geometry.md#build-the-railway-fallback). The first two commands below can recreate the older input from edition 8. Use fresh destinations on the same filesystem. The builder links verified source files and adds the timetable directory and stop names. Use the project Python environment with `uconv` on the path. For the host replay, install the OpenSSL and zlib development files.

```sh
D=$HOME/.cache/lily-field-atlas
PY=$D/venv/bin/python
sogotf --wait --cpu shared --threads 1 --approx-execution-time 35 -- \
  "$PY" tools/ridebook/seasonal_card.py "$D/europe-ride/trenitalia.rnc" "$D/journey/nap.zip" \
  --bbox 6.5 35 19 48 --mixed-timepoints
sogotf --wait --cpu shared --threads 1 --approx-execution-time 35 -- \
  "$PY" tools/field_atlas/ride_directory.py "$D/europe-ride/card-ready" \
  "$D/europe-ride/rebuilt" --generation 8 --trenitalia "$D/europe-ride/trenitalia.rnc"
```

Add the keyboard to edition 13. Check the SD path with the display resources as the only map input in flash.

The builder uses the rail timetables in the edition. For each station, it finds the most distant station where a passenger can leave the same train.
It measures the great-circle distance between the two stations.
Local names for the same station share the longest journey. Each name stays available for search.
The badge keeps this order for all matching names, including partial names and reachable destinations.
The flash cache builds the same list from the timetable index. This updates search on older cards.

```sh
W=$D/europe-ride
sogotf --wait --cpu shared --threads 1 --approx-execution-time 40 -- \
  "$PY" tools/ridebook/boarding_card.py "$W/edition13-ready" "$W/edition14-board" \
    --generation 13
sogotf --wait --cpu shared --threads 1 --approx-execution-time 65 -- \
  env PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=$HOME/.cache/ccache \
  "$PY" tests/check_europe_badge.py "$W/edition14-board" --preview-dir "$D/europe-previews"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 450 -- \
  env PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=$HOME/.cache/ccache \
  "$PY" tests/check_unified_map.py --europe-edition "$W/edition14-board"
sogotf --wait --cpu shared --approx-execution-time 240 -- \
  env PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=$HOME/.cache/ccache \
  sh -ec 'pio run -d firmware/atlas_pro -e h752_europe -j "$SOGOTF_THREADS"; python3 tests/check_battery_image.py --env h752_europe'
```
