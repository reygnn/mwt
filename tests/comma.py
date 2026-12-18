#!/usr/bin/env python3
"""RULES.md UTIL16: of the locale mwt takes LC_CTYPE alone, so a font's size
with a point is read as under C.UTF-8 where the locale has a decimal comma.
fontconfig before 2.18 reads the size in a pattern with strtod(): with all of
the locale size=14.5 ended at the point and mwt did not start, pixelsize=19.5
was 19. fontconfig 2.18 reads it right in any locale, so this runs in the
image of `make fonts` (Ubuntu, fontconfig 2.17), not under make evil's, and
fails where fontconfig gets it right: there it would hold nothing.

The locale is made here as test_util.c makes it, from the source i18n alone,
and named for LC_CTYPE and LC_NUMERIC: one need not be installed. LANG and the
other LC_ of the caller's are empty (tests/lib.sh exports LC_ALL): the rest is
C. Run with tests/headless.sh."""
import os
import subprocess
import sys

import mwtlib
from mwtlib import Window, check, finish

SIZES = ("import fcntl, struct, sys, termios\n"
         "r, c, x, y = struct.unpack('HHHH', fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))\n"
         "open(sys.argv[1], 'w').write(f'{c} {r} {x} {y}\\n')\n"
         "import time\n"
         "time.sleep(100)\n")

# what fontconfig makes of a size in this locale, in a process of its own
FC = ("import ctypes, locale\n"
      "locale.setlocale(locale.LC_ALL, '')\n"
      "fc = ctypes.CDLL('libfontconfig.so.1')\n"
      "fc.FcNameParse.restype = ctypes.c_void_p\n"
      "fc.FcNameParse.argtypes = [ctypes.c_char_p]\n"
      "fc.FcPatternGetDouble.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int,"
      " ctypes.POINTER(ctypes.c_double)]\n"
      "p = fc.FcNameParse(b'monospace:pixelsize=19.5')\n"
      "d = ctypes.c_double()\n"
      "fc.FcPatternGetDouble(p, b'pixelsize', 0, ctypes.byref(d))\n"
      "print(locale.localeconv()['decimal_point'], d.value)\n")


def main():
    loc = os.path.join(mwtlib.DIR, "locale")
    os.makedirs(loc, exist_ok=True)
    with open(os.path.join(loc, "src"), "w") as f:
        f.write('LC_CTYPE\ncopy "i18n"\nEND LC_CTYPE\n'
                'LC_NUMERIC\ndecimal_point ","\nthousands_sep "."\ngrouping 3;3\nEND LC_NUMERIC\n')
    env = {**{k: "" for k in os.environ if k.startswith("LC_")}, "LANG": "", "LOCPATH": loc,
           "LC_CTYPE": "comma.UTF-8", "LC_NUMERIC": "comma.UTF-8"}
    subprocess.run(["localedef", "-c", "-f", "UTF-8", "-i", "./src", "./comma.UTF-8"], cwd=loc,
                   capture_output=True)
    p = subprocess.run([sys.executable, "-c", FC], capture_output=True, text=True, env={**os.environ, **env})
    # without both the checks below would pass with any mwt
    if not check(p.stdout.split() == [",", "19.0"],
                 "a locale with a decimal comma is made, and fontconfig here reads pixelsize=19.5 as 19 in it",
                 (p.stdout + p.stderr).strip()[-200:]):
        return finish()

    def cells(name, font, env=None):
        out = os.path.join(mwtlib.DIR, name)
        win = Window("python3", "-c", SIZES, out, font=font, env=env)
        mwtlib.until(lambda: os.path.exists(out) and os.path.getsize(out), 3)
        win.close()
        try:
            with open(out) as f:
                c, r, x, y = map(int, f.readline().split())
        except (FileNotFoundError, ValueError):
            return None
        return x // c, y // r
    for i, font in enumerate(("monospace:size=14.5", "monospace:pixelsize=19.5")):
        want, got = cells(f"locale-c{i}", font), cells(f"locale-comma{i}", font, env)
        check(want and got == want, f"{font}: the cells with a decimal comma are those of C.UTF-8",
              f"{got}, {want} under C.UTF-8")
    return finish()


if __name__ == "__main__":
    sys.exit(main())
