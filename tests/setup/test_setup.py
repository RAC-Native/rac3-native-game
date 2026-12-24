"""The setup's own code (tools/setup.py, tools/setup_update.py) on small made-up folders: no game data, nothing
downloaded. From the repository's root: python3 tests/setup/test_setup.py (needs git, CMake and a C++ compiler)."""
import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import setup  # noqa: E402
import setup_update  # noqa: E402


def quiet():
    return contextlib.redirect_stdout(io.StringIO())


class TempFolder(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(os.path.realpath(tmp.name))

    def patch(self, module, **values):
        for name, value in values.items():
            p = mock.patch.object(module, name, value)
            p.start()
            self.addCleanup(p.stop)


class DiscImage(TempFolder):
    """link(): the image the setup was given, at its place in assets/iso."""

    def setUp(self):
        super().setUp()
        self.place = self.dir / "iso" / "rac3-ntsc-u.iso"
        self.place.parent.mkdir()
        self.other = self.dir / "downloads" / "game.iso"
        self.other.parent.mkdir()
        self.other.write_bytes(b"new")

    def test_image_already_in_place_is_kept(self):
        self.place.write_bytes(b"disc")
        self.assertTrue(setup.link(str(self.place), str(self.place)))
        self.assertEqual(self.place.read_bytes(), b"disc")
        self.assertFalse(self.place.is_symlink())

    def test_another_image_in_place_is_renamed(self):
        self.place.write_bytes(b"old")
        self.place.with_name("rac3-ntsc-u-1.iso").write_bytes(b"older")
        with quiet():
            setup.link(str(self.other), str(self.place))
        self.assertEqual(self.place.with_name("rac3-ntsc-u-1.iso").read_bytes(), b"older")
        self.assertEqual(self.place.with_name("rac3-ntsc-u-2.iso").read_bytes(), b"old")
        self.assertEqual(self.other.read_bytes(), b"new")

    @unittest.skipIf(os.name == "nt", "links need a permission on Windows")
    def test_link_is_replaced(self):
        old = self.dir / "old.iso"
        old.write_bytes(b"old")
        self.place.symlink_to(old)
        self.assertTrue(setup.link(str(self.other), str(self.place)))
        self.assertEqual(self.place.read_bytes(), b"new")
        self.assertEqual(old.read_bytes(), b"old")
        self.assertTrue(setup.link(str(self.place), str(self.place)))  # (given the link itself)
        self.assertEqual(self.place.read_bytes(), b"new")


class State(TempFolder):
    def test_cut_or_wrong_state_is_a_first_setup(self):
        state = self.dir / "setup-state.json"
        self.patch(setup_update, STATE_FILE=state)
        for text in ("", '{"iso": "/ga', "[]", "null"):
            state.write_text(text)
            self.assertEqual(setup_update.load_state(), {})
        state.write_text('{"iso": "/game.iso"}')
        self.assertEqual(setup_update.load_state(), {"iso": "/game.iso"})


class MovedFolder(TempFolder):
    """forget_moved_build(), on a small CMake project with a library fetched as the game's are."""

    def cmake(self, root):
        return subprocess.run(["cmake", "-S", str(root), "-B", str(root / "build")], capture_output=True, text=True)

    def test_build_is_configured_again(self):
        lib = self.dir / "lib"
        lib.mkdir()
        (lib / "CMakeLists.txt").write_text("project(lib NONE)\n")
        old = self.dir / "old"
        old.mkdir()
        (old / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.24)\nproject(game CXX)\ninclude(FetchContent)\n"
            f'FetchContent_Declare(lib URL "{lib.as_posix()}")\nFetchContent_MakeAvailable(lib)\n')
        r = self.cmake(old)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.patch(setup, ROOT=str(old))
        setup.forget_moved_build()  # (in its place: nothing is deleted)
        self.assertTrue((old / "build" / "CMakeCache.txt").exists())

        new = self.dir / "new"
        old.rename(new)
        (new / "build" / "generated.cpp").write_text("kept")
        self.assertNotEqual(self.cmake(new).returncode, 0)  # (what the player met)
        self.patch(setup, ROOT=str(new))
        with quiet():
            setup.forget_moved_build()
        r = self.cmake(new)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual((new / "build" / "generated.cpp").read_text(), "kept")

    def test_no_build_yet(self):
        self.patch(setup, ROOT=str(self.dir))
        setup.forget_moved_build()


class UpdateRollback(TempFolder):
    """update_git()'s restore callback, on a real clone with a submodule."""

    def git(self, cwd, *cmd):
        r = subprocess.run(["git", *cmd], cwd=cwd, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout.strip()

    def commit(self, repo, name, text):
        (repo / name).write_text(text)
        self.git(repo, "add", "-A")
        self.git(repo, "commit", "-q", "-m", text)

    def test_engine_goes_back_too(self):
        config = self.dir / "gitconfig"
        config.write_text("[user]\nname = t\nemail = t@example.invalid\n[protocol \"file\"]\nallow = always\n")
        env = mock.patch.dict(os.environ, GIT_CONFIG_GLOBAL=str(config), GIT_CONFIG_NOSYSTEM="1")
        env.start()
        self.addCleanup(env.stop)
        engine, game, clone = (self.dir / n for n in ("engine", "game", "clone"))
        for repo in (engine, game):
            self.git(self.dir, "init", "-q", "-b", "dev", str(repo))
        self.commit(engine, "e.txt", "engine 1")
        self.git(game, "submodule", "--quiet", "add", str(engine), "engine")
        self.commit(game, "g.txt", "game 1")
        self.git(self.dir, "clone", "-q", "--recurse-submodules", str(game), str(clone))
        old = self.git(clone / "engine", "rev-parse", "HEAD")
        self.commit(engine, "e.txt", "engine 2")
        self.git(game / "engine", "pull", "-q", "origin", "dev")
        self.commit(game, "g.txt", "game 2")

        self.patch(setup_update, ROOT=clone)
        with quiet():
            restore = setup_update.update_git("dev", None)
        self.git(clone, "submodule", "--quiet", "update", "--init")  # (as the setup does after an update)
        self.assertNotEqual(self.git(clone / "engine", "rev-parse", "HEAD"), old)
        restore()  # (the new version does not build)
        self.assertEqual((clone / "g.txt").read_text(), "game 1")
        self.assertEqual(self.git(clone / "engine", "rev-parse", "HEAD"), old)
        self.assertEqual(self.git(clone, "status", "--porcelain"), "")


if __name__ == "__main__":
    unittest.main()
