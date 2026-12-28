#!/usr/bin/env python3
# usage: mkall.py <unit.json> [--tmp DIR] > functions.cpp
#
# A unit's functions, transliterated (tools/codegen/mips2cpp.py): its entry functions and every function they call that
# has no port, leaves first. The unit (tools/codegen/gen/mkall/<unit>.json, read by tools/codegen/gen_mkall.py) names
#   image       the code it reads (tools/codegen/image.py: `main`, the core and the boot module)
#   entries     ["<addr hex>:<name>", ...]: each declared in a hand-written header of src/game/ (`// orig: 0x...` on the
#               declaration or on the comment above it); the declaration gives the entry's signature
#   helper_prefix (optional) the closure's helpers are `<prefix><addr>_tr` (default `<image>_`)
#   address_taken (optional, default true): the functions the unit's code takes the address of (lui / addiu of a function's
#               start: a handler, a callback, a state function) are in its closure too, registered with the dispatcher
#   callbacks   (optional) ["<addr hex>", ...]: functions the unit's code passes by address (an RPC's end function, a
#               handler): transliterated as helpers too, and registered with the dispatcher like every function of the unit
#   stubs       (optional) ["<addr hex>", ...]: callees left as TODO_PORT stubs (the port's rule 5), on both sides of the
#               oracle (the batch no-ops them in the interpreter)
# The time points (decision 15): `// time point: 0x...` lines in a header of src/game/ name addresses inside the game's
# functions where the EE waits on the IOP (a poll loop's head); a function containing one calls lib_time_passes_hyp()
# there, before the instruction at that address (the oracle's interpreter runs the same host code at that address).
# and its glue, tools/codegen/gen/mkall/<unit>.glue (optional): `0xADDR: <C++ statement>`, the calls the generator cannot
# build from a declaration.
#
# A callee is called, in this order, through: the unit's glue; an entry of the unit or any other declared port (glue
# built from its declaration: integer and float parameters only); a stub; else it is transliterated too, as a helper in
# the uniform ABI (every argument register in, TrRet {v0, f0} out). Jump tables of `jr rX` are found from the code
# (sltiu bound, lui / addiu table address) and read from the image.
#
# Output: the functions' C++ (each from its `// orig:` line to its closing brace) and, after a `//@decls` line, the
# helpers' declarations; on stderr, one line per function.
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
W = os.path.abspath(os.path.join(HERE, '..', '..'))
sys.path[:0] = [HERE, os.path.join(HERE, '..', '..', 'engine', 'tools', 'codegen')]  # (the translators the games share: engine docs/codegen.md)
import image  # noqa: E402
import mips2cpp  # noqa: E402
import regflow  # noqa: E402


class InProcess:
    """mips2cpp run in this process, a function at a time, as its command line would (the same arguments, its standard output
    the function's C++), instead of a new Python for each of a level's ~5,000 functions (most of a unit's time was those
    processes' start and each one reading the unit's glue file again). The glue file is read once and each call gets its own
    copy (main changes the hook points' lines in it). Set MKALL_SUBPROCESS=1 for the old way (a comparison)."""

    def __init__(self):
        self.glue = {}

    def load_glue(self, path):
        if path not in self.glue:
            self.glue[path] = InProcess._load_glue(path)
        return dict(self.glue[path])

    _load_glue = staticmethod(mips2cpp.load_glue)

    def run(self, cmd):
        """(returncode, stdout, stderr) of `cmd` ([python, mips2cpp.py, args...])."""
        if os.environ.get('MKALL_SUBPROCESS') == '1':
            r = subprocess.run(cmd, capture_output=True, text=True)
            return r.returncode, r.stdout, r.stderr
        import contextlib
        import io
        import traceback
        out, err = io.StringIO(), io.StringIO()
        argv, mips2cpp.load_glue = sys.argv, self.load_glue
        sys.argv = [cmd[1]] + cmd[2:]
        rc = 0
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                mips2cpp.main()
        except SystemExit as e:
            if e.code is None or isinstance(e.code, int):
                rc = e.code or 0
            else:
                rc = 1
                err.write(str(e.code) + '\n')
        except Exception:
            rc = 1
            err.write(traceback.format_exc())
        finally:
            sys.argv, mips2cpp.load_glue = argv, InProcess._load_glue
        return rc, out.getvalue(), err.getvalue()

