#!/usr/bin/env python3
"""What mwt does with a seat: the keyboard and its repeat, the pointer, the
clipboard and the primary selection, against the compositor of tests/display.py
with a seat of its own. What a key or a report is made of is input.c's and in
test_input; here it is that seat.c hands each event on, to whom and when. It shows
nothing and needs no sway: run by make check, with mwt built.

Nothing waits for a time where something can be asked: mwt answers a ping once it
has taken the events before it, and the program's DSR once the VT core has the
output before that. The program is this file too (relay()): it hands what the pty
gives on through a socket, and writes what it is told."""
import array
import ctypes
import fcntl
import mmap
import os
import re
import select
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import termios
import threading
import time
import tty

import display
from display import MWT, WAIT, check, event

SHIFT, CTRL = 1, 4  # the modifiers' bits in a keymap of the usual rules
KEY = {"a": 30, "b": 48, "c": 46, "v": 47, "pgup": 104, "pgdn": 109, "home": 102, "end": 107,
       "insert": 110, "shift": 42, "x": 45, "y": 21}
LEFT, RIGHT, MIDDLE, SIDE = 0x110, 0x111, 0x112, 0x113
TEXT = "text/plain;charset=utf-8"


# ---- the program on the pty ------------------------------------------------

def relay(path):
    """Frames from the socket: a letter, a length and as many bytes. W writes them
    to the terminal, S stops reading the pty and R goes on, I has the pty raise
    signals for keys, Z asks for its size. To it: D and what the pty gave, Z and the
    size."""
    signal.signal(signal.SIGINT, signal.SIG_IGN)
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    tty.setraw(0)
    reading, buf = True, b""

    def send(kind, data):
        s.sendall(kind + struct.pack("=I", len(data)) + data)
    send(b"Z", fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))  # it is there, with this size
    while True:
        for fd in select.select([s, 0] if reading else [s], [], [])[0]:
            if fd == 0:
                send(b"D", os.read(0, 65536))
                continue
            got = s.recv(65536)
            if not got:
                return
            buf += got
        while len(buf) >= 5 and len(buf) >= 5 + struct.unpack_from("=I", buf, 1)[0]:
            n = struct.unpack_from("=I", buf, 1)[0]
            kind, data, buf = buf[:1], buf[5:5 + n], buf[5 + n:]
            if kind == b"W":
                while data:
                    data = data[os.write(1, data):]
            elif kind == b"I":
                a = termios.tcgetattr(0)
                a[3] |= termios.ISIG
                termios.tcsetattr(0, termios.TCSANOW, a)
            elif kind == b"Z":
                send(b"Z", fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))
            else:
                reading = kind == b"R"


# ---- the compositor -------------------------------------------------------

def fixed(v):
    return int(round(v * 256)) & 0xffffffff


def keymap(layout="us"):
    """A layout as text, from libxkbcommon, which mwt has too"""
    x = ctypes.CDLL("libxkbcommon.so.0")
    for f in ("xkb_context_new", "xkb_keymap_new_from_names", "xkb_keymap_get_as_string"):
        getattr(x, f).restype = ctypes.c_void_p
    names = (ctypes.c_char_p * 5)(b"evdev", b"pc105", layout.encode(), b"", b"")
    km = x.xkb_keymap_new_from_names(ctypes.c_void_p(x.xkb_context_new(0)), names, 0)
    return ctypes.string_at(x.xkb_keymap_get_as_string(ctypes.c_void_p(km), 1)) + b"\0"


