#!/bin/bash
# The gate of RAC3 Native (M26, docs/native.md "The gate"): rac3's equivalent of rac1-native-game's gate_w<n>.sh. Run it from
# anywhere; it works in the repository's root. One heavy step at a time (never a build and a run together).
#
#   tools/native/gate.sh [--golden <dir>] [--out <dir>] [--preset gate|quick|levels|all] [--only t1,t2] [--no-build]
#                        [--no-oracle] [--no-guard] [--binary <path>] [--ramhash-mask <spec>]
#
# --ramhash-mask <spec>: the tours' and the guard's RAM hashes with RAC3_RAMHASH_MASK=<spec> (src/host/main.cpp: "packets" the two
# frame packet buffers; M28d: the skinning's vertex cache, which the records' skinning on worker threads leaves otherwise, is
# there), against a golden directory made with the same mask (default then scratch/native/golden_<spec>, docs/native.md)
#
# Steps, each a row of the table it prints at the end (PASS / FAIL / INFO):
#   1. preflight   memory (16 GB available, else it waits up to 30 minutes), other compilers, disk (15 GB), no game running
#   2. engine      engine/ (the submodule rac-engine, docs/architecture.md): initialised at the commit this checkout pins,
#                  unmodified, and the build not pointed at another engine (CMakeCache.txt's RAC_ENGINE_DIR empty)
#                  and no game names in the engine's code (engine/tools/checks/game_names.py, when the pin has it)
#   3. codegen     the generators' fingerprint equals the generated code's (no regeneration hides in the change)
#   4. build       the level units a build would compile at -j1, then the game and the oracle at -j2 (14 GB cap); both binaries
#                  up to date (make's dry run has nothing left)
#   5. oracle      build/tests/ovl_oracle, all batches: PASS
#   6. tours       tools/behav_trace/run_tours.py against the golden directory: per tour the behaviour trace's digest, the RAM
#                  hash of every frame and the screenshots' hashes
#   7. views       (INFO) each level's trace at the defaults against the widened view's (the game's course the same)
#   8. guard       the bridge guard on the reference run: census (its RAM hash the golden's, the census and its report not empty),
#                  and trap on the player block (it must trap)
# The traces' comparer and the census's report are the shared engine's: engine/tools/ (behav_trace/verify_trace.py, which
# run_tours.py imports; bridge/guard_report.py).
# Every game run: headless, capped at 8 GB without swap, on the integrated GPU (Mesa / the Radeon driver).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT" || exit 2
GOLDEN=scratch/native/golden
OUT=scratch/native/gate_$(date +%Y%m%d_%H%M%S)
PRESET=gate
ONLY=""
BUILD=1
ORACLE=1
GUARD=1
BIN=build/rac3-native
MASK=""
GOLDEN_SET=0
while [ $# -gt 0 ]; do
    case "$1" in
        --golden) GOLDEN=$2; GOLDEN_SET=1; shift 2 ;;
        --ramhash-mask) MASK=$2; shift 2 ;;
        --out) OUT=$2; shift 2 ;;
        --preset) PRESET=$2; shift 2 ;;
        --only) ONLY=$2; shift 2 ;;
        --no-build) BUILD=0; shift ;;
        --no-oracle) ORACLE=0; shift ;;
        --no-guard) GUARD=0; shift ;;
        --binary) BIN=$2; shift 2 ;;
        *) echo "gate.sh: unknown argument $1"; exit 2 ;;
    esac
done
MASKSET=()
if [ -n "$MASK" ]; then
    MASKSET=(--set "RAC3_RAMHASH_MASK=$MASK")
    [ $GOLDEN_SET = 0 ] && GOLDEN=scratch/native/golden_$MASK