DECL_LINE = re.compile(r'^\s*([\w:<>&\* ]+?)\s+(\w+)\s*\(([^;{]*)\)\s*;(.*)$')
ORIG = re.compile(r'orig(?:\((\w+)\))?:\s*0x0*([0-9a-fA-F]+)\b')
CORE_END = 0x001d5680  # the core: the same code at the same addresses in the boot module's image and every level's


def header_files():
    out = []
    for root, _dirs, files in os.walk(os.path.join(W, 'src', 'game')):
        out += [os.path.join(root, f) for f in files if f.endswith('.h')]
    return sorted(out)


def declarations(image_name='main'):
    """{address: (declaration text, name, header)} of the ports declared in src/game/**/*.h for an image: a declaration
    line whose trailing comment, or the `//` comment block right above it, names its original (`orig: 0x...`). Above the
    core the boot module and each level have their own code at the same addresses: an untagged `orig:` there is the boot
    module's (image `main`), `orig(<image>): 0x...` names the address in that image (a host routine of the boot module
    found again in a level's code, at its own address there)."""
    out = {}
    for h in header_files():
        comment = []
        for line in open(h, encoding='utf-8', errors='replace'):
            s = line.strip()
            if s.startswith('//'):
                comment.append(s)
                continue
            m = DECL_LINE.match(line)
            if m and not m.group(1).strip().startswith(('return', 'typedef', 'using')):
                found = [ORIG.search(m.group(4))] + [ORIG.search(c) for c in comment if c.startswith('// orig')]
                for o in found:
                    if not o:
                        continue
                    ad = int(o.group(2), 16)
                    tag = o.group(1)
                    if (tag is None and (ad < CORE_END or image_name == 'main')) or tag == image_name:
                        decl = '%s %s(%s)' % (m.group(1).strip(), m.group(2), m.group(3).strip())
                        out.setdefault(ad, (decl, m.group(2), os.path.relpath(h, W)))
                        break
            comment = []
    return out


def hook_lines():
    """gen/hooks.txt: [(address, tags)]. An address alone is level 1's (a hook point of level 1, and of every level made
    from it at its copy); `+main` also the boot module's copy of it; `main` an address of the boot module's own code."""
    out = []
    for line in open(os.path.join(HERE, 'gen', 'hooks.txt')):
        t = line.split('#')[0].split()
        if t:
            out.append((int(t[0], 16), set(t[1:])))
    return out


def hook_points():
    """Level 1's hook points (gen/hooks.txt's untagged and `+main` lines)."""
    return [a for a, tags in hook_lines() if 'main' not in tags]


def main_hooks():
    """The boot module's hook points (image `main`): {its address: the key}. Its own (`main`) under their address, and level
    1's marked `+main` at their copies here (tools/codegen/level_map.py) under level 1's address."""
    out = {a: a for a, tags in hook_lines() if 'main' in tags}
    plus = [a for a, tags in hook_lines() if '+main' in tags]
    if plus:
        import level_map
        w = level_map.build('main')[0]
        for a1 in plus:
            if a1 not in w.copy:
                sys.exit('mkall: the hook point 0x%08x (+main) has no copy in the boot module' % a1)
            out[w.copy[a1]] = a1
    return out


def from_boot(spec, decls):
    """The same for the front end read back (image `front2`), made from the boot module's: its host routines (the declarations with an
    untagged `orig:` above the core, but the boot's own entries) and its hook points at their copies."""
    import level_map
    w = level_map.build('front2', 'main')[0]
    out = dict(decls)
    own = set()
    for u in ('front_main', 'front_init'):
        own |= set(int(e.split(':')[0], 16) for e in json.load(open(os.path.join(HERE, 'gen', 'mkall', u + '.json')))['entries'])
    for a, d in declarations('main').items():
        if a >= CORE_END and a not in own:
            if a in w.copy:
                out.setdefault(w.copy[a], d)
            else:
                sys.stderr.write('mkall: front2: the port %s (0x%08x) has no copy: generated as its own code\n' % (d[1], a))
    hooks = {}
    for a, key in main_hooks().items():
        if a not in w.copy:
            sys.exit('mkall: front2: the hook point 0x%08x has no copy' % a)
        hooks[w.copy[a]] = key
    return out, hooks, []


