"""engine/ (the submodule rac-engine) brought to the release this version of the game pins, before anything of it is used.

The same file in every game: it cannot come from the engine it fetches. Its original is rac-engine's
tools/rac_setup/game_files/tools/engine_fetch.py; change it there, then copy it (python3 engine/tools/rac_setup/game_files.py copy).

In a git clone: git submodule update. In a folder without git (GitHub's "Download ZIP", whose engine/ is empty), or a clone that
git cannot update: the release of rac-engine that CMakeLists.txt's RAC_GAME_ENGINE_VERSION names, from GitHub's source zip.
"""
import json
import os
import re
import shutil
import subprocess
import sys

# (RAC_SETUP_ENGINE_ZIP: another address, {} the version: the tests')
ARCHIVE = os.environ.get("RAC_SETUP_ENGINE_ZIP") or "https://github.com/RAC-Native/rac-engine/archive/refs/tags/v{}.zip"
STAMP = ".setup-engine-commit"  # (in engine/: the release unpacked there)


def pinned_version(root):
    """RAC_GAME_ENGINE_VERSION in the game's CMakeLists.txt, or None."""
    try:
        with open(os.path.join(root, "CMakeLists.txt"), encoding="utf-8") as f:
            m = re.search(r"^\s*set\(RAC_GAME_ENGINE_VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\s*\)", f.read(), re.M)
    except OSError:
        return None
    return m.group(1) if m else None


def stamp(engine):
    try:
        with open(os.path.join(engine, STAMP), encoding="ascii", errors="replace") as f:
            return f.read().strip() or None
    except OSError:
        return None


def version_of(engine):
    """"vX.Y.Z", what the engine in this folder says it is (its CMakeLists.txt's project()), or None."""
    try:
        with open(os.path.join(engine, "CMakeLists.txt"), encoding="utf-8", errors="replace") as f:
            m = re.search(r"^\s*project\(rac-engine\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", f.read(), re.M)
    except OSError:
        return None
    return f"v{m.group(1)}" if m else None


def git_problem(root):
    """Why git cannot bring engine/ to the pinned commit here, or None when it can."""
    if not os.path.exists(os.path.join(root, ".git")):
        return "this folder is not a git clone"
    if not shutil.which("git"):
        return "'git' is not installed"
    try:
        with open(os.path.join(root, "assets", "setup-state.json"), encoding="utf-8") as f:
            if json.load(f).get("zip_over_git"):  # (the sources are newer than the commit git knows, and so is their engine)
                return "an update without git replaced this clone's files"
    except (OSError, ValueError, AttributeError):
        pass
    r = subprocess.run(["git", "rev-parse", "--verify", "-q", "HEAD"], cwd=root, capture_output=True, text=True)
    return None if r.returncode == 0 else "git cannot read this clone"


