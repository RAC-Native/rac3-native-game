#!/usr/bin/env python3
# usage: gen_vu1l.py <out dir>
#
# The VU1 micro programs that had no port (M28a, docs/performance.md "M28a"), ported at build time. Host build tooling, outside
# tools/codegen/ (so not one of the generated code's inputs: its fingerprint, and with it the 34 level units, stay as they are),
# the way M25's tools/vu0local/gen_vu0l.py is: it reads the game image the setup unpacked from your disc
# (assets/dumps/rac3_main.bin, tools/codegen/image.py) and writes, into the build directory, never into the repository:
#   <out>/vu1l_<name>.cpp       the exact step function (tools/codegen/vu2cpp.py, instruction by instruction)
#   <out>/vu1l_<name>_fast.cpp  the fast form (tools/codegen/vu2cpp_fast.py: basic blocks, the flags only where read)
#   <out>/vu1l_programs.cpp     their table, vu1l_programs(), which src/game/vu/vu_programs.cpp registers with the VU1 backend
# The translators are tools/codegen's own, used as they are (imported, not changed), with gen_world_vu.py's settings for VU1
# (the 2048-instruction micro memory, the entries), so a set here is ported exactly as one of gen_world_vu.py's SETS would be.
# Each set is read from the core's MPG packets and checked against its hash (tools/codegen/vu_micro.py world()).
# Testing: RAC3_VU1L_MUTATE=latency|qready|kick (vu2cpp_fast.py's mutations), insn (an integer add's immediate) or efu (ESUM without
# its w lane) makes the fast form deliberately wrong, to show that the check (RAC3_VU1L_CHECK) catches it.
import os
import re
import struct
import sys

sys.dont_write_bytecode = True  # (nothing written into tools/codegen/)
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, '..', 'codegen'), os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]

# name, instructions (from micro 0), fnv1a64 of them (the hash the registration checks), the address of the set's first
# instruction in the core (its MPG code right before it), the starts seen (RAC3_VU_FALLBACK=1), what it is.
# The census (M28a: every story level, RAC3_VU_FALLBACK=1, the micro memory dumped at each start no port ran) found one program:
# micro images 9af450868eac942e and b4806dac8d192647 are both this set at 0x000..0x1d5 (they differ only in the words left
# after it by earlier sets), started at 0x000 only, on levels 2, 4, 5, 9, 12, 14, 17, 18, 19, 20, 22 and 29.
SETS = [
    ('core_116078', 0x1d6, 0x543aeb367bbe1acd, 0x00116078, [0x000],
     'the core\'s set at 0x116078 (two MPGs: 0x100 at 0x000, 0xd6 at 0x100; the DMA cnt tag at 0x116060)'),
]

# (M33) VU1's EFU (the P register: runtime/vu/vu_efu.h, the model the VU interpreter runs): tools/codegen/vu2cpp.py has no case for
# its ops (an #error); here they are translated as calls of vu_efu.h's functions, at the instruction's own issue index (ISS below:
# p.issued in the exact step function, iss + the instruction's place in its block in the fast form, so both forms count alike and
# the in-flight op survives a hand-over between them). MFP is also the lower op's destination (vu2cpp.lower_info), so an upper op
# in its bundle reads the register as it was and keeps the lanes MFP changed, as on the interpreter.
EFU_OPS = {0x70: 'ESADD', 0x71: 'ERSADD', 0x72: 'ELENG', 0x73: 'ERLENG', 0x74: 'EATANxy', 0x75: 'EATANxz', 0x76: 'ESUM', 0x78: 'ESQRT',
           0x79: 'ERSQRT', 0x7a: 'ERCPR', 0x7c: 'ESIN', 0x7d: 'EATAN', 0x7e: 'EEXP'}
MFP, WAITP = 0x64, 0x7b
ISS = '@EFU_NOW@'
# testing (RAC3_VU1L_MUTATE=efu): the fast form's ESUM leaves w out, to show the check (RAC3_VU1L_CHECK) catches a wrong EFU


