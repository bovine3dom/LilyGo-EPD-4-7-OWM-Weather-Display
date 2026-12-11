<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Switzerland and the Riviera by rail

The [H752-01 field firmware](../../../firmware/atlas_pro/README.md) carries this map and timetable in internal flash. Travel, browsing and train identification work offline. Drag the map to pan. Use two fingers to zoom or rotate. Tap the crosshair to follow the train again.

| Data on the badge | Bytes |
| --- | ---: |
| Swiss rail graph, names and 192 m relief | 600,825 |
| Swiss map extended along Chiasso–Milano–Genova–Ventimiglia–Nice (replaces the preceding map) | 788,194 |
| 22 field timetables, their rail paths and a station index (installed field edition) | 221,575 |
| Same timetables with complete Chiasso–Milano EuroCity calls (next image) | 221,756 |
| Zürich–Chur annual calendar and recurrent weekday profiles | 47,395 |
| Physical passenger station index for the next recorder image | 27,582 |

The extended map has **67,728 nodes, 70,709 edges and 5,995 labels**. The graph takes 326,438 bytes, names take 88,855 bytes and relief takes 372,869 bytes. A 32-byte header describes the three compressed blocks. The badge draws the hatching, track, names and instruments as the camera moves. The Zürich–Chur pilot also has baked map pages.

A separate [SD card experiment](../../../docs/station-card.md) holds 70.6 MiB of dated passenger timetables from the Alps to the Riviera. See the [station and service-date checks](station-lookup.json) for its coverage. The badge continues to use the flash tables listed above.

## Field timetable: 9–15 December 2026

| Journey | Sections in the field pack |
| --- | --- |
| Zürich → Basel → Bern → Olten → Luzern → Arth-Goldau | Bözberg, Heitersberg, Hauenstein, fast and local lines through the Mittelland, Sursee and Rigi |
| Voralpen and Ticino | Voralpen west and east, Zug, Gotthard north, mountain and base routes, Bellinzona–Chiasso and Locarno |
| Davos | Landquart–Klosters–Davos, Chur–Thusis–Filisur and Filisur–Davos |
| Arth-Goldau → Milano → Genova → Ventimiglia → Nice | Gotthard, Ticino, Milano, Giovi, Ponente and Côte d’Azur |

A **timetable section** is one stretch of track with its own list of train calls. For example, one list covers Bellinzona–Chiasso and the next covers Chiasso–Milano. The badge uses position and direction to open one list at a time. At a junction it can keep that list until the tracks separate. When the badge opens the next list, it searches for the train again. On a through train, the footer can briefly show several candidates. The trip clock, speed statistics and measured stops continue across the boundary. The rider can stay on the map. The rail map stays available after the field dates. The [annual and usual-weekday timetable](../../../docs/offline-card.md) covers the separate Zürich–Chur pilot.

**Sunday, 13 December:** the installed badge has all **14** through trains from Genova Piazza Principe to Ventimiglia in the source feed, and **33** Ventimiglia → Nice-Ville services for that service day. Six Intercity trains run from Milano Centrale through Genova Piazza Principe to Ventimiglia.

The installed Swiss timetable ends the southbound EuroCity calls at Como S. Giovanni. The next image uses the Italian EuroCity timetable between Chiasso and Milano Centrale in both directions. It keeps the Swiss regional trains and uses the same station IDs for both feeds. This adds 181 bytes and covers 12 EuroCity trains in each direction on Sunday.

**TILO regional trains:** both images include all 17 Sunday RE80 services from Chiasso to Milano Centrale in the Swiss feed. For 16 of them, the Bellinzona–Chiasso table has the same train number and Chiasso times for the run from Lugano. The two tables also include S10 calls on their respective stretches of track.

