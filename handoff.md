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

Offline European map: [Mapterhorn edition 5](docs/europe-terrain.md) is the 192 m baseline on the VM. The [detailed terrain jobs](docs/europe-terrain.md#build-and-stage-the-detailed-edition-on-the-vm) run on the VM's own connection: 96 m heights, 32 m close shade and 200 m contours throughout Europe. Keep the staged edition on the VM until the rider confirms an unmetered connection. See the queue records under `~/.cache/lily-field-atlas/mapterhorn-detail-z11`. The [European timetable](docs/planet-rail.md#european-station-file), including UK calls, is in the staged edition. The field picker and footer still search the flash schedules. Connect recorded stop observations to the card timetable for live European train identification. The physical badge still has its field image.

Offline ride capture: field build `4667f93` runs live GPS, train matching and the receiver survey together. The badge writes checked ride records to `FIELDLOG` on the existing FAT32 card and keeps an internal flash fallback. See [Record to the SD card](docs/offline-flight.md#record-to-the-sd-card) for the sleep behaviour, checks and private export.

Morning candidate: [Endurance map](docs/endurance.md) is staged on the VM. The field source is `7138034` on `field-endurance-20261212`. The installed app remains `4667f93`. The local operation `endurance-20261212-7138034` has a 104,764-byte patch against `ride-card-20261211-4667f93`. All eleven embedded assets and the reconstructed app SHA-256 passed verification. When the rider reconnects for the test, use `tools/gnss_wire/stage_field_debug.py` with these operation IDs, the full field commit ID and the field worktree's `firmware/atlas_pro` directory. Use `--start` for the agreed app-only flash. Check the physical menu, a timer wake, BOOT exit and the first receiver window on battery. The normal live map remains the default for full-day logging.
