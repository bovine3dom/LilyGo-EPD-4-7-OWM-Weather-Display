<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Mapterhorn relief for the European rail map

[See one-bit views of Glenfinnan, Liguria and Flåm](../examples/field-atlas/europe/mapterhorn-rail.png). The host drew each 540 × 920 map with the badge's slope, contour and track code. The captions identify the test sites. [See the same views with the track layer off](../examples/field-atlas/europe/mapterhorn-relief.png).

**Host edition 5 is the 192 m baseline.** Its 14 objects total **1,435,564,513 bytes (1.34 GiB)**. The relief grid uses **119,540,095 bytes (114.0 MiB)**. The other objects include the [December tracks and timetables](europe-rail-map.md), build records and source credits. The transfer to the rider and the physical badge test are pending. The [edition record](../examples/field-atlas/europe/terrain-edition.json) gives the checksums and test results.

## What the rider gets

* The grid covers **25° W to 48° E, 34° N to 72° N**, the same window as the rail edition. It includes Britain, Ireland, Scandinavia, the Alps and the Ligurian coast. Terrain coverage follows the elevation source. An empty source tile stays unknown. An encoded sea-level tile keeps its zero height.
* The badge draws **200 m contours and one-bit slope hatching**. At the close station scale, it draws the hatching. At country scale, it draws the railway overview. Drag, pinch or rotate to inspect terrain. After a gesture, the reader loads the tiles for the new view. Marker-only updates reuse the basemap.
* The finer Swiss and Riviera flash layers have first priority where present. Elsewhere, the card supplies heights and can draw the European railway when the viewport has no field track. A measured fix outside the field chart can centre the terrain view. The rail overlay supplies drawing geometry. Service identification and rail snapping still use the field data. Edition 6 keeps named summits and shorelines in the field layers. The [European scenery layer](europe-scenery.md) supplies water and GeoNames labels for the wider chart.
* The files work offline. The badge reads the active edition when it needs a map. Charging and the passage of time leave the edition unchanged.

## Compare the card with the field map

The complete host edition 6 has **96 objects, 2,480,336,904 bytes (2.31 GiB)**. The [reader check](../examples/field-atlas/europe/region-edition.json) covers all 31 internal boundaries. [Compare the four Walensee views at the same camera](../examples/field-atlas/europe/walensee-style.png). From left to right: field flash, the badge with the card, card relief with field water and names, and the edition 6 card alone.

The host used the H752 renderer, its font and its 540 × 920 map area. The flash and normal badge images matched pixel for pixel at both Walensee scales, Ventimiglia and Genova. At Walensee, at 40 chart metres per pixel, ink covered 13.48% of the field relief and 13.50% of the card relief. About 98% of each layer's ink lay within one pixel of ink in the other. The card-only view shows the separate work that water and names require. Repeat the check with `tests/check_field_style.py` and `tests/field_style_probe.cpp`.

## Field detail across Europe

