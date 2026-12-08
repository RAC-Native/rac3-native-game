#!/usr/bin/env python3
"""Run rac3-native's deterministic headless tours with the behaviour trace, the RAM hash and screenshots (M26, docs/native.md).

rac1-native-game's tool (native/1.0, tools/behav_trace/run_tours.py at 9fa51610) adapted to RAC3: its tours are the reference
run (docs/status.md), the tour of level 1 to frame 20,000 (into level 2) and the level warps (the debug menu's level exit at
frame 3100, the pause menu opened and closed), each with the defaults (d) and with the widened view at 1920 x 1080 Enhanced
(w). Each run records, in <out-dir>:
  <tour>.r1bd    the behaviour trace's digest (R1BD v1 text, verify_trace.py; the .r1bt itself deleted unless --keep-traces)
  <tour>.hash    the RAM hash of every frame (RAC3_RAMHASH)
  <tour>.shots   the screenshots' sha1s (the PPMs deleted)
  <tour>.log     the game's output
With --compare-dir the three are compared with a golden directory's and a table is printed (PASS / FAIL per tour and part).

Every run: headless, capped (systemd-run --user --scope -p MemoryMax=8G -p MemorySwapMax=0), on the integrated GPU (Mesa's
OpenGL, Vulkan's Radeon driver only), one at a time (refused while another rac3-native runs), from the repository's root.

Usage:
  run_tours.py --out-dir <dir> [--binary build/rac3-native] [--preset gate|quick|levels|all] [--only t1,t2] [--list]
               [--compare-dir <golden>] [--keep-traces] [--no-trace] [--no-ramhash] [--set VAR=value ...]
  run_tours.py --compare-only --out-dir <dir> --compare-dir <golden> [--preset ..] [--no-trace]   two directories compared, no run
  run_tours.py --compact --out-dir <golden> --preset all     a golden's RAM hash files made small (the MBs every 100 frames)
"""

from __future__ import annotations

import argparse
import hashlib
import glob
import os
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "../.."))
sys.path.insert(0, os.path.join(ROOT, "engine/tools/behav_trace"))  # (the shared engine's, stage A3)
import verify_trace  # noqa: E402

# ---- the inputs (from the earlier milestones' proof scripts, scratch/pads.txt and scratch/play/t5env.sh) ----
# The reference run's pad script (docs/status.md, "The reference run"): the splash, the main menu's NEW GAME, "No" to the save
# file, "Continue anyway", START through the cinematics; level 1 from about frame 2950.
REF_PADS = ("1350:start,1356:-,1550:down,1556:-,1650:cross,1656:-,1750:triangle,1756:-,1950:cross,1956:-,2050:start,2056:-,"
            "2150:start,2156:-,2250:start,2256:-,2350:start,2356:-,2450:start,2456:-,2550:start,2556:-")
# The tour: the walk to the Shock Blaster's trigger by the autopilot, then teleports along level 1's route (RAC3_POKE of the
# player's position 0x1a4c60.., three frames each), circle pressed every 24 frames, the level's end trigger; level 2 from 19,191.
TOUR_AUTOPILOT = "2900-3550:376/124;388/127;384/137"
TOUR_TELEPORTS = [(4250, 383, 171, 88), (5050, 367, 205, 87), (5850, 337, 251, 77), (6650, 353, 294, 79), (7450, 377, 313, 81),
                  (8250, 421, 358, 82), (9050, 470.6, 375.6, 89), (10050, 395, 400, 85), (12650, 277, 397, 89)]
# The level warps: the debug menu's level exit at 3100, then the pause menu opened and closed twice
LEVEL_PADS = "3600:start,3606:-,3800:start,3806:-,4000:start,4006:-,4200:start,4206:-"
# The story levels (15, 25, 37 and 38 are empty slots: docs/status.md M11)
ALL_LEVELS = [n for n in range(2, 37) if n not in (15, 25)]
GATE_LEVELS = [2, 3, 8, 20, 31]
# The widened view as the earlier milestones' proofs set it: Enhanced, 1920 x 1080, 16:9, full resolution
WIDENED = "graphics 1,window 1920 1080,aspect 2,render_scale 100"
# A fixed clock (sceCdReadClock: level 16 reads it; two runs started at other times would differ, docs/status.md M11)
CLOCK = "1762400000"
# Only the integrated GPU (docs/native.md: the discrete card is never used)
GPU_ENV = {
    "VK_DRIVER_FILES": "/usr/share/vulkan/icd.d/radeon_icd.json",
    "__GLX_VENDOR_LIBRARY_NAME": "mesa",
    "__EGL_VENDOR_LIBRARY_FILENAMES": "/usr/share/glvnd/egl_vendor.d/50_mesa.json",
}


