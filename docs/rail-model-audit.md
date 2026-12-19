<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Audit the train position model

14 December 2026. Target: `h752_europe` with the SD timetable and map.

## Follow one observation

1. Read the measurement time. The badge uses the receiver epoch. The phone sends its clock and the age of its position.
2. Form a set of dated trains and routes. A rider selection fixes the train and date. It can leave several tracks possible.
3. On each route, propagate the last measurement or rider observation to the new time. Include running, braking, calls, dwell, and possible holds.
4. Calculate the likelihood of the observation on each motion cell. Use the integral over the cells to update the odds of that route.
5. Update the conditional distribution inside each route. Project it to the display time. Keep the receiver history separate from the drawing.
6. Draw the median on the most probable retained route. Project the other paths using their own rails. Use the same cells for the width of the band and the evidence screen.

For the host trial, use the [railway turn likelihood](rail-turns.md#predict-a-signed-turn) on the same cells.
This trial tests the phone gyroscope against each possible route and motion.

### Apply a late observation

Use the receiver and UTC millisecond as the observation key. Distinguish the last trip tick from the last position estimate.
The trip clock advances with new epochs. A new measurement can move the median in either direction.
Before identification, replay the local graph from the checkpoint before the observation.
On a timed route, [replay recent reception events](rail-reception.md#apply-a-delayed-position) around the measurement time.
Use the existing trajectories for earlier evidence.
Before the current anchor, approximate the earlier position on each trajectory from its speed and speed variance.
For lag `t`, speed variance `V` and acceleration scale `a`, the displacement variance is `t² (V + a² t² / 3)`.
Doppler constrains displacement through the covariance `t (V + a² t² / 2)`.
Tune `PositionNoise::lagAcceleration` and `phonePower` with held-out journeys.
The approximation loses details of earlier braking and station holds. Check the errors close to stops.

### Combine observations

For a hypothesis `i` (train, route, departure phase and motion cell), the intended update is:

```text
prior[i] = sum_j P(i now | j before, elapsed time) * posterior[j]
log mass[i] = log prior[i] + sum_g power[g] * log P(observation group g | i)
posterior[i] = mass[i] / sum_k mass[k]
```

A group can contain correlated observations. For example, a sky report describes one reception environment.
A low satellite count and a low count of strong signals share one likelihood.
A second report from the same carriage gets less weight. A repaint has zero observation weight.

This is a finite approximation. Each conditional path has 24 motion cells.
A change of variable moves the cell boundaries with the train. Station waits can map several cells to the same point.
A precise fix can start a new local grid. That step compresses the old distribution.
The timetable shortlist and the graph search still limit which hypotheses can enter the sum.

### Check the evidence contract

Run `python3 tests/test_evidence_contract.py` with a C++17 host compiler.
The Europe card and unified map checks also run these tests. The inputs are synthetic.

For each new source, test the effect of zero weight, weak evidence and strong evidence.
Test a missing report separately from a report of zero signals. Check recovery after contrary evidence.
[PhaseLikelihood](../tools/ridebook/ride_session.hpp) supplies positive, finite likelihoods for both motion laws.
The identity is one. The filter checks the whole observation before it changes the cells.
Only the prior can exclude a phase. The filter retains the log odds when a projected probability rounds to one.
It sums the log evidence before rounding the timetable rank.

The regression test gives one phase 90 successive votes of 4:1. It then reverses the votes.
The original implementation left that phase at 100%. The revised filter recovers the original 25% probability.
A second test applies 1,000 likelihoods of 1.0005. The cumulative rank change is 300 units.
Rounding each change separately gave zero. The [train test](../tests/test_rail_identify.cpp) repeats the check across 20 fixes.
The [phone replay](../tests/check_phone_orbits.py) checks every saved GPS subframe against the original phone bytes.

## Where the estimates come from

The firmware paths below start in [firmware/atlas_pro/src](../firmware/atlas_pro/src).
The common model paths start in [tools/ridebook](../tools/ridebook).

| Input or output | Code | Treatment and controls |
| --- | --- | --- |
| Badge position and speed | `main.cpp::observeFix`, `ride_fix.h`, `card_device.inc::cardObserve` | Keep measurement time, position, uncertainty, velocity and course. A missing speed stays unknown. Coalesce parts of one receiver epoch. |
| Bluetooth position | `phone_assist.h::Reply`, `phone_device.inc::receive`, `position_factor.hpp::PositionNoise` | Use the phone's 68% radius, converted to per-axis error, plus a 5 m floor in quadrature. Apply at acquisition time. The extended frame admits large radii. Type 19 records delivery. |
| Dated train search | `card_motion.h`, `card_schedule.h`, `station_search.hpp`, `card_journey.h` | The moving index scores direction, lateral offset and timetable overlap. Station search scores delay and change of delay. Treat station costs as a Laplace approximation. `BranchNoise` sets the scale. |
| Train and route odds | `card_passage.h::RouteOdds` | Use the shortlist scores once. Replay the starting fixes inside each train. Later positions, tunnel reports and terrain contrasts change the odds by their marginal likelihoods. A route can recover after its displayed weight rounds to zero. |
| Horizontal fix | `card_passage.h::update`, `position_factor.hpp` | Integrate a heavy-tailed likelihood over the actual cells. Tune map error, tail, correlation time and the recovery prior. A loop or broad fix can change cell weights without selecting a single nearest crossing. |
| Speed during a broad fix | `rail_fusion.hpp`, `rail_density.hpp::CellSpeeds`, `position_factor.hpp` | Retain speed moments on the same cells. Include within-cell variation and independent velocity variance. Tune speed error and power. Missing Doppler gives a factor of one. |
| Clock and delay | `run_plan.hpp::SchedulePrior`, `rail_clock.hpp`, `rail_belief.hpp` | Five minutes early and one hour late bound the central prior. Each side has half the probability. Fit a separate delay process. `ClockNoise` sets drift, event, platform and running variance, outlier mass and disruption floor. |
| Rider input | `card_journey.h::fromStation`, `rail_fusion.hpp::boardingClock` | Treat a station and its relation as a dated observation. Propagate its delay interval. A later real fix can move the train. The rider owns the identity until clear or reset. |
| Motion and line limits | `rail_fusion.hpp::fieldMotion`, `rail_kinematics.hpp`, `leg_speed.hpp` | Integrate velocity covariance. A Doppler conflict changes the probability that the speed sheet applies to this leg. Keep acceleration, braking and scheduled calls in both cases. The fast quantiles carry the alternative. |
| Station and traffic | `rail_evidence.hpp::StandFilter`, `rail_traffic.hpp`, `rail_fusion.hpp::prior` | Compare continued stand, new stand and motion. Use position error, displacement, speed, report spacing and persistence. Weight planned dwell and open-line explanations by platform overlap. Actual visit logging has its own confirmation rule. |
| Tunnels and screening | `rail_radio.hpp`, `portal_factor.hpp` | [Learn the open-track rate](rail-reception.md) for each receiver and leg. Integrate portal uncertainty with each cell. Tune count weights, survey duration, portal error, screening probability, memory and correlation time. Missing reports supply zero evidence. |
| Phone ranges | `phone_orbits.hpp::RangeNoise`, `phone_fusion.h` | Fit one clock and one drift per group. Tune the code scale, signal-strength penalty, rate scale, temporal correlation, height error and tail. Score both routes and each dwell phase. |
| Phone sky | `phone_fusion.h`, `phone_device.inc`, `flash_skyline.h` | Tune the phone reception law separately. Use the same portal exposure and terrain contrast. An explicitly untracked direction has a small negative weight when other satellites have reception. |
| Terrain shadows | `flash_skyline_device.inc`, `card_skyline.h`, `rail_view.hpp` | Freeze the live cells while reading horizons. One panel supplies a bounded directional contrast. Tune strength, spatial and temporal correlation, portal blur and loss of resolution with cell width. |
| Graph before train acquisition | `card_network.h`, [tracker.hpp](../tools/field_atlas/tracker.hpp), `rail_display.h::network` | Use `TrackNoise` to tune heading, velocity error, acceleration and continuity. Add the predecessor probabilities on each directed edge. Include the variance between histories. During a gap use the rail motion covariance. Each component has its own axis. |
| Marker, evidence and band | `main.cpp::positionAt`, `rail_display.h`, `position_evidence.h`, `band_profile.h` | A visible marker requires positive posterior mass. The timed position must equal the route median. A service with missing geometry stays unresolved. A measured [diversion](#follow-a-diversion-on-the-same-train) can add support on the local railway. Centre, speed confidence and redraw cadence are display decisions. |
| Camera and power | `card_device.inc::cardAhead`, `cardEndurance` | Read a future projection for framing and wake planning. A partial set blocks a confident route sleep decision. Camera and wake choices supply zero location observations. |

## Integrate a GPS fix along the railway

Each moving cell contains a uniform density in distance. The badge splits the cell at each stored bend.
For a straight segment, let `x` be the signed distance from the closest point on its extended line.
Let `d` be the perpendicular distance. The spatial likelihood is `(A / (A + d² + x²))²`.
Here `A` is the tail parameter times the observation variance.
Scale `x` by `1 / sqrt(A + d²)`. The integral then uses the primitive
`(atan(u) + u / (1 + u²)) / 2`. Weight segment means by their lengths on the route.
A stationary atom uses the point likelihood. Each cell retains its own speed likelihood.

For a delayed fix, move the interval back by the expected travel distance.
Scale the along-track residuals with the variance of that displacement.
Both calculations use the [same integral](../tools/ridebook/position_factor.hpp) on the retained path.
These operations use RAM only.

In a simulated night train passage, a 12 m fix fell near the edge of a 418 m cell.
The previous three samples per cell gave the correct service a likelihood of 0.000835.
A second service with a 1.26 km forecast error got 0.003015.
A reference calculation at two-metre spacing gave 0.001600 and 0.001497 respectively.
The [evidence test](../tests/test_evidence_contract.cpp) compares the formula with a numerical integral.
It also moves a cell boundary across the peak and checks the total evidence.

## Follow a diversion on the same train

A selection fixes the train identity. Its inferred geometry can still be wrong.
Use the railway graph already loaded for the measurement. Keep the train, service date and timetable clocks.
For one service with one or two resident alignments, add a local railway alternative.

1. Match the graph residual to the same receiver and measurement time. Measure it before extrapolation.
2. Compare that residual with the smallest lateral distance to the service alignments.
   Use the entire stored leg, including sections far from the predicted position.
3. Update [the alignment odds](../tools/ridebook/position_factor.hpp) once per new measurement.
   A dwell, a page draw or a gap alone leaves these odds unchanged.
4. Keep each conditional distribution on its own rails. Combine the masses before drawing the band or saving a forecast.
   Use the median on the preferred railway. Show the destination while the local railway leads.
5. On a return to a planned path, use the surviving service clock and the new observation.
   An explicit train change clears the old alignment evidence.

For a lateral distance `d`, use the integrated kernel `L(d) = (1 + d² / (tail × V))^(-3/2)`.
`V` includes the observed variance and the map variance. Use the best planned distance for the set.
The alternative has a search penalty `sqrt(V / (V + searchM²))`.
Raise the ratio of these likelihoods to the measurement power. Include the receiver correlation and source weight once.
Use this ratio for the choice of alignment family. Within each family, retain the conditional paths.
The initial trial uses a diversion prior of 0.001, a 1,500 m search scale and 600 s memory.
The transition towards the prior uses the time between observations.

Two inferred routes can share long sections. A train can follow parts of both.
For a new position, mix a fraction `newSegment × (1 − exp(−elapsed / memoryS))` of the original route prior
into the conditional route weights. The initial setting for `newSegment` is 0.01.
This permits recovery even after many fixes on an earlier section. Preserve the odds between different services.

The six display slots include all timetable phases. Use the remaining slots for the strongest local tracks.
Mark a truncated set partial. Keep local probabilities below 0.0001 in the estimator between observations.
Omit their display axes and renormalise the displayed law. This bounds the omitted mass for that step.
The [SD test](../tests/test_europe_badge.cpp) checks the selected key, camera, ribbon, recorded mass, receiver gap and return.

### Night train replay, 17 December

On service 5772 the 00:55:29 UTC phone position had 8 m estimated uncertainty on the badge.
It lay about 19 km from both inferred routes. The graph placed it about 4 m from a railway.
At 02:50:43 a new observation favoured a planned alignment again.

Replay the 74 badge position records between Marseille and Paris against the same timetable edition.
Use the withheld phone positions at the original forecast times. Both host runs use position records alone.
The original badge also used other evidence. Distances are in map metres.

Compare models by [mean energy score](offline-flight.md#score-the-position-distribution) on the same measurement times.
Report coverage and partial forecasts with the score. Use marker errors for display diagnostics.

The last four columns show the observed percentage of reports in each [predictive disk](offline-flight.md#score-a-frozen-european-forecast).

| 00:45–02:45 UTC, 122 comparisons | Mean energy score | 50% | 80% | 90% | 95% |
| --- | ---: | ---: | ---: | ---: | ---: |
| Recorded badge | 43,985 m | 0 | 0 | 0 | 0 |
| Host: original alignment policy | 44,311 m | 0 | 0 | 0 | 0 |
| Host: section transitions and local railway | 3,405 m | 23.8 | 27.9 | 32.0 | 36.1 |

Use [the badge projection and scorer](../tools/ridebook/energy_score.hpp) for each host forecast.
For the baseline, set `BranchNoise.newSegment` and `BranchNoise.alignment.power` to zero.
Score all retained weighted map points, including the other routes and platform tracks.
Use the phone radius divided by 1.5096 as the per-axis receiver error in both terms.
All 122 pairs had complete forecasts. The largest time difference was 497 ms.
The new score was lower on each pair. The local railway led at 110 of these times.
Across the Marseille–Paris leg, 472 of 477 pairs had complete forecasts in both runs.
Their mean scores were 13,056 m and 1,877 m. Coverage at 90% increased from 23.3% to 38.1%.
Five new forecasts had partial support. Each run produced all 477 forecasts.

The marker uses the median along its preferred railway at each time.
Measure its map distance to the paired phone position. Take the median and maximum of these distances across times.
These statistics describe the marker. Several different probability distributions can give the same marker.

**Earlier check with a travel allowance.** Centre a disk on the marker. Take the radius that contains 95% of the projected mass.
Add the 95% receiver radius and a travel allowance of 125 m/s times the absolute time difference.
Under the model, this expanded disk should contain at least 90% of the phone positions.
This larger disk contained 45 of 122 observations. The standard 90% predictive disk contained 39 of 122.

### Where the train runs out of track

Select the 110 times when the local railway led in the host replay at `9d120f0`.
Keep these times fixed for each trial. The [tracker](../tools/field_atlas/tracker.hpp) limits forward travel to 70 seconds of motion.
The [map estimate](../firmware/atlas_pro/src/rail_display.h) applies this limit to the range of possible positions too.
The [motion law](../tools/ridebook/rail_fusion.hpp) places excess probability at the ends of that range.

| Local railway, time since last fix | Pairs | Mean energy score | 50% | 80% | 90% | 95% |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Up to 70 s | 40 | 54 m | 72.5 | 82.5 | 92.5 | 100 |
| Over 70 s | 70 | 5,036 m | 0 | 0 | 1.4 | 2.9 |

Check if any retained track position could explain the observation.
Sample every cell with positive probability at intervals of 5 m or less. Include alternative platform tracks.
Allow the 95% receiver radius, 125 m/s times the absolute time difference and 5 m for sampling.
All 40 recent observations had a possible position within this distance.
Of the 70 later observations, 60 were outside this distance. For 51, the gap exceeded a further kilometre.

**Host experiments.** Apply these changes in sequence to the same 70 later forecasts.
All 70 forecasts were complete in every trial.

| Cumulative change | Mean energy score | 50% | 80% | 90% | 95% |
| --- | ---: | ---: | ---: | ---: | ---: |
| Allow motion for the full gap | 3,476 m | 18.6 | 27.1 | 32.9 | 35.7 |
| Continue at a junction with one forward exit | 2,950 m | 30.0 | 38.6 | 44.3 | 47.1 |
| Expand the graph window | 2,275 m | 40.0 | 47.1 | 52.9 | 57.1 |
| Select the straightest forward exit at each remaining fork | 1,240 m | 54.3 | 58.6 | 61.4 | 62.9 |

For the first trial set `UnassistedSeconds` to 86,400. The leading trajectory still reached a limit at 47 of the 70 times.
It reached the edge of the loaded graph 19 times. It reached a junction 28 times.
At 20 of those junction observations, only one exit pointed forward.
Use a positive dot product with the incoming direction for this diagnostic.
For the larger [graph](../firmware/atlas_pro/src/card_network.h), try a half-width of 24 km with 65,536 vertices and 62,000 links.
Keep the original centre offset and the 4 km limit on the refresh window.
The last trial chose one branch to measure the cost of stopping at a fork.
It still missed 27 of 70 observations at 90%.

### Propagate the train through a junction

The [card graph](../firmware/atlas_pro/src/card_network.h) supplies the measured position, direction and velocity on each candidate rail.
The [branch model](../tools/ridebook/rail_fan.hpp) starts each query at the observation time.
The 70 s limit controls speed confidence. The movement model uses the full elapsed time.

1. Propagate position and velocity uncertainty with the rail motion model.
   For a dated train, use the distance and running time between calls as a weak pace prior.
   Integrate the speed transition to get travel distance. Apply the acceleration and braking limits.
   A persistent error in cruise speed adds variance in proportion to the square of the integrated transition time.
2. Follow connected edges to the next junction. Retain the incoming track through a merge.
   At a fork, distribute the incoming weight in proportion to `exp(−cost)` over the exits.
   Direction change, speed, track class, crossovers and direction towards the next call contribute to the cost.
   Use `TurnNoise` to change the relative weights and the speed memory.
   Split only the mass that has reached the junction. Store the common approach once, on the most probable exit.
   Calculate median progress across the exits from the leading measured track.
   This keeps an approaching train at the same distance when its leading tail reaches a switch.
3. Keep up to six paths across all scheduled phases and local tracks.
   After both distributions pass a merge, combine small distance differences on the same directed edge.
   The limit is one central motion cell. Retain the variance between the incoming paths.
   Use the same path coordinates for the map, the evidence page and the recorded points.
   A camera query can reuse geometry. Each query calculates the weights from the observation.
4. When a path approaches the edge of the graph, request the next window from the SD task.
   While the read is pending, retain the probability up to the edge. Count the rest as omitted mass.
   A physical track end can have a point mass. A storage boundary only limits the available geometry.

Use the [masked gap test](offline-flight.md#check-graph-motion-during-a-receiver-gap) to compare the motion laws on other journeys.

Check timing uncertainty separately where the track was available.
Outside the two-hour interval, 292 of 350 complete forecasts had a possible position within the distance allowance.
The 90% disk covered 40.3% of the 350 observations. Check motion noise and shared errors before tuning the weights.
These observations come from one journey and share a phone receiver. Use separate journeys for validation.

### Branch replay results

Compare `9d120f0` with `63e699d` on the same 110 local railway forecasts above.
Each host query completed pending track reads. All 110 forecast times had a result.
The status column describes the new forecast. The old model marked all 110 as complete.
Each pair of numbers gives the old and new results. Coverage is in percent.

| Age | Status | Pairs | Mean energy score (m) | 50% | 80% | 90% | 95% |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Up to 70 s | Complete | 35 | 51.9 → 52.3 | 74.3 → 68.6 | 82.9 → 80.0 | 91.4 → 94.3 | 100 → 100 |
| Up to 70 s | Partial | 5 | 67.1 → 44.2 | 60 → 80 | 80 → 100 | 100 → 100 | 100 → 100 |
| Over 70 s | Complete | 30 | 3,079 → 346 | 0 → 73.3 | 0 → 73.3 | 0 → 83.3 | 0 → 86.7 |
| Over 70 s | Partial | 40 | 6,504 → 1,251 | 0 → 52.5 | 0 → 65 | 2.5 → 65 | 5 → 70 |

Across the 70 longer gaps the mean known omitted mass was 16.4%.
At 65 of these times a retained track position fell within the distance allowance. The previous count was ten.
The 90% disk covered 51 observations. This still leaves substantial overconfidence.
Across the full leg, 423 pairs had two complete forecasts. Their mean score changed from 1,280 m to 1,086 m.
Their 90% coverage changed from 41.1% to 47.3%. The other 54 pairs had a partial forecast in at least one run.

**Separate journey.** Run the [masked gap test](offline-flight.md#check-graph-motion-during-a-receiver-gap) from 15:04 to 19:07 UTC on 13 December.
This test uses the rail graph alone. All 70 targets had forecasts in both runs.
The 39 complete pairs and 31 pairs with a partial trial forecast give these results:

| Gap | Status | Pairs | Mean energy score (m) | 90% coverage | Mean trial mass omitted |
| --- | --- | ---: | ---: | ---: | ---: |
| 30 s | Complete | 17 | 99 → 52 | 70.6 → 76.5 | 0% |
| 30 s | Partial | 2 | 100 → 48 | 50 → 100 | 7.5% |
| 120 s | Complete | 11 | 998 → 417 | 36.4 → 63.6 | 0% |
| 120 s | Partial | 6 | 693 → 496 | 16.7 → 33.3 | 16.7% |
| 300 s | Complete | 8 | 3,151 → 1,662 | 25 → 25 | 0% |
| 300 s | Partial | 11 | 3,326 → 2,208 | 27.3 → 54.5 | 14.9% |
| 600 s | Complete | 3 | 3,860 → 4,776 | 33.3 → 0 | 0% |
| 600 s | Partial | 12 | 6,875 → 4,597 | 25 → 41.7 | 21.7% |

The three complete ten-minute forecasts regressed. Check station holds and changes of running speed during long gaps.
The twelve partial ten-minute forecasts requested 56.6 pages on average. The control requested 17.4.
These are host page requests. Measure power on the badge.

## What remains discrete

Keep these distinctions when changing a threshold:

* **Data integrity and rider intent.** Check packet identity, clock order, coordinates, file identity, track connectivity and service day. Preserve rider selection. Keep the scheduled release of a compulsory call as a physical constraint. A passing point has a different rule.
* **Acquisition.** [Satellite assistance](phone-assist.md#collect-orbits-on-the-badge) can send an early fix and a final observation. A good cache entry up to five seconds old can finish a search. Version 1.10 sends older entries with a 32-bit age. The signed tick order covers 24.85 days. Earlier observations retain their UTC in the journal. GPS L1 range updates need two matching orbits and an active timed path.
* **Candidate generation.** The [moving search](#start-with-one-moving-fix) uses a measured course or two positions 8–35 s apart. Its speed, distance, time and read limits can miss a credible service. Station search uses a 450 m area, a limited time window, a publisher preference and confirmed visits. A missing proposal gets zero posterior mass. Measure proposal recall separately from the score conditional on a correct train.
* **Resident space.** Keep two geometries: either two trains or two routes for one train. Keep all the picker rows available from the index. Mark omitted routes or trains as a partial set. The weights on that set are conditional. Each window holds up to 48 calls and 4,097 vertices per branch. Reloading a window can lose older evidence.
* **Resolution.** The curve search expands to 750 m. It coalesces nearby crossings and uses a 90% dominance test for re-gridding. The service projection previously had another 400 m rejection. A broad observation can still score existing cells outside the search radius. A new grid can lose a competing mode. The motion prior uses finite quantiles and a reachable rail envelope.
* **Graph acquisition.** The card graph has six candidates, a 64-visit search budget per measurement and an 80-observation replay history. Remote tracks use heading, distance and confirmation gates. The forward search can store 256 road slots and 8,192 edge steps. It can supply the local alignment of a dated service.
* **Observation history.** The journey retains 80 measurements. A new branch can replay up to 48 sky reports from five minutes. Active paths carry their accumulated likelihoods. The skyline task samples at most 32 sites per branch. It skips very small cell masses, coalesces sites within 60 m and needs a usable contrast. Charging, sleep, timeouts and the SD read budget affect the sampling process.
* **Model approximations.** The call classifier, stop journal, pace history and geometry search retain decision rules. Traffic restrictions and speed-sheet errors share ordered motion quantiles. The model approximates their correlation. The graph and the service search still have separate proposal rules. Treat the full system as a bounded filter with a partial hypothesis set.

## Start with one moving fix

[MovingSearch](../firmware/atlas_pro/src/card_motion.h) uses the measurement time for each search, including cached fixes.
A speed of 12–450 km/h and a measured course can start a search.
Two positions with sufficient displacement can supply the direction instead.
The search uses one direction per observation. Both measurements can have common errors.
The course factor is `exp(k × (cos(error) − 1))`. The graph model supplies `k` from speed.
A reverse course retains some support. Set `TrackNoise.headingCost` to zero to test the search with the course factor disabled.

The index interpolates time along each leg. `PassageNoise` sets the uncertainty in this time.
The default radius is 30 seconds at the calls. At the midpoint it increases to 15% of the leg time for long legs.
The search integrates the timetable prior over this interval.
For a disruption, `ClockNoise` supplies a small likelihood floor. After one hour of delay, this floor decreases by a factor of e every ten minutes.
The search covers 99% of this extra exponential tail after scheduled arrival.
It reads each departure list once across the applicable service dates.
The motion index can read up to 544 pages of 4 KiB. This equals the payload cache capacity.
The search keeps the best 256 dated keys across all tables.
A later curve can return a key to this set with a better score.
The list count refers to retained keys. An incomplete read preserves the previous list.

### Use the change in delay between fixes

Each retained key has a weight, a passage delay and an interpolation radius.
The next search compares two cases:

1. The rider can be on a new service. Use the timetable prior for its delay.
2. The rider can still be on the same dated service. Use its previous weight and the likelihood of the change in delay.

Add the two contributions. Multiply by the current spatial and direction likelihood once.
[PassageNoise](../tools/ridebook/rail_clock.hpp) uses the drift and broad error model in `DelayState`.
The new-service component lets a previously weak candidate recover.
The default change probability is 0.02. The continuity term decays with a time constant of 12 hours.
Positions close in time share errors. Use a 30-second correlation time.

Two interpolations on one long leg share much of their timing error.
For successive radii `a` and `b`, the independent variance is `V = (a² + b²) / 3`.
On the same leg, use `V × P² / (V + P²)` with `P = paceFraction × elapsed seconds`.
This limits the error in the change in delay. The default pace fraction is 0.30.
The clock then adds its drift and event variance.

Commit the new weights on a successful first page. Paging preserves them.
A trip reset or a new timetable edition clears them.
The two route windows use the best available service and a competitor. Their search scores supply the initial odds.
For a moving search, prefer a different public departure in the second window.
Two publishers can agree on the service, endpoints, times at the endpoints, call count, sequence,
current and next station and current departure. Their arrival times can still differ.
In this case, look for a different departure on the first page. Keep the second publication as a fallback.
This allocation uses only the rows already in memory. Keep each key and score in the search and picker.
The position distribution stays partial when other candidates remain.
Each path then uses the original observations to calculate position.
If the two services change order, the badge retains the evidence on each path while both windows cover the calls.
A manual selection fixes the service. Only a measured visit adds to the dwell log.

### Check a moving marker with missing speed

Near Wimbledon on 17 December, the badge retained 256 keys.
The forecast at 15:11:06 UTC held keys 67398809 and 987005. Both describe SW783900.
A replay with the same card and first moving fix returned these keys in the first two places.
The two records have the same 24 station names in order. At Earlsfield the arrival times differ by 30 seconds.
With the new allocation the windows held SW783900 and SN523900. The first train stayed the same.
The first Portsmouth Harbour service via Woking ranked seventh.

At 15:11:01 the continuous phone recording put the rider within 30 m of Wimbledon at about 120 km/h.
The phone reported 69 m accuracy. The badge's latest position observation was 163 seconds old.
The badge projected a stopping train at about 53 km/h, 2.45 km from Wimbledon.
The previous footer hid speed on every partial distribution.

[MapEstimate](../firmware/atlas_pro/src/rail_display.h) can now show the displayed train's estimated speed,
rounded to 5 km/h, while the shortlist is incomplete. Keep the uncertainty dot and the uncertain speed flag.
The estimate describes the current train hypothesis. Use the independent phone trace to check that hypothesis.

The [SD test](../tests/test_europe_badge.cpp) starts near Clapham Junction with one synthetic position.
Check two distinct services, a refresh without card reads and a manual selection of the other publication.
The two windows still cover only part of the list.

Proposed test: compare the receiver speed with each service's speed and stopping pattern before allocating the windows.
Account for the same speed in the direction model and the subsequent position update.
Use held-out runs to measure the effect on service recall.

### Check the list against a delayed train

The 13 December recording supplied 287 moving phone fixes on IC 641 from 15:04 to 19:07 UTC.
The host test used the first eligible fix in each 30-second UTC interval and a fresh search for each fix.
The test counted the first occurrence of the public service number across all tables.
The planet and regional tables can have the same number.

| Search | Listed | First 12 rows | First two rows | First row |
| --- | ---: | ---: | ---: | ---: |
| Initial one-fix search with the one-hour limit | 188 | 188 | 123 | 83 |
| Extended timing, course weight 0 | 287 | 279 | 42 | 15 |
| Extended timing, default course weight 3 | 287 | 281 | 159 | 84 |
| Extended timing, course weight 6 | 287 | 281 | 174 | 84 |

For sparse sampling, start the search at 20 offsets, 30 seconds apart.
After each fix, take the next eligible fix at least ten minutes later.
The test reuses parts of the trip. The 430 searches share observations.
The first two rows included IC 641 in 229 searches with independent fixes and in 430 searches with history.
It ranked first in 78 and 290 searches respectively.
The active service also matched in 290 of the 430 samples with history.
This replay supplies phone positions, course and speed. A live ride can also supply radio and station evidence.
Use separate journeys to test the weights and the full sequence of automatic decisions.

To repeat the check, give the scorer a public service label and the UTC interval of one ride.
Use the same [card edition and optional caches](europe-badge.md#host-checks) as the badge.
The host sends the fixes through a pipe. The report contains counts.

```sh
sogotf --cpu shared --threads 1 --approx-execution-time 90 -- \
  env PATH=/usr/lib/ccache/bin:$PATH python3 tests/check_europe_badge.py "$EDITION" \
  --cache "$CACHE" --fast "$FAST" --journey "$LOG" 'IC 641' \
  2026-12-13T15:04:00Z 2026-12-13T19:07:00Z
```

## Check the changes against the 13 December recordings

Use the [paired replay procedure](offline-flight.md#check-a-forecast-against-the-phone).
Compare `default` with `field_motion` in the same run. Use `--pairs` for individual comparisons.
Repeat with `--max-accuracy-m 10`. Keep raw files and per-pair results private.

Ten verified badge boots supplied the service history. Exclude the walk in Milan from 12:15 to 14:22 UTC.
Score complete pairs from 15:04 to 19:07 UTC, after the initial disruption.
The replay keeps earlier observations available at the start of each forecast.
It hides future fixes, uses the badge's recorded reception counts and compares with the raw phone position.
The principal group starts from phone measurements. The target radius limit is 25 m.
Each score uses the two-dimensional energy score in map metres. Lower is better.
The last column counts ten-minute UTC blocks with a lower mean score.

| Horizon | Pairs | Previous | Field | Mean marker error, previous → field | Better blocks |
| --- | ---: | ---: | ---: | ---: | ---: |
| 30 s | 200 | 73.0 | 49.4 | 96.4 → 64.6 | 17/23 |
| 2 min | 59 | 458.9 | 384.6 | 616.3 → 532.0 | 16/21 |
| 5 min | 28 | 1,440.7 | 1,288.1 | 1,899.2 → 1,818.2 | 14/19 |
| 10 min | 14 | 3,748.2 | 3,249.2 | 4,377.0 → 3,728.7 | 10/14 |
| 20 min | 7 | 5,799.8 | 5,585.4 | 6,313.1 → 6,258.1 | 5/7 |

* At 10 m target accuracy, 114 pairs at 30 s gave 82.1 → 51.2. At two minutes, 32 pairs gave 468.4 → 384.1.
* The morning section gave 154.3 → 125.4 on 20 pairs at 30 s.
* For starts from the badge with later fixes hidden, 11 pairs at 30 s gave 68.4 → 57.7. Four pairs at two minutes gave 511.3 → 422.5.
* At five minutes, both masked badge intervals got worse: 198.7 → 270.2. Mean marker error improved from 191.2 to 99.6 m. The wider distribution cost more than the improvement in the point. One masked 20-minute case also got worse: 521.7 → 681.7.
* Actual badge gaps gave 98.5 → 93.0 at 30 s and 436.7 → 331.9 at two minutes. Each comparison has only two pairs.

These are development scores on one trip. The comparison uses the archived flash geometry, the service at the origin and the common motion code.
The replay omits live terrain panels and uses the logged cadence of the sky counts.
Use a new trip with the European card to test service search, receipt of phone replies, terrain and full-system calibration.

## Which changes the evidence supports

* Retire measured speed over 90 s instead of 30 s. Keep the pace interval at 120 s. Double the running scatter after a measured anchor from 18% to 36%. Keep the station-only prior at 18%. The nominal velocity correlation time stays at 45 s.
* Start with 1% probability of a mismatched speed sheet on the measured leg. Increase it when Doppler conflicts with the limit. The `local_sheet` trial alone changed the 30 s score from 73 to 68.
* Carry the probability and duration of a measured stand. The `stand_filter` trial alone changed the five-minute score from 1,441 to 1,301. Starting from a platform gives little evidence about later cruise speed. Combine displacement and cruise uncertainty before calculating the relative running rate.
* Keep the radio strength and delay drift at their earlier values. Removing radio changed the two-minute score from 459 to 447, but the ten-minute score rose from 3,748 to 3,870. Multiplying delay drift by four or one quarter had little effect.
* Use `joint_launch` to check the platform overlap choice. Its score was 53.9 at 30 s and 1,221.7 at five minutes. The field setting improved the first and worsened the second. Collect more long stops and more long gaps.

## Check the active SD path

[The Europe fixture](../tests/test_europe_badge.cpp) uses the real station index and route files.
In the Walensee replay, 1,271 of 1,279 marker updates used a timetable distribution. The previous count was 993.
The fixture has 46 missing receiver epochs and six measured stops.
An intermediate version reported 149 minutes of delay during a short stand. It divided the position uncertainty by almost zero launch distance.
The test now checks the delay on every dated frame. The same stand gives about four minutes.

The Como test keeps an arriving terminal service and a through service together. The picker has five rows.
A relative likelihood change moves the favourite while the rows stay in place. A manual selection leaves only that identity.
The Brighton test checks that a missing pinned route blocks the unrelated graph marker.
On the host, the journey object grew from 484,832 to 498,968 bytes. In the 16-service moving-start test, the first read grew from 692,736 to 885,248 bytes. Both versions found the candidates after eight seconds of observations. These figures describe the test input and object layout. Measure SPI time separately on the badge.

On the badge, image `2624056` ran the first 85 seconds of the Walensee replay.
The first lookup took 1,129 ms. The SD reader reported seven matches. The map used two timed route paths.
At the first visit the lookup took 1,057 ms. The list fell to two matches. A later update used the cache and took 723 ms.
The map and evidence page both reported two paths. The badge reported 3,830,115 bytes of free PSRAM.
Returning to the live map restored the receiver and the phone bond.

## Next data to collect

Use the [paired recording checklist](offline-flight.md#collect-a-paired-train-recording).
Keep the recording, SD sessions, timetable edition, original firmware and settings together.
Reserve the whole journey for validation. Run these checks before fitting new coefficients:

1. Count the raw observations, phone deliveries, complete, partial and missing forecasts.
   Count skipped [forecast snapshots](offline-flight.md#score-a-frozen-european-forecast) separately.
   Preserve room for raw observations when the SD queue fills.
2. Compare the [departure trial](station-waits.md#before-service-identification) with both the field and exponential clocks.
   Compare long platform waits with actual departures. Use rider selections to check service identity after each search.
3. Test [measured phone turns](rail-turns.md) on the same hidden GPS intervals as the field model and mirror control.
   Separate stable and hand-held intervals. The complete motion stream stays in the exported phone file.
4. Repeat [reception and range](rail-reception.md), [network position](phone-assist.md#network-sharing-in-version-114)
   and [Assist timing](assist-timing.md) tests. Use independent reference epochs. Check [Darwin](darwin-progress.md) on British legs.
5. Check [service odds](route-odds.md) and extra route windows. Measure correct-train recall separately.
   Compare full-distribution mean energy scores and 50/80/90/95% coverage by fix age, stop and reception quality.
   Score complete and partial forecasts separately. Report missing forecasts and skipped samples.

### Recorder work

* From `b9475c3`, check the [queue counters](offline-flight.md#score-a-frozen-european-forecast) against gaps in query times.
  The recorder keeps the original query time. It counts delayed writes and skipped snapshots separately.
* Save the proposed services, scores, omitted count and retained keys at each search. Record the cause of each route load failure.
* Log the prior odds for each branch and the changes from position, speed, sky count and terrain.
  Keep the receiver time and the phone request ID. Compare the live weights with the [host replay](fusion-lab.md).

Use the [motion tests](../tests/test_station_process.cpp), [radio tests](../tests/test_field_radio.cpp) and [graph tests](../tests/test_wide_network.cpp) for the corresponding observation laws.
