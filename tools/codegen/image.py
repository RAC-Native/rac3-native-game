#!/usr/bin/env python3
# usage: image.py <image> <addr hex> [--maxwords N]  > listing.s
#
# The game's code as the generators read it, by image name, and a function's listing from it: lines
# `addr word mnemonic operands`, the input of tools/codegen/mips2cpp.py (which decodes the word itself; the text,
# tools/codegen/r5900dis.py's, is for the reader only). Nothing here is committed game data: the images are the
# player's own, made by the setup.
#
# The images:
#   main   assets/dumps/rac3_main.bin, loaded at 0x100000: the core (0x100000..0x1d5640) and the boot module
#          (0x1d5680..0x3f2618), as the boot ELF's loader unpacks them (the setup's `rac3-unpack`, the ported loader
#          0x800488; docs/reversing/memory_map.md section 2). Both are at their own addresses: no overlay map.
#   level<N>  assets/dumps/rac3_level<N>.bin, loaded at 0x100000: the same core, and level N's overlay above it as the game
#          lays it out (tools/codegen/level_image.py, from the disc; docs/reversing/memory_map.md section 3). Its code
#          sits at the addresses the boot module's has: a unit names its image, and its functions are registered with
#          the dispatcher under that level's overlay (src/game/dispatch.h).
#
#   front2 assets/dumps/rac3_front2.bin: the core, and the front end as the game reads it back when a level is left for the title
#          (level_image.py front2): the boot module linked again without its start, its data at the same addresses
#
# The end of a function: there is no list of function starts (no symbol table, no matcher), so a function runs from
# its entry to the first `jr ra` (and its delay slot) that no branch of the function jumps beyond. A `j` counts as a
# branch inside the function when its target is not before the entry and not far ahead (JUMP_REACH); any other `j` is a
# tail call (tools/codegen/mips2cpp.py calls it through its glue and returns).
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
W = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]  # (the translators the games share: engine docs/codegen.md)
import r5900dis  # noqa: E402

ASSETS = os.environ.get('RAC3_ASSETS') or os.path.join(W, 'assets')
# name: (file under assets/, load address, $gp of its code: crt0's SetupThread, `move gp,a0` 0x13af60)
IMAGES = {
    'main': ('dumps/rac3_main.bin', 0x00100000, 0x001dc8b0),
    'level1': ('dumps/rac3_level1.bin', 0x00100000, 0x001dc8b0),
}
# the images' code (their sections of EE code, docs/reversing/memory_map.md section 2): the core's 0x116f80..0x13d420 and
# the boot module's 0x381180..0x3f25b8
CODE = {
    'main': [(0x00116f80, 0x0013d420), (0x00381180, 0x003f25b8)],
    'level1': [(0x00116f80, 0x0013d420), (0x002f7880, 0x0051dc78)],  # (level 1's code record)
}
# the overlay each image's code above the core is (src/game/dispatch.h): 0 the boot module, N level N
OVERLAY = {
    'main': 0,
    'level1': 1,
}
CORE_CODE = (0x00116f80, 0x0013d420)
FRONT_AGAIN = 100  # (the overlay of `front2`: src/game/level_map.h kFrontAgain)


def _level_layout(n):
    """(entry, code range) of level n from the setup's assets/dumps/rac3_level<n>.txt (tools/codegen/level_image.py),
    or None when the level has no image ('front2': the front end read back)."""
    p = os.path.join(ASSETS, 'dumps', 'rac3_%s.txt' % (n if isinstance(n, str) else 'level%d' % n))
    if not os.path.isfile(p):
        return None
    entry, recs = None, []
    for l in open(p):
        t = l.split()
        if t[0] == 'entry':
            entry = int(t[1], 16)
        elif t[0] == 'record':
            recs.append((int(t[1], 16), int(t[2], 16)))
    d, n_ = recs[-1]  # (the last record: the level's code)
    return entry, (d, d + n_)


def levels():
    """The levels with an image (the setup's), in order."""
    out = []
    for f in os.listdir(os.path.join(ASSETS, 'dumps')) if os.path.isdir(os.path.join(ASSETS, 'dumps')) else []:
        if f.startswith('rac3_level') and f.endswith('.txt'):
            out.append(int(f[len('rac3_level'):-4]))
    return sorted(out)


def _register(name):
    """Any `level<N>` image: its file, its code (the core's and its code record) and its overlay N."""
    if name == 'front2' and name not in IMAGES:
        lay = _level_layout(name)
        IMAGES[name] = ('dumps/rac3_front2.bin', 0x00100000, 0x001dc8b0)
        if lay is not None:
            CODE[name] = [CORE_CODE, lay[1]]
        OVERLAY[name] = FRONT_AGAIN
        return
    if name in IMAGES or not name.startswith('level') or not name[5:].isdigit():
        return
    n = int(name[5:])
    lay = _level_layout(n)
    IMAGES[name] = ('dumps/rac3_level%d.bin' % n, 0x00100000, 0x001dc8b0)
    if lay is not None:
        CODE[name] = [CORE_CODE, lay[1]]
    OVERLAY[name] = n