def from_level(spec, decls):
    """A level's unit made from level 1's (tools/codegen/level_unit.py): (its declarations, its hook points). Level 1's
    host routines (its `orig(level1):` declarations that are no entry of level 1's unit) are declared at their copies'
    addresses here; level 1's hook points are hook points at their copies' addresses, under level 1's address as the key.
    The copies: tools/codegen/level_map.py (the functions compared equal, masked)."""
    import level_map
    if spec['image'] == 'front2':
        return from_boot(spec, decls)
    lv = int(spec['image'][5:])
    w, _fns, _glob, _dropped, _segs = level_map.build(lv, spec['from_level'])
    copy = w.copy
    src = 'level%d' % spec['from_level']
    d1 = declarations(src)
    gen1 = set(int(e.split(':')[0], 16) for e in json.load(open(os.path.join(HERE, 'gen', 'mkall', src + '.json')))['entries'])
    out = dict(decls)
    # level 1's generated entries (the functions the hand ports call by name) are entries here too, at their copies, named
    # <name>_l<N>: the register exchange around them the same as level 1's (an entry takes and hands back none; as helpers
    # their callers would take back what they export, and a hand port standing for such a caller could not match it)
    entries = []
    for e in json.load(open(os.path.join(HERE, 'gen', 'mkall', src + '.json')))['entries']:
        a1, nm = int(e.split(':')[0], 16), e.split(':')[1]
        if a1 not in copy or a1 not in d1 or a1 == image.image(src).entry:
            continue
        name = '%s_l%d' % (nm, lv)
        decl = re.sub(r'\b%s\s*\(' % nm, name + '(', d1[a1][0], count=1)
        out[copy[a1]] = (decl, name, d1[a1][2])
        entries.append((copy[a1], name))
    for a1, d in d1.items():
        if a1 < CORE_END or a1 in gen1:
            continue
        if a1 in copy:
            out.setdefault(copy[a1], d)
        else:
            sys.stderr.write('mkall: level %d: the port %s (level 1 0x%08x) has no copy: generated as the level\'s own code\n' % (lv, d[1], a1))
    hooks = {}
    for a1 in hook_points():
        if a1 in copy:
            hooks[copy[a1]] = a1
        else:
            sys.stderr.write('mkall: level %d: the hook point 0x%08x has no copy in this level: no hook there\n' % (lv, a1))
    return out, hooks, entries


TIME_POINT = re.compile(r'//\s*time point:\s*0x0*([0-9a-fA-F]+)\b')


def time_points():
    """{address: header} of the time points declared in src/game/**/*.h (`// time point: 0x...`)."""
    out = {}
    for h in header_files():
        for line in open(h, encoding='utf-8', errors='replace'):
            m = TIME_POINT.search(line)
            if m:
                out.setdefault(int(m.group(1), 16), os.path.relpath(h, W))
    return out


def decl_glue(decl):
    """The glue statement calling a declared port with the registers, or None (a parameter or result the registers
    cannot carry: a pointer to host memory, a struct)."""
    ret, params = mips2cpp.parse_decl(decl)
    regs = mips2cpp.decl_regs(params)
    if regs is None:
        return None
    name = re.match(r'^\s*.+?\s+(\w+)\s*\(', decl).group(1)
    args = []
    for t, r in zip(params, regs):
        if r.startswith('f'):
            args.append('fr[%s]' % r[1:])
        elif t in mips2cpp.INT64:
            args.append('static_cast<%s>(%s.lo)' % (t, r))
        elif t == 'bool':
            args.append('(%s.w() != 0)' % r)
        elif t == 'uint32_t':
            args.append('%s.w()' % r)
        else:
            args.append('static_cast<%s>(%s.w())' % (t, r))
    c = '%s(%s)' % (name, ', '.join(args))
    if ret == 'void':
        return c + ';'
    if ret == 'float':
        return 'fr[0] = %s;' % c
    if ret in mips2cpp.INT64:
        return 'v0.lo = static_cast<uint64_t>(%s);' % c
    if ret in mips2cpp.INT32 or ret == 'bool':  # (a 32-bit result sign-extended in v0, as the EE's lw / addu leave it)
        return 'set32(v0, static_cast<uint32_t>(%s));' % c
    return None


def uniform_glue(name):
    return ('{ const TrRet r = %s(%s, %s); v0.lo = r.v0; fr[0] = r.f0; }'
            % (name, ', '.join('%s.lo' % r for r in mips2cpp.IREGS), ', '.join('fr[%d]' % k for k in mips2cpp.UFREGS)))


