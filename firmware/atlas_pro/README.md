<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Rail Atlas on the LilyGO T5 S3 Pro GPS

Use the **H752-01** with the [European atlas](../../docs/europe-badge.md) on microSD. To try it at home, open **Settings → Walensee replay**. Follow the train from Murg to Sargans. Select the same option again to return to live GPS.

## Controls

| Task | Control |
| --- | --- |
| Open the menu or return to the map | Tap the round **Home** key. The back arrow goes up one level. |
| Look around | Drag the map. Use two fingers to zoom or rotate. Tap the crosshair to follow the train again. |
| Change the view | Choose **Zoom map** for nearby tracks, **Terrain map** for the hills or **Overview map** for Europe. |
| Adjust the light | Tap **−** or **+** beside the sun. The badge remembers the setting. |
| Choose a train | Tap the map footer, then a train. Use [From / To](../../docs/europe-badge.md#start-a-trip-before-the-first-fix) to search by station. |
| Check the next stop | Open **Trip details → Calls**. Each station uses its [local time](../../docs/europe-badge.md#read-cross-border-times). |
| Change trains | Tap the footer and select **Change trains**. For a walk or ferry, choose **Between trains**, then **Resume matching** when you board. |
| Save your journey | Select **Reset trip → Save and reset**. To keep the trip open, tap the back arrow. **Reset only** discards the summary. |
| Replay a journey | Open **Saved rides**, choose a ride on the card and tap **Replay**. Use [Replay controls](../../docs/offline-rides.md#replay-a-ride) to change speed or skip to the next train. |

You can also use **S3**. Tap it on the map to open the menu. Tap again to move the outline. Hold for one second and release to select.

## Maps and motion

The badge compares your position, speed, direction and stops with the timetable. **Guess** shows the best match so far. A train you select stays selected until you change it or reset the trip.

During a GPS gap, the badge estimates your progress along the railway. A hollow marker shows uncertainty. The [black band](../../examples/field-atlas/switzerland/density-map.png) gets wider at more likely positions. Open **Position evidence** to compare possible tracks or hide the band.

In **Trip details**, `~` marks an estimate. A `+` after a stop duration means the receiver measured only part of the stop. [Measured stops](../../docs/offline-rides.md#measure-the-ride-independently) stay in the trip when you change trains.

## Battery time

- **BOOT** puts the badge to sleep. The map stays visible. Tap **BOOT** again to resume the same trip. Sleep counts as a GPS gap.
- **Endurance map** takes occasional GPS readings on battery power. Tap **BOOT** to return to live terrain. The badge selects [Endurance](../../docs/endurance.md) at 15% charge. At 5%, it saves the ride and switches off.
- **Power off** saves and closes the trip. Unplug USB and confirm. Use the power key or connect USB to start the badge.

The [battery gauge](https://www.ti.com/product/BQ27220) shows [time left][tte] or [time to full][ttf] (⚡). Give it time to settle after a USB change. A dash means the reading is pending.

## Storage

The Europe build reads maps, station names and timetables from the SD card. It keeps fonts, time zones and the Walensee replay in flash. An [optional flash cache](../../docs/europe-badge.md#build-the-flash-cache) speeds up map drawing and station searches.

Back up `RAILTRIP` (saved journeys) and `FIELDLOG` (measurements for replay) together. Use [Settings → USB drive → Read only](../../docs/europe-badge.md#usb-drive) between trips. Keep both folders private. They contain locations and times.

The badge also has eight flash slots for [ride summaries](../../docs/offline-rides.md#saved-rides-on-the-europe-badge). Export the [internal log](../../docs/offline-flight.md) before you use the second application slot for recovery.

## Build and installation

Use PlatformIO and Python 3.11 or later. Run these commands from the repository root:

```sh
pio run -d firmware/atlas_pro -e h752_europe
python3 tests/check_battery_image.py --env h752_europe
```

The image is `firmware/atlas_pro/.pio/build/h752_europe/firmware.bin`.

- **New board:** Connect the H752-01 with a USB data cable. Run `pio run -d firmware/atlas_pro -e h752_europe -t upload` to install the bootloader, partition table and application.
- **Update an existing field badge:** Back up the ride data. Use the [guarded installer](../../tools/field_atlas/stage_app.py) with the [previous operation ID and application SHA-256](../../docs/badge-tunnel.md#switch-laptops). The [worker](../../tools/field_atlas/flash_app_local.py) checks the partition table, active slot and installed image. It saves a rollback copy, writes the application and verifies it.

[Install the atlas](../../docs/europe-badge.md#install-the-atlas) on a FAT32 card with 5 GiB free. After startup, try **Walensee replay** or [check the map and train search over USB](../../docs/europe-badge.md#check-the-badge-at-a-desk).

### Swiss example

The [Swiss and Riviera example](../../examples/field-atlas/switzerland/README.md) uses maps and dated timetables in flash. Install the [replay dependencies](../../tools/field_atlas/README.md#replay-the-supplied-pack), then run:

```sh
"$HOME/.cache/lily-field-atlas/venv/bin/python" firmware/atlas_pro/make_book.py
pio run -d firmware/atlas_pro -e h752_rail
```

The example includes `trip.atlas` and `scenery.npz`. Add `--reference-pages` to `make_book.py` for desktop comparisons. For fine relief, pass `--terrain-detail examples/field-atlas/switzerland/terrain-detail.bin` to the installer. It backs up the data partition at `0xc90000` and accepts an empty partition or the same pack.

## USB diagnostics

Send one command at a time at 115200 baud. Wait at least 20 ms and read the reply before you send the next command.

| Command | Action |
| --- | --- |
| `v` / `?` | Check storage and panel timing / power and receiver counters. |
| `k` / `K` | Export [GPS signal history](../../docs/field-gnss.md) / query the live receiver. |
| `w` / `g` | Toggle Walensee replay / return to live GPS. |
| `m` / `t` / `o` / `i` | Open the menu, terrain, overview or sources. |
| `j` | Export flash summaries. Convert the capture with `python3 tools/ridebook/export_rides.py < serial.txt > rides.json`. |
| `c` / `z` / `p` | Clear and redraw the panel, test sleep for three seconds or open the power confirmation. |

For battery tests, use the [power fixture](../../docs/field-power.md#run-the-overnight-test). The fixture adds `d` for the test menu, `b` for export, `B` to arm the shared-supply test and `x` to cancel.

### Full panel refresh

The badge uses the [panel driver][driver] to [clear residual ink][clear]. The [refresh budget](src/refresh_budget.h) keeps automatic clears at least ten minutes apart. Check for trails behind the marker on the [ED047TC1 panel][panel]. Use `c` to compare the same view after a full clear.

During a slow redraw, a [wheel](../../examples/field-atlas/switzerland/loading-terrain.png) turns in the top left corner. In the `v` report, `ink_idle_ms` measures time from input to the first driver idle signal. `page_submit_ms` measures time to submit the full page. `spinner_steps` counts wheel updates since startup.

[tte]: https://www.ti.com/document-viewer/lit/html/SLUUBD4A/GUID-EDF7A3EC-27FF-485F-B8A6-CDAB19833C9B
[ttf]: https://www.ti.com/document-viewer/lit/html/SLUUBD4A/GUID-F47D83EC-820D-4643-BBD9-C8469B100936
[driver]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/README.md#tuning
[clear]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/EPD_Painter_1bit.cpp#L1039-L1079
[panel]: https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/hardware/ED047TC1.pdf
