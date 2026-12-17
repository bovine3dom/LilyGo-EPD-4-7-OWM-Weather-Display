<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Examine a ride before the first GNSS fix

Use the GNSS reports to check each step from reception to a position on the map. Keep each ride file private. The files can contain exact positions, times and train numbers. The analysis tools below read local files. They report counts and relative times. They leave the badge settings and the ride files unchanged.

## Read the field log

1. Copy `FIELDLOG` from the card to private storage. Keep the original file order. Select one session folder with numbered `.RID` files. For several sessions from one boot, use [the card reader](offline-flight.md#record-to-the-sd-card) to combine the sessions and the internal copy.
2. Set `RIDE` to the session folder or to an exported `.ride` file. Run the commands from the repository root. Use the Python environment for the field map. Set `DEM` to the directory of local Copernicus 90 m tiles. The terrain check uses NumPy and Rasterio.
3. Run each analysis on the same input. On the shared VM, submit each command through `sogotf --cpu shared --threads 1 --approx-execution-time 5 --`.

```sh
umask 077
python3 tools/ridebook/acquisition.py "$RIDE" --timeline
python3 tools/ridebook/acquisition_route.py 2026-12-12 Engelberg Luzern Engelberg "$RIDE" --dem "$DEM"
python3 tools/ridebook/acquisition_route.py 2026-12-12 Engelberg Engelberg Luzern "$RIDE"
```

The first name after the date selects the field section. The next two names give the start and end stations. Omit `--dem` for a timing check. Omit the ride path to see only the scheduled patterns. Use `--from-slot N` for an internal export that contains older recordings. `N` is the record count before the test.

4. Read `start_slot` for each continuous segment. A boot, a recorded sleep, a large backwards time step or a damaged record starts a new segment. A trip reset changes the railway model and leaves the receiver history available. All times with suffix `_s` use seconds. Each segment starts at zero.
5. For a known departure, use `--from-slot N --one-segment --departure-s S` on the route command. For example, use `-120` when the recording started two minutes after departure. Use `--service 'IRLEX 2958' --delay-s 180` in place of `--departure-s` to test that train with a three-minute delay. This example needs a consistent receiver clock and a recording in the scheduled interval.
6. For a combined `.ride`, run `python3 tools/ridebook/endurance_report.py "$RIDE"`. Compare the first fix and timeout counts with receiver-on time. Use `python3 tools/gnss_wire/field_lab_report.py --ride "$RIDE"` to check residual changes and numeric distance packets.

## Find the first missing measurement

Field builds `06c804f` and `90f3055` record signal snapshots in type 2 records. The interval is usually 10 seconds. Changes in GGA quality can give shorter intervals. The normal map also requests a solution, clock and channel list about every 65 seconds on battery. It alternates GPS and GLONASS. The five-fix trigger applies to the separate [raw output test](field-gnss.md#field-test-triggered-by-a-measured-fix). Endurance mode suspends the binary survey. It records acquisition windows in type 12 records. Treat receiver-off time as a gap.

| Observation | Next check |
| --- | --- |
| Missing RF reports, or `unknown` reception | Check recorder continuity, boot events, endurance windows and packet integrity. A missing report gives no evidence about the sky. |
| `weak` reception with live reports | Compare the time with mapped tunnels, cuts, station roofs and time outside the train. |
| Repeated samples with four or more signals at 25 dB-Hz and GGA 0 | Check the channel flags during `strong_no_fix_window_s`. The threshold selects samples for comparison. |
| `strong_without_range_flag` | The receiver reports signal strength. Check if the same satellite appears again with a valid internal distance. |
| `strong_range_without_ephemeris` | Check `gained_ephemeris` and `lost_ephemeris` on repeat observations of the same satellites. Look for an interruption in receiver uptime. |
| `four_both_without_2d_3d` | Inspect the reported satellite directions and `possible_pdop`. Check how many channels the receiver actually used. |
| `measured_sol_near_q0` | Compare the binary solution with GGA and the accepted fixes. The preceding GGA snapshot can be up to 5.5 seconds old. Check for a transition first. |
| Measured positions and `accepted_fixes` | Check [railway replay](offline-flight.md#review-a-ride-offline) for a position or route error after acquisition. |

Each binary epoch uses one request and one receiver uptime. The decoder keeps different epochs and constellations separate. `both` counts distinct satellites with a valid range flag and an ephemeris prediction. The flag says that the receiver has a measurement. A range solver needs its numeric value. `possible_pdop` estimates the effect of sky geometry on a 3D solution with one unknown clock. It assumes equal range errors. It uses the reported directions above the horizon. A smaller value indicates better geometry. A missing or singular geometry leaves this check open.

Check position and velocity states separately. [CASIC NAV-SOL, §2.7.3](https://wiki.wirenboard.com/wiki/images/5/53/AT6558-protocol-en.pdf) distinguishes input, coarse, held, projected, quick, 2D, 3D and combined estimates. Only states 6 and 7 count as measured 2D and 3D solutions here. Keep a velocity-only candidate for comparison with the next measured position. Keep the map prediction separate from these observations.

## Check time and tunnel evidence

During the 11 December indoor test, the badge started at 19:45:43 UTC. The badge clock was unset. A GPS clock report arrived at badge time 35.356 seconds. GPS week 2448, time of week 503196000 ms and a leap correction of 18 s gave 19:46:18 UTC. The implied boot time agreed with the independent record to within a second. The position state was external input on the next solution poll. The receiver could supply useful time during this outage.

The decoder checks the GPS entry of NAV-CLOCK (§2.7.6). It uses milliseconds there and seconds in NAV-SOL. Flag byte 7 is an empirical filter. The clock test needs at least three plausible samples over at least one minute. The implied segment start times must span at most three seconds. The tool checks receiver uptime, same-epoch GPS solution times and any accepted fixes. A consistent clock can still have a common date error. Check the service date and a separate time reference before using the result.

After sleep, check `badge_clock` and `largest_step`. The badge keeps time from an earlier fix. Types 2 and 11 contain this time. The tool compares each receiver start estimate with the median badge start estimate. `first_nav_delta_s` and `last_nav_delta_s` show the signed differences. A positive value means the receiver is ahead. A difference above 60 seconds in either direction sets `conflict`. This is a guard for timetable selection. Only a measured fix can resolve this conflict automatically. Each dated fix must agree with the receiver estimate within five seconds. The usual clock stability checks also apply. Use `--departure-s` for an independent start time.

For an unknown departure, the route tool compares observed signal losses with pairs of mapped portals. Each loss needs reception on both sides. A gap over 16 seconds or an endurance event resets the detector. The tool tries one common time shift per pattern in five-second steps. It keeps the order of the passages. Each fade and each tunnel can contribute once. Two matched pairs are the minimum for a `free_fit`. Read `same_count_bands_s` for alternative shifts. These bands show compatible scores. They give no statistical confidence level. Use an independent departure time to check the result.

On 12 December, 17 Luzern–Engelberg services share the 43-minute pattern. The four expected intervals after departure are 01:05–02:25, 05:23–06:19, 08:25–10:12 and 31:22–39:42. The common return pattern takes 47 minutes. It has the long interval at 03:18–11:38. These estimates use scheduled dwell and constant speed between calls. The final climb includes a rack section. Actual speed can change within a leg.

A synthetic recording at ten-second intervals recovered all four passages in each direction. With one passage removed, it recovered the other three. This test checks the algorithm on the schedule used to generate the observations. It leaves service identity open.

A second check used the [real Gotthard recording](field-gnss.md) from 11 December. At five-second intervals the detector found a 571–591 s loss and one shorter false lead. At ten-second intervals, only one of the two sampling phases retained the long loss. At fifteen seconds, all three phases missed it. `brief_flank_only` retains a second list for inspection. It permits a single strong sample at a boundary and requires at least 45 seconds of observed loss. It recovered the long event in the other ten-second phase and one fifteen-second phase. It also produced extra events. The route fit uses the stricter list only.

### Engelberg field check, 12 December 2026

The rider confirmed the 43-minute outbound service. In the continuous recording, 39 GPS clock reports gave a spread of 0.342 s. All 92 dated fixes came after the scheduled arrival. Their times agreed with the receiver estimate to within 0.79 s.

| Observation during the scheduled ride | Count |
| --- | ---: |
| GGA snapshots with quality 0 | 258 of 258 |
| Snapshots with zero positive signals | 80 |
| Snapshots with at least four positive signals | 96 |
| Snapshots with at least four signals at 25 dB-Hz or above | 3 |
| Binary polls with the same input position and invalid velocity | 40 of 40 |
| GPS channel lists with two satellites with both range and ephemeris flags | 8 of 20 |
| GPS or GLONASS lists with three or more satellites with both flags | 0 of 40 |

The receiver uptime check found zero interruptions. The two-satellite cases supplied flags alone. The raw survey returned zero numeric ranges. The combined fade detector found zero complete passages. A sequence of 42 samples with zero positive signals spanned 410 s near arrival. The start and end differed from both predicted portal pairs. The [moving sky comparison](sky-forecast.md#compare-a-moving-train-with-a-two-minute-shift) found 62 comparable GPS directions at −120 s and 73 at +120 s. Each pair gave the same visibility class at both positions. Keep the train time as an independent input for this recording.

In all eight GPS pairs on IRLEX 2966, both [residuals](field-gnss.md#test-the-satellite-residuals) were zero. The `residuals` section of [the route report](../tools/ridebook/acquisition_route.py) also checks the satellite directions. It assumes the train follows the timetable on a locally horizontal track. Let `t` be the unit track tangent and `u1` and `u2` the reported sight lines. Equal independent errors in two corrected ranges give a local along-track error multiplier of `sqrt(2) / abs((u1 - u2) · t)`. The median was 3.82. Seven pairs had a multiplier of at most 5. For example, 10 m of standard deviation on each range would give about 38 m along the track at the median geometry. This calculation tests the geometry alone. Actual errors, the train position and the freshness of the sight lines remain unknown.

After arrival, samples with four or more signals at 25 dB-Hz continued for 460 s with GGA quality 0. Three GPS channel lists had five or six satellites with both flags. The best possible PDOP was 3.36. The receiver still reported the input position. The next four binary solutions used eight satellites each for 3D position and velocity. Check reception and acquisition separately.

After a [long sleep](field-power.md#overnight-discharge-12-december-2026), six consecutive receiver polls agreed to within 0.091 s. Both receiver messages agreed on the same stale time. Each clock flag was 7. The retained badge clock placed the reports about 4,950 s later. Between 329.6 and 394.6 s after wake the receiver advanced its time by an extra 4,933.851 s. Its position stayed in the held state. The remaining difference was about 16 s. The replay guard caught the conflict both before and after the step.

### Check a station hint after a walk

The [field picker](../firmware/atlas_pro/src/junction_picker.h) uses the time of its last railway observation. Its search can include a departure up to 15 minutes after that observation. BOOT sleep retains the search. A restart opens the recorder and starts a new live search.

In the Engelberg test, all 92 walking fixes had the same nearest station. Their distances from the station were 442–688 m. The [station detector](../tools/ridebook/station_places.hpp) used 250 m plus 6–7 m of reported uncertainty for a new observation. The replay found zero station hits and zero railway hits. The picker had zero matches before the first restart.

A host test supplied the station position at several different times. With the old walking time, the picker omitted the return service. With a time three minutes before departure, it listed the return service first. For a future manual search, use the earlier position to rank nearby stations. Use the requested departure time or a checked current clock for the list. Keep the original position, time and dwell history unchanged.

### Separate the two receiver lists

Field build `7cd9830` keeps separate GPS (GP) and GLONASS (GL) counts in the [ride log](offline-flight.md#use-the-observations). Use the first command for this log. Use the second command for a local serial recording with `RF` lines.

```sh
python3 tools/ridebook/sky_trace.py "$RIDE"
python3 tools/ridebook/sky_trace.py "$SERIAL" --serial --halves --day 2026-12-11 \
  --service 'IR26 2319' --line 'Gotthard north' --line 'Gotthard mountain' --line Locarno
```

Check `skipped`. Each sample needs a recent report from both lists. A blank signal field differs from a measured zero in the individual vehicle log. A computed direction can persist through a loss of reception.

The 11 December IR26 replay used a 90-second margin on each side of the scheduled portals. The host clock gave an approximate time for each continuous block. Of 78 samples inside the predicted tunnel, 77 had zero positive GP signals. Of those, 73 still had a GL signal of at least 25 dB-Hz. Four had zero positive signals on both lists. Of 454 predicted surface samples, 19 had zero positive GP signals.

The GP test requires ten seconds of reception on each side and at least 15 seconds of observations with zero GP signals. At five-second intervals it found a 571–581 s loss. At ten-second intervals it found that loss in both sampling phases. The combined detector found it in one. The GP test also found eight interruptions in total, versus two for the combined detector. Keep these events as evidence for comparison with the route. A GP signal alone gives little information about position.

### Compare two running clocks

Use [line_pace.py](../tools/ridebook/line_pace.py) to make a local speed file. Set `CACHE` to the field build directory and `OUT` to a new scratch directory. The builder reads the Swiss and Riviera OSM rail extracts. Use two CPU threads for the builder with `OSMIUM_POOL_THREADS=1`. The output includes a checksum of the dated journey book.

```sh
OSMIUM_POOL_THREADS=1 python3 tools/ridebook/line_pace.py "$CACHE" "$OUT/field.spe"
python3 tools/ridebook/tunnel_windows.py 2026-12-11 'IC21 684' --line 'Gotthard base' --profile "$OUT/field.spe"
```

Repeat the second command with the default clock. The same `--profile` option works with `sky_trace.py` and `acquisition_route.py`. The default distributes time in proportion to distance. The second clock uses the speed tags on the same directed rail edges. It uses 50 m steps or less, acceleration of 0.55 m/s² and braking of 0.70 m/s². It scales the result to the published running time. Both clocks retain the scheduled arrival, dwell and departure.

The field speed file uses **4,886 bytes** for 597 ranges on 23 sections. Speed tags cover 99% of the forward distance. Of 1,953 distinct directed legs and durations, 190 have a schedule faster than the unscaled model. Check the route and direction as well as the speed tags. Use both clocks as possible explanations of the observations.

| Recorded passage | Uniform clock | Speed profile | Observation |
| --- | ---: | ---: | --- |
| IC21 684, Gotthard base | 1,678 s | 1,176 s | The recording starts inside a loss. The first measured GGA fix came 506 s before the uniform exit prediction and 95 s before the profile prediction. |
| IR26 2319, summit | 572 s | 522 s | The recorded GP loss lasted 571–581 s. |

On IC21 the profile moved the predicted exit 411 seconds earlier. The first positive GP signal preceded the first measured fix by 60 seconds. Neither observation locates the portal precisely. Test the two clocks on further rides before changing the badge predictor.

## Check terrain against the sky

See the [GPS forecast trials](sky-forecast.md) for historical orbit errors, the two-bearing test and the European rail horizons.

The optional terrain check samples the scheduled surface route every 15 seconds. It computes a horizon every 5 degrees from terrain 270 m to 15 km away. It uses the local surface height plus two metres. The sky fraction measures solid angle above this horizon. The carriage, nearby buildings and the antenna pattern can reduce reception further.

The common outbound pattern had a median visible sky fraction of **72.5%** on mapped surface track. The lowest sample was **57.9%** near the long tunnel. These are terrain estimates. Satellite counts also depend on time and direction.

With a specified departure, `sky` compares each reported satellite direction with the horizon at three scheduled positions. The default offsets are −30, 0 and +30 seconds. A clear or blocked result needs agreement in adjacent azimuth bins and a five-degree margin. The tool rotates the sky by 180 degrees for a control. Compare the fractions at 25 dB-Hz in the two tests. Check the angles for a stale receiver reference. Use the comparison as a diagnostic until it predicts held-out journeys reliably.

## L76K restart tests, 15 December 2026

The H752-01 stayed outdoors in one position near Nice. The L76K used GPS and GLONASS at 115,200 bit/s.
The timer used the badge clock. A measured fix required GGA quality 1 and at least four satellites in use.
Quality 6 indicates a position estimate. A stable sequence starts at the first of three consecutive measured fixes.

### Cold starts

The [USB bench](../firmware/atlas_pro/src/acquisition_bench.inc) sent `PCAS10,2` and timed from the command.
The first GGA with quality 0 came after 1.04 s in all five tests.
Both assisted cases used the same sequence. Wait one more second. Send GPS time, the last measured position and available height.
Wait 300 ms. Send 32 GPS orbit records at 25 ms intervals.
The receiver acknowledged the initial message and all 32 records in each assisted test.

| Start (UTC) | Orbit data | First measured fix | Start of stable sequence |
| --- | --- | ---: | ---: |
| 09:59:47 | Fresh broadcast | 22.1 s | 22.1 s |
| 10:00:23 | Forecast | 14.3 s | 16.4 s |
| 10:01:06 | Unaided | Over 60 s | Over 60 s |
| 10:02:35 | Forecast | 16.2 s | 16.2 s |
| 10:03:09 | Fresh broadcast | 14.5 s | 21.5 s |

The unaided test ended at 60 s. Automatic assistance resumed then.
The forecast came from the current two-hour interval on day one of the phone's seven-day file.
The [broadcast file](https://www.espruino.com/agps/casic.base64) came from the Espruino mirror at 09:50 UTC.
These samples support the use of the cached forecast. Repeat the test with older forecast data and on a moving train.

For a stationary test build, run `python3 tools/gnss_wire/bench_eph.py /path/to/casic.base64` with a fresh file.
The [converter](../tools/gnss_wire/bench_eph.py) checks both checksums and writes 32 GPS records to a local header.
Enable `H752_ATLAS_PROFILE` and `H752_ACQUIRE_BENCH` for this build only. Use USB and the live rail map.
Wait for a measured fix before each command. Send `!fix1` for unaided, `!fix2` for forecast or `!fix3` for broadcast.
Check `RXSTART` and `RFEDGE`. Use the first measured GGA after the confirmed loss of fix.
Install the ordinary firmware after the test.

### Short interruptions

The badge switched off the receiver supply for 15 s per test. The timer started when power returned.
In the first series, two ordinary wakes took 16.5 and 41.8 s. Two wakes with repeated assistance took 29.5 and 44.5 s.
The receiver accepted one of 32 repeated orbit records on the first attempt and zero on the second.

The second series alternated a [hot restart](https://files.waveshare.com/upload/d/dd/Quectel_L76K_GNSS_Protocol_Specification_V1.1.pdf#page=27)
with an ordinary wake. Both cases kept automatic assistance off for 60 s.
The hot test sent `PCAS10,0` about 150 ms after power returned.

| USB bench command | First measured fix in test order |
| --- | --- |
| `!fix4` (hot) | 12.9 s, 10.1 s, 9.6 s |
| `N` (ordinary) | 30.1 s, 17.9 s |

Use the [Endurance report](endurance.md#acquisition-naps) to check longer interruptions and battery use.

### Check the L76K clock after sleep

The badge calendar and the L76K have separate clocks. On 17 December 2026 the receiver clock
lost several hours across supply interruptions. All 569 recorded NAV-SOL reports on that journey
showed zero satellites in use. The badge calendar agreed with the phone.

Compare the receiver GPS week and time of week in NAV-SOL with UTC from the badge calendar.
For this recording, add 315964800 seconds to GPS time and subtract 18 leap seconds.
The USB logger measured an error of −66,489 seconds after an ESP restart.
The receiver acknowledged AID-INI and kept the old time. After a hot restart and a second
AID-INI, NAV-SOL agreed with UTC to about 1.2 seconds. Check position acquisition separately.

The [receiver monitor](../firmware/atlas_pro/src/receiver_aid.h) also works during a search
without orbit forecasts. It checks three successive GGA reports with zero satellites in use.
For an error of at least two minutes, it checks the system time against the configured PCF calendar.
It sends a time hint. If the error persists, it can send one hot restart and repeat the hint.
A hot restart keeps the stored orbits and receiver configuration. The monitor checks the new GGA time.

Use `RXTIME` to see the action and the time difference. GGA gives only the time of day.
The difference wraps at 12 hours. Use NAV-SOL for the full date and the signed error.

## Hardware and independent results

- [LilyGO pin map](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/docs/pinmap.md) and [H752-01 schematic, page 2](https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/hardware/T5%20E-paper%20S3%20Pro%20V1.0%2024-12-24.pdf): GPS and LoRa share the switched supply. The UART uses GPIO 43 and 44. This unit speaks CASIC at 9,600 bit/s and reports URANUS5 V5.3.0.0. This identifies the L76K family among the two board options. Check the antenna orientation and backup supply on the actual module.
- [Quectel L76K hardware design, §1.3](https://files.waveshare.com/upload/d/db/Quectel_L76K_Hardware_Design_V1.0.pdf): acquisition −148 dBm, reacquisition −160 dBm, tracking −162 dBm. The 14 dB difference between acquisition and tracking corresponds to a factor of about 25 in signal power. GSV reports carrier-to-noise density in dB-Hz. Compare like units.
- [ESA GPS navigation message](https://gssc.esa.int/navipedia/index.php/GPS_Navigation_Message): legacy GPS transmits clock and ephemeris information in three six-second subframes every 30 seconds. Brief reception can expose a satellite before the receiver reads its orbit.
- [Independent ESP32-S3 and L76K tests](https://github.com/badriram/l76k-at6558-agnss/blob/main/results/2026-10-17-heltec-l76k.md): the same software version with GPS and BeiDou took 33.5–44.8 s for seven outdoor cold starts. With backup power during a 60 s break, it took 1.6–1.9 s. With initial time, position and fresh orbit data it took 5.3–6.3 s. The conditions included a stationary antenna and open sky. The [short interruptions](#short-interruptions) above used the switched supply on the LilyGO.
- [Extended ephemeris experiment](https://github.com/badriram/open-extended-ephemeris) and [receiver notes](https://github.com/badriram/l76k-at6558-agnss#offline-a-week-of-predicted-orbit-data): a week of predicted GPS data fits in about 220 kB. The author tested fresh broadcast data on an L76K. The [LilyGO cold starts](#cold-starts) above used both data sources. Keep assistance optional and expire it. Preserve unaided operation for long offline travel.
- [Train glazing experiment](https://link.springer.com/article/10.1186/s43020-020-00013-z): a particular high-speed train window caused loss of tracking and reductions up to 20 dB-Hz. The glazing on this route needs its own comparison. First compare several stationary minutes under clear sky with the first minutes on board. Keep the receiver awake through boarding for this test.
- [Wang, Groves and Ziebart](https://discovery.ucl.ac.uk/1458626/6/ShadowMatching%20Accepted%20Manuscript%20JON%2014-15.pdf) compared smartphone signal levels with predicted building shadows at 20 London sites. The fraction within 5 m across the street rose from about 25% to 54.5%. The railway experiment uses terrain and a scheduled route in place of a city model and an initial smartphone position.
- [Heirich, DLR](https://elib.dlr.de/104268/1/2016_TrainLocalization_Heirich_HindawiJournal.pdf) combined u-blox LEA-6T solutions, inertial measurements and a track map over 230 km. A particle filter represented different tracks. Each hypothesis had a motion filter. This provides a model for keeping several routes through junctions. [Siebler and Sand](https://elib.dlr.de/103201/1/PID4078967_pre.pdf) modelled along-track positions and receiver clock errors with numeric pseudoranges. See the [badge wire tests](field-gnss.md#h752-raw-distance-wire-test-11-december-2026) for the available outputs.

[Map, elevation and timetable credits](../examples/field-atlas/switzerland/README.md#sources-and-licences).
