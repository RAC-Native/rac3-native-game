#!/usr/bin/env python3
# usage: gen_world_vu.py gen [--out ROOT] [--only NAME]
#        gen_world_vu.py --files
#
# The VU1 micro programs of the 3D, ported (decision 5): the world passes' sets (tfrag, tie, shrub), the mobys' and the
# particles', and set 8 (the strips some mobys draw), each MPG'd by the frame's chain into micro memory from address 0, read from the game image (vu_micro.py,
# the core's data) and written to ROOT/src/game/vu/vu1_<name>.cpp (the exact step function, tools/codegen/vu2cpp.py) and
# vu1_<name>_fast.cpp (the fast form, tools/codegen/vu2cpp_fast.py), registered by src/game/vu/vu_programs.cpp.
# The generated code is translated from the original microcode, as rac1-native-game's world_vu1_<set>.cpp: it is never
# in the repository. tfrag A and B and shrub B are Ratchet & Clank 1's programs word for word (the same hashes as
# rac1-native-game's), shrub A and the mobys' differ from RC1's by a few instructions, the ties' are RAC3's own.
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]
import vu_sets  # noqa: E402

# the starts (MSCAL addresses) seen in level 1's frames, every program's (RAC3_VU_FALLBACK=1): the fast form's entries (one
# a program never takes only splits a block; one past its end is left out)
STARTS = [0x000, 0x002, 0x006, 0x008, 0x00a, 0x00e, 0x010, 0x011, 0x012, 0x014, 0x015, 0x016, 0x063]
# name, instructions, fnv1a64 of them (the hash the registration checks), the address of the set's first instruction in
# the core (its first MPG's code right before it), the fast form's entries
SETS = [
    ('particles', 0x0de, 0xfe3067f86e1fab03, 0x00101158, STARTS),
    ('shrub_a', 0x16d, 0xb7894574d3f166a7, 0x00101868, STARTS),
    ('shrub_b', 0x24d, 0x202c265b05300479, 0x001023f8, STARTS),
    ('tfrag_a', 0x74c, 0x7af1655d8332d13d, 0x00103688, STARTS),
    ('tfrag_b', 0x3ba, 0x2a1b011291666a63, 0x00107138, STARTS),
    ('tie_a', 0x479, 0x3d017741d48d1d9f, 0x00108f38, STARTS),
    ('tie_b', 0x7c6, 0x9c77b64d8efe7250, 0x0010b338, STARTS),
    ('moby', 0x537, 0x0e6e21c399bc24bb, 0x00110798, STARTS),
    ('set8', 0x24c, 0x3dc739c28ad6ece5, 0x0010f508, STARTS),
]

# The VU0 sets (4 KB of micro memory): name, the MPG codes in the core that load them (each its own micro address), the
# range ported, its fnv1a64, the entries (the starts seen in level 1, RAC3_VU_FALLBACK=1, and rac1-native-game's). The
# skinning (0x000..0x147) is Ratchet & Clank 1's word for word.
VU0_SETS = [
    ('skin', [0x0010008c, 0x00100894], 0x000, 0x147, 0x007ee420f0ef0448, [0x000, 0x111, 0x121, 0x12d]),
    ('set190', [0x0010f1ac], 0x190, 0x1ef, 0xbb549d3698a11c93, [0x190, 0x192, 0x1b4, 0x1b6, 0x1e2]),
    ('set_c9', [0x00100aec], 0x000, 0x0c8, 0x0fd449c039e801a3, [0x000, 0x02a, 0x02c, 0x058, 0x084]),
    ('set_d4', [0x001159bc], 0x000, 0x0d3, 0xe0596ddf212fec50, [0x000, 0x02a, 0x02c, 0x058, 0x084]),
]

WHAT = {'particles': 'the particles\' program', 'shrub_a': 'the shrub pass, program A', 'shrub_b': 'the shrub pass, program B',
        'tfrag_a': 'the tfrag pass, program A', 'tfrag_b': 'the tfrag pass, program B', 'tie_a': 'the tie pass, program A',
        'tie_b': 'the tie pass, program B', 'moby': 'the mobys\' program',
        'set8': 'set 8 (0x1dfbdc = 8: 0x4051b8 uploads it for 16 mobys\' draws; textured strips of 16 vertices)'}

# (the files' heads, the writing: the engine's vu_sets.py)
W = vu_sets.Sets(HERE, 'rac3', 'RAC3_', SETS, VU0_SETS, WHAT, includes='#include <runtime/vu/vu_bubble.h>\n')
files, vu0_set = W.files, W.vu0_set

if __name__ == '__main__':
    W.main()
