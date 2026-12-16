#!/usr/bin/env python3
# usage: level_map.py <level> [--from 1] [--out DIR] [--stats]
#        level_map.py --all [--out DIR]
#
# The per-level address map (docs/reversing/overlay_layout.md §4, decision 8): each level's overlay is the whole engine
# relinked, so a function or a global of level 1 sits at another address in level N. The map pairs level 1's addresses
# with level N's, read from the two images (tools/codegen/image.py `level<N>`), nothing else:
#
# 1. The functions, from the levels' entries (load_overlay's, masked-identical on levels 1..36: main_loop.md §6), walked
#    along the calls: a function of level 1 and its counterpart in level N are compared word for word with what moves
#    in a relink masked (j / jal targets, lui immediates, the 16-bit immediates of addiu / daddiu / ori and of every load
#    and store). Equal, they are a pair (a *copy*), and every place of the two listings that builds an address gives
#    another pair: a jal / j target (a callee: walked in turn), a lui + addiu / ori / load / store (an address: a function
#    start in both images is a callee walked in turn, else a global), a gp-relative access. A function whose masked
#    words differ is not walked (an edited copy): it pairs no address.
# 2. Every address must pair with one address: a level 1 address the copies pair two ways is dropped (counted).
# 3. The globals' segments: the data of a level is its compilation units' data in the link's order, so level 1's
#    addresses and level N's differ by the same amount over a run of pairs; a run of pairs with one delta, with no pair
#    of another delta between them, is a segment, and an address inside it maps with that delta (a field of a block the
#    code reaches only through a base). An address outside every segment and not paired is unmapped.
#
# Output: <out>/level<N>.map, lines `F <l1> <lN>` (functions), `G <l1> <lN>` (globals paired), `S <lo> <hi> <delta>`
# (segments, level 1's addresses lo..hi inclusive, delta lN - l1 as a signed hex), and a summary on stdout. Read by
# tools/codegen/mkall.py (a level unit's hook points and glued ports) and by gen_level_table.py (the runtime's table).
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
W = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]  # (the translators the games share: engine docs/codegen.md)
import image  # noqa: E402

CORE_END = 0x001d5680
GP = 0x001dc8b0
IMM_OPS = {0x08, 0x09, 0x0d, 0x18, 0x19} | set(range(0x1a, 0x40))  # addi(u), ori, daddi(u), and every load / store


def mask(w):
    op = w >> 26
    if op in (2, 3):
        return w & 0xfc000000
    if op == 0x0f or op in IMM_OPS:
        return w & 0xffff0000
    return w


def sx(x):
    return x - ((x & 0x8000) << 1)


def writes(w):
    """The general register an instruction writes (None: none, or not one the walk tracks: it forgets every lui then)."""
    op = w >> 26
    rt, rd = (w >> 16) & 31, (w >> 11) & 31
    if op == 0:
        fn = w & 0x3f
        if fn in (8,):  # jr
            return None
        if fn == 9:  # jalr
            return rd
        return rd
    if op in (2, 4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17, 1):  # j, branches, regimm
        return None
    if op == 3:
        return 31
    if op in (0x28, 0x29, 0x2b, 0x3f, 0x1f, 0x2a, 0x2e, 0x2c, 0x2d, 0x39, 0x3e, 0x31, 0x36):  # stores, swc1, sdc1, sq..
        return None
    if op in (0x10, 0x11, 0x12, 0x13):  # cop0..3: mfc / cfc / qmfc write rt
        rs = (w >> 21) & 31
        return rt if rs in (0, 1, 2) else None
    return rt


