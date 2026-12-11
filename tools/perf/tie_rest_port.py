#!/usr/bin/env python3
"""Writes src/perf/world_tie_rest_hand.cpp: the tie pass's routines that are still generated (0x4b0990, 0x4b1d60, 0x4b2aa0,
0x4af5e0 and their callees), taken from level 1's generated unit as statements and made level-independent:
  - every constant that is a level address (0x1d5680 <= c < 0x02000000, other than the image's gp) read through the level map, LV();
  - a lui's dead upper half (a set32 of xxxx0000 whose register the next statement sets without reading it) left out;
  - the calls between them made directly; the computed calls (dispatch_tr) to one of them made directly when the target is it;
  - the level-1 address list and each routine's size (the level map's copy table) written for the per-level check.
Host tool (run by hand when the generated unit changes): tie_rest_port.py <level1.cpp> <level_map_data.cpp> <out.cpp>."""
import re, sys

ROOTS = ['4b0990', '4b1d60', '4b2aa0', '4af5e0']
GP = 0x1dc8b0
NOT_ADDR = {0x3f0000, 0x3ff000}  # (0x4b2aa0: a lui / ori pair building the mask 0x3ff000, not an address)

src_path, map_path, out_path = sys.argv[1:4]
src = open(src_path).read().split('\n')
idx = {}
for i, l in enumerate(src):
    m = re.match(r'static TrRet lv1_([0-9a-f]+)_tr\(uint64_t a0_in', l)
    if m:
        idx[m.group(1)] = i


def body(a):
    s = idx[a]
    e = s
    while src[e] != '}':
        e += 1
    return src[s:e + 1]


computed = set()
# the closure: direct calls, and the computed calls' targets (a set32 of a routine's start into a register)
seen, todo = [], list(ROOTS)
while todo:
    a = todo.pop(0)
    if a in seen:
        continue
    seen.append(a)
    b = '\n'.join(body(a))
    for c in re.findall(r'lv1_([0-9a-f]+)_tr\(', b):
        if c != a and c not in seen and c not in todo:
            todo.append(c)
    if 'dispatch_tr(' in b:
        for c in re.findall(r'set32\(a3, 0x([0-9a-f]+)u\);', b):
            if c in idx:
                computed.add(c)
                if c not in seen and c not in todo:
                    todo.append(c)

sizes = {}
for m in re.finditer(r'\{0x([0-9a-f]{8})u, 0x[0-9a-f]{8}u, 0x([0-9a-f]+)u\}', open(map_path).read()):
    a = '%x' % int(m.group(1), 16)
    if a in seen and a not in sizes:
        sizes[a] = int(m.group(2), 16)
for a in seen:  # (an entry inside another routine's copy: hashed with it, size 0 here)
    if a not in sizes and any(int(b, 16) < int(a, 16) < int(b, 16) + n for b, n in sizes.items()):
        sizes[a] = 0
missing = [a for a in seen if a not in sizes]
if missing:
    sys.exit('no size in the level map for ' + ' '.join(missing))