def tour_teleports() -> str:
    return ",".join(f"{f}-{f + 2}:1a4c60={x:.2f};1a4c64={y:.2f};1a4c68={z:.2f}" for f, x, y, z in TOUR_TELEPORTS)


def pulses(a: int, b: int, period: int, width: int, button: str) -> str:
    return ",".join(f"{f}:{button},{f + width}:-" for f in range(a, b, period))


@dataclass(frozen=True)
class Tour:
    name: str
    frames: int
    shots: str
    env: Dict[str, str] = field(default_factory=dict)


def build_tours() -> List[Tour]:
    base: List[Tuple[str, int, str, Dict[str, str]]] = [
        ("ref", 4000, "300,1649,2950,3500,4000", {"RAC3_PAD_SCRIPT": REF_PADS}),
        ("tour", 20000, "5000,9000,13000,17000,20000", {
            "RAC3_PAD_SCRIPT": REF_PADS + "," + pulses(4240, 12600, 24, 8, "circle"),
            "RAC3_POKE": tour_teleports(), "RAC3_AUTOPILOT": TOUR_AUTOPILOT}),
    ]
    for n in ALL_LEVELS:
        base.append((f"l{n}", 5400, "3900,4250,4400" if n == 8 else "3900,4400", {
            "RAC3_PAD_SCRIPT": REF_PADS + "," + LEVEL_PADS, "RAC3_DEBUG_TOOLS": "1", "RAC3_DEVMENU_DO": f"3100:level:{n}"}))
    tours: List[Tour] = []
    for name, frames, shots, env in base:
        for view in ("d", "w"):
            e = dict(env)
            if view == "w":
                e["RAC3_GRAPHICS"] = WIDENED
            tours.append(Tour(f"{name}_{view}", frames, shots, e))
    return tours


PRESETS = {
    "gate": [f"{t}_{v}" for t in ["ref", "tour"] + [f"l{n}" for n in GATE_LEVELS] for v in ("d", "w")],
    "quick": ["ref_d", "l2_d"],
    "levels": [f"l{n}_d" for n in ALL_LEVELS],
}


def select_tours(all_tours: List[Tour], preset: str, only_csv: Optional[str]) -> List[Tour]:
    by_name = {t.name: t for t in all_tours}
    if only_csv:
        names = [x.strip() for x in only_csv.split(",") if x.strip()]
    elif preset == "all":
        names = [t.name for t in all_tours]
    else:
        names = PRESETS[preset]
    missing = [n for n in names if n not in by_name]
    if missing:
        raise SystemExit(f"error: unknown tours {missing} (--list shows them)")
    return [by_name[n] for n in names]


def free_gb(path: str) -> float:
    st = os.statvfs(path)
    return st.f_bavail * st.f_frsize / 2 ** 30


def game_running() -> bool:
    return subprocess.run(["pgrep", "-x", "rac3-native"], capture_output=True).returncode == 0


