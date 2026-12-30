#!/usr/bin/env python3
"""What mwt asks of the compositor and answers it, from its WAYLAND_DEBUG log and
sway's tree, where windows with the app_id mwt float: a configure on a hidden
window is committed, the min size, -T and -a cut to one message, the start token
kept from the shell; a signal with a handler while mwt waits; a pty closed by a
program that runs on; the protocol versions mwt needs; libwayland without memory
for an object; a frame that is due while the compositor holds both buffers, and
drawn once it lets go of one (tests/holdrelease.c, RULES.md DRAW3, frame.h
FRAME1); a first configure that is one of a resize; a frame callback that comes
after the next frame (tests/lateframe.c, MWT4); synchronized output with a
configure, its hold made ten seconds, before the first picture, before the first
configure and without a timer (MWT2, FRAME6, FRAME7). The programs in tests/ that stand between
mwt and the compositor for that say in their heads what they do. A font's size in
a locale with a decimal comma is tests/comma.py's, in make fonts. The first size
within the bounds a compositor sends is test_util's (fit_bounds): sway sends none.
Run with `make wayland`, which goes through tests/headless.sh."""
import fcntl
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import termios
import time

import mwtlib
from mwtlib import Mouse, Window, check, finish, node, rect


def requests(log):
    """The requests of a WAYLAND_DEBUG log. libwayland before 1.23 (Ubuntu 24.04)
    logs wl_surface@N, later ones wl_surface#N."""
    with open(log) as f:
        return [line for line in f if " -> " in line]


def acks(log):
    return sum(".ack_configure(" in line for line in requests(log))


def committed_after_ack(log, before):
    """Whether a configure after the first before was acked, and the surface
    committed after the last ack. Not to be asked again once it holds: sway sends
    two for a resize, and the second is acked before its commit."""
    lines = requests(log)
    at = [i for i, line in enumerate(lines) if ".ack_configure(" in line]
    if len(at) <= before:
        return False
    return any(re.search(r"wl_surface[@#]\d+\.commit\(", line) for line in lines[at[-1]:])


def test_hidden(log):
    win = Window(env={"WAYLAND_DEBUG": "client"}, stderr=log, app_id="mwt")
    # hidden no frame callback comes: output leaves one pending
    mwtlib.hide("mwt")
    check(mwtlib.until(lambda: node("mwt") and node("mwt").get("visible") is False),
          "hidden: the compositor shows the window no more", repr(node("mwt") and node("mwt").get("visible")))
    win.feed(b"text\r\n")
    time.sleep(0.3)
    before = acks(log)
    mwtlib.resize("mwt", 500, 300)
    check(mwtlib.until(lambda: committed_after_ack(log, before), 2.0), "hidden: a configure is acked and committed",
          f"{acks(log) - before} new acks")
    win.close()
    mwtlib.hide("mwt", False)


def test_min_size(log):
    win = Window(env={"WAYLAND_DEBUG": "client"}, stderr=log)
    time.sleep(0.2)
    sizes = [tuple(map(int, m.groups())) for line in requests(log)
             if (m := re.search(r"set_min_size\((\d+), (\d+)\)", line))]
    w, h = rect()[2:]
    cw, ch = (w - 2 * mwtlib.PAD) // 80, (h - 2 * mwtlib.PAD) // 24
    want = (cw + 2 * mwtlib.PAD, ch + 2 * mwtlib.PAD)
    check(sizes and sizes[-1] == want, "min size: one cell and the padding", f"{sizes}, want {want}")
    win.close()


def main_surface(lines):
    for line in lines:
        if m := re.search(r"get_xdg_surface\(new id xdg_surface[@#]\d+, wl_surface[@#](\d+)\)", line):
            return m.group(1)
    return None


def surface_requests(log, since, what):
    lines = requests(log)
    sid = main_surface(lines)
    return [line for line in lines[since:] if re.search(rf"wl_surface[@#]{sid}\.{what}\(", line)]


def damages(log, since):
    return [tuple(map(int, m.groups())) for line in surface_requests(log, since, "damage_buffer")
            if (m := re.search(r"damage_buffer\((-?\d+), (-?\d+), (\d+), (\d+)\)", line))]