JUMP_REACH = 0x800  # a `j` this far ahead of the instruction (or back to the entry) stays in the function

_cache = {}


class Image:
    def __init__(self, name):
        _register(name)
        if name not in IMAGES:
            raise SystemExit('[image] unknown image %r (known: %s)' % (name, ', '.join(sorted(IMAGES))))
        rel, self.base, self.gp = IMAGES[name]
        path = os.path.join(ASSETS, rel)
        if not os.path.isfile(path):
            raise SystemExit('[image] %s is missing: run ./setup.sh (it unpacks the game from your disc)' % path)
        self.name = name
        self.code = CODE.get(name, [(self.base, self.base + os.path.getsize(path))])
        self.data = open(path, 'rb').read()
        self.end = self.base + len(self.data)
        lay = _level_layout(int(name[5:])) if name.startswith('level') else _level_layout(name) if name == 'front2' else None
        self.entry = lay[0] if lay else None

    def has(self, a, n=4):
        return self.base <= a and a + n <= self.end

    def word(self, a):
        """The 32-bit word at a, or None outside the image."""
        i = a - self.base
        if i < 0 or a & 3 or a + 4 > self.end:
            return None
        return self.words()[i >> 2]

    def words(self):
        """Every whole word of the image, from its base (computed once; word() reads them)."""
        w = self.__dict__.get('_words')
        if w is None:
            w = self._words = struct.unpack_from('<%dI' % (len(self.data) // 4), self.data, 0)
        return w

    def jal_targets(self):
        """Every jal target of the image (the functions the code calls by name), computed once."""
        if not hasattr(self, '_jal'):
            n = len(self.data) // 4
            words = struct.unpack_from('<%dI' % n, self.data, 0)
            self._jal = {((self.base + 4 * i + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2) for i, w in enumerate(words)
                         if (w >> 26) == 3 and self.in_code(self.base + 4 * i)}
        return self._jal

    def branch_targets(self, lo, hi):
        """Where the branches and the `j`s of the code lo .. hi go."""
        out = set()
        for a in range(lo, hi, 4):
            w = self.word(a)
            op = w >> 26
            if op == 2:
                out.add((a + 4) & 0xf0000000 | (w & 0x3ffffff) << 2)
            elif op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op in (16, 17, 18) and (w >> 21 & 31) == 8):
                out.add(a + 4 + 4 * ((w & 0xffff) - ((w & 0x8000) << 1)))
        return out

    def in_code(self, a):
        return any(lo <= a < hi for lo, hi in self.code)

    def is_function_start(self, a):
        """A code address the code calls (a jal target), or one that opens with a stack frame (addiu sp,sp,-N)."""
        w = self.word(a)
        if w is None or not self.in_code(a):
            return False
        if a in self.jal_targets():
            return True
        return (w >> 16) == 0x27bd and (w & 0x8000) != 0


def image(name):
    if name not in _cache:
        _cache[name] = Image(name)
    return _cache[name]


def _branch_target(w, a):
    """The target of a conditional branch (not bltzal / bgezal: calls), or None."""
    op = w >> 26
    if op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 1 and ((w >> 16) & 0x1f) in (0, 1, 2, 3)) or \
            (op in (0x11, 0x12) and ((w >> 21) & 0x1f) == 8):  # (bc1t / bc1f / ..l, bc2t / bc2f: the COP rs field 8)
        imm = (w & 0xffff) - ((w & 0x8000) << 1)
        return (a + 4 + 4 * imm) & 0xffffffff
    return None


def jump_in_function(entry, a, t):
    """Whether `j t` at a stays inside the function that starts at entry (else: a tail call)."""
    return entry <= t <= a + JUMP_REACH


def jump_table_again(img, ws, reg):
    """The targets of the table a `jr reg` reads when its index was checked long before (a second switch over the same
    value, the compiler keeping the first one's check: level 2's 0x310964): the idiom right before the jr, sll rt,<index>,2
    with lui / addiu base; addu; lw reg; the bound from the last sltiu of that index register in the function's words `ws`
    before it, which nothing writes since; [] when it is not that."""
    import regflow
    load = None  # (the lw: its base register, its immediate)
    lo = max(0, len(ws) - 12)
    for k in range(len(ws) - 1, lo - 1, -1):
        w = ws[k]
        if (w >> 26) == 0x23 and ((w >> 16) & 31) == reg:
            load = (k, (w >> 21) & 31, (w & 0xffff) - ((w & 0x8000) << 1))
            break
    if load is None:
        return []
    base = index = None
    hi = {}
    for k in range(lo, load[0]):
        w = ws[k]
        op, rs, rt, rd = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        if op == 0xf:
            hi[rt] = (w & 0xffff) << 16
            base = hi[rt]
        elif op == 9 and rs in hi:
            base = hi[rt] = (hi[rs] + (w & 0xffff) - ((w & 0x8000) << 1)) & 0xffffffff
        elif op == 0 and (w & 0x3f) == 0 and ((w >> 6) & 31) == 2 and rd != 0:  # sll rd,rt,2
            index = (k, rt)
    if base is None or index is None:
        return []
    for k in range(index[0] - 1, -1, -1):
        w = ws[k]
        if (w >> 26) == 0xb and ((w >> 21) & 31) == index[1]:  # sltiu rt,<index>,bound
            return [img.word(base + load[2] + 4 * j) for j in range(w & 0xffff)]
        if index[1] in regflow.rw(w, 0)[1]:
            return []
    return []


def jump_table(img, win):
    """The targets of the jump table a `jr` reads (the idioms: sltiu bound; lui / addiu base; sll 2; addu; lw; jr, or
    sltiu bound; sll 2; lui; addu; lw imm(base); jr), from the words before it; [] when the idiom is not found."""
    bound = None
    for w in reversed(win):
        if (w >> 26) == 0xb and bound is None:  # sltiu
            bound = w & 0xffff
    base = None
    hi = None
    for w in win:
        op = w >> 26
        if op == 0xf:  # lui
            hi = (((w >> 16) & 31), (w & 0xffff) << 16)
        elif op == 9 and hi and ((w >> 21) & 31) == hi[0]:  # addiu rt,<the lui register>,imm
            imm = (w & 0xffff) - ((w & 0x8000) << 1)
            base = (hi[1] + imm) & 0xffffffff
        elif op == 0x23 and hi and base is None and ((w >> 21) & 31) == hi[0]:  # (lui r; addu r,r,index;) lw rt,imm(r)
            imm = (w & 0xffff) - ((w & 0x8000) << 1)
            base = (hi[1] + imm) & 0xffffffff
    if not bound or base is None:
        return []
    return [img.word(base + 4 * k) for k in range(bound)]


def computed_jump(img, a):
    """The targets of a computed `jr` at `a` into an unrolled block after it (the VU0 code's idiom: lui / addiu r, the
    block's start A just past the jr; add rt, r, offset; jr rt): every instruction from A up to the block's own `jr`
    (the next one after A); [] when the idiom is not found."""
    regs = {}
    start = None
    for k in range(24, 0, -1):
        w = img.word(a - 4 * k)
        if w is None:
            continue
        op = w >> 26
        if op == 0xf:  # lui
            regs[(w >> 16) & 31] = (w & 0xffff) << 16
        elif op == 9 and ((w >> 21) & 31) in regs and ((w >> 16) & 31) == ((w >> 21) & 31):  # addiu r,r,imm
            v = (regs[(w >> 21) & 31] + (w & 0xffff) - ((w & 0x8000) << 1)) & 0xffffffff
            if a < v <= a + 0x200:
                start = v
    if start is None:
        return []
    end = start
    while end < start + 0x400:
        w = img.word(end)
        if w is None:
            return []
        if (w >> 26) == 0 and (w & 0x3f) == 8:  # the block's jr
            return list(range(start, end + 4, 4))
        end += 4
    return []


def stepped_jump(ws, a):
    """The targets of a `jr r` at `a` whose register steps through the blocks after it, one block a turn of the function's
    loop (the polygon clipper of the drop shadows, level 1's 0x620698: t0 from lui / addiu, `addiu t0,t0,0x10` for each
    clip plane, six blocks of 16 bytes right after the jr): the constants r is built from and each block; [] when r is not
    stepped. `ws`: the function's (address, word) list."""
    at = dict(ws)
    r = (at[a] >> 21) & 31
    regs, consts, steps = {}, [], set()
    for _b, w in ws:
        op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
        if op == 0xf:
            regs[rt] = (w & 0xffff) << 16
        elif op == 9 and rs == rt:
            imm = (w & 0xffff) - ((w & 0x8000) << 1)
            if rt in regs:
                v = (regs.pop(rt) + imm) & 0xffffffff
                if rt == r and v in at:
                    consts.append(v)
            elif rt == r:
                steps.add(imm)
    if not consts or len(steps) != 1 or min(steps) < 8 or min(steps) % 4:
        return []
    step = steps.pop()
    out = list(dict.fromkeys(consts))
    t = a + 8  # (the first block: right after the jr and its delay slot, a whole number of steps from the constant)
    if not any((t - c) % step == 0 for c in consts):
        return []
    while t in at:
        if t not in out:
            out.append(t)
        # (a block that ends in a `j` has one after it; the last falls through into the common code)
        if not any(at.get(t + 4 * k, 0) >> 26 == 2 for k in range(step // 4)):
            break
        t += step
    return out


def code_constants(img, lo, hi):
    """The addresses inside [lo, hi] the code between lo and hi builds with lui / addiu (or ori): the continuations a
    hand-written routine keeps in memory and later jumps to (`lw rt, ..; jr rt`), the targets of such a jr."""
    regs = {}
    full = {}  # (a register whose lui / addiu is done in place: others are built from it, `addiu a3,t0,0x28`)
    out = []
    for a in range(lo, hi + 4, 4):
        w = img.word(a)
        if w is None:
            continue
        op = w >> 26
        if op == 9 and (w >> 21) & 31 in full and (w >> 16) & 31 != (w >> 21) & 31:
            v = (full[(w >> 21) & 31] + (w & 0xffff) - ((w & 0x8000) << 1)) & 0xffffffff
            if lo <= v <= hi and v % 4 == 0 and v not in out:
                out.append(v)
        if op == 0xf:
            regs[(w >> 16) & 31] = (w & 0xffff) << 16
            full.pop((w >> 16) & 31, None)
        elif op in (9, 0xd) and ((w >> 21) & 31) in regs:
            imm = (w & 0xffff) - ((w & 0x8000) << 1) if op == 9 else (w & 0xffff)
            v = (regs[(w >> 21) & 31] + imm) & 0xffffffff if op == 9 else regs[(w >> 21) & 31] | imm
            if (w >> 16) & 31 == (w >> 21) & 31 and (w >> 21) & 31 not in full:
                full[(w >> 21) & 31] = v
            if lo <= v <= hi and v % 4 == 0 and v not in out:
                out.append(v)
    return out


_LISTINGS = {}


def listing(name, addr, maxwords=40000, min_end=0):
    """`min_end`: the listing runs at least to that address (a function whose code branches back into the one before it:
    its listing from there includes that one's end). Made once for each (image, address, ...): a copy of it."""
    k = (name, addr, maxwords, min_end)
    if k not in _LISTINGS:
        _LISTINGS[k] = _listing(name, addr, maxwords, min_end)
    return list(_LISTINGS[k])


def _listing(name, addr, maxwords, min_end):
    img = image(name)
    if not img.has(addr):
        raise SystemExit('[image] 0x%08x is not in the %s image' % (addr, name))
    import regflow
    out = []
    maxt = addr
    written = set()  # the registers the listing has written so far
    maxwords = max(maxwords, (min_end - addr) // 4 + 2)
    for k in range(maxwords):
        a = addr + 4 * k
        w = img.word(a)
        if w is None:
            raise SystemExit('[image] 0x%08x: the function runs past the end of the %s image' % (addr, name))
        t = _branch_target(w, a)
        if t is not None:
            maxt = max(maxt, t)
        if (w >> 26) == 2:  # j
            t = ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)
            if jump_in_function(addr, a, t):
                maxt = max(maxt, t)
        link_return = False
        if (w >> 26) == 0 and (w & 0x3f) == 8 and ((w >> 21) & 31) != 31:  # jr <reg>: a jump table (its cases may lie beyond)
            before = [img.word(addr + 4 * j) for j in range(k)]
            tl = [t for t in jump_table(img, before[-40:]) or jump_table_again(img, before, (w >> 21) & 31) if t is not None]
            for t in tl:
                maxt = max(maxt, t)
            # a jr through a register the listing never wrote and no table: the return of a hand-written routine
            # reached by `jalr <reg>,..` (its caller's link register: 0x4a17b4's `jr t1`), the end like a jr ra
            link_return = not tl and ((w >> 21) & 31) not in written
        written |= regflow.rw(w, a)[1]
        mn, ops = r5900dis.text(w, a)
        out.append('%08x %08x %s %s' % (a, w, mn, ops))
        ends = w == 0x03E00008 or link_return or \
            ((w >> 26) == 2 and not jump_in_function(addr, a, ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)))
        if ends and a + 4 >= maxt and a + 4 >= min_end:  # jr ra (or a tail call): the end unless a later branch target lies beyond
            dw = img.word(a + 4)
            dmn, dops = r5900dis.text(dw, a + 4)
            out.append('%08x %08x %s %s' % (a + 4, dw, dmn, dops))
            return out
    raise SystemExit('[image] 0x%08x: no end found in %d words' % (addr, maxwords))


if __name__ == '__main__':
    mw = int(sys.argv[sys.argv.index('--maxwords') + 1]) if '--maxwords' in sys.argv else 40000
    print('\n'.join(listing(sys.argv[1], int(sys.argv[2], 16), mw)))