class Seat(display.Compositor):
    """A compositor with a seat, a clipboard and a primary selection, and mwt with
    relay() in its window. What a method does to mwt it has taken when that
    returns."""

    globals = display.Compositor.globals + (
        ("wl_seat", 5), ("wl_data_device_manager", 3),
        ("zwp_primary_selection_device_manager_v1", 1))
    SEAT = 3  # its place among them, its name in the registry
    # by interface: the requests that make an object, with the word its id is in
    MAKES = {("wl_compositor", 0): "wl_surface", ("wl_seat", 0): "wl_pointer",
             ("wl_seat", 1): "wl_keyboard", ("wl_data_device_manager", 0): "wl_data_source",
             ("wl_data_device_manager", 1): "wl_data_device",
             ("zwp_primary_selection_device_manager_v1", 0): "primary_source",
             ("zwp_primary_selection_device_manager_v1", 1): "primary_device",
             # of tests/window.py, in a compositor told to have more
             ("zxdg_decoration_manager_v1", 1): "decoration",
             ("mwc_size_grid_manager_v1", 1): "size_grid",
             ("xdg_activation_v1", 1): "token"}
    ENDS = {("wl_seat", 3), ("wl_pointer", 1), ("wl_keyboard", 0), ("wl_data_source", 1),
            ("wl_data_device", 2), ("wl_data_offer", 2), ("primary_source", 1),
            ("primary_device", 1), ("primary_offer", 1), ("token", 4)}

    def __init__(self, tmp, without=(), more=(), args=(), env=None, first=None, early=None):
        """without, more: globals; args: for mwt before the command; env: beside the
        environment; first(self): what the first commit is answered with; early(self):
        called once the program runs, before a picture is waited for"""
        super().__init__(first or (lambda c: c.configure()))
        # a global left out keeps its place, under a name mwt does not know
        self.globals = [("none" if g in without else g, v) for g, v in self.globals] + list(more)
        self.log = []          # each request: the interface, "window" for its surface, the opcode, the body
        self.fds, self.inbuf = [], b""
        self.registry = None
        self.next_offer = 0xff000000
        self.pongs = set()
        self.frames = []       # callbacks asked for and not yet told
        self.deaf = False      # told so, it reads nothing of mwt's
        self.busy = False      # told so, it answers no frame callback by itself
        self.commits = 0       # of the window with a buffer
        self.attached = None
        self.held = None       # the buffer shown
        self.pool, self.picture = {}, {}  # pool: its mapping; buffer: pool, offset, w, h, stride
        self.mimes = {}        # source: what it offers
        self.selection = {"wl_data_device": None, "primary_device": None}  # source and serial
        self.sets = 0          # how often mwt set either
        self.received = []     # (offer, mime, fd) of each receive
        self.min_size = None
        self.typed, self.size_answer = b"", None
        self.relaybuf = b""
        self.serial = 100
        self.pressed = None    # the serial of the last button's event
        self.serial_key = None  # and of the last key pressed
        self.time = 1000
        path, prog = os.path.join(tmp, "wayland"), os.path.join(tmp, "relay")
        for p in (path, prog):
            if os.path.exists(p):
                os.unlink(p)
        self.listen = [socket.socket(socket.AF_UNIX) for _ in range(2)]
        for s, p in zip(self.listen, (path, prog)):
            s.bind(p)
            s.listen(1)
            s.settimeout(WAIT)
        e = dict(os.environ, XDG_RUNTIME_DIR=tmp, WAYLAND_DISPLAY="wayland", LC_ALL="C.UTF-8",
                 **(env or {}))
        e["ASAN_OPTIONS"] = ":".join(filter(None, (e.get("ASAN_OPTIONS"), "detect_leaks=0")))
        e.pop("WAYLAND_SOCKET", None)
        e.pop("WAYLAND_DEBUG", None)
        self.err = tempfile.TemporaryFile(dir=tmp)
        self.p = subprocess.Popen([MWT, "-g", "80x24", *args, sys.executable, os.path.abspath(__file__),
                                   "--relay", prog], env=e, stdin=subprocess.DEVNULL,
                                  stdout=subprocess.DEVNULL, stderr=self.err)
        self.conn = self.listen[0].accept()[0]
        self.prog = None
        self.until(lambda: select.select([self.listen[1]], [], [], 0)[0], "the program starts")
        self.prog = self.listen[1].accept()[0]
        self.until(lambda: self.size_answer, "the program's first size")
        self.size_start = self.size_answer[1], self.size_answer[0]
        if early:
            early(self)
        self.until(lambda: self.commits, "a first picture")
        self.sync()
        self.cols, self.rows, self.cw, self.ch = self.size()
        self.pad = (self.min_size[0] - self.cw) // 2

    # -- what mwt sends

    def request(self, obj, opcode, body):
        def word(i):
            return struct.unpack_from("=I", body, 4 * i)[0]

        def text():
            return body[4:4 + word(0) - 1].decode()
        kind = self.objects.get(obj)
        what = kind, opcode
        self.log.append(({self.toplevel: "xdg_toplevel", self.window: "window"}.get(obj, kind), opcode, body))
        out = b""
        if what in self.MAKES:
            self.objects[word(0)] = self.MAKES[what]
        elif what in self.ENDS:
            del self.objects[obj]
        elif what == ("wl_display", 1):
            self.registry = word(0)
        elif what == ("wl_registry", 0) and word(0) == self.SEAT:
            out = event(struct.unpack_from("=I", body, len(body) - 4)[0], 0, 3)
        elif what == ("wl_shm", 0):
            fd = self.fds.pop(0)
            self.pool[word(0)] = mmap.mmap(fd, word(1), prot=mmap.PROT_READ)
            os.close(fd)
        elif what == ("wl_shm_pool", 0):
            self.picture[word(0)] = self.pool[obj], word(1), word(2), word(3), word(4)
        elif what in (("wl_data_offer", 1), ("primary_offer", 0)):
            self.received.append((obj, text(), self.fds.pop(0)))
        elif what in (("wl_data_source", 0), ("primary_source", 0)):
            self.mimes.setdefault(obj, []).append(text())
        elif what in (("wl_data_device", 1), ("primary_device", 0)):
            self.selection[kind] = word(0), word(1)
            self.sets += 1
        elif what == ("xdg_wm_base", 3):
            self.pongs.add(word(0))
        elif obj == self.toplevel and opcode == 8:
            self.min_size = word(0), word(1)
        elif obj == self.window and opcode == 3:
            self.frames.append(word(0))
        elif obj == self.window and opcode == 1:
            self.attached = word(0)
        elif obj == self.window and opcode == 6 and self.surface is None:
            if self.attached:
                self.commits += 1
                if self.held not in (None, self.attached):
                    out += event(self.held, 0)
                self.held, self.attached = self.attached, None
            if not self.busy:
                out += self.frames_done()
        return super().request(obj, opcode, body) + out

    def frames_done(self):
        """What tells the callbacks asked for so far, which are then told"""
        out = b"".join(event(f, 0, 0) + event(1, 1, f) for f in self.frames)
        self.frames = []
        return out

    def pump(self, timeout):
        """What came of mwt and of the program, waited for that long"""
        for s in select.select([x for x in (None if self.deaf else self.conn, self.prog) if x], [], [], timeout)[0]:
            if s is self.prog:
                self.relaybuf += s.recv(1 << 20)
                while len(self.relaybuf) >= 5:
                    n = struct.unpack_from("=I", self.relaybuf, 1)[0]
                    if len(self.relaybuf) < 5 + n:
                        break
                    kind, data = self.relaybuf[:1], self.relaybuf[5:5 + n]
                    self.relaybuf = self.relaybuf[5 + n:]
                    if kind == b"D":
                        self.typed += data
                    else:
                        self.size_answer = struct.unpack("=4H", data)
                continue
            data, anc, _, _ = s.recvmsg(65536, socket.CMSG_SPACE(28 * 4))
            if not data:
                raise EOFError("mwt hung up: " + self.stderr())
            for _, _, fds in anc:
                self.fds += array.array("i", fds[:len(fds) // 4 * 4])
            self.inbuf += data
            out = b""
            while len(self.inbuf) >= 8:
                obj, head = struct.unpack_from("=II", self.inbuf)
                if len(self.inbuf) < head >> 16:
                    break
                body, self.inbuf = self.inbuf[8:head >> 16], self.inbuf[head >> 16:]
                out += self.request(obj, head & 0xffff, body)
            self.conn.sendall(out)

    def until(self, cond, what, wait=WAIT):
        """Whether it came about in that time; without what a miss is no failure"""
        end = time.monotonic() + wait
        while not cond():
            left = end - time.monotonic()
            if left <= 0:
                if what:
                    raise TimeoutError(f"{what}: not in {wait} s; {self.stderr()}")
                return False
            self.pump(min(left, 0.05))
        return True

    def stderr(self):
        self.err.seek(0)
        return self.err.read().decode(errors="replace")

    # -- to mwt

    def send(self, data, fd=None):
        if fd is None:
            self.conn.sendall(data)
        else:
            socket.send_fds(self.conn, [data], [fd])

    def obj(self, kind):
        """The one object of a kind there is, or None"""
        got = [o for o, k in self.objects.items() if k == kind]
        assert len(got) < 2, f"{len(got)} of {kind}"
        return got[0] if got else None

    def taken(self):
        """mwt has taken what was sent"""
        self.serial += 1
        n = self.serial
        self.send(event(self.obj("xdg_wm_base"), 0, n))
        self.until(lambda: n in self.pongs, "an answer to a ping")

    def tell(self, kind, data=b""):
        self.prog.sendall(kind + struct.pack("=I", len(data)) + data)

    def sync(self):
        """The bytes the program got since the last, whole: mwt has taken what was
        sent, and what it wrote for that stands before the answer to a DSR"""
        self.taken()
        return self.answered(b"")

    def answered(self, data):
        """Output of the program and a DSR behind it, which mwt has answered, with
        nothing asked of its side towards the compositor: the bytes before the
        answer. A key that repeats has more behind it, which stay."""
        self.tell(b"W", data + b"\033[5n")
        self.until(lambda: b"\033[0n" in self.typed, "an answer to DSR")
        got, _, self.typed = self.typed.partition(b"\033[0n")
        return got

    def say(self, data):
        """Output of the program, which mwt has taken"""
        self.tell(b"W", data if isinstance(data, bytes) else data.encode())
        self.sync()

    def size(self):
        """Columns, rows and a cell's pixels as the program has them"""
        self.size_answer = None
        self.tell(b"Z")
        self.until(lambda: self.size_answer, "the pty's size")
        rows, cols, x, y = self.size_answer
        return cols, rows, x // cols, y // rows

    def next(self):
        self.serial += 1
        self.time += 1
        return self.serial

    # -- the keyboard

    def give_keymap(self, text=None, fmt=1):
        text = keymap() if text is None else text
        with tempfile.TemporaryFile() as f:
            f.write(text)
            f.flush()
            self.send(event(self.obj("wl_keyboard"), 0, fmt, len(text)), f.fileno())
        self.taken()

    def focus(self, on=True):
        kb = self.obj("wl_keyboard")
        self.send(event(kb, 1, self.next(), self.window, 0) if on else event(kb, 2, self.next(), self.window))
        self.taken()

    def mods(self, dep=0):
        self.send(event(self.obj("wl_keyboard"), 4, self.next(), dep, 0, 0, 0))

    def repeat(self, rate, delay):
        self.send(event(self.obj("wl_keyboard"), 5, rate, delay))

    def key(self, name, down):
        serial = self.next()
        if down:
            self.serial_key = serial
        self.send(event(self.obj("wl_keyboard"), 3, serial, self.time, KEY[name], int(down)))

    def tap(self, name, mods=0):
        self.mods(mods)
        self.key(name, True)
        self.key(name, False)
        self.mods(0)
        self.taken()

    # -- the pointer

    def at(self, col, row):
        """The middle of a cell in the window"""
        return self.pad + (col + 0.5) * self.cw, self.pad + (row + 0.5) * self.ch

    def enter(self, col, row):
        x, y = self.at(col, row)
        self.send(event(self.obj("wl_pointer"), 0, self.next(), self.window, fixed(x), fixed(y))
                  + event(self.obj("wl_pointer"), 5))

    def leave(self):
        self.send(event(self.obj("wl_pointer"), 1, self.next(), self.window)
                  + event(self.obj("wl_pointer"), 5))
        self.taken()

    def move_px(self, x, y):
        self.next()
        self.send(event(self.obj("wl_pointer"), 2, self.time, fixed(x), fixed(y))
                  + event(self.obj("wl_pointer"), 5))

    def move(self, col, row):
        self.move_px(*self.at(col, row))

    def button(self, b, down, ms=1000):
        """ms after the event before: no double click unless less is said"""
        self.time += ms
        self.pressed = self.next()
        self.send(event(self.obj("wl_pointer"), 3, self.pressed, self.time, b, int(down))
                  + event(self.obj("wl_pointer"), 5))

    def click(self, b, ms=1000):
        self.button(b, True, ms)
        self.button(b, False, 1)

    def finger(self, pixels, stop=False):
        """A touchpad: pixels alone in a frame, and the finger taken off with them"""
        p = self.obj("wl_pointer")
        self.next()
        self.send(event(p, 4, self.time, 0, fixed(pixels))
                  + (event(p, 7, self.time, 0) if stop else b"") + event(p, 5))

    def wheel(self, notches, axis=0):
        """As wlroots sends a notch: the count, then 15 pixels"""
        p = self.obj("wl_pointer")
        self.next()
        self.send(event(p, 8, axis, notches & 0xffffffff)
                  + event(p, 4, self.time, axis, fixed(15 * notches)) + event(p, 5))

    def drag(self, a, b):
        """A selection from cell to cell, let go"""
        self.move(*a)
        self.button(LEFT, True)
        self.move(*b)
        self.button(LEFT, False, 1)
        self.taken()

    # -- the clipboard

    def copied(self, dev, mime=TEXT):
        """The text the source set last on a device gives, None without one"""
        self.taken()
        src = self.selection[dev] and self.selection[dev][0]
        if not src or src not in self.objects:
            return None
        r, w = os.pipe()
        op = 1 if dev == "wl_data_device" else 0
        self.send(event(src, op, mime), w)
        os.close(w)
        self.taken()
        out = b""
        while True:
            assert select.select([r], [], [], WAIT)[0], "no end to a copy"
            got = os.read(r, 65536)
            if not got:
                os.close(r)
                return out
            out += got
            self.taken()  # the rest comes from the event loop

    def offer(self, dev, mimes, how="selection"):
        """A new offer of another client's on a device: its object"""
        o = self.next_offer
        self.next_offer += 1
        d = self.obj(dev)
        primary = dev == "primary_device"
        self.objects[o] = "primary_offer" if primary else "wl_data_offer"
        out = event(d, 0, o) + b"".join(event(o, 0, m) for m in mimes)
        if how == "selection":
            out += event(d, 1 if primary else 5, o)
        elif how == "drag":
            out += event(d, 1, self.next(), self.window, 0, 0, o)
        self.send(out)
        self.taken()
        return o

    def give(self, data):
        """data to the last receive, whole, and its end"""
        fd = self.received.pop()[2]
        os.set_blocking(fd, False)
        while data:
            self.pump(0)
            try:
                data = data[os.write(fd, data[:1 << 20]):]
            except BlockingIOError:
                select.select([], [fd], [], 0.05)
        os.close(fd)

    # -- the picture

    def pixel(self, col, row, middle=False):
        """What the window shows near the corner of a cell, or in its middle"""
        mem, off, _, _, stride = self.picture[self.held]
        x, y = self.pad + col * self.cw + 1, self.pad + row * self.ch + 1
        if middle:
            x, y = map(int, self.at(col, row))
        return struct.unpack_from("=I", mem, off + y * stride + 4 * x)[0] & 0xffffff

    def end(self):
        """mwt's exit code, its window closed"""
        self.send(event(self.toplevel, 1))
        try:
            while True:
                self.pump(0.05)
        except (EOFError, OSError):
            pass
        code = self.p.wait(WAIT)
        self.close()
        return code

    def close(self):
        if self.p.poll() is None:
            self.p.kill()
            self.p.wait()
        for s in self.listen + [self.conn, self.prog]:
            if s:
                s.close()
        self.err.close()


# ---- what holds ------------------------------------------------------------

def keys(tmp):
    s = Seat(tmp)
    s.focus()
    s.tap("a")
    check(s.sync() == b"", "a key before there is a keymap: nothing", "")
    s.give_keymap(b"no keymap\0")
    s.tap("a")
    check(s.sync() == b"", "KEYBOARD1: nor with one that does not compile", "")
    s.give_keymap()
    s.tap("a")
    s.tap("b", SHIFT)
    got = s.sync()
    check(got == b"aB", "keys go to the program, with the modifiers in effect", got)
    s.give_keymap(b"no keymap\0")
    s.tap("a")
    got = s.sync()
    check(got == b"a", "KEYBOARD1: a keymap that does not compile leaves the one before", got)

    # INPUT2
    s.mods(SHIFT)
    s.focus(False)
    s.focus()
    s.key("a", True)
    s.key("a", False)
    got = s.sync()
    check(got == b"a", "INPUT2: Shift let go of elsewhere does not count", got)

    s.say("\033[?1004h")
    s.focus(False)
    s.focus()
    got = s.sync()
    check(got == b"\033[O\033[I", "KEYBOARD2: in mode 1004 the focus going and coming is reported", got)
    s.focus(False)
    s.send(event(s.obj("wl_seat"), 0, 1))  # the keyboard goes
    s.taken()
    got = s.sync()
    check(got == b"\033[O" and not s.obj("wl_keyboard"), "KEYBOARD2: a keyboard that goes without the focus reports nothing more", got)
    s.send(event(s.obj("wl_seat"), 0, 3))
    s.taken()
    s.focus()
    s.sync()
    s.send(event(s.obj("wl_seat"), 0, 1))
    s.taken()
    got = s.sync()
    check(got == b"\033[O", "one that goes with the focus takes it along", got)
    s.end()


def seats(tmp):
    """The seat's devices, asked for once and let go of whole"""
    s = Seat(tmp)
    s.give_keymap()
    s.focus()

    def held():
        s.taken()
        with open(f"/proc/{s.p.pid}/maps", encoding="utf-8") as f:
            return len(os.listdir(f"/proc/{s.p.pid}/fd")), len(f.readlines())
    for _ in range(3):  # what xkbcommon keeps of one it keeps no more of after
        s.give_keymap()
    before = held()
    big = keymap() + bytes(1 << 20)  # its mapping is of its own
    for _ in range(20):
        s.give_keymap(big)
    after = held()
    check(after[0] == before[0] and after[1] < before[1] + 10, "a keymap's file and mapping are let go of",
          (before, after))

    for _ in range(5):
        s.give_keymap(keymap("de"), fmt=0)
    after = held()
    s.tap("y")
    typed = s.sync()
    check(after[0] == before[0] and typed == b"y", "one of another format is let go of, and changes nothing",
          (before, after, typed))

    s.send(event(s.obj("wl_seat"), 0, 3))  # as before
    s.taken()
    s.send(event(s.registry, 0, 99, "wl_seat", 5) + event(s.registry, 1, 98))
    s.taken()
    s.taken()
    got = sorted(k for k in s.objects.values() if k in ("wl_seat", "wl_keyboard", "wl_pointer"))
    s.tap("a")
    typed = s.sync()
    check(got == ["wl_keyboard", "wl_pointer", "wl_seat"] and typed == b"a",
          "the same capabilities again, a second seat and a global gone change nothing", (got, typed))
    s.end()


def repeats(tmp):
    """A key held, and what ends its repeat"""
    s = Seat(tmp)
    s.give_keymap()
    s.focus()

    def count(seconds):
        s.until(lambda: False, None, seconds)
        return s.sync()

    def some(what, n=4):
        s.until(lambda: len(s.typed) >= n, what)
    s.repeat(100, 50)
    s.mods(0)
    s.key("a", True)
    some("a key held repeats")
    s.key("b", True)
    s.taken()
    s.sync()
    some("the key pressed last repeats")
    got = s.sync()
    check(set(got) == {ord("b")}, "KEYBOARD4: the key pressed last repeats, no other", got)
    s.key("a", False)
    s.taken()
    s.sync()
    some("letting go of another key leaves it")
    check(True, "letting go of another key leaves the repeat", "")
    s.key("shift", True)
    s.taken()
    s.sync()
    some("a key that does not repeat leaves it")
    check(True, "a press of a key that does not repeat leaves it too", "")
    s.key("b", False)
    s.taken()
    s.sync()
    got = count(0.2)
    check(got == b"", "KEYBOARD4: letting go of the key ends it", got)
    s.key("shift", False)

    s.key("a", True)
    some("a key held repeats")
    s.focus(False)
    s.sync()
    got = count(0.2)
    check(got == b"", "so does the focus going", got)
    s.focus()

    s.key("a", True)
    some("a key held repeats")
    s.repeat(0, 50)
    s.taken()
    s.sync()
    s.key("b", True)
    got = count(0.2)
    check(got == b"b", "KEYBOARD5: a rate of 0 ends the repeat that runs", got)
    s.key("a", False)
    s.key("b", False)
    s.key("a", True)
    got = count(0.2)
    check(got == b"a", "KEYBOARD3: a rate of 0: once", got)
    s.key("a", False)

    s.repeat(100, 60000)
    s.key("a", True)
    got = count(0.9)
    check(got == b"a", "KEYBOARD3: nothing before the delay is over", got)
    s.key("a", False)

    s.repeat(100, 0)
    s.key("a", True)
    some("a delay of 0 repeats", 3)
    check(True, "a delay of 0 repeats", "")
    s.send(event(s.obj("wl_seat"), 0, 1))  # held as the keyboard goes
    s.taken()
    s.sync()
    got = count(0.2)
    check(got == b"", "the keyboard going ends it", got)
    s.end()


def lines(s, n):
    s.say("\033[H\033[2J" + "\r\n".join(f"line{i:03d}" for i in range(n)))


def view(tmp):
    """The shortcuts and the wheel that move the view, told by what is copied from
    its first row"""
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.enter(0, 0)
    n = 3 * s.rows
    lines(s, n)
    first = n - s.rows

    def top():
        s.drag((0, 0), (6, 0))
        return int(s.copied("primary_device")[4:])
    check(top() == first, "the view is on the screen", "")
    s.tap("pgup", SHIFT)
    got = top()
    check(got == first - (s.rows - 1), "Shift+PgUp: a page less a row back", got)
    s.tap("pgdn", SHIFT)
    got = top()
    check(got == first, "Shift+PgDn: and forward", got)
    s.tap("home", SHIFT)
    got = top()
    check(got == 0, "Shift+Home: the history's first row", got)
    s.tap("end", SHIFT)
    got = top()
    check(got == first, "Shift+End: the screen", got)
    s.wheel(-1)
    got = top()
    check(got == first - 3, "a notch of the wheel: 3 rows", got)
    s.mods(SHIFT)
    s.wheel(-1)
    s.mods(0)
    got = top()
    check(got == first - 3 - (s.rows - 1), "with Shift: a page less a row", got)
    s.sync()
    s.tap("a")
    got = s.sync(), top()
    check(got == (b"a", first), "a key for the program brings the screen back", got)
    s.say("\033[?1049h")
    s.sync()
    s.wheel(1)
    got = s.sync()
    check(got == b"\033[B" * 3, "INPUT27: on the alternate screen the wheel is arrow keys", got)
    s.end()


def seam(tmp):
    """What mwt.c makes of the callbacks of pointer.h and keyboard.h, which
    test_pointer and test_keyboard only see called"""
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.enter(0, 0)
    lines(s, 3 * s.rows)

    def top():
        s.drag((0, 0), (6, 0))
        return int(s.copied("primary_device")[4:])

    def drawn(what, get, was):
        """The picture is another there than it was, with nothing else to draw it"""
        got = s.until(lambda: get() != was, None, 2)
        check(got, what, hex(get()))

    def still():
        """No picture is under way: the one shown stays"""
        n = None
        while n != s.commits:
            n = s.commits
            s.until(lambda: False, None, 0.1)

    s.wheel(-1)
    up = top()
    check(up == 2 * s.rows - 3, "the view is up in the history", up)
    s.say("\033[?1004h")
    s.focus(False)
    s.focus()
    got = s.sync(), top()
    check(got == (b"\033[O\033[I", up), "a report of the focus leaves the view", got)
    s.say("\033[?1004l\033[?1000;1006h")
    s.click(LEFT)
    got = s.sync()
    s.say("\033[?1000l")
    check(got == b"\033[<0;7;1M\033[<0;7;1m" and top() == up, "a report of the mouse leaves the view", got)

    s.finger(-6)
    s.finger(-6)
    got = top()
    check(got == up - 3, "INPUT29: a touchpad's pixels are a step at touchpad_step", got)
    s.finger(-6, stop=True)
    s.finger(-6)
    got = top()
    check(got == up - 3, "INPUT31: the finger taken off ends what is left of one", got)

    s.tap("end", SHIFT)
    s.say("\033[2J\033[H")  # the cursor alone, on the first cell
    s.move(5, 3)
    still()
    was = s.pixel(5, 3)
    s.button(LEFT, True)
    s.move(8, 3)
    s.button(LEFT, False)
    drawn("a selection made is drawn", lambda: s.pixel(6, 3), was)
    still()
    was = s.pixel(0, 0, True)
    s.focus(False)
    drawn("the cursor is another without the focus", lambda: s.pixel(0, 0, True), was)
    still()
    out = s.pixel(0, 0, True)
    s.focus()
    drawn("and another with it", lambda: s.pixel(0, 0, True), out)
    check(s.pixel(0, 0, True) == was, "the one from before", hex(was))
    s.end()


def zoom(tmp):
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    w, h = 900, 600
    s.send(s.configure(w, h))
    s.taken()
    before = s.size()
    s.tap("pgup", SHIFT | CTRL)
    big = s.size()
    check(big[2] >= before[2] and big[3] > before[3] and big[1] < before[1],
          "Ctrl+Shift+PgUp: larger cells and the grid for them at once", f"{before} {big}")
    s.tap("home", SHIFT | CTRL)
    got = s.size()
    check(got == before, "Ctrl+Shift+Home: as at the start", got)
    s.end()

    # Few large cells, and half of one to spare: a step keeps the grid, and still the
    # program is told the cells' pixels and the picture is drawn in the new ones
    s = Seat(tmp, args=("-f", "monospace:size=60", "-g", "4x2"))
    s.give_keymap()
    s.focus()
    s.say("ab")
    cols, rows, cw, ch = s.size()
    s.send(s.configure(2 * s.pad + 4 * cw + cw // 2, 2 * s.pad + 2 * ch + ch // 2))
    s.taken()
    s.size()

    def shown():
        mem, off, w, h, stride = s.picture[s.held]
        return b"".join(mem[off + y * stride:off + y * stride + 4 * w] for y in range(h))
    old = shown()
    s.tap("pgdn", SHIFT | CTRL)
    got = s.size()
    check(got[:2] == (cols, rows) and got[3] < ch, "a zoom that keeps the grid tells the cells' pixels", f"{got} {ch}")
    check(s.until(lambda: shown() != old, "", 1), "and draws the picture in the new cells", got)
    s.end()


def mouse(tmp):
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.say("\033[?1002;1006h")
    s.enter(1, 1)
    s.button(LEFT, True)
    s.move(3, 2)
    x, y = s.at(3, 2)
    s.move_px(x + 1, y)
    s.button(LEFT, False)
    s.move(5, 5)
    s.wheel(1)
    s.wheel(1, 1)
    got = s.sync()
    want = (b"\033[<0;2;2M\033[<32;4;3M\033[<0;4;3m\033[<65;6;6M\033[<67;6;6M\033[<67;6;6m")
    check(got == want, "the program's mouse: buttons, a drag by cells, the wheel, sideways with its release", got)
    s.mods(CTRL)
    s.button(SIDE, True)
    s.mods(0)
    s.button(SIDE, False)
    got = s.sync()
    check(got == b"\033[<144;6;6M\033[<128;6;6m", "a side button, with the modifiers", got)

    # no release comes for what is held as the pointer goes
    s.button(LEFT, True)
    s.button(RIGHT, True)
    s.leave()
    got = s.sync()
    check(got == b"\033[<0;6;6M\033[<2;6;6M\033[<0;6;6m\033[<2;6;6m",
          "POINTER1: the pointer leaves with buttons down: they are let go", got)
    s.enter(2, 2)
    s.button(LEFT, False)
    got = s.sync()
    check(got == b"", "and not a second time by a release that comes after all", got)
    s.button(LEFT, True)
    s.send(event(s.obj("wl_seat"), 0, 2))
    s.taken()
    got = s.sync()
    check(got == b"\033[<0;3;3M\033[<0;3;3m" and not s.obj("wl_pointer"), "and so when the pointer goes", got)
    s.send(event(s.obj("wl_seat"), 0, 3))
    s.taken()

    # the cell under a pointer that rests, in a window made smaller
    s.enter(s.cols - 1, s.rows - 1)
    s.send(s.configure(20 * s.cw + 2 * s.pad, 5 * s.ch + 2 * s.pad))
    s.taken()
    s.button(LEFT, True)
    s.button(LEFT, False)
    got = s.sync()
    check(got == b"\033[<0;20;5M\033[<0;20;5m", "POINTER2: a smaller window clamps the cell of a pointer at rest", got)
    s.end()


def select_text(tmp):
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.enter(0, 0)
    s.say("\033[Hone two\r\nthree four")
    s.drag((0, 0), (6, 0))
    src, serial = s.selection["primary_device"]
    got = s.copied("primary_device")
    check(got == b"one two" and s.mimes[src][0] == TEXT and serial == s.pressed,
          "a selection dragged goes to the primary selection, with its release's serial", f"{got} {serial} {s.pressed}")
    s.mods(SHIFT)
    s.move(4, 1)
    s.click(LEFT)
    s.mods(0)
    got = s.copied("primary_device")
    check(got == b"one two\nthree", "SEL13: Shift and the left button extend it", got)
    s.move(7, 1)
    s.click(LEFT)
    s.click(LEFT, 50)
    got = s.copied("primary_device")
    check(got == b"four", "a double click takes a word", got)
    s.click(LEFT, 50)
    got = s.copied("primary_device")
    check(got == b"three four", "and a third the line", got)

    # SEL18
    n = s.sets
    s.say("\033[2;1Hx")
    s.tap("c", SHIFT | CTRL)
    got = s.copied("primary_device"), s.sets - n
    check(got == (b"three four", 0), "SEL18: output in it ends it, the primary selection keeps it", got)

    # a drag as the pointer leaves
    s.move(0, 0)
    s.button(LEFT, True)
    s.move(2, 0)
    s.leave()
    got = s.copied("primary_device")
    check(got == b"one", "POINTER1: a drag ends as the pointer leaves, and is copied", got)
    s.enter(0, 0)
    s.button(LEFT, True)
    s.move(2, 0)
    s.focus()
    serial = s.serial - 1  # focus() asked for a pong after it
    s.leave()
    got = s.selection["primary_device"][1]
    check(got == serial, "a copy no key or button made has the serial of the focus, the last there was", (got, serial))
    s.enter(5, 0)
    s.move(6, 0)
    s.tap("c", SHIFT | CTRL)
    got = s.copied("wl_data_device")
    check(got == b"one", "and its return drags no further", got)
    s.tap("a", SHIFT | CTRL)
    got = s.copied("primary_device")
    check(got == b"one two\nxhree four", "Ctrl+Shift+A: all of it, to the primary selection", got)

    # INPUT33
    lines(s, 3 * s.rows)
    s.move(0, 2)
    s.button(LEFT, True)
    s.move_px(s.at(0, 0)[0], -5)
    s.taken()
    s.until(lambda: False, None, 0.3)
    s.button(LEFT, False)
    s.taken()
    got = s.copied("primary_device").split()
    first = 2 * s.rows
    # the drag began at the first cell, which is then its last
    check(int(got[0][4:]) < first and got[-1] == b"l" and len(got) == first + 2 - int(got[0][4:]) + 1,
          "POINTER5: a drag held above the text goes on into the history", got)
    s.end()


def select_scrolled(tmp):
    """SEL16, SEL19: a selection goes with its lines as the output scrolls them"""
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.enter(0, 0)
    for out, name, what in ((b"\033[2;5r\033[5;1H\n", "one", "in place"),
                            (b"\033[1;3r\033[3;1H\n", "two", "as what is above goes into the history")):
        s.say("\033[r\033[2J\033[H" + "\r\n".join(f"{name}-{i}" for i in range(6)))
        s.drag((0, 3), (4, 3))
        s.say(out)
        s.tap("c", SHIFT | CTRL)
        got = s.copied("wl_data_device")
        check(got == name.encode() + b"-3", f"SEL16, SEL19: selected text moved {what} stays selected", got)
    s.end()


def clipboard(tmp):
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.enter(0, 0)
    for dev, paste in (("wl_data_device", lambda: s.tap("v", SHIFT | CTRL)),
                       ("primary_device", lambda: s.tap("insert", SHIFT)),
                       ("primary_device", lambda: (s.click(MIDDLE), s.taken()))):
        paste()
        got = s.sync(), len(s.received)
        check(got == (b"", 0), f"{dev}: nothing to paste", got)
        s.offer(dev, ["image/png"])
        paste()
        got = s.sync(), len(s.received)
        check(got == (b"", 0), f"{dev}: nothing mwt takes", got)
        o = s.offer(dev, ["TEXT", "image/png", TEXT, "text/plain"])
        paste()
        got = [r[:2] for r in s.received]
        check(got == [(o, TEXT)], f"BOARD4: {dev}: the best of the types is asked for", got)
        if not got:
            continue
        s.give(b"von dort\n")
        s.until(lambda: s.typed, "the paste")
        got = s.sync()
        check(got == b"von dort\r", f"{dev}: a paste", got)
        s.offer(dev, [TEXT])
        check(o not in s.objects, f"BOARD5: {dev}: the offer before is destroyed", "")
        s.send(event(s.obj(dev), 1 if dev == "primary_device" else 5, 0))
        s.taken()
        paste()
        got = s.sync(), len(s.received), [k for k in s.objects.values() if k.endswith("_offer")]
        check(got == (b"", 0, []), f"{dev}: and the last, once there is none", got)

    # nothing but blanks is no copy
    n = s.sets
    s.drag((20, 5), (30, 5))
    s.tap("c", SHIFT | CTRL)
    check(s.sets == n, "BOARD2: an empty text changes nothing", s.sets - n)

    # its own copy
    s.say("\033[Hown")
    s.drag((0, 0), (2, 0))
    s.tap("c", SHIFT | CTRL)
    clip, prim = s.selection["wl_data_device"], s.selection["primary_device"]
    check(clip and s.copied("wl_data_device") == b"own" and clip[1] == s.serial_key and s.mimes[clip[0]] == s.mimes[prim[0]],
          "BOARD2: Ctrl+Shift+C copies it, in the types of the primary selection", clip)
    s.say("\033[?2004h")
    s.tap("v", SHIFT | CTRL)
    s.click(MIDDLE)
    got = s.sync(), len(s.received)
    check(got == (b"\033[200~own\033[201~" * 2, 0), "BOARD4: mwt's own text is pasted without asking anyone", got)
    s.drag((0, 0), (1, 0))
    s.tap("c", SHIFT | CTRL)
    got = clip[0] in s.objects, prim[0] in s.objects, s.copied("wl_data_device"), s.copied("primary_device")
    check(got == (False, False, b"ow", b"ow"), "BOARD2: a new copy takes the place of the source before", got)
    # the compositor offers mwt its own copy as it does any other client's
    o = s.offer("wl_data_device", [TEXT])
    s.offer("primary_device", [TEXT])
    s.sync()
    s.tap("v", SHIFT | CTRL)
    s.click(MIDDLE)
    got = s.sync(), len(s.received)
    check(got == (b"\033[200~ow\033[201~" * 2, 0), "BOARD4: its own copy counts before an offer of it", got)
    s.send(event(s.selection["wl_data_device"][0], 2) + event(s.selection["primary_device"][0], 1))
    s.taken()
    s.tap("v", SHIFT | CTRL)
    got = [r[0] for r in s.received], [k for k in s.objects.values() if k.endswith("_source")]
    check(got == ([o], []), "a source cancelled is destroyed, and the paste is the new one's", got)
    s.received.clear()

    # drag and drop is not taken, and not kept
    a = s.offer("wl_data_device", [TEXT], "drag")
    b = s.offer("wl_data_device", [TEXT], "drag")
    got = a in s.objects, b in s.objects
    s.send(event(s.obj("wl_data_device"), 2))
    s.taken()
    check(got == (False, True) and b not in s.objects, "BOARD5: what is dragged over the window is let go of", got)

    # MWT1, BOARD1
    s.tap("c", SHIFT | CTRL)
    s.offer("wl_data_device", [TEXT])
    s.offer("primary_device", [TEXT])
    s.offer("wl_data_device", [TEXT], "drag")
    s.send(event(s.registry, 1, s.SEAT))
    s.taken()
    left = [k for k in s.objects.values() if "seat" in k or "device" in k and "manager" not in k
            or k.endswith("_offer") or k in ("wl_pointer", "wl_keyboard")]
    check(not left, "MWT1, BOARD1: a seat that goes takes all of it along", left)
    # and a manager of each behind it, which is no reason to ask again
    s.send(event(s.registry, 0, s.SEAT, "wl_seat", 5)
           + b"".join(event(s.registry, 0, 4 + i, *s.globals[4 + i]) for i in range(2)))
    s.taken()
    s.taken()
    got = [k for k in s.objects.values() if "device" in k and "manager" not in k]
    check(sorted(got) == ["primary_device", "wl_data_device"], "MWT1: and the next one's devices are asked for once", got)
    s.focus()
    s.sync()
    s.tap("v", SHIFT | CTRL)
    s.tap("insert", SHIFT)
    got = s.sync(), len(s.received)
    check(got == (b"\033[200~ow\033[201~", 0), "BOARD1: what mwt copied is still its own, an offer is gone", got)
    s.end()


def no_clipboard(tmp):
    """A compositor without the managers: nothing to copy to, nothing to paste"""
    s = Seat(tmp, without=("wl_data_device_manager", "zwp_primary_selection_device_manager_v1"))
    s.give_keymap()
    s.focus()
    s.enter(0, 0)
    s.say("\033[Hown")
    s.drag((0, 0), (2, 0))
    s.tap("c", SHIFT | CTRL)
    s.tap("v", SHIFT | CTRL)
    s.click(MIDDLE)
    s.tap("a")
    got = s.sync(), s.sets
    check(got == (b"a", 0), "BOARD2: without a clipboard a copy and a paste do nothing", got)
    s.end()


def one_of_two(tmp):
    """A compositor with one of the managers: that one works"""
    for dev, other in (("wl_data_device", "zwp_primary_selection_device_manager_v1"),
                       ("primary_device", "wl_data_device_manager")):
        s = Seat(tmp, without=(other,))
        s.give_keymap()
        s.focus()
        s.enter(0, 0)
        s.say("\033[Hown")
        s.drag((0, 0), (2, 0))
        s.tap("c", SHIFT | CTRL)
        got = s.copied(dev), s.sets
        check(got == (b"own", 1), f"MWT1: {dev} without the other", got)
        s.end()


def pastes(tmp):
    """MWT3, SHELL's paste dropped for a signal"""
    s = Seat(tmp)
    s.give_keymap()
    s.focus()
    s.tell(b"I")
    s.offer("wl_data_device", [TEXT])
    s.tell(b"S")
    s.taken()
    time.sleep(0.05)  # the program has stopped reading: no answer of it can say so

    def paste(n):
        s.tap("v", SHIFT | CTRL)
        s.until(lambda: s.received, "a receive")
        s.give(b"x" * n)
        s.taken()
        s.taken()
    big = 33 << 20
    paste(big)
    paste(big)
    s.until(lambda: "paste dropped" in s.stderr(), None, 3)
    got = s.stderr()
    check("paste dropped: 64 MiB would wait" in got, "MWT3: a second 33 MiB to a program that does not read is dropped", got)
    s.tap("c", CTRL)
    s.tell(b"R")
    s.until(lambda: False, None, 0.3)
    got = len(s.sync())
    check(got < 1 << 20, "Ctrl+C goes before the paste the program did not read, which is dropped", got)
    s.end()


def synchronized(tmp):
    """MWT2: the picture at a reset goes out though the mode is set again behind it,
    and a second ends the mode"""
    s = Seat(tmp)
    s.until(lambda: not s.frames, "")
    n = s.commits
    start = time.monotonic()
    s.tell(b"W", b"\033[?2026h\033[41m\033[2J\033[?2026l\033[?2026h\033[42m\033[2J")
    s.until(lambda: s.commits > n, "MWT2: a picture", 5)
    red = s.pixel(3, 3)
    check(red >> 16 > (red >> 8 & 0xff), "MWT2: the picture finished is the one drawn", hex(red))
    s.until(lambda: s.commits > n + 1, "FRAME6: a picture once the mode ends", 5)
    took = time.monotonic() - start
    green = s.pixel(3, 3)
    check(green >> 8 & 0xff > green >> 16, "FRAME6: a second later the one not finished", hex(green))
    check(took > 0.9, "FRAME6: and not sooner", took)
    s.end()


def set_anew(tmp):
    """FRAME6: the second of 2026 runs out as the program sets the mode anew: that hold
    is a second of its own. mwt stands still until it has both to read at once, the
    output before the timer."""
    s = Seat(tmp)
    s.until(lambda: not s.frames, "")
    s.answered(b"\033[?2026h\033[41m\033[2J")
    s.sync()  # that read is over: the timer runs
    n = s.commits
    os.kill(s.p.pid, signal.SIGSTOP)
    s.tell(b"W", b"\033[?2026l\033[?2026h\033[42m\033[2J")
    time.sleep(1.2)  # longer than the hold
    start = time.monotonic()
    os.kill(s.p.pid, signal.SIGCONT)
    s.until(lambda: s.commits > n, "the picture finished", 5)
    s.until(lambda: s.commits > n + 1, "FRAME6: a picture once the mode set anew ends", 5)
    took = time.monotonic() - start
    check(took > 0.9, "FRAME6: a second after it was set anew, not with the one before", took)
    s.end()


def no_timer(tmp):
    """MWT2: without a timerfd there is no 2026 from the start, and DECRQM says so
    (VT21): a hold that nothing ends would freeze the window. Nor is there any after
    the first that could not be set (FRAME6)."""
    for env, want in (None, b"2"), (preload(tmp, "failtimerfd"), b"4"):
        s = Seat(tmp, env=env) if env else Seat(tmp)
        got = s.answered(b"\033[?2026$p")
        check(got == b"\033[?2026;" + want + b"$y", "MWT2: 2026 %s a timer" % ("without" if env else "with"), got)
        s.end()
    s = Seat(tmp, env={**preload(tmp, "failtimerfd"), "FAILTIMERFD": "settime"})
    n = s.commits
    s.say(b"\033[?2026h\033[41m\033[2J")
    s.until(lambda: s.commits > n, "a picture, as nothing would end the hold")  # that read is over
    got = s.answered(b"\033[?2026h\033[?2026$p")
    check(got == b"\033[?2026;4$y", "MWT2: 2026 after a timer that could not be set", got)
    s.end()


def colors(tmp):
    """The colors of config.h, as a program is told them: OSC 4, 10, 11 and 12.
    The cursor's is told from the text's only where config.h has two: test_look has
    colors of its own (LOOK15)."""
    with open(os.path.join(display.HERE, "..", "config.h"), encoding="utf-8") as f:
        config = f.read()

    def told(c):
        return b"rgb:" + b"/".join(b"%02x%02x" % (v, v) for v in c.to_bytes(3, "big"))

    asked = [(b"%d" % n, int(re.search(r"color_%s = 0x([0-9a-fA-F]{6});" % name, config).group(1), 16))
             for n, name in ((10, "fg"), (11, "bg"), (12, "cursor"))] + [(b"4;231", 0xffffff)]
    s = Seat(tmp)
    got = s.answered(b"".join(b"\033]%s;?\033\\" % n for n, _ in asked))
    want = b"".join(b"\033]%s;%s\033\\" % (n, told(c)) for n, c in asked)
    check(got == want, "the colors, as asked", (got, want))
    s.end()


def repeated(tmp):
    """VT50, SHELL24: output that takes long, 440 REP in a window of 400x100, all that
    comes and one read of it. A DSR before them says that mwt is at it: a key pressed
    then gets through, its byte before the answer to the DSR behind them, and what is
    left of the read goes on though nothing more comes to wake mwt. How fast the
    machine is does not matter, only that the key comes while mwt is at it: five tries,
    for a machine that lets it wait."""
    s = Seat(tmp, args=("-g", "400x100"))
    s.give_keymap()
    s.focus()
    s.sync()
    s.busy = True  # nothing of the compositor's comes in between and wakes it
    got = []
    try:
        while len(got) < 5 and got[-1:] != [b"a"]:
            s.tell(b"W", b"\033[5n" + b"x\033[65535b" * 440 + b"\033[5n")  # below the 4095 bytes a pty gives at once
            s.until(lambda: s.typed.startswith(b"\033[0n"), "an answer to the first DSR")
            s.key("a", True)
            s.key("a", False)
            s.until(lambda: s.typed.count(b"\033[0n") == 2 and b"a" in s.typed, "the key and an answer to the second DSR")
            got.append(s.typed.split(b"\033[0n")[1])
            s.typed = b""
        check(True, "SHELL24: the rest of a read goes on by itself", "")
        check(got[-1] == b"a", "VT50: a key gets through amid much of REP", got)
    except TimeoutError as e:
        check(False, "SHELL24: the rest of a read goes on by itself", repr(e))
    s.end()


def preload(tmp, name, *defs):
    """tests/NAME.c, built, as mwt's environment"""
    so = os.path.join(tmp, name + "".join(defs) + ".so")
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-shared", "-fPIC", *defs, "-o", so,
                    os.path.join(os.path.dirname(os.path.abspath(__file__)), name + ".c")], check=True)
    return {"LD_PRELOAD": so}


def amid_a_read(tmp):
    """SHELL24, VT50: the VT core leaves the rest of a read at a stop in much of REP. It
    goes on though nothing more comes of the program, and what is left is no
    picture yet. With tests/slowclock.c each stop takes 20 ms, and 80x24 has eleven
    of them in these. In between a key held repeats, as the turn ends there by its
    time; or, where the clock stands still, a ping is answered, which ends it."""
    rep = b"x\033[65535b" * 200  # one read: a pty gives up to 4095 bytes at once
    amid = b"\033[5n" + rep + b"\033[6n"  # the first answer: it is under way

    def begin(*defs):
        s = Seat(tmp, env=preload(tmp, "slowclock", *defs))
        s.busy = True  # a frame callback would end a turn, and wake mwt
        while s.until(lambda: s.frames, "", 0.3):
            s.send(s.frames_done())  # until it waits for none, and may draw
        s.typed = b""
        return s

    def under_way(s):
        s.size()  # what mwt wrote before is here with that
        return b"\033[0n" in s.typed and b"R" not in s.typed

    def ends(s, what):
        got = s.until(lambda: b"R" in s.typed, "")
        check(got, what, s.typed)

    s = begin()
    n = s.commits
    s.tell(b"W", amid)
    ends(s, "SHELL24: the rest of a read goes on by itself")
    s.until(lambda: s.commits > n, "a picture")

    n = s.commits  # its callback is out, and comes amid the next read
    s.typed = b""
    s.tell(b"W", b"\033[2J" + amid)
    s.until(lambda: b"\033[0n" in s.typed, "an answer to DSR")
    s.send(s.frames_done())
    s.until(lambda: s.commits > n, "a picture")
    s.size()
    check(b"R" in s.typed, "SHELL24: no picture amid a read, with a frame callback", s.typed)
    s.end()

    s = begin()
    n = s.commits
    s.tell(b"W", b"\033[2J" + amid)
    s.until(lambda: s.commits > n, "a picture")
    s.size()
    check(b"R" in s.typed, "SHELL24: no picture amid a read, with none out", s.typed)
    s.give_keymap()
    s.focus()
    s.repeat(100, 50)
    s.key("a", True)
    s.until(lambda: s.typed.endswith(b"aaa"), "a key held repeats")
    s.typed = b""
    s.tell(b"W", amid)
    ends(s, "and goes on with a key held")
    check(b"a" in s.typed[s.typed.find(b"\033[0n"):s.typed.find(b"R")],
          "VT50: a turn ends by its time, a key held repeats amid a read", s.typed)
    s.end()

    s = begin("-DSTANDS")
    s.tell(b"W", amid)
    s.until(lambda: b"\033[0n" in s.typed, "an answer to DSR")
    s.pongs.clear()
    end = time.monotonic() + WAIT
    while not s.pongs and time.monotonic() < end:
        # one ends a turn, but its pong goes out after the next, which another ends
        s.send(event(s.obj("xdg_wm_base"), 0, s.next()))
        s.pump(0.005)
    check(under_way(s), "SHELL9: a turn ends in the middle of a read for the compositor", s.typed)
    ends(s, "SHELL24: and goes on after it")
    s.end()

    # Neither ends it here, but READ_TURN_MAX does, a megabyte: a picture goes out
    # before three are taken. A look takes 1 ms, so that the pty never runs empty.
    s = begin("-DSTANDS", "-DLOOK_NS=1000000")
    n = s.commits
    s.tell(b"W", b"\033[5n" + b"some text of a line\r\n" * 150000 + b"\033[6n")
    s.until(lambda: s.commits > n, "a picture")
    check(under_way(s), "SHELL9: a turn ends after a megabyte", s.typed)
    ends(s, "SHELL9: and the next go on")
    s.end()


def main():
    tests = [keys, seats, repeats, view, seam, zoom, mouse, select_text, select_scrolled, clipboard, no_clipboard, one_of_two, pastes, synchronized,
             set_anew, no_timer, colors, repeated, amid_a_read]
    with tempfile.TemporaryDirectory(prefix="mwt-seat.") as tmp:
        for t in tests:
            if sys.argv[1:] and t.__name__ not in sys.argv[1:]:
                continue
            try:
                t(tmp)
            except Exception as e:  # what mwt did not do is one failure, the rest goes on
                check(False, t.__name__, repr(e))
    print("seat: " + ("PASS" if not display.fails else f"{display.fails} checks failed"))
    return 1 if display.fails else 0


if __name__ == "__main__":
    if sys.argv[1:2] == ["--relay"]:
        relay(sys.argv[2])
    else:
        sys.exit(main())