def test_click(log, mouse):
    """A double click and a click away from it draw the word's row anew, not the
    window: a click marked every row."""
    win = Window(env={"WAYLAND_DEBUG": "client"}, stderr=log)
    win.feed(b"word " * 15 + b"\r\n" * 2 + (b"text " * 15 + b"\r\n") * 20)
    time.sleep(0.5)
    x, y, w, h = rect()
    ch = (h - 2 * mwtlib.PAD) // 24
    cw = (w - 2 * mwtlib.PAD) // 80
    since = len(requests(log))
    mouse.send("move", x + mwtlib.PAD + 2 * cw, y + mwtlib.PAD + ch // 2)
    time.sleep(0.05)
    mouse.send("click", "left")
    mouse.send("click", "left")
    time.sleep(0.3)
    double = damages(log, since)
    since = len(requests(log))
    time.sleep(0.6) # past double_click_ms
    mouse.send("move", x + mwtlib.PAD + 10 * cw, y + mwtlib.PAD + 10 * ch + ch // 2)
    time.sleep(0.05)
    mouse.send("click", "left")
    time.sleep(0.3)
    away = damages(log, since)
    check(double and all(d[3] <= ch for d in double), "a double click damages its row",
          f"{double}, a row {ch}")
    check(away and all(d[3] <= ch for d in away), "a click away clears it, damaging that row",
          f"{away}, a row {ch}")
    win.close()


def test_title(log):
    """Titles alone change nothing in the window: no commit."""
    win = Window(env={"WAYLAND_DEBUG": "client"}, stderr=log)
    win.feed(b"text\r\n")
    time.sleep(0.3)
    since = len(requests(log))
    for i in range(30):
        win.feed(b"\033]2;title %d\a" % i)
        time.sleep(0.03)
    # all of them read: the last one is the window's
    check(mwtlib.until(lambda: node("mwt")["name"] == "title 29"), "30 titles: the last one shown",
          node("mwt")["name"])
    time.sleep(0.3)
    commits = surface_requests(log, since, "commit")
    check(len(commits) == 0, "30 titles: no commit", f"{len(commits)} commits")
    win.close()


def test_flood_frames(log):
    """In a flood a frame callback is drawn and sent at once: a turn of reading
    the pty took up to 16 ms of the frame first. In sway's log, which has the
    protocol (SWAY_WAYLAND_DEBUG, make wayland), from each frame's done sent to
    mwt's next commit received; mwt's own log shows requests queued, not sent."""
    slog = os.path.join(mwtlib.DIR, "sway.log")
    if not os.environ.get("SWAY_WAYLAND_DEBUG"):
        print("info: yes: frame callbacks not measured, sway logs no protocol")
        return
    start = os.path.getsize(slog)
    win = Window("yes", env={"WAYLAND_DEBUG": "client"}, stderr=log)
    time.sleep(1.5)
    sid = main_surface(requests(log))
    win.close()
    with open(slog, errors="replace") as f:
        f.seek(start)
        lines = f.readlines()

    def stamp(line):
        """In ms: libwayland 1.26 logs the time of day, 1.24 ms."""
        if m := re.match(r"\[(\d+):(\d+):(\d+\.\d+)\]", line):
            return (int(m[1]) * 3600 + int(m[2]) * 60 + float(m[3])) * 1000
        return float(re.match(r"\[\s*(\d+\.\d+)\]", line).group(1))

    frames, waits, done = set(), [], None
    for line in lines:
        if m := re.search(rf"wl_surface[@#]{sid}\.frame\(new id wl_callback[@#](\d+)\)", line):
            frames.add(m.group(1))
        elif (m := re.search(r" -> wl_callback[@#](\d+)\.done\(", line)) and m.group(1) in frames:
            done = stamp(line)
        elif done is not None and re.search(rf"wl_surface[@#]{sid}\.commit\(", line) and " -> " not in line:
            waits.append(stamp(line) - done)
            done = None
    waits.sort()
    median = waits[len(waits) // 2] if waits else 99
    check(len(waits) > 20 and median < 6,
          f"yes: a frame callback is drawn within 6 ms, median {median:.1f}",
          f"{len(waits)} frames")


def test_long_names():
    title = "t" * 70000
    app_id = "a" * 70000
    win = Window("sleep", "100", app_id=app_id, opts=("-T", title))
    n = node(app_id[:1023])
    check(win.proc.poll() is None and n is not None, "a 70000 byte -a and -T: mwt runs")
    if n:
        check(n.get("name") == title[:1023], "and the title is cut to 1023 bytes",
              str(len(n.get("name") or "")))
    win.close()


def test_start_token():
    """UTIL11: a token mwt is started with stays out of the shell's environment,
    which would hand it on, stale."""
    envfile = os.path.join(os.environ["HOME"], "token-env")
    env = {"XDG_ACTIVATION_TOKEN": "abc", "DESKTOP_STARTUP_ID": "def"}
    win = Window("sh", "-c", f"env | grep -E '^(XDG_ACTIVATION_TOKEN|DESKTOP_STARTUP_ID)=' >'{envfile}'; "
                 "echo done >>'{envfile}'; exec sleep 100".replace("{envfile}", envfile), env=env)
    check(mwtlib.until(lambda: os.path.exists(envfile) and "done" in open(envfile).read()), "the shell starts")
    seen = open(envfile).read() if os.path.exists(envfile) else ""
    check(seen.strip() == "done", "and has neither XDG_ACTIVATION_TOKEN nor DESKTOP_STARTUP_ID", seen)
    win.close()


_built = {}


def preload(name):
    """tests/NAME.c built as a shared object, once, or None without cc. One that
    does not build fails: the checks with it would pass without it."""
    if name in _built:
        return _built[name]
    so = os.path.join(mwtlib.DIR, f"{name}.so")
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), f"{name}.c")
    if not shutil.which("cc"):
        print(f"wayland: no cc, the checks with {name}.c are skipped")
        return None
    p = subprocess.run(["cc", "-std=c11", "-shared", "-fPIC", "-o", so, src, "-ldl"],
                       capture_output=True, text=True)
    check(p.returncode == 0, f"tests/{name}.c builds", p.stderr.strip()[-300:])
    _built[name] = so if p.returncode == 0 else None
    return _built[name]


def preload_env(so, **env):
    asan = os.environ.get("ASAN_OPTIONS", "")
    return {"LD_PRELOAD": so, **env,
            "ASAN_OPTIONS": f"{asan}:verify_asan_link_order=0" if asan else "verify_asan_link_order=0"}


def binds(log, iface):
    """The versions iface was bound at, from a WAYLAND_DEBUG log."""
    return [int(m.group(1)) for line in requests(log)
            for m in [re.search(r'\.bind\(\d+, "%s", (\d+),' % iface, line)] if m]


def test_min_versions():
    """mwt needs wl_compositor 4 and wl_seat 5 and ends without them; it binds
    the compositor at 4, the seat at 5 and wl_data_device_manager at 3, and
    without one at 3 it goes on without a clipboard. tests/oldglobals.c lowers
    what sway offers."""
    so = preload("oldglobals")
    if not so:
        return
    for old, want in (("wl_seat=4", "mwt: wl_seat version 5 required"),
                      ("wl_compositor=3", "mwt: wl_compositor version 4 required")):
        p = subprocess.run([mwtlib.MWT, "-a", "mwt-old", "-e", "true"], capture_output=True,
                           text=True, timeout=20, env={**os.environ, **preload_env(so, OLD_GLOBALS=old)})
        check(p.returncode == 125 and want in p.stderr, f"{old}: mwt ends with 125",
              f"exit {p.returncode}, {p.stderr.strip()[:200]}")
    for old, ddm in (("wl_seat=5,wl_compositor=4,wl_data_device_manager=3", [3]),
                     ("wl_data_device_manager=2", [])):
        log = os.path.join(mwtlib.DIR, f"old{len(ddm)}.log")
        win = Window(env={"WAYLAND_DEBUG": "client", **preload_env(so, OLD_GLOBALS=old)}, stderr=log)
        win.feed(b"\033]2;old versions\a")
        check(mwtlib.until(lambda: (node("mwt") or {}).get("name") == "old versions"),
              f"{old}: mwt runs", str((node("mwt") or {}).get("name")))
        check(binds(log, "wl_compositor") == [4], f"{old}: the compositor bound at 4",
              str(binds(log, "wl_compositor")))
        check(binds(log, "wl_seat") == [5], f"{old}: the seat bound at 5", str(binds(log, "wl_seat")))
        check(binds(log, "wl_data_device_manager") == ddm,
              f"{old}: the data device manager bound at {ddm or 'no version'}",
              str(binds(log, "wl_data_device_manager")))
        win.close()


def test_no_memory(mouse):
    """libwayland without memory for an object gives NULL (tests/failproxy.c).
    Without one it needs at the start mwt ends with 125 and says why; without
    one of the others it runs and says on stderr what is not there. Without a
    token for a BEL mwt asks for nothing, and the next BEL asks. With a
    clipboard and a primary selection that change while mwt runs: it is sent
    their offers, objects the compositor makes, and lets go of the old ones.
    What it goes without it says once, for a seat that comes after one that
    went again (tests/reseat.c)."""
    so = preload("failproxy")
    if not so:
        return

    def select(text):
        subprocess.run(["wl-copy", text], check=True)
        subprocess.run(["wl-copy", "-p", text], check=True)
    select("before")
    for iface in ("wl_registry", "wl_compositor", "wl_shm", "xdg_wm_base", "wl_surface", "xdg_surface",
                  "xdg_toplevel"):
        p = subprocess.run([mwtlib.MWT, "-a", "mwt-oom", "-e", "true"], capture_output=True,
                           text=True, timeout=20, env={**os.environ, **preload_env(so, FAIL_PROXY=iface)})
        check(p.returncode == 125 and "mwt: out of memory" in p.stderr,
              f"no memory for {iface}: mwt ends with 125", f"exit {p.returncode}, {p.stderr.strip()[-200:]}")
    def titled(win, title):
        try:
            win.feed(b"\033]2;" + title.encode() + b"\a")
            return mwtlib.until(lambda: (node("mwt") or {}).get("name") == title)
        except BrokenPipeError:  # mwt is gone: the check says with what
            return False

    def selection(err):
        """A selection event in mwt's WAYLAND_DEBUG log: an offer it was sent."""
        with open(err, errors="replace") as f:
            return any(re.search(r"\b(wl_data_device|zwp_primary_selection_device_v1)[@#]\d+\.selection\(",
                                 line) for line in f if " -> " not in line)

    def said(err):
        with open(err, errors="replace") as f:
            return [line for line in f if line.startswith("mwt: ")]
    # the devices of a seat said once, though globals come after them (RULES.md
    # MWT1); the others at all
    once = ("wl_data_device", "zwp_primary_selection_device_v1")
    for iface, what in (("wl_seat", "seat"), ("wl_keyboard", "keyboard"), ("wl_pointer", "pointer"),
                        ("wl_data_device_manager", "clipboard"), ("wl_data_device", "clipboard"),
                        ("zwp_primary_selection_device_manager_v1", "primary selection"),
                        ("zwp_primary_selection_device_v1", "primary selection"),
                        ("zxdg_decoration_manager_v1", "decoration"),
                        ("zxdg_toplevel_decoration_v1", "decoration"),
                        ("xdg_activation_v1", "activation")):
        err = os.path.join(mwtlib.DIR, f"oom-{iface}.err")
        win = Window(env=preload_env(so, FAIL_PROXY=iface, WAYLAND_DEBUG="client"), stderr=err)
        select(iface)
        runs = titled(win, iface)
        # with a seat it is sent its offers, objects the compositor makes; with what
        # it read after them it has taken them, and close() does not tell how it ended
        if iface != "wl_seat":
            runs = runs and mwtlib.until(lambda: selection(err)) and titled(win, iface + " after")
        lines = said(err)
        line = f"mwt: no {what}: out of memory\n"
        check(runs and win.proc.poll() is None and (lines == [line] if iface in once else line in lines),
              f"no memory for {iface}: mwt runs and says so" + (" once" if iface in once else ""),
              f"title seen: {bool(runs)}, mwt ended with {win.proc.poll()}, "
              f"mwt said: {''.join(lines).strip().split(chr(10))[-4:]}")
        win.close()
    # a seat that goes and another that comes: asked for anew (MWT1)
    reseat = preload("reseat")
    if reseat:
        flag = os.path.join(mwtlib.DIR, "reseat")
        err = os.path.join(mwtlib.DIR, "oom-reseat.err")
        win = Window(env=preload_env(f"{so} {reseat}", FAIL_PROXY="wl_data_device", RESEAT=flag),
                     stderr=err)
        runs = titled(win, "one seat")
        once = said(err)
        with open(flag, "w"):
            pass
        runs = runs and titled(win, "another seat") and not os.path.exists(flag)
        check(runs and win.proc.poll() is None and len(once) == 1
              and mwtlib.until(lambda: len(said(err)) == 2) and len(set(said(err))) == 1,
              "no memory for the clipboard of a seat and of the next: said for each once",
              f"title seen: {bool(runs)}, mwt ended with {win.proc.poll()}, "
              f"said {len(once)} times for the first, then {said(err)}")
        win.close()
    flag = os.path.join(mwtlib.DIR, "no-token")
    err = os.path.join(mwtlib.DIR, "oom-token.err")
    win = Window(env=preload_env(so, FAIL_PROXY="xdg_activation_token_v1", FAIL_PROXY_WHILE=flag), stderr=err)

    def ended():
        with open(err, errors="replace") as f:
            return f"mwt ended with {win.proc.poll()}, stderr: {' | '.join(f.read().strip().split(chr(10)))[-300:]}"
    # another window with the focus, which has had a key as a user's would (tests/bell.py)
    other = Window("sleep", "100", app_id="other", geometry="10x2")
    check(mwtlib.until(lambda: (node("other") or {}).get("focused")), "another window has the focus")
    mouse.send("key", "x")
    with open(flag, "w"):
        pass
    win.feed(b"\a\033]2;rang\a")
    read = mwtlib.until(lambda: (node("mwt") or {}).get("name") == "rang")
    check(read and win.proc.poll() is None and mwtlib.urgent() is False,
          "a BEL with no memory for its token: mwt runs and asks for nothing",
          f"title seen: {bool(read)}, urgent {mwtlib.urgent()!r}, {ended()}")
    os.unlink(flag)
    win.feed(b"\a")
    check(mwtlib.until(lambda: mwtlib.urgent() is True, 3) and win.proc.poll() is None,
          "and the next BEL asks", f"urgent {mwtlib.urgent()!r}, {ended()}")
    other.close()
    win.close()
    subprocess.run(["wl-copy", "-c"])
    subprocess.run(["wl-copy", "-p", "-c"])


def test_no_memory_later(mouse):
    """Without memory, while mwt runs, for a source of the clipboard or the
    primary selection: the old one stays and sends the new text. For the pointer's
    buffer or surface, made at the start: the compositor's pointer, and the
    first enter tries again (FAIL_PROXY_TIMES)."""
    so = preload("failproxy")
    if not so:
        return
    flag = os.path.join(mwtlib.DIR, "no-source")
    err = os.path.join(mwtlib.DIR, "oom-later.err")

    def pasted(primary, text):
        def got():
            p = subprocess.run(["wl-paste", "-n", *(["-p"] if primary else [])],
                               capture_output=True, text=True, timeout=5)
            return text in p.stdout
        return mwtlib.until(got)

    def copy(text):
        win.feed(b"\033[H\033[2J" + text.encode() + b"\033]2;" + text.encode() + b"\a")
        mwtlib.until(lambda: (node("mwt") or {}).get("name") == text)
        mouse.send("key", "ctrl+shift+a")  # the primary selection
        mouse.send("key", "ctrl+shift+c")  # and the clipboard
    win = Window(env=preload_env(so, FAIL_PROXY="wl_data_source,zwp_primary_selection_source_v1",
                                 FAIL_PROXY_WHILE=flag, WAYLAND_DEBUG="client"), stderr=err)
    mwtlib.until(lambda: (node("mwt") or {}).get("focused"))
    copy("eins")
    first = pasted(True, "eins") and pasted(False, "eins")
    with open(flag, "w"):
        pass
    copy("zwei")
    check(first and pasted(True, "zwei") and pasted(False, "zwei") and win.proc.poll() is None,
          "BOARD3: no memory for a new source: the old one sends the new text",
          f"first copied: {first}, mwt ended with {win.proc.poll()}")
    os.unlink(flag)
    win.close()
    # The pointer's picture, made at the start before the window's surface: its
    # wl_buffer (libwayland-cursor's), the first mwt asks for, and its surface,
    # the first wl_surface. The compositor's pointer then, the window's surface
    # the only one before an enter, and the first enter tries again: a pointer
    # of mwt's own, a surface with a buffer on it.
    for iface in ("wl_buffer", "wl_surface"):
        mouse.send("move", 0, 0)
        win = Window(env=preload_env(so, FAIL_PROXY=iface, FAIL_PROXY_TIMES="1", WAYLAND_DEBUG="client"),
                     stderr=err)
        try:
            win.feed(b"\033]2;away\a")
            runs = mwtlib.until(lambda: (node("mwt") or {}).get("name") == "away")
        except BrokenPipeError:
            runs = False

        def requests_now():
            with open(err, errors="replace") as f:
                return [line for line in f if " -> " in line]
        before = requests_now()
        made = sum(".create_surface(" in line for line in before)
        check(runs and win.proc.poll() is None and made == 1,
              f"no memory for the pointer's {iface}: mwt runs, with no pointer of its own",
              f"title seen: {bool(runs)}, mwt ended with {win.proc.poll()}, {made} surfaces made")

        def own():
            """set_cursor with a surface that has a buffer attached before it"""
            sent = requests_now()[len(before):]
            for k, line in enumerate(sent):
                if m := re.search(r"set_cursor\(\d+, wl_surface[@#](\d+),", line):
                    return any(re.search(rf"wl_surface[@#]{m[1]}\.attach\(wl_buffer[@#]", x) for x in sent[:k])
            return False
        if runs:
            x, y, w, h = rect()
            mouse.send("move", x + w // 2, y + h // 2)
            check(mwtlib.until(own) and win.proc.poll() is None,
                  "and the first enter sets its own", f"mwt ended with {win.proc.poll()}")
        win.close()


def test_paste_dropped(mouse):
    """MWT3: a paste there is no pipe for, or no memory, is dropped, and stderr says
    so; the next one goes through (tests/failpaste.c). The first is another's
    text, which needs a pipe, the second mwt's own, which goes to the program with
    no pipe between."""
    so = preload("failpaste")
    if not so:
        return
    flag, err, got = (os.path.join(mwtlib.DIR, f"paste.{x}") for x in ("fail", "err", "in"))

    def has(path, what):
        def there():
            with open(path, "rb") as f:
                return what in f.read()
        return mwtlib.until(there)

    def fail(what):
        with open(flag, "w") as f:
            f.write(what)
    subprocess.run(["wl-copy", "von-anderswo"], check=True)
    win = Window(env=preload_env(so, FAIL_PASTE=flag, FAIL_PASTE_SIZE="20000"), stderr=err, keep_input=got)
    mwtlib.until(lambda: (node("mwt") or {}).get("focused"))
    for what, said in (("pipe", b"mwt: paste dropped: no pipe: "), ("malloc", b"mwt: paste dropped: out of memory\n")):
        if what == "malloc":  # all that is there, more than FAIL_PASTE_SIZE of it
            win.feed(b"".join(b"%078d\r\n" % i for i in range(500)) + b"\033]2;voll\a")
            mwtlib.until(lambda: (node("mwt") or {}).get("name") == "voll")
            mouse.send("key", "ctrl+shift+a")
            mouse.send("key", "ctrl+shift+c")
        fail(what)
        mouse.send("key", "ctrl+shift+v")
        told = has(err, said)
        mouse.send("key", "x")  # comes next: nothing of the paste went before it
        alone = has(got, b"x")
        with open(got, "rb") as f:
            before = f.read()
        os.unlink(flag)
        check(told and alone and before.endswith(b"x") and len(before) == 1 and win.proc.poll() is None,
              f"a paste without {'a pipe' if what == 'pipe' else 'the memory'}: dropped, and stderr says so",
              f"said: {bool(told)}, the program got {before[:40]!r}, mwt ended with {win.proc.poll()}")
        mouse.send("key", "ctrl+shift+v")
        check(has(got, b"von-anderswo" if what == "pipe" else b"%078d\r%078d" % (498, 499)), "and the next one goes through")
        with open(got, "w"):
            pass  # empty again; the program appends
    win.close()


def test_drawing_no_memory():
    """Without memory, while mwt runs, for a pool or a buffer of a new size:
    the old one stays, mwt says so and goes on drawing in it, and a size after
    gets one. Without a wl_buffer the whole picture cannot move by starting it
    further on in its pool (buffer_scroll()): it is copied, and the picture is
    the one a window with memory shows for the same output. Without a frame
    callback each change is drawn as it comes (RULES.md MWT4). Each of these, left unchecked,
    ended mwt or left the window standing still."""
    so = preload("failproxy")
    if not so:
        return
    flag = os.path.join(mwtlib.DIR, "no-drawing")

    def titled(win, title):
        try:
            win.feed(b"\033]2;" + title.encode() + b"\a")
            return mwtlib.until(lambda: (node("mwt") or {}).get("name") == title)
        except BrokenPipeError:
            return False

    def drawn(win, text):
        """text written and shown: the picture is another one after it"""
        before = mwtlib.settle()
        try:
            win.feed(text.encode() + b"\r\n")
        except BrokenPipeError:
            return False
        return mwtlib.until(lambda: rect() and mwtlib.shot() != before)
    for iface in ("wl_shm_pool", "wl_buffer", "wl_callback"):
        err = os.path.join(mwtlib.DIR, f"oom-{iface}-later.err")
        win = Window(env=preload_env(so, FAIL_PROXY=iface, FAIL_PROXY_WHILE=flag, WAYLAND_DEBUG="client"),
                     stderr=err)
        lines = b"".join(b"%d\r\n" % i for i in range(1, 201))
        win.feed(lines)
        full = titled(win, "full")

        def pools():
            """the pools with a buffer of the window's width: both of its buffers made"""
            width = (rect() or (0, 0, 0, 0))[2]
            return len({m[1] for line in requests(err)
                        if (m := re.search(rf"wl_shm_pool[@#](\d+)\.create_buffer\(new id wl_buffer[@#]\d+, \d+, {width}, ", line))})
        both = mwtlib.until(lambda: pools() >= 2)
        with open(flag, "w"):
            pass
        steps = [full, both] + [drawn(win, f"{iface} {i}") for i in range(3)]
        shown = mwtlib.settle()
        check(all(steps) and win.proc.poll() is None, f"no memory for a {iface}: the screen scrolls on",
              f"steps {steps}, mwt ended with {win.proc.poll()}")
        if iface != "wl_callback":
            x, y, w, h = rect()
            mwtlib.resize("mwt", w + 150, h + 100)

            def said():
                with open(err, errors="replace") as f:
                    return re.search(r"^mwt: no \d+x\d+ buffer: wl_shm: ", f.read(), re.M)
            told = mwtlib.until(said)
            mwtlib.resize("mwt", w, h)
            back = mwtlib.until(lambda: (rect() or ())[2:] == (w, h)) and titled(win, "back")
            on = back and drawn(win, "zurueck")
            check(told and on and win.proc.poll() is None,
                  f"no memory for a {iface} of a new size: mwt says so and draws on in the old one",
                  f"said: {bool(told)}, back: {bool(back)}, drawn: {bool(on)}, mwt ended with {win.proc.poll()}")
            os.unlink(flag)
            since = len(requests(err))
            mwtlib.resize("mwt", w + 150, h + 100)
            check(mwtlib.until(lambda: any(re.search(rf"create_buffer\(new id wl_buffer[@#]\d+, \d+, {w + 150}, ", line)
                                           for line in requests(err)[since:])) and win.proc.poll() is None,
                  f"and with memory for a {iface} again, a new size gets a buffer", f"mwt ended with {win.proc.poll()}")
        else:
            os.unlink(flag)
            check(drawn(win, "back") and win.proc.poll() is None,
                  "and with frame callbacks again too", f"mwt ended with {win.proc.poll()}")
        win.close()
        # the same output in a window with memory: the same picture
        ref = Window()
        ref.feed(lines + b"".join(f"{iface} {i}\r\n".encode() for i in range(3)))
        titled(ref, "ref")
        same = mwtlib.settle() == shown
        ref.close()
        check(same, f"no memory for a {iface}: the picture scrolled is the one with memory")


def test_frame_begun_not_drawn():
    """A frame that is due while the compositor holds both buffers is begun
    and not drawn, and begun anew at the next: a cursor that moved in between,
    with a scroll waiting, is drawn where it is and nowhere else (RULES.md
    DRAW3). tests/holdrelease.c keeps the releases from mwt while its file is
    there; each step waits for a title, which mwt sets after the frame it
    began for the output before it."""
    so = preload("holdrelease")
    if not so:
        return
    flag = os.path.join(mwtlib.DIR, "hold")
    win = Window(env=preload_env(so, HOLD_RELEASE=flag))

    def titled(title, more=b""):
        win.feed(more + b"\033]2;" + title.encode() + b"\a")
        return mwtlib.until(lambda: (node("mwt") or {}).get("name") == title)

    def cell(img, col, row):
        cw, ch = (img.w - 2 * mwtlib.PAD) // 80, (img.h - 2 * mwtlib.PAD) // 24
        x0, y0 = mwtlib.PAD + col * cw, mwtlib.PAD + row * ch
        return {img.px(x, y) for x in range(x0, x0 + cw) for y in range(y0, y0 + ch)}

    win.feed(b"\033c\033[24;1H")
    img = mwtlib.settle()
    check(cell(img, 0, 23) != {mwtlib.BG} and cell(img, 0, 22) == {mwtlib.BG}, "the cursor is in the last row")
    with open(flag, "w"):
        pass
    # a frame in the buffer that is free; the release of the other is kept
    win.feed(b"\033[24;10Hx\033[24;1H")
    mwtlib.settle()
    # a scroll and the cursor up with its row: a frame begun, no buffer for it
    check(titled("begun", b"\r\n\033M"), "a frame begun with both buffers held", str((node("mwt") or {}).get("name")))
    # the cursor to another row: begun anew
    check(titled("anew", b"\033[10;1H"), "and begun anew", str((node("mwt") or {}).get("name")))
    # mwt is told of the releases before its next wait, which is after it
    # tried to draw: the second title has it try again
    os.unlink(flag)
    titled("let go")
    titled("drawn")
    img = mwtlib.settle()
    check(cell(img, 0, 9) != {mwtlib.BG}, "the frame drawn at the release has the cursor where it is")
    check(cell(img, 0, 22) == {mwtlib.BG}, "and not where the frame begun and not drawn had it",
          repr(sorted(cell(img, 0, 22))))
    check(cell(img, 9, 22) != {mwtlib.BG} and cell(img, 9, 23) == {mwtlib.BG}, "the row scrolled")
    win.close()


def test_release_draws(mouse):
    """A frame with both buffers held goes out once the compositor lets go of
    one (frame.h FRAME1), without more output. tests/holdrelease.c keeps the
    releases from mwt while its file is there and tells mwt of them before its
    next wait; the pointer moved over the window wakes it, and changes nothing
    in it."""
    so = preload("holdrelease")
    if not so:
        return
    flag = os.path.join(mwtlib.DIR, "hold-draws")
    win = Window(env=preload_env(so, HOLD_RELEASE=flag))

    def corner():
        img = mwtlib.shot()
        return img.px(img.w - 2 * mwtlib.PAD, img.h - 2 * mwtlib.PAD)

    win.feed(b"\033c")
    mwtlib.settle()
    with open(flag, "w"):
        pass
    win.feed(b"\033[10;10Hx")  # in the buffer that is free
    mwtlib.settle()
    # the title goes out after the frame begun for the same output
    win.feed(b"\033[41m\033[2J\033]2;red\a")
    check(mwtlib.until(lambda: (node("mwt") or {}).get("name") == "red") and corner() == mwtlib.BG,
          "both buffers held: what comes is not drawn")
    os.unlink(flag)
    x, y, w, h = rect()
    for i in range(6):
        mouse.send("move", x + w // 2 + 10 * i, y + h // 2)
        time.sleep(0.05)
    check(mwtlib.until(lambda: corner() != mwtlib.BG, 2.0), "and is once one is let go of, without more output")
    win.close()


def test_signal():
    """A signal mwt has a handler for, as `make profile` gives it one for SIGPROF,
    ends its wait in poll() with EINTR: mwt waits again and goes on."""
    so = preload("sighandler")
    if not so:
        return
    win = Window(env=preload_env(so))
    time.sleep(0.3)
    for _ in range(20):
        win.proc.send_signal(signal.SIGUSR1)
        time.sleep(0.05)
    check(win.proc.poll() is None, "20 signals with a handler: mwt goes on",
          f"exit {win.proc.returncode}")
    win.feed(b"\033]2;after the signals\a")
    check(mwtlib.until(lambda: (node("mwt") or {}).get("name") == "after the signals"),
          "and reads the pty after them", str((node("mwt") or {}).get("name")))
    win.close()


def test_pty_closed():
    """A program that lets go of the pty and runs on is gone for mwt all the same
    (shell.h SHELL11): the pty has a hangup then and nothing to read, and the
    window closes, rather than wait for a program that shows nothing more."""
    win = Window("sh", "-c", "exec sleep 30 <&- >&- 2>&-")
    check(mwtlib.until(lambda: win.proc.poll() is not None, 10.0),
          "a program that closes the pty and runs on: the window closes")
    win.close()


def test_pixels(log):
    """The pty's size in pixels is the grid's, as in VTE: the columns times the
    cell's width, the rows times its height, at the start and after a size
    that leaves a strip beside the cells (COMPAT.md); the cell from the
    minimum size mwt set, a cell and the padding."""
    out = os.path.join(mwtlib.DIR, "pixels")
    prog = ("import fcntl, signal, struct, sys, termios\n"
            "def size(*_):\n"
            "    r, c, x, y = struct.unpack('HHHH', fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))\n"
            "    open(sys.argv[1], 'a').write(f'{c} {r} {x} {y}\\n')\n"
            "signal.signal(signal.SIGWINCH, size)\n"
            "size()\n"
            "while True:\n"
            "    signal.pause()\n")
    win = Window("python3", "-c", prog, out, env={"WAYLAND_DEBUG": "client"}, stderr=log)

    def told():
        try:
            with open(out) as f:
                return [tuple(map(int, line.split())) for line in f]
        except FileNotFoundError:
            return []
    mwtlib.until(lambda: told(), 3)
    with open(log, errors="replace") as f:
        w, h = map(int, re.findall(r"\.set_min_size\((\d+), (\d+)\)", f.read())[-1])
    cw, ch = w - 2 * mwtlib.PAD, h - 2 * mwtlib.PAD
    c, r, x, y = told()[-1]
    check((x, y) == (c * cw, r * ch), "the pty's pixels are the grid's",
          f"{c}x{r}, {x}x{y} pixels, cells of {cw}x{ch}")
    n = len(told())
    mwtlib.resize("mwt", 40 * cw + 2 * mwtlib.PAD + cw // 2, 10 * ch + 2 * mwtlib.PAD + ch // 2)
    mwtlib.until(lambda: len(told()) > n, 3)
    c, r, x, y = told()[-1]
    check((c, r) == (40, 10) and (x, y) == (c * cw, r * ch),
          "and with a strip beside the cells", f"{c}x{r}, {x}x{y} pixels, cells of {cw}x{ch}")
    win.close()


SIZES = ("import fcntl, signal, struct, sys, termios\n"
         "def size(*_):\n"
         "    r, c, x, y = struct.unpack('HHHH', fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))\n"
         "    open(sys.argv[1], 'a').write(f'{c} {r} {x} {y}\\n')\n"
         "signal.signal(signal.SIGWINCH, size)\n"
         "size()\n"
         "while True:\n"
         "    signal.pause()\n")
ZOOM_MIN = mwtlib._config(r"zoom_min_pt = (\d+)")
ZOOM_MAX = mwtlib._config(r"zoom_max_pt = (\d+)")


def test_zoom(log):
    """Ctrl+Shift+PgUp, PgDn and Home (INPUT37): the font a step larger or
    smaller or as mwt started with. The window keeps its size and the grid is
    what fits it with the new cells; the program hears of each, in columns,
    rows and the grid's pixels, and the minimum size is a cell of the new ones.
    No step past zoom_min_pt and zoom_max_pt (config.h); where the grid stays
    with other cells, the program still hears of their pixels."""
    def session(name, **kw):
        out = os.path.join(mwtlib.DIR, name)
        win = Window("python3", "-c", SIZES, out, **kw)

        def told():
            try:
                with open(out) as f:
                    return [tuple(map(int, line.split())) for line in f]
            except FileNotFoundError:
                return []

        def step(key):
            n = len(told())
            mwtlib.combo(key, "ctrl", "shift")
            return mwtlib.until(lambda: len(told()) > n, 3)
        mwtlib.until(told, 3)
        return win, told, step

    def cells(size):
        c, r, x, y = size
        return x // c, y // r

    win, told, step = session("zoom", geometry="60x12", env={"WAYLAND_DEBUG": "client"}, stderr=log)
    start = told()[-1]
    box = rect()
    w, h = box[2:]
    check(step("Prior"), "Ctrl+Shift+PgUp: the program hears of a size")
    one_up = told()[-1]
    cw, ch = cells(told()[-1])
    check(cw > cells(start)[0] and ch > cells(start)[1], "its cells are larger",
          f"{cells(start)} to {(cw, ch)}")
    check(rect() == box, "the window keeps its size", f"{box} to {rect()}")
    check(told()[-1][:2] == ((w - 2 * mwtlib.PAD) // cw, (h - 2 * mwtlib.PAD) // ch),
          "and the grid is what fits it with the new cells", f"{told()[-1]} in {w}x{h}")
    # the pty hears of the grid a moment before the min size goes out
    def least():
        with open(log, errors="replace") as f:
            return tuple(map(int, re.findall(r"\.set_min_size\((\d+), (\d+)\)", f.read())[-1]))
    want = (cw + 2 * mwtlib.PAD, ch + 2 * mwtlib.PAD)
    check(mwtlib.until(lambda: least() == want, 3), "the minimum size is a cell of the new ones",
          f"{least()}, cells of {cw}x{ch}")
    check(step("Next") and told()[-1] == start, "Ctrl+Shift+PgDn takes the step back", repr(told()[-1]))
    check(step("Next") and told()[-1][0] > start[0] and cells(told()[-1])[0] < cells(start)[0],
          "and one more makes the cells smaller than they were", f"{start} to {told()[-1]}")
    check(step("Prior") and step("Prior") and step("Prior") and told()[-1][0] < start[0],
          "three steps up from there", repr(told()[-1]))
    check(step("Home") and told()[-1] == start, "Ctrl+Shift+Home: the font mwt started with", repr(told()[-1]))
    check(not step("Home"), "and nothing more at that size", repr(told()[-1]))
    check(rect() == box, "the window as it was throughout", f"{box} to {rect()}")
    win.close()

    # held: sway repeats after 600 ms at 25 a second, faster than resize_delay_ms
    win, told, step = session("zoom-held", geometry="60x12")
    w, h = rect()[2:]
    held = subprocess.Popen(["wtype", "-k", "Shift_L", "-M", "ctrl", "-M", "shift", "-P", "Prior",
                             "-s", "1500", "-p", "Prior", "-m", "shift", "-m", "ctrl"])
    # one step's size: the press's own, not the repeats'
    if not check(mwtlib.until(lambda: len(told()) > 1, 3) and told()[1] == one_up,
                 "a press held: first the size of one step", f"{told()}, one step {one_up}"):
        held.wait()
        win.close()
        return
    first = told()[1]
    held.wait()
    mwtlib.until(lambda: len(told()) > 2, 2)
    sizes = told()[1:]
    check(len(sizes) == 2 and cells(sizes[1])[1] > cells(first)[1] + 2,
          "the repeats grow the font and the program gets one size for them, once they rest",
          f"{len(sizes)} sizes: {sizes}")
    cw, ch = cells(sizes[-1])
    check(sizes[-1][:2] == ((w - 2 * mwtlib.PAD) // cw, (h - 2 * mwtlib.PAD) // ch),
          "and the grid is what fits the window with the last cells", f"{sizes[-1]} in {w}x{h}")
    win.close()

    # 4x2 cells of the largest font: a point less leaves the grid, not the cells
    win, told, step = session("zoom-max", geometry="4x2", font=f"monospace:size={ZOOM_MAX}")
    start = told()[-1]
    check(not step("Prior"), f"at {ZOOM_MAX} pt no step up", repr(told()[-1]))
    check(step("Next") and told()[-1][:2] == start[:2] and told()[-1][2:] != start[2:],
          "a step down that keeps the grid tells the program the cells' pixels", f"{start} to {told()[-1]}")
    check(step("Prior") and told()[-1] == start and not step("Prior"), f"up again to {ZOOM_MAX} pt and no further",
          repr(told()[-1]))
    win.close()
    win, told, step = session("zoom-min", geometry="80x24", font=f"monospace:size={ZOOM_MIN}")
    start = told()[-1]
    check(not step("Next"), f"at {ZOOM_MIN} pt no step down", repr(told()[-1]))
    check(step("Prior") and step("Next") and told()[-1] == start and not step("Next"),
          f"up and down again to {ZOOM_MIN} pt and no further", repr(told()[-1]))
    win.close()


def resize_drag(mouse, log, x0, y0, legs):
    """The window resized with Super and the right button from x0, y0, which
    sway takes from the edges nearest it, well inside the window: each
    leg a point gone to in steps 20 ms apart, then a pause in seconds, the
    button held throughout. The press waits for the pointer in the window by
    log, mwt's Wayland log: one that has just appeared where the last one
    went does not have it at once, and the press went past it."""
    def inside():
        ev = re.findall(r"wl_pointer#\d+\.(enter|leave)\(", open(log, errors="replace").read())
        return ev and ev[-1] == "enter"
    for i in range(50):
        mouse.send("move", x0 + i % 2, y0)
        if mwtlib.until(inside, 0.1):
            break
    mouse.send("hold", "super")
    mouse.send("down", "right")
    x, y = x0, y0
    for tx, ty, pause in legs:
        for i in range(1, 11):
            mouse.send("move", x + (tx - x) * i // 10, y + (ty - y) * i // 10)
            time.sleep(0.02)
        x, y = tx, ty
        time.sleep(pause)
    mouse.send("up", "right")
    mouse.send("release", "super")


def test_resize_delay(mouse):
    """While the pointer resizes the window, the grid follows only once the
    size rests resize_delay_ms or the resize ends (config.h): the shell hears
    of no size in between."""
    out = os.path.join(mwtlib.DIR, "drag-sizes")
    prog = ("import fcntl, signal, struct, sys, termios\n"
            "def size(*_):\n"
            "    r, c = struct.unpack('HHHH', fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))[:2]\n"
            "    open(sys.argv[1], 'a').write(f'{c} {r}\\n')\n"
            "signal.signal(signal.SIGWINCH, size)\n"
            "size()\n"
            "while True:\n"
            "    signal.pause()\n")
    mwtlib.swaymsg("floating_modifier", "Mod4", "normal")
    log = os.path.join(mwtlib.DIR, "drag.log")
    win = Window("python3", "-c", prog, out, geometry="40x10",
                 env={"WAYLAND_DEBUG": "client"}, stderr=log)

    def told():
        try:
            with open(out) as f:
                return [tuple(map(int, line.split())) for line in f]
        except FileNotFoundError:
            return []

    def cells():
        w, h = rect()[2:]
        return (w - 2 * mwtlib.PAD) // cw, (h - 2 * mwtlib.PAD) // ch
    mwtlib.until(lambda: told(), 3)
    x, y, w, h = rect()
    cw, ch = (w - 2 * mwtlib.PAD) // 40, (h - 2 * mwtlib.PAD) // 10
    n = len(told())
    resize_drag(mouse, log, x + w * 3 // 4, y + h * 3 // 4, [(x + w + 300, y + h + 200, 0)])
    mwtlib.until(lambda: len(told()) > n and told()[-1] == cells(), 3)
    time.sleep(0.3)
    got = told()[n:]
    check(len(got) == 1 and got[0] == cells() and cells() != (40, 10),
          "a resize with the pointer: the shell hears the size it ends at, once",
          f"{got}, the window's {cells()}")
    x, y, w, h = rect()
    n = len(told())
    resize_drag(mouse, log, x + w * 3 // 4, y + h * 3 // 4,
                [(x + w - 150, y + h - 100, 0.4), (x + w - 250, y + h - 150, 0)])
    mwtlib.until(lambda: len(told()) > n + 1 and told()[-1] == cells(), 3)
    time.sleep(0.3)
    got = told()[n:]
    check(len(got) == 2 and got[-1] == cells(),
          "and once more where the size rested during it", f"{got}, the window's {cells()}")
    win.close()


def test_sync_commit(log):
    """A configure acked while mode 2026 holds the picture is committed with
    it all the same, and the mode stays, as the size does (frame.h FRAME7):
    another window takes the focus, and sway tells mwt so in a configure. The
    hold is ten seconds (tests/slowtimer.c), so that a second window's start
    fits in it."""
    so = preload("slowtimer")
    if not so:
        return
    reply = os.path.join(mwtlib.DIR, "sync-commit")
    open(reply, "wb").close()
    with Window(env=preload_env(so, WAYLAND_DEBUG="client", MWT_SLOW_TIMER="1000:10000"),
                stderr=log, keep_input=reply) as win:
        win.feed(b"\033c")
        blank = mwtlib.settle()

        def held():
            at = os.path.getsize(reply)
            win.feed(b"\033[?2026$p")
            return mwtlib.until(lambda: b"\033[?2026;1$y" in open(reply, "rb").read()[at:], 2.0)
        win.feed(b"\033[?2026h\033[41m\033[2J")
        check(held(), "mode 2026 is set")
        before = acks(log)
        with Window(app_id="mwt-other"):
            got = mwtlib.until(lambda: committed_after_ack(log, before), 3.0)
            still = held()
            mwtlib.swaymsg('[app_id="mwt"]', "focus")
        check(got, "a configure acked while 2026 is set is committed")
        check(still, "and 2026 stays set, the size being the same")
        win.feed(b"\033[?2026l")
        check(mwtlib.until(lambda: mwtlib.shot() != blank), "the reset draws what came")


def test_sync_no_timer():
    """Without a timer mwt holds no picture: one that nothing ends would
    freeze the window (RULES.md MWT2, frame.h FRAME6, tests/failtimerfd.c)."""
    so = preload("failtimerfd")
    if not so:
        return
    reply = os.path.join(mwtlib.DIR, "sync-no-timer")
    open(reply, "wb").close()
    with Window(env=preload_env(so), keep_input=reply) as win:
        win.feed(b"\033c")
        blank = mwtlib.settle()
        win.feed(b"\033[?2026h\033[41m\033[2J\033[?2026$p")
        # nothing would end a hold here: the 3 s are a bound, not a guess
        check(mwtlib.until(lambda: mwtlib.shot() != blank, 3.0), "without a timer 2026 holds no picture")
        check(mwtlib.until(lambda: b"\033[?2026;4$y" in open(reply, "rb").read()),
              "and DECRQM says mwt has no 2026", repr(open(reply, "rb").read()[-80:]))
    # a timer that cannot be set: the first set ends with its read, and from
    # then on there is no 2026
    open(reply, "wb").close()
    with Window(env=preload_env(so, FAILTIMERFD="settime"), keep_input=reply) as win:
        win.feed(b"\033c")
        blank = mwtlib.settle()
        win.feed(b"\033[?2026h\033[41m\033[2J")
        check(mwtlib.until(lambda: mwtlib.shot() != blank, 3.0),
              "with a timer that cannot be set 2026 holds no picture")
        win.feed(b"\033[?2026h\033[?2026$p")
        check(mwtlib.until(lambda: b"\033[?2026;4$y" in open(reply, "rb").read()),
              "and after it DECRQM says mwt has no 2026", repr(open(reply, "rb").read()[-80:]))


def test_sync_first():
    """Before the first picture there is none to hold: output that sets 2026
    before mwt's first configure is drawn with it (frame.h FRAME7). The
    configure comes late (tests/lateconfigure.c), the hold is ten seconds
    (tests/slowtimer.c), and the program sets 2026 again every 0.1 s, which
    wakes mwt and gives it no more time (VT45)."""
    late, slow = preload("lateconfigure"), preload("slowtimer")
    if not late or not slow:
        return
    prog = ("printf '\\033[?2026h\\033[41m\\033[2J'; "
            "while :; do printf '\\033[?2026h'; sleep 0.1; done")
    with Window("sh", "-c", prog, env=preload_env(f"{late} {slow}", MWT_SLOW_TIMER="1000:10000")):
        # sway maps a window at its first picture: held, it would come only
        # with the ten seconds
        check(mwtlib.until(lambda: mwtlib.rect("mwt") is not None, 3.0), "the window shows, 2026 set before it")


def both_at_once(win, w, h, data):
    """mwt stopped until a configure of w x h and data from its program wait for
    it, so that one poll() finds both: the configure by sway's log
    (SWAY_WAYLAND_DEBUG, make wayland), data by the program, cat, which has taken
    all of it and sleeps again. Not by what /proc says it wrote: cat has splice()
    do that since coreutils 9.11, which is not counted there."""
    slog = os.path.join(mwtlib.DIR, "sway.log")
    pid = node("mwt")["pid"]
    child = subprocess.run(["pgrep", "-o", "-P", str(pid)], capture_output=True, text=True).stdout.strip()

    def written():
        left = struct.unpack("i", fcntl.ioctl(win.out, termios.FIONREAD, bytes(4)))[0]
        with open(f"/proc/{child}/stat") as f:  # asked after the fifo: between the two it runs
            return not left and f.read().rpartition(") ")[2][0] == "S"

    def sent():
        with open(slog, errors="replace") as f:
            f.seek(at)
            return re.search(rf"-> xdg_toplevel[@#]\d+\.configure\({w}, {h},", f.read())
    # at rest it waits in poll(): stopped between that and its read, it would find
    # the configure in that turn and data in the next
    mwtlib.settle()
    os.kill(pid, signal.SIGSTOP)
    try:
        at = os.path.getsize(slog)
        mwtlib.resize("mwt", w, h)
        win.feed(data)
        here = mwtlib.until(written)
        if os.environ.get("SWAY_WAYLAND_DEBUG"):
            here = mwtlib.until(sent) and here
        time.sleep(0.1)  # from the log to the socket
    finally:
        os.kill(pid, signal.SIGCONT)
    return bool(here)


def test_sync_new_size(log):
    """A new size whose configure comes in one poll with output that sets 2026
    anew is committed with a picture of that size, not with the one held
    (frame.h FRAME6). With its frame callback held (tests/holdframe.c) mwt reads
    the pty before it draws (FRAME4); stopped, it finds both at once. So the set
    comes before the new size's picture, and ends with it: DECRQM says so within
    the hold, which is ten seconds (tests/slowtimer.c)."""
    so, slow = preload("holdframe"), preload("slowtimer")
    if not so or not slow:
        return
    hold = os.path.join(mwtlib.DIR, "holdframe")
    reply = os.path.join(mwtlib.DIR, "new-size-reply")
    open(reply, "wb").close()
    win = Window(env=preload_env(f"{so} {slow}", WAYLAND_DEBUG="client", MWT_HOLD_FRAME=hold,
                                 MWT_SLOW_TIMER="1000:10000"), stderr=log, app_id="mwt", keep_input=reply)
    win.feed(b"\033c")
    mwtlib.settle()
    open(hold, "w").close()  # the callback of the next frame does not come
    win.feed(b"a\033]2;drawn\007")
    check(mwtlib.until(lambda: (node("mwt") or {}).get("name") == "drawn"), "a frame is pending")
    with open(log) as f:
        start = len(f.readlines())
    check(both_at_once(win, 500, 300, b"\033[?2026hb"), "a new size and 2026 set, both at once")

    def first():
        """From the new size's configure to the first commit of the window after it."""
        with open(log) as f:
            lines = f.readlines()[start:]
        at = [i for i, line in enumerate(lines) if ".configure(500, 300," in line]
        for i in range(at[0] if at else len(lines), len(lines)):
            if re.search(r"-> .*wl_surface[@#]\d+\.commit\(", lines[i]):
                return lines[at[0]:i + 1]
        return None
    check(mwtlib.until(lambda: first() is not None, 2.0), "the new size is committed")
    got = first() or []
    check(any(".attach(" in line for line in got), "with a picture of its own, not the one held",
          "".join(got)[-600:])
    win.feed(b"\033[?2026$p")

    def answer():
        return re.search(rb"\033\[\?2026;(\d)\$y", open(reply, "rb").read())
    mwtlib.until(answer)
    check(answer() and answer().group(1) == b"2", "and with what was read with it: the set before it ends",
          f"DECRQM says {answer() and answer().group(1)}")
    os.unlink(hold)
    win.close()


def test_old_callback(log):
    """A frame drawn for a configure before the one before it was done: the next
    waits for its callback, and the older one's ends no wait (RULES.md MWT4).
    tests/lateframe.c has the older one come after the newer was asked for, and
    keeps the newer while its file is there."""
    so = preload("lateframe")
    if not so:
        return
    late = os.path.join(mwtlib.DIR, "lateframe")
    win = Window(env=preload_env(so, WAYLAND_DEBUG="client", MWT_LATE_FRAME=late), stderr=log, app_id="mwt")

    def titled(title, more=b""):
        win.feed(more + b"\033]2;" + title.encode() + b"\a")
        return mwtlib.until(lambda: (node("mwt") or {}).get("name") == title)

    def middle():
        img = mwtlib.shot()
        return img.px(img.w // 2, img.h // 2)

    win.feed(b"\033c")
    mwtlib.settle()
    with open(late, "w"):
        pass
    check(titled("pending", b"a"), "a frame is pending")
    before = acks(log)
    mwtlib.resize("mwt", 500, 300)
    check(mwtlib.until(lambda: committed_after_ack(log, before), 3.0), "one for a configure does not wait for it")

    def done():
        """Whether the last frame asked for is done in mwt's log, which says so
        before tests/lateframe.c keeps it: sway sends all it owes together, so
        the older one's has come."""
        with open(log, errors="replace") as f:
            lines = f.readlines()
        at = [(i, m[1]) for i, line in enumerate(lines)
              if (m := re.search(r"\.frame\(new id wl_callback[@#](\d+)\)", line))]
        return any(re.search(rf"wl_callback[@#]{at[-1][1]}\.done\(", line) for line in lines[at[-1][0]:])
    check(mwtlib.until(done), "both are done")
    # two titles: the second is read after mwt had the time to draw the first's output
    held = titled("red", b"\033[41m\033[2J") and titled("after")
    mwtlib.settle()
    check(held and middle() == mwtlib.BG, "the next does, and the callback of the one before does not end that",
          f"titles {bool(held)}, {middle():06x}")
    os.unlink(late)
    titled("let go")
    titled("drawn")
    check(mwtlib.until(lambda: middle() != mwtlib.BG, 2.0), "its own callback does")
    win.close()


def test_sync_stop_first(log):
    """A reset of 2026 that ends a picture has it drawn before the output after
    it only where the compositor takes a frame then (RULES.md MWT2). Before the
    first configure it takes none: nothing goes out but the commit that asks for
    that configure, which comes late (tests/lateconfigure.c). The window shows
    all the same."""
    late, slow = preload("lateconfigure"), preload("slowtimer")
    if not late or not slow:
        return
    prog = ("printf '\\033[?2026h\\033[41m\\033[2J\\033[?2026l\\033[?2026h'; "
            "while :; do sleep 0.1; printf '\\033[?2026h'; done")
    with Window("sh", "-c", prog, env=preload_env(f"{late} {slow}", WAYLAND_DEBUG="client",
                                                  MWT_SLOW_TIMER="1000:10000"), stderr=log):
        check(mwtlib.until(lambda: mwtlib.rect("mwt") is not None, 3.0),
              "the window shows, a picture ended before its first configure")
    lines = requests(log)
    ack = next((i for i, line in enumerate(lines) if ".ack_configure(" in line), len(lines))
    sid = main_surface(lines)
    early = [line for line in lines[:ack] if re.search(rf"wl_surface[@#]{sid}\.(attach|frame|commit)\(", line)]
    check(ack < len(lines) and len(early) == 1 and ".commit(" in early[0],
          "and nothing of it goes out before that", "".join(early)[-400:])


def test_sync_stop_new_size():
    """A picture that a reset of 2026 ends goes out before the output after it
    also where the last frame is not done, for a configure acked (RULES.md MWT2):
    a set after it holds then, as the new size has its picture. Drawn only after
    all the output, the set would be one before that picture, and be reset.
    As in test_sync_new_size mwt finds the configure and the output at once
    (tests/holdframe.c); the hold is ten seconds (tests/slowtimer.c)."""
    so, slow = preload("holdframe"), preload("slowtimer")
    if not so or not slow:
        return
    hold = os.path.join(mwtlib.DIR, "holdframe-stop")
    reply = os.path.join(mwtlib.DIR, "sync-stop")
    open(reply, "wb").close()
    win = Window(env=preload_env(f"{so} {slow}", MWT_HOLD_FRAME=hold, MWT_SLOW_TIMER="1000:10000"),
                 app_id="mwt", keep_input=reply)

    def titled(title):
        return mwtlib.until(lambda: (node("mwt") or {}).get("name") == title)

    win.feed(b"\033c")
    mwtlib.settle()
    open(hold, "w").close()  # the callback of the next frame does not come
    win.feed(b"a\033]2;pending\a")
    check(titled("pending"), "a frame is pending")
    check(both_at_once(win, 500, 300, b"\033[?2026hb\033[?2026l\033[?2026hc\033]2;both\a") and titled("both"),
          "a new size, a picture ended and 2026 set again, all at once")
    at = os.path.getsize(reply)
    win.feed(b"\033[?2026$p")

    def answer():
        return re.search(rb"\033\[\?2026;(\d)\$y", open(reply, "rb").read()[at:])
    mwtlib.until(answer)
    got = answer()
    check(got and got.group(1) == b"1", "the picture goes out in the new size, and the set after it holds",
          f"DECRQM says {got and got.group(1)}")
    os.unlink(hold)
    win.close()


def test_first_resizing():
    """The first configure gives the window its size and its grid at once, also
    one that says the pointer resizes it (tests/firstresizing.c): there is no
    grid yet to keep until the size rests (config.h, resize_delay_ms)."""
    so = preload("firstresizing")
    if not so:
        return
    with Window(env=preload_env(so)):
        check(mwtlib.until(lambda: mwtlib.rect("mwt") is not None, 3.0),
              "the window shows, its first configure one of a resize")


def main():
    mouse = Mouse()
    test_hidden(os.path.join(mwtlib.DIR, "hidden.log"))
    test_min_size(os.path.join(mwtlib.DIR, "minsize.log"))
    test_sync_commit(os.path.join(mwtlib.DIR, "sync.log"))
    test_sync_no_timer()
    test_sync_first()
    test_sync_new_size(os.path.join(mwtlib.DIR, "newsize.log"))
    test_old_callback(os.path.join(mwtlib.DIR, "old-callback.log"))
    test_sync_stop_first(os.path.join(mwtlib.DIR, "stop-first.log"))
    test_sync_stop_new_size()
    test_first_resizing()
    test_click(os.path.join(mwtlib.DIR, "click.log"), mouse)
    test_title(os.path.join(mwtlib.DIR, "title.log"))
    test_flood_frames(os.path.join(mwtlib.DIR, "flood.log"))
    test_long_names()
    test_start_token()
    test_signal()
    test_pty_closed()
    test_min_versions()
    test_no_memory(mouse)
    test_no_memory_later(mouse)
    test_paste_dropped(mouse)
    test_drawing_no_memory()
    test_frame_begun_not_drawn()
    test_release_draws(mouse)
    test_pixels(os.path.join(mwtlib.DIR, "pixels.log"))
    test_zoom(os.path.join(mwtlib.DIR, "zoom.log"))
    test_resize_delay(mouse)
    mouse.close()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
