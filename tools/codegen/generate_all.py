#!/usr/bin/env python3
# usage: generate_all.py [--out ROOT] [--no-insn-comments] [--jobs N] [--only UNIT ...] [--check]
#        generate_all.py --list | --files | --code-inputs | --verify-strip
#
# The single entry point of the code generated from the game's own code (docs/architecture.md, "The generated code"):
# every machine-transliterated port, written whole from the player's game image (assets/dumps/rac3_main.bin, which the
# setup unpacks from the disc) and the committed, hand-written generator inputs (no generated file is read). The units:
#   mkall:<unit>    tools/codegen/gen_mkall.py   mips2cpp / mkall transliterations (tools/codegen/gen/mkall/<unit>.json, .glue, gen/skel/)
#   vu:world        tools/codegen/gen_world_vu.py  the 3D's VU1 micro programs (vu2cpp / vu2cpp_fast, from the core's MPG data)
#   fold:levels     engine/tools/codegen/fold_levels.py  the functions the levels repeat written once, made from their units when
#                   every other unit is there (engine docs/codegen.md): what is compiled; the units stay, tools/vu0local reads them
#   map:levels      tools/codegen/gen_level_table.py  the levels' address maps (src/game/level_map.h; tools/codegen/level_map.py)
#
# --out ROOT          write ROOT/src/... (default assets/generated: the generated files are never in the repository), and
#                     ROOT/src/generated_sources.cmake: the list of the files and the fingerprint of the generators and of
#                     the headers they read, which src/game/CMakeLists.txt checks (only when every unit is generated)
# --no-insn-comments  without the comments that carry the original instruction (the setup's): the code is the same
# --jobs N            units run in parallel (default 4)
# --check             generate into a temporary root and compare with ROOT's files, byte for byte (exit 1 on a difference):
#                     whether the generated code in ROOT is what the generators make now
# --verify-strip      generate twice, with and without the instruction comments, and check that every file is the same
#                     C++ token for token once its comments are gone (g++ -fpreprocessed -E: the compiler's own comment
#                     removal), i.e. that --no-insn-comments compiles to the same object code
# --list / --files    the units / every generated file (paths under src/, as in the repository's tree), nothing generated
#                     (tools/git-hooks/pre-commit refuses to commit those paths)
# --code-inputs       the fingerprint of the generated code's inputs, then the files CMake watches (those inputs and every
#                     header of src/game/), one per line
# Environment: RAC3_ASSETS (default assets/): the game image (tools/codegen/image.py).
import concurrent.futures
import filecmp
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
W = os.path.abspath(os.path.join(HERE, '..', '..'))
LIST = 'src/generated_sources.cmake'
FOLD = os.path.join(W, 'engine', 'tools', 'codegen', 'fold_levels.py')
FOLD_PARTS = 24
# The generated code's inputs: the generators and their committed inputs (not their .md documentation), and the headers of src/game/ with an `orig:` or
# a `time point:` line, the lines the generators read there (mkall.py: the entries' signatures, the callees' glue, the
# time points). (The game image they also read is the setup's own step.) A header with neither is not an input: mkall.py
# looks at nothing else, so a hand port's header (its declarations without `orig:`, the addresses on its definitions in
# the .cpp) changes nothing they make and asks for no regeneration. CMake still reconfigures when any header of
# src/game/ changes (one may gain such a line): --code-inputs lists them all after the fingerprint.
CODE_INPUTS = ['tools/codegen/**/*', 'engine/tools/codegen/**/*']
HEADERS = 'src/game/**/*.h'
HEADER_MARKER = re.compile(rb'orig(?:\(\w+\))?:\s*0x[0-9a-fA-F]|time point:\s*0x[0-9a-fA-F]')


def units():
    """{unit: [generated files, relative to the root: src/...]}"""
    out = {}
    sys.path.insert(0, HERE)
    import gen_mkall
    for u in gen_mkall.units():
        out['mkall:' + u] = gen_mkall.files_of(u)
    import gen_world_vu
    out['vu:world'] = gen_world_vu.files()
    import gen_level_table
    out['map:levels'] = gen_level_table.files()
    out['fold:levels'] = ['src/game/level/fold/' + f for f in
                          ['fold.h', 'fold_select.cpp'] + ['fold_shared%d.cpp' % i for i in range(FOLD_PARTS)] + ['fold_level%d.cpp' % n for n in level_numbers()]]
    return out


