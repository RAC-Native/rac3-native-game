#!/usr/bin/env python3
# usage: gen_vu0d.py <out dir>
#
# (M39, docs/performance.md "M39") The VU0 programs the world passes call as subroutines (the tie pass's set at micro 0x000, 0xd4
# instructions, and the set of 0xc9 beside it: runs of FMAC operations, ITOF / FTOI, LOI; no memory, no flag read), ported again at
# build time in a faster form. Host build tooling, outside tools/codegen/ (so not one of the generated code's inputs: its
# fingerprint, and with it the level units, stay as they are), as tools/vu1local/gen_vu1l.py: it reads the game image the setup
# unpacked from your disc (assets/dumps/rac3_main.bin, tools/codegen/image.py), the sets from the core's MPG packets (checked
# against their hashes, as gen_world_vu.py VU0_SETS), and writes into the build directory, never into the repository:
#   <out>/vu0d_sets.cpp   each set's fast form (tools/codegen/vu2cpp_fast.py, used as it is: imported, not changed) as a clean run
#                         (src/perf/vu0d.h), and the table vu0d_sets() that src/game/vu/vu_programs.cpp registers with VU0 ahead of
#                         the generated fast forms.
#
# The clean run: the fast form clamps every operand it does not know clamped (cop4) and builds the MAC and status flags after
# every FMAC operation (fin). Where the thread's float unit rounds toward zero with denormals flushed and read as zero (the EE's
# mode, runtime/ee/ps2_fpu.h, checked at every call) and none of the registers the run reads holds an infinity or a NaN (checked at
# every call, the registers of the blocks the entry reaches), every FMAC result is a normal number or a signed zero: toward zero
# no finite sum or product rounds to infinity, a denormal result is flushed to the signed zero fin makes of it, a denormal operand
# is read as the signed zero cop4 makes of it. So fin's clamp changes nothing, its underflow and overflow bits are zero, and cop4
# changes nothing on a register written only by FMAC operations and ITOF (a run's input, or such a result): those cop4 are left
# out (the others, on registers FTOI or a lower op writes, kept), and an operation only adds its lanes' zero and sign sets to two
# vectors; the flags are made at the run's end (vu0d::settle). Every other line is the fast form's own. A call that fails a check
# runs the generated fast form instead. The flags' change is only sound where nothing reads the MAC or status flag before the run's
# end and nothing but the FMAC operations writes them: checked here on the fast form's text (the flags touched only by fin and by
# the stores at the run's ends; no flag window, no DIV / SQRT, no CLIP); a set that fails the check stops the build.
# Testing: RAC3_VU0D_MUTATE=op makes the form deliberately wrong (each set's first multiplication an addition), to show that the
# check (RAC3_PERF_VU0D=2) catches it.
import os
import re
import struct
import sys

sys.dont_write_bytecode = True  # (nothing written into tools/codegen/)
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, '..', 'codegen'), os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]

# name, the MPG codes in the core that load it, the range, its fnv1a64 (gen_world_vu.py VU0_SETS), the fast form's entries
# (gen_world_vu.py's; level 20's starts, RAC3_VU0_CAPTURE, are 0x000 and 0x02a of the 0xd4 set, 0x000 0x02c 0x058 0x084 of 0xc9)
SETS = [
    ('set_d4', [0x001159bc], 0x000, 0x0d3, 0xe0596ddf212fec50, [0x000, 0x02a, 0x02c, 0x058, 0x084]),
    ('set_c9', [0x00100aec], 0x000, 0x0c8, 0x0fd449c039e801a3, [0x000, 0x02a, 0x02c, 0x058, 0x084]),
]

HEAD = '''// Generated at build time by tools/vu0local/gen_vu0d.py from your game image: do not edit, not kept in the repository.
// (M39) VU0's sets of FMAC operations in the fast form of tools/codegen/vu2cpp_fast.py as a clean run (src/perf/vu0d.h): the
// operands' clamps a clean run cannot need left out, the flags made at the run's end; registered by src/game/vu/vu_programs.cpp
// ahead of the generated fast forms, which run instead where a call's checks fail.
#include <game/vu/vu_programs.h>

#include <perf/vu0d.h>
#include <runtime/vu/vu_bubble.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

namespace rac3 {

'''