class Walk:
    def __init__(self, a, b):
        self.A, self.B = image.image(a), image.image(b)
        self.fn = {}        # level 1 function -> level N (pairs found)
        self.copy = {}      # level 1 function -> level N, compared equal
        self.size = {}      # level 1 function -> its listing's bytes (the copy's the same)
        self.labels = {}    # level 1 code address (not a function's start) the copies build -> level N's
        self.edited = set()  # level 1 functions whose counterpart differs
        self.glob = {}      # level 1 address -> {level N address: count}
        self.queue = []

    def pair_fn(self, a, b):
        if a < CORE_END:
            return
        if a in self.fn:
            if self.fn[a] != b:
                self.fn[a] = None  # (two ways: dropped)
            return
        self.fn[a] = b
        self.queue.append(a)

    def pair_glob(self, a, b):
        self.glob.setdefault(a, {}).setdefault(b, 0)
        self.glob[a][b] += 1

    def addr(self, a, b):
        if a < CORE_END and b < CORE_END:
            return
        if not (CORE_END <= a < self.A.end and CORE_END <= b < self.B.end):
            return  # (a constant, not an address of the overlay)
        if self.A.in_code(a) and self.B.in_code(b):
            if self.A.is_function_start(a) and self.B.is_function_start(b):
                self.pair_fn(a, b)
            else:  # (a label the code builds: a hand-written routine's continuation, 0x4a17b4 .. in level 1)
                self.labels.setdefault(a, b)
            return
        self.pair_glob(a, b)

    def compare(self, a, b):
        try:
            lst = image.listing(self.A.name, a)
        except SystemExit:
            return False
        wa = [int(l.split()[1], 16) for l in lst]
        if int(lst[0][:8], 16) != a:
            return False
        wb = [self.B.word(b + 4 * k) for k in range(len(wa))]
        if None in wb or [mask(x) for x in wa] != [mask(x) for x in wb]:
            return False
        self.size[a] = 4 * len(wa)
        hia, hib = {}, {}
        for k, (x, y) in enumerate(zip(wa, wb)):
            pa, pb = a + 4 * k, b + 4 * k
            op = x >> 26
            rs, rt = (x >> 21) & 31, (x >> 16) & 31
            if op in (2, 3):
                ta = ((pa + 4) & 0xf0000000) | ((x & 0x3ffffff) << 2)
                tb = ((pb + 4) & 0xf0000000) | ((y & 0x3ffffff) << 2)
                if op == 3 or not (a <= ta <= pa + image.JUMP_REACH):
                    if ta != tb or ta >= CORE_END:
                        self.pair_fn(ta, tb)
                continue
            if op == 0x0f:
                hia[rt], hib[rt] = (x & 0xffff) << 16, (y & 0xffff) << 16
                continue
            if op == 0x0d:
                pass  # (lui + ori: a constant, a bit mask, a GIF tag: the code builds its addresses with addiu)
            elif op in IMM_OPS and rs in hia and rs in hib:
                va, vb = (hia[rs] + sx(x & 0xffff)) & 0xffffffff, (hib[rs] + sx(y & 0xffff)) & 0xffffffff
                self.addr(va, vb)
            elif op in IMM_OPS and rs == 28 and op not in (0x0d,):
                self.addr((GP + sx(x & 0xffff)) & 0xffffffff, (GP + sx(y & 0xffff)) & 0xffffffff)
            r = writes(x)
            if r is not None:
                if op in (0x08, 0x09, 0x0d, 0x18, 0x19) and r == rs and rs in hia:
                    hia.pop(r, None)  # (lui r; addiu r,r,lo: r now holds the address, not a lui's half)
                    hib.pop(r, None)
                else:
                    hia.pop(r, None)
                    hib.pop(r, None)
        return True

    def starts(self):
        """Level 1's function starts: the jal targets and the stack frames' openings in its code record."""
        lo, hi = self.A.code[-1]
        out = set(t for t in self.A.jal_targets() if lo <= t < hi)
        for a in range(lo, hi, 4):
            w = self.A.word(a)
            if (w >> 16) == 0x27bd and (w & 0x8000):
                out.add(a)
        return sorted(out)

    def scan(self):
        """Seeds beside the walk from the entries: each function start of level 1 whose masked listing occurs exactly once
        in level N's code record (the functions reached only through pointers: the mobys' updates, the GUI's callbacks)."""
        lo, hi = self.B.code[-1]
        mb = [mask(self.B.word(a)) for a in range(lo, hi, 4)]
        idx = {}
        for i in range(len(mb) - 3):
            idx.setdefault(tuple(mb[i:i + 4]), []).append(i)
        n = 0
        for a in self.starts():
            try:
                lst = image.listing(self.A.name, a)
            except SystemExit:
                continue
            m = [mask(int(l.split()[1], 16)) for l in lst]
            if len(m) < 6:
                continue
            hits = [i for i in idx.get(tuple(m[:4]), ()) if mb[i:i + len(m)] == m]
            if len(hits) == 1:
                self.pair_fn(a, lo + 4 * hits[0])
                n += 1
        return n

    def run(self, ea, eb, scan=True):
        self.pair_fn(ea, eb)
        if scan:
            self.scan()
        while self.queue:
            a = self.queue.pop()
            b = self.fn.get(a)
            if b is None or a in self.copy or a in self.edited:
                continue
            if self.compare(a, b):
                self.copy[a] = b
            else:
                self.edited.add(a)


