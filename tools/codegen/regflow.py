#!/usr/bin/env python3
# The general registers a function's code reads and writes, for the uniform ABI's register exchange (tools/codegen/mkall.py).
#
# The generated functions keep the EE's registers as local variables: a call passes a0..a3, t0..t3 and f0 / f12..f19
# and takes v0 / f0 back. The game's compiled code needs no more, but its hand-written routines (the VU0 code of the
# renderers, 0x3c8028 / 0x3c7ec0, 0x3cb550 / 0x3d58b8) pass values in other registers, or keep them across a call: on
# the EE a register the callee does not write is the caller's, and one it writes is seen after the return. So for each
# function the generator computes:
#   xin   the registers outside the arguments it reads before writing them (on some path, its callees' included): the
#         caller hands them over (eer::g_xr) and the callee starts from them
#   wr    the registers it may write (its callees' included), less the ones its prologue saves on the stack (the
#         compiled code's callee-saved registers, which it restores)
# and for each call site the registers live after it (a backward liveness on the caller's code): those the callee may
# write are taken back after the call (the callee leaves them in eer::g_xr at its return), and the callee takes them
# in too (so that a path that leaves one alone hands back the caller's value).
import sys

ZERO, AT, V0, V1, A0, T3, GP, SP, S8, RA = 0, 1, 2, 3, 4, 11, 28, 29, 30, 31
ARGS = set(range(4, 12))         # a0..a3, t0..t3: the uniform ABI's arguments
NEVER = {ZERO, GP, SP}           # (constant, or kept by the generated code itself)

_NAMES = None


def _names():
    global _NAMES
    if _NAMES is None:
        import r5900dis
        _NAMES = {n: i for i, n in enumerate(r5900dis.GPR)}
    return _NAMES


_STORE = {'sb', 'sh', 'sw', 'sd', 'sq', 'swl', 'swr', 'sdl', 'sdr', 'swc1', 'sqc2', 'sdc1', 'pref', 'cache'}
_READ_ONLY = {'beq', 'bne', 'beql', 'bnel', 'blez', 'bgtz', 'bltz', 'bgez', 'blezl', 'bgtzl', 'bltzl', 'bgezl', 'bltzal',
              'bgezal', 'bltzall', 'bgezall', 'jr', 'mtc1', 'ctc1', 'qmtc2', 'ctc2', 'mthi', 'mtlo', 'mthi1', 'mtlo1',
              'teq', 'tne', 'tge', 'tgeu', 'tlt', 'tltu', 'teqi', 'tnei', 'tgei', 'tgeiu', 'tlti', 'tltiu', 'mtsab',
              'mtsah', 'mtc0', 'pmthi', 'pmtlo', 'pmthl.lw', 'mtsa'}
_DEST_READ = {'movz', 'movn', 'lwl', 'lwr', 'ldl', 'ldr'}  # the destination is read too
_TWO_READ = {'mult', 'multu', 'div', 'divu', 'mult1', 'multu1', 'div1', 'divu1', 'madd', 'maddu', 'madd1', 'maddu1',
             'dmult', 'dmultu', 'ddiv', 'ddivu'}  # with two registers: both read (with three: rd written)


_RW = {}


def rw(word, addr):
    """(reads, writes) of the instruction: frozensets of general register numbers (r0 left out), computed once per
    (word, address): the exchange's rounds ask again for every instruction of the unit."""
    k = (word, addr)
    if k not in _RW:
        r, w = _rw(word, addr)
        _RW[k] = (frozenset(r), frozenset(w))
    return _RW[k]


