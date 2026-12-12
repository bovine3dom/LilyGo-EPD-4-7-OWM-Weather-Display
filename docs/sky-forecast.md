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
4. Check the signal levels against mapped and rotated horizons on a separate ride. Keep predicted directions, measured signal strength and numeric ranges separate. A direction from the module is a calculation. A signal measurement provides separate evidence. Use separate rides to measure the effect on position error.

The single indoor raw survey from 11 December contained ten usable GPS directions. It supplied only one epoch. The replay produced zero forecasts.

## Use the terrain in flash

The [field experiment](../firmware/atlas_pro/src/flash_skyline_device.inc) uses the Swiss and Riviera map in the badge. It reads two elevation banks in flash. The banks contain 904 base tiles and 446 detail tiles. A separate grid uses up to 123,205 bytes of PSRAM. The renderer keeps its own grid. The SD recorder uses the existing write schedule.

1. Use the normal live map and the ride recorder. The first test starts after 30 seconds. The badge pauses the test for endurance mode, playback and power tests.
2. On USB, look for `RXSHADOW`. Check the reported direction count and the three ray counts. A complete skyline has 72 rays. Check `peak` for the longest step in microseconds.
3. Copy the [ride log](offline-flight.md) to private storage. Run `python3 tools/ridebook/shadow_report.py CAPTURE`. Supply a `.ride` file or one session folder from `FIELDLOG`.
4. Check `recent_fix/surface/reported` first. Compare the fraction of strong signals for clear and blocked directions. Review blank or zero signal levels separately. Compare the same groups on another ride to check the weight for navigation.

The badge saves a snapshot of the estimated position and recent GSV observations. It uses the strongest signal per satellite in the last 2.2 seconds. A missing GPS direction can use a valid short forecast for that satellite. The report separates these samples from samples with receiver directions only. It also separates estimates, held receiver coordinates and cold starts from positions with a recent fix. A recent fix has an age of three seconds or less. The centre is the displayed estimate, which can include a rail correction.

On a mapped surface interval, the badge checks points 2 km in each direction along the same route. Each point needs 100 m of clearance from each end of its interval. The test skips mapped tunnels. It marks a site outside the active route as unchecked. A second control rotates the sky by 180° at the centre. Each control counts a satellite only when one prediction says clear and the other says blocked. All four columns use the **centre** prediction as the label for the measured signal. A strong signal has a level of at least 25 dB-Hz. A blank signal field can have several causes.