def level_numbers():
    sys.path.insert(0, HERE)
    import level_unit
    return [1] + list(level_unit.LEVELS)


def _files(pat):
    out = set()
    for p in glob.glob(os.path.join(W, pat), recursive=True):
        if os.path.isfile(p) and '__pycache__' not in p.split(os.sep) and not p.endswith('.pyc'):
            out.add(os.path.relpath(p, W).replace(os.sep, '/'))
    return out


def input_files():
    """The files the fingerprint covers: the generators' own, and the headers with a line they read."""
    files = set()
    for pat in CODE_INPUTS:
        files |= {f for f in _files(pat) if not f.endswith('.md')}  # (the generators' documentation: not read)
    files |= {h for h in _files(HEADERS) if HEADER_MARKER.search(open(os.path.join(W, h), 'rb').read())}
    return sorted(files)


def watched_files():
    """The files whose change reconfigures the build (CMake): the inputs, and every header of src/game/."""
    return sorted(set(input_files()) | _files(HEADERS))


def fingerprint():
    h = hashlib.sha256()
    for rel in input_files():  # (the path always with /: the same fingerprint on every system)
        h.update(rel.encode() + b'\0' + open(os.path.join(W, rel), 'rb').read() + b'\0')
    return h.hexdigest()


def write_list(root, us):
    sys.path[:0] = [HERE, os.path.dirname(FOLD)]
    import gen_common
    rel = [f[len('src/'):] for fs in us.values() for f in fs]
    gen_common.write_if_changed(os.path.join(root, LIST),
                                '# Written by tools/codegen/generate_all.py (./setup.sh) with the generated code: do not edit.\n'
                                'set(RAC3_CODEGEN_FINGERPRINT "%s")\n' % fingerprint() +
                                'set(RAC3_GENERATED_SOURCES\n' + ''.join('    %s\n' % f for f in rel) + ')\n')
    # files of an earlier generation that the generators no longer make
    keep = {os.path.normpath(os.path.join(root, f)) for fs in us.values() for f in fs}
    for p in glob.glob(os.path.join(root, 'src', 'game', '**', '*'), recursive=True):
        if os.path.isfile(p) and p.endswith(('.cpp', '.h')) and os.path.normpath(p) not in keep:
            os.remove(p)


FOLD_JOBS = [1]  # (the fold runs alone, after the others: on --jobs processes, fold_levels.py --jobs)


def command(unit, root, strip, tmp):
    kind, name = unit.split(':', 1)
    if kind == 'fold':
        level = os.path.join(root, 'src', 'game', 'level')
        return [sys.executable, FOLD, '--ns', 'rac3', '--out', os.path.join(level, 'fold'), '--parts', str(FOLD_PARTS), '--math', os.path.join(HERE, 'gen', 'math.txt'),
                '--jobs', str(FOLD_JOBS[0])] + \
               ['%d=%s' % (n, os.path.join(level, 'level%d.cpp' % n)) for n in level_numbers()]
    if kind == 'mkall':
        return [sys.executable, os.path.join(HERE, 'gen_mkall.py'), 'gen', name, '--out', root, '--tmp', tmp] + (['--no-insn-comments'] if strip else [])
    if kind == 'vu':
        return [sys.executable, os.path.join(HERE, 'gen_world_vu.py'), 'gen', '--out', root]
    if kind == 'map':
        return [sys.executable, os.path.join(HERE, 'gen_level_table.py'), 'gen', '--out', root, '--jobs', str(FOLD_JOBS[0])]
    raise SystemExit('unknown unit ' + unit)


def run_unit(unit, root, strip, tmpbase):
    tmp = os.path.join(tmpbase, unit.replace(':', '_'))
    os.makedirs(tmp, exist_ok=True)
    t0 = time.time()
    r = subprocess.run(command(unit, root, strip, tmp), capture_output=True, text=True, cwd=W)
    return unit, r.returncode, time.time() - t0, (r.stderr or r.stdout)[-1500:]