def _rw(word, addr):
    import r5900dis
    mn, ops = r5900dis.text(word, addr) if r5900dis.text.__code__.co_argcount > 1 else r5900dis.text(word)
    mn = mn.split('.')[0] if mn.startswith(('qmfc2', 'qmtc2', 'cfc2', 'ctc2')) else mn
    names = _names()
    reads, writes = set(), set()
    if mn in ('nop', 'sync', 'sync.p', 'syscall', 'break', 'eret', 'ei', 'di', ''):
        if mn == 'syscall':
            reads |= {V1, A0, A0 + 1, A0 + 2, A0 + 3, 8}
            writes |= {V0}
        return reads, writes
    plain, based = [], []
    for tok in ops.split(','):
        tok = tok.strip()
        if '(' in tok and tok.endswith(')'):
            b = tok[tok.index('(') + 1:-1]
            if b in names:
                based.append(names[b])
        elif tok in names:
            plain.append(names[tok])
    reads |= set(based)
    if mn == 'jal':
        writes.add(RA)
    elif mn == 'jalr':
        if len(plain) == 1:
            reads.add(plain[0])
            writes.add(RA)
        elif plain:
            writes.add(plain[0])
            reads |= set(plain[1:])
    elif mn in _STORE or mn in _READ_ONLY:
        reads |= set(plain)
    elif mn in _TWO_READ and len(plain) == 2:
        reads |= set(plain)
    elif plain:
        writes.add(plain[0])
        reads |= set(plain[1:])
        if mn in _DEST_READ:
            reads.add(plain[0])
    reads.discard(ZERO)
    writes.discard(ZERO)
    return reads, writes


def is_branch(w):
    op = w >> 26
    return op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 1 and ((w >> 16) & 31) in (0, 1, 2, 3, 0x10, 0x11, 0x12, 0x13))


def branch_target(w, a):
    return (a + 4 + 4 * ((w & 0xffff) - ((w & 0x8000) << 1))) & 0xffffffff


