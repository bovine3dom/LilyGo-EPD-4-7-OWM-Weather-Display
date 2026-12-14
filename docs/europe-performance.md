<!-- SPDX-License-Identifier: GPL-3.0-only -->
# European atlas: speed checks on the H752-01

The badge ran on USB at 240 MHz. The SD card held European edition 19, generation 1.
The tests used the production atlas reader and the installed FAT filesystem.
The application and its temporary test samples went into the application slot.
The recorder kept its separate SD writer.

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

Test LZ4 HC12 on timetable pages first. Keep the decoded pages in RAM.
The current card keeps its original files. The next comparison needs two complete
editions on the card and the same sequence of station, route and map requests.
Measure all index reads, FAT seeks, remounts and cache evictions.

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
