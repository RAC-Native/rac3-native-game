#!/usr/bin/env python3
"""Callers that read a VU0 register left by a routine the folded levels now call the engine for (tools/codegen/gen/math.txt).
The engine's routine leaves VU0 alone, the original wrote it: such a caller goes on with an old value (4059f8 closest_on_segment was
one, found because levels 12, 30 and 35 stopped). Reads the levels' images and maps the setup made; no game run, no build.

    python3 tools/checks/vu0_leftovers.py [--known] [level ..]      (no level given: every one)

--known looks only for the caller already known, which levels 12, 30 and 35 must show: the check of the check.

A line a finding: the level, the call's address, the routine, the first instruction that reads what it left and the registers
(lanes). Not seen: a register read by a function called later, or by the caller's own caller; so none found is not a proof."""
import os
import sys

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
XYZW, Q, ACC = 15, 'Q', 'ACC'


def lanes(reg, mask):
    return {(reg, k) for k in range(4) if mask >> k & 1} if reg != 0 else set()  # (vf0 is constant; lane 0 is w, as the encoding's)


def cop2(w):
    """(read, written) of a word: sets of (VF number or ACC, lane) and Q."""
    op, rs, ft, fs, fd, fn = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w >> 6 & 31, w & 63
    if op == 0x36:  # lqc2
        return set(), lanes(ft, XYZW)
    if op == 0x3e:  # sqc2
        return lanes(ft, XYZW), set()
    if op != 0x12:
        return set(), set()
    if rs == 1:  # qmfc2
        return lanes(fs, XYZW), set()
    if rs == 5:  # qmtc2
        return set(), lanes(fs, XYZW)
    if rs == 2:  # cfc2 (22: Q)
        return ({Q} if fs == 22 else set()), set()
    if rs == 6:  # ctc2
        return set(), ({Q} if fs == 22 else set())
    if rs < 16:
        return set(), set()
    mask = rs & 15  # x y z w: bits 3 .. 0
    acc = {(ACC, k) for k in range(4) if mask >> k & 1}
    a, bc = lanes(fs, mask), lanes(ft, 8 >> (w & 3))
    if fn < 0x3c:
        d = lanes(fd, mask)
        if fn < 0x1c:
            return a | bc | (acc if 8 <= fn < 16 else set()), d
        if fn < 0x28:
            return a | ({Q} if fn in (0x1c, 0x20, 0x21, 0x24, 0x25) else set()) | (acc if fn in (0x21, 0x23, 0x25, 0x27) else set()), d
        if fn == 0x2e:  # opmsub
            return lanes(fs, 14) | lanes(ft, 14) | {(ACC, k) for k in (1, 2, 3)}, lanes(fd, 14)
        if fn < 0x30:
            return a | lanes(ft, mask) | (acc if fn in (0x29, 0x2d) else set()), d
        return set(), set()  # (the integers; a microprogram: the walk stops there)
    n = (w & 3) | (w >> 4 & 0x7c)
    if n < 0x10 or 0x18 <= n < 0x1c:
        return a | bc | (acc if 8 <= n < 16 else set()), acc
    if n < 0x18 or n == 0x1d or n == 0x30:  # itof, ftoi, abs, move
        return a, lanes(ft, mask)
    if n == 0x1f:  # clip
        return lanes(fs, 14) | lanes(ft, 1), set()
    if n in (0x1c, 0x1e) or 0x20 <= n < 0x28:
        return a | ({Q} if n in (0x1c, 0x20, 0x21, 0x24, 0x25) else set()) | (acc if n in (0x21, 0x23, 0x25, 0x27) else set()), acc
    if n == 0x2e:
        return lanes(fs, 14) | lanes(ft, 14), {(ACC, k) for k in (1, 2, 3)}
    if n in (0x28, 0x29, 0x2a, 0x2c, 0x2d):
        return a | lanes(ft, mask) | (acc if n in (0x29, 0x2d) else set()), acc
    if n == 0x31:  # mr32: each lane from the next
        return lanes(fs, sum(8 >> ((k + 1) & 3) for k in range(4) if mask >> (3 - k) & 1)), lanes(ft, mask)
    if n in (0x34, 0x36, 0x3d, 0x40, 0x41):  # lqi, lqd, mfir, rnext, rget
        return set(), lanes(ft, mask)
    if n in (0x35, 0x37):  # sqi, sqd
        return a, set()
    if n in (0x38, 0x39, 0x3a):  # div, sqrt, rsqrt
        r = set() if n == 0x39 else lanes(fs, 8 >> (w >> 21 & 3))
        return r | lanes(ft, 8 >> (w >> 23 & 3)), {Q}
    if n == 0x3c:  # mtir
        return lanes(fs, 8 >> (w >> 21 & 3)), set()
    if n in (0x42, 0x43):
        return lanes(fs, 8 >> (w >> 21 & 3)), set()
    return set(), set()