fi
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.json
export __GLX_VENDOR_LIBRARY_NAME=mesa
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json
export RAC3_HEADLESS=1
export RAC3_VIEW_RUNS=2  # (the widened view's exact run: the goldens' memory; the player's is the once run, src/render/view_widen.h)
ulimit -c 0  # (the trap test aborts: no core file)
mkdir -p "$OUT"
LOG=$OUT/gate.log
: > "$LOG"
ROWS=()
row() { ROWS+=("$(printf '%-10s %-5s %s' "$1" "$2" "$3")"); echo "[gate] $1 $2 $3" | tee -a "$LOG"; }
t_start=$(date +%s)
secs() { echo $(( $(date +%s) - $1 ))s; }

# 1. preflight
t0=$(date +%s)
waited=0
while [ "$(free -g | awk '/^Mem:/ {print $7}')" -lt 16 ] && [ $waited -lt 1800 ]; do sleep 30; waited=$((waited + 30)); done
avail=$(free -g | awk '/^Mem:/ {print $7}')
disk=$(df --output=avail -BG / | tail -1 | tr -dc 0-9)
cc=$(pgrep -c cc1plus || true)
if pgrep -x rac3-native > /dev/null; then row preflight FAIL "another rac3-native is running"; exit 3; fi
if [ "$disk" -lt 15 ]; then row preflight FAIL "disk ${disk} GB free (< 15)"; exit 4; fi
if [ "$avail" -lt 16 ]; then row preflight FAIL "memory ${avail} GB available after waiting ${waited}s"; exit 5; fi
row preflight PASS "memory ${avail} GB, disk ${disk} GB, other compilers ${cc}, waited ${waited}s"

# 2. the engine: the submodule as this checkout pins it, clean, no RAC_ENGINE_DIR override, no game names in its code
es=$(git submodule status engine 2>/dev/null)
ec=$(echo "$es" | cut -c2- | awk '{print $1}')
edirty=$(git -C engine status --porcelain 2>/dev/null | wc -l)
eover=$(sed -n 's/^RAC_ENGINE_DIR:[A-Z]*=\(.*\)$/\1/p' build/CMakeCache.txt 2>/dev/null)
if [ -z "$es" ]; then row engine FAIL "engine/ is not a submodule of this checkout"
elif [ "${es:0:1}" != " " ]; then row engine FAIL "engine/ ${ec:0:12}: not the pinned commit, or not initialised (git submodule status: '${es:0:1}')"
elif [ "$edirty" != 0 ]; then row engine FAIL "engine/ ${ec:0:12} has $edirty local changes"
elif [ -n "$eover" ]; then row engine FAIL "the build uses RAC_ENGINE_DIR=$eover, not engine/"
elif [ -f engine/tools/checks/game_names.py ] && ! enames=$(python3 engine/tools/checks/game_names.py engine 2>&1); then
    row engine FAIL "engine/ ${ec:0:12}: $(echo "$enames" | tail -1) (engine/tools/checks/game_names.py)"
else row engine PASS "engine/ at ${ec:0:12} ($(git -C engine log -1 --format=%cs 2>/dev/null)), pinned, clean, no RAC_ENGINE_DIR, no game names in its code"; fi

# 3. codegen fingerprint
fp_now=$(python3 tools/codegen/generate_all.py --code-inputs 2>/dev/null | head -1)
fp_gen=$(sed -n 's/^set(RAC3_CODEGEN_FINGERPRINT "\([0-9a-f]*\)").*/\1/p' assets/generated/src/generated_sources.cmake 2>/dev/null)
if [ -n "$fp_now" ] && [ "$fp_now" = "$fp_gen" ]; then row codegen PASS "fingerprint ${fp_now:0:12} (the generated code's)"
else row codegen FAIL "fingerprint ${fp_now:0:12} != generated ${fp_gen:0:12}: a regeneration is needed"; fi

