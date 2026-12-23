#!/usr/bin/env python3
# usage: gen_mkall.py list | gen <unit> [--out ROOT] [--no-insn-comments] [--tmp DIR] | sync-skel <unit>
#
# The whole-function transliterations of tools/codegen/mkall.py, unit by unit: the driver is the engine's (its tools/codegen/
# mkall_units.py: what a unit is, gen/mkall/<unit>.json, .glue, gen/skel/); RAC3's part is its levels and the front end read back,
# made from level 1's unit and the boot module's.
import copy
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]
import level_unit  # noqa: E402
import mkall_units  # noqa: E402


class Levels:
    """The levels and the front end read back, made from level 1's unit and the boot module's (level_unit.py)."""

    @staticmethod
    def names():
        return ['level%d' % n for n in level_unit.LEVELS] + ['front2']

    _specs = {}

    @staticmethod
    def load(name):
        """(made once, the scan of the image taking seconds: a copy of it each time, the run's changes not seen by the next)"""
        if name not in Levels._specs:
            Levels._specs[name] = level_unit.spec_front2() if name == 'front2' else level_unit.spec(int(name[5:])) if name.startswith('level') else None
        return copy.deepcopy(Levels._specs[name])

    @staticmethod
    def files_of(name):
        return [level_unit.FRONT2] if name == 'front2' else ['src/game/level/%s.cpp' % name] if name.startswith('level') else None

    @staticmethod
    def skeleton(name, run, gen):
        front = name == 'front2'
        return (level_unit.SKELETON_FRONT2 if front else level_unit.SKELETON) % {'n': 0 if front else int(name[5:]), 'entry': int(run['callbacks'][0], 16), 'gen': gen}


mkall_units.setup(HERE, Levels)
_run = mkall_units.run


def run(name, tmp):
    """The engine's run, then the front end's copies of the shared maths written as calls (boot_math.py)."""
    fns, hdecls, reg, headers = _run(name, tmp)
    import boot_math
    boot_math.apply(name, fns, hdecls)
    return fns, hdecls, reg, headers


mkall_units.run = run  # (cmd_gen's)
units, files_of, load = mkall_units.units, mkall_units.files_of, mkall_units.load

if __name__ == '__main__':
    mkall_units.main(HERE, Levels)
