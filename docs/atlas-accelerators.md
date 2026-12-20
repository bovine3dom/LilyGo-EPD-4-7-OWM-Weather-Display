<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Optional SD accelerators

Use a local copy of the complete atlas. Set `STAGE` to the directory that contains
`FIELDATLAS`. Set `OUT` to a separate work directory. Set `GRID` to the
[flash cache](europe-badge.md#build-the-flash-cache).

The build uses the atlas Python environment, NumPy, Pillow, Python H3 4.x,
and the LZ4 shared library. Install the C++ development files for LZ4, OpenSSL and zlib.
Use the project root for these commands. On the shared build host, submit
each command through `sogotf`. Set the thread count to one for each Python command.

```sh
python tools/field_atlas/pack_times.py "$STAGE" "$OUT"
python tools/field_atlas/paint_tiles.py "$STAGE" "$OUT" --bounds 7.5 46.5 10 48
python tests/check_packed_times.py
python tests/check_h3_chunks.py
python tests/check_europe_badge.py "$STAGE" --cache "$GRID" --fast "$OUT"
python tools/field_atlas/chunk_trial.py "$STAGE" "$OUT/trial"
```

The bounds specify west, south, east and north in degrees. Omit the bounds for
the full regional terrain area. Use a separate output directory for each experiment.
Use `pack_times.py --plain` to compare LZ4 alone with the byte filter.

## Timetable pages

The packer checks the SHA-256 of each input file. It writes one optional
`FIELDATLAS/fast/<sha256>.lz4` file per timetable object.
The [atlas publisher](../tools/field_atlas/host_edition.py) builds station tables
and spatial indexes for moving trains on the host. It includes their LZ4 files
in `SHA256SUMS`. Use the supplied [card installer](europe-badge.md#install-after-the-unmetered-transfer)
to copy both sets. The separate packer commands above are for local trials.
For an existing card with station files, use `pack_times.py "$STAGE" "$OUT" --motion`.
Use `--stations` for the station tables alone.
The reader keeps separate files open for spatial and timetable pages.
Each index can fall back to its original file independently.

The December atlas needs 279,182,336 extra bytes for five spatial files.
Their directories use up to 86,016 bytes of PSRAM in total.
In the Waterloo host trace, the first moving search read 1,958,400 bytes
with both sets of files. It read 2,933,248 bytes with timetable files only.
Both searches kept 256 candidates and built five clocks.
These counts measure file reads. See the [badge timings](#moving-search-on-20-december-2026).

* Each group of 32 pages has a four-byte starting sector and 32 three-bit sizes.
  The reader checks the directory and keeps it in PSRAM.
* Each block restores exactly one 4,096-byte page. For fixed-width records,
  the packer also groups equal byte positions across rows. It selects this filter
  when it saves at least one sector. Each block contains a length, row width,
  and CRC32 of the original page with the page number as the seed.
* A zero in the directory selects the original atlas page. This applies when
  compression would still require seven or eight sectors.
* The existing cache holds decoded pages. The timetable reader checks the
  edition, page identity, and original CRC as usual. A failed sidecar read
  selects the original page and disables that accelerator until cache reset.

### Moving search on 20 December 2026

The H752-01 ran two pairs of cold and warm Waterloo searches per configuration.
Both configurations used compressed station tables. The probe cleared the software
cache before each cold pass. Each warm pass repeated the same request.

| Motion source | Cold time | Cold bytes | Warm time | Warm bytes |
|---|---:|---:|---:|---:|
| Original | 2,978 ms | 2,933,248 | 645–646 ms | 94,208 |
| LZ4 sample | 2,666–2,757 ms | 2,003,456 | 560–583 ms | 46,592 |
| Full LZ4 files (one pair) | 2,645 ms | 1,996,288 | 565 ms | 46,592 |

The full-file pair used the installed edition 19 files after verification.
A separate run with display and receiver work between search steps took 3,126 ms cold and 697 ms warm.
The longest steps took 57.6 ms cold and 28.8 ms warm.

Each pass found 256 candidates, selected five services and projected seven paths.
All 16 frames per pass gave the same combined checksum for the marker, speed and
path distributions on one core and two cores. Each pass saved all 153 audit rows.

To repeat the test, build with `LILY_SD_FAST=1`, `-DH752_WIDE_TRIAL`,
`-DH752_DUAL_CLOCKS` and `-DH752_PACK_TRIAL`. Connect USB power.
Use a card with at least 32 MiB free and a battery charge of 20% or more.
Send `!pack` and wait for `WIDEBENCH pack ok=1` and `cleanup=1`.
The probe writes the requested pages to a temporary directory, reads them through
the standard decoder and removes the sample. This search used 460 pages.
The full files can have different seek times. The host packer also uses LZ4 HC.

### Motion page time masks

Use `fast_atlas.py --motion-hours` when you build the [flash cache](europe-badge.md#build-the-flash-cache).
The host verifies each motion object and each event page. It writes one `MH01` layer per object.
Each layer has a row count, a 16-bit mask for each page of 255 rows, and a CRC32.
The directory gives the SHA-256 of the source object. The five layers for edition 19 use 156,130 bytes in flash.
The card files stay the same.

Each bit covers 90 minutes. The host sets every bit from departure through arrival, including both endpoints.
Later service days share the same 16 bits. The badge combines the search intervals for all applicable dates.
It skips a page only if the two masks have zero bits in common.
The reader checks the exact times, dates and likelihoods of the remaining entries as usual.
A missing layer, a different source digest, a row count mismatch or a bad CRC selects the full scan.

To compare the two paths on the host, use the same edition, flash cache and LZ4 files:

```sh
python tests/test_field_codecs.py
python tests/check_packed_times.py
python tests/check_europe_badge.py "$STAGE" --cache "$GRID" --fast "$OUT" --hours-trace
```

For the badge, select the [search build](live-service-trial.md#badge-configuration).
Send `!win6` on USB. The probe runs three cold and warm pairs:
a linear lookup, an indexed lookup, then the indexed lookup with time masks.
The lookup index uses 2 KiB per journey. It links candidates by feed, service day and run.
It checks each full key before it combines observations.
Compare `keys` for the ordered candidates and their weights. Compare `law` for all 16 projected frames.
The `skipped` counter counts sections of departure lists. Several sections can share one physical page.

#### Results on the H752-01, 20 December 2026

The badge ran three sequences with build `94185df` and the installed edition 19 LZ4 files.
Each sequence used the same order. The table gives median times for the Waterloo query.
All three variants read events in page blocks and reuse the lowest retained rank until it changes.

| Candidate lookup | Cold time | Cold bytes | Warm time | Warm bytes |
|---|---:|---:|---:|---:|
| Linear | 2,640 ms | 1,996,288 | 552 ms | 46,592 |
| Indexed | 2,616 ms | 1,996,288 | 540 ms | 46,592 |
| Indexed with time masks | 2,446 ms | 1,848,320 | 404 ms | 0 |

The masks skipped 80 list sections. The smaller working set stayed in PSRAM for the repeat search.
All three repeats with masks kept the SD bus off for this query.
Three more pairs with `!step` included display and receiver work. Their median times were 2,909 ms cold and 550 ms warm.
The longest service gaps were 67.9 ms cold and 12.5 ms warm. The earlier cold gap was 57.6 ms.

All 24 searches gave the same 256 ranked candidates and weights (`keys=93E13EBC`).
Five clocks produced seven paths. All 16 projected frames matched across configurations and cores (`law=1009B9B1`).
The audit lost zero rows. The live journal recorded zero test searches.

The host compared 13 times around midnight, bin boundaries and daytime services with the LZ4 HC files.
The masks reduced reads from 22,693,888 to 20,305,920 bytes in total.
Each case gave matching candidate checksums and byte-identical position samples at three projection times.
The Nice–Shanklin replay matched all 3,514 recorded forecast, state and candidate rows from the earlier build.

### Edition 19 maintenance trial

On 20 December, the badge used a special `H752_MOTION_BUILD` image and standard LZ4
for a one-time installation without a card reader. For future updates, use the
host publisher with LZ4 HC. The travel image needs only the LZ4 reader.

An edition 19 host check ran both encoders on all five motion files.
The badge encoder used 294,942,720 bytes. Of the 168,765 pages, it encoded
168,751 and selected the original file for 14. The LZ4 HC encoder selected
the original for four pages. The firmware decoder restored every encoded page
byte for byte with both encoders.

For a job in progress, send `!lz4?` for status. Keep USB power connected
and the card in the badge until `MOTION done`. Use `!lz4x` to stop after the current chunk.

The job reads up to 256 KiB per step. The map and recorder can use the card between steps.
The badge compares the source SHA-256 with the atlas manifest. It then reads the entire
temporary file back, compares the directory and checks the compressed payload SHA-256.
A rename publishes each verified file in `FIELDATLAS/fast`. The badge can use it immediately.
After an interruption, a `Pxxxxxxx.TMP` file can remain in that directory.
The reader ignores these files. The status line identifies the temporary file for inspection.

## Map chunks

The [H3 cell layout](https://h3geo.org/docs/library/index/cell/) uses seven
bits for the base cell and three bits per active digit. A directory has one
resolution. Its keys therefore fit in 31 bits through resolution 8.
The host accepts the low and high 32-bit words. Shift the compact key
right three bits to get its parent key at the next lower resolution.

Use [gridDisk](https://h3geo.org/docs/api/traversal/) when building the
neighbour lists. At a pentagon the first ring has five cells.
[Parent cells](https://h3geo.org/docs/api/hierarchy/) give a logical grouping.
A child can extend beyond its parent's boundary. Each square raster block
has one explicit owner. The renderer uses the raster address to find it.

The host trial groups the same 64 × 64 one-bit blocks by square or H3 cell.
It charges each layout for its directory, aligned LZ4 payloads and speculative
reads. It samples the Walensee replay at 30-second intervals. The directed
policy projects the current course and speed for 30 seconds. It selects
adjacent chunks that overlap the projected screen. Each policy has a
384 KiB decoded cache and a 16 KiB prefetch limit per step.

The badge trial uses `<regional-catalogue-sha256>.p96`. The host runs the
firmware slope and light calculation once per 96 m cell. It packs four
levels into two bits. It sorts 128 × 128 tiles by their resolution 4 H3 key.
A checked raster directory gives the file position. The badge applies
the hatch at the camera angle. It draws fine shade, contours, shorelines,
railways and labels with the usual code. Outside the trial area, the badge
loads the original elevation tiles.

## Host replay of European edition 19

The host ran the firmware with a simulated FAT file interface. The counts
give file bytes, including the accelerator directories and block padding.
They exclude the filesystem metadata, mount time and CPU time.

The full build added 379,481,600 bytes to the host copy. The five timetable
files used 256,142,336 bytes. LZ4 alone used 427,338,752 bytes. The byte
filter saved 40% of that space. The directories for all five files need
103,424 bytes in PSRAM. Each directory loads on first use.

The H3-ordered terrain file used 123,339,264 bytes for the 451 × 345 tile
area. It contains 64,776 LZ4 tiles, 10,594 raw tiles and 42,519 blank tiles.
The other 37,706 tiles have gaps in the regional data. A separate marker
selects the usual continental fallback there.

A cold From / To lookup gave these results with the flash index.
The second lookup read zero bytes. The tests compared the departure count
and each displayed service and time. They also simulated an absent file,
a damaged directory and a bad block.

| Origin | Departures | Original bytes | LZ4 bytes | Filtered LZ4 bytes |
| --- | ---: | ---: | ---: | ---: |
| London Waterloo | 294 | 2,016,256 | 1,023,488 | 697,856 |
| Paris Nord | 175 | 1,201,152 | 610,816 | 404,992 |
| Luzern | 59 | 590,848 | 367,616 | 270,336 |

### Chunk placement and prefetch

The one-bit trial used 42 views of the Walensee replay. The first view
started with an empty cache. A miss in the table means that a later view
needed at least one new chunk when drawing began.

| m/pixel | Group | Demand misses | Directed misses | Directed total bytes | Whole-ring policy bytes |
| ---: | --- | ---: | ---: | ---: | ---: |
| 40 | H3 resolution 5 | 7 | 5 | 260,096 | 510,464 |
| 40 | 6 × 6 blocks | 7 | 6 | 239,104 | 834,560 |
| 40 | H3 resolution 6 | 19 | 11 | 214,528 | 299,008 |
| 40 | 2 × 2 blocks | 24 | 12 | 179,712 | 269,312 |
| 12 | H3 resolution 6 | 11 | 4 | 270,848 | 834,560 |
| 12 | 8 × 8 blocks | 8 | 4 | 226,304 | 692,224 |
| 12 | H3 resolution 7 | 30 | 12 | 246,784 | 367,104 |
| 12 | 3 × 3 blocks | 26 | 15 | 203,264 | 354,304 |

The small H3 groups at 40 m/pixel needed 71 reads for directed prefetch.
The 2 × 2 groups needed 91. H3 had a larger directory and read more bytes.
The full-ring policy at resolution 6 reduced the number of views with a
miss to one. It added 84,480 bytes to the directed result. Keep automatic
prefetch in the host trial until the badge can measure that trade.

### Ink quality

At 45° and 40 m/pixel, the direct renderer produced 164 isolated black
pixels. Rotation of a finished one-bit sheet produced 2,118. The left
image shows direct ink. The right image shows the rotated bitmap.

![Walensee hatch comparison at 45 degrees](../examples/field-atlas/europe/walensee-hatch-rotation.png)

Elevation: [Mapterhorn and its data providers](../examples/field-atlas/europe/mapterhorn-credits.txt).

The regional trial and the complete European file gave identical final
framebuffers to the original for all 20 views. Each row covers four
successive rotations with a short pan between views. The byte count
includes the full map with contours, water, rails and labels. The larger
directory needs up to three additional sectors in these views.

| m/pixel | Original bytes | Regional trial bytes | Europe trial bytes |
| ---: | ---: | ---: | ---: |
| 1.6 | 55,345 | 49,803 | 49,803 |
| 6 | 101,684 | 88,116 | 88,628 |
| 12 | 139,929 | 113,123 | 113,635 |
| 40 | 524,761 | 420,495 | 421,519 |
| 57 | 1,105,319 | 940,926 | 942,462 |

## Firmware trial

With the edition 19 flash index, the release image used 5,793,824 bytes.
The profile image used 5,800,176 bytes. Both passed the partition checks.
The complete European replay also passed. All saved screen previews
matched the original build.

Use the [LZ4 1.10.0 archive](https://codeload.github.com/lz4/lz4/tar.gz/refs/tags/v1.10.0).
The preparation tool checks the source hash and keeps the licence with the source.

```sh
python tools/field_atlas/prepare_codec_probe.py --lz4-only firmware/atlas_pro lz4-1.10.0.tar.gz
LILY_SD_FAST=1 LILY_FAST_ATLAS="$GRID" PLATFORMIO_BUILD_FLAGS=-DH752_ATLAS_PROFILE \
    pio run -d firmware/atlas_pro -e h752_europe -j "$SOGOTF_THREADS"
python tests/check_battery_image.py --env h752_europe
```

Keep the original atlas on the card. Copy the completed `FIELDATLAS/fast`
directory alongside `FIELDATLAS/objects`. Connect USB power and select the live Rail map.
Wait for `PERF end` and the map redraw between [profile commands](europe-performance.md).
If the badge reports `PERF busy`, wait for the next idle period and repeat the command.

* Send `F` to scan London Waterloo departures with packed pages. Send `R` to read the original pages.
  Each command clears the cache and does a cold scan and a repeat scan.
* Send `V` to open the two station keyboards and load the destination list.
* Send `H` four times. Each command draws four Walensee views in memory, first with
  elevation data and then with prepared shade. Each group starts with an empty cache.
  The four commands use 40, 1.6, 12 and 57 m/pixel, in that order.
  Compare the `crc` values for the same scale and pass.

### Badge results on 14 December 2026

The H752-01 used edition 19 at 20 MHz. The sequence was `F R F R F`.
Each scan found 294 departures and six Portsmouth options. These times include the destination filter.

| Page source | Cold runs | Cold time | File bytes | Mounts | Repeat time |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original | 2 | 3,039–3,040 ms | 2,016,256 | 2 | 598–600 ms |
| Filtered LZ4 | 3 | 1,828–1,831 ms | 697,856 | 1 | 597–600 ms |

Each repeat used zero card reads. In the separate keyboard test, the badge submitted
the first page in 44 ms and the second in 27 ms. The destination list was ready
2,352 ms after the origin selection. The rider can type during that interval.

Each terrain row gives the total for four full map draws. The timers include card access,
decompression and rendering. The badge drew the maps in memory.
All 16 pairs had the same framebuffer CRC32.

| m/pixel | Original | Prepared shade | Time saved |
| ---: | ---: | ---: | ---: |
| 1.6 | 699 ms | 691 ms | 1% |
| 12 | 1,111 ms | 959 ms | 14% |
| 40 | 2,218 ms | 1,455 ms | 34% |
| 57 | 3,434 ms | 2,198 ms | 36% |