import os
entries = set(re.findall(r'inline \w+ (\w+)\(', open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'game', 'level_entries.h')).read()))
addrs = set()
INST_SITES = {
    '4b0990': [('lhu_', 'a2', '0x14', 'kInstSlot'),
               # (the class record, `t8`: every t8-based site of 0x4b0990 is one, tie_rest_trace.py)
               ('lw_', 't8', '0x0', 'kClassChunks0'), ('lw_', 't8', '0x4', 'kClassChunks1'), ('lw_', 't8', '0x8', 'kClassChunks2'),
               ('lbu_', 't8', '0xc', 'kClassCount0'), ('lbu_', 't8', '0xd', 'kClassCount1'), ('lbu_', 't8', '0xe', 'kClassCount2'),
               ('lw_', 't8', '0x1c', 'kClassData'),
               # (the scratchpad, `ra` = kSpr in these routines)
               ('lw_', 'ra', '0x3f80', 'kSprTies'), ('lw_', 'ra', '0x3f84', 'kSprColours'), ('lw_', 'ra', '0x3f88', 'kSprMatrices')],
    '4b1d60': [('lhu_', 'a2', '0x14', 'kInstSlot'),
               ('lw_', 'ra', '0x3f80', 'kSprTies'), ('lw_', 'ra', '0x3f84', 'kSprColours'), ('lw_', 'ra', '0x3f88', 'kSprMatrices')],
    '4b2aa0': [('sb_', 'a0', '0x1f', 'kInstUncached'), ('sh_', 'a0', '0x14', 'kInstSlot'), ('lhu_', 'a0', '0x16', 'kInstSize'),
               ('sh_', 'v1', '0x14', 'kInstSlot'), ('sb_', 'v1', '0x1f', 'kInstUncached')],
}
# the tie records' names (src/perf/tie_records.h): a level address that has one is written by it (T2)
recnames = {int(a, 16): n for n, a in re.findall(r'constexpr uint32_t (k\w+) = (0x[0-9a-f]{8})u;', open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'perf', 'tie_records.h')).read())}


def lvc(m):
    v = int(m.group(1), 16)
    if 0x1d5680 <= v < 0x02000000 and v != GP and v not in NOT_ADDR:
        # (an address inside one of these routines: from the outermost routine's start, which the map has - the map's lookup
        # does not find an address past a nested routine's copy, e.g. 0x4b13c8 after 0x4b1280's inside 0x4b0990's)
        outer = [int(b, 16) for b, n in sizes.items() if n and int(b, 16) < v < int(b, 16) + n]
        if outer:
            o = min(outer)
            addrs.add(o)
            return '(LV(0x%08xu) + 0x%xu)' % (o, v - o)
        addrs.add(v)
        if v in recnames:
            return 'LV(tie_rec::%s)' % recnames[v]
        return 'LV(0x%08xu)' % v
    return m.group(0)


