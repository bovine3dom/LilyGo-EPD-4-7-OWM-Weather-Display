<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Which train am I on?

Keep two records. The **ride** contains what the badge measures: trip time, speeds and stops. A **service match** attaches a likely train and a schedule difference to that ride. The badge can record a complete station stop while the train number is still unknown.

The [installed map firmware](../firmware/atlas_pro/README.md#installed-build) includes the recorder, a Zürich HB–Chur timetable and a live comparison at the train’s GPS position. Host tests use the same matcher, archive and card renderer as the badge. The badge acquired live GPS fixes after installation. The next field check is to compare its automatic train identification with the actual service.

## The NLnet project

Ilya Zverev developed [GTFS Binary][gtb] for [Easy Transit, supported by NLnet through NGI Mobifree][grant]. Its encoder runs on the build host. The result has a small footer with block offsets, geographic stop chunks, calendars, and one block per route. Each route groups trips by their stop pattern and encodes differences in departure times. A reader can seek directly to the parts it needs. This is a static timetable; the experiment works offline.

The [pinned schema][schema] stores departures in five-second units. It omits separate arrival times and the public train number. The Swiss [GTFS profile][swiss] supplies the line in `route_short_name` and the train number in `trip_short_name`. A small companion index preserves those numbers, each trip's destination, the departure seconds lost to rounding, and the difference between the published arrival and departure. This permits **separate comparisons at arrival and departure**. Actual dwell comes entirely from the motion recorder.

## How much fits now?

These are measured **data bytes** with the upstream encoder at revision `7889950`. The inputs are the official Swiss [2026][ch26] and [2027][ch27] feeds, both issued on 9 December 2026. Each extract covers both travel directions and 32 named stations. It includes through services and trains that use part of the corridor. A run needs at least two consecutive selected station calls. A call outside the selected line or a reversal splits a run. Thus one run is a segment of a scheduled trip. The counts include service-day variants.

| Travel dates | Dec 10–12, 2026 | Dec 13–26, 2026 |
| --- | ---: | ---: |
| Official national ZIP on the host | 289,580,175 B | 129,967,562 B |
| Corridor runs / stop calls | 915 / 6,230 | 1,211 / 8,416 |
| GTB with raw blocks | 12,710 B | 17,400 B |
| Companion index, including calendars and station anchors | 16,043 B | 19,408 B |
| **GTB plus index, raw blocks** | **28,753 B** | **36,808 B** |
| Total with zstd blocks instead | 25,554 B | 31,418 B |
| Largest raw route block | 1,171 B | 1,514 B |

The two raw-block packs with their indexes use **65,561 bytes** on the host. The host converts them into [one 40,058-byte table](../examples/field-atlas/zurich-chur/rides/corridor.rdt) for direct access in flash. Runs share 120 patterns of timed calls. The table keeps active service days, station geometry, arrival and departure seconds, call flags and public train labels. The [source comparison](../tests/test_ride_table.py) checks every selected call and active day. The live comparison reads this same table from the [map application slot](../firmware/atlas_pro/README.md#storage). Regional raw GTBs and a larger ride archive can go on a future SD card.

The Swiss timetable year changes on **13 December 2026**. Keep the two editions separately. Include the preceding service day for trips with times above 24:00. At the change of year, the older edition supplies the previous evening. Combine candidates from the applicable editions before choosing a service. Each index contains resolved day masks from `calendar.txt` and its holiday and construction exceptions. The pilot selects scheduled rail routes. It excludes frequency-based trips; zero active frequency trips touched these station anchors in either sample.

## Use the measurements to identify a train

1. Get a trusted UTC **date and time** from GNSS. The [NMEA parser](../firmware/atlas_pro/src/nmea.h) validates the RMC checksum and date. It distinguishes a measured zero speed from an empty field. Buffered fixes keep their receiver time intervals. The field recorder can use GGA positions to measure a stop. A measured speed supplies the moving statistics. A timed service comparison also needs a date. The [GTFS time definition][time] uses local noon minus 12 elapsed hours; the builder prepares the UTC service-day starts in advance.
2. Match the raw fix to the track. Use the date, direction, distance along the track and recent measured positions to find possible trains. At a platform, also check measured arrivals and departures in order. The badge keeps up to 12 timed station events, a station-pass mask and 24 timestamped positions on the track. It keeps the first position and the eight most recent checkpoints. When the log fills, it removes a checkpoint from the closest pair of older intervals. This preserves observations from earlier in the trip. The animated marker serves the map. The battery replay uses a separate position history.
3. Count a pass when continuous GPS fixes show at least 36 km/h from 400 m before a station to 400 m beyond it. This rules out a train with a regular, timed passenger call there. Request stops, passing times and approximate calls stay eligible. A signal stop, poor fixes or a tunnel interrupts the pass measurement.
4. Check again at a measured stop, at a pass, when direction changes and every 12 seconds with a route fix. A single remaining run can become **Likely train** after at least 20 seconds and 400 m of continuous directed movement. Eight minutes early to 45 minutes late is the initial window for measured events. The matcher also checks the change in delay between events. Once events at two distinct stations support a unique train, it can follow a larger delay through a signal stop.
5. Open **Trip details** at any time. If several services fit, the screen shows their count. When every service has a timed leg at the current position, it also shows the range of their rounded delay estimates. Equal estimates give one reading. The last line gives the time of this comparison. Each candidate gets a vote, including candidates on later picker pages. Timetable-only identification assumes published services and plausible delays. A cancellation, an extra train or a large disruption can change the answer.

### A signal gap and a choice

Touch the map footer to open the picker. It uses the dated log from this ride. The measured position, station events and pass evidence remain available in a tunnel or after intentional sleep. The screen identifies a list based on the last fix. Touch a row to select that train. The picker then shows only your train. GPS, timetable and tunnel observations update your position on its route. Use **From / To** to select a different service.

On the Europe badge, tap the map footer and select **Change trains** at each connection. This works for a selected train and for an automatic match. The badge starts a new search and keeps the trip clock, speeds, measured stops and GPS tracking. The original observation time stays with each fix. The flash pilot uses **Use automatic** to release a selection.

In automatic mode, the [rail filter](rail-fusion.md#update-the-joint-distribution) compares the times of measured stops and passages with each eligible train. A consistent delay can explain the ride better than a single on-time observation. The picker ranks each retained train by the sum of its path weights. **Guess** identifies a unique best score. A guess keeps the other possible trains available.

[Replay tests](../tests/test_rail_identify.cpp) include two services at the same location. The last fix favours the local. The log favours the consistently late express. The rider can select either after two minutes, five minutes or two hours without a fix. Reset trip starts a new log.

### Choose a train before the first fix

1. Tap the map footer. Tap **From / To**.
2. Choose **Previous**, **Here** or **Next**.
3. Choose the [delay](../examples/field-atlas/switzerland/position-delay.png). The initial selection is **0m**.
4. Type part of the station name. Tap the station when it appears.
5. If **Set local time** opens, check the date. The initial value is the build date. Enter the local time at the boarding station. Tap **OK**.
6. Select your destination or tap **Any stop**. Select the train by number and time.

Use [Next](../examples/field-atlas/switzerland/position-next.png) for the station you will reach next. The list shows arrival times there. You can select the last stop of the train. For **Previous**, choose the last passenger stop. For **Here**, choose your current station. These lists show departures.

The badge uses the time when you tap the station. A clock entry supplies this time after a cold start. **Previous** and **Next** identify the two ends of the current leg. The search compares your time and delay with the published times of each service. Passing points stay inside the leg. The list shows timetable times.

| Button | Minimum delay | Upper limit |
| --- | ---: | ---: |
| 0m | 0:00 | 2:30 |
| +5m | 2:30 | 10:00 |
| +15m | 10:00 | 22:30 |
| +30m | 22:30 | 45:00 |
| +1h | 45:00 | 75:00 |

The times in the table are minutes and seconds. Each interval includes its minimum. At a boundary, use the next button. For example, select **+15m** for a delay of 10 minutes. The last interval extends 15 minutes each side of one hour.

When you choose **Here**, a stationary fix at the boarding platform gives a lower limit on the departure time. For example, choose **+1h**. At 50 minutes after the scheduled departure, a stationary fix retains delays from 50 to 75 minutes. The median then gives a delay of 62 minutes and 30 seconds. A measured departure can move the train earlier.

**Plan** on the map identifies a timetable estimate. The marker follows the scheduled route and waits at scheduled stops. The recorder uses measured positions for dwell times. A GPS fix supplies the time and position when reception returns. To resume automatic matching on the Europe badge, tap the footer and select **Change trains**.

The [field directory](../firmware/atlas_pro/src/boarding.h) contains 325 stations with timetable calls. It gives priority to exact names, then prefixes, then other matches. Each group uses the longest-route order from *departures*. A search includes platforms within 350 m. It follows direct rides across timetable sections with dated links for passengers who stay on the train. It checks departures from four hours ago to two hours ahead. The selected delay sets the earliest possible arrival. The list shows up to 30 trains. The [builder](../tools/ridebook/boarding_index.py) uses the file `make_station_list/friendly_stations_with_distance.json` from *departures*. Run it again after a field timetable change.

### Optional station hint (host trial)

Try `python3 tools/ridebook/station_hint.py goschenen` to find **Göschenen**. Try `arthgold` to find **Arth-Goldau**. The [search tool](../tools/ridebook/station_hint.py) reads the 1,941 physical stations in the field pack. Lowercase input accepts either case. Plain letters accept accents. A query with punctuation uses the punctuation you typed. Use `--near STATION_ID` on its own for the nearest stations. Supply a *departures* rank file with `--ranks` to give stations on long services priority in name matches. The result is a station ID for an optional rider hint. The trial runs on the host. A measured fix or stop stays a separate observation.

### How soon did it work?

These tests use the published **10 December 2026** timetable and synthetic one-second GPS fixes on the Zürich–Chur track. The badge firmware performs the search.

| Journey | Automatic result |
| --- | --- |
| [IR35 2351 out of Zürich HB](../examples/field-atlas/zurich-chur/rides/auto-train.png) | One run fit after **20 s / 460 m**. The first leg then had a delay estimate. A second replay started on the moving train and also identified it before a station stop. |
| IR35 2363 toward Thalwil | The recorder measured **83 s** at Thalwil. At **20 s after departure from Thalwil**, the continued movement ruled out a service that leaves the corridor there. The badge identified the train before Wädenswil. |
| [IC3 765 toward Sargans](../examples/field-atlas/zurich-chur/rides/auto-express.png) | Six services fit the Zürich departure. Three remained **14 min 47 s** later, after passing Wädenswil: IC3 765, IC3 563 and RJX 165. Halfway to Sargans, the three estimates spanned **2 to 32 min late**. An earlier train running late could have produced the same observations. |

The **Matching trains** screen uses the same ride log as automatic identification. Each row gives the train number, the departure time at its origin, and the arrival time at its destination. For example, IR26 2319 shows **10:04 From Basel SBB** and **14:27 To Locarno** on the Gotthard map. The two times use the timetable clock for the service date. A time of **24:15** means 00:15 the next day. **Est.** gives the delay estimate from the ride log. **Mapped from** or **Mapped to** identifies a map boundary when the timetable leaves that end of the service uncertain.

Touch a row to select that train. **More matches** opens the next group. On the Europe badge, select **Change trains** to start matching the next service. All these controls work from the saved observations during a GPS gap.

The [endpoint builder](../tools/ridebook/picker_ends.py) reads the original GTFS calls before the map cut. It keeps the initial departure and final arrival separately. It checks the operating dates and the complete sequence of local calls. The badge checks the timetable checksum before it uses the result. To rebuild the index, run `python tools/ridebook/field_services.py CACHE` and then `python tools/ridebook/picker_ends.py CACHE` in the map build environment.

### From one corridor to Europe

Today the badge builds a **4,508-byte RAM index** once for the 2,126 runs in the flash table. It groups runs by their first and last station in travel order and sorts each group by departure time. A query selects groups that cover the position, seeks a time range and checks active service days. The midway IC3 query examined **20 active run/date pairs**. A host test compared the index with a full search at 90 positions, times and directions, including the change of timetable edition.

For the SD edition, put a small geographic directory above this lookup:

1. Build postings from connected rail edges to regional timetable blocks. Include the blocks on both sides of a junction or border and the services that traverse each edge. At a fork, query each branch that still fits the measured motion.
2. Seek those blocks and the active service days in each feed's time zone. Include the preceding service days for trains that continue after midnight. Keep a small cache of decoded blocks in PSRAM.
3. Give each run a stable feed, edition, trip and service-date key. Merge repeated postings for that key across tiles. Give through trains and duplicate national feed records verified links where available. Keep distinct trains that share a public number.
4. Combine evidence and count survivors across **all** relevant blocks before naming a service or showing a delay range. Mark coverage incomplete when a required block is missing. Test the first cross-border pack against a full host search, including a midnight crossing and a branch.

The current data pack covers one monotonic corridor, 32 stations and the published travel dates. The SD directory, cross-feed links and cross-border field tests are future work.

## Read the delay where you are now

On the map, an automatic match or a selected service adds a [second footer row](../examples/field-atlas/zurich-chur/rides/matched-map.png). Read the train number, next passenger stop, published arrival and estimated delay. For example, **IC3 765  > Sargans  11:02  ~2m late**. During a GPS gap the badge keeps its last known next stop. `last` marks the age of the delay comparison. In a signal gap the marker can wait at a scheduled passenger stop. Trip details counts the dwell only when the receiver measures it.

Open **Trip details**. **Est. 5 min late** means the timetable model puts the train at your present location about five minutes earlier. The next line shows the estimated timetable clock time **here** and the published arrival time at the **next call**. **Last: left Zürich HB, 2 min late** is a separate measurement. The estimate describes the current position. The next arrival remains a scheduled time.

An express can run almost an hour between consecutive stops. Automatic matching starts on the first leg. If you know your train number and want its individual estimate while several trains still fit, open **Matching trains**.

For each dated receiver fix, project its position onto the reference track. For a position at track distance `s` between timed calls `A` and `B`, calculate:

```text
fraction = (s − distance_A) / (distance_B − distance_A)
planned passage = departure_A + fraction × (arrival_B − departure_A)
estimated delay = GPS time − planned passage
```

All times in the subtraction use UTC on the **matched service day**. The screen uses the feed’s schedule clock and rounds the estimate to a minute. The formula works in both travel directions. It uses running time between departure and arrival; station dwell stays with the measured stop. [GTFS stop times](https://gtfs.org/documentation/schedule/reference/#stop_timestxt) supply the timed endpoints. Between them the model assumes steady average speed along the railway. Speed restrictions, acceleration and braking can shift the estimate, especially on a long leg.

The firmware checks route distance, receiver accuracy, direction, time and fix age. A signal stop with fresh fixes can add delay at a fixed location. The badge keeps the active timetable when a fix misses every known line. A positive match to another line can change the timetable.

In a GPS gap, a selected or identified train supplies the running time to each call. The [onboard timetable loader](../tools/ridebook/device_schedule.hpp) keeps the published departure. At a regular intermediate stop with equal times, it reserves up to 30 seconds for dwell. An explicit dwell keeps its published length. Leave at least half the interval for travel. Between two stops, allow time for a [brisk start and stop](rail-fusion.md#running-speed-delay-and-surprise). Reduce the estimated dwell to 15 seconds if necessary, or half the interval for gaps under 30 seconds. For example, Wolfenschiessen to Niederrickenbach needs 94 of the available 120 seconds. This leaves 26 seconds at the platform. The first and last calls, passing points and request stops keep the original times. Each table needs one extra byte per stored call. The largest field table uses 3,186 extra bytes. The [card builder](../tools/ridebook/nearby_pack.py) uses the 30-second and half-interval rules for the station index. SD editions 9 and 10 retain their original times. The [fusion build](rail-fusion.md) uses the displayed best guess until the rider chooses a train or new measurements change the ranking. Up to 16 dated trains contribute to the uncertainty. The marker follows the median of the combined position distribution. A disagreement about a stop can make the speed uncertain. A named guess from a longer list can still place the marker. Without a timetable, the latest measured velocity supports up to 70 seconds of projection. The next measured fix takes precedence. Within 315 m along the track of a scheduled call it shows the station. Passing a station which the express skips leaves the comparison on the current leg. Marker extrapolation supplies display motion only.

In the [express replay](../examples/field-atlas/zurich-chur/rides/express-progress.png), IC3 765 is scheduled from **Zürich HB at 10:07 to Sargans at 11:02** on 10 December. Halfway along the 90.493 km of track, the model puts passage at 10:34:30. Synthetic GPS fixes at 10:36:30 show **2 min late**. Three minutes at a signal brings that to **5 min late**; a faster section then reduces it to **3 min late**. The observed departure from Zürich stays **2 min late** throughout.

In the [station-event-only host baseline][rep26], synthetic departures were three minutes late. At Zürich HB six candidates fit. At Thalwil two still fit. At Wädenswil one remained: **IR35 2363**, scheduled departure **10:31**, observed **10:34**. This replay used the published trains for that date. Its observations are synthetic. In a separate test, an on-time train and an earlier, delayed train have the same stopping pattern. The matcher keeps the train number and delay unknown. [OneBusAway's inference engine][oba] uses the related idea of multiple trip hypotheses and a schedule-deviation likelihood. The badge uses a bounded history of receiver observations.

## Measure the ride independently

The field recorder finds the nearest passenger station from the **raw GPS position**. Its [27,582-byte index](../firmware/atlas_pro/places.bin) covers 1,941 passenger stations in the field extracts. It works across timetable changes, outside the 22 timetable sections, and after the travel dates. A timetable can use the recorded visit to help identify the service. Only receiver observations can add a visit.

An ordinary station has a 250 m entry radius. A large interchange has a 385 m radius. The search allows up to 35 m for position error and 45 m more to retain the current station. When two stations qualify, the nearer one needs a lead of at least 45 m or twice the position error, whichever is greater. For example, Arth-Goldau and Arth-Goldau RB are 128 m apart. A fix near either station can identify it. A fix midway between them leaves the name open. Two feeds can use different IDs for one station: the recorder uses one physical ID and the matcher uses its local timetable ID.

- **Trip time:** keep elapsed time, receiver coverage, moving time and missing time separately. Two real position fixes can supply coverage through an interval of up to 6.5 seconds. A longer interval counts as a GPS gap.
- **Speed:** accumulate intervals between measured speeds up to 3.5 seconds apart in 2 km/h bins. Report moving p50, p90 and p95. The first is the median; the p95 bin describes the speed reached or exceeded for about the fastest 5% of observed moving time. The moving threshold is 5 km/h. A faster polling loop adds zero evidence between receiver fixes.
- **Station dwell:** confirm a stop after eight seconds of low measured speed (2 km/h or less). When speed is missing, require at least four real fixes over 16 seconds, within a 14 m group, with position error at most 25 m. The recorder can then count the interval from the first fix in that group. A series of measured rolling speeds takes precedence over a repeated coordinate. The [motion check](../tools/ridebook/station_still.hpp) uses a sequence of speeds of at least 5 km/h for both arrivals and departures. Two readings give approach evidence when at least one reaches 10.8 km/h. For a fast departure, also require a change of position of at least 12 m. This change must reach 1.5 times the combined position error. At lower speeds, require at least 10 seconds of motion and 20 m of position change. The distance must also reach 2.5 times the combined position error. Both departure checks compare the distance with the measured speed and the elapsed time. Use the first moving fix for the departure time. During a reception gap, the measured dwell ends at the last supported fix. A partial visit shows a lower bound, such as **25 s+**.
- **Storage:** the fixed meter holds the speed bins and 48 visit records. It counts excess visits. The [summary record](../tools/ridebook/ride_record.hpp) takes 64 bytes + 13 per visit + up to 31 bytes for the optional service label. Ten station visits with the label `IR35 2363` take **203 bytes**. The record includes a length, sequence number and CRC for recovery after a partial write. The Europe build stores new summaries on the SD card. A failed save keeps the current ride open.

The [sensor replay](../examples/field-atlas/zurich-chur/rides/observed-2026.json) starts near Thalwil, after the Zürich departure. Its signal generator sets three stop lengths independently of the timetable. The C++ recorder receives only station geometry and one-Hz position and speed samples. It measures **83 s at Thalwil, 47 s at Wädenswil and 112 s at Pfäffikon SZ**. Twenty missing fixes leave 21 seconds between good fixes; those seconds are marked missing. The two remaining train candidates at Pfäffikon SZ fit these observations. The ride has all three dwell measurements and an unknown service delay. The [13 December sensor replay](../examples/field-atlas/zurich-chur/rides/observed-2027.json) also runs across the new edition's data.

## Save a whole trip

Tap S3 to open the [main menu](../examples/field-atlas/zurich-chur/rides/main-menu.png). Select **Trip details** to inspect live readings. Select **Reset trip** at the end of the whole trip. The confirmation shows the ride and its stop count. Touch **Save and reset**, or hold S3 again and release it, to save. Touch **Reset only** to start a new trip and skip the summary. Both choices keep the GPS position and the recorder settings. Use the back arrow, tap S3 or wait 15 seconds to keep the current ride.

For a walk or ferry, tap the map footer. Select **Between trains**.
The badge keeps the trip clock and GPS recorder running. The position can move away from the railway.
Trip details shows the connection time separately. Rail speed and station dwell resume on the next rail leg.
Tap the footer and select **Resume matching** or select the next train with **From / To**.
For a direct change at a station, use **Change trains**.

See the [journey UI plan](journey-ui.md) for the timeline and Träwelling check-ins.

A successful save closes the open stop as partial. It saves the summary and clears the live counters, station state, train selection and candidates. For a trip with changes, **Last:** identifies the final selected or unique service. The receiver and rail filter keep running. The next GPS fix starts the new clock. A reset on an empty trip leaves the archive unchanged.

### Saved rides on the Europe badge

Open **Saved rides**. Tap the footer or S3 to advance through stops and then rides.
New journeys appear first. The station pair gives the boarding and arrival points of the ride.
Each row uses the local date and time at that station. `Z` identifies UTC. `~` identifies a timetable estimate.
The duration beside the ride number uses elapsed time across time zones.
The statistics under **Full log** cover the original recording, including time before and after the train ride.
The eight flash slots hold older summaries and emergency records.
Serial `j` and the [local exporter](../tools/ridebook/export_rides.py) read the flash slots.

Each save creates a file in `RAILTRIP`. The badge verifies a temporary file before it publishes the `.TRJ` file.
The 4096-byte header contains the summary, measured stop names, connection time, recorder file boundaries and a checksum.
New headers also store the two station names, coordinates, times and playback limits when available.
For an older ride, the badge can read the original events and look up the passenger calls on the card.
This first lookup can take several seconds. The badge saves the result in a small `.BND` file beside the `.TRJ` file.
The badge checks the recording header and the cache checksum before each use.
Each 16-byte entry gives the recorder folder, file, byte offset and checksum of a forecast.
Keep **both** `RAILTRIP` and `FIELDLOG` together when you copy a card. Treat these folders as private location data.

To inspect the saved summaries on a computer, run:

```sh
python3 tools/ridebook/export_rides.py --journeys /private/RAILTRIP/*.TRJ
```

The `replay` field gives the station names, UTC times, recorder ticks and time sources.
A `null` value indicates a recording without verified limits. Keep each `.BND` beside its matching `.TRJ`.
The other fields describe the complete recording.

### Replay a ride

1. Open a card entry in **Saved rides**. Tap **Replay** to open the last map.
2. Use Home to switch between the menu and the map. Open **Trip details → Calls** or **Position evidence** as usual.
3. Open **Replay controls** in the main menu. Select 1×, 5×, 30×, 120× or 600×. Playback starts at 30×.
4. Use **Next fix** or **Next train** to advance to a measurement or an explicit train selection.
   The controls show the replay clock as the badge processes the intervening observations. Tap **Pause** to stop the search early.
   When the badge reaches the observation, it returns to the map if the controls are open.
5. Tap **Pause** to inspect one instant across all screens. **Map** returns to the map. **Play** continues the ride.
6. Tap **Stop** to return to the live receiver. At the end, use **Restart** to repeat the ride.

Playback starts at the first station and stops at the last station when the badge can identify both ends.
On a long opening, **Replay controls** shows the recorded UTC time and the percentage of recorded time
processed before boarding. The percentage can jump across a sleep interval.
Use **Pause** to hold the reader or **Stop** to return to the live ride.
**Map** resumes the opening and cancels a pending seek. The first map appears at the boarding station.
The trip clock starts there. The position estimate keeps the earlier observations.
A selection enters the estimator at the original tap time. **Next train** and **Next fix** stop at the same end point.
The player keeps walks, transfers and sleep gaps between the two stations. It uses the full recording if the limits are unknown.

The controls show UTC. Map clocks use the time zone at the replay position.
The badge keeps the live trip in RAM and pauses live sampling during replay.
It uses a separate trip, rail filter and clock for playback. The original ride stays on the card.
Keep the matching timetable edition with older files. See [Import a flash summary](journey-ui.md#import-a-flash-summary-for-replay).

A tap and release of BOOT puts the badge to sleep and keeps the open ride in RTC memory. The firmware uses the [RTC clock](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32s3/api-reference/system/system_time.html) to count the sleep interval as a gap. A power loss clears the open ride. Confirm a save before removing power to keep the journey.

## Field checks

The [firmware replay](../tests/test_rail_menu.cpp) checks measured arrivals and departures through the real flash table. On a synthetic Zürich start it measures 83 seconds at Thalwil and 47 seconds at Wädenswil. It reports **IR35 2363, left Wädenswil 3 min late**. Host tests also check archive rotation, a failed readback, retries, an empty split, screen bounds, pagination and the clock discontinuity at wake.

The [field stop replay](../tests/test_field_stops.cpp) feeds checked GGA and RMC sentences through the field recorder. It measured **37 s at Olten** through a change of timetable, **30 s at Genova Bolzaneto** with the correct section active, and **25 s+ at Spiez** with positions alone. The tests read the station names from Trip details after departure or signal loss and check the archive after a trip reset. A scan of the field tables found three named places that the old gate missed at their own station centres: Kaltenherberg, Genova S.Biagio and Genova Bolzaneto. The serial `DWELL` line gives counts of speed epochs, position-only epochs, fixes near a station, completed visits and the last station lookup. Send `?` for a sample at the platform.

The [running-time replay](../tests/test_rail_passage.cpp) uses the linked map book, the firmware’s raw-fix projection and the actual timetable reader. It also checks the reverse service, a previous-day run after midnight, gaps, time jumps, off-route fixes and a trip split. The [ambiguity tests](../tests/test_rail_identify.cpp) exercise 18 simultaneous candidates, a request stop, an interrupted pass and a selection that becomes stale while S3 is held.

On the reconnected board, check S3 selection and cancellation on the glass. Compare a timed platform stop with the Trip details entry. Check receiver acquisition, both travel directions and long platforms. Save a test ride, wake from BOOT sleep and read it in Saved rides. Check USB charging, flash free space and sleep current during the same test.

[Build instructions and data layout](../tools/ridebook/README.md) · [Second-edition results][rep27]

**Sources:** Swiss timetable data: [opentransportdata.swiss][swiss]. This badge experiment selects, transforms and analyses the data. The Sources card shows the provider and coverage dates. Each exported summary has an edition tag; the export includes the source URL. The [terms][terms] specify source attribution and regular raw-data updates. Refresh published packs at the source's release cadence and show the validity window offline. The chainage uses the [OSM-derived corridor atlas and its credits](../examples/field-atlas/zurich-chur/README.md#data-and-credits). The GTFS Binary implementation is ISC-licensed.

[grant]: https://nlnet.nl/project/EasyTransit2/
[gtb]: https://github.com/Zverik/gtfs-binary/tree/788995011281f07017032633312305dd975fe11f
[schema]: https://github.com/Zverik/gtfs-binary/blob/788995011281f07017032633312305dd975fe11f/protobuf/gtfs_binary.proto
[swiss]: https://opentransportdata.swiss/en/cookbook/timetable-cookbook/gtfs/
[ch26]: https://data.opentransportdata.swiss/en/dataset/timetable-2026-gtfs2020/resource/6a97d6b0-39c7-4420-89cb-81ebbd74088f
[ch27]: https://data.opentransportdata.swiss/en/dataset/timetable-2027-gtfs2020/resource/755eb36b-6232-444c-bf18-aa6b9f5894a8
[time]: https://gtfs.org/documentation/schedule/reference/#term-definitions
[terms]: https://opentransportdata.swiss/en/terms-of-use/
[oba]: https://github.com/camsys/onebusaway-nyc/wiki/Inference-Engine
[rep26]: ../examples/field-atlas/zurich-chur/rides/2026.json
[rep27]: ../examples/field-atlas/zurich-chur/rides/2027.json
