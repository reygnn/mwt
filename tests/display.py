#!/usr/bin/env python3
"""How mwt ends with its display and its window (RULES.md MWT5, MWT6), and what
it keeps of its buffers (frame.h FRAME8), against a compositor of the test's own,
which sends what sway does not at a moment of its choice: a protocol error behind
much else, a window closed before its first configure, a buffer let go of with
nothing drawn after. It shows nothing. Run by make check; needs mwt built and cc.

libwayland before 1.23 reads 4 KiB at a time, and mwt takes the rest itself
(read_display() in mwt.c). A newer one reads all there is: with it the case with
much before the error passes without that too. The CI's is 1.22."""
import array
import os
import select
import socket
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MWT = os.path.abspath(os.environ.get("MWT", os.path.join(HERE, "..", "mwt")))
WAIT = 10  # seconds for what comes at once
fails = 0


def check(cond, what, detail):
    global fails
    print(f"ok: {what}" if cond else f"FAIL: {what}: {detail}")
    fails += not cond


def event(obj, opcode, *args):
    """One event; an int is a uint, a str a string"""
    body = b""
    for a in args:
        if isinstance(a, str):
            b = a.encode() + b"\0"
            body += struct.pack("=I", len(b)) + b + bytes(-len(b) % 4)
        else:
            body += struct.pack("=I", a)
    return struct.pack("=II", obj, (8 + len(body)) << 16 | opcode) + body


