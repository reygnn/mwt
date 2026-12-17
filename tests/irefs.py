#!/usr/bin/env python3
"""The instructions the VT core runs for each load of make bench, at BASE (main)
and in the working tree, counted by valgrind's cachegrind, which does not time.
Built as tests/bench.py builds, at offset 0. The same count on both sides, or a
lower one in the tree, says a loss make bench shows is not more work; it does
not say what the loss is. Measures only. make irefs runs it in the image of make
evil (tests/irefs.sh); here it needs valgrind."""
import os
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
d = tempfile.mkdtemp(prefix="mwt-irefs.")
try:
    names = bench.loads(d)
    builds = {}
    for label, rev in ((bench.BASE, bench.BASE), ("tree", None)):
        builds[label] = os.path.join(d, label.replace("/", "_"))
        bench.tree(builds[label], rev)
        bench.build(builds[label])
    print(subprocess.run(["cc", "--version"], capture_output=True, text=True).stdout.splitlines()[0])
    for name in names:
        got = {}
        for label, b in builds.items():
            r = subprocess.run(["valgrind", "--tool=cachegrind", "--cache-sim=no",
                                "--cachegrind-out-file=/dev/null", os.path.join(b, "bench0"),
                                "mem", os.path.join(d, name + ".in")],
                               capture_output=True, text=True)
            m = re.search(r"I\s+refs:\s+([\d,]+)", r.stderr)
            if not m:
                sys.exit(f"irefs: no count from valgrind:\n{r.stderr}")
            got[label] = int(m.group(1).replace(",", ""))
        a, t = got[bench.BASE], got["tree"]
        print(f"{name:10} {bench.BASE} {a:>14,}  tree {t:>14,}  {100 * (t / a - 1):+.3f} %", flush=True)
finally:
    shutil.rmtree(d)
