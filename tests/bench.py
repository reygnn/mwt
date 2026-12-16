#!/usr/bin/env python3
"""make bench: the VT core of the working tree against BASE (main), fed from
memory (tests/profbench.c mem), as RESIZE.md M1 measures: seven loads of 4 MB,
each build at four code offsets, the median of ROUNDS runs at each offset,
their mean compared. Builds and loads go to a directory of their own, removed
at the end. Fails for a load slower than BASE by LIMIT (3) % or more, as
printed, to a tenth: that goes to the user with its numbers (CLAUDE.md).
CJK moves most with placement. -t checks the threshold, for make check."""
import os
import random
import shutil
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
BASE = os.environ.get('BASE') or 'main'
ROUNDS = int(os.environ.get('ROUNDS') or 9)
LIMIT = float(os.environ.get('LIMIT') or 3)
OFFSETS = (0, 16, 32, 48)
FILES = ('vt.c', 'vt.h', 'sel.c', 'sel.h', 'paste.c', 'paste.h', 'version.h', 'config.h',
         'util.h', 'tests/profbench.c')
SIZE = 4 << 20


def change(tree, base):
    """The tree against BASE in %, to a tenth: what is printed is what
    slower() judges, so -2.96 and -3.04 both print and count as -3.0"""
    return round(100 * (tree / base - 1), 1)


def slower(by, limit):
    return by <= -limit


def judge(name, got):
    """One load from its runs, by build and offset: the line printed, and
    whether it is slower by LIMIT % or more"""
    mean = {label: statistics.mean(statistics.median(got[(label, o)]) for o in OFFSETS)
            for label in (BASE, 'tree')}
    each = ' '.join('%.0f' % statistics.median(got[('tree', o)]) for o in OFFSETS)
    by = change(mean['tree'], mean[BASE])
    return (f'{name:7} {BASE} {mean[BASE]:7.1f}  tree {mean["tree"]:7.1f}  '
            f'{by:+5.1f} %   (tree by offset: {each})', slower(by, LIMIT))


def selftest():
    """-t: the threshold on the value printed, at LIMIT 3, and a load judged
    from its runs as main() judges it"""
    cases = [((97.04, 100), True), ((96.96, 100), True), ((97.06, 100), False),
             ((100, 100), False), ((103.5, 100), False)]
    bad = [(a, want) for a, want in cases if slower(change(*a), 3) != want]
    for (t, b), want in bad:
        print(f'bench: {t} against {b} ({change(t, b):+.1f} %) slower: {not want}, not {want}')
    for tree_mbs, want in ((96.0, LIMIT <= 4), (99.0, LIMIT <= 1)):
        got = {(label, o): [100.0 if label == BASE else tree_mbs] for label in (BASE, 'tree')
               for o in OFFSETS}
        line, slow = judge('load', got)
        if slow != want:
            bad.append(line)
            print(f'bench: judged {line}: slower {slow}, not {want}')
    if bad:
        sys.exit(1)
    print('bench: a load slower by 3 % or more as printed fails, less passes')


def loads(d):
    """ASCII lines, numbers, colored words, a scrolling region, CJK, the
    alternate screen scrolling in place, IL and DL in turn"""
    r = random.Random(1)
    out = {
        'ascii': b''.join(b'%s\n' % bytes(r.choice(b'abcdefghij klmnopqrstuvwxyz')
                                          for _ in range(r.randrange(20, 120)))
                          for _ in range(60000)),
        'seq': b''.join(b'%d\n' % i for i in range(1000000)),
        'sgr': b''.join(b'\033[3%dm%s\033[0m %s\n' % (i % 8, b'word' * 5, b'rest of the line' * 3)
                        for i in range(80000)),
        'region': b'\033[2;50r\033[50;1H' + b''.join(b'%s\n' % (b'x' * r.randrange(10, 150))
                                                      for _ in range(60000)),
        'cjk': (''.join('漢字かなカナ한국어'[r.randrange(9)] for _ in range(60)) + '\n').encode() * 40000,
        'altscreen': b'\033[?1049h\033[55;1H' + b''.join(b'%s\n' % (b'y' * r.randrange(10, 150))
                                                         for _ in range(60000)),
        'ildl': b''.join(b'\033[20;1H\033[L%s\033[30;1H\033[M' % (b'z' * r.randrange(10, 150))
                         for _ in range(60000)),
    }
    for name, data in out.items():
        with open(os.path.join(d, name + '.in'), 'wb') as f:
            f.write(data[:SIZE])
    return list(out)


