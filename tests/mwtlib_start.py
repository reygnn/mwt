#!/usr/bin/env python3
"""RULES.md CHECK10: a Window whose mwt ends before its program runs fails at
once with mwt's status; it does not wait for the program's end of the fifo.
mwt is given a display that is not there, so it ends at its start. Run by
make check, without sway."""
import os
import signal
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
sys.path.insert(0, HERE)

with tempfile.TemporaryDirectory() as d:
    os.environ["DIR"] = d
    os.environ["MWT"] = os.path.join(SRC, "mwt")
    os.environ["WAYLAND_DISPLAY"] = os.path.join(d, "nowhere")
    import mwtlib  # noqa: E402

    def hang(*_):
        print("mwtlib_start: Window still waits after 10 s for an mwt that ended")
        sys.exit(1)

    signal.signal(signal.SIGALRM, hang)
    signal.alarm(10)
    try:
        mwtlib.Window()
    except RuntimeError as e:
        signal.alarm(0)
        if "before its program ran" not in str(e):
            print(f"mwtlib_start: another error: {e}")
            sys.exit(1)
        print("mwtlib_start: a Window whose mwt ends at its start fails at once")
        sys.exit(0)
    signal.alarm(0)
    print("mwtlib_start: Window came up without a display")
    sys.exit(1)
