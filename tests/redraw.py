#!/usr/bin/env python3
"""Random scenes against a build with -DMWT_CHECK_REDRAW, which compares each frame
with the whole grid drawn from scratch and reports a difference on stderr. A scene
mixes output (regions, scrolling, the alternate screen, URLs, wide characters),
resizes and zoom with a selection made and ended, the pointer over a URL and the
view scrolled back, with pauses so that frames fall between them. After each step
the scene's stderr is read; a report fails with the seed, the step and the steps
before it. REDRAW_SECONDS bounds the run (120), REDRAW_SEED starts the seeds (1),
REDRAW_ONLY=marked or link runs that step alone. The comparison is of the
buffer in memory before its commit: the damage and the offset in the pool that
the compositor shows are not in it, tests/pixel.py's partial redraws see those.
Run with `make redraw`, or in `make evil`, through tests/headless.sh."""
import os
import random
import re
import sys
import threading
import time

import mwtlib
from mwtlib import PAD, Mouse, Window, check, combo, finish, rect, settle, swaymsg

REPORT = re.compile(r"AddressSanitizer|runtime error|redraw check failed")
URLS = [b"https://example.org/a", b"http://localhost:8080/x?y=1", b"https://de.wikipedia.org/wiki/Terminal"]
SIZES = [(80, 24), (40, 12), (100, 30), (20, 6)]
ONLY = os.environ.get("REDRAW_ONLY")  # "marked" or "link": that step alone, to look into one case