class Fn:
    """A function's listing as nodes: one per instruction, a call's effect after its delay slot."""

    def __init__(self, ws, entry, jts):
        self.ws = ws                      # [(addr, word)]
        self.entry = entry
        self.idx = {a: i for i, (a, _w) in enumerate(ws)}
        self.jts = jts                    # {jr addr: [targets]}
        self.calls = {}                   # delay slot addr -> (callee addr, kind 'jal' / 'j')
        self.maybe = set()                # the delay slots of the calls that may not be taken (bltzal / bgezal)
        lo, hi = ws[0][0], ws[-1][0]
        self.lo, self.hi = lo, hi
        self.succ = {}
        # (a jalr <link>,<reg> into the function's own code: once for the listing, not at each jal / jr ra)
        self_jalr = any(x >> 26 == 0 and x & 0x3f == 9 and (x >> 11) & 31 != 31 and b in jts for b, x in ws)
        # the addresses after which a `jr ra` may come back into the function: its jalr into its own code, its jal into
        # its own code when it has such a jalr
        returns_to = [b + 8 for b, x in ws if b + 8 in self.idx and (
            ((x >> 26) == 0 and (x & 0x3f) == 9 and b in jts) or
            ((x >> 26) == 3 and lo <= (((b + 4) & 0xf0000000) | ((x & 0x3ffffff) << 2)) <= hi and self_jalr))]
        for i, (a, w) in enumerate(ws):
            nxt = ws[i + 1][0] if i + 1 < len(ws) else None
            op = w >> 26
            self.succ.setdefault(a, [])
            if op == 3:  # jal: the call after the delay slot
                t = ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)
                self.succ[a] = [a + 4]
                if lo <= t <= hi and self_jalr:
                    # (a routine calling its own code, mkall's with_fragments: a goto, its jr ra back to a+8)
                    self.succ[a + 4] = [t]
                    continue
                self.calls[a + 4] = (t, 'jal')
                self.succ[a + 4] = [a + 8] if a + 8 in self.idx else []
            elif op == 2:  # j: inside the function, or a tail call
                t = ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)
                self.succ[a] = [a + 4]
                if lo <= t <= hi:
                    self.succ[a + 4] = [t]
                else:
                    self.calls[a + 4] = (t, 'j')
                    self.succ[a + 4] = []
            elif op == 0 and (w & 0x3f) == 8:  # jr
                self.succ[a] = [a + 4]
                rs = (w >> 21) & 31
                self.succ[a + 4] = [] if rs == RA else [t for t in jts.get(a, []) if t in self.idx]
                if rs == RA:  # (back to a jalr / jal into the function's own code, when ra holds its continuation)
                    self.succ[a + 4] = list(returns_to)
            elif op == 0 and (w & 0x3f) == 9:  # jalr: an indirect call (the dispatcher's: no exchange)
                self.succ[a] = [a + 4]
                self.succ[a + 4] = ([a + 8] if a + 8 in self.idx else []) + [t for t in jts.get(a, []) if t in self.idx]
                # (a jalr <link>,<reg> into the function's own code: its fragments too)
            elif op == 1 and ((w >> 16) & 31) in (0x10, 0x11):  # bltzal / bgezal: a call when the condition holds
                # (a hand-written routine's: the particles' and the effects' texture upload, 0x491878 / 0x4df770, whose texture
                # register comes back in t0 and whose place in the local memory goes on in s0)
                self.succ[a] = [a + 4]
                self.calls[a + 4] = (branch_target(w, a), 'jal')
                self.succ[a + 4] = [a + 8] if a + 8 in self.idx else []
                if not (((w >> 21) & 31) == ZERO and ((w >> 16) & 31) == 0x11):  # (bal: always taken)
                    self.maybe.add(a + 4)
            elif is_branch(w):
                t = branch_target(w, a)
                likely = op in (0x14, 0x15, 0x16, 0x17) or (op == 1 and ((w >> 16) & 31) in (2, 3, 0x12, 0x13))
                self.succ[a] = [a + 4] + ([a + 8] if likely and a + 8 in self.idx else [])
                # (a likely branch's delay slot runs only when it is taken)
                self.succ[a + 4] = ([t] if t in self.idx else []) + ([a + 8] if a + 8 in self.idx and not likely else [])
            elif a not in self.succ or not self.succ[a]:
                if not (i > 0 and self._is_ctl(ws[i - 1][1])):  # (not a delay slot: those the branch has set)
                    self.succ[a] = [nxt] if nxt is not None else []
        for a, _w in ws:
            self.succ[a] = [s for s in self.succ.get(a, []) if s in self.idx]
        # returning through a link register it never writes (a hand-written caller's `jalr t7, ..`): such a function is
        # reached by a call that hands the whole register file over and takes it back (mips2cpp's jalrx)
        written = set()
        for a, w in ws:
            written |= rw(w, a)[1]
        self.written = written
        self.link_return = any((w >> 26) == 0 and (w & 0x3f) == 8 and ((w >> 21) & 31) not in written | {RA} and a not in jts
                               for a, w in ws)
        # sp used as data (written otherwise than addiu / daddiu sp,sp,imm): it takes the caller's sp, not the host's stack
        # (the compiled code's frame pointer restoring sp, move sp,s8, is a stack operation too)
        self.spdata = any(SP in rw(w, a)[1] and not ((w >> 26) in (9, 0x19) and ((w >> 21) & 31) == SP)
                          and not ((w >> 26) == 0 and (w & 0x3f) in (0x21, 0x25, 0x2d) and ((w >> 21) & 31) == S8 and ((w >> 16) & 31) == ZERO)
                          for a, w in ws)
        # ra written otherwise than by a call (a hand-written routine's base register, or handed back changed)
        self.ra_data = any(RA in rw(w, a)[1] and (w >> 26) != 3 and not ((w >> 26) == 0 and (w & 0x3f) == 9)
                           for a, w in ws)

        self.loops = self._loop_returns()  # {jr ra addr: [continuations in the function it may come back to]}

    def _loop_returns(self):
        """A hand-written loop over a subroutine whose code is in the listing: `jal F` (ra = the continuation c), then at c
        `bne s1,zero,F`, a branch that leaves ra as it is, so F's `jr ra` comes back to c and not to the caller (the
        animation decoder, level 1's 0x5894f0 over 0x589638). ra's possible continuations forward from the entry (none
        once it is written otherwise: restored from the stack, the caller's); their edges join the flow."""
        n = len(self.ws)
        state = [None] * n  # (None: not reached)
        loops = {}
        start = self.idx.get(self.entry, 0)
        state[start] = frozenset()
        work = [start]
        while work:
            i = work.pop()
            a, w = self.ws[i]
            op, out = w >> 26, state[i]
            if op == 3 or (op == 0 and (w & 0x3f) == 9 and ((w >> 11) & 31) == RA) or (op == 1 and ((w >> 16) & 31) in (0x10, 0x11)):
                out = frozenset({a + 8})
            elif RA in rw(w, a)[1]:
                out = frozenset()
            if i and (self.ws[i - 1][1] >> 26) == 0 and (self.ws[i - 1][1] & 0x3f) == 8 and ((self.ws[i - 1][1] >> 21) & 31) == RA:
                for c in out:
                    j = self.ws[i - 1][0]
                    if c in self.idx and c not in loops.setdefault(j, []):
                        loops[j].append(c)
                        if c not in self.succ[a]:
                            self.succ[a].append(c)
            for t in self.succ.get(a, []):
                k = self.idx[t]
                new = out if state[k] is None else state[k] | out
                if new != state[k]:
                    state[k] = new
                    work.append(k)
        return {j: sorted(c) for j, c in loops.items() if c}

    @staticmethod
    def _is_ctl(w):
        op = w >> 26
        return op in (2, 3) or (op == 0 and (w & 0x3f) in (8, 9)) or is_branch(w)

    def own(self, a, w, saved):
        """(reads, writes) of the instruction, a prologue's save of a register not yet written left out."""
        r, wr = rw(w, a)
        op = w >> 26
        if op in (0x2b, 0x3f, 0x1f, 0x3d) and ((w >> 21) & 31) == SP and ((w >> 16) & 31) in saved:
            r = r - {(w >> 16) & 31}
        if op == 0 and (w & 0x3f) == 8 and ((w >> 21) & 31) == RA:  # jr ra: the generated code returns by itself, v0
            r = (r - {RA}) | {V0}  # (a path that leaves v0 alone returns the caller's: a hand-written routine's v0 kept)
        elif op == 0 and (w & 0x3f) == 8 and ((w >> 21) & 31) not in self.written and a not in self.jts:
            r = r | {V0}  # (a return through the caller's link register, 0x4a17b4's jr t1: the same, v0 handed back)
        return r, wr


