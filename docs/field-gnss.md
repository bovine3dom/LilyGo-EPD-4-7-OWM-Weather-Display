<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Check GNSS reception on the H752-01

For an offline journey, [check acquisition before the first fix](gnss-acquisition.md). Use the same procedure when the badge clock is unset.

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

Send uppercase `K` for a manual receiver query, then send `?` for the response. A live, recent NMEA stream and an enabled rail are required. The queries have empty payloads: CASIC CFG-NAVX for navigation settings; u-blox MON-VER and MON-RF for identity and RF status. Record the reply count. The antenna reading depends on the receiver and board wiring.

For a tunnel forecast error, send `f` on the motion-fusion build (`f83372e` or later). Each stored `INNOV` row compares an observed railway position with the forecast made before that fix. A negative `ds_m` means the train was behind the marker. A negative `pace_z` means the train was slower than the timetable predicted. See [running speed, delay and surprise](rail-fusion.md#running-speed-delay-and-surprise) for the other fields. Export before a cold boot.

## Check why a receiver has signals but no position

Firmware `5644047` also collects satellite navigation reports when the [ride recorder](offline-flight.md) is active. The badge must be awake with live GPS and space in the log. It identifies the receiver first. On a confirmed CASIC receiver it requests each report once per round. It waits at least 2.5 seconds between requests. In that first version the next round starts after one minute during acquisition, or five minutes with a fix. The [raw recorder](#estimate-a-track-interval-with-fewer-satellites) also adjusts the interval for the size of the preceding transfer. GPS replay and the battery test pause the survey. The requests leave the navigation settings and output rates unchanged.

| `RXNAV part` | What to check |
| --- | --- |
| `orbits` | Receiver uptime, position state and stored satellite orbits (ephemerides). The values cover the whole constellation. A satellite with a stored orbit can be below the horizon. Position state 1 means an external input; 6 and 7 mean a 2D and a 3D solution. |
| `gps`, `glo` | Satellites listed, satellites used, positive signals, signals at or above 25 dB-Hz, valid distance measurements (pseudoranges), and valid distances with an orbit-based prediction on the same satellite. GPS and GLONASS reports have separate measurement times. |
| `hardware` | Optional antenna and radio readback. A rejected request (`nack`) marks the report unavailable. The badge skips that request on later rounds. |

The serial logger saves `RXNAV` rows on the laptop. The badge saves the same counts on battery as ride record type 9. These counts diagnose the GPS receiver. Only the normal position reports enter the map tracker.

Use the [acquisition report](../tools/ridebook/nav_health.py) on an exported ride or on the logging laptop. For the laptop log, wrap the period of interest with Unix timestamps. Both reports give counts and durations; the precise route stays in the source file.

```sh
python3 tools/ridebook/nav_health.py --ride trip.ride
python3 tools/ridebook/nav_health.py --serial-log ~/.local/state/lilygo-serial/serial.log \
  --start "$START_UNIX" --end "$END_UNIX"
```

Look at `four_at_25_without_fix` first. It selects navigation reports taken near a signal sample with at least four reasonably strong signals and GGA quality 0. If the receiver has few valid distances, it is still acquiring measurements. If it has several with orbit data, check the solution state and satellites used. If it reports a 2D or 3D solution, compare it with GGA, RMC and the count of accepted positions. An empty set of replies means that this evidence is missing. A successful reply with a zero count is a measurement.

For a quick check on a metered connection, run `python3 tools/ridebook/recent_receiver.py --minutes 90` on the logging laptop. The tool reads the framed log there and returns a small JSON summary. It reports the time of the last measured fix, the latest receiver state, sampled fix spans and the result of each binary survey request. It uses UTC for the report times. A receiver estimate (GGA quality 6 or RMC mode E) stays separate from a measured fix. The summary omits coordinates. `channel_counts_by_nearby_gga_quality` groups GPS and GLONASS channel reports by the preceding GGA sample (within 5.5 seconds). `two_ranges_with_orbits` counts channel reports with at least two valid ranges and orbit predictions in that constellation. To use the ranges on a railway, obtain their values and measurement times from the raw receiver packets.

`position_states_by_nearby_gga_quality` compares the binary solution with the nearby NMEA report. The outer key is GGA quality. The inner keys are position states. Check for state 6 or 7 under GGA quality 0. `receiver_uptime` shows the receiver and badge clocks together. A drop in receiver uptime between two reports in the same badge boot can indicate a receiver restart. The tool accounts for clock wrap and compares adjacent reports up to 15 minutes apart. On a laptop capture, `unchanged_panel_light_off_no_fix_s` gives the longest observed interval with a steady frame count, the frontlight off and GGA quality 0. A gap over 16 seconds ends the interval.

### Estimate a track interval with fewer satellites

The 20-minute test at the flat gave 17 GPS channel reports. Four had zero satellites with both a valid distance and an orbit-based prediction. Seven had one. **Six had two in the same report.** The log holds the counts. To use a pair for positioning, collect the satellite IDs, the two distance values and the time of measurement.

A known 3D railway path reduces the search to distance along the track. Two GPS distances from the same receiver epoch share a receiver clock error. Subtract the corrected distances and compare their difference with the difference predicted at each plausible track point. Keep the sections of track that fit within the measurement and map uncertainty. Curves, junctions and poor satellite geometry can leave several sections or the entire search area. The last fix, the timetable and observed tunnel passages supply the prior. At the flat the on-train assumption does not apply. See [Siebler and Sand, DLR](https://elib.dlr.de/103201/1/PID4078967_pre.pdf) for the track and clock model.

**Field recorder `d8525d8`.** The badge asks for these [CASIC messages](https://wiki.wirenboard.com/wiki/images/5/53/AT6558-protocol-en.pdf). Each request asks for one output. Each successful data transfer retains the original payload in the private [offline log](offline-flight.md#read-the-satellite-packets). A timeout, a rejected request and an unknown layout have separate results.

| Source | Evidence for a later replay |
| --- | --- |
| NAV-STATUS, GPSINFO, GLNINFO | Receiver uptime, orbit flags, per-satellite identity, signal, tracking flags, elevation, azimuth and range residual. A residual has a different meaning from a measured distance. |
| NAV-CLOCK, NAV-PV, NAV-SOL | Receiver clock information, estimated position, source, error variances, solution time and number used. Position state 1 uses an external input. State 3 holds an earlier position. State 2 is a rough estimate. Keep the source when you use a position. |
| RXM-MEASX | Receiver week and time of week, leap second status, clock reset flag, satellite and constellation IDs, distance, Doppler, carrier phase, signal and tracking flags. The receiver can report invalid measurements in the same packet as valid ones. |
| RXM-SVPOS before and after MEASX | Satellite coordinates, satellite clock correction and drift, ionospheric and tropospheric corrections. The badge sends the next request as soon as the preceding data and acknowledgement arrive. The three reports can have different epochs. |
| MSG-GPSEPH, MSG-GLNEPH | Where the receiver rejects satellite geometry but accepts the range request, ask for the broadcast orbit data. Check satellite ID, reference time and validity before using an orbit. |
| Ride records | The log keeps the current train, section, service date, delay, estimate spread and age of the last fix at the start of the round. During the range bracket the recorder also saves each accepted NMEA position epoch. The receiver and timetable have separate records. |

The reader accepts a full 32-satellite frame: 1,040 bytes of measurements or 1,552 bytes of geometry. Each completed round waits at least a minute. It adds a longer pause for large transfers to limit raw data to about 900 slots per hour. The last 12,000 slots remain available for ordinary ride records. The badge stays on its usual map and timetable model during collection.

For a replay, match GPS satellite IDs and receiver epochs. The [reader](../tools/ridebook/raw_gnss.py) marks exact satellite positions and short interpolated brackets separately. It checks the receiver clock reset flag, bracket length, motion and satellite clock continuity. It keeps older, unpaired and rejected data in the diagnostic output. First test on a ride with full fixes. Hide each reference fix, use two ranges and compare the plausible track intervals with the hidden fix and with the timetable alone. Good geometry can narrow several track hypotheses to one. Similar range changes on different branches can leave all of them plausible.

### H752 raw-distance wire test, 11 December 2026

The receiver identified its software as **URANUS5 V5.3.0.0**. The [LilyGO board description](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO) lists the L76K and MIA-M10Q variants. The badge uses CASIC. The original tests started at 9,600 bit/s.
The Europe application now selects [115,200 bit/s](opentrailpaper.md#sleep-during-acquisition) on the identified receiver.
The receiver can keep this setting through a badge reset.
Check `RXLINK valid` before a RAM probe that assumes 9,600 bit/s.
Use the diagnostic image and confirm the starting rate before repeating those tests.

The [Quectel L76K manual](https://files.waveshare.com/upload/d/dd/Quectel_L76K_GNSS_Protocol_Specification_V1.1.pdf), §3.2.2.2, specifies rate `0xffff` for one output. Its example lists a `03/11` **rate table entry**. The [CASIC family manual](https://wiki.wirenboard.com/wiki/images/5/53/AT6558-protocol-en.pdf), §§2.9.1–2.9.2, describes the separate measurement and satellite-position payloads. An [independent L76K test](https://github.com/badriram/l76k-at6558-agnss/blob/main/results/2026-10-17-heltec-l76k.md#earlier-and-what-did-not-work) found acknowledgements without data for 42 *orbit* polls. The table, the acknowledgement and the requested data are three distinct messages.

| Test on this badge | Observation |
| --- | --- |
| Field recorder, 90 minutes | All 55 measurement requests timed out with an acknowledgement. All 55 navigation-solution requests returned data. For **15** of the measurement timeouts, measured fixes bracketed the full five-second request window. |
| Independent UART capture, normal output | 34,807 receiver bytes. Two GPS channel control replies. One reported two valid distances with orbit information, during acquisition. The receiver listed `03/10` and `03/11` in its rate table, rejected direct polls, and acknowledged both one-shot requests. The wire held zero raw-distance and zero satellite-position frames. |
| Independent UART capture, more bandwidth | The probe temporarily paused GSV. It enabled each raw output at rate 1 in turn. The receiver read back rate 1 for each target. The positive control returned three periodic GPS channel reports in three seconds. The wire held zero frames of either raw type. UART overflows, framing errors, binary checksum errors and buffer drops were all zero. All 65 GGA reports in this run had quality 0. |
| Recovery | The probe verified all 38 original output rates. GSV resumed. The laptop restarted the original field application and its serial logger. The experiment wrote zero bytes to device flash. |

The two orbit-backed channels in the first wire capture had **pseudorange residuals of −83.07 m and 0.00 m**. The receiver reported zero satellites used in its fix. The residual is a difference relative to a receiver model. To test its value for rail positioning, first establish the reference position, clock and epoch that the receiver used. Check for a held residual during loss of fix. The raw capture keeps both fields separate.

**Positioning implication:** the channel flags show that the receiver can measure a distance internally. Two-satellite rail positioning needs the numeric pseudoranges for the same epoch. Keep the existing tracker in use until a capture contains those values. Use `recent_receiver.py --minutes 90 --end 1797026453.783` on the logging laptop to repeat the field count. `range_timeouts.bracketed_by_measured_fix` requires a measured RF sample on each side and checks the intervening quality transitions. The [outdoor test](#field-test-triggered-by-a-measured-fix) repeated the quiet periodic check with a sustained measured fix. A useful vendor question is whether L76K URANUS5 V5.3.0.0 exports `RXM-MEASX` and `RXM-SVPOS`, and under what fix and port conditions.

The [RAM probe](../tools/gnss_wire/range_probe.c) listens directly to pins 43/44. It uses Espressif's [RAM image loader](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/advanced-commands.html#load-a-binary-to-ram-load-ram). To repeat, build on the VM with `sogotf --cpu shared --threads 1 --approx-execution-time 4 -- sh tools/gnss_wire/build.sh "$OUT" read-only`. Select `quiet` for the separate temporary-rate test. With the awake H752 on USB, run `python3 tools/gnss_wire/stage.py --run-ram "$OUT/probe.bin"`. This interrupts the map for about a minute. The detached worker holds the USB lock through recovery. Its private UART capture and `summary.json` stay under the laptop operation directory. `tests/test_gnss_wire.py` checks late packets, valid and invalid distances, rate readback and partial captures.

### Field test triggered by a measured fix

The `h752_gnss` image runs the map and the [receiver experiment](../firmware/atlas_pro/src/receiver_lab.h) together. The laptop installed the field build `03bee04` at 23:02 UTC on 11 December. Its flash worker checked the saved application and verified the new write. The transfer used a 130,529-byte patch. The follow-up field build `ae4765c` adds battery operation and a saved result. Its patch was 114,520 bytes. The laptop verified the write at 23:18 UTC and resumed the serial logger. The badge started its live map, armed the experiment and wrote the first solution, clock and GPS channel packets to the ride log. The battery gauge read 100%. All eleven embedded data sets match the previous application. The card, terrain partition and ride log stayed in place.

1. Leave the badge awake in live GPS mode. USB power enables the rate test. Build `ae4765c` also enables it on battery at 35% or more and at least 3.60 V, with a healthy supply and space in the armed ride log. The trigger uses five consecutive epochs with a measured position in GGA, at least three satellites used, and a dated active RMC for the same second. The badge can acquire a fix on the map or in the menu.
2. The badge requests one measurement frame. It reads all 38 message rates, records their signature and pauses the GSV list. It requests a periodic GPS channel report as a positive control. It then enables the measurement and satellite-position outputs in separate windows. In each window it reads back the rates and counts measured fixes, raw packets and UART errors. GGA and RMC continue throughout the experiment.
3. Find `event=fixed-test-restored` for a completed test with measured fixes and verified settings. `partial-test-restored` means that signal or a control check interrupted the test. The badge can try the rate change up to three times per boot. A saved recovery marker lets the diagnostic restore the four changed rates after a restart. It checks the signature of the complete table before it clears the marker. The receiver settings stay volatile. Build `ae4765c` saves the test outcome, control and measurement counts, and the number of measured fixes in each window to NVS. On the next boot or serial command `Q`, read `RXLABSAVE`. A count such as `7/7` means that all seven GGA reports in that window contained measured positions.
4. Between tests, the badge requests the Earth-centred solution, the receiver clock and a channel report together. It alternates GPS and GLONASS. `RXPAIR same_tick=1` means all three reports carry the same **receiver** time. The badge records packet bytes in the armed ride log while space permits. The USB logger also records the packets. These bytes can contain a precise location. Keep both logs private.

The first six matching GPS reports covered **23:02:35–23:07:39 UTC**. The receiver reported a held position (state 3), zero satellites used in its fix and three GPS channels with valid-measurement and orbit flags. All five comparisons of GPS residual differences at the same held reference stayed within 0.1 m. The first two reports repeated the same residuals: 0.0, −17.8 and +3.5 m, rounded to one decimal place. This sample supports treating these residuals as stale during acquisition. It gives no independent range fix. A subsequent signal sample had three positive signals, with the strongest at 20 dB-Hz. The periodic raw test was still armed.

Run the [field report](../tools/gnss_wire/field_lab_report.py) on the logging laptop. `--start UNIX_SECONDS` selects a boot or field interval. The summary gives validated packet counts, matched receiver times, solution states, and the number of comparable and changing residual pairs. Only `flagged_numeric_pseudoranges` counts numeric distances with the tracking-valid flag from `RXM-MEASX`. Compare a new range-derived position with an independent full fix before using it on the map.

**Serial speed check, 23:14 UTC.** A separate 1,872-byte RAM image ran during acquisition. It read both port settings, changed the connected port from 9,600 to 38,400 bit/s and verified the change. GPS channel and navigation-solution requests returned data at the higher rate. Each of the two measurement requests and two geometry requests returned an acknowledgement only. Each request window contained four valid GGA sentences, all with quality 0. Across the run there were zero binary and NMEA checksum errors and zero FIFO overflows. The UART counted 337 framing errors across the whole run, which included the two deliberate baud transitions. The probe verified the original settings of **both** ports afterwards. The laptop restarted the map and its logger. Higher UART capacity alone produced no raw distances during this acquisition sample. For a repeat, build the RAM probe with `fast`. Its laptop worker requires a recent steady acquisition sample and gives priority to the field fix test.

**Outdoor field result, 11 December.** The rider took the map outside on battery. The badge saved four periodic GPS channel replies. GGA supplied measured positions for 3/3 reports in the control window, 7/7 in the raw measurement window and 7/7 in the satellite-position window. The receiver sent zero raw measurement frames and zero satellite-position frames. The badge verified all 38 original rates on restoration. After reconnection, GGA reported an autonomous fix using five satellites and the binary solution reported 3D positioning. The fixed-signal test is complete. These observations identify a limit of the tested L76K outputs; normal navigation works.

For an offline field day, use the normal map with live GPS. On battery, the badge requests a solution, clock and channel report about every 65 seconds. GPS and GLONASS take turns. A successful rate test ends rate changes for that boot. Background sampling continues. BOOT sleep pauses sampling. At the evening readback the recorder had 6,285 of 52,377 slots in use and the last record passed its CRC check. The packet recorder reserves the final 12,000 slots for ordinary ride events. For an internal flash export that starts at this readback, run `python3 tools/gnss_wire/field_lab_report.py --ride trip.ride --from-slot 6285`. This reads the badge’s CRC-checked fragments and compares messages at matching receiver times. It prints counts and keeps coordinates in the private file. The next field build (`4667f93`) saves the same measurements on the [inserted SD card](offline-flight.md#record-to-the-sd-card). For a `.ride` collected from a new card session, omit `--from-slot`.

The [Quectel L76 series raw measurement note](https://quectel.com/content/uploads/2024/02/Quectel_L76_SeriesL96_GNSS_Raw_Measurements_Application_Note_V1.0.pdf), §1, lists L76, L76-L, L76-LB and L96. Its `PMTKCHL` procedure applies to those modules. For this **L76K**, use the CASIC protocol references above.

### Test the legacy MEAS output

The **saved 38-row rate table from this badge** contains `07/00 = 0`, `03/10 = 0` and `03/11 = 0`. It omits `03/00`. The previous raw tests requested the two class 03 entries. The [CASIC V3.6 manual](https://espruino.microcosm.app/api/v1/files/3dcd1db27e64a05dc8846cc028e2cae231edc015.pdf), §2.12.1, printed pages 60–61, specifies a separate class 07 output. The table shows a configuration entry. A capture must establish whether the L76K supplies the measurements.

The [RAM probe](../tools/gnss_wire/range_probe.c) has a `legacy` mode. It takes about a minute and restarts the badge. Schedule it outside the stationary measurement interval. Keep the USB supply connected through recovery. Use the same build and staging commands as the RAM probe above with `legacy` as the build mode. The test uses volatile receiver settings.

1. The probe checks the port and selects 38,400 bit/s. A frame has 1,040 payload bytes and 10 framing bytes. At 9,600 bit/s one frame takes about 1.09 seconds.
2. The probe checks the 38 rates and the idle state. It requests a GPS channel report, two single MEAS outputs and a direct MEAS poll. It then requests one MEAS output every four epochs for ten seconds and reads back the rates.
3. The probe turns the periodic MEAS output off and checks the rates. It can retry this step. It requests a navigation solution and restores the original baud rate. Check `fast_verified`, `legacy_ready`, `periodic_verified`, `rates_restored` and `port_restored`. Check the control replies, checksums and drop counts.
4. Inspect `legacy_meas` in the [capture report](../tools/gnss_wire/capture.py). The report counts frame sizes and validity codes separately. The decoder reads a time of week, a week number, three availability counts and 32 channel records. Each record includes pseudorange, range rate and a carrier phase difference. Validity 3 means code lock, 5 means synchronised code lock and values above 8 indicate usable measurements. The candidate GPS pair counter requires two distinct GPS IDs with plausible numeric ranges in one frame. It counts each week and time of week once. Check time and orbit data independently before use.
5. The raw bytes stay in the private laptop capture. Compare the output before a fix, during a fix and after loss of lock. Use the GGA reports in each phase to establish the conditions actually observed.

**Badge result, 12 December 2026, 22:25:54 UTC.** All 56 GGA reports in `range-20261212T222554Z` had quality 1. The GPS channel control listed ten satellites and used seven. Both single MEAS requests received acknowledgements. The direct poll received a negative acknowledgement. The periodic test read back rate 4 for `07/00` and covered ten measured GGA fixes. The navigation solution control returned data. The capture contained **zero MEAS frames**.

The capture held 46,485 bytes. The UART reported 398 framing errors across the full test, including the two baud changes. The overrun, buffer drop and checksum error counts were zero. A separate check accounted for all 30,335 bytes from the fast port readback to the start of baud restoration. Each byte belonged to a valid NMEA sentence or CASIC frame. Both port configurations and all 38 rates matched their original values after restoration.

On restart, the normal app repeated the class 03 test. It reported measured positions for 4/4 control, 7/7 range and 7/7 geometry reports. It received zero range or geometry frames and verified restoration. The class 07 result applies to sustained reception with a fix on this receiver.

### Check full-rate output at 115,200 bit/s

The [L76K manual](https://files.waveshare.com/upload/d/dd/Quectel_L76K_GNSS_Protocol_Specification_V1.1.pdf), §§2.3.1 and 3.2.2, gives the baud selector, protocol bits and message rates. The port check requires binary and text input and output (bits 0, 1, 4 and 5). On this badge the active UART changed speed with the command. The other UART already used 115,200 bit/s and had a different mask.

The [full RAM test](../tools/gnss_wire/range_probe.c) needs a stable USB connection for about three minutes. Use the `full` build mode and a receiver with a fix. The probe asks for the version with `$PQVERNO,R*3F`. It reads both ports and all 38 initial rates. It requests each measurement type once, then every epoch for 60 seconds. It checks the original idle rates between the two streams. It checks both ports and all rates again after restoration. The commands change volatile settings.

The RAM buffer holds 152 KiB before decoding. At 124 KiB the probe ends the measurement window early and uses the reserve to check restoration. The [capture report](../tools/gnss_wire/capture.py) gives the elapsed time for an early end in `cut_ms`. Zero means the full duration. Offsets in the capture mark command boundaries. The receiver supplies the navigation epochs. Compare `candidate_lengths` with `valid_lengths` before checking measurement validity. Check `fast_unclassified`, FIFO overflow, framing errors and dropped bytes for the steady fast interval. Use separate counts for the baud transitions. The [parser tests](../tests/test_gnss_wire.py) include a 1,040-byte payload for each measurement type and a 4,096-byte unknown payload.

#### Full-rate result, 13 December 2026

The laptop kept the private UART capture in `~/.local/state/lilygo-flash/incoming/range-20261213T075316Z/private.wire`. Use `python3 tools/gnss_wire/capture.py PATH` on that computer. Keep the report private. The 2,608-byte RAM probe came from `65fc326`. The travel app stayed in flash.

The owner identified the module as a Quectel L76K. The earlier version response was `$GPTXT,01,01,02,SW=URANUS5,V5.3.0.0*1D`. The new `PQVERNO` query gave zero version replies. The exact chip revision and build date remain unknown. [Quectel support](https://forums.quectel.com/t/firmware-protocol-version-for-the-l76k/40194) describes the L76K as a ROM device with fixed firmware.

| Output | One request | Periodic readback | GGA fixes in 60 s | Measurement frames |
| --- | --- | --- | ---: | ---: |
| MEAS `07/00` | ACK | 1 each epoch, `03/10` off | 60/60 | 0 |
| RXM-MEASX `03/10` | ACK | 1 each epoch, `07/00` off | 60/60 | 0 |

Earlier one-shot tests also received acknowledgements. The direct message polls already had negative acknowledgements. This test kept GSV active. The GPS channel control returned 12 satellites, eight used. The navigation solution control returned 72 payload bytes. UART0 changed from 9,600 to 115,200 bit/s with mask `ff`. UART1 kept 115,200 bit/s and mask `07`. Both ports and all 38 message rates matched the originals after the test. The idle rates also matched between windows.

These two complete CASIC frames from the capture show the rate readbacks. Each has a four-byte configuration payload. The first pair in the payload gives the target class and ID. The next pair gives the rate.

```text
ba ce 04 00 06 01 07 00 01 00 0b 00 07 01
ba ce 04 00 06 01 03 10 01 00 07 10 07 01
```

All 166 GGA reports in 141,388 bytes had quality 1. The raw byte search found 257 CASIC sync pairs. All 257 frames passed checksums. The 2,420 complete NMEA sentences also passed checksums. The steady fast interval contained 124,685 bytes. Each belonged to a valid sentence or frame. FIFO overflows, framing errors and dropped bytes in that interval all totalled zero. The full capture counted 33 framing errors outside that interval, which includes the speed changes.

The receiver emitted zero candidate headers for either measurement type. This places the failure before length checks, layout decoding and channel validity tests. The main explanation is a ROM feature limit on these interfaces. Continue to use the available [satellite evidence](sky-forecast.md) for rail positioning.

**Question for Quectel:**

> Does the L76K with software URANUS5 V5.3.0.0 support CASIC MEAS (07/00), RXM-MEASX (03/10) or another output for satellite pseudoranges and Doppler? On UART0 at 115,200 bit/s with mask 0xff, both one-shot commands received ACKs. Separate 60-second runs read back rate 1 and maintained a position fix every second. GPS channel and navigation solution reports arrived. The raw capture contained zero 07/00 and 03/10 headers. Does the receiver need another enable setting? After signal and time synchronisation, can it output measurements with fewer satellites than it needs for a position fix?

### Check the alternative ID in the CASIC summary

The [OpenTrailPaper copy of the CASIC summary](https://github.com/RaemondBW/OpenTrailPaper/blob/main/investigations/ref/casic-protocol-spec.txt#L1431)
gives `03/00` for RXM-MEASX. [Section 2.9.1](https://github.com/RaemondBW/OpenTrailPaper/blob/main/investigations/ref/casic-protocol-spec.txt#L2094)
gives `03/10` in the heading and in the packet definition. The 38 rates on this badge include `03/10` and omit `03/00`.
A byte scan of all five RAM captures from 11–13 December found zero candidate headers for either ID.
The probes requested `03/10`. The scan for `03/00` covered unsolicited output only.

The [independent L76K bench report](https://github.com/RaemondBW/OpenTrailPaper/issues/73#issuecomment-5637972377)
found a periodic NAV-STATUS stream after a rejected direct poll. It also found `LT=0` with 14 stored GPS ephemerides.
The badge survey also received at least 156 valid 80-byte NAV-STATUS replies at distinct receiver ticks.
Use the individual NAV-STATUS flags to check retention. The badge orbit cache for phone measurements is separate.

For one controlled check, put the **badge** under clear sky with USB power. Finish phone orbit tests first.
The RAM probe restarts the badge and clears its phone orbit cache. Allow two minutes.
The laptop checks for recent local GGA and RMC fixes with at least four satellites in use before it interrupts the map.

```sh
OUT="$HOME/.cache/lily-field-atlas/gps-acquisition/alias-check/alias"
sogotf --cpu shared --threads 1 --approx-execution-time 3 -- sh tools/gnss_wire/build.sh "$OUT" alias
# After the build succeeds:
python3 tools/gnss_wire/stage.py --run-ram "$OUT/probe.bin"
```

The `alias` probe records UART bytes at 115,200 bit/s during the measurement windows.
It polls `01/00`, then enables it each epoch. Two checksum-valid 80-byte reports at distinct receiver ticks permit the next test.
After a check of the idle table, it polls `03/00`, requests one output, then requests one each epoch for 20 seconds.
It sends the rate-zero command twice because the table can omit the ID. It checks all listed rates and both ports on exit.
The probe uses volatile settings.

Check `status_verified`, `between_verified`, `gga_by_phase`, the UART error counts and both restoration checks.
A null `alias_rate` means the table omitted the ID. Check `phases` for acknowledgements and `candidate_lengths` for data.
Check that `late_frames` is zero after both disable commands.
The report keeps `alias_candidates` separate from `ranges`. It applies the MEASX length and tracking flag checks to each candidate.
Keep the original capture for inspection. Confirm the layout, epoch and distances against the independent fix before use.

### Outdoor result, 14 December 2026

The RAM capture at 18:18:59 UTC used UART0 at 115,200 bit/s with mask `ff`.
All 71 GGA reports had quality 1. The GPS channel control reported 11 satellites and three in use.
The receiver also supplied the 72-byte navigation solution.

| Request | Receiver response |
| --- | --- |
| Direct NAV-STATUS (`01/00`) | Negative acknowledgement |
| NAV-STATUS each epoch | Seven valid 80-byte payloads at seven distinct ticks |
| Direct `03/00` | Negative acknowledgement |
| One `03/00` through CFG-MSG | Negative acknowledgement |
| `03/00` each epoch through CFG-MSG | Negative acknowledgement. All 20 GGA reports during the window had a fix. |

All 38 rates matched the initial table between the two tests and after the last test.
The table omitted `03/00` throughout. Both ports returned to their original settings.
The map resumed with a local 3D fix. The phone orbit cache starts empty after this reset.

The raw scan found 267 CASIC frames and 1,077 NMEA sentences with valid checksums.
It found zero `03/00` headers in 64,017 UART bytes.
Each of the 48,170 bytes in the steady fast interval belonged to a valid frame or sentence.
Overflows, framing errors and dropped bytes each totalled zero in that interval.
The receiver UART counted 39 framing errors outside that interval, which includes the speed changes.

This firmware rejects the summary ID. It accepts the documented `03/10` and `07/00` rates but supplies zero measurement frames.
Use the [phone raw measurements](phone-assist.md) for range differences.
Repeat the receiver test if a different firmware or a new enable command becomes available.

### Test the satellite residuals

Use `python3 tools/ridebook/ride_brief.py trip.ride --channels` from the project root. This report separates numeric distances, channel status and residuals. The [CASIC family manual](https://wiki.wirenboard.com/wiki/images/5/53/AT6558-protocol-en.pdf), §§2.7.7 and 2.9.1, identifies these fields. A set measurement flag describes the internal receiver state. The channel report supplies a residual in metres. The separate `RXM-MEASX` packet can supply the actual pseudorange.

The [comparison](../tools/ridebook/channel_residuals.py) pairs each channel list with a solution at the same receiver tick. It selects distinct satellites with a signal, a measurement flag and orbit data. It subtracts the two residuals in satellite ID order. A common receiver clock term cancels. It compares each pair with its previous observation within 900 seconds, with the same held position to 5 cm. A new measured solution, a clock step or a break in the log ends the comparison.

The 8,901-slot recording collected on 12 December gave **107 GPS pair comparisons** with a held position. All 107 differences stayed exactly the same. In 73 comparisons the previous difference exceeded 0.1 m in magnitude. In 102 comparisons at least one signal level changed. Pairs can share observations. In the input-position state all 48 eligible GPS residuals were zero. In the 3D state all 25 were nonzero. These results support a frozen diagnostic during acquisition. Keep the residuals out of the position update. The [Engelberg replay](gnss-acquisition.md#engelberg-field-check-12-december-2026) tests how useful fresh numeric ranges could be.

The [stationary test on 13 December](offline-flight.md#stationary-results-13-december-2026) added 200 GPS and 197 GLONASS channel reports across the three intervals. All matched 3D solutions. The decoder found zero numeric GPS ranges. In the first four hours the GPS reports contained 715 channels with measurement and orbit flags. The receiver used 704 of these. Eleven channels reported zero residuals. Use the channel reports to check acquisition and the signal environment.

## Compare the same trip

For a second receiver, put an Android phone beside the badge. Use [Rail Sidecar](../android/rail-sidecar/README.md) to record raw satellite timing and GPS fixes with the screen locked. The offline reader compares both streams with the badge log.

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

The detector needs strong reception for ten seconds, weak reception for 15 seconds, and strong reception again for ten seconds. A good signal baseline can occur while the receiver is acquiring a position. The last report on one side and the first on the other give a time range for each transition. Use the badge millisecond counter for elapsed time. The laptop supplies UTC. During the field test it delivered two consecutive five-second reports six milliseconds apart. A real gap of more than 12 seconds on the badge, a sleep, a reset or a large clock change starts a new baseline.

**Observed on IR26 2319, 11 December.** The estimated summit tunnel interval on the published run was **12:51:12–13:00:44 CET** (9 min 32 s). The signal fell between 12:51:50 and 12:52:00. It returned between 13:01:31 and 13:01:41. The observed loss lasted **9 min 31 s to 9 min 51 s**. An earlier loss lasted 70–85 s and had no corresponding pair of portals within a minute of the timetable estimate. The replay found both losses from the receiver reports before comparison with the named train.

With a 60-second guard at each portal, 90 reports from the expected tunnel interval still listed 16–18 satellites. Five had zero positive signal readings; 87 had two or fewer; zero had a measured fix. Of 197 reports from predicted surface track in the capture through 13:24, 41 also had two or fewer signals. Use the pattern of entry and recovery to compare routes. Keep GPS fixes and measured stops separate.

### Compare trains without supplying a train number

The [offline ranker](../tools/ridebook/shadow_match.py) starts with a measured position and UTC time from before the fades. Supply a measured bearing if available. Each dated train near that position gets its own estimated delay at the fix. Keep that delay fixed during comparison. The field reader uses all eligible trains in the field timetable sections. A regional reader can supply dated paths from any country in UTC.

```sh
python3 tools/ridebook/shadow_match.py capture.jsonl --boot "$BOOT" \
  --fix "$LONGITUDE" "$LATITUDE" --at "$FIX_TIME_WITH_OFFSET"
# For a different regional timetable and rail graph:
python3 tools/ridebook/shadow_match.py capture.jsonl --boot "$BOOT" --paths dated-paths.json
```

The regional file has `format: "rail-shadows-1"`, `fix_utc` and `candidates`. Give each candidate a distinct run/date/path `id`, a `label`, a `line`, and its independently measured `measured_delay_s`. Supply `portal_pairs_utc` (scheduled entry and exit) and `known_utc` (mapped time intervals) in increasing UTC seconds before application of the delay. Include candidates with missing paths and give them empty coverage. The British test includes an example writer.

Compare entry time, exit time and elapsed time with one mapped tunnel per observed pair, in travel order. Allow for the published dwell at a station inside a tunnel. A weak preference needs at least two matching pairs, a majority of the observed pairs, and one more match than the next candidate. Each candidate must have mapped track across all observations. Keep both services when two trains have the same timing. This host replay leaves the badge unchanged. The firmware implementation below uses a qualifying vote to adjust its best guess.

**Tests outside Switzerland.** The [replay results and input hashes](../examples/field-atlas/europe/tunnel-service-replay.json) use real timetables and rail geometry with simulated receiver observations:

| Independent starting observation | Result |
| --- | --- |
| After Savona, direction known | Five fades favour IC 633 out of two candidates. With direction unknown, one of four candidates has incomplete geometry: keep all four. |
| After Nice-Ville, direction known | Three fades favour C13 881207 out of four candidates. After Nice Riquier, three services explain the same two fades. Keep the candidates. |
| Departure from Sheffield, time known | The [British test](../tests/check_shadow_uk.py) checks Totley and Cowburn on 18 Hope Valley stopping trains. Ten runs have at least two services that explain both fades. Other Sheffield departures have incomplete paths. All 18 trials leave the service open. |

Run `python3 tests/test_shadow_match.py` for the Riviera cases. For the British test, pass the [GB timetable ZIP](../examples/field-atlas/europe/rail-sources.md), the Britain and Ireland rail spool's `edges.bin`, and `2026-12-11` to `tests/check_shadow_uk.py`. For a field check, save the actual train number separately, run the blind comparison, then check the result against the saved number. Include reception losses on open track and at covered stations.

### Run the comparison on the badge

The [firmware detector](../tools/ridebook/rail_radio.hpp) uses the local receiver. The awake badge samples on battery and USB. The [3,430-byte index](../firmware/atlas_pro/portals.bin) contains 672 mapped intervals on 25 lines. Of these intervals, 324 have the tunnel flag. Rebuild the index with `python3 tools/ridebook/rail_portals.py firmware/atlas_pro/portals.bin` after a change of map or timetable. The image checks both source CRCs.

Two lit samples establish reception before a fade. Two dim samples give an entry bracket. Two lit samples or a new measured position give the exit bracket. Score the exit against the paths from before the returning fix. Then use the fix to start the new motion estimate. A break in receiver data or intentional sleep clears the partial bracket. A route change or trip reset clears the set. The detector stores the last four completed brackets and one pending bracket.

The [joint estimator](rail-fusion.md#update-the-joint-distribution) compares the entry and exit with the same mapped tunnel for each possible movement. An open-air fade remains possible. Two zero-signal samples give stronger evidence than partial reception. The entry bracket can update a moving train before reception returns. Each subsequent report refines that one observation. The train picker, position and uncertainty band use the resulting weights. Measured dwell still requires a station observation.

The [Rigi replay](../tests/test_field_radio.cpp) uses VAE 2039 from Luzern at 19:39 with the on-time button. It simulates a 45-second delay through the 2.10 km tunnel before Luzern Verkehrshaus. The estimate changes to +31 s during the fade and +44 s after the exit. At 350 s, the median changes from 5,895 m to 5,187 m along the line. In a separate run, missing receiver reports keep the original +0 s estimate.

In the [firmware replay](../tests/test_field_radio.cpp), simulated fades after Savona favour IC 633 out of two candidates. The tests after Nice-Ville and Nice Riquier each compare seven candidates. Both favour C13 881207. Replaying the real Gotthard signal samples through the earlier detector recovered losses of 70–85 s and 571–591 s. The first is a false lead for the named train. Run the badge on battery through several real tunnels to evaluate blind service identification.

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

### Locarno lakeside, 11 December 2026

The laptop completed the three stationary five-minute observations on USB. It restored the starting app and received its live-map startup message. Each arm used its own boot clock and passed the stream checks.

| Image | Reports with a measured fix | First measured report | Longest continuous observed fix |
| --- | ---: | ---: | ---: |
| Archived 16:19 (`200b4a34`), first | 60 / 60 | 5.02 s | 294.9 s |
| Signal-logging map (`bcb0afb3`) | 60 / 60 | 5.02 s | 295.0 s |
| Archived 16:19 (`200b4a34`), repeat | 59 / 59 | 5.02 s | 290.1 s |

All three arms used a median of 13 satellites and recorded zero checksum errors. The middle image also reported its first measured receiver epoch at **2.751 s**, during the splash. In 59 RF samples the median fourth satellite was **33 dB-Hz**; a median of **11** satellites reached 25 dB-Hz. The frontlight stayed at zero. The panel counter advanced from 3 to 39. The [RF summary tool](../tools/field_atlas/gnss_arm_rf.py) reads the completed arm and the laptop's serial log. It uses the badge millisecond counter for its five-minute window. Run `python3 gnss_arm_rf.py locarno-20261211-aba current` on the logging laptop.

The earlier IR26 log gives a separate weak-signal case on the same signal-logging image. A timetable replay, with a 90-second guard around mapped portals, assigned 454 samples to surface track. Only 65 had a measured fix. The median count at 25 dB-Hz was **2**; half the samples had fewer than four reported signals. The surface classification is a route estimate. Both images worked at the lake. To test sensitivity in the carriage, compare the live map and a static menu at the same seat, orientation and power settings. Record RF and actual panel frames across the change.

### Luzern open-air walk, 11 December 2026

The rider identified 18:50–18:55 CET as an outdoor walk. The recorder on app `7087eae6` saved 30 receiver snapshots from 18:50:00 through 18:54:50, ten seconds apart. All 30 had GGA quality 0 and zero satellites used. The recorded age of the last accepted position increased from 70 to 75 minutes. The displayed rail point stayed at one position. The station-walking flag stayed clear.

The signal varied during the walk. The 18:53:00 snapshot had zero satellites with a signal. At 18:54:00 the receiver listed 15 and reported signals of at least 25 dB-Hz from 14. Its fourth-strongest signal was 32 dB-Hz. At 18:55:20 it still reported 14 signals and zero satellites used. These are counts from the receiver, before the railway matcher. The samples establish the loss of a position solution. They leave the cause of the acquisition failure open.

The whole USB export contained 302 records. All passed their CRC checks. There were 99 sampled receiver positions, all before the walk. The final sampled fix was at 17:39:18 CET. On the [graph replay](offline-flight.md#review-a-ride-offline), the previous matcher acquired rail on 3 of 99 fixes. The wider search acquired rail on 71. The 68 additional results are uncertain track hypotheses. They cannot supply a position during the later walk.

The later export confirmed **12 successive snapshots** with GGA quality 0 from **18:53:30 to 18:55:20 CET**. Each had **7–14 satellites at 25 dB-Hz or higher** (median 11). The fourth signal ranged from 28 to 34 dB-Hz. These samples span 110 seconds. Locarno also had a median of 11 satellites at that threshold, with a measured position in every sample. The number of valid satellite distances during the Luzern walk remains unknown.

### At the flat, 11 December 2026

Before updating the badge, the laptop saved all 433 ride records. Each passed its CRC check. In a separate 20-minute serial capture the receiver sent position reports every second. The signal samples had at most two satellites with a signal. All samples had GGA quality 0.

In the 20-minute check after the update, the receiver sent **1,190 new GGA reports**. All 239 sampled reports had quality 0. The checksum error count stayed at zero. The frontlight was off and the panel frame count stayed constant for **19 min 25 s** of the outage. The receiver clock advanced through all 18 orbit reports. The first reply gave 34 minutes of receiver uptime at 20 seconds of badge uptime. This app flash preserved a warm receiver.

The receiver marked stored orbits valid for 32 GPS and 22 GLONASS satellites. In 17 GPS reports, at most **two** satellites had both a valid distance and a valid orbit-based prediction. In 17 GLONASS reports, up to three had a valid distance and **zero** had both. Every report showed zero satellites used for a solution. The receiver declined the optional hardware query. The antenna and radio noise remain untested.

The laptop ended the baseline after 2,990 s. The receiver had sent 2,990 new GGA reports without acquiring a position. The laptop saved 907 ride records before the app write.

At 19:45:43 UTC the badge started the raw recorder. In the first readback, its log had grown to 940 records. The reader reconstructed six complete satellite-channel, orbit, clock and position packets. All six passed the checks. The receiver identified the source of its reported position as external input. It acknowledged the two satellite-position requests and the raw-distance request, then sent no data for those requests before timeout. This indoor sample confirms storage and decoding. A ride with usable ranges and satellite geometry is still needed to check the track estimate.

The flat samples show weak reception and few usable distances. The stronger signals in Luzern are a separate case. For a repeat outdoors, record one continuous period with the badge awake. Compare signal strength, valid distances and the time of the first measured fix. If a sleep comparison is useful, keep the same site and orientation, tap BOOT to sleep, then wake it and repeat. Keep the receiver settings fixed across both runs.

## References

- [LilyGO H752-01 GPS wiring](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/docs/pinmap.md) and [board quick start](https://wiki.lilygo.cc/products/t5-series/t5-e-paper-s3-pro/quick-start.html).
- [Quectel L76K GNSS Protocol Specification](https://files.waveshare.com/upload/d/dd/Quectel_L76K_GNSS_Protocol_Specification_V1.1.pdf), GGA, GSA, GSV, RMC and TXT; [CASIC receiver protocol](https://wiki.wirenboard.com/wiki/images/5/53/AT6558-protocol-en.pdf), NAV-STATUS (§2.7.1), NAV-GPSINFO and NAV-GLNINFO (§2.7.7 and §2.7.9), single-output CFG-MSG (§2.11.2) and CFG-NAVX (§2.11.8).
- [u-blox M10 Interface Description](https://content.u-blox.com/sites/default/files/u-blox-M10-SPG-5.10_InterfaceDescription_UBX-21035062.pdf), UBX-MON-VER and UBX-MON-RF.
- [Field map and timetable data credits](../examples/field-atlas/switzerland/README.md#sources-and-licences), [SBB IR26 line](https://network.sbb.ch/en/line/IR26) and [Swiss public departure-board API](https://transport.opendata.ch/).
