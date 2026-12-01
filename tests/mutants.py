#!/usr/bin/env python3
"""Does a test fail when the code is broken? Each entry of tests/mutants.json
is one small change, by its text, to a module make check tests headless:
"file" names it, vt.c when it is left out. Each is built, as make check builds
them, with the tests of that module, which must fail:

    vt.c                        test_vt, test_reflow, fuzz_regress
    paste.c                     test_paste, test_sel, test_link, test_shell
    input.c, sel.c, link.c,     test_input, test_sel, test_link, test_shell,
    shell.c, util.c, rc.c,      test_util, test_rc, test_box
    box.c

A change to vt.c breaks one rule of docs/RESIZE.md (RESIZE.md A7), or one row
of its 2.10, and its name begins with the rule. A change to another module
breaks what a function of its header promises; the function is the one its
text is in.

Fails for a change that the tests pass, for one whose text is not in its file
exactly once (the file moved on: write it anew), for one that does not build,
for a rule of RESIZE.md section 2 that no change breaks, and for a function of
a module's header that no change is in.

    tests/mutants.py              all of them, MUTANTS_JOBS at once (nproc / 2)
    tests/mutants.py J7 "2.10"    only those whose name starts so
    tests/mutants.py -f sel.c     only those of a file (twice for more)
    tests/mutants.py -d J7        print their diffs, run nothing
    MUTANTS_JSON=x.json ...       another list; the coverage then only for its files"""
import concurrent.futures, difflib, glob, json, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from a7 import rules  # noqa: E402

REGRESS = sorted(os.path.join(SRC, 'tests/fuzz-regress', f)
                 for f in os.listdir(os.path.join(SRC, 'tests/fuzz-regress')))
TESTS = {
    'vt.c': ['test_vt', 'test_reflow', 'fuzz_regress'],
    'paste.c': ['test_paste', 'test_sel', 'test_link', 'test_shell'],
    'input.c': ['test_input'],
    'sel.c': ['test_sel'],
    'link.c': ['test_link'],
    'shell.c': ['test_shell'],
    'util.c': ['test_util'],
    'rc.c': ['test_rc'],
    'box.c': ['test_box'],
}
ARGS = {'fuzz_regress': REGRESS}


def run(m, src):
    """One mutant: 'caught', 'SURVIVES', or why it could not be tried. Built by
    the Makefile in a copy of the sources, so the flags are make check's."""
    f = m.get('file', 'vt.c')
    work = tempfile.mkdtemp(prefix='mwt-mutant-')
    try:
        os.makedirs(work + '/tests')
        os.makedirs(work + '/build')
        for p in glob.glob(SRC + '/*.[ch]') + [SRC + '/Makefile', SRC + '/tests/fuzz_vt.c']:
            shutil.copy(p, work + p[len(SRC):])
        open(os.path.join(work, f), 'w').write(src.replace(m['old'], m['new']))
        r = subprocess.run(['make', '-s'] + TESTS[f], cwd=work, capture_output=True, text=True)
        if r.returncode:
            return 'DOES NOT BUILD', r.stdout + r.stderr
        res = []
        for t in TESTS[f]:
            try:
                r = subprocess.run(['./' + t] + ARGS.get(t, []), cwd=work, capture_output=True,
                                   timeout=600)
                res.append('%s %s' % (t, 'fails' if r.returncode else 'passes'))
                if r.returncode:
                    break  # caught: the rest need not run
            except subprocess.TimeoutExpired:
                res.append(t + ' times out')
                break
        return ('SURVIVES' if all(x.endswith('passes') for x in res) else 'caught'), ', '.join(res)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def rule_of(name):
    """The rules a mutant's name begins with: "E4/J3d DCH ..." gives E4 and J3d."""
    head = name.split(' ')[0]
    return set(head.split('/')) if re.fullmatch(r'[A-Z]\d+[a-z]?(/[A-Z]\d+[a-z]?)*', head) else set()


def declared(header):
    """The functions a header declares: comments, the preprocessor, bodies of
    structs and enums and typedefs out, then each statement with a call shape."""
    t = re.sub(r'/\*.*?\*/|//[^\n]*', ' ', header, flags=re.S)
    t = re.sub(r'^\s*#.*?(?<!\\)$', ' ', t, flags=re.M | re.S)
    while True:
        u = re.sub(r'\{[^{}]*\}', ' ', t)
        if u == t:
            break
        t = u
    out = []
    for s in t.split(';'):
        s = s.strip()
        m = re.match(r'(?:[\w\s\*]+?)\b(\w+)\s*\(', s)
        if m and not s.startswith(('typedef', 'extern')):
            out.append(m.group(1))
    return out