def run_one(t: Tour, out_dir: str, binary: str, trace: bool, ramhash: bool, extra: Dict[str, str],
            keep_traces: bool, timeout: int) -> Tuple[bool, float, str]:
    """One run; True when the game ended normally (its frames reached) and the files are there."""
    stem = os.path.join(out_dir, t.name)
    for ext in (".r1bt", ".r1bd", ".hash", ".shots", ".log"):
        if os.path.exists(stem + ext):
            os.remove(stem + ext)
    for f in glob.glob(os.path.join(ROOT, "shot_*.ppm")):
        os.remove(f)
    env = dict(os.environ)
    env.update(GPU_ENV)
    env.update({"RAC3_HEADLESS": "1", "RAC3_FRAMES": str(t.frames), "RAC3_SHOTS": t.shots, "RAC3_CLOCK": CLOCK})
    env.update(t.env)
    if trace:
        env["RAC3_BEHAV_TRACE"] = stem + ".r1bt"
    if ramhash:
        env["RAC3_RAMHASH"] = "1"
        env["RAC3_RAMHASH_FILE"] = stem + ".hash"
    env.update(extra)
    cmd = ["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=8G", "-p", "MemorySwapMax=0",
           "timeout", str(timeout), os.path.abspath(binary)]
    t0 = time.monotonic()
    with open(stem + ".log", "w") as log:
        proc = subprocess.run(cmd, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
    dt = time.monotonic() - t0
    shots = []
    for f in sorted(glob.glob(os.path.join(ROOT, "shot_*.ppm")), key=lambda p: int(os.path.basename(p)[5:-4])):
        with open(f, "rb") as fh:
            data = fh.read()
        shots.append(f"{os.path.basename(f)[:-4]} {hashlib.sha1(data).hexdigest()} {len(data)}")
        os.remove(f)
    if os.path.exists(os.path.join(ROOT, "screenshot.ppm")):
        os.remove(os.path.join(ROOT, "screenshot.ppm"))
    with open(stem + ".shots", "w") as fh:
        fh.write("".join(s + "\n" for s in shots))
    note = f"exit {proc.returncode}"
    ok = proc.returncode == 0
    if trace:
        if os.path.exists(stem + ".r1bt") and os.path.getsize(stem + ".r1bt") > 16:
            try:
                n = verify_trace.write_digest(stem + ".r1bt", stem + ".r1bd")
                note += f", trace {n} frames ({os.path.getsize(stem + '.r1bt') / 2 ** 20:.0f} MiB)"
            except ValueError as e:
                ok = False
                note += f", trace unreadable: {e}"
            if not keep_traces:
                os.remove(stem + ".r1bt")
        else:
            ok = False
            note += ", no trace"
    return ok, dt, note


def read_hash(path: str) -> Dict[int, List[str]]:
    """frame -> [the whole RAM's hash, then the MBs' (absent in a golden's compacted lines)]"""
    d: Dict[int, List[str]] = {}
    with open(path, errors="replace") as f:
        for line in f:
            p = line.split()
            if len(p) >= 3 and p[0] == "[ramhash]" and p[1].isdigit():
                d[int(p[1])] = p[2:]
    return d


def compare_hash(a_path: str, b_path: str) -> Tuple[bool, str]:
    a, b = read_hash(a_path), read_hash(b_path)
    if not a or not b:
        return False, f"missing ({len(a)}/{len(b)} lines)"
    diff = [f for f in sorted(set(a) | set(b)) if f not in a or f not in b or a[f][0] != b[f][0]]
    if not diff:
        return True, f"same ({len(a)} frames)"
    mbs = ""
    for f in diff:  # (the first differing frame both sides have the MBs of)
        if f in a and f in b and len(a[f]) > 1 and len(b[f]) > 1:
            mbs = f", MBs " + ",".join(str(i - 1) for i in range(1, min(len(a[f]), len(b[f]))) if a[f][i] != b[f][i]) + f" at {f}"
            break
    return False, f"DIFFER ({len(diff)} of {len(a)}/{len(b)} frames, first {diff[0]}{mbs})"


def compact_hash(path: str, every: int = 100) -> None:
    """a golden's RAM hash file made small: the whole RAM's hash every frame, the MBs' every `every` frames"""
    out = []
    with open(path, errors="replace") as f:
        for line in f:
            p = line.split()
            if len(p) >= 3 and p[0] == "[ramhash]" and p[1].isdigit():
                out.append(" ".join(p if int(p[1]) % every == 0 else p[:3]))
    with open(path + ".tmp", "w") as f:
        f.write("".join(l + "\n" for l in out))
    os.replace(path + ".tmp", path)


def compare_shots(a_path: str, b_path: str) -> Tuple[bool, str]:
    def rd(p: str) -> Dict[str, str]:
        with open(p) as f:
            return {l.split()[0]: l.split()[1] for l in f if l.strip()}
    a, b = rd(a_path), rd(b_path)
    if not a:
        return False, "no golden shots"
    diff = sorted(k for k in set(a) | set(b) if a.get(k) != b.get(k))
    return (True, f"same ({len(a)})") if not diff else (False, "DIFFER " + " ".join(diff))


def compare_one(name: str, golden: str, out_dir: str, trace: bool, ramhash: bool) -> List[Tuple[str, bool, str]]:
    rows: List[Tuple[str, bool, str]] = []
    g, c = os.path.join(golden, name), os.path.join(out_dir, name)
    if trace:
        if os.path.exists(g + ".r1bd") and os.path.exists(c + ".r1bd"):
            ok, msg = verify_trace.compare_files(g + ".r1bd", c + ".r1bd", 0.0, 3)
            rows.append(("trace", ok, msg))
        else:
            rows.append(("trace", False, "missing digest"))
    if ramhash:
        if os.path.exists(g + ".hash") and os.path.exists(c + ".hash"):
            rows.append(("ramhash",) + compare_hash(g + ".hash", c + ".hash"))
        else:
            rows.append(("ramhash", False, "missing hash file"))
    if os.path.exists(g + ".shots") and os.path.exists(c + ".shots"):
        rows.append(("shots",) + compare_shots(g + ".shots", c + ".shots"))
    else:
        rows.append(("shots", False, "missing shots file"))
    return rows


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out-dir", help="Directory for the digests, RAM hashes, shots' hashes and logs")
    ap.add_argument("--binary", default=os.path.join(ROOT, "build/rac3-native"))
    ap.add_argument("--preset", choices=("gate", "quick", "levels", "all"), default="gate")
    ap.add_argument("--only", default=None, help="Comma-separated tour names")
    ap.add_argument("--list", action="store_true", help="List the tours and exit")
    ap.add_argument("--compare-dir", default=None, help="Compare with this golden directory")
    ap.add_argument("--keep-traces", action="store_true", help="Keep the .r1bt traces (large: ~10-20 KiB a frame)")
    ap.add_argument("--no-trace", action="store_true", help="No behaviour trace (a binary without the recorder)")
    ap.add_argument("--no-ramhash", action="store_true")
    ap.add_argument("--set", action="append", default=[], help="VAR=value added to every run (repeatable)")
    ap.add_argument("--timeout", type=int, default=0, help="Seconds per run (default: 300 + frames / 15)")
    ap.add_argument("--compare-only", action="store_true", help="No runs: --out-dir's files compared with --compare-dir's")
    ap.add_argument("--compact", action="store_true", help="No runs: --out-dir's RAM hash files compacted for a golden (the MBs every 100 frames)")
    args = ap.parse_args()

    tours = build_tours()
    if args.list:
        for t in tours:
            print(f"{t.name:10s} frames={t.frames:<6d} shots={t.shots}")
        for k, v in PRESETS.items():
            print(f"preset {k}: {','.join(v)}")
        return 0
    if not args.out_dir:
        ap.error("--out-dir is required")
    sel = select_tours(tours, args.preset, args.only)
    extra: Dict[str, str] = {}
    for kv in args.set:
        k, _, v = kv.partition("=")
        if not k or not _:
            ap.error(f"--set expects VAR=value: {kv}")
        extra[k] = v
    os.makedirs(args.out_dir, exist_ok=True)
    trace, ramhash = not args.no_trace, not args.no_ramhash
    failed = 0
    table: List[str] = []
    t_all = time.monotonic()
    if args.compact:
        for t in sel:
            if os.path.exists(os.path.join(args.out_dir, t.name + ".hash")):
                compact_hash(os.path.join(args.out_dir, t.name + ".hash"))
        print(f"compacted {len(sel)} tours' RAM hash files")
        return 0
    if args.compare_only:
        if not args.compare_dir:
            ap.error("--compare-only needs --compare-dir")
        for t in sel:
            rows = compare_one(t.name, args.compare_dir, args.out_dir, trace, ramhash)
            ok = all(r[1] for r in rows)
            failed += 0 if ok else 1
            print(f"{t.name:10s} {'PASS' if ok else 'FAIL'}  " + "  ".join(f"{p} {'PASS' if r else 'FAIL'} ({m.splitlines()[0]})" for p, r, m in rows))
        print(f"Summary: {len(sel) - failed} passed, {failed} failed")
        return 0 if failed == 0 else 1
    for t in sel:
        if game_running():
            print("error: another rac3-native is running (one run at a time)", file=sys.stderr)
            return 3
        if free_gb(ROOT) < 15:
            print("error: under 15 GB free on the disk", file=sys.stderr)
            return 4
        ok, dt, note = run_one(t, args.out_dir, args.binary, trace, ramhash, extra, args.keep_traces,
                               args.timeout or 300 + t.frames // 15)
        status = "DONE" if ok else "FAIL"
        line = f"[{status}] {t.name:10s} {dt:6.1f}s  {note}"
        rows: List[Tuple[str, bool, str]] = []
        if not ok:
            failed += 1
        elif args.compare_dir:
            rows = compare_one(t.name, args.compare_dir, args.out_dir, trace, ramhash)
            if not all(r[1] for r in rows):
                failed += 1
        print(line, flush=True)
        for part, rok, msg in rows:
            print(f"         {part:8s} {'PASS' if rok else 'FAIL'}  {msg}", flush=True)
        verdict = "PASS" if ok and all(r[1] for r in rows) else "FAIL"
        cells = "  ".join(f"{p} {'PASS' if r else 'FAIL'}" for p, r, _ in rows) if rows else ("run ok" if ok else "run FAILED")
        table.append(f"{t.name:10s} {verdict}  {dt:6.1f}s  {cells}")
    print(f"\n{'tour':10s} result   time   parts (total {time.monotonic() - t_all:.0f} s)")
    for row in table:
        print(row)
    print(f"Summary: {len(sel) - failed} passed, {failed} failed")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
