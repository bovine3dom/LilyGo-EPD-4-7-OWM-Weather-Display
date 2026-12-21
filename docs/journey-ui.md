<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Journey history and Trip details: UI refresh plan

For the installed controls, use the [recording checklist](offline-flight.md#collect-a-paired-train-recording).

## Delivery checklist

Update this table with each change. Record the test and the installed build separately.

Installed Europe build: `40f2d88`. The first visible frame was at Nice-Ville at 19:00 local time on 16 December.
Playback stopped at the scheduled Shanklin arrival at 18:31 local time on 17 December. Elapsed time was 24 h 31 min.
The badge processed 234 position inputs, 6,847 sky reports, 645 sets of satellite directions and 10 rider actions.
It restored all five train selections and returned to live GPS. These counts include observations before the first frame.
The final Calls page showed Shanklin, scheduled at 18:31 and estimated at 18:30. Trip details reported zero measured moving time.
The overnight **Next train** search took 127 seconds in this test. The controls showed progress throughout the search.

For comparison, build `1bd258c` replayed the full recording. It processed 7,617 sky reports and 771 sets of satellite directions.
The Eurostar calls showed the local UTC offsets for Paris and London.
USB command `X` reads the settled panel image. Use `tools/field_atlas/read_panel.py --port PORT FILE.png`.
Treat panel images as private journey data.

| Feature | Implementation | Verification |
| --- | --- | --- |
| Change trains, keep the journey | Europe train picker | Installed |
| Reset without saving | **Reset only** replaces **Cancel**. Use Back or tap S3 to cancel. | Host touch, bounds and journal tests passed. |
| Station calls in Trip details | **Trip details → Calls** lists each passenger call. Use Earlier, Now and Later. Estimates cover the active route window. | Badge: 53 calls, progress and page controls. Host: Paris and London. Check loops and progress ranges. |
| Next arrival and departure in the footer | Shares projected events with Calls. At the platform, the delay refers to departure. | Badge: both estimates and delay. Host: measured arrival, terminus and long name. |
| Endurance header | Snapshot and next display times, Endurance only | Badge: USB and BOOT. Host: midnight. Check a battery nap. |
| Endurance times on the map | Hollow diamonds and times on a single supported route. | Host tests for separated positions and a dwell passed. Check a real trip. |
| SD history beyond eight rides | The Europe build writes a file per save on the SD card. The old flash summaries follow the new rides. | Host: 14 saves, a deleted file, a short write and a failed readback. |
| Replay a saved journey | [Replay](offline-rides.md#replay-a-ride) feeds historical inputs to the regular journey engine. | Badge: SD import, pause, maps, evidence, calls, Next train through all five services, end and return to live GPS. |
| Station names and replay limits | The [station lookup](../firmware/atlas_pro/src/journey_stations.h) uses the first and last rail legs. | Host: five rates, clock wrap, changes, transfers, a late phone observation and a sleep across arrival. Badge: Nice-Ville to Shanklin, 24 h 31 min. |
| Network location | [Sidecar 1.14](phone-assist.md#network-sharing-in-version-114) can share network positions. The badge uses a separate likelihood for these observations. | [Home test](phone-assist.md#first-home-trial-18-december-2026): four distinct measurement times. Check calibration on a train. |
| Phone motion | Sidecar 1.17 records during searches or for the whole journey. The [turn experiment](rail-turns.md) runs in host replay. | Android emulator: screen lock and search boundaries. Host: real route geometry and synthetic turns. Check handling and turns on a train. |
| Between trains | Suspend matching. Keep the journey open. Save connection time separately. | Badge: start and resume during replay. Host: walk beside a railway, gap, resume, start on foot and save. Check a real crossing. |
| Journey timeline and Träwelling | Planned: leg boundaries, review and optional private drafts. | Test offline edits and duplicate prevention. |

## One journey, many legs

A journey runs from the rider's start point to their final destination. A leg is a train ride or a connection.
A connection can include a walk or ferry before, between or after trains.
Keep the journey open across midnight, time zones, changes of station and changes of travel mode.

Use this example to test the design:

1. Start a journey in Nice. Take the sleeper to Paris.
2. Transfer from Paris Austerlitz to Gare du Nord. Take Eurostar to London.
3. Walk across London, including a section beside the railway. Take a train to Portsmouth.
4. Take a ferry. Finish the journey at the far end of the crossing.

## Map and train picker

Keep the map as the home screen. Tap its footer to open the train picker.
Offer both actions for an automatic match and for a train the rider selected.

| Rider action | Result |
| --- | --- |
| **Change trains** | End the current rail leg. Start automatic matching immediately. Return to the same map. |
| **Between trains** | End the rail leg. Start a connection. Keep the clock and GPS recorder running. Show **Resume matching** in the footer. |
| **Resume matching** | End the connection. Start a rail leg at the current position. Resume automatic matching. Keep **From / To** available. |

**Change trains** already works on the Europe badge. Leaving the picker with automatic matching active still permits a train guess.
**Between trains** gives the estimator an explicit rider observation. Keep that state through sleep until the rider resumes or finishes the journey.

During a connection, use the measured position and its uncertainty in the [same estimator](rail-fusion.md).
Suspend train selection, timetable motion and track snapping. Show a gap when position evidence runs out.
Keep walking and ferry positions for replay. Exclude these intervals from train speed, station dwell and model scores.
Start the connection with one tap in the picker. Let the rider identify a walk, ferry or bus ride later.

Carry position evidence across leg boundaries. Apply a delayed fix at its measurement time.
Keep the old train's motion and delay with its leg. A measured platform stop can help identify the next train.
Count the visit once, even when the rider changes trains at the same platform.

## Show the same call on the map and in Trip details

Open the calls for the active leg from **Trip details**. Also offer the calls from the current service in the picker.
Keep the whole footer as one touch target. **Back** returns to the previous screen. **Home** returns to the last map.
Keep **Probability** in the main menu.
Use [optional phone observations](phone-assist.md#phone-observation-trial-in-version-113) in the same estimate as the badge receiver.

[Station calls sketch](../examples/field-atlas/europe/plan-calls.png) · [Endurance sketch](../examples/field-atlas/europe/plan-endurance.png)

These sketches use the 540 × 960 panel and the timetable for IR26 2319. The observations and forecasts are examples.

### Station calls

- Open at the current interval. Show past and future passenger calls from the first station to the last.
  Track each visit by service date, run and sequence. A loop can visit the same station twice.
- Put arrival above departure. Show the published times beside the journey times.
  Use plain times for observed events, `~` for estimates and a dash for a missing event.
  A partial observation of a stop can give only one event. Leave the other event open.
- Draw the train on the line between calls. Use the marker's distance along the displayed route as the fraction of that interval.
  At a stop, keep the train on the station dot through the dwell.
  For uncertain progress, show the range on the line. Show separate ranges for distinct peaks.
- Keep the page in place while the rider reads earlier or later calls. Offer a jump back to the train.
  When the automatic match changes, offer the new service without moving the reader to a different list.
- Use each station's local time. Mark a change of time zone or date between rows. Calculate durations in UTC.

Read the visible rows with [RideLookup::readCall](../firmware/atlas_pro/src/card_schedule.h).
Skip passing points in the list. Keep them in the motion model.
The [active route window](../firmware/atlas_pro/src/card_passage.h) can cover only part of the service.
Read the schedule independently of this window. Show the schedule alone beyond forecast coverage.

### Train footer

Use the active leg's next call: `IR26 2319 > Airolo    ~13:03 / 13:04   ~+2m`.
Show the predicted arrival first and the predicted departure second. The delay refers to arrival.
At the platform, emphasise departure and its delay until the train leaves. Show only arrival at the terminus.
Preserve times and delay when shortening a long station name. Keep the candidate count for an unresolved service.

Use the same [weighted trajectories](rail-fusion.md) for all three views.
For each trajectory, find the times of arrival and release at each call.
Apply the dwell and departure rules on that trajectory. Then take the weighted median for each event.
A long dwell can absorb an arrival delay. A missed observation stays distinct from a measured stop.
**Previous** and **Next** identify the interval at report time. Even with **0m**, the running pace stays uncertain.

### Endurance map

Show this header only in **Endurance**. Keep the full map height on Zoom, Terrain and Overview.
Use the same full height when BOOT returns to the live map.
Replace the live clock with the snapshot time and the next planned map time.
For example: a moon, `12:58`, an arrow and `Next map 13:08`. Keep the BOOT shortcut visible.
The [power planner](endurance.md#when-the-badge-wakes) also wakes for short receiver and battery checks.
The page can update early for the first position. Use the actual display deadline. Keep the panel still between updates.

Keep the solid marker at the snapshot position. Try two hollow diamonds at five minutes and at the next update.
Use a dashed line along the predicted railway. Keep the present probability band distinct.
Combine overlapping time marks during a dwell. Give station names priority.
Where routes diverge, show separate likely sections or omit the forecast overlay.
Keep the snapshot readable with an uncertain clock, a missing position or a USB connection.
Use elapsed time for the deadline. Identify a clock change across a border.

## Trip details and history

- **Start journey** sets the start time, including before the first fix. Keep earlier recorder data outside the journey.
- **Trip details** shows a timeline with the current leg first. Show the service, stations, local times and delay.
  Expand a leg to see measured calls, partial dwell times, GPS gaps and moving speed percentiles.
  Keep scheduled times, estimates and measurements distinct.
- Show total elapsed time, rail time and connection time separately. Store UTC and show each station's local date and time.
- **Finish journey** saves the whole timeline from any leg. Use the back arrow to cancel.
  Keep the journey open if the save fails. Replace the separate reset screen and duplicate cancel button.
- **History** lists journeys by date, origin and destination. Open a journey to inspect its legs or replay it.

The Europe firmware uses the [SD archive](offline-rides.md#save-a-whole-trip). Flash holds older summaries and emergency records. Keep a small index so opening History reads only the visible page.
Give each journey and leg a stable ID. A journey can span several [recorder sessions](offline-flight.md#export-after-the-ride).
One session can also contain several journeys. Save boundaries and corrections as events.
Recover the last verified event after a restart. Support index rebuilds from the journal.

## Replay any saved journey

The Walensee demo and [saved journeys](offline-rides.md#replay-a-ride) share the regular maps and trip screens.
The [input reader](../firmware/atlas_pro/src/journey_input.h) reads the original observations and rider actions in delivery order.
A separate clock controls the speed. Pause it to compare the same instant across screens.
Keep the saved marker and probability samples for comparison. Add direct jumps to station calls in a later version.

### Station limits and statistics

The recorder keeps the first and last identified rail legs. A correction replaces the selection on the same leg.
**Change trains** or **Between trains** closes the leg. The first train can start before boarding.
The last train can continue after the rider leaves. Use passenger calls on the dated run and the recorded call index.
For an older selection, use the public departure before the tap. Use the last arrival up to the leg boundary.
A recorded station visit supplies the observed time when available. Mark timetable times with `~`.

The limits control the screen and replay meter. The estimator receives the original input stream in time order.
Process earlier inputs in short groups. After 0.8 s, show **Replay controls** with the progress through recorded time.
Keep the route estimate and reset the replay meter at the first station.
Stop before the first input after arrival, even when **Next train** crosses a sleep interval.
The start and end names stay outside the positioning model.

### Open a long recording

The Shanklin–Neath file starts the evening before the journey. The first measured station is at tick 40,077,253.
The [timeline](../firmware/atlas_pro/src/journey_input.h) processes 25,716 inputs before the first map.
These include 15,828 positions, 6,158 reception reports, 1,268 direction surveys and a wake after a 24-minute gap.
The station pair and both limits already occur in the journey header.

The [reader](../firmware/atlas_pro/src/journey_tape.h) verifies the checksum of each row in the batch.
It keeps compact rows and decodes each input in order. A refill stops on a read boundary.
A failed read leaves the previous cursor and decoder in place for a retry.
The [card driver](../firmware/atlas_pro/src/sd_ride.h) requests 20 MHz for these read-only transfers.
It retries at 4 MHz after an error. The writer continues at 4 MHz.
During opening and seeking, the badge processes up to 32 receiver passes in one loop.
It checks for touch input and an 8 ms time limit between passes. One card transaction can take longer.

### Check the Neath opening

The host compared revisions `877a2e9` and `2cf276d`. Start each tape with the station limits from the same
header or verified cache. Count through the first event after the boarding tick. Leave that event for playback.
Measure the reader, checksum, decoder and timeline with cached files. Exclude the estimator and screen.
Use one warm-up and seven timed passes. Repeat the comparison in reverse order.

| Before the first map | Previous | Batched |
|---|---:|---:|
| Inputs applied | 25,716 | 25,716 |
| Card sessions for the tape | 201 | 77 |
| File reads | 911 | 835 |
| Bytes read, including read-ahead | 9,283,280 | 8,516,400 |
| Minimum transfer time at requested clock | 18.57 s | 3.41 s |
| Host median time, first comparison | 85.61 ms | 22.41 ms |
| Host median time, reverse comparison | 86.52 ms | 22.18 ms |

The transfer calculation uses eight bits per byte. Card setup, filesystem traffic, commands, retries and calculation add time.
The 105,411 journal rows before the first map also require 19,438 receiver passes.
The badge used to return to the outer loop after each pass. The new loop groups ready passes.

Reading to the end of all four saved files gave the same 44,934 decoded inputs in the same order.
The full Neath file used 106 sessions in place of 281. The Nice–Shanklin file used 31 in place of 69.
The separate [field replay](field-twin.md) produced identical output files for 21 December with both boarding models.
The [archive tests](../tests/test_journey_archive.cpp) include a read error in the second file of one batch,
a phone measurement split across two batches and progress across a clock wrap.

For a badge check, open **Saved rides** and tap **Replay** on a long recording.
Check that **Opening** advances, **Pause** holds the clock and **Stop** restores the live ride.
Open the same recording again and let it reach the map. Read the serial `INPUT ready` line.
Compare `elapsed_ms`, successful `fills`, verified `rows` and `read_ms`. The time includes pauses and ends before map drawing.
Check the first station, the first service selection and the last station against the original recording.

### Review journey limits

For the next screen, show the legs and transfers between these limits. Let the rider correct boarding and arrival separately.
Keep the original event, the correction time and the effective call. Retain the complete recording for comparison.
Show the observed duration and coverage of each speed sample set. Sparse GPS can miss most of the train ride.
Compute journey statistics for the reviewed interval. Keep measured stops separate from the timetable calls.

Test a change six seconds before the scheduled arrival. Use the tap time, nearby positions and calls to rank possible stops.
Keep the approaching station and the previous station available for review. Apply corrections to the timeline and statistics.
In a replay of the original evidence, supply each rider action at its recorded time.

### Import a flash summary for replay

Save the output of USB command `j` in a private text file. Use the original **FIELDLOG** folders in recording order.
Select the flash sequence and the matching type 5 boundary. Count the boundaries from 1, including **Reset only**.
Check the dates against the recording.

For a single session on the badge, connect USB and open **Saved rides**. Generate the import command on the host:

```sh
python3 tools/ridebook/import_journey.py /private/FIELDLOG/0123ABCD \
  --summaries /private/serial.txt --sequence 14 --split 1 --usb-request
```

Send the resulting `!j` line to the badge. Wait for `IMPORT verified=1`.
The badge checks the flash summary and all recorder bytes through the chosen split before it publishes the file.
For a card adapter, select a free SD file number in decimal.

```sh
python3 tools/ridebook/import_journey.py /private/FIELDLOG/0123ABCD \
  --summaries /private/serial.txt --sequence 14 --split 1 --number 1 --output /private/staged
```

This example creates `/private/staged/RAILTRIP/00000001.TRJ`.
Copy the file to the same relative path on the card. Keep the eight-digit file name and the original **FIELDLOG** folders.
The header contains the original summary. Each reference identifies a file, an offset and a forecast checksum.
The flash summary stays in the list. The SD copy has the **Replay** button.

### Recalculate a recording

Start with the original `FIELDLOG` folders and [Sidecar recordings](../android/rail-sidecar/README.md#read-the-files).
Read the [recorder events](offline-flight.md#use-the-observations) in file order.
Use type 5 for trip boundaries and type 4 with flag 32 for train changes.
Type 13 gives the sleep interval. Let the rider identify a walk or ferry during that interval.
Show phone coverage separately when the badge slept.

Use [types 24 and 25](offline-flight.md#score-a-frozen-european-forecast) for comparison.
The badge samples forecasts about every 15 seconds when the receiver has power and the queue has space.
The player reads badge and phone fixes, reception counts, badge channel directions, phone clock replies, rider choices and wake events.
It recalculates tunnel and terrain evidence from the original measurements. A cached fix enters at delivery with its measurement age.
Old phone exchanges contain counts for raw range votes and phone sky reports. These counts cannot reproduce the individual measurements.
Keep the separate phone reference private for validation.

Preserve the firmware version and matching atlas and timetable editions.
Keep service dates, rider selections, measurement times, receipt times, sources and uncertainties.
Keep predictions separate from observations. Replay the phone evidence that reached the badge at the original delivery time.
Use the remaining phone fixes for comparison.

Support missing speed and bearing. In a four-hour phone recording, 1,469 of 10,702 positions lacked a bearing.
A host test passed the other 9,233 samples through the [Walensee reader](../firmware/atlas_pro/src/gps_replay.h).
Keep all valid positions in the new player. Preserve real gaps through tunnels and sleep.

## Optional Träwelling check-ins

Keep the badge usable offline for the whole journey. Put account access and uploads in Rail Sidecar.

1. With rider consent, copy leg summaries to the phone. Keep GPS traces, satellite data and walks private.
2. Prepare one draft per eligible leg. Match the service date, train and actual boarding and alighting stations.
   The rider can travel on only part of a service. Ask for review when several services fit.
3. Show the proposed journey and visibility before submission. The rider can correct, approve or skip each draft.
4. Queue approved drafts offline. On reconnect, check eligibility and reconcile previous submissions before retrying.
   Keep the remote check-in ID with the leg. Offer manual review for an expired window or an uncertain result.

Use [Träwelling's OAuth guidance](https://help.traewelling.de/en/safety-and-security/apps/).
Check the [API](https://traewelling.de/api/documentation) for supported modes, check-in windows and duplicate handling before implementation.
For a missing service, offer the [manual journey workflow](https://help.traewelling.de/en/features/manual-trips/) for eligible categories.
A local ferry leg stays in History even when the service is unavailable online.

## Acceptance checks

- Replay the example above with a Channel Tunnel GPS gap. Verify one journey, correct local times and a continuous UTC timeline.
- Compare the call list, footer and map at a long dwell. Check the arrival delay, time gained and departure delay.
- Scroll across a repeated stop, a route window boundary, midnight and a time zone change. Keep the selected row in view.
- Check **Previous** with **0m** halfway through a long run. A position measurement should narrow the initial band.
- Count Endurance redraws with the forecast overlay. Check the extra first fix, a platform wait, a fork and BOOT.
- Switch between all four maps. Verify the header and its reserved space appear only in Endurance.
- Walk beside a railway and cross water. Verify that matching resumes only on request.
- Save nine journeys, restart during a later save and rebuild the index. Replay the first journey.
- Seek across a transfer with a late phone fix. Verify the original leg assignment and an unchanged live trip.
- Interrupt an upload after the server accepts it. Reconnect and verify one check-in for the approved leg.
