#!/usr/bin/env python3
"""Does a test fail when the code is broken? Each entry of tests/mutants.json
is one small change, by its text, to a module make check tests headless:
"file" names it, vt.c when it is left out. Each is built, as make check builds
them, with the tests of that module, which must fail:

    vt.c                        test_vt, test_resize, fuzz_regress
    vt.h                        test_vt
    paste.c                     test_paste, test_sel, test_shell
    input.c, sel.c,             test_input, test_sel, test_shell,
    shell.c, util.c, box.c,     test_util, test_box, test_look
    look.c, look.h
    draw.c                      test_draw

A change to vt.c breaks one rule of docs/RESIZE.md (RESIZE.md A7), or one row
of its 2.9, or one of the VT core's in docs/RULES.md 2.9, and its name begins
with the rule. A change to another module breaks a rule of docs/RULES.md (CHECK2), and
its name begins with that rule, or several joined by "/".

A change has its place by its text ("old"): where that is in the file as
written. Where it is not, white space apart counts: a line wrapped or indented
anew keeps its mutants (place()). Text that changed otherwise is written anew.

Fails for a change that the tests pass, for one whose text is not in its file
exactly once (the file moved on: write it anew), for one that does not build,
for a rule of RESIZE.md section 2 or of RULES.md section 2 that no change
breaks, and for a change to a module whose name begins with no rule of that
module (CHECK3).

    tests/mutants.py              all of them, MUTANTS_JOBS at once (nproc / 2)
    tests/mutants.py J7 "2.9"     only those whose name starts so
    tests/mutants.py -f sel.c     only those of a file (twice for more)
    tests/mutants.py -c           only those of the modules changed since the
                                  branch left main, committed or not, and of
                                  tests/mutants-ui.json those ui_selected()
                                  takes (make mutants, make mutants-ui, make
                                  evil; ALL=1 for all); MUTANTS_BASE for
                                  another branch than main
    tests/mutants.py -d J7        print their diffs, run nothing
    tests/mutants.py -a           make check: that each entry of mutants.json
                                  and mutants-ui.json has its place once and
                                  changes its file; builds and runs nothing
                                  (RULES.md CHECK9)
    MUTANTS_JSON=x.json ...       another list; the coverage then only for its files

An entry with "run" is for what only a compositor shows (tests/mutants-ui.json,
make mutants-ui): mwt is built, with "cflags" if given, in a copy of the whole
tree, and each command of "run" is run there by the shell; one must fail. It
names no rule and counts for no coverage. Each command is first run once
without a change, with each "cflags" used, and must pass: else every mutant
would look caught. Those runs go through; a mutant's test ends at its first
failed check (MWT_FAIL_FAST)."""
import concurrent.futures, difflib, glob, json, os, re, shutil, signal, subprocess, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from a7 import module_rules, rules  # noqa: E402

REGRESS = sorted(os.path.join(SRC, 'tests/fuzz-regress', f)
                 for f in os.listdir(os.path.join(SRC, 'tests/fuzz-regress')))
TESTS = {
    'vt.c': ['test_vt', 'test_resize', 'fuzz_regress'],
    'vt.h': ['test_vt'],  # the marks what draws takes inline (VT44)
    'paste.c': ['test_paste', 'test_sel', 'test_shell'],
    'input.c': ['test_input'],
    'sel.c': ['test_sel'],
    'shell.c': ['test_shell'],
    'util.c': ['test_util'],
    'box.c': ['test_box'],
    'look.c': ['test_look'],
    'look.h': ['test_look'],  # what draw_row() takes inline (look.h)
    'draw.c': ['test_draw'],
    'mwt.c': [],
}
ARGS = {'fuzz_regress': REGRESS}


BASE = None  # the sources with every test built once, which each mutant copies


def place(src, old):
    """Where a mutant's text is in its file, as (first, end) of each place,
    and whether as written. Where it is nowhere as written, each run of white
    space inside it stands for any run of white space, never for none, and
    white space at an end for white space or the file's end there, which the
    place leaves out: a line wrapped or indented anew is still the same code,
    and no part of a longer word is."""
    if not old:
        return [], True
    at, i = [], src.find(old)
    while i >= 0:
        at.append((i, i + len(old)))
        i = src.find(old, i + len(old))
    if at or not old.split():
        return at, True
    apart = r'\s+'.join(re.escape(w) for w in old.split())
    if old[0].isspace():
        apart = r'(?<!\S)' + apart
    if old[-1].isspace():
        apart += r'(?!\S)'
    return [m.span() for m in re.finditer(apart, src)], False


