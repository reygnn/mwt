#!/usr/bin/env python3
"""What mwt asks of the compositor for its window and does with what comes of it:
the first size and later ones, the min size, the cells for mwc, the decoration, the
title, the bell and the image of the pointer, against the compositor of
tests/seat.py. It shows nothing and needs no sway: run by make check, with mwt
built. Nothing waits for a time but where one is what is checked."""
import os
import resource
import struct
import sys
import tempfile
import time

import display
import seat
from display import check, event
from seat import CTRL, SHIFT, WAIT, Seat

# opcodes of the requests asked for here
TITLE, APP_ID, MIN_SIZE, MAXIMIZED = (("xdg_toplevel", n) for n in (2, 3, 8, 9))
SET_MODE = "decoration", 1
SET_GRID = "size_grid", 1
SET_CURSOR = "wl_pointer", 0
ACK = "xdg_surface", 4
COMMIT = "window", 6
DECORATION, GRID, ACTIVATION = (("zxdg_decoration_manager_v1", 1), ("mwc_size_grid_manager_v1", 1),
                                ("xdg_activation_v1", 1))
RESIZING = 3  # xdg_toplevel's state
RESIZE_DELAY = 0.1  # resize_delay_ms of config.h


def words(body, n=None):
    n = len(body) // 4 if n is None else n
    return struct.unpack_from(f"={n}I", body)


def text(body):
    return body[4:4 + words(body, 1)[0] - 1].decode()


def asked(s, what, since=0):
    """The bodies of each such request from a place in the log on"""
    return [b for k, o, b in s.log[since:] if (k, o) == what]


def size_to(s, w, h, states=()):
    """A configure, with a serial of its own: the bytes"""
    s.serial += 1
    arr = struct.pack(f"=I{len(states)}I", 4 * len(states), *states)
    return (struct.pack("=III", s.toplevel, (8 + 8 + len(arr)) << 16, w) + struct.pack("=I", h) + arr
            + event(s.xdg_surface, 0, s.serial))


def grid(s, w, h):
    return (w - 2 * s.pad) // s.cw, (h - 2 * s.pad) // s.ch


def opening(tmp):
    s = Seat(tmp, more=(DECORATION, GRID), args=("-a", "eine-app", "-T", "ein Titel", "-m"))
    first = [(k, o) for k, o, _ in s.log].index(COMMIT)
    before = [(k, o) for k, o, _ in s.log[:first]]
    got = [text(b) for b in asked(s, APP_ID) + asked(s, TITLE)]
    check(got == ["eine-app", "ein Titel"], "-a and -T, once each", got)
    check(all(before.count(w) == 1 for w in (APP_ID, TITLE, MAXIMIZED, MIN_SIZE, SET_MODE, SET_GRID)),
          "all the compositor is told of the window it has before the first commit", before)
    got = [words(b) for b in asked(s, SET_MODE)]
    check(got == [(2,)], "the decoration is the compositor's", got)
    got = [words(b) for b in asked(s, SET_GRID)]
    check(got == [(2 * s.pad, 2 * s.pad, s.cw, s.ch)], "the size grid: the padding and the cell", got)
    got = s.picture[s.held][2:4], (s.cols, s.rows)
    check(got == ((80 * s.cw + 2 * s.pad, 24 * s.ch + 2 * s.pad), (80, 24)),
          "without a size of the compositor's: that of -g, the padding around it", got)
    s.end()

    long = "ü" * 3000
    s = Seat(tmp, args=("-a", long, "-T", long))
    got = asked(s, APP_ID) + asked(s, TITLE)
    check(len(got) == 2 and all(long.startswith(text(b)) and 0 < len(b) < 4096 for b in got)
          and not asked(s, MAXIMIZED), "a long app-id and a long title are cut between characters", [len(b) for b in got])
    code = s.end()
    check(code == 0, "a window closed: 0", code)


def first_size(tmp):
    s = Seat(tmp, first=lambda c: event(c.toplevel, 2, 400, 300) + c.configure())
    cols, rows = grid(s, 400, 300)
    got = s.picture[s.held][2:4], (s.cols, s.rows)
    check(got == ((cols * s.cw + 2 * s.pad, rows * s.ch + 2 * s.pad), (cols, rows)),
          "the first size is the largest of whole cells within the bounds", got)
    s.end()
    s = Seat(tmp, first=lambda c: size_to(c, 640, 390, (RESIZING,)))
    check(s.size_start == grid(s, 640, 390), "the program starts with it, though it comes of a resize", s.size_start)
    s.end()
    s = Seat(tmp, first=lambda c: c.configure(501, 303))
    got = s.picture[s.held][2:4], (s.cols, s.rows)
    check(got == ((501, 303), grid(s, 501, 303)), "one the compositor gives is taken as it is", got)
    s.end()


