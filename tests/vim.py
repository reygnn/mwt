#!/usr/bin/env python3
"""What Vim and Neovim read for keys in mwt at modifyOtherKeys level 2 (VT43,
INPUT35): Vim with the README's line, which it needs under TERM=mwt; Neovim
asks for level 2 by itself. Each key from vinput, what the editor names it as
keytrans(getcharstr()) gives it. Run with `make vim`, which goes through
tests/headless.sh; needs vim and nvim."""
import os
import shutil
import sys
import time

import mwtlib
from mwtlib import Mouse, Window, check, finish

# the README's line
VIMRC = "set keyprotocol^=mwt:mok2\n"
PROBE = r"""
let s:out = $PROBE_OUT
func s:Log(s)
  call writefile([a:s], s:out, 'a')
endfunc
func s:Probe(t)
  call s:Log('ready')
  while 1
    call s:Log(keytrans(getcharstr()))
  endwhile
endfunc
autocmd VimEnter * call timer_start(300, function('s:Probe'))
"""

# Vim without a GUI keeps Alt as the eighth bit, as its "\<M-a>" is: what it
# reads for these where Neovim names <M-a>
VIM_ALT = {"ctrl+alt+a": "\x81", "alt+a": "\xe1", "alt+semicolon": "\xbb"}
# vinput's key, what the editor names it, the rule
CASES = [
    ("ctrl+semicolon", "<C-;>", "INPUT35"),
    ("ctrl+period", "<C-.>", "INPUT35"),
    ("ctrl+1", "<C-1>", "INPUT35"),
    ("ctrl+a", "<C-A>", "INPUT35"),
    ("ctrl+shift+b", "<C-S-B>", "INPUT35"),
    ("ctrl+alt+a", "<C-M-A>", "INPUT35"),
    ("alt+a", "<M-a>", "INPUT35"),
    ("alt+semicolon", "<M-;>", "INPUT35"),
    ("ctrl+Return", "<C-CR>", "INPUT35"),
    ("shift+Return", "<S-CR>", "INPUT35"),
    ("ctrl+Tab", "<C-Tab>", "INPUT35"),
    ("shift+Tab", "<S-Tab>", "INPUT35"),
    ("shift+BackSpace", "<S-BS>", "INPUT35"),
    # Ctrl alone as without: ^H, which deletes; the form was ^_ in vim
    ("ctrl+BackSpace", "<C-H>", "INPUT35"),
    # Shift alone from @ to ~ in the form, the rest as it is
    ("shift+a", "A", "INPUT35"),
    ("shift+1", "!", "INPUT35"),
    ("shift+semicolon", ":", "INPUT35"),
    ("a", "a", "INPUT35"),
    ("Return", "<CR>", "INPUT3"),
    ("BackSpace", "<BS>", "INPUT3"),
    ("ctrl+Up", "<C-Up>", "INPUT36"),
]
# on de, the second group: a character outside ASCII with Shift alone as it is
CASES_DE = [
    ("shift+apostrophe", "Ä", "INPUT35"),
    ("shift+7", "/", "INPUT35"),
]


def lines(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def probe(name, argv, mouse):
    out = os.path.join(mwtlib.DIR, f"{name}.out")
    open(out, "w").close()
    with Window(*argv, app_id=name, env={"PROBE_OUT": out}):
        for _ in range(200):
            if lines(out):
                break
            time.sleep(0.05)
        got = lines(out)
        check(got[:1] == ["ready"], f"{name} reads keys", repr(got[:1]))
        n = len(got)
        mouse.send("group", 0)
        for key, want, rule in CASES + [("group 1", None, None)] + CASES_DE:
            if want is None:
                check(mouse.send(*key.split()) == "ok", "vinput takes de")
                continue
            mouse.send("key", key)
            for _ in range(60):
                if len(lines(out)) > n:
                    break
                time.sleep(0.05)
            time.sleep(0.05)  # a sequence read in two parts would add a line
            new = lines(out)[n:]
            n += len(new)
            if name == "vim":
                want = VIM_ALT.get(key, want)
            elif key == "ctrl+alt+a":
                want = "<M-C-A>"
            check(new == [want], f"{name}: {key} is {want!r} ({rule})", repr(new))


def main():
    for prog in ("vim", "nvim"):
        if not shutil.which(prog):
            check(False, f"{prog} is installed")
            return finish()
    vimrc = os.path.join(mwtlib.DIR, "vimrc")
    with open(vimrc, "w") as f:
        f.write(VIMRC)
    script = os.path.join(mwtlib.DIR, "probe.vim")
    with open(script, "w") as f:
        f.write(PROBE)
    mouse = Mouse("us,de")  # its keyboard is the one the keys come from
    probe("vim", ["vim", "-N", "-u", vimrc, "-i", "NONE", "-S", script], mouse)
    probe("nvim", ["nvim", "-u", "NONE", "-i", "NONE", "-S", script], mouse)
    mouse.close()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
