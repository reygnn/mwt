#!/usr/bin/env python3
"""What real programs draw after a resize, through the VT core alone (vtpty).

RESIZE.md's rules for another width came from what a shell's line editor and a
pager do with the rows they have on the screen, and three sets of them fell to
bash, fish and less -X run by hand. This runs those programs, and zsh: each
case prints lines, resizes, and then looks at every row of the history and the
screen.

  once     the resize adds no prompt: there are as many as before it
  whole    a row is a prompt's, empty, or a piece of one line the command
           printed: nothing drew over the output, and every line that began
           a row before the resize begins one after it
  kept     the lines that were in the history before the resize are there
           after it, every character; a window that grew by n rows may have
           taken the last n of them back onto the screen, where they are the
           screen's rows to cut and the program's to draw on. With the prompt
           marked (OSC 133 ; A: fish does, bash and zsh told to) the lines of
           the screen above it are kept as well, and none is the screen's to cut
  marked   the row the prompt begins in has the mark, where the shell sends it
  works    the next command typed runs, and its output is there

A program that is not installed is left out with a line "info:". Words on the
command line pick the cases that have them all in their name:
tests/programs.py bash typed taller
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VTPTY = os.environ.get("VTPTY", os.path.join(ROOT, "vtpty"))
ONLY = sys.argv[1:]
fails = 0


def wanted(what):
    return all(w in what for w in ONLY)


def ok(what):
    print(f"ok: {what}", flush=True)


def fail(what):
    global fails
    fails += 1
    print(f"FAIL: {what}", flush=True)
    if os.environ.get("MWT_FAIL_FAST"):
        sys.exit(1)


def check(cond, what, detail=""):
    if cond:
        ok(what)
    else:
        fail(f"{what}{': ' + detail if detail else ''}")
    return cond


class Row:
    def __init__(self, line):
        self.kind, wrap, self.text = (line.split(" ", 2) + [""])[:3]
        self.wrap = int(wrap)


class Term:
    """A program behind the VT core. HOME is a directory of its own, TERM is
    mwt with the entry of this tree, as mwt sets it where the entry is there."""

    def __init__(self, argv, cols=80, rows=24, hist=2000, files=None):
        self.home = tempfile.mkdtemp(prefix="mwt-programs-")
        subprocess.run(["tic", "-x", "-o", os.path.join(self.home, "terminfo"),
                        os.path.join(ROOT, "mwt.info")], check=True)
        for name, text in (files or {}).items():
            with open(os.path.join(self.home, name), "w") as f:
                f.write(text)
        env = {"HOME": self.home, "TERM": "mwt", "TERMINFO": os.path.join(self.home, "terminfo"),
               "COLORTERM": "truecolor", "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
               "LANG": "C.UTF-8", "LC_ALL": "C.UTF-8", "XDG_CONFIG_HOME": os.path.join(self.home, "config"),
               "XDG_DATA_HOME": os.path.join(self.home, "data"), "PS1": "P> ", "LESS": "", "LESSHISTFILE": "-"}
        self.cols, self.rows = cols, rows
        self.p = subprocess.Popen([VTPTY, str(cols), str(rows), str(hist)] + argv, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, env=env, cwd=self.home, text=True, encoding="utf-8",
                                  errors="replace")

    def cmd(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()
        out = []
        while True:
            l = self.p.stdout.readline()
            if not l:
                raise RuntimeError(f"vtpty ended at {line!r}")
            l = l.rstrip("\n")
            if l == "ok" or l.startswith("ok ") or l.startswith("no "):
                return out, l
            out.append(l)

    def send(self, text):
        self.cmd("send " + text.encode().hex())

    def settle(self, ms=150):
        return self.cmd(f"settle {ms}")[1]

    def prompts(self):
        return sum(r.text.count("P> ") for r in self.dump())

    def run(self, command):
        """The command typed with its Return, until the shell has its next
        prompt out and rests."""
        before = self.prompts()
        self.send(command + "\r")
        for _ in range(100):
            self.settle(50)
            if self.prompts() > before:
                break
        self.settle()

    def resize(self, cols, rows):
        self.cmd(f"resize {cols} {rows}")
        self.cols, self.rows = cols, rows
        self.settle()

    def dump(self):
        out, _ = self.cmd("dump")
        return [Row(l) for l in out[:-1]]

    def state(self):
        """The rows and the cursor's row, counted from the oldest of them."""
        out, _ = self.cmd("dump")
        rows = [Row(l) for l in out[:-1]]
        return rows, sum(r.kind == "h" for r in rows) + int(out[-1].split()[2])

    def lines(self, rows=None):
        """The text of the lines: rows that a join holds together are one."""
        lines, cur = [], None
        for r in rows if rows is not None else self.dump():
            cur = (cur or "") + r.text
            if not r.wrap:
                lines.append(cur)
                cur = None
        return lines + ([cur] if cur is not None else [])

    def close(self):
        try:
            self.p.stdin.close()
            self.p.wait(timeout=5)
        except Exception:
            self.p.kill()
        shutil.rmtree(self.home, ignore_errors=True)