ENTRY_LOAD = 'f.macflag = s.macflag; f.statusflag = s.statusflag; f.clipflag = s.clipflag; f.q = s.q;'
EXIT_STORE = 's.macflag = f.macflag; s.statusflag = f.statusflag; s.clipflag = f.clipflag;'


def write(path, text):
    """The file written when its text differs; its time set to now either way (make then does not run the tool again)."""
    if os.path.exists(path) and open(path).read() == text:
        os.utime(path, None)
        return
    with open(path, 'w') as f:
        f.write(text)


def vu0_set(img, vu_micro, mpgs, first, last, h):
    mem = bytearray(4096)
    for va in mpgs:
        vu_micro.apply_mpg(img, mem, va)
    got = vu_micro.fnv(mem[first * 8:(last + 1) * 8])
    if got != h:
        sys.exit('gen_vu0d.py: VU0 set 0x%x..0x%x: hash %016x, expected %016x' % (first, last, got, h))
    return bytes(mem)


def flags_only_fin(name, body):
    """the fast form's flags touched by fin and the run's end stores only: else the flags made at the end would not be exact"""
    for ln in body.split('\n'):
        t = ln.strip()
        if t in (ENTRY_LOAD, EXIT_STORE, 'FlagRegs f;', 's.q = f.q;'):
            continue
        rest = re.sub(r'\bfin<\d+>\(f, ', '', t)
        if re.search(r'\bf\.(macflag|statusflag|mac_visible|status_visible)\b', rest) or re.search(r'[(,]\s*f\s*[,)]', rest):
            sys.exit('gen_vu0d.py: %s: a flag used beside the FMAC operations (%s): no clean form' % (name, t))
        if re.search(r'\b[msc]w\d\b|\bp\.(mac|status|clip)_ring\b', t):
            sys.exit('gen_vu0d.py: %s: the program reads a flag (%s): no clean form' % (name, t))


# the upper ops whose result is an FMAC operation's (through fin) or ITOF's: their destination stays clean in a clean run
def upper_clean_writer(u):
    """(the vf register the upper op writes, or None; True when that write keeps it clean: an FMAC or ITOF, else False)"""
    ft, fd, fn = (u >> 16) & 31, (u >> 6) & 31, u & 63
    if fn < 0x3c:
        grp = fn >> 2
        if fn < 0x1c:
            return fd, grp in (0, 1, 2, 3, 6)  # (add, sub, madd, msub, mul bc: FMAC; 4, 5 max / mini: not)
        if fn in (0x1c, 0x1e, 0x20, 0x22, 0x24, 0x26, 0x21, 0x23, 0x25, 0x27, 0x28, 0x2a, 0x2c, 0x29, 0x2d):
            return fd, True
        return fd, False  # (MAXi / MINIi, MAX / MINI, OPMSUB: the last through macw, refused by flags_only_fin)
    op2 = (fd << 2) | (fn & 3)
    if 0x10 <= op2 < 0x14:
        return ft, True  # ITOF
    if 0x14 <= op2 < 0x18 or op2 == 0x1d:
        return ft, False  # FTOI, ABS
    return None, True  # (to ACC, NOP, CLIP: no vf register)


def unclean_registers(vu2cpp, mem, first, last):
    """the vf registers some instruction of the range writes other than by an FMAC operation or ITOF (their cop4 kept)"""
    bad = set()
    for pc in range(first, last + 1):
        lo, up = struct.unpack_from('<II', mem, pc * 8)
        r, clean = upper_clean_writer(up & 0x1ffffff)
        if r and not clean:
            bad.add(r)
        if (up & 0x80000000) == 0:  # (not LOI: a lower op)
            _, ldest = vu2cpp.lower_info(lo)  # (LQ, LQI, LQD, MOVE, MR32, MFIR)
            if ldest:
                bad.add(ldest)
            if lo & 0x80000000 and (lo & 0x3c) == 0x3c and ((lo & 3) | ((lo >> 4) & 0x7c)) in (0x40, 0x41, 0x64) and (lo >> 16) & 31:
                bad.add((lo >> 16) & 31)  # (RNEXT, RGET, MFP: a vf register lower_info does not name)
    return bad


