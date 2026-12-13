<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Find a train from recorded stops on an offline card

For the badge installation and the current reader, see [Europe edition 11](europe-badge.md).

At Como San Giovanni, a single stop can fit several trains. In a replay of Sunday, 13 December 2026, an arrival at **10:21 UTC** fit five trains. A measured arrival at **Chiasso at 10:13 UTC** reduced the set to one: **S10 25117**, seven minutes late at Como. The next passenger stop in this edition was **Como Camerlata**. The test added seven minutes to a real timetable. The seven minutes are simulated.

The search uses the position and clock stored **at each stop**. A tunnel can be hours long: the map can still show the last result or open the picker. A position predicted from the timetable contributes zero evidence. The station index still recognizes measured visits after the timetable expires. The ride recorder keeps its own measured dwell times.

## What fits on the card

The test pack covers the rectangle **6.90° E to 10.15° E, 43.59° N to 47.76° N**. It includes passenger rail from the local Nigiri planet export. It keeps all calls of a train that serves the area, including onward calls outside the rectangle. The observation window is **15 October 2026 to 14 October 2027**. The pack holds **163,388 run records, 2,013,772 timed calls and 11,676 distinct service calendars**, in **74,051,584 bytes (70.6 MiB)**. The spatial index has 4,610 station entries. Of these, 4,566 have dated passenger calls. The verified host card image with this pack, the field map, the field timetable and the Swiss annual profile has **75,108,929 bytes** of layer data.

For a larger region, use the [planet rail filter and disk packer](planet-rail.md). The host can reuse one rail subset for several regions. The badge uses the same paged reader for each file.

For scale, the [worldwide source count](../examples/field-atlas/switzerland/planet-budget.json) is 30,518,629 rail calls and 2,241,446 rail sections. Store each section once, with one run row per section and one call and station-index row per call. At 204 run or call rows and 255 station-index rows per 4 KiB page, the three tables take **1,147,990,016 bytes (1.07 GiB)**. This calculation includes only those three tables. Separate regional copies of a cross-border train add data. Budget the station grid, calendars, names, maps, terrain and free space separately.

A date on the file sets a search limit. Each operator supplies its own dates within that limit. For example, the source lists **92** runs at Ventimiglia on **13 December 2026** and **zero** on **4 July 2027**. At Genova Piazza Principe the counts are **53** and **two**. These counts describe the source. They say little about the actual summer service. A single candidate means *one train fits in this edition*. On the badge, keep the [curated Swiss and Riviera timetable](../examples/field-atlas/switzerland/README.md) for the field journey. Keep a separate, clearly identified **Usual** layer for long-term use. Building that layer needs the provider's civil clock and evidence that each service repeats.

## Usual service after the published dates

A second host prototype stores both published dates and recurring services. It uses the original publisher's civil clock. For each calendar month, the builder selects the most recent complete example of that month. A run must operate on at least three dates and 75% of that weekday's occurrences. Within a published edition, the reader uses the dated calendar and its exceptions. Later searches identify their results as **Usual** and retain the reference month. A month without evidence has an empty profile. The pack carries the time-zone transitions needed to read the stored service clock through 2100.

The [builder](../tools/ridebook/seasonal_card.py) produced a 1,474,560-byte French pack with evidence for all 12 months. The 671,744-byte Italian pack has evidence for December through May. Both cover the Riviera sample area. These files are local SD experiments. The flash firmware still uses the field timetables.

### How reliable was last year's reference?