def prologue_saved(fn):
    """The registers the prologue stores on the stack before writing them (callee-saved: restored before the return)."""
    saved = set()
    written = set()
    for a, w in fn.ws[:40]:
        op = w >> 26
        if op in (0x2b, 0x3f, 0x1f, 0x3d) and ((w >> 21) & 31) == SP:
            r = (w >> 16) & 31
            if r not in written and r not in (ZERO,):
                saved.add(r)
        _r, wr = rw(w, a)
        written |= wr
        if Fn._is_ctl(w):
            break
    return saved - {SP}


def analyse(fns, helpers, extra=None):
    """fns: {addr: Fn} of the unit's functions; helpers: those in the uniform ABI (the others, the entries, are called
    through their declarations: the standard ABI, no exchange).
    Returns {addr: (xin, wr)} at the fixpoint."""
    xin = {f: set(extra[f]) if extra else set() for f in fns}
    wr = {f: set() for f in fns}
    saved = {f: prologue_saved(fns[f]) for f in fns}
    changed = True
    rounds = 0
    while changed and rounds < 50:
        changed = False
        rounds += 1
        for f, fn in fns.items():
            # writes: own and the callees'
            w_all = set()
            for a, w in fn.ws:
                w_all |= fn.own(a, w, saved[f])[1]
                c = fn.calls.get(a)
                if c and c[0] in helpers:
                    w_all |= wr[c[0]]
                elif c:
                    w_all |= {V0, V1}
            w_new = w_all - saved[f] - NEVER
            if fn.spdata and SP in w_all:  # (sp as data, moved: handed back like any register)
                w_new.add(SP)
            # reads before writes: backward liveness to the entry
            live_in = liveness(fn, saved[f], xin, wr, helpers)
            x_new = (live_in.get(fn.entry, set()) - ARGS - NEVER) | ({SP} & live_in.get(fn.entry, set()) if fn.spdata else set())
            if w_new != wr[f] or not x_new <= xin[f]:
                wr[f] = w_new
                xin[f] |= x_new
                changed = True
    return xin, wr


def _mask(regs):
    m = 0
    for r in regs:
        m |= 1 << r
    return m