def functions(src):
    """(name, first line, last line) of each function defined at the left edge,
    its body from a line '{' to a line '}'."""
    lines = src.split('\n')
    out = []
    i = 0
    while i < len(lines):
        m = re.match(r'(?:static\s+|inline\s+|__attribute__\(\(.*?\)\)\s*)*[A-Za-z_][\w \t\*]*?\b(\w+)\(',
                     lines[i])
        if m and not lines[i].rstrip().endswith(';'):
            j = i
            while j < len(lines) and lines[j] != '{' and not lines[j].rstrip().endswith(';'):
                j += 1
            if j < len(lines) and lines[j] == '{':
                k = j
                while k < len(lines) and lines[k] != '}':
                    k += 1
                out.append((m.group(1), i, k))
                i = k
        i += 1
    return out


def function_of(src, old):
    line = src[:src.find(old)].count('\n')
    for name, a, b in functions(src):
        if a <= line <= b:
            return name
    return None


def main():
    args = sys.argv[1:]
    diff_only = bool(args) and args[0] == '-d'
    if diff_only:
        args = args[1:]
    files = []
    while len(args) >= 2 and args[0] == '-f':
        files.append(args[1])
        args = args[2:]
    only = args
    path = os.environ.get('MUTANTS_JSON') or os.path.join(HERE, 'mutants.json')
    M = json.load(open(path, encoding='utf-8'))
    for m in M:
        if m.get('file', 'vt.c') not in TESTS:
            sys.exit('mutants: no tests known for %s (%s)' % (m['file'], m['name']))
    srcs = {f: open(os.path.join(SRC, f), encoding='utf-8').read() for f in TESTS}
    bad = 0

    names = [m['name'] for m in M]
    for n in sorted(set(x for x in names if names.count(x) > 1)):
        print('mutants: twice in mutants.json: %s' % n)
        bad += 1
    if not only and not files:
        listed = set(m.get('file', 'vt.c') for m in M) if os.environ.get('MUTANTS_JSON') else set(TESTS)
        if 'vt.c' in listed:
            broken = set().union(*(rule_of(m['name']) for m in M if m.get('file', 'vt.c') == 'vt.c'))
            for r in rules():
                if r not in broken:
                    print('mutants: no change breaks %s' % r)
                    bad += 1
        for f in sorted(listed - {'vt.c'}):
            hit = set(function_of(srcs[f], m['old']) for m in M
                      if m.get('file') == f and srcs[f].count(m['old']) == 1)
            h = open(os.path.join(SRC, f[:-2] + '.h'), encoding='utf-8').read()
            for fn in declared(h):
                if fn not in hit:
                    print('mutants: no change in %s (%s)' % (fn, f))
                    bad += 1

    todo = []
    for m in M:
        f = m.get('file', 'vt.c')
        if files and f not in files:
            continue
        if only and not any(m['name'].startswith(o) for o in only):
            continue
        src = srcs[f]
        if src.count(m['old']) != 1:
            print('NO LONGER APPLIES  %s (its text is in %s %d times)' % (m['name'], f, src.count(m['old'])))
            bad += 1
            continue
        if diff_only:
            new = src.replace(m['old'], m['new'])
            print('# ' + m['name'])
            sys.stdout.writelines(difflib.unified_diff(
                src.splitlines(True), new.splitlines(True), 'a/' + f, 'b/' + f, n=2))
            continue
        todo.append(m)
    if diff_only:
        sys.exit(1 if bad else 0)

    caught = 0
    jobs = int(os.environ.get('MUTANTS_JOBS') or max(1, (os.cpu_count() or 2) // 2))
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        futs = {ex.submit(run, m, srcs[m.get('file', 'vt.c')]): m for m in todo}
        for fut in concurrent.futures.as_completed(futs):
            verdict, how = fut.result()
            m = futs[fut]
            name = m['name'] if m.get('file', 'vt.c') == 'vt.c' else '%s: %s' % (m['file'], m['name'])
            if verdict == 'DOES NOT BUILD':
                errs = [l for l in how.split('\n') if 'error' in l] or how.strip().split('\n')
                how = errs[0][:200]
            print('%-8s %s: %s' % (verdict, name, how), flush=True)
            caught += verdict == 'caught'
    bad += len(todo) - caught
    print('mutants: %d of %d caught%s' % (caught, len(todo), ', failed' if bad else ''))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
