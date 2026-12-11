#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Run from the repository root. Supply a checked source PBF and a new host work directory.
set -eu
if [ "$#" != 7 ]; then echo "build_rail_region.sh SOURCE.pbf SOURCE_URL DIRECTORY WEST SOUTH EAST NORTH" >&2; exit 2; fi
src=$(realpath "$1"); url=$2; target=$3; shift 3
mkdir -p "$target"; out=$(realpath "$target")
: "${PYOSMIUM_PYTHON:=python3}"
export OSMIUM_POOL_THREADS="${SOGOTF_THREADS:-1}" CCACHE_DIR="${CCACHE_DIR:-$HOME/.cache/ccache}"
export PATH="/usr/lib/ccache/bin:$PATH"
# Keep the intermediate files so the caller can resume a large build.
g++ -std=c++17 -O2 -Wall -Wextra -Werror tools/field_atlas/rail_tile_encode.cpp -o "$out/encode"
if [ ! -e "$out/filter.sha256" ]; then
  osmium tags-filter "$src" w/railway=rail,narrow_gauge,light_rail,tram,subway -t -O -o "$out/rail.tmp.osm.pbf"
  mv "$out/rail.tmp.osm.pbf" "$out/rail.osm.pbf"
  sha256sum "$src" "$out/rail.osm.pbf" > "$out/filter.tmp"
  mv "$out/filter.tmp" "$out/filter.sha256"
else
  cmp "$out/filter.sha256" - <<EOF
$(sha256sum "$src" "$out/rail.osm.pbf")
EOF
fi
if [ ! -e "$out/spool" ]; then
  "$PYOSMIUM_PYTHON" tools/field_atlas/rail_spool.py "$out/rail.osm.pbf" "$out/spool" --source-url "$url" --origin "$src" --bbox "$@" > "$out/spool-report.json"
fi
# Check the original when reusing a work directory, including after an interrupted build.
python3 - "$url" "$out/spool/spool.json" "$out/filter.sha256" "$@" <<'PY'
import json,sys
d=json.load(open(sys.argv[2]));keys=[s.split()[0] for s in open(sys.argv[3])]
if (d['source_url'],d['source_sha256'],d['rail_input_sha256'],d['bbox_e5'])!=(sys.argv[1],*keys,[round(float(x)*1e5) for x in sys.argv[4:]]):
    sys.exit('Source or region changed. Use a fresh work directory.')
PY
python3 tools/field_atlas/rail_tile_pack.py "$out/spool" "$out/map.rlt" "$out/encode" > "$out/map-report.tmp.json"
mv "$out/map-report.tmp.json" "$out/map-report.json"
