#!/usr/bin/env python3
# usage: vu_timing.py            the reads of every world / VU0 program whose value depends on a stall
#
# The VU's operand stalls. An instruction that reads a vf lane less than 4 cycles after the instruction that
# wrote it waits (an integer register loaded by ILW / ILWR too). The waited cycles also count for what lands
# at a fixed time: Q (7 / 13 cycles after DIV, SQRT / RSQRT) and the MAC / status / clip flags (4 cycles).
# The ports count instructions, which is the same thing unless a stall falls between the two: bubbles() finds
# those places in a program, and vu2cpp.py / vu2cpp_fast.py let the stall's cycles pass there (vun::bubble).
# Level 1's programs have two: the moby clipper's 0x465 (the screen position of a vertex cut at the near plane took
# the Q of the vertex before) and the arc sine's 0x1b8 in VU0's set 0x162 (the sign of x read from the program before).
import struct
import sys


def lanes(dest):
    return [l for l in range(4) if (dest >> (3 - l)) & 1]


def upper_use(u):
    """(vf lanes read, vf lanes written, reads Q, writes MAC / status, writes clip) of an upper instruction."""
    dest, ft, fs, fd, fn = (u >> 21) & 15, (u >> 16) & 31, (u >> 11) & 31, (u >> 6) & 31, u & 63
    d = lanes(dest)
    s, t, w = {(fs, l) for l in d}, {(ft, l) for l in d}, {(fd, l) for l in d}
    cross = {(r, l) for r in (fs, ft) for l in range(3)}
    q_ops, i_ops = (0x1c, 0x20, 0x21, 0x24, 0x25), (0x1e, 0x22, 0x23, 0x26, 0x27)
    if fn < 0x3c:
        if fn < 0x1c: return s | {(ft, fn & 3)}, w, False, (fn >> 2) not in (4, 5), False
        if fn in q_ops: return s, w, True, True, False
        if fn in i_ops: return s, w, False, True, False
        if fn in (0x1d, 0x1f): return s, w, False, False, False
        if fn == 0x2e: return cross, w, False, True, False
        return s | t, w, False, fn not in (0x2b, 0x2f), False
    op = (fd << 2) | (fn & 3)
    if op < 0x10 or 0x18 <= op < 0x1c: return s | {(ft, op & 3)}, set(), False, True, False
    if 0x10 <= op < 0x18 or op == 0x1d: return s, t, False, False, False
    if op in q_ops: return s, set(), True, True, False
    if op in i_ops: return s, set(), False, True, False
    if op == 0x2f: return set(), set(), False, False, False
    if op == 0x1f: return {(fs, 0), (fs, 1), (fs, 2), (ft, 3)}, set(), False, False, True
    if op == 0x2e: return cross, set(), False, True, False
    return s | t, set(), False, True, False


class Low:
    """a lower instruction: r / w the vf lanes it reads / writes, vi the integer registers it reads, vl the one it loads
    from memory, efu the cycles to its Q (0 WAITQ), flag the flags it reads, target / uncond its branch."""

    def __init__(self, l, pc, mask):
        self.r, self.w, self.vi, self.vl = set(), set(), set(), set()
        self.efu = self.flag = self.target = None
        self.branch = self.uncond = False
        d, ft, fs = lanes((l >> 21) & 15), (l >> 16) & 31, (l >> 11) & 31
        it, is_ = ft & 15, fs & 15
        if l & 0x80000000:
            fn = l & 63
            if (fn & 0x3c) != 0x3c:
                self.vi = {is_} if fn == 0x32 else {is_, it}
                return
            op, fsf, ftf = (l & 3) | ((l >> 4) & 0x7c), (l >> 21) & 3, (l >> 23) & 3
            if op == 0x30: self.r, self.w = {(fs, x) for x in d}, {(ft, x) for x in d}
            elif op == 0x31: self.r, self.w = {(fs, (x + 1) & 3) for x in d}, {(ft, x) for x in d}
            elif op == 0x3c: self.r = {(fs, fsf)}
            elif op == 0x3d: self.vi, self.w = {is_}, {(ft, x) for x in d}
            elif op == 0x3e: self.vi, self.vl = {is_}, {it}
            elif op == 0x3f: self.vi = {is_, it}
            elif op in (0x34, 0x36): self.vi, self.w = {is_}, {(ft, x) for x in d}
            elif op in (0x35, 0x37): self.vi, self.r = {it}, {(fs, x) for x in d}
            elif op == 0x38: self.r, self.efu = {(fs, fsf), (ft, ftf)}, 7
            elif op == 0x39: self.r, self.efu = {(ft, ftf)}, 7
            elif op == 0x3a: self.r, self.efu = {(fs, fsf), (ft, ftf)}, 13
            elif op == 0x3b: self.efu = 0
            elif op == 0x6c: self.vi = {is_}
            return
        op, imm = (l >> 25) & 0x7f, l & 0x7ff
        if imm & 0x400: imm -= 0x800
        if op == 0x00: self.vi, self.w = {is_}, {(ft, x) for x in d}
        elif op == 0x01: self.vi, self.r = {it}, {(fs, x) for x in d}
        elif op == 0x04: self.vi, self.vl = {is_}, {it}
        elif op == 0x05: self.vi = {is_, it}
        elif op in (0x08, 0x09): self.vi = {is_}
        elif op in (0x18, 0x1a, 0x1b): self.vi, self.flag = {is_}, 'mac'
        elif op in (0x14, 0x16, 0x17): self.flag = 'mac'  # (the status flags: written with the MAC flags)
        elif op in (0x10, 0x12, 0x13, 0x1c): self.flag = 'clip'
        elif op in (0x20, 0x21): self.target, self.branch, self.uncond = (pc + 1 + imm) & mask, True, True
        elif op in (0x24, 0x25): self.vi, self.branch, self.uncond = {is_}, True, True
        elif 0x28 <= op <= 0x2f:
            self.vi = {is_} | ({it} if op < 0x2a else set())
            self.target, self.branch = (pc + 1 + imm) & mask, True


