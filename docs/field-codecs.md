<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Choose a codec for the field map

The build computer compresses map data. The badge reads the block for the visible area and decompresses it. Keep block boundaries fixed when comparing codecs: a single compressed stream for a whole country would change the cost of a pan.

## Space on the badge

The [December field comparison](../examples/field-atlas/switzerland/field-codecs-20261211.json) covers **2,095 independent blocks** in the application and fine terrain partition. Their uncompressed size is **28,086,329 bytes**. The build tool checked every decode against the original bytes. The table counts the compressed streams. Headers, indices, timetable data and decoder code are outside the totals.

| Host encoding | Map bytes | Change from installed map |
| --- | ---: | ---: |
| Installed zlib/DEFLATE | 8,346,419 | 0 |
| libdeflate level 12, zlib format | 7,978,129 | −368,290 |
| zstd level 3 | 8,438,179 | +91,760 |
| zstd level 19 | 7,857,310 | −489,109 |
| LZ4 HC level 12, raw blocks | 11,380,475 | +3,034,056 |

The rail edge index shows the effect of data layout. With the installed DEFLATE encoder its size fell from 97,568 to 32,493 bytes after storing byte differences between successive references. The device reverses the transformation in place. On those same differences libdeflate-12 gives 31,178 bytes and zstd-19 gives 30,818 bytes.

The regional terrain firmware also stores differences between consecutive vertex records (8 bytes) and rail edge records (9 bytes). At boot the badge restores the original columns in its existing graph workspace. The field book falls from 572,860 to 443,725 bytes. The [image check](../tests/check_battery_image.py) compares each restored section with its source and checks the flash partition table.

