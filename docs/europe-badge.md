<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Use the European atlas on the H752-01

The build host has **edition 8**. Its 101 objects use **2,604,013,353 bytes (2.43 GiB)**. The European window includes Britain and Ireland. The badge uses the files offline. Keep the files on the build host until the rider confirms an unmetered link.

## What the badge can use

- The flash map and the 23 field timetables supply the Swiss and Riviera routes. They retain the field train estimator and the Walensee replay.
- Beyond the field routes, the card supplies [railways](europe-rail-map.md), [terrain](europe-terrain.md), [water and names](europe-scenery.md) and [station times](station-card.md). The reader loads a small rail graph around each part of the journey. It can move the marker on this graph during short GPS gaps.
- The station search uses dated GPS measurements. After eight seconds of stillness, it looks for stations within 450 m. It distinguishes an observed arrival from a first fix on the platform. Two moving samples can establish a departure. **Trip details** shows measured dwell. A plus sign identifies a partial observation. Sleep and GPS gaps add zero measured dwell.
- The matcher keeps the first and the three most recent visits. It looks for one train that serves them in order, from five minutes early to fifteen minutes late. Tap the map footer to review the matches. Use **More matches** for the next group. A GPS gap preserves the results. At a transfer, use **Reset trip**. The saved ride summary can keep the selected or unique train name. The detailed card stop list lasts for the current ride.
- A single match or a rider selection can load a [directed route curve](route-geometry.md). For an eligible leg, two consistent GPS observations support an estimated delay between stations. The badge compares progress with a constant pace from the scheduled departure to the next arrival. `~` before the delay identifies this estimate. The curve supplies a time reference. The rail tracker supplies the marker. At other stations the badge uses the latest stop comparison.

The [dated planet file](planet-rail.md) spans 15 October 2026 to 14 October 2027. [Coverage varies by operator and date](europe-rail-map.md#what-fits). The British and Irish supplements can supply a supported recurring weekday pattern. The display marks these results **Usual**. The map stays available after the timetable dates.

## Install after the unmetered transfer

1. Save the current trip if you want its summary. Put the badge to sleep. Use a reader to copy `FIELDLOG` to private storage. Keep the original FAT32 filesystem. Allow **3 GiB free** for a first install.
2. Copy the complete `~/.cache/lily-field-atlas/europe-ride/card-ready/` directory from the build host to the computer with the reader. A portable drive also works. The directory includes `card.py`, `SHA256SUMS` and `FIELDATLAS/`. The source edition digest is `dc1e589532b2264f2a03b341037a4c228fc509a359960a37209da070fb4eaa27`.
3. Go to the local `card-ready/` directory. Set `CARD` to the actual mount point. Use Python 3.11 or later. Check the files and plan the copy.

   ```sh
   CARD=/media/card
   sha256sum -c SHA256SUMS
   python3 card.py from-edition . "$CARD" --generation 8
   ```

4. Check the destination and the data size. Then install and verify the edition.

   ```sh
   python3 card.py from-edition . "$CARD" --generation 8 --apply
   python3 card.py verify "$CARD"
   ```

   The installer verifies each changed object before it publishes the new manifest. The destination assigns its own generation. An empty destination starts at 1. The installer preserves previous objects and ride logs. Source notices are under `FIELDATLAS/credits/`.
5. Eject the card through the operating system. Insert it in the sleeping badge. Use the guarded application-only update for the matching `h752_gnss` image. The partition table, internal ride records, brightness and fine terrain stay in place.

## Check the badge at a desk

On USB, let the live map start. Send uppercase `A` in the serial console. If `SDCHECK busy` appears, wait for the receiver survey to finish. Send `A` again.

The command checks a fixed Chiasso–Como example in a separate reader. Expect one match, **S10 25117**, **Como Camerlata**, **+7 minutes**. The detached map opens at Glenfinnan. Check the railway, water, names, map scale and return control. Repeat `A` and compare `SDCHECK` and `SDTERRAIN` for cold and warm reads. Send `v` for `SDUSE` and the panel counters. Tap the location control to return to the live map. The ride recorder continues to use the receiver.

Check **Trip details**, the picker, BOOT sleep and wake on a real journey. Check the [battery report](field-power.md#measure-card-activity-on-a-ride) after the ride. Physical card latency, display appearance and current require badge measurements.

## Host checks

The host installer copied all 101 objects into a scratch directory. The verification matched every layer. A second install copied zero new objects and preserved the test log. The firmware reader opened both source generation 8 and destination generation 1.

The following checks use simulated positions and actual timetables. The host supplies the filesystem and SPI functions. Counts refer to requested object bytes. FAT reads, panel waveforms and the independent ride writer have separate costs.

| Test | Result |
| --- | --- |
| Glenfinnan / Brighton close map | 55,271 / 52,402 bytes on first draw. A repeat and a 300 m pan each used zero further sessions. |
| ICE 602, Berlin Hbf to Spandau | 12.625 km in 8 minutes. 12,025 position requests, 17 map draws, 6 local graph loads, 9 SD sessions, 594,696 bytes. |
| ICE 602, middle third of the leg | 159 estimated delays of +5 minutes from a +5 minute input. Zero further SD reads for the delay calculation. |
| London at 12:05 UTC on 10 December | 30 candidate trains. Selection from the second group worked across a reception gap. |
| Chiasso to Como on 13 December | Two observations selected S10 25117 at +7 minutes. |
| York in February 2031 | 13 candidates from the usual weekday timetable. |

The reader reserves up to 32 KiB of small index blocks and 384 KiB of payload blocks in PSRAM, plus metadata. It allocates blocks on demand. A separate cache holds FAT sectors for one read-only session. The local rail graph and journey state use about 183 KiB together on the host. A retained leg fits up to 1,025 vertices. The compressed world time-zone tree uses 28 KiB of scratch space.

To build a new source directory from [edition 7](europe-scenery.md), use a fresh destination on the same filesystem. The builder links verified source files and adds the timetable directory and stop names. Use the project Python environment with `uconv` on the path. For the host replay, install the OpenSSL and zlib development files.

```sh
D=$HOME/.cache/lily-field-atlas
PY=$D/venv/bin/python
sogotf --wait --cpu shared --threads 1 --approx-execution-time 35 -- \
  "$PY" tools/field_atlas/ride_directory.py "$D/europe-scenery/field-coast/card-ready" \
  "$D/europe-ride/rebuilt" --generation 7
sogotf --wait --cpu shared --threads 1 --approx-execution-time 120 -- \
  env PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=$HOME/.cache/ccache \
  "$PY" tests/check_unified_map.py --europe-edition "$D/europe-ride/rebuilt"
```
