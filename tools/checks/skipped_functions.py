#!/usr/bin/env python3
"""A level's functions the generated code does not have. A call through a pointer to one is skipped (the dispatcher's [TODO_PORT] line,
once an address, in the log) and the game goes on without it: the taxi's smoke stayed in the air that way (a0240d8).

    python3 tools/checks/skipped_functions.py [level ..]                    (no level given: every one)
    python3 tools/checks/skipped_functions.py --since <commit> [level ..]   what the scan of that commit missed and today's finds
    --show with either: the code of each function, and the code or the words around what names it
    python3 tools/checks/skipped_functions.py --why <level>:<address> ..    all that is known of an address

Reads the levels' images and the generated code the setup made; no game run, no build. What is looked at: the code addresses that a word
of the data holds (`pointer`) or that a generated function makes (`made`: a lui and what is added to it), and that are neither a
generated function nor a label in one. Which function each is in comes from the generator's own listings. A line each, once for all the
levels with the same code:
    MISSING  a function starts there and is not generated
    INSIDE   the same, but the listings put it in code nothing generates: words before it that nothing reaches
    CASE     a case of a switch in a generated function, without its label there
    MIDDLE   the middle of a generated function, its address made by another one: a second entry (then it is
             passed to a call or stored), or a number that looks like one
Not seen: an address whose halves are joined over a branch backward."""
import bisect
import collections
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