out = []
for a in seen:
    b = body(a)
    lines = []
    for i, l in enumerate(b):
        if i == 0:
            l = 'TrRet tie_%s(uint64_t a0_in, uint64_t a1_in, uint64_t a2_in, uint64_t a3_in, uint64_t t0_in, uint64_t t1_in, uint64_t t2_in, uint64_t t3_in, float f0_in, float f12_in, float f13_in, float f14_in, float f15_in, float f16_in, float f17_in, float f18_in, float f19_in) {  // orig: 0x%08x' % (a, int(a, 16))
            lines.append(l)
            continue
        m = re.match(r'(\s*)set32\((\w+), 0x([0-9a-f]+)0000u\);\s*$', l)
        if m and i + 1 < len(b):
            r = m.group(2)
            n = b[i + 1].strip()
            if n.startswith('set32(%s, ' % r):
                dead = ('%s.' % r) not in n.split(',', 1)[1]
            elif n.startswith('%s = ' % r):
                dead = ('%s.' % r) not in n.split('=', 1)[1] and not re.search(r'\\b%s\\b' % r, n.split('=', 1)[1])
            else:
                dead = False
            if dead:
                continue  # (the lui's half: overwritten by the next statement)
        if m:  # (a lui's half kept: the upper half of the address its register's next use builds, LVHI)
            v = int(m.group(3) + '0000', 16)
            near = [int(x, 16) for n2 in b[i + 1:i + 4] for x in re.findall(r'0x([0-9a-f]+)u\b', n2)]
            hi = [x for x in near if 0x1d5680 <= x < 0x02000000 and ((x + 0x8000) & 0xffff0000) == v]
            if hi and v not in NOT_ADDR:
                addrs.add(hi[0])
                lines.append('%sset32(%s, LVHI(0x%08xu));' % (m.group(1), m.group(2), hi[0]))
                continue
        l = re.sub(r'lv1_([0-9a-f]+)_tr\(', lambda m: 'tie_%s(' % m.group(1) if m.group(1) in seen else m.group(0), l)
        l = re.sub(r'0x([0-9a-f]+)u\b', lvc, l)
        # (the host's routines the generated code calls by name: the level's through level_entries.h)
        l = re.sub(r'(?<![\w:])([a-z_0-9]+_[0-9a-f]{6})\(', lambda m: ('lve::' + m.group(1) + '(') if m.group(1) in entries else m.group(0), l)
        if 'dispatch_tr(target,' in l:
            ind = l[:len(l) - len(l.lstrip())]
            call = l.strip()
            alts = []
            for c in sorted(computed):
                alts.append('target == %s ? tie_%s(%s' % (lvc(re.match(r'0x([0-9a-f]+)u', '0x%su' % c)), c, call.split('dispatch_tr(target, ', 1)[1].rstrip(';')))
            l = ind + 'const TrRet r = ' + ' : '.join(alts) + ' : ' + call.split('= ', 1)[1].rstrip(';') + ';'
            l = l.replace('const TrRet r = const TrRet r = ', 'const TrRet r = ')
        lines.append(l)
    text = '\n'.join(lines)
    # (T2: the tie instance's fields by name, at the sites tie_rest_trace.py found on a tie instance - every run of each form below
    # in its routine is one; the forms that are not, such as `sb_(sp.w() + 0x1e`, are left alone)
    if a in ('4b0990', '4b1d60'):
        for off, name in (('3f80', 'kSprTies'), ('3f84', 'kSprColours'), ('3f88', 'kSprMatrices'), ('3000', 'kSprClassList'), ('1000', 'kSprList')):
            text = text.replace('0x7000%su' % off, '(tie_rec::kSpr + tie_rec::%s)' % name)
    for op, reg, off, name in INST_SITES.get(a, ()):
        text, k = re.subn(r'\b%s\(%s\.w\(\) \+ %s\b' % (op, reg, off), '%s(%s.w() + tie_rec::%s' % (op, reg, name), text)
        if k == 0:
            sys.exit('no %s(%s + %s) in %s' % (op, reg, off, a))
    out.append(text)

hdr = '''// The tie pass's routines that its hand port (world_tie_hand.cpp, M29b) still called as generated code, by hand (native tie
// records, stage T1: docs/perf.md "Plan: the native tie records"): 0x4b0990 (VU0's micro programs), 0x4b1d60, 0x4b2aa0, 0x4af5e0
// and what they call. Written by tools/perf/tie_rest_port.py from level 1's generated unit: the routines' statements as they are,
// every level address through the level map (LV()), so the same code runs on every level whose routines are level 1's
// (world_tie_rest_hand.h tie_rest_here). The next stages rewrite these statements over named records; until then they are the
// generated code's form. Host code: the level-1 addresses below are the level map's names.
#include <perf/world_tie_rest_hand.h>

#include <perf/tie_records.h>

#include <game/dispatch.h>
#include <game/level_entries.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <game/port_stubs.h>

namespace rac3::world_hand {

using namespace eer;

'''
decl = ''.join('TrRet tie_%s(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float, float, float, float, float, float, float, float);\n' % a for a in seen)
tab = 'const uint32_t kTieRestAddrs[] = {%s};\nconst int kTieRestAddrCount = %d;\n' % (', '.join('0x%08xu' % v for v in sorted(addrs)), len(addrs))
tab += 'const TieRestRoutine kTieRestRoutines[] = {%s};\nconst int kTieRestRoutineCount = %d;\n' % (
    ', '.join('{0x%08xu, 0x%xu, &tie_%s}' % (int(a, 16), sizes[a], a) for a in seen), len(seen))
open(out_path, 'w').write(hdr + decl + '\n' + tab + '\n' + '\n\n'.join(out) + '\n\n}  // namespace rac3::world_hand\n')
print('routines', len(seen), ' '.join(seen), 'lines', sum(len(body(a)) for a in seen), 'addresses', len(addrs))
