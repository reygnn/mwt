#!/usr/bin/env python3
"""What mwt reports for the mouse in each mode, byte for byte: buttons, motion,
the wheel and modifiers, in SGR and in the old X10 form. A program in raw mode
logs what it gets, as in tests/keys.py. Run with `make mouse`, which goes through
tests/headless.sh. Selection under Shift is in tests/run.sh."""
import os
import re
import subprocess
import sys
import time

import mwtlib
from mwtlib import Mouse, check, finish, rect
from keys import Logger

mouse = None


def at(col, row, cols=80, rows=24):
    x, y, w, h = rect()
    cw, ch = (w - 2 * mwtlib.PAD) // cols, (h - 2 * mwtlib.PAD) // rows
    px, py = x + mwtlib.PAD + col * cw + cw // 2, y + mwtlib.PAD + row * ch + ch // 2
    mouse.send("move", px, py)
    time.sleep(0.05)
    return px, py, ch


def sgr(code, col, row, press=True):
    return b"\033[<%d;%d;%d%c" % (code, col + 1, row + 1, b"M"[0] if press else b"m"[0])


def x10(code, col, row):
    return b"\033[M" + bytes((32 + code, 33 + col, 33 + row))


# Delete, with or without modifiers. Not an F key: Ctrl+Alt+F11 switches the
# virtual terminal, and sway never hands it on.
SENTINEL = re.compile(rb"\033\[3(?:;[0-9]+)?~")


def expect(log, what, want):
    """Exactly these bytes, and nothing more behind them: Delete pressed after
    them comes next, as mwt answers events in their order. On vinput's
    keyboard, which is on the seat all along; without vinput, wtype's."""
    if Mouse.live:
        Mouse.live[-1].send("key", "Delete")
    else:
        mwtlib.keys("-k", "Delete")
    got = log.until(SENTINEL)
    check(got == want, what, "Delete behind it never came" if got is None else f"got {got!r}, expected {want!r}")


def session(init, **kw):
    log = Logger(init, **kw)
    log.take()
    return log


def test_buttons_sgr():
    log = session(b"\033[?1000;1006h")
    at(7, 3)
    for name, code in (("left", 0), ("middle", 1), ("right", 2)):
        mouse.send("down", name)
        expect(log, f"1000 SGR: {name} press", sgr(code, 7, 3))
        mouse.send("up", name)
        expect(log, f"1000 SGR: {name} release", sgr(code, 7, 3, False))
    at(20, 10)
    expect(log, "1000: moving reports nothing", b"")
    mouse.send("down", "left")
    log.take(sgr(0, 20, 10))
    at(25, 12)
    expect(log, "1000: dragging reports nothing", b"")
    mouse.send("up", "left")
    expect(log, "1000: the release is where the pointer is", sgr(0, 25, 12, False))
    log.close()


def test_edges():
    log = session(b"\033[?1000;1006h")
    x, y, w, h = rect()
    mouse.send("move", x, y)
    time.sleep(0.05)
    mouse.send("click", "left")
    expect(log, "the padding at the top left counts as the first cell", sgr(0, 0, 0) + sgr(0, 0, 0, False))
    mouse.send("move", x + w - 1, y + h - 1)
    time.sleep(0.05)
    mouse.send("click", "left")
    expect(log, "the padding at the bottom right counts as the last cell", sgr(0, 79, 23) + sgr(0, 79, 23, False))
    log.close()
    # Held, the pointer goes on beyond the window, where the cell is far left
    # of the first: C's division would make -2 / cw the first one anyway.
    log = session(b"\033[?1002;1006h")
    at(2, 2)
    mouse.send("down", "left")
    log.take(sgr(0, 2, 2))
    # the output's corner: 20 px and the padding off the window (lib.sh), two
    # cells and more before the first
    mouse.send("move", 0, 0)
    expect(log, "dragged beyond the top left: the first cell", sgr(32, 0, 0))
    mouse.send("up", "left")
    log.take()
    log.close()


