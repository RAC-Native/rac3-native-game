#!/usr/bin/env python3
# The hot VU0 routines of a level, copied from its generated unit, their VU0 macro ops on a copy of VU0's registers (M25, docs/performance.md
# "M25"; every level since M30b, "M30b"). Host build tooling, not a code generator of the game: it reads a generated level unit
# (assets/generated/src/game/level/levelN.cpp, made by tools/codegen from your disc) and writes, into the build directory, a
# copy of the functions reachable by direct calls from the roots, in a namespace of their own, whose VU0 macro ops run on a copy
# of VU0's registers (src/perf/vu0l_ops.h): each `cop2_k<W>(r)` (ee_regs.h: an out-of-line op on VU0's register file) becomes
# `vu0l::op<W>(vl_S, r)`, LQC2 / SQC2 `vu0l::lqc2` / `sqc2`, a call that may see or change VU0 (a micro program, VIF0, the
# dispatcher, the kernel) is wrapped by VU0L_OUT (the copy written back around it), the memory accesses are VU0L_ACCESSES's (a
# hardware register's with the copy written back around it). Nothing else changes: the statements are the generated ones, in order.
# The output is built into the game like the unit (never kept in the repository).
#
# The roots are named by level 1's addresses (the host's names, src/game/level_map.h). On level N the script finds each root's
# function in level N's own unit through the level's map (assets/generated/src/game/level/level_map_data.cpp, the copy starting at
# the root) and checks it against the unit's own hook call site (`dispatch_hook(<level 1's address>, &lvN_<address>_tr`) where the
# unit has one. A level's helpers its unit declares (`packet_ad_l4`: level 1's `packet_ad` relinked) are declared again, and wrapped
# where level 1's would be.
#
# gen_vu0l.py <level unit .cpp> <prefix, e.g. lv1> <out .cpp> <root hex,...> [<level map .cpp> <level>]
# gen_vu0l.py --index <out .cpp> <level>...      (the table of every level's copies: src/perf/vu0l.cpp reads it)
import os
import re
import sys


def write(out_path, out):
    open(out_path + '.tmp', 'w', encoding='utf-8').write('\n'.join(out))
    os.replace(out_path + '.tmp', out_path)


def index(out_path, levels):
    out = ['// Generated at build time by tools/vu0local/gen_vu0l.py --index: do not edit, not kept in the repository.',
           '// Every level\'s copies of its VU0 routines (src/perf/vu0l.h).', '#include <perf/vu0l.h>', '', 'namespace rac3 {', '']
    out += ['extern const vu0l::LevelCopies vu0l_copies_lv%s;' % n for n in levels]
    out += ['', 'namespace vu0l {', 'const LevelCopies* const kLevelCopies[] = {']
    out += ['    &vu0l_copies_lv%s,' % n for n in levels]
    out += ['};', 'const int kLevelCopyCount = %d;' % len(levels), '}  // namespace vu0l', '', '}  // namespace rac3', '']
    write(out_path, out)
    print('gen_vu0l.py: the index of %d levels -> %s' % (len(levels), out_path))


def map_copies(map_path, level):
    """{level 1's function start: level N's} from the level's table of copies"""
    txt = open(map_path, encoding='utf-8').read()
    m = re.search(r'static const Copy kCopies%d\[\] = \{(.*?)\n\};' % level, txt, re.S)
    if not m:
        sys.exit('gen_vu0l.py: level %d has no table of copies in %s' % (level, map_path))
    return {int(a, 16): int(b, 16) for a, b in re.findall(r'\{0x([0-9a-f]+)u, 0x([0-9a-f]+)u, 0x[0-9a-f]+u\}', m.group(1))}


# (M30b) The copied functions whose VU0 registers go on locals (src/perf/vu0r.h): the moby shadows' clipping 0x43c028 and its
# callee 0x43cf90, the drop shadows' leaves 0x4a1340 and 0x4a12a8 (level 1's addresses; the level's own functions through its
# map). Their statements as they are, their operations, LQC2 / SQC2 and memory accesses on the locals (vu0r::), the locals written
# back into the copy before each return and each call to another copy, and taken again after it; the function as copied runs
# instead when the copy is not live at its entry (a micro program running: the copy's operations then go to VU0 itself). (Measured:
# the large world-pass leaves, 0x4a2200 / 0x4adc98 / 0x4aea08, ran slower so: left as copied.)
ON_LOCALS = {'43c028', '43cf90', '4a1340', '4a12a8'}
OP_RX = re.compile(r'::rac3::vu0l::op<(0x[0-9a-f]+)u>\(vl_S, ')
VF_RX = re.compile(r'::rac3::vu0l::(?:lqc2\(vl_S, (\d+),|sqc2\(vl_S, [^;]*, (\d+)\);)')
CALL_RX = r'(const TrRet r = %s_[0-9a-f]+_tr\([^;]*\);)'


