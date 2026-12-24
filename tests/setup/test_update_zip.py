"""tools/setup_update.py update_zip(): the source zip unpacked over a folder without git, and put back. GitHub is faked: no network.
Run: python3 tests/setup/test_update_zip.py"""
import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import setup_update as setup  # noqa: E402


class UpdateZip(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac3-update-")).resolve()
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        (self.dir / "assets").mkdir()
        # (for the whole test: restore() too must see this folder, not the real sources)
        patch = mock.patch.multiple(setup, ROOT=self.dir, BUILD_DIR=self.dir / "build", ask=lambda q, default: default,
                                    STATE_FILE=self.dir / "assets/setup-state.json")
        patch.start()
        self.addCleanup(patch.stop)

    def write(self, files):
        for rel, text in files.items():
            (self.dir / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.dir / rel).write_text(text)

    def sources(self):
        return {p.name: p.read_text() for p in (self.dir / "src").rglob("*.cpp")}

    def update(self, files):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as z:
            for rel, text in files.items():
                z.writestr(f"RAC-Native-rac3-native-game-0123456/{rel}", text)
        data.seek(0)
        with mock.patch.object(setup, "github_request", lambda path, timeout: contextlib.closing(data)), \
                contextlib.redirect_stdout(io.StringIO()):
            restore = setup.update_zip("stable", "v9.9.9")
            return self.sources(), restore

    def test_update_and_back(self):
        self.write({"src/a.cpp": "a1", "src/sub/b.cpp": "b1", "assets/mine.txt": "mine"})
        after, _ = self.update({"src/a.cpp": "a1", "src/sub/b.cpp": "b1", "src/old.cpp": "o1"})
        self.assertEqual(after, {"a.cpp": "a1", "b.cpp": "b1", "old.cpp": "o1"})
        after, restore = self.update({"src/a.cpp": "a2", "src/sub/b.cpp": "b1", "src/new.cpp": "n2", "assets/mine.txt": "theirs"})
        self.assertEqual(after, {"a.cpp": "a2", "b.cpp": "b1", "new.cpp": "n2"})
        self.assertEqual((self.dir / "assets/mine.txt").read_text(), "mine")
        restore()
        self.assertEqual(self.sources(), {"a.cpp": "a1", "b.cpp": "b1", "old.cpp": "o1"})

    @unittest.skipUnless(sys.platform == "win32", "Windows only")
    def test_both_ways_msys2_python_writes_paths(self):
        """With MSYSTEM set (an MSYS2 shell, Git Bash) MSYS2's Python writes paths with /, otherwise with \\."""
        for msystem in ("", "MINGW64"):
            r = subprocess.run([sys.executable, __file__, "UpdateZip.test_update_and_back"],
                               env=dict(os.environ, MSYSTEM=msystem), capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, f"MSYSTEM={msystem}\n{r.stderr}")


if __name__ == "__main__":
    unittest.main()
