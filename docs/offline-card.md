<!-- SPDX-License-Identifier: GPL-3.0-only -->
# A railway atlas for an offline card

Load the card once. Start the badge on a train with its radio off. A GNSS fix supplies position and UTC. Between fixes the badge can use its clock, measured motion and the local rail graph. Browsing the map leaves the recorder running. Charging supplies power. It starts no update.

## Check a card already in the badge

Leave the card in the socket and boot the field image on USB. After 25 seconds, the badge checks the socket once while the map and live GPS are active. Send lowercase `s` on the serial console to repeat the check. Wait at least 15 seconds between checks. The battery benchmark has priority over the card check. On the installed field image, the map uses internal flash. The [ride recorder](offline-flight.md#record-to-the-sd-card) writes to the FAT32 card and keeps an internal fallback on battery and USB. The [staged terrain build](europe-terrain.md) can read a prepared card during a map redraw on battery or USB.

Read the results in order:

1. `SDCHECK state=identified` reports the card type and capacity in 512-byte sectors. `sector0_read=1` confirms that the badge read the first sector. `no-response` leaves the card and filesystem status unknown.
2. `SDVOLUME` gives each detected volume's start, size and filesystem signature. The inspector recognises whole-card volumes, MBR partitions and the first entries of a GPT. A signature identifies a format. It takes a separate read to confirm the root.
3. For FAT, `SDROOT` gives the filesystem type and the results of mounting, opening, reading and closing the root directory. Zero means success. FatFs receives a [write-protected sector reader](../firmware/atlas_pro/src/card_probe.h). The reader rejects every write and erase request. It releases the card after the check. Filenames stay private. For exFAT, `raw_root_read=1` means the root sector was readable. The FatFs library in this field build supports FAT12, FAT16 and FAT32.

**Physical check, 11 December 2026:** the card reported **61,132,800 sectors** (31,299,993,600 bytes; 29.15 GiB). Its MBR contains one FAT32 partition, from sector 8,192 for 61,124,608 sectors. The badge mounted the filesystem, opened the root, read a directory entry or its end and closed it. All four calls succeeded. The protected filesystem reader made three sector reads and received zero write requests. The whole probe took 65 ms. The GPS recorder saved receiver packets on both sides of the probe. Capacity here means the size of the card. The probe leaves free clusters and filenames out of its report.

The socket uses the [H752-01 shared SPI bus](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/docs/pinmap.md#4-lora--gps--sd-card). The probe keeps LoRa deselected and leaves the GPS supply on. The source of the [two FatFs drive mappings](https://github.com/espressif/esp-idf/blob/v4.4.6/components/fatfs/diskio/diskio.c) is part of ESP-IDF. Installing an atlas is a separate, optional operation.

## What a date means

| Basis | What the rider can use |
| --- | --- |
| Published | A service for this date, including its operating-day exceptions. Compare the measured passage or station event with the printed time. The difference is the badge's estimate. |
| Usual | A recurrent pattern for this weekday and season. Show **Usual** with the candidate train number, reference arrival and difference in minutes. A correction can select a different pattern. |
| Observed | The recorded ride: GPS positions used for identification, speed statistics, elapsed time, GPS gaps and measured station visits. These measurements also work when the service is unknown. |

Use the published layer first. A removed service on a covered holiday stays removed. After the last published service date, the Swiss build looks up the month and weekday in the last full edition. A pattern needs service on at least three dates and at least three quarters of that month's occurrences of the weekday. Thus a single excursion remains attached to its original date. A saved pattern can remain useful for years on a regular line. A new timetable, public holiday or engineering closure can change the actual service. Present differences against **Usual** as differences from a pattern. Keep predicted calls out of measured dwell and train identification.

The [Swiss long calendar](../tools/ridebook/long_calendar.py) takes **47,395 bytes**. It covers the Zürich–Chur pilot from **10 December 2026 through 11 December 2027**. The first stored service day also supplies the previous evening's night trains. There are 1,168 run records, 213 timed call patterns and 194 distinct calendars. The host comparison checked every call on **208,010 run/dates**. The same badge matcher found usual patterns in February and August 2032 with all inputs local. The long-term Swiss forecast uses the published Swiss summer-time rule. Future legislation can change it. The [clock in this firmware](world-clock.md) has a signed 32-bit system time limit in January 2038. Use a 64-bit time base in the long-life European edition.

## Build the European edition on the host

1. Use the [host rail filter and card packer](planet-rail.md) with the existing Nigiri `planet.gtfs` export. Keep rail routes, their trips, ordered calls, station parents, public train numbers, pickup/drop-off flags, calendars and exceptions. Include every stop of a qualifying cross-border train. Use an explicit route-type list: start with standard rail (2) and the [extended rail types][types]. Separate replacement buses, vehicle-only services, trams and metros according to the pack profile. Check the original source for ambiguous types. Count unsupported services in the coverage report.
2. Keep the **original timetable time zone and provenance** alongside the export. This exporter normalizes agency clocks to UTC, expands frequencies, splits some through services into sections and can change IDs between imports. A repeated UTC departure can shift a typical local departure by an hour at a clock change. Use UTC for dated comparisons and the railway's civil service day for recurrence. An unresolved source zone can still supply dated times. Distinguish exact departures from a frequency window where the source permits it. Use the [GTFS rules for service days and exceptions][gtfs], including times after 24:00. Preserve the effective source validity when the combined feed omits feed dates.
3. Group runs with the same directed sequence of calls and relative arrival/departure times. Store the base time, calendar reference, train label and direction per run. Keep both dated editions around a timetable change. Use an edition-scoped trip key and verified source links for a through service. A shared train number or block ID alone gives insufficient evidence. Match along branches, loops and reversals. The present Swiss chain is a corridor implementation.
4. Store the rail geometry once. The [European curve build](route-geometry.md) measures the size, checks platform distances and tests a dated fallback onto the field railway. Link a stop pattern to rail edges using checked shapes and ordered station anchors. Retain uncertainty where two paths fit. The existing worldwide routed export had **2,241,446** rail trip rows out of **39,143,888** total. **941,605** rail rows lacked shapes. These are counts for one worldwide import. A missing shape can still give a candidate at a station; it cannot establish which tunnel the train used.
5. Make spatial packs with tile-local metre coordinates and shared border-node keys. Use 1 km lookup cells inside a larger pack. Index track or station → relevant timetable blocks → operating days/time range. Include postings from both sides of each border. Check all relevant blocks before naming a unique train. Keep a bounded cache of nearby graph, relief, label and schedule blocks in PSRAM. The Swiss flash build expands an entire small country pack at boot; the SD reader must seek and page.
6. Include the source edition, original provider, licence and accessible credits per layer. Audit the source permissions before redistributing a combined pack. The export's filenames help trace sources. They are separate from publisher credits.

## Size and layout

A card sold as 32 GB holds about **29.8 GiB** before filesystem overhead. Use a **20 GiB live-pack target** initially. Keep space for personal rides, a changed regional edition and free space. Measure a full European build before promising a size. Swiss rail density, provider coverage and schedule variation differ from the continental average.

The [Swiss map](../examples/field-atlas/switzerland/README.md) with 192 m relief is **600,825 bytes**. The rail graph and names together use **321,294 bytes**. Relief costs can also be bounded independently: a hypothetical 10 million km² land mask at two bits per 96 m cell uses about **271 MB** before compression, indexes and tile padding. At 32 m this becomes **2.44 GB**. Budget hiking trails, contours and optional fine relief as separate layers.

Keep independently compressed blocks inside regional files. A target of 32–128 MiB per file permits ordinary FAT32 cards and avoids millions of small files. A high-resolution hiking pack can replace one region while the rail atlas still covers the continent. Store the current edition and recurring profiles together. Reuse unchanged content across editions. An archive of every historical daily feed is a separate host product.

The [December European rail card plan](europe-rail-map.md#from-host-edition-to-working-badge) includes **14.6 MiB** of Britain and Ireland track and **202.5 MiB** of track from the full Geofabrik Europe source. Edition 4 uses **1.23 GiB** for all ten objects. The [December coverage table](../examples/field-atlas/europe/december-coverage.json) separates physical track from dated services at 42 stations.

## Measurements from the Nigiri export

The [card budget tool](../tools/ridebook/planet_link_budget.py) produced these [counts and size calculations](../examples/field-atlas/switzerland/planet-budget.json). It scanned all **39,143,888** trip rows in the local routed planet export. It then read the **9,825** contiguous passenger-rail ranges in `stop_times.txt`. Nigiri emits one physical line per record in transport order. The tool seeks past ranges for other modes. It found **2,241,446** passenger-rail section rows and **30,518,629** timed call rows worldwide. The longest section had **202** calls. Each repeated call at a section boundary counts in both sections. Rail replacement buses, vehicle transport and lorry transport are outside this passenger profile.

A simple uncompressed layout with a 32-byte trip row and a 16-byte call (station key, arrival, departure, flags) would use **560,024,336 bytes** for those two worldwide tables. This is a layout calculation from measured row counts. It excludes calendar masks, strings, spatial lookup, track, relief and hiking data. It already includes the European services present in this import. It says nothing about countries or operators that the import missed. For the next regional size test, build those remaining layers and measure the complete pack and cold lookup on a card.

### Follow a train across a section boundary

A regional timetable can split one physical train when its number, route or accessibility flags change. The [host index builder](../tools/ridebook/planet_links.py) checks consecutive rail sections in a single Nigiri edition. They must share a vehicle block, service calendar and boundary stop. The section offsets must touch, and the next departure must follow or equal the preceding arrival on the same service clock. A filtered or missing section breaks the link. At lookup the [bounded reader](../tools/ridebook/section_pages.hpp) checks the edition, station, calendar and page CRC. The caller must also activate that calendar for the trip's original service date. A link can preserve a candidate through a tunnel; measured station visits still come from the ride recorder.

In the routed sample, **S 25914 → REX 25914** shares a vehicle at **Bludenz Bahnhof** on the way to Lindau. The first section arrives at **06:23 UTC**, and the second leaves at **06:30 UTC**. The seven minutes are *scheduled*. The example covers three verified links in an **8,192-byte** file. The first lookup took two 4 KiB reads including the file header. The same C++ reader used **4,112 bytes** of working state on the host. A 3,400-link fixture needed five cold reads for its last link. Tests include times after 24:00, a changed edition, a corrupt page, a changed station or calendar, and a replacement bus between rail sections.

In the worldwide export, **192,110** adjacent rail pairs shared a block and calendar. The [full rail build](planet-rail.md) checked their section offsets, stations and times. All 192,110 pairs passed. Another 2,373 same-vehicle boundaries stayed separate. At 170 entries per 4 KiB page the completed worldwide through-link file uses **4,636,672 bytes**. The firmware in internal flash continues to use its field timetables. The card reader is a host-tested prototype.

To reproduce the two measurements on an unpacked export:

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 210 -- \
  python3 tools/ridebook/planet_link_budget.py /data/planet-gtfs --calls
sogotf --wait --cpu shared --threads 1 --approx-execution-time 60 -- \
  python3 tools/ridebook/planet_links.py /data/regional-gtfs /tmp/through.blk \
  --edition "$RELEASE_MANIFEST_SHA256"
```

Derive the edition key from the verified release manifest for the maps and timetables. Keep the dated calendar and its local-time recurrence model in the same edition. The card works from these local files throughout the journey.

### Find a train from the card

The [regional card experiment](station-card.md) stores about 71 MiB of passenger timetables from the Alps to the Riviera. It finds trains from recorded platform stops and keeps the match through a signal gap. Its source coverage report includes the Italian and French timetable change. Use that report when choosing the dated and recurrent layers for a trip.

## Optional physical updates

Travel needs no account, phone, network or update deadline. The normal workflow is a complete card prepared before travel. Years later, a friend can supply a replacement pack on a USB stick. Use a card reader to copy it. A future USB-cable command can use the same local objects and release manifest. Firmware and atlas editions have separate lifecycles.

The [host installer](../tools/field_atlas/card.py) accepts local files. These commands plan, install and verify a card **that is already mounted**:

```sh
python3 tools/field_atlas/card.py install /media/card --dry-run ch-map=firmware/atlas_pro/swiss.bin ch-times=firmware/atlas_pro/year.bin
python3 tools/field_atlas/card.py install /media/card ch-map=firmware/atlas_pro/swiss.bin ch-times=firmware/atlas_pro/year.bin
python3 tools/field_atlas/card.py verify /media/card
```

For a complete local edition, use [`from-edition`](europe-terrain.md#prepare-a-card-after-the-unmetered-transfer). The default command plans the copy. `--apply` starts it. Both installer paths show the extra space required. Installation copies changed objects, verifies SHA-256, syncs them, and publishes the inactive manifest slot last. On the next inspection, the highest complete edition wins. The preceding edition and user files stay on the card. Use one writer at a time and eject the mounted volume after copying. A hash checks transfer integrity; authenticated releases need a publisher signature that can be verified offline. The host tests cover a failed copy, failure before manifest publication, corruption, and a full card. The present badge reads its Swiss data from **internal flash**. The next steps are a physical test of the regional SD reader and a USB installer. This atlas installation experiment used a host directory. The physical ride recorder writes its own files under `FIELDLOG`.

**Acceptance test for the European reader:** prepare one card, disable Wi-Fi, cross Switzerland into France or Germany including an overnight service, cold-boot from battery, and repeat with dates five years later. Verify the map, the source of each timetable comparison and the independent ride log. Then interrupt a physical update and boot the preceding complete edition. Record the largest block, peak PSRAM and the time to the first local lookup.

[gtfs]: https://gtfs.org/documentation/schedule/reference/
[types]: https://developers.google.com/transit/gtfs/reference/extended-route-types
