#!/usr/bin/env python3
"""A level's functions the generated code does not have. A call through a pointer to one is skipped (the dispatcher's [TODO_PORT] line,
once an address, in the log) and the game goes on without it: the taxi's smoke stayed in the air that way (a0240d8).

    python3 tools/checks/skipped_functions.py [level ..]                    (no level given: every one)
    python3 tools/checks/skipped_functions.py --since <commit> [level ..]   what the scan of that commit missed and today's finds
    --show with either: the code of each named one, and the code or the words around what names it

Reads the levels' images and the generated code the setup made; no game run, no build. The first form lists the code that is neither a
function nor part of one there and either starts after a function's end, neither called nor branched to, or has its address made by the
code: `pointer` a word of the image is its address, `made` the code makes it (by a lui and what is added to it), `unnamed` neither
(often code the game itself never uses)."""
import glob
import json
import os
import re
import struct
import subprocess
import sys
import types

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CODEGEN = os.path.join(R, 'tools', 'codegen')
sys.path[:0] = [CODEGEN, os.path.join(R, 'engine', 'tools', 'codegen')]
import image  # noqa: E402
import level_map  # noqa: E402
import level_unit  # noqa: E402
import r5900dis  # noqa: E402

JR_RA = 0x03e00008
CORE_END = 0x1d5680  # (the core is the same on every level: it holds no address of one, as level_unit.callbacks takes it)


def generated():
    """The folder of the levels' generated code: RAC3_GENERATED_SRC, the setup's, or the one a build here was configured with."""
    tops = [os.environ.get('RAC3_GENERATED_SRC'), os.path.join(image.ASSETS, 'generated', 'src')]
    for c in sorted(glob.glob(os.path.join(R, 'build*', 'CMakeCache.txt'))):
        tops += re.findall(r'^RAC3_GENERATED_SRC:\w+=(.+)$', open(c, errors='replace').read(), re.M)
    for top in tops:
        for d in (os.path.join(top, 'game', 'level'), os.path.join(top, 'src', 'game', 'level')) if top else ():
            if glob.glob(os.path.join(d, 'level[0-9]*.cpp')):
                return d
    return None


def in_unit(path):
    """(the functions the level's unit registers, the labels inside them: a switch's cases too)"""
    text = open(path, errors='replace').read()
    return ({int(a, 16) for a in re.findall(r'\bdispatch_register\w*\(0x([0-9a-f]+)', text)},
            {int(a, 16) for a in re.findall(r'\bL_([0-9a-f]+):', text)})


def starts(img):
    """The code addresses right after a function's end (its jr ra, the delay slot, maybe nops) that no call and no branch names."""
    lo, hi = img.code[-1]
    named = img.jal_targets() | img.branch_targets(lo, hi)
    out = []
    a = lo
    while a < hi:
        if img.word(a) == JR_RA:
            a += 8
            while a < hi and img.word(a) == 0:
                a += 4
            if a < hi and a not in named:
                out.append(a)
        else:
            a += 4
    return out


def makers(img, heads):
    """{code address: where the code makes it}: the registers' constants (lui, addiu / addu / ori on them, copies) in the order of the
    code, forgotten where a function starts (`heads`) and, the callee's to use, after a call. What only another path sets is not seen."""
    lo, hi = img.code[-1]
    val, called, out = {}, None, {}
    for a in range(lo, hi, 4):
        if a in heads:
            val, called = {}, None
        elif a == called:
            val = {r: v for r, v in val.items() if 16 <= r <= 23 or r in (28, 30)}
        w = img.word(a)
        op, rs, rt, rd = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        if op == 3 or op == 0 and w & 0x3f == 9:
            called = a + 8
        v, r = None, level_map.writes(w)
        if op == 0xf:
            v = (w & 0xffff) << 16
        elif op == 9 and rs in val:
            v = val[rs] + (w & 0xffff) - ((w & 0x8000) << 1) & 0xffffffff
        elif op == 0xd and rs in val:
            v = val[rs] | w & 0xffff
        elif op == 0 and w & 0x7ff in (0x2d, 0x21, 0x25) and (rs == 0) != (rt == 0):  # a copy
            v = val.get(rs + rt)
        if r is not None:
            val.pop(r, None)
            if v is not None and r != 0:
                val[r] = v
                if op != 0xf and op != 0 and lo <= v < hi and v & 3 == 0:
                    out.setdefault(v, a)
    return out


