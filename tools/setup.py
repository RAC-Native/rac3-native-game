#!/usr/bin/env python3
"""rac3-native's setup (./setup.sh, setup.cmd; --help): the steps and the options of its own. The rest is shared by the games:
engine/tools/rac_setup (rac-engine docs/setup.md), with this game's names and numbers in tools/setup.json."""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import engine_fetch  # noqa: E402

engine_fetch.before_setup(ROOT, sys.argv[1:])  # (engine/ at the release this version pins)
sys.path.insert(0, os.path.join(ROOT, "engine", "tools"))
from rac_setup import disc  # noqa: E402
from rac_setup.console import say, step  # noqa: E402
from rac_setup.setup import Setup  # noqa: E402

CODE_DISC = "SCUS_973.53"  # (the build the ports are written against; the generated code is read from this one)


class Rac3(Setup):
    def arguments(self):
        ap = super().arguments()
        ap.add_argument("--data-iso", action="append", default=[],
                        help="another region's disc, as a source of data only (its languages: not used by the game yet, "
                             "docs/decisions.md 14); can be repeated")
        ap.add_argument("--no-build", action="store_true", help="only the discs' steps")
        ap.add_argument("--mods", action="store_true",
                        help="only cook the mods (mods/<mod>/ into assets/generated/mods/<mod>/: docs/mods.md), the game built")
        return ap

    def update_arguments(self):
        return [a for d in self.args.data_iso for a in ("--data-iso", os.path.abspath(d))]

    def work(self):
        if self.args.mods:
            self.engine_step(1)
            self.cook_mods()
            return 0
        if self.args.no_build:
            self.engine_step(3, builds=False)
            step(2, 3, "Your disc image")
            self.disc_step()
            step(3, 3, "The other discs")
            self.data_discs()
            return 0
        return super().work()

    # The code generators read the game's program, which the ported loader unpacks from the disc, and the game links the code they
    # write. So: rac3-unpack alone first (the loader and the hardware layer, configured without the generated code), the unpacking,
    # the generation, then the whole build.
    def steps(self):
        return [("The other discs", self.other_discs),
                ("Unpacking the game's code from the disc", self.unpack),
                ("Exporting the levels' textures", self.export_textures),
                ("Generating the game's code", self.generate),
                ("Building the game", self.build_game),
                ("Exporting the worlds, the mobys and the mods", self.export)]

    def extra_due(self):
        if os.path.isfile(os.path.join(self.assets, "generated", "mrp.pack")):
            return []
        return ["the game's assets, exported from the disc"]

    def disc_step(self):
        super().disc_step()
        # the multiplayer's executable (the main menu's MULTIPLAYER runs it by LoadExecPS2: docs/reversing/multiplayer.md), when the
        # disc has it: the same stub packs it, unpack() unpacks it (the multiplayer levels run on its core)
        files = disc.root_files(self.iso)
        if "I5BOOTN.ELF" in files:
            with open(os.path.join(self.dumps, "I5BOOTN.ELF"), "wb") as f:
                f.write(disc.read_file(self.iso, *files["I5BOOTN.ELF"]))

    def data_discs(self):
        """The data discs (none read by the game yet): their builds checked, listed for runtime/kernel/disc.cpp."""
        state = self.load_state()
        paths = []
        for d in dict.fromkeys([*(self.moved_here(d) for d in state.get("data_isos", [])), *(os.path.abspath(d) for d in self.args.data_iso)]):
            try:
                boot, _ = disc.boot_elf(d)
            except (OSError, ValueError) as e:
                sys.exit(f"{d}: {e}")
            known = self.game["discs"].get(boot)
            if known is None:
                sys.exit(f"{d}: this disc starts {boot}: not a Ratchet & Clank 3 disc the port knows "
                         f"({', '.join(k['serial'] for k in self.game['discs'].values())})")
            if boot == self.boot:
                sys.exit(f"{d}: the same build as the code disc")
            say(f"data disc: {known['serial']}, {known['region']} ({d})")
            paths.append(d)
        with open(os.path.join(self.assets, "iso", "data-discs.txt"), "w", encoding="utf-8") as f:
            f.write("# discs used as sources of data only (written by the setup)\n" + "".join(p + "\n" for p in paths))
        state["data_isos"] = paths
        self.save_state(state)

    def other_discs(self):
        self.data_discs()
        if self.boot != CODE_DISC:
            sys.exit(f"[setup] the game's code is generated from the North American disc ({self.game['discs'][CODE_DISC]['serial']}) "
                     "only, for now: give it with --iso (this disc can be added with --data-iso)")

    def unpack(self):
        self.configure("-DRAC3_NO_GENERATED=ON")
        self.compile("rac3-unpack")
        self.run(self.program("rac3-unpack"), self.dumps)
        multiplayer = os.path.join(self.dumps, "I5BOOTN.ELF")
        if os.path.isfile(multiplayer):  # (rac3_mp_main.bin)
            self.run(self.program("rac3-unpack"), self.dumps, multiplayer, "rac3_mp_main")
        # the levels' code, laid out above the core as the game loads it: the generators' images (every level the TOC has: the
        # generated levels' images, and the level map's, tools/codegen/level_map.py; ~4.5 MB each)
        sys.path.insert(0, os.path.join(self.root, "tools", "codegen"))
        import level_image
        for level in range(1, 128):
            if level_image.level_records(self.iso, level) is not None:
                self.python("tools/codegen/level_image.py", self.iso, level, "--out", self.dumps)
        # (the front end as the game reads it back when a level is left for the title: src/game/level_map.h kFrontAgain)
        self.python("tools/codegen/level_image.py", self.iso, "front2", "--out", self.dumps)

    def export_textures(self):
        """The levels' textures for the native renderer, from the levels' cores (docs/formats/level-core.md), as rac1's MRPT."""
        self.compile("rac3-levelcore")
        self.run(self.program("rac3-levelcore"), "export", self.iso, os.path.join(self.assets, "generated", "mrp"))

    def build_game(self):
        self.configure("-DRAC3_NO_GENERATED=OFF")
        self.compile()
        self.bundle_dlls()  # (before the exports: a setup closed during them leaves a program that starts)

    def export(self):
        mrp = os.path.join(self.assets, "generated", "mrp")
        # the world assets (docs/formats/level-core.md "The world asset"): the tfrags, shrub and tie classes as rac1's world.mrpw,
        # the shrub and tie packets traced on the generated shrub A and tie A programs (so after the generation)
        say("exporting the levels' worlds")
        self.run(self.program("rac3-worldexport"), self.iso, mrp)
        # the mobys (docs/formats/level-core.md "The mobys"): the levels' moby classes, the hero's armors and the classes of the TOC's
        # fourth header as rac1's <class>.mrpm, each packet traced on the generated moby program
        say("exporting the mobys")
        self.run(self.program("rac3-mobyexport"), self.iso, mrp)
        # the same assets in one file that holds every repeated model and texture once (the engine's rac/content/asset_pack.h): the
        # game reads a loose file first, then the pack (src/formats/generated_pack.h)
        say("packing the assets")
        self.compile("rac_pack")
        self.run(self.program("rac-pack"), mrp, mrp + ".pack")
        self.cook_mods()

    def cook_mods(self):
        """The mods (docs/mods.md): each folder of mods/ cooked by the engine's cookers into assets/generated/mods/<mod>/, which the
        game reads (runtime/kernel/mods.cpp); a mod whose build is up to date is not cooked again."""
        self.compile("rac3-modcook")
        say("cooking the mods")
        self.run(self.program("rac3-modcook"), os.path.join(self.root, "mods"), os.path.join(self.assets, "generated", "mods"),
                 self.assets, os.path.join(self.root, "engine", "tools"))


if __name__ == "__main__":
    sys.exit(Rac3(ROOT, engine_fetch).main())