def _regs(m):
    return {r for r in range(32) if m >> r & 1}


class _Live:
    """liveness's answer: {addr: registers live before the instruction}, as sets on demand (the masks inside)."""

    def __init__(self, fn, live):
        self.fn, self.live = fn, live

    def get(self, a, default=None):
        i = self.fn.idx.get(a)
        return default if i is None else _regs(self.live[i])


def _flow(fn, saved):
    """The listing's fixed parts for liveness, once per (function, saved): each instruction's (reads, writes) masks
    (Fn.own), its successors and predecessors by index, its call's callee."""
    key = frozenset(saved)
    cache = fn.__dict__.setdefault('_flow', {})
    if key not in cache:
        n = len(fn.ws)
        rmask, wmask = [0] * n, [0] * n
        succ = [[] for _ in range(n)]
        pred = [[] for _ in range(n)]
        call = [None] * n
        for i, (a, w) in enumerate(fn.ws):
            r, wr_ = fn.own(a, w, saved)
            rmask[i], wmask[i] = _mask(r), _mask(wr_)
            for t in fn.succ.get(a, []):
                k = fn.idx[t]
                succ[i].append(k)
                pred[k].append(i)
            c = fn.calls.get(a)
            call[i] = c[0] if c else None
        cache[key] = (rmask, wmask, succ, pred, call)
    return cache[key]


def liveness(fn, saved, xin, wr, helpers):
    """{addr: registers live before the instruction} (a .get mapping): backward, a worklist over the instructions,
    the registers as bit masks."""
    rmask, wmask, succ, pred, call = _flow(fn, saved)
    n = len(fn.ws)
    args, v01 = _mask(ARGS), _mask({V0, V1})
    cm = {}  # a callee's (kill, gen) masks
    for t in set(call):
        if t is None:
            continue
        cm[t] = (_mask(wr[t]), _mask(xin[t]) | args) if t in helpers else (v01, args)
    maybe = [a in fn.maybe for a, _w in fn.ws]
    live = [0] * n
    work = list(range(n))  # (popped from the end: the last instruction first, as the backward order has it)
    queued = [True] * n
    while work:
        i = work.pop()
        queued[i] = False
        out = 0
        for k in succ[i]:
            out |= live[k]
        t = call[i]
        if t is not None:  # after the delay slot: the callee's effect
            kill, gen = cm[t]
            out = (out if maybe[i] else out & ~kill) | gen  # (a call not taken leaves the registers as they are)
        new = (out & ~wmask[i]) | rmask[i]
        if new != live[i]:
            live[i] = new
            for k in pred[i]:
                if not queued[k]:
                    queued[k] = True
                    work.append(k)
    return _Live(fn, live)


def exchange(fns, helpers):
    """The whole exchange: (xin, export, back) with back {fn: {delay slot: regs}}; a function hands back at its return
    what any of its callers takes back, and so takes it in too (a path that leaves it alone returns the caller's)."""
    extra = {f: set() for f in fns}
    for _round in range(20):
        xin, wr = analyse(fns, helpers, extra)
        for f in fns:  # (an entry takes nothing in: its callers use its declaration)
            if f not in helpers:
                xin[f] = set()
        back = {f: site_back(fns[f], f, xin, wr, helpers) for f in fns}
        export = {f: set() for f in fns}
        for f in fns:
            for a, regs in back[f].items():
                export[fns[f].calls[a][0]] |= regs
            # a hand-written routine (reached by a jalr that takes every register back, or handing registers over
            # outside the ABI): it hands back all it writes
            nonabi = fns[f].link_return or fns[f].spdata or fns[f].ra_data or bool(xin[f] - ARGS - {SP})
            if nonabi and f in helpers:
                export[f] |= wr[f] - {V0}
        if all(export[f] <= extra[f] for f in fns):
            return xin, export, back
        for f in fns:
            extra[f] |= export[f]
    return xin, export, back


