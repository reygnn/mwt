#!/usr/bin/env python3
"""What mwt really draws: screenshots from grim, compared by the pixel. The other
tests read the screen through the selection, which sees text and no colors, and
none of what partial redraws leave behind. Colors come from config.h, so changing
them does not break this. Run with `make pixel`, through tests/headless.sh."""
import json
import os
import random
import re
import subprocess
import sys
import time

import mwtlib
from mwtlib import Mouse, Window, check, combo, finish, rect, settle

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RESET = b"\033c\033[?25l"
ZOOM_MAX = mwtlib._config(r"zoom_max_pt = (\d+)")


def config():
    with open(os.path.join(ROOT, "config.h")) as f:
        s = f.read()
    named = {m[0]: int(m[1], 16) for m in re.findall(r"color_(\w+) = 0x([0-9a-f]+)", s)}
    table = re.search(r"colors16\[16\] = \{(.*?)\}", s, re.S).group(1)
    return named, [int(c, 16) for c in re.findall(r"0x([0-9a-f]+)", table)]


NAMED, COLORS16 = config()
FG, BG, CURSOR, SEL_BG = NAMED["fg"], NAMED["bg"], NAMED["cursor"], NAMED["sel_bg"]


def cube(i):
    """xterm's palette above the first 16."""
    if i >= 232:
        v = 8 + (i - 232) * 10
        return v << 16 | v << 8 | v
    i -= 16
    levels = [0, 95, 135, 175, 215, 255]
    return levels[i // 36] << 16 | levels[i // 6 % 6] << 8 | levels[i % 6]


def blend(bg, fg, a):
    out = 0
    for s in (16, 8, 0):
        out |= (((fg >> s & 255) * a + (bg >> s & 255) * (255 - a)) // 255) << s
    return out


class Grid:
    """Pixels of a cell, for a window of cols x rows and a screenshot."""

    def __init__(self, img, cols, rows):
        self.img = img
        self.cw = (img.w - 2 * mwtlib.PAD) // cols
        self.ch = (img.h - 2 * mwtlib.PAD) // rows
        self.pad = mwtlib.PAD

    def box(self, col, row):
        x0, y0 = self.pad + col * self.cw, self.pad + row * self.ch
        return x0, y0, x0 + self.cw, y0 + self.ch

    def corner(self, col, row):
        x0, y0, _, _ = self.box(col, row)
        return self.img.px(x0, y0)

    def colors(self, col, row):
        x0, y0, x1, y1 = self.box(col, row)
        return {self.img.px(x, y) for y in range(y0, y1) for x in range(x0, x1)}

    def full_rows(self, col, row, color):
        x0, y0, x1, y1 = self.box(col, row)
        return [y - y0 for y in range(y0, y1) if all(self.img.px(x, y) == color for x in range(x0, x1))]

    def full_cols(self, col, row, color):
        x0, y0, x1, y1 = self.box(col, row)
        return [x - x0 for x in range(x0, x1) if all(self.img.px(x, y) == color for y in range(y0, y1))]

    def ink(self, col, row):
        return self.colors(col, row) != {self.corner(col, row)}


def hex6(c):
    return f"{c:06x}"


def test_colors(win):
    seq = RESET
    want = []
    # 0 is the default background: after 1, so that one ignored shows
    for i in [1, 0] + list(range(2, 16)):
        seq += b"\033[48;5;%dm " % i
        want.append((f"palette {i}", COLORS16[i]))
    for i in (16, 21, 46, 196, 231, 232, 244, 255):
        seq += b"\033[48;5;%dm " % i
        want.append((f"palette {i}", cube(i)))
    for i in range(8):
        seq += b"\033[%dm " % (40 + i)
        want.append((f"SGR {40 + i}", COLORS16[i]))
        seq += b"\033[%dm " % (100 + i)
        want.append((f"SGR {100 + i}", COLORS16[8 + i]))
    seq += b"\033[48;2;1;2;3m "
    want.append(("truecolor with ;", 0x010203))
    seq += b"\033[48:2::250:128:7m "
    want.append(("truecolor with :", 0xfa8007))
    seq += b"\033[49m "
    want.append(("SGR 49", BG))
    win.feed(seq)
    g = Grid(settle(), 80, 24)
    bad = [f"{name}: {hex6(g.corner(x, 0))}, expected {hex6(c)}"
           for x, (name, c) in enumerate(want) if g.corner(x, 0) != c]
    check(not bad, f"{len(want)} background colors", "; ".join(bad))
    check(g.corner(0, 5) == BG, "the default background")


def test_attributes(win):
    win.feed(RESET
             + b"\033[4m  \033[0m "                 # 0 underline
             + b"\033[9m  \033[0m "                 # 3 strike
             + b"\033[4;31m  \033[0m "              # 6 underline takes the color
             + b"\033[2;4m  \033[0m "               # 9 dim
             + b"\033[7m  \033[0m "                 # 12 reverse
             + b"\033[7;31m  \033[0m "              # 15 reverse with a color
             + b"\033[41;7;32m  \033[0m "           # 18 reverse swaps both
             + b"HH "                               # 21 plain
             + b"\033[8mHH\033[0m "                 # 24 invisible
             + b"\033[1mHH\033[0m "                 # 27 bold
             + b"\033[41mHH\033[0m "                # 30 a background below a glyph
             + b"\033[4;9;8mHH\033[0m ")            # 33 invisible hides the lines too
    img = settle()
    g = Grid(img, 80, 24)
    under = g.full_rows(0, 0, FG)
    check(len(under) == 1, "underline is one pixel row", str(under))
    strike = g.full_rows(3, 0, FG)
    check(len(strike) == 1, "strike is one pixel row", str(strike))
    check(strike and under and strike[0] < under[0], "strike is above the underline", f"{strike} {under}")
    check(len(g.full_rows(6, 0, COLORS16[1])) == 1, "underline takes the color")
    dim = blend(BG, FG, 140)
    check(len(g.full_rows(9, 0, dim)) == 1, "dim blends into the background", f"no row of {hex6(dim)}")
    check(g.colors(12, 0) == {FG}, "reverse: the foreground fills the cell")
    check(g.colors(15, 0) == {COLORS16[1]}, "reverse with a color")
    check(g.colors(18, 0) == {COLORS16[2]}, "reverse swaps a set background too")
    check(g.ink(21, 0), "a plain H shows")
    check(not g.ink(24, 0), "invisible shows nothing")
    check(g.colors(27, 0) != g.colors(21, 0), "bold looks different")
    check(g.corner(30, 0) == COLORS16[1] and g.ink(30, 0), "a glyph over a background")
    check(not g.ink(33, 0), "invisible hides underline and strike")


def test_underline_forms(win):
    """The underline's forms and its color (RULES.md VT19, VT20, look.h LOOK11). Dots, dashes
    and the wave count their pixels from the grid's edge, so they are compared with
    that, not with the cell's."""
    win.feed(RESET
             + b"\033[4m  \033[0m "                      # 0 a line, to measure by
             + b"\033[21m  \033[0m "                     # 3 double
             + b"\033[4:2m  \033[0m "                    # 6 double, as a sub-parameter
             + b"\033[4:3m  \033[0m "                    # 9 curly
             + b"\033[4:4m  \033[0m "                    # 12 dotted
             + b"\033[4:5m  \033[0m "                    # 15 dashed
             + b"\033[4;58;5;1m  \033[0m "               # 18 a color of its own
             + b"\033[4;32;58:2::255:0:0mH\033[0m  "     # 21 not the text's
             + b"\033[4;58;5;1m \033[59m \033[0m "       # 24, 25: 59 ends the color
             + b"\033[4:3;58;5;1m \033[4m \033[0m ")     # 27, 28: 4 is a line again, in the color
    g = Grid(settle(), 80, 24)
    line = g.full_rows(0, 0, FG)
    t = len(line)
    check(t >= 1, "a line to measure by", str(line))

    def inked(col, color=FG):
        """{(x from the grid's edge, y in the cell)} of the cell's pixels in a color."""
        x0, y0, x1, y1 = g.box(col, 0)
        return {(x - g.pad, y - y0) for y in range(y0, y1) for x in range(x0, x1) if g.img.px(x, y) == color}

    for col, name in ((3, "SGR 21"), (6, "4:2")):
        rows = g.full_rows(col, 0, FG)
        check(len(rows) == 2 * t and rows[t:] == [y + 2 * t for y in rows[:t]],
              f"{name}: two lines a line apart", str(rows))
    for col in (9, 10):
        px = inked(col)
        ys = sorted({y for _, y in px})
        check(not g.full_rows(col, 0, FG) and len(ys) == 3 * t, "curly: three lines high, none of them full", str(ys))
        top = ys[0] if ys else 0
        check(all((y - top) // t == (0, 1, 2, 1)[x // t % 4] for x, y in px) and len(px) == g.cw * t,
              "curly: down two steps and up again, from the grid's edge")
    for col, name, on in ((12, "dotted", lambda x: x // t % 2 == 0), (13, "dotted", lambda x: x // t % 2 == 0),
                          (15, "dashed", lambda x: x // t % 8 < 4), (16, "dashed", lambda x: x // t % 8 < 4)):
        px = inked(col)
        x0 = col * g.cw
        check({y for _, y in px} == set(line) and {x for x, _ in px} == {x for x in range(x0, x0 + g.cw) if on(x)},
              f"{name}: its pieces, from the grid's edge")
    check(len(g.full_rows(18, 0, COLORS16[1])) == t and not g.full_rows(18, 0, FG), "the underline in a color of its own")
    check(len(g.full_rows(21, 0, 0xff0000)) == t and COLORS16[2] in g.colors(21, 0), "and not in the text's")
    check(len(g.full_rows(24, 0, COLORS16[1])) == t and len(g.full_rows(25, 0, FG)) == t, "59 ends the color")
    check(not g.full_rows(27, 0, COLORS16[1]) and len(inked(27, COLORS16[1])) == g.cw * t, "curly in a color")
    check(len(g.full_rows(28, 0, COLORS16[1])) == t, "4 is a line again, the color stays")


def test_missing_character(win):
    """A character no font has is a box in its cell, where it was blank; a space
    stays blank, and the text after both keeps its place."""
    win.feed(RESET + "\U0010fffd\u2003x".encode())
    g = Grid(settle(), 80, 24)
    x0, y0, x1, y1 = g.box(0, 0)
    check(g.ink(0, 0), "a character no font has shows")
    check(g.img.px((x0 + x1) // 2, (y0 + y1) // 2) == BG, "as a box, its middle empty")
    check(not g.ink(1, 0) and g.ink(2, 0), "a space after it is blank, the x after that where it belongs")


def test_box(win):
    """Box drawing and blocks fill their cells, so lines join from row to row and
    cell to cell; box.c draws them, not the font, which left gaps."""
    win.feed(RESET + "┌──┐ █ ═╦═ \033(0opqrs\033(B\r\n│  │ █  ║\r\n└──┘ ▀ ━╋━".encode())
    img = settle()
    g = Grid(img, 80, 24)
    vert = g.full_cols(0, 1, FG)
    check(len(vert) == 1, "│ is a line down its whole cell", str(vert))
    check(vert and vert == g.full_cols(3, 1, FG), "both sides of the frame alike")
    horiz = g.full_rows(1, 0, FG)
    check(len(horiz) == 1 and horiz == g.full_rows(2, 2, FG), "─ is a line across its whole cell",
          f"{horiz} {g.full_rows(2, 2, FG)}")
    # the corner's arms where the lines are: no step where they meet
    x0, y0, x1, y1 = g.box(0, 0)
    corner = [y - y0 for y in range(y0, y1) if img.px(x1 - 1, y) == FG]
    check(corner == horiz, "┌ meets ─ at its row", f"{corner} {horiz}")
    down = [x - x0 for x in range(x0, x1) if img.px(x, y1 - 1) == FG]
    check(down == vert, "┌ meets │ at its column", f"{down} {vert}")
    check(g.colors(5, 0) == {FG} and g.colors(5, 1) == {FG}, "█ fills its cell")
    check(len(g.full_rows(5, 2, FG)) == g.ch - g.ch // 2, "▀ the upper half", str(g.full_rows(5, 2, FG)))
    check(len(g.full_cols(8, 1, FG)) == 2, "║ two lines down its cell", str(g.full_cols(8, 1, FG)))
    # DEC graphics: the scan lines 1, 3, 5 (─), 7 and 9, the first and last at the edges
    scans = [g.full_rows(c, 0, FG) for c in range(11, 16)]
    check(scans[0] == [0] and scans[4] == [g.ch - 1] and scans[2] == horiz
          and all(len(r) == 1 for r in scans) and scans == sorted(scans),
          "DEC scan lines top to bottom", str(scans))
    heavy = g.full_rows(7, 2, FG)
    check(len(heavy) == 2 * len(horiz), "━ twice as thick as ─", f"{heavy} {horiz}")


def test_cursor(win):
    win.feed(b"\033c\033[3;11H")
    g = Grid(settle(), 80, 24)
    check(g.colors(10, 2) == {CURSOR}, "block cursor fills the cell")
    win.feed(b"\033[4;21H")
    g = Grid(settle(), 80, 24)
    check(g.colors(20, 3) == {CURSOR}, "the cursor moves")
    check(g.colors(10, 2) == {BG}, "and leaves nothing behind")
    win.feed(b"\033[4 q")
    g = Grid(settle(), 80, 24)
    rows = g.full_rows(20, 3, CURSOR)
    check(rows == [g.ch - 2, g.ch - 1], "underline cursor: the last two pixel rows", str(rows))
    win.feed(b"\033[6 q")
    g = Grid(settle(), 80, 24)
    cols = g.full_cols(20, 3, CURSOR)
    check(cols == [0, 1], "bar cursor: the first two pixel columns", str(cols))
    # Another shape set while the cursor is in another row, and the cursor
    # back on its cell in the same write: it is where it was drawn, and looks
    # otherwise (RULES.md DRAW3). vim does so for Esc in the first column.
    win.feed(b"\033[5;1H\033[2 q\033[4;21H")
    g = Grid(settle(), 80, 24)
    check(g.colors(20, 3) == {CURSOR}, "a shape set in another row shows on the cell the cursor comes back to",
          str(g.full_cols(20, 3, CURSOR)))
    win.feed(b"\033[2 q\033[?25l")
    g = Grid(settle(), 80, 24)
    check(g.colors(20, 3) == {BG}, "a hidden cursor does not show")
    win.feed(b"\033[?25h\033[1;1H\xe6\xbc\xa2\033[1;1H")
    g = Grid(settle(), 80, 24)
    check(g.corner(0, 0) == CURSOR and g.corner(1, 0) == CURSOR, "on a wide character it is two cells wide")
    win.feed(b"\033c\033[3;11H")
    settle()
    with Window("sleep", "100", app_id="other", geometry="10x2"):
        g = Grid(settle(), 80, 24)
        x0, y0, x1, y1 = g.box(10, 2)
        px = g.img.px
        outline = (px(x0, y0) == CURSOR and px(x1 - 1, y1 - 1) == CURSOR and
                   px(x0, y1 - 1) == CURSOR and px(x1 - 1, y0) == CURSOR)
        check(outline and px((x0 + x1) // 2, (y0 + y1) // 2) == BG, "without focus an outline")
    g = Grid(settle(), 80, 24)
    check(g.colors(10, 2) == {CURSOR}, "with focus back a block again")
    # On a reverse cell the cursor color is the cell's: there the cell's text
    # color, the background, which the block or bar shows in.
    # a second reverse cell without the cursor: the picture is the new one
    win.feed(b"\033c\033[7m  \033[m\033[1;1H")
    g = Grid(settle(), 80, 24)
    check(g.colors(1, 0) == {FG} and g.colors(0, 0) == {BG}, "on a reverse cell the block is the text color",
          f"{g.colors(0, 0)}, beside it {g.colors(1, 0)}")
    win.feed(b"\033[6 q")
    g = Grid(settle(), 80, 24)
    cols = g.full_cols(0, 0, BG)
    check(cols == [0, 1], "on a reverse cell the bar too", str(cols))
    win.feed(b"\033[4 q")
    g = Grid(settle(), 80, 24)
    rows = g.full_rows(0, 0, BG)
    check(rows == [g.ch - 2, g.ch - 1], "on a reverse cell the underline too", str(rows))
    win.feed(b"\033[2 q")
    settle()
    with Window("sleep", "100", app_id="other", geometry="10x2"):
        g = Grid(settle(), 80, 24)
        x0, y0, x1, y1 = g.box(0, 0)
        px = g.img.px
        outline = (px(x0, y0) == BG and px(x1 - 1, y1 - 1) == BG and
                   px((x0 + x1) // 2, (y0 + y1) // 2) == FG)
        check(outline, "on a reverse cell the outline too")
    settle()
    # Text under the block keeps the minimum contrast: grey on the light cursor
    # would be 2.5, it is drawn in the background color instead.
    grey = 0x8a8a8a
    win.feed(b"\033[2 q\033c\033[38;2;0;0;0;48;2;138;138;138mX\033[m\033[1;1H")
    g = Grid(settle(), 80, 24)
    got = g.colors(0, 0)
    check(CURSOR in got and BG in got and grey not in got,
          "text under the block cursor in a color that stands out", str(sorted(got)[:6]))


def test_selection(win, mouse):
    win.feed(RESET + b"zeile eins\r\nzeile zwei\r\n")
    before = settle()
    g = Grid(before, 80, 24)
    x, y, _, _ = rect()

    def at(col, row):
        x0, y0, x1, y1 = g.box(col, row)
        mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)

    time.sleep(0.5)
    at(2, 0)
    mouse.send("down", "left")
    at(7, 1)
    mouse.send("up", "left")
    sel = Grid(settle(), 80, 24)
    check(sel.corner(2, 0) == SEL_BG and sel.corner(40, 0) == SEL_BG, "selection: the first row to its end")
    check(sel.corner(7, 1) == SEL_BG and sel.corner(0, 1) == SEL_BG, "selection: the last row from its start")
    check(sel.corner(1, 0) == BG and sel.corner(8, 1) == BG, "selection: nothing outside")
    check(sel.colors(2, 0) != {SEL_BG}, "selection: the text stays readable")
    time.sleep(0.5)
    at(40, 10)
    mouse.send("click", "left")
    check(settle() == before, "selection: a click takes it back, pixel for pixel")


def test_selection_overwritten(win, mouse):
    """SEL18: output into another line leaves the selection, into one of its lines
    it ends it, also beside the columns selected; the primary selection keeps
    what was selected, Ctrl+Shift+C copies nothing after. A drag goes on while
    output comes; the text is taken when it is let go."""
    win.feed(RESET + b"zeile eins\r\nzeile zwei\r\n")
    g = Grid(settle(), 80, 24)
    x, y, _, _ = rect()

    def at(col, row):
        x0, y0, x1, y1 = g.box(col, row)
        mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)

    def paste(primary):
        got, end = None, time.time() + 3
        while time.time() < end:
            got = subprocess.run(["wl-paste", "-n"] + (["-p"] if primary else []),
                                 capture_output=True, text=True, timeout=5).stdout
            if got:
                return got
            time.sleep(0.1)
        return got

    time.sleep(0.5)
    at(2, 0)
    mouse.send("down", "left")
    at(7, 0)
    mouse.send("up", "left")
    check(Grid(settle(), 80, 24).corner(4, 0) == SEL_BG, "overwritten: (selected)")
    win.feed(b"\033[2;1HX")
    g = Grid(settle(), 80, 24)
    check(g.ink(0, 1) and g.corner(4, 0) == SEL_BG, "output into another line: the selection stays")
    subprocess.run(["wl-copy", "vorher"], check=True)
    win.feed(b"\033[1;21HY")
    g2 = Grid(settle(), 80, 24)
    check(all(g2.corner(c, 0) != SEL_BG for c in range(80)),
          "output into its line beside it: the selection ends")
    check(paste(True) == "ile ei", "and the primary selection keeps what was selected", paste(True))
    combo("c", "ctrl", "shift")
    # Ctrl+Shift+A after it, which sets the primary: then mwt has had the C
    combo("a", "ctrl", "shift")
    mwtlib.until(lambda: paste(True) != "ile ei")
    check(paste(True) != "ile ei" and paste(False) == "vorher", "and Ctrl+Shift+C copies nothing",
          f"{paste(False)!r}, primary {paste(True)[:20]!r}")

    # a drag goes on while output changes its line
    win.feed(RESET + b"zeile eins\r\n")
    settle()
    at(0, 0)
    mouse.send("down", "left")
    at(4, 0)
    settle()
    win.feed(b"\033[1;1HZEILE")
    settle()
    at(5, 0)
    mouse.send("up", "left")
    check(Grid(settle(), 80, 24).corner(2, 0) == SEL_BG, "a drag over output: selected when let go")
    check(paste(True) == "ZEILE ", "and its text is the one shown then", paste(True))
    at(40, 10)
    mouse.send("click", "left")
    settle()


def test_selection_held_over_a_wrap(win, mouse):
    """SEL22: a line of two rows clicked three times and held: output that ends it
    in the first row takes the second, where nothing was written, out of the
    selection and draws it so."""
    win.feed(RESET + b"x" * 80 + b"y" * 40)
    x0, y0, x1, y1 = Grid(settle(), 80, 24).box(5, 0)
    x, y, _, _ = rect()
    # the pointer is over the cell clicked: what is drawn is looked at beside it
    mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)
    time.sleep(0.6)
    mouse.send("click", "left")
    mouse.send("click", "left")
    mouse.send("down", "left")
    g = Grid(settle(), 80, 24)
    check(g.corner(30, 0) == SEL_BG and g.corner(30, 1) == SEL_BG, "held over a wrap: both rows selected")
    win.feed(b"\033[1;60H\033[K")
    g = Grid(settle(), 80, 24)
    check(g.corner(30, 0) == SEL_BG and g.corner(30, 1) != SEL_BG and g.ink(30, 1),
          "the line ended in its first row: the second is no longer drawn selected")
    mouse.send("up", "left")


def test_scrollback(win):
    lines = b"".join(b"\033[3%dmzeile %d\033[0m\r\n" % (i % 8, i) for i in range(300))
    win.feed(RESET + lines)
    before = settle()
    combo("Prior", "shift")
    up = settle()
    check(up != before, "Shift+PgUp changes the picture")
    combo("Prior", "shift")
    check(settle() != up, "a second page up changes it again")
    combo("Next", "shift")
    check(settle() == up, "up and down again gives the same picture")
    combo("End", "shift")
    check(settle() == before, "Shift+End gives back the live screen, pixel for pixel")


def test_scrolled_back_output(win, mouse):
    """Scrolled back by a notch, output still shows where it lands: screen row 0
    is in row 3 then. The row marked for redrawing was row 0, history."""
    win.feed(RESET + b"".join(b"zeile %d\r\n" % i for i in range(100)))
    settle()
    x, y, w, h = rect()
    mouse.send("move", x + w // 2, y + h // 2)
    mouse.send("wheel", -1)
    up = settle()
    win.feed(b"\0337\033[1;1H\033[41mXXXXXXXX\033[0m\0338")
    after = settle()
    g = Grid(after, 80, 24)
    check(COLORS16[1] in g.colors(0, 3), "output shows in row 3, scrolled back by 3")
    check(Grid(up, 80, 24).colors(0, 0) == g.colors(0, 0), "and the history above stays")
    combo("End", "shift")
    settle()


def test_scrolled_back_footer(win, mouse):
    """Scrolled back, a line scrolling off a region above a footer (DECSTBM)
    moves the footer a row down. Only the region was redrawn: the footer was
    painted over in row 13 and never drawn in row 14."""
    win.feed(RESET + b"".join(b"zeile %d\r\n" % i for i in range(100))
             + b"\033[11;1H\033[41mFUSS\033[0m\033[1;10r\033[10;1H")
    settle()
    x, y, w, h = rect()
    mouse.send("move", x + w // 2, y + h // 2)
    mouse.send("wheel", -1)
    settle()
    win.feed(b"\n")
    g = Grid(settle(), 80, 24)
    check(COLORS16[1] in g.colors(0, 14), "the footer below a region shows in row 14, scrolled back by 4")
    check(COLORS16[1] not in g.colors(0, 13), "and no longer in row 13")
    win.feed(b"\033[r")
    combo("End", "shift")
    settle()

def damage_since(path, start):
    """Heights of the window's damage_buffer requests logged by WAYLAND_DEBUG
    after offset start; the cursor surface damages INT32_MAX, it is left out."""
    with open(path, errors="replace") as f:
        f.seek(start)
        text = f.read()
    hs = [int(m.group(1)) for m in re.finditer(r"damage_buffer\(-?\d+, -?\d+, -?\d+, (\d+)\)", text)]
    return [h for h in hs if h != 2147483647]


def test_damage(mouse):
    """What a focus change and a selection drag draw anew, as the compositor is
    told: a focus change redrew every row (sway configures at each), a drag the
    whole screen at each cell the pointer crossed."""
    log = os.path.join(mwtlib.DIR, "damage.log")
    with Window(env={"WAYLAND_DEBUG": "client"}, stderr=log) as win:
        win.feed(RESET + b"".join(b"zeile %d mit etwas Text\r\n" % i for i in range(20)))
        img = settle()
        g = Grid(img, 80, 24)
        rows = g.ch
        start = os.path.getsize(log)
        other = Window("sleep", "100", app_id="other", geometry="10x2")
        settle("other")
        other.close()
        settle()
        hs = damage_since(log, start)
        # the cursor is hidden: its row looks the same and is not drawn (test_same_rows)
        check(max(hs, default=0) <= 2 * rows, "a focus change draws at most the cursor row anew",
              f"heights {hs}")
        x, y, _, _ = rect()

        def at(col, row):
            x0, y0, x1, y1 = g.box(col, row)
            mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)
            time.sleep(0.1)

        at(2, 2)
        mouse.send("down", "left")
        settle()
        start = os.path.getsize(log)
        for col, row in ((10, 2), (5, 3), (5, 4), (8, 4)):
            at(col, row)
        mouse.send("up", "left")
        settle()
        hs = damage_since(log, start)
        check(hs and max(hs) <= 3 * rows, "a drag draws only the rows it changes anew", f"heights {hs}")
    redraw_ok(log, "the damage test")


UNDER_RED, UNDER_GREEN = 0xff0000, 0x00ff00


def test_same_rows():
    """Output that writes the screen again as it was draws nothing: no row is
    drawn anew and no frame goes out, with colours, italics, a coloured curly
    underline, a wide character and the cursor shown. One row written
    otherwise is drawn alone."""
    log = os.path.join(mwtlib.DIR, "same.log")
    screen = b"".join(b"\033[%d;1H\033[3%d;4%d;3mrow %d \033[4:3;58:5:%dmcurly\033[0m "
                      b"\xe6\xbc\xa2\033[K" % (y, y % 8, (y + 3) % 8, y, 16 + y) for y in range(1, 25))
    screen += b"\033[10;5H\033[?25h"
    with Window(env={"WAYLAND_DEBUG": "client"}, stderr=log) as win:
        win.feed(RESET + screen)
        first = settle()
        g = Grid(first, 80, 24)
        start = os.path.getsize(log)
        for _ in range(5):
            win.feed(screen)
            time.sleep(0.1)
        check(settle() == first, "the screen written again looks the same")
        hs = damage_since(log, start)
        check(not hs, "and nothing of it is drawn anew", f"heights {hs}")
        start = os.path.getsize(log)
        win.feed(b"\033[7;1Handers\033[10;5H")
        settle()
        hs = damage_since(log, start)
        check(hs and max(hs) <= g.ch, "one row written otherwise is drawn alone", f"heights {hs}")
        # the cursor along its row: the row looks otherwise, its cells do not
        win.feed(b"\033[10;20H")
        moved = Grid(mwtlib.until(lambda: (lambda i: i if CURSOR in Grid(i, 80, 24).colors(19, 9)
                                                    else None)(mwtlib.shot())) or settle(), 80, 24)
        check(CURSOR in moved.colors(19, 9) and CURSOR not in moved.colors(4, 9),
              "the cursor moved along its row is drawn where it is")

        # The same number for another colour of underline (VT40): two colours
        # no cell holds, then red, the cell's, the third. 65532 more fill the
        # table; green, the next, makes room: red is the first now, the last
        # of those the cursor's template holds the second, and green takes
        # the third.
        win.feed(b"\033c\033[?25l\033[58:2::0:0:1m\033[58:2::0:0:2m"
                 b"\033[4;58:2::255:0:0mX\033[0m")
        red = settle()
        check(UNDER_RED in Grid(red, 80, 24).colors(0, 0), "a red underline")
        flood = b"".join(b"\033[58:2::1:%d:%dm" % (i >> 8, i & 255) for i in range(65532))
        win.feed(flood + b"\033[1;1H\033[4;58:2::0:255:0mX\033[0m")
        c = Grid(mwtlib.until(lambda: (lambda i: i if i != red else None)(mwtlib.shot()), 5.0)
                 or red, 80, 24).colors(0, 0)
        check(UNDER_GREEN in c and UNDER_RED not in c,
              "the same number for another colour draws the row anew",
              " ".join(map(hex6, sorted(c))))
    redraw_ok(log, "the same rows")


def noise(seed):
    """Output that moves things about, in pieces, without leaving a sequence open."""
    r = random.Random(seed)
    text = ["abc", "Hallo Welt", "\xe6\xbc\xa2\xe5\xad\x97".encode("latin1").decode(), "x" * 90, "äöü€"]

    def piece():
        k = r.randrange(26)
        y, x = r.randrange(1, 25), r.randrange(1, 81)
        n = r.randrange(1, 6)
        if k < 6:
            return r.choice(text).encode()
        return {
            6: b"\033[%d;%dH" % (y, x), 7: b"\033[%d;%dH" % (y, x), 8: b"\r\n", 9: b"\r\n",
            10: b"\033[%dm" % r.choice([0, 1, 2, 4, 7, 9, 31, 42, 95, 106]),
            11: b"\033[38;5;%dm" % r.randrange(256), 12: b"\033[48;2;%d;%d;%dm" % (r.randrange(256), 40, 90),
            13: b"\033[K", 14: b"\033[1K", 15: b"\033[%d@" % n, 16: b"\033[%dP" % n, 17: b"\033[%dX" % n,
            18: b"\033[%dL" % n, 19: b"\033[%dM" % n, 20: b"\033[%dS" % n, 21: b"\033[%dT" % n,
            22: b"\033[%d;%dr" % (min(y, 12), max(y, 13)), 23: b"\033[r",
            24: r.choice([b"\033[?1049h", b"\033[?1049l"]), 25: r.choice([b"\033[?25l", b"\033[?25h"]),
        }[k]

    return [piece() for _ in range(400)]


def scroll_noise(seed):
    """Output that scrolls: lines at the bottom of the screen and of a region, the
    cursor shown or not, colors, so that most frames move rows up."""
    r = random.Random(seed)

    def piece():
        k = r.randrange(12)
        if k < 5:
            return b"\033[3%dmzeile %d %s\033[0m\r\n" % (r.randrange(8), r.randrange(1000),
                                                         b"x" * r.randrange(70))
        return {
            5: b"\r\n", 6: b"\033[%dS" % r.randrange(1, 4), 7: b"\033[5;18r\033[18;1H",
            8: b"\033[r\033[24;1H", 9: r.choice([b"\033[?25l", b"\033[?25h"]),
            10: b"\033[%d;%dH" % (r.randrange(1, 25), r.randrange(1, 81)), 11: b"\033D\033E",
        }[k]

    return [piece() for _ in range(300)]


def region_noise(seed, top=1):
    """Output as emacs and vim scroll it: a region above two status lines, from row
    top with a header above it, lines at its bottom, DL and RI in it, the status
    lines and the header written again, the cursor shown, so that most frames
    move the whole picture and draw the rows outside the region anew."""
    r = random.Random(seed)
    status = lambda: b"\0337\033[23;1H\033[44mstatus %d\033[K\033[24;1H\033[42mecho %d\033[K\033[0m\0338" % (
        r.randrange(1000), r.randrange(1000))
    header = lambda: b"".join(b"\0337\033[%d;1H\033[45mhead %d\033[K\033[0m\0338" % (y, r.randrange(1000))
                              for y in range(1, top))

    def piece():
        k = r.randrange(11 if top > 1 else 10)  # seeds 8 and 9 as before
        if k < 5:
            return b"\033[22;1H\n\033[3%dmzeile %d %s\033[0m" % (r.randrange(8), r.randrange(1000),
                                                             b"x" * r.randrange(70))
        return {
            5: status(), 6: b"\033[%d;1H\033[M" % r.randrange(top, 23), 7: b"\033[%d;1H\033M" % top,
            8: r.choice([b"\033[?25l", b"\033[?25h"]), 9: b"\033[%d;%dH" % (r.randrange(1, 23), r.randrange(1, 81)),
            10: header(),
        }[k]

    return [b"\033[%d;22r" % top + status() + header()] + [piece() for _ in range(300)]


# Only a build with -DMWT_CHECK_REDRAW compares each frame with a full redraw
# (make evil, make gles); make pixel's does not, and says so.
REDRAW_BUILD = b"redraw check failed" in open(mwtlib.MWT, "rb").read()


def redraw_ok(path, what):
    """What a window whose stderr went to path reported, as finish() reads the log
    of the others: MWT_CHECK_REDRAW, ASan and UBSan."""
    with open(path, errors="replace") as f:
        log = f.read()
    m = re.search(r"AddressSanitizer|runtime error|redraw check failed", log)
    said = "each frame as a full redraw" if REDRAW_BUILD else "no sanitizer report, frames not compared"
    check(not m, f"{what}: {said}", log[m.start():m.start() + 300] if m else "")


def diff_cells(a, b):
    g = Grid(a, 80, 24)
    cells = set()
    for y in range(a.h):
        ra, rb = a.data[y * a.w * 3:(y + 1) * a.w * 3], b.data[y * a.w * 3:(y + 1) * a.w * 3]
        if ra != rb:
            for x in range(a.w):
                if ra[x * 3:x * 3 + 3] != rb[x * 3:x * 3 + 3]:
                    cells.add(((y - g.pad) // g.ch, (x - g.pad) // g.cw))
    return sorted(cells)


def test_partial_redraw():
    """Piece by piece, so that each frame draws only some rows on top of the last,
    against all at once in a new window. They must not differ by a pixel."""
    for seed in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10):
        pieces = (noise(seed) if seed <= 4 else scroll_noise(seed) if seed <= 7 else
                  region_noise(seed) if seed <= 9 else region_noise(seed, top=2))
        with Window() as win:
            win.feed(b"\033c")
            for i, p in enumerate(pieces):
                win.feed(p)
                if i % 3 == 0:
                    time.sleep(0.02)
            slow = settle()
        with Window() as win:
            win.feed(b"\033c" + b"".join(pieces))
            fast = settle()
        same = slow == fast
        detail = "" if same else f"cells (row, column) {diff_cells(slow, fast)[:12]}"
        check(same, f"partial redraws, seed {seed}: the same as one full draw", detail)


def test_selection_scrolls(mouse):
    """A selection goes with its text where rows move, in place (the alternate
    screen, a region below the first row, DL: SEL19) as into the history
    (SEL16); where its row is the one that scrolls out it ends, and no
    highlight is left where the pixels moved."""
    cases = (
        (b"\033[?1049h", b"\033[24;1H\n", -1, "the alternate screen, a line feed at the bottom"),
        (b"", b"\033[5;20r\033[20;1H\n", -1, "a region from row 5, a line feed at its bottom"),
        (b"", b"\033[5;1H\033[M", -1, "DL in row 5"),
        (b"", b"\033[11;20r\033[20;1H\n", None, "a region from its row, which scrolls out"),
        (b"", b"\033[24;1H\n", -1, "the screen into the history"),
    )
    for setup, scroll, moved, name in cases:
        with Window() as win:
            win.feed(b"\033c\033[?25l" + setup +
                     b"".join(b"\033[%d;1Hzeile %d abcdefghijkl" % (r + 1, r) for r in range(24)))
            g = Grid(settle(), 80, 24)
            x, y, _, _ = rect()

            def at(col, row):
                x0, y0, x1, y1 = g.box(col, row)
                mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)
                time.sleep(0.1)

            at(2, 10)
            mouse.send("down", "left")
            at(12, 10)
            mouse.send("up", "left")
            before = [r for r in range(24) if Grid(settle(), 80, 24).corner(5, r) == SEL_BG]
            win.feed(scroll)
            after = [r for r in range(24) if Grid(settle(), 80, 24).corner(5, r) == SEL_BG]
            check(before == [10] and after == ([] if moved is None else [10 + moved]),
                  f"a selection while rows move, {name}", f"rows {before}, then {after}")
            at(40, 20)
            mouse.send("click", "left")
            settle()


def test_selection_below_region(mouse):
    """A region from the first row of the main screen pushes its rows into the
    history, and the lines count on with them; the rows below it do not move. A
    selection there stays on its text, in the picture and in what is copied, as a
    selection in the region goes up with its text."""
    for n, name in ((1, "a line feed"), (3, "SU 3")):
        with Window() as win:
            win.feed(b"\033c\033[?25l" +
                     b"".join(b"\033[%d;1Hzeile %d abcdefghijkl" % (r + 1, r) for r in range(24)) +
                     b"\033[1;18r")
            g = Grid(settle(), 80, 24)
            x, y, _, _ = rect()

            def at(col, row):
                x0, y0, x1, y1 = g.box(col, row)
                mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)
                time.sleep(0.1)

            at(2, 20)
            mouse.send("down", "left")
            at(12, 20)
            mouse.send("up", "left")
            img = settle()
            before = [r for r in range(24) if Grid(img, 80, 24).corner(5, r) == SEL_BG]
            win.feed(b"\033[18;1H\n" if n == 1 else b"\033[3S")
            # the region drawn moved before the picture is read: its rows change
            end = time.time() + 5
            while mwtlib.shot() == img and time.time() < end:
                time.sleep(0.05)
            after = [r for r in range(24) if Grid(settle(), 80, 24).corner(5, r) == SEL_BG]
            combo("c", "ctrl", "shift")
            # polled: under ASan the copy may come after the paste asks
            got, end = "", time.time() + 3
            while got != "ile 20 abcd" and time.time() < end:
                got = subprocess.run(["wl-paste", "-n"], capture_output=True, text=True,
                                     timeout=5).stdout
                if got != "ile 20 abcd":
                    time.sleep(0.1)
            check(before == [20] and after == [20] and got == "ile 20 abcd",
                  f"a selection below a region from the first row, {name}",
                  f"rows {before}, then {after}, copied {got!r}")
            at(40, 22)
            mouse.send("click", "left")
            settle()


def test_selection_across_region(mouse):
    """SEL19: a selection from the region down below it. The region's lines go
    into the history and the rows below count on: new lines come in between
    its own, and it ends, in the picture as in what Ctrl+Shift+C copies."""
    with Window() as win:
        win.feed(b"\033c\033[?25l" +
                 b"".join(b"\033[%d;1Hzeile %d abcdefghijkl" % (r + 1, r) for r in range(24)) +
                 b"\033[1;18r")
        g = Grid(settle(), 80, 24)
        x, y, _, _ = rect()

        def at(col, row):
            x0, y0, x1, y1 = g.box(col, row)
            mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)
            time.sleep(0.1)

        subprocess.run(["wl-copy", "vorher"], check=True)
        at(2, 15)
        mouse.send("down", "left")
        at(12, 20)
        mouse.send("up", "left")
        img = settle()
        before = [r for r in range(24) if Grid(img, 80, 24).corner(5, r) == SEL_BG]
        win.feed(b"\033[18;1H\n")
        end = time.time() + 5
        while mwtlib.shot() == img and time.time() < end:
            time.sleep(0.05)
        after = [r for r in range(24) if Grid(settle(), 80, 24).corner(5, r) == SEL_BG]
        # Ctrl+Shift+C, then Ctrl+Shift+A, whose primary selection shows that
        # mwt took the copy before it; the clipboard is as the copy left it
        subprocess.run(["wl-copy", "-p", "vorher"], check=True)
        combo("c", "ctrl", "shift")
        combo("a", "ctrl", "shift")
        prim, end = "", time.time() + 3
        while not prim.startswith("zeile 0 ") and time.time() < end:
            prim = subprocess.run(["wl-paste", "-p", "-n"], capture_output=True, text=True, timeout=5).stdout
            time.sleep(0.05)
        got = subprocess.run(["wl-paste", "-n"], capture_output=True, text=True, timeout=5).stdout
        check(before == list(range(15, 21)) and after == [] and prim.startswith("zeile 0 ") and got == "vorher",
              "a selection across a region's last row ends when the region scrolls into the history",
              f"rows {before}, then {after}, copied {got[:30]!r}")
        at(40, 22)
        mouse.send("click", "left")
        settle()


def pool_requests(path):
    """From a WAYLAND_DEBUG log: the offset, width and height of each XRGB wl_buffer
    made, how many of them are not destroyed, and how many of the pools they are
    from. The cursor theme's pool has ARGB ones."""
    with open(path, errors="replace") as f:
        text = f.read()
    made, pools, bufs = [], set(), set()
    for m in re.finditer(r"wl_shm_pool[@#](\d+)\.create_buffer\(new id wl_buffer[@#](\d+), "
                         r"(\d+), (\d+), (\d+), \d+, 1\)|(wl_\w+[@#]\d+)\.destroy\(\)", text):
        if m.group(6):
            pools.discard(m.group(6).replace("#", "@"))
            bufs.discard(m.group(6).replace("#", "@"))
        else:
            pools.add("wl_shm_pool@" + m.group(1))
            bufs.add("wl_buffer@" + m.group(2))
            made.append(tuple(map(int, m.group(3, 4, 5))))
    return made, len(bufs), len(pools)


def test_scroll_pool():
    """A line at the bottom moves the picture on in its pool, in a wl_buffer at an
    offset, and copies nothing but at the pool's end, where it starts at 0 again.
    The rows are colored to their edges: what was grid shows in the padding if
    that is not filled. Then a new size: the old pools and their memory go. And
    tiled, with a margin below the grid one pixel row short of a text row: the
    row the copy at the pool's end moves last is the first of the margin."""
    log = os.path.join(mwtlib.DIR, "pool.log")
    head = RESET + b"\033[41m\033[2J\033[24;1H"
    lines = [b"\033[4%dm\033[3%dmzeile %d\r\n" % (i % 7 + 1, i % 5, i) for i in range(60)]

    def scrolled(win):
        win.feed(head)
        for line in lines:
            win.feed(line)
            time.sleep(0.03)
        return settle()

    def same(slow, fast, what):
        check(slow == fast, what, "" if slow == fast else f"cells (row, column) {diff_cells(slow, fast)[:12]}")

    with Window(env={"WAYLAND_DEBUG": "client"}, stderr=log) as win:
        slow = scrolled(win)
        made, bufs, _ = pool_requests(log)
        offs = [o for o, w, h in made if (w, h) == (slow.w, slow.h)]
        check(max(offs, default=0) > 0 and all(o % (slow.w * 4) == 0 for o in offs),
              "a scroll starts the picture further on in its pool", f"offsets {offs[:8]}")
        check(offs and 0 in offs[offs.index(max(offs)):],
              "and at the pool's end at its start again", f"offsets {offs[-8:]}")
        # pixman holds the buffer shown, so mwt draws in two; gles2, which
        # draws with GL, lets go of it at once, and one is enough
        nbuf = 1 if os.environ.get("WLR_RENDERER") == "gles2" else 2
        check(bufs == nbuf, "the wl_buffers it left are destroyed", f"{bufs} of {len(made)} live")
        mwtlib.resize("mwt", 600, 300)
        settle()
        win.feed(b"x")
        settle()
        pools = pool_requests(log)[2]
        with open(f"/proc/{win.proc.pid}/maps") as f:
            maps = f.read().count("memfd:mwt")
        check(pools == nbuf and maps == nbuf, "a new size leaves a pool for each buffer, the old ones freed",
              f"{pools} pools, {maps} mapped")
    with Window() as win:
        win.feed(head + b"".join(lines))
        same(slow, settle(), "scrolled line by line: the same as all at once")
    tall = 2 * mwtlib.PAD + 25 * Grid(slow, 80, 24).ch - 1
    mwtlib.output_size(1000, tall)
    try:
        with Window() as win:
            mwtlib.tile()
            check(mwtlib.until(lambda: rect()[3] == tall), "tiled, the window is the output's height",
                  f"{rect()} for {tall}")
            settle()
            slow = scrolled(win)
        with Window() as win:
            mwtlib.tile()
            mwtlib.until(lambda: rect()[3] == tall)
            settle()
            win.feed(head + b"".join(lines))
            same(slow, settle(), "and with a margin below the grid")
    finally:
        mwtlib.output_size(1000, 700)
        time.sleep(0.3)
    redraw_ok(log, "scrolled in the pool")


def test_region_pool():
    """A region above two status lines, as emacs scrolls: the picture moves on in
    its pool too, and the status lines are where they were."""
    log = os.path.join(mwtlib.DIR, "region.log")
    head = RESET + b"\033[23;1H\033[44mSTATUS\033[K\033[24;1H\033[42mECHO\033[K\033[0m\033[1;22r\033[22;1H"
    lines = [b"\033[3%dmzeile %d\r\n" % (i % 7 + 1, i) for i in range(40)]
    with Window(env={"WAYLAND_DEBUG": "client"}, stderr=log) as win:
        win.feed(head)
        for line in lines:
            win.feed(line)
            time.sleep(0.03)
        slow = settle()
        made, _, _ = pool_requests(log)
        offs = [o for o, w, h in made if (w, h) == (slow.w, slow.h)]
        check(max(offs, default=0) > 0, "a region above status lines moves the picture in its pool",
              f"offsets {offs[:8]}")
        g = Grid(slow, 80, 24)
        check(g.corner(0, 22) == COLORS16[4] and g.corner(0, 23) == COLORS16[2],
              "and the status lines stay where they are", f"{hex6(g.corner(0, 22))} {hex6(g.corner(0, 23))}")
    with Window() as win:
        win.feed(head + b"".join(lines))
        fast = settle()
    check(slow == fast, "a region scrolled line by line: the same as all at once",
          "" if slow == fast else f"cells (row, column) {diff_cells(slow, fast)[:12]}")
    redraw_ok(log, "a region in the pool")


def test_flood_moves_nothing():
    """More than a screen of lines in one frame, with a few left over that the VT
    core counts as a move: every row is drawn anew, so the picture stays where
    it is in its pool. One row not drawn anew, the first, and it moves."""
    log = os.path.join(mwtlib.DIR, "flood.log")
    flood = RESET + b"\033[24;1H" + b"".join(b"z%d\r\n" % i for i in range(247))
    most = b"\r\n" + b"".join(b"\033[%d;1H\033[4%dmrow %d\033[K" % (y, y % 7 + 1, y) for y in range(2, 25))
    with Window(env={"WAYLAND_DEBUG": "client"}, stderr=log) as win:
        win.feed(flood)
        # the flood's frame, with z246 above the cursor, before the log is read
        check(Grid(settle(), 80, 24).ink(0, 22), "a flood is drawn")
        offs = [o for o, w, h in pool_requests(log)[0]]
        check(not any(offs), "a flood moves no picture in its pool", f"offsets {offs}")
        win.feed(most)
        moved = settle()
        offs = [o for o, w, h in pool_requests(log)[0]]
        check(any(offs), "all rows but the first drawn anew: it moves", f"offsets {offs}")
    with Window() as win:
        win.feed(flood + most)
        fresh = settle()
    check(moved == fresh, "and shows the row that was below it",
          "" if moved == fresh else f"cells (row, column) {diff_cells(moved, fresh)[:12]}")
    redraw_ok(log, "a flood")


def test_glyph_table():
    """A glyph inside its cell is drawn from a table of what each alpha makes of the
    cell's two colors; under MWT_CHECK_REDRAW each frame is compared with one mixed
    pixel by pixel. The first glyph black on black: the table is not what the memory
    began as. What must not take the table, on backgrounds that change from cell
    to cell: glyphs that leave their cell, italics to the left and right, a glyph
    one before it leans into (Th), at the top (U+01D7), at the bottom (U+23A7,
    in a frame of its own: the row below is not drawn after it), and in a tiled
    window narrower than a cell."""
    red = COLORS16[1]
    with Window() as win:
        win.feed(RESET + b"\033[38;2;0;0;0;48;2;0;0;0mX")
        settle()
    lean = "FTVWY#&3@AKMXZwfj\u0133\u0141\u010f\u203f"
    text = "".join("\033[%sm" % style + "".join("\033[4%dm%s" % (i % 6 + 1, c) for i, c in enumerate(lean))
                   + "\033[49mThFkWhYbVlTi\033[0m\r\n" for style in ("0", "1", "3", "1;3"))
    with Window() as win:
        win.feed(RESET + (text + "\033[41m\033[K\r\n\033[0m \u01d7\r\n\r\n\033[41m\033[K\033[0m").encode())
        settle()
        win.feed("\033[7;2H\u23a7".encode())
        g = Grid(settle(), 80, 24)
        # each reaches the edge of its cell, or there were nothing to keep out
        x0, y0, x1, y1 = g.box(1, 5)
        check(any(g.img.px(x, y0) != BG for x in range(x0, x1)), "U+01D7 reaches the top of its cell")
        x0, y0, x1, y1 = g.box(1, 6)
        check(any(g.img.px(x, y1 - 1) != BG for x in range(x0, x1)), "U+23A7 reaches the bottom of its cell")
        check(g.ch - 1 in g.full_rows(1, 4, red), "a glyph higher than its cell stays out of the row above",
              f"rows of the cell above in its color: {g.full_rows(1, 4, red)}")
        check(0 in g.full_rows(1, 7, red), "one lower than its cell out of the row below",
              f"rows of the cell below in its color: {g.full_rows(1, 7, red)}")
    # narrower than a cell and its padding; sway 1.12 tiles no window narrower
    # than 10 pixels, and gives one in an output of 7 no size at all.
    narrow = 10
    check(narrow < mwtlib.PAD + g.cw, "the narrow window has no room for its first cell",
          f"{narrow} for a cell of {g.cw} behind padding {mwtlib.PAD}")
    mwtlib.output_size(narrow, 400)
    try:
        with Window() as win:
            mwtlib.tile()
            settle()
            check(rect()[2] == narrow, "and it is that narrow", f"{rect()[2]} wide")
            win.feed(RESET + b"W\r\nM\r\n#")
            settle()
    finally:
        mwtlib.output_size(1000, 700)
        time.sleep(0.3)


def cursor_box(img):
    """The pixels in the cursor's color: left, top, right, bottom, or None."""
    xs, ys = [], []
    for y in range(img.h):
        for x in range(img.w):
            if img.px(x, y) == CURSOR:
                xs.append(x)
                ys.append(y)
    return (min(xs), min(ys), max(xs) + 1, max(ys) + 1) if xs else None


def test_cursor_tiny():
    """At the smallest sizes the bar cursor is wider than its cell: it stays in
    it, as the glyph of the next cell, from the table, would draw over what
    leaned into it. DejaVu at 1 pt has cells of 1x3, the bar two pixels wide.
    The window is larger than its -g there, so the cell is measured: a block
    cursor fills it."""
    with Window(font="DejaVu Sans Mono:size=1", geometry="20x5") as win:
        win.feed(b"\033c\033[2 q\033[1;1Hlll\033[2;2Hll\033[2;1H")
        cell = cursor_box(settle())
        check(cell and cell[2] - cell[0] < 2, "tiny bar cursor: the cell is narrower than the bar",
              f"cell {cell}")
        # the block moves away first: clipped, the bar is the block, and only
        # its place shows the frame was drawn
        win.feed(b"\033[1;1H")
        away = cursor_box(settle())
        win.feed(b"\033[6 q\033[2;1H")
        box = cursor_box(settle())
        inside = box and cell and box[0] >= cell[0] and box[1] >= cell[1] and \
            box[2] <= cell[2] and box[3] <= cell[3]
        check(away != cell and inside, "tiny bar cursor: inside its cell", f"cursor {box}, cell {cell}")


def test_selection_ends_while_scrolling(mouse):
    """A selection that ends between two frames while rows move without going into
    the history (the alternate screen): it marks its line where it is now, and
    its pixels moved up out of it with the block. The frame draws the block anew
    then. Lines come every few milliseconds around the click, so that a frame is
    always pending and the click and a scroll meet in one; whether they do is
    timing, and the case went unseen in three runs without draw_shift's
    drawn_marked. tests/redraw.py meets it at once and has the mutant."""
    import threading
    log = os.path.join(mwtlib.DIR, "selend.log")
    stale = selected = 0
    with Window(stderr=log) as win:
        win.feed(b"\033c\033[?1049h" + b"".join(b"\033[%d;1Hzeile %d abcdefghijkl" % (y + 1, y)
                                                for y in range(24)))
        g = Grid(settle(), 80, 24)
        x, y, _, _ = rect()

        def at(col, row):
            x0, y0, x1, y1 = g.box(col, row)
            mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)

        for i in range(10):
            win.feed(b"\033[H\033[2J" + b"".join(b"\033[%d;1Hzeile %d abcdefghijkl" % (r + 1, r)
                                                 for r in range(24)))
            settle()
            at(2, 21)
            time.sleep(0.1)
            mouse.send("down", "left")
            at(12, 21)
            mouse.send("up", "left")
            selected += Grid(settle(), 80, 24).corner(5, 21) == SEL_BG
            at(40, 2)
            time.sleep(0.1)
            stop = threading.Event()

            def lines():
                k = 0
                while not stop.is_set() and k < 10:  # a stale highlight stays on the screen
                    win.feed(b"\033[24;1H\nneu %d" % k)
                    k += 1
                    time.sleep(0.003)

            th = threading.Thread(target=lines)
            th.start()
            time.sleep(0.012)
            mouse.send("click", "left")
            th.join()
            img = settle()
            stale += any(Grid(img, 80, 24).corner(5, r) == SEL_BG for r in range(24))
    check(selected == 10, "a selection ended while rows move: each was made", f"{selected} of 10")
    check(stale == 0, "and leaves no highlight", f"{stale} of 10 left one")
    redraw_ok(log, "a selection ended while rows move")


def test_tiled():
    """Tiled, the window takes the tile's size, not one of whole cells: sway's
    rect is its tile, and what mwt draws is in its buffers (xdg-shell)."""
    tlog = os.path.join(mwtlib.DIR, "tiled-wayland.log")
    with Window(geometry="30x8", env={"WAYLAND_DEBUG": "client"}, stderr=tlog) as win:
        floating = len(pool_requests(tlog)[0])
        mwtlib.tile()
        check(mwtlib.until(lambda: rect() == (0, 0, 1000, 700)), "tiled, the window fills the output",
              repr(rect()))
        win.feed(RESET + b"\033[41m\033[2J")
        settle()
        sizes = {(w, h) for _, w, h in pool_requests(tlog)[0][floating:]}
        check(sizes == {(1000, 700)}, "tiled, mwt draws the tile's size", repr(sizes))


def red(img):
    """How many of its pixels are palette color 1."""
    return sum(img.px(x, y) == COLORS16[1] for y in range(img.h) for x in range(img.w))


def test_zoom():
    """A zoom (Ctrl+Shift+PgUp, PgDn, Home) draws the picture anew in the new
    cells: the rows higher or lower, nothing of the old cells beside the new
    ones, whichever way the two sizes divide the window, and the font mwt
    started with gives back the picture there was, where no row was longer
    than the narrowest grid on the way (RESIZE.md R4 cuts it). Also where the
    grid stays and only the cells are other ones."""
    with Window(geometry="30x8") as win:
        def red_rows(img):
            return sum(img.px(img.w // 2, y) == COLORS16[1] for y in range(img.h))
        win.feed(RESET + b"\033[41m" + b" " * 20 + b"\033[0m\r\nsecond row")
        before = settle()
        rows = red_rows(before)
        combo("Prior", "ctrl", "shift")
        check(red_rows(settle()) > rows, "Ctrl+Shift+PgUp makes the rows higher", f"from {rows}")
        combo("Home", "ctrl", "shift")
        check(settle() == before, "Ctrl+Shift+Home gives back the same picture")
        combo("Next", "ctrl", "shift")
        check(0 < red_rows(settle()) < rows, "Ctrl+Shift+PgDn makes them lower", f"from {rows}")
        combo("Home", "ctrl", "shift")
        check(settle() == before, "and Ctrl+Shift+Home again")
        left, same = [], []
        steps = ["Next"] * 3 + ["Home"] + ["Prior"] * 5
        for key in steps:
            win.feed(RESET + b"\033[41m\033[2J")
            was = settle()
            combo(key, "ctrl", "shift")
            if settle() == was:
                same.append(key)
            win.feed(b"\033[0m\033[2J")
            n = red(settle())
            if n:
                left.append(f"{key}: {n}")
        check(not same, "each step draws the red screen in other cells", f"the same after {same}")
        check(not left, "and leaves nothing of the old cells once the screen is erased",
              "red pixels after " + ", ".join(left))
    with Window(geometry="4x2", font=f"monospace:size={ZOOM_MAX}") as win:
        win.feed(RESET + b"\033[41m\033[2J")
        was = settle()
        combo("Next", "ctrl", "shift")
        check(settle() != was, "a zoom that keeps the grid draws the picture in the new cells")
        win.feed(b"\033[0m\033[2J")
        n = red(settle())
        check(not n, "and leaves nothing of the old ones", f"{n} red pixels")


def xcursor(path, sizes):
    """An Xcursor file with one square image per size, hotspot just past a quarter."""
    import struct
    toc = 16 + 12 * len(sizes)
    head, body = struct.pack("<4sIII", b"Xcur", 16, 0x10000, len(sizes)), b""
    for n in sizes:
        head += struct.pack("<III", 0xfffd0002, n, toc + len(body))
        body += struct.pack("<9I", 36, 0xfffd0002, n, 1, n, n, n // 4 + 1, n // 4 + 1, 0)
        body += b"\xff\x00\x00\xff" * (n * n)
    with open(path, "wb") as f:
        f.write(head + body)


def cursor_env(theme, size="24"):
    return {"XCURSOR_PATH": os.path.join(mwtlib.DIR, "icons"), "XCURSOR_THEME": theme,
            "XCURSOR_SIZE": size, "WAYLAND_DEBUG": "client"}


def cursor_theme(name, cursors):
    d = os.path.join(mwtlib.DIR, "icons", name, "cursors")
    os.makedirs(d, exist_ok=True)
    for c in cursors:
        xcursor(os.path.join(d, c), [24, 48, 64, 96])
    return d


def cursor_state(log):
    """From WAYLAND_DEBUG, in order: set_cursor with its hotspot, and each commit
    of the cursor surface (the last one given to set_cursor) with the size of the
    buffer it holds. libwayland before 1.23 (Ubuntu 24.04) logs wl_surface@N,
    later ones wl_surface#N."""
    lines = open(log, errors="replace").read().splitlines()
    cursor = None
    for line in lines:
        if " -> " in line and (m := re.search(r"set_cursor\(\d+, wl_surface[@#](\d+),", line)):
            cursor = m[1]
    bufs, held, states = {}, None, []
    for line in lines:
        if " -> " not in line:
            continue
        if m := re.search(r"create_buffer\(new id wl_buffer[@#](\d+), -?\d+, (\d+), (\d+),", line):
            bufs[m[1]] = (int(m[2]), int(m[3]))
        elif m := re.search(r"wl_surface[@#](\d+)\.attach\((nil|wl_buffer[@#](\d+))", line):
            if m[1] == cursor:
                held = m[3]
        elif m := re.search(r"set_cursor\(\d+, wl_surface[@#]\d+, (-?\d+), (-?\d+)\)", line):
            states.append(("set_cursor", (int(m[1]), int(m[2]))))
        elif (m := re.search(r"wl_surface[@#](\d+)\.commit\(\)", line)) and m[1] == cursor:
            states.append(("commit", bufs.get(held)))
    return states


def test_cursor_size():
    """A huge XCURSOR_SIZE gives the largest cursor."""
    cursor_theme("squares", ["text"])
    log = os.path.join(mwtlib.DIR, "wayland-debug-size")
    mouse = Mouse()
    with Window(geometry="30x8", env=cursor_env("squares", "1000000000"), stderr=log):
        x, y, w, h = rect()
        mouse.send("move", x + w // 2, y + h // 2)
        time.sleep(0.3)
        settle()
        mouse.send("move", 999, 699)
    mouse.close()
    commits = [st for st in cursor_state(log) if st[0] == "commit"]
    check(commits and commits[-1][1] == (96, 96), "XCURSOR_SIZE=1000000000: the largest cursor",
          f"{commits}")
    redraw_ok(log, "a pointer theme too large")


def test_cursor_retry():
    """A theme without a text cursor at the start; once it has one, the next enter
    loads it."""
    d = cursor_theme("partial", ["wait"])
    log = os.path.join(mwtlib.DIR, "wayland-debug-retry")
    mouse = Mouse()
    mouse.send("move", 999, 699)
    with Window(geometry="30x8", env=cursor_env("partial"), stderr=log):
        xcursor(os.path.join(d, "text"), [24, 48, 64, 96])
        x, y, w, h = rect()
        mouse.send("move", x + w // 2, y + h // 2)
        time.sleep(0.5)
        mouse.send("move", 999, 699)
        time.sleep(0.2)
    mouse.close()
    states = cursor_state(log)
    commits = [st for st in states if st[0] == "commit"]
    sets = [st for st in states if st[0] == "set_cursor"]
    check(commits and commits[-1][1] == (24, 24) and sets and sets[-1][1] == (7, 7),
          "a failed cursor load is tried again on the next enter", f"{states}")
    redraw_ok(log, "a pointer theme retried")


def contrast(a, b):
    """WCAG's ratio (LOOK12)."""
    def lum(c):
        def lin(v):
            x = v / 255
            return x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4
        return 0.2126 * lin(c >> 16 & 255) + 0.7152 * lin(c >> 8 & 255) + 0.0722 * lin(c & 255)
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def test_contrast():
    """min_contrast of config.h: text of one of the eight colors on another,
    below it, comes out in the theme's foreground or background, whichever
    stands out more there (LOOK13); ▀ keeps both colors."""
    limit = float(re.search(r"min_contrast = ([0-9.]+)f?;", open(os.path.join(ROOT, "config.h")).read()).group(1))
    pairs = [(i, j) for i in range(8) for j in range(8)
             if i != j and contrast(COLORS16[i], COLORS16[j]) < limit and
             max(contrast(FG, COLORS16[j]), contrast(BG, COLORS16[j])) > contrast(COLORS16[i], COLORS16[j])]
    if not check(limit > 1 and pairs, "min_contrast: config.h has a pair of colors below it"):
        return
    i, j = pairs[0]
    ink, paper = COLORS16[i], COLORS16[j]
    want = FG if contrast(FG, paper) >= contrast(BG, paper) else BG
    with Window() as win:
        win.feed(RESET + b"\033[3%d;4%dmHH\033[m" % (i, j))
        g = Grid(settle(), 80, 24)
        c = g.colors(0, 0)
        check(g.corner(0, 0) == paper and want in c and ink not in c,
              f"min_contrast: color{i} on color{j} drawn in {hex6(want)}", " ".join(map(hex6, sorted(c))))
        win.feed("\033[3%d;4%dm▀\033[m".encode() % (i, j))
        g = Grid(settle(), 80, 24)
        x0, y0, x1, y1 = g.box(2, 0)
        top, bottom = g.img.px(x0, y0), g.img.px(x0, y1 - 1)
        check(top == ink and bottom == paper, "min_contrast: ▀ keeps its colors",
              f"{hex6(top)} {hex6(bottom)}")


def test_size_given():
    """A floating window takes the size a configure gives, not one of whole
    cells: a size of mwt's own would come back from sway as a configure,
    read with another in between (CAVEATS.md). What the cells leave at the
    right and bottom stays background."""
    tlog = os.path.join(mwtlib.DIR, "given-wayland.log")
    with Window(geometry="30x8", env={"WAYLAND_DEBUG": "client"}, stderr=tlog) as win:
        _, _, w0, h0 = rect()
        g = Grid(settle(), 30, 8)  # the first size is mwt's, of whole cells
        first = len(pool_requests(tlog)[0])
        # a cell and a half wider, half a cell higher: 31x8 and a strip of each
        w, h = w0 + g.cw + g.cw // 2, h0 + g.ch // 2
        mwtlib.resize("mwt", w, h)
        check(mwtlib.until(lambda: rect()[2:] == (w, h)), "floating, the window keeps the size given",
              f"{w}x{h}, not {rect()[2:]}")
        win.feed(RESET + b"\033[41m\033[2J")
        img = settle()
        sizes = {(bw, bh) for _, bw, bh in pool_requests(tlog)[0][first:]}
        check(sizes == {(w, h)}, "mwt draws the size given", repr(sizes))
        right, bottom = g.pad + 31 * g.cw, g.pad + 8 * g.ch
        check(img.px(right - 1, g.pad) == COLORS16[1] and img.px(g.pad, bottom - 1) == COLORS16[1],
              "the grid is 31x8")
        strip = {img.px(x, y) for x in range(right, img.w) for y in range(img.h)} | \
                {img.px(x, y) for x in range(img.w) for y in range(bottom, img.h)}
        check(strip == {BG}, "and what its cells leave is background", repr(sorted(strip)))
        win.feed(RESET)


_built = {}


def preload(name):
    """tests/NAME.c built as a shared object, once; one that does not build
    fails, as the checks with it would pass without it."""
    if name not in _built:
        so = os.path.join(mwtlib.DIR, f"{name}.so")
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)), f"{name}.c")
        p = subprocess.run(["cc", "-std=c11", "-shared", "-fPIC", "-o", so, src, "-ldl"],
                           capture_output=True, text=True)
        check(p.returncode == 0, f"tests/{name}.c builds", p.stderr.strip()[-300:])
        _built[name] = so
    return _built[name]


def slow_env():
    """mwt's second of synchronized output ten seconds (tests/slowtimer.c): what
    must wait within it is checked with room to spare."""
    asan = os.environ.get("ASAN_OPTIONS", "")
    return {"LD_PRELOAD": preload("slowtimer"), "MWT_SLOW_TIMER": "1000:10000",
            "ASAN_OPTIONS": f"{asan}:verify_asan_link_order=0" if asan else "verify_asan_link_order=0"}


def test_sync(mouse):
    """Synchronized output, mode 2026 (RULES.md MWT2, VT45, util.h UTIL20): set, the
    picture shown stays, also for the view scrolled back, a selection and the
    focus, until it is reset; mwt resets it a second after the first set, a set
    while it is set gives no more time, and a new size of the window or of the
    cells ends it. DECRQM answers 2 then. What waits is checked with the second
    made ten (tests/slowtimer.c), and only the second itself against the clock."""
    reply = os.path.join(mwtlib.DIR, "sync-reply")
    open(reply, "wb").close()

    def red():
        img = mwtlib.shot()
        return COLORS16[1] in {img.px(x, y) for x, y in ((40, 40), (100, 60))}

    def asked(state, what=None, limit=3.0):
        start = os.path.getsize(reply)
        win.feed(b"\033[?2026$p")
        want = b"\033[?2026;%d$y" % state
        got = mwtlib.until(lambda: want in open(reply, "rb").read()[start:], limit)
        if what:
            check(got, what, repr(open(reply, "rb").read()[start:]))
        return got

    with Window(geometry="30x8", keep_input=reply, env=slow_env()) as win:
        win.feed(RESET + b"".join(b"zeile %d\r\n" % i for i in range(20)))
        blank = settle()
        win.feed(b"\033[?2026h\033[41m\033[2J")
        asked(1, "DECRQM says 2026 is set")
        check(settle() == blank, "set, the picture shown stays")
        combo("Prior", "shift")
        check(settle() == blank, "and the view scrolled back waits with it")
        win.feed(b"\033[?2026l")
        check(mwtlib.until(lambda: mwtlib.shot() != blank), "reset, what came shows")
        check(not red(), "the view scrolled back, which waited")
        combo("End", "shift")
        check(mwtlib.until(red), "and the output under it")

        win.feed(b"\033[0m\033[2J\033[Hzeile eins")
        blank = settle()
        g = Grid(blank, 30, 8)
        x, y, _, _ = rect()

        def at(col, row):
            x0, y0, x1, y1 = g.box(col, row)
            mouse.send("move", x + (x0 + x1) // 2, y + (y0 + y1) // 2)

        win.feed(b"\033[?2026h")
        asked(1)
        at(1, 0)
        mouse.send("down", "left")
        at(6, 0)
        mouse.send("up", "left")
        check(settle() == blank, "a selection made while it is set waits with it")
        win.feed(b"\033[?2026l")
        check(mwtlib.until(lambda: Grid(mwtlib.shot(), 30, 8).corner(3, 0) == SEL_BG),
              "and shows at its reset")
        at(20, 6)
        mouse.send("click", "left")

        # The focus goes to a window that changes no size of mwt's
        win.feed(b"\033[0m\033[2J\033[H\033[?25h")
        blank = settle()
        check(Grid(blank, 30, 8).colors(0, 0) == {CURSOR}, "with the focus the cursor a block",
              " ".join(map(hex6, Grid(blank, 30, 8).colors(0, 0))))
        win.feed(b"\033[?2026h\033[41m\033[2J")
        asked(1)
        with Window("sleep", "100", app_id="other", geometry="10x2"):
            check(mwtlib.until(lambda: (mwtlib.node("other") or {}).get("focused")),
                  "the other window has the focus")
            check(settle() == blank, "the focus gone waits with it")
            win.feed(b"\033[?2026l")

            def outline():
                g = Grid(mwtlib.shot(), 30, 8)
                x0, y0, x1, y1 = g.box(0, 0)
                px = g.img.px
                return px(x0, y0) == CURSOR and px((x0 + x1) // 2, (y0 + y1) // 2) == COLORS16[1]
            check(mwtlib.until(outline), "and shows at its reset: an outline on red")
        win.feed(b"\033[?25l")

        # Whether something ended it shows within the hold.
        def ends_it(what, act):
            win.feed(b"\033[0m\033[2J")
            settle()
            win.feed(b"\033[?2026h\033[41m\033[2J")
            asked(1, f"set once more, for {what}")
            act()
            # DECRQM may come before the key or the size: asked again
            check(mwtlib.until(lambda: asked(2, None, 0.2)), f"{what} resets it")
            return check(mwtlib.until(red), "and what came is drawn")

        def resized():
            size = rect()[2:]
            mwtlib.resize("mwt", size[0] + 40, size[1] + 40)
            check(mwtlib.until(lambda: rect()[2:] != size), "the window resized", repr(rect()))

        ends_it("a new size", resized)
        ends_it("a zoom", lambda: combo("Prior", "ctrl", "shift"))
        combo("Home", "ctrl", "shift")

        # With the pointer the grid waits for the size to rest (resize_delay_ms),
        # the picture does not: each size on the way ends it.
        mwtlib.swaymsg("floating_modifier", "Mod4", "normal")
        x, y, w, h = rect()
        mouse.send("move", x + w - 10, y + h - 10)
        mouse.send("hold", "super")
        mouse.send("down", "right")

        def dragged():
            size = rect()[2:]
            mouse.send("move", x + w + 10, y + h + 10)
            check(mwtlib.until(lambda: rect()[2:] != size), "the pointer resized the window", repr(rect()))

        ends_it("a size with the pointer", dragged)
        mouse.send("up", "right")
        mouse.send("release", "super")

    # The second itself, with mwt's own timer. A second set at 0.7 s: from it
    # the picture would come at 1.7 s on.
    open(reply, "wb").close()
    with Window(geometry="30x8", keep_input=reply) as win:
        win.feed(RESET)
        blank = settle()
        t0 = time.time()
        win.feed(b"\033[?2026h\033[41m\033[2J")
        asked(1, "DECRQM says 2026 is set, with mwt's timer")
        mwtlib.until(lambda: False, max(0, t0 + 0.7 - time.time()))
        check(time.time() - t0 < 0.95, "the second set within the first second", f"{time.time() - t0:.2f} s")
        win.feed(b"\033[?2026h")
        drawn = mwtlib.until(red, 3.0)
        t = time.time() - t0
        check(drawn and 0.9 <= t < 1.6, "mwt resets it a second after the first set", f"{t:.2f} s")
        asked(2, "and DECRQM says it is reset")


SYNC_PROG = r"""
import os, sys, time
mode = sys.argv[1]
def picture(k):
    rows = [b"\033[%d;1H\033[4%dm\033[2K%d" % (y + 1, 1 if k % 2 else 4, k) for y in range(24)]
    return b"\033[?2026h" + b"".join(rows)
start = time.monotonic()
k, out = 0, b""
while time.monotonic() - start < 2.4:
    if mode == "one":     # the reset and the next set in one write()
        os.write(1, (b"\033[?2026l" if k else b"") + picture(k))
    elif mode == "twice":  # the same, with the reset sent twice
        os.write(1, (b"\033[?2026l" * 2 if k else b"") + picture(k))
    else:                 # whole pictures, through a buffer of 8192 bytes;
        # "before" with a reset before each set too, as a program may send
        out += (b"\033[?2026l" if mode == "before" else b"") + picture(k) + b"\033[?2026l"
        while len(out) >= 8192:
            os.write(1, out[:8192])
            out = out[8192:]
    k += 1
    time.sleep(max(0, start + k / 100 - time.monotonic()))
os.write(1, out + b"\033[?2026l\033[0m")
time.sleep(100)
"""


def test_sync_frames():
    """Synchronized output, a picture after a picture (RULES.md MWT2, VT46,
    util.h UTIL21): at 100 a second, the reset and the next set in one write(), also
    with the reset twice, or whole pictures through a buffer of 8192 bytes,
    so that reads end inside them, also with a reset before each set.
    Each reset shows its picture where a frame is free: many go out, and none
    is half of one."""
    for mode in ("one", "twice", "buffer", "before"):
        log = os.path.join(mwtlib.DIR, f"sync-{mode}.log")
        with Window("python3", "-c", SYNC_PROG, mode, env={"WAYLAND_DEBUG": "client"},
                    stderr=log):
            g = None
            torn, shots, start = [], 0, time.time()
            first = os.path.getsize(log)
            while time.time() - start < 2.4:
                img = mwtlib.shot()
                g = g or Grid(img, 80, 24)
                # in the middle of each row, away from the number and the
                # cursor; before the first picture there is none to tear
                rows = set()
                for r in range(24):
                    x0, y0, x1, y1 = g.box(40, r)
                    rows.add(img.px((x0 + x1) // 2, (y0 + y1) // 2))
                if rows & {COLORS16[1], COLORS16[4]}:
                    shots += 1
                    if len(rows) > 1:
                        torn.append(" ".join(map(hex6, sorted(rows))))
            hs = damage_since(log, first)
            # 100 a second, or a piece of 8192 bytes 4.4 times a second
            least = 24 if mode in ("one", "twice") else 6
            check(len(hs) >= least, f"{mode}: pictures go out, not one in a while",
                  f"{len(hs)} in 2.4 s")
            check(shots and not torn, f"{mode}: none of {shots} screenshots is half a picture",
                  "; ".join(torn[:3]))
        redraw_ok(log, f"synchronized pictures, {mode}")

    # Two whole pictures and half of a third in one write(): the newer of
    # the two shows while the third is held, with the hold ten seconds.
    def pic(color, rows):
        return b"\033[?2026h" + b"".join(b"\033[%d;1H\033[4%dm\033[2K" % (y + 1, color)
                                         for y in range(rows))

    def row(r):
        img = mwtlib.shot()
        g = Grid(img, 80, 24)
        return img.px(g.pad + 1, g.pad + r * g.ch + g.ch // 2)
    with Window(env=slow_env()) as win:
        win.feed(RESET)
        settle()
        win.feed(pic(1, 24) + b"\033[?2026l" + pic(2, 24) + b"\033[?2026l" + pic(4, 12))
        check(mwtlib.until(lambda: row(20) == COLORS16[2]), "of two whole pictures in one write the newer shows",
              hex6(row(20)))
        settle()
        check(row(5) == COLORS16[2], "and the third, not whole, is held", hex6(row(5)))
        win.feed(b"\033[?2026l\033[0m")
        check(mwtlib.until(lambda: row(5) == COLORS16[4]), "until its reset", hex6(row(5)))


def test_focus_between_frames(mouse):
    """The focus gone while the cursor is in another row, and the cursor back
    on its cell before the next frame: an outline there (RULES.md DRAW3). The
    seat's last keyboard gone takes the focus without a configure, which would
    draw a frame; with the output off no frame callback comes. Each step waits
    for a title, which mwt sets after the output before it."""
    def title():
        n = mwtlib.node("mwt")
        return n and n.get("name")

    def keyboards():
        out = subprocess.run(["swaymsg", "-t", "get_inputs"], capture_output=True, text=True).stdout
        return [i["name"] for i in json.loads(out) if i["type"] == "keyboard"]

    with Window() as win:
        win.feed(b"\033c\033[3;11H")
        g = Grid(settle(), 80, 24)
        check(g.colors(10, 2) == {CURSOR}, "with the focus a block")
        mwtlib.swaymsg("output", "HEADLESS-1", "power", "off")
        # the frame for this is the last: its callback does not come
        win.feed(b"a\033]2;drawn\007")
        mwtlib.until(lambda: title() == "drawn")
        win.feed(b"\033[6;1H\033]2;away\007")
        mwtlib.until(lambda: title() == "away")
        mouse.close()
        check(mwtlib.until(lambda: not keyboards()), "the seat has no keyboard", repr(keyboards()))
        win.feed(b"\033[3;12H\033]2;back\007")
        check(mwtlib.until(lambda: title() == "back"), "the cursor is back before a frame", repr(title()))
        mwtlib.swaymsg("output", "HEADLESS-1", "power", "on")
        g = Grid(settle(), 80, 24)
        x0, y0, x1, y1 = g.box(11, 2)
        px = g.img.px
        outline = (px(x0, y0) == CURSOR and px(x1 - 1, y1 - 1) == CURSOR and
                   px(x0, y1 - 1) == CURSOR and px(x1 - 1, y0) == CURSOR)
        check(outline and px((x0 + x1) // 2, (y0 + y1) // 2) == BG,
              "the focus gone with the cursor in another row: an outline where it comes back to",
              repr(sorted(g.colors(11, 2))))


def main():
    # Its virtual keyboard keeps one on the seat. Without one no window has focus,
    # and the cursor is only ever an outline.
    mouse = Mouse()
    # first: most mutants of this file's are theirs, and end at their failure
    test_sync(mouse)
    test_sync_frames()
    with Window() as win:
        test_colors(win)
        test_attributes(win)
        test_underline_forms(win)
        test_box(win)
        test_missing_character(win)
        test_cursor(win)
        test_selection(win, mouse)
        test_selection_overwritten(win, mouse)
        test_selection_held_over_a_wrap(win, mouse)
        test_scrollback(win)
        test_scrolled_back_output(win, mouse)
        test_scrolled_back_footer(win, mouse)
    test_partial_redraw()
    test_scroll_pool()
    test_region_pool()
    test_flood_moves_nothing()
    test_glyph_table()
    test_cursor_tiny()
    test_damage(mouse)
    test_same_rows()
    test_selection_scrolls(mouse)
    test_selection_below_region(mouse)
    test_selection_across_region(mouse)
    test_selection_ends_while_scrolling(mouse)
    test_tiled()
    test_zoom()
    test_cursor_size()
    test_cursor_retry()
    test_contrast()
    test_size_given()
    test_focus_between_frames(mouse)  # the last: it takes the keyboard off the seat
    return finish()


if __name__ == "__main__":
    sys.exit(main())
