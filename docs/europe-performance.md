<!-- SPDX-License-Identifier: GPL-3.0-only -->
# European atlas: speed checks on the H752-01

The badge ran on USB at 240 MHz. The SD card held European edition 19, generation 1.
The tests used the production atlas reader and the installed FAT filesystem.
The application and its temporary test samples went into the application slot.
The recorder kept its separate SD writer.

## Map movement and the panel

The [ESP32-S3](https://www.espressif.com/en/products/socs/esp32-s3/) reported two cores at 240 MHz.
The driver sends panel waveforms on core 0. Core 1 reads touch input and runs the application.
During a pinch, the application gives the terrain pass to core 0 if the panel is idle.
It keeps projection on core 1 while the panel is active.
In a test that always sent terrain to core 0, the panel task made the next preview wait.
The median update took 250 ms at Zürich HB.

Use a profile build for the following checks. Send `Z` to select the next test area.
Send `E`, `I`, `P` and `T` separately. Wait for `PERF end` after each command.

- `E` draws to memory on the application core. It stores rail ink in PSRAM.
- `I` repeats the test with a temporary 64,800-byte internal buffer when the heap has room.
- `P` uses both cores to draw the terrain and rails to separate buffers.
- `T` sends 30 single-finger and 30 two-finger samples through the gesture handler and display queue.

The first two timing columns give the median of 15 off-screen pinch and turn samples.
The other columns measure time through submission to the panel driver in `T`.
The driver takes the latest target at each waveform boundary. Several pulses can serve one image.

| m/pixel | Initial, ms | P, ms | Drag, ms | Pinch and turn, ms | Last P checksum |
| ---: | ---: | ---: | ---: | ---: | --- |
| 1.6 | 192 | 32 | 27 | 61 | `b060198c` |
| 12 | 237 | 38 | 26 | 75 | `34cf923d` |
| 56.77 | 202 | 38 | 26 | 67 | `3e2548ef` |
| 184 | 242 | 36 | 27 | 72 | `76b81f3d` |
| 515 | 261 | 50 | 27 | 94 | `32996aee` |
| 850 | 399 | 81 | 27 | 138 | `547d0a35` |

The drag test submitted 28 to 29 targets in about 0.96 seconds.
The application now measures the 32 ms interval from the start of a drag frame.
The old limit added 100 ms after each draw.
The internal buffer saved 3 to 7 ms per pinch in the three single-core comparisons.
The badge uses PSRAM if the allocation would leave less than 56 KiB free.

The terrain index marks 4 × 4 pixel cells and their neighbours.
The sampler can skip eight output pixels if their source area is white.
The badge checked 496,800 pixels per test against individual source reads.
Each final rotation matched the host checksum.
The host also compared sparse and complete sampling at five scales and four angles.

### Live marker and probability band

Start from the live map with the band enabled. Send `v` and then `w`.
After 52 seconds, send `v` and `t`. After another 32 seconds, send `v`.
Wait 24 seconds, send `v` and `t`, then wait 44 seconds and send `v` and `g`.
Use the timestamps in the USB log to check the actual intervals.

The last close-map interval lasted about 45 seconds. All three runs used the same Walensee trace.

| Measurement | First run | Optimised profile | Installed image |
| --- | ---: | ---: | ---: |
| Map ticks | 1,020 | 1,116 | 1,115 |
| Intervals of at least 60 ms | 86 | 2 | 5 |
| Intervals of at least 100 ms | 6 | 2 | 2 |
| Longest interval | 352 ms | 222 ms | 220 ms |
| Longest complete base draw | 289 ms | 193 ms | 192 ms |
| Longest probability band draw | 87 ms | 34 ms | 34 ms |

Both intervals above 100 ms in the last run included a new map.
The installed application submitted 503 changes to the panel.
Its 95th percentile tick interval was below 45 ms.
Each ribbon uses the current distribution. Consecutive samples on one edge reuse
that edge's geometry. The host checks both directions against full graph traversal.
With a fixed camera the badge restores the unlabelled map before it places new service
names and the marker. In the terrain view this took 39 ms after a 742 ms first draw.
Before this change the second draw took 548 ms.

For a longer check, send `w` and stay on the close map for six minutes.
Send `v` once per minute. Send `g` to return to live GPS.
The six-minute profile run recorded 8,989 ticks and 3,182 submissions.
It had 18 intervals of 60 ms or more. Twelve took at least 100 ms.
The first moving search took 576 ms. It found seven candidates.
The first measured stop gave two candidates in 97 ms. A repeat took 10 ms in RAM.
At the second stop, one service remained. Its lookup took 290 ms.
The badge restored the base map and drew the labels in 8 ms.
Both the marker and the band then used the timetable route.
The main loop still waits during a cold SD lookup or a change of camera.

### Next camera replay

On 14 December, use USB power and the same Walensee trace for each build.
Send `v` and `w` on the live rail map. Send `v` at about 118, 202 and 216 seconds.
Send `g` to restore live GPS. Read `MAPNEXT`, `MAPTIME`, `SDUSE` and `MAP mode` in the USB log.
The four crossings occur near 91, 128, 166 and 204 seconds.

| Close-map crossing | On demand, f78a2a6 | Prepared, 1739e65 | Time to prepare | Map ticks during preparation |
| --- | ---: | ---: | ---: | ---: |
| 1 | 181 ms | 5 ms | 518 ms | 13 |
| 2 | 182 ms | 7 ms | 824 ms | 20 |
| 3 | 167 ms | 6 ms | 701 ms | 17 |
| 4 | 172 ms | 8 ms | 632 ms | 16 |

The first two columns measure the foreground map draw. Panel waveforms follow that draw.
All four [predictions](opentrailpaper.md#3-prepare-the-next-map-along-the-railway) passed the framing checks.
The new page can differ slightly in scale, position and bearing.
The [host test](../tests/test_europe_badge.cpp) compares every output byte at an identical transform and with current labels.
It also cancels a render and checks the previous image.

During the interval with crossings 2 and 3, the longest tick fell from 243 to 77 ms.
The number of intervals of at least 100 ms fell from two to zero.
Both runs had a 45 ms upper bound for the 95th percentile.
The initial train search still took about 1.1 s in each run.
Each run used five atlas mounts and read 1,251,179 bytes by the fourth crossing.
The second sheet used 461,236 additional bytes of PSRAM on this trace.
All four preparations used cached data. Measure cold reads and power on a longer trip.

An earlier trial (352f3a8) placed the worker on core 0 at priority 1.
The panel task on that core runs at priority 10. The worker missed both crossings in the test.
The installed build uses idle priority on core 1. The application services the UART, marker and probability band during preparation.
The panel and touch tasks keep their original priorities.

## From / To

Make a profile build with the [flash cache](europe-badge.md#build-the-flash-cache).
Start on the live map with the SD atlas open. Send `V` before you use the keyboard.
This test opens both pages and reads the departures from London Waterloo.
The first page took 31 ms and the second took 27 ms to reach the panel queue.
These times exclude the initial touch and panel waveforms.
The destination keys accept input while the badge reads the services.
The first list of 247 possible destinations took another 3.72 seconds.

Send `F` for the separate directory, name and departure tests.
This test starts with an empty page cache. It uses 10:58 UTC on 16 December 2026.
The directory has 53,933 station IDs. Both builds gave the same first choices.
Both found 294 departures and six choices for Portsmouth.

| Operation | Original, 4 MHz | Flash index and 20 MHz reads |
| --- | ---: | ---: |
| Open directory | 2.52 s | 0.25 ms |
| Search for `l` | 312 ms | 0.048 ms |
| Search for `london` | 370 ms | 2.32 ms |
| Search for `london waterloo` | 368 ms | 0.21 ms |
| First departure scan and filter | 7.79 s | 3.04 s |
| Repeat scan and filter | 7.78 s | 0.60 s |

The flash index stores the record offsets, groups of three letters, rank order and latitude strips.
For a destination, the badge checks only the reachable subset and nearby station names.
The optimised first scan read 2,016,256 bytes in two SD sessions.
The repeat used zero SD reads. The scan still checks the calls and times on each run.
The name search and directory times in the table cover computation only.

## SD bus and page cache

The first test read the same 828,229-byte compressed station directory on each pass.
It verified the SHA-256 digest and opened all 53,933 records.

| Requested SPI clock | Open time with the SD directory |
| ---: | ---: |
| 4 MHz | 2.52 s |
| 10 MHz | 1.41 s |
| 16 MHz | 1.13 s |
| 20 MHz | 1.04 s |

Use 20 MHz for the read-only atlas. After a failed session the badge clears the cache
and tries 4 MHz on the next access. The recorder keeps its 4 MHz clock.

The second test read disjoint ranges through the rail file. Each group had 23 reads.
Each read had an immediate repeat. The two runs gave these median times.

| Bytes per read | SD miss, µs | Immediate hit, µs |
| ---: | ---: | ---: |
| 1,024 | 816–821 | 6 |
| 2,048 | 1,376–1,380 | 8 |
| 4,096 | 2,575–2,580 | 13–14 |
| 8,192 | 5,055–5,100 | 32–37 |
| 16,384 | 10,155–10,270 | 201–203 |
| 32,768 | 20,719–20,732 | 1,513–1,520 |

Keep the hot 4 KiB pages uncompressed. The cache holds up to 544 payload pages
and 64 separate 512-byte index pages. It allocates them as necessary in PSRAM.
A hash table finds the object and offset. A list keeps the most recently used pages.

## Compression on the badge

The [page sampler](../tools/field_atlas/page_codec_trial.py) took ten pages from each layer.
Each sample came from the midpoint of an equal range of page numbers.
The [firmware test](../firmware/atlas_pro/src/page_codecs.h) copied each encoded sample
to PSRAM. It decoded into another PSRAM buffer. It checked the length, CRC32 and bytes.
Two runs gave 4,800 correct outputs. Each run had a first pass and 11 timed passes per sample.

The table gives the mean of the per-sample medians in microseconds.
Each output contains 4,096 bytes. The last two columns measure a cache that compresses pages
on the badge. The encoder uses LZ4 fast at acceleration 1.

| Layer | Copy | DEFLATE 12 | zstd 19 | LZ4 HC12 | Cache encode | Cache decode |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rail edges | 12 | 1,048 | 2,460 | 504 | 1,016 | 541 |
| Stations | 12 | 873 | 1,953 | 333 | 778 | 377 |
| Route curves | 12 | 953 | 1,775 | 256 | 551 | 277 |
| British times | 12 | 889 | 1,971 | 368 | 797 | 450 |

The zstd context used 95,808 bytes. The LZ4 encoder used 16,416 bytes of work space.
A second host sample used 512 pages per layer. Each raw layer sample needed 4,096 sectors.
The table counts whole 512-byte sectors for individual pages. It uses the raw page if it is smaller.

| Layer | DEFLATE 12 | zstd 19 | LZ4 HC12 |
| --- | ---: | ---: | ---: |
| Rail edges | 2,126 | 2,070 | 3,038 |
| Stations | 1,446 | 1,308 | 2,097 |
| Route curves | 2,256 | 2,063 | 2,820 |
| British times | 1,522 | 1,328 | 2,150 |

### Estimate for a future SD edition

For each of the 40 device samples, add the measured decode time to the median read time
for the required sector count. Use the two-sector time for smaller records.
Use the raw read time for eight sectors or more. Average the results of both runs.
These estimates assume a warm page index and one aligned read per page.
An extra SD read for the index can use all of the saving.

| Layer | Raw, ms | DEFLATE 12, ms | zstd 19, ms | LZ4 HC12, ms |
| --- | ---: | ---: | ---: | ---: |
| Rail edges | 2.58 | 2.46 | 3.87 | 2.45 |
| Stations | 2.58 | 1.94 | 2.96 | 1.72 |
| Route curves | 2.58 | 2.37 | 3.02 | 2.16 |
| British times | 2.58 | 2.04 | 2.95 | 1.79 |

The [optional SD accelerators](atlas-accelerators.md) now use LZ4 HC12 for
timetable pages. The badge keeps decoded pages in RAM. The host replay
counts directory reads and sector padding. The next badge test must also
measure FAT seeks, remounts, cache evictions and time to the first result.

## Repeat the page trial

Prepare the [decoder sources](field-codecs.md) in `firmware/atlas_pro/.pio/codec-lab`.
Set `STAGE` to the directory that contains `FIELDATLAS`. Use the atlas Python environment.
Run the commands from the project root.

```sh
python tools/field_atlas/page_codec_trial.py "$STAGE" firmware/atlas_pro/.pio/codec-lab/include/pages.h
python tools/field_atlas/plan_sd_reads.py "$STAGE" --samples 512
cd firmware/atlas_pro
LILY_CODEC_TRIAL=1 PLATFORMIO_BUILD_FLAGS=-DH752_ATLAS_PROFILE pio run -e h752_europe
```

Connect USB and wait for the live map. Send uppercase `C` twice.
Wait for `PERF end cmd=C` after each command. Check for `CODEC complete checks=2400`.
Use a normal build after the test.
