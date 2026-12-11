<!-- SPDX-License-Identifier: GPL-3.0-only -->
# Zürich–Chur offline ride book

The ride meter measures motion and station stops. The timetable matcher consumes those observations. Each part works with its own inputs. The ESP32-S3 map image includes the compiled timetable. The host builds and checks it. Read the [design and measured results](../../docs/offline-rides.md).

| File | Purpose |
| --- | --- |
| `stations.csv` | Selected Swiss station IDs on the atlas line. Source: [opentransportdata.swiss](https://opentransportdata.swiss). |
| `clip.py` | Read a dated Swiss GTFS Schedule ZIP. Resolve platform IDs, apply calendars and exceptions, and export a small valid GTFS for the corridor. |
| `bundle.py` | Run Ilya Zverev's upstream encoder. Make a companion index. Decode **both** binary variants and compare every call, train number, destination and active-day mask with the source extract. |
| `match.py` | Identify candidate services from observed station events, direction, position and UTC time. Give the signed difference at the most recent matched event. |
| `field_places.py`, `station_places.hpp` | Build and search the physical passenger station index independently of the active railway. |
| `station_still.hpp`, `ride_meter.hpp` | Use measured speed and groups of raw GPS positions to measure station visits. Accumulate trip time and speed statistics. |
| `ride_record.hpp` | Encode and validate a small local summary. The caller supplies the storage and the archive acknowledgement. |
| `device_table.py`, `device_schedule.hpp` | Convert the verified GTB pairs to the flash table. Index active runs by route extent and departure time. Use the same candidate search on the Trip details and Matching trains screens. |
| `route_evidence.hpp` | Keep spaced GPS positions and stations passed at speed. A signal gap ends the current pass measurement. |
| `ride_session.hpp`, `journal.hpp` | Accumulate live readings, retain the trip across BOOT sleep and commit the last eight saved summaries. |
| `export_rides.py` | Convert the serial `j` output to local JSON. Check the record length and CRC first. |
| `observe.cpp`, `proof.py` | Feed synthetic measurements to the portable meter. Pass the resulting observations to the matcher. |

For the regional SD reader, see [Find a train from recorded stops](../../docs/station-card.md). To build its input from a large Nigiri directory or ZIP64, see [Build badge timetables from a planet export](../../docs/planet-rail.md). The SD reader uses 4 KiB pages in the completed station file. The [dated route curves](../../docs/route-geometry.md) supply positions and reference passage times between calls.

## Reproduce the experiment

Run from the repository root. Allow about 410 MiB of **host** disk space for both dated source ZIPs, plus the Python environment. The extraction streams the ZIP members. Store outputs and any personal rides outside the repository.

```sh
D="$HOME/.cache/lily-field-atlas/schedule"
REV=788995011281f07017032633312305dd975fe11f
mkdir -p "$D"
curl -fL 'https://data.opentransportdata.swiss/dataset/3d2c18f9-9ef1-463f-a249-5c67604efd74/resource/6a97d6b0-39c7-4420-89cb-81ebbd74088f/download/gtfs_fp2026_20261209.zip' -o "$D/gtfs_fp2026_20261209.zip"
curl -fL 'https://data.opentransportdata.swiss/dataset/10155d9d-5625-43a4-988c-88a69b3874ac/resource/755eb36b-6232-444c-bf18-aa6b9f5894a8/download/gtfs_fp2027_20261209.zip' -o "$D/gtfs_fp2027_20261209.zip"
(cd "$D"; sha256sum -c - <<'SUMS'
ba3c641fb6e2472d3477b870225dfa3704df400e34be19313c5864e86419b885  gtfs_fp2026_20261209.zip
5d481e87e9d778db794a23dc17989296e7a298f27ded96f3734d38ba70e6b453  gtfs_fp2027_20261209.zip
SUMS
)
curl -fL "https://codeload.github.com/Zverik/gtfs-binary/zip/$REV" -o "$D/gtb-source.zip"
unzip -qo "$D/gtb-source.zip" -d "$D"
uv venv --python 3.14 "$D/gtb314"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 6 -- \
  uv pip install --python "$D/gtb314/bin/python" "$D/gtfs-binary-$REV" 'protobuf==7.37.0' 'zstandard==0.26.0'
P="$D/gtb314/bin/python"
sogotf --wait --cpu shared --threads 1 --memory-mib 850 --approx-execution-time 95 -- \
  "$P" tools/ridebook/clip.py "$D/gtfs_fp2026_20261209.zip" "$D/2026" --start 2026-12-10 --days 3
sogotf --wait --cpu shared --threads 1 --memory-mib 850 --approx-execution-time 60 -- \
  "$P" tools/ridebook/clip.py "$D/gtfs_fp2027_20261209.zip" "$D/2027" --start 2026-12-13 --days 14
for y in 2026 2027; do
  sogotf --wait --cpu shared --threads 1 --approx-execution-time 9 -- \
    env PYTHONHASHSEED=0 "$P" tools/ridebook/bundle.py "$D/$y"
done
sogotf --wait --cpu shared --threads 1 --approx-execution-time 4 -- \
  "$P" tools/ridebook/device_table.py "$D/2026" "$D/2027"
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
sogotf --wait --cpu shared --threads 1 --approx-execution-time 3 -- \
  g++ -std=c++17 -O2 tools/ridebook/observe.cpp -o "$D/observe"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 3 -- \
  "$P" tools/ridebook/proof.py "$D/2026" "$D/observe"
```

The pinned encoder uses Python 3.14 on this VM. The pinned CLI writes raw blocks by default and uses `-c` for zstd blocks. Those options were checked against this revision. The host reads one GTB and its matching `ride.idx` for each edition. The firmware embeds the resulting `examples/field-atlas/zurich-chur/rides/corridor.rdt` in the map book. The national ZIPs, oracles and GTBs stay on the host.

## Companion index

The index uses the atlas FATL directory and little-endian records. Each section has bounds and a CRC-32. The metadata binds the index to the SHA-256 of either accepted GTB variant. A local trip ID such as `t00017` identifies one record within that edition. The host keeps the original GTFS trip ID in its oracle for audit. Use edition, service date and run together for identity.

| Section | Contents |
| --- | --- |
| META | Feed name, hash, version, coverage dates, source URL, index version and GTB hashes |
| DAY0 | UTC epoch seconds for each service day's local noon minus 12 hours. Bit zero denotes the preceding service day. |
| STAT | Swiss station ID, metres along the atlas route, latitude and longitude in millionths of a degree, and name offset |
| TRIP, STRS | Active-day mask, public train number, actual trip headsign and correction-pattern ID; shared strings |
| PIDX, CALL | One shared pattern per series of scheduled arrival offsets, seconds lost to GTB quantisation, and approximate or non-passenger call flags |

The corrections in CALL describe the **published timetable**. Measured dwell is the time between two motion events. It has its own record. The local station list remains useful after the timetable expires.

## Device table

The 40,058-byte `RDT1` file combines the two editions. Its header contains a CRC-32, the first and exclusive last UTC instants, an eight-byte edition tag and five counts. The tag is the first eight SHA-256 bytes of the joined index digests. The body contains service-day starts, 32 station anchors, 2,126 runs, shared call patterns and Latin-1 labels. Each run has an active-day mask, base time, call range and train label. Each call has a station index, passenger and time flags, and two second offsets. The compiled table represents all 14,646 selected calls. Its SHA-256 is `3d659b02be9a53a768e4af1a340672e9c449a047b1a0cd3b908bd56af5b583c7`.

The S3 reader checks bounds and CRC at startup. It keeps anchors and a 4,508-byte lookup index in RAM. The index groups runs by their endpoints and direction. It sorts each group by base time. The badge can seek a small set of run/date pairs for a fresh fix. The search uses measured stops, recent track positions and observed passes. The call flags distinguish approximate times (bit 0), passing points (bit 1) and request stops (bit 2). The Swiss pilot has regular passenger calls.

One surviving run can give an individual estimate after sustained motion. The matcher uses the published departure and arrival at either end of the leg. When several runs fit, it takes the union of their estimates at the same GPS fix and shows its minimum and maximum, rounded to minutes. A timed estimate for each surviving run is required. Measured speed, station arrivals, departures and dwell stay in the ride recorder.

The picker keeps up to 16 rows per lookup. A cursor gives access to all survivors. The total and delay range always use the full set. Refresh keeps the highlight on its run and date when available. Selection checks the live evidence again on release. The compiled timetable and saved ride format stay the same. See the [replays and SD design](../../docs/offline-rides.md#how-soon-did-it-work).

## Checks

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 3 -- \
  "$P" tests/test_ridebook.py -v
sogotf --wait --cpu shared --threads 1 --approx-execution-time 3 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  D="$HOME/.cache/lily-field-atlas/schedule"
  g++ -std=c++17 -O2 -Wall -Wextra -Werror tests/test_ride_meter.cpp -o "$D/meter-test"
  "$D/meter-test"'
```

After you [bake the portrait book](../../firmware/atlas_pro/README.md#build-and-installation), run the menu and archive checks:

```sh
sogotf --wait --cpu shared --threads 1 --approx-execution-time 8 -- sh -ec '
  export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
  D="$HOME/.cache/lily-field-atlas/menu-test"; mkdir -p "$D"
  g++ -std=c++17 -O2 -Wall -Wextra -Werror tests/test_rail_menu.cpp -o "$D/menu"
  "$D/menu" firmware/atlas_pro/book.bin "$D"
  (cd firmware/atlas_pro && ld -r -b binary book.bin -o "$D/book.o")
  g++ -std=c++17 -O2 -Wall -Wextra -Werror -Itests/atlas_fake -Itests/h752_fake \
    tests/test_rail_passage.cpp "$D/book.o" -Wl,-z,noexecstack -lz -o "$D/passage"
  "$D/passage" "$D"
  g++ -std=c++17 -O2 -Wall -Wextra -Werror tests/test_rail_identify.cpp -o "$D/identify"
  "$D/identify"
  python3 tests/test_ride_table.py -v
  python3 tests/test_ride_export.py -v'
```

The map replay uses native GNU binutils and zlib on Linux. It feeds simulated forward and reverse fixes through the firmware projection. The tests write portrait PBM previews to `$D`. The source comparison uses the two local GTFS oracles. Set `RIDEBOOK_CACHE` if you keep them in a different directory.

The tests cover identically timed stop patterns on two trains, a pass in the opposite direction, early and late departures, two events at one station, a previous-day train after midnight, calendar exceptions, DST, receiver gaps, an incomplete station stop, reset during a stop, archive failure, a truncated record and a repeated reset. The summary keeps a count of visits beyond the in-memory limit.