Use the [Swiss and Riviera field map](../examples/field-atlas/switzerland/README.md#explore-the-scenery) as the visual reference. It has a mostly 192 m base, selected **96 m elevation grids**, and separate **32 m close-view shade** along selected railways. Both it and the baseline draw 200 m contours. Edition 5 used zoom 8 to make a small first continental pack. The detailed build uses 96 m heights and 32 m close shade **throughout the European map window**, including Britain and Ireland and land away from the track. The [scenery pack](europe-scenery.md) adds the separate lake, river and label vectors.

Use card space to reduce work during a redraw. The detailed build stores close-view slope tones and two sets of simplified contour lines. Group nearby terrain and line data in consecutive blocks. Keep geographical coordinates for free rotation. Compare time to the first finished view and time after a second pan on the physical card. A marker update on a fixed basemap should use the existing framebuffer.

Run `python3 tools/field_atlas/terrain_detail_plan.py --windows` to print the offline build plan. It divides the existing chart into 20 regions. Source windows overlap to supply the smoothing and slope samples at their edges. The output tile ranges meet exactly. Use higher-resolution Mapterhorn source tiles (zoom 11) for both grids. Preserve missing-data masks and use the field hatch tones. Keep one source edition across all regions.

| Uncompressed samples in all 155,595 chart tiles, including sea | Bytes |
| --- | ---: |
| 96 m heights: 129 × 129 signed 16-bit vertices per tile | 5,178,512,790 |
| 32 m shade: 384 × 384 cells at two bits per cell | 5,735,854,080 |
| Total relief samples | 10,914,366,870 (10.16 GiB) |

This is a storage calculation, separate from the download size and the final packed size. Adding the present 1.34 GiB edition gives **11.50 GiB** with the new samples stored raw. Allow extra space for indexes, missing-data masks, vector scenery and filesystem overhead. Check free space on the 29.15 GiB card before installation. The regional H752 reader uses the catalogue to select a file directly. It loads close-view blocks into small PSRAM buffers before drawing. Each hatch pixel then uses a RAM lookup. The reader draws precomputed contour lines at wider scales. A missing or damaged contour block can use the 96 m height grid. Detailed field flash tiles keep priority. The 192 m flash and continental card grids supply fallback heights. [Compare the host-rendered rail views of Walensee, Liguria and Glenfinnan](../examples/field-atlas/europe/regional-relief.png). SD latency and panel appearance still need a physical test.

### Build and stage the detailed edition on the VM

The source, height and paint jobs run on the VM. They use its own Internet route and local disk. The laptop and its card can stay disconnected. The work directory is `~/.cache/lily-field-atlas/mapterhorn-detail-z11`. `rXX/source/source.json`, `rXX/height.json` and `rXX/paint.json` mark completed steps for each region. `queue-height.json`, `queue-paint.json` and `queue-stage.json` hold scheduler job IDs. Use `sogotf status ID` for the state and `~/.local/state/sogotf/ID.stderr` for errors.

1. Set `WORK` to the build directory, `PY` to the build Python and `BASE` to the directory that holds edition 5 `FIELDATLAS/`. Install the baseline dependencies and `contourpy==1.3.3` and `shapely==2.1.2` in the build environment. Set `PYTHONPATH` if the packages are in separate local directories.
2. Submit the source job on the VM. Use its job ID for `SOURCE_ID`. The extractor checks the catalogue, credits and archive identity against edition 5. Completed windows share one cache of source tiles. To resume an interrupted source job, repeat it in the same directory.

   ```sh
   sogotf --cpu shared --threads 1 --memory-mib 768 --approx-execution-time 2100 -- \
     env PYTHONPATH="$PYTHONPATH" "$PY" -u tools/field_atlas/detail_sources.py "$WORK" --fetch --max-mib-per-region 3072
   ```

3. Compile the host reader for the final check. Use the same compiler options as the terrain probe below. Select `tests/regional_relief_probe.cpp` as the source and `$WORK/regional-probe` as the output. Run each queue on the VM, in its own persistent session. The queues submit one job per ready region to `sogotf`. The paint queue submits the final verification and staging job after all 20 regions finish. An interrupted queue can reuse its job record and each completed product.

   ```sh
   python3 tools/field_atlas/detail_queue.py "$WORK" "$PY" height "$SOURCE_ID" 6
   python3 tools/field_atlas/detail_queue.py "$WORK" "$PY" paint "$SOURCE_ID" 8 --stage-from "$BASE" --verify-with "$WORK/regional-probe"
   ```

4. Look for `card-ready/FIELDATLAS/` under `WORK`. The stage job checks the indexes, payload CRCs, source identity and file hashes. With `--verify-with`, the badge reader checks all 31 internal region boundaries before publication. `edition-reader-check.json` gives the measured layer sizes and the edition checksum. The job publishes the directory by rename. Edition 6 retains the rail, timetable and baseline relief. A 4 KiB `ERG1` catalogue links each region to its heights (`EGD1`), four close-view slope tones (`ESD1`), and contours (`ECD1`). The 200 m contours use 12 m and 48 m simplification. Each directory page addresses 41 blocks. Empty ocean, uniform slopes, and missing source data have separate entries. Dense contour blocks can request contours from the height grid.

Use `tests/check_terrain_detail.py` with the build Python for a local fixture check. It compares 1,260 close-view samples with an independent Terrarium calculation. It also checks contour endpoints at a shared edge and verifies rejection of damaged data.

## Prepare a card after the unmetered transfer

For the current atlas with names, water, railways and the train picker, use [edition 8](europe-badge.md#install-after-the-unmetered-transfer). The examples below apply to earlier terrain builds.

The 2 GiB free-space allowance in the example applies to baseline edition 5. For the detailed build, select `mapterhorn-detail-z11/card-ready/`, pass `--generation 6`, and use the measured size from `edition-reader-check.json`. Select the matching application in `mapterhorn-detail-z11/firmware/` and verify `SHA256SUMS`. The physical badge keeps its present firmware until a separate flash operation.

The build host stores the complete baseline edition under `~/.cache/lily-field-atlas/mapterhorn-europe/card-ready/FIELDATLAS`. The matching firmware and partition image are in `~/.cache/lily-field-atlas/mapterhorn-europe/firmware/`. The build fits the existing app slot with **18,944 bytes free**. Relief uses the card. The flash partitions retain their present sizes.

1. Bring `card-ready/` to the computer with the card reader on an unmetered connection or a USB drive. Take the repository's `tools/field_atlas/card.py` with it. Select the existing **mounted FAT32** card. Check its free space. Allow 2 GiB free for a first install. The physical probe measured 29.15 GiB total capacity; free space requires a separate check.
2. Plan the local copy. Supply the path to the host edition and the actual mount point. The default command reads and verifies the files and reports additional data bytes. It leaves the destination unchanged.

   ```sh
   python3 tools/field_atlas/card.py from-edition /data/card-ready /media/card --generation 5
   ```

3. To install, repeat the command with `--apply`. Then run `python3 tools/field_atlas/card.py verify /media/card`. The installer verifies each changed object before it publishes the manifest. The destination assigns its own generation number. It retains other files and earlier objects. A text copy of the Mapterhorn credits appears under `FIELDATLAS/credits/`. Eject the card through the operating system.
4. Install the matching H752-01 application with the project's guarded local flasher. Open **Terrain**. Compare a local flash view with a view outside the flash chart. With a prepared card, `SDTERRAIN` reports the edition, bytes, sectors and read time; `SDTRACK` reports the selected track level and pages. Repeat a pan, move the marker on a fixed map, and try a boot with the card removed. Check coarse and close views on the actual display. Use these measurements for card latency and power decisions.

## How the layer works

[Mapterhorn](https://mapterhorn.com/data-access/) supplies 512 × 512 Terrarium WebP tiles in a PMTiles archive. This build used zoom 8 of `planet.pmtiles`, catalogue **0.0.13**. The extractor used **170,941,027 bytes of archive ranges** on the build host's own Internet route. It selected 2,703 tile addresses with the interpolation border. The index contained 719 absent addresses. Repeated addresses shared payloads. The extractor checked the archive identity on every range and saved the source hashes for an offline rebuild.

The builder decodes `R × 256 + G + B / 256 − 32768` metres. It samples four neighbouring pixel centres, including at a WebP tile edge. It rounds the result to the nearest 4 m. The field grid uses a nominal **192 m** spacing on the chart referenced to 47.1° N. True east–west spacing varies with latitude. The source pixel spacing also varies: about 209 m at 47° N. A summit sample gives the height at a grid vertex. Use a surveyed spot height for the summit itself.

`EGD1` stores 155,595 rectangular tiles: 82,405 compressed grids, 36,224 constant tiles and 36,966 all-unknown tiles. Constant and all-unknown tiles use directory entries only. Each compressed grid shares its edge vertices with its neighbours. The S3 reads one 512-byte directory page and one requested payload at a time. It checks the page number, edition and CRC, then uses its existing DEFLATE decoder and grid workspace. It computes the hatching and contours in the current screen orientation. The card reader opens both manifest slots through the write-protected FAT reader. It checks the canonical manifest digest and the selected object length. The installer checks the whole-object SHA-256 during installation.

For overlay tracks, the reader selects geometry or an overview mask from the verified `europe-track` object. It draws into a separate one-bit plane. A complete query paints the rails and their white border over the relief. An interrupted rail read leaves the underlying map intact. The SD session releases the shared SPI bus at the end of the basemap redraw.

| Host-rendered terrain view | Relief file reads | Relief bytes | Track pages (4 KiB) | Contour segments |
| --- | ---: | ---: | ---: | ---: |
| Glenfinnan, Scotland | 13 | 26,324 | 17 | 6,694 |
| Liguria, Italy | 20 | 30,791 | 46 | 8,253 |
| Flåm, Norway | 18 | 36,938 | 31 | 12,005 |

These are application reads. FAT cluster traversal and display time require the badge. The host checks compared **990** synthetic grid vertices and **20** real sites with independent Terrarium samples. They included signed elevation, shared edges, source gaps, damaged indexes and interrupted rail reads. The Dutch polder grid vertex was −4 m; the North Atlantic sample was unknown. With the card layer open, all **446 detail tiles and 458 base tiles** in the field test window retained their original heights. They required zero continental payload reads. A separate national view selected an overview mask, and a close view of London Euston selected detailed track.

## Rebuild on the host

Use Python 3.11+, `pmtiles==3.8.1`, NumPy, Pillow with WebP support, and the host `libdeflate` library. Set `PY` to that Python interpreter and `AREA` to a new host directory. The first command requests small catalogue and directory ranges. The second explicitly enables the selected tile download. Run these two commands on an unmetered interface. `--max-mib` limits the planned archive ranges.

```sh
export PY AREA
"$PY" tools/field_atlas/mapterhorn_extract.py "$AREA/z8"
"$PY" tools/field_atlas/mapterhorn_extract.py "$AREA/z8" --fetch --max-mib 192
sogotf --wait --cpu shared --threads 8 --approx-execution-time 140 -- sh -ec '
  export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1
  "$PY" tools/field_atlas/mapterhorn_pack.py "$AREA/z8" "$AREA/europe.egd" \
    --cells 64 --workers "$SOGOTF_THREADS" > "$AREA/europe-report.json"'
```

Packing, staging, preview and installation use local files. To stage the finished relief with the verified December rail edition, supply the directory that contains its `FIELDATLAS/` and a new output directory:

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 15 -- \
  "$PY" tools/field_atlas/stage_terrain.py "$RAIL_STAGE" "$AREA" "$AREA/card-ready"
```

To repeat the reader checks, use a C++17 compiler, zlib and OpenSSL development headers. Pass `--rail` with the staged `europe-track` object for the combined preview.

```sh
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
sogotf --wait --cpu shared --threads 1 --approx-execution-time 8 -- \
  g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -DH752_RAIL_BOOK \
    -Itests/atlas_fake -Itests/h752_fake tests/europe_terrain_probe.cpp \
    -lz -lcrypto -o "$AREA/terrain-probe"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 10 -- \
  env OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 "$PY" tests/check_europe_terrain.py \
    "$AREA/terrain-probe" --area "$AREA" --rail "$TRACK_OBJECT" --picture "$AREA/preview.png"
```

## Source credits

Elevation: **Mapterhorn and its data providers**. The [offline credit list](../examples/field-atlas/europe/mapterhorn-credits.txt) gives the producer, dataset, licence and source links for all 151 entries in this edition of the [Mapterhorn catalogue](https://mapterhorn.com/attribution/). The card contains the original catalogue and the human-readable list. Field Atlas reprojects, interpolates, quantises and compresses the heights. Each provider's terms apply to its data. Track: **© OpenStreetMap contributors**, ODbL 1.0, via Geofabrik. See the [rail source sheet](../examples/field-atlas/europe/rail-sources.md).