def promotable(prefix, b):
    txt = '\n'.join(b[1:])
    if 'VU0L_OUT' in txt:
        return False
    # (a call to another copy only in the form the generated code makes: the locals written back around it)
    return len(re.findall(r'\b%s_[0-9a-f]+_tr\(' % prefix, txt)) == len(re.findall(CALL_RX % prefix, txt))


def promote(prefix, f, b):
    txt = '\n'.join(b)
    mask = 1
    for w in OP_RX.findall(txt):
        w = int(w, 16)
        mask |= (1 << ((w >> 16) & 31)) | (1 << ((w >> 11) & 31)) | (1 << ((w >> 6) & 31))
    for a, c in VF_RX.findall(txt):
        mask |= 1 << int(a or c)
    hdr = b[0]
    params = re.search(r'\((.*)\)', hdr).group(1)
    args = ', '.join(p.split()[-1] for p in params.split(','))
    out = [hdr, '    if (vl_S.live) return %s_%s_tr_r(%s);' % (prefix, f, args)] + b[1:]
    out.append(hdr.replace('%s_%s_tr(' % (prefix, f), '%s_%s_tr_r(' % (prefix, f)))
    out.append('    ::rac3::vu0r::R<0x%xu> vl_R;  // (the VF registers it uses, ACC, Q, I: src/perf/vu0r.h)' % mask)
    out.append('    ::rac3::vu0r::get(vl_R, vl_S);')
    rx = [(OP_RX, r'::rac3::vu0r::op<\1u>(vl_R, vl_S, '),
          (re.compile(r'::rac3::vu0l::lqc2\(vl_S, '), '::rac3::vu0r::lqc2(vl_R, vl_S, '),
          (re.compile(r'::rac3::vu0l::sqc2\(vl_S, '), '::rac3::vu0r::sqc2(vl_R, vl_S, '),
          (re.compile(r'(?<![\w:])(lw_|lbu_|lhu_|ld_|sw_|sh_|sb_|sd_|lq)\('), r'::rac3::vu0r::\1(vl_R, vl_S, '),
          (re.compile(r'(?<![\w:])vl_sq\('), '::rac3::vu0r::sq(vl_R, vl_S, '),
          (re.compile(r'\breturn (TrRet\{[^;]*\});'), r'return (::rac3::vu0r::put(vl_R, vl_S), \1);'),
          (re.compile(CALL_RX % prefix), r'::rac3::vu0r::put(vl_R, vl_S); \1 ::rac3::vu0r::get(vl_R, vl_S);')]
    for ln in b[1:]:
        for r_, rep in rx:
            ln = r_.sub(rep, ln)
        if re.search(r'(?<!vl_R, )\bvl_S\b', ln) and not ln.lstrip().startswith('//'):
            sys.exit('gen_vu0l.py: %s_%s_tr on locals: the copy used directly: %s' % (prefix, f, ln.strip()))
        if re.search(r'\breturn\b', ln) and 'vu0r::put' not in ln:
            sys.exit('gen_vu0l.py: %s_%s_tr on locals: a return not handled: %s' % (prefix, f, ln.strip()))
        out.append(ln)
    return out


