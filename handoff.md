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

Offline European map: use [edition 8](docs/europe-badge.md). Keep all files on the VM until the rider confirms an unmetered connection. The verified source directory is `~/.cache/lily-field-atlas/europe-ride/card-ready/`, with 101 objects, installer and checksums. Copy this directory to local storage on the computer with the card reader. Back up the private `FIELDLOG` folder. Use `card.py from-edition` with source generation 8 on the existing FAT32 volume. A clean target assigns generation 1.

The matching `h752_gnss` app uses source `17f6d8a`. The VM operation is `~/.cache/lily-field-atlas/operations/europe-20261212-17f6d8a/`. The 6,534,608-byte image has SHA-256 `d1d0efb6d32f2f1bbe42694c347369da756bc8b43138769932777e0b2ecb918f`. The guarded worker expects the installed standby app below. Recheck that identity before transfer. Use the existing operation files with their checksums. For the hardware check, send USB `A` twice, then `v` and `l`. Verify the Glenfinnan display, tap the location control, and check the live map and the picker. The host checks cover the renderer, stop matching, retained leg, display bounds and the install procedure. The badge still needs a physical test.

The [offline sky test](docs/sky-forecast.md) has a separate VM directory at `~/.cache/lily-field-atlas/gps-acquisition/`. It contains the checked `europe.sky` experiment, `sky-lab-67ba029.bin` (6,537,680 bytes), the checksums in `sky.sha256`, and the host probes. The new image adds passive `RXSKY` diagnostics to the GNSS build. The current edition 8 installation bundle remains at `17f6d8a`. Keep the new image and sky file on the VM until the next field test.

The [flash skyline experiment](docs/sky-forecast.md#use-the-terrain-in-flash) is ready on the VM. The field source is `2125d30` on `field-endurance-20261212` in `/home/olie/projects/.lily-h752-range-lab`. The verified local operation is `~/.cache/lily-field-atlas/operations/shadow-20261212-2125d30/`. The patch uses `standby-20261212-06c804f` as its base. It contains 119,226 bytes. The reconstructed 6,532,720-byte app has SHA-256 `5df4ba36c94679d2d305a0fe6724335198b991057218f5a73682315586ca344b`. The verifier checked all 11 embedded assets. The patch keeps the existing partition layout, terrain and ride log. Wait for rider approval before transfer. Use the field worktree for the project and source identity. The transfer tool is `tools/gnss_wire/stage_field_debug.py` in the `pro` worktree. Its default command sends data. After installation, check `l`, `Q`, `RXSHADOW`, the live map and step durations. Use the resulting installed app identity for the next update. Prepare a new base check for edition 8 if the field app changes.

**Preferred field test:** `channels-20261212-7cd9830` adds [separate GP and GL observations](docs/offline-flight.md#use-the-observations) to the same experiment. The VM operation is `~/.cache/lily-field-atlas/operations/channels-20261212-7cd9830/`. The patch contains 120,110 bytes. The local verifier reconstructed the 6,533,120-byte app and checked all 11 assets. App SHA-256: `b8aab412ce0b1cb3c316b5633beeadad4aa5bf4f3e4bb2db42fc362ef5fda1be`. Both field patches start from the installed `standby-20261212-06c804f`. Choose one. Wait for rider approval. The operation, the private analysis tools and the European files remain on the VM.

For the Engelberg recordings, [check acquisition and tunnel timing](docs/gnss-acquisition.md) before the next app change. Read `l` first. Allow the card writer to finish. Save the private [flash export](docs/offline-flight.md#export-after-the-ride) on the laptop. The export resets the badge. Keep the full card copy for analysis. On a metered connection, ask before sending even the [small summary tool](docs/offline-flight.md#check-a-private-export-on-the-laptop). The VM copy is `~/.cache/lily-field-atlas/gps-acquisition/brief-7cd9830.pyz` (36,652 bytes). Use the recording app (`06c804f`) for the identity check. The same VM directory has `field.spe` and the `sky_exact` probe. Local elevation tiles are at `~/.cache/lily-field-atlas/national/dem90/`.

Offline ride capture: field build `4667f93` runs live GPS, train matching and the receiver survey together. The badge writes checked ride records to `FIELDLOG` on the existing FAT32 card and keeps an internal flash fallback. See [Record to the SD card](docs/offline-flight.md#record-to-the-sd-card) for the sleep behaviour, checks and private export.

The installed [endurance map](docs/endurance.md) and [standby change](docs/field-power.md#overnight-discharge-12-december-2026) are in field commit `06c804f` on `field-endurance-20261212`. The laptop operation `standby-20261212-06c804f` verified the app-only write at 08:19 UTC on 12 December. The normal live map remains the default. The SD recorder verified a write after boot. Use that operation as the base for the next field update. The previous overnight power dump is on the laptop in `~/.local/state/lilygo-flash/experiments/overnight-20261212/`. A battery-only sleep on this build saves a pre-restore gauge sample in the ride log.
