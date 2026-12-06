"""What tests/pixel.py and tests/keys.py share, under tests/headless.sh: windows,
keys, the mouse, screenshots and the reporting of results."""
import json
import os
import re
import subprocess
import sys
import time

from swaytree import node

DIR = os.environ["DIR"]
MWT = os.environ["MWT"]
LOG = os.path.join(DIR, "log")


def _padding():
    """config.h's padding, logical pixels"""
    with open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "config.h")) as f:
        return int(re.search(r"static const int padding = (\d+);", f.read()).group(1))


PAD = _padding()
fails = 0
_count = 0
# where mwt's stderr goes: the log, and each file a Window was given instead
_logs = [LOG]


def ok(what):
    print(f"ok: {what}")


def fail(what):
    global fails
    fails += 1
    print(f"FAIL: {what}", flush=True)
    # tests/mutants.py for a mutant: one failed check is enough, the rest
    # would only take time; windows and sway go as on any other exit
    if os.environ.get("MWT_FAIL_FAST"):
        sys.exit(1)


def check(cond, what, detail=""):
    if cond:
        ok(what)
    else:
        fail(f"{what}{': ' + detail if detail else ''}")
    return cond


def finish():
    for path in _logs:
        if not os.path.exists(path):
            continue
        with open(path, errors="replace") as f:
            log = f.read()
        m = re.search(r"AddressSanitizer|runtime error|redraw check failed", log)
        if m:
            fail(f"report from mwt in {os.path.basename(path)}:\n" + log[m.start():m.start() + 1500])
    print("PASS" if not fails else f"=== {fails} checks failed ===")
    return 1 if fails else 0


def swaymsg(*args):
    subprocess.run(["swaymsg", "-q", *args], check=False)


def virtual_pointers():
    out = subprocess.run(["swaymsg", "-r", "-t", "get_seats"], capture_output=True, text=True).stdout
    return sum(d["name"] == "wlr_virtual_pointer_v1" for s in json.loads(out) for d in s["devices"])


def hide_cursor(ms):
    """sway's hide_cursor for the seat. sway 1.9 (Ubuntu 24.04) takes the virtual
    devices off the seat at any seat command, and they do not come back: no
    pointer, no keyboard and so no focus enter for mwt. 1.11 keeps them. Each
    vinput that is gone then starts anew."""
    deadline = time.time() + 3
    while virtual_pointers() < len(Mouse.live) and time.time() < deadline:
        time.sleep(0.05)
    swaymsg("seat", "*", "hide_cursor", str(ms))
    if virtual_pointers() < len(Mouse.live):
        for m in list(Mouse.live):
            m.restart()
        deadline = time.time() + 3
        while virtual_pointers() < len(Mouse.live) and time.time() < deadline:
            time.sleep(0.05)


def rect(app_id="mwt"):
    """x, y, width, height in logical pixels, or None."""
    n = node(app_id)
    if n is None:
        return None
    r = n["rect"]
    return r["x"], r["y"], r["width"], r["height"]


def until(cond, limit=5.0):
    """cond() polled until it is true, at most limit seconds: its last value."""
    end = time.time() + limit
    while True:
        v = cond()
        if v or time.time() >= end:
            return v
        time.sleep(0.05)


def urgent(app_id="mwt"):
    """Whether sway marks the window urgent; None without one."""
    n = node(app_id)
    return None if n is None else n.get("urgent")


class Image:
    def __init__(self, ppm, scale=1):
        m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", ppm)
        self.w, self.h = int(m.group(1)), int(m.group(2))
        self.data = ppm[m.end():]
        self.scale = scale

    def px(self, x, y):
        i = (y * self.w + x) * 3
        return self.data[i] << 16 | self.data[i + 1] << 8 | self.data[i + 2]

    def __eq__(self, other):
        return (self.w, self.h, self.data) == (other.w, other.h, other.data)


def shot(app_id="mwt", scale=1):
    x, y, w, h = rect(app_id)
    png = subprocess.run(["grim", "-t", "ppm", "-g", f"{x},{y} {w}x{h}", "-"],
                         capture_output=True, check=True).stdout
    return Image(png, scale)


