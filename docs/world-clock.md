<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Badge clock

The [H752-01](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/tree/H752-01) has a separate PCF8563 calendar clock at I²C address 0x51.
The badge sets the [ESP32-S3 clock](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32s3/api-reference/system/system_time.html) and the calendar in UTC.
Time sources include dated GPS fixes, a paired phone and the **Date & time** keypad.
The USB profile also accepts a calibration time on the Settings page.
The Walensee replay keeps a separate simulated clock.

On startup the badge checks the calendar in one read. It checks the voltage flag, oscillator, date, weekday and BCD digits.
A flash preference identifies a calendar that the badge has set and read back.
The [PCF8563](https://www.nxp.com/docs/en/data-sheet/PCF8563.pdf) needs power to keep time.
The stored preference also keeps the last time zone name. Its UTC offset comes from the current zone table.

Open **Settings → Date & time**. The first digit replaces the hours and minutes.
Use **<** on the keypad to change the date. Tap **OK** to save. The header arrow cancels the edit.
Use UTC when the screen shows **UTC**. A boarding search can also ask for local time at the chosen station.

The [offline index](../firmware/atlas_pro/zones.bin) covers the world, independently of the rail map. For each dated GPS position the badge looks up the civil time zone. Two distinct dated positions in the new zone, up to ten seconds apart, change the active zone. A repeated message from the same receiver epoch counts once. The badge looks up the UTC offset at the current time, including daylight-saving changes. The timetable keeps its own service-day clock for arrivals.

### Travel across a time zone boundary

During a GPS gap, the map checks the position distribution every 15 seconds.
When at least 97.5% of the mass agrees with the marker's UTC offset, the map uses that zone.
The display keeps this estimate through an isolated fix and **Reset trip**.
A confirmed GPS zone takes priority. The estimate stays in RAM, separate from the saved zone and the UTC calendar.

An automatic Assist reply can supply the initial zone after startup.
The phone can keep its departure zone for part of a trip. A clock reply preserves the badge's position evidence and any pending zone change.
Use **Sync clock** to supply the phone zone explicitly during a GPS gap.

## Data

- Boundaries: **© OpenStreetMap contributors**, [timezone-boundary-builder 2026f, with oceans, 1970 edition](https://github.com/evansiroky/timezone-boundary-builder/releases/tag/2026f). The boundary data and derived lookup database are available under the [Open Database License 1.0](https://opendatacommons.org/licenses/odbl/1-0/). [OpenStreetMap credit](https://www.openstreetmap.org/copyright). The source archive is `timezones-with-oceans-1970.geojson.zip`, SHA-256 `2cdc6dc42de9afb4655a2bc1ab20e45d543b1c8d4fc01d8ac5ff018781728406`.
- Offsets: [IANA Time Zone Database](https://www.iana.org/time-zones), edition **2026f**. The build reads the host zoneinfo files. It groups identical sequences of UTC offsets. The 1970 boundary edition can use one representative zone name for places with the same time history.
- The [builder](../tools/field_atlas/world_clock.py) samples the zone at the centre of each 1/64-degree cell (about 1.74 km north–south). A cell that crosses a border takes its centre's zone. Small enclaves can fall between cell centres. Nine cells fall outside the source polygons and use UTC.
- The table covers 1 January 2000 through 19 January 2038, the signed 32-bit time range of this firmware at its upper end. Rebuild the table after changes to civil-time laws. It includes half-hour and quarter-hour offsets and the Ramadan transition in Morocco.
- The file uses **667,073 bytes** in flash (SHA-256 `39c83611e78f6316e91010df4ffc497c8e68e47d662dcacda2ea46950cac4545`). At boot it expands to **1,427,715 bytes** in PSRAM. A lookup reads a one-degree cell and up to six child nodes. A binary search gives the offset at a UTC instant. The badge makes all queries locally.

## Rebuild

Use Python with NumPy 2.2.6, rasterio 1.4.3, ijson 3.4.0 and IANA tzdb 2026f. Download the source archive above. Run this command from the project root:

```sh
sogotf --cpu shared --threads 1 --memory-mib 4200 --approx-execution-time 75 -- \
  env OPENBLAS_NUM_THREADS=1 GDAL_CACHEMAX=96 python3 tools/field_atlas/world_clock.py \
  /path/to/timezones-with-oceans-1970.geojson.zip firmware/atlas_pro/zones.bin
```

[Host tests](../tests/test_world_clock.cpp) read the shipped binary and check Portugal and Spain, Zürich, London, Kathmandu, New York, Adelaide, the Chatham Islands, Morocco and both European daylight-saving transitions.
