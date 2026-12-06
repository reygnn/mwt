#!/usr/bin/env python3
"""Dead keys, compose and key repeat, byte for byte, as in tests/keys.py. The
compose table is this test's own, so it does not depend on the system's locale.
Run with `make keyboard`, which goes through tests/headless.sh."""
import os
import signal
import subprocess
import sys
import time

import mwtlib
from mwtlib import Mouse, Window, check, combo, finish, keys
from mouse import expect, session

COMPOSE = """
<dead_acute> <a> : "á"
<dead_acute> <A> : "Á"
<dead_diaeresis> <a> : "ä"
<Multi_key> <a> <e> : "æ"
<Multi_key> <o> <c> : "©"
"""


def test_compose():
    log = session(b"")
    combo("dead_acute")
    combo("a")
    # Each wtype call is a new keyboard on the seat. sway 1.11 and 1.12 then
    # send only its keymap, which must not end the dead key. sway 1.9 (Ubuntu
    # 24.04) sends leave and enter, and the leave ends it, as it should: there
    # this fails. The other sequences go in one call.
    expect(log, "dead key, then a letter, in two calls", "á".encode())
    keys("-k", "dead_diaeresis", "-k", "a")
    expect(log, "dead key, then a letter, in one call", "ä".encode())
    keys("-k", "dead_acute", "A")  # as text: wtype -k takes names without regard to case
    expect(log, "a shifted letter after a dead key", "Á".encode())
    keys("-k", "Multi_key", "-k", "a", "-k", "e")
    expect(log, "Multi_key with two letters", "æ".encode())
    keys("-k", "dead_acute", "-k", "q")
    expect(log, "what the table does not have sends nothing", b"")
    combo("a")
    expect(log, "and the next letter is a plain one", b"a")
    combo("dead_acute")  # last: it ends with the window
    expect(log, "a dead key alone sends nothing", b"")
    log.close()


def test_pending_and_other_keys():
    """A key that goes past the compose state must end what was begun, or a dead
    key pressed a while ago still changes the next letter."""
    log = session(b"")
    for name, key, mods, sent in (("Return", "Return", (), b"\r"), ("an arrow", "Left", (), b"\033[D"),
                                  ("Ctrl+C", "c", ("ctrl",), b"\x03"), ("Tab", "Tab", (), b"\t"),
                                  ("Escape", "Escape", (), b"\033"), ("BackSpace", "BackSpace", (), b"\x7f"),
                                  ("F5", "F5", (), b"\033[15~")):
        combo("dead_acute")
        combo(key, *mods)
        combo("a")
        expect(log, f"{name} ends a dead key", sent + b"a")
    log.close()


def test_pending_and_focus():
    log = session(b"")
    combo("dead_acute")
    with Window("sleep", "100", app_id="other", geometry="10x2"):
        time.sleep(0.2)
    time.sleep(0.3)
    combo("a")
    expect(log, "losing the focus ends a dead key", b"a")
    log.close()


def hold(key, ms, *mods):
    a = []
    for m in mods:
        a += ["-M", m]
    a += ["-P", key, "-s", str(ms), "-p", key]
    for m in reversed(mods):
        a += ["-m", m]
    return subprocess.Popen(["wtype", "-k", "Shift_L", *a])


