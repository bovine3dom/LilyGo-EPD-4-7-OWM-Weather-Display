# Zürich HB to Chur: offline rail atlas

[Open the route overview](overview.png) · [Watch the train at Walensee](walensee.gif) · [Open the map pack](trip.atlas) · [Import the reference track (GPX)](reference.gpx)

[Portrait rail map](portrait-walensee.png) · [Mountains near Sargans](portrait-mountains.png) · [Portrait overview](portrait-overview.png) · [Instrument strip](instruments.png) · [Map sources](map-sources.png) · [GPS and buttons](../../../firmware/atlas_pro/README.md)

![The rail line and shaded terrain at Murg on Walensee](walensee.png)

The reference path follows 116.2 km of connected rail through the Zimmerberg base tunnel, Thalwil, Pfäffikon SZ, Ziegelbrücke, Unterterzen, Sargans and Landquart. It ends at Chur. These points select the path. Each train service has its own stops and platform assignments. The GPX contains the reference geometry. You can open it in a GPX map viewer for the trip.

## What the pack contains

`trip.atlas` is the input for host replay and the [GPS Pro map firmware](../../../firmware/atlas_pro/README.md). The weather firmware continues to use its original display path. The file is 1,581,481 bytes (1.51 MiB). Its SHA-256 is `ca05663b2d636f5198f2c54ec1de51f65c6be102b1983badac69d6a49681e362`.

- 57,494 rail segments, including branches, switches, tunnels, sidings and nearby tram lines. A spatial index selects the segments near a fix or a viewport.
- 344 relief tiles with 32 m cells. The renderer turns four levels of hillshade into map-aligned hatching. Lake shores and stippled water distinguish Walensee and Zürichsee from the valley floor.
- Station names from OSM and place and lake names from GeoNames. The preview uses the firmware's Spleen glyphs, including `ü` and `ä`.

`scenery.npz` supplies the wider portrait view. The host samples the elevation model on a 96 m grid and stores 2,230 named summit records. The renderer draws 200 m contours, hatching and selected summit heights. At 40 m per pixel, the view covers 21.6 km across the track. The host file is 1,981,027 bytes (SHA-256 `cb7f44d2c2d4c244978baaef5e97b3c848a3fb4400a001ae09772d26c7fe8733`). The device contains the resulting map pages.

## The simulated ride

The host generates one GPS fix per second with seeded position noise (7 m per axis). The train accelerates, cruises at 120 km/h, stops at two stations and loses fixes in mapped tunnels. This is a synthetic ride on real map data. Use the operator's timetable for journey times.

Two replays use identical fixes and the local rail graph. One gives the matcher just the graph. The other also identifies the planned route, as on the badge. A separate scorer has the true position at each second. The display model samples the position at 10 Hz. The [36-second clip](walensee.gif) shows every second sample at real time. The original [tunnel frame](tunnel.png) shows the hollow marker after a three-second prediction limit. The current rail build keeps moving at the last filtered speed along connected track. It waits at an unresolved junction or at the end of the line. Panel speed, ghosting and battery life require a test on the Pro.

| Host replay measurement | Graph only | Graph and planned route |
| --- | ---: | ---: |
| Valid fixes | 3,250 | 3,250 |
| Time between steady cruise pans, median (10th–90th percentile) | 29.95 s (23.05–36.65 s) | 29.40 s (25.24–36.62 s) |
| Pans at a stop | 0 | 0 |
| Position error at a fix, 95th percentile | 8.09 m | 7.09 m |
| Nearest-segment baseline, 95th percentile | 14.82 m | 14.82 m |
| Filter fixes outside the reference edges | 455 | 34 |
| Nearest-segment fixes outside the reference edges | 1,481 | 1,481 |

Parallel tracks can still give similar scores. Treat the marker as a position on the line. The [graph-only results](replay.json) and [itinerary results](itinerary/replay.json) include along-track error and tunnel recovery times. The headless tests also exercise biased fixes up to 230 m from the planned railway, an actual branch, a biased station stop and a walk away. The [host instructions](../../../tools/field_atlas/README.md) include the return trip, test commands and pack layout.

## Identify a scheduled train

The [offline ride recorder and timetable](../../../docs/offline-rides.md) uses Swiss timetable data from [opentransportdata.swiss](https://opentransportdata.swiss). The badge matches GPS movement, observed station passes and measured stops to the local timetable. The independent trip meter measures dwell, elapsed time and speed. See the [10–12 December results](rides/2026.json) and the [13–26 December results](rides/2027.json). The [sensor replay](rides/observed-2026.json) records three station dwells while the train number remains ambiguous.

[Main menu](rides/main-menu.png) · [Matched map footer](rides/matched-map.png) · [Three possible trains on the map](rides/map-guess.png) · [First-leg identification](rides/auto-train.png) · [Three possible trains](rides/matching-trains.png) · [Delay range on the express](rides/auto-express.png) · [Individual express estimate](rides/express-progress.png) · [Running delay on IR35](rides/trip-progress.png) · [Trip details at a stop](rides/trip-details.png) · [Reset trip](rides/reset-trip.png) · [Saved rides](rides/saved-ride.png). These images use the firmware renderer and synthetic observations. The [flash table](rides/corridor.rdt) covers the dates in the two reports. It contains the station names, projected positions, active service days and timed calls. See the [build instructions](../../../tools/ridebook/README.md).

## Data and credits

- **[opentransportdata.swiss](https://opentransportdata.swiss)**. Swiss timetable editions issued 9 December 2026, clipped to corridor passenger services for 10–26 December 2026. Station locations are projected onto the atlas. [Data terms](https://opentransportdata.swiss/en/terms-of-use/).

- **© OpenStreetMap contributors**. [Swiss PBF, 1 January 2026](https://download.geofabrik.de/europe/switzerland/switzerland-260101.osm.pbf), supplied by Geofabrik. The rail, station, shoreline and reference-path database in the pack is available under the [Open Database License 1.0](https://opendatacommons.org/licenses/odbl/1-0/). The GPX is an extract of that path. [OSM credit and licence information](https://www.openstreetmap.org/copyright).
- **GeoNames**, [Swiss country dump](https://download.geonames.org/export/dump/CH.zip), 10 December 2026. Places, lakes, summits and published spot heights selected, projected and ranked under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- **Relief produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved.** [Copernicus DEM data and terms](https://dataspace.copernicus.eu/explore-data/data-collections/copernicus-contributing-missions/collections-description/COP-DEM). The packs contain derived shade classes and resampled elevations. The relief renderer adds hatching and contours. The atlas metadata lists each source tile URL and SHA-256.
- **Clock zones:** © OpenStreetMap contributors, timezone-boundary-builder 2026f (ODbL 1.0), and IANA tzdb. [Dataset, source archive and build steps](../../../docs/world-clock.md).
- **Spleen** by Frederic Cambus. [Font licence](../../../fonts/Spleen.LICENSE).

The interactive map shows the [source card](map-sources.png) at startup for at least 5.5 seconds unless the user dismisses it. Tap S3 and select **Sources** to open the card again. Exported map images carry a credit line. See the [OSMF attribution guidelines](https://osmfoundation.org/wiki/Licence/Attribution_Guidelines).
