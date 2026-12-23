#!/bin/bash
# run.sh [level...]: the pairs of tie packets the run-time matcher cannot tell by their shape alone, per level (docs/rendering.md)
set -e
here=$(cd "$(dirname "$0")" && pwd); r=$here/../..; d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
g++ -std=c++20 -O1 -I"$r/src" -I"$r/engine/src" -I"$r" "$here/tie_twins.cpp" "$r/engine/src/rac/formats/world_asset.cpp" -o "$d/tie_twins"
for l in ${@:-$(seq 1 55)}; do w=$r/assets/generated/mrp/world/level$l/world.mrpw; [ -f "$w" ] && echo "level $l: $("$d/tie_twins" "$w" | tail -n 1)"; done
