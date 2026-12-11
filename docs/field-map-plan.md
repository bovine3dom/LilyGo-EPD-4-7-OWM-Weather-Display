<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Field map plan: Train, Hike, Badge

Build the first release around one offline rail corridor. On a train, the map should look like a small printed railway atlas. The train moves on the page. The page stays still long enough to read the next station and see the shape of the valley.

| Mode | What the user sees | Power policy |
| --- | --- | --- |
| Train | A portrait rail map aligned with the track ahead, a direction marker and speed. The clock uses the GPS position to select the time zone. The second row shows the candidate count, the best guess or matched service and the next scheduled arrival. | Keep GNSS on. Let the panel idle between changes. |
| Hike | Trails, relief, place names and a free GPS marker. A walker on a station platform stays at their measured position. | Use a close scale and a slower position update. Measure the effect of receiver duty cycling. |
| Badge | A large name and an optional contact QR code. The user selects what to share. | Draw once, turn off GNSS and radios, and enter deep sleep. |

Use explicit mode selection. Make the map and badge work from cold boot with a local pack and profile. Scope Wi-Fi credentials and network requests to the existing online pages.

## Make the power state visible

Tap and release BOOT to enter light sleep. The [portrait map](../firmware/atlas_pro/README.md) shows **Asleep** and **BOOT to wake**. The firmware waits for the ink to settle and switches off the frontlight, touch, GNSS and panel supplies. Tap BOOT to resume the same ride. Use **Power off** in the menu to save the ride and disconnect battery power. The battery gauge supplies separate charge and discharge time estimates.

For the bench check, leave the last map visible through a sleep and wake cycle. Check both power states on the glass. Use an external meter on battery power to confirm the reduction in current. Check a second time with USB connected. The e-paper keeps its last image after an unexpected loss of power; a retained map alone gives no record of overnight activity.

## First hardware gate