def efu_lower(l, mutate):
    """the C++ of an EFU / MFP / WAITP lower op, or None"""
    if not (l & 0x80000000 and (l & 0x3c) == 0x3c):
        return None
    op2 = (l & 3) | ((l >> 4) & 0x7c)
    ft, fs, fsf = (l >> 16) & 31, (l >> 11) & 31, (l >> 21) & 3
    if op2 in EFU_OPS:
        src = f's.vf[{fs}]'
        if mutate:
            src = f'[&] {{ VUVector v = s.vf[{fs}]; v.u[3] = 0; return v; }}()'
        return [f'efu::issue(s, p, {ISS}, 0x{op2:x}, {src}, {fsf});  // {EFU_OPS[op2]}']
    if op2 == MFP:
        lanes = [x for x in range(4) if (l >> (24 - x)) & 1]
        c = [f'{{ const uint32_t pv = efu::mfp(s, p, {ISS});']
        c += [f'  s.vf[{ft}].u[{x}] = pv;' for x in lanes] if ft else ['  (void)pv;']
        return c + ['}  // MFP']
    if op2 == WAITP:
        return [f'efu::waitp(s, p, {ISS});  // WAITP']
    return None


def patch(vu2cpp, vu2cpp_fast):
    """vu2cpp.lower / lower_info with the EFU's ops (both forms call them), vu2cpp_fast.conv with the issue index"""
    base_lower, base_info, base_conv = vu2cpp.lower, vu2cpp.lower_info, vu2cpp_fast.conv
    state = {'mutate': False}

    def lower(pc, l, pre):
        c = efu_lower(l, state['mutate'] and ((l & 3) | ((l >> 4) & 0x7c)) == 0x76)
        if c is not None:
            return c, None, False
        return base_lower(pc, l, pre)

    def lower_info(l):
        if l & 0x80000000 and (l & 0x3c) == 0x3c and ((l & 3) | ((l >> 4) & 0x7c)) == MFP:
            ft = (l >> 16) & 31
            return MFP, (ft if ft else None)
        return base_info(l)

    def conv(line, B):
        return base_conv(line, B).replace(ISS, f'iss + {B.j}')
    vu2cpp.lower, vu2cpp.lower_info, vu2cpp_fast.conv = lower, lower_info, conv
    return state


HEAD = '''// Generated at build time by tools/vu1local/gen_vu1l.py from your game image: do not edit, not kept in the repository.
// Ported VU1 micro code ({form}): {what}; {n} instructions, MPG'd from the core's data at {src:#010x} into micro memory
// 0x000..{last:#05x}.
#include <game/vu/vu_programs.h>

#include <runtime/vu/vu_efu.h>
#include <runtime/vu/vu_bubble.h>
#include <runtime/vu/vu_native.h>
{inc}
namespace rac3 {{

bool vu1l_{name}_step(VUState& s, VuPipe& p);
bool vu1l_{name}_fast(VUState& s, VuPipe& p);

// orig: {src:#010x} (micro 0x000..{last:#05x})
'''


