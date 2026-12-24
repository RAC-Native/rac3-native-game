#!/usr/bin/env python3
"""rac3-native's setup: checks your disc image, links it, extracts what the game needs from it and builds the game.

Usage (from the repository's root, through ./setup.sh; on Windows setup.cmd, the same options):
    ./setup.sh --iso <path-to-your-iso>          the first time (the disc is remembered in assets/setup-state.json)
    ./setup.sh                                   again after a git pull
    ./setup.sh --data-iso <path> [--data-iso ..] other discs, as sources of data only (another region's languages:
                                                 not used by the game yet, docs/decisions.md 14)
    ./setup.sh -j N                              build (and generate the code) with N jobs (default: as many as the
                                                 CPU's cores and the memory allow, tools/setup_system.py auto_jobs)
    ./setup.sh --force                           generate the game's code again even when it is up to date (hours on some PCs)
    ./setup.sh --update [--channel stable|development]
                                                 update the sources (git, or GitHub's source zip without git) to the newest
                                                 release (stable) or the dev branch (development; also stable while there
                                                 is no release), then set the new version up; the channel is remembered.
                                                 Local changes are never overwritten; the previous program is kept on failure
    ./setup.sh --check                           what a setup would redo now, one line each (engine/, the disc, the code,
                                                 the program, the assets): exit 10 when something is due, 0 when up to date
    ./setup.sh --play / --no-play                start the game at the end without asking / never ask (the launcher's)

Each run (the first and the ones after a git pull) first brings engine/ to the commit this checkout pins (git submodule
update --init --recursive). A folder without git (GitHub's "Download ZIP", which never carries the submodule) gets the
release of rac-engine the game pins (CMakeLists.txt's RAC_GAME_ENGINE_VERSION) from GitHub instead (engine_fetch_zip).

Everything it writes goes to assets/ (never committed) and build/: the disc's link and its boot ELF, the game's
executable unpacked by the ported loader (build/rac3-unpack), the code generated from it (tools/codegen/generate_all.py:
assets/generated/src/), then the build.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import setup_update  # noqa: E402
import setup_system  # noqa: E402
from setup_update import step  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "assets")
STATE = os.path.join(ASSETS, "setup-state.json")
WINDOWS = os.name == "nt"

# The builds the port knows: the boot ELF SYSTEM.CNF names, and the link the game opens (runtime/kernel/disc.cpp).
# The ports are written against the North American build (SCUS-97353).
KNOWN = {
    "SCUS_973.53": ("SCUS-97353", "North America (NTSC-U)", "rac3-ntsc-u.iso"),
    "SCES_524.56": ("SCES-52456", "Europe (PAL)", "rac3-pal.iso"),
}


def iso_root_files(path):
    """The ISO9660 root directory's files: {name: (lba, size)}."""
    with open(path, "rb") as f:
        f.seek(16 * 2048)
        pvd = f.read(2048)
        if pvd[1:6] != b"CD001":
            raise ValueError("not an ISO9660 image")
        lba, size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
        f.seek(lba * 2048)
        d = f.read(size)
    out, o = {}, 0
    while o < len(d):
        n = d[o]
        if n == 0:
            o = (o // 2048 + 1) * 2048
            continue
        name = d[o + 33:o + 33 + d[o + 32]].decode("ascii", "replace").split(";")[0]
        out[name] = (struct.unpack_from("<I", d, o + 2)[0], struct.unpack_from("<I", d, o + 10)[0])
        o += n
    return out


def read_file(path, lba, size):
    with open(path, "rb") as f:
        f.seek(lba * 2048)
        return f.read(size)


def boot_elf_name(path):
    files = iso_root_files(path)
    if "SYSTEM.CNF" not in files:
        raise ValueError("no SYSTEM.CNF: not a PS2 disc")
    cnf = read_file(path, *files["SYSTEM.CNF"]).decode("ascii", "replace")
    for line in cnf.splitlines():
        if line.replace(" ", "").startswith("BOOT2=cdrom0:\\"):
            return line.split("\\", 1)[1].split(";")[0].strip(), files
    raise ValueError("SYSTEM.CNF names no boot ELF")


def identify(path):
    boot, files = boot_elf_name(path)
    if boot not in KNOWN:
        raise ValueError(f"this disc boots {boot}: not a Ratchet & Clank 3 disc the port knows "
                         f"({', '.join(v[0] for v in KNOWN.values())})")
    return boot, files


def link(src, dst):
    """A symbolic link to the image; where links cannot be made, its path in assets/iso/disc-path.txt."""
    target = os.path.realpath(src)  # (the image itself: given the link it replaces, the link must not point at itself)
    if os.path.isfile(dst) and not os.path.islink(dst):  # (an image the player put there: never deleted)
        if os.path.samefile(src, dst):
            return True
        n, (stem, ext) = 1, os.path.splitext(dst)
        while os.path.lexists(f"{stem}-{n}{ext}"):
            n += 1
        os.rename(dst, f"{stem}-{n}{ext}")
        print(f"[setup] {dst} is another disc image: kept as {stem}-{n}{ext}")
    if os.path.lexists(dst):
        os.remove(dst)
    try:
        os.symlink(target, dst)
        return True
    except OSError:
        return False


def engine_check():
    """engine/ (the submodule rac-engine): (ok, a line saying its state)."""
    if not os.path.isfile(os.path.join(ROOT, "engine", "CMakeLists.txt")):
        return False, "engine/ is missing or empty: run ./setup.sh (git submodule update --init)"
    if not os.path.exists(os.path.join(ROOT, ".git")):
        stamp = engine_stamp()
        if stamp:
            return True, f"engine/ is rac-engine {stamp} (fetched by the setup: this folder is not a git clone)"
        return True, "engine/ present (not a git checkout: as packaged)"
    try:
        st = subprocess.run(["git", "submodule", "status", "engine"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
        dirty = subprocess.run(["git", "status", "--porcelain"], cwd=os.path.join(ROOT, "engine"), capture_output=True,
                               text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        return False, f"engine/: git failed ({e})"
    if not st.strip():
        return False, "engine/ is not a submodule of this checkout"
    state, commit = st[0], st[1:].split()[0]
    if state == "-":
        return False, "engine/ is not initialised: run ./setup.sh (git submodule update --init)"
    if state == "+":
        return False, f"engine/ is at {commit[:12]}, not the commit this checkout pins: run ./setup.sh (git submodule update)"
    if state == "U":
        return False, "engine/ has merge conflicts"
    if dirty.strip():
        return False, f"engine/ at {commit[:12]} has local changes (engine work belongs in rac-engine: -DRAC_ENGINE_DIR)"
    # (docs/branches.md: the pin is a release of rac-engine; a warning only, a player cannot change it)
    pin = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "check_engine_pin.py")], cwd=ROOT,
                         capture_output=True, text=True)
    if pin.returncode == 1:
        return True, f"engine/ at {commit[:12]}, unmodified; WARNING: {pin.stderr.strip()}"
    return True, f"engine/ at {commit[:12]}, the commit this checkout pins, unmodified"


# A folder without git (GitHub's "Download ZIP", issue #12): the zip has an empty engine/, and an engine copied there by
# hand may be another version's (the configure then stops at "RAC_GAME_OPT_IN names 'formats'", or "a header has one home",
# and mkall at regflow.wide). The game pins a release of rac-engine (docs/branches.md: CMakeLists.txt's
# RAC_GAME_ENGINE_VERSION, the submodule at its tag): the setup downloads that release (public: no login needed).
ENGINE_ARCHIVE = "https://github.com/RAC-Native/rac-engine/archive/refs/tags/v{}.zip"
ENGINE_STAMP = os.path.join(ROOT, "engine", ".setup-engine-commit")  # (the release the setup unpacked into engine/)
BUILD_DIR = os.path.join(ROOT, "build")


def engine_stamp():
    try:
        with open(ENGINE_STAMP, encoding="ascii", errors="replace") as f:
            return f.read().strip() or None
    except OSError:
        return None


def engine_pinned_version():
    """The release of rac-engine this version of the game pins (CMakeLists.txt's RAC_GAME_ENGINE_VERSION), or None."""
    try:
        with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as f:
            m = re.search(r"^\s*set\(RAC_GAME_ENGINE_VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\s*\)", f.read(), re.M)
    except OSError:
        return None
    return m.group(1) if m else None


def engine_fetch_zip():
    """In a folder without git: engine/ brought to the release of rac-engine the game pins, from GitHub. Does nothing when
    engine/ is that release already (the setup's own download)."""
    version = engine_pinned_version()
    if version is None:
        return
    tag = f"v{version}"
    if engine_stamp() == tag:
        return
    import urllib.request
    import zipfile
    print(f"[setup] engine/: this version of the game pins rac-engine {tag}; downloading it (this folder is not a git "
          "clone)...", flush=True)
    engine = os.path.join(ROOT, "engine")
    os.makedirs(BUILD_DIR, exist_ok=True)
    archive = os.path.join(BUILD_DIR, "engine-download.zip")
    unpack = os.path.join(BUILD_DIR, "engine-unpack.tmp")
    shutil.rmtree(unpack, ignore_errors=True)
    try:
        req = urllib.request.Request(ENGINE_ARCHIVE.format(version), headers={"User-Agent": "rac3-native-setup"})
        with urllib.request.urlopen(req, timeout=120) as r, open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(unpack)
    except Exception as e:
        shutil.rmtree(unpack, ignore_errors=True)
        sys.exit(f"[setup] could not download rac-engine {tag} into engine/ ({e}): check your internet connection, then "
                 "run the setup again.")
    finally:
        if os.path.exists(archive):
            os.remove(archive)
    tops = [os.path.join(unpack, d) for d in os.listdir(unpack) if os.path.isdir(os.path.join(unpack, d))]
    if len(tops) != 1 or not os.path.isfile(os.path.join(tops[0], "CMakeLists.txt")):
        shutil.rmtree(unpack, ignore_errors=True)
        sys.exit(f"[setup] the rac-engine {tag} download does not look like the engine; engine/ was not changed.")
    if os.path.isdir(engine) and os.listdir(engine):
        old = os.path.join(BUILD_DIR, "engine-previous")
        shutil.rmtree(old, ignore_errors=True)
        shutil.move(engine, old)  # (kept once, in case it was someone's own engine work)
        print("[setup] the previous engine/ was moved to build/engine-previous")
    shutil.rmtree(engine, ignore_errors=True)
    shutil.move(tops[0], engine)
    shutil.rmtree(unpack, ignore_errors=True)
    with open(ENGINE_STAMP, "w", encoding="ascii") as f:
        f.write(tag + "\n")
    print(f"[setup] engine/ is rac-engine {tag}, the release this version of the game pins")


def move_removed_files():
    """In a folder without git: the files of an older version (tools/removed-files.txt) moved to build/removed-files/."""
    try:
        with open(os.path.join(ROOT, "tools", "removed-files.txt"), encoding="utf-8") as f:
            paths = [l.strip() for l in f if l.strip() and not l.startswith("#")]
    except OSError:
        return
    moved = 0
    for rel in paths:
        src = os.path.join(ROOT, *rel.split("/"))
        if not os.path.isfile(src):
            continue
        dst = os.path.join(BUILD_DIR, "removed-files", *rel.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if os.path.exists(dst):
            os.remove(dst)
        shutil.move(src, dst)
        moved += 1
    if moved:
        print(f"[setup] {moved} files of an older version (unpacked over it, not in this one) moved to build/removed-files/")


def engine_update():
    """engine/ brought to the commit this checkout pins: with git in a clone, from GitHub's zip in a folder without git."""
    if not os.path.exists(os.path.join(ROOT, ".git")):
        move_removed_files()
        engine_fetch_zip()
    else:
        try:
            subprocess.run(["git", "submodule", "update", "--init", "--recursive"], cwd=ROOT, check=True)
        except OSError:
            sys.exit("[setup] git is needed to fetch engine/ (the submodule rac-engine): install git, or use a release package")
        except subprocess.CalledProcessError:
            sys.exit("[setup] git submodule update --init failed: engine/ (the submodule rac-engine) could not be fetched")
    ok, line = engine_check()
    print(f"[setup] {line}")
    if not ok:
        sys.exit(1)


def generated_current():
    """Whether assets/generated/src/ is whole and made by these generators (the fingerprint CMake checks too)."""
    out = os.path.join(ASSETS, "generated")
    try:
        with open(os.path.join(out, "src", "generated_sources.cmake"), encoding="utf-8") as f:
            made = f.read()
    except OSError:
        return False
    gen = [sys.executable, os.path.join(ROOT, "tools", "codegen", "generate_all.py")]
    now = subprocess.run(gen + ["--code-inputs"], capture_output=True, text=True, check=True).stdout.split("\n", 1)[0].strip()
    files = subprocess.run(gen + ["--files"], capture_output=True, text=True, check=True).stdout.split()
    return f'RAC3_CODEGEN_FINGERPRINT "{now}"' in made and all(os.path.isfile(os.path.join(out, f)) for f in files)


def cook_mods(jobs):
    """The mods (docs/mods.md): each folder of mods/ cooked by the engine's cookers into assets/generated/mods/<mod>/, which
    the game reads (runtime/kernel/mods.cpp); a mod whose build is up to date is not cooked again. 0 when all cooked."""
    subprocess.run(["cmake", "--build", "build", "-j", str(jobs), "--target", "rac3-modcook"], check=True)
    exe = os.path.join("build", "rac3-modcook" + (".exe" if os.name == "nt" else ""))
    print("[setup] cooking the mods")
    return subprocess.run([exe, os.path.join(ROOT, "mods"), os.path.join(ASSETS, "generated", "mods"), ASSETS,
                           os.path.join(ROOT, "engine", "tools")]).returncode


def newest_mtime(paths):
    newest = 0.0
    for top in paths:
        top = os.path.join(ROOT, top)
        if os.path.isfile(top):
            newest = max(newest, os.path.getmtime(top))
            continue
        for d, dirs, files in os.walk(top):
            dirs[:] = [x for x in dirs if x not in (".git", "__pycache__")]
            for f in files:
                try:
                    newest = max(newest, os.path.getmtime(os.path.join(d, f)))
                except OSError:
                    pass
    return newest


def forget_moved_build():
    """After the game's folder was moved, renamed or copied, build/ still names the old place and CMake refuses it ("The
    current CMakeCache.txt directory is different"): the configurations deleted (the libraries' downloads have their own),
    the next configure makes them again."""
    build = os.path.join(ROOT, "build")
    try:
        with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
            home = next((l.split("=", 1)[1].strip() for l in f if l.startswith("CMAKE_HOME_DIRECTORY:")), "")
    except OSError:
        return
    try:
        if not home or os.path.samefile(home, ROOT):
            return
    except OSError:  # (the old place is gone)
        pass
    print(f"[setup] the game's folder was moved (it was {home}): the build is configured again")
    os.remove(os.path.join(build, "CMakeCache.txt"))
    shutil.rmtree(os.path.join(build, "CMakeFiles"), ignore_errors=True)
    deps = os.path.join(build, "_deps")
    for d in os.listdir(deps) if os.path.isdir(deps) else []:
        if d.endswith(("-subbuild", "-build")):
            shutil.rmtree(os.path.join(deps, d), ignore_errors=True)


# What the build compiles (a file newer than the program: a new version not built yet)
BUILD_INPUTS = ["CMakeLists.txt", "cmake", "src", "runtime", "third_party", os.path.join("engine", "src"),
                os.path.join("engine", "CMakeLists.txt")]


def setup_due():
    """What a setup would redo now, without doing it ([] when the game is up to date): ./setup.sh --check, the launcher's."""
    due = []
    ok, line = engine_check()
    if not ok:
        due.append(line)
    exe = os.path.join(ROOT, "build", "rac3-native" + (".exe" if os.name == "nt" else ""))
    if not os.path.isfile(exe):
        due.append("the game is not built yet")
    state = setup_update.load_state()  # ({} when missing or cut short by a full disk)
    if not state.get("iso") or not os.path.isfile(state["iso"]):
        due.append("the disc image is not set up")
    if ok:
        try:
            if not generated_current():
                due.append("the game's code, generated from the disc")
        except (OSError, subprocess.CalledProcessError):
            due.append("the game's code, generated from the disc")
    if os.path.isfile(exe) and newest_mtime(BUILD_INPUTS) > os.path.getmtime(exe):
        due.append("the game's program (its sources are newer)")
    if not os.path.isfile(os.path.join(ASSETS, "generated", "mrp.pack")):
        due.append("the game's assets, exported from the disc")
    return due


def windows_tools():
    """Windows, with setup.cmd's own tools (.toolchain): the script that installs them run again when it is not the one that
    installed these. That is an update's setup: the previous version's setup.cmd ran the previous version's script, and the
    new one may need a package that is not there. Then this setup starts again, as the packages may have replaced Python."""
    tools, script = os.path.join(ROOT, ".toolchain"), os.path.join(ROOT, "tools", "windows", "toolchain.ps1")
    checked = os.environ.pop("RAC3_TOOLS_CHECKED", None)  # (this run is the one started again, below)
    inside = os.path.normcase(os.path.realpath(sys.executable)).startswith(os.path.normcase(os.path.realpath(tools)) + os.sep)
    if not WINDOWS or checked or not inside:
        return
    try:
        with open(os.path.join(tools, "toolchain-done.txt"), encoding="ascii", errors="replace") as f:
            done = f.read().strip().lower()
    except OSError:
        done = ""
    with open(script, "rb") as f:
        if done == hashlib.sha256(f.read()).hexdigest():
            return
    print("[setup] checking the tools that build the game (this version may need new ones)...", flush=True)
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script], cwd=ROOT)
    if r.returncode:
        sys.exit("The tools that build the game could not be brought up to date (see above). Run setup.cmd again.")
    env = dict(os.environ, RAC3_TOOLS_CHECKED="1")
    again = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "setup.py"), *sys.argv[1:]], env=env)
    sys.stdout.flush()
    os._exit(again.returncode)  # (at once: this Python's own files may be another version's by now)


