#!/usr/bin/env python3
"""Random scenes against a build with -DMWT_CHECK_REDRAW, which compares each frame
with the whole grid drawn from scratch and reports a difference on stderr. A scene
mixes output (regions, scrolling, the alternate screen, wide characters),
resizes and zooms with a selection made and ended and the view scrolled back,
with pauses so that frames fall between them. After each step
the scene's stderr is read; a report fails with the seed, the step and the steps
before it. REDRAW_SECONDS bounds the run (120), REDRAW_SEED starts the seeds (a random one
without it, so that each run sees other scenes; it is printed),
REDRAW_ONLY=marked or held runs that step alone. The comparison is of the
buffer in memory before its commit: the damage and the offset in the pool that
the compositor shows are not in it, tests/pixel.py's partial redraws see those.
The check says nothing of a way to a picture that no scene took: the build says
each on stderr the first time a window takes it (draw_way() in show.c), and each of
WANT must have been taken once the scenes that take them whatever the seed are
through (each_way, selection_ends_with_move). One step makes the window smaller with
the pointer while output comes.
Run with `make redraw`, or in `make evil`, through tests/headless.sh."""
import os
import random
import re
import subprocess
import sys
import threading
import time

import mwtlib
from mwtlib import PAD, Mouse, Window, check, combo, finish, rect, settle

REPORT = re.compile(r"AddressSanitizer|runtime error|redraw check failed")
# The ways a frame came to its picture, of every window so far (draw_way() in show.c)
WAY = re.compile(r"^mwt: redraw way: (\S+)$", re.M)
WAYS = set()
# Those a scene here takes whatever the seed, under a compositor that holds
# the buffer it shows, as sway's pixman renderer does. Not among them:
# too-tall, a block in a grid taller than its buffer, which only a window
# made smaller with the pointer has, when a frame falls into its wait
# (drag_smaller), and Ctrl+Shift+PgUp held while output comes (zoom_held); same, the buffer shown last drawn in again, which only a
# compositor that lets go of it at once gives (make gles).
WANT = ["full", "catch-up", "lag", "scroll", "scroll-copy", "region", "whole", "anew",
        "shown", "none", "sel-ends"]
# long words with punctuation
WORDS = [b"example.org/a", b"localhost:8080/x?y=1", b"de.wikipedia.org/wiki/Terminal"]
SIZES = [(80, 24), (40, 12), (100, 30), (20, 6)]
ZOOM_MIN = mwtlib._config(r"zoom_min_pt = (\d+)")
ZOOM_MAX = mwtlib._config(r"zoom_max_pt = (\d+)")
FONT_PT = mwtlib._config(r"font_spec = \"[^\"]*size=(\d+)")
ZOOM_STEP = mwtlib._config(r"zoom_step_pt = (\d+)")
ONLY = os.environ.get("REDRAW_ONLY")  # "marked" or "held": that step alone, to look into one case


def piece(r):
    """One piece of output, as programs write them."""
    y, x, n = r.randrange(1, 31), r.randrange(1, 101), r.randrange(1, 5)
    k = r.randrange(26)
    if k < 6:
        return b"\033[3%dmzeile %d %s\033[0m\r\n" % (r.randrange(8), r.randrange(1000), b"x" * r.randrange(90))
    return {
        6: b"\033[%d;%dH" % (y, x), 7: b"\033[%d;%dH%s" % (y, x, r.choice(WORDS)),
        8: b"see %s and more\r\n" % r.choice(WORDS),
        9: "漢字 äöü ".encode() * r.randrange(1, 6),
        10: b"\033[%dm" % r.choice([0, 1, 2, 4, 7, 9, 31, 42, 95, 106]),
        11: b"\033[38;5;%dm" % r.randrange(256), 12: b"\033[48;2;%d;40;90m" % r.randrange(256),
        13: b"\033[K", 14: b"\033[1K", 15: b"\033[%d@" % n, 16: b"\033[%dP" % n, 17: b"\033[%dX" % n,
        18: b"\033[%dL" % n, 19: b"\033[%dM" % n, 20: b"\033[%dS" % n, 21: b"\033[%dT" % n,
        22: b"\033[%d;%dr" % (min(y, 10), max(y, 11)), 23: b"\033[r",
        24: r.choice([b"\033[?1049h", b"\033[?1049l"]),
        25: r.choice([b"\033[?25l", b"\033[?25h", b"\033[2J", b"\033M\033M", b"\033[22;1H\n\n\n"]),
    }[k]