def run_all(sel, root, strip, tmpbase, jobs):
    last = [u for u in sel if u.startswith('fold:')]  # (made from the others' files)
    if last and len(sel) > len(last):
        failed = run_all([u for u in sel if u not in last], root, strip, tmpbase, jobs)
        return failed or run_all(last, root, strip, tmpbase, jobs)
    failed = []
    # (the longest first, so that none of them is left alone at the end: the levels' maps, about 3 minutes, then the levels)
    sel = sorted(sel, key=lambda u: 0 if u == 'map:levels' else 1 if u.startswith('mkall:level') else 2)
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        for f in concurrent.futures.as_completed([ex.submit(run_unit, u, root, strip, tmpbase) for u in sel]):
            unit, rc, dt, err = f.result()
            print('%-34s %s %6.1f s' % (unit, 'ok  ' if rc == 0 else 'FAIL', dt), flush=True)
            if rc:
                failed.append(unit)
                print('   ' + err.replace('\n', '\n   '))
    return failed


def _tokens(path):
    r = subprocess.run(['g++', '-fpreprocessed', '-E', '-P', '-x', 'c++', path], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('g++ -fpreprocessed failed on %s: %s' % (path, r.stderr[-400:]))
    return r.stdout.split()


def verify_strip(sel, us, jobs):
    tmp = tempfile.mkdtemp(prefix='rac3_genstrip_')
    roots = {False: os.path.join(tmp, 'full'), True: os.path.join(tmp, 'stripped')}
    for strip, root in roots.items():
        if run_all(sel, root, strip, os.path.join(tmp, 'work'), jobs):
            return 1
    same = differ = 0
    for u in sel:
        for f in us[u]:
            if _tokens(os.path.join(roots[False], f)) == _tokens(os.path.join(roots[True], f)):
                same += 1
            else:
                differ += 1
                print('TOKENS DIFFER', f)
    print('verify-strip: %d files the same C++ without their instruction comments, %d differ' % (same, differ))
    shutil.rmtree(tmp, ignore_errors=True)
    return 1 if differ else 0


def main():
    a = sys.argv[1:]
    known = ('--out', '--no-insn-comments', '--jobs', '--only', '--check', '--verify-strip', '--list', '--files', '--code-inputs')
    bad = [x for x in a if x.startswith('-') and x not in known]
    if bad:  # (nothing generated for an option unknown: --help rewrote the player's files)
        sys.exit('generate_all: %s: not an option; see the top of this file' % ' '.join(bad))
    opt = lambda k, dflt=None: a[a.index(k) + 1] if k in a else dflt
    us = units()
    if '--list' in a:
        for u, fs in us.items():
            print(u, ' '.join(fs))
        return
    if '--files' in a:
        for fs in us.values():
            for f in fs:
                print(f)
        return
    if '--code-inputs' in a:
        print(fingerprint())
        for f in watched_files():
            print(os.path.join(W, f))
        return
    only = []
    if '--only' in a:
        i = a.index('--only') + 1
        while i < len(a) and not a[i].startswith('--'):
            only.append(a[i])
            i += 1
    sel = [u for u in us if not only or u in only or u.split(':')[0] in only]
    jobs = int(opt('--jobs', '4'))
    FOLD_JOBS[0] = jobs
    if '--verify-strip' in a:
        sys.exit(verify_strip(sel, us, jobs))
    strip = '--no-insn-comments' in a
    out = os.path.abspath(opt('--out', os.path.join(W, 'assets', 'generated')))
    if os.path.realpath(os.path.join(out, 'src')) == os.path.realpath(os.path.join(W, 'src')):
        sys.exit('generate_all: --out %s would write into the repository\'s src/: the generated code lives in assets/generated' % out)
    tmpbase = tempfile.mkdtemp(prefix='rac3_gen_')
    root = os.path.join(tmpbase, 'root') if '--check' in a else out
    t0 = time.time()
    failed = run_all(sel, root, strip, tmpbase, jobs)
    nfiles = sum(len(us[u]) for u in sel)
    print('%d units, %d files, %.1f s%s' % (len(sel), nfiles, time.time() - t0, '' if not failed else ', FAILED: ' + ' '.join(failed)))
    rc = 1 if failed else 0
    if '--check' in a:
        same = diff = 0
        for u in sel:
            for f in us[u]:
                g, c = os.path.join(root, f), os.path.join(out, f)
                if not os.path.exists(c) or not filecmp.cmp(g, c, shallow=False):
                    diff += 1
                    print('DIFFERS', f)
                else:
                    same += 1
        print('check: %d identical, %d differ' % (same, diff))
        rc = rc or (1 if diff else 0)
    elif not failed and not only:
        write_list(root, us)
    shutil.rmtree(tmpbase, ignore_errors=True)
    sys.exit(rc)


if __name__ == '__main__':
    main()
