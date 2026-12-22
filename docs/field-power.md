<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Measure the badge on battery

For automatic receiver and display naps on a ride, see the [endurance map](endurance.md). The battery test below measures individual loads.

For [overnight motion delivery](overnight-power.md), disconnect both devices.
The badge uses its battery gauge and sends each reading to Rail Sidecar.

## Measure battery current with USB connected

Use an `H752_ATLAS_PROFILE` build and leave the cable in place.
The [board schematic, sheet 1](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/hardware/T5%20E-paper%20S3%20Pro%20V1.0%2024-12-24.pdf)
shows separate USB data lines and charger input.
The [BQ25896, sections 9.2.3.1 and 9.2.3.3 and table 6](https://www.ti.com/lit/ds/symlink/bq25896.pdf)
can put the input in high impedance mode (`EN_HIZ`).
The battery then supplies the system. The laptop still supplies voltage to the cable.
Use physical disconnection for connector and power loss tests.

1. Check for USB power, at least 30% charge, and clear fault registers.
2. Send `m` and wait for the main menu. Keep the frontlight setting constant.
3. Send one complete command from the table. The badge reports `USBBAT start`.
4. Wait for `USBBAT restore=1`. Check the next `CHARGE` row for `hiz=0`, `pg=1`, `otg=0` and `fault=00/00`.
5. Check the input and charge limits before the next test. Send `b` to [read the trace](#read-the-trace).

| Command | Measurement |
| --- | --- |
| `!bat1` | 20 seconds on the main menu. Check for `hiz=1` and negative battery current. |
| `!bat2` | 15 seconds of timed BOOT sleep. Use the menu or the live zoom map. Send `v` after wake to read the last `USBBAT sleep` row. |
| `!bat3` | The [shared-supply comparison](#compare-the-shared-gps-supply-with-the-older-serial-test). Allow five minutes. |

Send `x` to end an awake test early. A BOOT tap also ends the test.
The sleep reading uses the gauge before the receiver, panel and charger restart.
Use rows with `valid=1`. The current is a signed reading at wake.
The awake test accepts battery intervals only with input isolation and measured discharge.
USB data activity can add to current draw. Compare against a cable-free reference for each operating state.

The badge saves a recovery record in NVS before it sets `EN_HIZ`.
It restores the input on completion, cancellation or a failed check.
The profile build also checks the recovery record at startup and retries a failed restore on each power poll.
The diagnostic preserves the charge safety timer and the battery switch.

Use firmware `192a7d1` or later for these commands. On 15 December 2026,
boot `74d541f4` reported `pg=1` and 5 V at the charger input during isolation.
The menu test gave 91, 92 and 91 mA of discharge. Charging resumed at +324 mA.
The timer test gave **42 mA** at wake with the SD card installed.
The earlier cable-free test gave the same reading.
The timer woke the badge in the same boot. The next settled charger reading was +284 mA.
The input, charge and voltage limits were 500 mA, 384 mA and 4.192 V.

The same boot completed the full comparison with the frontlight off.
The panel stayed at frame 61. All three tests restored USB power automatically.
The charger reported +345 mA after the full comparison. All fault registers were clear.

| Supply test with the SD card installed | On | Off | On again | Mean on minus off |
| --- | ---: | ---: | ---: | ---: |
| Cable removed, `1564ab9` | 88.5 mA | 86.5 mA | 89.2 mA | 2.4 mA |
| Cable connected, `192a7d1` | 89.2 mA | 87.0 mA | 88.5 mA | 1.9 mA |

The phase means agreed to within 1 mA in this pair of tests.
The cable-connected comparison gave 367.6, 358.0 and 363.8 mW.
Use repeat runs to assess small changes.

### Compare several short sleeps on one discharge

Use a profile build from `92fc4b1` or later. Open the live zoom map. Set the frontlight to zero.
Use a card with a working map and ride recorder.

1. Send `l`. Check for `result=verified`, `pending=0` and `failures=0`.
2. Send `!bat4`. Wait for `USBBAT start mode=4`. Allow at least 25 seconds for the gauge to wake.
3. Check for `hiz=1`, negative current and clear fault registers. Send `!bat2` for the standard sleep.
4. After each wake, send `v`. Check the step number and `valid=1`. Send `l` and check that `synced` increases.
5. Send one of the [card test commands](#card-shutdown-tests) at a time. Repeat step 4. Finish with `!bat2`.
6. Send `x` to restore USB power. Check for `USBBAT restore=1` and the charger values in step 4 of the USB test.

The badge accepts each sleep until 280 seconds from the start. It restores USB power at 300 seconds.
A busy receiver or display can delay the next command. Use the same step again after `USBBAT busy`.
The [BQ27220 gauge](https://www.ti.com/lit/ug/sluubd4a/sluubd4a.pdf) can take 20 seconds between samples in sleep mode.
A short test that starts with a sleeping gauge can give the previous USB reading of zero.

A full battery can set both FC and TCA in `BatteryStatus` (section 2.7). The series permits discharge with both flags set at 95% or more.
During USB restore, TCA keeps charging off. The laptop then supplies the badge.
The usual charger policy can start charging when the gauge permits it.

## Run the overnight test

Use the separate `h752_battery` image. It includes the fixed rail graph, the test schedule and the radio drivers.
The test draws that graph directly. The `h752_europe` travel image keeps the battery gauge, charging controls and Endurance mode.

Build the fixture with the local Swiss test assets. Check the image before the application-only update.

```sh
pio run -d firmware/atlas_pro -e h752_battery
python3 tests/check_battery_image.py --env h752_battery
```

1. Open **Main menu → Settings → Battery test**. For a full run, start with a well-charged battery. The guard requires at least 30%, 3.50 V and a battery temperature of 5–40 °C throughout. Leave the badge in one place. A window gives the GPS receiver a better chance of a fix.
2. Unplug USB. Tap **Full: ~2 h 10**. Allow about **38 minutes awake and 90 minutes asleep**. For the sleep measurement alone, tap **Sleep: 90 min**. An SD card is optional. Leave it as it is: the test uses raw reads and preserves the card.
3. Leave the badge overnight. It saves the results, displays them, and returns to BOOT light sleep after one minute on battery. Tap BOOT to wake it. Use **Stop** or tap S3 to pause the awake test. BOOT can end a timed sleep early. USB insertion ends a battery measurement at the next power check.
4. Open **Battery test** to read the saved results. After a power cut, choose **Resume test** on battery. The badge repeats the interrupted minute, then continues from the next saved stage. An interrupted timed sleep needs a fresh 90-minute interval.

Sleep and test time count as gaps in an open ride. The test restores the saved brightness, CPU frequency, touch and normal receiver policy. Its synthetic positions, station searches and speed stay separate from the ride.

### What changes in each pass

The ESP32 replays the same one-minute ride past Murg at 120 km/h. Each pass starts at the same point. Render requests follow the elapsed time. The driver receives a new marker only when the ink changes. The test repeats its parked baseline and runs the 2/10 Hz scale comparisons in both orders.

| Comparison | Work on the badge |
| --- | --- |
| Marker and scale | Close (4 m/pixel) and wide (515 m/pixel) maps at 2, 10 and 25 position targets/s. A separate close run draws at 10 Hz in RAM. |
| Map redraw | Close and wide pans of 30 screen pixels every 10 s. A separate close run clears and repaints the panel every 15 s. |
| GPS and LoRa | Shared supply off → supply on with SX1262 in standby → LoRa continuous receive → standby → supply off. The log gives valid GNSS sentence and fix counts, time to first fix and the SX command status. A failed standby check leaves a shared-rail measurement and excludes the LoRa difference. |
| Wi-Fi and Bluetooth | Wi-Fi listens on channel 1. Bluetooth LE scans passively at a 40 ms interval and window. Each runs separately. The test sends no radio traffic and keeps no received packets. These readings cover listening, not transmission or association. |
| Light and controls | Parked with frontlight off, low, medium and high; 80 MHz CPU; touch controller held in reset; panel supply off. The normal static panel already times out after about five seconds. |
| Storage and calculation | Shared GPS supply on for both card stages, SX in standby when fitted: SD initialized and idle; fixed 4 KiB reads up to ten times/s over the first 64 MiB; a rail filter with noisy fixes and a 15 s tunnel; a search of the pilot timetable once/s with a private position history. |
| Sleep | Remaining capacity at both ends of a 90-minute BOOT light sleep. Brief wakes check the battery and service the existing charger policy. A difference below 2 mAh is shown as below useful gauge resolution. |

Each awake stage begins with 15 s for settling. A stage needs at least 30 s of accepted battery intervals. The test integrates signed current and voltage with elapsed time. It excludes long sampling gaps, USB power, and incidental full clears. The deliberate clear stage includes its clears. Screen counters separate paint requests, completed driver frames, base renders and render time. Card reads, synthetic fixes, timetable searches and GNSS counters cover the whole stage. A skip code identifies an unavailable peripheral. A missing SD card still permits the other tests.

The GPS UART and shared SPI pins are released when the shared supply is off. The initialized card is compared with the shared-supply reference. The card read stage uses the same powered reference as the card idle stage.

The [LilyGO radio example][lora] gives the H752-01 pins and shared supply. The firmware uses the [Wi-Fi driver][wifi] and the [Bluetooth controller interface][ble] directly. Radio reception and time to GPS lock depend on conditions at the badge. Repeat the test in the same place before acting on small differences.

### Saved results

The badge commits and reads back a checkpoint in internal flash at each awake gauge sample (about 5 s), at each stage boundary, at sleep entry, and about every 10 minutes of measured sleep. Each complete stage occupies at most 128 bytes of payload. A power cut leaves the last committed sample. A resume replaces the unfinished stage from its start. The next **new** full run reuses the raw stage slots. Export this run first if you want to keep both. Ordinary application-only flashes preserve the NVS partition, the ride archive, and these results.

Send lowercase `b` in the existing console, or use the free serial bridge after waking and reconnecting:

```sh
python3 tools/field_atlas/get_power_trace.py /tmp/badge-evening.txt --wait 120
python3 tools/field_atlas/trial_report.py /tmp/badge-evening.txt
```

The `BT2` section holds the durable results: one identifier per run, sealed and partial rows, raw tuples (stage, age in ms, mV, signed mA, frame counter modulo 512), and sleep capacity in mAh. The report uses only sealed, measured stages for power differences. Check the two GPS references and actual frame counts when comparing loads. The parked reference keeps the CPU awake and runs the position replay. The sleep stage measures the sleeping badge. The recording overhead is present in all awake stages. Storage preflight reserves a flash page for reclamation and checks space before the full test. The following `PWR1` section contains the ordinary ride trace.

### Checks before the first run on the badge

The offline ESP32-S3 build contains the Swiss and Riviera map and all 22 field timetables. See the [menu and close-map replay](../examples/field-atlas/switzerland/battery-test.png) from the firmware compositor. The host replay checked the menu and footer bounds, train position, duplicate frame suppression, and the complete 38-stage order. In one minute the compositor requested **120 / 510 / 562** close-map paints at **2 / 10 / 25 Hz**. The wide map requested **21 / 25 / 27**. These counts describe the host replay. The gauge and the driver on the badge supply the actual power and completed frames. Host storage tests cover interruption at every five-second checkpoint, reopening from a separate process, a failed commit, and a short record.

The laptop verified the app-only write on 10 December 2026 at 23:13 UTC. The badge booted on USB at 94% charge, detected the touch controller and loaded the field maps and station index. To check storage from the console, send `?` and look for `BENCH ready_storage=1`. For the overnight run, unplug USB and tap **Full: ~2 h 10**. Look for **BATTERY TEST 1 / 38** on the map. After the run, wake the badge and export the saved stages with `b`.

[lora]: https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/examples/lora_recv/main/main.ino
[wifi]: https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/network/esp_wifi.html
[ble]: https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/bluetooth/controller_vhci.html

## Overnight results, 11 December 2026

The H752-01 saved [38 stage records and 432 gauge samples](../examples/field-atlas/switzerland/battery-20261211-9f2cb48f.txt) in run `9f2cb48f`. The samples reproduce the recorded duration, energy and frame total for each stage. The badge measured 36 stages. SD initialization returned `-104` in the other two. Card power remains unknown.

The table gives whole-badge power for the same 120 km/h ride. Each value uses two passes. The GPS supply and frontlight were off. The requested rate controls marker positions. A single paint can use several panel frames.

| Map scale | Power at 2 requests/s | Power at 10 requests/s | Panel frames/s at 2 → 10 requests/s |
| --- | ---: | ---: | ---: |
| Close, 4 m/pixel | 278 mW | 375 mW | 6.0 → 20.6 |
| Wide, 515 m/pixel | 221 mW | 223 mW | 1.05 → 1.05 |

At the close scale, the 10 Hz replay used **191 mW** when it drew the marker in RAM alone. Sending the changes to the screen added **184 mW**. At the wide scale, the marker crossed fewer pixels and the driver skipped repeated positions. With the panel still, the rail filter and a timetable search once per second were both within 1 mW of the parked reference.

| Change from nearby control stages | Whole-badge power change |
| --- | ---: |
| GPS and radio supply on, LoRa in standby | +134 mW |
| LoRa receive, with the shared supply already on | +23 mW |
| Wi-Fi listen / Bluetooth LE scan | +282 / +292 mW |
| Frontlight low / medium / high | +76 / +151 / +345 mW |
| Parked CPU at 80 MHz instead of 240 MHz | −46 mW |

The receiver sent valid sentences during the radio tests. It reported zero position fixes. Repeat this measurement with a sustained fix to estimate the cost of tracking outdoors.

During the 90-minute BOOT sleep on battery, remaining capacity fell from **1,392 to 1,386 mAh**, about **4 mA** on average. A second sleep ended on USB. Only the first interval gives a battery-only measurement.

To reproduce the stage report, run `python3 tools/field_atlas/trial_report.py examples/field-atlas/switzerland/battery-20261211-9f2cb48f.txt`.

## Overnight discharge, 12 December 2026

On the SD recording build `4667f93`, the gauge fell from 1,488 to 495 mAh during 29,244.701 seconds of BOOT sleep on battery. This gives **122.2 mA**. The first reading after wake was −122 mA. The one sleep interval kept the same boot ID and the same panel and renderer counters. The two boundary samples read the peripheral flags before shutdown and after restart. They give no evidence of the supply states during sleep.

The standby build keeps the card deselected after a verified close. Arduino-ESP32 2.0.14 calls `GO_IDLE_STATE` (CMD0) on driver release. A [project-local build step](../firmware/atlas_pro/sd_standby.py) removes that final reset. All initialisation resets and file synchronisation remain. [Washington University measured increased SD current after teardown on ESP32-S3](https://neurotechhub.wustl.edu/micro-sd-card-low-power-showdown-part-ii/). This is a hypothesis for the badge. The build also releases pins to the unpowered radio and samples the gauge and expander before peripheral restart. Compare capacity across a long BOOT sleep on battery.

On standby build `06c804f`, the gauge fell from 454 to 352 mAh in 9,056.68 s of BOOT sleep. This gives **40.5 mA**. The pre-restore sample read −40 mA. The expander reported GPS enable low and panel power good high at that instant. The panel and renderer counters stayed constant. Two awake boundary samples and a sleep interval shared one boot ID. The 3,390 s of usable awake intervals in the trace averaged 334.1 mW. The frontlight was off.

## Card comparison, 15 December 2026

Both BOOT sleeps used firmware `267451a` with the frontlight off. USB was disconnected at both boundaries.
Each interval kept the same boot ID, panel frame count and paint count.
The first run had a verified card log. The second used the internal flash log.

| Card | Sleep duration | Remaining charge | Current at wake | Average current at wake |
| --- | ---: | ---: | ---: | ---: |
| Installed | 992.754 s | 1,500 → 1,489 mAh | 42 mA | 42 mA |
| Removed before startup | 1,076.294 s | 1,499 → 1,498 mAh | 5 mA | 5 mA |

The last two columns give the discharge magnitudes from the two gauge registers in the wake row.
The whole badge drew 37 mA more at wake with the card installed.
The first run averaged 39.9 mA from the change in charge.
The second drop was one gauge step. Use a longer interval to measure that average.
The [Endurance measurements](endurance.md#window-and-walking-test-15-december-2026) also gave 41–43 mA at quiet wakes with the card installed.

Build `9723f9c` sends one byte of all ones with chip select high before it stops the SPI clock.
[The card uses these clock pulses to release its data output](https://elm-chan.org/docs/mmc/mmc_e.html).
[Some cards stay active until they receive the pulses](https://github.com/greiman/SdFat/issues/351).
The repeat with the card installed used 11 mAh in 960.292 s (41.2 mA).
Both wake readings were 42 mA. The badge resumed from BOOT sleep and verified the next card write.
The extra clocks had no measurable effect on sleep current.

### Compare SPI pins during one battery sleep

Use an `H752_ATLAS_PROFILE` build and the live rail map. Leave the card in the badge.

1. With USB connected, send `l`. Check for `SDRIDE` with `result=verified` and zero failures.
2. Send `S`. Check for `SDPINS armed`. To cancel, send `x`.
3. Within 20 minutes, unplug USB. Wait ten seconds. Tap BOOT to sleep.
4. After three minutes, tap BOOT to wake. Reconnect USB. Send `b` and read the `SDPINS` rows before a reset.

The test uses the usual BOOT power checks. It takes two gauge readings per step, ten seconds apart.
The card stays deselected and the radio supply stays off. Each step records the signed current,
the rolling average and the pin levels at wake. The hexadecimal mask uses bits 3 to 0 for CS, SCK, MOSI and MISO.
The steps compare the usual inputs, driven CS high, clock low and weak pulls on the data lines.
The last two steps repeat the clock and original input settings.
A guard trip or early wake restores the normal pin settings and keeps the completed samples in RAM.
After 160 seconds the badge stays in ordinary BOOT sleep.

### Pin results, 15 December 2026

Build `db77898` took 16 readings in 160.254 seconds. BOOT sleep lasted 208.767 seconds.
Each value below is the whole-badge discharge current at a timer wake.

| Step | Pin settings | At 10 s | At 20 s |
| ---: | --- | ---: | ---: |
| 0 | Standard inputs | 43 mA | 42 mA |
| 1 | CS driven high | 42 mA | 42 mA |
| 2 | CS high, clock low | 42 mA | 42 mA |
| 3 | Add MOSI pull-up | 43 mA | 43 mA |
| 4 | Pull both data lines up | 43 mA | 43 mA |
| 5 | Pull both data lines down | 40 mA | 40 mA |
| 6 | Repeat step 2 | 42 mA | 42 mA |
| 7 | Repeat step 0 | 42 mA | 42 mA |

All 16 masks were `9`: CS and MISO high, SCK and MOSI low.
The [board schematic, sheet 2](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/hardware/T5%20E-paper%20S3%20Pro%20V1.0%2024-12-24.pdf)
shows a 10 kΩ pull-up (R16) on MISO. It marks the MOSI pull-up (R13) as NC.
The readings show digital levels at wake. A voltage measurement can identify intermediate levels on the shared pins.
Keep the standard settings. The lowest pair was still 35 mA above the card-free wake reading.
After wake, the map reader fetched terrain and tracks and the recorder verified the next write.

### Shared supply with the processor awake, 15 December 2026

The [serial test](#compare-the-shared-gps-supply-with-the-older-serial-test) on `db77898` used the same card.
The frontlight stayed off. The frame counter stayed at 138 for all three phases.

| GPS and LoRa supply | Mean power after settling | Approximate discharge current |
| --- | ---: | ---: |
| On | 367.2 mW | 89 mA |
| Off | 442.2 mW | 108 mA |
| On | 366.6 mW | 89 mA |

The whole badge used **75.3 mW more** with the supply off.
That build kept the UART and radio control pins configured during the test.
Current can pass through signal pins to an unpowered device. The gauge measures the sum of all loads.
The revised test releases the same pins as BOOT sleep and Endurance.

On USB connection the panel cleared and changed pages. The log shows a manual clear.
Boot ID `e74487d3` stayed the same. Uptime advanced from 899.049 to 1,229.051 seconds.
The updated USB reader checks a complete command before it changes the display.

Build `1564ab9` repeated the comparison with the card installed and the frontlight off.
The gauge gave **364.0 → 355.6 → 366.6 mW** for supply on, off and on.
The off phase used 86.6 mW (about 21 mA) less than the earlier off phase.
Within the new run the saving against the mean of the two on phases was **9.7 mW** (about 2.4 mA).
These values apply to the awake badge. BOOT sleep and Endurance already released the pins.
The 37 mA difference between sleep tests with and without the card still needs investigation.

The menu stayed at frame 355 through USB reconnection. Boot ID `9e1ce8e4` stayed the same.
The USB rejection count increased from one to two since the bench check.
The power export completed. The receiver resumed at 115,200 baud.

### Card shutdown tests

On 15 December 2026, boot `3c93c0ce` of `92fc4b1` completed 11 sleeps in one discharge.
The standard timer ran for 15 seconds. The other timers ran for 12 seconds.
The table gives whole-badge current at wake, before peripheral restart.
The supply column refers to GPS and LoRa. The card shares the processor supply.

| Command | Supply | Test after final log sync | Discharge |
| --- | --- | --- | ---: |
| `!bat2` | Off | Standard sleep | 42 mA |
| `!sd01` | On | Both chip selects high | 44 mA |
| `!sd02` | On | Clock low, MOSI high | 41 mA |
| `!sd03` | On | Clock low, MOSI low | 42 mA |
| `!sd04` | Off | Read ten ready bytes, then 128 clocks with CS high | 42 mA |
| `!sd05` | Off | Also check card status (CMD13) | 42 mA |
| `!sd07` | Off | Wait two seconds with CS and MOSI high before supply shutdown | 42 mA |
| `!sd08` | Off | Drive CS high, clock and MOSI low after shutdown | 40 mA |
| `!sd06` | Off | Check status, then reset card (CMD0) | 104 mA |
| `!sd09` | On | Same card reset | 105 mA |
| `!bat2` | Off | Repeat standard sleep | 42 mA |

CMD13 returned two zero bytes. Both CMD0 tests returned 1, the idle-state response.
Keep the [driver close procedure](../firmware/atlas_pro/sd_standby.py).
Resetting this card after close added 62 mA with the radio supply off.
Each wake kept the same boot ID and returned to the map. The recorder verified new rows after each wake.
The USB restore completed with clear fault registers. The battery was full.

### Card pins during radio power changes

Boot `050cf9ea` of `656ba85` ran two more series. It kept the card installed for all 20 sleeps.
Each timer woke the badge. Each wake gave a verified log write.
Each series started and ended with a standard sleep. All five standard readings were 42 mA.

| Command | Supply | Condition | Discharge at wake |
| --- | --- | --- | ---: |
| `!sd08` | Off | CS high, SCK and MOSI low after shutdown | 40, 39 mA |
| `!sd10` | Off | Latch CS high before shutdown | 43 mA |
| `!sd11` | Off | Also latch SCK and MOSI low | 40 mA |
| `!sd12` | Off | Same latches, release UART before shutdown | 40 mA |
| `!sd13` | Off | Also pull MISO down weakly | 40 mA |
| `!sd14` | Off | As step 12, hold SX1262 in reset | 40 mA |
| `!sd15` | On | As step 11, hold SX1262 in reset | 39, 40 mA |
| `!sd16` | Off | Latch CS, release UART first, sample pins after wake | 42, 43, 42 mA |
| `!sd17` | On | Send the 18-second CASIC standby request to the L76K | 44 mA |
| `!sd18` | On | Latch CS, sample pins after wake | 44, 45 mA |

The standby request gave the same reading as step 1 in the first series.
[Another L76K test](https://github.com/badriram/l76k-at6558-agnss/blob/main/results/2026-10-17-heltec-l76k.md) also found continued receiver output after this command.

Steps 16 and 18 sample the [ESP32-S3 ADC inputs](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/peripherals/adc.html)
after the gauge reading. Each value averages eight conversions.
The [SX1262 has a weak pull-up on NRESET](https://cdn.sparkfun.com/assets/6/b/5/1/4/SX1262_datasheet.pdf#page=54).
The pins can have voltages between the supply limits, even when a digital read gives zero.
These voltages describe the signal pins. A current measurement in each supply would identify the load.

| GPS and radio supply | SX1262 reset | MOSI | SCK |
| --- | ---: | ---: | ---: |
| Off | 1,171–1,177 mV | 1,239–1,256 mV | 38–39 mV |
| On | 3,163 mV (upper limit) | 1,826–1,830 mV | 45–46 mV |

From `b52fff3`, BOOT and Endurance use the step 8 pin settings after a verified log sync and card close.
The badge releases the two pins before it starts the receiver. MISO stays an input.

Boot `2460c1f8` of `2877636` repeated the comparison with USB data disconnected by firmware.
The normal BOOT path gave **39 mA**, step 16 gave **42 mA** and the normal path gave **40 mA**.
The host lost the serial port during each sleep. The same boot resumed and verified the next SD write each time.
The 72-hour target for 95% of a 1,500 mAh battery requires 19.8 mA across the entire trip.
The remaining sleep current alone exceeds that budget.

## Restart during the stationary test, 13 December 2026

At about 06:01:13 CET the badge restarted on USB power. The [stationary recording](offline-flight.md#stationary-results-13-december-2026) spans both boots. Reset code 4 identified a panic. The 17,572-byte core dump passed its CRC check. The ELF prefix in the log agreed with the installed application. The symbol rebuild from `6aa7df0` had the same code addresses and sizes. One code byte differed in the boarding screen.

The main task failed the mutex owner check in `xQueueGenericSend` at `queue.c:832`. The call path was `powerCheck → h752::sample → readReg → TwoWire::beginTransmission`. At the same instant, the display task was in `i2c_master_cmd_begin` during `pcaReadReg` for panel power. Both paths used the same [Arduino Wire object](https://github.com/espressif/arduino-esp32/blob/2.0.14/libraries/Wire/src/Wire.cpp#L409). The main task tried to release a mutex that another task held.

The [power driver](../firmware/common/h752_charge.h) now uses the ESP32 I²C bus lock and private buffers. A register read uses one combined write and read. The driver checks the result and byte count. Panel control keeps its own Wire transaction state. To check a build on USB, compare successive `CHARGE`, `RF` and `POWER` rows. Check the voltage, battery percentage, panel frame counter and uptime. Use another long run to measure reliability.

The first check with `8d4c3d6` lasted 780 seconds. All 157 battery polls reported USB power and clear fault registers. The current ranged from +377 to +393 mA. The gauge went from 54% to 60%. The panel counter reached 2,888 in the same boot. The earlier failure occurred several hours into a run.

## Measure card activity on a ride

The [H752-01 schematic, sheet 2](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/hardware/T5%20E-paper%20S3%20Pro%20V1.0%2024-12-24.pdf) connects the card socket to VDD3V3. The processor uses the same rail. Firmware can deselect the card, stop SPI and group accesses. Supply isolation requires a hardware change. The 122.2 mA reading above applies to the complete sleeping badge. The isolated card current is unknown.

The [European build](europe-badge.md) records type 14 in an armed ride log. It uses the existing gauge samples. Each row covers a complete battery interval of about one minute. USB, BOOT sleep, an active endurance cycle, replay, a bench test or a gauge gap over eleven seconds starts a new interval. The report uses only complete intervals. To read a [private ride export](offline-flight.md#export-after-the-ride), run:

```sh
python3 tools/ridebook/sd_power_report.py trip.ride
```

- `mean_badge_mA` is the elapsed-time average of sampled discharge current. `gauge_drop_mAh` sums changes in the remaining capacity over `gauge_seconds`. Use a long interval for capacity comparisons. Each gauge step is 1 mAh.
- `atlas_sessions` counts card starts for the map, graph and timetable. `atlas_bytes` counts requested object data. `log_sessions` counts write attempts. `verified_rows` counts accepted records after readback. `session_percent` includes the work between reads. It measures the time the application holds the bus. The card can draw current after release.
- Compare `quiet`, `log` and `atlas` groups with the same view, light, receiver state and similar frame and redraw rates. The `mixed` group includes a change of view, light or receiver power at a gauge sample. Check write errors separately. Short current peaks can fall between gauge samples.
- For a controlled comparison, run the same battery test with the card installed and with the card removed. Power off before each card change. Use the same light level and receiver conditions. Compare the shared-supply reference, idle and read stages. Check the SD status before using a stage. Compare BOOT sleep separately.

## Measure an ordinary ride

Use the live map on battery for a few minutes. The badge samples at five-second intervals. It stores 720 samples in PSRAM, about one hour of awake use. USB can be absent throughout that hour. A reboot or power cut clears the trace. BOOT light sleep retains it. The trace contains power and workload data, without coordinates, train IDs or station names.

## Read the trace

1. Reconnect USB. Leave the badge running.
2. In the existing serial console, send lowercase `b`. This copies the ring to the laptop's serial log. The ride trace starts at `PWR1 begin` and ends at `PWR1 end`.
3. On the VM, use the badge's `device-logs` helper and the [report tool](../tools/field_atlas/power_report.py):

   ```sh
   device-logs --since 150 --tail 6000 --json | jaq -j .data > /tmp/atlas-power.txt
   python3 tools/field_atlas/power_report.py /tmp/atlas-power.txt
   ```

If the serial console is free, run `python3 tools/field_atlas/get_power_trace.py /tmp/atlas-power.txt --wait 120` instead. It requests a single export through the bridge. It preserves the modem lines and any active console.

The report selects the last complete export. It groups discharge intervals by GPS supply, fresh fix, frontlight level, screen and panel work. For each group it gives seconds of observation, time-weighted mean mW and mWh. It excludes USB, source changes, missing readings and sleep boundaries from running-power averages.

The laptop's field serial bridge also accepts one fixed local diagnostic request: `touch ~/.local/state/lilygo-serial/request-power` on the laptop. The owner writes `b` and keeps the existing console attached. Log retrieval uses the same commands above. On the first field test the previous serial bridge reset the S3 at cable insertion (`USB_UART_CHIP_RESET`), clearing the trace. The revised Linux bridge leaves the native serial control lines together and handles RFC2217 modem settings in memory. Compare the boot IDs before and after each cable test.

On 10 December 2026 the H752-01 kept the same boot ID across USB reconnect. With GPS on and the frontlight off, the moving map used **542 mW** on average over **155.2 s** on battery (**23.35 mWh**). This interval included six map redraws. The reading covers the whole badge.

The next export from the same boot included the first interval. It contained **425.2 s** of usable awake battery readings. Mean power was **465 mW** (**54.90 mWh**). GPS was on and the frontlight was off. The table groups zoom-map intervals by completed panel frames per second.

| Panel activity | Time on battery | Mean current out of the battery | Mean power |
| --- | ---: | ---: | ---: |
| At least 15 frames/s (mean 19.7) | 250.2 s | 134.4 mA | 540 mW |
| At most 1 frame/s (mean 0.5) | 155.0 s | 88.1 mA | 353 mW |

The overall mean includes another 20 s at intermediate activity or on a different screen. The **187 mW** difference between the two map groups includes processor and panel work. To measure the effect of update rate, replay the same movement at two rates with the same GPS and frontlight settings.

The fuel gauge measures **battery-side** signed current and voltage. Estimated discharge power in mW is `−mA × mV / 1000`. Current into a charging battery measures charge flow. USB can supply the running badge as well. Use an external USB meter for input power.

## Compare the shared GPS supply with the older serial test

Run this test while the badge can stay in one place. The middle phase turns off the shared GPS and radio supply for 90 seconds. Use passive recording during a train journey.

1. Charge the battery to at least 30%. Choose one frontlight level.
2. On serial, send uppercase `B`. The badge opens the main menu. Unplug USB within two minutes. Keep the menu open and the light level constant.
3. Allow about five minutes. The badge runs GPS **on → off → on** for 90 seconds each. It restores normal GPS operation at the end. You can cancel with `x`, by reconnecting USB, by leaving the menu, or by putting the badge to sleep.
4. Reconnect and export with `b`. The report discards the first 20 seconds of each phase and intervals with panel activity. It needs at least 30 steady seconds in each phase. It prints the phase means and `(on₁ + on₂) / 2 − off` in mW and mA for each run. Repeat in the same position. Compare trials with a fix and trials with sky obstructed.

The GPS supply bit is read back from the expander. Work counters include submitted paints, completed driver frames, whole-panel clears, base redraws and rendering milliseconds. The trace also records the sampled panel power-good pin. A five-second current sample can miss a short display pulse. Compare repeated operations over a measured interval; use a shunt and a faster meter for individual frames.

For a frontlight comparison, use the static menu and one GPS setting. Keep each light level steady for two minutes and repeat the initial level at the end. For a renderer comparison, keep light and GPS fixed and compare the menu, a moving marker, and deliberate map pans. The result measures the whole badge in each condition. Separate driver energy from render CPU energy with an external meter or a dedicated bench fixture.

## Sleep

BOOT turns off the frontlight, touch, GNSS and panel supply. Light sleep retains the track filters, timetable anchor, map and ride log. The display extrapolates from the last real measurement using elapsed time, including time asleep. The [fusion build](rail-fusion.md) follows the displayed train through its scheduled stops. With only a last speed, it projects for up to 70 seconds, including time asleep. A fresh GPS fix supersedes the prediction. A hollow marker and `~` before the speed identify extrapolation. Sleep time counts as a GPS gap in the trip record.

In the same ride, a battery-only BOOT sleep lasted **11 min 27 s**. The gauge reported **1,359 mAh** at both ends and **4 mA** discharge at the wake sample. A longer sleep is necessary to measure the average from the change in capacity.

The trace takes a sample at each sleep boundary. For a battery-only pair, the report shows signed current and the rolling average at wake. A negative value means discharge. Use a battery-only sleep of at least ten minutes for a capacity comparison. With at least two mAh of measured change, the report also gives an approximate average sleep current. Keep USB unplugged for the entire interval. Use a battery-side meter for low sleep currents. The charger safety policy and normal GPS duty cycle remain in effect.

On the H752-01, a BOOT wake kept the same boot ID after **20.5 s** of sleep. At **21.95 s** after the last fix, the estimated position on the Mittelland fast line was **677 m** ahead at **30.8 m/s**. Five seconds later it was **831 m** ahead with zero new receiver fixes. This checks motion and wake; measure power separately.
