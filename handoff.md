Remote LilyGO ESP32 development

The development environment runs on this cloud VM. The physical LilyGO GPS/map device is connected via USB to my Linux laptop, which will have intermittent internet connectivity while travelling by train.

Connectivity

The laptop maintains an automatically reconnecting reverse SSH tunnel to this VM.

Available endpoints on the VM:

- "127.0.0.1:2222" — SSH access to the laptop.
- "127.0.0.1:4000" — RFC2217 serial interface to the ESP32.

The connections may disappear for several minutes and subsequently return. Design all tooling accordingly.

Tasks

Implement a small set of development utilities in the repository:

- "device-status": check laptop connectivity, USB availability, serial server status and any ongoing flash operation.
- "device-flash": compile firmware on the VM, transfer all required binaries and flash arguments to the laptop using resumable rsync, verify checksums, and initiate a detached local flash operation.
- "device-serial": provide interactive bidirectional serial access using pyserial and RFC2217, with automatic reconnection and bounded retry intervals.
- "device-logs": retrieve locally buffered serial logs, including output generated while the internet connection was unavailable.
- "device-reset": reset the ESP32 locally using the appropriate mechanism for this board.

Inspect the repository and identify the actual board, build system, serial interface and flashing requirements before implementing anything hardware-specific.

Flashing requirements

- Never stream firmware directly to the ESP32 over an unreliable network connection.
- Transfer and verify every required file before starting.
- Execute esptool locally on the laptop using a detached systemd user service or equivalent.
- Temporarily stop the serial server before flashing and restart it afterwards, including on failure.
- Use a lock to prevent overlapping flash operations.
- Persist flash output and exit status under a unique operation ID.
- If connectivity disappears, reconnect and inspect the existing operation rather than starting another flash.
- Do not modify eFuses, enable flash encryption or alter secure-boot settings.

Serial requirements

Use RFC2217 for interactive serial debugging. Maintain an independent, persistent local log of received serial data even when there is no remote client.

Only one local process should own the physical serial port at any time.

Check whether the device uses a USB-to-UART bridge or native USB-Serial-JTAG and accommodate USB re-enumeration if necessary.

Deliverables

Generate the laptop-side scripts and systemd user units, together with a simple installation script I can run locally.

Make the VM-side utilities straightforward for an automated coding agent to use. Document their commands in the repository's AGENTS.md.

Test disconnection and reconnection behaviour, and ensure losing the network during a flash does not interrupt the actual hardware operation.

Keep the implementation lightweight. Avoid introducing a VPN, heavyweight remote development infrastructure or unnecessary dependencies.

Hardware confirmed: LilyGO T5-4.7 E-Paper S3 Pro, H752-01 GPS variant.

- Native ESP32-S3 USB Serial/JTAG, not an external UART bridge.
- Expect /dev/ttyACM*; identify using /dev/serial/by-id/ where available.
- Enable hardware USB CDC in firmware.
- RFC2217 is for application-level serial communication only.
- Use local esptool for flashing and automatic bootloader entry.
- Handle USB disappearance and re-enumeration during resets and sleep.
- Optionally support actual JTAG debugging via locally running OpenOCD and a forwarded GDB port.

Official repository: https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO

Offline European map: use [edition 19](docs/europe-badge.md).
The rider confirmed an unmetered connection. The laptop copy is `~/.cache/lily-field-atlas/europe-20261213-19/`.
The VM source is `~/.cache/lily-field-atlas/transitous/europe-20261213/candidate19/`.
All 123 files passed the laptop checksum test. The 120 atlas objects use 4,413,543,175 bytes.
The manifest digest is `f3ba23b2cbb11fcffe940905b8bbfe38175cd52024216d9ca4b720b82e97f9a8`.
At 21:36 UTC on 13 December, the installer wrote source edition 19 as **card generation 1**.
The card manifest digest is `cee34734f591fd52cdf0d5a54fa931a700b753338bb3faed3a6773bd11400898`.
After a read-only remount, all 120 objects, seven credit files and 44 original logs passed verification.
The laptop unmounted the card at 21:37 UTC. The FAT32 volume has 26,860,093,440 bytes free.
The private laptop backup is `~/.local/state/lilygo-flash/backups/pre-europe-20261213-2133/`.
The VM copy is in `~/.cache/lily-field-atlas/return-20261213/private/pre-europe-20261213-2133/`.
The reader checked 58,817 records from 43 sessions. All CRCs passed. Each segment sequence was complete.