def site_back(fn, f, xin, wr, helpers):
    """{delay slot addr: registers to take back after the call} for the calls to the unit's helpers."""
    saved = prologue_saved(fn)
    live = liveness(fn, saved, xin, wr, helpers)
    out = {}
    for a, (t, kind) in fn.calls.items():
        if t not in helpers:
            continue
        if kind == 'j':  # a tail call: the caller's caller sees the callee's registers, as this function's own
            after = set(wr[t])
        else:
            after = set(live.get(a + 4, set())) if a + 4 in fn.idx else set()
        back = (wr[t] & after) - {V0} - (NEVER - ({SP} if fn.spdata else set()))
        if back:
            out[a] = back
    return out


# The arguments and results used as 128-bit values. The uniform ABI (and a declaration) carries the lower half of a0..t3
# and of v0; the game's compiled code also passes a vector by value in one register (a TImode argument: `lq a1,..` /
# `qmfc2 a1,vf1` in the caller, `sq a1,..` / `qmtc2 a1,vf1` in the callee: the camera's target to level 1's 0x562e40) and
# returns one in v0. wide() finds them; their whole registers go through the exchange (eer::g_xr).
# A hand-written routine also keeps a value in the upper half of a register whose lower half its callee works on (the drop
# shadows' 0x620270: the vertex count in a1's, around 0x61ff78, which counts a1 down): what a callee hands back with its upper
# half read after the call has to hold the caller's there where the callee does not write it.
_TEMPS = {1, V0, V1} | ARGS | {12, 13, 14, 15, 24, 25}
_LOW_READ = {'pextlw', 'pextlh', 'pextlb', 'pcpyld', 'plzcw', 'pref'}  # (MMI operations that read the lower halves only)
_KEEP = {'movz', 'movn', 'lwl', 'lwr', 'ldl', 'ldr'}  # (the old value stays, whole or in part)
_WIDE = {}


def wide_rw(word, addr):
    """(reads, writes, narrow) of the instruction among the caller-saved registers: the registers whose upper halves it reads, those it
    writes whole, those it writes in the lower half only (what their upper halves held is no value any more)."""
    k = (word, addr)
    if k not in _WIDE:
        import r5900dis
        t = r5900dis.text(word, addr) if r5900dis.text.__code__.co_argcount > 1 else r5900dis.text(word)
        mn = t[0].split('.')[0]
        r, w = rw(word, addr)
        par = (mn.startswith('p') and mn not in ('plzcw', 'pref')) or mn == 'qfsrv'
        reads = set()
        if mn in ('sq', 'qmtc2'):
            reads = {(word >> 16) & 31}
        elif par and mn not in _LOW_READ:
            reads = set(r)
        whole = set(w) if par or mn in ('lq', 'qmfc2') else set()
        # (every ordinary write leaves the upper half as it is; one that steps the register in place -- a counter, a pointer --
        # may carry a value there, a fresh value in the lower half is taken as a new register: the compiled code reads the upper
        # halves of such ones in its parallel operations, without a value there)
        narrow = set() if mn in _KEEP else {x for x in w if x not in whole and (x == V0 or x not in r)}
        keep = _TEMPS
        _WIDE[k] = (_mask(reads & keep), _mask(whole & keep), _mask(narrow & keep))
    return _WIDE[k]