def test_buttons_x10():
    log = session(b"\033[?1000h")
    at(7, 3)
    for name, code in (("left", 0), ("middle", 1), ("right", 2)):
        mouse.send("down", name)
        expect(log, f"1000 X10: {name} press", x10(code, 7, 3))
        mouse.send("up", name)
        expect(log, f"1000 X10: {name} release is button 3", x10(3, 7, 3))
    log.close()


def test_drag():
    log = session(b"\033[?1002;1006h")
    at(5, 5)
    at(6, 6)
    expect(log, "1002: moving without a button reports nothing", b"")
    for name, code in (("left", 0), ("middle", 1), ("right", 2)):
        at(5, 5)
        mouse.send("down", name)
        log.take(sgr(code, 5, 5))
        at(6, 5)
        expect(log, f"1002: drag with {name}", sgr(code + 32, 6, 5))
        x, y, w, h = rect()
        cw = (w - 2 * mwtlib.PAD) // 80
        mouse.send("move", x + mwtlib.PAD + 6 * cw + 1, y + mwtlib.PAD + 5 * ((h - 2 * mwtlib.PAD) // 24) + 1)
        expect(log, f"1002: {name}, within the same cell nothing", b"")
        mouse.send("up", name)
        log.take()
    log.close()


def test_any_motion():
    log = session(b"\033[?1003;1006h")
    at(5, 5)
    log.take()
    at(6, 5)
    expect(log, "1003: motion without a button is button 3", sgr(35, 6, 5))
    at(6, 6)
    expect(log, "1003: and on to the next row", sgr(35, 6, 6))
    mouse.send("down", "left")
    expect(log, "1003: press", sgr(0, 6, 6))
    at(7, 6)
    expect(log, "1003: drag", sgr(32, 7, 6))
    mouse.send("up", "left")
    expect(log, "1003: release", sgr(0, 7, 6, False))
    log.close()
    log = session(b"\033[?1003h")
    at(5, 5)
    log.take()
    at(6, 5)
    expect(log, "1003 X10: motion", x10(35, 6, 5))
    log.close()


def test_wheel():
    log = session(b"\033[?1000;1006h")
    at(9, 4)
    mouse.send("wheel", -1)
    expect(log, "wheel up is 64", sgr(64, 9, 4))
    mouse.send("wheel", 1)
    expect(log, "wheel down is 65", sgr(65, 9, 4))
    for i in range(6):
        mouse.send("wheel", 1)
        time.sleep(0.1)
    expect(log, "six notches give six reports", sgr(65, 9, 4) * 6)
    log.close()
    log = session(b"\033[?1000h")
    at(9, 4)
    mouse.send("wheel", -1)
    expect(log, "X10: wheel up", x10(64, 9, 4))
    mouse.send("wheel", 1)
    expect(log, "X10: wheel down", x10(65, 9, 4))
    log.close()


def test_wheel_alternate_screen():
    log = session(b"\033[?1049h")
    at(9, 4)
    mouse.send("wheel", -1)
    expect(log, "alternate screen, no mouse mode: wheel up is three arrows", b"\033[A" * 3)
    mouse.send("wheel", 1)
    expect(log, "wheel down too", b"\033[B" * 3)
    log.close()
    log = session(b"\033[?1049h\033[?1h")
    at(9, 4)
    mouse.send("wheel", -1)
    expect(log, "with DECCKM in application form", b"\033OA" * 3)
    log.close()
    log = session(b"\033[?1049h\033[?1000;1006h")
    at(9, 4)
    mouse.send("hold", "shift")
    mouse.send("wheel", -1)
    mouse.send("release", "shift")
    expect(log, "Shift+wheel where a program has the mouse: no arrows it did not ask for", b"")
    mouse.send("wheel", -1)
    expect(log, "and without Shift the wheel is reported", sgr(64, 9, 4))
    log.close()


def test_modifiers():
    log = session(b"\033[?1002;1006h")
    at(5, 5)
    for mods, value, name in ((("ctrl",), 16, "Ctrl"), (("alt",), 8, "Alt"), (("ctrl", "alt"), 24, "Ctrl+Alt")):
        for m in mods:
            mouse.send("hold", m)
        time.sleep(0.15)
        at(5, 5)
        log.take()
        mouse.send("down", "left")
        expect(log, f"{name}: press", sgr(value, 5, 5))
        at(6, 5)
        expect(log, f"{name}: drag", sgr(value + 32, 6, 5))
        mouse.send("up", "left")
        expect(log, f"{name}: release", sgr(value, 6, 5, False))
        mouse.send("wheel", -1)
        expect(log, f"{name}: wheel", sgr(value + 64, 6, 5))
        for m in mods:
            mouse.send("release", m)
        time.sleep(0.15)
    log.close()
    log = session(b"\033[?1000h")
    at(5, 5)
    mouse.send("hold", "ctrl")
    time.sleep(0.15)
    mouse.send("down", "right")
    expect(log, "X10 with Ctrl: press", x10(16 + 2, 5, 5))
    mouse.send("up", "right")
    expect(log, "X10 with Ctrl: release keeps the modifier", x10(16 + 3, 5, 5))
    mouse.send("release", "ctrl")
    time.sleep(0.15)
    log.close()


def test_off():
    log = session(b"\033[?1000;1006h\033[?1000l\033[?1006l")
    at(5, 5)
    mouse.send("click", "middle")
    time.sleep(0.2)
    mouse.send("wheel", -1)
    expect(log, "mode off: no reports", b"")
    log.close()
    # the same click in a window with the mode on: clicks do reach one there
    log = session(b"\033[?1000;1006h")
    at(5, 5)
    mouse.send("click", "middle")
    expect(log, "and with the mode on the same click reports", sgr(1, 5, 5) + sgr(1, 5, 5, False))
    log.close()


def test_x10_limit():
    # A small font makes the columns past what X10 can express fit on the output.
    cols, rows = 240, 5
    log = session(b"\033[?1000h", geometry=f"{cols}x{rows}", font="monospace:size=5")
    x, _, w, _ = rect()
    check(x + w <= 1000, f"the {cols} column window fits on the output", f"{w} pixels from {x}")
    at(222, 2, cols, rows)
    mouse.send("click", "left")
    expect(log, "X10: column 223 is the last it can express", x10(0, 222, 2) + x10(3, 222, 2))
    at(223, 2, cols, rows)
    mouse.send("click", "left")
    past = b"\033[M \0#" + b"\033[M#\0#"
    expect(log, "X10: past it a 0 for the column, press and release, as xterm", past)
    at(222, 2, cols, rows)
    mouse.send("down", "left")
    log.take(x10(0, 222, 2))
    at(230, 2, cols, rows)
    mouse.send("up", "left")
    expect(log, "X10: a drag out past it is released there", b"\033[M#\0#")
    log.close()
    log = session(b"\033[?1003h", geometry=f"{cols}x{rows}", font="monospace:size=5")
    at(220, 2, cols, rows)
    log.take()
    at(230, 2, cols, rows)
    log.take(b"\033[MC\0#")
    at(236, 2, cols, rows)
    expect(log, "X10: a move among the cells past it, all 0, reports nothing new", b"")
    at(236, 3, cols, rows)
    expect(log, "but a move to another row does", b"\033[MC\0$")
    log.close()
    log = session(b"\033[?1000;1006h", geometry=f"{cols}x{rows}", font="monospace:size=5")
    at(239, 4, cols, rows)
    mouse.send("click", "left")
    expect(log, "SGR has no such limit", sgr(0, 239, 4) + sgr(0, 239, 4, False))
    log.close()


QUITTER = r"""
import os, sys, tty
log = sys.argv[1]
tty.setraw(0)
os.write(1, b"\033[?1000h")
press = b""
while len(press) < 6:
    press += os.read(0, 6 - len(press))
os.write(1, b"\033[?1000l\033[c")
# the answer to DA comes after mwt has read the reset before it
reply = b""
while not reply.endswith(b"c"):
    reply += os.read(0, 1)
with open(log, "w") as f:
    f.write("press " + press.hex() + "\n")
    f.flush()
    while True:
        b = os.read(0, 4096)
        if not b:
            break
        f.write(b.hex() + "\n")
        f.flush()
"""


def test_release_after_mouse_off():
    """A program takes the press and turns the mouse off before the button
    comes up, as one that quits on a click does: the release went to the pty
    anyway, into the shell that followed."""
    path = os.path.join(mwtlib.DIR, "quitter.log")
    win = mwtlib.Window("python3", "-c", QUITTER, path)
    at(4, 4)
    mouse.send("down", "left")
    for _ in range(50):
        if os.path.exists(path) and os.path.getsize(path):
            break
        time.sleep(0.05)
    mouse.send("up", "left")
    # Delete after it, through the same vinput: once it is there, a release
    # sent would be there before it
    mouse.send("key", "Delete")
    delete = b"\033[3~".hex()
    for _ in range(100):
        with open(path) as f:
            if delete in f.read():
                break
        time.sleep(0.05)
    with open(path) as f:
        lines = f.read().split()
    check(lines[:2] == ["press", x10(0, 4, 4).hex()], "the press went to the program", repr(lines))
    check(lines[2:] == [delete], "and no release after it turned the mouse off", repr(lines[2:]))
    win.close()


def test_release_after_shift_click():
    """INPUT21: the program holds the left button, Shift and the right one
    click, which is mwt's, then the left comes up: the release is the
    program's."""
    log = session(b"\033[?1000;1006h")
    at(6, 6)
    mouse.send("down", "left")
    log.take(sgr(0, 6, 6))
    mouse.send("hold", "shift")
    mouse.send("click", "right")
    mouse.send("release", "shift")
    time.sleep(0.4)
    mouse.send("up", "left")
    want = sgr(0, 6, 6, False)
    got = log.take(want)
    check(got == want, "the program's release after a click of mwt's", f"got {got!r}, expected {want!r}")
    log.close()


def test_wheel_sideways():
    """INPUT27, INPUT28: sideways the wheel only reports, 66 left and 67 right,
    and these buttons come up again, as in xterm; 64 and 65 do not. A
    touchpad's travel of touchpad_step (10 px) is one step."""
    log = session(b"\033[?1000;1006h")
    at(9, 4)
    mouse.send("scroll", 10, 0)
    expect(log, "a step right is 67, pressed and let go", sgr(67, 9, 4) + sgr(67, 9, 4, False))
    mouse.send("scroll", -10, 0)
    expect(log, "a step left is 66, pressed and let go", sgr(66, 9, 4) + sgr(66, 9, 4, False))
    log.close()


def test_side_buttons():
    """INPUT20: the four side buttons are 128 to 131."""
    log = session(b"\033[?1000;1006h")
    at(9, 4)
    r = mouse.send("click", "side")
    if r != "ok":
        check(False, "vinput presses the side buttons", r)
        log.close()
        return
    expect(log, "side is 128, pressed and let go", sgr(128, 9, 4) + sgr(128, 9, 4, False))
    for name, code in (("extra", 129), ("forward", 130), ("back", 131)):
        mouse.send("click", name)
        expect(log, f"{name} is {code}, pressed and let go", sgr(code, 9, 4) + sgr(code, 9, 4, False))
    log.close()


def test_shift_during_drag():
    """1002: Shift during the program's drag leaves the drag the program's, and
    a Shift drag stays a selection when Shift goes first."""
    log = session(b"\033[?1002;1006h")
    at(2, 2)
    mouse.send("down", "left")
    log.take(sgr(0, 2, 2))
    at(4, 2)
    log.take(sgr(32, 4, 2))
    mouse.send("hold", "shift")
    at(6, 2)
    expect(log, "Shift during the program's drag: the move is its", sgr(36, 6, 2))
    mouse.send("release", "shift")
    mouse.send("up", "left")
    expect(log, "and so is the release", sgr(0, 6, 2, False))
    mouse.send("hold", "shift")
    mouse.send("down", "left")
    mouse.send("release", "shift")
    at(8, 2)
    mouse.send("up", "left")
    expect(log, "a selection's drag sends the program nothing when Shift goes first", b"")
    log.close()


def test_device_gone():
    """The only pointer and keyboard go away with a button down, as a pulled USB
    device does: the compositor sends no release and no leave. A program in
    mouse mode waited for the release, and the focus stayed in."""
    log = session(b"\033[?1002;1006;1004h")
    at(5, 5)
    mouse.send("down", "left")
    log.take(sgr(0, 5, 5))
    mouse.p.kill()
    mouse.p.wait()
    # no keyboard is left for Delete, and a new one would bring the focus back
    want = b"\033[O" + sgr(0, 5, 5, False)
    got = log.take(want)
    check(got == want, "a device gone with a button down: focus out and a release", f"got {got!r}")
    log.close()


def test_shift_let_go_first():
    """Shift and a drag select also in mouse mode. Shift let go before the
    button: the release went to the program, which never saw the press, and
    nothing was copied."""
    log = session(b"\033[?1000;1006hauswahl-hier\r\n")
    subprocess.run(["wl-copy", "-p", "vorher"], check=True)
    at(0, 0)
    mouse.send("hold", "shift")
    mouse.send("down", "left")
    at(6, 0)
    mouse.send("release", "shift")
    time.sleep(0.1)
    mouse.send("up", "left")
    expect(log, "Shift let go first: the program gets neither press nor release", b"")
    time.sleep(0.3)
    got = subprocess.run(["wl-paste", "-p", "-n"], capture_output=True, text=True, timeout=5).stdout
    check(got == "auswahl", "and the selection is copied", f"primary is {got!r}")
    # the other way: the program's press, Shift held at the release
    at(3, 3)
    mouse.send("down", "left")
    log.take(sgr(0, 3, 3))
    mouse.send("hold", "shift")
    mouse.send("up", "left")
    mouse.send("release", "shift")
    expect(log, "Shift held at the release of the program's press: the release is its", sgr(4, 3, 3, False))
    log.close()


def primary():
    return subprocess.run(["wl-paste", "-p", "-n"], capture_output=True, text=True, timeout=5).stdout


def numbers(text):
    """The numbers of seq's lines a selection holds, whole or cut."""
    return [int(n) for n in re.findall(r"^\d+", text, re.M)]


# 1 to 300 on the screen: rows 0 to 22 show 278 to 300, row 23 the cursor
SEQ = b"".join(b"%d\r\n" % i for i in range(1, 301))


def drag_out(row, y, hold, back=None, wiggle=False):
    """A drag from the first column of row to y on the screen, held there
    without a move hold seconds, or with wiggle moved sideways every 10 ms;
    with back, then over that row of the text for back seconds. The numbers
    it selected."""
    subprocess.run(["wl-copy", "-p", "vorher"], check=True)
    time.sleep(0.3)
    px, _, _ = at(0, row)
    mouse.send("down", "left")
    mouse.send("move", px, y)
    end = time.monotonic() + hold
    while wiggle and time.monotonic() < end:
        px ^= 1
        mouse.send("move", px, y)
        time.sleep(0.01)
    time.sleep(max(end - time.monotonic(), 0))
    if back is not None:
        at(0, back[0])
        time.sleep(back[1])
    mouse.send("up", "left")
    got = mwtlib.until(lambda: primary() != "vorher")
    return numbers(primary()) if got else []


def test_drag_scrolls_on():
    """INPUT33: a selection dragged past the top or bottom scrolls on while the
    pointer rests there, a row each 25 ms, and stops when the pointer is back
    over the text or the button let go. A move scrolled one row before."""
    log = session(SEQ)
    x, y, w, h = rect()
    got = drag_out(22, max(y - 10, 0), 0.6)
    # the anchor's line from its first column: "3" of 300
    check(got and got[-1] == 3 and got[0] <= 278 - 10,
          "dragged above the window and held still, the view scrolls on into the history",
          f"selected {got[:1]} to {got[-1:]}")
    # forward: the view scrolled back first, the drag from the top row down
    for _ in range(20):
        mouse.send("wheel", -1)
        time.sleep(0.02)
    time.sleep(0.3)
    got = drag_out(0, y + h + 10, 0.6)
    check(len(got) >= 24 + 10, "dragged below the window and held still, the view scrolls on forward",
          f"selected {len(got)} lines")
    log.close()
    # moves there do not hold the timer back
    log = session(SEQ)
    got = drag_out(22, max(y - 10, 0), 0.6, wiggle=True)
    check(got and got[0] <= 278 - 10, "moved about above the window, the view scrolls at the same rate",
          f"selected {got[:1]} to {got[-1:]}")
    log.close()

    # back over the text after a short while: the view stops there; a
    # timer going on would scroll 60 rows in the time held
    log = session(SEQ)
    x, y, w, h = rect()
    got = drag_out(22, max(y - 10, 0), 0.15, (5, 1.5))
    rows = 283 - got[0] if got else -1
    check(1 <= rows <= 20, "back over the text, the view and the selection stop growing",
          f"scrolled {rows} rows")
    # let go in the padding at the top: the view stops there too
    got = drag_out(22, y, 0.3)
    time.sleep(0.6)
    at(0, 0)
    for _ in range(3):
        mouse.send("click", "left")
    mwtlib.until(lambda: primary() != "vorher" and "\n" not in primary().strip())
    row0 = numbers(primary())
    check(got and row0 and row0[0] == got[0], "let go in the padding at the top, the view stops",
          f"selected from {got[:1]}, the top row now {row0}")
    log.close()

    # at the end of the history the timer stops: mwt sleeps, where a
    # timer going on would wake it 40 times a second
    log = session(SEQ)
    x, y, w, h = rect()

    def wakeups():
        with open(f"/proc/{log.win.proc.pid}/status") as f:
            return int(re.search(r"^voluntary_ctxt_switches:\s+(\d+)", f.read(), re.M).group(1))
    px, _, _ = at(0, 0)
    mouse.send("down", "left")
    mouse.send("move", px, y + h + 10)
    time.sleep(0.3)
    n = wakeups()
    time.sleep(1)
    n = wakeups() - n
    mouse.send("up", "left")
    check(n < 10, "held past the end of the history, the timer stops", f"mwt woke {n} times in a second")
    log.close()


def test_leave_lets_go():
    """A leave with the button down, as sway's hide_cursor when-typing gives at
    any key: the release goes to no one, and the enter comes only after it. The
    button counts as let go at the leave: the selection is copied, a program in
    mouse mode gets the release, and the pointer back on the window drags
    nothing, nor scrolls the view at its top row of pixels."""
    mwtlib.hide_when_typing(True)
    log = session(SEQ)
    x, y, w, h = rect()
    subprocess.run(["wl-copy", "-p", "vorher"], check=True)
    time.sleep(0.3)
    px, _, _ = at(0, 22)
    mouse.send("down", "left")
    at(0, 20)
    mouse.send("hold", "shift")
    mouse.send("release", "shift")
    got = mwtlib.until(lambda: primary() != "vorher")
    check(got and numbers(primary())[:2] == [298, 299], "a leave with the button down copies the selection",
          f"primary is {primary()!r}")
    mouse.send("up", "left")
    at(0, 10)
    mouse.send("move", px, y)
    time.sleep(0.6)
    at(0, 0)
    for _ in range(3):
        mouse.send("click", "left")
    mwtlib.until(lambda: "\n" not in primary().strip() and numbers(primary()) != [298, 299, 3])
    check(numbers(primary()) == [278], "back on the window, the pointer drags nothing and the view stays",
          f"the top row now {primary()!r}")
    log.close()

    log = session(b"\033[?1002;1006h")
    at(2, 2)
    mouse.send("down", "left")
    log.take(sgr(0, 2, 2))
    mouse.send("hold", "shift")
    mouse.send("release", "shift")
    expect(log, "a program in mouse mode gets the release at the leave", sgr(0, 2, 2, False))
    mouse.send("up", "left")
    at(4, 4)
    at(5, 5)
    expect(log, "and nothing at the release that went to no one, nor a move after", b"")
    log.close()
    mwtlib.hide_when_typing(False)


def test_resize_forgets_press():
    """SEL20: a resize forgets the press before, so a press on the same cell
    soon after counts one and selects nothing. The same two clicks as far
    apart again after it, with no resize between: they make a double click,
    else the resize took too long to tell anything."""
    log = session(b"wort-eins zwei\r\n")

    def shown(x, y, w, h, ch):
        # polled without a pause: the time goes into how far apart the clicks are
        end = time.monotonic() + 2.0
        while time.monotonic() < end:
            if mwtlib.pixel(x + w // 2, y + h + 3 * ch - 1) == mwtlib.BG:
                return True
        return False

    def clicks(resize, wait=0.0):
        subprocess.run(["wl-copy", "-p", "vorher"], check=True)
        time.sleep(0.3)
        _, _, ch = at(2, 0)
        x, y, w, h = rect()
        cw = (w - 2 * mwtlib.PAD) // 80
        t0 = time.monotonic()
        mouse.send("click", "left")
        if resize:
            # Taller at the bottom edge only, the cell staying where it was.
            # Until sway shows the window at its new size, with mwt's commit
            # of it, the clicks are lost (mwt's Wayland log has no button
            # for them): shown once the new last pixel row has mwt's
            # background. The commit comes after update_grid(), so the press
            # is forgotten by then.
            mwtlib.swaymsg('[app_id="mwt"]', "resize", "grow", "down", str(3 * ch), "px")
            check(shown(x, y, w, h, ch), "the window shown at its new size within 2 s")
        else:
            time.sleep(wait)
        mouse.send("move", x + mwtlib.PAD + 2 * cw + cw // 2, y + mwtlib.PAD + ch // 2)
        mouse.send("click", "left")
        took = time.monotonic() - t0
        if resize:
            # a third: a double click with the second, which must have hit
            # the word; a press kept from before would make it a triple
            mouse.send("click", "left")
        time.sleep(0.3)
        got = subprocess.run(["wl-paste", "-p", "-n"], capture_output=True, text=True, timeout=5).stdout
        return got, took

    got, took = clicks(True)
    control, took2 = clicks(False, took)
    print(f"info: the clicks around the resize {took * 1000:.0f} ms apart, of {mwtlib.DOUBLE_CLICK_MS} for a double click",
          flush=True)
    check(control == "wort-eins", f"two clicks {took2 * 1000:.0f} ms apart are a double click",
          f"primary is {control!r}: the resize took too long to tell")
    check(got == "wort-eins", "a click after a resize counts one, the next makes a double click",
          f"primary is {got!r}")
    log.close()


def test_clicks_over_a_wrap():
    """SEL2, SEL3: a double click takes a word whole that its line wraps, a triple
    click the line, from either row."""
    url = "https://example.org/" + "a/" * 35 + "ende.html"  # 99 characters
    log = session(b"siehe " + url.encode() + b" dort\r\n")
    for row, col in ((0, 40), (1, 3)):
        for count, want in ((2, url), (3, f"siehe {url} dort")):
            time.sleep(0.6)  # none of the clicks before counts on
            at(col, row)
            for _ in range(count):
                mouse.send("click", "left")
            mwtlib.until(lambda: primary() == want, 2.0)
            got = primary()
            check(got == want, f"{count} clicks in row {row} of a line of two rows", f"primary is {got!r}")
    log.close()


def main():
    global mouse
    # Its virtual keyboard also keeps one on the seat, without one no window has focus.
    mouse = Mouse()
    test_buttons_sgr()
    test_edges()
    test_buttons_x10()
    test_drag()
    test_any_motion()
    test_wheel()
    test_wheel_alternate_screen()
    test_wheel_sideways()
    test_side_buttons()
    test_modifiers()
    test_off()
    test_x10_limit()
    test_shift_let_go_first()
    test_release_after_mouse_off()
    test_release_after_shift_click()
    test_drag_scrolls_on()
    test_shift_during_drag()
    test_clicks_over_a_wrap()
    test_resize_forgets_press()
    test_leave_lets_go()
    test_device_gone()  # last: it takes the mouse away
    mouse.close()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
