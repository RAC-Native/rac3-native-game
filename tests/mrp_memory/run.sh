#!/bin/bash
# tests/mrp_memory/run.sh <build directory>: mrp_memory_test.cpp under ASan and UBSan, then under TSan (seconds; no game data)
set -euo pipefail
B=$(realpath "$1"); R=$(realpath "$(dirname "$0")/../..")
W=$(mktemp -d); trap 'rm -rf "${W:?}"' EXIT
CXX=${CXX:-g++}
# (the game's include directories, as its build compiles mrp_batch.cpp)
FLAGS=$(python3 -I - "$B/compile_commands.json" <<'P'
import json, shlex, sys
e = next(e for e in json.load(open(sys.argv[1])) if e["file"].endswith("src/mrp/mrp_batch.cpp"))
a = shlex.split(e["command"])
print(" ".join(x if x.startswith("-I") else "-isystem " + a[i + 1] for i, x in enumerate(a) if x.startswith("-I") or x == "-isystem"))
P
)
for san in address,undefined thread; do
    echo "# $san"
    # shellcheck disable=SC2086
    $CXX -std=c++20 -O1 -g -Wall -Wextra -ffp-contract=off -fsanitize=$san $FLAGS "$R/tests/mrp_memory/mrp_memory_test.cpp" "$R/src/mrp/mrp_batch.cpp" \
        "$(find "$B" "$R/third_party" "$R/engine/third_party" -name 'glad.c' 2>/dev/null | head -1)" -ldl -lpthread -o "$W/t" && ASAN_OPTIONS=detect_leaks=0 RAC3_MRP_TPL_KEEP=600 "$W/t" 2>"$W/err" ||
        { grep -v "let go$" "$W/err"; exit 1; }
done
