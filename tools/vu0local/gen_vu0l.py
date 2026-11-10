#!/usr/bin/env python3
# The hot VU0 routines of a level, copied from its generated unit with their VU0 macro ops inlined (M25, docs/performance.md
# "The VU0 routines inlined"). Host build tooling, not a code generator of the game: it reads a generated level unit
# (assets/generated/src/game/level/levelN.cpp, made by tools/codegen from your disc) and writes, into the build directory, a
# copy of the functions reachable by direct calls from the roots, in a namespace of their own, whose VU0 macro ops run on a copy
# of VU0's registers (src/perf/vu0l_ops.h): each `cop2_k<W>(r)` (ee_regs.h: an out-of-line op on VU0's register file) becomes
# `vu0l::op<W>(vl_S, r)`, LQC2 / SQC2 `vu0l::lqc2` / `sqc2`, a call that may see or change VU0 (a micro program, VIF0, the
# dispatcher, the kernel) is wrapped by VU0L_OUT (the copy written back around it), the memory accesses are VU0L_ACCESSES's (a
# hardware register's with the copy written back around it). Nothing else changes: the statements are the generated ones, in order.
# The output is built into the game like the unit (never kept in the repository).
#
# gen_vu0l.py <level unit .cpp> <prefix, e.g. lv1> <out .cpp> <root hex,...>
import re
import sys


def main():
    src_path, prefix, out_path, roots = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4].split(',')
    lines = open(src_path, encoding='utf-8').read().split('\n')
    hdr = re.compile(r'^static TrRet (%s_([0-9a-f]+)_tr)\(uint64_t a0_in' % prefix)
    funcs = {}
    includes = []
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith('#include'):
            includes.append(ln)
        m = hdr.match(ln)
        if m:
            j = i + 1
            while lines[j] != '}':
                j += 1
            funcs[m.group(2)] = lines[i:j + 1]
            i = j + 1
        else:
            i += 1
    ref = re.compile(r'\b%s_([0-9a-f]+)_tr\b' % prefix)
    seen, stack = [], [r.lower().replace('0x', '').lstrip('0') for r in roots]
    while stack:
        f = stack.pop()
        if f in seen:
            continue
        if f not in funcs:
            sys.exit('gen_vu0l.py: %s_%s_tr not found in %s' % (prefix, f, src_path))
        seen.append(f)
        for ln in funcs[f][1:]:
            for c in ref.findall(ln):
                if c not in seen:
                    stack.append(c)
    seen.sort()
    out = ['// Generated at build time by tools/vu0local/gen_vu0l.py from %s: do not edit, not kept in the repository.' % src_path.split('/assets/')[-1],
           '// The functions reachable from %s, their VU0 macro ops inline (src/perf/vu0l_ops.h).' % ', '.join(roots)]
    out += includes
    out += ['#include <perf/vu0l_ops.h>', '', 'namespace rac3 {', '', 'using namespace eer;', '', 'namespace vu0l_%s {' % prefix, '',
            '// the copy of VU0\'s registers the functions below run on (the game\'s thread only)', 'static ::rac3::vu0l::LState vl_S;', '',
            'VU0L_ACCESSES', '']
    rules = [(re.compile(r'\bcop2_k<(0x[0-9a-f]+u)>\('), r'::rac3::vu0l::op<\1>(vl_S, '),
             (re.compile(r'\blqc2_\('), '::rac3::vu0l::lqc2(vl_S, '),
             (re.compile(r'\bsqc2_\('), '::rac3::vu0l::sqc2(vl_S, '),
             (re.compile(r'(?<![\w:])sq\('), 'vl_sq('),  # (VU0L_ACCESSES's: sq's Q128 argument would find ee_regs.h's too)
             (re.compile(r'\b(vcallms_|vif0_send|dispatch_tr|dispatch_hook|dispatch_hook_call|sys_flush_cache)\('), r'VU0L_OUT(\1)(')]
    left = re.compile(r'\b(cop2_k|cop2_|lqc2_|sqc2_|vcallms_|vu0::|lwc1|swc1|lb_|lh_|lwl_|lwr_|swl_|swr_|sdl|sdr|ldl|ldr)\b')
    for f in seen:
        decl = funcs[f][0].replace('uint64_t a0_in', 'uint64_t a0').rstrip(' {')
        decl = re.sub(r'(\w+)_in\b', r'\1', decl)
        out.append(decl + ';')
    out.append('')
    nops = 0
    for f in seen:
        for ln in funcs[f]:
            for rx, rep in rules:
                ln, n = rx.subn(rep, ln)
                nops += n
            m = left.search(re.sub(r'VU0L_OUT\(\w+\)', '', ln.replace('::rac3::vu0l::', '')))
            if m and not ln.lstrip().startswith('//'):
                sys.exit('gen_vu0l.py: %s_%s_tr: %s not handled: %s' % (prefix, f, m.group(1), ln.strip()))
            out.append(ln)
    out += ['', '}  // namespace vu0l_%s' % prefix, '']
    for r in roots:
        a = r.lower().replace('0x', '').lstrip('0')
        out.append('TrRet vu0l_%s_%s(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, '
                   'float f13, float f14, float f15, float f16, float f17, float f18, float f19) {' % (prefix, a))
        out.append('    vu0l_%s::vl_S.in();' % prefix)
        out.append('    const TrRet r = vu0l_%s::%s_%s_tr(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);' % (prefix, prefix, a))
        out.append('    vu0l_%s::vl_S.out();' % prefix)
        out.append('    return r;')
        out.append('}')
        out.append('// (the copy itself, as a copy calling the hook point hands it on: src/perf/vu0l.cpp tells it from the unit\'s)')
        out.append('TrFn vu0l_%s_raw_%s() { return &vu0l_%s::%s_%s_tr; }' % (prefix, a, prefix, prefix, a))
    out += ['', '}  // namespace rac3', '']
    open(out_path + '.tmp', 'w', encoding='utf-8').write('\n'.join(out))
    import os
    os.replace(out_path + '.tmp', out_path)
    print('gen_vu0l.py: %d functions, %d rewrites -> %s' % (len(seen), nops, out_path))


main()