def segments(pairs):
    """Runs of (l1, lN) sorted by l1 with one delta: [(lo, hi, delta)]."""
    out = []
    for a, b in sorted(pairs.items()):
        d = b - a
        if out and out[-1][2] == d:
            out[-1][1] = a
        else:
            out.append([a, a, d])
    return [tuple(s) for s in out]


def build(level, src=1):
    """level, src: a level's number, or 'main' / 'front2' (the boot module, the front end read back: no entry pair, the scan's seeds
    only)."""
    A, B = (x if isinstance(x, str) else 'level%d' % x for x in (src, level))
    ia, ib = image.image(A), image.image(B)
    w = Walk(A, B)
    if ia.entry is None or ib.entry is None:
        w.scan()
        while w.queue:
            a = w.queue.pop()
            b = w.fn.get(a)
            if b is None or a in w.copy or a in w.edited:
                continue
            if w.compare(a, b):
                w.copy[a] = b
            else:
                w.edited.add(a)
    else:
        w.run(ia.entry, ib.entry)
    fns = {a: b for a, b in w.fn.items() if b is not None}
    glob = {}
    dropped = 0
    for a, bs in w.glob.items():
        if len(bs) == 1:
            glob[a] = next(iter(bs))
        else:
            dropped += 1
    return w, fns, glob, dropped, segments(glob)


def write(level, out, src=1, stats=False):
    w, fns, glob, dropped, segs = build(level, src)
    os.makedirs(out, exist_ok=True)
    p = os.path.join(out, 'level%d.map' % level)
    with open(p, 'w') as f:
        f.write('# level %d against level %d (tools/codegen/level_map.py): F functions, G globals, S segments lo hi delta\n'
                % (level, src))
        for a in sorted(fns):  # (a copy with its size: the addresses inside it map at the same offset)
            f.write('F %08x %08x %s\n' % (a, fns[a], '%x' % w.size[a] if a in w.copy else '?'))
        for a in sorted(glob):
            f.write('G %08x %08x\n' % (a, glob[a]))
        for lo, hi, d in segs:
            f.write('S %08x %08x %s%x\n' % (lo, hi, '-' if d < 0 else '+', abs(d)))
    print('level %2d: %5d functions paired (%5d copies, %4d edited), %5d globals (%d two ways), %4d segments -> %s'
          % (level, len(fns), len(w.copy), len(w.edited), len(glob), dropped, len(segs), p))
    if stats:
        long = sorted(segs, key=lambda s: -(s[1] - s[0]))[:12]
        for lo, hi, d in long:
            print('  segment %08x..%08x delta %+x' % (lo, hi, d))
    return p


def lookup(m, a):
    """Level N's address of level 1's `a` by a read map (functions, globals, segments), or None."""
    fns, glob, segs = m[:3]
    if a < CORE_END:
        return a
    if a in fns:
        return fns[a]
    if a in glob:
        return glob[a]
    for lo, hi, d in segs:
        if lo <= a <= hi:
            return a + d
    return None


def read(path):
    """(functions {l1: lN}, globals {l1: lN}, segments [(lo, hi, delta)]) of a written map."""
    fns, glob, segs, sizes = {}, {}, [], {}
    for l in open(path):
        t = l.split()
        if not t or t[0].startswith('#'):
            continue
        if t[0] == 'F':
            fns[int(t[1], 16)] = int(t[2], 16)
            if t[3] != '?':
                sizes[int(t[1], 16)] = int(t[3], 16)
        elif t[0] == 'G':
            glob[int(t[1], 16)] = int(t[2], 16)
        elif t[0] == 'S':
            segs.append((int(t[1], 16), int(t[2], 16), int(t[3], 16)))
    return fns, glob, segs, sizes


def main():
    a = sys.argv[1:]
    out = a[a.index('--out') + 1] if '--out' in a else os.path.join(W, 'assets', 'generated', 'level_map')
    src = int(a[a.index('--from') + 1]) if '--from' in a else 1
    if '--all' in a:
        for lv in image.levels():
            if lv != src:
                write(lv, out, src)
        return
    write(int(a[0]), out, src, '--stats' in a)


if __name__ == '__main__':
    main()