`handoff.md` identifies the **LilyGO T5-4.7 E-Paper S3 Pro, H752-01 GPS**. [LilyGO's board table and pin map][board] specify a 960 × 540 panel, 16 MB flash, 8 MB PSRAM, a microSD slot and a TPS65185 panel supply. Keep the existing weather target working:

- Add a separate Pro PlatformIO environment and board adapter. [The current default](../platformio.ini) selects `T5_4_7Inc_Plus_V2` and the H716 display preset. Select `EPD1B_PRESET_LILYGO_T5_S3_GPS` from the [pinned presets][presets] for the Pro. Isolate the H716 shift-register, battery ADC, button and sleep code. For example, the sketch uses GPIO21 as a button; the Pro uses it for SD MISO.
- Share control of the I²C expander between the panel, button and GNSS power. The [pinned power code][power] configures expander pins 8–13 as outputs; the [Pro schematic pin map][pins] assigns pin 10 (IO1_2) to the function button **as an input**. Correct that mask before panel bring-up. Preserve unrelated bits on each register write. Check that a panel power cycle preserves GNSS reception.
- Keep diagnostics on native USB Serial/JTAG with hardware CDC enabled. GNSS has a separate UART connection (ESP RX 44, TX 43) and shares its supply with LoRa. Probe for valid receiver messages at 9600 and 38400 baud. LilyGO ships both L76K and MIA-M10Q modules. Measure the fix period and latency on the fitted unit.

## Build the map once on the VM

1. **Track and topology.** Use a dated [Geofabrik OSM PBF][extracts] and the [OpenRailwayMap tagging guide][tags]. This gives us the track geometry behind the map; the [public tile service][tiles] restricts bulk requests. Clip to a corridor with room for nearby branches and the viewport at the largest scale. Keep active rail, light rail and tram ways, station points, names and line references. Split edges at real junctions. Connect ways through shared rail nodes; a bridge crossing another line stays on its own level. Give both travel directions a representation. Keep stable node IDs across tile borders, edge lengths and cumulative distances along curves. Simplify the *drawing* at each scale. Keep switch topology and detailed geometry for the matcher.
2. **Relief.** Reproject [Copernicus GLO-30][dem] to a metre grid. Smooth the elevations at each detail level, then compute [hillshade][hillshade] with northwest light. Process a border around each tile before cropping it. Quantize brightness into four classes: white, sparse diagonal strokes, closer strokes, and crossed strokes. Store the **2-bit class**, then generate the strokes when drawing a page. Anchor their phase to map coordinates at that scale so lines meet at tile boundaries. Give rails a solid line and white casing. Reserve clear space around text and station dots.
3. **Names.** Clip the [GeoNames country dump][names] to the same bounds. Rank populated places by administrative role and population. Use OSM station names at actual stations. Store each string once. At page draw, place stations and major towns first; use glyph bounds and a collision grid for the rest. Use the GeoNames ASCII name when the local font lacks a glyph. Keep label positions fixed until the next page.
4. **Pack.** Write one seekable, versioned file. Include bounds, metric origin, units, source dates, credits, and an index of tile offsets, lengths and checksums. Store tile-local integer coordinate deltas, graph adjacency, label records and terrain blocks. For each terrain block choose the smaller of packed bytes and run-length encoding. Cache visible blocks and the next blocks along the route in PSRAM. Put trip packs on microSD; budget any internal-flash demo against the actual partition table. Keep settings and weather history separate. A missing pack should still leave a working GNSS and badge page.

**Size check:** a 100 × 10 km rectangle at 32 m per terrain cell takes about 238 KiB at two bits per cell, before tile padding, index, coarser levels, track and names. A single 256 × 256 pre-rendered 1-bit tile takes 8 KiB before compression and covers just one zoom. Use 1-bit PNGs for host previews and as a comparison: measure *PNG tiles plus the required snap graph* against the hybrid pack on the same corridor and zooms. Aim for a first 100 km pack under 2 MiB; record bytes per layer before expanding coverage.

Show map credits on the device and include the full notices with each pack. Attribute **© OpenStreetMap contributors**, and offer the shared OSM-derived database under [ODbL][odbl]. Keep the GeoNames layer and its CC BY 4.0 credit identifiable. Include the Copernicus notice for modified GLO-30 data with the relief layer.

## Locate the train: choose the track, then estimate motion along it

A latitude/longitude Kalman filter can put a smooth position halfway between two tracks. At a switch, the choice of branch needs evidence from the track layout and recent motion. [Newson & Krumm][hmm] use a sequence of noisy fixes and network connectivity to select a path. [Goh et al.][online] show how to bound the decision delay for online matching. The [Europe's Rail review][review] describes multi-hypothesis and particle methods for rail. [Heirich's rail trials][rail-trials] combine track hypotheses with Kalman filters, GNSS and an IMU. The useful idea for this badge is to **keep several possible tracks, each with a small motion state**. Start with GNSS position, speed and course. Those papers supply the method; the following limits are design targets for replay and measurement on the S3.

- **On each real fix:** combine messages for one GNSS epoch. Keep fix time, monotonic arrival time, validity and accuracy. Use reported horizontal accuracy when available, or calibrate a noise floor and HDOP multiplier. Project into local metres. Query nearby edges in a spatial grid with a bounded accuracy-dependent radius. Score perpendicular distance; use agreement with the track tangent when speed makes course reliable.
- **At junctions:** use an online hidden Markov model with a bounded Viterbi beam. Each candidate has an edge, direction and distance along it. Score actual connected travel distance against expected travel from speed and elapsed time. Start with six candidates and four fixes of history: at most 36 candidate pairs per fix. Cap graph visits too (trial budget: 64 per fix). Mark the result uncertain if the search hits its limit. Display the provisional position while earlier decisions settle. Commit to a branch when its score leads by a set margin on two successive fixes. Allow reversal after a stop. Show corridor-level confidence between indistinguishable parallel tracks. Sustained off-rail fixes return the display to a free GPS marker.
- **Along each candidate path:** run a two-state constant-velocity Kalman filter on `[distance, signed speed]`. Update from the projected along-track fix and receiver speed when valid. Carry the distance continuously through edge changes. Use acceleration noise so a braking train can slow down. Latch a stop after sustained low speed and small displacements. Use local `float` metres and fixed arrays; the [S3 has a single-precision FPU][fpu]. Keep projection constants, edge lengths and the spatial index in the pack.
- **At display time:** interpolate distance between timestamped states when both are available (e.g. in replay or a short delayed view). For live time beyond the latest fix, predict `s = s_fix + v × dt`. Walk the edge lengths and interpolate between polyline vertices at `s`. This takes the marker *around* a curve. Ease small same-path corrections along the track. Predictions feed only the display. At the last filtered speed, follow the connected railway and its unique planned branches. After three seconds, use a hollow marker. A measured stop, an unresolved branch or the end of track holds the marker. In open terrain, limit extrapolation to three seconds. Place the marker at the new receiver position when the signal returns.

## Keep the page still and the marker live

Use the middle half of the usable map width and height as the keep-in box. At a page change, centre the train. Keep the same pixels, labels and scale until the **filtered marker exits the box**. Prefetch before it gets there. A stationary train keeps the same page. Use 30 seconds to set the travel scale. Let the boundary crossing trigger each automatic pan.

At each pan, choose ground metres per pixel from smoothed velocity. With east/north velocity components `ve, vn` in m/s and centre-to-box-edge distances `bx, by` in pixels:

```
target_m_per_px = 30 * max(abs(ve) / bx, abs(vn) / by)
```

Clamp to the available scales and round to a nearby zoom step. Start with a 20% band around the current scale and a 5 s dwell for a change. Apply the pending zoom on the next pan. On a full 960 × 540 map, `bx = 240`, `by = 135`. At 120 km/h due east the train covers 1 km in 30 s: about **4.2 m/px**, or **8 distinct horizontal pixels/s**. Due north the same trip needs **7.4 m/px**. Use the actual map dimensions after reserving any status area. Bends and acceleration can produce earlier or later pans.

[The weather refresh path](../partial_display.cpp) converts a 4-bit canvas, paints synchronously, updates SPIFFS/NVS and clears after five partial updates. Give the live map its own display session:

- Keep a clean 1-bit basemap and a composed frame in RAM. Each costs 64,800 bytes (MSB first, set bit = black). Budget another two planes, a 4-bit pixel-state buffer and the driver's wire/DMA buffers separately. On a marker move, restore the old footprint from the base, then draw the new marker with a white outline. Include both outlines in the damage bounds. A re-used track or letter reappears intact.
- Sample the predicted pose at the measured panel cadence. Submit the newest changed pixel position or heading bucket with [`paintLater(frame)`][paint]. Use one pending pose and discard superseded poses. Dirty rectangles save **application drawing**; the pinned driver still compares a full plane and drives panel passes. A drive frame, a submitted bitmap and a settled ink transition have different durations. Count `framesCompleted()`, time convergence with `isIdle()`, and measure visible trails before setting the rate. Skip identical poses and keep disk I/O out of the marker loop.
- Start with complete pixel transitions. Count black/white changes in small screen regions. Use the highest count to schedule a clear and repaint at a page or mode change. Calibrate this ghosting threshold with a repeating marker test on the glass. Invalidate the old display snapshot once on entry. On clean exit, let the panel settle, then checkpoint once or mark the screen for a full restore. An interrupted session starts with a known clear. Preserve the separate saved weather page.

## Offline train service and trip measurements

The [Zürich–Chur ride experiment](offline-rides.md) measures the size of two real timetable extracts. It separates evidence for train identity from observed station dwell and speed. The second map row shows the candidate count during identification. It adds the train, next passenger stop, scheduled arrival and delay for a guess or a match. Touch the row to select from the ride log. Trip details shows the measured stops and full comparison.

## Delivery order and checks

The [Zürich HB–Chur pilot](../examples/field-atlas/zurich-chur/README.md) contains the first pack, host replay, GPX reference path and measured camera intervals.

1. **First milestone, entirely on the VM:** choose one corridor with a junction, a tunnel and relief. Build its pack. Feed a timestamped GNSS trace into host C++ code for the matcher, camera and 1-bit compositor. Export a replay and full-size PNGs. Use the same code on the Pro later. Compare against nearest-edge snapping on the same fixes. Record pack bytes, wrong-branch commitments, along-track error and time to reacquire.
2. **Headless acceptance:** replay a curve, parallel tracks, a grade-separated crossing, a station stop and reversal, a long gap, a walk beside the railway and a missing tile. Use synthetic paths with known truth for scoring. Check that the old marker area matches the base outside the new marker, labels fit, marker frames cause zero flash writes, and a stopped train causes zero pans. On a steady straight run target 20–45 s between pans. Bound candidate count, graph visits and scratch space on the densest tile.
3. **Bring up the Pro when connected:** use the `device-status`, `device-flash`, `device-serial`, `device-logs` and `device-reset` workflow specified in `handoff.md`. These utilities are a separate deliverable. Stage and checksum the complete build on the laptop, then flash there under a locked, detached operation ID. Use RFC2217 for application serial. Check that local logs and an in-progress flash survive tunnel loss. Bring up GNSS, SD and the display separately before combining them.
4. **Release gate on the glass:** replay the same trip through the real driver. Measure p95 fix processing time (initial target <20 ms), pan latency, peak internal RAM/PSRAM, marker steps/s, visible ghost trails and current draw. Check text bounds and the restored rails beside the marker at each zoom. Photograph a repeated pass at room and outdoor temperatures. Choose the fastest legible rate and cleaning interval from those results. Measure runtime for Train, Hike and sleeping Badge independently.

[board]: https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/tree/H752-01
[pins]: https://github.com/Xinyuan-LilyGO/T5S3-4.7-e-paper-PRO/blob/H752-01/docs/pinmap.md
[presets]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/epd_1bit_presets.h
[power]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/epd1b_power.cpp#L28-L40
[paint]: https://github.com/tonywestonuk/EPD_Painter_1bit/blob/0f1ba04814b686e5db3873351c53f197c1d17cb1/src/EPD_Painter_1bit.cpp#L1010-L1039
[extracts]: https://download.geofabrik.de/
[tags]: https://wiki.openstreetmap.org/wiki/OpenRailwayMap/Tagging
[tiles]: https://wiki.openstreetmap.org/wiki/OpenRailwayMap/API#Terms_of_use
[odbl]: https://www.openstreetmap.org/copyright
[dem]: https://dataspace.copernicus.eu/explore-data/data-collections/copernicus-contributing-missions/collections-description/COP-DEM
[hillshade]: https://gdal.org/en/stable/programs/gdaldem.html#hillshade
[names]: https://download.geonames.org/export/dump/readme.txt
[hmm]: https://www.microsoft.com/en-us/research/publication/hidden-markov-map-matching-noise-sparseness/
[online]: https://web.mit.edu/jaillet/www/general/map_matching_itsc2012-final.pdf
[review]: https://rail-research.europa.eu/wp-content/uploads/2025/02/SRC6SS-Map-matching-for-train-localisation.pdf
[rail-trials]: https://elib.dlr.de/104268/
[fpu]: https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/performance/speed.html