def tree(d, rev):
    """the files the bench is built from, at rev, or the working tree for None"""
    os.makedirs(os.path.join(d, 'tests'))
    os.makedirs(os.path.join(d, 'build'))
    for name in FILES:
        if rev is None:
            if os.path.exists(os.path.join(SRC, name)):
                shutil.copy(os.path.join(SRC, name), os.path.join(d, name))
            continue
        r = subprocess.run(['git', 'show', f'{rev}:{name}'], cwd=SRC, capture_output=True)
        if r.returncode == 0:
            with open(os.path.join(d, name), 'wb') as f:
                f.write(r.stdout)
    with open(os.path.join(d, 'build', 'gitversion.h'), 'w') as f:
        f.write('#define MWT_GIT ""\n')


def build(d):
    """one binary at each offset: the code moved by that many bytes, that in
    .text.hot too (vt.c's HOT)"""
    with open(os.path.join(d, 'vt.c'), encoding='utf-8') as f:
        vt = f.read()
    for o in OFFSETS:
        with open(os.path.join(d, 'vt_off.c'), 'w', encoding='utf-8') as f:
            if o:
                f.write('__asm__(".text\\n.space %d, 0x90\\n.pushsection .text.hot,'
                        '\\"ax\\",@progbits\\n.space %d, 0x90\\n.popsection\\n");\n' % (o, o))
            f.write(vt)
        r = subprocess.run(['cc', '-O2', '-g', '-std=c11', '-I.', 'tests/profbench.c', 'vt_off.c',
                            'sel.c', 'paste.c', '-o', f'bench{o}', '-lutil', '-lm'],
                           cwd=d, capture_output=True, text=True)
        if r.returncode:
            sys.exit(f'bench: {d} did not build:\n{r.stderr}')


def main():
    if subprocess.run(['git', 'rev-parse', '--verify', '-q', BASE], cwd=SRC,
                      capture_output=True).returncode:
        sys.exit(f'bench: no {BASE} (BASE)')
    d = tempfile.mkdtemp(prefix='mwt-bench.')
    try:
        names = loads(d)
        builds = {BASE: os.path.join(d, 'base'), 'tree': os.path.join(d, 'tree')}
        tree(builds[BASE], BASE)
        tree(builds['tree'], None)
        for b in builds.values():
            build(b)
        print(f'bench: MB/s, {ROUNDS} rounds, offsets {OFFSETS}; {BASE} against the working tree',
              flush=True)
        slow = []
        for name in names:
            got = {}
            for _ in range(ROUNDS):
                for label, b in builds.items():  # in turn, so that drift hits both
                    for o in OFFSETS:
                        out = subprocess.run([os.path.join(b, f'bench{o}'), 'mem',
                                              os.path.join(d, name + '.in')],
                                             capture_output=True, text=True, check=True).stdout
                        got.setdefault((label, o), []).append(float(out))
            line, bad = judge(name, got)
            if bad:
                slow.append(name)
            print(line, flush=True)
        if slow:
            sys.exit(f'bench: slower than {BASE} by {LIMIT:g} % or more: {" ".join(slow)}')
    finally:
        shutil.rmtree(d)


if __name__ == '__main__':
    selftest() if sys.argv[1:] == ['-t'] else main()
