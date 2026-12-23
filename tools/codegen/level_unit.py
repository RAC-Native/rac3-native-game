#!/usr/bin/env python3
# usage: level_unit.py <level> [--check]
#
# A level's unit, made from its image (tools/codegen/image.py `level<N>`) instead of a hand-written gen/mkall/<unit>.json:
# levels 2.. run the same engine as level 1, relinked (docs/reversing/overlay_layout.md), and their units are level 1's
# made again for their own code:
#   entries     none: the level's entry (load_overlay's) is a callback, registered with the dispatcher under the level's
#               overlay (crt0's main calls it through dispatch_call_ported)
#   callbacks   level 1's (gen/mkall/level1.json) at their copies, and every code address the image takes as a value (a lui / addiu pair in the code, or a word of the data) that
#               starts a function (a jal target, a stack frame's opening, or the code after a function's jr ra), in the
#               level's code record: level 1's method (its callbacks, commit 1f76c77), --check compares it with level 1's
#   glue        level 1's (gen/mkall/level1.glue: core calls)
#   ports       the host routines declared for level 1 (`orig(level1):` declarations that are no entry of level 1's unit:
#               the movie player, the delay, the WAD decompressor) at their level N addresses, by the level map
#               (tools/codegen/level_map.py); level 1's generated entries stay level 1's (the hand ports reach level N's
#               copies through the dispatcher, src/game/level_map.h)
#   hooks       level 1's hook points (gen/hooks.txt) at their level N addresses, by the level map: a call there goes
#               through dispatch_hook under level 1's address (the hook's key), so the host's hooks are installed once
# The skeleton is the run's order (no gen/skel file). The levels: LEVELS below (the setup generates those).
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
W = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]  # (the translators the games share: engine docs/codegen.md)
import image  # noqa: E402
import level_map  # noqa: E402

# The levels generated besides level 1 (each a ~40 MB C++ file, ~25 MB of code built): the story's (2..36; 15, 25, 37, 38 are no
# levels: the level table's slots are empty). A level
# outside the list stops at its entry (TODO_PORT), as before.
LEVELS = [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22, 23, 24, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36]

LUI_REACH = 512  # (words back from an addiu for its lui on another path: level 9's 0x350188, 53 words)


