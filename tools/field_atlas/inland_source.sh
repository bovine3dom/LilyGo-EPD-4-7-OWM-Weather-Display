#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Extract the inland vector source for a future close layer. This host job uses local files only.
set -eu
src=$(realpath "$1"); out=$(realpath -m "$2"); expected=$3
case "$expected" in *[!0-9a-f]*|'') exit 2;; esac; test "${#expected}" = 64
mkdir -p "$out"
if [ -e "$out/water.sha256" ]; then (cd "$out" && sha256sum -c water.sha256); exit; fi
printf '%s  %s\n' "$expected" "$src" | sha256sum -c -
export OSMIUM_POOL_THREADS=1
osmium tags-filter "$src" wr/natural=water wr/water=lake,reservoir,river,oxbow,lagoon,pond,canal,basin wr/waterway=riverbank w/waterway=river -t -O -o "$out/inland.tmp.osm.pbf"
osmium fileinfo -e -j "$out/inland.tmp.osm.pbf" > "$out/water-objects.tmp.json"
# Keep all relation members and their node locations for polygon assembly on the VM.
mv "$out/inland.tmp.osm.pbf" "$out/inland.osm.pbf"; mv "$out/water-objects.tmp.json" "$out/water-objects.json"
(cd "$out" && { printf '%s  %s\n' "$expected" "$src"; sha256sum inland.osm.pbf; } > water.tmp && mv water.tmp water.sha256)
