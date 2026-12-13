<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Follow a dated train between stations

[Europe edition 8](europe-badge.md) retains a complete eligible leg in PSRAM for a selected or unique planet train. The reader checks the file identities and point order. It retains up to 1,024 segments, with the original distances on both boundary segments. The search covers the full retained leg. It requires two consistent fixes, a unique projection and at least 120 m from each platform. The delay uses the scheduled departure and arrival of consecutive calls. An ambiguous position returns the display to the stop comparison. The field rail tracker retains control of the marker.

The European timetable and its route curves fit in **919,216,128 bytes (876.6 MiB)**. Both files work offline. The curve file adds **167.5 MiB** to the [station timetable](planet-rail.md#european-station-file). Track layout, hills, hiking trails and place labels have separate budgets. The field badge still uses the maps and timetables in its internal flash. These results come from host replays and an ESP32-S3 cross-compile.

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
3. For an eligible leg, `position` takes the distance travelled from the first call in centimetres. It returns a position on the directed curve in millionths of a degree. Use measured motion and elapsed time to advance a predicted marker during a signal gap. Limit the prediction to the known leg. The cursor reuses its two surrounding vertices; an update inside that span needs zero further card reads.
4. For a fresh GPS measurement, give `locateFix` the measured coordinates, error radius and a plausible distance range along the leg. Use the last measured progress and elapsed time to choose the range. The reader checks up to 128 curve segments. It reports competing track occurrences, a fix outside the radius, a fix at an artificial search boundary, or an over-wide search. Use a new measurement or more ride history to resolve these cases.
5. For measured progress, `referencePassageUtc` interpolates from the scheduled departure to the next arrival. Subtract that reference from the measured UTC time to estimate delay between calls. This reference assumes constant progress per second. Signal checks, acceleration and braking can change the running profile. Keep the last measured delay during a GPS gap. A prediction can move the marker; station arrivals and dwell still come from observations.
6. On card removal, call `remove()`. A new mount requires a fresh leg lookup. A page read or checksum failure suspends that route lookup. Station times remain available when only route geometry is missing.

The route file uses 4 KiB pages with a header-seeded CRC. It stores source distances, coordinates, shared patterns and a quality flag per leg. The ESP32-S3 build uses **4,256 bytes** for the route reader, cursor, position and fix result. Including the station reader, ride history, candidate search and their output buffers gives **59,852 bytes** of working state. These sizes exclude the filesystem, stack, screen and rest of the firmware. The [replay record](../examples/field-atlas/europe/route-replay.json) includes page reads. Physical card latency and power consumption need a device test.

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