class Compositor:
    """As much of one as mwt needs to start. at_commit(self) says what comes at the
    first commit of the window's surface, before the answer to the roundtrip that
    follows it: what it returns is sent, and with False the display ends there."""

    globals = (("wl_compositor", 4), ("wl_shm", 1), ("xdg_wm_base", 2))

    def __init__(self, at_commit):
        self.at_commit = at_commit
        self.objects = {1: "wl_display"}
        self.surface = self.xdg_surface = self.toplevel = self.shm = None
        self.serial = 0
        self.up = True
        self.pools = set()  # the window's not destroyed
        self.buffers = {}  # the same: width and height
        self.shown = None  # the wl_buffer attached last
        self.window = None  # the surface, also after its first commit

    def request(self, obj, opcode, body):
        """The answer to a request, b"" for most"""
        def word(i):
            return struct.unpack_from("=I", body, 4 * i)[0]
        kind = self.objects.get(obj)
        if kind == "wl_display" and opcode == 0:  # sync
            self.serial += 1
            return event(word(0), 0, self.serial) + event(1, 1, word(0))
        if kind == "wl_display" and opcode == 1:  # get_registry
            self.objects[word(0)] = "wl_registry"
            return b"".join(event(word(0), 0, i, name, v) for i, (name, v) in enumerate(self.globals))
        if kind == "wl_registry" and opcode == 0:  # bind: the new id comes last
            name = self.globals[word(0)][0]
            new = struct.unpack_from("=I", body, len(body) - 4)[0]
            self.objects[new] = name
            if name == "wl_shm":
                self.shm = new
        elif kind == "wl_shm" and opcode == 0:  # create_pool
            self.objects[word(0)] = "wl_shm_pool"
        elif kind == "wl_shm_pool" and opcode == 0:  # create_buffer
            self.objects[word(0)] = "wl_buffer"
            if word(5) == 1:  # XRGB: the window's, the cursor theme's are ARGB
                self.pools.add(obj)
                self.buffers[word(0)] = word(2), word(3)
        elif kind == "wl_shm_pool" and opcode == 1:  # destroy
            self.pools.discard(obj)
        elif kind == "wl_buffer" and opcode == 0:  # destroy
            self.buffers.pop(obj, None)
        elif kind == "xdg_wm_base" and opcode == 2:  # get_xdg_surface
            self.objects[word(0)] = "xdg_surface"
            self.xdg_surface, self.surface = word(0), word(1)
            self.window = self.surface
        elif kind == "xdg_surface" and opcode == 1:  # get_toplevel
            self.toplevel = word(0)
        elif obj == self.surface and opcode == 6:  # commit
            self.surface = None  # the first alone
            out = self.at_commit(self)
            if out is False:
                self.up = False
                return b""
            return out
        elif obj == self.window and opcode == 1 and word(0):  # attach
            self.shown = word(0)
        return b""

    def configure(self, w=0, h=0):
        return event(self.toplevel, 0, w, h, 0) + event(self.xdg_surface, 0, 1)

    def serve(self, conn, done):
        """Answers until mwt ends or done(), asked where mwt has said nothing for a
        while, gives what to send, and whether that is the last"""
        buf = b""
        while self.up:
            if not select.select([conn], [], [], 0.5)[0]:
                out, last = done()
                conn.sendall(out)
                if last:
                    return
                continue
            try:
                data, anc, _, _ = conn.recvmsg(65536, socket.CMSG_SPACE(28 * 4))
            except ConnectionResetError:
                return
            for _, _, fds in anc:
                for fd in array.array("i", fds[:len(fds) // 4 * 4]):
                    os.close(fd)
            if not data:
                return
            buf += data
            out = b""
            while self.up and len(buf) >= 8:
                obj, head = struct.unpack_from("=II", buf)
                if len(buf) < head >> 16:
                    break
                out += self.request(obj, head & 0xffff, buf[8:head >> 16])
                buf = buf[head >> 16:]
            conn.sendall(out)


def run(tmp, at_commit, *steps, env=None):
    """mwt in a Compositor: its exit code, None where it runs on, and its stderr.
    Each time mwt is quiet the next of steps, a step(c), says what to send, or None
    where mwt is not there yet: it is asked again. With the last the display ends."""
    steps = list(steps)
    path = os.path.join(tmp, "wayland")
    if os.path.exists(path):
        os.unlink(path)
    with socket.socket(socket.AF_UNIX) as s:
        s.bind(path)
        s.listen(1)
        s.settimeout(WAIT)
        e = dict(os.environ, XDG_RUNTIME_DIR=tmp, WAYLAND_DISPLAY="wayland", LC_ALL="C.UTF-8", **(env or {}))
        # an mwt built with ASan: what it holds at its end is no leak (tests/leaks.py)
        e["ASAN_OPTIONS"] = ":".join(filter(None, (e.get("ASAN_OPTIONS"), "verify_asan_link_order=0:detect_leaks=0")))
        e.pop("WAYLAND_SOCKET", None)
        e.pop("WAYLAND_DEBUG", None)
        p = subprocess.Popen([MWT, "sleep", "100"], env=e, stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        try:
            with s.accept()[0] as conn:
                c = Compositor(at_commit)
                c.pid = p.pid
                quiet = [0]

                def done():
                    quiet[0] += 1
                    if p.poll() is not None:
                        return b"", True
                    if steps and c.toplevel and c.surface is None:  # a slow start is quiet too
                        out = steps[0](c)
                        if out is not None:
                            quiet[0] = 0
                            del steps[0]
                            return out, not steps
                    return b"", quiet[0] > 2 * WAIT
                c.serve(conn, done)
            err = p.communicate(timeout=WAIT)[1]
        except (subprocess.TimeoutExpired, socket.timeout):
            p.kill()
            return None, p.communicate()[1].decode(errors="replace")
        return p.returncode, err.decode(errors="replace")


def first_buffer(tmp):
    """Without the memory of its first picture the window would never show, and the
    program run unseen: mwt says so and ends"""
    so = os.path.join(tmp, "failmemfd.so")
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-shared", "-fPIC", "-o", so,
                    os.path.join(HERE, "failmemfd.c"), "-ldl"], check=True)
    code, err = run(tmp, Compositor.configure, env={"LD_PRELOAD": so, "MWT_FAIL_MEMFD": so})
    check(code == 125 and "no buffer for the first frame" in err, "no memory for the first picture: 125, and stderr says so",
          f"{code}, {err!r}")


def kept(tmp):
    """FRAME8: a window made large, then small, and the large buffer let go of only
    then, with nothing drawn after"""
    large, small = (1200, 900), (300, 200)
    seen = {}

    def grow(c):
        return c.configure(*large) if c.shown else None

    def shrink(c):
        if c.buffers.get(c.shown) != large:
            return None
        seen["large"] = c.shown
        return c.configure(*small)

    def let_go(c):
        if c.buffers.get(c.shown) != small:
            return None
        seen["held"] = sorted(c.buffers.values())
        return event(seen["large"], 0)

    def grow_again(c):
        with open(f"/proc/{c.pid}/maps") as f:
            maps = sum("memfd:mwt" in line for line in f)
        fds = f"/proc/{c.pid}/fd"  # one left open keeps the memory as a mapping does
        files = sum("memfd:mwt" in os.readlink(os.path.join(fds, n)) for n in os.listdir(fds))
        seen["left"] = list(c.buffers.values()), len(c.pools), maps, files
        return c.configure(*large) if seen["left"] == ([small], 1, 1, 0) else None

    def end(c):
        seen["again"] = c.buffers.get(c.shown)
        return b"" if seen["again"] == large else None
    code, err = run(tmp, Compositor.configure, grow, shrink, let_go, grow_again, end)
    check(seen.get("held") == [small, large], "made smaller, the large buffer held is kept",
          f"{seen}, {code}, {err!r}")
    check(seen.get("left") == ([small], 1, 1, 0), "let go of, with nothing drawn after: its buffer, pool and memory go",
          f"{seen}, {code}, {err!r}")
    check(seen.get("again") == large and code == 125, "and at that size again there is one", f"{seen}, {code}, {err!r}")


def main():
    with tempfile.TemporaryDirectory(prefix="mwt-display.") as tmp:
        so = os.path.join(tmp, "failfork.so")
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-shared", "-fPIC", "-o", so,
                        os.path.join(HERE, "failfork.c")], check=True)
        nofork = {"LD_PRELOAD": so}
        error = "the reason of the test"

        def protocol_error(c):
            return event(1, 0, c.toplevel, 2, error)  # xdg_toplevel's invalid_size
        gone = "mwt: the Wayland display is gone"

        # MWT5
        for before in (0, 3000):
            code, err = run(tmp, Compositor.configure,
                            lambda c, n=before: event(c.shm, 0, 0) * n + protocol_error(c))
            check(code == 125 and f"{gone}: Protocol error" in err and error in err,
                  f"a protocol error behind {before} events: 125, and stderr says the reason", f"{code}, {err!r}")
        code, err = run(tmp, Compositor.configure, lambda _: b"")
        check(code == 125 and gone in err, "the compositor gone without one: 125, and stderr says so",
              f"{code}, {err!r}")

        # MWT6: with fork() failing a command started ends mwt with 125 and a message
        code, err = run(tmp, Compositor.configure, env=nofork)
        check(code == 125 and "cannot start the shell" in err, "a window that is there: the command starts",
              f"{code}, {err!r}")
        code, err = run(tmp, lambda c: event(c.toplevel, 1) + c.configure(), env=nofork)
        check(code == 0 and "mwt: cannot" not in err and gone not in err, "one closed before that: it does not, and mwt ends with 0",
              f"{code}, {err!r}")
        code, err = run(tmp, lambda _: False, env=nofork)
        check(code == 125 and gone in err and "cannot start" not in err,
              "nor with the display gone, and mwt ends with 125", f"{code}, {err!r}")

        first_buffer(tmp)
        kept(tmp)
    print("display: " + ("PASS" if not fails else f"{fails} checks failed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