NOP_LOWER = 0x8000033c


def decode(mem, first, last, mask):
    out = {}
    for pc in range(first, last + 1):
        lo, up = struct.unpack_from('<II', mem, pc * 8)
        out[pc] = (upper_use(up & 0x1ffffff), Low(NOP_LOWER if up >> 31 else lo, pc, mask), (up >> 30) & 1)
    return out


def bubbles(mem, first, last, mask, entries=()):
    """{pc: cycles}: the stalls that decide what a Q or a flag read of the program sees. Straight-line runs only (from a branch
    target, an entry or the instruction after a delay slot / a program's end), each from a pipeline with nothing in flight."""
    code = decode(mem, first, last, mask)
    starts = {first} | set(entries)
    for pc, (_, lo, e) in code.items():
        if lo.branch: starts.add(pc + 2)
        if lo.target is not None: starts.add(lo.target)
        if e: starts.add(pc + 2)
    out = {}
    for s in sorted(x for x in starts if first <= x <= last):
        now, ready, iready, q, flags, stalls, pc = 0, {}, {}, None, [], {}, s
        while pc <= last and (pc == s or pc not in starts):
            n, (up, lo, _) = pc - s, code[pc]
            t = max([now] + [ready.get(x, 0) for x in up[0] | lo.r if x[0]] + [iready.get(x, 0) for x in lo.vi if x])
            if t > now: stalls[pc] = t - now
            now = t
            since = None  # (the instruction after whose issue a stall changes what this one reads)
            if up[2] and lo.efu is None and q is not None and (n >= q[1]) != (now >= q[2]): since = q[0]
            if lo.efu is not None: q = None
            if lo.flag:
                w = [f for f in flags if f[0] == lo.flag]
                by_n, by_t = [f[1] for f in w if n - f[1] >= 4], [f[1] for f in w if now - f[2] >= 4]
                if by_n[-1:] != by_t[-1:]: since = by_t[-1]
            if since is not None:
                out.update({p: k for p, k in stalls.items() if s + since < p <= pc})
            if lo.efu: q = (n, n + lo.efu, now + lo.efu)
            for x in up[1] | lo.w: ready[x] = now + 4
            for x in lo.vl: iready[x] = now + 4
            if up[3]: flags.append(('mac', n, now))
            if up[4]: flags.append(('clip', n, now))
            now += 1
            pc += 1
    return out


def main():
    import gen_world_vu
    import image
    import vu_micro
    img = image.image('main')
    progs = [(n, vu_micro.world(img, src - 4, c, h), 0, c - 1, 0x7ff, e) for n, c, h, src, e in gen_world_vu.SETS]
    progs += [('vu0_' + n, gen_world_vu.vu0_set(img, m, a, b, h), a, b, 0x7ff, e) for n, m, a, b, h, e in gen_world_vu.VU0_SETS]
    for name, mem, first, last, mask, entries in progs:
        b = bubbles(mem, first, last, mask, entries)
        print(name, ' '.join('%#05x: %d' % x for x in sorted(b.items())) or '-')


if __name__ == '__main__':
    main()
