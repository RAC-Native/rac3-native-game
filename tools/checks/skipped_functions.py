#!/usr/bin/env python3
"""A level's functions the generated code does not have. A call through a pointer to one is skipped (the dispatcher's [TODO_PORT] line,
once an address, in the log) and the game goes on without it: the taxi's smoke stayed in the air that way (a0240d8).

    python3 tools/checks/skipped_functions.py [level ..]                    (no level given: every one)
    python3 tools/checks/skipped_functions.py --since <commit> [level ..]   what the scan of that commit missed and today's finds
    --show with either: the code of each function, and the code or the words around what names it

Reads the levels' images and the generated code the setup made; no game run, no build. A line a function, the levels with the same code
on it: `pointer` a word of the data is its address, `made` a generated function makes it (a lui and what is added to it). Listed is what
no generated function has or holds and can start a function: a stack frame, or code that what is before it does not go on to. A number
that looks like such an address is listed too: --show tells them apart. Not seen: an address whose halves two branches set."""
import bisect
import glob
import json
import os
import re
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


def ends(w):
    """Whether the code after the instruction w and its delay slot is not reached from it: jr, j, b."""
    return w >> 26 == 0 and w & 0x3f == 8 or w >> 26 == 2 or w >> 16 == 0x1000


def begins(img, t):
    """Whether a function can start at t: a stack frame opened there, or code that what is before it does not go on to."""
    if img.word(t) >> 16 == 0x27bd and img.word(t) & 0x8000:
        return True
    p = t - 4
    while img.word(p) == 0 and t - p < 32:
        p -= 4
    return ends(img.word(p) or 0) or ends(img.word(p - 4) or 0)


def makers(img, heads):
    """{code address: [where the code makes it]}: the registers' constants (lui, addiu / addu / ori on them, copies) in the order of the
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
                    out.setdefault(v, []).append(a)
    return out


def listing(img, a, n):
    return '\n'.join('      %08x %08x %s' % (x, img.word(x), ' '.join(r5900dis.text(img.word(x), x)))
                     for x in range(a, a + 4 * n, 4) if img.word(x) is not None)


def shape(img, a):
    """The function's first words without what a relink moves, up to its return: the same function on another level has the same."""
    out = []
    for x in range(a, a + 128, 4):
        w = img.word(x)
        if w is None:
            break
        out.append(level_map.mask(w))
        if w == JR_RA:
            break
    return tuple(out)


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
    old, shown = None, '--show' in args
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
    groups, unnamed, dead = {}, 0, 0
    for n in levels:
        img = image.image('level%d' % n)
        lo, hi = img.code[-1]
        if old:
            have, labels = set(level_unit.callbacks(img)), set()
            new = have - old(n) - img.jal_targets()
        else:
            unit = os.path.join(top, 'level%d.cpp' % n)
            if not os.path.isfile(unit):
                print('level %d: no generated code' % n)
                continue
            have, labels = in_unit(unit)
            new = None
        heads = sorted(img.jal_targets() | have)
        made = makers(img, set(heads))
        first = (CORE_END - img.base) // 4
        points = {}
        for i, w in enumerate(img.words()[first:], first):
            if lo <= w < hi and w & 3 == 0 and not lo <= img.base + 4 * i < hi:
                points.setdefault(w, img.base + 4 * i)
        if new is None:
            new = {t for t in made.keys() | points.keys() if t not in have and t not in labels and begins(img, t)}
        for a in sorted(new):
            how = ('pointer', points[a]) if a in points else None
            for by in made.get(a, []):  # (made by a generated function rather than by code nothing calls either)
                k = bisect.bisect_right(heads, by) - 1
                if old or k >= 0 and heads[k] in have:
                    how = how or ('made', by)
            if how is None:
                unnamed += a not in made
                dead += a in made
                continue
            groups.setdefault(shape(img, a), []).append((n, a) + how)
    for g in sorted(groups.values()):
        n, a, how, by = g[0]
        print('%08x on level %d, %s at %08x%s' % (a, n, how, by, '' if len(g) == 1 else '; the same code on %d levels: %s' % (
            len({x[0] for x in g}), ' '.join('%d:%x' % x[:2] for x in g[1:]))))
        if shown:
            img = image.image('level%d' % n)
            print(listing(img, a, 10))
            print('    %s here:' % how)
            print(listing(img, by - 24, 10) if how == 'made' else '      ' + ' '.join('%08x' % (img.word(x) or 0) for x in range(by - 16, by + 20, 4)))
    print('%d functions on %d levels; left out: %d addresses made only by code that is not generated either%s'
          % (len(groups), len(levels), dead, '' if not old else ', %d with no address seen' % unnamed))
    return 1 if groups else 0


if __name__ == '__main__':
    sys.exit(main())
