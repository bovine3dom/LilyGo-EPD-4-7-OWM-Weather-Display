<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Journey history and Trip details: UI refresh plan

**Proposal for the Europe badge and Rail Sidecar.** For the installed controls, use the
[recording checklist](offline-flight.md#collect-a-paired-train-recording).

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
| **Between trains** | End the rail leg. Start a connection. Keep the clock and GPS recorder running. Show **Resume train matching** in the footer. |
| **Resume train matching** | End the connection. Start a rail leg at the current position. Resume automatic matching. Keep **From / To** available. |

**Change trains** already works on the Europe badge. Leaving the picker with automatic matching active still permits a train guess.
**Between trains** gives the estimator an explicit rider observation. Keep that state through sleep until the rider resumes or finishes the journey.

During a connection, use the measured position and its uncertainty in the [same estimator](rail-fusion.md).
Suspend train selection, timetable motion and track snapping. Show a gap when position evidence runs out.
Keep walking and ferry positions for replay. Exclude these intervals from train speed, station dwell and model scores.
Start the connection with one tap in the picker. Let the rider identify a walk, ferry or bus ride later.

Carry position evidence across leg boundaries. Apply a delayed fix at its measurement time.
Keep the old train's motion and delay with its leg. A measured platform stop can help identify the next train.
Count the visit once, even when the rider changes trains at the same platform.

## Trip details and history

- **Start journey** sets the start time, including before the first fix. Keep earlier recorder data outside the journey.
- **Trip details** shows a timeline with the current leg first. Show the service, stations, local times and delay.
  Expand a leg to see measured calls, partial dwell times, GPS gaps and moving speed percentiles.
  Keep scheduled times, estimates and measurements distinct.
- Show total elapsed time, rail time and connection time separately. Store UTC and show each station's local date and time.
- **Finish journey** saves the whole timeline from any leg. Use the back arrow to cancel.
  Keep the journey open if the save fails. Replace the separate reset screen and duplicate cancel button.
- **History** lists journeys by date, origin and destination. Open a journey to inspect its legs or replay it.

Use the 32 GB SD card for the archive. The current [eight summaries in flash](offline-rides.md#save-a-whole-trip)
can serve as a recent list. Keep a small index so opening History reads only the visible page.
Give each journey and leg a stable ID. A journey can span several [recorder sessions](offline-flight.md#export-after-the-ride).
One session can also contain several journeys. Save boundaries and corrections as events.
Recover the last verified event after a restart. Support index rebuilds from the journal.

## Replay any saved journey

Use the Walensee demo as a sample journey in the same player.
Support play, pause, speed changes, seeking and jumps to a leg or stop.
Keep playback separate from live recording and check-ins. Restore the live map on exit.

| Mode | Data and purpose |
| --- | --- |
| **As recorded** | Draw the saved marker, probability band and service at each snapshot. Show gaps in coverage. |
| **Recalculate** | Feed the original observations and rider actions through the current estimator in delivery order. Compare the result with the original estimate. |

### Import recordings from the current badge

Start with the original `FIELDLOG` folders and [Sidecar recordings](../android/rail-sidecar/README.md#read-the-files).
Read the [recorder events](offline-flight.md#use-the-observations) in file order.
Use type 5 for trip boundaries and type 4 with flag 32 for train changes.
Type 13 gives the sleep interval. Let the rider identify a walk or ferry during that interval.
Show phone coverage separately when the badge slept.

Use [types 24 and 25](offline-flight.md#score-a-frozen-european-forecast) for **As recorded**.
The badge samples forecasts about every 15 seconds when the receiver has power and the queue has space.
These snapshots support an approximate replay. Exact screen frames and some estimator inputs are absent.

For **Recalculate**, preserve the firmware version and matching atlas and timetable editions.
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
- Walk beside a railway and cross water. Verify that matching resumes only on request.
- Save nine journeys, restart during a later save and rebuild the index. Replay the first journey.
- Seek across a transfer with a late phone fix. Verify the original leg assignment and an unchanged live trip.
- Interrupt an upload after the server accepts it. Reconnect and verify one check-in for the approved leg.
