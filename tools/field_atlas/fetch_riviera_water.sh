#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Fetch the three matching regional editions, then keep the references for shore and river geometry.
set -euo pipefail
export PATH="$PATH:$HOME/.local/bin"
D=${1:?Supply an input cache directory}; mkdir -p "$D"; cd "$D"
fetch() {
    local region=$1 stem u
    stem=${region##*/}-261209; u="https://download.geofabrik.de/europe/$region/$stem.osm.pbf"
    curl -fsSL --retry 3 --max-time 40 "$u.md5" -o "$stem.osm.pbf.md5"
    if [[ ! -s $stem.osm.pbf ]]; then
        curl -fsSL --retry 3 -C - --connect-timeout 10 --max-time 2000 --speed-time 80 --speed-limit 3000 "$u" -o "$stem.osm.pbf.part"
        mv "$stem.osm.pbf.part" "$stem.osm.pbf"
    fi
}
pids=(); for region in italy/nord-ovest france/provence-alpes-cote-d-azur monaco; do fetch "$region" & pids+=("$!"); done
ok=0; for pid in "${pids[@]}"; do wait "$pid" || ok=1; done; ((ok==0))
sogotf --wait --cpu shared --threads 2 --approx-execution-time 65 -- env LD_LIBRARY_PATH="${OSMIUM_LIBDIR:-${LD_LIBRARY_PATH:-}}" sh -ec '
    export OSMIUM_POOL_THREADS=1
    for stem in nord-ovest-261209 provence-alpes-cote-d-azur-261209 monaco-261209; do
        md5sum -c "$stem.osm.pbf.md5"
        osmium tags-filter "$stem.osm.pbf" w/natural=coastline w/waterway=river wr/natural=water wr/water=lake,reservoir -o "$stem-water.osm.pbf" --overwrite
    done
    osmium merge nord-ovest-261209-water.osm.pbf provence-alpes-cote-d-azur-261209-water.osm.pbf monaco-261209-water.osm.pbf -o hydro-tmp.osm.pbf --overwrite
    mv hydro-tmp.osm.pbf hydro.osm.pbf
    sha256sum *-261209.osm.pbf hydro.osm.pbf > source.sha256'
