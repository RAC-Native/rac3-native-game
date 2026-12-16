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
sys.path.insert(0, HERE)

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

HEAD_EXACT = '''// Ported VU1 micro code (tools/codegen/gen_world_vu.py: tools/codegen/vu2cpp.py, instruction by instruction): {what},
// {n} instructions, MPG'd from the core's data at {src:#010x} into micro memory 0x000..{last:#05x} by the frame's chain.
// Each step runs the instruction at the pipeline's pc exactly as the VU interpreter does (runtime/vu/vu_native.h).
#include <game/vu/vu_programs.h>

#include <runtime/vu/vu_bubble.h>
#include <runtime/vu/vu_native.h>

namespace rac3 {{

// orig: {src:#010x} (micro 0x000..{last:#05x}: {what})
'''

HEAD_FAST = '''// Ported VU1 micro code, fast form (tools/codegen/gen_world_vu.py: tools/codegen/vu2cpp.py --fast): the same program as
// vu1_{name}.cpp, as basic blocks in one function, the flags kept only where a later instruction (or the caller) can
// read them, the float ops on four lanes at once (runtime/vu/vu_native_fast.h). Observably identical to the exact port
// and to the VU interpreter (RAC3_VU_SELFCHECK=1 compares it with the interpreter at every start).
#include <game/vu/vu_programs.h>

#include <runtime/vu/vu_bubble.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

namespace rac3 {{

// orig: {src:#010x} (micro 0x000..{last:#05x}: {what})
'''


HEAD_VU0 = '''// Ported VU0 micro code (tools/codegen/gen_world_vu.py: tools/codegen/vu2cpp.py{fast}): micro {first:#05x}..{last:#05x},
// MPG'd from the core's data ({src}). {form}
#include <game/vu/vu_programs.h>

#include <runtime/vu/vu_bubble.h>
#include <runtime/vu/vu_native.h>
{fast_inc}
namespace rac3 {{

// orig: {src0:#010x} (VU0 micro {first:#05x}..{last:#05x})
'''


def files():
    out = []
    for name, *_ in SETS:
        out += ['src/game/vu/vu1_%s.cpp' % name, 'src/game/vu/vu1_%s_fast.cpp' % name]
    for name, *_ in VU0_SETS:
        out += ['src/game/vu/vu0_%s.cpp' % name, 'src/game/vu/vu0_%s_fast.cpp' % name]
    return out


def vu0_set(img, mpgs, first, last, h):
    import vu_micro
    mem = bytearray(4096)
    for va in mpgs:
        vu_micro.apply_mpg(img, mem, va)
    got = vu_micro.fnv(mem[first * 8:(last + 1) * 8])
    assert got == h, 'VU0 set 0x%x..0x%x: hash %016x, expected %016x' % (first, last, got, h)
    return bytes(mem)


def main():
    a = sys.argv[1:]
    if '--files' in a:
        print('\n'.join(files()))
        return
    if not a or a[0] != 'gen':
        sys.exit('usage: gen_world_vu.py gen [--out ROOT] [--only NAME] | --files')
    import gen_common
    import image
    import vu2cpp
    import vu2cpp_fast
    import vu_micro
    vu2cpp.TGT_MASK = 0x7ff  # (VU1's 2048-instruction micro memory: branch / JR targets wrap)
    root = a[a.index('--out') + 1] if '--out' in a else os.path.join(HERE, '..', '..', 'assets', 'generated')
    only = a[a.index('--only') + 1] if '--only' in a else None
    img = image.image('main')
    out = os.path.join(root, 'src', 'game', 'vu')
    os.makedirs(out, exist_ok=True)
    for name, n, h, src, entries in SETS:
        if only is not None and name != only:
            continue
        mem = vu_micro.world(img, src - 4, n, h)[:n * 8]  # (the MPG code right before the set's first instruction)
        mem += b'\0' * (16384 - len(mem))
        last = n - 1
        fmt = dict(name=name, n=n, last=last, src=src, what=WHAT[name])
        exact = HEAD_EXACT.format(**fmt) + vu2cpp.gen(mem, 0, last, 'vu1_%s_step' % name, [e for e in entries if e < n]) + '\n\n}  // namespace rac3\n'
        gen_common.write_if_changed(os.path.join(out, 'vu1_%s.cpp' % name), exact)
        fast = HEAD_FAST.format(**fmt) + vu2cpp_fast.gen_fast(mem, 0, last, 'vu1_%s_fast' % name, [e for e in entries if e < n], 'vu1_%s_step' % name, False, 2048,
                                                              False, None) + '\n\n}  // namespace rac3\n'
        gen_common.write_if_changed(os.path.join(out, 'vu1_%s_fast.cpp' % name), fast)
    for name, mpgs, first, last, h, entries in VU0_SETS:
        if only is not None and name != only:
            continue
        mem = vu0_set(img, mpgs, first, last, h)
        src = ', '.join('MPG %#010x' % m for m in mpgs)
        exact = HEAD_VU0.format(fast='', first=first, last=last, src=src, src0=mpgs[0] + 4, fast_inc='',
                                form='Each step runs the instruction at the pipeline\'s pc exactly as the VU interpreter does, resumable at any address.')
        exact += vu2cpp.gen(mem, first, last, 'vu0_%s_step' % name, entries) + '\n\n}  // namespace rac3\n'
        gen_common.write_if_changed(os.path.join(out, 'vu0_%s.cpp' % name), exact)
        fast = HEAD_VU0.format(fast=' --fast', first=first, last=last, src=src, src0=mpgs[0] + 4, fast_inc='#include <runtime/vu/vu_native_fast.h>\n',
                               form='The fast form of vu0_%s.cpp: basic blocks, a taken backward jump a stop (the EE looks at VU0 there).' % name)
        fast += vu2cpp_fast.gen_fast(mem, first, last, 'vu0_%s_fast' % name, entries, 'vu0_%s_step' % name, True, 512, False, None) + '\n\n}  // namespace rac3\n'
        gen_common.write_if_changed(os.path.join(out, 'vu0_%s_fast.cpp' % name), fast)


if __name__ == '__main__':
    main()
