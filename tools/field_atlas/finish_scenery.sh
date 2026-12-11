#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Finish a host edition after the local name and OSM ocean indexes are ready. Keep the rider's link idle.
set -eu
w=$(realpath "$1"); baseline=$(realpath "$2"); py=$3; out=$w/field-coast; root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd); cd "$root"
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 CCACHE_DIR=${CCACHE_DIR:-$HOME/.cache/ccache} PATH=/usr/lib/ccache/bin:$PATH
test -s "$out/names.json"; test -s "$out/ocean.json"; test -s "$w/europe.esc"; test -s "$out/names.sqlite"
if [ "${4:-}" != --worker ]; then
    seconds=420; test -s "$out/ocean-regional.json" || seconds=1150
    exec sogotf --wait --cpu shared --threads 1 --memory-mib 1800 --approx-execution-time "$seconds" -- sh "$root/tools/field_atlas/finish_scenery.sh" "$w" "$baseline" "$py" --worker
fi
if [ ! -s "$out/ocean-regional.json" ]; then
    PYTHONPATH="$w/sources/pyshp:${PYTHONPATH:-}" "$py" tools/field_atlas/europe_coast.py "$w/sources" "$out/ocean-regional.sqlite" --metres 24 > "$out/ocean-regional.json.tmp"
    mv "$out/ocean-regional.json.tmp" "$out/ocean-regional.json"
fi
(cd firmware/atlas_pro && ld -r -b binary book_flash.bin -o "$out/book.o")
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread -DH752_RAIL_BOOK -Itests/atlas_fake -Itests/h752_fake tests/scenery_probe.cpp "$out/book.o" -lz -lcrypto -o "$out/probe"
"$py" tests/check_card_scenery.py "$out/probe"
"$py" tools/field_atlas/europe_scenery.py "$w/sources" "$out/names.sqlite" "$out/europe.esc" --osm-coast "$out/ocean.sqlite" --regional-coast "$out/ocean-regional.sqlite" > "$out/scenery.json"
"$py" tests/check_europe_scenery.py "$baseline" "$out/europe.esc" "$out/probe" "$out/views" > "$out/view-checks.json"
"$py" tests/check_shore_precision.py firmware/atlas_pro/lakes.bin "$w/europe.esc" "$out/europe.esc" > "$out/shore-check.json"
"$py" tools/field_atlas/stage_scenery.py "$baseline" "$out" > "$out/edition.json"
