#!/usr/bin/env python3
# usage: mips2cpp.py <listing.s> --name <fn> (--decl "<C++ declaration>" | --uniform) [--callees glue.txt]
#                    [--jt <jr addr>=<target>,<target>...] [--gp 0x...] > out.cpp
#
# Transliterates one EE function (a listing of tools/codegen/image.py: lines `addr word mnemonic operands`, decoded from
# the word; the text is only a comment) into C++ on the 128-bit registers of src/game/lib/ee_regs.h, instruction by
# instruction: the EE core with its 64-bit ops, the MMI ops the ee_regs.h helpers cover, the FPU and the loads / stores.
# The result is the original's control flow and integer / float semantics by construction (the PS2's FPU rules through
# fpu_*), proved by the oracle like every port; it is never edited by hand (fix this generator instead).
#
#  - branches become gotos to address labels, delay slots are placed as the R5900 runs them (the condition read before
#    the slot; a branch-likely runs its slot only when taken);
#  - `jal` calls go through a glue table (--callees): `0xADDR: <C++ statement>` on the registers (a0.w(), fr[12], ...)
#    writing the results (set32(v0, ...), fr[0] = ...); a `j` out of the function is a tail call through the same table;
#  - `jr ra` returns (freeing the frame of the prologue's `addiu sp,sp,-N`); an indirect `jr rX` is a switch over the
#    targets given with --jt;
#  - the stack frame is a real EE stack block (ee_stack_alloc), so the addresses of its slots are EE addresses;
#  - constant addresses (lui + addiu, the loads' offsets from a known register, $gp) are folded into literals: the core
#    and the boot module run at their own addresses (no relocation; decision 8 decides it for the levels' code);
#  - anything it does not translate is an `#error` line (tools/codegen/gen_mkall.py refuses such a file): an indirect
#    call (jalr), syscall, COP0 / COP2 (the VU0 macro mode), lwl / lwr / swl / swr, the MMI ops ee_regs.h lacks.
#
# --decl: an entry with the signature of its hand-written declaration (src/game/**/*.h, `// orig: 0x...`): integer
# parameters in a0..a3, t0..t3, float ones in f12..f19, the result from v0 or f0. --uniform: a helper of tools/codegen/
# mkall.py's closure, in the uniform ABI: every argument register (the GPRs whole, 64 bits) -> TrRet {v0, f0}.
import os
import re
import sys

REG = ['zero', 'at', 'v0', 'v1', 'a0', 'a1', 'a2', 'a3', 't0', 't1', 't2', 't3', 't4', 't5', 't6', 't7',
       's0', 's1', 's2', 's3', 's4', 's5', 's6', 's7', 't8', 't9', 'k0', 'k1', 'gp', 'sp', 's8', 'ra']
IREGS = ['a0', 'a1', 'a2', 'a3', 't0', 't1', 't2', 't3']  # the EE ABI's integer argument registers
FREGS = list(range(12, 20))                                # and its float ones, f12..f19
# the uniform ABI's float registers: f0 too, in and out (a hand-written caller may keep a value in f0 across a call to a
# callee that leaves it alone, as 0x3cb550 does across 0x3c8070: the callee's f0 is the caller's until it writes it)
UFREGS = [0] + FREGS
CALLER_SAVED = ('at', 'v0', 'v1', 'a0', 'a1', 'a2', 'a3', 't0', 't1', 't2', 't3', 't4', 't5', 't6', 't7', 't8', 't9')
# ints the declarations use, by width (the generated glue's casts)
INT32 = {'uint32_t', 'int32_t', 'uint16_t', 'int16_t', 'uint8_t', 'int8_t', 'int', 'unsigned'}
INT64 = {'uint64_t', 'int64_t'}


def sx16(x):
    return x - 0x10000 if x & 0x8000 else x


def off(o):
    return f'0x{o:x}' if o >= 0 else f'-0x{-o:x}'


def lit(v):
    return f'0x{v & 0xFFFFFFFF:x}u'


def parse(path):
    """[(addr, word, mnemonic, operands)] of a listing's lines (`addr word mnemonic operands`)."""
    out = []
    for line in open(path):
        m = re.match(r'^([0-9a-f]{8})\s+([0-9a-f]{8})\s+(\S+)\s*(.*)$', line.strip())
        if m:
            out.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3), m.group(4)))
    return out


def parse_decl(decl):
    """(return type, [parameter types]) of a C++ declaration `T name(T1 p1, T2 p2)` (const dropped)."""
    m = re.match(r'^\s*(.+?)\s+(\w+)\s*\(([^)]*)\)\s*;?\s*$', decl)
    if not m:
        raise SystemExit('mips2cpp: not a declaration: ' + decl)
    ret = m.group(1).replace('const ', '').strip()
    params = []
    for p in [x.strip() for x in m.group(3).split(',') if x.strip() and x.strip() != 'void']:
        p = p.replace('const ', '').strip()
        mm = re.match(r'^(.*?[\w*&])\s+(\w+)$', p)
        params.append((mm.group(1) if mm else p).replace(' ', ''))
    return ret, params


def decl_regs(params):
    """The argument register of each parameter type (integers a0.., floats f12..); None when one does not fit."""
    out, ni, nf = [], 0, 0
    for t in params:
        if t == 'float':
            if nf >= len(FREGS):
                return None
            out.append('f%d' % FREGS[nf])
            nf += 1
        elif t in INT32 or t in INT64 or t == 'bool':
            if ni >= len(IREGS):
                return None
            out.append(IREGS[ni])
            ni += 1
        else:
            return None
    return out


class Ctx:
    def __init__(self, gp):
        self.consts = {}
        self.gp = gp

    def reset(self):
        self.consts = {}

    def ea(self, base, imm):
        """C++ expression of the address base + imm (folded when the base is a known constant)."""
        o = sx16(imm)
        if base == 'gp' and self.gp is not None:
            return lit(self.gp + o)
        if base in self.consts:
            return lit(self.consts[base] + o)
        return f'{base}.w() + {off(o)}'


