#!/usr/bin/env python3
"""Cross-game function matcher: R&C1's functions (above all those rac1-native-game has ported) mapped to their RAC3
counterparts, with a kind, a score, the evidence, and what changed (docs/reversing/xmatch.md).

RAC3 is R&C1's engine, updated: the same compiler, the same code layout, most functions edited a little (a field
moved, a call added, a constant changed). This tool pairs them so that rac1's hand-written ports can be carried over.

The two sides, each read from the player's own files (nothing from the discs is committed; the output is gitignored):
  R&C1  the boot ELF (SCUS_971.99: the core and the boot module, `front:`), Veldin's overlay (level 0: the reference
        build every rac1 port is written against) and, for the `Ln:` functions, level n's overlay, read from the ISO by
        rac1-native-game's tools/overlay_match (imported from there, with its masking of the relocated fields);
        function starts from rac1's port catalog (docs/catalog/*.md, the census of every function) and its `// orig:`
        annotations, plus the jal targets.
  RAC3  assets/dumps/rac3_level1.bin (the core and level 1's overlay: the counterpart of Veldin's overlay) and
        assets/dumps/rac3_main.bin (the core and the boot module, `boot:`), read by tools/codegen/image.py; function
        starts from Ghidra's inventories (scratch/function_inventory_{lvl01,main}.csv) plus the jal targets.

Inside each game, the copies are folded first: a boot module (or rac1 level n) function whose masked words are those
of exactly one level-1 (Veldin) function is that function (its calls are followed to it).

Matching, in rounds to a fixpoint (precision first: a pair needs a unique best with a margin):
  masked  the instruction words equal with the relocated fields masked (overlay_match.mask: jal / j targets, lui
          immediates, the offsets of loads / stores / addiu not on $sp), the masked body unique on both sides
          (`exact`: the words equal unmasked too)
  call    the callee (or the code pointer) at the same place of an aligned instruction in a matched pair (one alike
          enough: similarity >= 0.6), every vote agreeing, the two bodies alike (similarity >= 0.5, 0.4 with two
          votes; the short ones: the same tokens); also a matched pair's unmatched callees (or callers) paired
          among themselves, the best by a margin
  fuzzy   the token sequences (opcode and function field; registers and immediates abstracted) alike: candidates by
          shared rare 4-grams; the similarity is the mean of difflib's alignment ratio and the multiset ratio (RAC3's
          compiler schedules many functions differently), plus the call graph's support (matched callees that are
          the candidate's callees, matched callers that call it, matched neighbours in the link order); accepted
          when the best by a margin on both sides
  graph   a function rewritten too much for the tokens: the one that calls most of its matched callees'
          counterparts, the best both ways by a margin
  order   the link order (RAC3 keeps rac1's order of the functions inside a unit): the unmatched functions between
          two matched neighbours whose counterparts are close and in order, paired in order or by similarity; the
          unmatched neighbour of a matched pair
Every pair not masked-equal must keep at least a quarter of its matched callees among the candidate's callees, and a
last check drops (and bans) the pairs the callers' alignments or their own aligned calls contradict.

Checks reported (no ground truth beyond the spot checks): the aligned calls whose callees are both matched (do they
agree with the map), the pairs isolated in the link order, the pairs whose data references disagree with the data
map all the pairs vote for. Each pair gets a confidence from them: high / medium / low (functions.txt's header).

Output (assets/generated/xmatch/, gitignored):
  functions.txt  "fn <rac1> <rac3> <kind> <score> <confidence> <rac1 file>:<name> [flags] [rac3 copies]", then the
                 ported functions with no counterpart ("none ...")
  coverage.txt   the ported functions with a RAC3 counterpart, by subsystem and by rac1 source file; the struct
                 offsets that moved in the most pairs
  data.txt       rac1 data address -> RAC3 address (lui / lo pairs and $gp offsets on aligned instructions), the votes,
                 rac1's names for it; the dev menu's addresses first. data_front.txt: the boot modules'
  diffs/<file>.txt  per matched pair: the evidence, struct offsets that moved, calls added / removed / changed,
                 constants changed
  spotcheck.txt  the pairs known from the RAC3 docs, and whether the matcher found them

Usage (repo root):
  tools/xmatch/xmatch.py [--rac1 ../rac1-native-game] [--out assets/generated/xmatch] [--levels ported|none|1,2,...]
  (about two minutes and 1.2 GB; XMATCH_WHY=<rac1 hex addresses> prints the last check's numbers for those pairs)
"""
import argparse
import bisect
import collections
import csv
import difflib
import json
import math
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/codegen'))
import r5900dis  # noqa: E402

om = None  # rac1-native-game's tools/overlay_match/overlay_match.py (imported in main: its path is an argument)
fm = None  # and its front_match.py

GPR = r5900dis.GPR
SP, GP, RA = 29, 28, 31
RAC1_GP = 0x00166C00  # (overlay_match.GP_VALUE)
RAC3_GP = 0x001DC8B0  # (tools/codegen/image.py)
RAC1_BASE_END = 0x15EF00  # rac1's core (and its globals) below; the overlay's above
RAC3_CODE = {'core': (0x00116F80, 0x0013D420), 'lvl1': (0x002F7880, 0x0051DC78), 'boot': (0x00381180, 0x003F25B8)}
MIN_ALONE = 6
WHY = {int(x, 16) for x in os.environ.get('XMATCH_WHY', '').split(',') if x}  # rac1 addresses to explain (debug)  # a masked body shorter than this (in words) is not placed on its own uniqueness

# ---- instructions -------------------------------------------------------------------------------------------------

MEM = {0x1a, 0x1b, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b,
       0x2c, 0x2d, 0x2e, 0x31, 0x35, 0x36, 0x37, 0x39, 0x3d, 0x3e, 0x3f}  # (overlay_match.MEM)
ADDI = {0x08, 0x09, 0x18, 0x19}  # addi addiu daddi daddiu


def sx16(v):
    return (v & 0xFFFF) - ((v & 0x8000) << 1)


def token(w):
    """The instruction with its registers and immediates abstracted: the opcode and its function fields."""
    if w == 0:
        return 0
    op = w >> 26
    if op == 0:
        return 0x1000 | (w & 63)
    if op == 1:
        return 0x2000 | ((w >> 16) & 31)
    if op in (0x10, 0x11, 0x12):
        rs = (w >> 21) & 31
        sub = (w & 0x7FF) if rs >= 0x10 else 0
        return (op << 18) | (rs << 12) | sub
    if op == 0x1C:
        fn = w & 63
        return 0x3000 | (fn << 6) | (((w >> 6) & 31) if fn in (8, 9, 0x28, 0x29) else 0)
    return op << 24


def branch_target(w, pc):
    op = w >> 26
    if op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or op == 1 and ((w >> 16) & 31) in (0, 1, 2, 3, 0x10, 0x11, 0x12, 0x13) \
            or op in (0x11, 0x12) and ((w >> 21) & 31) == 8:
        return (pc + 4 + (sx16(w) << 2)) & 0xFFFFFFFF
    if op == 2:
        return ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
    return None


def unconditional(w):
    return w >> 26 == 2 or (w >> 26 == 4 and (w >> 16) & 0x3FF == 0)


