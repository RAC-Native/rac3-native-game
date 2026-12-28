#!/usr/bin/env bash
# Game Speed's gate, without the game: builds and runs play_gate_test.cpp.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"${CXX:-c++}" -std=c++20 -Wall -Wextra -Werror -I "$here/../../src" "$here/play_gate_test.cpp" -o "$out/t"
"$out/t"