def branch(w, a):
    """(target, conditional, its delay slot only when taken) of a branch or a j at a, or None."""
    op, rt = w >> 26, w >> 16 & 31
    if op == 2:
        return (a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2, False, False
    if op in (4, 5, 6, 7, 20, 21, 22, 23) or op == 1 and rt < 4 or op in (16, 17, 18) and w >> 21 & 31 == 8:
        likely = op >= 20 or (op == 1 and rt & 2 != 0) or op in (16, 17, 18) and rt & 2 != 0
        return a + 4 + 4 * ((w & 0xffff) - ((w & 0x8000) << 1)), w >> 16 != 0x1000, likely
    return None


def makers(img, heads):
    """{code address: [where the code makes it]}: the registers' constants (lui, addiu / addu / ori on them, copies), along the code and
    its branches forward, forgotten where a function starts (`heads`) and, the callee's to use, after a call."""
    lo, hi = img.code[-1]
    val, at, called, out = {}, {}, None, {}  # (register: its values; the same at the targets of the branches passed)

    def join(x, y):
        return {r: (x.get(r, frozenset()) | y.get(r, frozenset())) for r in x.keys() | y.keys()}

    leave = None  # (address, its branch, the registers before its delay slot)
    for a in range(lo, hi, 4):
        if a in heads:
            val, called, leave = {}, None, None
            at.pop(a, None)
        else:
            if a == called:
                val = {r: v for r, v in val.items() if 16 <= r <= 23 or r in (28, 30)}
            if leave is not None and a == leave[0] + 8:
                (to, conditional, likely), before = leave[1:]
                if to is not None and to >= a:
                    at[to] = join(at.get(to, {}), val)
                val, leave = (before if likely else val) if conditional else {}, None
            if a in at:
                val = join(val, at.pop(a))
        w = img.word(a)
        op, rs, rt, rd = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        if op == 3 or op == 0 and w & 0x3f == 9:
            called = a + 8
        b = (None, False, False) if w == JR_RA else branch(w, a)
        if b is not None:
            leave = a, b, dict(val)
        v, r = None, level_map.writes(w)
        if op == 0xf:
            v = {(w & 0xffff) << 16}
        elif op == 9 and rs in val:
            v = {x + (w & 0xffff) - ((w & 0x8000) << 1) & 0xffffffff for x in val[rs]}
        elif op == 0xd and rs in val:
            v = {x | w & 0xffff for x in val[rs]}
        elif op == 0 and w & 0x7ff in (0x2d, 0x21, 0x25) and (rs == 0) != (rt == 0):  # a copy
            v = val.get(rs + rt)
        if r is not None:
            val.pop(r, None)
            if v and len(v) <= 8 and r != 0:
                val[r] = frozenset(v)
                for x in v if op == 9 else ():
                    if lo <= x < hi and x & 3 == 0:
                        out.setdefault(x, []).append(a)
    return out


def listing(img, a, n):
    return '\n'.join('      %08x %08x %s' % (x, img.word(x), ' '.join(r5900dis.text(img.word(x), x)))
                     for x in range(a, a + 4 * n, 4) if img.word(x) is not None)


class Code:
    """Which function an address of the level's code is in, by the generator's own listings (image.listing)."""

    def __init__(self, img, heads, have):
        self.img, self.heads, self.have, self.ends = img, heads, have, {}

    def end(self, f):
        """The last address of the function at f, or None: no end found, so no code."""
        if f not in self.ends:
            try:
                self.ends[f] = int(image.listing(self.img.name, f, 4000)[-1][:8], 16)
            except SystemExit:
                self.ends[f] = None
        return self.ends[f]

    def holds(self, a):
        """The start of the function a is in: a called or generated one, or one after it that nothing calls. None: not code."""
        k = bisect.bisect_right(self.heads, a) - 1
        f = self.heads[k] if k >= 0 else self.img.code[-1][0]
        while f <= a:
            e = self.end(f)
            if e is None:
                return None
            if a <= e:
                return f
            f = e + 4
            while f < a and self.img.word(f) == 0:
                f += 4
        return None

    def jumps(self, f):
        """[(address, targets)] of the jumps by a register in the function at f, as the generator reads their tables."""
        out, words = [], []
        for a in range(f, (self.end(f) or f) + 4, 4):
            w = self.img.word(a)
            if w >> 26 == 0 and w & 0x3f == 8 and w >> 21 & 31 != 31:
                out.append((a, image.jump_table(self.img, words[-40:]) or image.jump_table_again(self.img, words, w >> 21 & 31)))
            words.append(w)
        return out


def use(img, by):
    """What becomes of the address made at `by`, in the next words: passed to a call, stored, or neither."""
    regs = {img.word(by) >> 16 & 31}
    b = branch(img.word(by - 4), by - 4)
    a = by + 4 if b is None or b[1] else b[0]  # (made in the delay slot of a jump: on from its target)
    for _k in range(24):
        w = img.word(a)
        if w is None:
            break
        op = w >> 26
        if op == 0x2b and w >> 16 & 31 in regs:
            return 'stored at %08x' % a
        call = op == 3 or op == 0 and w & 0x3f == 9
        b = branch(w, a)
        on = a + 4
        if call or w == JR_RA or b is not None and not b[1]:
            slot = img.word(a + 4)
            if slot >> 26 == 0x2b and slot >> 16 & 31 in regs:
                return 'stored at %08x' % (a + 4)
            regs.discard(level_map.writes(slot))
            if call and regs & set(range(4, 12)):
                return 'passed to %s' % ('%08x' % ((a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2) if op == 3 else 'a call by a register')
            if call:
                regs &= set(range(16, 24))
            on = a + 8 if b is None else b[0]
        elif op == 0 and w & 0x7ff in (0x2d, 0x21, 0x25) and (w >> 21 & 31 == 0) != (w >> 16 & 31 == 0) and (w >> 21 | w >> 16) & 31 in regs:
            regs.add(w >> 11 & 31)
        else:
            regs.discard(level_map.writes(w))
        if not regs or w == JR_RA:
            break
        a = on
    return 'neither passed nor stored nearby'


def explain(n, a, top):
    """All the script knows of one address."""
    img = image.image('level%d' % n)
    have, labels = in_unit(os.path.join(top, 'level%d.cpp' % n))
    heads = sorted(img.jal_targets() | have)
    code = Code(img, heads, have)

    def where(x):
        f = code.holds(x)
        return 'not in code' if f is None else 'in %08x..%08x, %s' % (f, code.end(f) + 3, 'generated' if f in have else 'NOT generated, %s' % (
            'called' if f in img.jal_targets() else 'never called by name'))
    print('level %d %08x: %s; %s' % (n, a, 'a generated function' if a in have else 'a label' if a in labels else 'neither function nor label', where(a)))
    for by in makers(img, set(heads)).get(a, []):
        print('  made at %08x (%s), %s' % (by, where(by), use(img, by)))
        print(listing(img, by - 24, 14))
    for i, w in enumerate(img.words()):
        if w == a and img.base + 4 * i >= CORE_END:
            print('  the word at %08x' % (img.base + 4 * i))
    print('  the code there:')
    print(listing(img, a - 48, 32))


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
    if '--why' in args:
        for x in args[args.index('--why') + 1:]:
            n, a = x.split(':')
            explain(int(n), int(a, 16), generated() or sys.exit('no generated code of the levels'))
        return 0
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
    groups, left = {}, collections.Counter()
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
            new = {t for t in made.keys() | points.keys() if t not in have and t not in labels}
        code = Code(img, heads, have)
        for a in sorted(new):
            f = a if old else code.holds(a)
            by = [x for x in made.get(a, []) if old or code.holds(x) in have]  # (made by code that is generated)
            by = next((x for x in by if not use(img, x).startswith('neither')), by[0] if by else None)
            if a in points and (f == a or by is None):
                how = 'pointer', points[a]
            elif by is not None:
                how = 'made', by
            else:
                left['made only by code that is not generated either, or by none seen'] += 1
                continue
            if f is None:
                left['not in code'] += 1
            elif f == a:
                groups.setdefault(('MISSING', shape(img, a)), []).append((n, a, f) + how)
            elif f not in have and how[0] == 'made' and not use(img, by).startswith('neither'):
                groups.setdefault(('INSIDE', shape(img, a)), []).append((n, a, f) + how)  # (words nothing reaches before the function)
            elif f not in have:
                left['inside a function nothing generated has: listed itself if something names it'] += 1
            elif how[0] == 'pointer':  # (a table's?)
                if any(a in t or not t for _j, t in code.jumps(f)):  # (in the table, or a jump whose table was not found)
                    groups.setdefault(('CASE', shape(img, f)), []).append((n, a, f) + how)
                else:
                    left['a word that is the address of the middle of a generated function, in no table of its jumps'] += 1
            elif code.holds(by) == f:
                left['made by the very function it is in'] += 1
            else:
                groups.setdefault(('MIDDLE', shape(img, a)), []).append((n, a, f) + how)
    for (kind, _s), g in sorted(groups.items(), key=lambda x: (['MISSING', 'INSIDE', 'CASE', 'MIDDLE'].index(x[0][0]), x[1])):
        n, a, f, how, by = g[0]
        print('%s %08x on level %d%s, %s at %s%s' % (
            kind, a, n, '' if f == a else ' in %08x, not generated' % f if kind == 'INSIDE' else ' in the generated %08x' % f, how,
            '%08x' % by if how == 'pointer' else '%08x, %s' % (by, use(image.image('level%d' % n), by)),
            '' if len(g) == 1 else '; the same code, %d levels in all: %s' % (len({x[0] for x in g}), ' '.join('%d:%x' % x[:2] for x in g[1:]))))
        if shown:
            img = image.image('level%d' % n)
            print(listing(img, a - 16, 14))
            print('    %s here:' % how)
            print(listing(img, by - 24, 12) if how == 'made' else '      ' + ' '.join('%08x' % (img.word(x) or 0) for x in range(by - 16, by + 20, 4)))
    count = collections.Counter(k for k, _s in groups)
    print('%d levels: %d missing functions, %d more behind words nothing reaches, %d functions with a case that is no label, %d addresses in the middle of a generated function'
          % (len(levels), count['MISSING'], count['INSIDE'], count['CASE'], count['MIDDLE']))
    for why, k in left.most_common():
        print('  left out, %s: %d' % (why, k))
    return 1 if groups else 0


if __name__ == '__main__':
    sys.exit(main())
