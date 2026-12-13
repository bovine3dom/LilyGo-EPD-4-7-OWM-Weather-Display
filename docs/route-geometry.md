<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Follow a dated train between stations

[Europe edition 14](europe-badge.md) keeps up to 47 legs of a selected or unique planet train in PSRAM. The reader checks file identities, call times and point order. Each path can use up to 4,097 vertices. The window ends at a passenger stop. On a loop the reader compares the possible passage times for the same GPS position. It keeps the previous anchor when several passages remain likely. A second independent fork, missing data or the vertex limit can shorten the window. A later measured station call can load the next window.

## Fill gaps with the railway graph

A timetable gives the sequence of calls and their times. A shape gives the path between them. The publisher can supply either part separately. Several trains can also share the same two calls and take different branches.

The [host router](../tools/ridebook/rail_router.hpp) starts with the OSM node pairs from the local map. The October timetable build kept all 7,196,103 qualified publisher legs. It inferred another 10,609,106 legs. This gives geometry for **17,805,209 of 17,938,454 legs (99.26%)** in the dated planet file. The regional timetable supplements have separate identifiers. The route object uses 473,952,256 bytes. The [build record](../examples/field-atlas/europe/route-waypoints.json) includes counts and digests. The [route comparison](../examples/field-atlas/europe/route-alternatives.json) gives quality checks.

1. For each missing or rejected leg, look for rail nodes within 450 m of each platform. Keep nearby alternatives. Share results for the same incoming track, calls, stop types and speed classes.
2. Estimate a speed class from the distance between the sites and the scheduled running time. Search from all candidate starts to the candidate ends. Give extra cost to distant platforms, speed deficits, industrial tracks and crossovers. Prefer shorter paths when both lines support the service. Slow services also pay extra cost on high-speed lines.
3. At a junction, keep the incoming edge in the search state. Check the angle of the turn and the rail type. A connection requires a common OSM node. The same coordinates on two levels of a bridge keep separate node IDs.
4. Check distance, running time and the search limit. Keep the timetable when a search fails. The badge can use a later measured stop. The input quality flags stay on unresolved publisher legs.
5. Simplify the connected path at the original cumulative distances. The error limit is 8 m at the source nodes. Store each replacement as a two-call section. Split a longer publisher section at the repaired legs. Preserve the service ID, vehicle ID, absolute call index and original distances for each surviving section.