COP4_RX = re.compile(r'cop4\((ld4\((s\.vf\[(\d+)\]|pre(\d+)|s\.acc)\)|VUN_BC\(ld4\((s\.vf\[(\d+)\]|pre(\d+))\), [0-3]\))\)')


def clean_run(name, fn, body, bad, before):
    """the fast form's text as a clean run: per block the cop4 left out, the entries' checks; returns the text"""
    m = re.search(r'(?m)^    switch \(p\.pc\) \{\n((?:    case 0x[0-9a-f]+: goto B[0-9a-f]+;\n)+)    default: break;\n    \}\n', body)
    if not m:
        sys.exit('gen_vu0d.py: %s: the fast form\'s dispatch not found' % name)
    blocks = {}
    parts = re.split(r'(?m)^    B([0-9a-f]+): \{\n', body[m.end():])
    tail = parts[0]
    if tail.strip() != 'return %s_step(s, p);' % fn.replace('vu0d_', 'vu0_'):
        sys.exit('gen_vu0d.py: %s: unexpected text before the blocks: %r' % (name, tail[:200]))
    order = []
    for i in range(1, len(parts), 2):
        blocks[parts[i]] = parts[i + 1]
        order.append(parts[i])
    # the cop4 left out: each a read of a register (all four lanes, or one: a broadcast) whose value the run's entry check must
    # vouch for unless the run wrote those lanes before it (a register out of `bad` is written only by FMAC operations and ITOF)
    reads = {}  # block -> [(position, reg or 'acc', lanes)]

    def drop(mm):
        reg = mm.group(3) or mm.group(4) or mm.group(6) or mm.group(7)
        key = 'acc' if reg is None else int(reg)
        if key != 'acc' and key in bad:
            return mm.group(0)
        bc = re.search(r', ([0-3])\)\)$', mm.group(0)) if mm.group(0).startswith('cop4(VUN_BC') else None
        if mm.group(4) or mm.group(7):  # (a `pre` copy: only for a register the bundle's lower op writes, so never out of `bad`)
            sys.exit('gen_vu0d.py: %s: a clamp left out on a bundle\'s copy (%s)' % (name, mm.group(0)))
        reads[cur].append((mm.start(), key, (1 << int(bc.group(1))) if bc else 15, 'r'))
        return mm.group(1)
    for b in order:
        cur = b
        reads[b] = []
        orig = blocks[b]
        blocks[b] = COP4_RX.sub(drop, orig)
        # the writes, at their places in the original text: an FMAC result's lanes (st4m<M>), a lane of ITOF's (or another raw op's)
        writes = [(w.start(), 'acc' if w.group(2) is None else int(w.group(2)), int(w.group(1))) for w in re.finditer(r'st4m<(\d+)>\((?:s\.vf\[(\d+)\]|s\.acc), ', orig)]
        writes += [(w.start(), int(w.group(1)), 1 << int(w.group(2))) for w in re.finditer(r's\.vf\[(\d+)\]\.u\[([0-3])\] = ', orig)]
        reads[b] = sorted(reads[b] + [(pos, key, lanes, 'w') for pos, key, lanes in writes])
    succ = {b: re.findall(r'goto B([0-9a-f]+);', blocks[b]) for b in order}
    falls = {b: re.search(r'goto B[0-9a-f]+;\s*(\}\s*)*$', blocks[b]) is not None for b in order}

    def inputs(b, written, seen):
        """the registers the run from block b reads (where cop4 was left out) before it writes their lanes"""
        if b in seen:
            return set()
        seen = seen | {b}
        w = dict(written)
        regs = set()
        for _, key, lanes, kind in reads[b]:
            if kind == 'w':
                w[key] = w.get(key, 0) | lanes
            elif lanes & ~w.get(key, 0):
                regs.add(key)
        nxt = succ.get(b, [])
        for x in nxt:  # (the lanes written carried into the next block only along the block's one goto, its last statement: else none)
            regs |= inputs(x, w if len(nxt) == 1 and falls[b] else {}, seen)
        return regs

    entries = re.findall(r'    case 0x([0-9a-f]+): goto B([0-9a-f]+);\n', m.group(1))
    disp = '    switch (p.pc) {\n'
    for pc, b in entries:
        regs = inputs(b, {}, frozenset())
        vfs = sorted(r for r in regs if r != 'acc')
        args = ', '.join(['%d' % r for r in vfs])
        acc = 'true' if 'acc' in regs else 'false'
        disp += '    case 0x%s: if (!vu0d::clean_entry<%s%s>(s)) return %s(s, p); goto B%s;\n' % (pc, acc, (', ' + args) if args else '', before, b)
    disp += '    default: break;\n    }\n'
    out = body[:m.start()] + disp + tail
    for b in order:
        out += '    B%s: {\n' % b + blocks[b]
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: gen_vu0d.py <out dir>')
    out = sys.argv[1]
    import image
    import vu2cpp
    import vu2cpp_fast
    import vu_micro
    vu2cpp.TGT_MASK = 0x7ff  # (as gen_world_vu.py)
    mutate = os.environ.get('RAC3_VU0D_MUTATE')
    img = image.image('main')
    os.makedirs(out, exist_ok=True)
    text = HEAD
    table = []
    for name, mpgs, first, last, h, entries in SETS:
        mem = vu0_set(img, vu_micro, mpgs, first, last, h)
        fn = 'vu0d_%s' % name
        before = 'vu0_%s_fast' % name
        body = vu2cpp_fast.gen_fast(mem, first, last, fn, entries, 'vu0_%s_step' % name, True, 512, False, None)
        flags_only_fin(name, body)
        bad = unclean_registers(vu2cpp, mem, first, last)
        n_fin = len(re.findall(r'\bfin<\d+>\(f, ', body))
        n_cop = body.count('cop4(')
        body = clean_run(name, fn, body, bad, before)
        if mutate == 'op':  # (testing: the check's negative control)
            body = body.replace('vmul(', 'vadd(', 1)
        body = body.replace('    FlagRegs f;\n', '    vu0d::FlagAcc f;\n')
        body = re.sub(r'\bfin<(\d+)>\(f, ', r'vu0d::fin<\1>(f, ', body)
        body = re.sub(r'^(\s*)' + re.escape(EXIT_STORE), lambda m: m.group(1) + 'vu0d::settle(f);\n' + m.group(1) + EXIT_STORE, body, flags=re.M)
        if body.count('vu0d::settle(f);') != body.count(EXIT_STORE):
            sys.exit('gen_vu0d.py: %s: a store of the flags without its settle' % name)
        text += ('// orig: %#010x (VU0 micro %#05x..%#05x), the fast form as a clean run: %d FMAC operations, operand clamps %d of %d left '
                 'out (FTOI / lower-op registers kept: %s)\n') % (mpgs[0] + 4, first, last, n_fin, n_cop - body.count('cop4('), n_cop,
                                                                  ' '.join('vf%d' % r for r in sorted(bad)) or 'none')
        text += body + '\n\n'
        table.append((name, first, last - first + 1, h))
    text += 'namespace {\nconst Vu0dSet k_sets[] = {\n'
    for name, first, n, h in table:
        text += '    {"%s", 0x%03x, 0x%03x, 0x%016xull, &vu0d_%s, &vu0_%s_fast},\n' % (name, first, n, h, name, name)
    text += '};\n}  // namespace\n\n// orig: (none) the table, its size in count\nconst Vu0dSet* vu0d_sets(int& count) {\n'
    text += '    count = static_cast<int>(sizeof k_sets / sizeof k_sets[0]);\n    return k_sets;\n}\n\n}  // namespace rac3\n'
    write(os.path.join(out, 'vu0d_sets.cpp'), text)


if __name__ == '__main__':
    main()
