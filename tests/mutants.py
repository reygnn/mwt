#!/usr/bin/env python3
"""Does a test fail when the code is broken? Each entry of tests/mutants.json
is one small change, by its text, to a module make check tests headless:
"file" names it, vt.c when it is left out. Each is built, as make check builds
them, with the tests of that module, which must fail:

    vt.c                        test_vt, test_reflow, fuzz_regress
    paste.c                     test_paste, test_sel, test_link, test_shell
    input.c, sel.c, link.c,     test_input, test_sel, test_link, test_shell,
    shell.c, util.c, rc.c,      test_util, test_rc, test_box, test_look
    box.c, look.c

A change to vt.c breaks one rule of docs/RESIZE.md (RESIZE.md A7), or one row
of its 2.10, or one of the VT core's in docs/RULES.md 2.9, and its name begins
with the rule. A change to another module breaks a rule of docs/RULES.md (CHECK2), and
its name begins with that rule, or several joined by "/".

Fails for a change that the tests pass, for one whose text is not in its file
exactly once (the file moved on: write it anew), for one that does not build,
for a rule of RESIZE.md section 2 or of RULES.md section 2 that no change
breaks, and for a change to a module whose name begins with no rule of that
module (CHECK3).

    tests/mutants.py              all of them, MUTANTS_JOBS at once (nproc / 2)
    tests/mutants.py J7 "2.10"    only those whose name starts so
    tests/mutants.py -f sel.c     only those of a file (twice for more)
    tests/mutants.py -c           only those of the modules changed since the
                                  branch left main, committed or not (make
                                  mutants; ALL=1 for all, as make evil runs);
                                  MUTANTS_BASE for another branch than main
    tests/mutants.py -d J7        print their diffs, run nothing
    MUTANTS_JSON=x.json ...       another list; the coverage then only for its files

An entry with "run" is for what only a compositor shows (tests/mutants-ui.json,
make mutants-ui): mwt is built, with "cflags" if given, in a copy of the whole
tree, and each command of "run" is run there by the shell; one must fail. It
names no rule and counts for no coverage. Each command is first run once
without a change, with each "cflags" used, and must pass: else every mutant
would look caught."""
import concurrent.futures, difflib, glob, json, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from a7 import module_rules, rules  # noqa: E402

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
    'look.c': ['test_look'],
    'mwt.c': [],
}
ARGS = {'fuzz_regress': REGRESS}


def run(m, src):
    """One mutant: 'caught', 'SURVIVES', or why it could not be tried. Built by
    the Makefile in a copy of the sources, so the flags are make check's."""
    f = m.get('file', 'vt.c')
    if 'run' in m:
        return run_ui(m, src)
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


def run_ui(m, src):
    """A mutant for the black-box tests: the tree copied, mwt built, the
    commands of "run" run until one fails."""
    f = m['file']
    work = tempfile.mkdtemp(prefix='mwt-mutant-ui-')
    try:
        tree = work + '/mwt'
        shutil.copytree(SRC, tree, symlinks=True,
                        ignore=shutil.ignore_patterns('.git', 'build', '*.o'))
        open(os.path.join(tree, f), 'w').write(src.replace(m['old'], m['new']))
        env = dict(os.environ)
        if m.get('cflags'):
            env['CFLAGS'] = m['cflags']
        subprocess.run(['make', '-s', 'clean'], cwd=tree, capture_output=True)
        r = subprocess.run(['make', '-s', 'mwt'], cwd=tree, capture_output=True, text=True, env=env)
        if r.returncode:
            return 'DOES NOT BUILD', r.stdout + r.stderr
        res = []
        for cmd in m['run']:
            try:
                r = subprocess.run(cmd, shell=True, cwd=tree, capture_output=True, timeout=900)
                res.append('%s %s' % (cmd, 'fails' if r.returncode else 'passes'))
                if r.returncode:
                    break
            except subprocess.TimeoutExpired:
                res.append(cmd + ' times out')
                break
        return ('SURVIVES' if all(x.endswith('passes') for x in res) else 'caught'), ', '.join(res)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def rule_of(name):
    """The rules a mutant's name begins with: "E4/J3d DCH ..." gives E4 and J3d."""
    head = name.split(' ')[0]
    return set(head.split('/')) if re.fullmatch(r'[A-Z]+\d+[a-z]?(/[A-Z]+\d+[a-z]?)*', head) else set()