def analyze(words, base, gp):
    """Per instruction: the address it builds or accesses (lui + lo, $gp + offset; None), the constant a register
    holding a lui / li value carries into an FPU register (mtc1: a float constant), and whether its offset is a
    structure field (base neither $sp, $gp nor a built address). The registers' state follows forward branches as
    overlay_match.data_pairs does (a state reaching a target from several paths keeps the registers they agree on)."""
    n = len(words)
    addr = [None] * n
    fconst = {}
    field = [False] * n
    hi, li = {}, {}  # register -> address built (lui...), register -> constant (lui / li / ori)
    pending = collections.defaultdict(list)
    branch_at, dead = None, False
    for k in range(n):
        if k in pending:
            states = pending.pop(k) + ([] if dead else [(hi, li)])
            mh, ml = {}, {}
            for sh, sl in states:
                for r, v in sh.items():
                    mh.setdefault(r, set()).add(v)
                for r, v in sl.items():
                    ml.setdefault(r, set()).add(v)
            hi = {r: next(iter(s)) for r, s in mh.items() if len(s) == 1 and all(r in st[0] for st in states)}
            li = {r: next(iter(s)) for r, s in ml.items() if len(s) == 1 and all(r in st[1] for st in states)}
        elif dead:
            hi, li = {}, {}
        dead = False
        w = words[k]
        op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
        t = branch_target(w, base + 4 * k)
        if t is not None:
            branch_at = (k + 1, (t - base) // 4, unconditional(w))
        delay = branch_at is not None and branch_at[0] == k
        wrote = om.gpr_written(w)
        if op == 0x0F:  # lui
            hi[rt] = li[rt] = (w & 0xFFFF) << 16
            wrote = None
        elif op == 0x0D and rs in li and rs == rt:  # ori: a constant's low half
            li[rt] = li[rs] | (w & 0xFFFF)
            hi.pop(rt, None)
            wrote = None
        elif op == 0x09 and rs == 0:  # li
            li[rt] = sx16(w) & 0xFFFFFFFF
            hi.pop(rt, None)
            wrote = None
        elif op == 0x0D and rs == 0:  # li (ori zero)
            li[rt] = w & 0xFFFF
            hi.pop(rt, None)
            wrote = None
        elif op == 0x11 and rs == 4 and rt in li:  # mtc1: a float constant
            fconst[k] = li[rt]
        elif op == 0 and (w & 0x3F) in (0x21, 0x25, 0x2D) and 0 in (rs, rt) and (rs or rt) in hi:  # move
            src, rd = rs or rt, (w >> 11) & 31
            hi[rd] = hi[src]
            li.pop(rd, None)
            wrote = None
        elif (op in MEM or op in ADDI) and rs != SP:
            a = None
            if rs == GP:
                a = (gp + sx16(w)) & 0xFFFFFFFF
            elif rs in hi:
                a = (hi[rs] + sx16(w)) & 0xFFFFFFFF
            else:
                field[k] = rs != 0
            addr[k] = a
            if op in ADDI:
                if a is not None:
                    hi[rt] = a
                    li.pop(rt, None)
                    wrote = None
        if wrote is not None:
            hi.pop(wrote, None)
            li.pop(wrote, None)
        if delay:
            _, tk, unc = branch_at
            if k < tk < n:
                pending[tk].append((dict(hi), dict(li)))
            dead = unc
            branch_at = None
    return addr, fconst, field


# ---- functions ----------------------------------------------------------------------------------------------------


class Fn:
    __slots__ = ('side', 'space', 'addr', 'words', 'masked', 'mkey', 'tokens', 'calls', 'ptrs', 'addrs', 'fconst',
                 'field', 'grams', 'name', 'file', 'ported', 'status', 'callers', 'callees', 'canon', 'copies')

    def __init__(self, side, space, addr, words):
        self.side, self.space, self.addr, self.words = side, space, addr, words
        self.masked = tuple(om.mask(w) for w in words)
        self.mkey = hash(self.masked)
        self.tokens = [token(w) for w in words]
        self.name, self.file, self.ported, self.status = '', '', False, ''
        self.calls, self.ptrs = [], []  # [(index, target key)]
        self.callers, self.callees = set(), set()
        self.canon, self.copies = None, []
        self.grams = None

    @property
    def key(self):
        return (self.side, self.space, self.addr)

    def label(self):
        return fmt_key(self.key)


def fmt_key(k):
    side, space, a = k
    if side == 1:
        return ('0x%08x' % a) if space in ('core', 'L0') else '%s:0x%08x' % (space, a)
    return ('0x%08x' % a) if space in ('core', 'lvl1') else '%s:0x%08x' % (space, a)


class Space:
    """One code range of one image: its words and how it resolves the addresses its code names."""

    def __init__(self, side, name, base, words, gp, resolve_spaces):
        self.side, self.name, self.base, self.words, self.gp = side, name, base, words, gp
        self.end = base + 4 * len(words)
        self.resolve_spaces = resolve_spaces  # names of the spaces its code can reach (itself and the core)
        self.starts = set()

    def has(self, a):
        return self.base <= a < self.end and a % 4 == 0

    def jal_targets(self):
        out = set()
        for i, w in enumerate(self.words):
            if w >> 26 == 3:
                out.add((((self.base + 4 * i + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)))
        return out


def build_functions(spaces, side):
    """Fn objects for every start of every space (a function runs to the next start)."""
    fns = {}
    for sp in spaces.values():
        st = sorted(a for a in sp.starts if sp.has(a))
        for a, e in zip(st, st[1:] + [sp.end]):
            i, j = (a - sp.base) // 4, (e - sp.base) // 4
            f = Fn(side, sp.name, a, sp.words[i:j])
            f.addrs, f.fconst, f.field = analyze(f.words, a, sp.gp)
            fns[f.key] = f
    for f in fns.values():
        sp = spaces[f.space]
        for k, w in enumerate(f.words):
            tgt = None
            if w >> 26 == 3:
                tgt = (((f.addr + 4 * k + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
            elif f.addrs[k] is not None and w >> 26 in ADDI:
                tgt = f.addrs[k]
            if tgt is None:
                continue
            for sn in sp.resolve_spaces:
                if spaces[sn].has(tgt):
                    key = (side, sn, tgt)
                    if key in fns:
                        (f.calls if w >> 26 == 3 else f.ptrs).append((k, key))
                    break
    return fns


def fold_copies(fns, primary, others):
    """A function of a secondary space whose masked words are those of exactly one function of the primary one is
    that function (canon); the calls are then followed to it."""
    by = collections.defaultdict(list)
    for f in fns.values():
        if f.space == primary:
            by[(f.mkey, len(f.words))].append(f)
    n = 0
    for f in fns.values():
        if f.space in others and len(f.words) >= 2:
            c = by.get((f.mkey, len(f.words)), [])
            if len(c) == 1 and c[0].masked == f.masked:
                f.canon = c[0].key
                c[0].copies.append(f.key)
                n += 1
    return n


def canon(fns, k):
    f = fns.get(k)
    return f.canon if f is not None and f.canon is not None else k


def link_graph(fns):
    for f in fns.values():
        f.calls = [(k, canon(fns, t)) for k, t in f.calls]
        f.ptrs = [(k, canon(fns, t)) for k, t in f.ptrs]
    for f in fns.values():
        if f.canon is not None:
            continue
        for _, t in f.calls:
            f.callees.add(t)
            if t in fns:
                fns[t].callers.add(f.key)


# ---- the inputs ---------------------------------------------------------------------------------------------------

CATALOG_ROW = re.compile(r'^\| ((?:L\d+:|front:)?0x[0-9a-fA-F]{8}) \| (?:`([^`]*)`)? *\| ([^|]*)\| ([^|]*)\| ([^|]*)\|(.*)$')


def rac1_space_of(tag, a):
    """An annotation's address space: `front:` the boot module, `Ln:` level n's overlay, plain: the core below
    0x15ef00 (the base executable), Veldin's overlay above (rac1 docs/architecture.md, the annotations)."""
    if tag == 'front:':
        return 'front'
    if tag and tag.startswith('L'):
        return 'L0' if tag == 'L0:' else tag[:-1]
    return 'core' if a < RAC1_BASE_END else 'L0'


def read_catalog(rac1):
    """{(space, addr): (name, status, file)} from rac1's port catalog (the census of every function)."""
    out = {}
    for p in sorted((rac1 / 'docs/catalog').glob('*.md')):
        if p.name.startswith('classes'):
            continue
        for line in p.read_text().splitlines():
            m = CATALOG_ROW.match(line)
            if not m:
                continue
            a = m.group(1)
            tag = a[:a.index('0x')] if not a.startswith('0x') else ''
            addr = int(a[len(tag):], 16)
            files = re.findall(r'\[`([^`]+)`\]', m.group(6))
            out[(rac1_space_of(tag, addr), addr)] = (m.group(2) or '', m.group(4).strip(), files[0] if files else '')
    return out


def read_ported(rac1):
    """{(space, addr): [files]} of rac1's `// orig:` annotations in src/game (a .cpp preferred to a header)."""
    res = subprocess.run(['grep', '-rnoE', r'// orig: (L[0-9]+:|front:)?0x[0-9a-fA-F]+.*', 'src/game'],
                         capture_output=True, text=True, cwd=rac1).stdout
    out = collections.defaultdict(set)
    notes = {}
    for line in res.splitlines():
        path, _, ann = line.split(':', 2)
        ann = ann.split('orig: ', 1)[1]
        tag = ann[:ann.index('0x')]
        m = re.match(r'0x([0-9a-fA-F]+)(.*)', ann[len(tag):])
        a = int(m.group(1), 16)
        key = (rac1_space_of(tag, a), a)
        out[key].add(path[len('src/game/'):])
        note = re.match(r'\s*(?:\u2014|-+|:)\s*([A-Za-z_][A-Za-z_0-9]*)', m.group(2))
        if note and key not in notes:
            notes[key] = note.group(1)
    res = {}
    for k, files in out.items():
        cpp = sorted(f for f in files if not f.endswith('.h'))
        res[k] = cpp or sorted(files)
    return res, notes


def read_rac1_names(rac1):
    """rac1's names for its data addresses: `constexpr uint32_t NAME = 0x...` and `OvConst<0x...> NAME` in its
    sources (the dev menu's among them)."""
    res = subprocess.run(['grep', '-rnoE',
                          r'(constexpr (uint32_t|u32) +[A-Za-z_0-9]+ *= *0x[0-9a-fA-F]{6,8}(, *[A-Za-z_0-9]+ *= *0x[0-9a-fA-F]{6,8})*'
                          r'|OvConst<0x[0-9a-fA-F]{6,8}u?> +[A-Za-z_0-9]+)', 'src'],
                         capture_output=True, text=True, cwd=rac1).stdout
    names = collections.defaultdict(set)
    for line in res.splitlines():
        path, _, txt = line.split(':', 2)
        stem = Path(path).stem
        for nm, a in re.findall(r'([A-Za-z_0-9]+) *= *0x([0-9a-fA-F]{6,8})', txt):
            names[int(a, 16)].add('%s@%s' % (nm, stem))
        for a, nm in re.findall(r'OvConst<0x([0-9a-fA-F]{6,8})u?> +([A-Za-z_0-9]+)', txt):
            names[int(a, 16)].add('%s@%s' % (nm, stem))
    return {a: ','.join(sorted(v)[:4]) for a, v in names.items() if 0x100000 <= a < 0x2000000}


def dev_menu_addresses(rac1):
    """The addresses rac1's dev menu reads (src/_devtools/dev_menu.cpp), with their line's comment or name."""
    p = rac1 / 'src/_devtools/dev_menu.cpp'
    out = {}
    if not p.exists():
        return out
    for line in p.read_text().splitlines():
        for a in re.findall(r'0x(00?1[0-9a-fA-F]{5})u?\b', line):
            v = int(a, 16)
            if v not in out:
                out[v] = re.sub(r'\s+', ' ', line.strip())[:90]
    return out


def scus_sections(elf):
    shoff = struct.unpack_from('<I', elf, 0x20)[0]
    shnum = struct.unpack_from('<H', elf, 0x30)[0]
    shstrndx = struct.unpack_from('<H', elf, 0x32)[0]
    secs = [struct.unpack_from('<IIIIII', elf, shoff + i * 40) for i in range(shnum)]
    stro = secs[shstrndx][4]
    out = {}
    for n, typ, _f, addr, off, size in secs:
        nm = elf[stro + n:elf.index(b'\0', stro + n)].decode()
        out[nm] = (addr, typ, elf[off:off + size] if typ == 1 else b'')
    return out


def words_of(b):
    n = len(b) // 4
    return list(struct.unpack('<%dI' % n, b[:4 * n]))


def load_rac1(rac1, iso, elf_path, levels, catalog, ported):
    elf = open(elf_path, 'rb').read()
    secs = scus_sections(elf)
    ct_addr, _, ct = secs['core.text']
    core_ov = om.Overlay([(secs['core.data'][0], 1, secs['core.data'][2]), (secs['core.rdata'][0], 1, secs['core.rdata'][2]),
                          (secs['core.lit'][0], 1, secs['core.lit'][2]), (0, 8, b''), (0, 8, b''), (0, 8, b''),
                          (ct_addr, 1, ct)], ct_addr)
    ovs = {'core': core_ov}
    with open(iso, 'rb') as f:
        ovs['L0'] = om.Overlay(*om.level_overlay(f, om.VELDIN))
        for n in levels:
            ovs['L%d' % n] = om.Overlay(*om.level_overlay(f, n))
    ovs['front'] = om.Overlay(fm.boot_module(elf), fm.boot_entry(elf))
    spaces = {nm: Space(1, nm, ov.code_base, ov.code, RAC1_GP, [nm, 'core'] if nm != 'core' else ['core'])
              for nm, ov in ovs.items()}
    for sp in spaces.values():
        for t in sp.jal_targets():
            for sn in sp.resolve_spaces:
                if spaces[sn].has(t):
                    spaces[sn].starts.add(t)
                    break
    for (space, a) in list(catalog) + list(ported):
        if space in spaces:
            spaces[space].starts.add(a)
    for nm, ov in ovs.items():
        if nm.startswith('L') and nm != 'L0':
            spaces[nm].starts |= set(ov.function_starts())
    spaces['core'].starts.add(ct_addr)
    spaces['L0'].starts.add(ovs['L0'].entry)
    spaces['front'].starts.add(ovs['front'].entry)
    return spaces


def load_rac3(inventories):
    import image as rimage
    lvl, main = rimage.image('level1'), rimage.image('main')

    def code(img, lo, hi):
        return words_of(img.data[lo - img.base:hi - img.base])
    spaces = {
        'core': Space(3, 'core', RAC3_CODE['core'][0], code(lvl, *RAC3_CODE['core']), RAC3_GP, ['core']),
        'lvl1': Space(3, 'lvl1', RAC3_CODE['lvl1'][0], code(lvl, *RAC3_CODE['lvl1']), RAC3_GP, ['lvl1', 'core']),
        'boot': Space(3, 'boot', RAC3_CODE['boot'][0], code(main, *RAC3_CODE['boot']), RAC3_GP, ['boot', 'core']),
    }
    names = {}
    for inv, spn in ((inventories / 'function_inventory_lvl01.csv', ('core', 'lvl1')),
                     (inventories / 'function_inventory_main.csv', ('boot',))):
        if not inv.exists():
            print('[xmatch] %s missing: RAC3 function starts from the jal targets only' % inv)
            continue
        for row in csv.DictReader(open(inv)):
            a = int(row['address'], 16)
            for sn in spn:
                if spaces[sn].has(a):
                    spaces[sn].starts.add(a)
                    if not row['name'].startswith(('FUN_', 'thunk_')):
                        names[(sn, a)] = row['name']
    for sp in spaces.values():
        for t in sp.jal_targets():
            for sn in sp.resolve_spaces:
                if spaces[sn].has(t):
                    spaces[sn].starts.add(t)
                    break
        sp.starts.add(sp.base)
    # the codegen units' names (tools/codegen/gen/mkall/*.json: "addr:name" entries)
    for p in (ROOT / 'tools/codegen/gen/mkall').glob('*.json'):
        try:
            d = json.load(open(p))
        except Exception:
            continue
        img = d.get('image', '')
        for e in d.get('entries', []):
            if ':' in e:
                a, nm = e.split(':', 1)
                a = int(a, 16)
                for sn in (('core', 'lvl1') if img.startswith('level') else ('core', 'boot')):
                    if spaces[sn].has(a):
                        names[(sn, a)] = nm
    return spaces, names


# ---- matching -----------------------------------------------------------------------------------------------------

def ngrams(toks, n=4):
    return {hash(tuple(toks[i:i + n])) for i in range(len(toks) - n + 1)}


class Matcher:
    def __init__(self, f1, f3):
        self.f1, self.f3 = f1, f3  # key -> Fn (all; the copies folded have canon set)
        self.c1 = [f for f in f1.values() if f.canon is None and f.status != 'not a function']
        self.c3 = [f for f in f3.values() if f.canon is None]
        self.M, self.R = {}, {}  # rac1 key -> rac3 key and back
        self.kind, self.score, self.evid = {}, {}, {}
        self._sim = {}
        self._align = {}
        self.banned = set()
        # the link order: each space's functions by address (the neighbours)
        self.order = {}
        for fs in (self.c1, self.c3):
            by = collections.defaultdict(list)
            for f in fs:
                by[(f.side, f.space)].append(f)
            for lst in by.values():
                lst.sort(key=lambda f: f.addr)
                for i, f in enumerate(lst):
                    self.order[f.key] = (lst[i - 1].key if i else None, lst[i + 1].key if i + 1 < len(lst) else None)

    def consistency(self):
        """Two checks of the whole map: (agree, disagree) of the aligned calls whose callees are both matched (a
        matched pair's callee at the same place should be its callee's counterpart), and the pairs in a run of the
        link order (the next matched function's counterpart is close after this one's) or isolated."""
        agree = dis = 0
        bad = collections.Counter()
        self.dis_exact = []
        for a, b in self.M.items():
            fa, fb = self.f1[a], self.f3[b]
            ca, cb = dict(fa.calls), dict(fb.calls)
            for i, j in self.align(a, b, plain=True):
                if i in ca and j in cb and ca[i] in self.M:
                    if self.M[ca[i]] == cb[j]:
                        agree += 1
                    elif cb[j] in self.R:
                        dis += 1
                        bad[a] += 1
                        if self.kind[a] in ('exact', 'masked') or self.score[a] >= 0.9:
                            self.dis_exact.append((ca[i], cb[j]))
        run = iso = 0
        isolated = set()
        for lst in self._spaces(1).values():
            m = [f.key for f in lst if f.key in self.M]
            for k, x in enumerate(m):
                ok = False
                for y in (m[k - 1] if k else None, m[k + 1] if k + 1 < len(m) else None):
                    if y is None:
                        continue
                    bx, by = self.M[x], self.M[y]
                    if bx[1] == by[1] and abs(self.pos3[bx] - self.pos3[by]) <= 12:
                        ok = True
                if ok:
                    run += 1
                else:
                    iso += 1
                    isolated.add(x)
        return agree, dis, bad, run, iso, isolated

    def accept(self, a, b, kind, score, evid):
        if (a, b) in self.banned:
            return False
        if kind not in ('exact', 'masked') and not self.plausible(a, b):
            return False
        self.M[a], self.R[b] = b, a
        self.kind[a], self.score[a], self.evid[a] = kind, score, evid
        return True

    def sim(self, a, b):
        k = (a, b)
        if k not in self._sim:
            ta, tb = self.f1[a].tokens, self.f3[b].tokens
            if self.f1[a].masked == self.f3[b].masked:
                self._sim[k] = 1.0
            else:
                # the mean of the alignment's ratio (the order of the instructions) and the multiset one (the
                # instructions alone: RAC3's compiler schedules many functions differently)
                sm = difflib.SequenceMatcher(None, ta, tb, autojunk=False)
                q = sm.quick_ratio() if sm.real_quick_ratio() > 0.3 else 0.0
                self._sim[k] = (sm.ratio() + q) / 2 if q > 0.3 else 0.0
        return self._sim[k]

    def plausible(self, a, b):
        """The gate of every pair not masked-equal: the matched callees of a mostly among b's callees (none of two
        or more, or under a quarter of four or more: refused)."""
        ce = {x for x in self.f1[a].callees if x in self.M}
        if len(ce) < 2:
            return True
        hits = sum(1 for x in ce if self.M[x] in self.f3[b].callees)
        return hits > 0 and (len(ce) < 4 or 4 * hits >= len(ce))

    def ctokens(self, f):
        """The tokens with each call to a matched function named by the pair (so that the alignment puts a call
        against the call of its counterpart, never against another matched one), the others left alike."""
        toks = list(f.tokens)
        for k, t in f.calls:
            m = self.M.get(t) if f.side == 1 else (t if t in self.R else None)
            if m is not None:
                toks[k] = hash(('J', m)) | 1 << 62
        return toks

    def align(self, a, b, plain=False):
        """The pairs of instruction indices (rac1, rac3) the alignment puts together (plain: on the tokens alone, the
        calls not told apart: the independent evidence the last check votes with)."""
        fa, fb = self.f1[a], self.f3[b]
        if fa.masked == fb.masked:
            return [(i, i) for i in range(len(fa.words))]
        if plain:
            ta, tb = fa.tokens, fb.tokens
            sig = None
        else:
            ta, tb = self.ctokens(fa), self.ctokens(fb)
            sig = (hash(tuple(ta)), hash(tuple(tb)))
        k = (a, b, plain)
        c = self._align.get(k)
        if c is None or c[0] != sig:
            sm = difflib.SequenceMatcher(None, ta, tb, autojunk=False)
            c = (sig, [(i + d, j + d) for i, j, n in sm.get_matching_blocks() for d in range(n)])
            self._align[k] = c
        return c[1]

    # -- masked ----------------------------------------------------------------------------------------------------
    def masked_round(self):
        g1, g3 = collections.defaultdict(list), collections.defaultdict(list)
        for f in self.c1:
            g1[f.masked].append(f)
        for f in self.c3:
            g3[f.masked].append(f)
        n = 0
        for m, l1 in g1.items():
            l3 = g3.get(m)
            if l3 and len(l1) == 1 and len(l3) == 1 and len(m) >= MIN_ALONE and any(m):
                a, b = l1[0], l3[0]
                kind = 'exact' if a.words == b.words else 'masked'
                n += bool(self.accept(a.key, b.key, kind, 1.0, 'unique masked body (%d words)' % len(m)))
        return n

    # -- the call graph's propagation ------------------------------------------------------------------------------
    def propagate(self):
        total = 0
        done = set()
        while True:
            votes = collections.defaultdict(collections.Counter)
            back = collections.defaultdict(set)
            for a, b in list(self.M.items()):
                if self.score[a] < 0.6:  # (a rewritten function: its alignment puts calls against the wrong ones)
                    continue
                fa, fb = self.f1[a], self.f3[b]
                ia = dict(fa.calls + fa.ptrs)
                ib = dict(fb.calls + fb.ptrs)
                for i, j in self.align(a, b):
                    if i in ia and j in ib:
                        x, y = ia[i], ib[j]
                        votes[x][y] += 1
                        back[y].add(x)
            new = 0
            for x, c in votes.items():
                if x in self.M or x not in self.f1 or len(c) != 1:
                    continue
                y, nv = next(iter(c.items()))
                if y in self.R or y not in self.f3 or len(back[y]) != 1 or (x, y) in done:
                    continue
                fx, fy = self.f1[x], self.f3[y]
                if fx.canon is not None or fy.canon is not None or fx.status == 'not a function':
                    continue
                done.add((x, y))
                s = self.sim(x, y)
                short = min(len(fx.words), len(fy.words)) < MIN_ALONE + 2
                if fx.masked == fy.masked or (not short and s >= (0.4 if nv > 1 else 0.5)) or (short and fx.tokens == fy.tokens):
                    new += bool(self.accept(x, y, 'call', s, 'called / pointed to at the same place by %d matched pair(s)' % nv))
            total += new
            if not new:
                return total

    # -- fuzzy ------------------------------------------------------------------------------------------------------
    def build_index(self):
        for f in self.c1 + self.c3:
            f.grams = ngrams(f.tokens)
        self.df = collections.Counter()
        for f in self.c3:
            self.df.update(f.grams)
        self.post = collections.defaultdict(list)
        for f in self.c3:
            for g in f.grams:
                if self.df[g] <= 40:
                    self.post[g].append(f.key)
        self.cands = {}

    def candidates(self, f):
        if f.key in self.cands:
            return self.cands[f.key]
        cnt = collections.Counter()
        for g in f.grams:
            p = self.post.get(g)
            if p:
                cnt.update(p)
        n = len(f.words)
        res = []
        for k, _c in cnt.most_common(40):
            g = self.f3[k]
            if not (0.4 <= len(g.words) / n <= 2.5):
                continue
            dice = 2 * len(f.grams & g.grams) / (len(f.grams) + len(g.grams))
            res.append((dice, k))
        res.sort(reverse=True)
        self.cands[f.key] = [k for d, k in res[:8] if d >= 0.2]
        return self.cands[f.key]

    def support(self, a, b):
        """(agree, disagree, the evidence) of the call graph and the link order for the pair a -> b."""
        fa, fb = self.f1[a], self.f3[b]
        agree, dis, ev = 0, 0, []
        ce = [x for x in fa.callees if x in self.M]
        ca = sum(1 for x in ce if self.M[x] in fb.callees)
        cr = [x for x in fa.callers if x in self.M]
        cra = sum(1 for x in cr if self.M[x] in fb.callers)
        agree += ca + cra
        dis += (len(ce) - ca) + (len(cr) - cra)
        if ce:
            ev.append('callees %d/%d' % (ca, len(ce)))
        if cr:
            ev.append('callers %d/%d' % (cra, len(cr)))
        pa, na = self.order.get(a, (None, None))
        pb, nb = self.order.get(b, (None, None))
        adj = (pa is not None and self.M.get(pa) == pb) + (na is not None and self.M.get(na) == nb)
        if adj:
            ev.append('neighbours %d/2' % adj)
        agree += adj
        return agree, dis, ev

    def fuzzy_round(self):
        scored = collections.defaultdict(list)  # a -> [(combined, sim, b)]
        by_b = collections.defaultdict(list)
        for f in self.c1:
            if f.key in self.M or len(f.words) < MIN_ALONE:
                continue
            for b in self.candidates(f):
                if b in self.R:
                    continue
                s = self.sim(f.key, b)
                if s < 0.45:
                    continue
                ag, dis, _ = self.support(f.key, b)
                comb = s + 0.05 * min(ag, 6) - 0.03 * min(dis, 6)
                scored[f.key].append((comb, s, b))
                by_b[b].append((comb, f.key))
        new = []
        for a, lst in scored.items():
            lst.sort(reverse=True)
            comb, s, b = lst[0]
            second_a = lst[1][0] if len(lst) > 1 else 0.0
            others_b = [c for c, x in by_b[b] if x != a]
            second_b = max(others_b) if others_b else 0.0
            margin = comb - max(second_a, second_b)
            ag, dis, ev = self.support(a, b)
            ok = (s >= 0.85 and margin >= 0.05) or \
                 (s >= 0.70 and margin >= 0.08 and ag >= 1 and dis <= ag) or \
                 (s >= 0.55 and margin >= 0.12 and ag >= 2 and 2 * dis <= ag) or \
                 (s >= 0.45 and margin >= 0.15 and ag >= 4 and dis == 0)
            if ok:
                new.append((comb, a, b, s, margin, ev))
        new.sort(reverse=True)
        n = 0
        for comb, a, b, s, margin, ev in new:
            if a in self.M or b in self.R:
                continue
            n += bool(self.accept(a, b, 'fuzzy', s, 'similarity %.2f, margin %.2f%s' % (s, margin, (', ' + ', '.join(ev)) if ev else '')))
        return n

    def matchable(self, f):
        return f.canon is None and f.status != 'not a function' and f.key not in (self.M if f.side == 1 else self.R)

    def graph_round(self):
        """A function rewritten too much for the tokens, whose matched callees are a candidate's callees: candidates
        are the callers of its callees' counterparts, scored by how many of its matched callees they call."""
        props = []
        for f in self.c1:
            if f.key in self.M:
                continue
            ce = [x for x in f.callees if x in self.M]
            if len(ce) < 4:
                continue
            votes = collections.Counter()
            for x in ce:
                for y in self.f3[self.M[x]].callers:
                    if y not in self.R and self.f3[y].canon is None:
                        votes[y] += 1
            if not votes:
                continue
            top = votes.most_common(2)
            b, v = top[0]
            second = top[1][1] if len(top) > 1 else 0
            # and the other way: of the rac1 functions calling the counterparts of b's matched callees, f the best
            rv = collections.Counter()
            for y in self.f3[b].callees:
                if y in self.R:
                    for x in self.f1[self.R[y]].callers:
                        if x not in self.M:
                            rv[x] += 1
            rtop = rv.most_common(2)
            if not rtop or rtop[0][0] != f.key or (len(rtop) > 1 and rtop[0][1] - rtop[1][1] < 2):
                continue
            if v >= 4 and v >= 0.6 * len(ce) and v - second >= 2 and 0.33 <= len(self.f3[b].words) / len(f.words) <= 3:
                s = self.sim(f.key, b) if len(f.words) * len(self.f3[b].words) < 4e6 else 0.0
                if s >= 0.25:
                    props.append((v, f.key, b, s, len(ce), second))
        return self._accept_unique(props, lambda v, a, b, s, n, sec: (
            'graph', s, 'calls %d of its %d matched callees\' counterparts (next best %d), similarity %.2f' % (v, n, sec, s)))

    def _accept_unique(self, props, mk):
        props.sort(reverse=True)
        cnt_b = collections.Counter(p[2] for p in props)
        n = 0
        for p in props:
            a, b = p[1], p[2]
            if a in self.M or b in self.R or cnt_b[b] > 1:
                continue
            kind, s, ev = mk(*p)
            n += bool(self.accept(a, b, kind, s, ev))
        return n

    def _assign(self, xs, ys, origin, kind, single=0.35, multi=0.5, margin=0.1):
        """Pairs between two small sets of unmatched functions (a matched pair's unmatched callees, a gap of the link
        order): the best by a margin both ways."""
        xs = [x for x in xs if x in self.f1 and self.matchable(self.f1[x]) and len(self.f1[x].words) >= 4]
        ys = [y for y in ys if y in self.f3 and self.matchable(self.f3[y]) and len(self.f3[y].words) >= 4]
        if not xs or not ys or len(xs) * len(ys) > 400:
            return []
        out = []
        if len(xs) == 1 and len(ys) == 1:
            x, y = xs[0], ys[0]
            r = len(self.f1[x].words) / len(self.f3[y].words)
            if 0.4 <= r <= 2.5:
                s = self.sim(x, y)
                if s >= single:
                    out.append((s, x, y, kind, 'the only unmatched one on both sides of %s, similarity %.2f' % (origin, s)))
            return out
        S = {}
        for x in xs:
            for y in ys:
                r = len(self.f1[x].words) / len(self.f3[y].words)
                S[(x, y)] = self.sim(x, y) if 0.4 <= r <= 2.5 else 0.0
        for x in xs:
            row = sorted(((S[(x, y)], y) for y in ys), reverse=True)
            s, y = row[0]
            s2 = row[1][0] if len(row) > 1 else 0.0
            col = sorted((S[(xx, y)] for xx in xs if xx != x), reverse=True)
            c2 = col[0] if col else 0.0
            short = min(len(self.f1[x].words), len(self.f3[y].words)) < 10
            if s >= (max(multi, 0.8) if short else multi) and s - max(s2, c2) >= margin:
                out.append((s, x, y, kind, 'best of %d x %d unmatched around %s, similarity %.2f, margin %.2f'
                            % (len(xs), len(ys), origin, s, s - max(s2, c2))))
        return out

    def family_round(self):
        """A matched pair's unmatched callees (and callers) paired among themselves."""
        props = []
        for a, b in list(self.M.items()):
            fa, fb = self.f1[a], self.f3[b]
            props += self._assign(fa.callees, fb.callees, 'the callees of %s' % fmt_key(a), 'call')
            props += self._assign(fa.callers, fb.callers, 'the callers of %s' % fmt_key(a), 'call')
        return self._accept_props(props)

    def _accept_props(self, props):
        props.sort(reverse=True)
        claims = collections.Counter(p[2] for p in props)
        claims_a = collections.defaultdict(set)
        for p in props:
            claims_a[p[1]].add(p[2])
        n = 0
        for s, x, y, kind, ev in props:
            if x in self.M or y in self.R or len(claims_a[x]) > 1 or len({p[1] for p in props if p[2] == y}) > 1:
                continue
            n += bool(self.accept(x, y, kind, s, ev))
        return n

    def gap_round(self):
        """The link order (RAC3 keeps rac1's order of the functions within a unit): between two consecutive matched
        functions whose counterparts are close and in the same order, the unmatched functions of both gaps paired:
        in order when the two gaps hold as many (a gap of one each: similarity >= 0.25), else the best by a margin;
        and next to a matched pair, the two unmatched neighbours on the same side (similarity >= 0.45)."""
        props = []
        for key, lst in self._spaces(1).items():
            matched = [i for i, f in enumerate(lst) if f.key in self.M]
            for i, j in zip(matched, matched[1:]):
                b1, b2 = self.M[lst[i].key], self.M[lst[j].key]
                if b1[1] != b2[1]:
                    continue
                l3 = self.lists3[b1[1]]
                p1, p2 = self.pos3[b1], self.pos3[b2]
                if j - i >= 2 and p2 - p1 >= 2 and p2 - p1 <= j - i + 12:
                    xs = [f.key for f in lst[i + 1:j]]
                    ys = [f.key for f in l3[p1 + 1:p2]]
                    origin = 'the link order between %s and %s' % (fmt_key(lst[i].key), fmt_key(lst[j].key))
                    if len(xs) == len(ys) <= 4 and all(self.matchable(self.f3[y]) for y in ys):
                        for x, y in zip(xs, ys):
                            p = self._order_pair(x, y, 0.25 if len(xs) == 1 else 0.3, origin)
                            if p:
                                props.append(p)
                    else:
                        props += self._assign(xs, ys, origin, 'order', single=0.3, multi=0.45, margin=0.08)
            # the neighbours of a matched pair
            for i in matched:
                b = self.M[lst[i].key]
                l3, p = self.lists3[b[1]], self.pos3[b]
                for d in (-1, 1):
                    if 0 <= i + d < len(lst) and 0 <= p + d < len(l3):
                        x, y = lst[i + d].key, l3[p + d].key
                        if x not in self.M:
                            q = self._order_pair(x, y, 0.45, 'the %s of %s' % ('next' if d > 0 else 'previous',
                                                                                 fmt_key(lst[i].key)))
                            if q:
                                props.append(q)
        return self._accept_props(props)

    def _order_pair(self, x, y, floor, origin):
        fx, fy = self.f1[x], self.f3[y]
        if not (self.matchable(fx) and self.matchable(fy)):
            return None
        nx, ny = len(fx.words), len(fy.words)
        if min(nx, ny) < 8:
            if fx.tokens == fy.tokens:
                return (1.0 if fx.masked == fy.masked else 0.99, x, y, 'order', 'same tokens, in %s' % origin)
            return None
        if not (0.33 <= nx / ny <= 3):
            return None
        s = self.sim(x, y)
        if s >= floor:
            return (s, x, y, 'order', 'in %s, similarity %.2f' % (origin, s))
        return None

    def _spaces(self, side):
        by = collections.defaultdict(list)
        for f in (self.c1 if side == 1 else self.c3):
            by[f.space].append(f)
        for lst in by.values():
            lst.sort(key=lambda f: f.addr)
        return by

    def run(self, log):
        self.lists3 = self._spaces(3)
        self.pos3 = {f.key: i for lst in self.lists3.values() for i, f in enumerate(lst)}
        t = time.time()
        n = self.masked_round()
        log('masked (unique): %d pairs' % n)
        n = self.propagate()
        log('call graph: %d pairs' % n)
        self.build_index()
        for rnd in range(4):
            for it in range(20):
                n = self.fuzzy_round()
                m = self.propagate()
                g = self.graph_round()
                c = self.family_round()
                o = self.gap_round()
                m += self.propagate()
                log('round %d.%d: fuzzy %d, call graph %d, callees voting %d, callee / caller sets %d, link order %d (%.0fs)'
                    % (rnd + 1, it + 1, n, m, g, c, o, time.time() - t))
                if not (n or m or g or c or o):
                    break
            drop = self.check()
            log('dropped by the last check: %d' % len(drop))
            if not drop:
                break

    def check(self):
        """The last check of every pair not masked-equal: dropped (and not proposed again) when its call graph
        contradicts it with no support at all, or when the matched callers' plain alignments put most of their calls
        to it against another function."""
        votes = collections.defaultdict(collections.Counter)
        for a, b in self.M.items():
            fa, fb = self.f1[a], self.f3[b]
            ca, cb = dict(fa.calls), dict(fb.calls)
            for i, j in self.align(a, b, plain=True):
                if i in ca and j in cb:
                    votes[ca[i]][cb[j]] += 1
        cagree, cdis = collections.Counter(), collections.Counter()
        for a, b in self.M.items():
            fa, fb = self.f1[a], self.f3[b]
            ca, cb = dict(fa.calls), dict(fb.calls)
            for i, j in self.align(a, b, plain=True):
                if i in ca and j in cb and ca[i] in self.M:
                    if self.M[ca[i]] == cb[j]:
                        cagree[a] += 1
                    elif cb[j] in self.R:
                        cdis[a] += 1
        drop = []
        for a, b in self.M.items():
            if self.kind[a] in ('exact', 'masked'):
                continue
            if a[2] in WHY:
                print('  [why] check %s -> %s: calls agree %d, contradict %d, support %s, callers\' votes %s'
                      % (fmt_key(a), fmt_key(b), cagree[a], cdis[a], self.support(a, b),
                         {fmt_key(k): n for k, n in votes.get(a, {}).items()}))
            ag, dis, _ = self.support(a, b)
            if not self.plausible(a, b):
                drop.append(a)
                continue
            if cdis[a] >= 3 and cdis[a] > cagree[a] and self.score[a] < 0.8 and ag < dis:
                drop.append(a)
                continue
            v = votes.get(a)
            if self.score[a] < 0.7 and dis >= 3 and ag == 0:
                drop.append(a)
            elif v:
                other, n_other = max(((y, n) for y, n in v.items() if y != b), key=lambda t: t[1], default=(None, 0))
                if n_other >= 2 and n_other > 2 * v.get(b, 0):
                    drop.append(a)
        for a in drop:
            b = self.M.pop(a)
            del self.R[b]
            self.banned.add((a, b))
        return drop


# ---- what changed -------------------------------------------------------------------------------------------------

def fnum(v):
    f = struct.unpack('<f', struct.pack('<I', v & 0xFFFFFFFF))[0]
    return ('%g' % f) if math.isfinite(f) else '0x%x' % v


field_moves = collections.defaultdict(set)  # (rac1 offset, RAC3 offset) -> the pairs showing it


def diff_pair(mt, a, b, data_votes, name1, name3):
    fa, fb = mt.f1[a], mt.f3[b]
    pairs = mt.align(a, b)
    dpairs = []
    ca, cb = dict(fa.calls), dict(fb.calls)
    fields = collections.defaultdict(collections.Counter)  # rac1 offset -> rac3 offsets
    fregs = {}
    consts = collections.Counter()
    calls_changed = []
    seen_a, seen_b = set(), set()
    # the instructions in a run of 3+ aligned ones (a lone token aligned in a rewritten stretch is often another
    # instruction of the same kind): the fields and constants are read there only
    solid = set()
    run = []
    for p in pairs + [(None, None)]:
        if run and p[0] is not None and p[0] == run[-1][0] + 1 and p[1] == run[-1][1] + 1:
            run.append(p)
            continue
        if len(run) >= 3:
            solid.update(i for i, _ in run)
        run = [p] if p[0] is not None else []
    for i, j in pairs:
        wa, wb = fa.words[i], fb.words[j]
        op = wa >> 26
        if i in ca and j in cb:
            seen_a.add(i)
            seen_b.add(j)
            x, y = ca[i], cb[j]
            if mt.M.get(x) != y:
                calls_changed.append('call %s -> %s%s' % (name1(x), name3(y),
                                     (' (rac1 callee matched to %s)' % name3(mt.M[x])) if x in mt.M else ''))
        if fa.addrs[i] is not None and fb.addrs[j] is not None:
            data_votes[(fa.space, fa.addrs[i])][(fb.space, fb.addrs[j])] += 1
            dpairs.append(((fa.space, fa.addrs[i]), (fb.space, fb.addrs[j])))
        elif fa.field[i] and fb.field[j] and i in solid:
            fields[sx16(wa)][sx16(wb)] += 1
            fregs.setdefault(sx16(wa), set()).add('%s %s' % (r5900dis.text(wa, 0)[0], GPR[(wa >> 21) & 31]))
        if i not in solid:
            continue
        if i in fa.fconst and j in fb.fconst and fa.fconst[i] != fb.fconst[j]:
            consts['float %s -> %s' % (fnum(fa.fconst[i]), fnum(fb.fconst[j]))] += 1
        elif op in (0x0A, 0x0B, 0x0C, 0x0E) or (op in (0x09, 0x0D) and (wa >> 21) & 31 == 0):
            if (wa & 0xFFFF) != (wb & 0xFFFF) and op == wb >> 26:
                mn = r5900dis.text(wa, 0)[0]
                v1, v3 = (sx16(wa), sx16(wb)) if op in (0x09, 0x0A, 0x0B) else (wa & 0xFFFF, wb & 0xFFFF)
                consts['%s %#x -> %#x' % (mn, v1, v3)] += 1
    removed = [name1(t) for i, t in fa.calls if i not in seen_a]
    added = [name3(t) for j, t in fb.calls if j not in seen_b]
    lines = []
    moved = []
    for o1, c in sorted(fields.items()):
        (o3, n), = c.most_common(1)
        if o3 == o1:  # (the offset kept; another one aligned against it now and then is the alignment's noise)
            continue
        others = [(x, k) for x, k in c.most_common() if x != o3]
        txt = '%+#x%s%s' % (o3, (' x%d' % n) if n > 1 else '',
                            (' (also %s)' % ', '.join('%+#x' % x for x, _ in others[:3])) if others else '')
        moved.append('%+#x -> %s [%s]' % (o1, txt, ', '.join(sorted(fregs[o1])[:3])))
        if not others:
            field_moves[(o1, o3)].add(a)
    if moved:
        lines.append('  fields (rac1 offset -> RAC3 offset on aligned loads / stores / addiu, base not $sp / $gp): '
                     + '; '.join(moved))
    if removed:
        lines.append('  calls removed: ' + ', '.join(removed))
    if added:
        lines.append('  calls added: ' + ', '.join(added))
    if calls_changed:
        lines.append('  ' + '; '.join(calls_changed))
    if consts:
        lines.append('  constants: ' + ', '.join('%s%s' % (k, (' x%d' % c) if c > 1 else '') for k, c in consts.most_common(12)))
    stat = {'fields': len(moved), 'removed': len(removed), 'added': len(added), 'consts': sum(consts.values())}
    return lines, stat, dpairs


# ---- reports ------------------------------------------------------------------------------------------------------

def subsystem(path):
    stem = Path(path).stem
    d = str(Path(path).parent)
    if d not in ('ovl', '.'):
        return d
    stem = re.sub(r'_l\d+$', '', stem)
    first = stem.split('_')[0]
    return {'ovl': 'ovl (by address)', 'gui': 'hud', 'menu': 'menus', 'pause': 'menus'}.get(first, first)


SPOT = [
    # (rac1, rac3, what, where the RAC3 side is known from); the RAC3 side read in its docs, not from this tool
    ((1, 'L0', 0x245C28), (3, 'lvl1', 0x3EE988), "the overlay's entry, the main loop", 'main_loop.md §1-2'),
    ((1, 'core', 0x11AB20), (3, 'core', 0x121FE8), 'sceSifInitRpc', 'iop.md'),
    ((1, 'core', 0x11B3B8), (3, 'core', 0x122A10), 'sceSifCheckStatRpc', 'iop.md'),
    ((1, 'L0', 0x1EE858), (3, 'lvl1', 0x3F6FF0), "the mobys' VU0 skinning (moby_skin.h; the same microcode)",
     'gen/hooks.txt'),
    ((1, 'L0', 0x2671B0), (3, 'lvl1', 0x45D5C8), "pad_build (RAC3's boot copy 0x3a3088)", 'pad.md'),
    ((1, 'L0', 0x264848), (3, 'lvl1', 0x45B2B8), 'the moby update (walks +0x28, calls the update pointer)',
     'main_loop.md §5'),
    ((1, 'L0', 0x297F78), (3, 'lvl1', 0x4B5368), 'the gameplay frame (START / SELECT open the pause menu)',
     'main_loop.md §3.1'),
    ((1, 'L0', 0x28ED58), (3, 'lvl1', 0x4A91D8), 'planet_travel = level_change (the same level: a restart)',
     'main_loop.md §4'),
    ((1, 'L0', 0x284C50), (3, 'lvl1', 0x474978), 'the 1/60 s clock, +11 every 50th frame on PAL', 'main_loop.md §3'),
    ((1, 'L0', 0x1ED0A8), (3, 'lvl1', 0x3F3660), 'camera_update (a hypothesis of the RAC3 doc)', 'main_loop.md §5'),
]
SPOT_DATA = [
    (0x15ED40, 0x1D4AC0, 'the time since the frame start (timer 1)', 'main_loop.md §3 step 1'),
    (0x15F5D0, 0x1DFBCC, "the frame's load", 'main_loop.md §3 step 13'),
    (0x15F5D4, 0x1DFBD0, "the draw's load", 'main_loop.md §5'),
    (0x15F5C4, 0x1D6694, 'the game mode', 'main_loop.md §2'),
    (0x13F3D0, 0x1A4C60, "the hero's position", 'main_loop.md §6 (0x1a4c60)'),
    (0x15F3F8, 0x1DF9C8, 'the frame counter (+1 after each vsync)', 'main_loop.md §3'),
]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--rac1', default=str(ROOT.parent / 'rac1-native-game'), help="rac1-native-game's checkout")
    ap.add_argument('--iso', help='the R&C1 disc (default: <rac1>/assets/iso/rac1-ntsc-u.iso)')
    ap.add_argument('--elf', help='the R&C1 boot ELF (default: <rac1>/assets/dumps/SCUS_971.99)')
    ap.add_argument('--inventories', default=str(ROOT / 'scratch'), help="Ghidra's function inventories (RAC3)")
    ap.add_argument('--out', default=str(ROOT / 'assets/generated/xmatch'))
    ap.add_argument('--levels', default='ported', help="rac1 levels whose own functions are matched too: 'ported' "
                    "(those the `Ln:` annotations and the catalog name), a list (1,2,...) or 'none'")
    args = ap.parse_args()
    global om, fm
    rac1 = Path(args.rac1).resolve()
    sys.path.insert(0, str(rac1 / 'tools/overlay_match'))
    import overlay_match as _om
    import front_match as _fm
    om, fm = _om, _fm
    t0 = time.time()

    def log(s):
        print('[xmatch %5.1fs] %s' % (time.time() - t0, s), flush=True)

    catalog = read_catalog(rac1)
    ported, port_notes = read_ported(rac1)
    if args.levels == 'none':
        levels = []
    elif args.levels == 'ported':
        levels = sorted({int(s[1:]) for s, _ in list(ported) + list(catalog) if s.startswith('L') and s != 'L0'})
    else:
        levels = [int(x) for x in args.levels.split(',') if x]
    log('rac1: catalog %d rows, ported %d addresses, levels %s' % (len(catalog), len(ported), levels))
    s1 = load_rac1(rac1, args.iso or rac1 / 'assets/iso/rac1-ntsc-u.iso', args.elf or rac1 / 'assets/dumps/SCUS_971.99',
                   levels, catalog, ported)
    f1 = build_functions(s1, 1)
    for f in f1.values():
        c = catalog.get((f.space, f.addr))
        if c:
            f.name, f.status, f.file = c[0], c[1], c[2]
        if (f.space, f.addr) in ported:
            f.ported = True
            f.file = ported[(f.space, f.addr)][0]
            if not f.name:
                f.name = port_notes.get((f.space, f.addr), '')
    # a level's copies of Veldin's functions, the boot module's: Veldin's; a level function that is not in the
    # catalog nor ported and not a copy is left out (it is another level's copy of a function listed elsewhere)
    nf = fold_copies(f1, 'L0', {'front'} | {'L%d' % n for n in levels})
    for f in f1.values():
        if f.space.startswith('L') and f.space != 'L0' and f.canon is None and (f.space, f.addr) not in catalog \
                and (f.space, f.addr) not in ported:
            f.canon = f.key  # (not matched; its calls stay where they are)
            f.status = 'not a function'
    for f in f1.values():
        if f.canon == f.key:
            f.canon = None
    link_graph(f1)
    log('rac1: %d functions (%d folded onto Veldin\'s)' % (len(f1), nf))
    s3, names3 = load_rac3(Path(args.inventories))
    f3 = build_functions(s3, 3)
    for f in f3.values():
        f.name = names3.get((f.space, f.addr), '')
    nb = fold_copies(f3, 'lvl1', {'boot'})
    link_graph(f3)
    log('rac3: %d functions (%d of the boot module folded onto level 1\'s)' % (len(f3), nb))

    mt = Matcher(f1, f3)
    log('to match: rac1 %d, rac3 %d' % (len(mt.c1), len(mt.c3)))
    mt.run(log)

    out = Path(args.out)
    (out / 'diffs').mkdir(parents=True, exist_ok=True)
    for p in (out / 'diffs').glob('*.txt'):
        p.unlink()

    def name1(k):
        f = f1.get(k)
        return '%s%s' % (fmt_key(k), ('(%s)' % f.name) if f is not None and f.name else '')

    def name3(k):
        f = f3.get(k)
        return '%s%s' % (fmt_key(k), ('(%s)' % f.name) if f is not None and f.name else '')

    # functions.txt and diffs
    data_votes = collections.defaultdict(collections.Counter)
    by_file = collections.defaultdict(list)
    lines = []
    kinds = collections.Counter(mt.kind[a] for a in mt.M)
    c_agree, c_dis, c_bad, c_run, c_iso, isolated = mt.consistency()
    log('checks: aligned calls agreeing %d, contradicting %d; pairs in a run of the link order %d, isolated %d'
        % (c_agree, c_dis, c_run, c_iso))
    stats = collections.Counter()
    order = sorted(mt.M, key=lambda k: (k[1] != 'core', k[1], k[2]))
    diffs = {}
    for a in order:
        diffs[a] = diff_pair(mt, a, mt.M[a], data_votes, name1, name3)
    # the data check: a pair's data addresses against the map all the pairs vote for (a wrong pair's are not the
    # majority's)
    major = {k: c.most_common(1)[0][0] for k, c in data_votes.items()}
    d_ok = d_bad = 0
    d_flag = {}
    for a in order:
        dp = diffs[a][2]
        ag = sum(1 for x, y in dp if major[x] == y)
        if len(dp) >= 2:
            if ag * 2 > len(dp):
                d_ok += 1
            else:
                d_bad += 1
                d_flag[a] = (ag, len(dp))
    log('data check: pairs with 2+ data references %d, agreeing with the data map %d, not %d' % (d_ok + d_bad, d_ok, d_bad))
    conf = {}
    for a in order:
        k, sc = mt.kind[a], mt.score[a]
        flagged = a in isolated or c_bad[a] >= 2 or a in d_flag
        if k in ('exact', 'masked') or (sc >= 0.8 and not flagged) or (a not in isolated and sc >= 0.6 and not flagged):
            conf[a] = 'high'
        elif flagged or sc < 0.45:
            conf[a] = 'low'
        else:
            conf[a] = 'medium'
    for a in order:
        b = mt.M[a]
        fa, fb = f1[a], f3[b]
        copies = [fmt_key(c) for c in fb.copies]
        flags = ('  [isolated in the link order]' if a in isolated else '') + \
            ('  [%d aligned call(s) contradict the map]' % c_bad[a] if c_bad[a] else '') + \
            ('  [data: %d of %d references agree with the data map]' % d_flag[a] if a in d_flag else '')
        lines.append('fn %-22s %-22s %-6s %.2f %-6s %s:%s%s%s' % (fa.label(), fb.label(), mt.kind[a], mt.score[a], conf[a],
                                                     fa.file or '-', fa.name or '-', flags,
                                                     ('  (rac3 copies: %s)' % ' '.join(copies)) if copies else ''))
        dl, st, _ = diffs[a]
        for k, v in st.items():
            stats[k] += bool(v)
        by_file[fa.file or '(not ported)'].append(
            '%s -> %s  %s %.2f %s  %s  [%d -> %d words]\n  evidence: %s%s\n%s' % (
                name1(a), name3(b), mt.kind[a], mt.score[a], conf[a], '(ported)' if fa.ported else '', len(fa.words),
                len(fb.words), mt.evid[a], flags.replace('  [', '; [').replace(']', ''),
                '\n'.join(dl) if dl else '  (no change found on the aligned instructions)'))
    unmatched = sorted((f for f in mt.c1 if f.ported and f.key not in mt.M), key=lambda f: (f.file, f.addr))
    lines.append('')
    lines.append('# ported rac1 functions with no RAC3 counterpart found: %d' % len(unmatched))
    for f in unmatched:
        lines.append('none %-22s %s:%s (%d words)' % (f.label(), f.file, f.name or '-', len(f.words)))
    head = ['# rac1 -> RAC3 functions (tools/xmatch/xmatch.py): fn <rac1> <rac3> <kind> <score> <confidence> <rac1 file>:<name>',
            '# confidence: high = masked-equal, or similarity >= 0.8, or >= 0.6 in a run of the link order, with no flag; '
            'low = a flag (isolated in the link order, 2+ aligned calls against the map, its data against the data map) '
            'or similarity < 0.45; medium the rest',
            '# rac1 addresses as its `// orig:` annotations (plain: core / Veldin; front: / Ln:); RAC3: plain the core '
            'and level 1, boot: the boot module',
            '# pairs %d: %s' % (len(mt.M), ', '.join('%s %d' % kv for kv in kinds.most_common()))]
    (out / 'functions.txt').write_text('\n'.join(head + lines) + '\n')
    for file, ents in by_file.items():
        fn = re.sub(r'[^A-Za-z0-9_.-]', '_', file.replace('/', '__')) + '.txt'
        (out / 'diffs' / fn).write_text('# %s: rac1 -> RAC3, what changed (tools/xmatch)\n\n' % file + '\n\n'.join(ents) + '\n')

    # coverage
    cov = collections.defaultdict(lambda: [0, 0, 0])
    sub = collections.defaultdict(lambda: [0, 0, 0])
    tot = [0, 0, 0]
    for (space, a), files in ported.items():
        f = f1.get((1, space, a))
        if f is None:
            continue
        k = f.canon or f.key
        hit = k in mt.M
        hi = hit and conf[k] == 'high'
        for fl in files[:1]:
            for d in (cov[fl], sub[subsystem(fl)], tot):
                d[0] += hit
                d[1] += 1
                d[2] += hi
    cl = ['# rac1 ported functions (src/game `// orig:`) with a RAC3 counterpart (tools/xmatch)',
          '# total %d / %d (%.1f%%), of them high confidence %d' % (tot[0], tot[1], 100.0 * tot[0] / max(1, tot[1]), tot[2]),
          '# confidence of all pairs: ' + ', '.join('%s %d' % kv for kv in collections.Counter(conf.values()).most_common()),
          '# all rac1 functions matched: %d / %d; RAC3 functions matched %d / %d' % (len(mt.M), len(mt.c1), len(mt.R), len(mt.c3)),
          '# pairs whose aligned instructions show: moved fields %d, removed calls %d, added calls %d, changed constants %d'
          % (stats['fields'], stats['removed'], stats['added'], stats['consts']),
          '# checks: aligned calls whose callees are both matched: %d agree with the map, %d contradict it; matched '
          'pairs in a run of the link order %d, isolated %d; pairs with 2+ data references agreeing with the data map '
          '%d, not %d' % (c_agree, c_dis, c_run, c_iso, d_ok, d_bad),
          '# of the contradicting calls, in a caller masked-equal or >= 0.9 alike (its alignment trusted): %d%s'
          % (len(mt.dis_exact), ''.join(' [%s -> %s, the call goes to %s]' % (fmt_key(x), fmt_key(mt.M[x]), fmt_key(y))
                                        for x, y in mt.dis_exact[:5])),
          '# kinds: ' + ', '.join('%s %d' % kv for kv in kinds.most_common()),
          '', '## by subsystem (the file name\'s first word)']
    cl.append('%-28s %s' % ('', 'matched / ported   %    (high confidence)'))
    for k, (h, n, hh) in sorted(sub.items(), key=lambda kv: -kv[1][1]):
        cl.append('%-28s %4d / %-4d %5.1f%%  (%d)' % (k, h, n, 100.0 * h / n, hh))
    cl += ['', '## field offsets that moved, by the number of matched pairs showing the same move (rac1 -> RAC3)',
           '## (no structure type is known here: the same offset of different structures is counted together)']
    for (o1, o3), fs in sorted(field_moves.items(), key=lambda kv: -len(kv[1]))[:60]:
        ex = sorted(fs)[:3]
        cl.append('%+#7x -> %+#7x  in %3d pairs  e.g. %s' % (o1, o3, len(fs), ', '.join(name1(x) for x in ex)))
    cl += ['', '## by file']
    for k, (h, n, hh) in sorted(cov.items()):
        cl.append('%-48s %4d / %-4d %5.1f%%  (%d)' % (k, h, n, 100.0 * h / n, hh))
    # by rac1 address space, for all functions
    cl += ['', '## all rac1 functions by address space (matched / total)']
    sp = collections.defaultdict(lambda: [0, 0])
    for f in mt.c1:
        s = f.space if not f.space.startswith('L') or f.space == 'L0' else 'Ln'
        sp[s][0] += f.key in mt.M
        sp[s][1] += 1
    for k, (h, n) in sorted(sp.items()):
        cl.append('%-8s %5d / %-5d' % (k, h, n))
    (out / 'coverage.txt').write_text('\n'.join(cl) + '\n')

    # data
    names1 = read_rac1_names(rac1)
    dev = dev_menu_addresses(rac1)
    dmap = {}
    for (sa, x), c in data_votes.items():
        (sb, y), v = c.most_common(1)[0]
        tot_v = sum(c.values())
        dmap[(sa, x)] = (sb, y, v, tot_v)

    dl = ['# rac1 data address -> RAC3 data address (tools/xmatch): from the matched pairs\' aligned instructions',
          '# "data <rac1> <rac3> <votes>/<uses> [rac1 name]"; rac1 = core / Veldin, RAC3 = core / level 1 '
          '(front -> boot module in data_front.txt)', '']
    plain = {}
    for (sa, x), (sb, y, v, tv) in dmap.items():
        if sa in ('L0', 'core') and sb in ('lvl1', 'core'):
            prev = plain.get(x)
            if prev is None or tv > prev[2]:
                plain[x] = (y, v, tv)
    # a RAC3 address two rac1 addresses map to: one of them is wrong (or the two were merged)
    claims = collections.defaultdict(list)
    for x, (y, v, tv) in plain.items():
        claims[y].append(x)

    def shared(x):
        o = [z for z in claims[plain[x][0]] if z != x]
        return ('  [also mapped from %s]' % ', '.join('%08x' % z for z in o[:3])) if o else ''
    dl.insert(2, '# trust: the votes (aligned uses that agree) against the uses; one vote, or a RAC3 address also mapped from '
                 'another rac1 address, is a lead, not a fact')
    dl.append("## rac1's dev menu addresses (src/_devtools/dev_menu.cpp)")
    keys = sorted(plain)
    for a, txt in sorted(dev.items()):
        if a in plain:
            y, v, tv = plain[a]
            dl.append('dev  %08x -> %08x  %d/%d   %s%s' % (a, y, v, tv, txt, shared(a)))
        else:
            # no direct use: the pairs of the addresses around it (a structure's fields), when most of them move by
            # the same displacement
            i, j = bisect.bisect_left(keys, a - 0x40), bisect.bisect_right(keys, a + 0x40)
            disp = collections.Counter(plain[k][0] - k for k in keys[i:j])
            if disp and disp.most_common(1)[0][1] >= 2 and disp.most_common(1)[0][1] * 5 >= 3 * sum(disp.values()):
                d, c = disp.most_common(1)[0]
                dl.append('dev  %08x -> %08x? (no direct use; %d of the %d pairs within 0x40 move by %+#x)   %s'
                          % (a, a + d, c, sum(disp.values()), d, txt))
            else:
                dl.append('dev  %08x -> ?         (no direct use, no consistent neighbour)   %s' % (a, txt))
    dl += ['', '## every pair']
    for x in sorted(plain):
        y, v, tv = plain[x]
        dl.append('data %08x %08x %d/%d%s%s' % (x, y, v, tv, ('  ' + names1[x]) if x in names1 else '', shared(x)))
    (out / 'data.txt').write_text('\n'.join(dl) + '\n')
    fl = ['# rac1 boot module data -> RAC3 boot module data (tools/xmatch)']
    for (sa, x), (sb, y, v, tv) in sorted(dmap.items()):
        if sa == 'front' and sb == 'boot':
            fl.append('data %08x %08x %d/%d' % (x, y, v, tv))
    (out / 'data_front.txt').write_text('\n'.join(fl) + '\n')

    # spot checks
    sl = ['# spot checks: pairs known from the RAC3 docs (tools/xmatch)']
    good = 0
    for a, b, what, src in SPOT:
        got = mt.M.get(canon(f1, a))
        ok = got == b
        good += ok
        sl.append('%s  %s -> %s (got %s, %s)  %s  [%s]' % ('OK  ' if ok else 'MISS', fmt_key(a), fmt_key(b),
                  fmt_key(got) if got else 'none', mt.kind.get(canon(f1, a), '-'), what, src))
    for x, y, what, src in SPOT_DATA:
        got = plain.get(x)
        ok = got is not None and got[0] == y
        good += ok
        sl.append('%s  data %08x -> %08x (got %s)  %s  [%s]' % ('OK  ' if ok else 'MISS', x, y,
                  ('%08x %d/%d' % got) if got else 'none', what, src))
    sl.append('# %d / %d' % (good, len(SPOT) + len(SPOT_DATA)))
    (out / 'spotcheck.txt').write_text('\n'.join(sl) + '\n')
    print('\n'.join(cl[:5]))
    print('\n'.join(sl))
    log('written to %s' % out)


if __name__ == '__main__':
    main()