def callbacks(img):
    """The function starts the image's code record takes the address of (code or data), as level 1's list was made."""
    lo, hi = img.code[-1]
    jal = img.jal_targets()

    def start(t):
        if not (lo <= t < hi) or t & 3:
            return False
        if t in jal:
            return True
        w = img.word(t)
        if (w >> 16) == 0x27bd and (w & 0x8000):  # addiu sp,sp,-N
            return True
        # (the code after a function's jr ra and its delay slot, maybe a nop of padding after them)
        # (level 4's 0x35fd08: jr ra, its delay slot, then the epilogue's addiu sp and a nop: a jr ra in the last four words)
        return any(img.word(t - 4 * k) == 0x03e00008 for k in (2, 3, 4))

    to = img.branch_targets(lo, hi)

    def follows(t):
        """A function right after another's end (its jr ra, the delay slot, maybe nops) that no branch or call names."""
        if not (lo <= t < hi) or t & 3 or t in jal or t in to:
            return False
        k = 1
        while img.word(t - 4 * k) == 0 and img.word(t - 4 * k - 4) != 0x03e00008:
            k += 1
        return img.word(t - 4 * k - 4) == 0x03e00008

    out = []
    seen = set()
    # the data: every word of the image above the core that is such a start
    n = len(img.data) // 4
    words = struct.unpack_from('<%dI' % n, img.data, 0)
    for i, w in enumerate(words):
        a = img.base + 4 * i
        if a < 0x1d5680:
            continue
        # (a function, or a label a pointer of the data reaches: a `jr ra` stub (level 2's 0x3c2c88, 0x327448), the code after a
        # `jr <reg>` (0x31096c); mkall leaves out those that branch back before themselves)
        stub = lo <= w < hi and (w & 3) == 0 and (img.word(w) == 0x03e00008 or
                                                  ((img.word(w - 8) >> 26) == 0 and (img.word(w - 8) & 0x3f) == 8) or
                                                  (img.word(w - 4) == 0 and (img.word(w - 8) >> 16) == 0x27bd))  # (after an epilogue: level 4's 0x35fd08)
        if (start(w) or stub) and w not in seen:
            seen.add(w)
            out.append(w)
    # the code: lui r,hi then addiu / ori r',r,lo
    all_words = img.words()
    hi_of = {}
    for a in range(lo, hi, 4):
        w = img.word(a)
        op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
        if op == 0xf:
            hi_of[rt] = (w & 0xffff) << 16
            continue
        if op in (9, 0xd) and rs in hi_of:
            imm = w & 0xffff
            t = (hi_of[rs] + (imm - ((imm & 0x8000) << 1) if op == 9 else imm)) & 0xffffffff
            if start(t) and t not in seen:
                seen.add(t)
                out.append(t)
        elif op in (9, 0xd):  # (the lui on another path: the last lui of the register in the words before, at most LUI_REACH)
            lui = 0x3c000000 | (rs << 16)  # (a lui of rs: its opcode and rt; of the words before a, those in the image)
            i = (a - img.base) >> 2
            for k in range(1, min(LUI_REACH, i) + 1):
                x = all_words[i - k]
                if (x & 0xfc1f0000) == lui:
                    imm = w & 0xffff
                    t = (((x & 0xffff) << 16) + (imm - ((imm & 0x8000) << 1) if op == 9 else imm)) & 0xffffffff
                    if t not in seen and (start(t) if k <= 32 and rs == rt else follows(t)):
                        seen.add(t)
                        out.append(t)
                    break
        # (a lui's half copied to another register before its addiu: daddu / addu / or rd,rs,zero; level 5's 0x457100, the particles'
        # table: lui s6,0x45 .. daddu a2,s6,zero .. addiu a2,a2,0x7100)
        half = None
        if op == 0 and (w & 0x7ff) in (0x2d, 0x21, 0x25) and (rs == 0 or rt == 0):
            half = hi_of.get(rs or rt)
        r = level_map.writes(w)
        if r is not None:
            hi_of.pop(r, None)
            if half is not None:
                hi_of[r] = half
    # what opens a stack frame right after a function's end and nothing names: a function all the same, its address made in a way not
    # read above. Called without a port it stops the game (the dispatcher's TODO_PORT)
    for t in range(lo, hi, 4):
        if (img.word(t) >> 16) == 0x27bd and (img.word(t) & 0x8000) and t not in seen and follows(t):
            seen.add(t)
            out.append(t)
    return out


def spec(level):
    name = 'level%d' % level
    img = image.image(name)
    if img.entry is None:
        sys.exit('level_unit: level %d has no layout (assets/dumps/rac3_level%d.txt: run the setup)' % (level, level))
    cbs = [img.entry] + [c for c in callbacks(img) if c != img.entry]
    # and level 1's listed callbacks at their copies (an address inside a copy: the same offset): the entries its hand-written
    # routines compute (0x4a17b4 + 0xc * k, in level 4 0x4b0e38 ..), which no scan of addresses finds
    import level_map
    w = level_map.build(level)[0]
    have = set(cbs)
    for x in json.load(open(os.path.join(HERE, 'gen', 'mkall', 'level1.json')))['callbacks']:
        a1 = int(x, 16)
        an = None
        for f1, fn in w.copy.items():
            if f1 <= a1 < f1 + w.size[f1]:
                an = fn + (a1 - f1)
                break
        if an is None and w.labels:  # (past a copy's listing: a label the copies build, at the same distance from it)
            near = max((l for l in w.labels if l <= a1 and a1 - l < 0x100), default=None)
            if near is not None:
                an = w.labels[near] + (a1 - near)
        if an is not None and an not in have:
            have.add(an)
            cbs.append(an)
    return {
        'image': name,
        'entries': [],
        'helper_prefix': 'lv%d_' % level,
        'files': ['src/game/level/level%d.cpp' % level],
        'callbacks': ['%x' % c for c in cbs],
        'from_level': 1,
        '_glue': os.path.join(HERE, 'gen', 'mkall', 'level1.glue'),
        '_auto': True,
    }


