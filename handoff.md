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

Offline European map: use [edition 9](docs/europe-badge.md). Keep all European files on the VM until the rider confirms an unmetered connection. The verified source directory is `~/.cache/lily-field-atlas/europe-ride/edition9-ready/`, with 103 objects, installer and checksums. Copy this directory to local storage on the computer with the card reader. Back up the private `FIELDLOG` folder. Use `card.py from-edition` with source generation 9 on the existing FAT32 volume. A clean target assigns generation 1.

The matching `h752_gnss` app uses source `0427e86`. The VM stores `~/.cache/lily-field-atlas/europe-ride/supplements/europe-0427e86.bin` (6,538,256 bytes, SHA-256 `59e2abc859904026fb1db0dee3a12a3ba9c1cd43bb5780f2bb785a247cdb456a`). It has 15,344 bytes of app space available. The image includes the Thunersee section and the joint position model for onboard timetable sections. The book expands the 16,709-byte annual timetable into 47,395 bytes of PSRAM. The SD-only tracker uses its own rail model. Prepare a new guarded operation against the installed field image. The earlier edition 8 worker uses a different base. For the hardware check, send USB `A` twice, then `v` and `l`. Verify the Glenfinnan display, tap the location control, and check the live map and the picker.

The [offline sky test](docs/sky-forecast.md) has a separate VM directory at `~/.cache/lily-field-atlas/gps-acquisition/`. It contains the checked `europe.sky` experiment, `sky-lab-67ba029.bin` (6,537,680 bytes), the checksums in `sky.sha256`, and the host probes. The earlier lab image adds passive `RXSKY` diagnostics. The current build checks [live terrain shadows](docs/sky-forecast.md#compare-live-rail-positions) from the flash map. Keep the European image and sky file on the VM until the next field test.

## Field badge, 12 December 2026

**Installed:** `limit-20261212-6aa7df0` on `field-endurance-20261212` in `/home/olie/projects/.lily-h752-range-lab`. Use this operation as the base for the next update. Source `6aa7df0199df9efef1235ebdd0572cada31bfbc3`, SHA-256 `f3b8ffc3b401e034dbc88d3f035ee9938cbcef088c6dfa65b0f048ca15340d5a`, 6,535,856 bytes. The field app has 17,744 bytes available. The VM stores each operation in `~/.cache/lily-field-atlas/operations/`. Use the transfer tool `tools/gnss_wire/stage_field_debug.py` from `pro` with `--prepare-only` for local checks. Its default command sends data. Get the rider's approval before interrupting the live trip. The `--journey` option builds a delta with expanded timetable data. The laptop checks the full app hash before it starts the USB worker.

The laptop checked the previous app and saved a rollback copy for each update. It applied 125,849 bytes for `limit-20261212-1b04879`, then 29,771 bytes for the final update. It verified the final app at 20:38 UTC. Boot `f6e5d8b0` reported `RIDE speed limits lines=26`, 1,242,483 bytes of free PSRAM at that step, a verified SD write and live GPS mode.

**Overnight, 12–13 December:** keep the installed app running for the [stationary test](docs/offline-flight.md#measure-drift-at-rest). BOOT before moving the badge is optional. Use the private SD session for **boot `8f996af5`**. The app restarted at 22:26:55 UTC after the RAM test and verified the SD write. The preset interval stays at 00:38–04:38 Swiss time. Run `python3 tools/ridebook/ride_brief.py trip.ride --boot 8f996af5 --still 4265 18665` from `pro` after collection. Check the coverage, power changes and sleep count. Keep the location records private. Compare the [residuals](docs/field-gnss.md#test-the-satellite-residuals) by receiver state. The rider can continue to Nice with the installed app.

**13 December, 08:02 CET:** the live `?l` report gave boot `1851eb31`, reset 4 (panic), zero sleep resumes, 4,799 verified SD rows, four pending, zero failures and a valid flash CRC at index 28,381. The laptop log has a gap from 23:31:45 to 07:59:02 CET. Uptime puts this restart near 06:01:13 CET. Check the two sessions separately. The rider reports a nearly stationary badge until about 08:00 CET. Use the preset interval above first, then extend the first session to its last record and the second to about 7,127 seconds. The 24,000-slot reserve limits flash mirroring.

**Pending rider approval:** [read the two SD sessions and the panic partition](docs/offline-flight.md#read-named-sd-sessions-over-usb). The VM probe is `~/.cache/lily-field-atlas/gnss-wire/overnight-1213/probe.bin`, SHA-256 `e3f4ef4ce730a4f38f0077634eba8c1104eeda907681cb3efa9544a29cb142b0`. Keep the capture on the laptop and send the summary only. The VM has a symbol rebuild from commit `6aa7df0` under `~/.cache/lily-field-atlas/gps-acquisition/morning-6aa7df0/firmware/atlas_pro/.pio/build/h752_gnss/`. Check the image layout and executable segments before using it.

**Overnight VM checks:** The local archive `~/.cache/lily-field-atlas/gps-acquisition/ride-brief-d47c4b6.pyz` contains the offline analysis scripts. Use Python 3 and the options above. The [Sunday service replay](docs/rail-fusion.md#replay-a-full-service-date) checks the board and loss cases. Read the one-second sweep results from `~/.local/state/sogotf/67927.stdout` (baseline `06fb3ab`) and `67941.stdout` (trial `1aafbcf`). Both jobs succeeded. At 60 seconds the count of synthetic differences over 100 m fell from 25,341 to zero in 10,078,413 comparisons. The trial has a separate worktree at `/home/olie/projects/.lily-coast-dec13` on `experiment/hold-departure-ramp`. It changes only the host experiment. Keep the prepared field patch as the morning candidate.

**Receiver test completed at 22:27 UTC:** [Legacy MEAS](docs/field-gnss.md#test-the-legacy-meas-output), probe source `7a60108`. The VM stores `~/.cache/lily-field-atlas/gnss-wire/legacy-check/legacy/probe.bin` (2,400 bytes, SHA-256 `5b0e83f6eb3ea3859002c1946be0b126935c6f72bf558a69517e0b094e4b9121`). The saved `gnss-wire/status-2.json` contains `.report.rates["07/00"] = 0`. The VM summary is `gnss-wire/status-legacy-222554.json`. All 56 GGA reports had fixes. Both one-shot requests received acknowledgements and the periodic rate read back as 4. The receiver sent zero class 07 frames. Both ports and all 38 rates matched the originals after the test. The app then completed its class 03 test with measured fixes and restored the rates. The logger resumed with a live GPS fix.

**Prepared on the VM:** `tracks-20261212-82c279c` from `limit-20261212-6aa7df0`. Use the field worktree above. Commit `82c279cec068f7931f3762575f26c2104893542e`, 6,548,048 bytes, 5,552 bytes available. SHA-256 `151ac2b4bd4f733ffb6e006db2e242902131f9ba970661c7d4a297b931a3812e`. Local reconstruction of the 142,736-byte patch passed. Wait for the rider to confirm the next flash window. After installation, check `RIDE platform tracks ready`, `RIDE speed limits lines=26` and `SDRIDE` readback. Verify the [platform marker](docs/rail-fusion.md#distinguish-platform-tracks), the bands and the nearby label on the display. Compare `p25`, `tracks`, `ptrack` and `hollow` in the same `FUSION` row.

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