The [blind replay](../tests/check_seasonal_riviera.py) trained on older [SNCF editions](https://transport.data.gouv.fr/datasets/horaires-sncf). It then supplied three observations per published journey: departure at one station and arrivals at the next two. Each observation was seven minutes late against the held-out timetable. The reader searched the old pack using the measured positions and times. The independent check compared the surviving train numbers with the held-out number.

| Through journeys between Ventimiglia and Nice-Ville, both ways | July 2026 | January 2027 |
| --- | ---: | ---: |
| Published journeys replayed | 1,902 | 1,638 |
| Correct number as the single result after three stations | 1,121 | 1,170 |
| Correct number among several results | 754 | 410 |
| Different number as the single result | 5 | 1 |
| Empty result | 22 | 57 |
| Median absolute error in the reported seven-minute delay, for a unique matching number in the set | 4 min | 1 min |

See the [source hashes, first-stop results and error percentiles](../examples/field-atlas/switzerland/seasonal-replay.json). A usual pattern can identify the train while its reference time has shifted by several minutes. Show **Usual** beside its timing difference and keep the picker available. The [July 2025 training edition](https://transport-data-gouv-fr-resource-history-prod.cellar-c2.services.clever-cloud.com/83194/83194.20250701.061357.297761.zip) and the [held-out summer 2026 edition](https://transport-data-gouv-fr-resource-history-prod.cellar-c2.services.clever-cloud.com/83582/83582.20260701.001946.837191.zip) are available from the French archive.

A mixed-mode source can declare a longer interval than its passenger trains. Use `seasonal_card.py --rail-window` to take the date bounds from rail service rules and exceptions. The manifest keeps the wider source dates. Use `--mixed-timepoints` to write RNC2 when individual calls have estimated times. The reader matches exact passenger times and keeps the next passenger stop in order. The console returns `next_estimate_utc` for an estimated onward time and `next_arrival_utc` for an exact one. See the [Northern Ireland source replay](europe-rail-map.md#domestic-northern-ireland-check-the-rail-calendars-and-the-timepoints).

## How a lookup works

1. A measured stop supplies WGS84 coordinates, UTC seconds and an event: arrival, departure or presence at a station. The [receiver adapter](../tools/ridebook/station_ride.hpp) waits for eight seconds of low speed. A measured approach at 10.8 km/h or more, or a confirmed departure, supplies arrival evidence. A cold start on a platform supplies presence. The card reader uses the [same motion check](../tools/ridebook/station_still.hpp) as the field recorder. A slow start requires a measured position change. Loss of signal clears the unfinished motion sequence. A stop away from a known passenger station stays out of the timetable log.
2. The [reader](../tools/ridebook/station_card.hpp) finds nearby rail platforms and their exported station parents. It includes all parent stations within the chosen radius. Separate sources at the same place can give separate candidates. It scans the relevant time range at each station. Service-day bits apply the published weekday rules and exceptions. Times such as 25:17 keep their original service date. A presence during a scheduled dwell has zero timing difference.
3. The [search](../tools/ridebook/station_search.hpp) takes up to four observations in time order. When the log fills, it retains the origin and the three most recent visits. It uses a quieter station first to find possible train identities. It checks each identity against the full log in order. A consistent delay costs less than a large change in delay. The count includes candidates past the first twelve shown in the picker. An ambiguous visit to the same station on a loop leaves the next stop open.
4. The map can request just the count, then the first suggestion's label and next stop. The picker can request more rows. The adapter saves both the result and the first suggestion in RAM. Refreshing an unchanged footer in a tunnel needs **zero SD reads**. New evidence, a new search window or a card change invalidates the result.
5. The reader uses six 4 KiB cache pages. It checks the source edition, physical page, table, record bounds and CRC. A short read, failed check or search limit gives a separate status and clears the candidate count. Load a new card with `open()`; call `remove()` when the card leaves the socket. The [file adapter](../tools/ridebook/station_file.hpp) takes an open, read-only `fs::File`.

For a cold restart in a tunnel, the [evidence journal](../tools/ridebook/station_log.hpp) can keep the four measured stops in internal flash. The [NVS adapter](../tools/ridebook/station_nvs.hpp) uses two keys of up to **84 bytes of payload each**. Save at a measured stop, at its departure or on trip reset. Each save commits the inactive key and reads it back. A committed reset holds an empty log. After a restart, the matcher checks the recorded coordinates and UTC times against the card currently in the socket. The journal stores observations only. A host test cuts every write to the second checkpoint at every byte and recovers the first.

The test used a 450 m radius and a timing window of five minutes early to fifteen minutes late. The window is a search parameter. A train delayed by thirty minutes needs a wider late window. The upper limit is six hours in either direction. A single observation can usually fit more than one train. Keep a suggestion open to correction.

## What the European lookup reads

The [709.1 MiB European timetable](planet-rail.md#european-station-file) is built and indexed. Its host-tested reader needs a live connection to the badge's read-only SD mount, ride log, picker and footer. The installed and staged terrain apps use the flash timetables for service identification.

The station grid uses 0.05° latitude and longitude cells. A query visits the cells in a bounding box around the fix and tests the distance in metres to each platform. Platforms lead to parent stations. This serves the same purpose as finding neighbours with an [H3 grid disk](https://h3geo.org/docs/api/traversal/). Each station has a list of calls in time order. Busy stations also have offsets by hour. The search checks service-day bits and compares the passing times and order of all recorded stops.

These are [cold host reads](../examples/field-atlas/europe/station-page-profile.json) from the actual staged file. Each page is 4 KiB. Each total includes one header page.

| Recorded observations | Nearby platforms and station records | Call times and calendars | First suggestion | Total | Distinct pages |
| --- | ---: | ---: | ---: | ---: | ---: |
| Chiasso, Como | 13 | 44 | 5 | 63 | 36 |
| London St Pancras / King's Cross | 5 | 21 | 7 | 34 | 29 |
| Berwick, Edinburgh | 7 | 8 | 5 | 21 | 20 |
| Newry, Dundalk, Drogheda | 9 | 17 | 5 | 32 | 27 |

For Chiasso and Como, two reads fetched grid offsets, one fetched platform coordinates, and ten fetched station records. The query returned S10 25117, seven minutes late in the replay. The 63 reads formed 57 runs of consecutive **logical file pages**. FAT layout, SD seek time and panel latency need measurements on the badge.

First time a cold and warm stop-to-footer lookup on the card. Repeat the same map pan while the marker is moving. Record time spent reading, decoding, drawing and updating the panel separately. If random reads dominate, use spare card space for contiguous station/time blocks with copies of frequently needed calendar or onward-call data. Compare a larger page cache as a separate change. After a match, prefetch the next stops of the selected run into RAM. Keep the results and the rendered basemap between observations. Measure the effect on marker updates during an SD lookup.

To reproduce the table, build `station_lookup` as shown below. Run `tests/profile_station_io.py` with the local edition 5 directory and the reader. The script verifies the timetable hash and compares the outputs with and without profiling.

## What was measured

The [replay report](../examples/field-atlas/switzerland/station-lookup.json) lists each query, its candidate count and its page reads. The reference search walks the extracted GTFS calls directly and applies the source calendar tables separately. It checks every surviving identity, its service date, timing difference, next stop and next arrival. The cross-border replay also checks the times in the original planet `stop_times.txt`.

At Zürich HB, 41 trains fit the observation. The first design needed **339** page reads just to find them. Storing all calendar bits for the same day together cut that to **30** with the same station grid. The final station grid took **29**. The header takes one additional read. Showing the first suggestion cost seven more reads; showing twelve rows cost 66 more. Across 17 queries, all **192 candidate results** agreed with the independent search. These are counts of 4 KiB reads. Measure elapsed time and power on the card in the badge.

The synthetic junction test puts the correct train behind 140 closer trains. Earlier measured evidence recovers it. Other tests cover a signal gap, a clock after 2038, night trains, a holiday removal, a change of train number, a loop, and a failed read at every page of a successful search. The ESP32-S3 build check uses the installed Arduino file API and ESP-IDF NVS API. With the civil-clock path included, its reader, search and ride state take **54,124 bytes**. The caller's station-area buffer and candidate page take another **1,472 bytes**, for **55,596 bytes** together. Allow separate space for the task stack, display text and filesystem buffers. The firmware in internal flash continues to use its field timetables.

## Reproduce the pack

Set `PLANET` to an unpacked, UTC-normalized Nigiri export. Use the SHA-256 of its release manifest as `RELEASE_MANIFEST_SHA256`. Use a new directory for the extracted calls.

```sh
D="$HOME/.cache/lily-field-atlas/station-card"
mkdir -p "$D"
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
sogotf --wait --cpu shared --threads 1 --approx-execution-time 240 -- \
  python3 tools/ridebook/nearby_extract.py "$PLANET" "$D/region" \
  --bbox 6.90 43.59 10.15 47.76 --edition "$RELEASE_MANIFEST_SHA256"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 55 -- \
  python3 tools/ridebook/nearby_pack.py "$D/region" "$D/alps-coast.rns2" \
  --first 2026-10-15 --last 2027-10-14
sogotf --wait --cpu shared --threads 1 --approx-execution-time 4 -- \
  g++ -O2 -std=c++17 tools/ridebook/station_lookup.cpp -o "$D/station_lookup"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 40 -- \
  python3 tests/check_station_region.py "$D/region" "$D/station_lookup" "$D/alps-coast.rns2" --source "$PLANET"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 12 -- python3 tests/test_station_card.py
sogotf --wait --cpu shared --threads 1 --approx-execution-time 5 -- python3 tests/build_station_s3.py "$D/card-s3.o"
```

Use the [local installer](offline-card.md#optional-physical-updates) to copy the pack as `alps-coast-stations` onto a prepared card. The installer records the SHA-256 of the completed file. The file header records the SHA-256 of the source edition. These keys serve different purposes.

The [badge reader](../firmware/atlas_pro/src/card_journey.h) uses receiver coordinates and UTC at each observed stop. It uses presence for a partial arrival. A confirmed departure replaces the arrival for the same query. The current trip keeps the observed dwell separately. The [passage reader](../firmware/atlas_pro/src/card_passage.h) can compare measured progress with scheduled times on a retained leg. Check BOOT sleep and the card on the hardware. For a public release, audit provider coverage, source permissions and cross-region continuity. The [GTFS Schedule reference](https://gtfs.org/documentation/schedule/reference/) defines service days, station hierarchies and call restrictions.