# 4. build
if [ $BUILD = 1 ]; then
    t0=$(date +%s)
    if [ "$cc" -gt 0 ]; then echo "[gate] note: $cc other compilers running" | tee -a "$LOG"; fi
    # the level units a build would compile (make's dry run), built first one at a time (~10 GB each); level 1 is rac3_game's
    stale=$(make -C build -n rac3-native ovl_oracle 2>/dev/null | grep -oE "Building CXX object [^ ]*level[0-9]+\.cpp\.o" | grep -oE "level[0-9]+" | sort -u)
    goals=""
    for l in $stale; do [ "$l" = level1 ] && goals="$goals rac3_game" || goals="$goals rac3_$l"; done
    : > "$OUT/build_levels.log"; b1=0
    if [ -n "$goals" ]; then
        echo "[gate] level units to compile:$goals" | tee -a "$LOG"
        systemd-run --user --scope -q -p MemoryMax=14G make -C build -j1 $goals > "$OUT/build_levels.log" 2>&1
        b1=$?
    fi
    systemd-run --user --scope -q -p MemoryMax=14G make -C build -j2 rac3-native ovl_oracle > "$OUT/build.log" 2>&1
    b2=$?
    errs=$(cat "$OUT/build_levels.log" "$OUT/build.log" | grep -c "error:\|\*\*\*")
    warns=$(cat "$OUT/build_levels.log" "$OUT/build.log" | grep -c "warning:")
    compiled=$(cat "$OUT/build_levels.log" "$OUT/build.log" | grep -c "Building")
    # (both binaries up to date: make's dry run has nothing left to compile or link)
    left=$(make -C build -n rac3-native ovl_oracle 2>/dev/null | grep -cE "Building|Linking")
    fresh=0; [ "$left" = 0 ] && [ -e build/rac3-native ] && [ -e build/tests/ovl_oracle ] && fresh=1
    if [ $b1 = 0 ] && [ $b2 = 0 ] && [ "$errs" = 0 ] && [ $fresh = 1 ]; then
        row build PASS "$compiled objects compiled, $warns warnings, both binaries up to date ($(secs $t0))"
    else
        row build FAIL "exit $b1/$b2, $errs errors, fresh $fresh ($OUT/build*.log)"
        printf '%s\n' "${ROWS[@]}"; exit 1
    fi
else
    row build INFO "skipped (--no-build)"
fi

# 5. the oracle
if [ $ORACLE = 1 ]; then
    t0=$(date +%s)
    systemd-run --user --scope -q -p MemoryMax=8G -p MemorySwapMax=0 timeout 7200 build/tests/ovl_oracle > "$OUT/oracle.log" 2>&1
    oe=$?
    oks=$(grep -c " ok (" "$OUT/oracle.log")
    if [ $oe = 0 ] && tail -3 "$OUT/oracle.log" | grep -q "^PASS"; then row oracle PASS "all batches, $oks checks ok ($(secs $t0))"
    else row oracle FAIL "exit $oe, $oks checks ok, $(tail -1 "$OUT/oracle.log" | cut -c1-80) ($OUT/oracle.log)"; fi
else
    row oracle INFO "skipped (--no-oracle)"
fi

