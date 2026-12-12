<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Forecast the GPS sky offline

Store the terrain horizon once. Refresh short satellite paths from directions that the receiver reports. The badge can repeat this operation for years without a network connection. Each forecast expires after two hours. The receiver needs enough information to calculate new directions.

## Historical test

The host used [CelesTrak Yuma almanacs](https://celestrak.org/GPS/almanac/Yuma/) and [IGS final orbits](https://igs.org/products-access/) from [BKG](https://igs.bkg.bund.de/). The reference dates were 15 January, April, July and October in 2024 and 2025. Each file supplied 96 epochs in GPS time. The test used the stations at Luzern, Grafenort, Engelberg and Glenfinnan. Each station contributed all reference directions at least 10 degrees above the horizontal. The sample contains 27,510 directions. Nearby stations and consecutive epochs share satellites.

For each age, the host selected the latest almanac with an applicability time at or before the cutoff. The cutoff precedes each reference day by the number of days in the table. The calculation uses elapsed time across GPS week boundaries. It propagates the published elements, with the original satellite IDs and health flags. The host reads the final orbit positions for scoring only.

| Minimum age | Missing directions | Median error | 95th percentile | Within 5° of reference |
| ---: | ---: | ---: | ---: | ---: |
| 0 days | 408 | 0.002° | 0.004° | 98.52% |
| 7 days | 646 | 0.019° | 0.048° | 97.65% |
| 30 days | 610 | 0.097° | 1.067° | 97.62% |
| 182 days | 1,049 | 3.670° | 14.908° | 71.21% |
| 365 days | 1,053 | 9.126° | 25.259° | 29.86% |
| 1,826 days | 1,331 | 57.736° | 149.198° | 4.50% |

The error is the angle between two lines of sight. The percentiles use available directions. The last column includes missing predictions as failures. This test measures the age limit of a simple almanac forecast. Precise position assistance also requires accurate satellite clocks and valid orbit records. Keep [that experiment](gnss-acquisition.md#hardware-and-independent-results) separate.

## Update the forecast from two bearings

The [C++ model](../tools/ridebook/sky_arc.hpp) uses a rough receiver location, elapsed seconds, azimuth and elevation. It intersects each line of sight with a sphere at the mean GPS orbit radius. It corrects for Earth rotation and estimates the orbital plane from two points. It checks speed and inclination, then propagates the satellite along a circular arc. The model accepts pairs 12–35 minutes apart. It stores up to 32 arcs in less than 2 KiB. Each GPS satellite has its own state.

The host simulated two integer-degree reports 15 minutes apart. Both reports needed a satellite at least 10° above the horizontal and more than 5° above the local rail horizon. Each trial started with empty memory. The C++ code predicted the next direction before the host supplied the corresponding reference. The second test below uses these simulated receiver inputs. They represent ideal reception with angle rounding.

| Time after second report | Forecasts / all high reference directions | Median error | 95th percentile | Forecasts within 5° |
| ---: | ---: | ---: | ---: | ---: |
| 15 min | 18,520 / 24,926 | 0.51° | 1.07° | 100% |
| 30 min | 17,778 / 24,940 | 0.72° | 1.70° | 100% |
| 60 min | 15,549 / 24,939 | 1.16° | 2.90° | 100% |
| 120 min | 10,730 / 24,902 | 1.89° | 4.66° | 96.44% |

At one hour, the two reports covered 62.3% of the high reference directions. Newly rising satellites need their own observations. Real obstructions and missing reports can reduce coverage further. The model adds a 2°, 3°, 5° or 10° allowance for the four age bands. The horizon check requires agreement across the possible azimuths and another 5° of clearance. Near a ridge the result can be unknown.

**Stale input test:** The host also simulated reports calculated from old almanacs. With a 30-day seed, 99.49% of the available one-hour forecasts stayed within 5°. With a 182-day seed this fell to 66.75%. With a 365-day seed it fell to 28.61%. Two reports from the same stale model can agree with each other. Check the source of each prediction. [Quectel describes cached directions on this module](https://forums.quectel.com/t/gps-l76k-no-fix-but-15-satellites-in-view/21219/2).

## Check the field receiver

The `h752_gnss` image at `67ba029` runs the [passive survey](../firmware/atlas_pro/src/sky_survey.h). It reads the existing CASIC solution and GPS channel packets. A held or input ECEF position supplies a reference for the receiver's sky model. The survey has its own memory. It leaves the receiver settings, poll interval, map, position filter and sleep policy unchanged.

1. Use live GPS in normal mode. Allow at least 20 minutes for fresh pairs. Keep the existing ride log active.
2. On USB, send `Q`. Read `RXSKY`. `bearings` counts usable GPS directions. `updates` counts accepted arcs. `compared` counts forecasts checked against a subsequent direction. `within5` counts agreements within five degrees. `breaks` counts detected interruptions. The counters cover the current boot.
3. For an older [ride log](gnss-acquisition.md), run `sky_refresh.py` with `--ride FILE --site Engelberg` on the host. This check uses a fixed approximate site. The field code uses the receiver reference and its uptime. Both compare each report before the update.
4. Check the signal levels against mapped and rotated horizons on a separate ride. Keep predicted directions, measured signal strength and numeric ranges separate. A direction from the module is a calculation. A signal measurement provides separate evidence. Use the existing position filter until the terrain comparison demonstrates an improvement.

The single indoor raw survey from 11 December contained ten usable GPS directions. It supplied only one epoch. The replay produced zero forecasts.

## European terrain file

The VM built `europe.sky` from 20 [Mapterhorn elevation regions](europe-terrain.md) and 8,009,514 [surface rail edges](europe-rail-map.md). It kept **4,271,586** distinct rail cells in **116,193** blocks. The reader checked every record. The file size is **367,646,248 bytes**. Of these cells, 339 have a partial horizon. The remaining cells have all 72 directions. This experimental file stays outside edition 8. The current firmware survey uses receiver packets only.

`SKY1` uses the 96 m field chart grid. Project longitude and latitude with the field chart, divide by 96 and round to the nearest vertex. The builder follows each surface edge across this grid. It samples terrain every 90 m from 270 m to about 15 km, with a latitude correction for east–west distances and a correction for Earth curvature. Each byte gives the horizon elevation in whole degrees. Azimuth starts at north and increases clockwise in five-degree steps. Value 255 marks incomplete terrain. Tunnel intervals use the railway structure data separately.

The [reader](../tools/field_atlas/sky_tiles.hpp) caches a 512-byte directory page and a 136-byte occupancy mask for a 32 × 32 block. A subsequent lookup in that block reads one 80-byte record. Each record has a cell key and CRC. A missing cell or failed check gives no terrain evidence. The grid omits local obstacles such as carriage walls and station roofs.

Rail geometry: © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL 1.0. Elevation: [Mapterhorn and its data providers](../examples/field-atlas/europe/mapterhorn-credits.txt). Retain these credits with derived data.

## Repeat the host test

Use the repository root and the field map Python environment. Set `OUT` to a new scratch directory, `REGIONS` to the Z11 staging directory and `EDGES` to the rail spool `edges.bin`. The temporary grid needs 5.1 GB. Only `orbit_history.py` downloads public data. It requests the same worldwide files for each site. All other commands use local input.

On the shared VM, submit each command to `sogotf` with a time estimate and the required memory. Use the compiler cache and the build settings in the project instructions. Set `SOGOTF_THREADS` for the parallel builder.

```sh
python3 tools/ridebook/orbit_history.py "$OUT/orbits"
python3 tools/ridebook/orbit_trial.py "$OUT/orbits"
python3 tools/field_atlas/sky_grid.py "$REGIONS" "$OUT/europe.sgr"
g++ -std=c++17 -O3 -fopenmp tools/field_atlas/sky_pack.cpp -lz -o "$OUT/sky_pack"
g++ -std=c++17 -O3 tools/field_atlas/sky_check.cpp -lz -o "$OUT/sky_check"
"$OUT/sky_pack" "$OUT/europe.sgr" "$EDGES" "$OUT/europe.sky"
"$OUT/sky_check" "$OUT/europe.sky"
export PYTHONPATH=tools/ridebook
python3 -c 'from orbit_trial import SITES; [print(n,*p[:2]) for n,p in SITES.items()]' | \
  "$OUT/sky_check" "$OUT/europe.sky" --points > "$OUT/sites.json"
g++ -std=c++17 -O2 tools/ridebook/sky_probe.cpp -o "$OUT/sky_probe"
python3 tools/ridebook/sky_refresh.py "$OUT/sky_probe" --orbits "$OUT/orbits" --profiles "$OUT/sites.json"
```

Use `--seed-age 30`, `--seed-age 182` or `--seed-age 365` on the last command for the stale input test. Set `SKY_BIN` to `OUT` for the host integration tests. The archive manifest records input URLs and checksums.
