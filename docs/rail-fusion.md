<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Estimate where the train is now

The badge compares your movement and stops with the tracks and timetable. In a tunnel, it estimates how far the train can travel before the next GPS fix. Open [Position evidence](#inspect-a-forecast-on-the-badge) to see where the train could be. The map band gets wider at more likely positions.

The [European model audit](rail-model-audit.md) traces a measurement from the receiver to the map and compares forecasts with recorded journeys.

## Use the same estimate with flash and SD data

The flash reader decodes packed call times. The [SD reader](route-geometry.md) loads a window of dated calls and directed tracks. Both supply a `RunPlan`. The ride session uses measured epochs with their original timestamps. `RailFusion::query` returns the forecast and its probability cells together. The display projects those cells onto the active track. A predicted position can move the camera. Only a measured position can update the ride history.

The [IR26 replay](../tests/test_route_estimate.cpp) decodes the field run into a second table of dated calls. It gives each reader the same measured positions, speeds and receiver reports. The test compares every cell boundary and probability through a station stop and a device timer wrap. The [card replay](../tests/test_europe_badge.cpp) checks the real station and track files, including two possible routes and the Channel Tunnel.

### Check the position source

Use `RIDE display` to distinguish a rider selection, an automatic match and a guess. In the Gotthard capture through 13:24 CET, the earlier `COAST` diagnostic logged 642 route-only predictions at 22.5 m/s (81 km/h). The oldest used a measurement from 3,211 seconds earlier. The receiver speed expired after three seconds.

`COAST` also ran when the screen used a timetable. The touch log recorded a selection at 12:36:18, which the automatic matcher omitted. The picker could show IR26 2319 while the map used another rule. The cause of the slow exit remains unknown.

## See tunnels on the position band

The centre rail has dashes inside a mapped tunnel. The width on each side still represents the probability of the train position. The dashes follow distance along the track. A change in the probability distribution keeps the dashes at the same track locations.

The Giovi replay checks the field route of IC 641 on 13 December 2026. North of Ronco Scrivia, this route uses the Succursale dei Giovi. It passes through Borlasca (3,988 m), then Giacoboni (737 m). The open section between these tunnels is 505 m long. The Ronco tunnel (8,263 m) starts south of the station. The earlier probability band drew a solid rail over the tunnel marks. The replay compares both drawings at 2 and 4 metres per pixel. It checks the open track, the number of probability strokes and the station label areas.

## Evidence at different timescales

In automatic mode, keep the possible trains. Show the identified service or the best supported guess. When the rider selects a train, give that dated train all the probability. Keep its possible positions and speeds. On the Europe badge, **Change trains** releases the selection and starts automatic matching for the next service.

The rail graph and the trip meter keep the receiver history across this change. A delayed phone fix still updates the graph. The service matcher uses the measurement time to assign the fix to a leg. It keeps the measured stand at the connection. The inbound arrival belongs to the previous service. The next search uses the last measured presence at its original time. A later stop can support a connection at another station. `StationSearch::OtherStationCost` sets the ranking cost for this alternative in seconds.

A service hypothesis contains a direction, an ordered set of calls, arrival and departure times, distance along the track, speed, and delay relative to the published run. It has a running phase and a platform phase. The measured trip journal has its own inputs. If the speed anchor expires before the rider picks a train, recover the original time and position from the measured ride log. For a manually chosen through service, a field-table change can retain the selection: require the same train label and date, a shared station with equal UTC arrival and departure, and a measured position on exactly one continuation. The IR26 replay tests this at Bellinzona.

- A fresh measured position and Doppler speed set the moving marker. The track filter combines position, GPS accuracy, speed, direction and graph continuity. A new measured fix after an outage can put the marker back on a different track. The receiver's own estimated solution (GGA quality 6) supplies no position observation.
- In a signal gap, predict the position and speed of each eligible service from the last measurement. Use the [running curve](#running-speed-delay-and-surprise) for each possible movement. A GPS speed and a measured stretch of running have different lifetimes. The marker follows the median rail position. A disagreement about stopping increases speed uncertainty. Only measurements add to recorded station dwell. For a measured stand between calls, use a mean wait of 90 seconds before the train accelerates again. A returning GPS speed takes priority.
- Classify each measured arrival. A moving rail checkpoint more than 315 m on the approach side supports a train arrival. A previous timed call at a different station also supports it. Otherwise, record a platform sighting. Keep the visit in the meter and use the rider's current position in the search. Start the service clock with the observed departure. The [station wait test](../tests/test_junction_picker.cpp) includes sleep between the platform sighting and boarding.
- Maintain a separate delay estimate for each candidate. Ordered platform events and sparse measured passages update a scalar random walk. The mean delay persists; its variance grows with elapsed time. The initial tuning uses 12 seconds of timing noise for a measured platform event and 25–180 seconds for interpolation between stations. A fix in the platform area constrains an interval between arrival and departure. A large residual gets less weight. A cold start uses a measured delay, including a large delay, as its initial value.
- For a dated train, advance the possible positions through each call. A fast path can reach the station first. That path waits until the published departure. The other paths continue to approach. A delay uncertainty of two minutes and a position error of ten metres can occur together.
- With only an old velocity, let its variance grow. The initial tuning uses `var(v) = 1 + 0.5 × elapsed_seconds` in (m/s)². At a speed standard deviation of 6 m/s (70 seconds) hold the last supported projection and show unknown speed. This limit describes the available evidence. The train can still be moving. A fresh GPS fix or a usable service forecast can move the marker again.

### Update the joint distribution

Use one state `x = (dated run, phase, rail distance, speed, delay, platform track)` on the active timetable section. The platform track applies during a stop. For an observation `y`, use this Bayesian update:

```text
predicted(x) = integral transition(x | previous, elapsed) * posterior(previous) d(previous)
weight(x)    = likelihood(y | x) * predicted(x)
posterior(x) = weight(x) / integral weight(u) du
```

Sum over discrete alternatives. A screen refresh only advances time. Sum the weights for one dated run to rank that train. For the map, sum the weights at each distance along the railway. A rider selection sets every other train's weight to zero. Divide each remaining path weight by the sum for the selected train. A clock correction, GPS loss or conflicting station observation keeps this constraint. The [section switch](../firmware/atlas_pro/src/junction_picker.h) checks a possible continuation before it replaces the timetable.

The badge uses a bounded approximation:

1. The [clock filter](../tools/ridebook/rail_clock.hpp) reads retained events and passages in time order. Two error scales cover routine noise and an occasional poor passage estimate. The filter keeps the mean, variance and log likelihood. Multiply this likelihood by the [timetable prior](../tools/ridebook/run_plan.hpp) once. The integral gives the weight of the train. Divide by the integral to get its delay distribution.
2. The [motion model](../tools/ridebook/rail_kinematics.hpp) carries the accepted track filter's position variance, speed variance and cross covariance. The speed error loses correlation over 45 seconds. Integrate the speed error to get distance error. Bound each path in the measured direction. Use maximum rates of 1.0 m/s² for acceleration and 1.1 m/s² for service braking. Apply the [line speed](#use-the-line-speed) in the direction of travel. Use 100 m/s as the upper bound for the model.
3. The [rail filter](../tools/ridebook/rail_fusion.hpp) retains up to 16 runs and two initial departure phases per run. Each phase has 24 probability cells. The measured position sets the initial spread. Use the delay quantiles for the additional spread during travel. A path with an earlier arrival can wait longer at a platform. Project the cell boundaries through the calls with the same UTC. Probability is uniform in distance within each projected cell. Coincident boundaries put the entire cell at one point. This represents a station stop.
4. An [observed radio fade](../tools/ridebook/portal_factor.hpp) or a [sky observation](../tools/ridebook/rail_view.hpp) changes the cell weights. The sum of the updated weights gives the likelihood of each phase. Sum those likelihoods with the phase probabilities to update the service. A longer trace of the same incomplete fade replaces the provisional update. A completed fade contributes once. At the next rail fix, keep its service evidence and start the motion cells at the new measurement.

### Distinguish a tunnel from a shielded antenna

Each motion cell carries a probability that the carriage blocks reception.
The [radio model](../tools/ridebook/portal_factor.hpp) uses a two-state Markov chain.
The initial probability of shielding is 0.12. The trial correlation time is 30 minutes.
These are model settings. The receiver supplies signal counts.

For an interval `dt` in seconds, set `p = 0.12 + (previous - 0.12) × exp(-dt / 1800)`.
Use `B` for the likelihood of the report in a bore.
Use `L` for the likelihood on this cell's mixture of tunnel, surface and unknown track.
The predictive likelihood is `M = p × B + (1 - p) × L`.
The new probability of shielding in this cell is `p × B / M`.
Run the same calculation with `L = 1` for the reference.
Multiply the cell weight by `M / M_reference`.
This keeps an unmapped route neutral.

A weak report on open track can indicate shielding.
A series of similar reports then supplies less evidence for a tunnel.
Strong reports on open track can restore the antenna's influence.
Compare `no_screening` and `screening_300s` in the [energy replay](offline-flight.md).
The position band and marker use the updated cell masses.

The initial timetable prior has half its probability on each side of the on-time peak. Its relative density goes through these points: (−300 s, 0), (0 s, 1), (+240 s, 1/60), (+3,600 s, 0). Use straight lines between the points. The change of slope gives equal areas and a continuous peak. A small background likelihood lets strong measurements identify a train with a larger delay. A first stationary fix during a stop restricts the possible times to those that put the train at the platform.

The [joint replay](../tests/test_flash_skyline.cpp) checks a terrain observation followed by a simulated tunnel passage. Freeze the same 24 cells at the observation time. For each cell, multiply its terrain-only mass by its tunnel-only mass. Divide by the initial mass to count the prior once. Normalize the products. The largest absolute difference from the live cells was below 0.000001 for the partial and complete passage. Repeated queries kept the same median. The test also checks the reverse direction of travel.

A rider selection fixes the service. **Here** puts the rider at the platform at the report time.
Start each running clock at the later of that time and the possible departure.
**Previous** and **Next** identify the same interval between passenger calls.
For these reports, accumulate running uncertainty from each possible departure.
Even a departure exactly on time leaves the running speed uncertain.

At the report time, find the fastest trajectory still short of the next passenger call.
Rescale the ordered cell ranks to the compatible part of the prior.
Keep this conditioning fixed as time advances. A rider can finish choosing the service after the train reaches the next stop.
Later reception reports update the same cells. A measured fix can narrow the position again.
The nominal running rate is one timetable second per second.
The initial setting uses 18% speed scatter and a 45-second correlation time.

The filter uses one ordered set of cells for release time and running pace. Let `C` be the covariance of cell coordinate and negative release delay. Let `V` be the added variance from the motion process. The rate adjustment adds `z × (sqrt(C² + V) − C)` seconds of progress at cell coordinate `z`. This approximation matches the variance increase for a common running interval. The running profile applies the speed limits and station waits. The [station replay](../tests/test_station_process.cpp) checks both directions, timer wrap, a fresh fix and the wait before a scheduled departure.

The same motion coordinate describes several radio observations during one outage. This approximates a persistent fast or slow run. The bounded trail, one active section and finite cells limit the model. The tuning values need calibration on independent journeys. The debug screen identifies a partial candidate set.

The [motion test](../tests/test_rail_identify.cpp) starts at 21.5 m/s with a position spread of 15 m. The projected spread is 17.4 m after five seconds and 23.2 m after ten. Delay spread stays near 46 seconds. The test checks both travel directions and a tick rollover. A separate long-leg test starts from the timetable alone. At the first frame, half the probability extends 72.2 km behind the median. The other half extends 5.7 km ahead. The test also sums the map paths after a tunnel observation and compares the result with the train picker odds.

### Compare movement with a published departure

For each dated train, compare two possible states at the last fix. The train can be at the platform or on the next leg. A platform can extend past its station reference. A position past that reference alone gives weak evidence for movement.

The [evidence model](../tools/ridebook/rail_belief.hpp) adds log odds. These initial settings need calibration:

- Before a regular published departure, give waiting odds of 1,000:1. Apply this time limit to future stops and to the fast side of the timing range. Estimated times, passing points and request stops have separate rules.
- Compare the distance along the track with the combined uncertainty of the fix and platform position. Use 120 m for the platform standard deviation.
- Limit the evidence from one speed sample to 30:1. Compare two positions on the outgoing leg over 15–120 seconds of continuous movement. Use the stronger of these two measurements. They share receiver data.
- Give an open measured visit a weight of 100:1 for waiting. Give a measured departure a weight of 100,000:1 for movement.

A stationary fix near the platform keeps the waiting path until there is evidence of an exit. When both paths have support, include both in the position and speed uncertainty. Update their weights only on new evidence. In the `FUSION` log, `anchor_call` is the zero-based stop index and `anchor_wait` is the conditional waiting weight at the fix. An index of −1 means the time limit was inactive.

The [Giswil replay](../tests/test_boarding.cpp) uses the LIX 2930 timetable and the observed signal loss at 15:35:22. A test position 149 m past the station reference reproduces the former forecast of arrival 105 seconds early. The new forecast holds that position until 15:37. It gives Kaiserstuhl OW an arrival of 15:43. Only measured visits supply dwell statistics.

### Inspect a forecast on the badge

Open **Main menu → Position evidence**. The centre tick shows the marker. Positive distances are ahead in the direction of travel.
The chart has one row for each distance axis. The path list gives the probability, row number, service, stop probability and distance of each path median from the tick.
Tap the list for more paths. The [Giswil screen](../examples/field-atlas/switzerland/position-giswil.png) shows two departure phases for one service.

The badge adds the probabilities of the running and waiting phases on the same axis.
In the close GPS search, the badge checks the two links at each ordinary track vertex.
If the next link takes the train closer to the fix, the common endpoint supplies no extra position.
This keeps a straight track with many map vertices equivalent to a single straight link.
The badge adds the remaining local graph components on the same continuous railway. It traces up to eight links from each origin and stops at switches.
The marker uses the median of the combined components on the selected railway.
Parallel tracks have separate rows with a common scale. The badge projects each local track origin onto the marker heading.
It then measures distance along that track. The brackets identify the chart row.
For local tracks, `L` and `R` show the lateral offset to the left or right of the marker heading.
The [first replay fix](../examples/field-atlas/europe/evidence-parallel.png) gives the two parallel tracks 56.3% and 43.7%.
[After 40 seconds](../examples/field-atlas/europe/evidence-running.png), the first track has more than 99.9%.
Run `tests/check_europe_badge.py` with `--preview-dir` to recreate both screens.

For two scheduled routes, the centre tick marks the same fraction of the leg between calls.
At a station, the profile shows the total stop probability along the route. The map divides this probability between the possible platform tracks.

The badge shows the band on first use. Tap **Hide probability band on map** or **Show probability band on map**. The badge saves the choice with the brightness setting. Both views read the [same cumulative distribution](../tools/ridebook/rail_density.hpp) as the marker. Each column of the profile shows the probability in its distance interval. The map uses the probability in one pixel of travel. The profile height and band width use the square root of the probability in each interval. This keeps small alternatives visible. The table gives the original percentages. A [one-sided approach](../examples/field-atlas/switzerland/density-stop.png) stays visible beside the short bar at the stop. The marker uses the median along the railway. At a tie it uses the lower supported distance. The [two-peak example](../examples/field-atlas/switzerland/density-map.png) uses synthetic positions near Murg.

A solid service marker requires at least 90% of the probability within 25 m of the median along the railway. Count both interval edges. At a stop, the [platform check](#distinguish-platform-tracks) also requires 90% support for the displayed track. Unknown tracks, an incomplete path set or an expired forecast give an open centre. These checks also run with the band hidden. In the `FUSION` log, `p25` gives the longitudinal probability and `hollow` gives the marker state. A visible marker requires a nonempty distribution, including before the first service match.

The [IR27 test](../tests/test_boarding.cpp) uses the Olten–Luzern timetable with synthetic fixes. The marker stays solid after 5 s of signal loss (99.8% within 25 m). At 40 s the probability is 20.5%. At 120 s it is 6.7%. The centre is open at both times. The next fix fills the centre. IR27 remains the only train throughout the test.

The [ICE 100 replay](../tests/test_boarding.cpp) uses the printed Spiez time of 17:23 for both events. The working arrival is 17:22:30. At 17:22:20 the [synthetic approach](../examples/field-atlas/switzerland/position-spiez.png) puts 57.9% on the approach and 42.1% at the stop. The median is 19 m short of Spiez. At 17:23 the platform share is 78.8%. The share beyond Spiez is zero in both frames. A second replay uses the 131-second predicted delay from the field log.

A station hint starts the same model with the rider's [delay interval](offline-rides.md#choose-a-train-before-the-first-fix). Initially, half the probability lies on each side of the button value. For **0m**, the first half lies exactly on time. The station relation restricts the interval. For example, **Previous** requires a departure by the observation time. The model distributes the remaining probability over the compatible times. A tunnel observation updates the weights of these same paths. A compatible fix supplies position. The service clock retains the earlier delay observation with increasing uncertainty. At the boarding platform, a stationary fix limits the earliest possible departure. The [boarding test](../tests/test_boarding.cpp) covers a wait of more than an hour, then a moving fix.

The [European card](route-geometry.md#keep-two-possible-routes) can retain two OSM paths for the same leg. During a GPS gap, each supported path has its own distance axis. The marker uses the median of the most probable path. The ribbon shows the positions and weights on both paths.

USB `u` opens the page. USB `U` changes the band setting and returns to the last map. Check for `BELIEF band=1 saved=1` after you enable the band. Check for `BELIEF band=1 restored` after a restart.

The renderer draws the band in the panel frame. Each marker update saves up to five bytes in each of 33 rows. The next update restores those pixels before it moves the marker. This releases 64,800 bytes of PSRAM for other uses.

### Connect the platform approaches

The [field builder](../tools/ridebook/field_book.py) checks for passenger stop nodes at stations with surface and tunnel tracks. It routes through the stop to the next control point. It keeps the approach edge in the search. A designated reversal lets the train retrace the same edge.

On IC 641 the Giovi and Ponente sections meet at Genova Piazza Principe. The previous field paths placed the departure 35 m from the arrival, on a separate line through a tunnel. The [replay](../tests/test_route_estimate.cpp) checks the published arrival and departure, the open platform and the opposite headings. The two paths agree within 1 m for the first 350 m of the reversal. The platform number remains uncertain.

### Distinguish platform tracks

A train selection fixes the service. Several tracks can still serve that train. At a stop, divide the probability at its rail distance among those tracks. Each starts with the same share. The map uses the median across the tracks at the median rail distance. The profile on **Position evidence** sums across the tracks. The map band gives each rail its own stroke. Zoom in to separate close rails. Look for `tracks` and `ptrack` in the `FUSION` log. At a mapped stop, these give the number of alternatives and the conditional probability of the displayed one.

The [track builder](../tools/ridebook/platform_tracks.py) follows connected OSM ways with the same gauge. It checks the direction at each switch. A through path must connect to both approaches. A terminal path uses one approach. The builder keeps nearby parallel tracks with numeric `railway:track_ref` values. It merges references on the same rail. The field pack contains 194 cross-sections. A station can occur on several lines. These are geometric candidates. Operating instructions and temporary platform assignments can restrict the actual choice.

Use the latest raw stationary fix for the component across the tracks. Let `d` be the transverse distance from the fix to a rail and `σ` the larger of 12 m and the reported error. The [track weights](../tools/ridebook/platform_tracks.hpp) are proportional to `1 / (1 + d² / (2 σ²))`. Consecutive stationary fixes can share a bias. Each fix replaces the previous transverse observation. A measured stop can be partway along a platform. Keep its distance along the line. Use the connected straight portion common to all candidates, up to 220 m on either side of the reference. Outside this extent, keep the platform unresolved.

The [Luzern replay](../tests/test_platform_tracks.cpp) selects IRLEX 2968 to Engelberg 15 seconds before departure. The metre-gauge approach connects to tracks 12, 13 and 14. With the timetable alone, `p25=1.000` and `ptrack=0.333`. The [marker has an open centre](../examples/field-atlas/switzerland/density-luzern.png). The host checks the marker and nearby text on the follow map and at eight bearings for each of three zoom levels. A second test supplies five stationary fixes 95 m along track 12. It checks the measured distance, the three track weights, the map strokes and the marker.

## Put the marker on the railway

Keep these inputs separate: timed GPS observations and their accuracy, measured Doppler speed, measured station stops, receiver signal transitions, published tracks and timetables, and the rider's service selection. The previous estimate summarizes earlier inputs. Use it to predict the next state once. Each screen refresh reads that state. It supplies zero new evidence.

The [rail display](../firmware/atlas_pro/src/rail_display.h) uses the general rail graph to locate an unidentified train. A rider selection or a confirmed match limits the marker and the band to the service path. Project the GPS observation onto that path. Use the lateral error to increase the uncertainty along the path. For example, a GPS position in a lake can identify the train's position along the shore. If the service has zero supported paths, hide the marker. The diagnostic source is `route-unresolved`. In automatic mode, a measured stand followed by sustained walking away can release the rail marker. Only measured visits contribute to the trip journal.

Before service identification, use the [rail tracker](../tools/field_atlas/tracker.hpp) on the flash or SD graph. Each verified track has a relative log score and a position and velocity covariance. Convert the scores to weights. Propagate the covariance and limit each path to reachable rail distances. An unresolved fork retains the mass that reaches it. The band follows each track on its own distance axis. The marker uses the conditional median on the most probable track. The profile shows displacement from the predicted position on each track.

For a measured line with insufficient graph coverage, the same motion model uses the line distance and measurement uncertainty. During a measured station walk, the map shows 68% and 95% contours of an isotropic position model. The ribbon switch controls only the overlay. See the [map tests](../tests/test_rail_display.cpp) and [SD test](../tests/test_europe_badge.cpp).

At Bern, ICE 100 reverses on its way from Thun to Olten. The field book has three copies of the Bern–Olten leg. **From / To** prefers the copy with the full approach. Use the measured course to distinguish the two passes on the same track. A section that starts at Bern can have a GPS observation from the opposite direction. In that case the rider's station and time supply the starting estimate. A compatible fix then updates the position. The [Bern replay](../tests/test_boarding.cpp) tests both directions, an 85 m lateral error and a signal gap across the stop.

The badge compares entries, partial fades and exits on one section. A scan that starts inside a tunnel has an unknown entry time. A stable [sky observation](sky-forecast.md#compare-live-rail-positions) can still distinguish surface track from a tunnel. A missing report gives zero new evidence. A section change starts a new receiver history. The next step is to compare possible sections across a junction.

### Use partial satellite ranges as evidence for track positions

The [phone trial](../android/rail-sidecar/README.md#replay-gps-ranges-from-the-phone-alone) uses the recorded GPS L1 broadcasts to compute satellite positions and clocks. It compares two signals, three signals and the complete usable set on a known field railway.

A valid `RXM-MEASX` packet in the [raw receiver log](offline-flight.md#read-the-satellite-packets) would supply a measured distance and time for each usable satellite. The [L76K field tests](field-gnss.md#test-the-satellite-residuals) returned channel status and residuals only. The [host experiment](../tools/ridebook/range_factor.py) scores the existing track hypotheses at that epoch. Each hypothesis has an Earth-centred WGS84 position and a prior probability from the trip model. Several railway branches or several passages on one line can have positive prior weight.

For each GPS satellite, add its clock correction to the measured distance. Subtract the ionosphere and troposphere corrections. Compare this with the geometric distance from the candidate point. Fit one common receiver clock error to all the residuals in this epoch. The remaining residuals supply one likelihood for the candidate. This uses each satellite once. One satellite gives a neutral weight when the receiver clock error is unknown. Two candidate positions with the same range differences keep their prior odds. Use the full receiver solution as a held-out label when evaluating these same ranges.

For an offline comparison, supply a JSONL file of prior states keyed by `boot` and `round_ms`. Each entry in `states` needs a WGS84 `ecef_m` triple and a `prior` probability mass. Use the forecast made before the measurement. Supply the assumed per-satellite measurement error, maximum likelihood ratio and satellite coordinate convention explicitly. The CASIC field table gives ECEF coordinates and corrections. Check the transmit-time rotation and range residuals at measured fixes before fitting these settings. A missing track height leaves the comparison open. A field run with enough pairs and independent references is still required.

```sh
python3 tools/ridebook/range_factor.py trip-gnss.jsonl prior-states.jsonl scored-states.jsonl \
  --sigma-m "$SIGMA" --max-odds "$ODDS" --frame as-reported
```

In the [synthetic test](../tests/test_range_factor.py), two satellites fit two branches equally. The third candidate's relative weight falls, while the timetable odds between the first two stay the same. Adding a third satellite separates the first two. A large common clock error leaves all the relative weights unchanged. These are replay checks; the live map and measured station dwell keep their existing inputs.

### Acquire a railway from a sequence of offset fixes

The 11 December recorder check contains 13 receiver positions over 36 seconds. Doppler speed was 121–126 km/h. The positions span 1.23 km. Their distance from the closest rail in the badge map stayed between 202 and 207 m. The median distance was 205 m. The original OpenStreetMap ways and the independent [swissTLM3D railway axes](../examples/field-atlas/switzerland/README.md#explore-the-scenery) also put the middle fix about 205 m from rail. The nearest of the 22 timetable paths was about 5 km from that fix. The short capture identifies a search limit. The cause of the offset and the identity of the occupied track remain open.

The next firmware candidate searches the general rail graph out to 400 m during acquisition or after a failed match. The wider search needs measured speed of at least 8 m/s and a direction of travel. For a distant track, four distinct fixes and at least 80 m of movement must agree with connected rail segments. The search compares the change in the GPS offset from one fix to the next. Two similarly supported railways more than 45 m apart keep the result uncertain and the new point hidden. Adjacent platform tracks can share a symbol. A supported distant match gives a hollow marker. A subsequent close fix can take priority immediately. A wide marker contributes zero station dwell and supplies no independent fix to the train picker.

The [graph replay](../tools/ridebook/flight_tracks.cpp) compares the previous and candidate searches on the same recorded GPS epochs. It uses the receiver time to preserve the sampling interval. The previous network search placed zero of the 13 fixes on rail. The candidate kept the first three open and placed the next ten on rail. The badge sampled one fix every three seconds for this export. The result describes a host replay of those samples. The Davos recorder image on the badge still uses the previous search.

### Check the branch independently of the train number

The [branch replay](../tools/ridebook/branch_trial.py) asks a different question: can a second path between the same two calls explain the observations? It selects the train and adjacent passenger calls from the dated field book. It generates paths before it opens the ride log. The host can run this check with the badge offline.

1. Use the field map Python environment. Set `CACHE` to the trusted field build directory with `journey/network.pickle` and the two local OSM rail extracts. Set `RIDE` to a private export. Use the same field chart and timetable edition as the recording.
2. Select the service date, section, first call, second call and train number. Supply `--delay-s` for an independently known delay. The default assumes an on-time train. Use `--from-slot` to select the start of the ride.
3. On the shared VM, submit this job through `sogotf` with two CPU threads.

```sh
OSMIUM_POOL_THREADS=1 python3 tools/ridebook/branch_trial.py "$CACHE" \
  2026-12-11 Rigi Arth-Goldau Luzern --service 'IC21 684' --capture "$RIDE"
```

The first path uses the field book. A second search uses the OSM rail connections, track gauge, crossover cost and directional speed tags. The search keeps the incoming edge at a switch. It excludes turns over 90°. A further search adds 50% to the cost near known paths. A new path needs at least 1 km of edges with both endpoints outside the 400 m corridors. These costs find alternatives. The [running clocks](gnss-acquisition.md#compare-two-running-clocks) use the actual paths and the same station times.

Check the distance from each raw GPS fix to each path first. This comparison uses geometry alone. Then compare the position and Doppler speed errors for the two clocks. For the motion check, subtract the measured change in position from the predicted change over 30 or 120 seconds. A constant receiver offset cancels in this test. Each interval can share an endpoint with the next. A gap at the required end time, a restart, a sleep or a trip reset limits the usable pairs.

Use `contrasts` to check tunnel evidence. Each window needs agreement between both running clocks on each path. One path must be in a tunnel and the other on surface track. The default margin is ten seconds at each end. Use `--guard-s` to change it. Times are seconds after departure. The report counts accepted fixes, signal states and, when available, [GP reception](gnss-acquisition.md#separate-the-two-receiver-lists). These counts can describe the same receiver epoch. An empty evidence group leaves the comparison open.

#### IC21 684, 11 December 2026

The 26-minute leg from Arth-Goldau to Luzern had two paths. The original book and the planet source curve both follow the line via Küssnacht. The [edition 8 reader](route-geometry.md) returned a valid 27.61 km curve for vehicle 3389365, section 0, call 2. The graph search also found a longer route via Rotkreuz. Both paths fit the scheduled time under the unscaled speed model.

The two recording blocks contain 99 measured positions over part of this leg. The first 13 are the samples in the short recorder check above. The other 86 follow a restart. The table gives the results with zero assumed delay.

| Path | Length | Fixes within 300 m | Median distance to path | Median position error, uniform | Median position error, profile |
| --- | ---: | ---: | ---: | ---: | ---: |
| Via Küssnacht | 27.70 km | 2 | 2,026 m | 3,313 m | 2,686 m |
| Via Rotkreuz | 34.58 km | 99 | 207 m | 1,209 m | 530 m |

On the second block alone, all 86 fixes were within 265 m of the Rotkreuz path. Two were within 300 m of the Küssnacht path. This result supports the Rotkreuz approach. The first part of the leg and the source of the GPS offset remain open.

Under the on-time assumption, six fixes fell in two windows where both clocks put the Küssnacht train in a tunnel and the Rotkreuz train outside. With a one-minute delay the windows contained zero fixes. The distance comparison gives evidence for the branch across both timing assumptions.

On the Rotkreuz path, the median speed error was 0.9 m/s with the uniform clock and 1.1 m/s with the profile. For ten 30-second pairs, median motion error was 98 m and 66 m respectively. For three 120-second pairs, it was 395 m and 432 m. Use additional recordings to check both clocks.

A second check used the measured speed at the start of each pair. Project the first fix onto the Rotkreuz path. Start each forecast with the measured Doppler speed alone. Compare predicted and measured changes in map coordinates. Use the same pairs as above.

| Interval | Pairs | Previous motion model | Service curve | Hold measured speed |
| --- | ---: | ---: | ---: | ---: |
| 30 s | 10 | 28 m | 33 m | 35 m |
| 120 s | 3 | 129 m | 170 m | 153 m |

These are median displacement errors for one part of one journey. The service curve increases cruise speed to allow time for acceleration and braking. Check more journeys before changing the cruise speed estimate.

#### Test a common position offset

The `offset_trial` check uses up to one minute at the start of the first continuous recording. It needs at least four GPS observations, speed of at least 8 m/s and at least 80 m of movement. Each observation must be within 400 m of the candidate railway. A gap over 16 seconds ends the initial sample.

For each measurement, subtract the nearest point on that path. Freeze the two median components of the resulting offsets. The test needs an offset of at least 45 m. All initial offsets must agree with the median vector within 45 m. Subtract this vector from subsequent measurements on the specified leg for up to ten minutes. Compare the original and translated distances to the candidate railway. Include close returns and count each increase in distance.

On IC21 the initial 13 fixes gave a 205 m offset on the Rotkreuz path. The largest deviation from this vector was 3.1 m. The Küssnacht path failed the initial distance check. On the next 86 fixes, the median distance to the Rotkreuz path fell from 214 m to 29 m. The count within 50 m rose from 2 to 71. Two fixes got worse. This measures the persistence of a lateral offset on one ride. Absolute position and distance along the track need an independent reference. The badge retains the original measurements.

Keep the train identity and rail path as separate choices. Several passenger railways can connect the same pair of stops in the scheduled time. An express can take a longer route with higher speed limits. A disagreement with one path gives a reason to compare the others. The experiment runs on the host. A path needs further checks for operational direction, restrictions, construction and service type before use in the badge timetable.

#### Field coverage and a Riviera test

Across 23 sections, the host checked 936 distinct directed pairs of consecutive stops at least 100 m apart. The search proposed 20 additional paths for 17 pairs. Of these paths, 17 had speed tags on more than 90% of the distance and a length below twice the book distance. Each of these 17 also fit the longest scheduled time for that pair with a 10% allowance on model time. Their 3,719 pairs of 32-bit coordinates took 9,574 bytes together with zlib. A usable pack also needs an index, distances, limits and structure flags.

For the 13 December example, run the trial with `2026-12-13 Ponente 'Genova Piazza Principe' Savona --service 'IC 633'`. The graph offers the book path by Pegli and a second path by Rivarolo. The two clocks predict different exposure at 453–486 s and 522–585 s after departure. Only the Rivarolo path predicts a tunnel in those windows. The speed tags and network topology supply alternatives. Use the actual service and observations to assess them.

## Find trains on shared track

A timetable section stores distances along one railway. Two sections can cover the same platforms or the same pair of tracks. The [picker](../firmware/atlas_pro/src/junction_picker.h) keeps measured positions in map coordinates. It projects the latest observation onto each nearby railway. For each projection it queries the dated timetable with the observed direction and its own distances. Up to ten recent position samples, spaced 30 seconds apart, help rank the services. The query keeps samples from the contiguous part of that railway and station events that the section can identify. The active section also has the ride recorder's longer history.

The picker sorts the combined results. Entries from two tables share a row when their service date, number, complete endpoints and endpoint times agree. At a transfer, the row can use the section that continues beyond the platform. A tap selects that section and train together. The original observation time anchors the prediction, even when the rider makes the selection in a tunnel. Reset trip starts a new ride log. A measured stand at a known station in the last two minutes can still supply the starting location. The previous ride's stops and speeds stay with that ride.

On the map, the badge checks for competing routes at most once per 15 seconds of new observations. Two successive wins with a score advantage can change the provisional route. A rider selection takes priority. Send `y` on the serial console to list the active section, age of the last usable fix, number of sections searched and first 32 choices. The display can page through the entire result.

The [field-pack test](../tests/test_junction_picker.cpp) starts on the mountain table north of Bellinzona. The same measurements offer both the base-tunnel IC21 and the local S10. A measured position at Airolo excludes the IC21. The Olten test pages through candidates from five tables. Both tests use the same search settings.

## Running speed, delay and surprise

Each path uses one [speed curve](../tools/ridebook/leg_speed.hpp). The area under the curve gives the distance travelled. The [train picker](../tools/ridebook/run_plan.hpp) uses the inverse curve to get the expected time at a measured position. The map, radio comparisons and arrival estimate use the same path. The earlier delay observations give information about the service clock and the likely departure time.

For a complete leg, fit the cruise speed to the distance and the scheduled running time. Start at 0.55 m/s² and brake at 0.70 m/s². These initial values come from the [offline model](gnss-acquisition.md#compare-two-running-clocks). See the [OSRD running time calculation](https://osrd.fr/en/docs/explanation/running_time_calculation/_print/) for conventional braking rates. At 100 km/h, the braking distance is 551 m and the braking time is 39.7 s.

A short leg can require higher rates. Increase the rates up to the service limits. If the trip needs more time, carry the extra time into the forecast. At a passenger call, each path reaches zero speed and waits for departure. At a passing point, carry the speed into the next leg. Use this speed for the next arrival estimate too.

A measured speed starts a new curve. Measure recent pace between two fixes on the same leg, 15–120 seconds apart in one continuous run. The initial target after 30 seconds uses 75% recent pace and 25% cruise speed. After a further 90 seconds, the target is cruise speed. Extend each interval as necessary to keep the change in speed within the normal rates. With Doppler alone, use cruise speed for the missing pace. With position alone, continue from that position on the scheduled curve.

For each path, calculate the distance needed to reach the next call at the required speed. Join the forward curve to the braking curve where this distance equals the remaining distance. Each ramp gives a linear equation in distance. The badge solves at most two ramp sections and the cruise section. A fix too close to the stop can imply excessive braking. Limit the forecast speed to the speed that permits a stop. Keep the receiver measurement in the log. The [motion tests](../tests/test_leg_speed.cpp) check the integrals, rate limits, restarts and passage speeds in both directions.

`FUSION` reports the map's actual source, marker speed, scheduled speed, estimated spread in distance and speed, measured historical delay and projected arrival delay. For the displayed run, `fades` counts supported tunnel passages. The count can include a pending passage. The `sky` count gives the number of visibility updates. A new measured rail position starts fresh counts. `scheduled-stop` means predicted dwell. `held` means the independent motion forecast has run out. `end-of-table` means the prediction has been at the end of the available service path for over two minutes. These cases need different information to resume.

`INNOV` compares a real, aligned receiver observation with the previous forecast **before** the badge uses that observation. `ds_m` is distance ahead of the forecast in travel direction. `dv_mps` is measured speed minus predicted speed. `s_z` and `v_z` divide those differences by the combined forecast and measurement spreads. `pace_z` compares Doppler speed with the *timetable* speed. A train can be predictably slow: `v_z` can be small while `pace_z` is strongly negative. The scores measure disagreement in units of estimated error. Their relation to probability needs field calibration. Position and speed from the same receiver share errors. See [Piché, *Online tests of Kalman filter consistency*](https://doi.org/10.1002/acs.2571) for the prior-predictive test.

On battery, the badge keeps the last 32 returns after gaps longer than ten seconds and onsets of large discrepancies (three estimated standard deviations). Send `f` to read them after reconnecting. The records contain residuals, source line and run, and time since boot. BOOT light sleep preserves them. A cold boot clears them. Normal GPS takes priority on return. A prediction or surprise score creates no measured stop.

In the [masked IR26 replay](../tests/test_route_estimate.cpp), the last minute of synthetic fixes before a five-minute gap measured 29 km/h. The published Göschenen–Airolo running average is 95 km/h. The estimate rose to **47 km/h at 30 seconds** and **102 km/h at two minutes**. Two simulated journeys had the same history at entry. On one, the restriction ended after 45 seconds. On the other, it continued throughout the gap. After five minutes, the second train was **4.91 km behind** the prediction. Its returning speed was **3.9 estimated standard deviations slower** than predicted.

The recorded IR26 signal loss at the Gotthard summit lasted **571–591 seconds**. Start at the mapped entrance with unknown speed. Uniform motion gave **572 seconds** to the exit. Both the original running curve and the curve with line speeds give **531 seconds**, at least 40 seconds early. The model puts the probability of passing the exit by 571 seconds at 82%. At 591 seconds, it gives 91%. These results depend on the assumed entrance position. Use independent rides to check the timing and probability estimates.

### Predict a traffic delay

The [traffic model](../tools/ridebook/rail_traffic.hpp) uses up to 12 receiver samples. It keeps at least two seconds between samples. A low Doppler speed can help when the position has a large lateral error. The model compares the speed with the expected speed at this point on the leg. The reference includes acceleration, line limits and braking.

The slowest paths brake and wait. Other paths continue at low speed or run freely. The probability of a continuing restriction after `t` seconds is `P(slow) × exp(−t / lifetime)`. The initial lifetime is 90 seconds. Similar recent speeds can increase it to 150 seconds. These values are estimates for testing. The same paths receive the radio evidence. The next arrival includes the time spent under restriction. The next departure uses the arrival, the dwell and the published departure rule.

After the published departure, a slow fix can lie just beyond the platform reference. The filter compares the recent antenna positions. A cluster supports a continued wait. The model keeps the moving alternative. Only measured visits enter the trip record.

**Pavia, 13 December 2026.** A replay used the last recorded fix before each gap. It compared progress with the next fix on IC 641. These are sample estimates. The badge also receives fixes between log entries.

| Gap | Progress at next fix | Earlier forecast | Traffic forecast |
| ---: | ---: | ---: | ---: |
| 90 s | 529 m | 1,698 m | 677 m |
| 192 s | 1,608 m | 2,726 m | 1,613 m |
| 236 s | 160 m | 6,912 m | 2,974 m |

The last forecast still went 2,814 m too far. The [energy test](offline-flight.md) compared the new model with its own single-speed control. The mean score on seven returns was 759 m with history and 1,445 m with the control. The platform wait accounts for most of this difference. Use other journeys for calibration.

### Test opposing traffic on single track

The [offline builder](../tools/ridebook/meet_trial.py) uses the field railway graph and 25 dated timetables. It checks each part of a path for a second track. A parallel alignment within 1.1 km can carry traffic in the other direction. This check also covers widely separated tunnel bores. A second railway in the same valley can reduce coverage. Keep the remaining stretches of at least 500 m. Split them at junctions and station references. Give the same physical stretch one identity across timetable lines.

For each train, estimate the time on the shared track from the two adjacent UTC calls. Use the departure at the start and the arrival at the end. Limit each occupation to five minutes at the centre of the passage. The graph can omit passing loops. Timetable coverage, interpolation and track selection also affect the result.

For an occupation from `s` to `e` and an opposing occupation from `a` to `b`, a delay `d` gives an overlap when `a − e < d < b − s`. Merge the intervals from all opposing trains. The fraction of the next hour inside these intervals gives the hourly exposure. Each departure uses the highest exposure on its outgoing passenger leg.

The [timing check](../examples/field-atlas/switzerland/meet-timing.json) found 95 candidate stretches with traffic in both directions. They cover 242.8 km. It shifted one passage at a time and kept the opposing timetable fixed. The table gives the percentage of passages with a potential overlap. Actual holds require observations.

| Hourly exposure | Passages | On time | +5 min | +15 min | +30 min | +60 min |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Below 10% | 10,891 | 1.8% | 2.7% | 6.3% | 2.5% | 2.7% |
| Above 25% | 24,803 | 10.2% | 39.3% | 37.1% | 18.2% | 10.8% |
| All | 66,736 | 5.8% | 23.6% | 25.3% | 13.2% | 6.4% |

The hourly trial uses one byte per leg. The timed trial adds seven bytes. It stores 13 four-bit samples at five-minute intervals and their maximum. Each sample covers 150 seconds on each side of its time. For each path, interpolate at the predicted delay. Give the hourly value and the local value equal weight. This allows for uncertainty in the opposing train's time. Beyond the last sample, return to the hourly value over five minutes.

The badge uses these exposures in the [station wait distribution](station-waits.md#opposing-traffic).

The earlier [crossing model](../tools/ridebook/rail_traffic.hpp) applies only to future passenger departures. It preserves the initial measured leg and the rider's boarding interval. For positive delay `d` in seconds, the trial gives each train equal priority. With exposure `L` and peak exposure `P`, the extra wait at motion percentile `u` is:

```text
180 × d / (d + 300) × max(0, L − 2u) / P   seconds
```

Zero exposure or an on-time release gives zero extra wait. The slower paths can wait longer. The median initially stays on the original course. A radio observation can change the weights on these same paths. Each path keeps the largest wait across calls. This limits the contribution of a single opposing train. A new measured position starts a new forecast.

The [synthetic test](../tests/test_rail_meets.cpp) kept the hourly traffic and delay fixed. A minute after the expected departure, the probability of still being at the station was 21.2% during an overlap and zero in a gap. These values test the calculation. The [energy replay](offline-flight.md) compared 11 recorded GPS returns on selected or confirmed trains, one provisional return and 47 fixed intervals. Both trials gave the original spread on every interval. Use this earlier trial as a host control.

### Test mapped signal positions

Use [main](https://wiki.openstreetmap.org/wiki/Key:railway:signal:main) and combined signals from © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL 1.0. The source way gives the valid direction. A distant signal can give advance notice. The index includes only main and combined signals with a known direction. The signal aspect stays unknown.

The [builder](../tools/ridebook/rail_signals.py) follows each source node pair into the rail graph. It retains the direction when the graph sorts the node IDs. The field builder follows the original node through line simplification. This keeps the signal on its own track.

The [trial](../tools/ridebook/rail_signals.hpp) uses the normal braking distance and an estimated 120 m from antenna to signal at rest. The position error and 100 m of offset uncertainty set the width of the match. The closest compatible signal supplies one factor. At maximum support, the odds of slow travel increase by a factor of 1.5. Within slow travel, the odds of a hold double. A missing signal has a factor of one.

Use the original sources of the field and European builds. Select a new output directory. Set `D` to the local cache. The Swiss extract supplies the node tags for the field graph. The Riviera rail extract already includes the tags.

```sh
export D OUT
sogotf --cpu shared --threads 1 --approx-execution-time 850 -- sh -ec '
  export OSMIUM_POOL_THREADS="$SOGOTF_THREADS" OPENBLAS_NUM_THREADS=1
  P="$D/venv/bin/python"
  E="$D/europe-rail-map/europe-geofabrik-261209"
  osmium tags-filter "$D/switzerland-260101.osm.pbf" n/railway=signal n/railway:signal:main -R -o "$OUT/swiss.osm.pbf"
  "$P" tools/ridebook/rail_signals.py field "$D" "$OUT/swiss.osm.pbf" firmware/atlas_pro "$OUT/field.sig"
  osmium tags-filter "$D/europe-rail-map/europe-261209.osm.pbf" n/railway=signal n/railway:signal:main -R -o "$OUT/europe.osm.pbf"
  "$P" tools/ridebook/rail_signals.py europe "$E/spool" "$E/rail.osm.pbf" "$OUT/europe.osm.pbf" "$OUT/europe.sig"'
```

- `field.sig` (FSG1) has 423 directed approaches in 918 bytes. Each 16-bit word stores a distance in 10 m units and a direction bit. The checks cover the field book and pilot path. Add `--signals "$OUT/field.sig"` to the offline energy test.
- `europe.sig` (SIG1) has 111,893 directed approaches in 447,648 bytes. Each 32-bit word stores the spool edge index and a reverse bit. The header includes both source hashes, the word count and a CRC. Keep `europe.sig` for future route builds.

The directional test changed the probability of a hold for a synthetic signal ahead. The opposite direction gave the original result. On ten recorded GPS returns the signal trial and the control had the same scores. Keep this trial on the host until recorded approaches support a weight.

### Use the line speed

The [speed sheet](../firmware/atlas_pro/speeds.bin) covers the 25 field lines and Zürich–Chur. It gives a limit in both directions for 1,698.5 of 1,715.2 route km. This sum includes shared track. The two limits differ on 33.5 km. For example, a 5.34 km section near Engelberg has a limit of 40 km/h in one direction and 45 km/h in the other.

Use the same local OSM extracts as the map build. Set `CACHE` to the field build directory. Use the field Python environment. Run these commands from the project root after you build `book.bin`, `year.bin` and `travel.bin`:

```sh
export CACHE
sogotf --wait --cpu shared --threads 1 --approx-execution-time 35 -- sh -ec '
  export OSMIUM_POOL_THREADS=1 OPENBLAS_NUM_THREADS=1
  python3 tools/ridebook/pack_limits.py "$CACHE" firmware/atlas_pro/speeds.bin
  python3 tools/ridebook/platform_tracks.py "$CACHE" firmware/atlas_pro/tracks.bin'
```

Check for `RIDE platform tracks ready` on USB. The [platform data](../firmware/atlas_pro/tracks.bin) uses the same journey and pilot checks as the speed sheet.

The [builder](../tools/ridebook/pack_limits.py) matches pairs of track vertices. It uses the original OSM nodes for Zürich–Chur and the simplified field graph for the other lines. It reads numeric [railway speed tags](https://wiki.openstreetmap.org/wiki/OpenRailwayMap/Tagging), converts mph to km/h and reverses the directions when necessary. A zero value means unknown. The badge checks the pilot path and journey book checksums at boot. Look for `RIDE speed limits lines=26` on USB.

1. At boot, [calculate the speed envelope](../tools/ridebook/line_limits.hpp) in each direction. Work backwards from each reduction to find the start of braking. Work forwards to limit acceleration after each increase.
2. Use the lower of the train speed and the line envelope at each position. For constant acceleration, squared speed changes linearly with distance. Split the curves at each intersection. Each piece takes `2 × distance / (entry speed + exit speed)` seconds.
3. Fit the cruise speed to the running time on the available track. Keep the extra time when the fastest feasible run exceeds the timetable. Apply the same envelope to measured restarts and to the short coast before a service match. A fresh GPS fix still supplies the observation.

The [field check](../tests/test_line_limits.cpp) sampled 2,340 distinct timed legs for 12–13 December 2026, including 1,146 in reverse. Positions changed by more than 10 m on 903 legs. The calculated running time exceeded the timetable by more than one second on 265 legs. Treat these differences as model conflicts. Check the actual route, speed tags and stop times before you infer a real delay. The SD-only rail tracker uses separate data.

### Compare paths for one service

For each available path, calculate the fastest running time `F` under the directional limits, acceleration and braking. Let `T` be the time from the published departure to the next published arrival. Use the original arrival before the dwell adjustment. The [path cost](../tools/ridebook/run_plan.hpp) is in natural log units:

- For `F ≤ T`, use `0.5 × (1 − F/T)`. This favours the slower feasible path by at most 1.65:1. Faster lines can have spare time for traffic.
- For `F > T`, use `min(3.4, log(1 + ((F − T)/(30 + 0.02 × T))²))`, with times in seconds. A large shortfall costs up to 30:1. GPS evidence can still support the path.
- Use zero cost for legs with unknown limits, approximate times or passing points.

Apply the cost once to the candidate's log likelihood for the current leg. Within 315 m of a call, compare the outbound legs. **From / To** sums the costs between the chosen calls to compare duplicate entries for one departure. A tie favours the longer section. The badge compares the routes in the onboard timetable. A selected service stays selected.

For example, IC1 704 on 12 December has 1,560 seconds from Olten to Bern. The fast line fits this time. The quickest run on the local line takes 1,922 seconds in the same model. The [replay](../tests/test_line_limits.cpp) starts with the local section active. The matching list and **From / To** each return one entry for IC1 704 on the fast path.

### Replay a full service date

Use [replay_rail_day.cpp](../tests/replay_rail_day.cpp) for a host check of the field timetable. The host uses the same service decoder, directional speed strips, station tracks and position distribution as the map. Each run represents one dated entry on one railway section. A train can appear on several sections.

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 100 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  app=firmware/atlas_pro
  x=$(mktemp -d)
  (cd "$app"; ld -r -b binary book_flash.bin -o "$x/book.o")
  g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -DH752_RAIL_BOOK \
    -Itests -Itests/atlas_fake -Itests/h752_fake tests/replay_rail_day.cpp \
    "$x/book.o" -Wl,-z,noexecstack -lz -o "$x/replay"
  "$x/replay" "$app" 20261213 board 300
  "$x/replay" "$app" 20261213 loss 300'
```

- `board` selects the train at the first call, one second before departure. It checks all five delay buttons. The last parameter sets the maximum step in seconds. The check includes the second before each regular departure. For the zero-minute delay, the table gives the count of predictions more than 1 km short at the published arrival. It also gives the largest shortfall and the service name.
- `loss` starts with one synthetic position and speed from the running curve. The position standard deviation is 8 m. The speed standard deviation is 0.5 m/s. Each trial starts 10 seconds into a leg or a multiple of the step after that. The leg must have more than 10 seconds left. The check compares the forecast with the original curve after 10, 60, 300 and 1,200 seconds on the same leg. Positive distances mean the forecast is ahead. The table shows the 10-second comparison. The summary gives all four intervals. Use `loss 1` for a one-second sweep.
- Both checks count a missing prediction, an invalid estimate, a backward median step or probability beyond a regular stop before departure. The last check uses the full distribution with a tolerance of one part per million. These checks test internal consistency. Use [recordings](#compare-forecast-horizons) for accuracy tests.

**13 December 2026, 300-second step:** The host checked 11,196 entries. The boarding test gave 795,112 predictions and 190,625 departure checks. The loss test gave 328,751 predictions and 36,311 departure checks. Both passed all four checks. At the end of 758 entries the zero-minute prediction was more than 1 km short. These include alternate paths for the same service. All entries on the three Gotthard sections, Ticino, Milano, Giovi, Ponente and Côte d’Azur finished within 1 km. A second check compared the same leg 60 seconds after a synthetic fix. In 3,825 of 53,944 cases the median differed by more than 100 m from the original profile. The baseline starts a new transition towards cruising speed. This can change the acceleration even when the observation agrees with the departure curve.

The field app `8d4c3d6` and the European app `f97bb89` include the change from host trial `1aafbcf`. It keeps the departure acceleration when the speed agrees. For a speed difference `dv` in m/s it blends the two transition times. The weight on the departure curve is `1 / (1 + (dv / 2)²)`. This test uses one speed measurement. When a measured pace is available, the badge uses the pace model.

| 300-second step | Baseline | Host trial |
| --- | ---: | ---: |
| 10 s: difference over 25 m in 58,488 comparisons | 70 | 0 |
| 60 s: difference over 100 m in 53,944 comparisons | 3,825 | 0 |
| 60 s: largest difference | 483.5 m | 61.9 m |
| 300 s: difference over 100 m in 20,363 comparisons | 407 | 0 |
| 1,200 s: difference over 100 m in 3,759 comparisons | 60 | 0 |

This sampling favours early departures on short legs. The masked Walensee medians below stayed the same in the trial. A field comparison needs independent observations near departure.

**One-second sweep, 13 December 2026.** Both versions produced 66,534,421 estimates. All 6,776,189 departure checks passed in each run. Each row compares the predicted median with the uninterrupted synthetic run on the same leg. Adjacent starts share most of their trajectory.

| Gap | Comparisons | Baseline over 100 m | Trial over 100 m | Largest difference, baseline → trial |
| --- | ---: | ---: | ---: | ---: |
| 10 s | 11,957,051 | 0 | 0 | 34.0 → 19.1 m |
| 60 s | 10,078,413 | 25,341 | 0 | 483.5 → 61.9 m |
| 300 s | 4,321,607 | 1,924 | 0 | 240.6 → 61.9 m |
| 1,200 s | 933,313 | 120 | 0 | 121.4 → 61.9 m |

The 60-second comparison gave 515,045 differences over 25 m with the baseline and 53,149 with the trial. The trial uses an ideal last fix. Use real measurements to check the response to speed errors.

### Compare forecast horizons

The [offline masked replay](offline-flight.md#hide-gps-to-test-a-longer-prediction) freezes the service, timetable, observations and forecasts at the start of each interval. The scored error is the distance from the predicted map point to the returning raw GPS observation. It can expose a wrong branch. A return outside a timetable path still contributes an error.

These are **synthetic controls** from the 21-minute Walensee receiver trace with automatic train identification. Each column gives median position error in metres on the same intervals.

| Time hidden | Scored intervals | Previous model | Curve, 60 s dwell | Curve, 30 s dwell | Hold track position | Last speed along track |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 30 s | 38 | 15 | 31 | 16 | 542 | 9 |
| 2 min | 9 | 105 | 342 | 128 | 2,101 | 773 |
| 5 min | 3 | 349 | 747 | 215 | 6,010 | 4,446 |

The [trace generator](../tools/field_atlas/make_gps_replay.py) uses ramps of up to 24 seconds and a minimum dwell of 25 seconds. The 30-second estimate reduced the error at all three horizons relative to the 60-second estimate. The two estimates apply only to [calls with equal times](offline-rides.md). The five-minute result has three examples. Use independent rides to assess the transition from measured speed to timetable speed. The [Davos and pilot tests](../tests/test_flight_mask.cpp) also cover a scheduled dwell, an unexpected stand, a return on a different line and a rider correction entered during a mask. A change to a hidden observation leaves the forecast that preceded it intact.

## Which stops appear on the map

The map places passenger calls from the rider's selected train, the identified train, or its best guess first. The next call gets the first label slot. Other calls compete in order of proximity to that call in the timetable. The renderer then fills free space with ordinary map labels. It reads station coordinates and names directly from the loaded timetable section. A change of service or next call updates the labels on the same map. A clear patch behind each service label keeps the letters legible over contours. The map reserves room for the train symbol, footer and location control. See the [Airolo terrain preview](../examples/field-atlas/switzerland/ir26-priority.png).

## Other inputs: a rough fix and a rider hint

Keep the original time, source, uncertainty and ride ID with each observation. A weak measured position can restrict several possible trains at its observation time. An estimated position from the receiver and a complete RF blackout describe receiver state. Keep them as separate observation types. Use one receiver epoch once. A lost fix and a fade from that same epoch share a cause. On the SD card, append observations in time order. In RAM, keep the recent window and summaries of earlier delay and station evidence. Clear the active hints on a trip reset.

The present NMEA parser caps its HDOP-based position error at 40 m. The recorder also has a narrow rail alignment test. Keep that test for measured station stops. Give coarse positions their own uncertainty and route search. The [host passage trial](../tools/ridebook/coarse_passage.py) intersects a measured error circle with **all** parts of a candidate's railway. It compares each intersection with scheduled time, including station dwell. Two passes of a loop give two distinct timing intervals. For a synthetic 160 km/h service, a 1 km radius contributes 22.5 seconds of along-track timing uncertainty in each direction. The timetable's running-time error adds to that spatial term. Near a platform, the possible passage spans the arrival and departure. This trial runs on the host.

Use [From / To](offline-rides.md#choose-a-train-before-the-first-fix) to give the badge a station and a delay. Each selection replaces the previous hint. The [IR27 replay](../tests/test_boarding.cpp) finds train 2483 at Olten with **0m** and again one hour later with **+1h**. The trip recorder uses measured arrivals, departures and speeds.

The [rider hint trial](../tools/ridebook/ride_hint_trial.py) accepts names or station IDs. It runs offline on the host. For example, `arthgold` offers Arth-Goldau and Arth-Goldau RB. Select the intended station. It checks the ordered passenger calls in each original dated trip. With one station, it uses the appropriate service terminal for the other end. It keeps repeated visits and shows how many services tie. A signed delay hint gives a time range at its original entry time. The score grows softer as that observation ages. The trial lists services that support the supplied stops; the automatic matcher remains separate. The signed delay control remains a host experiment.

```sh
python tools/ridebook/ride_hint_trial.py "$CACHE" --board 'Arth-Goldau' --alight Locarno \
  --at 2026-12-11T13:30:00+01:00 --delay-min 0 \
  --ranks "$HOME/projects/departures/make_station_list/friendly_stations_with_distance.json"
python tools/ridebook/coarse_passage.py 20261213 'IC 633' --line Ponente \
  --at 2026-12-13T11:00:00+01:00 --fix 7.784 43.826 --radius 1000
```

The first example gives two equally compatible trains at 13:30: **IR26 2319** and **IR46 2421**. Both serve the rider's stops in order and could be carrying the rider on time. A second replay with a one-hour delay hint between Milano and Ventimiglia kept **IC 633** in the list at 11:57, after its published 11:04 arrival.

The second command places a synthetic 1 km circle around Sanremo. Its scheduled passages imply **17.3 to 20.6 minutes late** under the leg interpolation model. A candidate on another track gets its own comparison. Platform identity and measured dwell each need separate evidence.

## Research and choice of model

[Heirich, *Bayesian Train Localization with Particle Filter, Loosely Coupled GNSS, IMU, and a Track Map*](https://elib.dlr.de/104268/1/2016_TrainLocalization_Heirich_HindawiJournal.pdf) keeps alternative track paths and uses a Kalman filter for continuous motion within a path. This separation is useful at a junction: the average of two track positions can fall between the tracks. That experiment had a train-mounted IMU. The badge has neither its measured odometry nor its reported accuracy.

[OneBusAway's inference engine](https://github.com/camsys/onebusaway-nyc/wiki/Inference-Engine) models trip assignment, journey phase and motion separately. It uses a broad, heavy-tailed likelihood for schedule deviation. The badge has a small local set of dated trains. It can evaluate that set directly instead of sampling thousands of particles. A new station measurement can support a persistently late train over a punctual train with the wrong stopping pattern.

[Spanninger, Trivella and Corman, *Approaches for real-time train delay prediction*](https://doi.org/10.3929/ethz-b-000420036) distinguish prediction inputs, horizons and the way a forecast changes as observations arrive. This supports evaluating delay at several horizons. It does not supply badge-specific noise constants. An hour of known lateness and an hour-old speed need separate error models.

## Validate the estimate

Use recorded fixes as withheld observations. Mask contiguous windows of 30 seconds, five minutes and an hour. Start each prediction with evidence from before that window. Compare along-track error, speed error, stop timing, false tunnel votes and the proportion of hidden fixes inside each predicted interval. Separate open platforms, long tunnels, transfers, parallel tracks, delayed expresses and locals. Keep the true train number separate from the blind matcher. Check the first real fix after reacquisition. Use different rides to tune and evaluate the settings. See [field tunnel checks](field-gnss.md) for the observed summit crossing and for the limits of radio evidence.
