#!/usr/bin/env python3
"""The VT core against xterm: what both make of the same random output.

The other tests hold vt.c to RULES.md and RESIZE.md, and so say nothing of a
rule that is wrong or of a case no rule has. This asks a terminal that was not
written from them. A case is up to 40 pieces of output out of the sequences mwt
has (PIECES); it goes to the VT core (vtdump) and to an xterm under Xvfb, and
the screen's characters, attributes and colours, the cursor with its pending
wrap, the region, the modes, the character sets, the tab stops and the answers
to the queries among the pieces must come out the same. xterm tells them itself: DECCIR, DECTABSR, DECRQSS, DECRQM, and for
each cell DECRQCRA with the code point as it is and XTREPORTSGR.

A case that differs is cut down to the pieces that make it differ and printed
with a name for each, ready for printf. Then it is one of three:

  mwt is wrong        a rule and vt.c are put right, with a test of their own
  mwt means it        it gets a line in KNOWN, which says where that is written
  xterm is wrong      the same

A case KNOWN explains goes on without the piece named there, so that it hides
nothing else in the case.

  make xterm                           XTERM_CASES (3000), a random seed, printed;
                                       ends after XTERM_MOST (5) differences
  XTERM_MOST=50 tests/container.sh xterm   the image's xterm, more of it at once
  XTERM_SEED=7 make xterm              the cases of that seed again
  tests/xterm.py '\\033[2;3r' 'x'       these pieces alone: both states where they differ

XTERM names another xterm. Not covered: the history, resizes, the answers that
name the terminal (DA, DA2, XTVERSION), and the screen that is not shown.
"""
import itertools
import json
import os
import random
import re
import select
import shutil
import subprocess
import sys
import tempfile
import time
import tty

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VTDUMP = os.environ.get("VTDUMP", os.path.join(ROOT, "vtdump"))
XTERM = os.environ.get("XTERM", "xterm")
COLS, ROWS = 20, 6
WIDE = "漢字한"