def uniform_decl(name, ad):
    return 'static TrRet %s(%s, %s);  // orig: 0x%08x' % (name, ', '.join('uint64_t ' + r for r in mips2cpp.IREGS),
                                                 ', '.join('float f%d' % k for k in mips2cpp.UFREGS), ad)


def words(lst):
    return [(int(l[0:8], 16), int(l[9:17], 16)) for l in lst]


def inner_calls(lst):
    """Whether a hand-written routine calls its own code: a `jalr <link>,<reg>` to the addresses it builds inside its
    listing (mkall's with_fragments). Its jal into its own listing are then gotos too (0x4a1c40's fragments' jal 0x4a1f38)."""
    lo, hi = int(lst[0][:8], 16), int(lst[-1][:8], 16)
    return any((w >> 26) == 0 and (w & 0x3f) == 9 and ((w >> 11) & 31) != 31 for _a, w in words(lst)) and \
        bool(image.code_constants(image.image(INNER_IMAGE[0]), lo, hi))


INNER_IMAGE = ['main']  # (the image the run reads: set by run())


def callees(lst, lo, hi):
    """The call targets of a listing: jal, bltzal / bgezal, and the `j` out of the function (tail calls)."""
    t = []
    inner = inner_calls(lst)
    for a, w in words(lst):
        op = w >> 26
        tg = ((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)
        if (op == 3 and not (inner and lo <= tg <= hi)) or (op == 2 and not (lo <= tg <= hi)):
            t.append(tg)
        elif op == 1 and ((w >> 16) & 31) in (0x10, 0x11):  # bltzal / bgezal (bal: bgezal zero, always taken)
            t.append((a + 4 + 4 * mips2cpp.sx16(w & 0xffff)) & 0xffffffff)
    return list(dict.fromkeys(t))


def address_taken(img, lst, lo, hi):
    """The functions a listing takes the address of (lui r,hi; addiu / ori r,r,lo; a function's start in the image's code,
    not inside the listing itself): its callbacks, handlers, state functions."""
    out = []
    hi_of = {}
    for a, w in words(lst):
        op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
        if op == 0xf:
            hi_of[rt] = (w & 0xffff) << 16
            continue
        if op in (9, 0xd) and rs in hi_of:
            imm = w & 0xffff
            t = (hi_of[rs] + (imm - ((imm & 0x8000) << 1) if op == 9 else imm)) & 0xffffffff
            if not (lo <= t <= hi) and t & 3 == 0 and img.is_function_start(t) and t not in out:
                out.append(t)
        if op not in (0x2b, 0x28, 0x29):  # (a store keeps the register's value)
            hi_of.pop(rt, None)
    return out


class Progress:
    """The progress of a long unit, on Windows' console (an outer capture of stderr does not swallow it there); elsewhere several
    units run at once, their output in generate_all.py's log: none. It is only for the eyes: with no console, or one that goes
    away meanwhile (its window closed: WinError 233), the unit goes on without it."""

    def __init__(self):
        self.stream = None
        if os.name == 'nt':
            try:
                self.stream = open('CONOUT$', 'w', encoding='utf-8', buffering=1)
            except OSError:
                pass

    def write(self, text):
        if self.stream is None:
            return
        try:
            self.stream.write(text)
            self.stream.flush()
        except (OSError, ValueError):
            self.close()

    def close(self):
        stream, self.stream = self.stream, None
        if stream is None:
            return
        try:
            stream.close()  # (it writes what is left: it fails too when the console is gone)
        except (OSError, ValueError):
            pass


def run(spec, tmp):
    """(the functions' C++ in the run's order, the helpers' declarations, the log lines)."""
    img = image.image(spec['image'])
    INNER_IMAGE[0] = spec['image']
    prefix = spec.get('helper_prefix', spec['image'] + '_')
    decls = declarations(spec['image'])
    hook_keys = None  # (the hook points of gen/hooks.txt as they are: every unit but a level made from level 1's)
    if spec.get('from_level'):  # (a level's unit made from level 1's: tools/codegen/level_unit.py)
        decls, hook_keys, lv_entries = from_level(spec, decls)
        spec = dict(spec, entries=['%x:%s' % (a, n) for a, n in lv_entries])
    elif spec['image'] == 'main':  # (the boot module: its own hook points and level 1's marked +main)
        hook_keys = main_hooks()
    tpoints = time_points()
    glue = {}
    gpath = spec.get('_glue')
    if gpath and os.path.exists(gpath):
        glue.update(mips2cpp.load_glue(gpath))
    entries = []
    for e in spec['entries']:
        ad, nm = e.split(':')
        ad = int(ad, 16)
        if ad not in decls:
            sys.exit('mkall: the entry 0x%08x (%s) has no declaration: declare it in a header of src/game/ with `// orig: 0x%08x`' % (ad, nm, ad))
        if decls[ad][1] != nm:
            sys.exit('mkall: the entry 0x%08x is declared as %s (%s), not %s' % (ad, decls[ad][1], decls[ad][2], nm))
        entries.append((ad, nm))
    entry_names = dict(entries)
    stubs = {int(x, 16) for x in spec.get('stubs', [])}
    headers = {decls[ad][2] for ad, _nm in entries}  # the headers of the declared functions the unit defines or calls
    log = []
    order = []
    seen = set()
    lists = {}

    def inner_entry(t):
        """An address-taken candidate that is no function: its code branches back before it (the middle of another)."""
        if t in img.jal_targets():
            return False
        lst2 = image.listing(spec['image'], t)
        hi2 = int(lst2[-1][:8], 16)
        for a, w in words(lst2):
            op = w >> 26
            if op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 1 and ((w >> 16) & 31) in (0, 1, 2, 3)):
                tg = (a + 4 + 4 * mips2cpp.sx16(w & 0xffff)) & 0xffffffff
                if not (t <= tg <= hi2 + 4):
                    return True
        return False

    starts = {}  # the functions whose listing starts before their entry (a later loop branches back there)

    def lower_start(ad, lst):
        """The lowest branch target before ad of a listing (the function's code its loop goes back to), or None."""
        low = None
        ws = dict(words(lst))
        if spec.get('_auto'):  # (a level made from level 1's: every branch of the listing, the code after a jr ra too:
            for a, w in ws.items():  # level 2's 0x406498 reaches 0x4064f8 only past its first jr ra)
                tg = image._branch_target(w, a)
                if tg is not None and tg < ad and ad - tg < 0x1000:
                    low = tg if low is None else min(low, tg)
            return low
        reach, todo = set(), [ad]  # (the code reached from ad: a jal target inside a hand-written routine's fragments,
        while todo:                # 0x4a1f38, is not the fragments before it, whose branches go back further)
            a = todo.pop()
            if a in reach or a not in ws:
                continue
            reach.add(a)
            w = ws[a]
            op = w >> 26
            t = image._branch_target(w, a)
            if t is not None:
                reach.add(a + 4)
                todo += [t] + ([] if op == 4 and (w >> 16) & 0x3ff == 0 else [a + 8])  # (b: beq zero,zero)
            elif op == 2 or (op == 0 and (w & 0x3f) == 8):  # j (its target, when in the listing) / jr: the delay slot
                reach.add(a + 4)
                if op == 2:
                    todo.append(((a + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2))
            else:
                todo.append(a + 4)
        if any((w >> 26) == 0 and (w & 0x3f) == 8 and ((w >> 21) & 31) != 31 for w in ws.values()):
            reach = set(ws)  # (a jump table's cases are not followed here: all of it, as before)
        for a, w in words(lst):
            if a not in reach:
                continue
            tg = image._branch_target(w, a)  # (bc1f / bc1t too: level 2's 0x4063a4 goes back into 0x406380's tail)
            if tg is not None and tg < ad and ad - tg < 0x1000:
                low = tg if low is None else min(low, tg)
        return low

    def with_fragments(lst):
        """A hand-written routine that calls its own code by `jalr <link>,<reg>` (0x4a1c40's `jalr a2,a3`): the code
        fragments past its end whose addresses it builds (lui / addiu) and that branch back into it (to the call's
        continuation) are part of it, the listing runs through them."""
        if not any((w >> 26) == 0 and (w & 0x3f) == 9 and ((w >> 11) & 31) != 31 for _a, w in words(lst)):
            return lst
        while True:
            lo, hi = int(lst[0][:8], 16), int(lst[-1][:8], 16)
            end = hi
            regs = {}
            for a, w in words(lst):
                op = w >> 26
                if op == 0xf:
                    regs[(w >> 16) & 31] = (w & 0xffff) << 16
                elif op == 9 and ((w >> 21) & 31) in regs:
                    v = (regs[(w >> 21) & 31] + (w & 0xffff) - ((w & 0x8000) << 1)) & 0xffffffff
                    if v > hi and v & 3 == 0 and img.in_code(v) and not img.is_function_start(v):
                        frag = image.listing(spec['image'], v)
                        back = any(lo <= t <= hi for t in (image._branch_target(x, b) for b, x in words(frag)) if t is not None)
                        if back:
                            end = max(end, int(frag[-1][:8], 16))
            if end == hi:
                return lst
            lst = image.listing(spec['image'], lo, min_end=end)

    def visit(ad):
        if ad in seen:
            return
        seen.add(ad)
        lst = image.listing(spec['image'], ad)
        low = lower_start(ad, lst)
        if low is not None:  # the listing from there, the entry a label in it (and the whole of the entry's code)
            starts[ad] = low
            lst = image.listing(spec['image'], low, min_end=int(lst[-1][:8], 16))
        lst = with_fragments(lst)
        lists[ad] = lst
        lo, hi = int(lst[0][:8], 16), int(lst[-1][:8], 16)
        found = callees(lst, lo, hi)
        if spec.get('address_taken', True):
            found += [t for t in address_taken(img, lst, lo, hi) if t not in found and not inner_entry(t)]
        for t in found:
            if t in glue or t in entry_names:
                continue
            if t in decls:
                headers.add(decls[t][2])
                g = decl_glue(decls[t][0])
                if g is None:
                    sys.exit('mkall: NO GLUE for 0x%08x: its declaration (%s, %s) has a type the registers cannot carry; '
                             'write its call in the unit\'s .glue' % (t, decls[t][0], decls[t][2]))
                glue[t] = g
                continue
            if t in stubs:
                glue[t] = '{ TODO_PORT(0x%08x, "not ported yet")(); set32(v0, 0); }' % t
                continue
            visit(t)
        order.append(ad)

    for ad, _nm in entries:
        glue.setdefault(ad, decl_glue(decls[ad][0]) or '#error the entry 0x%08x cannot be called through its declaration' % ad)
        visit(ad)
    for cb in spec.get('callbacks', []):  # functions the code reaches only by address (end functions, handlers): helpers too
        ad = int(cb, 16)
        if spec.get('_auto') and ad not in seen and inner_entry(ad):
            continue  # (a label inside a function its code branches back from: level 1's list left those out by hand)
        if ad not in decls and ad not in glue:
            visit(ad)
    names = {ad: entry_names.get(ad, '%s%06x_tr' % (prefix, ad)) for ad in order}
    for ad in order:  # (the helpers' glue is known before they are generated: they may call each other)
        if ad not in entry_names:
            glue[ad] = uniform_glue(names[ad])
    hk_file = os.path.join(tmp, 'mkall.hooks')
    with open(hk_file, 'w') as hf:  # (the hook points: the callee's address here, and the key the host's hook is set under)
        for t, k in sorted((hook_keys or {t: t for t in hook_points()}).items()):
            hf.write('%08x %08x\n' % (t, k))
    gl_file = os.path.join(tmp, 'mkall.glue')
    with open(gl_file, 'w') as gf:
        for t, s in glue.items():
            gf.write('0x%08x: %s\n' % (t, s))
    jts = {}  # the jr's targets of each function (its jump tables, computed jumps, kept continuations)
    for ad in order:
        ws = words(lists[ad])
        jts[ad] = {}
        for k, (a, w) in enumerate(ws):
            if (w >> 26) == 0 and (w & 0x3f) == 8 and ((w >> 21) & 31) != 31:  # jr <reg>
                tl = (image.jump_table(img, [x for _a, x in ws[max(0, k - 40):k]])
                      or image.jump_table_again(img, [x for _a, x in ws[:k]], (w >> 21) & 31) or image.computed_jump(img, a)
                      or image.stepped_jump(ws, a) or image.code_constants(img, ws[0][0], ws[-1][0]))
                if tl and None not in tl:
                    jts[ad][a] = tl
            elif (w >> 26) == 0 and (w & 0x3f) == 9 and ((w >> 11) & 31) != 31:  # jalr <link>,<reg>: into its own code?
                tl = image.code_constants(img, ws[0][0], ws[-1][0])  # (the fragments with_fragments took in)
                if tl:
                    jts[ad][a] = tl
    # the registers the hand-written routines pass outside the uniform ABI (tools/codegen/regflow.py)
    fns = {ad: regflow.Fn(words(lists[ad]), ad, jts[ad]) for ad in order}
    xin, export, back = regflow.exchange(fns, {ad for ad in order if ad not in entry_names})
    # the vectors passed and returned by value in one register (regflow.wide): the unit's functions with the originals of
    # the declared ports they call, and theirs, so that a port's 128-bit arguments are known at its call sites too
    allf = dict(fns)
    todo = [t for fn in fns.values() for t, _k in fn.calls.values()]
    while todo:
        t = todo.pop()
        if t in allf or not img.in_code(t):
            continue
        allf[t] = regflow.Fn(words(image.listing(spec['image'], t)), t, {})
        todo += [c for c, _k in allf[t].calls.values()]
    hin, hout, vsite = regflow.wide(allf, back=back)
    for ad in sorted(allf):  # (a declared port is called through its declaration, by hand-written code too, which fills no
        if ad in decls and (hin[ad] or ad in hout):  # exchange: the lower halves, as its types say)
            log.append('    wide: the port %08x %s: %s%s by its declaration' % (ad, decls[ad][1], sorted(hin[ad]), ', v0' if ad in hout else ''))
            hin[ad] = set()
            hout.discard(ad)
    for ad in order:  # (the others go whole through the exchange already: one whose upper half alone is the caller's, with them)
        if ad in entry_names:
            continue
        extra = {r for r in hin[ad] if not 4 <= r <= 11} - set(xin[ad])
        if extra:
            log.append('    upper: %08x %s' % (ad, sorted(extra)))
            xin[ad] = set(xin[ad]) | extra
        hin[ad] = {r for r in hin[ad] if 4 <= r <= 11}
    for ad in allf:
        hin[ad] = {r for r in hin[ad] if 4 <= r <= 11}
    for ad in order:
        if fns[ad].loops:
            log.append('    loops: %08x %s' % (ad, ' '.join('%x->%s' % (a, ','.join('%x' % c for c in cs)) for a, cs in sorted(fns[ad].loops.items()))))
            if any(t == ad for t, _k in fns[ad].calls.values()):
                sys.exit('mkall: 0x%08x loops through ra and calls itself: its jr ra cannot be told apart' % ad)
    for ad in hout:
        if ad in export:
            export[ad] = set(export[ad]) | {2}
    gen = []
    hdecls = []
    progress = Progress()
    total_parts = len(order)
    translator = InProcess()
    for part_index, ad in enumerate(order, 1):
        nm = names[ad]
        bar_width = 10
        filled = int(bar_width * (part_index - 1) / total_parts)
        bar = '■' * filled + '□' * (bar_width - filled)
        progress.write('\r%s [%d/%d] %s part %r' % (bar, part_index, total_parts, spec['image'], nm))
        xf = os.path.join(tmp, '%08x.x.json' % ad)
        with open(xf, 'w') as f:
            json.dump({'xin': sorted(xin[ad]), 'export': sorted(export[ad]), 'spdata': fns[ad].spdata,
                       'loops': {'%x' % a: c for a, c in fns[ad].loops.items()},
                       'hin': sorted(hin[ad]), 'wide_v0': ['%x' % a for a in vsite[ad]],
                       'wide': {'%x' % a: sorted(hin.get(c[0], ())) for a, c in fns[ad].calls.items() if hin.get(c[0])},
                       'sites': {'%x' % a: {'in': sorted(xin[fns[ad].calls[a][0]]), 'back': sorted(back[ad].get(a, ()))}
                                 for a in fns[ad].calls if fns[ad].calls[a][0] in xin and
                                 (xin[fns[ad].calls[a][0]] or back[ad].get(a))}}, f)
        lf = os.path.join(tmp, '%08x.s' % ad)
        with open(lf, 'w') as f:
            f.write('\n'.join(lists[ad]) + '\n')
        cmd = [sys.executable, mips2cpp.__file__, lf, '--name', nm, '--callees', gl_file, '--gp', '0x%x' % img.gp,
               '--xregs', xf, '--hooks', hk_file]
        if ad in starts:
            cmd += ['--entry', '%x' % ad]
        ws = words(lists[ad])
        for tp, th in tpoints.items():
            if ws and ws[0][0] <= tp <= ws[-1][0]:
                cmd += ['--time-point', '%x' % tp]
                headers.add(th)
        if ad in entry_names:
            cmd += ['--decl', decls[ad][0]]
            if spec.get('from_level'):  # (a copy of level 1's entry: declared by no header, here)
                hdecls.append('%s;  // orig: 0x%08x' % (decls[ad][0], ad))
        else:
            cmd += ['--uniform']
            hdecls.append(uniform_decl(nm, ad))
        for a, tl in jts[ad].items():
            cmd += ['--jt', '%x=%s' % (a, ','.join('%x' % x for x in tl))]
        rc, stdout, stderr = translator.run(cmd)
        if rc != 0:
            sys.exit('mkall: mips2cpp FAILED on 0x%08x (%s): %s' % (ad, nm, stderr[-800:]))
        code = stdout.rstrip('\n')
        errs = re.findall(r'#error.*', code)
        log.append('%08x %-28s %5d lines, %d errors' % (ad, nm, code.count('\n') + 1, len(errs)))
        log += ['    ' + e for e in errs[:6]]
        gen.append(code)
    progress.write('\n')
    progress.close()
    return gen, hdecls, log, registration(spec, order, names, entry_names, decls, export), sorted(headers)


def registration(spec, order, names, entry_names, decls, exports=None):
    """The unit's functions registered with the dispatcher (src/game/dispatch.h) under their original addresses, for the
    game's indirect calls (jalr): the helpers as they are (the uniform ABI), each entry through an adapter from the
    uniform ABI to its declaration."""
    out = []
    regs = []
    for ad in order:
        nm = names[ad]
        if ad in entry_names:
            g = decl_glue(decls[ad][0])
            if g is None:
                continue
            out.append('// orig: (helper) %s in the uniform ABI, for the dispatcher' % nm)
            out.append('static TrRet %s_dispatch(%s, %s) {' % (nm, ', '.join('uint64_t %s_in' % r for r in mips2cpp.IREGS),
                                                             ', '.join('float f%d_in' % k for k in mips2cpp.UFREGS)))
            out.append('    Q128 %s, v0;' % ', '.join(mips2cpp.IREGS))
            out.append('    float fr[32] = {};')
            out.append('    ' + ' '.join('%s.lo = %s_in;' % (r, r) for r in mips2cpp.IREGS))
            out.append('    ' + ' '.join('fr[%d] = f%d_in;' % (k, k) for k in mips2cpp.UFREGS))
            out.append('    ' + ' '.join('(void)%s;' % r for r in mips2cpp.IREGS))
            out.append('    ' + g)
            out.append('    return TrRet{v0.lo, fr[0]};')
            out.append('}')
            regs.append((ad, nm + '_dispatch'))
        else:
            regs.append((ad, nm))
    unit = re.sub(r'\W', '_', spec.get('helper_prefix', spec['image']))
    out.append('// orig: (helper) the unit\'s functions for the dispatcher (the original\'s jalr)')
    out.append('[[maybe_unused]] static const bool k_dispatch_%s = [] {' % unit.strip('_'))
    overlay = image.OVERLAY[spec['image']]
    for ad, fn in regs:  # (the core's for every overlay: kAnyOverlay; the registers each hands back)
        mask = sum(1 << r for r in (exports or {}).get(ad, ()))
        out.append('    dispatch_register_tr(0x%08xu, &%s, %s, 0x%08xu);' % (ad, fn, 'kAnyOverlay' if ad < CORE_END else str(overlay), mask))
    out.append('    return true;')
    out.append('}();')
    return out


def main():
    a = sys.argv[1:]
    spec = json.load(open(a[0]))
    spec['_glue'] = os.path.splitext(a[0])[0] + '.glue'
    tmp = a[a.index('--tmp') + 1] if '--tmp' in a else os.path.join('/tmp', 'rac3_mkall')
    os.makedirs(tmp, exist_ok=True)
    gen, hdecls, log, _reg, _headers = run(spec, tmp)
    print('\n\n'.join(gen))
    print('//@decls')
    print('\n'.join(hdecls))
    sys.stderr.write('\n'.join(log) + '\n')


if __name__ == '__main__':
    main()