def piece(r):
    """One piece of output, as programs write them."""
    y, x, n = r.randrange(1, 31), r.randrange(1, 101), r.randrange(1, 5)
    k = r.randrange(26)
    if k < 6:
        return b"\033[3%dmzeile %d %s\033[0m\r\n" % (r.randrange(8), r.randrange(1000), b"x" * r.randrange(90))
    return {
        6: b"\033[%d;%dH" % (y, x), 7: b"\033[%d;%dH%s" % (y, x, r.choice(URLS)),
        8: b"see %s and more\r\n" % r.choice(URLS),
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
        self.done = []

    def point(self, col=None, row=None):
        x, y, w, h = rect()
        col = self.r.randrange(self.cols) if col is None else col
        row = self.r.randrange(self.rows) if row is None else row
        px = min(x + w - 1, int(x + PAD + (col + 0.5) * self.cw))
        py = min(y + h - 1, int(y + PAD + (row + 0.5) * self.ch))
        return px, py

    def grid_from_rect(self, zoomed):
        """After a resize the cells stay and the grid changes; after a zoom the
        grid stays (floating) and the cells change."""
        _, _, w, h = rect()
        if zoomed:
            self.cw, self.ch = (w - 2 * PAD) / self.cols, (h - 2 * PAD) / self.rows
        else:
            self.cols, self.rows = max(1, int((w - 2 * PAD) // self.cw)), max(1, int((h - 2 * PAD) // self.ch))

    def step(self):
        r = self.r
        k = r.randrange(122) if not ONLY else {"marked": 100, "link": 115}[ONLY]
        if k < 45:
            out = b"".join(piece(r) for _ in range(r.randrange(1, 25)))
            self.win.feed(out)
            what = f"output, {len(out)} bytes"
        elif k < 53:
            w, h = r.randrange(120, 950), r.randrange(80, 650)
            swaymsg('[app_id="mwt"]', "resize", "set", f"{w}px", f"{h}px")
            time.sleep(0.15)
            self.grid_from_rect(False)
            what = f"resize to {w}x{h} px, {self.cols}x{self.rows}"
        elif k < 56:
            key = r.choice(["plus", "minus", "0"])
            combo(key, "ctrl", "shift")
            time.sleep(0.15)
            self.grid_from_rect(True)
            what = f"zoom {key}"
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
        elif k < 78:
            self.win.feed(b"\033[%d;1H%s" % (r.randrange(1, self.rows + 1), r.choice(URLS)))
            time.sleep(0.05)
            p = self.point(col=r.randrange(4))
            self.mouse.send("move", *p)
            self.mouse.send("hold", "ctrl")  # the underline shows while Ctrl is held
            for _ in range(r.randrange(3)):
                time.sleep(0.03)
                self.win.feed(piece(r) if r.random() < 0.7 else b"\033[%d;1H%s" % (r.randrange(1, self.rows + 1), r.choice(URLS)))
            if r.random() < 0.5:
                self.mouse.send("move", *self.point(col=r.randrange(6)))
            if r.random() < 0.5:
                self.mouse.send("wheel", r.choice([-1, 1]))
            time.sleep(0.05)
            self.mouse.send("release", "ctrl")
            time.sleep(0.15)
            self.grid_from_rect(True)  # Ctrl and the wheel zoom
            what = f"Ctrl held, the pointer over a URL at {p}"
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
        elif k < 115:
            what = self.marked_scroll()
        else:
            what = self.link_while_scrolling()
        self.done.append(what)
        time.sleep(r.choice([0, 0, 0.01, 0.03, 0.1]))

    def marked_scroll(self):
        """Rows that move without going into the history (the alternate screen, a
        region below the first row, DL) while a link is underlined, a selection
        is made, or one ends: in the frame that has both, the block is drawn anew
        rather than moved (draw_shift)."""
        r, rows = self.r, self.rows
        top = r.choice([1, 1, 2, 3]) if rows > 4 else 1
        setup = b"\033[?1049h" if top == 1 or r.random() < 0.5 else b""
        fill = b"".join(b"\033[%d;1Hzeile %d %s" % (y, y, URLS[y % 3]) for y in range(1, rows + 1))
        region = b"\033[%d;%dr" % (top, rows) if top > 1 else b""
        self.win.feed(setup + fill + region)
        time.sleep(0.05)
        scroll = r.choice([b"\033[%d;1H\nneu https://example.org/n" % rows, b"\033[%d;1H\033[M" % top,
                           b"\033[%dS" % r.randrange(1, 4)])
        how = r.choice(["link", "selection", "selection ending"])
        row = r.randrange(top - 1, rows)
        if how == "link":
            self.mouse.send("move", *self.point(col=r.randrange(8, 14), row=row))
            self.mouse.send("hold", "ctrl")
            time.sleep(0.05)
        else:
            a, b = self.point(col=0, row=row), self.point(col=r.randrange(4, 12), row=min(rows - 1, row + r.randrange(2)))
            self.mouse.send("move", *a)
            self.mouse.send("down", "left")
            self.mouse.send("move", *b)
            self.mouse.send("up", "left")
            time.sleep(0.05)
            if how == "selection ending":
                self.mouse.send("move", *self.point())
                self.mouse.send("click", "left")
        for _ in range(r.randrange(1, 6)):
            self.win.feed(scroll)
            time.sleep(r.choice([0, 0.003, 0.01]))
        if how == "link":
            time.sleep(0.05)
            self.mouse.send("release", "ctrl")
        time.sleep(0.35)  # the next click is no double click
        if r.random() < 0.5:
            self.win.feed(b"\033[r\033[?1049l")
        return f"rows move with a {how} at row {row}, region from {top}{', alternate screen' if setup else ''}"

    def link_while_scrolling(self):
        """Ctrl comes while rows scroll without the history, with the same link
        under the pointer after each move: every row the same line. The link
        comes on between two frames (kb_modifiers), and draw()'s link_hover()
        sees the same link again and marks nothing, so draw_shift() must draw
        the block anew for t.link_on alone, no frame having shown the link."""
        r, rows = self.r, self.rows
        line = b"zeile " + URLS[0]
        self.win.feed(b"\033[?1049h" + b"".join(b"\033[%d;1H%s" % (y, line) for y in range(1, rows + 1)))
        px, py = self.point(col=8, row=r.randrange(rows))
        stop = threading.Event()

        def writer():
            while not stop.is_set():
                self.win.feed(b"\033[%d;1H\n%s" % (rows, line))
                time.sleep(0.004)

        th = threading.Thread(target=writer)
        th.start()
        time.sleep(0.05)
        for _ in range(r.randrange(2, 6)):
            # sway hides the pointer after 100 ms without motion (hide_cursor),
            # and the window gets a leave: it moves by a pixel to stay
            self.mouse.send("move", px + 1, py)
            self.mouse.send("hold", "ctrl")
            for i in range(3):
                time.sleep(0.04)
                self.mouse.send("move", px + i % 2, py)
            self.mouse.send("release", "ctrl")
            time.sleep(0.1)
        stop.set()
        th.join()
        self.win.feed(b"\033[?1049l")
        return "Ctrl while every row is the same link and rows scroll"

    def close(self):
        self.win.feed(b"\033[?1049l\033[r")
        combo("0", "ctrl", "shift")
        self.win.close()


def reported(path):
    with open(path, errors="replace") as f:
        log = f.read()
    m = REPORT.search(log)
    return log[m.start():m.start() + 400] if m else None


def main():
    if b"redraw check failed" not in open(mwtlib.MWT, "rb").read():
        check(False, "mwt is a build with -DMWT_CHECK_REDRAW")
        return finish()
    mouse = Mouse()
    end = time.time() + float(os.environ.get("REDRAW_SECONDS", "120"))
    seed = int(os.environ.get("REDRAW_SEED", "1"))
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
    check(not bad, "random scenes: each frame as a full redraw", bad or "")
    return finish()


if __name__ == "__main__":
    sys.exit(main())