def spec_front2():
    """The front end read back (tools/codegen/image.py `front2`), made from the boot module's unit front_main the same way."""
    img = image.image('front2')
    if img.entry is None:
        sys.exit('level_unit: the front end read back has no layout (assets/dumps/rac3_front2.txt: run the setup)')
    w = level_map.build('front2', 'main')[0]
    main = json.load(open(os.path.join(HERE, 'gen', 'mkall', 'front_main.json')))

    def at(x):
        a = int(x, 16)
        if a < level_map.CORE_END:
            return a
        return next((fn + (a - f) for f, fn in w.copy.items() if f <= a < f + w.size[f]), None)

    cbs = [img.entry] + [c for c in callbacks(img) if c != img.entry]
    cbs += [c for c in map(at, main['callbacks']) if c is not None and c not in cbs]
    return {
        'image': 'front2',
        'entries': [],
        'helper_prefix': 'front2_',
        'files': [FRONT2],
        'callbacks': ['%x' % c for c in cbs],
        'stubs': ['%x' % c for c in map(at, main['stubs']) if c is not None],
        'from_level': 'main',
        '_glue': os.path.join(HERE, 'gen', 'mkall', 'front_main.glue'),
        '_auto': True,
    }


FRONT2 = 'src/game/front/front2.cpp'

SKELETON_FRONT2 = '''// The front end as the game reads it back when a level is left for the title: its entry 0x%(entry)x and the closure of every function
// its code reaches, generated from its own code by tools/codegen (tools/codegen/level_unit.py: the boot module's unit made again for
// this image), registered with the dispatcher under the overlay kFrontAgain. Do not edit: fix the generator, then run ./setup.sh (or
// tools/codegen/generate_all.py --out assets/generated).
#include <game/lib/ee_regs.h>
#include <game/port_stubs.h>

#include <rac/math/mem.h>
#include <rac/math/motion.h>
#include <rac/math/trig.h>

namespace rac3 {

using namespace eer;

//@decls

%(gen)s
}  // namespace rac3
'''

SKELETON = '''// Level %(n)d's code: its entry 0x%(entry)x (the level's main loop) and the closure of every function its code reaches,
// generated from the level's own code by tools/codegen (tools/codegen/level_unit.py: level 1's unit made again for this
// level's image), its functions registered with the dispatcher under overlay %(n)d. Do not edit: fix the generator, then run
// ./setup.sh (or tools/codegen/generate_all.py --out assets/generated).
#include <game/lib/ee_regs.h>
#include <game/port_stubs.h>

namespace rac3 {

using namespace eer;

//@decls

%(gen)s
}  // namespace rac3
'''


def main():
    a = sys.argv[1:]
    lv = int(a[0])
    s = spec(lv)
    if '--check' in a and lv == 1:
        mine = set(int(x, 16) for x in s['callbacks'])
        theirs = set(int(x, 16) for x in json.load(open(os.path.join(HERE, 'gen', 'mkall', 'level1.json')))['callbacks'])
        print('level 1: auto %d, level1.json %d, both %d; only auto %d, only json %d' % (
            len(mine), len(theirs), len(mine & theirs), len(mine - theirs), len(theirs - mine)))
        print('only json:', ' '.join('%x' % x for x in sorted(theirs - mine)[:40]))
        print('only auto:', ' '.join('%x' % x for x in sorted(mine - theirs)[:40]))
        return
    print(json.dumps({k: v for k, v in s.items() if not k.startswith('_')}, indent=1)[:2000])
    print('callbacks:', len(s['callbacks']))


if __name__ == '__main__':
    main()
