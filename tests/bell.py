#!/usr/bin/env python3
"""BEL: with the focus elsewhere mwt asks for attention through xdg-activation,
which sway shows as urgent; focused, nothing. Once until the focus comes back,
also for a program ringing without end. Run with `make bell`, which goes
through tests/headless.sh."""
import os
import sys
import time

import mwtlib
from mwtlib import Mouse, Window, check, finish, urgent


def wait_urgent(want, limit=3.0):
    end = time.time() + limit
    while time.time() < end:
        if urgent() == want:
            return True
        time.sleep(0.05)
    return urgent() == want


def tokens(log):
    """Activation tokens mwt asked for, from its WAYLAND_DEBUG log."""
    with open(log) as f:
        return sum(1 for line in f if " -> " in line and ".get_activation_token(" in line)


def read_past(win, log, name):
    """A title after what was fed: once mwt sends it, it has read the BELs
    before, and asked for a token where it would."""
    win.feed(b"\033]2;" + name.encode() + b"\033\\")
    end = time.time() + 5
    while time.time() < end:
        with open(log) as f:
            if f'.set_title("{name}")' in f.read():
                return True
        time.sleep(0.05)
    return False


def used_other(mouse):
    """Another window with the focus, which has had a key as a user's would."""
    other = Window("sleep", "100", app_id="other", geometry="10x2")
    time.sleep(0.3)
    mouse.send("key", "x")
    return other


def main():
    # Its virtual keyboard keeps one on the seat. Without one no window has focus.
    mouse = Mouse()
    log = os.path.join(mwtlib.DIR, "bell-wayland.log")
    win = Window(env={"WAYLAND_DEBUG": "1"}, stderr=log)

    # sway leaves a focused window alone anyway: the log tells whether mwt asked
    win.feed(b"\a")
    check(read_past(win, log, "nach-bel") and urgent() is False and tokens(log) == 0,
          "focused: BEL asks for nothing", f"urgent {urgent()!r}, {tokens(log)} tokens")

    other = used_other(mouse)
    win.feed(b"\a")
    check(wait_urgent(True), "not focused: BEL marks the window urgent", repr(urgent()))
    other.close()
    # sway's part: so that urgent next is a request of its own
    check(wait_urgent(False), "focus back: sway takes urgent away", repr(urgent()))

    # ringing without end: one request for the whole time without focus
    other = used_other(mouse)
    before = tokens(log)
    for _ in range(20):
        win.feed(b"\a" * 500)
        time.sleep(0.02)
    check(wait_urgent(True), "10000 BELs: urgent", repr(urgent()))
    past = read_past(win, log, "nach-flut")
    n = tokens(log) - before
    check(past and n == 1, "10000 BELs: one activation token asked for", f"{n} tokens")
    other.close()
    check(wait_urgent(False), "focus back after the flood: sway takes urgent away", repr(urgent()))
    win.close()
    mouse.close()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
