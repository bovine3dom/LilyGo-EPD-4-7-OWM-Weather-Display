<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Build badge timetables from a Nigiri planet export

Filter the planet **once on the host**. Use the resulting passenger-rail GTFS to build any number of regional station files. The ESP32-S3 card reader uses 4 KiB pages. The large text files stay on the host. A timetable lookup uses the local file, the recorded positions and the recorded times. The current field firmware uses its internal flash timetable; this build prepares data for the SD reader.

## Refresh the source from Transitous

Use an unmetered build host. Choose a new directory for each [Transitous import](https://api.transitous.org/gtfs/data/).
The [fetch tool](../tools/ridebook/transitous_bins.py) requests six files:

* `tt.bin` contains the timetable.
* `shape_trip_offsets.bin` connects each internal trip to its shape and offset list.
* `shape_offsets_idx.bin` and `shape_offsets_data.bin` locate calls on each shape.
* `shapes_idx.bin` and `shapes_data.bin` contain publisher curves.

The tool checks the version and byte range on each transfer. It checks all six versions again at the end.
Repeat the command to resume the same import. Keep `snapshot.json` and `SHA256SUMS` with the files.
The checksums identify the local copy. The server supplies the ETags and dates.

Use a trusted Release build of the parallel Nigiri export fork (`8a17068a`, Ninja and GCC).
Set `SRC` and `BUILD` to its source and build directories. Set `D` to a new working directory.
The [adapter](../tools/ridebook/rail_export.py) compiles three translation units in a separate directory.
It uses the original timetable reader, trip count check and offset validation.
The exporter selects passenger rail after it splits vehicle journeys into trips.
The host rail graph supplies replacement paths for missing shapes.

```sh
export SRC BUILD D CCACHE_DIR="$HOME/.cache/ccache"
sogotf --wait --cpu shared --threads 1 --memory-mib 32000 --approx-execution-time 900 -- \
  python3 tools/ridebook/transitous_bins.py "$D/input"
sogotf --wait --cpu shared --threads 1 --memory-mib 2300 --approx-execution-time 65 -- \
  env PATH="/usr/lib/ccache/bin:$PATH" python3 tools/ridebook/rail_export.py "$SRC" "$BUILD" "$D/build"
sogotf --wait --cpu shared --threads 4 --memory-mib 39000 --approx-execution-time 415 -- sh -ec '
  "$D/build/export-rail" --tt_path "$D/input/tt.bin" --shapes "$D/input" \
    --gtfs_export_dir "$D/rail" --threads "$SOGOTF_THREADS"'
export PLANET="$D/rail"
EDITION=$(sha256sum "$D/input/SHA256SUMS")
export EDITION=${EDITION%% *}
```

Continue with the regional build below. Add `--shapes` to the filter to retain curves.
Use the same source edition for all timetable, geometry, context and movement tables.

### Replace the dated layers of an atlas

The [refresh tool](../tools/ridebook/refresh_rail.py) uses a complete European atlas as a base.
Keep the source and output directories on the same filesystem.
The tool links the unchanged objects and builds a new manifest.
The previous atlas stays available for comparison.

Prepare `world-shapes/`, `curves-8m/` and `europe.rns2` under `$DATA`.
Use the [route build](route-geometry.md) and the [station file](#european-station-file).
Set `TOOLS` to the directory with the host programs `route_fill`, `geometry`, `platforms`, `traffic` and `motion`.
Use the map extract, speed table and ground heights for the base atlas.
The builder calculates station ranks from direct journeys in the rail tables. Use `--axes` for the optional surveyed rail heights.

```sh
export BASE DATA RAIL SPEEDS TOOLS GROUND TARGET PY
sogotf --cpu shared --threads 1 --memory-mib 10500 --approx-execution-time 1050 -- sh -ec '
  export OSMIUM_POOL_THREADS="$SOGOTF_THREADS" OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
  "$PY" tools/ridebook/refresh_rail.py "$BASE" "$DATA" "$RAIL" "$SPEEDS" \
    "$TOOLS" "$GROUND" "$TARGET"'
```

Check the reports under `$DATA/refresh/`. Use a new work directory for the next build.
Each timetable has its own station numbers and run numbers.
The tool rebuilds the routes, station index, keyboard, context, motion index and source notices together.
Install the LZ4 shared library on the build host. The publisher builds the compressed station
and motion files there. It links verified files from the previous edition for unchanged tables.
Check `timetable_packs` and `packed_bytes` in the edition report.
Run the [badge replay](europe-badge.md) before installation.

## Check the 13 December 2026 import

The [independent calendar and call check](../tests/check_card_timetable.py) compared all **1,263,079** active runs and **17,101,050** calls with the regional export.
It checked **56,424** calendar patterns. The date window covers 1 December 2026 through 31 December 2027.
Another 20,197 runs had zero service days in this window.

At 7,491,503 intermediate passenger calls, the source gave the same arrival and departure.
The pack reserves up to 30 seconds for a stop. The limit is half the interval from the preceding departure.
The check verifies this adjustment separately and checks each departure against the source.
The original regional files keep the published times.

```sh
sogotf --cpu shared --threads 1 --memory-mib 2400 --approx-execution-time 125 -- \
  python3 tests/check_card_timetable.py "$DATA/europe-region" "$DATA/europe.rns2"
```

## Results from the October planet

The [build record](../examples/field-atlas/europe/rail-build.json) includes the source edition, byte counts and table hashes. The routed Nigiri export contains **106,180,816,163 bytes** of GTFS tables, including **1,030,710,252** calls across all modes. The timetable-only filter kept **2,241,446** passenger-rail sections, **30,518,629** calls, **95,708** platforms and **24,234** station parents. Its nine GTFS tables total **1,567,272,052 bytes (1.46 GiB)** on the host. Of the retained sections, **941,605** had no source shape.

The directory run took **160 s** with **29,188 KiB** peak process resident memory. These process figures exclude the operating system's file cache. The [full archive test](../tests/check_planet_zip.py) made a **21,093,797,364-byte** DEFLATED ZIP64 from the same tables. Filtering that archive took **369 s** with **30,400 KiB** peak process memory. All nine output tables and the rail manifest matched the directory run. These figures describe these host runs. The archive test also spent 1,097 s creating its test input; an existing ZIP is ready for the filter.

The disk writer reproduced the previous Alps–Riviera station file **byte for byte**: 74,051,584 bytes, SHA-256 `3281f980ed794551169095b6e8bada1986ab1a9bdb60a93ebd0d32c1d63a9685`. The original file used the all-mode planet directly. All 192 candidate results in its 17 earlier field queries still matched the reference.

For Great Britain, Northern Ireland and the Republic of Ireland, see the [two cross-border replays, native publisher calendars and track map](europe-rail-map.md).

### European station file

For the box **25° W to 48° E, 34° N to 72° N**, the card file is **743,555,072 bytes (709.1 MiB)**. It holds **1,447,713 dated run records**, **19,386,167 calls** and **47,226 searchable station entries**. Of these, **46,652** have passenger calls in the observation window. The box also covers neighbouring areas of Africa and Asia. The file supplies station timetables. The [route curve file](route-geometry.md) adds **167.5 MiB** for following a selected train between stops. The track basemap, relief and recurring service profiles use separate layers.

The 100,000-row disk writer used **153,536 KiB peak process memory** and **1,109,336,140 bytes** of temporary table and sort files. Allow additional space for the source extract and the final file. A host test installed the timetable, edition metadata and four field layers into an ordinary directory and verified all six hashes. Their combined payload is **744,640,181 bytes**.

The [full card check](../tests/check_card_timetable.py) compared the edition 8 station file with the regional Nigiri export. All **1,447,713** eligible run records and **19,386,167** calls agreed. The check compared station identities, names, times, call flags, train labels and **35,222** calendar patterns. It rebuilt the service days from the regional calendar and exceptions. Another 100,675 run records and 1,391,653 calls had zero service days in the pack's calendar window. The window includes a margin for overnight services. Coverage also depends on the operators in the original export. Run `python3 tests/check_card_timetable.py REGION CARD_RNS2` after a build.

The [source comparison](../examples/field-atlas/europe/station-replay.json) checked **330 candidate results across 26 queries** at 18 stations. It compared identities, service dates, timing differences and onward calls. The check also compared 328 distinct timed calls and the calendars for 12,350 services with the original planet. Fourteen queries in the Alps–Riviera overlap agreed with the smaller file. At Como, five candidates for one simulated arrival narrowed to **S10 25117, seven minutes late**, with the earlier arrival at Chiasso. A Stockholm arrival at **12:17 UTC on 14 December** retained the service date of **13 December**.

## What the filter keeps

The [filter](../tools/ridebook/planet_rail.py) joins the published `routes.route_type` to the trip's `route_id`. The [passenger profile](../tools/ridebook/rail_modes.py) includes standard rail, suburban rail, high-speed trains, sleepers, tourist trains and rack railways. The published code decides which trips enter the subset, even when a bus and a train share a public line name. A feed that labels a replacement bus as type 2 needs a source correction.

| Profile | Selection |
| --- | --- |
| Default | Route type 2 and extended types 100, 101, 102, 103, 105, 106, 107, 108, 109, 111, 113, 114, 116 and 117. |
| `--also urban` | Add trams, street cable trams, metros, other urban rail and monorails. |
| `--also funicular` | Add standard and extended funicular types. Combine both options if needed. |

Replacement, vehicle-transport and lorry-transport types stay outside these profiles. The manifest counts **every published route type**, including unknown codes. In this edition, type 714 alone accounted for **96,452 rail-replacement bus sections**. The optional urban and funicular profiles would add **3,703,496** and **156,490** sections, respectively. These are counts of source sections across all countries. A through train can have several sections. The [GTFS Schedule reference](https://gtfs.org/documentation/schedule/reference/) and the [extended route types](https://developers.google.com/transit/gtfs/reference/extended-route-types) define the codes.

A selected section keeps its full ordered calls, arrival and departure times, public labels, service ID, pickup and drop-off flags, and original section offset. The export keeps the referenced routes, agencies, platforms, station parents, base calendars and date exceptions. A pass-through call stays in the timetable. The reader uses passenger calls for station matches, and the badge measures its own dwell. The filter also keeps route and global attribution rows and feed information. The regional step checks the calendar, common platform, time order and offset before it joins two sections. A replacement bus between two rail sections leaves a break. A train that crosses a regional border keeps its onward calls.

The default output contains timetables. Transfer edges and track geometry are separate concerns. Use `--shapes` with a shaped source for geometry work. It copies each referenced shape once, in source order, with the original vertex coordinates and available stop distances. A train without a usable shape still supplies station times. Use a verified rail path before projecting a position between those stations.

## Why it works on large inputs

Use the UTC-normalized export from the Nigiri fork. See `docs/gtfs-export.md` in that checkout for the exporter contract. Its numeric transport IDs and section offsets order both `trips.txt` and `stop_times.txt`. It emits one physical line per CSV record. The filter uses this contract to select complete call groups. An ordinary publisher GTFS can use arbitrary IDs, record order, embedded newlines and a local service clock. Import those feeds with Nigiri first.

* **Directory input:** the filter seeks past stretches of other modes in the large call table. Small paged arrays hold route types and membership bits for referenced station and service IDs. Trip and call rows stream through a buffer. The optional geometry step also keeps the distinct selected shape IDs.
* **ZIP64 input:** the filter reads the selected members directly. It decompresses the call member in one forward pass. The timetable-only build skips the shape and transfer members. Keep enough free space for the rail subset; a second unpacked planet is unnecessary.
* **Card packing:** the [packer](../tools/ridebook/nearby_pack.py) writes growing run and call tables to temporary files for a large region. It sorts station calls in batches of 100,000 rows and merges up to 32 files at a time. Station metadata, labels, calendar masks and the sort buffer use host RAM. The temporary tables are removed when the command exits normally or reports an error. Choose `--scratch DIRECTORY` for a different scratch disk. The packer publishes the completed file with a rename. Both writers use the same card format.

## Build and check

Use Python 3.11 or later. Set `PLANET` to the original GTFS directory or ZIP64 file. Set `EDITION` to the SHA-256 of the corresponding verified source release manifest. Use new output directories for each rail subset and regional extract. The example uses the UTC observation window **15 October 2026 through 14 October 2027**.

```sh
export D="$HOME/.cache/lily-field-atlas/planet-rail" PLANET EDITION
mkdir -p "$D"
sogotf --wait --cpu shared --threads 1 --memory-mib 256 --approx-execution-time 360 -- sh -ec '
  python3 tools/ridebook/planet_rail.py "$PLANET" "$D/world-times" \
  --edition "$EDITION" --progress > "$D/world-times.json"'
sogotf --wait --cpu shared --threads 1 --memory-mib 256 --approx-execution-time 5 -- \
  python3 tools/ridebook/rail_verify.py "$D/world-times" --edition "$EDITION"
sogotf --wait --cpu shared --threads 1 --memory-mib 600 --approx-execution-time 240 -- \
  python3 tools/ridebook/nearby_extract.py "$D/world-times" "$D/europe-region" \
  --edition "$EDITION" --bbox -25 34 48 72
sogotf --wait --cpu shared --threads 1 --memory-mib 900 --approx-execution-time 210 -- sh -ec '
  python3 tools/ridebook/nearby_pack.py "$D/europe-region" "$D/europe.rns2" \
  --first 2026-10-15 --last 2027-10-14 --writer disk > "$D/europe-pack.json"'
```

The output `rail-manifest.json` records the profile, source edition, counts, byte lengths and SHA-256 of each GTFS table. Save its digest with an edition you trust. Use `rail_verify.py --manifest-sha256 HASH` to check a later copy. The regional tools inherit the profile of a prepared subset. Use `--passenger-only` to select the base profile from an expanded subset. A new source import needs its own edition key because its IDs can change.

To check the regional card file, build the host reader and compare with the independent source search. `ORIGINAL_DIR` is the original unpacked planet for optional spot checks. The oracle also works directly from the regional extract when only the ZIP is available.

```sh
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache ORIGINAL_DIR
sogotf --wait --cpu shared --threads 1 --memory-mib 400 --approx-execution-time 4 -- \
  g++ -O2 -std=c++17 tools/ridebook/station_lookup.cpp -o "$D/station_lookup"
sogotf --wait --cpu shared --threads 1 --memory-mib 650 --approx-execution-time 90 -- sh -ec '
  python3 tests/check_planet_stations.py prepare "$D/europe-region" --source "$ORIGINAL_DIR" > "$D/oracle.json"'
sogotf --wait --cpu shared --threads 1 --memory-mib 200 --approx-execution-time 8 -- \
  python3 tests/check_planet_stations.py check "$D/oracle.json" "$D/station_lookup" "$D/europe.rns2"
```

The [station reader](station-card.md) uses the imported service calendars. For example, the source contains **92** runs at Ventimiglia for Sunday, 13 December 2026, and **zero** for Sunday, 4 July 2027. At Zürich HB the same dates have **2,031** and **1,965** runs. These are counts of distinct source runs at passenger stations within 450 m of each test point. An operator's coverage can end before the last date in the file. The planet export uses UTC, expands frequencies and preserves one selected identity for a merged service. The [Usual layer](station-card.md#usual-service-after-the-published-dates) uses original publisher editions and their civil service clocks for long-term travel. Keep that layer distinct from dated predictions. Check original provider permissions and credits before distributing a combined edition. Nigiri's source filenames identify inputs; the original providers supply the licence terms.
