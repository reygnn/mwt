#!/usr/bin/env python3
"""One update per 60 Hz tick for 8 seconds, as a full-screen program would write
them, for `make profile`: what a frame costs when nothing floods the terminal.
usage: profpaced.py cell|scroll|full|same|region file; the file gets how many it
managed. same writes the screen of full's first tick again and again, as a program
that draws all of it at each tick when little changed. region scrolls a region
without the last two rows by a line and writes the first of those anew, as Emacs
does with its mode line; the echo area below it stays."""
import os
import random
import sys
import time

mode, report = sys.argv[1:3]
size = os.get_terminal_size(1)
rows, cols = size.lines, size.columns
CHARS = "abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
random.seed(2)
pool = ["".join(random.choice(CHARS) for _ in range(cols)) for _ in range(400)]
out = os.fdopen(1, "w", buffering=1 << 20, newline="")
if mode != "scroll":
    out.write("\033[?1049h\033[2J")
if mode == "region":
    out.write(f"\033[1;{rows - 2}r")
start = time.monotonic()
k = 0
while time.monotonic() - start < 8:
    if mode in ("full", "same"):
        n = k if mode == "full" else 0
        o = "".join(f"\033[{y + 1};1H" + pool[(n + y * 7) % 400] for y in range(rows))
    elif mode == "region":
        line = f" {k:8d} -:--  file.c   (C/*l Abbrev) "
        o = (f"\033[{rows - 2};1H\n" + pool[k % 400][:cols]
             + f"\033[{rows - 1};1H\033[7m" + line.ljust(cols)[:cols] + "\033[m")
        if k == 0:
            o += f"\033[{rows};1H" + pool[1][:40]
    elif mode == "cell":
        o = f"\033[{k % rows + 1};{k % cols + 1}H" + CHARS[k % len(CHARS)]
    else:
        o = pool[k % 400][:120] + "\r\n"
    out.write(o)
    out.flush()
    k += 1
    pause = start + k / 60 - time.monotonic()
    if pause > 0:
        time.sleep(pause)
with open(report, "w") as f:
    f.write(f"{k}\n")