def main():
    if "--check" in sys.argv[1:]:  # (exit 10 when a setup is due: what it would redo, one per line)
        os.chdir(ROOT)
        due = setup_due()
        print("\n".join(due) if due else "up to date")
        sys.exit(10 if due else 0)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iso", help="your disc image (the code disc)")
    ap.add_argument("--data-iso", action="append", default=[], help="another disc, as a source of data only")
    ap.add_argument("-j", type=int, default=None,
                    help="jobs at once, for the code's generation and the build (default: by the CPU's cores and the memory)")
    ap.add_argument("--force", action="store_true", help="generate the game's code again even when it is up to date")
    ap.add_argument("--no-build", action="store_true", help="only the disc's steps")
    ap.add_argument("--update", action="store_true",
                    help="update the sources to the newest release (or dev on the development channel), then set it up")
    ap.add_argument("--channel", choices=("stable", "development"), default=None,
                    help="with --update: the channel, kept for the next updates (default: stable; dev while there is no release)")
    ap.add_argument("--check", action="store_true", help="what a setup would redo: exit 10 when something is due, 0 when up to date")
    ap.add_argument("--play", action="store_true", help="start the game when the setup finishes, without asking")
    ap.add_argument("--no-play", action="store_true", help="never ask to start the game (the launcher's)")
    ap.add_argument("--mods", action="store_true",
                    help="only cook the mods (mods/<mod>/ into assets/generated/mods/<mod>/: docs/mods.md), the game built")
    a = ap.parse_args()
    if not a.update:
        windows_tools()

    os.chdir(ROOT)
    # (Windows: the generators read and write the sources in UTF-8, as everywhere, not in the system's code page)
    os.environ["PYTHONUTF8"] = "1"
    if a.update:
        setup_update.run_update(a)
        return
    # (an explicit -j is kept for both; without it the generation and the build each get what the memory allows)
    gen_jobs = a.j or setup_system.auto_jobs(setup_system.GEN_GB_PER_JOB)
    build_jobs = a.j or setup_system.auto_jobs(setup_system.BUILD_GB_PER_JOB)
    if a.j is None:
        print(f"[setup] jobs at once: {gen_jobs} for the code's generation, {build_jobs} for the build (-j N to choose)")
    if not a.no_build:  # (the tools and libraries the build needs: tools/setup_system.py, the install line when one is missing)
        setup_system.check_system()
    total = 3 if a.no_build else 8
    step(1, total, "The engine (engine/)")
    engine_update()
    if a.mods:
        sys.exit(cook_mods(build_jobs))
    step(2, total, "Your disc image")
    os.makedirs(os.path.join(ASSETS, "iso"), exist_ok=True)
    os.makedirs(os.path.join(ASSETS, "dumps"), exist_ok=True)
    state = setup_update.load_state()  # ({} when missing or cut short by a full disk)

    iso = a.iso or state.get("iso")
    if not iso and sys.stdin is not None and sys.stdin.isatty():  # (setup.cmd double-clicked)
        iso = input("Your disc image (drag the .iso file here, then Enter): ").strip().strip('"\'')
    if not iso:
        sys.exit("Give your disc image the first time: ./setup.sh --iso <path-to-your-iso>")
    if not os.path.isfile(iso):
        sys.exit(f"Disc image not found: {iso}")
    try:
        boot, files = identify(iso)
    except ValueError as e:
        sys.exit(f"{iso}: {e}")
    serial, region, link_name = KNOWN[boot]
    print(f"[setup] disc: {serial}, {region} ({iso})")

    # the link the game opens; the other region's link removed (the game opens the first one it finds)
    for _, _, other in KNOWN.values():
        p = os.path.join(ASSETS, "iso", other)
        if other != link_name and os.path.islink(p):
            os.remove(p)
    path_file = os.path.join(ASSETS, "iso", "disc-path.txt")
    if link(iso, os.path.join(ASSETS, "iso", link_name)):
        if os.path.exists(path_file):
            os.remove(path_file)
    else:
        with open(path_file, "w", encoding="utf-8") as f:  # (the game reads it as UTF-8, on Windows too)
            f.write(os.path.abspath(iso) + "\n")

    # the boot ELF, as the PS2's kernel loads it (runtime/kernel/ee_memory.cpp)
    elf = read_file(iso, *files[boot + ";1" if boot + ";1" in files else boot])
    with open(os.path.join(ASSETS, "dumps", boot), "wb") as f:
        f.write(elf)
    print(f"[setup] boot ELF: assets/dumps/{boot} ({len(elf)} bytes)")
    # the multiplayer's executable (the main menu's MULTIPLAYER runs it by LoadExecPS2: docs/reversing/multiplayer.md), when
    # the disc has it: the same stub packs it, rac3-unpack unpacks it below (the multiplayer levels run on its core)
    mp = next((n for n in ("I5BOOTN.ELF;1", "I5BOOTN.ELF") if n in files), None)
    if mp is not None:
        with open(os.path.join(ASSETS, "dumps", "I5BOOTN.ELF"), "wb") as f:
            f.write(read_file(iso, *files[mp]))

    step(3, total, "The other discs")
    # the data discs (none read by the game yet): their builds checked, listed for runtime/kernel/disc.cpp
    data = list(dict.fromkeys(state.get("data_isos", []) + a.data_iso))
    lines = []
    for d in data:
        try:
            dboot, _ = identify(d)
        except (OSError, ValueError) as e:
            sys.exit(f"{d}: {e}")
        if dboot == boot:
            sys.exit(f"{d}: the same build as the code disc")
        print(f"[setup] data disc: {KNOWN[dboot][0]}, {KNOWN[dboot][1]} ({d})")
        lines.append(os.path.abspath(d))
    with open(os.path.join(ASSETS, "iso", "data-discs.txt"), "w", encoding="utf-8") as f:
        f.write("# discs used as sources of data only (written by the setup)\n" + "".join(l + "\n" for l in lines))

    state.update({"iso": os.path.abspath(iso), "boot_elf": boot, "data_isos": lines})
    with open(STATE, "w") as f:
        json.dump(state, f, indent=2)

    if a.no_build:
        return
    if boot != "SCUS_973.53":
        sys.exit("[setup] the game's code is generated from the North American disc (SCUS-97353) only, for now: give it "
                 "with --iso (this disc can be added with --data-iso)")
    exe = lambda name: os.path.join("build", name + (".exe" if os.name == "nt" else ""))
    build = lambda *target: subprocess.run(["cmake", "--build", "build", "-j", str(build_jobs), *target], check=True)
    # The order: the generated code (tools/codegen) is read from the game's executable, which the ported loader unpacks
    # from the disc; and the game links that code. So: first rac3-unpack alone (the loader and the hardware layer,
    # configured without the generated sources), the unpacking, the generation, then the whole build.
    step(4, total, "Unpacking the game's code from the disc")
    forget_moved_build()
    subprocess.run(["cmake", "-B", "build", "-DRAC3_NO_GENERATED=ON"], check=True)
    build("--target", "rac3-unpack")
    # the game's executable, unpacked by the ported loader (for the tools that read the game's code)
    subprocess.run([exe("rac3-unpack"), os.path.join(ASSETS, "dumps")], check=True)
    mp_elf = os.path.join(ASSETS, "dumps", "I5BOOTN.ELF")
    if os.path.isfile(mp_elf):  # (the multiplayer's executable: rac3_mp_main.bin)
        subprocess.run([exe("rac3-unpack"), os.path.join(ASSETS, "dumps"), mp_elf, "rac3_mp_main"], check=True)
    # the levels' code, laid out above the core as the game loads it (tools/codegen/level_image.py): the generators' images
    # (every level the TOC has: the generated levels' images, and the level map's, tools/codegen/level_map.py; ~4.5 MB each)
    sys.path.insert(0, os.path.join(ROOT, "tools", "codegen"))
    import level_image
    for level in range(1, 128):
        if level_image.level_records(iso, level) is None:
            continue
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "codegen", "level_image.py"), iso,
                        str(level), "--out", os.path.join(ASSETS, "dumps")], check=True)
    # (the front end as the game reads it back when a level is left for the title: src/game/level_map.h kFrontAgain)
    subprocess.run([sys.executable, os.path.join(ROOT, "tools", "codegen", "level_image.py"), iso, "front2",
                    "--out", os.path.join(ASSETS, "dumps")], check=True)
    # the MRP's assets from the levels' cores (docs/formats/level-core.md): the textures as rac1's MRPT, assets/generated/mrp/
    step(5, total, "Exporting the levels' textures")
    build("--target", "rac3-levelcore")
    print("[setup] exporting the levels' textures")
    subprocess.run([exe("rac3-levelcore"), "export", iso, os.path.join(ASSETS, "generated", "mrp")], check=True)
    # the code generated from it (docs/architecture.md, "The generated code"): assets/generated/src/
    step(6, total, "Generating the game's code")
    if not a.force and generated_current():
        print("[setup] the game's code: already generated, up to date (--force makes it again)")
    else:
        print("[setup] generating the code from the game's own (once for each version: from half an hour to a few hours)")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "codegen", "generate_all.py"),
                        "--out", os.path.join(ASSETS, "generated"), "--no-insn-comments", "--jobs", str(gen_jobs)], check=True)
    step(7, total, "Building the game")
    subprocess.run(["cmake", "-B", "build", "-DRAC3_NO_GENERATED=OFF"], check=True)
    build()
    if os.name == "nt":  # (the DLLs the game needs, beside it: tools/win_dlls.py; before the exports: a setup
        # closed during them leaves a program that starts)
        with open(os.path.join("build", "CMakeCache.txt")) as f:
            compiler = next((l.split("=", 1)[1].strip() for l in f if l.startswith("CMAKE_CXX_COMPILER:")), "")
        if subprocess.run([sys.executable, os.path.join("tools", "win_dlls.py"), exe("rac3-native"), os.path.dirname(compiler)]).returncode != 0:
            sys.exit("[setup] the game is built, but the DLLs named above were not found: install them in the toolchain "
                     "(FFmpeg's avcodec, avutil: the package ffmpeg) and run the setup again")
    step(8, total, "Exporting the worlds, the mobys and the mods")
    # the MRP's world assets (docs/formats/level-core.md "The world asset"): the tfrags, shrub and tie classes as rac1's
    # world.mrpw, the shrub and tie packets traced on the generated shrub A and tie A programs (so after the generation)
    print("[setup] exporting the levels' worlds")
    subprocess.run([exe("rac3-worldexport"), iso, os.path.join(ASSETS, "generated", "mrp")], check=True)
    # the mobys (docs/formats/level-core.md "The mobys"): the levels' moby classes, the hero's armors and the classes of the TOC's
    # fourth header as rac1's <class>.mrpm, each packet traced on the generated moby program
    print("[setup] exporting the mobys")
    subprocess.run([exe("rac3-mobyexport"), iso, os.path.join(ASSETS, "generated", "mrp")], check=True)
    # the same assets in one file that holds every repeated model and texture once (the engine's rac/content/asset_pack.h): the game
    # reads a loose file first, then the pack (src/formats/generated_pack.h)
    print("[setup] packing the assets")
    build("--target", "rac_pack")
    subprocess.run([exe("rac-pack"), os.path.join(ASSETS, "generated", "mrp"), os.path.join(ASSETS, "generated", "mrp.pack")], check=True)
    if cook_mods(build_jobs) != 0:
        sys.exit(1)
    print("[setup] done: play with ./build/rac3-native (from the repository's root)")
    if a.play or (not a.no_play and setup_update.ask("Start the game now?", False)):
        sys.exit(setup_update.play())


if __name__ == "__main__":
    main()
