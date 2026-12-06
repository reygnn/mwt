#!/usr/bin/env python3
"""What mwt refuses or drops of what the user did shows in a toast, not only
on stderr, which a window started from a compositor's key has nowhere to be
seen: bad mwtrc lines (RC5), a mwtrc that cannot be read (RC13), a paste over 64 MiB (PASTE4), a key's text of 64
bytes or more (INPUT14). A good mwtrc shows none. Run with `make notice`, which
goes through tests/headless.sh."""
import os
import subprocess
import sys
import threading
import time

import mwtlib
from mwtlib import Mouse, Window, check, combo, finish, keys, settle, toast_edges

RC = os.path.join(os.environ["XDG_CONFIG_HOME"], "mwt", "mwtrc")
# q q: 61 letters and a euro sign, 64 bytes, one more than a key's text holds
COMPOSE = '<q> <q> : "%s€"\n' % ("x" * 61)


def wait(pred, limit=4.0):
    end = time.time() + limit
    while time.time() < end:
        r = pred()
        if r:
            return r
        time.sleep(0.1)
    return None


def rc(text):
    os.makedirs(os.path.dirname(RC), exist_ok=True)
    with open(RC, "w") as f:
        f.write(text)


def release_fifo():
    """A writer that comes and goes, for an open of the FIFO that waits."""
    try:
        os.close(os.open(RC, os.O_WRONLY | os.O_NONBLOCK))
    except OSError:
        pass  # no reader waits, or no FIFO


def test_mwtrc():
    rc("Mwt*foreground: #ffffff\n")
    with Window():
        check(toast_edges(settle()) is None, "a good mwtrc: no toast")
    rc("Mwt*foreground: red\nMwt*background: #000000\n")
    err = os.path.join(mwtlib.DIR, "mwtrc.log")
    with Window(stderr=err):
        check(wait(lambda: toast_edges(mwtlib.shot())), "a bad mwtrc line: a toast once the window shows")
        log = open(err, errors="replace").read()
        check("line 1 is bad" in log and "not a color" in log,
              "and stderr has the line and the toast's words", log[-200:])
    # RC13: no regular file, or a read that fails, a toast too; a FIFO
    # without a writer does not hold the window
    for what, make, said in (
            ("a directory", lambda: os.mkdir(RC), "not a regular file"),
            ("a FIFO", lambda: os.mkfifo(RC), "not a regular file"),
            ("a read that fails", lambda: os.symlink("/proc/self/mem", RC), "Input/output error")):
        os.unlink(RC)
        make()
        # an open that waits on the FIFO is let go after a while, so the
        # test fails rather than hangs
        let_go = threading.Timer(8.0, release_fifo)
        let_go.start()
        err = os.path.join(mwtlib.DIR, "mwtrc-open.log")
        t0 = time.time()
        with Window(stderr=err):
            # Window() gives up on a window after 5 s: one there, and soon
            check(mwtlib.rect() is not None and time.time() - t0 < 3.0,
                  f"a mwtrc that is {what}: the window does not wait", f"{time.time() - t0:.1f} s")
            check(wait(lambda: toast_edges(mwtlib.shot())), f"a mwtrc that is {what}: a toast")
            log = open(err, errors="replace").read()
            check(f"{RC}: {said}" in log, f"and stderr says {said}", log[-200:])
        let_go.cancel()
        os.rmdir(RC) if os.path.isdir(RC) and not os.path.islink(RC) else os.unlink(RC)
        rc("")
    rc("")


def test_paste():
    big = os.path.join(mwtlib.DIR, "big")
    with open(big, "wb") as f:
        f.write(b"p" * (64 * 1024 * 1024 + 4096))
    with open(big, "rb") as f:
        subprocess.run(["wl-copy"], stdin=f, check=True)
    os.unlink(big)
    err = os.path.join(mwtlib.DIR, "paste.log")
    with Window(stderr=err) as w:
        w.feed(b"\033[2J\033[H")
        check(toast_edges(settle()) is None, "no toast before the paste")
        combo("v", "ctrl", "shift")
        check(wait(lambda: toast_edges(mwtlib.shot()), 15.0), "a paste over 64 MiB: a toast")
        log = open(err, errors="replace").read()
        check("paste dropped: larger than 64 MiB" in log, "and stderr says why", log[-200:])
    subprocess.run(["wl-copy", "--clear"])


def test_key_text():
    path = os.path.join(mwtlib.DIR, "Compose")
    with open(path, "w", encoding="utf-8") as f:
        f.write(COMPOSE)
    with Window(env={"XCOMPOSEFILE": path}) as w:
        w.feed(b"\033[2J\033[H")
        check(toast_edges(settle()) is None, "no toast before the keys")
        # one wtype call: between two, sway 1.9 ends the Compose sequence
        keys("-k", "q", "-k", "q")
        check(wait(lambda: toast_edges(mwtlib.shot())), "a composed text of 64 bytes: a toast")


def main():
    # its virtual keyboard keeps one on the seat: without one no window has focus
    mouse = Mouse()
    test_mwtrc()
    test_paste()
    test_key_text()
    mouse.close()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
