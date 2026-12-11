<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Check GNSS reception on the H752-01

## Read the receiver

Use the live GPS source. The serial logger on the laptop collects the reports automatically. Leave the badge awake. Send `?` for a sample. The following fields separate receiver measurements from the position drawn on the map.

| Field | Meaning |
| --- | --- |
| `GNSS rail`, `valid`, `bad`, `gga` | Readback of the shared GPS/LoRa enable pin, valid sentence count, checksum or framing error count, and position-report count. An increasing `gga` confirms reception from the module. The enable pin tells you the switch state. |
| `RF listed`, `cn`, `ge25` | Distinct listed vehicles, vehicles with a positive signal reading, and vehicles at or above 25 dB-Hz. A listed vehicle can have a blank signal field. The 25 dB-Hz count is a comparison scale. |
| `RF best`, `fourth` | Strongest and fourth-strongest reported carrier-to-noise density in dB-Hz. Each satellite counts once across signals from the same system. |
| `q`, `used`, `dim`, `rmc`, `mode` | GGA solution quality and number used, GSA solution dimension, RMC status and mode. GGA quality 0 means no solution, 1 means an autonomous fix, and 6 means a receiver estimate. RMC mode E also indicates an estimate. |
| `RFEDGE` | Change in receiver-reported GGA quality. `ms` is receipt time since boot. `utc_ms` is the receiver time of day, in milliseconds. Use `RFBOOT` to compare receipt with frontlight, panel and map startup. |
| `usb`, `light`, `view`, `frames` | Power source (USB 1, battery 0), frontlight level, displayed view and cumulative completed panel frames. Use the change in frames to measure real display activity. |

Signal counts use the latest report for each satellite and signal in a 5.5-second window. A per-system list takes priority over a mixed list. The system columns count *talker groups*: for example, a receiver can report QZSS in its GP list. A numeric value of −1 or a mode of `?` means that reading is unavailable. The older `GNSS view` counter is the largest recent count from a single GSV list. It can stay high while `used` is zero.

Send `k` for the history. The badge keeps up to 360 samples in PSRAM, at least ten seconds apart. The ring survives BOOT light sleep; a cold boot clears it. Copy the laptop log before a flash. The RF rows omit coordinates. Normal replay and battery test data stay out of this ring.

Send uppercase `K` for a read-only receiver query, then send `?` for the response. A live, recent NMEA stream and an enabled rail are required. The queries have empty payloads: CASIC CFG-NAVX for navigation settings; u-blox MON-VER and MON-RF for identity and RF status. Ordinary operation sends zero queries. Record the reply count. An unconfirmed family or an unreported antenna status means the information is unavailable. An antenna supervisor reports only what the board wiring supports.

## Compare the same trip

Run the [portal tool](../tools/ridebook/tunnel_windows.py) with the files already in the repository. Example for the public southbound mountain service:

```sh
python3 tools/ridebook/tunnel_windows.py 2026-12-11 'IR26 2319' \
  --line 'Gotthard north' --line 'Gotthard mountain' --line Locarno
```

The tool joins the dated timetable paths to the **exact endpoints** of each OSM rail edge in the field map. This keeps the mountain railway separate from the base tunnel. It estimates time at a portal from distance between the scheduled departure and the next arrival. Apply a known delay with `--delay-seconds`. On parallel lines the train can use a different bore from the selected field path. Use long continuous sections for comparisons. A conflicting edge, an unmatched path or a gap gives an uncertain result. *Mapped surface* means the rail edge has no tunnel tag. A train roof, coated window or surrounding mountain can still limit reception.

Use `--at now` to see the current estimate and the surrounding interval. Use `--at 12:15:23` to check a past observation on the selected service date.

To compare one live-GPS boot, add `--serial-jsonl FILE`. Use a laptop capture from `device-logs --since SECONDS --tail LINES --json`. The output gives counts of receiver reports sampled by the logger, grouped by GGA quality. On a signal-logging build it also gives the median fourth-satellite signal and the number of samples with fewer than four reported signals. For a capture that spans several boots, include the startup record and select its ID with `--boot`. Samples within 60 seconds of a predicted portal or a coverage boundary form a separate group. Select a wider guard when the train has a variable delay. A direct observation at a station supplies a stronger location reference than interpolation.

For IR26 2319 on this date, Schwyz → Brunnen and Flüelen → Altdorf UR → Erstfeld have mapped surface track. The line between Brunnen and Flüelen has several tunnels. The long summit tunnel is between Göschenen and Airolo, scheduled from about 12:51 to 13:01 CET.

### Try reception loss as a route observation

Run [rail_shadows.py](../tools/ridebook/rail_shadows.py) with the service date, train label, serial JSONL and `--boot`. Use the same `--line` options as the portal tool. The replay uses the badge's live RF reports. Private ride logs stay on the host.

On the southbound IR26 test, the calculated summit tunnel interval was **12:51:12–13:00:44 CET**. With 60 seconds removed from each end, **90 reports listed 16–18 vehicles**. Five reported zero positive signal readings; 87 reported two or fewer; zero had a measured fix. In the 43 mapped-surface samples with the same guard, all had more than two positive readings and 40 had a fix. The comparison uses the scheduled run; the portal crossing times are estimates.

The experiment needs a sustained change in signal strength at both ends. It accepts a good signal baseline even while the receiver is acquiring a position. It brackets each transition between the last observation on one side and the first on the other. It discards incomplete pairs after a sleep, a reset or a break in the stream. The capture through 13:01 gave **zero complete pairs**. A weak signal inside a tunnel alone does not date either portal.

