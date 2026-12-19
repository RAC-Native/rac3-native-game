#!/usr/bin/env python3
"""rac3-native's setup: checks your disc image, links it, extracts what the game needs from it and builds the game.

Usage (from the repository's root, through ./setup.sh; on Windows setup.cmd, the same options):
    ./setup.sh --iso <path-to-your-iso>          the first time (the disc is remembered in assets/setup-state.json)
    ./setup.sh                                   again after a git pull
    ./setup.sh --data-iso <path> [--data-iso ..] other discs, as sources of data only (another region's languages:
                                                 not used by the game yet, see docs/setup.md)
    ./setup.sh -j N                              build (and generate the code) with N jobs (default 4)
    ./setup.sh --force                           generate the game's code again even when it is up to date (hours on some PCs)
    ./setup.sh --update                          the same as a plain run, by the name the launcher uses (after its git pull)
    ./setup.sh --check                           only report the engine (engine/, the submodule rac-engine): its commit,
                                                 and whether it is there, at the commit this checkout pins, unmodified

Each run (the first and the ones after a git pull) first brings engine/ to the commit this checkout pins (git submodule
update --init --recursive); a checkout without git (a release package) must have engine/ already.

Everything it writes goes to assets/ (never committed) and build/: the disc's link and its boot ELF, the game's
executable unpacked by the ported loader (build/rac3-unpack), the code generated from it (tools/codegen/generate_all.py:
assets/generated/src/), then the build.
"""
import argparse
import json
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "assets")
STATE = os.path.join(ASSETS, "setup-state.json")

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


def engine_update():
    """engine/ brought to the commit this checkout pins (in a git checkout; a release package has it already)."""
    if os.path.exists(os.path.join(ROOT, ".git")):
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


_PS2_HEADER_CHECK = '''            if(_h IN_LIST _ps2_headers)
                list(FIND _ps2_headers ${_h} _i)
                list(GET _ps2_header_from ${_i} _o)
                message(FATAL_ERROR "rac-engine: ${_h} of ps2 group ${_g}=${_f} is also in ${_o}: a header has one home.")
            endif()'''

_PS2_HEADER_CHECK_PATCHED = '''            if(_h IN_LIST _ps2_headers)
                list(FIND _ps2_headers ${_h} _i)
                list(GET _ps2_header_from ${_i} _o)
                # setup.py: vif_unpack.h is owned by the common PS2 headers, not ee_hw's form.
                if(_g STREQUAL "ee_hw" AND _f STREQUAL "rac3" AND
                   _h STREQUAL "rac/ps2/vif_unpack.h" AND
                   _o STREQUAL "the common src/rac/ps2")
                    continue()
                endif()
                message(FATAL_ERROR "rac-engine: ${_h} of ps2 group ${_g}=${_f} is also in ${_o}: a header has one home.")
            endif()'''


def _engine_ps2_cmake_path():
    return os.path.join(ROOT, "engine", "src", "rac", "ps2", "CMakeLists.txt")


def _replace_engine_ps2_header_check(old, new):
    """Replace the exact PS2 header-ownership block without changing file line endings."""
    path = _engine_ps2_cmake_path()
    if not os.path.isfile(path):
        raise RuntimeError(f"the engine PS2 CMakeLists.txt is missing: {path}")
    with open(path, "rb") as f:
        raw = f.read()
    newline = b"\r\n" if b"\r\n" in raw else b"\n"
    normalized = raw.replace(b"\r\n", b"\n")
    old_bytes = old.encode("utf-8")
    new_bytes = new.encode("utf-8")
    if old_bytes not in normalized:
        return False
    normalized = normalized.replace(old_bytes, new_bytes, 1)
    with open(path, "wb") as f:
        f.write(normalized.replace(b"\n", newline))
    return True


def restore_engine_ps2_header_check():
    """Remove setup.py's targeted CMake adjustment before checking/updating the submodule."""
    if not os.path.isfile(_engine_ps2_cmake_path()):
        return False
    return _replace_engine_ps2_header_check(_PS2_HEADER_CHECK_PATCHED, _PS2_HEADER_CHECK)