def test_repeat():
    log = session(b"")
    # sway's defaults: 600 ms until it starts, then 25 a second
    hold("x", 300).wait()
    expect(log, "held shorter than the delay: one x", b"x")
    hold("x", 1100).wait()
    got = log.take()
    time.sleep(0.5)
    later = log.take(b"")
    check(set(got) == {ord("x")} and 5 <= len(got) <= 20, "held for 1.1 s it repeats", repr(got))
    check(later == b"", "and stops with the release", repr(later))
    hold("Left", 1000).wait()
    got = log.take()
    check(len(got) >= 6 and got == b"\033[D" * (len(got) // 3), "an arrow repeats its whole sequence", repr(got))
    hold("x", 900, "ctrl").wait()
    got = log.take()
    check(len(got) >= 3 and set(got) == {0x18}, "Ctrl+X repeats too", repr(got))
    log.close()


def test_repeat_info():
    """The compositor's delay and rate, not mwt's own, which are sway's: at 200 ms
    and 50 a second a hold of 1 s gives about 41, with either of 600 or 25 about 21."""
    mwtlib.swaymsg("input", "type:keyboard", "repeat_delay", "200")
    mwtlib.swaymsg("input", "type:keyboard", "repeat_rate", "50")
    log = session(b"")
    hold("x", 1000).wait()
    got = log.take()
    check(set(got) == {ord("x")} and len(got) >= 32, "the compositor's repeat delay and rate", repr(len(got)))
    mwtlib.swaymsg("input", "type:keyboard", "repeat_delay", "600")
    mwtlib.swaymsg("input", "type:keyboard", "repeat_rate", "25")
    log.close()


def test_repeat_no_delay():
    """A delay of 0, which sway passes on: a zero first expiry disarmed the
    timer, so nothing repeated at all."""
    mwtlib.swaymsg("input", "type:keyboard", "repeat_delay", "0")
    log = session(b"")
    hold("x", 700).wait()
    got = log.take()
    check(set(got) == {ord("x")} and len(got) >= 5, "a repeat delay of 0 repeats at once", repr(got))
    mwtlib.swaymsg("input", "type:keyboard", "repeat_delay", "600")
    log.close()


def test_repeat_and_focus():
    log = session(b"")
    w = hold("x", 2800)
    time.sleep(1.2)
    other = Window("sleep", "100", app_id="other", geometry="10x2")
    time.sleep(0.2)
    before = log.take()
    time.sleep(0.8)
    got = log.take(b"")
    # without a repeat before, "none after" would say nothing
    check(len(before) >= 5, "it repeated before the focus went", repr(before))
    check(got == b"", "losing the focus ends the repeat", f"{len(got)} more bytes")
    w.wait()
    other.close()
    time.sleep(0.3)
    log.take(b"")
    log.close()


def test_repeat_keyboard_gone():
    """A keyboard that goes away with a key down, as a pulled USB plug does: nobody
    will ever send the release. Another keyboard stays on the seat here."""
    log = session(b"")
    w = hold("x", 8000)
    time.sleep(1.2)
    w.send_signal(signal.SIGKILL)
    w.wait()
    time.sleep(0.3)
    before = log.take()
    time.sleep(1.0)
    got = log.take(b"")
    check(len(before) >= 5, "it repeated before the keyboard went", repr(before))
    check(got == b"", "a keyboard gone with a key down ends the repeat", f"{len(got)} more bytes in 1 s")
    log.close()


def test_keyboard_removed():
    """The only keyboard goes away, with a key down, and later another comes."""
    log = session(b"")
    w = hold("x", 8000)
    time.sleep(1.2)
    w.send_signal(signal.SIGKILL)
    w.wait()
    time.sleep(0.4)
    before = log.take()
    time.sleep(1.0)
    got = log.take(b"")
    # without a repeat before, "none after" would say nothing
    check(len(before) >= 5, "it repeated before the last keyboard went", repr(before))
    check(got == b"", "the last keyboard gone with a key down ends the repeat", f"{len(got)} more bytes in 1 s")
    combo("q")
    expect(log, "a new keyboard works", b"q")
    log.close()


def main():
    path = os.path.join(mwtlib.DIR, "Compose")
    with open(path, "w", encoding="utf-8") as f:
        f.write(COMPOSE)
    os.environ["XCOMPOSEFILE"] = path
    # Its virtual keyboard keeps one on the seat, without one no window has focus.
    mouse = Mouse()
    test_compose()
    test_pending_and_other_keys()
    test_pending_and_focus()
    test_repeat()
    test_repeat_no_delay()
    test_repeat_info()
    test_repeat_and_focus()
    test_repeat_keyboard_gone()
    mouse.close()
    time.sleep(0.3)
    test_keyboard_removed()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
