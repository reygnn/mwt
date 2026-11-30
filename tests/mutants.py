#!/usr/bin/env python3
"""RESIZE.md A7: does a test fail when a rule is broken? Each entry of
tests/mutants.json is one small change to vt.c, by its text, that breaks one
rule (or one row of 2.10); its name begins with the rule. Each is built with
test_vt, test_reflow and fuzz_regress under the flags of make check and run.

Fails for a change that all three pass, for one whose text is not in vt.c
exactly once (vt.c moved on: write it anew), for one that does not build, and
for a rule of RESIZE.md section 2 that no change breaks.

    tests/mutants.py            all of them, MUTANTS_JOBS at once (nproc / 2)
    tests/mutants.py J7 "2.10"  only those whose name starts so
    tests/mutants.py -d J7      print their diffs, run nothing"""
import concurrent.futures, difflib, json, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from a7 import rules  # noqa: E402

SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
CC = [os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-g', *SAN]
BUILDS = [CC + ['-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc', '-o', 'test_vt', 'test_vt.c', 'vt.c'],
          CC + ['-O1', '-o', 'test_reflow', 'test_reflow.c', 'vt.c'],
          CC + ['-O1', '-I.', '-DFUZZ_STANDALONE', '-o', 'fuzz_regress', 'tests/fuzz_vt.c', 'vt.c']]
REGRESS = sorted(os.path.join(SRC, 'tests/fuzz-regress', f)
                 for f in os.listdir(os.path.join(SRC, 'tests/fuzz-regress')))
COPY = ['vt.h', 'version.h', 'test_vt.c', 'test_reflow.c', 'tests/fuzz_vt.c', 'build/gitversion.h']


def run(m, src):
    """One mutant: 'caught', 'SURVIVES', or why it could not be tried."""
    work = tempfile.mkdtemp(prefix='mwt-mutant-')
    try:
        os.makedirs(work + '/tests')
        os.makedirs(work + '/build')
        for f in COPY:
            if os.path.exists(os.path.join(SRC, f)):
                shutil.copy(os.path.join(SRC, f), os.path.join(work, f))
        if not os.path.exists(work + '/build/gitversion.h'):
            open(work + '/build/gitversion.h', 'w').write('#define MWT_GIT ""\n')
        open(work + '/vt.c', 'w').write(src.replace(m['old'], m['new']))
        for c in BUILDS:
            r = subprocess.run(c, cwd=work, capture_output=True, text=True)
            if r.returncode:
                return 'DOES NOT BUILD', r.stdout + r.stderr
        res = []
        for t, a in (('test_vt', []), ('test_reflow', []), ('fuzz_regress', REGRESS)):
            try:
                r = subprocess.run(['./' + t] + a, cwd=work, capture_output=True, timeout=600)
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


def main():
    args = sys.argv[1:]
    diff_only = bool(args) and args[0] == '-d'
    only = args[1:] if diff_only else args
    src = open(os.path.join(SRC, 'vt.c'), encoding='utf-8').read()
    M = json.load(open(os.path.join(HERE, 'mutants.json'), encoding='utf-8'))
    bad = 0

    names = [m['name'] for m in M]
    for n in sorted(set(x for x in names if names.count(x) > 1)):
        print('mutants: twice in mutants.json: %s' % n)
        bad += 1
    if not only:
        broken = set().union(*(rule_of(n) for n in names))
        for r in rules():
            if r not in broken:
                print('mutants: no change breaks %s' % r)
                bad += 1

    todo = []
    for m in M:
        if only and not any(m['name'].startswith(o) for o in only):
            continue
        if src.count(m['old']) != 1:
            print('NO LONGER APPLIES  %s (its text is in vt.c %d times)' % (m['name'], src.count(m['old'])))
            bad += 1
            continue
        if diff_only:
            new = src.replace(m['old'], m['new'])
            print('# ' + m['name'])
            sys.stdout.writelines(difflib.unified_diff(
                src.splitlines(True), new.splitlines(True), 'a/vt.c', 'b/vt.c', n=2))
            continue
        todo.append(m)
    if diff_only:
        sys.exit(1 if bad else 0)

    caught = 0
    jobs = int(os.environ.get('MUTANTS_JOBS') or max(1, (os.cpu_count() or 2) // 2))
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        futs = {ex.submit(run, m, src): m for m in todo}
        for f in concurrent.futures.as_completed(futs):
            verdict, how = f.result()
            name = futs[f]['name']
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
