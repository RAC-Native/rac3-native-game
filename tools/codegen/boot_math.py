# The boot module's copies of the shared maths (engine docs/shared-math.md): the front end's units (front_main, front2) call the
# engine for each routine of gen/math.txt that the boot module has word for word, as the folded levels do (engine
# tools/codegen/fold_math.py). gen_mkall.py applies it to the run's functions before they are placed.
#
# A copy is the boot module's function whose words are level 1's routine's, from its start to the next function's: the same
# instructions, its calls to the same function or to the copy of the same routine. The mobys' lists are left out (their layout knows
# the level in memory, the boot module has none).
import os
import re

import fold_math
import image

HERE = os.path.dirname(os.path.abspath(__file__))
TABLE = os.path.join(HERE, 'gen', 'math.txt')
PREFIX = {'front_main': ('main', 'frontm_'), 'front2': ('front2', 'front2_')}
JUMP = (2, 3)  # j, jal


def _listed():
    out = {}
    for line in open(TABLE):
        f = line.split('#')[0].split()
        if len(f) == 2 and re.fullmatch(r'[0-9a-f]+', f[0]):
            out[int(f[0], 16)] = f[1]
    return out


def _words(img, a, end):
    ws = [img.word(x) for x in range(a, end, 4)]
    while ws and ws[-1] == 0:
        ws.pop()
    return ws


def copies(unit, starts):
    """{boot address: level 1 address} of the listed routines the unit has, `starts` the unit's functions' addresses."""
    lv, boot = image.image('level1'), image.image(PREFIX[unit][0])
    listed = {a: n for a, n in _listed().items() if 'FoldMobys' not in fold_math.BODIES[n][1]}
    lo, hi = lv.code[-1]
    lstarts = sorted(set(lv.jal_targets()) | set(_listed()) | {hi})
    bstarts = sorted(starts)
    lend = {a: next(s for s in lstarts if s > a) for a in listed}
    ends = [e for _, e in boot.code]  # (a function ends at the next one or at its code's end)
    bend = {b: min([s for s in bstarts if s > b] + [e for e in ends if e > b] or [b]) for b in bstarts}
    lw = {a: _words(lv, a, lend[a]) for a in listed}
    # candidates: the same words but for the calls' targets
    key = lambda ws: tuple(w >> 26 << 26 if w >> 26 in JUMP else w for w in ws)
    by = {}
    for a, ws in lw.items():
        by.setdefault(key(ws), []).append(a)
    cand = {}
    for b in bstarts:
        ws = _words(boot, b, bend[b])
        for a in by.get(key(ws), ()):
            cand[b] = (a, ws)
    # a call is the same when it reaches the same address or a kept copy of the same routine; dropped until nothing changes
    while True:
        m = {a: b for b, (a, _) in cand.items()}
        bad = [b for b, (a, ws) in cand.items()
               if any(x != y and m.get((x & 0x3ffffff) << 2) != (y & 0x3ffffff) << 2 for x, y in zip(lw[a], ws) if x >> 26 in JUMP)]
        if not bad:
            return {b: a for b, (a, _) in cand.items()}
        for b in bad:
            del cand[b]


def apply(unit, fns, hdecls):
    """The run's functions of a front end unit with the copies' bodies the engine's calls; the helpers before its declarations."""
    if unit not in PREFIX:
        return 0
    pre = PREFIX[unit][1]
    starts = {}
    for nm in fns:
        m = re.fullmatch(re.escape(pre) + r'([0-9a-f]+)_tr', nm)
        if m:
            starts[int(m[1], 16)] = nm
    _, helpers, bodies = fold_math.read(TABLE)
    found = copies(unit, starts)
    for b, a in found.items():
        lines = fns[starts[b]]
        top = next(i for i, l in enumerate(lines) if l.rstrip().endswith('{'))
        fns[starts[b]] = lines[:top + 1] + bodies[a].lstrip('\n').split('\n')
    if found:
        hdecls[:0] = helpers.rstrip('\n').split('\n') + ['']
    return len(found)
