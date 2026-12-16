# Bugs

What goes wrong and is not fixed yet. A bug fixed leaves this file with its fix, which
has a test that fails without it. Decisions where no clear rule says what is right are
in CAVEATS.md.


## In mwt

### Input

Should the seat mwt bound go away, another one the compositor announced already is not
taken up; only a seat announced later is.

### Fonts

A face that maps a character to an empty glyph counts as having it. DejaVu Sans Mono
Oblique does so for U+1D3D, which is blank in italic and bold italic.

Accents above the font's ascent, as on Ǖ, are cut at the row.


## Outside mwt

Each with the program and version it was seen with, and where it is reported upstream.

sway 1.9 can end a drag of a floating window a few pixels short of where the pointer
let go. A commit that changes the window's size sets the size the container is to have
(`handle_commit()` in `sway/desktop/xdg_shell.c`, by `view_update_size()`), also one
that answers an older configure. When such a commit comes after the drag's last motion,
the size of that motion is replaced before sway sends it, and the configure that goes
out has the older one; mwt acks it and keeps it. Seen with sway 1.9 (Ubuntu 24.04):
with mwt's Wayland messages held back by a proxy, some drags end a few pixels short and
others do not, which depends on the steps and the delay; with sway stopped until the
drag's last motion and the release wait in its socket before mwt's commit, every drag
ends at the older size. sway's master of 2026-12-06 has the same `handle_commit()`. Not
found reported upstream.

bash dies of SIGFPE, a division by zero in readline, on a terminal of one row and one
or two columns: a character typed and Left or Ctrl+U are enough. Three columns or two
rows are not. In mwt the window ends then with 136, the shell's code (128 + 8). Seen with
bash 5.3.20 on a pty, without mwt, and in `tiny` of `tests/evil.sh`, which sends no keys
that move back to readline at that size since. Not found reported upstream as of
2026-12-06.

bash draws its command line again once for each SIGWINCH that came while it waited, and
each time goes up a row further and erases it. A window dragged wider sends several
sizes at once: the rows above the prompt that bash erases are output, a whole line of it
when the prompt has its mark (RESIZE.md P3), a piece of one without. Seen with bash
5.3.20 on the VT core (`tests/vtpty.c`), with a command line typed and four sizes from
65x10 to 90x12 sent before bash read any; fish 4.9 draws once. Not looked for upstream.

Emacs in a terminal ignores a size below its minimum and then, back at the size it had,
draws nothing: it never took the small one, so to Emacs nothing changed. A smaller
window cut the alternate screen (RESIZE.md X1), and the rows cut stay empty until
`M-x redraw-display` (or `C-l`, which redraws too). Seen with Emacs 31.1 (`-nw -Q`) in
mwt under sway and on the VT core, and with Emacs 29.3 on the VT core: at 80x24, a
window of 10x2, 5x3, 4x2, 3x2, 2x10 or 1x1 and back leaves 15 to 23 of 24 rows empty;
8x4, 10x3 and larger do not. xterm and foot cut the alternate screen as well. Not
reported upstream as such.
Its cause, a tty smaller than Emacs's frame, is discussed in bug #73022
(https://debbugs.gnu.org/73022), a crash after `C-x 2` and a smaller terminal, open;
bug #28346 (https://debbugs.gnu.org/28346) is a hang below a set margin.

vim does not turn on focus reports under `TERM=mwt`. It takes `BE`, `BD`, `PS`, `PE`,
`RV`, `tsl` and `fsl` from the terminfo entry, but not `fe` and `fd`, which mwt.info
has as ncurses names them, nor `FE` and `FD`, which vim's
`:help xterm-terminfo-entries` lists. Under `TERM=xterm-256color` it sets them from
its own xterm entry. Seen with vim 9.2 (patches 1 to 1178) on the VT core. Not found
reported upstream. The remedy, in the vimrc:

    let &t_fe = "\e[?1004h"
    let &t_fd = "\e[?1004l"

less with `-R` loses the colour of a line that wraps when it scrolls back: `b`, `u`
or `g` draw the rows of the line above the screen from the top with `ESC [ H ESC M`,
and those after the line's first row without its SGR, only with the reset behind
them. `r` draws them in colour. The bytes are the same in every terminal. Seen with
less 710 on the VT core, without any resize, at 60x20, 80x24 and 100x30; less 590
did not. Not found reported upstream.

fontconfig short of memory can write an empty cache for a font directory it could not
read, and every program of that user then finds no font in it until the cache is
removed. Under a limit of 8 MB (`prlimit --as`) mwt ends with 125, and every mwt after
it with "no scalable font"; `fc-list` under 6320 kB does the same: after it `fc-list`
lists no font. Seen with fontconfig 2.18.4 in the image of `make evil`, and with
2.15.0 (Ubuntu 24.04), so it is not new. As root it writes the system's
cache in `/var/cache/fontconfig`, whatever `XDG_CACHE_HOME` says, and every user
loses those fonts: `fc-list` as root under 6650 to 7800 kB, in the image, left 0
of 22. `tests/evil.sh` (`low_memory`) gives each start a cache of its own and skips
as root. Not reported upstream as of 2026-12-06; no commit on fontconfig's main
since 2.18.4 is about it. Of the same kind, an empty entry written by a fontconfig
that could not read a font and trusted by every other one, is #573, open
(https://gitlab.freedesktop.org/fontconfig/fontconfig/-/issues/573), for WOFF2 fonts.
The remedy, for a user and for root:

    rm -r ~/.cache/fontconfig
    fc-cache -f

fontconfig, libxkbcommon and FreeType crash short of memory where mwt starts. Under
`prlimit --as` without a compositor, from 4 to 40 MB in steps of 128 kB, in the image
of `make evil` on 2026-12-13: fontconfig 2.18.4 with SIGSEGV in `FcRuleDestroy()` while
it parses its configuration (7552 to 8192 kB; `fc-list` alone at 6272 to 7040 kB),
libxkbcommon 1.13.3 in `xkb_compose_table_new_from_locale()` with a valid context
(10368 to 10624 and 14336 kB), FreeType in `FT_Load_Glyph()` from `font_open()`
(13568 kB). The limits move with each build of the image: on 2026-12-06 fontconfig
crashed at 7680 and 7808 kB, libxkbcommon 1.13.2 at 10624 to 14592 kB. In the image of
Ubuntu 24.04 mwt crashed at two limits, where is not known there; another run had the
backtrace in libxkbcommon with 1.6.0. fontconfig 2.15.0 crashes too: `fc-list` there
at 5500 to 5700 kB, another run at 5632 and 5824 kB, where in it is not known. mwt
cannot catch a crash inside a library; `low_memory` in `tests/evil.sh` starts at whole
multiples of 8 MB from 16 MB, above all of these, and would report one as a gap. Not
reported upstream as of 2026-12-13.

Programs can ask the terminal for replies (DA, DSR). If the program exits first, the
replies end up on the shell's command line. Every shell and terminal: nobody does
anything wrong, so there is nothing to report.

If nobody reads the replies, as with `cat` of a recorded file, the kernel's line
discipline echoes them back into the running output. That shows as `^[[>1;10;0c` on
the screen. If a piece of output ends in ESC and the echo after it starts with `c`, the
result is ESC c: a reset, which also leaves the alternate screen, so what follows lands
on the normal screen and in the history. mwt only sees the mixed stream and cannot tell
echo from output; neither can xterm. Seen with Linux's line discipline (n_tty), which
does what POSIX asks of echo; nothing to report. The remedy:

    stty -echo; cat file; stty echo