def write(path, text):
    """The file written when its text differs; its time set to now either way (make's rule then sees it newer than its inputs and
    does not run the tool again at every build)."""
    if os.path.exists(path) and open(path).read() == text:
        os.utime(path, None)
        return
    with open(path, 'w') as f:
        f.write(text)


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: gen_vu1l.py <out dir>')
    out = sys.argv[1]
    import image
    import vu2cpp
    import vu2cpp_fast
    import vu_micro
    vu2cpp.TGT_MASK = 0x7ff  # (VU1's 2048-instruction micro memory: branch / JR targets wrap; as gen_world_vu.py)
    mutate = patch(vu2cpp, vu2cpp_fast)
    img = image.image('main')
    os.makedirs(out, exist_ok=True)
    table = []
    for name, n, h, src, entries, what in SETS:
        mem = vu_micro.world(img, src - 4, n, h)[:n * 8]
        mem += b'\0' * (16384 - len(mem))
        last = n - 1
        fmt = dict(name=name, n=n, last=last, src=src, what=what)
        exact = HEAD.format(form='tools/codegen/vu2cpp.py, each step one instruction exactly as the VU interpreter', inc='', **fmt)
        exact += vu2cpp.gen(mem, 0, last, 'vu1l_%s_step' % name).replace(ISS, 'p.issued') + '\n\n}  // namespace rac3\n'
        fast = HEAD.format(form='tools/codegen/vu2cpp_fast.py, the fast form of vu1l_%s.cpp' % name, inc='#include <runtime/vu/vu_native_fast.h>\n', **fmt)
        mutate['mutate'] = os.environ.get('RAC3_VU1L_MUTATE') == 'efu'
        fast += vu2cpp_fast.gen_fast(mem, 0, last, 'vu1l_%s_fast' % name, [e for e in entries if e < n], 'vu1l_%s_step' % name, False, 2048,
                                     False, os.environ.get('RAC3_VU1L_MUTATE') if os.environ.get('RAC3_VU1L_MUTATE') != 'efu' else None) + '\n\n}  // namespace rac3\n'
        mutate['mutate'] = False
        if os.environ.get('RAC3_VU1L_MUTATE') == 'insn':  # (testing: the first integer add's immediate one more)
            fast = re.sub(r'(s\.vi\[\d+\] = static_cast<int16_t>\(s\.vi\[\d+\] \+ )(\d+)\);', lambda m: m.group(1) + str(int(m.group(2)) + 1) + ');', fast, count=1)
        for form, text in (('exact', exact), ('fast', fast)):
            if ISS in text:
                sys.exit('gen_vu1l.py: %s (%s form): an EFU issue index left unset' % (name, form))
            if '#error' in text:
                sys.exit('gen_vu1l.py: %s (%s form): an instruction the translators do not know: %s' % (name, form, text[text.index('#error'):].split('\n')[0]))
        write(os.path.join(out, 'vu1l_%s.cpp' % name), exact)
        write(os.path.join(out, 'vu1l_%s_fast.cpp' % name), fast)
        table.append((name, n, h, mem[:n * 8]))
    t = ['// Generated at build time by tools/vu1local/gen_vu1l.py: do not edit, not kept in the repository.',
         '// The table of the VU1 programs ported at build time (registered by src/game/vu/vu_programs.cpp).',
         '#include <game/vu/vu_programs.h>', '', 'namespace rac3 {', '']
    for name, _, _, _ in table:
        t += ['bool vu1l_%s_step(VUState& s, VuPipe& p);' % name, 'bool vu1l_%s_fast(VUState& s, VuPipe& p);' % name]
    t += ['', 'namespace {', 'const Vu1Program k_vu1l[] = {']
    for name, n, h, _ in table:
        t.append('    {"%s", 0x%03x, 0x%016xull, &vu1l_%s_step, &vu1l_%s_fast},' % (name, n, h, name, name))
    t += ['};', '']
    t.append('// the programs\' instructions (the self-check\'s micro memory, RAC3_VU1L_CHECK)')
    for k, (name, n, _, code) in enumerate(table):
        words = struct.unpack('<%dQ' % n, code)
        t.append('const uint64_t k_words_%d[%d] = {' % (k, n))
        t += ['    ' + ', '.join('0x%016xull' % w for w in words[i:i + 4]) + ',' for i in range(0, n, 4)]
        t.append('};')
    t.append('const uint64_t* const k_words[] = {%s};' % ', '.join('k_words_%d' % k for k in range(len(table))))
    t += ['}  // namespace', '',
          '// orig: (none) program k\'s instructions',
          'const uint64_t* vu1l_program_words(int k) { return k_words[k]; }', '',
          '// orig: (none) the table, its size in count',
          'const Vu1Program* vu1l_programs(int& count) {',
          '    count = static_cast<int>(sizeof k_vu1l / sizeof k_vu1l[0]);',
          '    return k_vu1l;', '}', '', '}  // namespace rac3', '']
    write(os.path.join(out, 'vu1l_programs.cpp'), '\n'.join(t))


if __name__ == '__main__':
    main()