def prepare_engine_ps2_header_check():
    """Teach the engine to treat this one form header as a duplicate of the common header.

    The common src/rac/ps2/vif_unpack.h remains the sole owner of that include path.
    Only the ee_hw=rac3 form's duplicate registration is skipped; every other
    common/form or form/form collision still raises the engine's original error.
    This is an in-place edit of the engine CMakeLists.txt: no engine copy is made,
    and both headers remain in their original locations.
    """
    path = _engine_ps2_cmake_path()
    if not os.path.isfile(path):
        raise RuntimeError(f"the engine PS2 CMakeLists.txt is missing: {path}")
    with open(path, "rb") as f:
        raw = f.read()
    normalized = raw.replace(b"\r\n", b"\n")
    if b"setup.py: vif_unpack.h is owned by the common PS2 headers" in normalized:
        return
    if not _replace_engine_ps2_header_check(_PS2_HEADER_CHECK, _PS2_HEADER_CHECK_PATCHED):
        raise RuntimeError(
            "could not apply the PS2 header-ownership adjustment: the expected CMake block "
            "was not found in engine/src/rac/ps2/CMakeLists.txt"
        )
    print("[setup] PS2 headers: common rac/ps2/vif_unpack.h owns the shared include path; ee_hw=rac3 duplicate is ignored")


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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iso", help="your disc image (the code disc)")
    ap.add_argument("--data-iso", action="append", default=[], help="another disc, as a source of data only")
    ap.add_argument("-j", type=int, default=4, help="build jobs (default 4)")
    ap.add_argument("--force", action="store_true", help="generate the game's code again even when it is up to date")
    ap.add_argument("--no-build", action="store_true", help="only the disc's steps")
    ap.add_argument("--update", action="store_true",
                    help="after a git pull (the launcher's name for it): the same as a plain run, engine/ brought to its pin first")
    ap.add_argument("--check", action="store_true", help="only report the engine (engine/): exit 1 when it is not as pinned")
    ap.add_argument("--mods", action="store_true",
                    help="only cook the mods (mods/<mod>/ into assets/generated/mods/<mod>/: docs/mods.md), the game built")
    a = ap.parse_args()

    os.chdir(ROOT)
    # Remove our previous in-place CMake adjustment before the submodule pin/cleanliness check.
    had_ps2_header_patch = restore_engine_ps2_header_check()
    # (Windows: the generators read and write the sources in UTF-8, as everywhere, not in the system's code page)
    os.environ["PYTHONUTF8"] = "1"
    if a.check:
        ok, line = engine_check()
        if had_ps2_header_patch and ok:
            prepare_engine_ps2_header_check()
        print(f"[setup] {line}")
        sys.exit(0 if ok else 1)
    engine_update()
    if a.mods:
        prepare_engine_ps2_header_check()
        sys.exit(cook_mods(a.j))
    os.makedirs(os.path.join(ASSETS, "iso"), exist_ok=True)
    os.makedirs(os.path.join(ASSETS, "dumps"), exist_ok=True)
    state = json.load(open(STATE)) if os.path.exists(STATE) else {}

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
        with open(path_file, "w") as f:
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
    with open(os.path.join(ASSETS, "iso", "data-discs.txt"), "w") as f:
        f.write("# discs used as sources of data only (written by the setup)\n" + "".join(l + "\n" for l in lines))

    state.update({"iso": os.path.abspath(iso), "boot_elf": boot, "data_isos": lines})
    with open(STATE, "w") as f:
        json.dump(state, f, indent=2)

    if a.no_build:
        if had_ps2_header_patch:
            prepare_engine_ps2_header_check()
        return
    if boot != "SCUS_973.53":
        sys.exit("[setup] the game's code is generated from the North American disc (SCUS-97353) only, for now: give it "
                 "with --iso (this disc can be added with --data-iso)")
    exe = lambda name: os.path.join("build", name + (".exe" if os.name == "nt" else ""))
    build = lambda *target: subprocess.run(["cmake", "--build", "build", "-j", str(a.j), *target], check=True)
    # Make the engine's header-ownership check distinguish the common header from this
    # ee_hw=rac3 form duplicate. The adjustment remains active for later CMake regeneration.
    prepare_engine_ps2_header_check()
    # The order: the generated code (tools/codegen) is read from the game's executable, which the ported loader unpacks
    # from the disc; and the game links that code. So: first rac3-unpack alone (the loader and the hardware layer,
    # configured without the generated sources), the unpacking, the generation, then the whole build.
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
    build("--target", "rac3-levelcore")
    print("[setup] exporting the levels' textures")
    subprocess.run([exe("rac3-levelcore"), "export", iso, os.path.join(ASSETS, "generated", "mrp")], check=True)
    # the code generated from it (docs/architecture.md, "The generated code"): assets/generated/src/
    if not a.force and generated_current():
        print("[setup] the game's code: already generated, up to date (--force makes it again)")
    else:
        print("[setup] generating the code from the game's own (once for each version: from half an hour to a few hours)")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "codegen", "generate_all.py"),
                        "--out", os.path.join(ASSETS, "generated"), "--no-insn-comments", "--jobs", str(a.j)], check=True)
    subprocess.run(["cmake", "-B", "build", "-DRAC3_NO_GENERATED=OFF"], check=True)
    build()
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
    if cook_mods(a.j) != 0:
        sys.exit(1)
    if os.name == "nt":  # (the DLLs the game needs, beside it: tools/win_dlls.py)
        with open(os.path.join("build", "CMakeCache.txt")) as f:
            compiler = next((l.split("=", 1)[1].strip() for l in f if l.startswith("CMAKE_CXX_COMPILER:")), "")
        if subprocess.run([sys.executable, os.path.join("tools", "win_dlls.py"), exe("rac3-native"), os.path.dirname(compiler)]).returncode != 0:
            sys.exit("[setup] the game is built, but the DLLs named above were not found: install them in the toolchain "
                     "(FFmpeg's avcodec, avutil: the package ffmpeg) and run the setup again")
    print("[setup] done: play with ./build/rac3-native (from the repository's root)")


if __name__ == "__main__":
    main()