def sizes(tmp):
    s = Seat(tmp, more=(GRID,))
    n = len(s.log)
    s.send(size_to(s, 703, 401))
    s.taken()
    got = s.size()[:2], words(asked(s, ACK)[-1])
    s.until(lambda: s.picture[s.held][2:4] == (703, 401), "a picture of the new size")
    check(got == (grid(s, 703, 401), (s.serial - 1,)), "a configure: acked, and the grid for it", got)
    s.send(size_to(s, 703, 401) + size_to(s, 0, 0))
    s.taken()
    got = s.size()[:2], asked(s, MIN_SIZE, n), asked(s, SET_GRID, n)
    check(got == (grid(s, 703, 401), [], []), "the same again, or no size: nothing new to tell", got)

    cols, rows = got[0]
    whole = cols * s.cw + 2 * s.pad, rows * s.ch + 2 * s.pad
    got = s.until(lambda: s.picture[s.held][2:4] == whole, None, 3)
    check(got and whole != (703, 401), "UTIL23: no size, with a size grid: the window's is cut to whole cells", whole)
    s.send(size_to(s, 703, 401))
    s.taken()

    s.give_keymap()
    s.focus()
    n = len(s.log)
    s.tap("pgup", SHIFT | CTRL)
    s.cols, s.rows, s.cw, s.ch = s.size()
    got = [words(b) for b in asked(s, MIN_SIZE, n)], [words(b) for b in asked(s, SET_GRID, n)]
    want = [(s.cw + 2 * s.pad, s.ch + 2 * s.pad)], [(2 * s.pad, 2 * s.pad, s.cw, s.ch)]
    check(got == want and (s.cols, s.rows) == grid(s, 703, 401),
          "a zoom: the min size and the size grid of the new cells, once", (got, want))
    wrong = []
    for _ in range(8):  # among them steps that change the cell's height only
        s.tap("pgdn", SHIFT | CTRL)
        cw, ch = s.size()[2:]
        if words(asked(s, MIN_SIZE)[-1]) != (cw + 2 * s.pad, ch + 2 * s.pad):
            wrong.append((cw, ch))
    check(not wrong, "at each step the min size is that of the cell", wrong)
    s.end()

    s = Seat(tmp)
    s.send(size_to(s, 703, 401) + size_to(s, 0, 0))
    s.taken()
    got = s.until(lambda: s.picture[s.held][2:4] == (703, 401), None, 3)
    check(got, "UTIL23: without one it stays as it is", s.picture[s.held][2:4])
    s.end()