def mutate(src, m):
    """The file with the mutant's change at its one place (place()). At a place
    found white space apart, the new text goes in without the white space at
    its ends: the file keeps its own there, as place() left it out."""
    if not m['old']:
        return src  # the run without a change
    at, written = place(src, m['old'])
    (a, b), = at
    new = m['new']
    if not written:
        new = new.strip()
    return src[:a] + new + src[b:]


def build_base(tests):
    """A copy of the sources with tests built by the Makefile, as make check
    builds them: a mutant's copy then builds only the objects its change
    touches, and links."""
    global BASE
    BASE = tempfile.mkdtemp(prefix='mwt-mutant-base-')
    os.makedirs(BASE + '/tests')
    os.makedirs(BASE + '/build')
    for p in glob.glob(SRC + '/*.[ch]') + [SRC + '/Makefile', SRC + '/tests/fuzz_vt.c',
                                           SRC + '/tests/drawsim.h']:
        shutil.copy2(p, BASE + p[len(SRC):])
    r = subprocess.run(['make', '-s'] + sorted(tests), cwd=BASE, capture_output=True, text=True)
    if r.returncode:
        sys.exit('mutants: the tests do not build without a change:\n' + r.stdout + r.stderr)


def run(m, src):
    """One mutant: 'caught', 'SURVIVES', or why it could not be tried. Built by
    the Makefile in a copy of BASE, so the flags are make check's; the changed
    file is newer than the objects there, so make builds what it touches."""
    f = m.get('file', 'vt.c')
    if 'run' in m:
        return run_ui(m, src)
    work = tempfile.mkdtemp(prefix='mwt-mutant-')
    try:
        shutil.copytree(BASE, work, dirs_exist_ok=True)  # copy2: times kept
        open(os.path.join(work, f), 'w').write(mutate(src, m))
        r = subprocess.run(['make', '-s'] + TESTS[f], cwd=work, capture_output=True, text=True)
        if r.returncode:
            return 'DOES NOT BUILD', r.stdout + r.stderr
        res = []
        os.makedirs(work + '/tmp')
        env = dict(os.environ, TMPDIR=work + '/tmp')  # what a test ended early leaves goes too
        for t in TESTS[f]:
            rc = first_fail(['./' + t] + ARGS.get(t, []), work, env, 600)
            res.append('%s %s' % (t, 'times out' if rc is None else 'fails' if rc else 'passes'))
            if rc != 0:
                break  # caught: the rest need not run
        return ('SURVIVES' if all(x.endswith('passes') for x in res) else 'caught'), ', '.join(res)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def first_fail(cmd, cwd, env, timeout):
    """Runs cmd to its end, or until a line of its output says FAIL, as every
    test of make check writes one for a check that fails: a mutant is caught
    by one. 1 then, else its exit status; None when it times out."""
    p = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         start_new_session=True)

    def kill():
        try:
            os.killpg(p.pid, signal.SIGKILL)  # with what it started
        except ProcessLookupError:
            pass
    timer = threading.Timer(timeout, kill)
    timer.start()
    try:
        for line in p.stdout:
            if b'FAIL' in line:
                kill()
                p.wait()
                return 1
        rc = p.wait()
        return None if rc == -signal.SIGKILL and not timer.is_alive() else rc
    finally:
        timer.cancel()
        p.stdout.close()


def ui_env(tree, env, cflags=None):
    """What a UI mutant's build and tests run with: the mwt of its own tree,
    whatever MWT the caller has set (tests/headless.sh keeps one), and no
    MWT_FAIL_FAST of the caller's."""
    env = dict(env, MWT=os.path.join(tree, 'mwt'))
    env.pop('MWT_FAIL_FAST', None)
    if cflags:
        env['CFLAGS'] = cflags
    return env