def step(w, a):
    """(where the code may go after the delay slot, whether the slot runs only when taken, whether the walk ends there) or None"""
    op, rs, fn = w >> 26, w >> 21 & 31, w & 63
    rel = a + 4 + 4 * ((w & 0xffff) - ((w & 0x8000) << 1))
    if op == 0 and fn in (8, 9):
        return [], False, True
    if op == 3:
        return [], False, True
    if op == 2:
        return [(a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2], False, False
    if op == 1 and (w >> 16 & 31) in (0, 1, 2, 3):
        return [rel, a + 8], bool(w >> 16 & 2), False
    if op == 1 and (w >> 16 & 31) in (16, 17, 18, 19):
        return [], False, True
    if op in (4, 5, 6, 7) or op in (20, 21, 22, 23):
        if op == 4 and rs == (w >> 16 & 31):
            return [rel], False, False
        return [rel, a + 8], op >= 20, False
    if op in (16, 17, 18) and rs == 8:
        return [rel, a + 8], bool(w >> 17 & 1), False
    return None


def left_by(word, entry, limit=0x400):
    """What the routine at `entry` writes of VU0's (every path; what it calls too)."""
    out, todo, seen = set(), [entry], set()
    while todo:
        a = todo.pop()
        while a not in seen and len(seen) < limit:
            seen.add(a)
            w = word(a)
            if w is None:
                break
            out |= cop2(w)[1]
            s = step(w, a)
            if s is None:
                a += 4
                continue
            slot = word(a + 4)
            if slot is not None:
                out |= cop2(slot)[1]
            if w >> 26 == 3:
                todo += [(a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2, a + 8]
            todo += s[0]
            break
    return out


def reads_after(word, a, left, limit=400):
    """[(address, registers)]: the first reads of `left` on each path from `a`, up to the next call or the return."""
    found, todo, seen = {}, [(a, frozenset(left))], set()
    while todo and len(seen) < limit:
        a, live = todo.pop()
        while live and (a, live) not in seen and len(seen) < limit:
            seen.add((a, live))
            w = word(a)
            if w is None:
                break

            def run(x, at, live):
                r, d = cop2(x)
                if r & live:
                    found.setdefault(at, set()).update(r & live)
                return frozenset(live - d)

            s = step(w, a)
            if s is None:
                if w >> 26 == 0x12 and (w >> 25 & 1) and (w & 63) in (0x38, 0x39):  # vcallms: a microprogram, not followed
                    found.setdefault(a, set()).add('microprogram')
                    break
                live = run(w, a, live)
                a += 4
                continue
            slot = word(a + 4) or 0
            to, likely, _end = s
            if likely:
                todo.append((to[0], run(slot, a + 4, live)))
                a = to[1]
                continue
            live = run(slot, a + 4, live)
            todo += [(t, live) for t in to]
            break
    return sorted(found.items())


def name(regs):
    by = {}
    for r in regs:
        if isinstance(r, tuple):
            by.setdefault(r[0], []).append('wzyx'[r[1]])
        else:
            by.setdefault(r, [])
    return ' '.join(('vf%d' % k if isinstance(k, int) else k) + ('.' + ''.join(sorted(v, key='xyzw'.index)) if v else '')
                    for k, v in sorted(by.items(), key=str))


def main():
    sys.path[:0] = [os.path.join(R, 'tools', 'codegen'), os.path.join(R, 'engine', 'tools', 'codegen')]
    import image
    import level_map
    table = {}
    for l in open(os.path.join(R, 'tools', 'codegen', 'gen', 'math.txt')):
        t = l.split('#')[0].split()
        if len(t) == 2 and t[0] not in ('programs', 'game', 'seed', 'mobys'):
            table[int(t[0], 16)] = t[1]
    if '--known' in sys.argv:  # (the check of the check: the one already known must be found on 12, 30, 35)
        table = {0x4059f8: 'closest_on_segment'}
    total = 0
    levels = [int(x) for x in sys.argv[1:] if x.isdigit()] or image.levels()
    if not levels:
        sys.exit('no level images under %s: run the setup first' % image.ASSETS)
    for n in levels:
        img = image.image('level%d' % n)
        m = None if n == 1 else level_map.read(os.path.join(image.ASSETS, 'generated', 'level_map', 'level%d.map' % n))
        at, lost = {}, []
        for a, what in table.items():
            b = a if m is None else m[0].get(a)
            if b is None:
                lost.append(what)
            else:
                at[b] = what
        left = {b: left_by(img.word, b) for b in at}
        calls = found = 0
        lo, hi = img.code[-1]
        for a in range(lo, hi, 4):
            w = img.word(a)
            if w >> 26 != 3:
                continue
            t = (a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2
            if t not in at:
                continue
            calls += 1
            for b, regs in reads_after(img.word, a + 8, left[t]):
                found += 1
                print('level %d: %08x calls %s; %08x reads %s' % (n, a, at[t], b, name(regs)))
        total += found
        print('level %d: %d routines (not in its map: %s), %d calls, %d reads of what they left'
              % (n, len(at), ' '.join(lost) or 'none', calls, found), flush=True)
    return 1 if total else 0


if __name__ == '__main__':
    sys.exit(main())