# MMI ops of two operands (rd = op(rs, rt)) and of one (rd = op(rt)), by (function field, sa field): ee_regs.h's helpers
MMI2 = {(0x08, 0x00): 'paddw', (0x08, 0x01): 'psubw', (0x08, 0x04): 'paddh', (0x08, 0x05): 'psubh', (0x08, 0x19): 'psubsb',
        (0x28, 0x02): 'pceqw', (0x08, 0x03): 'pmaxw', (0x08, 0x08): 'paddb', (0x08, 0x09): 'psubb',
        (0x08, 0x12): 'pextlw', (0x08, 0x13): 'ppacw', (0x08, 0x16): 'pextlh', (0x08, 0x17): 'ppach', (0x08, 0x1a): 'pextlb',
        (0x08, 0x1b): 'ppacb', (0x28, 0x03): 'pminw', (0x28, 0x12): 'pextuw', (0x28, 0x16): 'pextuh', (0x28, 0x1a): 'pextub',
        (0x09, 0x0e): 'pcpyld', (0x09, 0x12): 'pand', (0x09, 0x13): 'pxor', (0x29, 0x0e): 'pcpyud', (0x29, 0x12): 'por',
        (0x29, 0x13): 'pnor'}
MMI1 = {(0x09, 0x1f): 'prot3w', (0x29, 0x1a): 'pexch', (0x29, 0x1b): 'pcpyh'}
MMI_SHIFT = {0x34: 'psllh', 0x36: 'psrlh', 0x37: 'psrah', 0x3c: 'psllw', 0x3e: 'psrlw', 0x3f: 'psraw'}


def tr(a, w, mn, ops, cx):
    """(statement, branch) for one instruction; branch = (kind, cond, target)."""
    st, br = _tr(a, w, mn, ops, cx)
    # (an instruction that writes $zero changes nothing: its C++ would overwrite the variable that reads as 0)
    if st and re.match(r'^(?:set32\(zero,|zero(?:\.lo)? = )', st):
        return '', br
    return st, br


