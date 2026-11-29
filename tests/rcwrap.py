#!/usr/bin/env python3
"""rcwrap.py LOG RC COMMAND...: runs COMMAND with stdout and stderr appended to
LOG, then writes how it ended to RC: its exit code, or "sig N" for the signal
that killed it. The shell's $? cannot tell 139 from SIGSEGV; tests/evil.sh's
start_rc needs that, as mwt passes on the code its shell died of."""
import subprocess
import sys

with open(sys.argv[1], "ab") as log:
    r = subprocess.run(sys.argv[3:], stdout=log, stderr=log).returncode
with open(sys.argv[2], "w") as f:
    f.write(f"sig {-r}\n" if r < 0 else f"{r}\n")