class Xterm:
    def __init__(self):
        self.dir = tempfile.mkdtemp(prefix="mwt-xterm.")
        r, w = os.pipe()
        self.x = subprocess.Popen(
            ["Xvfb", "-displayfd", str(w), "-screen", "0", "640x480x24", "-nolisten", "tcp"],
            pass_fds=[w], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(w)
        with os.fdopen(r) as f:
            display = f.readline().strip()  # the line ends once it takes clients
        if not display:
            sys.exit("xterm: Xvfb did not start")
        # the shell only names its tty and holds it open: this writes to it and
        # reads the answers
        tty_file = os.path.join(self.dir, "tty")
        env = dict(os.environ, DISPLAY=":" + display, LC_ALL="C.UTF-8")
        opts = []
        for o in ("allowWindowOps:true", "decTerminalID:420", "boldColors:false",
                  "scrollBar:false", "reverseWrap:false", "titeInhibit:false"):
            opts += ["-xrm", "*" + o]
        self.t = subprocess.Popen(
            [XTERM, "-u8", "-geometry", f"{COLS}x{ROWS}", *opts, "-e", "sh", "-c",
             f"tty >'{tty_file}.new'; mv '{tty_file}.new' '{tty_file}'; exec sleep 100000"],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        end = time.time() + 20
        while not os.path.exists(tty_file):
            if time.time() > end or self.t.poll() is not None:
                self.close()
                sys.exit("xterm: it did not start")
            time.sleep(0.02)
        with open(tty_file) as f:
            self.fd = os.open(f.read().strip(), os.O_RDWR | os.O_NOCTTY)
        tty.setraw(self.fd)
        self.version = re.search(rb"\|(.*?)\x1b", self.ask(b"\033[>q")).group(1).decode()
        self.number = int(re.search(r"\d+", self.version).group(0))

    def close(self):
        for p in (self.t, self.x):
            p.terminate()  # Xvfb takes its lock and socket along
            p.wait()
        shutil.rmtree(self.dir, ignore_errors=True)

    def ask(self, out):
        """What xterm answers to out, up to the answer to a DSR 5 after it"""
        os.write(self.fd, out + b"\033[5n")
        got = b""
        while not got.endswith(b"\033[0n"):
            if not select.select([self.fd], [], [], 10)[0]:
                sys.exit(f"xterm: no answer to {out!r}, only {got!r}")
            got += os.read(self.fd, 65536)
        return got[:-4]

    def state(self, out):
        # as new, also what RIS may leave: both saved cursors, the other screen
        self.ask(b"\030\033c\033[?47h\033[2J\033[H\0337\033[?47l\033[H\0337\033[3J\033c")
        got = self.ask(out + b"\030\033[1$w\033[2$w\033P$qr\033\\" +
                       b"".join(b"\033[%s$p" % m for m in MODES))
        m = re.search(rb"\033P1\$u(\d+);(\d+);1;.;.;(.);(\d);\d;.;(.)(.)..\033\\"
                      rb"\033P2\$u([\d/]*)\033\\\033P1\$r(\d+);(\d+)r\033\\", got)
        if not m:
            sys.exit(f"xterm: a state not understood: {got!r}")
        y, x, flag, gl, g0, g1, tabs, top, bot = m.groups()
        s = {"reply": got[:m.start()],
             "cursor": (int(x) - 1, int(y) - 1), "pending wrap": bool(flag[0] & 8),
             "origin": bool(flag[0] & 1), "region": (int(top) - 1, int(bot) - 1),
             "charsets": (g0 == b"0", g1 == b"0", int(gl)),
             "tabs": [int(t) - 1 for t in tabs.split(b"/") if t != b"1" and t]}
        modes = re.findall(rb"\033\[(\??\d+);(\d)\$y", got[m.end():])
        s["modes"] = sorted(MODES[k] for k, v in modes if v in b"13")
        cells = b""
        for r in range(1, ROWS + 1):
            cells += self.ask(b"\033[?6l\033[55#y" * (r == 1) + b"".join(
                b"\033[1;1;%d;%d;%d;%d*y\033[%d;%d;%d;%d#|" % ((r, c, r, c) * 2)
                for c in range(1, COLS + 1)))
        got = re.findall(rb"\033P1!~([0-9A-F]+)\033\\\033\[([\d:;]*)m", cells)
        if len(got) != ROWS * COLS:
            sys.exit(f"xterm: {len(got)} cells of {ROWS * COLS}: {cells!r}")
        s["cells"] = [(int(cp, 16), sgr(a.decode())) for cp, a in got]
        return s


# asked of xterm with DECRQM, and what vtdump calls them
MODES = {b"4": "insert", b"?1": "appcursor", b"?7": "autowrap", b"?25": "cursor shown",
         b"?1049": "altscreen", b"?66": "appkeypad", b"?1000": "mousebtn",
         b"?1002": "mousedrag", b"?1003": "mouseany", b"?1006": "mousesgr", b"?1004": "focus",
         b"?2004": "bracketed"}
# what DECRQM asks of in a case: those, ones mwt only answers, and none at all
ASKED = ["4", "20", "12", "?1", "?6", "?7", "?25", "?47", "?66", "?1000", "?1002", "?1003",
         "?1004", "?1006", "?1007", "?1047", "?1048", "?1049", "?2004", "?2026", "?9999"]
NAMES = {1: "bold", 2: "dim", 3: "italic", 4: "underline", 7: "reverse", 8: "invisible",
         9: "strike", 21: "double"}


def sgr(s):
    """What XTREPORTSGR gives, as vtdump's cells are read: names, fg, bg"""
    attrs, col = set(), {3: None, 4: None}
    for p in s.split(";"):
        v = [int(n or 0) for n in p.split(":")]
        n = v[0]
        if n in NAMES:
            attrs.add(NAMES[n])
        elif n in (38, 48):
            col[n // 10] = v[2] if v[1] == 5 else tuple(v[-3:])
        elif 30 <= n <= 47:
            col[n // 10] = n % 10
        elif n >= 90:
            col[3 if n < 100 else 4] = n % 10 + 8
    return frozenset(attrs), col[3], col[4]


def mwt_state(out):
    r = subprocess.run([VTDUMP, str(COLS), str(ROWS)], input=out + b"\030",
                       stdout=subprocess.PIPE, check=True)
    d = json.loads(r.stdout)
    modes = set(d["modes"]) & set(MODES.values())
    if "hidecursor" not in d["modes"]:
        modes.add("cursor shown")
    s = {"reply": bytes.fromhex(d["reply"]),
         "cursor": (d["cx"], d["cy"]), "pending wrap": d["wrapnext"],
         "origin": "origin" in d["modes"], "region": (d["top"], d["bot"]),
         "charsets": (*(bool(c) for c in d["charsets"]), d["gl"]),
         "tabs": [t for t in d["tabs"] if t],
         "modes": sorted(modes), "cells": []}
    bits = d["attrbits"]

    def colour(c, default):
        if c == default:
            return None
        return (c >> 16 & 255, c >> 8 & 255, c & 255) if c & d["rgbflag"] else c
    for row in d["cells"]:
        for cp, fg, bg, attr, _ in row:
            a = {n for n in NAMES.values() if attr & bits.get(n, 0)}
            if "underline" in a and attr >> d["ulshift"] == 1:
                a = a - {"underline"} | {"double"}
            s["cells"].append((cp, (frozenset(a), colour(fg, d["defaultfg"]),
                                            colour(bg, d["defaultbg"]))))
    return s


# ---- output ---------------------------------------------------------------

def n(rng, most):
    """a count or a place: mostly on the screen, at times none, 0 or too much"""
    return rng.choice([""] * 2 + ["0", str(most), str(most + 3), "999"] +
                      [str(rng.randint(1, most)) for _ in range(10)])


def colour(rng):
    c = rng.randrange(256)
    return rng.choice([f"3{c % 8}", f"4{c % 8}", f"9{c % 8}", f"10{c % 8}", "39", "49",
                       f"38;5;{c}", f"48;5;{c}", f"38;2;{c};7;9", f"48;2;9;{c};7",
                       f"38:5:{c}", f"48:2::1:{c}:3"])


def seq(final, most):
    return lambda g: f"\033[{n(g, most)}{final}"


def one(s):
    return lambda g: s


# name: how often, and the piece
PIECES = {
    # no _: of the graphics it is U+00A0 in mwt (RULES.md VT11) and none in
    # xterm 390, which loses the character after it where the row ends
    "text": (14, lambda g: "".join(g.choice("abcXYZ 019`qx~") for _ in range(g.randint(1, 8)))),
    "line": (4, lambda g: "".join(g.choice("lmnopqrst") for _ in range(g.randint(COLS - 2, COLS + 3)))),
    "wide": (5, lambda g: "".join(g.choice(WIDE) for _ in range(g.randint(1, 4)))),
    "latin": (2, lambda g: g.choice("äöüß€é│")),
    # a letter and a mark, or two, at times a colour between (RULES.md VT47)
    "apart": (3, lambda g: g.choice([
        g.choice("aouAOUeEnyc"), g.choice("aeo") + "\u0302"]) + g.choice(["", "", "", "\033[1m"]) +
        g.choice("\u0300\u0301\u0303\u0308\u0327")),
    "CR": (3, one("\r")), "LF": (5, one("\n")), "VT": (1, one("\v")), "FF": (1, one("\f")),
    "CR LF": (4, one("\r\n")), "BS": (3, one("\b")), "HT": (3, one("\t")),
    "CUU": (2, seq("A", ROWS)), "CUD": (2, seq("B", ROWS)), "CUF": (2, seq("C", COLS)),
    "CUB": (2, seq("D", COLS)), "CNL": (1, seq("E", ROWS)), "CPL": (1, seq("F", ROWS)),
    "CHA": (2, seq("G", COLS)), "HPA": (1, seq("`", COLS)), "HPR": (1, seq("a", COLS)),
    "VPA": (2, seq("d", ROWS)), "VPR": (1, seq("e", ROWS)),
    "CUP": (8, lambda g: f"\033[{n(g, ROWS)};{n(g, COLS)}H"),
    "HVP": (1, lambda g: f"\033[{n(g, ROWS)};{n(g, COLS)}f"),
    "last column": (4, lambda g: f"\033[{g.randint(1, ROWS)};{COLS}H"),
    "ED": (3, lambda g: f"\033[{g.choice(['', '0', '1', '2', '3'])}J"),
    "EL": (4, lambda g: f"\033[{g.choice(['', '0', '1', '2'])}K"),
    "ECH": (3, seq("X", COLS)), "ICH": (3, seq("@", COLS)), "DCH": (3, seq("P", COLS)),
    "IL": (3, seq("L", ROWS)), "DL": (3, seq("M", ROWS)), "SU": (2, seq("S", ROWS)),
    # not 0, which is xterm's highlight tracking
    "SD": (2, lambda g: f"\033[{n(g, ROWS).replace('0', '1')}T"), "REP": (3, seq("b", COLS * 2)),
    "IND": (2, one("\033D")), "RI": (3, one("\033M")), "NEL": (2, one("\033E")),
    "HTS": (2, one("\033H")), "TBC": (1, lambda g: g.choice(["\033[g", "\033[3g"])),
    "CHT": (1, seq("I", 4)), "CBT": (2, seq("Z", 4)),
    "DECSTBM": (5, lambda g: f"\033[{n(g, ROWS)};{n(g, ROWS)}r"),
    "DECOM": (4, lambda g: g.choice(["\033[?6h", "\033[?6l"])),
    "DECAWM": (2, lambda g: g.choice(["\033[?7h", "\033[?7l"])),
    "IRM": (2, lambda g: g.choice(["\033[4h", "\033[4l"])),
    "DECTCEM": (1, lambda g: g.choice(["\033[?25h", "\033[?25l"])),
    "DECCKM": (1, lambda g: g.choice(["\033[?1h", "\033[?1l"])),
    "DECSC": (4, one("\0337")), "DECRC": (4, one("\0338")),
    "SCOSC": (1, one("\033[s")), "SCORC": (1, one("\033[u")),
    "1048": (1, lambda g: g.choice(["\033[?1048h", "\033[?1048l"])),
    "1049": (2, lambda g: g.choice(["\033[?1049h", "\033[?1049l"])),
    "1047": (1, lambda g: g.choice(["\033[?1047h", "\033[?1047l"])),
    "47": (1, lambda g: g.choice(["\033[?47h", "\033[?47l"])),
    "SGR": (8, lambda g: "\033[" + ";".join(g.choice(
        ["", "0", "1", "2", "3", "4", "7", "8", "9", "21", "22", "23", "24", "27", "28", "29",
         colour(g), colour(g), colour(g)]) for _ in range(g.randint(1, 3))) + "m"),
    "SCS": (3, lambda g: "\033" + g.choice("()") + g.choice("0B")),
    "SO SI": (2, lambda g: g.choice("\016\017")),
    "DECSTR": (1, one("\033[!p")), "RIS": (1, one("\033c")),
    "C0 in CSI": (1, lambda g: f"\033[{g.choice('123')}{g.choice(chr(8) + chr(13) + chr(10))}C"),
    "cut": (1, lambda g: "\033[3" + g.choice(["\030", "\033[1C"])),
    "colon": (1, lambda g: f"\033[1:2{g.choice('ABCDHJKPX')}"),  # nothing (RULES.md VT8)
    # the answers, compared as they come; not DSR 5, which ends what xterm is
    # asked, nor DA, DA2 and XTVERSION, which name the terminal
    "query": (4, lambda g: g.choice(["\033[6n", "\033[?6n", "\033[18t",
                                     f"\033[{g.choice(ASKED)}$p"])),
    "mouse": (2, lambda g: f"\033[?{g.choice(['1000', '1002', '1003', '1006'])}{g.choice('hl')}"),
    "modes": (2, lambda g: g.choice(["\033[?1004h", "\033[?1004l", "\033[?2004h", "\033[?2004l",
                                     "\033[?66h", "\033[?66l", "\033=", "\033>"])),
    "unknown": (1, lambda g: g.choice(["\033[5;5w", "\033[?9999h", "\033[>5x",
                                       "\033]777;x\033\\", "\033P1$z\033\\", "\033_x\033\\"])),
}

def asked(mode, ours, theirs):
    """the difference of a DECRQM answer for mode"""
    m = re.escape(mode)
    return rf"reply: mwt b'\\x1b\[{m};{ours}\$y', xterm b'\\x1b\[{m};{theirs}\$y'$"


# Each as narrow as it can be: one that fits what mwt does wrong hides it. And
# where mwt and xterm are wrong alike there is no difference to see at all.
# What differs for a reason: the names of the pieces a case is cut down to, the
# last group the one the case goes on without; what each difference begins with;
# and why, with the place it is written.
BACK = r"\b(DECRC|SCORC|1048|1049)\b"
KNOWN = [
    # mwt means it
    (r"\b(SGR)\b", r"cell .*: mwt .*\b(underline|double)\b.*, xterm .*\bdouble\b.*\bunderline\b",
     "an underline has one form, the last one set (RULES.md VT19)"),
    (r"\b(DECSTR)\b", r"cell .*, xterm .*\b(dim|strike|double)\b",
     "DECSTR resets all of SGR (CAVEATS.md, Sequences left out)"),
    (r"\b(DECSTR)\b.*" + BACK, r"pending wrap: mwt False",
     "the cursor DECSTR saves has no wrap pending (CAVEATS.md, Sequences left out)"),
    (r"\b(CBT)\b", r"pending wrap: mwt False",
     "a tab back drops a pending wrap (CAVEATS.md, Sequences left out)"),
    (r"\b(query)$", r"reply: mwt b'\\x1b\[\?\d+;\d+R', xterm b'\\x1b\[\?\d+;\d+;1R'",
     "DECXCPR without the page, which xterm as a VT420 adds (RULES.md VT28)"),
    (r"\b(query)$", asked("?1048", "0", "1"), "DECRQM does not know 1048 (RULES.md VT23)"),
    (r"\b(query)$", asked("?2026", "[12]", "0"), "xterm 390 has no 2026 (RULES.md VT23)"),
    (r"\b(query)$", asked("20", "4", "2"), "mwt has no LNM (RULES.md VT23)"),
    (r"\b(query)$", asked("?1007", "0", "2"),
     "mwt scrolls the alternate screen with the wheel always and does not know 1007 (COMPAT.md)"),
    (r"\b(query)$", asked("12", "3", "1"),
     "SRM is set for good: mwt never echoes; xterm 390 starts with it set (RULES.md VT23)"),
    (r"\b(DECAWM)\b", r"pending wrap: mwt False",
     "without autowrap no wrap pends, as in foot (RULES.md VT10)"),
    (r"\b(DECAWM)\b.*\bwide\b", r"cell",
     "without autowrap a wide character goes over the last two cells (RESIZE.md W2)"),
    (r"\b(DECAWM)\b.*\bapart$", r"cell .*column (19|20): mwt '.'|pending wrap: mwt False",
     "without autowrap, at the edge, a mark after a colour could be either character's (RULES.md VT47)"),
    (r"\b(47|1047|1049)\b.*\b(1049)\b", r"cell .*, xterm ' '|pending wrap: mwt True",
     "1049 on the alternate screen does not erase it (RULES.md VT22)"),
    (r"\b(RIS)\b.*\b(?:47|1047|1049)\b.*" + BACK,
     r"cursor: mwt \(0, 0\)|origin: mwt False|pending wrap: mwt False"
     r"|charsets: mwt \(False, False, 0\)|cell .*: mwt '.', xterm '.' ",
     "RIS forgets the cursor saved on the alternate screen too (RULES.md VT25)"),
    (r"\b(RIS)\b.*\b(?:47|1047)\b", r"cell .*: mwt ' ',",
     "RIS erases both screens (RULES.md VT25)"),
    (r"\b(wide)\b", r"cell .*: mwt ' '( bg .*)?, xterm ' ' ",
     "a wide character cut in half goes whole, its attributes too (RESIZE.md E2)"),
    (r"\b(wide)\b", r"cell row \d column 20: mwt ' '.*, xterm '[漢字한]'",
     "a wide character pushed half off the row goes whole (RESIZE.md E2)"),
    # xterm 390 is wrong
    (r"\bDECOM\b.*\bDECSTBM\b.*" + BACK, r"cursor: mwt \(\d+, (\d+)\), .*, region \1-",
     "xterm leaves a cursor that comes back above the region there (RULES.md VT24)"),
    (BACK + r".*\bSGR\b", r"cell .*: mwt .*, xterm .* [fb]g ",
     "in xterm a colour DECRC took away comes back with the next SGR 27"),
    (BACK + r".*\bSGR\b", r"cell .*: mwt (.*?)(?: bg \d+)?, xterm \1(?: bg \d+)?$",
     "xterm saves sgr_foreground with DECSC but not sgr_background, and SGR 7 and 27 "
     "take the background from it anew (xterm 390 and 414)"),
    (r"\b(colon), REP$", r"cursor|cell|pending wrap",
     "xterm 390 repeats over a sequence it drops for a colon: an early exit skips resetting "
     "lastchar, fixed in xterm 391 (RULES.md VT12)"),
    (r"\b(EL)$", r"pending wrap: mwt False",
     "xterm keeps a pending wrap over EL 1 in a row that came in by scrolling"),
    (r"\b(wide)\b.*\b(?:ECH|ED|EL|DCH|ICH)$", r"cell .*: mwt '[^ ]', xterm ' '",
     "xterm erases the character before, where a right half was left behind it"),
    (r"\b(wide)\b", r"cell .*: mwt ' ' bg .*, xterm ' '$",
     "xterm leaves what is left of a wide character cut without the background in the "
     "last column and in a row that came in by scrolling, and gives it elsewhere"),
]


# From xterm 414 on these do nothing in a row that scrolling brought in or moved:
# ICH and DCH leave it as it is, and text in insert mode goes over what is there.
# xterm 390 does them there, so KNOWN, which holds for both, has no line. A case is
# explained by it only where each row xterm shows is the one mwt shows, or the one
# mwt shows without some of these pieces, and all but the rows is the same.
SKIPS_FROM = 414
SKIPS = ("ICH", "DCH", "IRM")


def skipped(x, pieces):
    """the first of SKIPS in the case where they explain it, or None"""
    which = [i for i, (k, _) in enumerate(pieces) if k in SKIPS]
    if x.number < SKIPS_FROM or not which:
        return None
    theirs, ours = x.state(output(pieces)), mwt_state(output(pieces))
    if any(theirs[k] != ours[k] for k in ours if k != "cells"):
        return None
    rows = [in_rows(ours)]
    for n in range(1, min(len(which), 4) + 1):
        for gone in itertools.combinations(which, n):
            less = [p for i, p in enumerate(pieces) if i not in gone]
            rows.append(in_rows(mwt_state(output(less))))
    if all(any(r[y] == row for r in rows) for y, row in enumerate(in_rows(theirs))):
        return pieces[which[0]]
    return None


def in_rows(state):
    cells = shown(state["cells"])
    return [cells[i:i + COLS] for i in range(0, len(cells), COLS)]


def case(rng):
    names = list(PIECES)
    picked = rng.choices(names, [PIECES[k][0] for k in names], k=rng.randint(2, 40))
    return [(k, PIECES[k][1](rng)) for k in picked]


def written(pieces):
    """the pieces for printf, a name for each"""
    out = "".join(s for _, s in pieces)
    s = "".join(c if " " <= c < "\177" and c not in "\\%'" or c > "\237" else
                {"\\": "\\\\", "%": "%%"}.get(c, f"\\{ord(c):03o}") for c in out)
    return s, ", ".join(k for k, _ in pieces)


def shown(cells):
    """The cells as they look: of a blank the lines and the background alone,
    where xterm keeps the colour of the text and more in a cell erased. Behind a
    wide character is its right half, and nowhere else: in a row that came in by
    scrolling xterm 390 leaves one behind where the character is written over."""
    out = []
    for i, (cp, (attrs, fg, bg)) in enumerate(cells):
        if i % COLS and chr(out[-1][0]) in WIDE:
            out.append((0, out[-1][1]))
            continue
        if cp in (0, 0x20):
            cp = 0x20
            attrs = attrs & {"underline", "double", "strike", "reverse"}
            fg = fg if attrs else None
        out.append((cp, (attrs, fg, bg)))
    return out


def output(pieces):
    return "".join(s for _, s in pieces).encode()


def compare(x, pieces):
    return differences(mwt_state(output(pieces)), x.state(output(pieces)))


def differences(a, b):
    diff = [f"{k}: mwt {a[k]}, xterm {b[k]}" for k in a if k != "cells" and a[k] != b[k]]
    if diff and diff[0].startswith("cursor"):
        diff[0] += ", region {}-{}".format(*b["region"])

    def look(c):
        (cp, (attrs, fg, bg)) = c
        return " ".join([repr(chr(cp)) if cp else "right half", *sorted(attrs)] + [f"fg {fg}"] * (fg is not None) +
                        [f"bg {bg}"] * (bg is not None))
    for i, (p, q) in enumerate(zip(shown(a["cells"]), shown(b["cells"]))):
        if p != q:
            diff.append(f"cell row {i // COLS + 1} column {i % COLS + 1}: mwt {look(p)}, xterm {look(q)}")
    return diff


def cut_down(x, pieces):
    """without each piece, or run of them, that it differs without too, until
    none can go"""
    size = max(len(pieces) // 2, 1)
    while True:
        i, before = 0, len(pieces)
        while i < len(pieces):
            less = pieces[:i] + pieces[i + size:]
            if compare(x, less):
                pieces = less
            else:
                i += size
        if size == 1 and len(pieces) == before:
            return pieces
        size = max(size // 2, 1)


def explained(x, pieces):
    """the piece a case cut down goes on without, its name, and why; or None"""
    diff = compare(x, pieces)
    names = [k for k, _ in pieces]
    for which, pattern, why in KNOWN:
        m = re.search(which, ", ".join(names))
        if m and all(re.match(pattern, d) for d in diff):
            i = m.string.count(", ", 0, m.start(m.lastindex))
            return pieces[i], names[i], why
    p = skipped(x, pieces)
    if p:
        return p, p[0], "xterm 414 inserts and deletes nothing in a row that scrolling brought in or moved"
    return None


def main():
    for t in (XTERM, "Xvfb"):
        if not shutil.which(t):
            sys.exit(f"xterm: {t} not installed")
    x = Xterm()
    try:
        return run(x)
    finally:
        x.close()


def run(x):
    if sys.argv[1:]:
        pieces = [("given", a.encode().decode("unicode_escape").encode("latin-1").decode())
                  for a in sys.argv[1:]]
        for d in compare(x, pieces) or ["the same"]:
            print(d)
        return 0
    seed = int(os.environ.get("XTERM_SEED") or random.randrange(1 << 32))
    cases = int(os.environ.get("XTERM_CASES") or 3000)
    print(f"xterm: {x.version}, seed {seed}, {cases} cases", flush=True)
    rng = random.Random(seed)
    known, found = {}, {}
    for _ in range(cases):
        pieces = case(rng)
        while compare(x, pieces):
            small = cut_down(x, pieces)
            e = explained(x, small)
            if not e:
                s, names = written(small)
                if names not in found:
                    found[names] = s
                    print(f"FAIL: {names}\n  printf '{s}'")
                    for d in compare(x, small)[:6]:
                        print("  " + d)
                    sys.stdout.flush()
                break
            known[e[1:]] = known.get(e[1:], 0) + 1
            pieces = [p for p in pieces if p is not e[0]]
        if len(found) >= int(os.environ.get("XTERM_MOST") or 5):
            break
    for (what, why), k in sorted(known.items()):
        print(f"known: {what}, {k} times: {why}")
    print(f"xterm: {len(found)} differences without a reason" if found else "PASS")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