Start with libdeflate for internal flash. It writes the zlib format the [ESP32-S3 ROM](https://github.com/espressif/esp-idf/blob/v4.4.6/components/esp_rom/esp32s3/ld/esp32s3.rom.ld) already reads. The full tested map saves another **120,819 bytes** with zstd-19 before decoder code. Most of the difference comes from the pilot graph. The 735 close shade tiles are *smaller* with libdeflate-12. For a larger SD edition, compare by layer and actual access pattern. A [one-shot zstd decode](https://github.com/facebook/zstd/wiki/Using-libzstd-in-a-memory-constrained-environment) can reuse one workspace across independent blocks.

## Decode time on the ESP32-S3

The [physical badge results](../examples/field-atlas/switzerland/field-codecs-s3-20261211.json) use a 240 MHz CPU on USB. Inputs were in mapped flash and outputs were in PSRAM. Each cell below is the median of 21 decodes, in microseconds. The badge checked all 220 outputs, including first decodes. GPS and the field map stayed live. The table measures the decoder alone. SD reads, full-page drawing and battery energy need separate measurements.

| Host encoding | Close shade (1,024 bytes out) | Elevation (8,450 bytes out) |
| --- | ---: | ---: |
| Installed DEFLATE | 405 µs | 1,297 µs |
| libdeflate-12 | 402 µs | 1,172 µs |
| zstd-3 | 1,194 µs | 2,483 µs |
| zstd-19 | 981 µs | 2,302 µs |
| LZ4 HC12 | 135 µs | 410 µs |

The first trial could not allocate the zstd workspace on the live map. The repeat found **45,044 bytes** in the largest free PSRAM block. The one-shot decoder needed **95,808 contiguous bytes** plus its output. The USB trial borrowed part of the clock-zone lookup for the decodes. The badge restored that lookup from flash and checked it afterwards. A production zstd reader needs its own memory plan. The ROM DEFLATE decoder already fits the live map.

## Plan SD read speed

For one cache miss, budget lookup and seek time, transferred bytes divided by the effective read rate, then decode time. Count the physical 512-byte sectors touched. A cache hit skips the card. The 65 ms FAT32 socket check included card setup and a mount; it measures a different operation.

The 8,450-byte elevation sample took 410 µs to decode from 4,239 LZ4 bytes. It took 1,172 µs from 2,738 libdeflate bytes. With equal seek costs and continuous reads, LZ4 saves time over a plain page below **10.3 MB/s**. DEFLATE saves time over LZ4 below **2.0 MB/s** on this sample: it reads 1,501 fewer bytes and takes 762 µs longer to decode. These are decimal MB/s and theoretical break-even points. File offsets, sector rounding, caching and the actual tile change the result. The current diagnostic selects a 4 MHz SPI clock, which limits the wire to 0.5 MB/s before overhead. The map reader’s final clock and throughput need a card test.

The [local page trial](../examples/field-atlas/europe/sd-page-plan.json) sampled 128 actual 4 KiB pages per layer from December edition 4. Each sample came from the middle of an equal range of page numbers. Each page was encoded and decoded independently. The table gives projected sectors for the same 128 pages. It assumes sector-aligned starts, a cached page directory, and a plain-page fallback if the encoded bytes grow.

| European layer | Plain sectors | LZ4 HC12 sectors | libdeflate-12 sectors |
| --- | ---: | ---: | ---: |
| Rail track | 1,024 | 762 | 531 |
| Station timetable | 1,024 | 504 | 341 |
| Route curves | 1,024 | 930 | 823 |
| Great Britain timetable supplement | 1,024 | 537 | 375 |

For the proposed SD format, give each page an offset, stored length and encoding. Keep the existing CRC over the restored data. Choose a raw page when it uses the same sectors as a compressed page and has lower measured latency. LZ4 saved at least one sector on all 128 sampled timetable pages, and on 31 of 128 curve pages. First test the [existing raw edition](europe-rail-map.md#from-host-edition-to-working-badge) end to end. Compare alternatives on the same station lookups and map views, including index cache misses. The host trial changes zero card files. To repeat it, run `python3 tools/field_atlas/plan_sd_reads.py /path/to/host-stage` against a verified local staging directory.

## Recording a ride on battery

The badge appends checksummed 80-byte records as it takes measurements. A [host experiment](../tools/ridebook/compare_log_codecs.py) used 940 actual records, including the first six raw receiver packets. The current log took **75,200 bytes**. Each trial kept the original bytes, including their checksums. The estimates include a 12-byte block header, four-byte alignment and storage as plain bytes if a block grows.

| Records per block | zlib level 1 | LZ4 fast | zstd level 1 | zstd level 3 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 68,904 | 72,724 | 79,472 | 76,636 |
| 8 | 27,280 | 31,824 | 27,816 | 26,444 |
| 32 | 20,800 | 25,540 | 18,480 | 17,832 |

An eight-record block gives most of the saving in this sample. Its last seven records could still be in RAM at power loss if the writer waits for a full block. Keep the existing per-record flash commit for the field trip. Before changing the log, test the encoder power cost and recover the last observations after abrupt power cuts. Repeat the size test with raw distances from a moving train. The indoor sample contains many repeated acquisition reports. The [comparison tool](../tools/ridebook/compare_log_codecs.py) prints sizes only.

## Repeat the comparison

1. Prepare the field assets and the fine terrain file as described in the [field map guide](../examples/field-atlas/switzerland/README.md#build-and-check). Install the host shared libraries for zstd, LZ4 and libdeflate.
2. Run the host trial. The optional fixtures are the median compressed-size close shade tile and core elevation tile.
   ```sh
   sogotf --wait --cpu shared --threads 1 --approx-execution-time 35 -- \
     python3 tools/field_atlas/field_codec_trial.py firmware/atlas_pro --fixtures /tmp/field-tiles
   ```
3. For the physical test, download the source archives from the [zstd v1.5.7 tag](https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7) and the [LZ4 v1.10.0 tag](https://codeload.github.com/lz4/lz4/tar.gz/refs/tags/v1.10.0). Supply the archives to the preparation tool. It checks both source hashes. The target uses the upstream [single-file zstd decoder](https://github.com/facebook/zstd/tree/v1.5.7/build/single_file_libs) with the single-symbol Huffman table and short-sequence loop.
   ```sh
   python3 tools/field_atlas/prepare_codec_probe.py firmware/atlas_pro /tmp/field-tiles zstd-1.5.7.tar.gz lz4-1.10.0.tar.gz
   sogotf --wait --cpu shared --approx-execution-time 90 -- sh -ec '
     export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
     pio run -d firmware/atlas_pro -e h752_codec -j "$SOGOTF_THREADS"
     python3 tests/check_battery_image.py --env h752_codec'
   ```
4. Use the [guarded app installer](../firmware/atlas_pro/README.md#build-and-installation). Leave the live map on USB. The optional image starts the trial after 75 seconds. It runs one decode at a time between normal GPS and UI work. Look for ten `CODECTIME` rows and `CODECBENCH done checked=220` in the serial log. Each tile has one first decode and 21 timed repeats per encoding. The code checks every output size and CRC outside the timer. The normal field image uses the ROM decoder alone.
