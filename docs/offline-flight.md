<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Record a day on the railway

Use the live GPS source. Wake the badge with BOOT at the start of the ride. Leave it awake for the sections you want to measure. A train selection records the rider’s stated service. At a transfer, **Reset trip** saves the summary and marks the start of the next ride. BOOT sleep pauses sampling. The next wake continues the log. The badge can record without USB, a network connection or an SD card.

## Storage and consent

The H752 flash layout has two 6.25 MiB application slots. The running image and USB upgrades use `app0`. Fine terrain occupies 3,538,885 bytes of the separate 3,538,944-byte data partition. The optional recorder uses the last 4 MiB of `app1`. The log stays in this space after export. Export before an OTA update, a partition change or a full-chip erase.

Connect USB and send lowercase `l` on the serial console. This checks the running and boot slots, the physical layout and the contents of `app1`. `erased-disabled` means the entire inactive slot is erased. With the rider's consent, send uppercase `L`. The badge checks the entire slot again and writes a header. An occupied slot stays intact. A header from this recorder lets the badge resume automatically after a restart. Send `l` to read the record count and the last record's CRC result. The recorder has no flash erase command.

The log holds **52,377 records of 80 bytes**. Each record has a CRC. A power cut can interrupt one write. The next boot continues after an interrupted record. At capacity, all existing records stay in place. The number of hours depends on GPS availability, signal changes and station events. BOOT sleep between rides saves space and battery. See the [lossless storage comparison](field-codecs.md#recording-a-ride-on-battery) for a block-size experiment on 940 actual records.

## Use the observations

Each record has a boot ID, device time in milliseconds and a type. GPS coordinates use the map's metric grid. The `PROJ` section in the matching map gives its origin and scales. Speeds use tenths of a metre per second. An unavailable speed has value −1. A run number in the log is a local table index. Use its section and original service date to recover the public train number. Use the boot fingerprint to select the matching build.

| Type | Contents |
| --- | --- |
| 1 | Sampled receiver epoch: raw position, receiver time, accuracy, Doppler speed and course, measured track projection and its section. The prior chain, speed, delay and spread come from the timetable model *before* this epoch entered the ride recorder. The ordinary sampling interval is 2.5 seconds or longer. The raw survey also saves the accepted epochs next to its range requests. |
| 2 | Receiver signal counts, fourth signal strength, solution quality and number used. Also contains the display estimate at that time. The badge samples at 10-second intervals or at a quality change seen by the five-second radio sampler. A type 2 position is a display output. |
| 3 | Boot or arming marker. The `x` and `y` bytes hold the first eight ELF fingerprint bytes. |
| 4 / 5 | Rider selection or return to automatic matching / completed trip reset. |
| 6 | Measured station event. The station and UTC come from the recorder. Flag `16` marks departure. |
| 7 / 8 | Up to three ranked service alternatives from the active table / nearby tables. `x` is the zero-based rank order and `y` is the fit score. The count includes all candidates. The badge saves a changed set at most every 12 seconds and a stable set at most once per minute when queried. |
| 9 | [Receiver acquisition report](field-gnss.md#check-why-a-receiver-has-signals-but-no-position). One request per record. `receiver_tod_ms` holds receiver uptime where available, or `0xffffffff`. `age_ms` holds the size of the reply payload in bytes. |
| 10 | One fragment of an original satellite receiver payload. Consecutive fragments form one message. |
| 11 | Map and timetable estimate at the start of a satellite survey. The fields follow type 2; `receiver_tod_ms` identifies the survey round. This is a forecast, separate from the receiver observations. |

On types 1–8, flags `1`, `2`, `4` and `8` indicate rider selection, confirmation by observations, a rider selection between local tables, and station display mode. On type 1, flag `16` means aligned GPS. On type 2, `32`, `64` and `128` indicate an available timetable prediction, a supported model speed and predicted platform dwell. A place ID in a sampled fix describes the recorder before that fix. Use type 6 for measured arrival or departure. Compare type 1 observations with earlier forecasts. Use the rider’s service choice as a reference label for a blind replay. A predicted platform stop contributes zero measured dwell.

Type 9 uses its own flags. Bits 0–3 select the report: identity (0), orbits (1), GPS (2), GLONASS (3), hardware (4), clock (5), geodetic position (6), Earth-centred solution (7), geometry before ranges (8), raw ranges (9), geometry after ranges (10), GPS ephemeris (11) or GLONASS ephemeris (12). A type 9 with `sigma_m` equal to 1 uses `station` for the survey round ID. Bits 4–6 give the result: success (0), timeout (1), rejected (2) or unknown layout (3). Bit 7 records receipt of an acknowledgement, including a rejection. The six value slots are `x`, `y`, `chain`, `prior`, `speed` and `planned`, in that order. On type 9 these are receiver diagnostics. Use `tools/ridebook/nav_health.py` to read their names and to separate missing data from measured zeros.

## Export after the ride

Save the open ride summary first if you want to keep it. The USB flash read resets the badge. On the connected Linux laptop, run the [read-only export utility](../tools/field_atlas/pull_flight_local.py). It locks the flash operation, checks the board and partition layout, reads the log and restarts the serial logger. Choose a new private file. The original stays on the badge.

```sh
python3 ~/.cache/lily-atlas-helper/pull_flight_local.py davos.ride
```

On the development machine, decode the file with the [CSV reader](../tools/ridebook/decode_flight.py):

```sh
umask 077
python3 tools/ridebook/decode_flight.py davos.ride > davos.csv
```

The output contains precise locations and times. Keep the binary capture and CSV in private storage. The decoder reports the index of a damaged record and continues with subsequent records.

### Read the satellite packets

```sh
python3 tools/ridebook/raw_gnss.py trip.ride
python3 tools/ridebook/raw_gnss.py trip.ride --private-jsonl trip-gnss.jsonl
```

The first command reports counts only. The second creates a private file with one survey round per line. It includes the original bytes, receiver epochs, measured satellite distances, geometry, receiver position sources and the forecast context. Keep it with the private ride export. The reader pairs a measurement with geometry from the same boot, round and satellite. It accepts a matching epoch or two geometry reports that bracket the range within eight seconds. It labels the two methods separately. It checks the result and acknowledgement of each request before it uses that message for a pair. It reports an incomplete packet separately if a recording ends during a write.

A type 10 record uses `utc` for the round ID (badge milliseconds) and `ms` for receipt time on the badge. Bytes 16–69 hold up to 54 payload bytes. `flags` gives the report number from type 9. `sigma_m`, `systems` and `listed` give the zero-based fragment index, fragment count and byte count in this fragment. `view` is the format version (1). Each fragment has the usual record CRC. A native RXM packet carries its own GNSS week and time. The adjacent type 9 receipt time and type 11 context link these data to the ride. A receiver-supplied seed, a held position and a timetable estimate stay separate from full receiver fixes.

## Review a ride offline

Run the [ride report](../tools/ridebook/flight_report.py) on the development machine. It uses the Python standard library. The report contains counts, distances and durations. Coordinates, service IDs and wall-clock times stay in the capture.

```sh
python3 tools/ridebook/flight_report.py davos.ride
python3 tools/ridebook/flight_report.py --json davos.ride
```

- **Timetable forecast:** The GPS record contains the forecast from just before that measurement. Compare position along the line only for an aligned fix. Compare speed when the receiver supplied Doppler speed. The report groups errors by the age of the forecast anchor. The JSON includes sample counts, median and 95th percentile absolute errors, and the number of positions within one and two combined model and receiver spreads. These counts apply to the scored fixes. The coverage counts also include fixes outside the timetable paths.
- **Return from a gap:** Find the last radio snapshot with a fix at least ten seconds old. Compare its visible marker with the next raw GPS sample, even on a different railway. The two samples must be in time order and at most 12 seconds apart. The report gives their distance **and** their time separation. The train can move during that interval. A missing marker has its own count. A change of rider selection, a trip reset, a cold boot or a damaged slot breaks the pair.
- **Receiver blackout:** Count at least 15 seconds of observations with fresh sky reports, zero signals and GGA quality 0 or 6. Consecutive snapshots must be within 16 seconds. Strong reception on both sides brackets the interval. Report an open end when the log starts or stops in weak reception. A blackout is evidence for comparison with tunnels. It can also occur on the surface.
- **Station and service:** Count actual station arrival and departure events. The saved ride summary contains the measured dwell. At a manual pick, check the last complete set of up to three recorded choices from the merged picker before that tap. Compare exact section, run and service date. A through service can have another key on the next section. A list over two minutes old, or a list with an existing pin, gives an unknown result.

To compare two versions of the network track search, build the [graph replay](../tools/ridebook/flight_tracks.cpp) from the repository root. Supply the `swiss.bin` from the recorded firmware edition. This replay uses the sampled receiver positions, course and speed. It measures the distance to the nearest mapped rail independently of either matcher. A track returned by a matcher is a hypothesis.

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 4 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  d=$(mktemp -d)
  trap "rm -rf -- \"$d\"" EXIT
  g++ -std=c++17 -O2 -Itests/atlas_fake -Itests/h752_fake tools/ridebook/flight_tracks.cpp -lz -o "$d/flight-tracks"
  "$d/flight-tracks" firmware/atlas_pro/swiss.bin davos.ride'
```

The 18-slot USB check on 11 December had 13 sampled GPS fixes and four radio snapshots. All records passed their checksums. The badge had no timetable forecast to score in this interval. See the [map distance comparison](rail-fusion.md#acquire-a-railway-from-a-sequence-of-offset-fixes).

### Hide GPS to test a longer prediction

The [masked replay](../tools/ridebook/replay_flight.py) uses the C++ service model from this checkout. Supply the firmware image that recorded the ride. The utility checks the ELF fingerprint for each boot. It also checks the map book and both timetable files against the contents of that image. The numerical output contains aggregate results for each prediction horizon. Keep `book_flash.bin`, `travel.bin` and `year.bin` from the recording build in an `assets` directory beside its `firmware.bin`.

```sh
export FW="$HOME/.cache/lily-field-atlas/field-builds/d8210c1-7087eae6/firmware.bin"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 9 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  python3 tools/ridebook/replay_flight.py davos.ride --firmware "$FW" --assets "$(dirname "$FW")/assets"'
```

Each test starts with a dated receiver fix. Freeze the service the badge believed at that moment, the measured direction and Doppler speed, the earlier sampled positions and any recorded station events on that section. The test uses that one service. It compares three positions: the forecast, the track point held at the start, and travel along the same railway at the last measured speed. It also scores holding the raw GPS point on every usable return, including those outside the timetable. The service forecast uses its platform and signal-stop models. Recorded arrival and departure events supply evidence about delay. The replay has no record of the complete live dwell counter at the start of a mask.

For each horizon, the replay makes its predictions at the start. Only then does it read the hidden observations. The first dated fix from the target second through three seconds later supplies the measured position. A new fix on another line still gives a geographical error. A later selection leaves the frozen service unchanged. The output counts actual returns, missing target fixes, trip or boot boundaries and the end of the capture separately. An empty model result on a measured return also has its own count. Windows at the same horizon share at most one endpoint. A forecast for one hour needs a real GPS observation near that endpoint. See the [synthetic control results](rail-fusion.md#compare-forecast-horizons).
