#!/usr/bin/env python3
"""What Emacs reads for keys in mwt, with the README's lines (in init.el,
which does as early-init.el): mwt as an xterm, and modifyOtherKeys (VT43,
INPUT34). Each key from vinput, what Emacs names it as read-key-sequence
gives it. Run with `make emacs`, which goes through tests/headless.sh; needs
emacs."""
import os
import shutil
import sys
import time

import mwtlib
from mwtlib import Mouse, Window, check, finish

# the README's lines, in an init.el: the terminal is set up before -l
INIT = r"""
(add-to-list 'term-file-aliases '("mwt" . "xterm"))
(setq xterm-extra-capabilities '(modifyOtherKeys))
(define-key input-decode-map "\e[27;4;13~" [M-S-return])
(define-key input-decode-map "\e[27;8;13~" [C-M-S-return])
(define-key input-decode-map "\e[27;6;59~" [?\C-\;])
(define-key input-decode-map "\e[27;6;61~" [?\C-=])
(define-key input-decode-map "\e[27;5;35~" [?\C-#])
(define-key input-decode-map "\e[27;5;36~" [?\C-$])
(define-key input-decode-map "\e[27;5;60~" [?\C-<])
"""
PROBE = r"""
(defvar probe-out (getenv "PROBE_OUT"))
(defun probe-log (s)
  (with-temp-buffer (insert s "\n") (write-region (point-min) (point-max) probe-out t 'silent)))
(defun probe-loop ()
  (probe-log (format "set %S" (terminal-parameter nil 'tty-mode-set-strings)))
  (while t
    (probe-log (key-description (read-key-sequence-vector nil nil t)))))
"""

# vinput's key, what Emacs names it, the rule
CASES = [
    # modifyOtherKeys at level 1, as Emacs asks for it (INPUT34)
    ("ctrl+semicolon", "C-;", "INPUT34"),
    ("ctrl+period", "C-.", "INPUT34"),
    ("ctrl+comma", "C-,", "INPUT34"),
    ("ctrl+equal", "C-=", "INPUT34"),
    ("ctrl+minus", "C--", "INPUT34"),
    ("ctrl+apostrophe", "C-'", "INPUT34"),
    ("ctrl+1", "C-1", "INPUT34"),
    ("ctrl+shift+5", "C-%", "INPUT34"),
    ("ctrl+shift+slash", "C-?", "INPUT34"),
    ("ctrl+alt+semicolon", "C-M-;", "INPUT34"),
    ("ctrl+Return", "C-<return>", "INPUT34"),
    ("shift+Return", "S-<return>", "INPUT34"),
    ("ctrl+shift+Return", "C-S-<return>", "INPUT34"),
    ("ctrl+Tab", "C-<tab>", "INPUT34"),
    # with the README's lines for the forms Emacs lacks
    ("alt+shift+Return", "M-S-<return>", "INPUT34"),
    ("ctrl+alt+shift+Return", "C-M-S-<return>", "INPUT34"),
    # as without it
    ("ctrl+a", "C-a", "INPUT10"),
    ("ctrl+alt+a", "C-M-a", "INPUT10"),
    ("ctrl+slash", "C-_", "INPUT10"),
    ("alt+a", "M-a", "INPUT14"),
    ("alt+semicolon", "M-;", "INPUT14"),
    ("shift+Tab", "<backtab>", "INPUT34"),
    ("Return", "RET", "INPUT3"),
    ("Tab", "TAB", "INPUT3"),
    ("BackSpace", "DEL", "INPUT3"),
    ("ctrl+Up", "C-<up>", "INPUT3"),
    ("shift+F5", "S-<f5>", "INPUT3"),
]
# on ch, the second group, with the README's lines for it; C-+ needs none there
CASES_CH = [
    ("ctrl+shift+comma", "C-;", "INPUT34"),
    ("ctrl+shift+0", "C-=", "INPUT34"),
    ("ctrl+shift+1", "C-+", "INPUT34"),
]


def lines(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def main():
    if not shutil.which("emacs"):
        check(False, "emacs is installed")
        return finish()
    initdir = os.path.join(mwtlib.DIR, "emacs.d")
    os.makedirs(initdir, exist_ok=True)
    with open(os.path.join(initdir, "init.el"), "w") as f:
        f.write(INIT)
    probe = os.path.join(mwtlib.DIR, "probe.el")
    with open(probe, "w") as f:
        f.write(PROBE)
    out = os.path.join(mwtlib.DIR, "emacs.out")
    open(out, "w").close()
    mouse = Mouse("us,ch")  # its keyboard is the one the keys come from
    with Window("emacs", "-nw", "--no-site-file", "--no-splash", "--init-directory=" + initdir,
                "-l", probe, "-f", "probe-loop", app_id="emacs", env={"PROBE_OUT": out}):
        for _ in range(200):
            if lines(out):
                break
            time.sleep(0.05)
        got = lines(out)
        check(bool(got) and ">4;1m" in got[0], "Emacs asks for modifyOtherKeys",
              got[0] if got else "nothing")
        n = len(got)
        for key, want, rule in CASES + [("group 1", None, None)] + CASES_CH:
            if want is None:
                check(mouse.send(*key.split()) == "ok", "vinput takes ch")
                continue
            mouse.send("key", key)
            for _ in range(60):
                if len(lines(out)) > n:
                    break
                time.sleep(0.05)
            time.sleep(0.05)  # a sequence read in two parts would add a line
            new = lines(out)[n:]
            n += len(new)
            check(new == [want], f"{key} is {want} ({rule})", repr(new))
    mouse.close()
    return finish()


if __name__ == "__main__":
    sys.exit(main())
