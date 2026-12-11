# Build and replay a field atlas

The [Zürich HB–Chur pilot](../../examples/field-atlas/zurich-chur/README.md) includes the map and ready-to-view images. Use the following commands at the repository root to reproduce the replay. The commands use the VM's job scheduler. On another Linux host run the command that follows `--` directly.

## Replay the supplied pack

Use Python 3.12, a C++17 compiler and zlib development headers. Keep the work files in a cache directory.

```sh
C="$HOME/.cache/lily-field-atlas"
T=tools/field_atlas
A=examples/field-atlas/zurich-chur
mkdir -p "$C"
uv venv --python 3.12 "$C/venv"
uv pip install --python "$C/venv/bin/python" -r "$T/requirements-replay.txt"
P="$C/venv/bin/python"
export PATH=/usr/lib/ccache/bin:$PATH CCACHE_DIR=/home/olie/.cache/ccache
export OPENBLAS_NUM_THREADS=1
sogotf --wait --cpu shared --threads 1 --approx-execution-time 6 -- \
  g++ -std=c++17 -O2 "$T/replay.cpp" -lz -o "$C/atlas"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 12 -- \
  "$P" "$T/demo.py" "$A/trip.atlas" --runner "$C/atlas" --work "$C/replay" --output "$C/preview"
```

Open `preview/overview.png` and `preview/walensee.gif` in the cache directory. Add `--reverse` to `demo.py` for Chur to Zürich HB. Use a separate output directory to keep both trips. After the dependencies are installed, replay works offline.

`simulate.py` writes two separate files. `gnss.csv` contains the observations. `truth.csv` contains the reference for scoring. To replay your own observations, run `atlas replay PACK GNSS.csv HZ`. The CSV header is `t,lon,lat,speed,course,sigma`. Use seconds since start in increasing order, WGS84 degrees, speed in m/s, course clockwise from north, and estimated position error in metres. Leave a time gap when the receiver loses its fix. The output is a stream of poses and camera centres in local metres. Add `--itinerary` after `HZ` to supply the planned line to the matcher. Add `--itinerary --stats-only` to `demo.py` to reproduce the badge comparison in a separate output directory. Both runs use the same observations. Keep personal traces in the cache directory.

`tracker.hpp` keeps six candidate segments. It scores fix distance, course and connected travel distance, with at most 64 graph visits per fix. A two-state distance/speed filter predicts along each candidate. In rail mode the display predictor follows curves at the last filtered speed through a GPS gap. It can take a unique planned branch provisionally. A measured stop, an unresolved fork or the end of track holds the marker. After three seconds the marker is hollow. In free space, extrapolation lasts up to three seconds. A measured turn onto another branch takes priority. A course-aligned train can acquire the planned rail from up to 150 m and retain it within 240 m. A wide acquisition requires two connected fixes. The matcher retains a stable window bias during a station stop and releases the marker when the traveller walks away. The north-up camera uses the middle half of the 960 × 504 map as the keep-in box. It changes scale at a pan. `ink.hpp` restores the old marker area from a separate 64,800-byte base plane. The GNSS input rate, display clock and eventual panel drive rate are independent.

The host adapter loads the graph into RAM and builds adjacency once. Python draws the static page and places labels. The C++ tracker, camera and 1-bit marker code run on a host. The [first Pro firmware](../../firmware/atlas_pro/README.md) uses the same tracker and 64-heading marker with rotated portrait pages in application flash. The portrait camera and the north-up replay camera have separate geometry. The host checks both. Optical timing tests use the Pro.

## Rebuild the map from source

Allow about 700 MiB for downloads and several GiB of host RAM for the PBF pass. Use the variables above. `fetch.py` checks SHA-256 against the supplied pack and resumes partial transfers. The published GeoNames country file changes daily. Use the cached snapshot for identical bytes. Add `--latest-places` to accept a newer country file; the builder records its date and hash.

```sh
uv pip install --python "$P" -r "$T/requirements-build.txt"
"$P" "$T/fetch.py" "$C"
sogotf --wait --cpu shared --threads 2 --memory-mib 3500 --approx-execution-time 60 -- \
  env OSMIUM_POOL_THREADS=1 "$P" "$T/extract.py" "$C"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 12 -- \
  "$P" "$T/build.py" "$C" "$C/trip.atlas"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 8 -- \
  "$P" "$T/scenery.py" "$C" "$C/trip.atlas" "$C/scenery.npz"
sogotf --wait --cpu shared --threads 1 --approx-execution-time 8 -- \
  env FIELD_ATLAS_RUNNER="$C/atlas" "$P" tests/test_field_atlas.py -v
```

The extractor retains OSM node identity and clips to whole 2,048 m tiles around the guide corridor. The builder keeps crossings on separate levels when the source ways have separate nodes. It selects a continuous standard-gauge reference by routing through the control points. The graph permits both directions. The reference supplies simulation, the portrait camera and the optional itinerary prior. The separate `scenery.npz` supplies the portrait terrain view. It contains a 96 m elevation grid and named summits. The builder checks the source tile and gazetteer hashes before use. To bake the map in firmware, use `trip.atlas` and `scenery.npz` as described in the [Pro build instructions](../../firmware/atlas_pro/README.md#build-and-installation).

## Pack layout (FATL v1)

All numbers are little endian. The header is `FATL`, a 16-bit version and a 16-bit section count. Each 16-byte directory entry contains a four-byte tag, a byte offset, a byte length and CRC-32. Coordinates are signed integer metres from a local origin. North is positive Y. See [the reader](pack.py) and [the builder](build.py) for record definitions.

| Section | Contents |
| --- | --- |
| `META`, `PROJ` | JSON provenance, credits and control points; four doubles for origin longitude, latitude and metres per degree |
| `VERT`, `EDGE` | Shared graph vertices; pairs of 32-bit vertex IDs and an 8-bit style flag (tunnel, service, light rail, narrow gauge) |
| `BINS`, `EIDS` | 512 m search bins and their references to edges |
| `RIDE` | Ordered vertex IDs of the reference path, for the simulator and GPX export |
| `LABL`, `TEXT` | Label positions, type, priority and offsets into a shared UTF-8 string table |
| `WATR` | Closed, simplified lake rings and islands |
| `TIDX`, `TERR` | Indexed 64 × 64 blocks of 2-bit shade classes, north row first; each block uses the smaller of raw bytes and byte runs |

The PNGs and GIF are host previews. The `.atlas` file contains all map layers used during replay. Keep the [data notices](../../examples/field-atlas/zurich-chur/README.md#data-and-credits) with copies of the pack or the previews.
