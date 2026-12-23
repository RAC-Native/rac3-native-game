#!/usr/bin/env python3
# usage: level_functions.py [level..]: the functions of a level's code that its generated unit lacks (no game run, seconds a level)
# One that opens a stack frame right after another's end and no branch or call names is reached through a pointer: missing, the game
# stops at the dispatcher's TODO_PORT (level 9's 0x350188, Tyhrranosis's vehicle cutscene). Exit 1 if any is missing.
import os
import re
import sys

R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path[:0] = [os.path.join(R, 'tools', 'codegen'), os.path.join(R, 'engine', 'tools', 'codegen')]
import image  # noqa: E402
import level_unit  # noqa: E402

GEN = os.environ.get('RAC3_GENERATED_SRC') or os.path.join(R, 'assets', 'generated', 'src')
# level 1: the callbacks the movie player's opening (0x4cf130, 0x4d17d8) hands out; the host plays the movies (src/game/lib/libmovie.h)
REPLACED = {1: {0x4d02b0, 0x4d0350, 0x4d0468, 0x4d1b28, 0x4d1d38, 0x4d1d60, 0x4d1de0}}
bad = 0
for n in [int(x) for x in sys.argv[1:]] or [1] + level_unit.LEVELS:
    img = image.image('level%d' % n)
    src = open(os.path.join(GEN, 'game', 'level', 'level%d.cpp' % n)).read()
    have = {int(x, 16) for x in re.findall(r'dispatch_register(?:_tr)?\((0x[0-9a-f]+)u', src)}
    lo, hi = img.code[-1]
    named = img.jal_targets() | img.branch_targets(lo, hi)
    out = []
    for a in range(lo, hi, 4):
        if img.word(a) != 0x03e00008:
            continue
        b = a + 8
        while b < hi and img.word(b) == 0:
            b += 4
        if b < hi and (img.word(b) >> 16) == 0x27bd and (img.word(b) & 0x8000) and b not in have and b not in named and b != img.entry and b not in REPLACED.get(n, ()):
            out.append(b)
    bad += len(out)
    print('level %d: %s' % (n, 'ok' if not out else 'missing ' + ' '.join('%x' % x for x in out)), flush=True)
sys.exit(1 if bad else 0)