def wide(fns, outside=None, back=None):
    """(hin, hout, site): hin {fn: the arguments whose upper halves it, or a callee it hands them on to, reads}; hout the
    functions that return a 128-bit v0; site {fn: {delay slot: True}}: the calls after which v0's upper half is read.
    outside: {addr: (hin, hout)} of the callees outside the unit; back: exchange's {fn: {delay slot: registers taken back}}."""
    back = back or {}
    need = {f: 0 for f in fns}  # the registers whose upper halves a caller reads after taking them back
    outside = outside or {}
    args, v0 = _mask(ARGS), 1 << V0
    hin = {f: 0 for f in fns}
    hout = {f: False for f in fns}
    flow = {}
    for f, fn in fns.items():
        _r, _w, succ, pred, call = _flow(fn, set())
        ops = [wide_rw(w, a) for a, w in fn.ws]
        ind = [False] * len(fn.ws)  # (the delay slots of the indirect calls: every register handed over, v0 taken back)
        ret = []
        for i, (a, w) in enumerate(fn.ws):
            if (w >> 26) == 0 and (w & 0x3f) in (8, 9) and i + 1 < len(fn.ws):
                if a in fn.jts:
                    continue
                if (w & 0x3f) == 9 or (((w >> 21) & 31) != RA and ((w >> 21) & 31) in fn.written):
                    ind[i + 1] = True
                if (w & 0x3f) == 8:
                    ret.append(i + 1)
            if a in fn.calls and fn.calls[a][1] == 'j':
                ret.append(i)
        flow[f] = (ops, succ, pred, call, ind, ret, [a in fn.maybe for a, _w in fn.ws])

    def callee(t):
        if t in fns:
            return hin[t], hout[t]
        return outside.get(t, (0, False))

    # the functions whose v0 at a return may be a whole register: the last writes that reach it, forward
    changed = True
    while changed:
        changed = False
        for f, fn in fns.items():
            if hout[f]:
                continue
            ops, succ, _p, call, _ind, ret, maybe = flow[f]
            n = len(ops)
            st = [False] * n  # (a whole v0 may reach the instruction)
            work = [0] if n else []
            for i in range(n):
                if ops[i][1] & v0 or (call[i] is not None and callee(call[i])[1]):
                    work.append(i)
            def after(i):
                o = True if ops[i][1] & v0 else False if ops[i][2] & v0 else st[i]
                if call[i] is not None:
                    h = callee(call[i])[1]
                    o = (o or h) if maybe[i] else h
                return o
            while work:
                i = work.pop()
                if after(i):
                    for k in succ[i]:
                        if not st[k]:
                            st[k] = True
                            work.append(k)
            if any(after(i) for i in ret):
                hout[f] = True
                changed = True
    # (two planes: bits 0..31 every upper half that may be wanted, 32..63 those an instruction reads; an indirect call is
    # handed every argument whole, which is no reading: only the second plane asks a callee to hand an upper half back)
    both = (1 << 32) | 1
    live = {}
    taken = {f: [_mask(back.get(f, {}).get(a, ())) & ~v0 for a, _w in fn.ws] for f, fn in fns.items()}
    changed = True
    while changed:
        changed = False
        for f, fn in fns.items():
            ops, succ, pred, call, ind, ret, maybe = flow[f]
            n = len(ops)
            lv = [0] * n
            rets = set(ret)
            work = list(range(n))
            queued = [True] * n
            while work:
                i = work.pop()
                queued[i] = False
                out = ((v0 if hout[f] else 0) | need[f]) * both if i in rets else 0
                for k in succ[i]:
                    out |= lv[k]
                if ind[i]:
                    out = (out & ~(v0 * both)) | args
                elif call[i] is not None:
                    h, ho = callee(call[i])
                    t = call[i]
                    up = (out >> 32) & taken[f][i] & _mask(_TEMPS)
                    if t in need and up & ~need[t]:
                        need[t] |= up
                        changed = True
                    out = (out if maybe[i] else out & ~(_mask(_TEMPS) * both)) | h  # (past the call: the callee's, by need)
                r, w, nw = ops[i]
                new = (out & ~((w | nw) * both)) | r * both
                if new != lv[i]:
                    lv[i] = new
                    for k in pred[i]:
                        if not queued[k]:
                            queued[k] = True
                            work.append(k)
            live[f] = lv
            h = (lv[fn.idx[fn.entry]] if n else 0) & ~(v0 * both)
            if h & ~hin[f]:
                hin[f] |= h
                changed = True
    site = {}
    for f, fn in fns.items():
        ops, succ, _p, call, ind, ret, _m = flow[f]
        rets = set(ret)
        site[f] = {}
        for i, (a, _w) in enumerate(fn.ws):
            if call[i] is None and not ind[i]:
                continue
            if any(live[f][k] & v0 for k in succ[i]) or (i in rets and hout[f]):
                if ind[i] or callee(call[i])[1]:
                    site[f][a] = True
    return {f: _regs(m & 0xffffffff) for f, m in hin.items()}, {f for f in fns if hout[f]}, site


if __name__ == '__main__':
    sys.exit('regflow.py is a module of tools/codegen/mkall.py')
