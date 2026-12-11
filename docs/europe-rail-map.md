<!-- SPDX-License-Identifier: GPL-3.0-only -->
# An offline rail map for Europe, including the UK

The [Mapterhorn edition](europe-terrain.md) adds continental terrain to the December rail data. Its 14 verified objects total **1.34 GiB**. The host has the H752 build for drawing the relief and track from the card. The physical transfer and badge test are pending.

The [December rail edition](../examples/field-atlas/europe/december-card.json) remains available on the build host. Its ten objects total **1,315,884,341 bytes (1.23 GiB)**. The rider’s FAT32 card has **29.15 GiB total capacity**. Its [read-only check](offline-card.md#check-a-card-already-in-the-badge) confirmed access to the root. Free space still needs a check. The installed badge uses the flash map and its 23 field timetables. See the [installation and reader plan](#from-host-edition-to-working-badge).

[View the 540 × 960 one-bit map of Britain and Ireland](../examples/field-atlas/europe/britain-ireland-map.png). The lower panel follows the railway from Newry in Northern Ireland to Dundalk in the Republic of Ireland. Both panels use the ESP32-S3 map reader on the host. The field firmware still uses internal flash.

## What fits

| Layer | Scope | Size |
| --- | --- | ---: |
| Station times | Dated Nigiri passenger trains in the European window | 709.1 MiB |
| Train curves | Quality-checked directed geometry for those runs | 167.5 MiB |
| December Europe track | Selected rail ways from the full Geofabrik Europe extract within 25° W to 48° E and 34° N to 72° N | 202.5 MiB |
| December track map | Rail ways in the Geofabrik extract for Great Britain, Northern Ireland and the Republic of Ireland | 14.6 MiB |
| Great Britain local-clock supplement | Three Planar Network editions, plus recurring patterns | 158.0 MiB |
| Irish Rail local-clock supplement | NTA edition, including the Belfast–Dublin line, plus recurring patterns | 1.7 MiB |
| Northern Ireland local-clock supplement | Five domestic rail routes from two NTA editions | 332 KiB |

The host verified the SHA-256 of every object in edition 4. Each file fits on FAT32. The [December track build](../examples/field-atlas/europe/december-track.json) contains 8,296,823 source node pairs. The [reader checks](../examples/field-atlas/europe/december-track-checks.json) compare 16 viewports with the source, including Genova and Newry. The [previous edition](../examples/field-atlas/europe/rail-card-sandbox.json) used a smaller transport extract for Europe. Select only the active edition when preparing a card.

The [December coverage check](../examples/field-atlas/europe/december-coverage.json) found mapped railway in **all 42** sample squares, from Lisbon to Kyiv. The dated planet contained trains at **39** of those stations on 10 December 2026, **29** on 13 December and **13** on 4 July 2027. The test counts source runs at passenger stations within 450 m of each point, on their original service date. A zero describes this source at that place and date. For example, the sample at Sarajevo had no nearby station entry. Athens and Thessaloniki had entries with zero dated trains on those dates. The track layer supports browsing there. Recording the ride uses the badge’s measured positions.

## From host edition to working badge

1. **Keep the field image as the fallback.** The ten host objects include the track, dated station calls, route curves, local-clock supplements and credits. The Swiss terrain, water and names stay in flash for the field trip. Edition 5 supplies relief for the European rail window. Keep wider water and place-name coverage as separate layers. Keep the dated service and the recurring weekday pattern distinct in the picker.
2. **Prepare the card when an offline copy or an unmetered connection is available.** The build host keeps the rail-only edition 4 at `~/.cache/lily-field-atlas/europe-rail-map/rail-card-sandbox/FIELDATLAS`. For relief and track together, use [edition 5 and the local copy procedure](europe-terrain.md#prepare-a-card-after-the-unmetered-transfer). A USB drive with these files permits a fully offline installation. Check the card’s free space there. Allow 2 GiB free for a first install of this edition. For updates, measure the changed objects and allow space for the previous working edition. Use the [local installer](offline-card.md#optional-physical-updates) and its dry run. Verify each copied object before publishing the new manifest. Keep the existing FAT32 filesystem and other files. The device needs no network to use an installed edition.
3. **Connect one real lookup to the firmware.** Open the manifest through the read-only FAT reader. Bind the station file to the paged timetable reader. Use observed stop times to query a train, its next stop and its delay. Start with Genova and the Newry–Dundalk cross-border service. Use the flash result on a short read, removed card or failed check. Test booting from battery in a tunnel and removing the card between reads.
4. **Test the card map on the badge.** Edition 5 reads track tiles in the visible area when the field viewport has no track. It selects detailed geometry or overview masks. Its terrain and track readers use bounded buffers. Draw the marker from the current basemap while the reader prepares the next one. Use the source and service date of each candidate to distinguish missing timetable coverage from missing track.
5. **Choose speed by measurement.** First measure the current 4 KiB pages as stored. On the prepared card, time cold and warm station searches, selected train details, and the same pan twice. Log pages, sectors, cache hits, read time, decode time and time to the finished display. Compare raw, LZ4 and DEFLATE on the same scenes. Use median and 95th-percentile latency and verify identical page contents and results. The [codec and sector comparison](field-codecs.md#plan-sd-read-speed) gives a starting point.

## Why keep track separate from the timetable?

A timetable can identify a train and its next stop without specifying the route between them. A separate Britain-and-Ireland cut of the planet contains **403,015 dated runs and 4,965,536 calls**. Of its **4,562,521** successive call pairs, **79,143** pass the train-curve checks, **11,443** have sparse points and **4,471,935** have no source curve. Thus a track layer matters on about 98% of these legs. The regional cut includes complete qualifying runs. Its station and curve files are comparison fixtures; the European card already includes those services.

The separate December Britain and Ireland map stores **600,751 source node pairs**. It preserves node IDs, including at a bridge over another track. It distinguishes tunnels, bridges, crossovers, standard rail, narrow gauge, light rail, trams and metro track. The build skips yard and siding service ways. A physical railway can carry freight or several passenger routes. Use measured fixes, ordered calls and a directed route match before moving a train down a branch.

The [map replay](../examples/field-atlas/europe/rail-map-build.json) compares the device reader with original node pairs in each viewport. It also checks whether real track connects selected stations. Examples include Waverley–Haymarket, Cardiff Central–Queen Street and Belfast Grand Central–City Hospital. The Newry–Dundalk example has **408 connected nodes over 24.1 km**, with endpoints 18 m and 26 m from the source station points. These are possible paths through the rail network. A particular train's route and measured dwell come from separate evidence.

## Keep the display loop small

* The [map reader](../tools/field_atlas/rail_tiles.hpp) reads 4 KiB pages. Each detail record holds two 40-bit node IDs, both positions and structure flags. Nearby tiles can share a crossing edge. A query returns each matching edge and flag combination once.
* A small index in the file header locates groups of pages by tile key. The reader also provides four levels of 32 × 32 one-bit masks for standard and narrow-gauge rail. The coarser masks retain occupied pixels from the finer levels.
* Give `viewport` the visible bounds, screen dimensions and draw budgets. It can select a coarser level before it emits a crowded view. Draw into a scratch frame and publish it after a successful query. On card removal, call `remove()`. Keep the rendered basemap while the marker moves within it. A pan, rotation, zoom or source change can request a new view.
* The country panel required **29 cold page reads** for 390 overview masks. The Newry–Dundalk panel required **13** for 1,007 detail edges. The S3 cross-compile measured **9,040 bytes** for the map reader, including its two page buffers. With the station and train-curve readers and their working state, the total is **68,864 bytes**. Allow extra memory for the frame, filesystem and stack.
* Tests compared 106 synthetic viewports and all four levels. They also interrupted **94 individual reads** in real map views and checked recovery after reopen. Physical SD latency, current draw and display appearance still need a badge test.

## UK timetables after the downloaded dates

The [UK and Ireland station replay](../examples/field-atlas/europe/uk-ireland-station-replay.json) checked **238 candidate results in 31 queries**. The European and regional files agreed on every query. The test also checked 224 distinct timed calls and the calendars for 2,360 services against the original planet.

* **Berwick-upon-Tweed → Edinburgh:** a simulated arrival seven minutes late at Edinburgh gave 17 candidates. The earlier Berwick observation reduced them to **XC1020**, seven minutes late.
* **Newry → Dundalk → Drogheda:** two source records fit all three observations. Both put the train seven minutes late with its next arrival at Dublin Connolly at 12:13 UTC (scheduled). The records give different published departure times at Drogheda. Keep both identities available for correction.
* **Belfast → Dublin after the timetable change:** the planet has zero dated runs near Belfast Grand Central for 13 December. The Irish Rail supplement supplies **16 published through runs** on that date and on 4 July 2027. The Christmas Day check gives zero. This source covers Enterprise through services. The domestic NI supplement has its own source calendars.
* **Four years later:** for Friday, 4 July 2031, the Irish Rail file returns **30 usual through patterns**, checked against five source Fridays in July 2027. For Sunday, 2 February 2031, the Great Britain file returns **29 usual through patterns** serving York, Newcastle, Berwick and Edinburgh. Its historic editions cover September through February as complete reference months. A July lookup there stays empty. The [calendar record](../examples/field-atlas/europe/uk-ireland-calendars.json) gives the checked dates, clocks, hashes and source counts.

### Domestic Northern Ireland: check the rail calendars and the timepoints

The NTA Northern Ireland feed declares a year of coverage for all modes. The passenger rail rules and their exceptions in these two editions span **3–13 December 2026**. The build option `--rail-window` keeps this rail interval and records both original feed intervals. It preserves days with an explicit cancellation. These eleven days give zero full reference months.

One estimated passing time at Whiteabbey used to exclude an entire Belfast–Derry train. With `--mixed-timepoints`, the RNC2 file keeps the calling sequence. It uses exact passenger timepoints for matching. A timed estimate can supply an approximate next arrival; a passing point stays outside the passenger-stop list. The local-clock reader also supports the earlier RNC1 files. The [domestic NI replay](../examples/field-atlas/europe/northern-ireland.json) checked **31 published through runs** on 10 December, in both directions together. A seven-minute-late replay at Belfast, Antrim and Ballymena identified one Derry/Londonderry Line train and its next stop, Cullybackey.

The [5 December Transitous archive](https://doi.org/10.5281/zenodo.24860758) supplies each original feed's byte range and SHA-256. The host retrieved and verified the **34,980,794-byte** NI feed from its 2.28 GB shard. The October and November records have identical NI bytes. Their ZIP identifies **GTFS.pro** as publisher, while the archive catalogue identifies the NTA. The test keeps that edition in a separate research file. It produced 31 usual Belfast–Derry through patterns for a Friday in July 2031 from the published Fridays of July 2026. The staged card contains the two verified NTA editions. Resolve the older source terms before adding the historic file to a release. Apply the same publisher, calendar and checksum checks when filling gaps elsewhere in Europe.

Use **Published** for an active source calendar. Use **Usual** for the month and weekday evidence after the source expires. In the picker, retain the source of each hypothesis. Keep a covered holiday cancellation in force. A source may supply station times with no verified train path. Keep the measured ride and the last measured delay available through a GPS gap.

## Reproduce the map

Use Python 3.11 or later, pyosmium, osmium-tool and a C++17 compiler. Pillow is needed only for a host preview. Set `PYOSMIUM_PYTHON` to the Python interpreter with pyosmium. Set `SOURCE` to the local PBF for the [dated Britain and Ireland extract](https://download.geofabrik.de/europe/britain-and-ireland-261209.osm.pbf), and `WORK` to a new host directory. The source SHA-256 for this trial is `9cd5f6d72809f21aaf9500e2473398684efed1d96794d335c06c5027971c0c46`.

```sh
export SOURCE WORK PYOSMIUM_PYTHON
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
sogotf --wait --cpu shared --threads 1 --memory-mib 2500 --approx-execution-time 235 -- \
  sh tools/field_atlas/build_rail_region.sh "$SOURCE" \
  https://download.geofabrik.de/europe/britain-and-ireland-261209.osm.pbf "$WORK" -11 49.5 2.1 61.1
sogotf --wait --cpu shared --threads 1 --approx-execution-time 5 -- \
  g++ -O2 -std=c++17 tools/field_atlas/rail_tile_probe.cpp -o "$WORK/probe"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 12 -- \
  python3 tests/check_rail_tiles.py "$WORK/spool" "$WORK/map.rlt" "$WORK/probe" --require-paths
sogotf --wait --cpu shared --threads 1 --approx-execution-time 6 -- \
  "$PYOSMIUM_PYTHON" tests/test_rail_tiles.py "$WORK/encode" "$WORK/probe" --pyosmium
"$PYOSMIUM_PYTHON" tools/field_atlas/rail_preview.py \
  "$WORK/map.rlt" "$WORK/probe" "$WORK/map-report.json" "$WORK/isles.png"
```

The [build script](../tools/field_atlas/build_rail_region.sh) keeps the referenced OSM nodes. The spool uses a disk-backed location index. The packer sorts detail records in bounded runs, eliminates duplicates, builds overview masks, then publishes the completed map. Each page carries a checksum tied to the header. Each map records the original and filtered input hashes. Use a fresh work directory for a different source. For the continental build, select the [dated Europe PBF](https://download.geofabrik.de/europe-261209.osm.pbf) and the bounds `-25 34 48 72`. The output limit is 1 GiB per object. For a larger region, pack adjoining boxes from the same spool with `rail_tile_pack.py --bbox`.

For timetables, start with the [planet build](planet-rail.md) and [recurring timetable build](station-card.md#usual-service-after-the-published-dates). Use `tests/check_planet_stations.py prepare --isles` on the regional extract. Use `tests/check_isles_usual.py` with the original publisher editions to check the published and recurring results. The [source sheet](../examples/field-atlas/europe/rail-sources.md) gives the providers and licences. The [staging test](../tests/stage_rail_maps.py) installs and verifies the layers in an ordinary host directory. The badge has read the card’s FAT32 root. The [next hardware checks](#from-host-edition-to-working-badge) use the actual atlas files.