def _tr(a, w, mn, ops, cx):
    op, rs, rt, rd, sa, fn = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
    imm = w & 0xffff
    s, t, d = REG[rs], REG[rt], REG[rd]
    tgt = (a + 4 + (sx16(imm) << 2)) & 0xffffffff
    ea = cx.ea(s, imm)
    c = cx.consts

    def kill(*rr):
        for r in rr:
            c.pop(r, None)

    if w == 0:
        return '', None
    if op == 0:  # SPECIAL
        if fn == 0x08:
            return '', ('jr', s, None)
        if fn == 0x09:
            kill(*CALLER_SAVED)
            if ((w >> 11) & 31) != 31:  # linking into another register: a hand-written routine's call (its callee returns by jr <it>)
                return '', ('jalrx', s, ((w >> 11) & 31))
            return '', ('jalr', s, None)
        if fn == 0x0c:
            return f'#error {a:08x}: {mn} {ops} (not translated)', None
        if fn == 0x0d or 0x30 <= fn <= 0x36:  # BREAK, the TEQ / TGE ... traps: the kernel's trap handler, not modelled (the interpreter runs on)
            return '/* a trap: the kernel\'s handler, not modelled */', None
        if fn == 0x0f:  # SYNC
            return '', None
        if fn == 0x11:
            return f'hi.lo = {s}.lo;', None
        if fn == 0x13:
            return f'lo.lo = {s}.lo;', None
        if fn in (0x18, 0x19, 0x1a, 0x1b):
            if fn == 0x18:
                st = (f'{{ const int64_t p = static_cast<int64_t>(static_cast<int32_t>({s}.w())) * static_cast<int32_t>({t}.w()); '
                      'set32(lo, static_cast<uint32_t>(p)); set32(hi, static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32)); }')
            elif fn == 0x19:
                st = (f'{{ const uint64_t p = static_cast<uint64_t>({s}.w()) * {t}.w(); set32(lo, static_cast<uint32_t>(p)); '
                      'set32(hi, static_cast<uint32_t>(p >> 32)); }')
            elif fn == 0x1a:
                st = (f'{{ const int32_t x = static_cast<int32_t>({s}.w()), y = static_cast<int32_t>({t}.w()); '
                      'set32(lo, static_cast<uint32_t>(ee_div(x, y))); set32(hi, static_cast<uint32_t>(ee_rem(x, y))); }')
            else:
                st = (f'{{ const uint32_t x = {s}.w(), y = {t}.w(); set32(lo, y == 0 ? 0xffffffffu : x / y); '
                      'set32(hi, y == 0 ? x : x % y); }')
            if fn in (0x18, 0x19) and rd:  # (the R5900's three-operand MULT / MULTU: rd = LO)
                kill(d)
                st += f' {d}.lo = lo.lo;'
            return st, None
        kill(d)
        if fn == 0x00:
            return f'set32({d}, {t}.w() << {sa});', None
        if fn == 0x02:
            return f'set32({d}, {t}.w() >> {sa});', None
        if fn == 0x03:
            return f'set32({d}, static_cast<uint32_t>(static_cast<int32_t>({t}.w()) >> {sa}));', None
        if fn == 0x04:
            return f'set32({d}, {t}.w() << ({s}.w() & 31));', None
        if fn == 0x06:
            return f'set32({d}, {t}.w() >> ({s}.w() & 31));', None
        if fn == 0x07:
            return f'set32({d}, static_cast<uint32_t>(static_cast<int32_t>({t}.w()) >> ({s}.w() & 31)));', None
        if fn == 0x0a:  # MOVZ / MOVN (write d on one path only: its known constant is gone either way)
            return f'if ({t}.lo == 0) {d}.lo = {s}.lo;', None
        if fn == 0x0b:
            return f'if ({t}.lo != 0) {d}.lo = {s}.lo;', None
        if fn == 0x10:
            return f'{d}.lo = hi.lo;', None
        if fn == 0x12:
            return f'{d}.lo = lo.lo;', None
        if fn == 0x14:
            return f'{d}.lo = {t}.lo << ({s}.lo & 63);', None
        if fn == 0x16:
            return f'{d}.lo = {t}.lo >> ({s}.lo & 63);', None
        if fn == 0x17:
            return f'{d}.lo = static_cast<uint64_t>(static_cast<int64_t>({t}.lo) >> ({s}.lo & 63));', None
        if fn in (0x20, 0x21):
            return f'set32({d}, {s}.w() + {t}.w());', None
        if fn in (0x22, 0x23):
            return f'set32({d}, {s}.w() - {t}.w());', None
        if fn == 0x24:
            return f'{d}.lo = {s}.lo & {t}.lo;', None
        if fn in (0x25, 0x2c, 0x2d):  # OR / DADD / DADDU (`move rd, rs` keeps a known constant)
            if rt == 0 and rs in c:
                c[d] = c[s]
            return f'{d}.lo = {s}.lo {"|" if fn == 0x25 else "+"} {t}.lo;', None
        if fn == 0x26:
            return f'{d}.lo = {s}.lo ^ {t}.lo;', None
        if fn == 0x27:
            return f'{d}.lo = ~({s}.lo | {t}.lo);', None
        if fn == 0x2a:
            return f'{d}.lo = static_cast<int64_t>({s}.lo) < static_cast<int64_t>({t}.lo) ? 1 : 0;', None
        if fn == 0x2b:
            return f'{d}.lo = {s}.lo < {t}.lo ? 1 : 0;', None
        if fn in (0x2e, 0x2f):
            return f'{d}.lo = {s}.lo - {t}.lo;', None
        if fn == 0x38:
            return f'{d}.lo = {t}.lo << {sa};', None
        if fn == 0x3a:
            return f'{d}.lo = {t}.lo >> {sa};', None
        if fn == 0x3b:
            return f'{d}.lo = static_cast<uint64_t>(static_cast<int64_t>({t}.lo) >> {sa});', None
        if fn == 0x3c:
            return f'{d}.lo = {t}.lo << {32 + sa};', None
        if fn == 0x3e:
            return f'{d}.lo = {t}.lo >> {32 + sa};', None
        if fn == 0x3f:
            return f'{d}.lo = static_cast<uint64_t>(static_cast<int64_t>({t}.lo) >> {32 + sa});', None
    if op == 1:  # REGIMM
        cc = {0: f'neg({s})', 1: f'!neg({s})', 2: f'neg({s})', 3: f'!neg({s})'}.get(rt)
        if cc:
            return '', ('likely' if rt in (2, 3) else 'b', cc, tgt)
        if rt in (0x10, 0x11):  # BLTZAL / BGEZAL: a conditional call (ra is written whether or not it is taken)
            kill(*CALLER_SAVED)
            return '', ('bal', f'neg({s})' if rt == 0x10 else f'!neg({s})', tgt)
    if op == 2:
        return '', ('j', 'true', ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2))
    if op == 3:
        kill(*CALLER_SAVED)
        return '', ('jal', None, ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2))
    if op in (4, 5, 0x14, 0x15):
        if op in (4, 0x14) and rs == 0 and rt == 0:
            cc = 'true'
        elif op in (5, 0x15) and rs == rt:
            cc = 'false'
        else:
            cc = f'{s}.lo {"==" if op in (4, 0x14) else "!="} {t}.lo'
        return '', ('likely' if op >= 0x14 else 'b', cc, tgt)
    if op in (6, 7, 0x16, 0x17):
        return '', ('likely' if op >= 0x16 else 'b', f'static_cast<int64_t>({s}.lo) {"<=" if op in (6, 0x16) else ">"} 0', tgt)
    if op in (8, 9):  # ADDI / ADDIU (no overflow trap in the game's code)
        if s == 'zero':
            c[t] = sx16(imm) & 0xffffffff
        elif s == 'gp' and cx.gp is not None:
            c[t] = (cx.gp + sx16(imm)) & 0xffffffff
        elif s in c:
            c[t] = (c[s] + sx16(imm)) & 0xffffffff
        else:
            kill(t)
        if t in c and s != 'zero':
            return f'set32({t}, {lit(c[t])});', None
        return f'set32({t}, {s}.w() + {off(sx16(imm))});', None
    if op in (0x18, 0x19):  # DADDI / DADDIU
        kill(t)
        return f'{t}.lo = {s}.lo + static_cast<uint64_t>(static_cast<int64_t>({sx16(imm)}));', None
    if op == 0x0a:
        kill(t)
        return f'{t}.lo = static_cast<int64_t>({s}.lo) < {sx16(imm)} ? 1 : 0;', None
    if op == 0x0b:
        kill(t)
        return f'{t}.lo = {s}.lo < static_cast<uint64_t>(static_cast<int64_t>({sx16(imm)})) ? 1 : 0;', None
    if op == 0x0c:
        kill(t)
        return f'{t}.lo = {s}.lo & 0x{imm:x};', None
    if op == 0x0d:
        if s in c:  # (lui + ori builds a 32-bit value: a mask, a colour, an address)
            c[t] = c[s] | imm
            return f'set32({t}, {lit(c[t])});', None
        kill(t)
        return f'{t}.lo = {s}.lo | 0x{imm:x};', None
    if op == 0x0e:
        kill(t)
        return f'{t}.lo = {s}.lo ^ 0x{imm:x};', None
    if op == 0x0f:
        c[t] = (imm << 16) & 0xffffffff
        return f'set32({t}, {lit(imm << 16)});', None
    if op == 0x10 and rs in (0x00, 0x04):  # MFC0 / MTC0: the host models no COP0 state; MFC0 reads 0 (Status: interrupts off), as the interpreter
        if rs == 0x00:
            kill(t)
            return f'{t}.lo = 0;  /* COP0 register {rd}: 0 */', None
        return '/* MTC0: no COP0 state on the host */', None
    if op == 0x10 and rs == 0x10 and fn in (0x38, 0x39):  # EI / DI: no interrupts on the host
        return '/* EI / DI: no interrupts on the host */', None
    if op == 1 and rt in (0x18, 0x19):  # MTSAB / MTSAH: the SA register, by the interpreter's own code (ee_regs.h alu_)
        return f'{{ Q128 unused; alu_(0x{w:08x}u, {s}, {s}, unused, lo, hi); }}', None
    if op == 0x12:  # COP2 (VU0 macro mode): the VU interpreter's own routine, specialised to the instruction (ee_regs.h cop2_k)
        if rs == 0x08:
            return f'#error {a:08x}: {mn} {ops} (BC2: not translated)', None
        if rs >= 0x10 and fn in (0x38, 0x39):  # VCALLMS / VCALLMSR (the latter: the address in CMSAR0, ctc2 r,vi27)
            if fn == 0x38:
                return f'vcallms_(0x{(w >> 6) & 0x7fff:x});', None
            return 'vcallms_(vu0::global().cmsar0);', None
        if rs in (0x01, 0x02):  # QMFC2 / CFC2: rt written
            kill(t)
        return f'cop2_k<0x{w:08x}u>({t});', None
    if op == 0x36:  # LQC2
        return f'lqc2_({rt}, {ea});', None
    if op == 0x3e:  # SQC2
        return f'sqc2_({ea}, {rt});', None
    if op == 0x10 and rs == 0x08:  # BC0F / BC0T (/ L): CPCOND0, the DMA channels done: 1, as the interpreter has it
        return '', ('likely' if rt & 2 else 'b', 'true' if rt & 1 else 'false', tgt)
    if op == 0x11:  # COP1
        fs_, ft_, fd_ = rd, rt, sa
        if rs == 0x00:
            kill(t)
            return f'set32({t}, f2u(fr[{fs_}]));', None
        if rs == 0x04:
            return f'fr[{fs_}] = u2f({t}.w());', None
        if rs == 0x14 and fn == 0x20:
            return f'fr[{fd_}] = static_cast<float>(static_cast<int32_t>(f2u(fr[{fs_}])));', None
        if rs == 0x10:
            ops2 = {0x00: 'fpu_add', 0x01: 'fpu_sub', 0x02: 'fpu_mul', 0x03: 'fpu_div'}
            if fn in ops2:
                return f'fr[{fd_}] = {ops2[fn]}(fr[{fs_}], fr[{ft_}]);', None
            one = {0x04: f'fpu_sqrt(fr[{ft_}])', 0x05: f'std::fabs(fr[{fs_}])', 0x06: f'fr[{fs_}]', 0x07: f'-fr[{fs_}]',
                   0x24: f'cvt_w(fr[{fs_}])', 0x28: f'std::max(fr[{fs_}], fr[{ft_}])', 0x29: f'std::min(fr[{fs_}], fr[{ft_}])'}
            if fn in one:
                return f'fr[{fd_}] = {one[fn]};', None
            acc = {0x18: f'acc = fpu_add(fr[{fs_}], fr[{ft_}]);', 0x19: f'acc = fpu_sub(fr[{fs_}], fr[{ft_}]);',
                   0x1a: f'acc = fpu_mul(fr[{fs_}], fr[{ft_}]);', 0x1c: f'fr[{fd_}] = fpu_add(acc, fpu_mul(fr[{fs_}], fr[{ft_}]));',
                   0x1d: f'fr[{fd_}] = fpu_sub(acc, fpu_mul(fr[{fs_}], fr[{ft_}]));',
                   0x1e: f'acc = fpu_add(acc, fpu_mul(fr[{fs_}], fr[{ft_}]));', 0x1f: f'acc = fpu_sub(acc, fpu_mul(fr[{fs_}], fr[{ft_}]));',
                   0x32: f'fcc = fr[{fs_}] == fr[{ft_}];', 0x34: f'fcc = fr[{fs_}] < fr[{ft_}];', 0x36: f'fcc = fr[{fs_}] <= fr[{ft_}];'}
            if fn in acc:
                return acc[fn], None
        if rs == 0x08:
            cc = {0: '!fcc', 1: 'fcc', 2: '!fcc', 3: 'fcc'}[rt & 3]
            return '', ('likely' if rt & 2 else 'b', cc, tgt)
    if op == 0x1c:  # MMI
        if fn == 0x00:  # MADD rd, rs, rt
            kill(d)
            return (f'{{ const int64_t m = static_cast<int64_t>((static_cast<uint64_t>(hi.w()) << 32) | lo.w()) + '
                    f'static_cast<int64_t>(static_cast<int32_t>({s}.w())) * static_cast<int32_t>({t}.w()); set32(lo, static_cast<uint32_t>(m)); '
                    f'set32(hi, static_cast<uint32_t>(static_cast<uint64_t>(m) >> 32));' + (f' {d}.lo = lo.lo;' if rd else '') + ' }'), None
        if fn in (0x18, 0x19):  # MULT1 / MULTU1: pipeline 1, LO1 / HI1 (the upper halves of LO / HI)
            kill(d)
            p = (f'static_cast<int64_t>(static_cast<int32_t>({s}.w())) * static_cast<int32_t>({t}.w())' if fn == 0x18
                 else f'static_cast<int64_t>(static_cast<uint64_t>({s}.w()) * {t}.w())')
            return (f'{{ const int64_t p = {p}; lo.hi = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(p)))); '
                    f'hi.hi = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32))));'
                    + (f' {d}.lo = lo.hi;' if rd else '') + ' }'), None
        if fn in (0x10, 0x12):  # MFHI1 / MFLO1
            kill(d)
            return f'{d}.lo = {"hi" if fn == 0x10 else "lo"}.hi;', None
        if fn in (0x11, 0x13):  # MTHI1 / MTLO1
            return f'{"hi" if fn == 0x11 else "lo"}.hi = {s}.lo;', None
        if fn == 0x04:  # PLZCW
            kill(d)
            return f'{d}.lo = plzcw_({s}.lo);', None
        if (fn, sa) in MMI2:
            kill(d)
            return f'{d} = {MMI2[(fn, sa)]}({s}, {t});', None
        if (fn, sa) in MMI1:
            kill(d)
            return f'{d} = {MMI1[(fn, sa)]}({t});', None
        if fn in MMI_SHIFT:
            kill(d)
            return f'{d} = {MMI_SHIFT[fn]}({t}, {sa});', None
        # any other MMI instruction: the interpreter's own code on its registers (ee_regs.h alu_)
        kill(d)
        return f'alu_(0x{w:08x}u, {s}, {t}, {d}, lo, hi);', None
    # loads and stores
    if op in (0x22, 0x26):  # LWL / LWR
        kill(t)
        return f'{"lwl_" if op == 0x22 else "lwr_"}({t}, {ea});', None
    if op in (0x2a, 0x2e):  # SWL / SWR
        return f'{"swl_" if op == 0x2a else "swr_"}({ea}, {t}.w());', None
    loads = {0x20: f'set32({t}, static_cast<uint32_t>(static_cast<int8_t>(lbu_({ea}))));',
             0x21: f'set32({t}, static_cast<uint32_t>(static_cast<int16_t>(lhu_({ea}))));',
             0x23: f'set32({t}, lw_({ea}));', 0x24: f'{t}.lo = lbu_({ea});', 0x25: f'{t}.lo = lhu_({ea});',
             0x27: f'{t}.lo = lw_({ea});', 0x37: f'{t}.lo = ld_({ea});', 0x1e: f'{t} = lq({ea});',
             0x1a: f'ldl_({t}, {ea});', 0x1b: f'ldr_({t}, {ea});'}
    if op in loads:
        kill(t)
        return loads[op], None
    stores = {0x28: f'sb_({ea}, {t}.w());', 0x29: f'sh_({ea}, {t}.w());', 0x2b: f'sw_({ea}, {t}.w());',
              0x3f: f'sd_({ea}, {t}.lo);', 0x1f: f'sq({ea}, {t});', 0x2c: f'sdl({ea}, {t});', 0x2d: f'sdr({ea}, {t});',
              0x31: f'fr[{rt}] = u2f(lw_({ea}));', 0x39: f'sw_({ea}, f2u(fr[{rt}]));'}
    if op in stores:
        return stores[op], None
    if op in (0x2f, 0x33):  # CACHE / PREF
        return '', None
    return f'#error {a:08x}: {mn} {ops} (not translated)', None