The [tile walker](../firmware/atlas_pro/src/flash_skyline.h) processes one tile position per available display interval. It yields to touch, UART traffic and receiver tests. It discards work after 4.5 seconds. The comparison takes one 80-byte record per 30 seconds, or 9,600 bytes per hour. Field build `7cd9830` also saves up to three [vehicle records](offline-flight.md#use-the-observations) per survey. The combined limit is 38,400 bytes per hour. Vehicle records can cover a cold start or a predicted tunnel. The control comparisons go to the log. The [live comparison](#compare-live-rail-positions) uses a separate record. Check step times, signal levels and battery use on the badge.

### Compare live rail positions

The `h752_gnss` build can use reception during a gap in measured positions. This works in the normal awake mode on the onboard map. It uses flash terrain. The recorder can be full.

1. After 12 seconds without a position fix, use a stable receiver interval. Check the latest GSV reports and GGA quality. A full list with zero signals can supply darkness. A missing page or a break in receiver data gives unknown reception. A paired tunnel fade takes priority over this test.
2. Keep the service, phase and position cells at the observation tick. Require a complete distribution. Each eligible cell must lie at least 150 m inside a mapped surface or tunnel interval. With both types present, multiply the mass deep in a tunnel by 0.25 for sustained strong reception. Use a factor of 2 for sustained zero signals with an unknown entrance. Use each comparison once per gap.
3. For terrain, take up to 32 surface sites. Use cells up to 400 m long with at least 0.05% of the mass. Nearby centres within 60 m can share a site. Trace the required directions for signals of at least 25 dB-Hz. A direction must be clear at one site and blocked at another. A missing signal gives zero directional evidence.
4. Sum the votes at each site. A positive sum gives a factor of 1.25, a negative sum gives 0.8 and a tie gives 1. The factor applies once to the whole group of satellites. Use up to three such updates per gap. Successive updates require 90 seconds and 500 m of travel between medians. These initial weights need field calibration.
5. Apply the result to the original cells. A new fix, a change of service or a break in reception during the calculation cancels the update. Sum over cells and phases to update the train odds. The map uses the same [joint distribution](rail-fusion.md#update-the-joint-distribution).

On USB, read `BELIEF SKY`. Compare `before` and `after` at the same tick. The [type 17 record](offline-flight.md#use-the-observations) stores the result. In the aggregate report, check `live.applied` and `live.median_shift_abs_m`. Compare the next measured position with the forecast to check accuracy.

The [host replay](../tests/test_flash_skyline.cpp) uses GPS 11 from the Engelberg return and the IRLEX 2975 timetable at 14:02. It supplies the recorded bearing and signal level as a test GSV message. With 30 seconds of inferred dwell, the six sampled sites agree for **0m**. The eight sites also agree for **+15m**. The median stays at the same position in both cases. Add 20 seconds to the test clock with **+15m**. The nine sampled sites now include clear and blocked directions. The median moves 137 m towards Luzern. This checks the response to a simulated time change. The actual delay remains unknown.

### Badge check, 12 December 2026

On the first badge run (`7cd9830`), only 47,979 bytes of PSRAM were free. The survey stopped at the first tile with zero valid angles. Field build `90f3055` stores small rail indices as 16-bit values in RAM. The [index check](../tests/test_pilot_index.cpp) compared both representations. They gave the same edge, adjacency and cell data. The smaller index saves 581,272 bytes.

The badge then reported 505,975 free bytes after three surveys. Each survey used nine tile steps and returned 72 centre angles in 106–108 ms of work. The longest step took 16.7 ms. The source was the receiver reference (`source=3`). The two rail controls were inactive. This tests the terrain calculation. Use samples with a measured position to check the accuracy of the sky predictions.

### Field coverage and comparison opportunities

The [host check](../tests/check_flash_skyline.cpp) sampled the stored routes at 1 km intervals, starting at 500 m. It applied the same surface and clearance tests. All 1,012 sample sites had 72 valid angles. The three sites together needed at most 22 tile steps per snapshot. The separate European file contained the exact grid cell for 1,011 sites. Of 72,792 comparable directions, 72,738 agreed within 5° (99.93%). The median absolute difference was 0° and the 95th percentile was 2°. The maps can share elevation sources. This check measures consistency between the two calculations.

The second check used the eight historical GPS days above. Each site saw 768 sets of satellite positions. The test rounded directions to whole degrees and used GPS satellites at least 5° above horizontal. Each eligible sample had at least one surface comparison point. An opposite prediction means that at least one satellite changed from clear to blocked, or from blocked to clear, at that point.

| Route | Eligible site-times | At least one opposite prediction | Fraction |
| --- | ---: | ---: | ---: |
| Gotthard north | 18,432 | 4,068 | 22.1% |
| Engelberg | 16,128 | 1,741 | 10.8% |
| Ponente | 36,096 | 990 | 2.7% |
| Côte d’Azur | 8,448 | 880 | 10.4% |
| All field routes | 746,496 | 37,767 | 5.1% |

Only 2,391 eligible samples had opposite predictions at both comparison points. These counts measure opportunities in the geometry. A field test must measure the actual signals inside the carriage. Use the results as occasional evidence alongside other observations.

### Compare a moving train with a two-minute shift

The [sequence test](../tools/ridebook/sky_sequence.py) follows one train at three schedule positions: the reference, two minutes earlier and two minutes later. It compares each alternative separately at the same instant. It uses the [speed profile](gnss-acquisition.md#compare-two-running-clocks) between calls. Each reference day supplies start times at 15-minute intervals. The test interpolates the GPS satellite positions between published epochs.

Each comparison needs an exact horizon cell on the surface for both positions and for points ten seconds before and after each. The test checks the nearest three azimuth bins and uses a 5° margin. It counts a possible positive signal when the satellite is clear at the reference and blocked at the alternative. An absent signal can have many causes.

| Route | Eligible comparisons | At this instant | In the last ten samples | Two or more distinct satellites in ten samples |
| --- | ---: | ---: | ---: | ---: |
| Gotthard north | 49,104 | 2,239 | 6,482 | 1,099 |
| Gotthard base | 50,048 | 699 | 4,628 | 186 |
| Gotthard mountain | 123,888 | 1,724 | 10,331 | 963 |
| Luzern to Engelberg | 61,752 | 528 | 3,281 | 48 |
| Genova to Ventimiglia | 124,584 | 664 | 2,111 | 85 |

Samples are 30 seconds apart. Each five-minute window includes the current sample and nine earlier samples. Missing comparisons take a slot. The count starts after ten samples. Windows overlap. The Engelberg fraction rose from 0.86% to 5.31%. These numbers measure opportunities for a signal to distinguish positions. Actual reception and the reliability of the direction reports need a separate field test.

After the host build below, set `SPEED` to the field speed file. Run the following command in the field map Python environment.

```sh
python3 tools/ridebook/sky_sequence.py 2026-12-12 Engelberg Luzern Engelberg \
  --service 'IRLEX 2958' --profile "$SPEED" --sky "$OUT/europe.sky" \
  --probe "$OUT/sky_check" --final "$OUT/gps-final.f32"
```

For real observations, replace `--final FILE` with `--capture "$RIDE" --from-slot N --departure-s S`. Select the first slot of a continuous segment. Supply the actual departure relative to its start. The report separates GSV and CASIC observations. The same satellite can occur in both. Check the rotated sky as a control.

### Compare the same satellite at two places

The Engelberg return test used receiver channel reports from the first 34 minutes of the scheduled run. The test used the speed profile, a ten-second guard and the European terrain file. The train supplied the possible route. The reports supplied the satellite directions and signal levels. The badge had zero measured fixes in this interval.

At 1,527.9 s after scheduled departure, the receiver reported GPS 11 at 25 dB-Hz. Its calculated azimuth was 82° and its elevation was 31°. Keep this observation time fixed for both positions.

| Possible position | Terrain elevation in the direction of GPS 11 | Result |
| --- | ---: | --- |
| Scheduled position near Dallenwil | 22–23° | Clear |
| About 1.4 km before Grafenort in the direction of travel | 39–44° | Blocked |

The second position corresponds to 770 s on the running profile. The signal favours the first position over the second. Reflections can also give a signal behind a ridge. Of 196 eligible surface samples at ten-second intervals, 161 gave a clear view, 32 were uncertain and three were blocked. These samples represent route coverage. Their counts give no probability of a particular position.

For the two-minute comparison, the earlier position gave 153 comparable GPS directions. The later one gave 182. At both offsets, all comparable pairs had the same visibility class. The test could distinguish some distant alternatives. It left the two-minute delay unresolved.

For a replay, use one observation for each satellite at each epoch. Give a common prediction at both places equal weight. Check repeated reports from one satellite as a sequence. Group a complete loss of reception into one possible tunnel event. Keep the train time, the estimated position and the terrain test separate from the measured fixes.

## European terrain file

The VM built `europe.sky` from 20 [Mapterhorn elevation regions](europe-terrain.md) and 8,009,514 [surface rail edges](europe-rail-map.md). It kept **4,271,586** distinct rail cells in **116,193** blocks. The reader checked every record. The file size is **367,646,248 bytes**. Of these cells, 339 have a partial horizon. The remaining cells have all 72 directions. This experimental file stays outside edition 8. The field test calculates its own horizon from flash.

`SKY1` uses the 96 m field chart grid. Project longitude and latitude with the field chart, divide by 96 and round to the nearest vertex. The builder follows each surface edge across this grid. It samples terrain every 90 m from 270 m to about 15 km, with a latitude correction for east–west distances and a correction for Earth curvature. Each byte gives the horizon elevation in whole degrees. Azimuth starts at north and increases clockwise in five-degree steps. Value 255 marks incomplete terrain. Tunnel intervals use the railway structure data separately.

The [reader](../tools/field_atlas/sky_tiles.hpp) caches a 512-byte directory page and a 136-byte occupancy mask for a 32 × 32 block. A subsequent lookup in that block reads one 80-byte record. Each record has a cell key and CRC. A missing cell or failed check gives no terrain evidence. The grid omits local obstacles such as carriage walls and station roofs.

Rail geometry: © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL 1.0. Elevation: [Mapterhorn and its data providers](../examples/field-atlas/europe/mapterhorn-credits.txt). Retain these credits with derived data.

## Repeat the host test

Use the repository root and the field map Python environment. Set `OUT` to a new scratch directory, `REGIONS` to the Z11 staging directory and `EDGES` to the rail spool `edges.bin`. The temporary grid needs 5.1 GB. Only `orbit_history.py` downloads public data. It requests the same worldwide files for each site. All other commands use local input.

On the shared VM, submit each command to `sogotf` with a time estimate and the required memory. Use the compiler cache and the build settings in the project instructions. Set `SOGOTF_THREADS` for the parallel builder.

```sh
python3 tools/ridebook/orbit_history.py "$OUT/orbits"
python3 tools/ridebook/orbit_trial.py "$OUT/orbits" --export-final "$OUT/gps-final.f32"
python3 tools/field_atlas/sky_grid.py "$REGIONS" "$OUT/europe.sgr"
g++ -std=c++17 -O3 -fopenmp tools/field_atlas/sky_pack.cpp -lz -o "$OUT/sky_pack"
g++ -std=c++17 -O3 tools/field_atlas/sky_check.cpp -lz -o "$OUT/sky_check"
"$OUT/sky_pack" "$OUT/europe.sgr" "$EDGES" "$OUT/europe.sky"
"$OUT/sky_check" "$OUT/europe.sky"
g++ -std=c++17 -O2 -Itests/atlas_fake -Itests/h752_fake tests/check_flash_skyline.cpp -lz -o "$OUT/check_flash"
"$OUT/check_flash" firmware/atlas_pro examples/field-atlas/switzerland/terrain-detail.bin "$OUT/europe.sky" "$OUT/gps-final.f32"
export PYTHONPATH=tools/ridebook
python3 -c 'from orbit_trial import SITES; [print(n,*p[:2]) for n,p in SITES.items()]' | \
  "$OUT/sky_check" "$OUT/europe.sky" --points > "$OUT/sites.json"
g++ -std=c++17 -O2 tools/ridebook/sky_probe.cpp -o "$OUT/sky_probe"
python3 tools/ridebook/sky_refresh.py "$OUT/sky_probe" --orbits "$OUT/orbits" --profiles "$OUT/sites.json"
```

Use `--seed-age 30`, `--seed-age 182` or `--seed-age 365` on the last command for the stale input test. Set `SKY_BIN` to `OUT` for the host integration tests. The archive manifest records input URLs and checksums.
