# mwt

mwt is a small terminal emulator for Wayland, written in C. It is a plain xdg-shell
client and needs neither X11 nor Xwayland, so it runs in mwc and in any other
compositor.


## Build

Dependencies: wayland-client, wayland-cursor, wayland-protocols, wayland-scanner,
xkbcommon, fontconfig, freetype2.

The compositor needs `wl_compositor` 4 and `wl_seat` 5, the clipboard
`wl_data_device_manager` 3; every compositor since libwayland 1.10 (2016) has them.
Tested under sway and mwc.

    make
    make test
    sudo make install

`make test` runs black-box tests under a headless sway and needs sway, wtype,
wl-clipboard, grim and `vinput` from mwc. `make install` puts `mwt` in `/usr/local/bin`
and the terminfo entry in `/usr/share/terminfo`, where ncurses looks; `make uninstall`
removes both. `TERMINFODIR` names another directory for the entry, so without root:
`make install PREFIX=~/.local TERMINFODIR=~/.terminfo`, and the same two for
`make uninstall`.

Without installing, `tic -x mwt.info` puts the entry in `~/.terminfo`. If the entry is
missing, mwt sets `TERM=xterm-256color` and prints a warning. On ssh hosts without it,
use `TERM=xterm-256color ssh host` or `infocmp -x mwt | ssh host tic -x -`.