def settle(app_id="mwt", scale=1, quiet=0.25, limit=6.0):
    """A screenshot once the window has stopped changing."""
    end = time.time() + limit
    last = shot(app_id, scale)
    since = time.time()
    while time.time() < end:
        time.sleep(0.05)
        cur = shot(app_id, scale)
        if cur != last:
            last, since = cur, time.time()
        elif time.time() - since >= quiet:
            break
    return last


TOAST_BG, TOAST_BORDER, TOAST_FG = 0x2b2b2b, 0x808080, 0xffffff
TOAST_MARGIN, TOAST_PAD = 16, 12  # util.h


def toast_edges(img):
    """The toast's border on the row TOAST_MARGIN: (left, right), or None."""
    xs = [x for x in range(img.w) if img.px(x, TOAST_MARGIN) == TOAST_BORDER]
    return (xs[0], xs[-1]) if xs else None


class Window:
    """mwt with a program in raw mode that writes what feed() gets, unchanged."""

    def __init__(self, *args, app_id="mwt", geometry="80x24", font=None, env=None, stderr=None,
                 opts=(), keep_input=None):
        global _count
        _count += 1
        self.app_id = app_id
        self.fifo = os.path.join(DIR, f"fifo{_count}")
        os.mkfifo(self.fifo)
        log = open(LOG, "a")
        # keep_input: what the program reads from the pty, appended to that file;
        # through fd 3, as a job in the background reads /dev/null otherwise
        keep = f"exec 3<&0; cat <&3 >>'{keep_input}' 3<&- & " if keep_input else ""
        prog = args or ("sh", "-c", f"stty raw -echo; {keep}exec cat '{self.fifo}'")
        err = open(stderr, "w") if stderr else log
        if stderr and stderr not in _logs:
            _logs.append(stderr)
        self.proc = subprocess.Popen([MWT, "-a", app_id, "-g", geometry, *(["-f", font] if font else []),
                                      *opts, "-e", *prog],
                                     stdout=log, stderr=err, cwd=os.environ["HOME"],
                                     env={**os.environ, **env} if env else None)
        log.close()
        if stderr:
            err.close()
        self.out = None
        if not args:
            self.out = open(self.fifo, "wb", buffering=0)
        for _ in range(100):
            if rect(app_id):
                break
            time.sleep(0.05)
        # Keys typed before the focus would go elsewhere. sway sends the
        # enter when it focuses, so it reaches mwt ahead of any key after.
        # A window that is not given the focus gives up after 2 s.
        for _ in range(200):
            n = node(app_id)
            if n is None or n.get("focused"):
                break
            time.sleep(0.01)

    def feed(self, data):
        self.out.write(data)

    def close(self):
        if self.out:
            self.out.close()
        self.proc.terminate()
        try:
            self.proc.wait(5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
        for _ in range(100):
            if not rect(self.app_id):
                break
            time.sleep(0.05)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def keys(*args):
    """A wtype call. Its first key is one mwt ignores: sway hands a new keyboard's
    first key over in wl_keyboard.enter, which a client must not take as a press.
    wtype ends once sway has the keys; what they do comes after, and the
    caller waits for that."""
    subprocess.run(["wtype", "-k", "Shift_L", *args], check=True)


def combo(key, *mods):
    a = []
    for m in mods:
        a += ["-M", m]
    a += ["-k", key]
    for m in reversed(mods):
        a += ["-m", m]
    keys(*a)


class Mouse:
    live = []

    def __init__(self):
        self.start()

    def start(self):
        self.p = subprocess.Popen([os.environ["VINPUT"], "1000", "700"], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, bufsize=1)
        Mouse.live.append(self)

    def restart(self):
        self.close()
        self.start()

    def send(self, *cmd):
        self.p.stdin.write(" ".join(map(str, cmd)) + "\n")
        self.p.stdin.flush()
        self.p.stdout.readline()

    def close(self):
        Mouse.live.remove(self)
        self.p.stdin.close()
        self.p.terminate()
        self.p.wait()
