<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Switzerland and the Riviera by rail

The [H752-01 field firmware](../../../firmware/atlas_pro/README.md) keeps the map and timetables in internal flash. **The rail map covers Switzerland. Train identification and delay estimates use the routes and dates in the [field timetable](#field-timetable-915-december-2026) and the separate Zürich–Chur annual timetable.** The badge works offline. Drag the map to pan. Use two fingers to zoom or rotate. Tap the crosshair to follow the train again.

| Data on the badge | Bytes |
| --- | ---: |
| Swiss rail graph, names and 192 m relief (earlier Swiss-only edition) | 600,825 |
| Swiss and Riviera map with all selected hill and mountain names | 880,810 |
| Swiss and Riviera river lines, gesture coast and fallback scenery | 151,444 |
| Swiss and Riviera water polygons, islands and name anchors | 208,794 |
| Elevation tiles in the application | 2,399,827 |
| Fine elevation tiles in the data partition | 3,538,885 |
| 735 close-view shade tiles, 32 m cells | 277,997 |
| Walensee GPS observations (compressed, including directory entry) | 11,240 |
| 25 field timetables and rail paths, including Brünig and Thunersee | 252,087 |
| Directional speed limits for the 25 field lines and Zürich–Chur | 3,497 |
| Connected platform tracks for 194 station cross-sections | 6,802 |
| Zürich–Chur annual calendar and recurrent weekday profiles | 47,395 |
| Full service names and terminal times for the picker (compressed, including directory entry) | 20,812 |
| Physical passenger station index (compressed, including directory entry) | 17,540 |
| Swiss railway height profiles | 2,666 |

The [speed sheet](../../../firmware/atlas_pro/speeds.bin) contains 720 intervals. The [station file](../../../firmware/atlas_pro/tracks.bin) contains 828 [platform track candidates](../../../docs/rail-fusion.md#distinguish-platform-tracks). Both files use data from © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL 1.0. See the [build steps and checks](../../../docs/rail-fusion.md#use-the-line-speed).

The shared map has **67,728 rail nodes, 70,709 edges and 12,357 place, station and summit labels**. The graph takes 326,438 bytes, names take 181,471 bytes and the broad shade layer takes 372,869 bytes.

### Explore the scenery

Select **Main menu → GPS replay**. The switch returns you to the last map. The trace starts on the approach to Murg and ends at Sargans. Open **Terrain map** for the valley, **Zoom map** for the station, or **Trip details** to watch the badge measure a stop. The same renderer, gestures and train matcher serve the live receiver and the replay. Select **GPS replay** again to restore the live ride. The real clock keeps running. Replay saves use RAM. The trace starts again at the end.

The [same-camera comparison](unified-walensee.png) shows the original Walensee reference beside the device renderer. Both use the same centre, angle and 40 m/pixel scale. The project keeps the original pages as host references. The device stores geographical features once and projects them for each view. A drag reuses the visible ink. Lift your fingers to fill the detail and place upright names. The marker uses the finished map between pans.

The map places passenger stops on the selected or most likely train first, starting with the next stop. The [IR26 example at Airolo](ir26-priority.png) shows the space around the marker and the clear background behind the stop name. Other towns and stations use the remaining slots. Named lakes use a point on the visible water. Named hills and mountains fill open spaces in order of published height. A hollow triangle marks each accepted summit. Zoom in to separate close summits. The map contains **7,767 summit records**, including 515 below 1,200 m and 164 with an unknown height.

The Swiss water layer contains lake and island rings for lakes of 0.05 km² and larger. Sparse dashes mark the water; islands keep their land ink. Named rivers follow the channel centre. The [Riviera layer](riviera-water.json) adds the Ligurian coast past Genova, Sanremo, Ventimiglia, Monaco and Nice, islands, inland lakes and 26 named rivers near the railway. Its 7,484 shore vertices also define the sea fill. A coarse line keeps the coast visible during a gesture. Both files together add 42,104 bytes to the Swiss water data. Inputs: © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL 1.0; [Geofabrik](https://download.geofabrik.de/) extracts for Nord-Ovest Italy, Provence-Alpes-Côte d’Azur and Monaco, 9 December 2026.

Terrain has contours **every 200 m in elevation** at scales from 10 to 85 m/pixel. The renderer calculates the contours from heights in the visible tiles. A tile spans 12.288 km. The application stores **904** tiles, mostly on a 192 m grid. The separate flash data partition adds **446** tiles on a **96 m** grid. These include the Walensee, Gotthard, Davos, Ticino, Milano, Genova, Ventimiglia and Nice. See the [tile counts, sample spacing, DEM inputs and checksums](unified-terrain.json). For a missing or damaged detail tile, the renderer uses the coarser tile. The core map, timetable and GPS replay work with an empty data partition. At close zoom a separate layer supplies 32 m shade cells along selected railways.

The map shows the train's altitude in metres beside the clock. A fresh 3D GPS solution supplies the main reading anywhere. The receiver reports [height above mean sea level in GGA](https://receiverhelp.trimble.com/alloy-gnss/en-us/NMEA-0183messages_GGA.html). The badge checks solution dimension, vertical dilution and three distinct receiver epochs. It blends a compatible rail height with the filtered GPS height and rounds to 5 m. A rail-only estimate has a tilde, such as **~1150m**. The field stays empty when both sources are unavailable.

The [height pack](rail-heights.json) stores 650 points, each with a distance index and a height. The [builder](../../../tools/ridebook/rail_heights.py) checks each 128 m sample against a 3D track axis within 18 m, with compatible bearing and tunnel tags. It splits a profile at an unsupported sample and at overlapping tracks with different heights. Long tunnels need a checked vertical profile. The Gotthard summit tunnel uses the two portal heights and the published crest. The base tunnel has a gap. Sea-level GPS height works outside the covered rail profiles. The terrain raster remains a map layer.

To rebuild, extract `*TLM_EISENBAHN.shp` and `*TLM_EISENBAHN.dbf` from the [2026-02 LV95/LN02 Shapefile ZIP](https://data.geo.admin.ch/ch.swisstopo.swisstlm3d/swisstlm3d_2026-02/swisstlm3d_2026-02_2056_5728.shp.zip). Run `tools/ridebook/rail_heights.py` with `travel.bin swiss.bin RAIL.shp RAIL.dbf heights.bin` in the field build environment. The builder checks both source hashes. The device checks the journey edition and the profile checksum.

A separate [SD card experiment](../../../docs/station-card.md) holds 70.6 MiB of dated passenger timetables from the Alps to the Riviera. See the [station and service-date checks](station-lookup.json) for its coverage. The badge continues to use the flash tables listed above.

## Field timetable: 9–15 December 2026

| Journey | Sections in the field pack |
| --- | --- |
| Zürich → Basel → Bern → Olten → Luzern → Arth-Goldau | Bözberg, Heitersberg, Hauenstein, fast and local lines through the Mittelland, Sursee and Rigi |
| Voralpen and Ticino | Voralpen west and east, Zug, Gotthard north, mountain and base routes, Bellinzona–Chiasso and Locarno |
| Davos | Landquart–Klosters–Davos, Chur–Thusis–Filisur and Filisur–Davos |
| Engelberg | Luzern–Stans–Grafenort–Engelberg (metre gauge) |
| Brünig | Luzern–Sarnen–Brünig-Hasliberg–Meiringen–Brienz–Interlaken Ost (metre gauge) |
| Arth-Goldau → Milano → Genova → Ventimiglia → Nice | Gotthard, Ticino, Milano, Giovi, Ponente and Côte d’Azur |

A **timetable section** is one stretch of track with its own list of train calls. For example, one list covers Bellinzona–Chiasso and the next covers Chiasso–Milano. The badge uses position and direction to open one list at a time. At a junction it can keep that list until the tracks separate. When the badge opens the next list, it searches for the train again. On a through train, the footer can briefly show several candidates. The trip clock, speed statistics and measured stops continue across the boundary. The rider can stay on the map. The rail map stays available after the field dates. The [annual and usual-weekday timetable](../../../docs/offline-card.md) covers the separate Zürich–Chur pilot.

**Saturday, 12 December:** the Brünig build includes all **13 Luzern → Interlaken Ost** and **14 return** trains. The Swiss feed lists the 15:06 express as **LIX 2930**. At Meiringen it arrives at 16:16, reverses direction and departs at 16:22. The build also has all **19 Luzern → Engelberg** and **19 Engelberg → Luzern** trains in the Swiss feed. The check also finds all 54 Arth-Goldau → Luzern and 53 Luzern → Arth-Goldau train times for that day. It compares every intermediate call, arrival, departure and boarding restriction. The earlier 22-section image has the railway on the map. The 23-section image adds the train times.

**Sunday, 13 December:** both builds have all **14** through trains from Genova Piazza Principe to Ventimiglia in the source feed, and **33** Ventimiglia → Nice-Ville services for that service day. Six Intercity trains run from Milano Centrale through Genova Piazza Principe to Ventimiglia.

Open **Matching trains** to see each train's origin, initial departure, destination and final arrival. Compare the [Gotthard](picker-ir26.png) and [Ponente](picker-ponente.png) examples. Each uses one simulated fix two minutes late and the published timetable. On the Gotthard, all nine sections of IR26 2319 show Basel SBB 10:04 and Locarno 14:27. Two Milano records for EC 150 list multiple destinations after Chiasso. The picker gives the shared origin and labels the mapped endpoint for those records. The badge loads this index the first time you open the picker.

The original Swiss timetable ends the southbound EuroCity calls at Como S. Giovanni. The field firmware now uses the Italian EuroCity timetable between Chiasso and Milano Centrale in both directions. It keeps the Swiss regional trains and uses the same station IDs for both feeds. This adds 181 bytes and covers 12 EuroCity trains in each direction on Sunday.

**TILO regional trains:** both images include all 17 Sunday RE80 services from Chiasso to Milano Centrale in the Swiss feed. For 16 of them, the Bellinzona–Chiasso table has the same train number and Chiasso times for the run from Lugano. The two tables also include S10 calls on their respective stretches of track.

Sanremo has a long approach to its underground platforms. The GTFS station point is about 429 m from the rail stop. The host uses the [OSM rail halt](https://www.openstreetmap.org/node/4995455516) for the station position. It keeps the original GTFS ID, arrivals and departures. A firmware replay of IC 633 entered the tunnel two minutes late, held the marker at the predicted stop, and retained the train through five minutes of missing GPS. The recorder added the gap and recorded zero seconds of dwell.

## Build and check

The station recorder also uses [places.bin](../../../firmware/atlas_pro/places.bin). Its SHA-256 is `a5b5c517088c38b62494bd2e74bcabe64b46370a1b423a1bc2dea7c0d706c78f`. It uses passenger station coordinates from the same feeds and the Sanremo platform correction. The map and timetable inputs are [swiss.bin](../../../firmware/atlas_pro/swiss.bin), [travel.bin](../../../firmware/atlas_pro/travel.bin) and [year.bin](../../../firmware/atlas_pro/year.bin). SHA-256:

```text
9e77b29655f39d4ee3030964ce20cca8af96313f84452c668af219c2868b4378  swiss.bin
1c309724f00360ead8be6ce7321d622a5dd20a057ac9d24bba4c2dd5fe7435db  scenic.bin
b1c9f1bf75795b37f869af43312b1c25757a3b07b7f4c237f63e6fca4122b106  lakes.bin
2b363fe23d9db4ce02557f1702b08461ddac858d3ebe8183ec9b73b852f07efb  travel.bin
414b278e58b28821f8001624a6cb0f38ac3d3fc09c0459d2c1c068b5fe7b7c5c  year.bin
8bf2192d1b7b61be036a0ded38d9acf7586846ac8392741b8d39b2b205ca7da9  endpoints.bin
```

For a firmware build, use the [route data and build instructions](../../../firmware/atlas_pro/README.md#build-and-installation). To rebuild the field data on a host:

1. Prepare the simplified [Swiss graph and relief](../../../tools/field_atlas/national.py), GeoNames country ZIPs for CH, IT and FR, and a rail extract for the southern corridor. The [PBF clipper](../../../tools/field_atlas/rail_box.cpp) keeps the node references of each complete rail way.
2. Run [field_map.py](../../../tools/ridebook/field_map.py) to extend the Swiss data. It writes the map and caches the same connected graph for timetable routing.
3. Supply the two Swiss feeds dated 9 December, the Trenitalia conversion and the SNCF feed. Run [field_services.py](../../../tools/ridebook/field_services.py) to select dated rail calls. Run [field_book.py](../../../tools/ridebook/field_book.py) to make the field paths and timetables.
4. Run [check_field_journey.py](../../../tests/check_field_journey.py) against those source calls. It checks every sequence, time, call flag and operating day. Rebuild the [boarding directory](../../../docs/offline-rides.md#choose-a-train-before-the-first-fix) with the new timetable. The Brünig edition has **72,104** combinations of a train, section and service date. The check also compares the Luzern–Engelberg calls for Saturday and the Chiasso–Milano EuroCity calls in both directions. A through service can appear on several sections.
5. Run [test_field_trips.cpp](../../../tests/test_field_trips.cpp) with the compiled book and the two timetable blobs. This uses the device decoder, station geometry, matcher and tunnel predictor.
6. Run [field_places.py](../../../tools/ridebook/field_places.py) with the journey directory and the output path `firmware/atlas_pro/places.bin`. It reads `calls-*.json.gz`. Set `PYTHONPATH=tools/field_atlas` and use the map build environment. Run the [NMEA and Trip details replay](../../../tests/check_field_stops.py) with the compiled portrait book:
   ```sh
   sogotf --wait --cpu shared --threads 1 --approx-execution-time 9 -- sh -ec '
     export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
     python3 tests/check_field_stops.py'
   ```

### Build the water and contour lines

Use the existing field build environment, osmium-tool and ContourPy 1.3.3. Set `D` to the input cache, `P` to the environment's Python, and `OUT` to a working directory. Use the Swiss source named below. Keep all referenced nodes and relation members in the filter output.

```sh
export D P OUT
sogotf --wait --cpu shared --threads 2 --approx-execution-time 35 -- env OSMIUM_POOL_THREADS=1 \
  osmium tags-filter "$D/switzerland-260101.osm.pbf" wr/natural=water wr/water=lake,reservoir,river \
  wr/waterway=riverbank w/waterway=river -o "$OUT/swiss-water.osm.pbf"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 17 -- sh -ec '
  export OSMIUM_POOL_THREADS=1 OPENBLAS_NUM_THREADS=1
  "$P" tools/field_atlas/field_water.py "$OUT/swiss-water.osm.pbf" "$OUT/water.bin"
  "$P" tools/field_atlas/field_contours.py "$D/national/dem90" "$OUT/water.bin" "$OUT/scenic.bin"'
```

Build the geographical tile packs and the receiver trace with the same environment:

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 75 -- sh -ec '
  export OPENBLAS_NUM_THREADS=1 OSMIUM_POOL_THREADS=1
  "$P" tools/field_atlas/elevation_pack.py "$D" "$OUT"
  "$P" tools/field_atlas/close_relief.py "$D" examples/field-atlas/zurich-chur/trip.atlas firmware/atlas_pro/travel.bin "$OUT/close.bin"
  "$P" tools/field_atlas/lake_shapes.py "$OUT/swiss-water.osm.pbf" "$OUT/lakes.bin"
  "$P" tools/field_atlas/make_gps_replay.py examples/field-atlas/zurich-chur/trip.atlas "$D/schedule/2026/corridor.zip" "$OUT/replay.bin"'
```

Add the Riviera water to the Swiss files in `$OUT`. The [manifest](riviera-water.json) gives the input and output checksums. `$OUT/riviera` receives both device files. The [before and after views](riviera-coast.png) use the same camera at each station.

```sh
bash tools/field_atlas/fetch_riviera_water.sh "$D/riviera"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 35 -- env OSMIUM_POOL_THREADS=1 OPENBLAS_NUM_THREADS=1 \
  "$P" tools/field_atlas/riviera_water.py "$D/riviera/hydro.osm.pbf" firmware/atlas_pro/travel.bin "$OUT" "$OUT/riviera"
```

Run `tests/check_unified_map.py --preview-dir examples/field-atlas/switzerland` in the field build environment to check the GPS trace, terrain fallback, text bounds, touch and flash guards, and to update the same-camera comparison.

The [field codec trial](../../../docs/field-codecs.md) compares five encodings of the installed map, including the fine terrain partition. It preserves independent tile access. The earlier [two-codec comparison](unified-codecs.json) used the previous map edition. The field image uses DEFLATE and the ESP32-S3 ROM decoder.

The [line data](../../../firmware/atlas_pro/scenic.bin) stores short runs of coordinate differences on a four-metre grid. Each run has its own bounds and type. The renderer reads the runs that touch the visible map. `tests/test_scenic_data.py` checks the coordinates and the summit order. `tests/test_swiss_map.cpp` checks the renderer, labels, icons, controls and scrolling at several bearings and scales.

## Sources and licences

- **© OpenStreetMap contributors**, [ODbL 1.0](https://www.openstreetmap.org/copyright). Swiss tracks, stations, lakes and rivers: [Geofabrik Swiss extract, 1 January 2026](https://download.geofabrik.de/europe/switzerland/switzerland-260101.osm.pbf). Southern tracks and stations: transport extract of the OSM planet, 23 February 2026. The derived rail and water databases are available in the linked map, line and field path files under ODbL 1.0.
- **GeoNames**, [CH, IT and FR country data](https://download.geonames.org/export/dump/), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The map selects and projects names and summit heights.
- **Relief produced using Copernicus WorldDEM-90 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved.** The host samples the DEM for shade and for geographical elevation tiles. [Copernicus DEM data and terms](https://dataspace.copernicus.eu/explore-data/data-collections/copernicus-contributing-missions/collections-description/COP-DEM). The [WorldDEM-30 source and credit](../zurich-chur/README.md#data-and-credits) also apply to the central Swiss elevation tiles and the 32 m shade layer.
- Swiss rail axes: **© swisstopo, swissTLM3D** ([Railway metadata](https://www.geocat.ch/geonetwork/srv/api/records/b93d607a-9024-41c6-81c3-cbd311d00a44?language=eng), [terms of use](https://www.swisstopo.admin.ch/en/terms-of-use-free-geodata-and-geoservices)). Track heights selected, projected and simplified. Summit tunnel reference: [Structurae, Gotthardtunnel](https://structurae.net/de/bauwerke/gotthardtunnel), 1980 portal and crest heights.
- Swiss schedules: **opentransportdata.swiss**. [Editions and hashes](../../../tools/ridebook/README.md#reproduce-the-experiment) · [terms](https://opentransportdata.swiss/en/terms-of-use/).
- Italian schedules: **Trenitalia S.p.A. / CCISS MMTIS**, [Italian National Access Point](https://www.cciss.it/nap/mmtis/public/en/catalog/Dataset/1077621). GTFS conversion © 2026 **Clément Desouche**, [CC BY 4.0](https://github.com/deryclem/trenitalia-gtfs#license--attribution). Source version: 30 November 2026. ZIP SHA-256: `55710b61713087fe434b5c8cabbdceb383d57124e3284df89e3c15a0dfb6c698`.
- French schedules: **SNCF Voyageurs**, [Horaires SNCF](https://transport.data.gouv.fr/datasets/horaires-sncf), [ODbL 1.0](https://www.data.gouv.fr/datasets/horaires-sncf). Source version: 9 December 2026. ZIP SHA-256: `e31d2e2bc9148a6184d6a206534507c3822bffcfe38b5f1c3245a5b6b9444cca`. The field pack contains adapted schedules: projected stops, selected dates and compressed calls.
- [Clock-zone credits](../../../docs/world-clock.md) · [Spleen font licence](../../../fonts/Spleen.LICENSE). Open **Sources** on the badge to read credits on the display.
