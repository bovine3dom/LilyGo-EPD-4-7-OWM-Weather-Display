<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Endurance map

Open **Main menu → Endurance map**. Use live GPS and unplug USB. The terrain map stays on the glass between updates. On battery, the tag reads **BOOT: live map**. Tap BOOT to return to the ordinary terrain map, touch controls and saved frontlight level. A restart selects the ordinary live map.

![The Endurance map row in the firmware menu](../examples/field-atlas/switzerland/endurance-menu.png)

Use the ordinary map for a continuous receiver survey or a detailed station dwell record. Endurance mode samples parts of a ride. The trip clock, selected train and forecast remain available across naps. The ride recorder marks gaps between receiver windows. It credits measured movement and dwell during the windows. The [SD recorder](offline-flight.md#record-to-the-sd-card) saves each pending batch before the receiver supply goes off.

## Battery reserve

- At **15%** on battery, the badge selects Endurance once. The receiver history, train choice and trip clock stay in RAM.
- Tap **BOOT** for live terrain. This choice lasts until you connect USB or the gauge recovers to 18%.
- Connect USB during automatic Endurance to return to the previous map. Manual Endurance stays on its preview page.
- At **5%** on battery, the badge checks the gauge again. It saves the trip in **History** and closes the [ride log](offline-flight.md#record-to-the-sd-card). It then switches off. Connect USB to charge and start the badge. The next boot starts a fresh trip.
- BOOT sleep also checks for 5% charge. The panel and GPS stay off during each periodic check.

The badge checks both USB indicators after the save and again before battery isolation.
A cable connection keeps the trip open. If a save or switch fails, the badge retains RAM in light sleep.
It tries again after two minutes. Connect USB to resume the trip.

## When the badge wakes

| Deadline | Input and action |
| --- | --- |
| Map | Draw a snapshot on entry and every ten minutes. If the first page lacks a marker, draw one extra snapshot at the first available position. Read the clock as the time of the snapshot. Tap BOOT for the live map. |
| Position | Estimate the time for the position spread to reach eight map pixels (120–600 m). The train model supplies the spread and speed uncertainty. A route without a usable timetable uses the last real fix and a growing motion allowance. A station call or a difference of three model standard deviations brings the next check forward. The planner learns how much lead time to allow from the first useful fix after receiver power-up. |
| Reception | On a supported service, check the mapped tunnel interval in the direction of travel. Both ends of the position band must fit inside the bore. Use twice the model spread, with at least 80 m on each side. Aim the next check before the earliest plausible exit. A recent measured fix inside the bore, a large forecast error or an uncertain route keeps earlier checks available. Unknown track gets the ordinary search policy. The maximum continuous receiver-off interval is five minutes. |
| Recovery | Give a cold receiver two minutes to acquire. A promising sky or a history of slow acquisition can extend the window. After a miss, wait 30, 60, 120 or 240 seconds. During a retry, 24 seconds of continuous weak reports can end the search early. A fix, improving reception, a report gap or a large forecast error restores the longer search. A trusted tunnel uses its portal schedule. A trusted transition from a missed bore to open track releases the retry delay. A short check inside a confident bore requires actual weak reception reports. Time with the receiver off contributes no tunnel evidence. |

A successful window needs three distinct usable receiver epochs and at least eight seconds of receiver time. A station or a surprising observation needs 20 seconds of sustained fixes. An unresolved moving train gets 22–48 seconds of fixes: the matcher needs a continuous 20-second, 400-metre trace to establish movement. These are starting values for field measurement.

The ESP32-S3 uses [timer and BOOT light sleep](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/sleep_modes.html). It retains PSRAM, the open ride and the panel's ink state. The display supply, touch controller, frontlight and receiver can all be off between updates. During acquisition the GPS stays powered. The CPU can sleep between complete [receiver bursts](opentrailpaper.md#sleep-during-acquisition). A separate power check runs within 60 seconds, or 20 seconds with the charger watchdog enabled. A healthy battery supply enables automatic naps. USB keeps the badge available for the console. An active receiver configuration test finishes before the first nap.

### Battery target and snapshot check, 15 December 2026

The fully charged badge reported 1,498 mAh. The 5% shutdown threshold leaves about 1,423 mAh for a trip from full charge.
A 72-hour run needs a mean discharge current of 19.8 mA or less.
The [earlier BOOT tests](field-power.md#overnight-discharge-12-december-2026) gave 4 mA and 40.5 mA under different conditions.
Measure the idle load again with the current card and firmware.

The [eight-hour simulation](../tests/test_endurance.cpp) uses the same eight tunnels, stops and time to first fix for each run.
The planner checks for a coming station call independently of the snapshot timer.
A new graph, clock minute or speed estimate goes into the next snapshot. GPS observations enter the model at measurement time.

| Screen policy | Snapshot requests | Requests with GPS off |
| --- | ---: | ---: |
| Six pixels, earlier build | 2,760 | 2,488 |
| 1 minute | 480 | 423 |
| 2 minutes | 240 | 207 |
| 5 minutes | 96 | 87 |
| 10 minutes | 48 | 39 |
| 20 minutes | 24 | 15 |

All six runs used 233 GPS windows, 2,959 receiver seconds and eight successful tunnel exits.
The simulation assigns zero time to computation, Bluetooth and panel work. Measure battery use on the badge.

1. Select Endurance with the card installed. Run on battery for at least 30 minutes. Use the same location and phone settings for each run.
2. Connect USB. Send `v` after the next power check. Read `ECO1` and `ECO2`.
3. Divide `quiet_sum_mA` by `quiet_n` for the mean discharge current at quiet wakes. Use several samples.
   Each sample comes from the usual gauge check after at least ten seconds of uninterrupted timer sleep with GPS and the panel off.
   The charger and battery checks exclude USB samples. This is a sample at wake. Use capacity change to measure the whole interval.
4. In the [ride report](../tools/ridebook/endurance_report.py), compare `quiet_mean_mA` with `mean_battery_mA`.
   The latter uses the first and last battery readings in the session. A USB exit can follow those readings.
   `powered_sleep_s` counts CPU naps during GPS acquisition. `quiet_sleep_s` counts the other naps.
   `snapshots` counts completed map submissions. `draw_s` covers the application work through submission. Panel waveforms can continue after submission.

If the quiet current exceeds the whole-run budget, check the idle loads first.
Compare BOOT sleep with the same firmware and charge level, first after a verified SD write and then without the card.
Power off before each card change. The card shares its supply with the processor.
If quiet current is low, compare the cost of GPS windows, panel updates and phone requests on matched trips.

### Acquisition naps

After a short scheduled break, the badge can ask the L76K to reuse its last solution.
This [hot restart](gnss-acquisition.md#short-interruptions) requires a recent measured fix before power goes off.
A fix on wake cancels the command. After 15 seconds of search, the badge can send the current orbit data.
The ordinary map and BOOT use the standard startup sequence.

Read `hot_starts` in `ECO2`. The ride report also counts completed hot searches that used fallback orbit records (`hot_fallbacks`).
Compare `median_hot_first_fix_s` with `median_ordinary_first_fix_s` and the timeout count.
The medians use windows with a local fix. A phone reply can end a window before that fix.

The badge checks for one-second GGA and RMC pairs and complete satellite lists at 115,200 bit/s.
After three clean intervals it waits 55 ms after the last byte.
The timer wakes the CPU 220 ms before the next expected burst.
The panel must be parked and the Bluetooth controller idle.
The charger check, map update and acquisition deadlines can shorten the nap.
The minimum interval is 250 ms.

Send `v` after reconnection. Read the `RXWIN` counters for this boot.
`windows` and `room_ms` give the opportunities before other deadlines, including time on USB.
`naps` and `slept_ms` count actual sleeps with the receiver powered.
These sleeps also count towards `ECO1` sleep time.
Check `irregular`, `pairs_lost`, `sky_lost`, `errors`, `late` and `blocked`.
A delayed application read can change the spacing between two complete reports.
If both GPS time stamps show consecutive seconds and all checks pass, the badge learns the timing again.
It waits for three clean intervals. `retimed` counts these restarts.

A suspected loss around a nap suspends acquisition naps until restart.
`stop` gives the first cause: 1 for a bad sentence, 2 for uncertain or missing time,
3 for a broken GGA/RMC pair, 4 for a missing satellite list and 5 for a wake over 110 ms late.
Ordinary receiver-off naps remain available.

### Check the effect of USB output

[Arduino-ESP32 2.0.14](https://github.com/espressif/arduino-esp32/blob/2.0.14/cores/esp32/HWCDC.cpp#L74-L90)
sets a 100 ms timeout per write after the first connection.
Repeated writes to a full queue can delay receiver reads.
On battery, firmware `47b15f1` sends console output only when space is available.
The SD recorder still receives each observation. A console request restores the reply timeout.

1. Use profile build `2877636` or later. Start a [USB discharge series](field-power.md#compare-several-short-sleeps-on-one-discharge).
2. After the gauge settles, send `v` and save the `RXWIN` row.
3. Send `!eco2` for the battery setting or `!eco1` for the 100 ms control.
4. Wait for 90 seconds of Endurance. The badge disconnects USB data during this interval.
5. On reconnection, check the charger and the next SD log write. Send `v`.
6. Compare the `RXWIN` counter changes. Check `ECO2 powered_sleep_ms`.
   `USBECO` gives the number, total time and longest time of the power polls and their reports.
7. Use a fresh series for each repeat. Keep the receiver conditions and phone settings constant.

The trial checks the charger at five-second intervals. BOOT ends the run.
The badge restores USB power and data automatically.

Firmware `f926358` checks each complete GPS sentence when it reads a buffered group.
A delayed read can contain two complete seconds. The earlier guard could count the second pair as missing.
Use `ECORX` on this firmware. It gives the counter changes up to the start of USB reconnection.
Check for `initial_stop=0` and `stop=0` so that each run starts and ends with acquisition naps available.

### USB comparison, 15 December 2026

Boot `57e29795` of `f926358` ran three 90-second tests. The GPS supply stayed on.
The laptop checked the serial port 84 times in each test. The port stayed offline for all checks.
USB power and data returned after each test. The badge verified each subsequent SD write.

| Console setting | Time for 18 polls and reports | Longest poll | CPU naps | CPU sleep | Mean of 18 current samples |
| --- | ---: | ---: | ---: | ---: | ---: |
| Send when space is available | 382 ms | 22 ms | 90 | 46.014 s | 63.8 mA |
| Wait up to 100 ms per write | 11,196 ms | 622 ms | 72 | 37.698 s | 58.0 mA |
| Send when space is available | 383 ms | 22 ms | 87 | 41.826 s | 65.4 mA |

The badge received all 270 GPS report pairs. All satellite lists passed the checks.
The last run had one irregular interval. The badge learned the timing again and kept naps available.
The receiver searched for a fix throughout the tests.

The new setting gave the CPU more time to sleep. The five-second current samples gave higher means with this setting.
The sample interval can select the same part of each receiver cycle.
Each run used 2 mAh at the resolution of the gauge. Use longer runs to measure the energy difference.

## Window and walking test, 15 December 2026

Firmware `02138cb` ran Endurance for 5,617.8 seconds on battery. The frontlight stayed off.
The first hour was indoors. The final half hour included two walks and a shop visit.
The type 12 start and end records give the capacity change.
The USB battery trace and the [SD counters](offline-flight.md#read-counters-with-usb) give the intervals below.

| Measurement | Result |
| --- | ---: |
| Capacity | 1,499 to 1,411 mAh |
| Mean current from capacity change | 56.4 mA |
| Timer sleep | 4,036 s (71.8%), 87 naps |
| GPS supply on | 1,507 s (26.8%) |
| CPU sleep during acquisition | 0.503 s |
| Map submissions | 10 in 3.44 s of application work |
| Current at 77 quiet wakes | 41–43 mA, mean 41.8 mA |
| 56 intervals over 10 s with GPS off at both polls | 35 mAh in 3,098 s (40.7 mA) |

The two quiet measurements agree to about 1 mA. The 72-hour target requires 19.8 mA over the whole trip.
At the measured duty cycle, 95% of the starting charge gives about 25 hours.
The [BOOT sleep comparison](field-power.md#card-comparison-15-december-2026) gave 42 mA with the card and 5 mA without it.
Also check the acquisition nap guard. The final receiver report had `blocked=1` and zero late wakes.

The badge got local measurements in five of 25 searches. All five came on the return walk.
The first took 114 seconds. Four short breaks of about 12 seconds separated the successful windows.
The next four searches took about 47, 43, 65 and 59 seconds each.
Use these costs to check the minimum off interval after a slow acquisition.

The phone spent 107.1 seconds in eight badge-requested GPS searches over 95.2 minutes.
All eight replies arrived. The estimator received four fresh positions and one distinct older position.
It received both outdoor positions. The shop request returned zero signals.
The range calculation matched satellites to orbits in 23 of 24 code epochs.
Fourteen matches came from two indoor searches without a phone fix.
The walk had no timed rail path. The estimator applied zero range updates to a train.
Use a trip with a known service to measure their effect on position.

## Indoor timetable test, 14 December 2026

The rider selected a Glasgow–Edinburgh service while the badge stayed indoors. The battery trace covered the end of Endurance and the return to USB.
View 11 is Endurance. View 2 is ordinary Terrain.

| Consecutive battery samples | Duration | GPS supply on at polls | Panel frames | Gauge drop |
| --- | ---: | ---: | ---: | ---: |
| Endurance, oldest part of the ring | 50.0 s | 11 of 11 | 31 | 1 mAh |
| Terrain | 3,515.3 s | 700 of 700 | 28,358 | 135 mAh |

The transition occurred between 904.7 and 909.7 seconds after startup, near the first receiver timeout.
The cause of the transition is unknown. The earlier firmware selected Terrain on a BOOT edge, a sleep error or an unexpected wake.
The Terrain interval averaged 138.3 mA from the change in capacity. The frontlight stayed off.
The first interval is too short to measure consumption over a full endurance cycle.

The revised firmware uses [EXT0](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/sleep_modes.html#external-wakeup-ext0)
for BOOT during a nap. It checks the button level before and after the GPIO handover.
A sleep error or another wake source keeps the receiver and ink deadlines in force.
The next nap attempt follows a delay of 1, 2, 4, 8 or 16 seconds. BOOT and the power checks stay active.

A one-hour host test supplied weak reports every second and zero fixes. Receiver time fell from 1,440 to 495 seconds.
The initial search retained its two-minute allowance. The eight-hour replay below retained all eight tunnel exits.
The repeat session lasted 1,447.0 seconds. The CPU slept for 1,139.7 seconds (78.8%) in 41 naps.
The badge supplied the GPS for 275.5 seconds (19.0%). It recorded zero sleep errors and zero unexpected wakes.
BOOT ended the session. The gauge fell from 1,491 to 1,470 mAh over 1,401.2 seconds of consecutive battery samples.
This gives 54.0 mA for that interval. Compare runs with the same route, reception and panel activity to measure the saving.
The sample intervals vary during sleep. Use the capacity change and elapsed time for the complete interval.

For a short repeat test, select Endurance and unplug USB for at least ten minutes.
Leave BOOT alone until after the export. Reconnect USB and allow one minute for the power check.
Send `b` to [export the battery trace](field-power.md#read-the-trace), or `v` for the latest session summary.
Read the `ECO1` line:

- `state` gives the active state or exit reason: USB, BOOT, view change, battery guard or receiver supply error.
- Divide `sleep_ms` and `gps_ms` separately by `elapsed_ms` for the CPU sleep and receiver duty fractions.
- `naps` counts successful sleeps. `failures` and `other_wakes` count sleep errors and unexpected wake sources.
  `error` gives the last sleep error and `wake` gives the last successful wake cause.

The summary stays in RAM until the next session or restart. The ride recorder also saves the two fault counts.

## Check the prototype

On 12 December the laptop verified field build `7138034` and then the [standby update](field-power.md#overnight-discharge-12-december-2026) `06c804f`. The second application uses 6,523,104 bytes. The two patches used 104,764 and 48,296 bytes. Both retain all eleven embedded field data sets. The live map started and the badge verified its first write on the card. Use the checks below for the battery test.

An eight-hour host replay included eight simulated tunnel exits, running legs and platform stops. The policy reacquired at all eight exits. It requested 2,760 map updates, including 2,488 with the receiver off. The simulated receiver was off for 25,841 of 28,800 seconds (89.7%). The replay advances directly to a deadline during a receiver-off interval. It assigns zero time to panel work and wake overhead.

At 24 m/s and 40 m per pixel, six pixels take ten seconds of travel. Of 2,735 threshold crossings, 2,065 woke the simulated badge for movement alone. Another 455 shared a wake with a GPS or other display deadline. The badge was already awake for 215 crossings. A physical gauge measurement is required for battery life. The [ordinary BOOT sleep measurement](field-power.md#overnight-results-11-december-2026) provides a reference.

1. On USB, select the endurance map. Check its menu row and the **Unplug to nap** tag on the panel.
2. Take the badge off USB. Check **BOOT: live map**. Tap BOOT once between draws. Check the live marker, touch and saved frontlight. Repeat from the menu and reconnect USB during a nap. Allow one power-check interval for the console.
3. For a route test, use an open running section, a tunnel and a station call. Compare a repeat trip on the normal terrain map at the same frontlight level. Check the first measured fix after each tunnel and the position difference at that fix. The sampler can miss part or all of a short station dwell.
4. [Export the ride](offline-flight.md#export-after-the-ride). Run `python3 tools/ridebook/endurance_report.py trip.ride`. Compare `asleep_pct` (CPU sleep) with `receiver_off_pct` (GPS supply off). The report also gives elapsed time, time to first fix, successful and expired windows, and gauge change in mAh. A partial interval ends at its last saved event. The report keeps location and service details in the private file.