class Scene:
    """One window, and where its cells are as it changes size."""

    def __init__(self, seed, mouse, log):
        self.r = random.Random(seed)
        self.mouse = mouse
        self.cols, self.rows = self.r.choice(SIZES)
        self.win = Window(geometry=f"{self.cols}x{self.rows}", stderr=log)
        settle()
        _, _, w, h = rect()
        self.cw, self.ch = (w - 2 * PAD) / self.cols, (h - 2 * PAD) / self.rows
        self.cells = self.cw, self.ch  # of the font mwt started with, zoom steps from it
        self.zoom = 0
        self.done = []

    def point(self, col=None, row=None):
        x, y, w, h = rect()
        col = self.r.randrange(self.cols) if col is None else col
        row = self.r.randrange(self.rows) if row is None else row
        px = min(x + w - 1, int(x + PAD + (col + 0.5) * self.cw))
        py = min(y + h - 1, int(y + PAD + (row + 0.5) * self.ch))
        return px, py

    def grid_from_rect(self):
        """After a resize the cells stay and the grid changes."""
        _, _, w, h = rect()
        self.cols, self.rows = max(1, int((w - 2 * PAD) // self.cw)), max(1, int((h - 2 * PAD) // self.ch))

    def zoomed(self, key):
        """After a zoom the window stays, the cells change and the grid with
        them. The cells by the font's size, font_spec's at the start (config.h):
        near enough for a point to aim at and a row to write to."""
        self.zoom = {"Prior": min(self.zoom + ZOOM_STEP, ZOOM_MAX - FONT_PT),
                     "Next": max(self.zoom - ZOOM_STEP, ZOOM_MIN - FONT_PT), "Home": 0}[key]
        self.cw, self.ch = (c * (FONT_PT + self.zoom) / FONT_PT for c in self.cells)
        self.grid_from_rect()

    def step(self):
        r = self.r
        k = r.randrange(128) if not ONLY else {"marked": 108, "held": 123}[ONLY]
        if k < 45:
            out = b"".join(piece(r) for _ in range(r.randrange(1, 25)))
            self.win.feed(out)
            what = f"output, {len(out)} bytes"
        elif k < 56:
            w, h = r.randrange(120, 950), r.randrange(80, 650)
            mwtlib.resize("mwt", w, h)
            time.sleep(0.15)
            self.grid_from_rect()
            what = f"resize to {w}x{h} px, {self.cols}x{self.rows}"
        elif k < 66:
            a, b = self.point(), self.point()
            self.mouse.send("move", *a)
            self.mouse.send("down", "left")
            for i in range(1, 4):
                self.mouse.send("move", a[0] + (b[0] - a[0]) * i // 3, a[1] + (b[1] - a[1]) * i // 3)
                if r.random() < 0.5:
                    self.win.feed(piece(r))
            self.mouse.send("up", "left")
            what = f"a selection from {a} to {b}"
        elif k < 70:
            self.mouse.send("move", *self.point())
            self.mouse.send(r.choice(["click", "dclick"]), "left")
            time.sleep(0.35)  # two of them are no double click
            what = "a click"
        elif k < 86:
            self.mouse.send("move", *self.point())
            n = r.choice([-3, -1, 1, 2])
            self.mouse.send("wheel", n)
            what = f"wheel {n}"
        elif k < 92:
            key, mod = r.choice([("Prior", "shift"), ("Next", "shift"), ("End", "shift")])
            combo(key, mod)
            what = f"Shift+{key}"
        elif k < 100:
            self.win.feed(b"\033[?1049h" if r.random() < 0.5 else b"\033[?1049l\033[r")
            what = "the alternate screen in or out"
        elif k < 108:
            key = r.choice(["Prior", "Prior", "Next", "Next", "Home"])
            combo(key, "ctrl", "shift")
            time.sleep(0.15)
            self.zoomed(key)
            what = f"Ctrl+Shift+{key}, about {self.cols}x{self.rows}"
        elif k >= 123:
            what = self.zoom_held()
        else:
            what = self.marked_scroll()
        self.done.append(what)
        time.sleep(r.choice([0, 0, 0.01, 0.03, 0.1]))

    def zoom_held(self):
        """A zoom key held while output comes: each repeat a new font, the old
        grid in its cells until the repeats rest (too-tall for PgUp), then
        Home, which also takes the grid before the timer does. Home brings
        back the cells mwt started with, which a held key leaves unknown."""
        r = self.r
        key, ms = r.choice(["Prior", "Next"]), r.choice([800, 1200])
        held = subprocess.Popen(["wtype", "-k", "Shift_L", "-M", "ctrl", "-M", "shift", "-P", key,
                                 "-s", str(ms), "-p", key, "-m", "shift", "-m", "ctrl"])
        while held.poll() is None:
            self.win.feed(b"".join(piece(r) for _ in range(r.randrange(1, 6))))
            time.sleep(0.03)
        combo("Home", "ctrl", "shift")
        time.sleep(0.15)
        self.zoomed("Home")
        return f"Ctrl+Shift+{key} held {ms} ms with output, then Home"

    def marked_scroll(self):
        """Rows that move without going into the history (the alternate screen, a
        region below the first row, DL) while a selection is made, or one ends:
        in the frame that has both, the block moves with the selection's rows
        (draw_shift), and the rows its pixels went to are drawn anew where it
        ended (term_moved). A selection ends by a click while a writer scrolls,
        so that the end and a move fall between the same two frames."""
        r, rows = self.r, self.rows
        top = r.choice([1, 1, 2, 3]) if rows > 4 else 1
        setup = b"\033[?1049h" if top == 1 or r.random() < 0.5 else b""
        fill = b"".join(b"\033[%d;1Hzeile %d %s" % (y, y, WORDS[y % 3]) for y in range(1, rows + 1))
        region = b"\033[%d;%dr" % (top, rows) if top > 1 else b""
        self.win.feed(setup + fill + region)
        time.sleep(0.05)
        scroll = r.choice([b"\033[%d;1H\nneu example.org/n" % rows, b"\033[%d;1H\033[M" % top,
                           b"\033[%dS" % r.randrange(1, 4)])
        how = r.choice(["selection", "selection ending"])
        row = r.randrange(top - 1, rows)
        a, b = self.point(col=0, row=row), self.point(col=r.randrange(4, 12), row=min(rows - 1, row + r.randrange(2)))
        self.mouse.send("move", *a)
        self.mouse.send("down", "left")
        self.mouse.send("move", *b)
        self.mouse.send("up", "left")
        time.sleep(0.05)
        if how == "selection ending":
            stop = threading.Event()

            def writer():
                while not stop.is_set():
                    self.win.feed(scroll)
                    time.sleep(0.004)

            self.mouse.send("move", *self.point())
            th = threading.Thread(target=writer)
            th.start()
            time.sleep(r.choice([0, 0.01, 0.03]))
            self.mouse.send("click", "left")
            time.sleep(0.05)
            stop.set()
            th.join()
        else:
            for _ in range(r.randrange(1, 6)):
                self.win.feed(scroll)
                time.sleep(r.choice([0, 0.003, 0.01]))
        time.sleep(0.35)  # the next click is no double click
        if r.random() < 0.5:
            self.win.feed(b"\033[r\033[?1049l")
        return f"rows move with a {how} at row {row}, region from {top}{', alternate screen' if setup else ''}"

    def close(self):
        self.win.feed(b"\033[?1049l\033[r")
        self.win.close()


def reported(path):
    with open(path, errors="replace") as f:
        log = f.read()
    WAYS.update(WAY.findall(log))
    m = REPORT.search(log)
    return log[m.start():m.start() + 400] if m else None


def drag_smaller(mouse):
    """A window made smaller with Super and the right button while output
    keeps coming, with a rest: the grid follows only after the last step
    (resize_delay_ms in config.h), at a size both buffers may have drawn
    already, and the cells it no longer has are cleared all the same."""
    log = os.path.join(mwtlib.DIR, "drag.log")
    mwtlib.swaymsg("floating_modifier", "Mod4", "normal")
    win = Window(geometry="80x24", stderr=log)
    settle()
    stop = threading.Event()

    def writer():
        n = 0
        while not stop.is_set():
            win.feed(b"\033[7mzeile %d %s\033[0m\r\n" % (n, b"x" * 70))
            n += 1
            time.sleep(0.005)

    th = threading.Thread(target=writer)
    th.start()
    x, y, w, h = rect()
    x0, y0 = x + w * 3 // 4, y + h * 3 // 4
    mouse.send("move", x0, y0)
    mouse.send("hold", "super")
    mouse.send("down", "right")
    for tx, ty, rest in ((x0 - 300, y0 - 150, 0.4), (x0 - 420, y0 - 230, 0.4)):
        for i in range(1, 11):
            mouse.send("move", x0 + (tx - x0) * i // 10, y0 + (ty - y0) * i // 10)
            time.sleep(0.02)
        x0, y0 = tx, ty
        time.sleep(rest)
    mouse.send("up", "right")
    mouse.send("release", "super")
    time.sleep(0.3)
    stop.set()
    th.join()
    settle()
    rep = reported(log)
    _, _, w1, h1 = rect()
    check(not rep and w1 < w, "a window made smaller with the pointer: each frame as a full redraw",
          f"{w}x{h} to {w1}x{h1}: {rep}")
    win.close()


def selection_ends_with_move(mouse):
    """A selection that a scroll in a region ends (SEL19): its pixels move up
    with the rows, and the rows they went to are drawn without it. Across the
    region's last row, a line feed there; within it, a changed line and two
    line feeds; and a region from the first row, across its last row: RI at
    its top, then a line feed at its bottom in the same write, which scrolls
    into the history while the move waits to be told (VT39)."""
    for name, region, sel, out in (
            ("across the region's end", b"\033[10;25r", (24, 26), b"\033[25;1H\n"),
            ("a changed line", b"\033[10;25r", (11, 13), b"\033[11;5HZ\033[25;1H\n\n"),
            ("a move told as the region scrolls into the history", b"\033[1;21r", (20, 24),
             b"\033[1;1H\033M\033[21;1H\n")):
        log = os.path.join(mwtlib.DIR, "selmove.log")
        win = Window(geometry="80x30", stderr=log)
        fill = b"".join(b"\033[%d;1Hzeile %d %s" % (y, y, WORDS[y % 3]) for y in range(1, 31))
        win.feed(fill + region)
        settle()
        x, y, w, h = rect()
        cw, ch = (w - 2 * PAD) / 80, (h - 2 * PAD) / 30
        at = lambda col, row: (int(x + PAD + (col + 0.5) * cw), int(y + PAD + (row - 0.5) * ch))
        mouse.send("move", *at(0, sel[0]))
        mouse.send("down", "left")
        mouse.send("move", *at(10, sel[1]))
        mouse.send("up", "left")
        settle()
        prim = subprocess.run(["wl-paste", "-p", "-n"], capture_output=True, text=True, timeout=5).stdout
        check(prim.startswith(f"zeile {sel[0]} "), f"the selection for it is made, {name}", repr(prim[:40]))
        win.feed(out)
        settle()
        rep = reported(log)
        check(not rep, f"a selection a scroll in a region ends, {name}: each frame as a full redraw",
              rep or "")
        win.feed(b"\033[r")
        win.close()
        time.sleep(0.35)  # the next press is no double click


def each_way():
    """The ways to a picture that output alone takes, one after the other, with
    frames between the steps: the picture started further on in its pool for a
    screen that scrolls, to the pool's end and over it; the whole picture
    moved for a region with one row below it, as an editor's with its mode
    line; a region's rows copied where more rows lie outside it than in it; a
    block that moved, with each of its rows written again in the same write;
    and a row written again as it is with the cursor back where it was, which
    is no frame. Each frame against a full redraw, as in every scene."""
    log = os.path.join(mwtlib.DIR, "ways.log")
    win = Window(geometry="80x24", stderr=log)
    win.feed(b"".join(b"\033[%d;1Hzeile %d %s" % (y, y, WORDS[y % 3]) for y in range(1, 25)))
    settle()
    # the same row again, the cursor saved and put back: nothing to draw
    win.feed(b"\0337\033[5;1Hzeile 5 %s\0338" % WORDS[5 % 3])
    settle()
    # ninety line feeds in the last row, a few to a frame: nearly four screens
    win.feed(b"\033[24;1H")
    for i in range(90):
        win.feed(b"\r\nneu %d example.org/%d" % (i, i))
        time.sleep(0.015)
    settle()
    for region, rows in ((b"\033[1;23r\033[23;1H", 6), (b"\033[5;10r\033[10;1H", 4)):
        win.feed(region)
        for i in range(rows):
            win.feed(b"\r\nregion %d" % i)
            time.sleep(0.05)
        settle()
    # in the region of rows 5 to 10 still: a line feed, and each row anew
    win.feed(b"\033[10;1H\r\n" + b"".join(b"\033[%d;1Hganz %d" % (y, y) for y in range(5, 11)))
    settle()
    rep = reported(log)
    check(not rep, "each way to a picture output alone takes: each frame as a full redraw", rep or "")
    win.feed(b"\033[r")
    win.close()


def main():
    if b"redraw check failed" not in open(mwtlib.MWT, "rb").read():
        check(False, "mwt is a build with -DMWT_CHECK_REDRAW")
        return finish()
    mouse = Mouse()
    selection_ends_with_move(mouse)
    drag_smaller(mouse)
    each_way()
    # sway's gles2 renderer lets go of a buffer at once (make gles): which
    # of the ways mwt takes then is not measured yet, so they are only said
    held = os.environ.get("MWT_RENDERER", "pixman") != "gles2"
    missing = [w for w in WANT if w not in WAYS]
    if held:
        check(not missing, "each way a frame comes to its picture is taken by a scene",
              "not taken: " + " ".join(missing))
    end = time.time() + float(os.environ.get("REDRAW_SECONDS", "120"))
    seed = int(os.environ.get("REDRAW_SEED") or random.SystemRandom().randrange(1, 10**9))
    print(f"info: scenes from REDRAW_SEED={seed}", flush=True)
    scenes = steps = 0
    bad = None
    while time.time() < end and not bad:
        log = os.path.join(mwtlib.DIR, f"redraw{seed}.log")
        sc = Scene(seed, mouse, log)
        for i in range(60):
            sc.step()
            steps += 1
            rep = reported(log)
            if rep:
                bad = f"seed {seed}, step {i}: {rep.strip()}\n  steps: " + "\n         ".join(sc.done[-8:])
                break
            if time.time() > end:
                break
        settle()
        rep = rep or reported(log)
        if rep and not bad:
            bad = f"seed {seed}, at its end: {rep.strip()}\n  steps: " + "\n         ".join(sc.done[-8:])
        sc.close()
        scenes += 1
        seed += 1
    mouse.close()
    print(f"info: {scenes} scenes, {steps} steps")
    print("info: ways taken: " + " ".join(sorted(WAYS)))
    check(not bad, "random scenes: each frame as a full redraw", bad or "")
    return finish()


if __name__ == "__main__":
    sys.exit(main())