def show(img, a, by, code, have):
    """The start of the function at a; around `by`, the instructions, and whether a generated function holds them, or the words."""
    def text(x):
        w = img.word(x)
        return '' if w is None else '      %08x %08x %s' % (x, w, ' '.join(r5900dis.text(w, x)))
    print('\n'.join(text(x) for x in range(a, a + 40, 4)))
    if not code:
        print('    around the word: ' + ' '.join('%08x' % (img.word(x) or 0) for x in range(by - 32, by + 36, 4)))
        return
    b = by
    while b > img.code[-1][0] and img.word(b - 8) != JR_RA:
        b -= 4
    inside = have is not None and any(x in have for x in range(b, by + 4, 4))
    print('    made here%s:' % ('' if have is None else ', in a generated function' if inside else ', in code not generated either'))
    print('\n'.join(text(x) for x in range(by - 32, by + 20, 4)))


def old_scan(commit):
    src = subprocess.run(['git', '-C', R, 'show', commit + ':tools/codegen/level_unit.py'], check=True, capture_output=True, text=True).stdout
    m = types.ModuleType('level_unit_old')
    m.__file__ = os.path.join(CODEGEN, 'level_unit.py')
    exec(compile(src, commit + ':level_unit.py', 'exec'), m.__dict__)

    def listed(n):  # (level 1's list is written by hand; the others' take its functions at their copies too)
        if n == 1:
            text = subprocess.run(['git', '-C', R, 'show', commit + ':tools/codegen/gen/mkall/level1.json'], check=True, capture_output=True, text=True).stdout
            skel = subprocess.run(['git', '-C', R, 'show', commit + ':tools/codegen/gen/skel/game/level/level1.cpp.skel'],
                                  check=True, capture_output=True, text=True).stdout  # (every function the unit has)
            return {int(x, 16) for x in json.loads(text)['callbacks'] + re.findall(r'\blv1_([0-9a-f]+)_tr\b', skel)}
        return {int(x, 16) for x in m.spec(n)['callbacks']}
    return listed


def main():
    args = sys.argv[1:]
    old = None
    shown = '--show' in args
    args = [x for x in args if x != '--show']
    if '--since' in args:
        i = args.index('--since')
        old = old_scan(args[i + 1])
        del args[i:i + 2]
    levels = [int(x) for x in args] or image.levels()
    if not levels:
        sys.exit('no level images under %s: run the setup first' % image.ASSETS)
    top = None if old else generated()
    if not old and top is None:
        sys.exit("no generated code of the levels: run the setup, or set RAC3_GENERATED_SRC to the build's")
    total = 0
    for n in levels:
        img = image.image('level%d' % n)
        inside, have, labels = 0, None, set()
        if old:
            new = sorted(set(level_unit.callbacks(img)) - old(n) - img.jal_targets())
            made = makers(img, img.jal_targets() | set(level_unit.callbacks(img)))
        else:
            unit = os.path.join(top, 'level%d.cpp' % n)
            if not os.path.isfile(unit):
                print('level %d: no generated code' % n)
                continue
            have, labels = in_unit(unit)
            after = [a for a in starts(img) if a not in have]
            inside = sum(a in labels for a in after)
            after = [a for a in after if a not in labels]
            made = makers(img, img.jal_targets() | have | set(after))
            new = sorted(set(after) | {t for t in made if t not in have and t not in labels})
        words = struct.unpack_from('<%dI' % (len(img.data) // 4), img.data, 0)
        wanted = set(new)
        points = {}
        for i, w in enumerate(words):
            if w in wanted and img.base + 4 * i >= CORE_END:
                points.setdefault(w, img.base + 4 * i)
        for a in new:
            how = ('pointer at %08x' % points[a] if a in points else 'made at %08x' % made[a] if a in made else 'unnamed')
            print('level %d: %08x %s' % (n, a, how))
            if shown and (a in points or a in made):
                show(img, a, points.get(a) or made[a], a not in points, None if have is None else have | labels)
        named = sum(a in points or a in made for a in new)
        total += named
        print('level %d: %d functions, %d of them named; %d more are parts of a generated function (the cases of a switch)'
              % (n, len(new), named, inside), flush=True)
    return 1 if total else 0


if __name__ == '__main__':
    sys.exit(main())