def flat_font(pid, tmp):
    """The font a mwt has open, copied with lines of 5/8 of its size rather than more
    than all of it: the environment for a mwt that has no other"""
    with open(f"/proc/{pid}/maps", encoding="utf-8") as f:
        path = next(line.split(None, 5)[5].strip() for line in f if line.strip().endswith((".ttf", ".otf")))
    with open(path, "rb") as f:
        font = bytearray(f.read())
    tables = {font[at:at + 4].decode(): struct.unpack_from(">I", font, at + 8)[0]
              for at in range(12, 12 + 16 * struct.unpack_from(">H", font, 4)[0], 16)}
    em = struct.unpack_from(">H", font, tables["head"] + 18)[0]
    struct.pack_into(">3h", font, tables["hhea"] + 4, em // 2, -em // 8, 0)  # ascent, descent, gap
    font[tables["OS/2"] + 63] &= 0x7f  # USE_TYPO_METRICS: those of OS/2 instead
    own = os.path.join(tmp, "flat")
    os.makedirs(own)
    with open(os.path.join(own, "flat" + path[-4:]), "wb") as f:
        f.write(font)
    conf = os.path.join(tmp, "flat.conf")
    with open(conf, "w", encoding="utf-8") as f:
        f.write(f"<fontconfig><dir>{own}</dir><cachedir>{tmp}/flat-cache</cachedir></fontconfig>")
    return {"FONTCONFIG_FILE": conf}


def wider(tmp):
    """A zoom that changes the cell's width and not its height, as a step of a usual
    font never does: its lines are higher than it is large"""
    s = Seat(tmp)
    env = flat_font(s.p.pid, tmp)
    s.end()
    s = Seat(tmp, env=env)
    s.give_keymap()
    s.focus()
    cells = [(s.cw, s.ch)]
    for _ in range(10):
        n = len(s.log)
        s.tap("pgup", SHIFT | CTRL)
        cells.append(s.size()[2:])
        if cells[-1][1] == cells[-2][1] and cells[-1][0] != cells[-2][0]:
            break
    got, want = [words(b) for b in asked(s, MIN_SIZE, n)], [tuple(v + 2 * s.pad for v in cells[-1])]
    check(cells[-1][1] == cells[-2][1] and got == want, "a zoom that changes the cell's width only: a min size too",
          (cells, got))
    s.end()


def resizing(tmp):
    """While the pointer resizes the window the grid waits for the size to rest"""
    s = Seat(tmp)
    old = s.cols, s.rows
    for _ in range(20):  # till the machine is quick enough to see it wait
        start = time.monotonic()
        s.send(size_to(s, 900, 500, (RESIZING,)))
        s.taken()
        got = s.size()[:2]
        if time.monotonic() - start < RESIZE_DELAY / 2:
            break
        s.send(size_to(s, 80 * s.cw + 2 * s.pad, 24 * s.ch + 2 * s.pad))
        s.taken()
    check(got == old, "resized with the pointer: the program is told nothing yet", got)
    s.until(lambda: s.picture[s.held][2:4] == (900, 500), "the window has the size meanwhile")
    s.until(lambda: s.size()[:2] == grid(s, 900, 500), "the size rests: the program is told")
    s.send(size_to(s, 700, 400, (RESIZING,)) + size_to(s, 640, 390))
    s.taken()
    got = s.size()[:2]
    check(got == grid(s, 640, 390), "the resize ends: at once", got)
    s.end()


def pacing(tmp):
    """MWT4, FRAME7: when a picture goes out, by a compositor that is not done with
    the one before"""
    s = Seat(tmp)
    s.say("\r\n" * 3)
    for i in range(3):  # both of its pictures drawn whole once
        n = s.commits
        s.say(str(i))
        s.until(lambda: s.commits > n, "a picture")
    s.until(lambda: not s.frames, "")
    s.busy = True
    n, since = s.commits, len(s.log)
    s.say("eins")
    s.until(lambda: s.commits == n + 1, "a picture")
    s.say("zwei")
    s.say("drei")
    s.taken()
    check(s.commits == n + 1 and len(s.frames) == 1, "MWT4: the next picture waits for the callback",
          (s.commits - n, len(s.frames)))
    damaged = [words(b) for b in asked(s, ("window", 9), since)]
    w, h = s.picture[s.held][2:4]
    row = s.pad + 3 * s.ch
    check(damaged and all(x + dx <= w and y + dy <= h and dy < h for x, y, dx, dy in damaged)
          and any(y <= row and row + s.ch <= y + dy for _, y, _, dy in damaged),
          "the compositor is told what is new of it, its row and not the whole", (row, damaged))
    s.send(size_to(s, w + 40, h + 40))
    s.until(lambda: s.commits == n + 2, "MWT4: a configure is answered with a picture all the same")
    old, new = s.frames
    s.send(event(old, 0, 0) + event(1, 1, old))
    s.frames = [new]
    s.say("vier")
    s.taken()
    check(s.commits == n + 2, "MWT4: the callback of the picture before that ends no wait", s.commits - n)
    s.send(s.frames_done())
    s.until(lambda: s.commits == n + 3, "MWT4: that of the last one does")
    s.busy = False
    s.send(s.frames_done())
    s.until(lambda: not s.frames, "")

    s.say("\033[?2026h")
    n, since = s.commits, len(s.log)
    s.send(size_to(s, w + 40, h + 40))
    s.taken()
    s.taken()
    got = s.commits - n, len(asked(s, COMMIT, since)), len(asked(s, ACK, since))
    check(got == (0, 1, 1), "FRAME7: a configure in synchronized output: acked, with the picture shown", got)
    s.say("\033[?2026l")
    s.end()


def rgb(c):
    """A color of the 256, from 16 on: the cube, then the grays"""
    if c >= 232:
        return (8 + 10 * (c - 232)) * 0x010101
    level = (0, 95, 135, 175, 215, 255)
    c -= 16
    return level[c // 36] << 16 | level[c // 6 % 6] << 8 | level[c % 6]


def scrolling(tmp):
    """A screen that scrolls moves its picture on in its pool, and is right there and
    back at the pool's start"""
    s = Seat(tmp)

    def color(i):  # of a line: told apart from those near it
        return 16 + i % 240

    def line(i):
        return f"\033[48;5;{color(i)}m\033[2K{i}"

    def shows(last):
        """The picture is that of the lines up to this one, and lies in its pool"""
        mem, off, _, h, stride = s.picture[s.held]
        return (off + h * stride <= len(mem)
                and all(s.pixel(s.cols - 1, r) == rgb(color(last - s.rows + 1 + r)) for r in range(s.rows)))
    s.say("\033[?25l\033[2J\033[H" + "\r\n".join(line(i) for i in range(s.rows)))
    s.until(lambda: shows(s.rows - 1), "a picture of the lines")
    offs, wrong, most = set(), [], 0
    for i in range(s.rows, 3 * s.rows):
        s.say("\r\n" + line(i))
        if not s.until(lambda: shows(i), None, 3):
            wrong.append(i)
            break
        offs.add(s.picture[s.held][1])
        most = max(most, len(s.buffers))
    check(not wrong, "each line keeps its color as it scrolls by", wrong)
    check(len(offs) > s.rows and 0 in offs, "the picture moves on in its pool and comes back", sorted(offs)[:5])
    check(most <= 2 and len(s.pools) <= 2, "two wl_buffers and two pools, no more", (most, len(s.pools)))
    s.end()


def title(tmp):
    s = Seat(tmp)
    n = len(s.log)
    s.say("\033]2;eins\033\\")
    s.until(lambda: asked(s, TITLE, n), "the title")
    s.say(b"".join(b"\033]2;t%d\a" % i for i in range(2000)))
    s.until(lambda: text(asked(s, TITLE, n)[-1]) == "t1999", "the last title")
    got = [text(b) for b in asked(s, TITLE, n)]
    check(got[0] == "eins" and len(got) < 100, "of titles set at once the last goes out", len(got))
    n = len(s.log)
    s.say("x\r\n" * 50)
    s.taken()
    check(not asked(s, TITLE, n), "and once", len(asked(s, TITLE, n)))

    # one request a turn would fill libwayland's buffer, which ends the connection
    # before 1.23
    n = len(s.log)
    s.deaf = True
    for i in range(400):
        s.answered(b"\033]2;%05d" % i + b"t" * 900 + b"\a")
        time.sleep(0.003)  # the next is of another turn
    s.deaf = False
    s.until(lambda: asked(s, TITLE, n) and text(asked(s, TITLE, n)[-1]).startswith("00399"), "the last title")
    got = len(asked(s, TITLE, n))
    check(got < 400, "a compositor that does not read gets the last title, not all, once it does", got)
    s.end()


def early_bell(tmp):
    """Before the window shows a BEL asks for nothing"""
    def early(s):
        s.answered(b"\a")
        s.taken()
        check(not asked(s, ("xdg_activation_v1", 1)) and not s.commits, "BEL before the window shows: nothing",
              (s.commits, asked(s, ("xdg_activation_v1", 1))))
        s.send(s.configure())
    s = Seat(tmp, more=(ACTIVATION,), first=lambda c: b"", early=early)
    s.say("\a")
    s.taken()
    check(len(asked(s, ("xdg_activation_v1", 1))) == 1, "and is not made up for: the next one asks", "")
    s.end()

    s = Seat(tmp)
    s.say("\a")
    s.taken()
    code = s.end()
    check(code == 0, "BEL in a compositor without xdg-activation: nothing", code)


def no_buffer(tmp):
    """A picture without a file for its memory, by a limit of the files mwt may have"""
    s = Seat(tmp)
    s.until(lambda: not s.frames, "")
    pid = s.p.pid

    def limit(n):
        return resource.prlimit(pid, resource.RLIMIT_NOFILE, (n, was[1]))
    was = resource.prlimit(pid, resource.RLIMIT_NOFILE)

    def said():
        return s.stderr().count("buffer: memfd_create")

    def size(w, h):
        s.send(size_to(s, w, h))
        s.taken()
        s.taken()
    n, held = s.commits, s.picture[s.held][2:4]
    limit(len(os.listdir(f"/proc/{pid}/fd")))
    for i in range(3):
        size(700 + i, 400)
    got = said(), s.commits - n, s.picture[s.held][2:4]
    check(got == (1, 0, held), "without a buffer the picture there was stays, said once", got)
    limit(was[0])
    size(710, 400)
    s.until(lambda: s.picture[s.held][2:4] == (710, 400), "a picture once there is a buffer")
    s.until(lambda: not s.frames, "")
    limit(len(os.listdir(f"/proc/{pid}/fd")))
    for i in range(3):
        size(720 + i, 400)
    check(said() == 2, "and the next time it is said again", said())
    limit(was[0])
    size(730, 400)
    s.until(lambda: s.picture[s.held][2:4] == (730, 400), "a picture again")
    n = s.commits
    for i in range(3):
        size(30000 + i, 30000)
    got = s.stderr().count("over 2 GiB"), s.commits - n
    check(got == (1, 0), "nor is there one over 2 GiB, said once", got)
    s.end()


def bell(tmp):
    s = Seat(tmp, more=(ACTIVATION,))
    s.give_keymap()

    def tokens():
        s.taken()  # what the output read asked for is here by then
        return asked(s, ("xdg_activation_v1", 1))
    s.focus()
    s.say("\a")
    check(not tokens(), "BEL with the focus asks for nothing", tokens())
    s.focus(False)
    s.say("\a\a")
    s.say("\a")
    got = [k for k, _, _ in s.log].count("token"), len(tokens()), words(asked(s, ("token", 2))[0])
    check(got == (2, 1, (s.window,)), "without it, once: a token for the window", got)
    s.send(event(s.obj("token"), 0, "marke"))
    s.taken()
    got = [(text(b), words(b)[-1]) for b in asked(s, ("xdg_activation_v1", 2))]
    check(got == [("marke", s.window)] and not s.obj("token"), "which it is activated with, then destroyed", got)
    s.say("\a")
    check(len(tokens()) == 1, "and no more until the focus came back", tokens())
    s.focus()
    s.focus(False)
    s.say("\a")
    check(len(tokens()) == 2, "once it did, it asks again", tokens())
    s.end()


def cursor_file(path, images):
    """An Xcursor file: images of a size with their hotspot, white"""
    head, body = b"", b""
    at = 16 + 12 * len(images)
    for size, (hx, hy) in images.items():
        head += struct.pack("<3I", 0xfffd0002, size, at + len(body))
        body += struct.pack("<9I", 36, 0xfffd0002, size, 1, size, size, hx, hy, 0) + b"\xff" * (4 * size * size)
    with open(path, "wb") as f:
        f.write(b"Xcur" + struct.pack("<3I", 16, 0x10000, len(images)) + head + body)


def cursor(tmp):
    icons = os.path.join(tmp, "icons")
    os.makedirs(os.path.join(icons, "eins", "cursors"))
    cursor_file(os.path.join(icons, "eins", "cursors", "text"), {24: (1, 2), 48: (5, 7)})
    s = Seat(tmp, env={"XCURSOR_PATH": icons, "XCURSOR_THEME": "eins", "XCURSOR_SIZE": "48"})
    for _ in range(2):
        s.enter(0, 0)
        serial = s.serial
        s.leave()
    got = [words(b) for b in asked(s, SET_CURSOR)]
    check([g[2:] for g in got] == [(5, 7)] * 2 and got[1][0] == serial and got[0][1] == got[1][1],
          "the pointer's image is set at each enter with its serial and hotspot, on one surface", got)
    for name in "xterm", "left_ptr", "default":
        theme = os.path.join(icons, "nur-" + name)
        os.makedirs(os.path.join(theme, "cursors"))
        cursor_file(os.path.join(theme, "cursors", name), {48: (3, 9)})
        o = Seat(tmp, env={"XCURSOR_PATH": icons, "XCURSOR_THEME": "nur-" + name, "XCURSOR_SIZE": "48"})
        o.enter(0, 0)
        o.taken()
        got = [words(b)[2:] for b in asked(o, SET_CURSOR)]
        check(got == [(3, 9)], f"a theme without a text cursor: its {name}", got)
        o.end()
    size = [words(b)[1:3] for b in asked(s, ("wl_surface", 1))], len(asked(s, ("wl_surface", 6)))
    check(size[1] == 1 and len(size[0]) == 1, "its surface has it, committed once", size)
    s.end()


def main():
    tests = [opening, first_size, sizes, wider, resizing, pacing, scrolling, no_buffer, title, early_bell, bell, cursor]
    with tempfile.TemporaryDirectory(prefix="mwt-window.") as tmp:
        for t in tests:
            if sys.argv[1:] and t.__name__ not in sys.argv[1:]:
                continue
            try:
                t(tmp)
            except Exception as e:  # what mwt did not do is one failure, the rest goes on
                check(False, t.__name__, repr(e))
    print("window: " + ("PASS" if not display.fails else f"{display.fails} checks failed"))
    return 1 if display.fails else 0


if __name__ == "__main__":
    sys.exit(main())
