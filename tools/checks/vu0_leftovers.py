#!/usr/bin/env python3
"""Callers that read a VU0 register left by a routine the folded levels now call the engine for (tools/codegen/gen/math.txt).
The engine's routine leaves VU0 alone, the original wrote it: such a caller goes on with an old value (4059f8 closest_on_segment was
one, found because levels 12, 30 and 35 stopped). Reads the levels' images the setup made; no game run, no build.

    python3 tools/checks/vu0_leftovers.py [--known] [level ..]      (no level given: every one)

--known looks only for the caller already known, which levels 12, 30 and 35 must show: the check of the check.

A line a finding: the level, the instruction that reads (or the call whose callee does), the registers (lanes), the calls that left them.
Not followed: a call or a jump by a register (jalr, jump tables) and VU0's microprograms; so none found is not a proof."""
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


def bits(regs):
    return sum(1 << (132 if r == Q else 4 * (32 if r[0] == ACC else r[0]) + r[1]) for r in regs)


def regs_of(m):
    return {Q if b == 132 else (ACC if b >> 2 == 32 else b >> 2, b & 3) for b in range(133) if m >> b & 1}


EVERY = (1 << 133) - 1


class Flow:
    """The VU0 lanes a routine of `left` {address: lanes, as bits} left, followed through the code: past the calls, into the functions
    called and back in the callers."""

    def __init__(self, word, left):
        self.word, self.left, self.effect = word, left, {}
        self.kills, self.outs, self.visited, self.hits = {}, {}, set(), []

    def cop2(self, w):
        e = self.effect.get(w)
        if e is None:
            r, d = cop2(w)
            e = self.effect[w] = bits(r), bits(d)
        return e

    def walk(self, entry, live, gen):
        """From `entry` with the lanes `live`: ({address: lanes read}, lanes live at a return, [(call, callee, lanes it leaves)])."""
        state, todo, reads, out, gens = {}, [(entry, live)], {}, 0, {}
        while todo:
            a, live = todo.pop()
            while gen or live:
                old = state.get(a)
                if old is not None and live | old == old:
                    break
                live |= old or 0
                state[a] = live
                w = self.word(a)
                if w is None:
                    break
                op = w >> 26
                if op in (0x12, 0x36, 0x3e):
                    if op == 0x12 and w >> 25 & 1 and w & 63 in (0x38, 0x39):  # (vcallms: a microprogram, not followed)
                        live = 0
                    r, d = self.cop2(w)
                    if r & live:
                        reads[a] = reads.get(a, 0) | r & live
                    live &= ~d
                s = step(w, a)
                if s is None:
                    a += 4
                    continue
                r, d = self.cop2(self.word(a + 4) or 0)
                if r & live:
                    reads[a + 4] = reads.get(a + 4, 0) | r & live
                slot = live & ~d
                call = op == 3 or op == 0 and w & 63 == 9 or op == 1 and (w >> 16 & 31) in (16, 17, 18, 19)
                if op == 0 and w & 63 == 8:
                    if w >> 21 & 31 == 31:
                        out |= slot
                    break  # (a jump by a register: its targets are entries of their own, or not followed)
                t = (a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2
                if op in (2, 3) and t in self.left:
                    live = slot & ~self.left[t]
                    if gen:
                        gens[a] = t, self.left[t]
                        live |= self.left[t]
                    if op == 2:
                        out |= live
                        break
                    a += 8
                elif op == 3:
                    r, keeps = self.kill(t)
                    if r & slot:
                        reads[a] = reads.get(a, 0) | r & slot
                    live = slot & keeps
                    if gen:
                        g = self.leaves(t)
                        if g:
                            gens[a] = t, g
                        live |= g
                    a += 8
                elif call:  # (by a register, jalr: not followed)
                    live = 0
                    a += 8
                else:
                    to, likely, _end = s
                    todo += [(b, live if likely and b == a + 8 else slot) for b in to]
                    break
        if gen:
            self.visited |= state.keys()
        return reads, out, gens

    def kill(self, f):
        """(the lanes the function f reads before it writes them, those it can return without writing)"""
        if f not in self.kills:
            self.kills[f] = 0, EVERY  # (a recursion)
            reads, out, _ = self.walk(f, EVERY, False)
            m = 0
            for r in reads.values():
                m |= r
            self.kills[f] = m, out
        return self.kills[f]

    def leaves(self, f):
        """The lanes f returns with as a routine of `left` made them; what reads one inside f goes to `hits`."""
        if f not in self.outs:
            self.outs[f] = 0
            reads, self.outs[f], gens = self.walk(f, 0, True)
            for b, m in sorted(reads.items()):
                by = [(a, t) for a, (t, g) in sorted(gens.items()) if g & m and self.walk(a + 8, g, False)[0].get(b, 0) & m]
                self.hits.append((b, m, by))
        return self.outs[f]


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
    sys.setrecursionlimit(20000)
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
        pairs = {} if n == 1 else level_map.build(n)[1]
        at, lost = {}, []
        for a, what in table.items():
            b = a if n == 1 else pairs.get(a)
            if b is None:
                lost.append(what)
            else:
                at[b] = what
        flow = Flow(img.word, {b: bits(left_by(img.word, b)) for b in at})
        calls = 0
        lo, hi = img.code[-1]
        for a in range(lo, hi, 4):  # (the functions called, then what only pointers reach: from its first call on)
            w = img.word(a)
            if w >> 26 == 3:
                t = (a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2
                calls += t in at
                if t not in at:
                    flow.leaves(t)
        for a in range(lo, hi, 4):
            if img.word(a) >> 26 == 3 and a not in flow.visited:
                flow.leaves(a)
        found = len(flow.hits)
        for b, m, by in sorted(flow.hits):
            print('level %d: %08x reads %s, left by %s' % (n, b, name(regs_of(m)),
                                                           ', '.join('%s called at %08x' % (at.get(t, '%08x' % t), a) for a, t in by) or '?'))
        total += found
        print('level %d: %d routines (not in its map: %s), %d calls, %d reads of what they left'
              % (n, len(at), ' '.join(lost) or 'none', calls, found), flush=True)
    return 1 if total else 0


if __name__ == '__main__':
    sys.exit(main())