Emacs turns on bracketed paste only for terminals it takes for xterm. Under
`TERM=mwt`, `(add-to-list 'term-file-aliases '("mwt" . "xterm"))` in `early-init.el`
makes it one. Keys such as `C-;`, `C-.`, `C-%` and `C-RET` reach it through
modifyOtherKeys, which Emacs asks for only from xterm 216 on; mwt does not claim
that version. `(setq xterm-extra-capabilities '(modifyOtherKeys))` there turns it on.
Emacs does not know every form mwt sends: Alt+Shift+Enter and Ctrl+Alt+Shift+Enter, and
Ctrl with a character that needs Shift on the layout and not on `us`, or the other way
round, come as text without lines such as these in `init.el`, the last five for the
Swiss layout (`ch`), and all of those but `C-$` for `de` too:

    (define-key input-decode-map "\e[27;4;13~" [M-S-return])
    (define-key input-decode-map "\e[27;8;13~" [C-M-S-return])
    (define-key input-decode-map "\e[27;6;59~" [?\C-\;])
    (define-key input-decode-map "\e[27;6;61~" [?\C-=])
    (define-key input-decode-map "\e[27;5;35~" [?\C-#])
    (define-key input-decode-map "\e[27;5;36~" [?\C-$])
    (define-key input-decode-map "\e[27;5;60~" [?\C-<])

Vim asks for modifyOtherKeys only from terminals whose `TERM` begins with `xterm`;
`set keyprotocol^=mwt:mok2` in the `vimrc` makes it ask mwt too, for keys such as
`<C-;>`, `<C-S-B>` and `<C-CR>`. Neovim asks by itself.

`Sync` in the entry says that mwt holds a picture while a program draws it (mode
2026); tmux reads it.

The entry says that the underline has forms and a color of its own (`Su`, `Smulx`,
`Setulc`). Neovim reads that with `termguicolors` set, and Emacs from 30 on. Vim does
not: `let &t_Cs = "\e[4:3m" | let &t_Ce = "\e[4:0m" | let &t_AU = "\e[58:5:%dm"` in
the `vimrc` gives it the curly underline and its color.

## Usage

    mwt [-v] [-h] [-f font] [-a app-id] [-T title] [-g COLSxROWS] [-m] [-e] [command [args...]]

* `-v` prints the version, set in `version.h`, and the commit built, as
  `0.3.6+DATE.TIME.HASH` with its commit time in UTC and `.dirty` for changes not
  committed. XTVERSION reports the same.
* `-h` prints the usage on stdout and exits with code 0.
* `-f "JetBrains Mono:size=12"` takes a fontconfig pattern.
* `-a` sets the app_id, default `mwt`. mwc's mwmrc matches on it.
* `-T` sets the window title, default `mwt`, until a program sets its own.
* `-e` ends the options; what follows is the command. `-e` is a word of its own: with
  more in the same word, as `-evim`, mwt prints the usage and exits with 125.
* `-g` takes 1x1 to 4096x2048, as long as the window buffer stays under 2 GiB;
  beyond that mwt exits with code 125.
* `-m` asks the compositor to show the window maximized from the start. Restored
  under mwc, which has no other size saved for it then, it keeps the maximized size
  down to whole cells.
* Without a command, mwt starts `$SHELL`; where that is empty, not an absolute path or
  does not start, the passwd entry's shell, then `/bin/sh`.
* mwt exits with the command's code, with 0 when its window is closed, and with 125
  when it fails itself (CAVEATS.md).
* mwt needs a UTF-8 locale. Where the environment's is not UTF-8 it takes
  `C.UTF-8` for its character type; where that cannot be set either, it exits with
  code 125. Of the locale it takes the character type alone: a font's size is
  written with a point, `-f monospace:size=14.5`, where the locale has a comma too,
  and what mwt says on stderr is English.

Colors, font, padding, scrollback, the minimum contrast and the steps and limits of the
zoom are set in `config.h` and take effect on a rebuild.

Text whose contrast to its background is below `min_contrast` (3) is drawn in the
foreground or the background, whichever stands out more. That keeps htop's header
readable in a light theme and mc's panels in a dark one. The palette itself stays as
set, and text in the color of its background stays hidden. Blocks and shades
(U+2580 to U+259F) keep their colors: in pictures drawn with ▀ and ▄ both are pixels.


## Controls

| Input | Effect |
|---|---|
| Drag with button 1 | select; copied to the primary selection on release; held above or below the text, it scrolls a row each 25 ms |
| Double or triple click | select a word or a line, whole where it wraps |
| Shift+click | extend the selection |
| Button 2, Shift+Insert | paste the primary selection |
| Ctrl+Shift+A | select all: scrollback and screen, in the alternate screen only the screen |
| Ctrl+Shift+C, Ctrl+Shift+V | copy to and paste from the clipboard |
| Shift+PgUp, Shift+PgDn | scrollback; in the alternate screen they go to the program |
| Wheel, Shift+wheel | scrollback by lines or by pages; in the alternate screen three arrow keys a notch, unless a program has the mouse |
| Shift+Home, Shift+End | start or end of the scrollback, unless a program has the alternate screen or the mouse |
| Ctrl+Shift+PgUp, Ctrl+Shift+PgDn, Ctrl+Shift+Home | font larger, smaller, as at the start; the window keeps its size and the grid changes, as in a resize |
| Shift with the mouse | selection while a program has the mouse |


## Supported

* VT100 and VT220 core: cursor movement, ED, EL, ECH, ICH, DCH, IL, DL, SU, SD, scroll
  regions, origin mode, tabs, REP, DEC special graphics in G0 and G1
* SGR: bold, dim, italic, underline, reverse, invisible, strike; 16, 256 and truecolor;
  the underline as a line, double, curly, dotted or dashed, in a color of its own
* Alternate screen (47, 1047, 1049), bracketed paste, mouse (1000, 1002, 1003, SGR
  1006), focus events, synchronized output (2026), DECSCUSR
* Replies to DA, DA2, DSR, CPR, DECRQM, XTVERSION and CSI 18 t
* OSC 0 and 2 (title); OSC 4, 10, 11 and 12 queries, answered with the colors as
  configured in `config.h`; OSC 133 ; A, with which a shell marks its prompt
* DECRQCRA only with `allow_checksum` in `config.h`, off by default as in xterm
* Wide characters, and emoji as outlines if a fallback font has them
* Resize: a window of another width wraps the lines of the scrollback anew and cuts
  or pads the rows of the screen and a line that goes on onto it; above a prompt its
  shell marked (OSC 133: fish does, bash and zsh told to, see CAVEATS.md) the rows of
  the screen are wrapped anew too; a taller one takes lines back from the scrollback
* Box drawing and block elements (U+2500 to U+259F) and the DEC scan lines (U+23BA to
  U+23BD) drawn to fill the cell, so lines join between rows whatever the font

COMPAT.md goes through the VT100's sequences, and those after it, one by one.
docs/RESIZE.md has the rules a change of the window's size follows, and what was
measured.
docs/PERFORMANCE.md has throughput and CPU in daily use against other terminals.


## Deliberately left out

Tektronix, VT52, Sixel and ReGIS, DCS queries, OSC 8 hyperlinks, ligatures, bidi,
combining characters that make no single letter (ü from u and U+0308 works), color
emoji bitmaps, subpixel antialiasing, fractional scaling, input methods
(`text-input-v3`), drag and drop, OSC 52, and most VT420 and xterm extensions that
esctest checks. The list and other limits are in CAVEATS.md.


## How this is built

mwt is developed with Claude (Anthropic) as a coding assistant. I set the scope and the
architecture and review the changes; Claude writes most of the code and the tests. The
checks:

* `make check` runs the unit tests of the VT core, of the colors, of what
  keys and the mouse send, of what a paste becomes, of the selection, of the
  shell on its pty and of `-g`, and the kept fuzz findings, under ASan and UBSan, and
  checks mwt's command line. `make fuzz` searches for new findings with libFuzzer, and `make
  replay` plays about 290 recorded terminal files through the core.
* `make test`, `make keys`, `make bell`, `make wayland`, `make pixel`,
  `make mouse` and `make keyboard` drive mwt under a headless sway with a simulated
  mouse and keyboard, and check what it sends to the program and what it draws.
* `make evil` runs all of it in a container, with sanitizers, leak checks and
  adversarial cases such as floods, stalled pipes and running out of memory.
* `make terminfo` checks that `mwt.info` promises only what mwt does.
* `make xterm` gives the VT core and an xterm the same random output and compares the
  screen, the cursor and the modes after it.
* `make programs` runs bash, fish, zsh and `less -X` on a pty behind the VT core, the
  shells with and without a marked prompt, and checks what they leave on the screen
  and in the scrollback after a resize.
* Every fix comes with a test that fails without it, checked by taking the fix out.
* What is left open is written down rather than hidden: see CAVEATS.md, BUGS.md and
  TODO.


## In mwc

Frames come through xdg-decoration. xdg-shell has no size step: mwt takes the size it is
given, floating too, and fills the rest with the background. mwc has a protocol of its
own for the step, mwc_size_grid_v1 (`protocols/mwc-size-grid-v1.xml`, a copy of mwc's):
mwt tells mwc its cells and the padding, a resize with the pointer or the keyboard then
stops at whole cells, and mwc's resize box shows columns and rows. Maximized, fullscreen,
snapped, tiled or in a tab group, the window has the size of its place, and the rest is
background as elsewhere.