# ---- what the cases print and where the window goes ------------------------------

def out_lines(n=30):
    """Lines that name themselves, shorter than the window, as wide, and wider;
    no letter of theirs is in a prompt."""
    lens = [100, 24, 60, 131, 59, 61, 7, 88]
    return ["L%02d:" % i + "".join(chr(97 + (i * 7 + j * 3) % 26) for j in range(lens[i % 8] - 4))
            for i in range(n)]


OUT = out_lines()
COLS, ROWS = 60, 10
NARROW, WIDE = 40, 90
# Every way a window changes, in one step and in two: n narrower, w wider, t
# taller, s shorter, = as at the start.
MOVES = {
    "narrower": ["n="],
    "wider": ["w="],
    "narrower and back": ["n=", "=="],
    "wider and back": ["w=", "=="],
    "taller": ["=t"],
    "shorter": ["=s"],
    "narrower and taller": ["nt"],
    "narrower and shorter": ["ns"],
    "wider and taller": ["wt"],
    "wider and shorter": ["ws"],
    "narrower and shorter, and back": ["ns", "=="],
}
WIDTH_ONLY = ("narrower", "wider", "narrower and back", "wider and back")


def sizes(name, rows=ROWS):
    return [({"n": NARROW, "w": WIDE, "=": COLS}[m[0]], {"t": rows + 6, "s": max(2, rows // 2), "=": rows}[m[1]])
            for m in MOVES[name]]


SHELLS = {
    "bash": ["bash", "--norc", "--noprofile", "-i"],
    # the prompt of one row; no greeting, no suggestions drawn behind the cursor
    "fish": ["fish", "--no-config", "-C",
             "function fish_prompt; echo -n 'P> '; end; function fish_greeting; end; "
             "set -g fish_autosuggestion_enabled 0"],
    # a prompt of two rows, as many have it: fish counts both
    "fish, a prompt of two rows": ["fish", "--no-config", "-C",
                                   "function fish_prompt; echo 'T> top'; echo -n 'P> '; end; "
                                   "function fish_greeting; end; set -g fish_autosuggestion_enabled 0"],
    # no rc but its own (-d: none of /etc), the prompt from it
    "zsh": ["zsh", "-d", "-i"],
    # bash and zsh send no mark of their own: the prompt begins with it
    "bash, the prompt marked": ["bash", "--noprofile", "--rcfile", "mark.bashrc", "-i"],
    "zsh, the prompt marked": ["zsh", "-d", "-i"],
}
# Files a shell reads at its start, in its HOME. zsh's mark of a missing line
# feed is fish's here: the same one cell, blanks to the row's end behind it.
ZSHRC = "PROMPT_EOL_MARK='\u23ce'\nunsetopt beep\n"
RC = {"zsh": {".zshrc": "PS1='P> '\n" + ZSHRC},
      "bash, the prompt marked": {"mark.bashrc": r"PS1='\[\e]133;A\a\]P> '" + "\n"},
      "zsh, the prompt marked": {".zshrc": r"PS1=$'%{\e]133;A\a%}P> '" + "\n" + ZSHRC}}
# The shells whose prompt has the mark: fish from 4.0 on
MARKED = ("fish", "fish, a prompt of two rows", "bash, the prompt marked", "zsh, the prompt marked")
CLEAR = r"printf '\033[H\033[2J\033[3J'"
MARK = "⏎"  # fish's mark of a missing line feed, blanks to the row's end behind it


def start(shell, files=None, rows=ROWS):
    """The shell at its prompt on an empty screen with an empty history, or None."""
    argv = SHELLS[shell]
    if not shutil.which(argv[0]):
        return None
    t = Term(argv, COLS, rows, files=dict({"out.txt": "\n".join(OUT) + "\n"}, **RC.get(shell, {}), **(files or {})))
    for _ in range(40):
        t.settle(250)
        if t.prompts():
            break
    else:
        fail(f"{shell}: no prompt")
        t.close()
        return None
    t.send(CLEAR + "\r")  # no prompt more than before: nothing to wait for but rest
    t.settle()
    return t


def kept_lines(t):
    """The lines a resize keeps: those that are in the history as a whole, and
    with a prompt marked at or above the cursor those of the screen above it
    (RESIZE.md P3). And whether there is such a mark."""
    rows, cy = t.state()
    marks = [i for i, r in enumerate(rows) if r.kind == "p" and i <= cy]
    rows = rows[:marks[-1]] if marks else [r for r in rows if r.kind == "h"]
    while rows and rows[-1].wrap:  # the line that goes on into the rows that are cut
        rows.pop()
    return t.lines(rows), bool(marks)


class Before:
    """What there is before the window changes, to hold what is there after
    against: a program that draws over its own output before any resize (bash,
    once its command line is taller than the window) is not the resize's."""

    def __init__(self, t):
        rows = t.dump()
        texts = [r.text for r in rows]
        self.rows = t.rows
        self.prompts = sum(x.count("P> ") for x in texts)
        self.tops = sum(x.count("T> top") for x in texts)
        self.heads = [h for h in OUT if any(x.startswith(h[:4]) for x in texts)]
        self.kept, self.marked = kept_lines(t)


def settled(t, look):
    """look()'s findings, a list of (holds, what, why not), once they all hold or
    the program has had a second more: under load an editor is still drawing when
    the pty first rests, its prompt erased and not yet written again."""
    for _ in range(5):
        found = look()
        if all(f[0] for f in found):
            break
        t.settle(200)
    for f in found:
        check(*f)


def judge(t, what, b, expect=(), later=0, once=True):
    """once, whole and kept over all rows as they are now. expect: what a row
    may show besides the lines printed; later: commands run since b."""
    def look():
        rows = t.dump()
        texts = [r.text for r in rows]
        found = []
        if once:
            prompts = sum(x.count("P> ") for x in texts)
            found.append((prompts == b.prompts + later, f"{what}: once: the resize adds no prompt",
                          f"{b.prompts} before, {prompts - later} after: {[x[:24] for x in texts if 'P> ' in x]}"))
            if b.tops:
                tops = sum(x.count("T> top") for x in texts)
                found.append((tops == b.tops + later, f"{what}: once: nor a first row of the prompt",
                              f"{b.tops} before, {tops - later} after"))
        allowed = OUT + list(expect) + ["P> ", "T> top"]
        wrong = [x for x in texts
                 if x.rstrip() and not any(x in a or (MARK in x and x.rstrip() in a) for a in allowed)]
        found.append((not wrong, f"{what}: whole: every row is a prompt's or a piece of one line printed",
                      f"{wrong[:3]}"))
        gone = [h[:4] for h in b.heads if not any(x.startswith(h[:4]) for x in texts)]
        found.append((not gone, f"{what}: whole: every line that began a row begins one", f"{gone[:6]} do not"))
        grew = max(0, t.rows - b.rows)
        kept = b.kept[:len(b.kept) - grew] if grew and not b.marked else b.kept
        it = iter(t.lines(rows))
        lost = [k for k in kept if not any(k == l for l in it)]
        found.append((not lost, f"{what}: kept: the lines of the history"
                      + (" and above the prompt" if b.marked else "") + " are there, every character",
                      f"{len(lost)} of {len(kept)} are not, first {[x[:40] for x in lost[:1]]}"))
        return found
    settled(t, look)


def works(t, what, mark):
    t.run(f"echo {mark}")
    texts = [r.text for r in t.dump()]
    check(mark in texts, f"{what}: works: the next command runs and its output is a row", f"{texts[-4:]}")


# ---- the cases ---------------------------------------------------------------------

def at_the_prompt(shell):
    """Output that fills the history and the screen, the shell waiting."""
    for name in MOVES:
        what = f"{shell}, at the prompt, {name}"
        t = wanted(what) and start(shell)
        if not t:
            continue
        t.run("cat out.txt")
        b = Before(t)
        if shell in MARKED:
            check(b.marked, f"{what}: marked: the prompt's row has the mark")
        for c, r in sizes(name):
            t.resize(c, r)
        expect = ["P> cat out.txt"]
        judge(t, what, b, expect)
        works(t, what, "MARK-1")
        judge(t, what + ", a command later", b, expect + ["P> echo MARK-1", "MARK-1"], later=1)
        t.close()


def typing(shell, length, rows=ROWS):
    """A command line typed and not sent yet: of two rows, and taller than the
    window, which begins in the history then."""
    for name in MOVES:
        what = f"{shell}, a command line of {length} typed" + (f" in {rows} rows" if rows != ROWS else "") + f", {name}"
        t = wanted(what) and start(shell, rows=rows)
        if not t:
            continue
        t.run("cat out.txt")
        word = "w" * length
        t.send("echo " + word)
        t.settle()
        b = Before(t)
        for c, r in sizes(name, rows):
            t.resize(c, r)
        before = t.prompts()
        t.send("\r")
        for _ in range(100):
            t.settle(50)
            if word in t.lines():
                break
        t.settle()
        lines = t.lines()
        check(word in lines, f"{what}: works: the command runs as it was typed, its output one line",
              f"{[l[:30] + '..' + str(len(l)) for l in lines if l.startswith('w')]}")
        # A command line taller than the window: its editor draws it again from
        # the window's first row, and the beginning stays in the history as it
        # was, a prompt more. bash does at each resize that leaves the line
        # taller than the window, fish at every resize, and with main's resize,
        # which cut every row, the same. Counted is bash where the window, taller,
        # holds the line again: there a taller window of another width took back
        # rows laid out anew and the prompt stood twice, before R5 cut that line.
        once = length < 200 or (shell == "bash" and t.rows > b.rows)
        # zsh shows a command line taller than the window cut short, marked
        # ">...." behind the prompt and "<" before the rest, blanks behind
        expect = ["P> cat out.txt", "P> echo " + word, word, "P> >...." + " " * 200, "<" + word]
        judge(t, what, b, expect, later=1, once=once)
        t.close()


def no_line_feed(shell):
    """Output that ends without a line feed: bash puts its prompt behind it, fish
    its mark of the missing line feed and the prompt in the next row."""
    for name in MOVES:
        what = f"{shell}, output without a line feed, {name}"
        t = wanted(what) and start(shell)
        if not t:
            continue
        t.run("cat out.txt")
        t.run("printf no-line-feed-here")
        b = Before(t)
        for c, r in sizes(name):
            t.resize(c, r)
        expect = ["P> cat out.txt", "P> printf no-line-feed-here", "no-line-feed-hereP> echo MARK-2",
                  "no-line-feed-here" + MARK]
        judge(t, what, b, expect)
        works(t, what, "MARK-2")
        judge(t, what + ", a command later", b, expect + ["P> echo MARK-2", "MARK-2"], later=1)
        t.close()


def pager():
    """less -X draws on the main screen and over all of it again at another
    width (ED 2): the history above it is not its to erase."""
    if not shutil.which("less") or not shutil.which("bash"):
        print("info: no less, its cases left out")
        return
    page = ["page-%03d " % i + "p" * (20 + i % 50) for i in range(200)]
    for name in WIDTH_ONLY:
        what = f"less -X, {name}"
        t = wanted(what) and start("bash", {"page.txt": "\n".join(page) + "\n"})
        if not t:
            continue
        t.run("cat out.txt")
        t.send("less -X page.txt\r")
        t.settle(300)
        t.send(" ")  # a page on: rows of the pager are in the history too
        t.settle(300)
        b = Before(t)
        for c, r in sizes(name):
            t.resize(c, r)
        t.settle(300)

        def look():
            rows = t.dump()
            it = iter(t.lines(rows))
            lost = [k for k in b.kept if not any(k == l for l in it)]
            gone = [h[:4] for h in b.heads if not any(r.text.startswith(h[:4]) for r in rows)]
            return [(not lost, f"{what}: kept: the lines of the history are there, every character",
                     f"{len(lost)} of {len(b.kept)} are not, first {[x[:40] for x in lost[:1]]}"),
                    (not gone, f"{what}: whole: every line that began a row begins one", f"{gone[:6]} do not")]
        settled(t, look)
        t.send("q")
        t.settle(300)
        works(t, what, "MARK-3")
        check(t.prompts() == b.prompts + 2, f"{what}: once: the prompt stands once after the pager and once after the command",
              f"{b.prompts} before, {t.prompts()} now")
        t.close()


def main():
    if not os.access(VTPTY, os.X_OK):
        print(f"FAIL: {VTPTY} not built (make vtpty)")
        return 1
    for shell, argv in SHELLS.items():
        if not shutil.which(argv[0]):
            print(f"info: no {argv[0]}, its cases left out")
            continue
        at_the_prompt(shell)
        typing(shell, 100)
        typing(shell, 300, rows=4)
        no_line_feed(shell)
    pager()
    print("PASS" if not fails else f"FAIL: {fails} checks failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