Flash and SD calls use [one estimator](docs/rail-fusion.md#use-the-same-estimate-with-flash-and-sd-data). See [route validation](docs/route-geometry.md). For the hardware check, send USB `A` twice, then `v` and `l`. Verify the Glenfinnan display, tap the location control, and check the live map and the picker. On a dated planet path, check for `FUSION source=card-route` from the first usable fix. Check the report count in a tunnel and the position band at a station.

The [offline sky test](docs/sky-forecast.md) has a separate VM directory at `~/.cache/lily-field-atlas/gps-acquisition/`. It contains the checked `europe.sky` experiment, `sky-lab-67ba029.bin` (6,537,680 bytes), the checksums in `sky.sha256`, and the host probes. The earlier lab image adds passive `RXSKY` diagnostics. The former field build checked [live terrain shadows](docs/sky-forecast.md#compare-live-rail-positions) from the flash map. Keep the separate sky experiment on the VM.

## Trip details and journey history

Use the [paired recording checklist](docs/offline-flight.md#collect-a-paired-train-recording) for the current badge.
The [journey UI refresh plan](docs/journey-ui.md) covers connections, walking, ferries, SD history, replay and Träwelling.

## Field badge, 14 December 2026

**Installed:** `europe-orbits-20261214-9b8552f`, `h752_europe`, source `9b8552fd5986c0fd1f1724fa22cf86c1d24ec7ba`.
The laptop completed the verified app write on 14 December at 16:30 UTC.
The VM image is `~/.cache/lily-field-atlas/endurance-1214/orbit-firmware.bin` (6,330,736 bytes).
SHA-256: `3b6d742512aa29e0fdf7a597c171d8d1b2adbdd93b8271cc347a1c5cc7601e98`.
The previous operation was `europe-evidence-20261214-2624056`.
The RTC and SD map started. At 16:31:14 UTC the phone authenticated with the existing bond.
At 16:31 and 16:41 UTC the automatic replies gave the clock and zero signal frames.
The second exchange lasted 18.6 seconds. The phone app version on this link is unknown.
Check `PHONE signals` with Rail Sidecar 1.9 or later and a clear sky.
See [orbit collection](docs/phone-assist.md#collect-orbits-on-the-badge) and [type 19](docs/offline-flight.md#use-the-observations).
See the [model audit](docs/rail-model-audit.md) for the calibration, remaining limits and next checks.
On the previous image the badge restored its RTC, probability band and SD map. USB `w` started the Walensee replay.
Seven possible services gave two resident route paths. At the first station, the list fell to two services.
USB `u` showed the same two paths as the map. USB `g` restored the receiver at 15:52:21 UTC.
The phone authenticated with the existing bond and sent a clock reply at 15:52:27 UTC.
The badge uses the extended position frame. Check the first broad position on the physical link.
Type 19 links badge delivery to the phone request ID. The live estimator applies positions in time order.

Use [Rail Sidecar 1.9.1](android/rail-sidecar/README.md#record-with-assist), source `6a8c88c`.
APK SHA-256: `0b5d83d9442288565182b477b66fde4ec367be828f17788f23fcb177768e8b5d`.
The 1.9.1 update describes satellite data and both GPS allowances in the consent dialog. Its transport matches 1.9.
The Android 16 emulator used a simulated Bluetooth peer. Both modes recorded and exported with the screen locked during sampling.
Choose **Requests only** for acquisition timing and **Continuous** for a trip reference.
See [Assist recording checks](docs/phone-assist.md#measure-an-assist-search).
Keep the paired badge and phone logs private. Check which phone epochs reached the estimator before scoring.

**Before extended observations:** `europe-manual-20261214-2b92b48`, `h752_europe`, source `2b92b48076202714c09b1640739eea146470ca93`.
The laptop completed the verified app write on 14 December at about 13:31 UTC.
The VM image is `~/.cache/lily-field-atlas/endurance-1214/manual-firmware.bin` (6,298,048 bytes).
SHA-256: `0d098802f3426307383373f378f543ef1c086127609259a3d87f098179a3a8a2`.
The badge restored the calendar and time zone. USB `h` and `v` confirmed the Bluetooth page.
The rider paired the phone with the preceding build. Keep the existing bond.
At 13:32:31 UTC this build accepted a 38 m phone fix from Rail Sidecar 1.3 after the flash.
The first observation gave a map centre. The rail estimate stayed empty.
Use [Rail Sidecar 1.5](android/rail-sidecar/README.md#start-assist) for long journeys. Assist stays active until stopped.
A manual GPS search can use up to 45 seconds.
See [request timing and reply codes](docs/phone-assist.md#rail-sidecar-14-field-test).

**Before the manual search update:** `europe-assist-20261214-255bd3b`, `h752_europe`, source `255bd3b4422f386cb95e6bc7366dc9efd697d9bd`.
The laptop completed the verified app write on 14 December at about 13:13 UTC.
The VM image is `~/.cache/lily-field-atlas/endurance-1214/assist-firmware.bin` (6,296,736 bytes).
SHA-256: `bb3cfd70c71b1955d87403164d235875b7a210202928d86ddcbceb19bf227e27`.
The badge kept UTC through a reflash with the [PCF8563](docs/world-clock.md).
USB `V` read 247 destinations. The panel counter advanced on the main menu, Settings, Date & time and Bluetooth.
The preceding build started and stopped Bluetooth twice. The controller returned to idle both times.
Use [Rail Sidecar 1.3](android/rail-sidecar/README.md#pair-a-badge) to test the first bond and a protected reply.
Check `PHONE` lines in the laptop log. USB `h` opens Bluetooth. On the profile build, `J` starts the exchange on that page.
Confirm digits on both devices in person. USB `v` checks the calendar. USB `a` opens Settings, then `q` opens Date & time.
The 14 December Endurance repeat trace is `~/.cache/lily-field-atlas/endurance-1214/repeat.txt`.

**Before phone assistance:** `europe-eco-prof-20261214-508210e`, `h752_europe`, source `508210e1492aeaf85988d43a5ffdcf0c268cc20a`.
The laptop completed the verified app write on 14 December at about 12:07 UTC.
Boot `a3c9b352` drew the live map, read generation 1 and verified its first ten ride records.
The verified `h752_europe` image is `~/.cache/lily-field-atlas/endurance-1214/eco-firmware.bin` (6,195,536 bytes).
SHA-256: `083ec0b27e5b828504caef7859c74354938c5b15bed430556dcbcddbbab5b3a4`.
The same folder holds the original `badge.txt` power trace from boot `7cf795f3`.
See the [indoor result and repeat test](docs/endurance.md#indoor-timetable-test-14-december-2026).
The [phone trial](docs/phone-assist.md#indoor-test-14-december-2026) has private reports under `~/.cache/lily-field-atlas/pixel-1040/`.

**Before the endurance update:** `europe-rank-prof-20261214-7101a1c`, `h752_europe`, source `7101a1c7b7f9aae00a9a3a2a6633a31a9026a06d` on `pro`.
The laptop verified the USB write at 10:07 UTC. The profile image uses 6,194,768 bytes with 358,832 bytes free.
SHA-256: `f81c396a57900c07deaa3274fbb8fc3fcdba1d9650120176878631f3bd71baca`.
Boot `9faf16da` opened generation 1. USB `V` submitted the keyboards in 45 ms and 27 ms. The Waterloo scan returned 247 destinations in 2.36 s.
USB `w` started the Walensee replay. The first map drew 42 strokes for two paths.
USB `u` opened **Position evidence** with two paths. The panel counter advanced from 171 to 232.
USB `g` restored live GPS and the rail map. The laptop resumed its normal serial service.
See `probe.log` in the laptop operation directory.

**Before the search and band update:** `europe-lines-prof-20261214-e236794`, `h752_europe`, source `e23679489292e67d1b1b51db79d2a449c0c0f323` on `pro`.
The laptop verified the USB write at 08:30 UTC. The profile image uses 6,192,784 bytes with 360,816 bytes free.
SHA-256: `76978d888f984314f96e6b4c00b8fe422b40e67cecc60d0c44d2a855fbdca4d6`.
Boot `7f7694f3` opened generation 1. The card has six optional files in `FIELDATLAS/fast`.
The [SD comparison](docs/atlas-accelerators.md#badge-results-on-14-december-2026) used USB `F`, `R`, `H` and `V`.
USB `o` opened the [north-up overview](docs/europe-badge.md#check-the-wide-railway-map).
USB `v` reported 114 frames and 3,191,123 bytes of free PSRAM. The laptop resumed its normal serial service.
The VM measurement file is `~/.cache/lily-field-atlas/page-lab14/lines-perf.log`.

For the next app use `tools/field_atlas/stage_app.py` with `europe-manual-20261214-2b92b48` as `--previous`.
Use `--rsync-path=.cache/lily-atlas-helper/rsync` with the laptop.
For the next build set `export LILY_SD_FAST=1 LILY_FAST_ATLAS="$HOME/.cache/lily-field-atlas/orbit-budget/compact.bin"` on the VM.
The [compact KEY2 cache](docs/europe-badge.md#build-the-flash-cache) uses 3,861,485 bytes.
SHA-256: `a36b10008bb081bc35cee1db5738f39735b04776dfce826a6b6f28027e1c7157`.
It uses the timetable index on the installed card. Check **From / To** with `nice` and `lyon`.
The first results should be Nice-Ville and Paris Gare de Lyon.
Use the Walensee replay to check the band and the parallel rows in **Position evidence**.
Add `PLATFORMIO_BUILD_FLAGS=-DH752_ATLAS_PROFILE` to the build command for USB measurements.
The previous [flash cache](docs/europe-badge.md#build-the-flash-cache) used 4,223,437 bytes.
SHA-256: `f93908829e0037d1128f5a878fd68023fa33d06d35c4a41f5bad3f24ee822733`.

**Before the SD comparison:** `europe-smooth-20261214-dc22ab4`, `h752_europe`, source `dc22ab4bcc51fe9b9898b43f7872bf469bdc1b4f` on `pro`.
The laptop verified the USB write at 00:40 UTC. The normal app uses 5,784,752 bytes with 768,848 bytes free.
SHA-256: `c44bd83afb019a260f2e83b60a3fd3e1380e7577fca48a16c7af57341c36aadc`.
The badge verified its SD log write and opened generation 1.
USB `o` showed the full atlas. The host and badge matched all six [zoom checks](docs/europe-badge.md#check-railway-zoom).
The [performance report](docs/europe-performance.md) has the station, map, panel and compression results.
The installed image passed the Walensee replay and the [two read checks](docs/europe-badge.md#badge-checks-on-14-december-2026).
USB `g` restored the live map at 00:44 UTC. The panel counter reached 2,399.
Check the panel contrast and the feel of a pinch by hand.

The earlier cache `~/.cache/lily-field-atlas/night14/grid.bin` uses 3,832,357 bytes for station searches and continental scenery.
SHA-256: `4df2da7512c13e9bbfb61c5856c377d7e2d5880ee67d66815e898ba3144f5c42`.
The private measurement logs are in `~/.cache/lily-field-atlas/night14/`.

**Before the overnight tests:** `europe-zoom-20261213-f6e4b46`, `h752_europe`, source `f6e4b460a289c82735ff35e2bfa09c08495bb0f9` on `pro`.
The laptop verified the USB write at 23:03 UTC. The app uses 1,935,008 bytes with 4,618,592 bytes free.
SHA-256: `683e40ca682cbffa9f57783bc6e16d698dfddc72568bb444502aed2de904c029`.
The badge opened generation 1 and verified the SD log write.
All six [zoom checks](docs/europe-badge.md#check-railway-zoom) gave the same railway pixels on the host and the badge.
USB `g` restored the live map.

**Previous European firmware:** `europe-cache-20261213-c939607`, `h752_europe`, source `c939607634e1d7329f4a2de2bb9e3a618da9dfc7` on `pro`.
The laptop verified the USB write at 21:49 UTC. The app uses 1,931,696 bytes with 4,621,904 bytes free.
SHA-256: `f5c1ada16694138e8c4c02f17a16196cb0f031efd4092b2fdb56f44f088cc90c`.
Boot `3cc7112c` restored the band and brightness, verified the SD log write and opened generation 1.
The [cache check](docs/europe-badge.md#badge-checks-on-13-december-2026) reduced the first departure lookup and redraw from 1,995 ms to 554 ms.
The live receiver resumed at 21:51:24 UTC. The badge verified another SD write. The gauge reported 100%.

**First European firmware:** `europe-20261213-484d1ce`, 1,931,328 bytes.
SHA-256: `19e84f1b3123836c7632b5741b0b098e68e225c8107c105513f12d9211976e13`.
The laptop verified this write at 21:41 UTC. Boot `21d38b7f` passed the [desk checks](docs/europe-badge.md#check-the-badge-at-a-desk).
The Walensee replay found seven trains in motion, two at the first stop and one at the second.
The band and marker switched to `card-route` at 21:48:24 UTC. The live receiver resumed at 21:48:51 UTC.

**Field rollback app:** `witness-20261213-484d1ce`, `h752_gnss`, source `484d1ce5aebefd8f71261da124d2066e56c93d8c` on `pro`.
The laptop verified the USB write at 21:17 UTC. The app uses 6,542,640 bytes with 10,960 bytes free.
SHA-256: `9555d296c22b919f296539baa08fa8ef941a6227ea7afa64abd1444312358195`.
Boot `ea8cfc49` restored the band, verified the SD write and entered the live map.
A USB check recovered 63 records with valid CRCs. The app resumed as `feb27a10`.
The field app includes the [screening model](docs/rail-fusion.md#distinguish-a-tunnel-from-a-shielded-antenna), speed estimates, frame timing and type 2 radio corrections.
Use a fresh operation ID for a rollback. Use the archived binary for this field version.

The private VM directory `~/.cache/lily-field-atlas/return-20261213/private/` holds the phone logs, serial snapshot and internal flash export.
The folders `west`, `east`, `morning` and `short` hold eight SD sessions.
The USB reader checked every record CRC. Keep each boot separate. Use the original recording assets for each replay.
The main comparison in `train.json` includes the earlier boots from `meggen/`. It starts at 09:30:47 UTC and ends at 20:12 UTC.
Exclude 12:15–14:22 UTC for the Milan walk. Use the same intervals with the [phone tools](android/rail-sidecar/README.md).
The archive `assets/` matches the final travelling app. The earlier type 4 events identify the train only.
The old radio log sampled every ten seconds. It permits a sensitivity test with the logged reports.
The latest app records each accepted report when space permits.
The comparison covers 22,970 seconds of badge GPS outages. The phone supplied fixes in 12,692 seconds.
For 6,895 seconds, the phone reported an accuracy of 25 m or better.
GPS L1 pairs added two seconds with the nearest phone fix more than 1.5 seconds away.
Use the [known-line trial](android/rail-sidecar/README.md#replay-gps-ranges-from-the-phone-alone) for the raw measurements.

**Phone comparison, 13 December:** The same private directory holds `train-manifest.json` for ten verified boots.
Use the [forecast test and results](docs/offline-flight.md#check-a-forecast-against-the-phone).
Files `summary7.json` and `summary8.json` use the 25 m and 10 m phone limits.
The last block in each file starts after Pavia. Keep the next journey separate for validation.
The installed app remains `c939607`. The source includes the new [departure check](docs/offline-rides.md).
The speed, noise and extended wait trials run on the host. For SD card rides, use the raw receiver comparison and type 18 scores.

**Previous travelling app:** `delay-20261213-380e5da` on `field-endurance-20261212` in `/home/olie/projects/.lily-h752-range-lab`. Source `380e5da7149d283ab226286552bfc8b272f2d303`, SHA-256 `47ed891a2e2c7dcd3f5664b8a60e927517c06ef70dfa87d180299b34699d3845`, 6,552,096 bytes. This version had 1,504 bytes available. The VM stores each operation in `~/.cache/lily-field-atlas/operations/`. Use the transfer tool `tools/gnss_wire/stage_field_debug.py` from `pro` with `--prepare-only` for local checks. Its default command sends data. Get the rider's approval before interrupting the live trip. The `--journey` option builds a delta with expanded timetable data. The laptop checks the full app hash before it starts the USB worker.

At 17:04 UTC the laptop verified the USB write after a 66,680-byte patch from `band-20261213-d513559`. Boot `ef12c80d` restored the rider's band setting and verified the SD write. The rider selected IC 641 again at 17:05 UTC. The map footer now uses the same delay units for all forecasts. The host replay checked the clock, text bounds, arrow and bottom margin.

At 16:51 UTC the laptop verified the USB write after a 74,963-byte patch from `tunnels-20261213-9f724c5`. Boot `09c0c9dc` restored the band and brightness settings and verified the SD write. The rider selected IC 641. At 16:53 UTC the badge drew 329 strokes on one path. The band now uses the panel frame. The former 64,800-byte allocation failed after the rider hid the band. At 16:57:41 and 16:57:46 UTC the badge logged `BELIEF band=0 saved=1` and `BELIEF band=1 saved=1`. At 16:58:21 UTC it drew 329 strokes again.

The rider reported the Savona arrival at about 17:57 CET (16:57 UTC). Scheduled arrival was 17:29 CET. In boot `09c0c9dc` at 17:57:03, the forecast gave 2,057 seconds of delay and a speed of 28.9 m/s. The receiver had sent 316 GGA reports without a fix. The Pixel fixes show a long wait at Savona, approximately 17:57–18:19 CET.

The VM build `874d55f` also has a revised field path at Genova Piazza Principe. For a log replay, use `firmware/atlas_pro/travel.bin` from the source commit for that boot.

At 16:17 UTC the laptop verified the USB write for [tunnel marks on the position band](docs/rail-fusion.md#see-tunnels-on-the-position-band). The patch from `traffic-20261213-d474122` used 67,715 bytes. Boot `bc20bd5b` verified its first SD write. The rider selected IC 641 on line 20 and enabled the band. At 16:20 UTC the log showed one path and 612 strokes. The receiver had sent 210 GGA reports without a position fix. The rider confirmed the centre dashes. The rider also reported a different approach track and movement on the map during the stop.

Keep the two sessions separate for the Genova Piazza Principe comparison. Before the update, the badge predicted arrival at about 17:14 CET, 53 minutes after the last fix. The rider reported arrival about two minutes earlier. The timetable gives 16:44–16:58 CET. In boot `bc20bd5b`, the rider changed the delay from +15 to +30 at 17:22:23 CET. The train was still at the platform. The prediction showed a stop at 17:27:50 and motion at 17:28:05. The delay selection alone gives 17:28. The rider estimated 17:29. The Pixel fixes show motion by 17:23 CET. By 17:29 the position was about 2.6 km from the station.

At 15:15 UTC the laptop verified the USB write after a 111,441-byte patch. Boot `80ef8fb1` verified the first SD write. The badge then received fixes and showed IC 641. The field model uses recent speeds and platform displacement. See the [Pavia replay and signal trial](docs/rail-fusion.md#predict-a-traffic-delay). USB `rail + signal` identifies receiver evidence. The OSM signal trial runs on the host.

At 15:07 UTC the laptop saved 1,276 records from boot `099f73fd` in private operation `range-20261213T150738Z`. The VM has a private copy under `~/.cache/lily-field-atlas/meggen/reader-099f73fd/`. Use the archived app `score-20261213-e653a8d` for source verification. The local signal files are in `~/.cache/lily-field-atlas/routecheck/`. Keep `field.sig` and `europe.sig` separate from the verified card edition.

The [opposing traffic experiment](docs/rail-fusion.md#test-opposing-traffic-on-single-track) runs on the VM. Use `routecheck/principe/field.met2` for the map and timetable of field boot `ef12c80d`. Use `routecheck/principe/pro.met2` for the revised field geometry on `pro`. The exact recording assets must match the archived firmware. Check `traffic_test` and `timing_test` in the energy replay. Keep the Milan walk outside all railway tests.

At 14:21 UTC the laptop saved 2,953 verified records from boot `c3c3fc7d` in private operation `range-20261213T142128Z`. The VM has a private copy under `~/.cache/lily-field-atlas/meggen/reader-c3c3fc7d/`. Use the archived app `soft-20261213-967c3f3` for source verification. Exclude the Milan walk from all railway comparisons. End the morning comparison at 12:15 UTC. Keep the next session separate.

The installed field image includes the through links, the speed profiles and the score of the forecast before GPS returns. It keeps the rider's stated delay during a wait at the boarding platform. Check the installed operation before each transfer.

The laptop checked `limit-20261212-6aa7df0`, saved the rollback image, applied a 151,675-byte patch and verified the app at 07:40:13 UTC. Boot `42bda482` reported 25 tables, speed limits on 26 lines, platform tracks ready, live GPS and a verified SD write. Over 780 seconds, all 156 receiver samples had a fix. All 157 battery checks reported USB power and clear fault registers. The panel counter reached 2,888. Check the [platform marker](docs/rail-fusion.md#distinguish-platform-tracks) and labels with the rider at a station.

**Overnight, 12–13 December:** the laptop saved both [SD sessions](docs/offline-flight.md#stationary-results-13-december-2026) and the [panic dump](docs/field-power.md#restart-during-the-stationary-test-13-december-2026) in its private operation `range-20261213T071712Z`. The SD reader checked 21,062 rows. The new firmware isolates the I²C battery transactions, verifies slow departures with raw displacement and keeps each fix during the check. It also preserves fresh satellite observations across delayed fixes.

**Overnight VM checks:** The local archive `~/.cache/lily-field-atlas/gps-acquisition/ride-brief-d47c4b6.pyz` contains the offline analysis scripts. Use Python 3 and the options above. The [Sunday service replay](docs/rail-fusion.md#replay-a-full-service-date) checks the board and loss cases. Read the one-second sweep results from `~/.local/state/sogotf/67927.stdout` (baseline `06fb3ab`) and `67941.stdout` (trial `1aafbcf`). Both jobs succeeded. At 60 seconds the count of synthetic differences over 100 m fell from 25,341 to zero in 10,078,413 comparisons. The trial has a separate worktree at `/home/olie/projects/.lily-coast-dec13` on `experiment/hold-departure-ramp`. The field and European builds now include the departure acceleration change.

**Final receiver test, 13 December at 07:53 UTC:** [full-rate MEAS and MEASX result](docs/field-gnss.md#full-rate-result-13-december-2026). Both 60-second tests gave 60 measured fixes and zero measurement headers. The laptop verified both ports and all 38 output rates. Boot `d0d94916` resumed the live map on `8d4c3d6`, verified an SD write and completed its own rate restoration at 49.953 seconds. The GNSS capture stayed on the laptop. The Europe operation stayed on the VM.

**Receiver test completed at 22:27 UTC on 12 December:** [Legacy MEAS](docs/field-gnss.md#test-the-legacy-meas-output), probe source `7a60108`. The VM stores `~/.cache/lily-field-atlas/gnss-wire/legacy-check/legacy/probe.bin` (2,400 bytes, SHA-256 `5b0e83f6eb3ea3859002c1946be0b126935c6f72bf558a69517e0b094e4b9121`). The saved `gnss-wire/status-2.json` contains `.report.rates["07/00"] = 0`. The VM summary is `gnss-wire/status-legacy-222554.json`. All 56 GGA reports had fixes. Both one-shot requests received acknowledgements and the periodic rate read back as 4. The receiver sent zero class 07 frames. Both ports and all 38 rates matched the originals after the test. The app then completed its class 03 test with measured fixes and restored the rates. The logger resumed with a live GPS fix.

The installed update includes the platform-track changes from `82c279c`. Compare `p25`, `tracks`, `ptrack` and `hollow` in one `FUSION` row. The automatic rail mode on boot `42bda482` had zero platform hypotheses.

The [line limits](docs/rail-fusion.md#use-the-line-speed) apply to the 25 flash sections and Zürich–Chur. Rebuild `speeds.bin` and `tracks.bin` from `pro` after a change to the journey book or pilot path. The new [path comparison](docs/rail-fusion.md#compare-paths-for-one-service) chooses the fast line for IC1 704 from Olten to Bern. The local path needs at least 362 seconds more. The [Luzern replay](examples/field-atlas/switzerland/density-luzern.png) checks three possible platform tracks for one selected service.

This app uses the [service braking curve](docs/rail-fusion.md#running-speed-delay-and-surprise) and [30 seconds of inferred dwell](docs/offline-rides.md). Published departures stay fixed. The [Swiss GTFS profile](https://opentransportdata.swiss/wp-content/uploads/2026/07/GTFS_Profil_Switzerland_Version_0_17_en.pdf) specifies regular pickup and drop-off. All 36,034 intermediate calls across the 25 field tables have flag zero. Keep the GTFS inputs. Check `BELIEF SKY`, `BELIEF RF` and `FUSION` in normal map mode. Use the [type 17 records](docs/offline-flight.md#use-the-observations) for an offline comparison.

The previous app was `joint-20261212-4222d16`. The laptop verified the 131,946-byte patch at 18:15 UTC. Boot `840dc34a` reported 25 tables, a verified SD write and a 9.6 s start. On the Sursee section, the first route fix at 2.1 s gave IR27 2483 as the guess from 12 candidates. At 34.7 s, the rider selected IR27. The picker reported one candidate, and the evidence screen and map each reported one path. The first 121 samples of `FUSION` gave `p25=1.000 hollow=0`. See [the marker check](docs/rail-fusion.md#inspect-a-forecast-on-the-badge) and [the clock update](docs/rail-fusion.md#update-the-joint-distribution). This earlier app recorded terrain comparisons. The current app uses them in the position estimate.

The previous field app was `pin-20261212-8ccde73`. The laptop verified its 125,133-byte patch at 18:01 UTC. Boot `c063d4b2` logged six paths before the rider selected IR27, then one. This image includes the [delay buttons](examples/field-atlas/switzerland/position-delay.png) and the [one-sided ribbon](examples/field-atlas/switzerland/density-stop.png). The host checked the text and control bounds. Check the marker centre, selected **0m** border and keyboard spacing on the display.

The earlier app `call-20261212-f38197f` used a 122,782-byte patch at 17:21 UTC. It accepts keyboard edits during a search. It includes the [Bern route constraint](docs/rail-fusion.md#put-the-marker-on-the-railway) and the [working arrivals](docs/offline-rides.md) for all onboard tables.

The previous field app was `motion-20261212-5882333`. The laptop verified the 158,914-byte patch at 16:52 UTC. The badge reported 25 tables, a verified SD write and a 9.6 s start. The [Spiez example](examples/field-atlas/switzerland/position-spiez.png) shows the [joint estimator](docs/rail-fusion.md#update-the-joint-distribution). At Bern the radio log showed ICE 100. At 16:55:24 UTC the evidence page showed `paths=0 source=rail-hold`. The next map frame had zero probability strokes.

The previous field app was `thun-20261212-eed4fe1`. The laptop verified the 121,959-byte timetable update at 16:07 UTC. The badge reported 25 tables, a verified SD write and a 9.6 s start. The Thunersee table adds 1,151 dated runs through Spiez, Thun and Bern. The automatic suggestion showed ICE 100 at 16:09:31 UTC, 149 s after restart. The rider then selected it.

The previous field app was `position-20261212-fece98d`. The laptop verified the 130,732-byte patch at 15:33 UTC. The patch used the installed rail edges to reconstruct the new compressed graph. The badge reported 24 tables, a verified SD write and a 9.6 s start. The panel counter advanced on [Position evidence](docs/rail-fusion.md#inspect-a-forecast-on-the-badge). Replay drew a band from ten paths. **From / To** now accepts [Previous, Here or Next](docs/offline-rides.md#choose-a-train-before-the-first-fix). Let the rider operate the controls during live use.

The previous field app `departure-20261212-42ddb9e` used `brunig-20261212-2d0161d` as its base. The laptop installed the verified 101,093-byte patch at 15:03 UTC. Check [departure evidence](docs/rail-fusion.md#compare-movement-with-a-published-departure) with `FUSION anchor_call` and `anchor_wait` at a regular stop.

The laptop installed and verified the 164,590-byte update from `relief-20261212-90f3055` at 14:29:13 UTC. This build adds [station selection](docs/offline-rides.md#choose-a-train-before-the-first-fix) and the Luzern–Interlaken Ost timetable. The badge reported 24 tables, opened Brünig at 3.9 seconds and verified an SD write. The first map appeared at 9.7 seconds with LIX 2930 as the leading suggestion. At 74 seconds the rider opened the picker. At 77 seconds the badge logged LIX 2930 as the rider selection and returned to the live map. The host also checked the new **From / To → Luzern → Interlaken Ost** screens.

The laptop verified three earlier app-only writes: `standby-20261212-06c804f` at 08:19 UTC, `channels-20261212-7cd9830` at 13:05 and `relief-20261212-90f3055` at 13:13. The last two patches used 120,110 and 62,369 bytes. The field data, partition layout and ride archive stayed in place. The normal live map remains the default. The [endurance map](docs/endurance.md), [standby change](docs/field-power.md#overnight-discharge-12-december-2026), [separate GP and GL observations](docs/offline-flight.md#use-the-observations) and [flash skyline experiment](docs/sky-forecast.md#use-the-terrain-in-flash) are active in this build. The badge reported a valid flash CRC, a verified SD write and three complete centre horizons. Collect new samples in normal live mode. Compare recent fixes, predicted positions and receiver references separately.

**Private Engelberg export:** The laptop saved `before.ride` and `extra.jsonl` in `~/.local/state/lilygo-flash/experiments/engelberg-20261212-1300/`. The VM has verified copies in `~/.cache/lily-field-atlas/gps-acquisition/engelberg-1300/`. The export has 8,901 records. Field app `06c804f` accounts for the last 1,691 records in `today.ride`. The outbound segment starts at slot 7,350 in the full export and slot 140 in the shorter file. See [acquisition and tunnel timing](docs/gnss-acquisition.md). The earlier overnight power dump is on the laptop in `~/.local/state/lilygo-flash/experiments/overnight-20261212/`.

For the next [export](docs/offline-flight.md#export-after-the-ride), read `l` and allow the card writer to finish. Exporting flash resets the badge. Keep a copy of the full `FIELDLOG` folder before a card update. On a metered connection, ask before sending even the [small summary tool](docs/offline-flight.md#check-a-private-export-on-the-laptop). Use the recording app for the identity check. The VM sky directory contains `brief-77b348a.pyz` (37,056 bytes), `field.spe` and the `sky_exact` probe. The summary checks the receiver time against the retained badge clock. Local elevation tiles are at `~/.cache/lily-field-atlas/national/dem90/`.
