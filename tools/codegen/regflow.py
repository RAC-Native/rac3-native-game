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


def rw(word, addr):
    """(reads, writes) of the instruction: sets of general register numbers (r0 left out)."""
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
        lo, hi = ws[0][0], ws[-1][0]
        self.lo, self.hi = lo, hi
        self.succ = {}
        for i, (a, w) in enumerate(ws):
            nxt = ws[i + 1][0] if i + 1 < len(ws) else None
            op = w >> 26
            self.succ.setdefault(a, [])
            if op == 3:  # jal: the call after the delay slot
                t = ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)
                self.succ[a] = [a + 4]
                if lo <= t <= hi and any(x >> 26 == 0 and x & 0x3f == 9 and (x >> 11) & 31 != 31 and b in jts for b, x in ws):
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
                    self.succ[a + 4] = [b + 8 for b, x in ws if b + 8 in self.idx and (
                        ((x >> 26) == 0 and (x & 0x3f) == 9 and b in jts) or
                        ((x >> 26) == 3 and lo <= (((b + 4) & 0xf0000000) | ((x & 0x3ffffff) << 2)) <= hi and
                         any(y >> 26 == 0 and y & 0x3f == 9 and (y >> 11) & 31 != 31 and c in jts for c, y in ws)))]
            elif op == 0 and (w & 0x3f) == 9:  # jalr: an indirect call (the dispatcher's: no exchange)
                self.succ[a] = [a + 4]
                self.succ[a + 4] = ([a + 8] if a + 8 in self.idx else []) + [t for t in jts.get(a, []) if t in self.idx]
                # (a jalr <link>,<reg> into the function's own code: its fragments too)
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


def liveness(fn, saved, xin, wr, helpers):
    """{addr: registers live before the instruction}."""
    live = {a: set() for a, _w in fn.ws}
    order = [a for a, _w in reversed(fn.ws)]
    words = dict(fn.ws)
    changed = True
    while changed:
        changed = False
        for a in order:
            out = set()
            for s in fn.succ.get(a, []):
                out |= live[s]
            c = fn.calls.get(a)
            if c:  # after the delay slot: the callee's effect
                t = c[0]
                if t in helpers:
                    out = (out - wr[t]) | xin[t] | ARGS
                else:
                    out = (out - {V0, V1}) | ARGS
            r, w = fn.own(a, words[a], saved)
            new = (out - w) | r
            if new != live[a]:
                live[a] = new
                changed = True
    return live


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


if __name__ == '__main__':
    sys.exit('regflow.py is a module of tools/codegen/mkall.py')