Sanremo has a long approach to its underground platforms. The GTFS station point is about 429 m from the rail stop. The host uses the [OSM rail halt](https://www.openstreetmap.org/node/4995455516) for the station position. It keeps the original GTFS ID, arrivals and departures. A firmware replay of IC 633 entered the tunnel two minutes late, held the marker at the predicted stop, and retained the train through five minutes of missing GPS. The recorder added the gap and recorded zero seconds of dwell.

## Build and check

The station recorder also uses [places.bin](../../../firmware/atlas_pro/places.bin). Its SHA-256 is `a5b5c517088c38b62494bd2e74bcabe64b46370a1b423a1bc2dea7c0d706c78f`. It uses passenger station coordinates from the same feeds and the Sanremo platform correction. The map and timetable inputs are [swiss.bin](../../../firmware/atlas_pro/swiss.bin), [travel.bin](../../../firmware/atlas_pro/travel.bin) and [year.bin](../../../firmware/atlas_pro/year.bin). SHA-256:

```text
fddb5c2e3c1c1ffef43007a5b8ef3f678ce85cb3b3de3d0820fab37e604c8f23  swiss.bin
b6c369e2d841ddc16796321bba03bb5c0ddd8b88f8b4e5033f58a051f4a253c4  travel.bin
414b278e58b28821f8001624a6cb0f38ac3d3fc09c0459d2c1c068b5fe7b7c5c  year.bin
```

For a firmware build, use the [portrait book and build instructions](../../../firmware/atlas_pro/README.md#build-and-installation). To rebuild the field data on a host:

1. Prepare the simplified [Swiss graph and relief](../../../tools/field_atlas/national.py), GeoNames country ZIPs for CH, IT and FR, and a rail extract for the southern corridor. The [PBF clipper](../../../tools/field_atlas/rail_box.cpp) keeps the node references of each complete rail way.
2. Run [field_map.py](../../../tools/ridebook/field_map.py) to extend the Swiss data. It writes the map and caches the same connected graph for timetable routing.
3. Supply the two Swiss feeds dated 9 December, the Trenitalia conversion and the SNCF feed. Run [field_services.py](../../../tools/ridebook/field_services.py) to select dated rail calls. Run [field_book.py](../../../tools/ridebook/field_book.py) to make the field paths and timetables.
4. Run [check_field_journey.py](../../../tests/check_field_journey.py) against those source calls. It checks every sequence, time, call flag and operating day. The corrected field edition has **68,588 section run/dates**. The check also compares the complete Chiasso–Milano EuroCity calls with the Italian feed in both directions. A through service can appear on several sections.
5. Run [test_field_trips.cpp](../../../tests/test_field_trips.cpp) with the compiled book and the two timetable blobs. This uses the device decoder, station geometry, matcher and tunnel predictor.
6. Run [field_places.py](../../../tools/ridebook/field_places.py) with the journey directory and the output path `firmware/atlas_pro/places.bin`. It reads `calls-*.json.gz`. Set `PYTHONPATH=tools/field_atlas` and use the map build environment. Run the [NMEA and Trip details replay](../../../tests/check_field_stops.py) with the compiled portrait book:
   ```sh
   sogotf --wait --cpu shared --threads 1 --approx-execution-time 9 -- sh -ec '
     export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
     python3 tests/check_field_stops.py'
   ```

## Sources and licences

- **© OpenStreetMap contributors**, [ODbL 1.0](https://www.openstreetmap.org/copyright). Swiss tracks and stations: [Geofabrik Swiss extract, 1 January 2026](https://download.geofabrik.de/europe/switzerland/switzerland-260101.osm.pbf). Southern tracks and stations: transport extract of the OSM planet, 23 February 2026. The derived rail database is available in the linked map and field path files under ODbL 1.0.
- **GeoNames**, [CH, IT and FR country data](https://download.geonames.org/export/dump/), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The map selects and projects names and summit heights.
- **Relief produced using Copernicus WorldDEM-90 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved.** The host samples the DEM and encodes four shade classes. [Copernicus DEM data and terms](https://dataspace.copernicus.eu/explore-data/data-collections/copernicus-contributing-missions/collections-description/COP-DEM). The [pilot credits](../zurich-chur/README.md#data-and-credits) also apply to its WorldDEM-30 pages.
- Swiss schedules: **opentransportdata.swiss**. [Editions and hashes](../../../tools/ridebook/README.md#reproduce-the-experiment) · [terms](https://opentransportdata.swiss/en/terms-of-use/).
- Italian schedules: **Trenitalia S.p.A. / CCISS MMTIS**, [Italian National Access Point](https://www.cciss.it/nap/mmtis/public/en/catalog/Dataset/1077621). GTFS conversion © 2026 **Clément Desouche**, [CC BY 4.0](https://github.com/deryclem/trenitalia-gtfs#license--attribution). Source version: 30 November 2026. ZIP SHA-256: `55710b61713087fe434b5c8cabbdceb383d57124e3284df89e3c15a0dfb6c698`.
- French schedules: **SNCF Voyageurs**, [Horaires SNCF](https://transport.data.gouv.fr/datasets/horaires-sncf), [ODbL 1.0](https://www.data.gouv.fr/datasets/horaires-sncf). Source version: 9 December 2026. ZIP SHA-256: `e31d2e2bc9148a6184d6a206534507c3822bffcfe38b5f1c3245a5b6b9444cca`. The field pack contains adapted schedules: projected stops, selected dates and compressed calls.
- [Clock-zone credits](../../../docs/world-clock.md) · [Spleen font licence](../../../fonts/Spleen.LICENSE). Open **Sources** on the badge to read credits on the display.
