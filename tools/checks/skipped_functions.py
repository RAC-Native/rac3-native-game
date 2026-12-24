#!/usr/bin/env python3
"""A level's functions the generated code does not have. A call through a pointer to one is skipped (the dispatcher's [TODO_PORT] line,
once an address, in the log) and the game goes on without it: the taxi's smoke stayed in the air that way (a0240d8).

    python3 tools/checks/skipped_functions.py [level ..]                    (no level given: every one)
    python3 tools/checks/skipped_functions.py --since <commit> [level ..]   what the scan of that commit missed and today's finds

Reads the levels' images and the generated code the setup made; no game run, no build. The first form lists each piece of code that
starts after a function's end, is neither called nor branched to and is not registered with the dispatcher: `pointer` a word of the
image is its address, `made` a lui and an addiu / ori nearby make it, `unnamed` neither (often code the game itself never uses)."""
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
import level_unit  # noqa: E402

NEAR = 64  # words between a lui and the addiu that ends the address
JR_RA = 0x03e00008


def registered():
    """{level: addresses} of the generated code's registrations."""
    out = {}
    top = os.path.join(os.environ.get('RAC3_GENERATED_SRC') or os.path.join(image.ASSETS, 'generated', 'src'), 'src', 'game', 'level')
    for d, _dirs, files in os.walk(top):
        for f in files:
            if f.endswith('.cpp'):
                for a, lv in re.findall(r'dispatch_register\w*\(0x([0-9a-f]+)u?, [^;]*?, (\d+)[,)]', open(os.path.join(d, f), errors='replace').read()):
                    out.setdefault(int(lv), set()).add(int(a, 16))
    return out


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


def makers(img, wanted):
    """{address: where a lui and an addiu / ori at most NEAR words later make it}, whatever register each names."""
    lo, hi = img.code[-1]
    halves, out = [], {}
    for a in range(lo, hi, 4):
        w = img.word(a)
        op = w >> 26
        if op == 0xf:
            halves.append((a, (w & 0xffff) << 16))
        elif op in (9, 0xd):
            halves = [h for h in halves if a - h[0] <= 4 * NEAR]
            imm = w & 0xffff
            if op == 9:
                imm -= (imm & 0x8000) << 1
            for _at, top in halves:
                t = (top + imm) & 0xffffffff
                if t in wanted:
                    out.setdefault(t, a)
    return out


def old_scan(commit):
    src = subprocess.run(['git', '-C', R, 'show', commit + ':tools/codegen/level_unit.py'], check=True, capture_output=True, text=True).stdout
    m = types.ModuleType('level_unit_old')
    m.__file__ = os.path.join(CODEGEN, 'level_unit.py')
    exec(compile(src, commit + ':level_unit.py', 'exec'), m.__dict__)
    return m.callbacks


def main():
    args = sys.argv[1:]
    old = None
    if '--since' in args:
        i = args.index('--since')
        old = old_scan(args[i + 1])
        del args[i:i + 2]
    levels = [int(x) for x in args] or image.levels()
    if not levels:
        sys.exit('no level images under %s: run the setup first' % image.ASSETS)
    have = {} if old else registered()
    if not old and not have:
        sys.exit('no generated code of the levels under %s: run the setup first' % image.ASSETS)
    total = 0
    for n in levels:
        img = image.image('level%d' % n)
        if old:
            new = sorted(set(level_unit.callbacks(img)) - set(old(img)) - img.jal_targets())
        elif n not in have:
            print('level %d: no generated code' % n)
            continue
        else:
            new = [a for a in starts(img) if a not in have[n]]
        words = struct.unpack_from('<%dI' % (len(img.data) // 4), img.data, 0)
        wanted = set(new)
        points = {}
        for i, w in enumerate(words):
            if w in wanted:
                points.setdefault(w, img.base + 4 * i)
        made = makers(img, wanted)
        for a in new:
            how = ('pointer at %08x' % points[a] if a in points else 'made at %08x' % made[a] if a in made else 'unnamed')
            print('level %d: %08x %s' % (n, a, how))
        named = sum(a in points or a in made for a in new)
        total += named
        print('level %d: %d functions, %d of them named' % (n, len(new), named), flush=True)
    return 1 if total else 0


if __name__ == '__main__':
    sys.exit(main())