def main():
    if sys.argv[1] == '--index':
        return index(sys.argv[2], sys.argv[3:])
    src_path, prefix, out_path, roots = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4].split(',')
    level = int(sys.argv[6]) if len(sys.argv) > 6 else 1
    roots = [r.lower().replace('0x', '').lstrip('0') for r in roots]
    lines = open(src_path, encoding='utf-8').read().split('\n')
    hdr = re.compile(r'^static TrRet (%s_([0-9a-f]+)_tr)\(uint64_t a0_in' % prefix)
    hook_site = re.compile(r'\bdispatch_hook\(0x([0-9a-f]+)u, &%s_([0-9a-f]+)_tr\b' % prefix)
    # (a level's own helper, declared before its functions: `void packet_ad_l4(uint32_t reg, uint64_t data);  // orig: ...`)
    helper_decl = re.compile(r'^(?!static\b)[\w:<> ]+?\b(\w+_l%d)\(.*\);' % level)
    helper_def = re.compile(r'^(?!static\b)[\w:<> ]+?\b(\w+_l%d)\(.*\) \{$' % level)
    helper_body = {}
    funcs = {}
    includes, helpers = [], []
    sites = {}
    first_fn = None
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith('#include'):
            includes.append(ln)
        if level != 1 and first_fn is None and helper_decl.match(ln):
            helpers.append(ln)
        for a, f in hook_site.findall(ln):
            sites.setdefault(a.lstrip('0'), set()).add(f)
        md = helper_def.match(ln) if level != 1 else None
        if md:
            j = i + 1
            while lines[j] != '}':
                j += 1
            helper_body[md.group(1)] = lines[i + 1:j]
        m = hdr.match(ln)
        if m:
            if first_fn is None:
                first_fn = i
            j = i + 1
            while lines[j] != '}':
                j += 1
            funcs[m.group(2)] = lines[i:j + 1]
            i = j + 1
        else:
            i += 1
    # each root's function on this level (level 1: its own address)
    names = {}
    if level == 1:
        names = {r: r for r in roots}
    else:
        cp = map_copies(sys.argv[5], level)
        for r in roots:
            an = cp.get(int(r, 16))
            if an is None:
                print('gen_vu0l.py: level %d: %s not in the level\'s map, left out' % (level, r))
                continue
            n = '%x' % an
            if r in sites and sites[r] != {n}:
                sys.exit('gen_vu0l.py: level %d: %s is %s by the map but the unit\'s hook calls %s' % (level, r, n, sorted(sites[r])))
            if n not in funcs:
                print('gen_vu0l.py: level %d: %s (%s) not in the unit, left out' % (level, r, n))
                continue
            names[r] = n
    ref = re.compile(r'\b%s_([0-9a-f]+)_tr\b' % prefix)
    seen, stack = [], [names[r] for r in roots if r in names]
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
           '// The functions reachable from %s (level 1\'s %s), their VU0 macro ops inline (src/perf/vu0l_ops.h).' %
           (', '.join(names[r] for r in roots if r in names), ', '.join(r for r in roots if r in names))]
    out += includes
    out += ['#include <perf/vu0l.h>', '#include <perf/vu0l_ops.h>', '#include <perf/vu0r.h>', '', 'namespace rac3 {', '', 'using namespace eer;', '']
    if helpers:
        out += ['// the level\'s own helpers (its unit\'s declarations)'] + helpers + ['']
    out += ['namespace vu0l_%s {' % prefix, '',
            '// the copy of VU0\'s registers the functions below run on (the game\'s thread only)', 'static ::rac3::vu0l::LState vl_S;', '',
            'VU0L_ACCESSES', '']
    # The level's helpers the copies call: each wrapped as level 1's of the same name is (`vif0_send_l4` as `vif0_send`), and any
    # whose own body touches VU0, VIF0, the dispatcher or the kernel, or calls further, wrapped too (the copy written back around it)
    helper_names = {helper_decl.match(h).group(1) for h in helpers}
    hcall = re.compile(r'\b(\w+_l%d)\(' % level)
    called = set()
    if level != 1:
        for f in seen:
            for ln in funcs[f]:
                called |= {c for c in hcall.findall(ln) if c in helper_names}
    vu0_touch = re.compile(r'\b(cop2_\w*|lqc2_|sqc2_|vcallms_|vu0::\w+|vif0_\w+|dispatch_\w+|sys_\w+|ee_\w+|hw_\w+|\w+_l%d|lv%d_\w+_tr)\(' % (level, level))
    wrap = []
    for c in sorted(called):
        if c not in helper_body:
            sys.exit('gen_vu0l.py: level %d: the helper %s is called but not defined in the unit' % (level, c))
        t = [m for ln in helper_body[c] for m in vu0_touch.findall(ln) if not ln.lstrip().startswith('//')]
        t = [m for m in t if m not in ('ee_stack_ptr',)]  # (the caller's sp: reads nothing of VU0)
        if t:
            wrap.append(c)
    sfx = '' if level == 1 else '(?:_l%d)?' % level
    extra = ''.join('|' + re.escape(c) for c in wrap)
    rules = [(re.compile(r'\bcop2_k<(0x[0-9a-f]+u)>\('), r'::rac3::vu0l::op<\1>(vl_S, '),
             (re.compile(r'\blqc2_\('), '::rac3::vu0l::lqc2(vl_S, '),
             (re.compile(r'\bsqc2_\('), '::rac3::vu0l::sqc2(vl_S, '),
             (re.compile(r'(?<![\w:])sq\('), 'vl_sq('),  # (VU0L_ACCESSES's: sq's Q128 argument would find ee_regs.h's too)
             (re.compile(r'\b((?:vcallms_|vif0_send|dispatch_tr|dispatch_hook|dispatch_hook_call|sys_flush_cache)%s%s)\(' % (sfx, extra)), r'VU0L_OUT(\1)(')]
    left = re.compile(r'\b(cop2_k|cop2_|lqc2_|sqc2_|vcallms_|vu0::|lwc1|swc1|lb_|lh_|lwl_|lwr_|swl_|swr_|sdl|sdr|ldl|ldr)\b')
    nops = 0
    body = {}
    for f in seen:
        b = []
        for ln in funcs[f]:
            for rx, rep in rules:
                ln, n = rx.subn(rep, ln)
                nops += n
            m = left.search(re.sub(r'VU0L_OUT\(\w+\)', '', ln.replace('::rac3::vu0l::', '')))
            if m and not ln.lstrip().startswith('//'):
                sys.exit('gen_vu0l.py: %s_%s_tr: %s not handled: %s' % (prefix, f, m.group(1), ln.strip()))
            b.append(ln)
        body[f] = b
    l1_of = {v: k for k, v in names.items()} if level == 1 else {'%x' % an: '%x' % a1 for a1, an in map_copies(sys.argv[5], level).items()}
    promoted = [f for f in seen if l1_of.get(f, f if level == 1 else None) in ON_LOCALS]
    for f in promoted:
        if not promotable(prefix, body[f]):
            sys.exit('gen_vu0l.py: level %d: %s_%s_tr cannot go on locals (a call out of the copies)' % (level, prefix, f))
    for f in seen:
        decl = funcs[f][0].replace('uint64_t a0_in', 'uint64_t a0').rstrip(' {')
        decl = re.sub(r'(\w+)_in\b', r'\1', decl)
        out.append(decl + ';')
        if f in promoted:
            out.append(decl.replace('%s_%s_tr(' % (prefix, f), '%s_%s_tr_r(' % (prefix, f)) + ';')
    out.append('')
    for f in seen:
        if f in promoted:
            out += promote(prefix, f, body[f])
        else:
            out += body[f]
    out += ['', '}  // namespace vu0l_%s' % prefix, '']
    for r in roots:
        if r not in names:
            continue
        a = names[r]
        out.append('static TrRet vu0l_%s_entry_%s(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, '
                   'float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {' % (prefix, r))
        out.append('    vu0l_%s::vl_S.in();' % prefix)
        out.append('    const TrRet r = vu0l_%s::%s_%s_tr(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);' % (prefix, prefix, a))
        out.append('    vu0l_%s::vl_S.out();' % prefix)
        out.append('    return r;')
        out.append('}')
    # (raw: the copy itself, as a copy calling a hook point hands it on: src/perf/vu0l.cpp tells it from the unit's)
    out.append('static const vu0l::CopyRoot kRoots_%s[] = {' % prefix)
    for r in roots:
        if r in names:
            out.append('    {0x%sU, &vu0l_%s_entry_%s, &vu0l_%s::%s_%s_tr},' % (r, prefix, r, prefix, prefix, names[r]))
    out.append('};')
    out.append('extern const vu0l::LevelCopies vu0l_copies_%s;' % prefix)
    out.append('const vu0l::LevelCopies vu0l_copies_%s = {%d, %d, kRoots_%s};' % (prefix, level, len(names), prefix))
    out += ['', '}  // namespace rac3', '']
    write(out_path, out)
    print('gen_vu0l.py: level %d: %d roots, %d functions (%d on locals), %d rewrites, helpers called: %s (wrapped: %s) -> %s' %
          (level, len(names), len(seen), len(promoted), nops, ' '.join(sorted(called)) or '-', ' '.join(wrap) or '-', out_path))


main()
