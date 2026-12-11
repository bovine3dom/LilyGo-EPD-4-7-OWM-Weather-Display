<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Mapterhorn relief for the European rail map

[See one-bit views of Glenfinnan, Liguria and Flåm](../examples/field-atlas/europe/mapterhorn-rail.png). The host drew each 540 × 920 map with the badge's slope, contour and track code. The captions identify the test sites. [See the same views with the track layer off](../examples/field-atlas/europe/mapterhorn-relief.png).

**Host edition 5 is ready.** Its 14 objects total **1,435,564,513 bytes (1.34 GiB)**. The relief grid uses **119,540,095 bytes (114.0 MiB)**. The other objects include the [December tracks and timetables](europe-rail-map.md), build records and source credits. The transfer to the rider and the physical badge test are pending. The [edition record](../examples/field-atlas/europe/terrain-edition.json) gives the checksums and test results.

## What the rider gets

* The grid covers **25° W to 48° E, 34° N to 72° N**, the same window as the rail edition. It includes Britain, Ireland, Scandinavia, the Alps and the Ligurian coast. Terrain coverage follows the elevation source. An empty source tile stays unknown. An encoded sea-level tile keeps its zero height.
* The badge draws **200 m contours and one-bit slope hatching**. At the close station scale, it draws the hatching. At country scale, it draws the railway overview. Drag, pinch or rotate to inspect terrain. After a gesture, the reader loads the tiles for the new view. Marker-only updates reuse the basemap.
* The finer Swiss and Riviera flash layers have first priority where present. Elsewhere, the card supplies heights and can draw the European railway when the viewport has no field track. A measured fix outside the field chart can centre the terrain view. The rail overlay supplies drawing geometry. Service identification and rail snapping still use the field data. Named summits and detailed shorelines also have their own field layers.
* The files work offline. The badge reads the active edition when it needs a map. Charging and the passage of time leave the edition unchanged.

## Prepare a card after the unmetered transfer

The build host stores the complete edition under `~/.cache/lily-field-atlas/mapterhorn-europe/card-ready/FIELDATLAS`. The matching firmware and partition image are in `~/.cache/lily-field-atlas/mapterhorn-europe/firmware/`. The build fits the existing app slot with **18,944 bytes free**. Relief uses the card. The flash partitions retain their present sizes.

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