The [timetable refresh](planet-rail.md#replace-the-dated-layers-of-an-atlas) also checks [station sidings](../tools/ridebook/station_links.py).
Some railways use these tracks for a passenger stop and a reversal.
The router tries the usual graph first. If it cannot connect the calls, it can try a siding.
Both ends of each extra edge must be within 450 m of the same platform at an endpoint station.
The retry keeps the node, turn, direction, time and distance checks.
For example, the December extract marks a connection at Meiringen as a siding.
The Brünig approach and the Brienz departure share one stop node after this check.

The RGP1 header gives the table count at byte 6. The extension begins at byte `84 + 12 × table count`. Its `OSM1` block stores the first inferred shape index and the SHA-256 digests of the source curves, track layer and speed index. The file CRC covers these fields.

Edition 13 has seven tables. The last two tables add 14,602,240 bytes:

- Table 5 has an eight-byte range for each inferred shape. The two 32-bit values give the first row and row count in table 6.
- Each eight-byte row in table 6 has a 32-bit end distance in centimetres, a 16-bit speed in km/h, a cover byte and a zero byte. Cover 1 means surface. Cover 2 means tunnel. Speed zero means unknown. The positions come from the original directed OSM edges, before point reduction.

Of 186,764 inferred shapes, 182,960 include posted speed data and 54,698 include a tunnel. The longest list has 363 spans. [RouteProfile](../tools/ridebook/route_profile.hpp) joins consecutive equal limits and consecutive equal cover states. Each path has space for 1,024 spans of each type. The estimator uses each complete layer. Publisher shapes and earlier five-table files supply geometry with unknown track attributes.

### Join the two sides of a station

For calls A, B and C, the router searches backwards from C to B. It uses the cost of each possible exit at B when it selects the path from A. The next search starts at the same node with the actual incoming edge. A passenger stop also permits a reversal on this edge. A second long-distance path must support the same exit.

The check allows up to 900 m of extra track compared with the independent search. This distance covers the two platform search radii. If the join fails, the router can retain both legs with a break at B. The reader ends the current window at B. A later observation can start the next window. The check applies to consecutive inferred legs. Publisher curves keep their original coordinates.

In the full file, 9,082,062 inferred legs use a connected approach. Another 67,263 start a new window at a break. The extension stores `VIA1` at offset 112. In this version bit 31 of the terminal mark's second word identifies a new window. The low 31 bits identify the alternate path.

The [blind test](../examples/field-atlas/europe/route-waypoint-test.json) hid the publisher curves for 61,740 three-call examples. Both methods returned both legs for 59,357 examples. The comparison includes every break in those examples. The platform error uses the larger of the two distances to the publisher's point at B.

| Measure | Independent legs | With the next call |
| --- | ---: | ---: |
| Gaps between tracks at B | 23,075 | 414 |
| Gaps above 50 m | 6,693 | 190 |
| Median platform error | 12.7 m | 10.5 m |
| Platform error above 100 m | 3,044 | 1,895 |
| Both paths within 100 m of publisher curves at all samples | 57,485 | 57,574 |
| At least one sample over 1 km away | 521 | 517 |

### Keep two possible routes

For an inferred path of at least 50 km, the router searches again. It adds 40% of the distance inside the first corridor to the search cost. The corridor includes each occupied 400 m cell and its eight neighbours. A further search can remove the speed penalty. A second path must meet these conditions:

- At least 3 km of continuous track and 3% of the full length lie outside the first corridor.
- The longer path measures at most 1.35 times the shorter path.
- Both paths fit the running time for this service. The check uses the sum of travel times at the posted speeds. An estimated speed fills each gap in the speed data. The allowance for speed errors and clock rounding is 12% plus 45 seconds. The distance limit is 110 m per second plus 300 m.

The router found distinct paths for 4,379 of 15,254 long search requests. The timing check kept both paths for **56,370 timetable legs**.

The header stores `ALT1` at offset 104 in the extension and the shorter-path probability in units of 0.0001 at offset 108. A two-call inferred section stores the second shape index plus one in the last four bytes of its terminal mark. Zero identifies one path. Equal lengths give equal initial probabilities.

Each new GPS epoch compares lateral errors on both paths. The first 40 m on each side cover map errors and parallel tracks. A heavy-tailed likelihood and a time weight reduce the effect of spikes and closely spaced samples. A shared track keeps the previous odds. Receiver reports also change the odds. Each report contributes its marginal likelihood once per path.

The flash and SD readers give [RailFusion](rail-fusion.md) the same type of dated run. The first usable position can start a forecast. Each path has its own distance coordinate. The ribbon shows the weighted motion and station cells on each path. The marker uses the median on the most probable path. That path supplies the speed, next stop and delay. During a GPS gap, the train can brake, wait for departure and accelerate across several calls. Only measurements enter the station log.

### Blind corridor check

The [replay](../tools/ridebook/route_holdout.py) removed the shape for the first qualified example of each of 62,959 directed station pairs. The router received the two calls, the platform locations, the timetable and the rail graph. It returned 61,252 routes. The check sampled both lines by distance. Each interior sample used the nearest segment on the other line. A leg had 9 to 99 samples per direction.

| Publisher distance | Routed pairs | All samples within 100 m | At least one sample over 1 km away |
| --- | ---: | ---: | ---: |
| Below 10 km | 50,352 | 49,684 | 65 |
| 10 to 100 km | 10,611 | 10,167 | 235 |
| Above 100 km | 289 | 202 | 54 |
| Total | 61,252 | 60,053 | 354 |

Of 191 cases with two paths, 38 had a first path with a sample over 1 km away and a second path with every sample within 450 m. In 48 cases both paths had a sample over 1 km away.

For the initial weights, the test combined both directions of each station pair. It fit a single weight on 103 pairs and checked it on 27 other pairs. The loss is half the energy distance between the mixture and the publisher curve. Each path supplies 64 points at equal distance intervals. Lower values show better agreement.

| Shorter path weight | Test loss (m) |
| --- | ---: |
| Original router choice | 862.2 |
| 60% | 1,156.2 |
| 100% | 700.0 |
| 84.58% from training | 680.6 |

Removing one training pair at a time gave weights from 83.72% to 87.63%. The check measures agreement with the publisher. A train can use a different line. Long gaps between calls leave more possible routes. Keep GPS evidence and intermediate points from the source for further checks.

The reader replay tested a 491.1 km high-speed path from Paris to London and an 866.2 km path from Marseille to Paris. It also checked St Pancras to Farringdon and Waterloo to Woking. Each test injected a five-minute delay into two simulated measurements on the inferred path. The reader recovered five minutes on all four paths. This test checks the reader and clock arithmetic. The blind check above measures route agreement.

### Build the railway fallback

Use the [local card source](europe-badge.md) for edition 9. Use the railway spool and filtered PBF from the [map build](europe-rail-map.md). The host needs Python 3.11, pyosmium, NumPy and a C++17 compiler. Use a new target directory on the same filesystem as the input. The builder links all unchanged objects.

```sh
D=$HOME/.cache/lily-field-atlas
export PY=$D/venv/bin/python W=$D/europe-ride E=$D/europe-rail-map/europe-geofabrik-261209
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=$HOME/.cache/ccache
sogotf --wait --cpu shared --threads 1 --memory-mib 600 --approx-execution-time 95 -- sh -ec '
  export OSMIUM_POOL_THREADS="$SOGOTF_THREADS"
  "$PY" tools/ridebook/route_speeds.py "$E/spool" "$E/rail.osm.pbf" "$W/rail.rsp"
  g++ -O3 -std=c++17 -Wall -Wextra -Werror tools/ridebook/route_fill.cpp -o "$W/fill"'
sogotf --wait --cpu shared --threads 1 --memory-mib 2400 --approx-execution-time 600 -- \
  "$PY" tools/ridebook/route_fill.py "$W/edition9-ready" "$E/spool" "$W/rail.rsp" "$W/fill" \
  "$W/rebuilt-13" --generation 9 --output-generation 13 --short-prior .8458
sogotf --wait --cpu shared --threads 1 --memory-mib 2400 --approx-execution-time 450 -- \
  "$PY" tools/ridebook/route_holdout.py "$W/edition9-ready" "$E/spool" "$W/rail.rsp" "$W/fill" --every 1 --waypoints
```

The builder writes the per-pair audit next to the new directory. Keep that file on the build host. The manifest, installer and checksums are inside the directory. Use source generation 13 for the [card installation](europe-badge.md#install-after-the-unmetered-transfer).

## Publisher geometry in edition 9

The European timetable and its original route curves fit in **919,216,128 bytes (876.6 MiB)**. Both files work offline. The curve file adds **167.5 MiB** to the [station timetable](planet-rail.md#european-station-file). Track layout, hills, hiking trails and place labels have separate budgets. The field badge still uses the maps and timetables in its internal flash. These results come from host replays and an ESP32-S3 cross-compile.

## How much of the timetable has a path?

A leg goes from one scheduled call to the next. It can start or end at a passing point. Count each leg of each stored run once, independent of how many dates that train operates.

| European edition | Legs |
| --- | ---: |
| Curve passes the platform and point-spacing checks | 7,196,103 |
| Platform more than 450 m from the curve | 836,328 |
| Gap of more than 1,500 m between source points | 1,443,510 |
| Both distance checks fail | 255,337 |
| Source gives a shape without stop distances | 17,322 |
| Source gives no shape | 8,189,854 |
| **Total** | **17,938,454** |

The curves qualify for **40.1%** of these legs. The station timetable covers the other legs too. An eligible curve describes the route in the source. It can still follow the wrong branch or miss an engineering diversion. GPS measurements give the badge a way to check it.

The [build record](../examples/field-atlas/europe/route-geometry.json) gives the edition, counts and file hashes. The shaped worldwide rail cut used 7.67 GB on the host. The encoder reduced 91,224,714 source points to 19,580,350 vertices across 77,725 curves. The European card uses 45,635 of these curves. Many services share the same 61,642 calling patterns.

## Read the two files

1. Use the [station reader](station-card.md) to identify a dated run and a call from the recorded ride. Keep the candidate set when more than one train fits.
2. Open the route file with the same planet edition and the SHA-256 of the mounted station object. Pass the selected run and its call index to [`RouteCard::leg`](../tools/ridebook/route_card.hpp). The reader resolves the original section and verifies its calendar and call range. This also works across a change of public train number. A terminal call has no onward leg.
3. Use `retain` to copy the chords into a bounded buffer. Use `profile` to read the speed and tunnel spans. Each leg starts at its first call. For a chord on a longer publisher shape, add `startCm()` to the distance on the leg before interpolation.
4. For a fresh GPS measurement, give `locateFix` the measured coordinates, error radius and a plausible distance range along the leg. Use the last measured progress and elapsed time to choose the range. The reader checks up to 128 curve segments from storage or the full retained leg in RAM. It reports competing track occurrences, a fix outside the radius, a fix at an artificial search boundary, or an over-wide search. Use a new measurement or more ride history to resolve these cases.
5. Give the projected measurements to the ride session with their original UTC and device ticks. Use `RailFusion::query` to get the forecast and probability cells for the same frame. Use `ahead` for the camera. The [host geometry probe](../tools/ridebook/route_probe.cpp) labels distance fractions in service seconds for file checks.
6. On card removal, call `remove()`. A new mount requires a fresh leg lookup. A page read or checksum failure suspends that route lookup. Station times remain available when only route geometry is missing.

The route file uses 4 KiB pages with a header-seeded CRC. It stores source distances, coordinates, shared patterns and a quality flag per leg. The edition 9 ESP32-S3 build uses **4,256 bytes** for the route reader, cursor, position and fix result. Including the station reader, ride history, candidate search and their output buffers gives **59,852 bytes** of working state. These sizes exclude the filesystem, stack, screen and rest of the firmware. The [replay record](../examples/field-atlas/europe/route-replay.json) includes page reads. Physical card latency and power consumption need a device test.

## Why source distance matters

A rail curve can double back, cross itself or meet the same platform twice. The distance along the curve identifies each passage. The encoder checks the error **at the original distance along the curve**. Its 129-point window bounds encoder memory. It retains a vertex when the straight interpolation at that distance would exceed 8 m on the quantized source. It also retains the largest original point spacing on each resulting segment. A sparse publisher line stays sparse in the quality check.

The [GTFS Schedule reference](https://gtfs.org/documentation/schedule/reference/#shapestxt) defines the distance fields. This tool uses the Nigiri fork's shaped export: metres on each section, a common distance scale for stops and vertices, ordered numeric vehicle sections, and UTC service days. See `docs/gtfs-export.md` in the exporter checkout. The anchors use the **source platform** of each call. A station parent can cover several distant platforms.

## What happens at a tunnel on the Riviera?

The [source replay](../tests/check_route_region.py) tested 333 dated run/call selections against the original planet. These included 84 terminal calls. On 148 eligible legs it compared 1,184 returned positions with the original curves. The largest position difference was **7.584 m**. This test measures how closely the encoded curve follows the source.

* **Imperia → Sanremo → Bordighera:** IC 633's source contains point gaps of 5.79 and 6.02 km. Both legs stay uncertain in the European curve file. The field map supplies a connected OSM rail path through Sanremo. The dated train number, departure and arrival match on both legs. Sanremo's published entrance is about 430 m from this rail path.
* **Ventimiglia → Nice-Ville:** the sampled French service 86006 has no planet curve on its first and last legs here. All **11 consecutive legs** match the field service **C3 86006**. They form one **33.3 km** path through Menton and Monaco. The match ends at Nice-Ville, where the stored field path ends.
* **Chiasso → Como S. Giovanni:** the S10 25117 source has a 1.74 km gap. The directed field path between the dated calls covers 3.99 km. Both planet platforms lie within 43 m of that path.

The [field comparison](../tools/ridebook/field_alignment.py) uses a second dated timetable tied to the field railway. It requires the public number, compatible line names, exact UTC departure and arrival, two consecutive passenger calls in order, and both platform positions within 450 m of the directed field path. It checks all field paths. On 13 December it found 18,863 unique leg alignments on 3,606 runs in the Alps–Riviera extract. Another 4,621 legs fit multiple field paths and stayed ambiguous. These counts apply to that service date and that field book. A match supplies a candidate path for dead reckoning. It does not confirm the train's position or a stop. The field comparison runs on the host; the European card reader has yet to select this fallback on the badge.

## Build and replay

First build the [dated station file](planet-rail.md#build-and-check) and set `D`, `PLANET` and `EDITION` as shown there. Use new directories for the shaped subset, catalogue and anchors. Use a C++17 host compiler with floating-point `from_chars` support. The original source tables and all temporary catalogue files stay on the host.

```sh
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
sogotf --wait --cpu shared --threads 1 --memory-mib 256 --approx-execution-time 420 -- \
  python3 tools/ridebook/planet_rail.py "$PLANET" "$D/world-shapes" --edition "$EDITION" --shapes
sogotf --wait --cpu shared --threads 1 --memory-mib 350 --approx-execution-time 5 -- sh -ec '
  g++ -O2 -std=c++17 tools/ridebook/route_curves.cpp -o "$D/route_curves"
  g++ -O2 -std=c++17 tools/ridebook/route_probe.cpp -o "$D/route_probe"'
sogotf --wait --cpu shared --threads 1 --memory-mib 200 --approx-execution-time 50 -- \
  python3 tools/ridebook/route_catalog.py "$D/world-shapes" "$D/curves-8m" "$D/route_curves"
sogotf --wait --cpu shared --threads 1 --memory-mib 180 --approx-execution-time 50 -- \
  python3 tools/ridebook/route_anchors.py "$D/world-shapes" "$D/europe.rns2" "$D/eu-anchors"
sogotf --wait --cpu shared --threads 1 --memory-mib 200 --approx-execution-time 25 -- sh -ec '
  python3 tools/ridebook/route_pack.py "$D/world-shapes" "$D/curves-8m" "$D/eu-anchors" \
    "$D/europe.rgp" > "$D/europe-curves.json"'
```

For a local installation test, create an ordinary directory and run the [card installer](offline-card.md#optional-physical-updates). Install the corresponding station and route files in the same edition. An existing card can keep both its field map and its field timetable. The verified host directory with these two European objects and five companion layers holds **920,301,237 bytes** of layer data.

```sh
mkdir -p "$D/card-sandbox"
python3 tools/field_atlas/card.py install "$D/card-sandbox" \
  europe-stations="$D/europe.rns2" europe-routes="$D/europe.rgp"
python3 tools/field_atlas/card.py verify "$D/card-sandbox"
```

For the independent replay, use the original unpacked planet, the [station oracle](../tests/check_planet_stations.py) output and the Alps–Riviera extract. The example uses the three Sunday vehicle IDs for this source edition. A new planet edition can assign different IDs.

```sh
export ORIGINAL_DIR ALPS_REGION
sogotf --wait --cpu shared --threads 1 --memory-mib 600 --approx-execution-time 120 -- sh -ec '
  python3 tests/check_route_region.py "$ORIGINAL_DIR" "$D/europe.rns2" "$D/europe.rgp" \
    "$D/europe-curves.json" "$D/oracle.json" "$ALPS_REGION" firmware/atlas_pro/travel.bin \
    "$D/route_probe" > "$D/curve-replay.json"
  python3 tools/ridebook/field_alignment.py "$ALPS_REGION" firmware/atlas_pro/travel.bin \
    2026-12-13 --vehicle 25600351 --vehicle 16775705 --vehicle 5075070 > "$D/field-alignment.json"
  python3 tests/check_route_field.py "$D/curve-replay.json" "$D/field-alignment.json"'
```