# 6. the tours against the goldens
t0=$(date +%s)
if [ ! -d "$GOLDEN" ]; then row tours FAIL "no golden directory $GOLDEN (docs/native.md: capturing the goldens)"; else
    sel=(--preset "$PRESET"); [ -n "$ONLY" ] && sel=(--only "$ONLY")
    python3 tools/behav_trace/run_tours.py --binary "$BIN" --out-dir "$OUT/tours" --compare-dir "$GOLDEN" "${sel[@]}" "${MASKSET[@]}" > "$OUT/tours.log" 2>&1
    te=$?
    sed -n '/^tour .*result/,$p' "$OUT/tours.log" | tee -a "$LOG"
    np=$(grep -c "^[a-z0-9_]* *PASS" "$OUT/tours.log"); nf=$(grep -c "^[a-z0-9_]* *FAIL" "$OUT/tours.log")
    if [ $te = 0 ]; then row tours PASS "$np tours: trace, RAM hash${MASK:+ (mask $MASK)} and shots as the goldens ($(secs $t0))"
    else row tours FAIL "$nf of $((np + nf)) tours differ or failed ($OUT/tours.log)"; fi
    # 7. defaults against the widened view (informative: the widened picture read back can change the game's state)
    same=0; diff=0; dl=""
    for d in "$OUT"/tours/*_d.r1bd; do
        [ -e "$d" ] || continue
        w=${d%_d.r1bd}_w.r1bd; [ -e "$w" ] || continue
        if python3 engine/tools/behav_trace/verify_trace.py "$d" "$w" > /dev/null 2>&1; then same=$((same + 1)); else diff=$((diff + 1)); dl="$dl $(basename "${d%_d.r1bd}")"; fi
    done
    row views INFO "defaults vs widened: $same traces the same, $diff differ${dl:+ (}${dl# }${dl:+)}"
fi

# 8. the bridge guard
if [ $GUARD = 1 ] && [ -d "$GOLDEN" ] && [ -e "$GOLDEN/ref_d.hash" ]; then
    t0=$(date +%s)
    python3 tools/behav_trace/run_tours.py --binary "$BIN" --out-dir "$OUT/guard" --compare-dir "$GOLDEN" --only ref_d --timeout 3600 \
        --set RAC3_BRIDGE_GUARD=census:"$ROOT/$OUT/guard/census.bin" --set RAC3_BRIDGE_RANGES=all "${MASKSET[@]}" > "$OUT/guard_census.log" 2>&1
    ge=$?
    counted=$(python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(0x400); print(struct.unpack_from('<Q',d,0x3f8)[0])" "$OUT/guard/census.bin" 2>/dev/null || echo 0)
    python3 engine/tools/bridge/guard_report.py census "$OUT/guard/census.bin" --binary "$BIN" > "$OUT/guard_report.txt" 2> "$OUT/guard_report.err"
    fns=$(($(wc -l < "$OUT/guard_report.txt") - 1))
    if [ $ge = 0 ] && [ "$counted" -gt 0 ] && [ $fns -gt 0 ]; then row guard PASS "census on ref_d: trace, RAM hash and shots as the goldens; $counted accesses, $fns (range, function) rows ($(secs $t0))"
    else row guard FAIL "census run exit $ge, $counted accesses counted, $fns rows in the report ($OUT/guard_census.log, guard_report.err)"; fi
    rm -f "$OUT/guard/census.bin"
    t0=$(date +%s)
    env RAC3_BRIDGE_GUARD=trap RAC3_BRIDGE_RANGES=player RAC3_FRAMES=3000 \
        systemd-run --user --scope -q -p MemoryMax=8G -p MemorySwapMax=0 timeout 600 "$BIN" > "$OUT/guard_trap.log" 2>&1
    if grep -q "\[bridge-guard\] TRAP:.*range player" "$OUT/guard_trap.log"; then row guard PASS "trap on the player block: trapped ($(grep -m1 'TRAP:' "$OUT/guard_trap.log" | cut -c16-60)...)"
    else row guard FAIL "trap on the player block: no trap ($OUT/guard_trap.log)"; fi
    rm -f shot_*.ppm screenshot.ppm
else
    row guard INFO "skipped"
fi

echo
echo "RAC3 Native gate: $(git rev-parse --short HEAD) $(git rev-parse --abbrev-ref HEAD), binary $(sha1sum < "$BIN" | cut -c1-12), golden $GOLDEN, $(secs $t_start)"
printf '%s\n' "${ROWS[@]}" | tee -a "$LOG"
if printf '%s\n' "${ROWS[@]}" | grep -q "^[a-z]* *FAIL"; then echo "GATE: FAIL" | tee -a "$LOG"; exit 1; fi
echo "GATE: PASS" | tee -a "$LOG"