def check(root):
    """(whether engine/ is what this version of the game pins, a line that says its state). It changes nothing."""
    engine, want = os.path.join(root, "engine"), pinned_version(root)
    if not os.path.isfile(os.path.join(engine, "CMakeLists.txt")):
        return False, "the engine (engine/) is not there yet"
    if git_problem(root) is not None:
        if stamp(engine) is None:
            return False, "the engine (engine/) is not the setup's own download"
        have = version_of(engine)  # (not the stamp: that says what was asked for)
        if have is None:
            return False, "the engine (engine/) does not say its version (its CMakeLists.txt)"
        if have != f"v{want}":
            return False, f"the engine (engine/) is rac-engine {have}, this version of the game pins v{want}"
        return True, f"engine/ is rac-engine {have}, the release this version of the game pins"
    try:
        st = subprocess.run(["git", "submodule", "status", "engine"], cwd=root, capture_output=True, text=True, check=True).stdout
        dirty = subprocess.run(["git", "status", "--porcelain"], cwd=engine, capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        return False, f"engine/: git failed ({e})"
    if not st.strip():
        return False, "engine/ is not a submodule of this checkout"
    state, commit = st[0], st[1:].split()[0][:12]
    if state == "-":
        return False, "the engine (engine/) is not there yet"
    if state == "+":
        return False, f"the engine (engine/) is at {commit}, not the commit this version of the game pins"
    if state == "U":
        return False, "engine/ has merge conflicts"
    if dirty.strip():
        return False, f"engine/ at {commit} has local changes (engine work belongs in rac-engine: -DRAC_ENGINE_DIR)"
    return True, f"engine/ at {commit}, the commit this version of the game pins"


def _say(line):
    try:
        print(f"[setup] {line}", flush=True)
    except (OSError, ValueError):  # (the console was closed: the work goes on)
        pass


def _put_aside(root):
    """engine/, when it has something, moved to build/engine-previous (one is kept: it may be someone's own work)."""
    engine, old = os.path.join(root, "engine"), os.path.join(root, "build", "engine-previous")
    if os.path.isdir(engine) and os.listdir(engine):
        os.makedirs(os.path.dirname(old), exist_ok=True)
        shutil.rmtree(old, ignore_errors=True)
        os.rename(engine, old)
        _say("the previous engine/ was moved to build/engine-previous")
        return old
    if os.path.isdir(engine):
        os.rmdir(engine)
    return None


def _fetch_zip(root):
    import urllib.request
    import zipfile
    version = pinned_version(root)
    if version is None:
        sys.exit("[setup] CMakeLists.txt names no release of the engine (RAC_GAME_ENGINE_VERSION)")
    tag, engine, build = f"v{version}", os.path.join(root, "engine"), os.path.join(root, "build")
    if stamp(engine) == tag == version_of(engine):
        return
    previous = os.path.join(build, "engine-previous")
    if stamp(previous) == tag == version_of(previous):  # (an update that failed put the sources back: the engine they had goes back too)
        newer = os.path.join(build, "engine-newer.tmp")
        shutil.rmtree(newer, ignore_errors=True)
        if os.path.isdir(engine):
            os.rename(engine, newer)
        os.rename(previous, engine)
        shutil.rmtree(newer, ignore_errors=True)
        _say(f"engine/ is rac-engine {tag} again, from build/engine-previous")
        return
    _say(f"downloading the engine, rac-engine {tag} ({git_problem(root)})...")
    archive, unpack = os.path.join(build, "engine-download.zip"), os.path.join(build, "engine-unpack.tmp")
    os.makedirs(build, exist_ok=True)
    shutil.rmtree(unpack, ignore_errors=True)
    try:
        req = urllib.request.Request(ARCHIVE.format(version), headers={"User-Agent": "rac-native-setup"})
        with urllib.request.urlopen(req, timeout=120) as r, open(archive, "wb") as f:
            shutil.copyfileobj(r, f)
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(unpack)
        tops = [os.path.join(unpack, d) for d in os.listdir(unpack)]
        if len(tops) != 1 or not os.path.isfile(os.path.join(tops[0], "CMakeLists.txt")):
            raise ValueError("it does not look like the engine")
        have = version_of(tops[0])
        if have != tag:  # (SystemExit: no Exception, so without the words about the internet)
            sys.exit(f"[setup] this version of the game pins rac-engine {tag}, but the archive downloaded holds {have or 'no version'}: "
                     f"{ARCHIVE.format(version)}\n[setup] engine/ was left as it was."
                     + (" RAC_SETUP_ENGINE_ZIP gives that address: unset it, or correct it." if os.environ.get("RAC_SETUP_ENGINE_ZIP") else ""))
        with open(os.path.join(tops[0], STAMP), "w", encoding="ascii") as f:
            f.write(tag + "\n")
        old = _put_aside(root)
        try:
            os.rename(tops[0], engine)
        except OSError:
            if old:
                os.rename(old, engine)
            raise
    except Exception as e:
        sys.exit(f"[setup] the engine (rac-engine {tag}) could not be downloaded into engine/ ({e}): check your internet "
                 "connection, then run the setup again.")
    finally:
        shutil.rmtree(unpack, ignore_errors=True)
        if os.path.exists(archive):
            os.remove(archive)


def ensure(root):
    """engine/ brought to what this version of the game pins; the setup stops when it cannot be."""
    if git_problem(root) is not None:
        _fetch_zip(root)
    else:
        if stamp(os.path.join(root, "engine")):  # (a download from when git could not: git puts its own in its place)
            _put_aside(root)
        if subprocess.run(["git", "submodule", "update", "--init", "--recursive"], cwd=root).returncode != 0:
            sys.exit("[setup] engine/ (the submodule rac-engine) could not be fetched: check your internet connection, and that "
                     "engine/ has no changes of yours, then run the setup again.")
    good, line = check(root)
    _say(line)
    if not good:
        sys.exit(1)


def before_setup(root, argv):
    """tools/setup.py calls it before it imports engine/tools/rac_setup: a setup runs with the shared code of the release the game
    pins, not with the one an update has just left behind. --check changes nothing, --update and --help take the engine there is."""
    if not os.path.isfile(os.path.join(root, "engine", "tools", "rac_setup", "setup.py")):
        if "--check" in argv:
            print("the engine (engine/) is not there yet")
            sys.exit(10)
    elif {"--check", "--update", "--help", "-h"} & set(argv):
        return
    ensure(root)