def run_ui(m, src, fast=True):
    """A mutant for the black-box tests: the tree copied, mwt built, the
    commands of "run" run until one fails. With fast, MWT_FAIL_FAST ends a
    test at its first failed check: a mutant is caught by one. The run
    without a change goes through, to show every check passes."""
    f = m['file']
    work = tempfile.mkdtemp(prefix='mwt-mutant-ui-')
    try:
        tree = work + '/mwt'
        shutil.copytree(SRC, tree, symlinks=True,
                        ignore=shutil.ignore_patterns('.git', 'build', '*.o'))
        open(os.path.join(tree, f), 'w').write(mutate(src, m))
        env = ui_env(tree, os.environ, m.get('cflags'))
        subprocess.run(['make', '-s', 'clean'], cwd=tree, capture_output=True)
        r = subprocess.run(['make', '-s', 'mwt'], cwd=tree, capture_output=True, text=True, env=env)
        if r.returncode:
            return 'DOES NOT BUILD', r.stdout + r.stderr
        res = []
        for cmd in m['run']:
            try:
                r = subprocess.run(cmd, shell=True, cwd=tree, capture_output=True, timeout=900,
                                   env=dict(env, MWT_FAIL_FAST='1') if fast else env)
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
    change to vt.h also takes sel, input."""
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


# What every black-box test runs through: a change to one of them takes all
# the mutants of tests/mutants-ui.json.
UI_HARNESS = {'Makefile', 'tests/mutants.py', 'tests/mwtlib.py', 'tests/headless.sh',
              'tests/lib.sh', 'tests/swaytree.py', 'tests/container-run.sh',
              'tests/container.sh', 'tests/Containerfile'}


def ui_selected(M, was, names, hunks, srcs):
    """The entries of tests/mutants-ui.json a change takes: all when the
    harness changed (UI_HARNESS); else those new or changed in the list (was
    holds the old entries as JSON), those whose text in their file lies on or
    next to a changed line (hunks: file -> [(first, last)] of the new side,
    last < first for lines only removed there), and those that run a changed
    file of tests/."""
    if names & UI_HARNESS:
        return list(M)
    out = []
    for m in M:
        if json.dumps(m, sort_keys=True) not in was:
            out.append(m)
            continue
        if any(n.startswith('tests/') and os.path.basename(n) in cmd for n in names
               for cmd in m['run']):
            out.append(m)
            continue
        src = srcs.get(m['file'], '')
        at = place(src, m['old'])[0]
        if not at:
            out.append(m)  # it no longer applies: run, to say so
            continue
        first = src.count('\n', 0, at[0][0]) + 1
        last = src.count('\n', 0, at[0][1]) + 1
        if any(a <= last + 1 and b >= first - 1 for a, b in hunks.get(m['file'], [])):
            out.append(m)
    return out


def changed_ui(M, srcs):
    """ui_selected() for the change since HEAD left main, the working tree
    included; all of them without git."""
    def git(*a):
        r = subprocess.run(['git'] + list(a), cwd=SRC, capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else None
    base = git('merge-base', os.environ.get('MUTANTS_BASE') or 'main', 'HEAD')
    names = base is not None and git('diff', '--name-only', base.strip())
    if names is None or names is False:
        return list(M)
    base = base.strip()
    names = set(names.split()) | set((git('ls-files', '--others', '--exclude-standard') or '').split())
    path = os.path.relpath(os.environ.get('MUTANTS_JSON') or os.path.join(HERE, 'mutants.json'), SRC)
    old = git('show', base + ':' + path)
    was = {json.dumps(m, sort_keys=True) for m in json.loads(old)} if old else set()
    hunks = {}
    for f in {m['file'] for m in M}:
        for h in re.findall(r'^@@ -\S+ \+(\d+)(?:,(\d+))? @@', git('diff', '-U0', base, '--', f) or '',
                            re.M):
            first, n = int(h[0]), int(h[1] or 1)
            hunks.setdefault(f, []).append((first, first + n - 1) if n else (first + 1, first))
    return ui_selected(M, was, names, hunks, srcs)


def applies():
    """-a, for make check: each entry of tests/mutants.json and of
    tests/mutants-ui.json has its place in its file once and changes the file
    (RULES.md CHECK9). Reads only: a change to a line a mutant stands on shows
    here, not minutes into make mutants. Returns the exit status."""
    bad, said, srcs = 0, [], {}
    for name in ('mutants.json', 'mutants-ui.json'):
        M = json.load(open(os.path.join(HERE, name), encoding='utf-8'))
        apart = 0
        for m in M:
            f = m.get('file', 'vt.c')
            if f not in TESTS:
                print('mutants: %s: no tests known for %s (%s)' % (name, f, m['name']))
                bad += 1
                continue
            if f not in srcs:
                srcs[f] = open(os.path.join(SRC, f), encoding='utf-8').read()
            at, written = place(srcs[f], m['old'])
            if len(at) != 1:
                print('mutants: %s: NO LONGER APPLIES  %s (its text is in %s %d times)'
                      % (name, m['name'], f, len(at)))
                bad += 1
            elif mutate(srcs[f], m) == srcs[f]:
                print('mutants: %s: CHANGES NOTHING  %s' % (name, m['name']))
                bad += 1
            else:
                apart += not written
        said.append('%d of %s' % (len(M), name) + (' (%d white space apart)' % apart if apart else ''))
    if not bad:
        print('mutants: each change has its place in its file once: ' + ', '.join(said))
    return 1 if bad else 0


def main():
    args = sys.argv[1:]
    if args == ['-a']:
        sys.exit(applies())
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
        # a module is its .c and its .h: a rule is broken in either. A UI
        # mutant (one with "run") breaks a rule beside the unit tests' own
        # (UTIL16 in mutants-ui.json): its module wants no more of them.
        listed = set(m.get('file', 'vt.c')[:-2] for m in M if 'run' not in m) \
            if os.environ.get('MUTANTS_JSON') else set(f[:-2] for f in TESTS)
        mods = module_rules()
        for f in sorted(listed):
            broken = set().union(*(rule_of(m['name']) for m in M if m.get('file', 'vt.c')[:-2] == f))
            want = [r for r, mod in mods if mod == f]
            if f == 'mwt':
                continue
            for r in (rules() if f == 'vt' else []) + want:
                if r not in broken:
                    print('mutants: no change breaks %s' % r)
                    bad += 1
    own = {}
    for r, mod in module_rules():
        own.setdefault(mod, set()).add(r)
    for m in M:
        f = m.get('file', 'vt.c')
        if f != 'vt.c' and 'run' not in m and not rule_of(m['name']) & own.get(f[:-2], set()):
            print('mutants: %s: %s names no rule of %s (CHECK3)' % (f, m['name'], f[:-2]))
            bad += 1

    ui = {id(m) for m in changed_ui([m for m in M if 'run' in m], srcs)} if changed else None
    todo = []
    for m in M:
        f = m.get('file', 'vt.c')
        if files and f not in files and not ('run' in m and ui is not None):
            continue
        if 'run' in m and ui is not None and id(m) not in ui:
            continue
        if only and not any(m['name'].startswith(o) for o in only):
            continue
        src = srcs[f]
        at = place(src, m['old'])[0]
        if len(at) != 1:
            print('NO LONGER APPLIES  %s (its text is in %s %d times)' % (m['name'], f, len(at)))
            bad += 1
            continue
        if diff_only:
            new = mutate(src, m)
            print('# ' + m['name'])
            sys.stdout.writelines(difflib.unified_diff(
                src.splitlines(True), new.splitlines(True), 'a/' + f, 'b/' + f, n=2))
            continue
        todo.append(m)
    if diff_only:
        sys.exit(1 if bad else 0)

    jobs = int(os.environ.get('MUTANTS_JOBS') or max(1, (os.cpu_count() or 2) // 2))
    base = sorted(set((cmd, m.get('cflags', '')) for m in todo if 'run' in m for cmd in m['run']))
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        futs = {}
        for cmd, cflags in base:
            f = next(m['file'] for m in todo if 'run' in m)
            futs[ex.submit(run_ui, {'file': f, 'old': '', 'new': '', 'run': [cmd], 'cflags': cflags},
                           srcs[f], False)] = cflags
        for fut in concurrent.futures.as_completed(futs):
            verdict, how = fut.result()
            cflags = futs[fut]
            print('%-8s without a change%s: %s' % ('ok' if verdict == 'SURVIVES' else 'BASELINE',
                                                   ' (%s)' % cflags if cflags else '', how), flush=True)
            if verdict != 'SURVIVES':
                bad += 1
    if bad and base:
        print('mutants: a test fails without a change, so its mutants prove nothing')
        sys.exit(1)

    caught = 0
    took = {}  # seconds a module's mutants took, one job's worth each
    heads = {t for m in todo if 'run' not in m for t in TESTS[m.get('file', 'vt.c')]}
    if heads:
        build_base(heads)

    def timed(m):
        t = time.monotonic()
        r = run(m, srcs[m.get('file', 'vt.c')])
        return r, time.monotonic() - t
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        futs = {ex.submit(timed, m): m for m in todo}
        for fut in concurrent.futures.as_completed(futs):
            (verdict, how), secs = fut.result()
            m = futs[fut]
            took[m.get('file', 'vt.c')] = took.get(m.get('file', 'vt.c'), 0) + secs
            name = m['name'] if m.get('file', 'vt.c') == 'vt.c' else '%s: %s' % (m['file'], m['name'])
            if verdict == 'DOES NOT BUILD':
                errs = [l for l in how.split('\n') if 'error' in l] or how.strip().split('\n')
                how = errs[0][:200]
            print('%-8s %s: %s' % (verdict, name, how), flush=True)
            caught += verdict == 'caught'
    if BASE:
        shutil.rmtree(BASE, ignore_errors=True)
    bad += len(todo) - caught
    if took:  # where the time goes, for make evil's shards
        print('mutants: seconds of one job: ' + ', '.join(
            '%s %d' % (f, s) for f, s in sorted(took.items(), key=lambda x: -x[1])))
    print('mutants: %d of %d caught%s' % (caught, len(todo), ', failed' if bad else ''))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
