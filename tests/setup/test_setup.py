"""RAC3's part of the setup (tools/setup.py): its discs and options, on made-up disc images; the shared part has its tests in rac-engine
(tests/setup). No game data, nothing built or downloaded. From the repository's root: python3 tests/setup/test_setup.py"""
import contextlib
import importlib.util
import io
import json
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import engine_fetch  # noqa: E402

with mock.patch.object(engine_fetch, "ensure"):  # (the engine that is there, pinned or not)
    spec = importlib.util.spec_from_file_location("rac3_setup", REPO / "tools" / "setup.py")
    setup = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(setup)


def make_disc(path, boot, **more):
    """An ISO9660 image: SYSTEM.CNF, the boot ELF and `more` in its root."""
    files = {"SYSTEM.CNF": f"BOOT2 = cdrom0:\\{boot};1\r\n".encode(), boot: b"\x7fELF " + boot.encode(), **more}
    root, data, lba = b"", b"", 19
    for name, content in files.items():
        r = bytearray(33) + name.encode() + b";1"
        r += b"\0" * (len(r) % 2)
        r[0], r[32] = len(r), len(name) + 2
        struct.pack_into("<I", r, 2, lba)
        struct.pack_into("<I", r, 10, len(content))
        root += bytes(r)
        data += content.ljust(2048, b"\0")
        lba += 1
    pvd = bytearray(2048)
    pvd[0:6] = b"\x01CD001"
    struct.pack_into("<I", pvd, 158, 18)
    struct.pack_into("<I", pvd, 166, 2048)
    path.write_bytes(b"\0" * (16 * 2048) + bytes(pvd) + b"\0" * 2048 + root.ljust(2048, b"\0") + data)
    return path


class Rac3Test(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(os.path.realpath(tmp.name))
        (self.dir / "tools").mkdir()
        (self.dir / "tools" / "setup.json").write_bytes((REPO / "tools" / "setup.json").read_bytes())
        self.us = make_disc(self.dir / "us.iso", "SCUS_973.53", **{"I5BOOTN.ELF": b"\x7fELF multiplayer"})
        self.pal = make_disc(self.dir / "pal.iso", "SCES_524.56")
        self.ran = []

    def run_setup(self, *args):
        """Its exit status; the commands it would run are in self.ran."""
        s = setup.Rac3(str(self.dir), engine_fetch)
        out = io.StringIO()
        with mock.patch.object(s, "run", lambda *cmd: self.ran.append([os.path.basename(str(c)) for c in cmd])), \
                mock.patch.object(setup.Setup, "generate", lambda _: self.ran.append(["generate"])), \
                mock.patch.object(s, "bundle_dlls"), \
                mock.patch("rac_setup.system.check_system"), contextlib.redirect_stdout(out):
            (self.dir / "build").mkdir(exist_ok=True)
            try:
                code = s.main([str(a) for a in args])
            except SystemExit as e:
                code = e.code
        self.out = out.getvalue()
        return code

    def state(self):
        return json.loads((self.dir / "assets" / "setup-state.json").read_text())

    def test_the_discs_alone(self):
        self.assertEqual(self.run_setup("--iso", self.us, "--data-iso", self.pal, "--no-build"), 0)
        self.assertEqual(self.ran, [])
        self.assertIn("[3/3]", self.out)
        self.assertEqual(self.state(), {"iso": str(self.us), "boot_elf": "SCUS_973.53", "data_isos": [str(self.pal)]})
        self.assertEqual((self.dir / "assets/dumps/I5BOOTN.ELF").read_bytes(), b"\x7fELF multiplayer")
        self.assertEqual((self.dir / "assets/dumps/SCUS_973.53").read_bytes(), b"\x7fELF SCUS_973.53")
        self.assertEqual((self.dir / "assets/iso/data-discs.txt").read_text().splitlines()[1:], [str(self.pal)])
        self.assertEqual(self.run_setup("--no-build"), 0)  # (both remembered)
        self.assertEqual(self.state()["data_isos"], [str(self.pal)])

    def test_a_data_disc_in_a_copied_folder(self):
        old = self.dir / "old"
        for d in (old, self.dir / "discs"):
            d.mkdir()
            make_disc(d / "pal.iso", "SCES_524.56")
        (old / "discs").mkdir()
        (old / "pal.iso").rename(old / "discs" / "pal.iso")
        (self.dir / "build").mkdir()
        (self.dir / "build" / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={old.as_posix()}\n")
        self.assertEqual(self.run_setup("--iso", self.us, "--no-build"), 0)
        state = {**self.state(), "data_isos": [str(old / "discs" / "pal.iso")]}
        (self.dir / "assets" / "setup-state.json").write_text(json.dumps(state))
        self.assertEqual(self.run_setup("--no-build"), 0)
        self.assertEqual(self.state()["data_isos"], [str(self.dir / "discs" / "pal.iso")])  # (the copy's, not the first folder's)

    def test_a_data_disc_of_the_same_build(self):
        self.assertIn("the same build", self.run_setup("--iso", self.us, "--data-iso", self.us, "--no-build"))
        other = make_disc(self.dir / "other.iso", "SCUS_123.45")
        self.assertIn("SCUS_123.45", self.run_setup("--iso", self.us, "--data-iso", other, "--no-build"))

    def test_the_european_disc_has_no_code_yet(self):
        self.assertIn("SCUS-97353", self.run_setup("--iso", self.pal, "--no-play"))
        self.assertEqual(self.ran, [])

    def test_the_whole_setup(self):
        level_image = mock.Mock(level_records=lambda iso, level: None if level > 2 else ())
        with mock.patch.dict(sys.modules, level_image=level_image):
            self.assertEqual(self.run_setup("--iso", self.us, "--no-play", "-j", "2"), 0)
        self.assertIn("[8/8]", self.out)
        steps = [c[0] if c[0] != "cmake" else " ".join(c[c.index("--target") + 1:] if "--target" in c else c[-1:])
                 for c in self.ran if not c[0].startswith("python")]
        self.assertEqual(steps, ["-DRAC3_NO_GENERATED=ON", "rac3-unpack", "rac3-unpack", "rac3-unpack", "rac3-levelcore",
                                 "rac3-levelcore", "generate", "-DRAC3_NO_GENERATED=OFF", "2", "rac3-worldexport", "rac3-mobyexport",
                                 "rac_pack", "rac-pack", "rac3-modcook", "rac3-modcook"])
        self.assertEqual([c[3] for c in self.ran if "level_image.py" in c], ["1", "2", "front2"])

    def test_the_mods_alone(self):
        self.assertEqual(self.run_setup("--mods"), 0)
        self.assertEqual([c[-1] for c in self.ran], ["rac3-modcook", "tools"])

    def test_check(self):
        self.assertEqual(self.run_setup("--check"), 10)
        self.assertIn("the game's assets, exported from the disc", self.out)

    def test_an_update_keeps_the_data_discs(self):
        s = setup.Rac3(str(self.dir), engine_fetch)
        s.args = s.arguments().parse_args(["--update", "--data-iso", str(self.pal)])
        self.assertEqual(s.update_arguments(), ["--data-iso", str(self.pal)])


if __name__ == "__main__":
    unittest.main()
