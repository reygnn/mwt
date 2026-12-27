#!/usr/bin/env python3
"""The instructions the VT core runs for each load of make bench, at BASE (main)
and in the working tree, counted by valgrind's cachegrind, which does not time.
Built as tests/bench.py builds, at offset 0. The same count on both sides, or a
lower one in the tree, says a loss make bench shows is not more work; it does
not say what the loss is. And two loads make bench does not have, with a
selection being dragged in the last row (RULES.md SEL26, VT39): drag, where the
rows scroll in place with it, and below, where those above it go into the
history; a BASE whose profbench.c cannot drag has no count of these. Measures
only. make irefs runs it in the image of make evil (tests/irefs.sh); here it
needs valgrind."""
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

import bench

if not shutil.which("valgrind"):
    sys.exit("irefs: no valgrind; make irefs runs it in the image of make evil")
if subprocess.run(["git", "rev-parse", "--verify", "-q", bench.BASE], cwd=bench.SRC,
                  capture_output=True).returncode:
    sys.exit(f"irefs: no commit {bench.BASE} (BASE)")
bench.OFFSETS = (0,)
DRAG = 'mem+drag'


def held(d):
    """The loads with a selection held, to files as bench.loads() writes them"""
    r = random.Random(2)
    text = b''.join(b'%s\n' % (b'd' * r.randrange(10, 150)) for _ in range(60000))
    out = {'drag': b'\033[?1049h\033[55;1H' + text, 'below': b'\033[1;54r\033[54;1H' + text}
    for name, data in out.items():
        with open(os.path.join(d, name + '.in'), 'wb') as f:
            f.write(data[:bench.SIZE])
    return list(out)


def drags(build):
    with open(os.path.join(build, 'tests', 'profbench.c'), encoding='utf-8') as f:
        return DRAG in f.read()


d = tempfile.mkdtemp(prefix="mwt-irefs.")
try:
    names = [(n, 'mem') for n in bench.loads(d)] + [(n, DRAG) for n in held(d)]
    builds = {}
    for label, rev in ((bench.BASE, bench.BASE), ("tree", None)):
        builds[label] = os.path.join(d, label.replace("/", "_"))
        bench.tree(builds[label], rev)
        bench.build(builds[label])
    print(subprocess.run(["cc", "--version"], capture_output=True, text=True).stdout.splitlines()[0])
    for name, mode in names:
        got = {}
        for label, b in builds.items():
            if mode == DRAG and not drags(b):
                continue
            r = subprocess.run(["valgrind", "--tool=cachegrind", "--cache-sim=no",
                                "--cachegrind-out-file=/dev/null", os.path.join(b, "bench0"),
                                mode, os.path.join(d, name + ".in")],
                               capture_output=True, text=True)
            m = re.search(r"I\s+refs:\s+([\d,]+)", r.stderr)
            if not m:
                sys.exit(f"irefs: no count from valgrind:\n{r.stderr}")
            got[label] = int(m.group(1).replace(",", ""))
        a, t = got.get(bench.BASE), got["tree"]
        if a is None:
            print(f"{name:10} {bench.BASE} {'-':>14}  tree {t:>14,}", flush=True)
            continue
        print(f"{name:10} {bench.BASE} {a:>14,}  tree {t:>14,}  {100 * (t / a - 1):+.3f} %", flush=True)
finally:
    shutil.rmtree(d)