def makefile_deps(text):
    """Each rule's target and the files it is built from, as the Makefile names
    them, with its plain variables expanded: $(VERSION_H) is version.h too."""
    var, deps = {}, {}
    for line in text.splitlines():
        m = re.match(r'^(\w+)\s*=\s*(.*)$', line)
        if m:
            var[m.group(1)] = m.group(2)
            continue
        m = re.match(r'^([\w.]+):(.*)$', line)
        if m:
            deps[m.group(1)] = m.group(2)

    def expand(s):
        return re.sub(r'\$\((\w+)\)', lambda v: expand(var.get(v.group(1), '')), s)
    return {t: {w for w in expand(d).split() if '$' not in w} for t, d in deps.items()}


def modules_for(names, makefile):
    """The modules whose tests are built from one of the files named: a
    change to vt.h also takes sel, link, input."""
    deps = makefile_deps(makefile)
    out = set()
    for f, tests in TESTS.items():
        own = {f}.union(*(deps.get(t, set()) for t in tests))
        if f == 'vt.c' and any(n.startswith('tests/fuzz-regress/') for n in names):
            own |= set(names)
        if set(names) & own:
            out.add(f)
    return out


def changed_files():
    """The modules whose tests are built from a file that differs from where
    HEAD left main, the working tree included, or whose mutants differ; all of
    them without git or when the tools that build and run them changed."""
    def git(*a):
        r = subprocess.run(['git'] + list(a), cwd=SRC, capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else None
    base = git('merge-base', os.environ.get('MUTANTS_BASE') or 'main', 'HEAD')
    names = base is not None and git('diff', '--name-only', base.strip())
    if names is None or names is False:
        return sorted(TESTS)
    names = set(names.split()) | set((git('ls-files', '--others', '--exclude-standard') or '').split())
    if names & {'Makefile', 'tests/mutants.py', 'tests/a7.py'}:
        return sorted(TESTS)
    out = modules_for(names, open(os.path.join(SRC, 'Makefile'), encoding='utf-8').read())
    if 'tests/mutants.json' in names:
        old = git('show', base.strip() + ':tests/mutants.json')
        was = {json.dumps(m, sort_keys=True) for m in json.loads(old)} if old else set()
        now = json.load(open(os.path.join(HERE, 'mutants.json'), encoding='utf-8'))
        out |= {m.get('file', 'vt.c') for m in now if json.dumps(m, sort_keys=True) not in was}
    return sorted(out & set(TESTS))


def main():
    args = sys.argv[1:]
    diff_only = bool(args) and args[0] == '-d'
    if diff_only:
        args = args[1:]
    files = []
    while len(args) >= 2 and args[0] == '-f':
        files.append(args[1])
        args = args[2:]
    changed = bool(args) and args[0] == '-c'
    if changed:
        args = args[1:]
        files = changed_files()
        print('mutants: the modules changed since %s: %s' % (os.environ.get('MUTANTS_BASE') or 'main',
                                                          ' '.join(files) or 'none'))
        if not files:
            files = ['-']  # none to run; the coverage below still counts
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
    if not only:
        listed = set(m.get('file', 'vt.c') for m in M) if os.environ.get('MUTANTS_JSON') else set(TESTS)
        mods = module_rules()
        for f in sorted(listed):
            broken = set().union(*(rule_of(m['name']) for m in M if m.get('file', 'vt.c') == f))
            want = [r for r, mod in mods if mod + '.c' == f or (f == 'vt.c' and mod == 'vt')]
            if f == 'mwt.c':
                continue
            for r in (rules() if f == 'vt.c' else []) + want:
                if r not in broken:
                    print('mutants: no change breaks %s' % r)
                    bad += 1
    own = {}
    for r, mod in module_rules():
        own.setdefault(mod + '.c', set()).add(r)
    for m in M:
        f = m.get('file', 'vt.c')
        if f != 'vt.c' and 'run' not in m and not rule_of(m['name']) & own.get(f, set()):
            print('mutants: %s: %s names no rule of %s (CHECK3)' % (f, m['name'], f[:-2]))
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

    base = sorted(set((cmd, m.get('cflags', '')) for m in todo if 'run' in m for cmd in m['run']))
    for cmd, cflags in base:
        f = next(m['file'] for m in todo if 'run' in m)
        verdict, how = run_ui({'file': f, 'old': '', 'new': '', 'run': [cmd], 'cflags': cflags}, srcs[f])
        print('%-8s without a change%s: %s' % ('ok' if verdict == 'SURVIVES' else 'BASELINE',
                                               ' (%s)' % cflags if cflags else '', how), flush=True)
        if verdict != 'SURVIVES':
            bad += 1
    if bad and base:
        print('mutants: a test fails without a change, so its mutants prove nothing')
        sys.exit(1)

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