Compare paired observations with mapped entry and exit on each candidate line, travel direction, elapsed time and an independently measured delay. Keep a tie when two trains share the same tunnel and timing. Validate on several rides, including open stations and covered platforms, before using a pair to adjust a position estimate. A shadow supplies neither a fix nor a measured stop.

## Isolate a change

1. Keep the receiver awake through a mapped open section. Record the first measured fix and the time it lasts. A short lock after boot and sustained tracking are different outcomes.
2. Keep the train, cable, badge orientation and frontlight as similar as possible. Compare an active map with a static menu in the same boot. Check actual frame counts. Distinguish an open station from sitting outdoors with a clear sky.
3. Compare saved application bytes using their SHA-256 values. A reset changes the receiver's recent power history; it can keep time and orbit data. Repeat in both orders where possible. Record firmware version, boot, portal uncertainty and any supply transitions.
4. Keep a portable archive of the exact app and partition table before a flash. Use the [guarded installer](../tools/field_atlas/stage_app.py). Supply `--firmware-commit REVISION` for an application built from the committed source. Older candidates have known binary hashes but only partial source history. The laptop saves the prior app and checks its hash before writing the new app.

On the December field comparison, the 16:19 image acquired four satellites shortly after boot and lost its fix within 20 seconds. The 16:32 image later recovered a measured fix with eight satellites in the same boot, with the live map active. Both images continued receiving valid NMEA during outages. The 16:32 source changes added a guard on the shared rail, a power trace and post-wake rail prediction. The supply readback stayed high in the measured outage. The opt-in shared-rail experiment was idle. These results distinguish the outage from a stopped UART or broken rail matcher. They leave the firmware's effect on acquisition time open.

On the unified-map build, the receiver reported a six-satellite autonomous fix 2.75 seconds after boot, before frontlight and panel startup. The same fix persisted through the splash, active map and hundreds of completed panel frames. A read-only reply identified CASIC with constellation mask 5; the signal reports showed GPS and GLONASS. The antenna text last reported OK. That is a supervisor reading. Other CASIC configuration bytes can vary by module firmware; use GSA for the actual solution dimension.

## Stationary comparison: 30-minute stop

Place the awake badge under open sky. Keep its orientation, USB cable, laptop location and frontlight fixed. Use the normal live map on every arm. Keep the laptop awake and the cable connected. Each flash starts a new open ride; saved ride summaries and preferences stay in NVS.

The [laptop runner](../tools/field_atlas/gnss_ab.py) uses four pre-staged app-only operations: `old1`, `current`, `old2`, `restore`. The two old images have the same SHA-256. The current and restore images match the app installed before the test. The installer verifies the prior app, partition table and USB identity at every write. It preserves the fine terrain, second app slot and stored rides.

1. On the laptop, run `python3 ~/.local/bin/lilygo-gnss-ab.py locarno-20261211-aba --check`. This checks the files, available storage, USB identity and live serial stream. It keeps the badge on its current firmware.
2. On the rider's signal, run `systemd-run --user --collect --unit=lilygo-locarno-ab /usr/bin/python3 "$HOME/.local/bin/lilygo-gnss-ab.py" locarno-20261211-aba --run` on the laptop. The laptop runs the complete test locally. A dropped SSH session leaves it running.
3. Allow **five minutes per image**. The first and third runs use the archived 16:19 image. The middle run and final restore use the exact signal-logging unified map. Previous app-only writes took 61 seconds each. Allow about **20 minutes** including restore. Keep the rest of the 30-minute stop for setup or a slow USB connection.
4. To finish early, run `python3 ~/.local/bin/lilygo-gnss-ab.py locarno-20261211-aba --stop`. The runner lets an active flash finish, then restores the starting app if the old one is active. A failed write stops the sequence for inspection. Keep USB connected until `--status` confirms the current map. Each operation runs once.
5. Read `~/.local/state/lilygo-flash/experiments/locarno-20261211-aba/state.json`. The reports give time to first **observed** measured fix, percentage of reports with a fix, longest uninterrupted observed lock, satellites used, and checksum errors. Both apps report GGA about every five seconds. Quality 6 is an estimate. A missing boot clock, large gap, second boot or disabled rail marks the arm incomplete. Each arm also has a file of receiver counters without coordinates.

These are repeated **warm starts**. A consistently poorer middle arm gives a reason to compare the intervening builds. Three similar arms under open sky leave a sensitivity problem in marginal reception as a separate question.

## References

- [LilyGO H752-01 GPS wiring](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/docs/pinmap.md) and [board quick start](https://wiki.lilygo.cc/products/t5-series/t5-e-paper-s3-pro/quick-start.html).
- [Quectel L76K GNSS Protocol Specification](https://files.waveshare.com/upload/d/dd/Quectel_L76K_GNSS_Protocol_Specification_V1.1.pdf), GGA, GSA, GSV, RMC and TXT; [CASIC receiver protocol](https://wiki.wirenboard.com/wiki/images/5/53/AT6558-protocol-en.pdf), CFG-NAVX, §2.11.8.
- [u-blox M10 Interface Description](https://content.u-blox.com/sites/default/files/u-blox-M10-SPG-5.10_InterfaceDescription_UBX-21035062.pdf), UBX-MON-VER and UBX-MON-RF.
- [Field map and timetable data credits](../examples/field-atlas/switzerland/README.md#sources-and-licences), [SBB IR26 line](https://network.sbb.ch/en/line/IR26) and [Swiss public departure-board API](https://transport.opendata.ch/).