def load_glue(path):
    g = {}
    if path:
        for line in open(path):
            line = line.split('//')[0].strip()
            m = re.match(r'(0x[0-9a-fA-F]+)\s*:\s*(.*)$', line)
            if m:
                g[int(m.group(1), 16)] = m.group(2)
    return g


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('listing')
    ap.add_argument('--name', required=True)
    ap.add_argument('--decl', default=None, help='the entry\'s C++ declaration (its signature: the parameters\' registers, the result)')
    ap.add_argument('--uniform', action='store_true', help='the uniform helper ABI: (a0..a3, t0..t3 whole, f12..f19) -> TrRet {v0, f0}')
    ap.add_argument('--callees', default=None)
    ap.add_argument('--jt', action='append', default=[])
    ap.add_argument('--xregs', default=None, help='the register exchange (tools/codegen/regflow.py): a JSON file')
    ap.add_argument('--time-point', action='append', default=[], help='an address where the EE waits on the IOP: lib_time_passes_hyp() before it (hex)')
    ap.add_argument('--entry', default=None, help='the entry, when the listing starts before it (hex)')
    ap.add_argument('--hooks', default=None, help='the hook points: `callee key` lines (hex); default gen/hooks.txt, each its own key')
    ap.add_argument('--gp', default=None, help='the image\'s $gp (its loads and stores folded to addresses)')
    o = ap.parse_args()
    if bool(o.decl) == o.uniform:
        sys.exit('mips2cpp: give --decl or --uniform')
    gp = int(o.gp, 0) if o.gp else None
    glue = load_glue(o.callees)
    # the host's hook points (tools/codegen/gen/hooks.txt): their calls through dispatch_hook, the callee its fallback
    # (--hooks: `callee key` lines, the key the host's hook is set under: level 1's address in a level made from it)
    hooks = {}
    if o.hooks:
        for line in open(o.hooks):
            t = line.split()
            if t:
                hooks[int(t[0], 16)] = int(t[1], 16)
    else:
        for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gen', 'hooks.txt')):
            t = line.split('#')[0].split()
            if t and 'main' not in t[1:]:
                hooks[int(t[0], 16)] = int(t[0], 16)
    for t in set(hooks) & set(glue):
        if not re.search(r'\b\w+_tr\(', glue[t]):  # (a declared port's glue: the hook would silently not be there)
            sys.exit('mips2cpp: %s: the hook point 0x%08x (tools/codegen/gen/hooks.txt) is a declared port here, not a helper: '
                     '%s' % (o.name, t, glue[t]))
        glue[t] = re.sub(r'\b(\w+_tr)\(', lambda m: 'dispatch_hook(0x%xu, &%s, ' % (hooks[t], m.group(1)), glue[t], count=1)
    jts = {}
    for j in o.jt:
        k, v = j.split('=')
        jts[int(k, 16)] = [int(x, 16) for x in v.split(',') if x]
    ins = parse(o.listing)
    fn_lo, fn_hi = ins[0][0], ins[-1][0]
    entry = int(o.entry, 16) if o.entry else fn_lo  # (a listing that starts before the entry: the code a later loop branches back to)
    # a hand-written routine that uses $gp as a register of its own (0x3f6ff0: lui gp,0x1001 .. addi v0,gp,0): its
    # gp-relative accesses read the register as it is, none folded
    import regflow as _rf0
    gp_const = gp
    if gp is not None and any(28 in _rf0.rw(w_, a_)[1] for a_, w_, _m, _o in ins):
        gp = None
    cx = Ctx(gp)
    targets = set()
    for tl in jts.values():
        targets.update(tl)
    tmp = Ctx(gp)
    # a `jalr <link>,<reg>` into the function's own code (its fragments: tools/codegen/mkall.py's with_fragments): the
    # continuations a+8, where a `jr ra` holding one goes back to (the fragment's `move ra,<link>` .. `jr ra`)
    inner_links = set()
    inner_jal = any((w >> 26) == 0 and (w & 0x3f) == 9 and ((w >> 11) & 31) != 31 and a in jts for a, w, _m, _o in ins)
    import json as _json
    xr = _json.load(open(o.xregs)) if o.xregs else {'xin': [], 'export': [], 'sites': {}}
    loops = {int(k, 16): v for k, v in xr.get('loops', {}).items()}  # (regflow.Fn.loops: jr ra back to a jal's continuation)
    for v in loops.values():
        targets.update(v)
    for a, w, mn, ops in ins:  # first pass: the branch targets
        if (w >> 26) == 0 and (w & 0x3f) == 9 and ((w >> 11) & 31) != 31 and a in jts:
            inner_links.add(a + 8)
            targets.add(a + 8)
        if inner_jal and (w >> 26) == 3 and fn_lo <= (((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) <= fn_hi:
            # a jal into the function's own code (0x4a1c40's fragments calling 0x4a1f38): a goto, the jr ra back
            inner_links.add(a + 8)
            targets.update({a + 8, ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)})
        _, br = tr(a, w, mn, ops, tmp)
        if br and br[0] in ('b', 'likely', 'j') and br[2] is not None and fn_lo <= br[2] <= fn_hi:
            targets.add(br[2])
        elif br and br[0] in ('b', 'likely') and br[2] is not None:
            print(f'// orig: 0x{entry:08x}\n#error {a:08x}: a branch to 0x{br[2]:08x}, outside the function (give mkall a lower --start)')
            sys.exit(0)
    frame = 0
    for _a, first, _m, _o in ins[:16]:  # the prologue's addiu sp,sp,-N (the scheduler may move loads before it)
        if (first >> 26) == 9 and ((first >> 21) & 31) == 29 and ((first >> 16) & 31) == 29 and sx16(first & 0xffff) < 0:
            frame = -sx16(first & 0xffff)
            break
    if entry != fn_lo:
        targets.add(entry)
    tpoints = {int(x, 16) for x in o.time_point}
    out = [f'// orig: 0x{entry:08x}']
    if o.uniform:
        args = IREGS + ['f%d' % k for k in UFREGS]
        out.append(f'static TrRet {o.name}(' + ', '.join(('float ' if x.startswith('f') else 'uint64_t ') + x + '_in' for x in args) + ') {')
        retexpr = 'TrRet{v0.lo, fr[0]}'
        init = [f'    fr[{x[1:]}] = {x}_in;' if x.startswith('f') else f'    {x}.lo = {x}_in;' for x in args]
    else:
        ret, params = parse_decl(o.decl)
        regs = decl_regs(params)
        if regs is None:
            sys.exit('mips2cpp: %s: a parameter type the generator cannot place in a register: %s' % (o.name, o.decl))
        out.append(f'{ret} {o.name}(' + ', '.join(f'{t} {r}_in' for t, r in zip(params, regs)) + ') {')
        init = []
        for t, r in zip(params, regs):
            if r.startswith('f'):
                init.append(f'    fr[{r[1:]}] = {r}_in;')
            elif t in INT64:
                init.append(f'    {r}.lo = static_cast<uint64_t>({r}_in);')
            else:
                init.append(f'    set32({r}, static_cast<uint32_t>({r}_in));')
        if ret == 'void':
            retexpr = ''
        elif ret == 'float':
            retexpr = 'fr[0]'
        elif ret == 'bool':
            retexpr = 'v0.lo != 0'
        elif ret in INT64:
            retexpr = f'static_cast<{ret}>(v0.lo)'
        elif ret in INT32:
            retexpr = f'static_cast<{ret}>(v0.w())'
        else:
            sys.exit('mips2cpp: %s: a result type the generator cannot take from v0 / f0: %s' % (o.name, o.decl))
    out.append('    Q128 zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, s8, ra, lo, hi;')
    out.append('    float fr[32] = {};')
    out.append('    float acc = 0.0f;')
    out.append('    bool fcc = false;')
    out.append('    (void)zero; (void)at; (void)v0; (void)v1; (void)a0; (void)a1; (void)a2; (void)a3; (void)t0; (void)t1; (void)t2; (void)t3; '
               '(void)t4; (void)t5; (void)t6; (void)t7; (void)s0; (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6; (void)s7; '
               '(void)t8; (void)t9; (void)k0; (void)k1; (void)gp; (void)sp; (void)s8; (void)ra; (void)lo; (void)hi; (void)fr; (void)acc; (void)fcc;')
    out.extend(init)
    import json as _json
    import r5900dis as _dis
    for r in xr['xin']:  # (the registers the caller hands over beyond the arguments: those come as the parameters)
        if not 4 <= r <= 11:
            out.append(f'    {_dis.GPR[r]} = g_xr[{r}];')
    for r in xr.get('hin', []):  # (a vector passed by value in one register: the argument's upper half, regflow.wide)
        out.append(f'    {_dis.GPR[r]}.hi = g_xr[{r}].hi;')
    exports = ' '.join(f'g_xr[{r}] = {_dis.GPR[r]};' for r in xr['export'])
    sp_data = bool(xr.get('spdata'))  # (sp as data: a jalr's callee hands it back moved)
    wide_v0 = set(xr.get('wide_v0', []))  # (the calls whose 128-bit v0 is read)
    def site(ds_addr):
        """(before, after) a call whose delay slot is at ds_addr: the callee's registers handed over and taken back."""
        e = xr['sites'].get('%x' % ds_addr)
        vec = ''.join(f'g_xr[{r}] = {_dis.GPR[r]}; ' for r in xr.get('wide', {}).get('%x' % ds_addr, []))
        v0hi = ' v0.hi = g_xr[2].hi;' if '%x' % ds_addr in wide_v0 else ''
        if not e:
            return vec, v0hi
        return (''.join(f'g_xr[{r}] = {_dis.GPR[r]}; ' for r in e['in'] if not 4 <= r <= 11) + vec,
                ''.join(f' {_dis.GPR[r]} = g_xr[{r}];' for r in e['back']) + v0hi)
    if gp_const is not None:
        out.append(f'    set32(gp, {lit(gp_const)});  // the image\'s $gp (crt0)')
    if 29 in xr['xin']:  # (sp used as data: the caller's, from the exchange, already loaded)
        frame = 0
    elif frame:
        out.append(f'    set32(sp, ee_stack_alloc({frame}) + {frame});  // the frame of the prologue\'s addiu sp,sp,-{frame}')
    else:  # (no frame: sp is the caller's, which reads the arguments past the eighth from it)
        out.append('    set32(sp, ee_stack_ptr());  // the caller\'s sp')
    if entry != fn_lo:
        out.append(f'    goto L_{entry:06x};  // the entry (the code before it: a loop\'s start the function branches back to)')

    def ret_stmt():
        r = f'ee_stack_free({frame}); ' if frame else ''
        if exports:
            r = exports + ' ' + r
        return r + (f'return {retexpr};' if retexpr else 'return;')

    # the registers the function copies ra into (move / or / addu / daddu r,ra,zero): a jr through one returns
    ra_copies = set()
    for _a, w_, _m, _o in ins:
        import r5900dis as _d2
        if (w_ >> 26) == 0 and (w_ & 0x3f) in (0x21, 0x25, 0x2d) and ((w_ >> 21) & 31) == 31 and ((w_ >> 16) & 31) == 0:
            ra_copies.add(_d2.GPR[(w_ >> 11) & 31])
        elif (w_ >> 26) in (8, 9, 0x18, 0x19) and ((w_ >> 21) & 31) == 31 and (w_ & 0xffff) == 0:  # addi / addiu / daddi(u) r,ra,0
            ra_copies.add(_d2.GPR[(w_ >> 16) & 31])
    # the registers the function never writes: a jr through one returns to a caller that linked into it
    import regflow as _rf
    import r5900dis as _d4
    _written = set()
    for _a, w_, _m, _o in ins:
        _written |= _rf.rw(w_, _a)[1]
    link_regs = {_d4.GPR[r] for r in range(1, 32) if r not in _written and r != 31}
    items = []
    saved = None  # the constants before a branch-likely's delay slot (it runs only when the branch is taken)
    for a, w, mn, ops in ins:
        if a in targets:
            cx.reset()
        st, br = tr(a, w, mn, ops, cx)
        if saved is not None:
            cx.consts = saved
            saved = None
        if br is not None and br[0] == 'likely':
            saved = dict(cx.consts)
        items.append((a, w, mn, ops, st, br))

    def call(tgt):
        g = glue.get(tgt)
        return f'#error call 0x{tgt:08x}: no glue for the callee' if g is None else g

    i = 0
    emitted = set()
    while i < len(items):
        a, w, mn, ops, st, br = items[i]
        if a in targets and a not in emitted:
            emitted.add(a)
            out.append(f'L_{a:06x}:')
        if a in tpoints:
            out.append('    lib_time_passes_hyp();  // a time point: the EE waits on the IOP here (decision 15)')
        if br is None:
            if st:
                out.append(f'    {st}  // {mn} {ops}'.rstrip())
            i += 1
            continue
        kind, cond, tgt = br
        ds = items[i + 1] if i + 1 < len(items) else None
        dst = ds[4] if ds else ''
        dcomment = f'  // (delay) {ds[2]} {ds[3]}'.rstrip() if ds else ''
        ds_target = bool(ds and ds[0] in targets)
        if kind == 'jr' and cond == 'ra':
            if dst:
                out.append(f'    {dst}{dcomment}')
            for lk in sorted(inner_links):  # (ra set to the continuation of a jalr into the function's own code)
                out.append(f'    if (ra.w() == {lit(lk)}) goto L_{lk:06x};  // jr ra: back to the jalr at 0x{lk - 8:08x}')
            for lk in loops.get(a, []):
                if lk not in inner_links:
                    out.append(f'    if (ra.w() == {lit(lk)}) goto L_{lk:06x};  // jr ra: the loop over the subroutine called at 0x{lk - 8:08x}')
            out.append(f'    {ret_stmt()}  // jr ra')
        elif kind == 'jr' and (cond in ra_copies or cond in link_regs) and a not in jts:  # (a copy of ra: `move t9,ra` .. `jr t9`, or the link
            # register a hand-written caller's `jalr t7,..` set, which the function never writes: a return)
            if dst:
                out.append(f'    {dst}{dcomment}')
            out.append(f'    {ret_stmt()}  // jr {cond} (ra\'s copy)')
        elif kind == 'jr':
            tl = jts.get(a)
            if tl is None:  # no table: a tail call through a function pointer (lw v0,0x3c(a0); jr v0), by the dispatcher
                import r5900dis as _d6
                out.append(f'    {{  // jr {cond}: an indirect tail call')
                out.append(f'        const uint32_t target = {cond}.w();')
                if dst:
                    out.append(f'        {dst}{dcomment}')
                out.append('        ' + ' '.join(f'g_xr[{r}] = {_d6.GPR[r]};' for r in range(1, 32) if r != 28))
                out.append('        const TrRet r = dispatch_tr(target, ' + ', '.join('%s.lo' % x for x in IREGS) + ', '
                           + ', '.join('fr[%d]' % k for k in UFREGS) + ');')
                out.append('        ' + ' '.join(f'{_d6.GPR[r]} = g_xr[{r}];' for r in range(1, 32) if r not in (2, 28, 29)))
                out.append('        v0.lo = r.v0;' + (' v0.hi = g_xr[2].hi;' if '%x' % (a + 4) in wide_v0 else ''))
                out.append('        fr[0] = r.f0;')
                out.append('    }')
                out.append(f'    {ret_stmt()}')
            else:
                if dst:
                    out.append(f'    {dst}{dcomment}')
                out.append(f'    switch ({cond}.w()) {{  // jr {cond}')
                for tv in dict.fromkeys(tl):
                    out.append(f'    case 0x{tv:x}u: goto L_{tv:06x};')
                out.append(f'    default: jump_outside(0x{a:x}u, {cond}.w()); {ret_stmt()}  // (a target outside the table)')
                out.append('    }')
        elif kind == 'jalrx':  # jalr rd,rs: the whole register file handed over and taken back (the callee's are unknown here)
            import r5900dis as _d3
            link = _d3.GPR[tgt]
            allr = [r for r in range(1, 32) if r not in (28, 29)]
            out.append(f'    {{  // jalr {link},{cond}')
            out.append('        g_xr[29] = sp;')
            out.append(f'        const uint32_t target = {cond}.w();')
            if dst:
                out.append(f'        {dst}{dcomment}')
            out.append(f'        set32({link}, {lit(a + 8)});')
            if a in jts:  # (into the function's own code: its fragments, which come back to a+8)
                out.append('        switch (target) {')
                for tv in dict.fromkeys(jts[a]):
                    out.append(f'        case 0x{tv:x}u: goto L_{tv:06x};')
                out.append('        default: break;  // (elsewhere: through the dispatcher)')
                out.append('        }')
            out.append('        ' + ' '.join(f'g_xr[{r}] = {_d3.GPR[r]};' for r in allr))
            out.append('        const TrRet r = dispatch_tr(target, ' + ', '.join('%s.lo' % x for x in IREGS) + ', '
                       + ', '.join('fr[%d]' % k for k in UFREGS) + ');')
            out.append('        ' + ' '.join(f'{_d3.GPR[r]} = g_xr[{r}];' for r in allr + ([29] if sp_data else []) if r != 2))
            out.append('        v0.lo = r.v0;' + (' v0.hi = g_xr[2].hi;' if '%x' % (a + 4) in wide_v0 else ''))
            out.append('        fr[0] = r.f0;')
            out.append('    }')
        elif kind == 'jalr':  # the target read before the delay slot; the callee through the dispatcher (src/game/dispatch.h),
            # the register file handed over and taken back (a hand-written callee's registers: tools/codegen/regflow.py)
            import r5900dis as _d5
            out.append(f'    {{  // jalr {cond}')
            out.append(f'        const uint32_t target = {cond}.w();')
            if dst:
                out.append(f'        {dst}{dcomment}')
            out.append(f'        set32(ra, {lit(a + 8)});')
            out.append('        ' + ' '.join(f'g_xr[{r}] = {_d5.GPR[r]};' for r in range(1, 32) if r != 28))
            out.append('        const TrRet r = dispatch_tr(target, ' + ', '.join('%s.lo' % x for x in IREGS) + ', '
                       + ', '.join('fr[%d]' % k for k in UFREGS) + ');')
            out.append('        ' + ' '.join(f'{_d5.GPR[r]} = g_xr[{r}];' for r in range(1, 32) if r not in (2, 28) and (r != 29 or sp_data)))
            out.append('        v0.lo = r.v0;' + (' v0.hi = g_xr[2].hi;' if '%x' % (a + 4) in wide_v0 else ''))
            out.append('        fr[0] = r.f0;')
            out.append('    }')
        elif kind == 'bal':  # bltzal / bgezal: the condition (read before the delay slot), the slot, ra, the call when it holds
            out.append(f'    {{  // {mn} {ops}')
            out.append(f'        const bool c = {cond};')
            if dst:
                out.append(f'        {dst}{dcomment}')
            out.append(f'        set32(ra, {lit(a + 8)});')
            pre, post = site(a + 4)
            out.append(f'        if (c) {{ {pre}{call(tgt)}{post} }}  // call 0x{tgt:08x}')
            out.append('    }')
        elif kind == 'jal' and inner_jal and fn_lo <= tgt <= fn_hi:  # into its own code: its jr ra comes back to a+8
            if dst:
                out.append(f'    {dst}{dcomment}')
            out.append(f'    set32(ra, {lit(a + 8)});')
            out.append(f'    goto L_{tgt:06x};  // jal 0x{tgt:08x} (inside the function)')
        elif kind == 'jal':
            if dst:
                out.append(f'    {dst}{dcomment}')
            out.append(f'    set32(ra, {lit(a + 8)});')
            pre, post = site(a + 4)
            out.append(f'    {pre}{call(tgt)}{post}  // jal 0x{tgt:08x}')
        elif kind == 'j' and not (fn_lo <= tgt <= fn_hi):  # a tail call: the callee returns to this function's caller
            if dst:
                out.append(f'    {dst}{dcomment}')
            pre, post = site(a + 4)
            out.append(f'    {pre}{call(tgt)}{post}  // j 0x{tgt:08x} (a tail call)')
            out.append(f'    {ret_stmt()}')
        elif kind == 'j' or cond == 'true':
            if dst:
                out.append(f'    {dst}{dcomment}')
            out.append(f'    goto L_{tgt:06x};  // {mn} {ops}')
        elif cond == 'false':
            if dst and kind != 'likely':  # (a branch-likely never taken nullifies its delay slot)
                out.append(f'    {dst}{dcomment}')
        elif kind == 'likely':
            out.append(f'    if ({cond}) {{  // {mn} {ops}')
            if dst:
                out.append(f'        {dst}{dcomment}')
            out.append(f'        goto L_{tgt:06x};')
            out.append('    }')
        elif dst:
            out.append(f'    {{  // {mn} {ops}')
            out.append(f'        const bool c = {cond};')
            out.append(f'        {dst}{dcomment}')
            out.append(f'        if (c) goto L_{tgt:06x};')
            out.append('    }')
        else:
            out.append(f'    if ({cond}) goto L_{tgt:06x};  // {mn} {ops}')
        if ds_target:  # the delay slot is also a branch target: reached on its own from there
            nxt = ds[0] + 4
            out.append(f'    goto L_{nxt:06x};')
            out.append(f'L_{ds[0]:06x}:')
            emitted.add(ds[0])
            if dst:
                out.append(f'    {dst}  // {ds[2]} {ds[3]}'.rstrip())
            out.append(f'L_{nxt:06x}:')
            emitted.add(nxt)
            if nxt > fn_hi:
                out.append(f'#error {ds[0]:08x}: a branch target in the last delay slot')
        i += 2
    out.append('}')
    print('\n'.join(out))


if __name__ == '__main__':
    main()
