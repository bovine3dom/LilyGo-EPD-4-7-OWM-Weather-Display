<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Record a day on the railway

Use the live GPS source. Wake the badge with BOOT at the start of the ride. Leave it awake for the sections you want to measure. A train selection records the rider’s stated service. For a direct train connection, tap the map footer and select **Change trains**. The trip clock continues. BOOT sleep pauses sampling. The next wake continues the log. The badge can record without USB, a network connection or an SD card.

## Collect a paired train recording

Use [the recording check](field-twin.md#check-a-recording) after a rehearsal or a journey.
Rail Sidecar 1.19 adds a receipt for each complete Bluetooth code group.

1. On the phone, use Rail Sidecar 1.18 or later. Tap **Stop & save** if an earlier recording is open.
   In **Start Assist**, select **Share network location with the badge**. Keep Assist running if this option is already active.
   In [**Record with Assist**](../android/rail-sidecar/README.md#record-with-assist), select **Continuous GPS**,
   **Network location** and **Phone motion → Whole recording · 25 Hz**. Tap **Record**.
   Select the recording options each time. The sharing option controls the live link. The recording options control the file.
   Lock the screen for a minute. Check that **Gyro + gravity** advances by about a minute and **Raw epochs** increases.
   A position fix can take longer. Use a charger for a long recording.
2. On the badge, select **Settings → Bluetooth → Sync clock**. Check that **Replies** increases on the phone.
   Before boarding, select **Reset trip → Save and reset**.
   This marks the start of the journey in the existing SD log. The next GPS fix starts the trip clock.
3. Return to the live zoom map. Put both receivers beside the same window if possible. Leave a small gap.
   Use automatic matching for the first few minutes. If necessary, select the actual train.
   For the [turn test](rail-turns.md#record-a-trial), leave the phone still for one section. Use it normally for another.
4. For a direct connection, tap the map footer and select **Change trains**. This starts matching immediately.
   Keep the same trip at midnight and at borders.
5. For a walk or ferry, tap the footer and select **Between trains**. Keep the phone recording.
   On the next platform, tap the footer and select **Resume matching**. The trip clock continues.
   For a long rest, use **BOOT** to sleep. The badge records the sleep interval on wake.
6. Save the train number for each leg. If convenient, tap **Mark** on the phone at an actual departure,
   a tunnel entrance or exit, a change of travel mode or an unexpected stop. Note the event and mark number.
   A mark supplies an independent time when both receivers lose their positions.
   For the [departure test](fusion-lab.md#allow-a-departure-after-a-stationary-fix), mark the first movement after a long wait.
7. Keep the phone recording to the final destination, including a ferry after the last train.
   Tap **Stop & save** and export each phone file. Wake the badge if necessary.
   Select **Reset trip → Save and reset** to save one summary. Keep all [SD sessions](#export-after-the-ride).

Use continuous recording for a reference. Use **Requests only** on a separate leg to test normal acquisition.
A continuous recording can let Assist answer from the cache before a range search starts.
Keep entire trips separate for tuning and validation. Keep connections, walks and ferries for replay.
Exclude those intervals from train scores. **Between trains** pauses matching and marks the interval for replay.
In automatic mode the badge can still follow a walk. It continues to look for trains in this mode.

## Storage and consent

The H752 flash layout has two 6.25 MiB application slots. The running image and USB upgrades use `app0`. Fine terrain occupies 3,538,885 bytes of the separate 3,538,944-byte data partition. The optional recorder uses the last 4 MiB of `app1`. The log stays in this space after export. Export before an OTA update, a partition change or a full-chip erase.

Connect USB and send lowercase `l` on the serial console. This checks the running and boot slots, the physical layout and the contents of `app1`. `erased-disabled` means the entire inactive slot is erased. With the rider's consent, send uppercase `L`. The badge checks the entire slot again and writes a header. An occupied slot stays intact. A header from this recorder lets the badge resume automatically after a restart. Send `l` to read the record count and the last record's CRC result. The recorder has no flash erase command.

The flash log holds **52,377 records of 80 bytes**. Each record has a CRC. A power cut can interrupt one write. The next boot continues after an interrupted record. At capacity, all existing records stay in place. The number of hours depends on GPS availability, signal changes and station events. BOOT sleep between rides saves space and battery. See the [lossless storage comparison](field-codecs.md#recording-a-ride-on-battery) for a block-size experiment on 940 actual records.

### Record to the SD card

The field build `4667f93` introduced FAT32 recording for the ride and the receiver survey. The [European build](europe-badge.md) uses the batch sizes below. The flash header above gives permission for both. Leave the badge awake on the live map. It records on battery or USB. Sleep pauses the receiver. An orderly sleep or power-off saves the pending batch first. Wake resumes recording.

The badge creates `/FIELDLOG/<session>/00000001.RID` on the existing filesystem. Each segment holds up to 1 MiB. A restart or recovery from a card error starts a new folder. Each batch contains the same 80-byte records as the flash log. The badge closes the file, opens it again and compares the new bytes with the original records. The writer checks the card after three seconds. In the USB profile, send `l` to request a flush and read the status. Check that `pending=0` before a reset. A batch becomes due at 192 records. With a flash copy, the timer is two minutes. With records in RAM only, the timer is one minute. A busy bus or map can delay the write. BOOT sleep requests an immediate save. A sudden loss of power can lose the last RAM-only batch.

The badge also copies records to internal flash until **24,000 slots remain**. It keeps those slots for a card failure. With a missing or full card, ordinary ride recording continues in flash; satellite packets can use all but the last 12,000 slots. The badge checks the card again after two minutes. It leaves about 16 MiB free on the card. Sudden power loss can cost the latest batch once flash mirroring ends.

Send lowercase `l` over USB. On the `SDRIDE` line, `synced` counts records read back from the card during this boot. `pending` counts the rows in RAM. `flash_only` counts rows saved by the fallback. `failures` counts card errors. `lost_pending` counts new rows lost when both the queue and flash are full. The queue retains accepted rows for the next card attempt.

**Capacity check, 11 December 2026:** the outdoor interval used 145 records (11,600 bytes) in 7 min 11 s. The previous 6,024 records were already present. At the observed rate, eight hours would use about 0.74 MiB. A train with steady fixes can generate more. The installed writer verified 141 records on the card, went through a three-second timed sleep and reached 172 verified records in the same file after wake. The card reported **29,837 MiB free**, with zero write errors. A host test fed 86,400 records (three per second for eight hours) through the same buffer and fallback code.

### Read counters with USB

The USB profile can read a page of counters from the mounted atlas card.
Use `l` to get the hexadecimal `folder` and `file` values before a reboot. Keep these values for later use.
Send `#` followed by three zero-padded **decimal** numbers in one write.
Use ten digits for the folder, five for the file and five for the first row.
For example, Python can prepare the command with `f"#{int(folder,16):010d}{int(file,16):05d}{first:05d}"`.

Start at row zero. Check `RIDSTAT end` for `ok=1`, the CRC error count `bad` and the number of printed lines.
Repeat from `next` until it equals `total`. Each page covers up to 4,096 rows and 96 event lines.
The report gives phone delivery decisions, range counts, receiver windows and the number of recorded position samples.
The badge uses the read-only atlas drive. Position coordinates stay on the card.

### Low battery checkpoint

At [5% charge](endurance.md#battery-reserve), the badge saves the last buffered GPS epoch and the pending log.
It also saves the current estimate and a copy of the trip summary in the same SD batch.
The badge uses the normal card readback and flash fallback. The recording permission also applies to this save.
With recording disabled, **History** holds the measured trip summary in internal storage.
An estimate stays separate from a measured fix. A trip with only a rider selection can have an estimate before the first measurement.

To read the saved summaries, give the exporter the files from the ride folder:

```sh
python3 tools/ridebook/export_rides.py --checkpoints /mnt/sdcard/FIELDLOG/*/*.RID
```

The exporter checks the row CRCs, fragment order and trip CRC.
Match a summary to the estimate by boot ID and tick. A new attempt after a failed switch can add a later checkpoint.

## Use the observations

Each record has a boot ID, device time in milliseconds and a type. GPS coordinates use the map's metric grid. The `PROJ` section in the matching map gives its origin and scales. Speeds use tenths of a metre per second. An unavailable speed has value −1. A run number in the log is a local table index. Use its section and original service date to recover the public train number. Use the boot fingerprint to select the matching build.

| Type | Contents |
| --- | --- |
| 1 | Sampled receiver epoch: raw position, receiver time, accuracy, Doppler speed and course, measured track projection and its section. The prior chain, speed, delay and spread come from the timetable model *before* this epoch entered the ride recorder. From `c8067e3`, the European recorder saves each available epoch after SD verification while the queue has room. The fallback interval is 2.5 seconds or longer. The badge also saves each fix during a departure check and the accepted epochs near range requests. |
| 2 | Receiver signal counts, fourth signal strength, solution quality and number used. Also contains the display estimate at that time. The badge records each accepted radio report when storage permits. It also samples at 10-second intervals or at a quality change. Flag 4 marks an accepted report. With flag 16, `chain` gives the change in median position along the same rail axis at the same tick. A negative value means backward. A type 2 position is a display output. |
| 3 | Boot or arming marker. The `x` and `y` bytes hold the first eight ELF fingerprint bytes. |
| 4 / 5 | Rider selection or return to automatic matching / completed trip reset. For type 4, flag 32 marks **Change trains**. Flag 16 identifies a timed station input. In this case, `chain` gives Previous (0), Here (1) or Next (2). The fields `age_ms` and `delay_s` give the observation age at selection and the initial median delay. |
| 6 | Measured station event. The station and UTC come from the recorder. Flag `16` marks departure. Flag `32` marks a platform sighting with no measured rail approach. The meter keeps the visit. The timetable uses the first measured departure for this stop. |
| 7 / 8 | Up to three ranked service alternatives from the active table / nearby tables. `x` is the zero-based rank order and `y` is the fit score. The count includes all candidates. The badge saves a changed set at most every 12 seconds and a stable set at most once per minute when queried. |
| 9 | [Receiver acquisition report](field-gnss.md#check-why-a-receiver-has-signals-but-no-position). One request per record. `receiver_tod_ms` holds receiver uptime where available, or `0xffffffff`. `age_ms` holds the size of the reply payload in bytes. |
| 10 | One fragment of an original satellite receiver payload. Consecutive fragments form one message. |
| 11 | Map and timetable estimate at the start of a satellite survey. The fields follow type 2; `receiver_tod_ms` identifies the survey round. This is a forecast, separate from the receiver observations. |
| 12 | [Endurance map](endurance.md) event: entry (1), receiver window start (2), useful fixes (3), timeout (4) or exit (5) in `flags`. `x` and `y` hold cumulative sleep and receiver-on milliseconds. `chain` and `prior` hold the next GPS and ink intervals in milliseconds. `station` counts naps, `receiver_tod_ms` counts useful epochs in the receiver window, and `course` gives seconds to its first useful fix. `speed` holds gauge capacity in mAh, `planned` holds battery mV, and `systems` gives the supply: battery (0), USB (1) or unknown (255). From build `0ea4589`, `predicted` counts nap errors and `delay` counts unexpected wake sources. `sigma_m` selects the scheduling reason and `spread_m` holds the train model's position spread. |
| 13 | BOOT or timed sleep. `age_ms` gives the interval. `x` holds the signed gauge current in mA just before peripheral restart. `y` holds both expander input bytes. Bit 0 gives the GNSS enable state and bit 14 gives panel power-good. `flags` holds the wake cause. The [endurance report](../tools/ridebook/endurance_report.py) decodes these rows in `boot_sleeps`. |
| 14 | [Normal battery use](field-power.md#measure-card-activity-on-a-ride). Each record holds the changes for one measured interval. |
| 15 | [Satellite shadows](sky-forecast.md#use-the-terrain-in-flash). The badge compares the same signals at the centre, two points along the line and a rotated sky. |
| 16 | Individual GPS and GLONASS observations from the same survey. Each row holds up to 13 satellite reports. |
| 17 | [Live rail visibility](sky-forecast.md#compare-live-rail-positions). Compare the median before and after the observation at the same tick. |
| 18 | [Position forecast score](#score-the-position-distribution). The badge stores one result for a GPS return. |
| 19 | [Assist delivery](phone-assist.md#measure-an-assist-search). Join `receiver_tod_ms` to the phone request ID. The type 1 position has flag 64 when it comes from the phone. |
| 20 | GPS L1 C/A broadcast from the phone. Each row holds one subframe. Use the same request ID as type 19. |
| 21 | [Endurance totals](endurance.md#battery-target-and-snapshot-check-15-december-2026). Match the next type 12 row by boot, tick and event flag. `receiver_tod_ms` counts CPU sleep with GPS on. `station` counts snapshots. `age_ms` counts time to draw and submit them. `x` counts quiet wake samples. `y` is the sum of discharge readings in mA. `chain` and `prior` give minimum and maximum discharge, or −1 before the first sample. With `listed=254`, `candidates` counts hot restart commands up to 65,535. At window end, `quality` gives the startup method: 0 ordinary, 1 hot, 2 hot with fallback orbit records. |
| 22 | Low battery shutdown attempt. The fields follow type 2 for the position estimate, spread, selected service and last fix age. `receiver_tod_ms` holds the battery percentage. |
| 23 | TRP1 summary fragment after type 22. From byte 16, each row holds up to 54 bytes. `sigma_m` gives the zero-based part number, `systems` the part count and `listed` the byte count. |
| 24 | [Frozen forecast](#score-a-frozen-european-forecast): marker, UTC milliseconds, service keys, retained point count and coverage flags. |
| 25 | Up to four weighted map positions with branch numbers, or the extra dated service keys for a wide forecast. |
| 26 | Android network position. The request ID uses the same field as type 19. |
| 27 | Phone GPS code group. The header includes measurement time, delivery time, request ID and number of satellites. |
| 28 | Phone measurement and satellite state at transmission. Each satellite uses two rows. |
| 29 | [Assist decision](assist-value.md#read-the-decisions). The record includes the two request values and cooldowns. |
| 30 | Phone sky survey. Each row holds up to 13 directions, elevations and signal strengths. |
| 31 | Service search result, published count, resident keys, and proposed width for the wider search trial. |
| 32 | Up to three service proposals, entries on the published page, or entries discarded at capacity. |
| 33 | Route load attempt, retained calls, vertex use and reason for the end of the window. |
| 34 | Change in conditional route odds. Includes the source, measurement tick and available Assist request ID. |
| 35 | Third through sixth resident service keys for the next type 31 search summary. |
| 36 | Assist transport result. Flags 2, 3 and 4 identify GPS, location check and motion check. |
| 37 | One [phone motion packet](#read-phone-motion), with measurement times and a separate application mask. |

### Read phone motion

Type 37 uses format 1 in `flags`. The request ID is in `receiver_tod_ms`.
The last block ended at `ms - age_ms` on the badge clock. `date` gives the same end on the phone elapsed clock, modulo 2³² ms.
`station` gives the age in milliseconds at transmission. Each preceding block ends 3,000 ms earlier.
Read `listed` signed bytes at byte 28 of the row. Use [the packet scale](phone-assist.md#read-the-motion-packets).
`systems` gives the number of initial blocks before the boot or trip boundary.
Bit zero of `candidates` gives the result for the oldest block.
A set bit means the service or local track model accepted the interval at delivery.
A later graph load or service choice can use a buffered interval. The row keeps the initial result.
Replay reads the measurements and calculates the result again. Type 34 uses source 12 (`rolling`) for route odds.

### Inspect service decisions

Use a private SD recording. Keep the matching timetable edition to resolve service keys.
The [reader](../tools/ridebook/route_audit.py) accepts one FIELDLOG session directory or a collected file.

```sh
umask 077
python3 tools/ridebook/route_audit.py --ride /private/trip.ride --events /private/decisions.jsonl
```

Check `missing_rows`, `incomplete_lists`, `unfinished_queries`, `unfinished_comparisons` and `broken_odds_chains` first.
A file can start inside a log. The reader counts this as `starts_mid_log`.
The USB command `l` gives the corresponding `ROUTELOG` totals, pending rows, peak queue use and losses.
The SD writer copies records from an 80 KiB PSRAM queue. It reserves space for receiver data and a forecast.
The internal flash reserve holds observations and recovery records. Types 31–35 use only SD storage.
A full queue increments `lost`. A failed SD write increments `discarded` by the number of diagnostic rows in that batch.
Check these counters before a reboot. A final lost batch can leave the file without a sequence gap.

* Use boot and query to group offers, load attempts and the final search record.
  Each entry gives the timetable, run, service day, call, score and calendar basis.
  Moving search keeps the best explanation for each dated service. Its scores use −600 times the log likelihood.
  A station search scores each distinct service in seconds. Its proposals can span several timetable files.
  The published page can come from one file. A capacity drop can recur if a later curve proposes the key again.
* Use `branches` on a load attempt. Zero means the load failed. A positive count means the badge retained a window.
  The reason can show a limit, a file error or a boundary farther along a usable window.
* Compare the resident keys with the [adaptive trial](route-odds.md#choose-a-service-budget) in `shadow`.
  This field gives the request plan before a geometry check.
  `resident` gives the actual clocks after the search. A smaller request can reuse a larger set.
  Type 35 precedes type 31 when the set has more than two clocks.
  The two rows share a generation. Each extra key uses eight bytes, starting at byte 28 of type 35.
  A second publisher can describe the same departure. `shared_with` gives the first publisher's rank, starting at one.
  `comparison` checks a later rider choice against the last automatic search in that leg.
  Use the exact key for identity. Check `proxy_shadow` and `proxy_resident` for the other publication.
  The rider can select a future departure. Treat this comparison as a diagnostic.
* Use boot and generation to follow the same resident routes through several searches.
  The device records `ms` at capture. `tick` is the measurement tick when available.
  `utc_ms` is optional. A request value of zero means the record lacks a link to Assist.
  `satellites` can combine several samples. Its tick belongs to the last report in the batch.
* For two routes, read the natural log of the odds of the first route relative to the second.
  `before + transition = predicted` and `predicted + change = after`.
  A split GPS update gives position with course, then the extra speed contribution conditional on that observation.
  `first` and `second` give the available log likelihoods before the final route weight.
  Local rail alignment has separate before and after fields. For one route, its conditional probability is one.
  The motion distribution inside each route can still change. Use types 24 and 25 for position calibration.
* For three through six clocks, one update uses one type 34 row per peer.
  The high four bits of `view` give the clock count. The low four bits give the peer index, starting at one.
  Each comparison uses clock zero as its reference. The reader checks the sequence and the measurement tick.
  The last row of a complete update gives `before_probabilities`, `predicted_probabilities` and `after_probabilities`.
  Each vector sums to one. Use the full vector for the service probabilities.
* A launch includes the search observations. Bootstrap fixes can update motion on each service.
  A rollback restores a previous state. Replay rows then apply its corrected history.
  Follow the signed changes in sequence. Counting each replay as a fresh witness would duplicate evidence.

The live recorder skips demonstration and saved rides. The host can run the same input twice for an instrumentation check.
Use the [recorded replay inputs](fusion-lab.md) and a new output file:

```sh
replay --route-trace "$WORK/journal.ride" "$WORK/checked.ride" < "$WORK/refs" > "$WORK/paired"
python3 tests/fusion_lab.py report "$WORK/paired"
python3 tools/ridebook/route_audit.py --ride "$WORK/journal.ride"
```

The Nice–Shanklin check gave identical forecasts at 693 complete and 168 partial targets. All 861 targets had forecasts.
The host wrote 6,370 diagnostic rows. It counted 12 searches, 13 window loads and 6,070 odds records.
Each list and each chain of odds passed the checks. The largest burst used 144 rows.
The eight-hour storage test added 50,400 diagnostic rows to 86,400 receiver rows and 1,920 full forecasts.
It recorded every row. The simulated SD commit count rose from 905 to 1,082.

### Replay inputs

Use the [replay tests](fusion-lab.md) to compare the same journey with one input removed at a time.

Types 26 and 27 store UTC seconds in `utc` and the millisecond part in `chain`.
Subtract `age_ms` from the arrival tick `ms` to get the measurement tick. Playback keeps the arrival time and the age.
These rows leave the replay clock unchanged.

For type 26, flag 1 means a cache read. Flag 2 places the measurement in the current trip.
The `station` field holds the low 32 bits of Android elapsed milliseconds.
Read longitude and latitude in E7 from `x` and `y`. Read `prior` as a binary32 radius in metres.

For type 27, flags 1, 2 and 3 mean eligible, same phone solution and insufficient signals or orbits.
The `station` field gives the separation from the nearest known phone solution in milliseconds. 0xffffffff means unknown.
The `systems` field counts satellites. For each satellite, concatenate bytes 16–67 of its two type 28 rows.
The `sigma_m` field counts fragments from zero across the group. The `listed` field identifies the satellite.
The [decoder](../firmware/atlas_pro/src/range_record.h) checks the sequence. Use complete groups with flag 1 for playback.
Read the 104 bytes as little-endian `<q5fI8diI`. The first seven fields give transmit time in ns, offset in ns,
uncertainty in ns, signal strength, range rate, rate uncertainty and satellite number.
The eight doubles give satellite XYZ (m), velocity XYZ (m/s), clock correction (m) and clock drift (m/s).
The last fields give forecast age in seconds and the accuracy index. Index 16 means broadcast and 17 means unresolved.
Playback recalculates the weights from these measurements. The original satellite states keep later orbit downloads out of earlier predictions.

For type 30, `ms` gives the delivery tick and `date` gives the measurement tick on the same clock.
The request ID uses the same field as type 19. The `station` field counts tracked GLONASS signals.
The `listed` field counts all directions. The `systems` field counts rows. Number the rows from zero in `sigma_m`.
Bit 0 identifies this format. Bit 1 records an attempt to compare terrain.
Read triples from byte 28: half the azimuth in degrees, elevation in degrees and signal strength in dB-Hz.
Zero strength identifies an untracked direction. A complete empty survey uses one row with `listed=0`.
The [decoder](../firmware/atlas_pro/src/phone_survey.h) requires all rows from the same observation.
Playback computes reception and terrain likelihoods again. This format retains the inputs to both calculations.
The phone log also keeps satellite identities.

For type 4, bit 64 starts **Between trains**. Bits 64 and 32 together resume matching.
Bit 1 identifies an explicit service selection. The full key uses the source table, `station` and `date`.
With a stored call sequence in `receiver_tod_ms`, the high and low halves of the timetable CRC use `course_deg` and `spread_m`.
For a station selection, `x` contains the call offset. The lower, central and exclusive upper delay limits use `y`, `measured_dmps` and `prior_chain_m`.
Divide `scheduled_dmps` by 32767 to get the probability below the central value.
Earlier files use `0xffffffff` for the sequence. Resolve the service window from the timetable and the original rider observation.

For type 1, bit 128 indicates a fix during a connection. Type 24 uses line −1 during a connection.
The rail score counts these headers separately under `connection`. Keep the type 1 observations for replay.

Type 19 stores the measurement UTC in seconds plus the milliseconds in `chain`. On a clock reply this is the phone clock.
The tick gives delivery time. The age includes the time to process the reply.
The low two flag bits give clock (1), position request (2) or a cached historical observation (3).
Flags 4, 8 and 16 indicate a manual search, a position and forwarding to the estimator.
For history, match the request ID and measurement UTC to `assistHistory` in the phone log.
The age field saturates at 4,294,967,295 ms. The original measurement UTC stays intact.
The fields `x` and `y` give longitude and latitude in units of 0.0000001 degree.
Read the bits of `prior` as a binary32 radius in metres. The fields `quality` and `candidates` give the optional miss reason and detail.
Use type 19 for the exchange and type 1 for the estimator input. Count the measurement once.
On an unprojected type 1 phone fix, flags 64 and 4 together identify [motion uncertainty](phone-assist.md#motion-uncertainty-in-version-122).
Read `-1 - measured_chain_or_unused_m` as a value from 1 to 65535.
The low byte gives the speed code and the high byte gives the bearing code.
Use `decode_flight.motion_quality(row)` for the two 68% half-widths. An absent value gives `None`.
The row stays at 80 bytes. In the flight report, compare `gps.phone_speed_sigma` and `gps.phone_bearing_sigma` with `gps.phone`.
The counts separate the two receivers at the same GPS time.
A delayed type 1 row can have an earlier tick than the preceding type 19 row.
Keep the original file order to replay delivery. Use the observation tick to calculate motion.
For a position request, flag 128 marks an early fix. Flag 64 on a position request marks an independent orbit request.
For a clock reply, flags 65 identify a short location check. Read `candidates` as 0 for clock only,
1 for GPS cache or 2 for network sharing. Historical GPS positions use low bits 3 for each type of request.
Flag 32 marks a final summary. Join both records by request ID.
For this summary, read the fields in this order:

| Stored fields | Counts or units |
| --- | --- |
| `measured_dmps`, `scheduled_dmps` | Broadcast subframes, satellites with valid orbits at reply time |
| `predicted_dmps`, `course_deg`, `delay_s` | Received code epochs, eligible epochs with matching orbits, immediate range updates during the exchange |
| `spread_m`, `run` | Sky reports, applied terrain updates |
| `station`, `date` | Longest range vote in µs, lost queue frames |

For type 20, bytes 20–59 contain the 40 original Android navigation bytes. The device tick gives the receipt time.
The fields `listed`, `sigma_m` and `systems` give the GPS satellite number, subframe number and Android parity status.
Flag 1 means that the badge decoded a set of orbit parameters with this subframe.
Use the type 19 summary for the number of orbits valid at reply time.
The recorder uses the satellite packet reserve for these rows.

Run `python3 tools/ridebook/badge_orbits.py /private/ride.ride` or supply one FIELDLOG session folder.
The [reader](../tools/ridebook/badge_orbits.py) lists the subframes for each satellite and broadcast issue.
Three subframes in a file can come from different cache intervals. Check `decoded_on_badge` and `peak_usable_orbits`.

From field build `7cd9830`, bytes 16–19 of type 2 hold four counts: GP positive, GL positive, GP at least 25 dB-Hz and GL at least 25 dB-Hz. Check bits 0 and 1 of `systems` for current GP and GL reports. Earlier builds store `0xffffffff` in this word. Use [sky_trace.py](../tools/ridebook/sky_trace.py) for the comparison.

Type 16 uses `flags=1`. Group fragments by boot and snapshot tick within each continuous recording. Other record types can occur between fragments. Check the CRC and header on each fragment. `sigma_m` gives the fragment index, starting at zero. `systems` gives the fragment count (1–3). `listed` counts stored vehicles (1–39). `view` counts all vehicles observed. Use complete groups only. A missing group gives unknown reception.

Bytes 16–67 contain little-endian 32-bit words. Bits 0–7 give the satellite ID. Bits 8–16 and 17–23 give azimuth and elevation in degrees. The pair 361, 0 indicates a missing direction. Bits 24–30 give the signal level in dB-Hz. Value 127 indicates a blank field. Bit 31 identifies GP (0) or GL (1). Type 16 keeps the original directions even when type 15 uses a forecast.

Type 17 uses `sigma_m=1`. Flag 1 means the badge applied the observation. Flag 2 means it compared tunnel and surface cells. Flag 4 identifies darkness in that comparison. The field `prior_chain_m` gives the original median. The field `measured_chain_or_unused_m` holds the updated median, or −1 for an unused comparison. Both values are predictions. The field `view` counts sites. The field `listed` counts strong directions with opposite predictions. The fields `date`, `station` and `quality` use the type 15 timing and tile units. The field `age_ms` gives elapsed calculation time, including the wait between steps.

Type 15 uses `sigma_m=1`. The two low flag bits select an unknown site (0), a recent fix (1), a map estimate (2) or a receiver reference (3). Flag 4 indicates a mapped surface interval. `ms` and `utc` refer to the snapshot. `receiver_tod_ms` gives the fix age in ms. `date` and `station` give the total calculation time and longest step in microseconds. The centre uses `x` and `y`. The surface test also stores the section and chain distance.

Bytes 40–63 contain four groups of six counts. The groups cover all centre calls and opposite calls against −2 km, +2 km and the rotated sky. Each group gives the total, strong and blank-or-zero counts for clear directions, then for blocked directions. `quality` counts tile steps. The next three bytes count valid rays at the three sites. `fourth_cn` gives elapsed time in units of 100 ms. `systems`, `listed` and `view` count forecast directions, all directions used and all observed vehicles. Use the [aggregate report](../tools/ridebook/shadow_report.py) to keep location and time private.

Type 14 uses `systems=1` for the format version. `date` gives the interval in ms. `receiver_tod_ms` and `delay_s` count panel frames and map draws. `x` and `y` give log sessions and their total duration in ms. `spread_m` counts verified rows. `chain` and `prior` give atlas sessions and their duration in ms. `age_ms` counts payload bytes and `station` counts cache hits. `speed`, `planned`, `predicted` and `course` give remaining mAh, mV, mean signed mA and the drop in mAh. A drop of −32768 indicates a missing capacity reading. `run` and `candidates` give free PSRAM and the largest free block in KiB. `sigma_m` gives the light level. Flag values 1, 2 and 4 indicate receiver power, mixed settings and a write fault.

For types 1, 2, 4, 11 and 18, a line value of −3 or less identifies a card service. The table index is `-3 - line`. Read the full 32-bit run number from `station`. The `run` field holds the low 16 bits. Use the same card edition for analysis.

On types 1–8, flags `1`, `2` and `8` indicate rider selection, confirmation by observations and station display mode. On type 4, flag `4` indicates a rider selection between local tables. On type 1, flag `16` means aligned GPS. Flag `32` marks a departure check, from the first moving sample through the decision. For the latest receiver epoch, the logger reads the satellite counts at UART receipt time. The motion model uses the original fix time. On type 2, `32`, `64` and `128` indicate an available timetable prediction, a supported model speed and predicted platform dwell. A place ID in a sampled fix describes the recorder before that fix. Use type 6 for measured arrival or departure. Compare type 1 observations with earlier forecasts. Use the rider’s service choice as a reference label for a blind replay. A predicted platform stop contributes zero measured dwell.

Type 9 uses its own flags. Bits 0–3 select the report: identity (0), orbits (1), GPS (2), GLONASS (3), hardware (4), clock (5), geodetic position (6), Earth-centred solution (7), geometry before ranges (8), raw ranges (9), geometry after ranges (10), GPS ephemeris (11) or GLONASS ephemeris (12). A type 9 with `sigma_m` equal to 1 uses `station` for the survey round ID. Bits 4–6 give the result: success (0), timeout (1), rejected (2) or unknown layout (3). Bit 7 records receipt of an acknowledgement, including a rejection. The six value slots are `x`, `y`, `chain`, `prior`, `speed` and `planned`, in that order. On type 9 these are receiver diagnostics. Use `tools/ridebook/nav_health.py` to read their names and to separate missing data from measured zeros.

## Measure drift at rest

Leave the badge in one position near a window. Use USB power, the SD card and the live map. Turn the light off. Use automatic matching. Note when the test starts. To save the last batch, press BOOT once before you move the badge. The next wake continues the ride. For an overnight run, select a fixed interval that ends well before morning. This keeps high speed errors in the sample even if you move the badge before you press BOOT.

Collect the SD session as shown below. Select the stationary interval in seconds from the start of this boot. Include the start and exclude the end. For example, start at five minutes and use the next eight hours:

```sh
python3 tools/ridebook/flight_report.py trip.ride --still 300 29100
```

To check drift and [satellite residuals](field-gnss.md#test-the-satellite-residuals) together, use the known boot ID and the selected interval. For example:

```sh
python3 tools/ridebook/ride_brief.py trip.ride --boot 8f996af5 --still 4265 18665
```

Check `receiver_coverage_pct`, `sleeps`, `battery_windows` and `damaged_slots` first. The coverage value is the percentage of the requested interval with adjacent receiver reports. It includes periods of signal loss. The boot ID selects one run even if a later boot has similar timestamps.

The report gives estimated time with a fix and the number of lock changes. It uses adjacent receiver reports up to 16 seconds apart. A clock step, sleep, trip reset or damaged row ends a sequence. Compare the raw and marker distances from their respective median positions. These distances measure scatter. A constant position error requires an independent reference. Check the peak speeds and the sample counts above 2 m/s. Check automatic matches and measured departures against the known stationary interval.

Use `raw_displacement_m` to check how the GPS error changes with time. For each fix, the report finds the nearest sample to 5, 30, 120 and 600 seconds later. The tolerances are 2, 3, 5 and 10 seconds. A reported loss of lock or a gap of more than 16 seconds between fixes ends the sequence. Small changes over five seconds and large changes over ten minutes can indicate a shared bias in successive fixes. Pairs can overlap.

Check `sigma_m` against the scatter. This field gives the error scale that the app assigned to each fix. The `repeated_motion` section counts runs of equal positions and equal speeds of at least 1.4 m/s. It checks that receiver time advances between samples. A gap over 6.5 seconds ends a run. The report gives the longest duration and the largest distance implied by the speed. The time and distance maxima can refer to different runs. `departure_checks` counts logged fixes with flag 32. `arrivals` and `departures` count station events.

### Stationary results, 13 December 2026

The laptop read two SD sessions from app `6aa7df0`. All 15,542 records before the [restart](field-power.md#restart-during-the-stationary-test-13-december-2026) and 5,520 after it passed their CRC checks. The rider reported a nearly stationary badge until about 08:00 CET. The first interval was set before the test.

| CET | Receiver coverage | Reports with a fix | Median scatter | 95th percentile | Peak speed | Recorded departures |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 00:38–04:38 | 99.98% | 1,440 / 1,440 | 72.84 m | 382.47 m | 2.5 m/s | 4 |
| 04:38–restart | 99.78% | 498 / 498 | 14.00 m | 74.09 m | 2.4 m/s | 6 |
| Restart–08:00 | 99.91% | 713 / 713 | 25.61 m | 178.64 m | 2.1 m/s | 3 |

Each row uses its own median position. The receiver reported a fix throughout the sampled intervals. Automatic train confirmations, sleep events and battery-only intervals each totalled zero.

In the first interval the badge estimated a median position error of 5 m from HDOP. The 4,800 positions moved as much as 929 m from their median. The median distance between fixes grew from 1.41 m at five seconds to 5.83 m at 30 seconds, 22.85 m at two minutes and 78.16 m at ten minutes. Successive fixes can share a large error.

In one sequence, 20 samples over 57 seconds had the same position to the nearest metre and speed to the nearest 0.1 m/s. The receiver clock advanced. The speed was 1.9 m/s. The old recorder accepted two readings at this speed as a departure. The [new motion check](offline-rides.md) uses position change for slow and fast departures. The [receiver replay](../tests/test_field_stops.cpp) checks a repeated point, a jump, high position error and a slow train. The original log sampled about one fix in three. Use the extra type 1 rows in a new recording to check each decision.

## Export after the ride

Select [Settings → USB drive → Read only](europe-badge.md#usb-drive) and copy `FIELDLOG` to private storage. Eject the drive on the computer. For a separate card reader, put the badge to sleep before you remove the card. Run the [card collector](../tools/ridebook/card_ride.py) on a session folder in the copy. It checks record CRCs, marks torn records and creates a new private file.

```sh
python3 tools/ridebook/card_ride.py trip.ride /private/FIELDLOG/C3668AAD
python3 tools/gnss_wire/field_lab_report.py --ride trip.ride
```

Use the folder name from your copy. For a card error within one boot, supply its session folders in recording order. Use `--flash backup.ride` to add records from an internal export of the same boot. The collector keeps matching records once. If it reports an ambiguous gap, analyse the two originals separately. Use one output file per boot.

For a USB flash export, save the open ride summary first if you want to keep it. The USB flash read resets the badge. On the connected Linux laptop, run the [read-only export utility](../tools/field_atlas/pull_flight_local.py). It locks the flash operation, checks the board and partition layout, reads the log and restarts the serial logger. Choose a new private file. The original stays on the badge.

```sh
python3 ~/.cache/lily-atlas-helper/pull_flight_local.py davos.ride
```

On the development machine, decode the file with the [CSV reader](../tools/ridebook/decode_flight.py):

```sh
umask 077
python3 tools/ridebook/decode_flight.py davos.ride > davos.csv
```

The output contains precise locations and times. Keep the binary capture and CSV in private storage. The decoder reports the index of a damaged record and continues with subsequent records.

### Read named SD sessions over USB

The [RAM reader](../tools/gnss_wire/ride_probe.c) copies selected ride logs from the H752-01 over USB. The reader runs in RAM. The field app stays in flash. The badge restarts after the copy.

1. Between trips, select **Reset trip → Save and reset** to keep the open trip summary.
2. Keep the SDHC card in the badge. Keep the badge awake and connected to USB. The card needs power during the restart.
3. Send `l` over USB to save the pending batch. Check `SDRIDE` for `pending=0`, `failures=0` and `result=verified`.
4. Copy the eight hexadecimal digits from `SDRIDE folder` before the restart. Each record must have the same boot ID as its folder.

Build the reader with one or two session IDs. It reads up to eight 1 MiB segments per session and 8 MiB per transfer. For large sessions, read one session at a time. Use a card reader for longer sessions or a recovery folder.

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 4 -- \
  sh tools/gnss_wire/build.sh "$OUT" ride 8f996af5
```

To include sessions between two known restarts, replace `ride 8f996af5` with `ride-window FIRST LAST`. Supply both folder IDs in directory order. The reader checks both endpoints before transmission. It accepts up to eight folders, eight segments per folder and 8 MiB in total. FAT can reuse directory slots after deletion. Check the boot times in each copy.

With the rider's approval, run `python3 tools/gnss_wire/stage.py --run-ram "$OUT/probe.bin"`. The laptop checks the partition map and saves the 64 KiB panic partition to `private.core`. The RAM reader then sends the selected files over USB. The laptop checks every 80-byte record against its boot ID and CRC before saving each segment. Check `summary.json` in the laptop operation directory. Use the private session folder as the input to the local summary. Check the serial logger and live app after the read.

The 17 December 2026 hardware test took 74 seconds, including the restart. The reader copied four segments with 50,219 records. All records passed the identity and CRC checks. The field app resumed recording in a new folder.

### Check a private export on the laptop

Use the [local summary](../tools/ridebook/ride_brief.py) to check reception on a metered connection. The report contains counts, elapsed times and battery statistics. Coordinates, service numbers, clock readings and receiver packets stay on the laptop. The tool limits output to 8 KiB. It lists the six longest segments and the three most recent endurance sessions and sleeps.

Check `clock_candidate`, `badge_conflict` and `clock_step_s` together. The last two fields give the [retained clock comparison](gnss-acquisition.md#check-time-and-tunnel-evidence) and the largest receiver time step above three seconds. A null value means the comparison or step was absent.

1. On the development machine, make a new Python archive. Copy only this archive to a trusted directory on the laptop after approval.
2. On the laptop, set `APP` to the recording build's `firmware.bin`. Set `RIDE` to the private export. Use Python 3.10 or later.

```sh
python3 tools/ridebook/ride_brief.py --bundle brief.pyz
# On the laptop:
python3 -I -S brief.pyz "$RIDE" --app "$APP"
```

The app check selects the last consecutive boots with the matching ELF fingerprint. For a known start, use `--from-slot N` instead. For one card session that starts after the boot marker, omit both options. Check the SD copy for later records when flash mirroring ends.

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

### Score the position distribution

The [energy score](https://scoringrules.readthedocs.io/en/latest/theory.html) measures the quality of a position forecast in metres. A lower mean score is better. Use map coordinates in metres. This lets two nearby tracks share some credit. It also lets a distant branch change the score.

```text
score = mean distance from X to y − ½ × mean distance from X to X′
```

X and X′ are independent draws from the forecast. The observation y is the raw GPS position. A point forecast gives the usual position error. The second term measures the spread of the distribution. A very narrow forecast can get a poor score if it misses the train.

The [scorer](../tools/ridebook/energy_score.hpp) uses weighted points on each rail path. Each cell has uniform mass along its segment. A stop can put all the mass of a cell at one point. The scorer splits that mass across the platform tracks. It keeps the weight of each alternative.

GPS has [measurement error](https://ascmo.copernicus.org/articles/7/53/2021/). The main score predicts what the receiver will report. It adds independent Gaussian error to each forecast draw. The standard deviation on each axis is the logged GPS uncertainty. The distance between two draws then includes twice the error variance. The Rice mean gives the expected distance for each pair. The raw score treats the same observation as exact. Reflections and a common receiver bias can affect both scores.

**Live score.** Run `flight_report.py --json` and read `live_energy`. The badge freezes the map distribution before it uses the first fix after a gap of at least ten seconds. It also checks the first fix after a timetable start. The forecast includes the radio and terrain observations available at that time. The badge calculates the score in short steps between input checks. Type 18 can thus follow the fix in the file. Its tick identifies the receiver epoch.

- Flag 16 identifies a complete score. Flags 32, 64 and 128 identify a service forecast, a graph forecast and a timetable start.
- Fields `x` and `y` give the receiver score and raw score in centimetres. Fields `chain` and `prior` give the intrinsic spread and the spread with GPS error in centimetres.
- Fields `speed`, `planned` and `predicted` count integration points, radio reports and terrain updates. Field `receiver_tod_ms` holds computation time in microseconds.
- The badge counts partial distributions, station walks and forecasts above 512 points as unavailable. The report counts a sharp return when the forecast spread is at least four times the spread of the receiver error. All complete scores enter the mean.

**Offline trials.** Keep four additional files with the three assets above: `swiss.bin`, `speeds.bin`, `tracks.bin` and `portals.bin`. Make a report for each ride with the same source revision. Keep each ride in a separate file.

```sh
sogotf --cpu shared --threads 1 --approx-execution-time 15 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  python3 tools/ridebook/replay_flight.py --energy trip.ride \
    --firmware "$FW" --assets "$(dirname "$FW")/assets" > trip.json'
```

The [trials](../tools/ridebook/flight_energy.hpp) include single changes and two combinations. They test GPS uncertainty, cruise uncertainty, velocity correlation time, radio weight and radio correlation time. The GPS trials change the uncertainty of earlier positions. All trials use the same error model for the return. Two controls test the mapped speeds. One omits the speed sheet. One combines both speed hypotheses with prior odds of 99:1 for the sheet. That trial allows 2 m/s of speed uncertainty. A high Doppler speed above the mapped envelope favours the alternative. The two paths also receive their own radio likelihoods.

The `single_speed` control removes the recent speed and displacement samples from the traffic model. It keeps the current speed and the other inputs. Use `--signals field.sig` to add the [mapped signal trial](rail-fusion.md#test-mapped-signal-positions). Use the same trial list for all reports in a comparison.

For the [opposing traffic trials](rail-fusion.md#test-opposing-traffic-on-single-track), use the assets from the recording build. Set `FW` to the application file. Select a new output file for the traffic table.

```sh
export FW
sogotf --wait --cpu shared --threads 1 --approx-execution-time 50 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  P=$HOME/.cache/lily-field-atlas/venv/bin/python
  A=$(dirname "$FW")/assets
  "$P" tools/ridebook/meet_trial.py --assets "$A" --timed trip.met
  "$P" tools/ridebook/replay_flight.py --energy trip.ride \
    --firmware "$FW" --assets "$A" --meets trip.met > trip.json'
```

The host checks the map and timetable CRCs and the dated call counts. The hourly file (`MET1`, 216,825 bytes) enables `opposing_traffic`. The timed file (`MET2`, 837,480 bytes) also enables `opposing_timing`. In each group, `traffic_test` and `timing_test` count pairs with a change in forecast spread. On those pairs, `energy_delta_m` gives the mean trial score minus the mean control score. A lower score is better. A null result means that the group needs more observations.

The replay uses the recorded service key, sampled fixes and station events. For a rider selection, the replay can project a wide fix onto the selected field railway. It includes the lateral error in the uncertainty of the position. It uses the geometry and timetable from the recording build. The live filter can have additional observations between samples. Use the live score to check the forecast that the badge actually made.

- `first_return` checks the first raw fix after a gap of 10 seconds to one hour. This forecast uses earlier receiver counts from the gap. It starts with a rider selection or an automatic confirmation.
- `provisional_return` checks a single service guess. The log stores only the displayed service key. Keep these results separate from the training set.
- `mask_30s` through `mask_3600s` use the frozen starting information. The masks hide later GPS, radio and rider observations. A fix that falls off the predicted railway still supplies a target.

Select settings on earlier rides. Reserve whole later journeys for a final check. Keep all recordings from one journey on the same side of the split.

```sh
sogotf --cpu shared --threads 1 --approx-execution-time 2 -- \
  python3 tools/ridebook/fit_energy.py --train trip.json trip2.json --holdout trip3.json
```

The [comparison](../tools/ridebook/fit_energy.py) gives each report equal weight at each horizon. It checks for repeated boots. A positive `gain_m` means that the selected setting reduced the mean score. A null holdout means that this horizon still needs verification. Check how often the improvement repeats on different routes. The badge retains its original settings.

## Score a frozen European forecast

From `c8067e3`, the European badge copies its live position distribution at intervals of at least 15 seconds.
It uses the map query before the next sky report. The GPS supply must be on.
Endurance supplies samples during its receiver windows. The recorder keeps the existing wake schedule.
It uses the [same weighted points](../tools/ridebook/energy_score.hpp) as the live score.
The projection uses the platform tracks of each route. It retains up to 512 points.
The badge records an empty header for a missing marker and a separate flag for a failed projection.

From `1e15c7a`, the SD queue holds 464 rows. A write becomes due at 192 rows.
A full forecast takes up to 130 rows. The recorder keeps 128 rows available for a receiver survey.
The eight-hour host test saved 1,920 full forecasts, 86,400 receiver rows and 165,600 diagnostic rows in 2,161 writes.
The test includes five comparisons each second and a search burst every two minutes.
A card failure discards derived forecasts from the failed batch. The flash reserve protects measurements.

Send `l` over USB. Check `FORECAST` for queued, empty, partial, invalid, busy and discarded counts.
`busy` counts skipped forecasts. `pressure` counts skips for space. `unavailable` counts skips before card verification.
`deferred` counts delayed writes. One delayed write can still save every forecast. `peak` gives the highest queue size in rows.
Each accepted type 24 header with `listed = 254` saves the previous queue size in `quality` and `signals` (low byte first).
The next three counters cover the interval since the last accepted header, or since boot for the first header.
Read `good_signals`, `sats_used` and `fourth_cn` as unsigned bytes for pressure, availability skips and deferred writes.
Each counter stops at 255. Use the USB totals to check larger gaps or the last interval.
Check `SDRIDE` for verified rows.

The [departure trial](station-waits.md#before-service-identification) uses the four free service words for a local rail forecast.
For type 24 with `line = 0` and `date = 0x31545044` (`DPT1`), `station` gives the effective observed stop duration in milliseconds.
The two chain words give the clock probabilities of departure in 120 and 600 seconds in parts per million.
These values precede the speed response and the mixture with the off-rail position.
The scorer counts `departure_clocks` and exports the three values with each matched reference.

The [host test](../tests/test_europe_badge.cpp) exercised both 15–16 and
16–17 December with edition 19. Each simulated trip supplied 3,876 projections at 15-second intervals.
They used 3,870,560 bytes before queue limits. The clock changed once during the simulated Channel gap.

Run the [scorer](../tools/ridebook/score_cloud.py) on a copy of the SD folder and a continuous recording.
Repeat `--ride` for separate boots and `--phone` for separate files.
Use `--exclude-utc START END` for each walk or transfer. Supply ISO times with UTC offsets.
For a record count alone, omit `--phone` and `--pairs`.

```sh
umask 077
sogotf --cpu shared --threads 1 --approx-execution-time 30 -- \
  env PATH=/usr/lib/ccache/bin:$PATH python3 tools/ridebook/score_cloud.py \
    --ride /private/FIELDLOG/C3668AAD --phone /private/train.jsonl.gz \
    --pairs /private/comparison.jsonl
```

The scorer checks the CRC, order, count and mass of each group.
Each snapshot gets the nearest phone observation within 750 ms. Each target supplies one comparison.
The scorer excludes phone positions shared with the badge, including delayed cache transfers and raw signal windows.
The phone reference can still share reception errors with earlier inputs.
Check the time offsets: 500 ms at 300 km/h corresponds to 42 m.
The [energy score](#score-the-position-distribution) uses the reported phone radius divided by 1.5096 as the per-axis error.
Use the private pairs file for branch weights, target times, marker errors and score components.
Compare complete and partial forecasts separately. A partial law gives probabilities conditional on the retained routes.
Count missing markers and unpaired forecasts separately.

**Calibration.** Read `coverage_pct` with the mean energy score for each source and age of the last fix.
The scorer groups forecasts with `local_leads=true` separately. In this case the marker follows a local railway for a dated train.
For example, the 90% disk should contain approximately 90% of the withheld phone observations.
A lower percentage indicates overconfidence at this level. Check the 50%, 80% and 95% disks too.

Each pair has a `radial_rank`. Centre a disk on the predicted marker. Set its radius to the distance to the phone observation.
The rank is the predicted probability of a phone report inside this disk.
The calculation uses all weighted rail points and the same receiver error as the energy score.
A rank of 0.83 puts the observation inside the 90% disk and outside the 80% disk.
This test measures distance from the marker. Two tracks at the same distance can give the same rank.
Use the energy score to check the full spatial distribution. See the [night train replay](rail-model-audit.md#night-train-replay-17-december).

**Format.** Type 24 uses `sigma_m=1` for standard forecasts.
Layout 2 (`sigma_m=2`) adds a [local railway](rail-model-audit.md#follow-a-diversion-on-the-same-train) for the same service.
Layout 3 (`sigma_m=3`, `line=-1`) records 144 weighted points from **Between trains**.
The [quadrature](../firmware/atlas_pro/src/connection_cloud.h) preserves the two marginal variances and total mass.
Add `--connections` to the `score_cloud.py` command to score these intervals separately.
The default command scores automatic and pinned intervals. Earlier connection records contain only the marker.

Layouts 4 and 5 add an area hypothesis to automatic matching. Branch 255 holds its map positions.
The area uses 144, 36 or 16 points according to the space left after the rail branches.
Each grid keeps both marginal variances and its share of total probability.
The scorer reports this share as `area_mass`. A value above 0.5 selects the area marker.
Layout 5 also has local rail branch `line`. This train can be absent from the timetable.
The scorer sets `unlisted` and leaves its service key empty.
A manual selection uses layouts 1 or 2.

Layouts 6, 7 and 8 store the same laws as layouts 3, 4 and 5.
Each grid entry stores one east coordinate, one north coordinate and their common marginal weight.
The grid entries follow the rails. Multiply each east weight by each north weight. Divide by the total area mass.
This gives the weight of each point in the full grid. A 144-point walk uses four rows including its header.
The smaller record leaves room for receiver observations in the SD queue.

The time is `utc*1000 + receiver_tod_ms` in UTC milliseconds.
A zero UTC means the clock needs an anchor. The tick remains available.
Flags 1, 2, 4 and 8 identify manual selection, partial support, visible marker and schedule-only motion.
Flags 16, 32, 64 and 128 identify receiver power, Endurance, platform and projection failure.
The fields `x_m`, `y_m`, `age_ms`, `predicted_dmps` and `delay_s` describe the estimate.
In type 24, divide `spread_m` by 65,534 to get `omitted_rail_mass`. A value of 65,535 means unknown.
This fraction measures known loss at graph limits and at the branch budget. A partial timetable can cause other losses.
The recorded points describe the retained paths within each alignment.
The fields `measured_dmps` and `scheduled_dmps` count radio and terrain reports.
For rail and automatic forecasts, `line` counts resident timed branches. Zero identifies the graph or area alone.
`course_deg` gives the marker branch on timed routes and in layouts 4, 5, 7 and 8.
In layout 2, branch number `line` groups the local tracks under the first service key.
The scorer marks this branch with `local_rail`. Sum the masses with the same key for the train probability.
Read the first two packed run keys and service days from (`station`, `date`) and (`chain`, `prior`).
Bits 26 and above of a run key identify the timetable file. The low 26 bits identify the run.
`run` counts stored entries and `systems` counts following rows.

Type 25 uses the same boot, tick, UTC second and view, and a zero-based fragment index in `sigma_m`.
`systems` repeats the row count. With `flags=1`, `listed` counts points in this row.
Bytes 16–63 hold four little-endian binary32 triples (east, north, mass). Bytes 64–67 give their branch numbers.
For a stored cloud with more than two clocks, the last type 25 row uses `flags=2`.
`listed` counts extra keys. Each key uses a 32-bit run and a 32-bit day in little-endian order, starting at byte 16.
The row count includes this extension. The point count covers only positions.

## Check graph motion during a receiver gap

Use [score_corridor.py](../tools/ridebook/score_corridor.py) with an SD edition and a continuous Sidecar recording.
Select one or more train intervals with `--train-utc`. Keep walks and transfers outside these intervals.

```sh
sogotf --cpu shared --threads 1 --approx-execution-time 30 -- \
  env PATH=/usr/lib/ccache/bin:$PATH python3 tools/ridebook/score_corridor.py /private/card \
  --phone /private/train.jsonl.gz --train-utc 2026-12-13T15:04:00Z 2026-12-13T19:07:00Z
```

Each gap starts with a single phone position, speed and bearing. The graph receives only this measurement.
The test keeps observations at 30, 120, 300 and 600 seconds for scoring. It accepts a time difference up to 750 ms.
The next gap starts after the last possible target time. The test uses the actual time between measurements.
The two models use the same local track file. The trial can load additional track windows before scoring.
This measures graph forecasts after the reads finish. The live badge can still have a read pending.

- `cursor` uses the original time limit and stops at switches. `fan` uses the [branch model](rail-model-audit.md#where-the-train-runs-out-of-track).
- `counts` shows the state of both forecasts in that order. Compare energy and coverage within each pair of states.
- `mean_pages` counts 4 KiB page requests per forecast. It includes the initial load.
- Use the separate dated replay to check the contribution of the next call and timetable speed.

## Check a forecast against the phone

Use [phone_forecast.py](../tools/ridebook/phone_forecast.py) for rides recorded with the flash map.
For a European SD card ride, use the [frozen score](#score-a-frozen-european-forecast), the [receiver comparison](../android/rail-sidecar/README.md#read-the-files) and the [live score](#score-the-position-distribution).

Make a private JSON file with one entry per recording. Give each boot once.
Use the seven original [energy replay files](../tools/ridebook/replay_flight.py) in each assets directory.
The tool checks the boot fingerprint and the firmware contents before each replay.

```json
[
  {"capture":"/private/a.ride","firmware":"/private/build/firmware.bin","assets":"/private/build/assets"}
]
```

This example removes the Milan walk. It starts the score after the delayed departure from Pavia.

```sh
umask 077
sogotf --cpu shared --threads 1 --approx-execution-time 75 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH
  python3 tools/ridebook/phone_forecast.py /private/train-manifest.json \
    --phone /private/train.jsonl.gz \
    --exclude-utc 2026-12-13T12:15:00Z 2026-12-13T14:22:00Z \
    --score-utc 2026-12-13T15:04:00Z 2026-12-13T19:07:00Z
'
```

- Repeat `--phone` for more recordings. The reader checks the length and CRC of each gzip block.
- Repeat `--exclude-utc` to remove other intervals. The tool starts a new history at each break.
- Repeat `--score-utc` to compare sections in input order. Each section includes only complete pairs. Earlier evidence stays in the history.
- Use `--pairs /private/pairs.json` for individual results. This file contains private timestamps for all pairs outside the exclusions. Each trial gives the energy score, predictive spread and marker error in metres.

The replay uses the dated service available at the start of each interval. A selection, loss of confirmation, clock step or reset ends the section.
The model receives the earlier observations and the logged signal counts before the target.
It uses the portal map for the signal test. The original badge can also use terrain observations and more frequent receiver reports.
The target stays at the raw phone position, including when it lies off the railway.
Use target fixes outside the intervals that supplied phone measurements to the badge.
The reader excludes shared position times and signal windows from the target set.
Use the reported 68% radius divided by 1.5096 as the horizontal error per axis. The energy score includes this error in both terms.

Compare the groups separately:

- **gap:** Start from the badge. The log has zero further position samples before the target.
- **masked:** Start from the badge and hide the later position samples. If the last measurement fails the rail check, keep the age of the previous valid measurement. The field `earlier_anchor` counts these cases in both badge groups.
- **phone:** Supply earlier phone positions and speeds at intervals of at least 2.5 seconds. Hide the phone until the target. This checks motion after a good fix, including on sections where the badge had poor reception.
- **single:** Add `--single-phone-fix` to test one observation on the same train. It clears earlier phone history for each forecast. See the [request timing experiment](phone-assist.md#age-the-measurement-on-its-train).
- **receiver:** Compare raw measurements within 100 ms. Use a phone speed uncertainty of at most 1 m/s. The `moving` group requires a phone speed above 5 m/s. The `still` group requires a speed below 0.5 m/s.

At each horizon, the forecast intervals in each group and section have separate interiors.
The tool accepts a target within 750 ms of the requested time. It uses the actual interval for the forecast.
A single incident can affect many forecasts. Check `improved_blocks` against `blocks` for each trial.
Each block groups starts in the same ten minutes of UTC. Reserve another journey for an independent test.

### Return journey on 13 December 2026

This section gives the first comparison. See the [subsequent model audit](rail-model-audit.md#check-the-changes-against-the-13-december-recordings) for the field settings and the results for badge starts.

Ten verified badge boots supplied the service history. The primary check covers 15:04–19:07 UTC.
The train had already accumulated about 30 minutes of delay. At Voghera the live badge showed a delay of 29 min 54 s.
The timetable gives 14:50 UTC for arrival. The phone showed a stationary train at 15:19:53 UTC.

The table shows mean energy scores in map metres. Lower values are better.
Each row uses the same phone starts and targets for all three settings.

| Time after fix | Pairs | Current | Motion trial | Motion and wait trial |
| ---: | ---: | ---: | ---: | ---: |
| 30 s | 200 | 73.0 | 64.8 | 60.6 |
| 2 min | 59 | 458.9 | 433.5 | 417.0 |
| 5 min | 28 | 1,440.7 | 1,377.3 | 1,258.2 |
| 10 min | 14 | 3,748.2 | 3,486.3 | 3,279.9 |
| 20 min | 7 | 5,799.8 | 5,608.2 | 5,608.2 |

The motion trial increases the nominal time to retire a measured speed from 30 to 60 seconds.
It increases the cruise speed uncertainty from 18% to 27% of the expected cruise speed. The pace interval stays at 120 seconds.
The time constant for velocity errors stays at 45 seconds. The line limits and braking curves stay active.

- At 30 seconds the mean marker error changed from 96.4 to 84.6 m. The energy score improved in 17 of 23 blocks.
- Inland, 49 pairs gave scores of 62.9 and 55.5 m. On the coast, 151 pairs gave 76.3 and 67.8 m.
- With `--max-accuracy-m 10`, 114 pairs gave scores of 82.1 and 66.6 m.
- The badge supplied only two real gaps with a target at 30 seconds. Eleven more tests hid later badge fixes.
  These eleven tests gave scores of 68.4 and 58.1 m. At five minutes the two masked tests gave 198.7 and 243.5 m.
- Removing radio evidence improved the two-minute score from 458.9 to 446.9 m. It increased the ten-minute score from 3,748.2 to 3,870.0 m.
  Keep the radio settings for the next comparison.

The wait trial uses the elapsed stop as evidence. Subtract the planned dwell near a call.
For an extra wait of `t` seconds, the trial gives a probability of `((1+t)/(1+t+u))²` for another `u` seconds.
Use the longer of this wait and the existing clearance time on each trajectory.
The continuous trial requires samples at intervals of at most six seconds.
The cluster trial accepts a slow fix within 30 m of the first point after a gap of up to three minutes.
The last column combines the motion and cluster trials.
This trial changes the forecast only. The visit recorder counts measured dwell separately.

At Savona, the 17:13:28 UTC phone start gave a five-minute score of 4,739 m. The cluster trial alone gave 1,620 m.
Close to departure at Finale Ligure, the 17:44:03 start gave 771 m and 1,255 m.
The long stops belong to the same disrupted service. The badge lacked fixes at Savona.
Keep these settings as host trials until a separate ride tests them.

**Receiver error.** Combine 09:30:47–12:15 and 15:04–19:07 UTC for this check.
The 473 pairs came from 14 stretches of reception. The median separation was 12.1 m.
The two reported errors together gave a nominal 95% radius. Only 68.3% of the separations fell inside it.
Among moving pairs three seconds apart, 95.5% of the separation vectors pointed into the same half-plane.
At 30 seconds the fraction was 76.4%. Both receivers contribute to the difference.
Test a persistent position bias separately from the noise of a single fix.

At Voghera, the badge reported 15.5, 15.8 and 25.6 km/h during a stand.
The recorder marked a departure with the first of these times. The phone still showed less than 1 km/h.
The [new departure check](offline-rides.md) also requires displacement consistent with movement.
The tests cover the [flash recorder](../tests/test_field_stops.cpp) and the [SD recorder](../tests/test_station_ride.cpp).
