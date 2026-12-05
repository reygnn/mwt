# Caveats

Decisions in mwt's code where no clear rule says what is right. What goes wrong, in
mwt or outside it, is in BUGS.md.


## The shell

The shell gets mwt's environment as it is, apart from `TERM`, `COLORTERM`, `LINES` and
`COLUMNS`, and `SHELL` where another shell than `$SHELL` starts. Started from within
tmux or kitty, `TMUX`, `TERM_PROGRAM` and the like come along and mislead programs into
tmux passthrough or kitty's protocols; unset them where mwt is started.

`mwt -e` exits with the command's code, 127 when it is not there and 126 when it does
not start otherwise, as in sh, and 128 and the signal for one it died of. When the
window is closed, mwt exits with 0 whatever the shell ends with: closing is how a
terminal ends, and a launcher that runs mwt as a systemd unit would mark it failed.
mwt's own errors exit with 125, as those of env and timeout do, and so does a
compositor that goes away or a protocol error; a command may end with 125 too.

When the window closes, the shell gets SIGHUP. mwt waits two seconds for it and then
exits. A shell that ignores the signal (nohup) or takes longer to clean up runs on
without a terminal; mwt does not kill it.

Output that floods the window, as `yes` or `cat` of a large file, is read in pieces with
a pause of 50 µs between short reads. That halves the CPU mwt takes, and such a flood
ends 25 to 35 % later than without the pause. An echo of typed input waits once.


## Window size

`-g` and the window are limited to a grid of 4096x2048 and a buffer under 2 GiB. With a
9x18 pixel font that is about 1800x1800 cells; `-g` refuses more with exit code 125, and
the grid stays at 4096x2048 in the largest window. A zoom that would pass 2 GiB is
refused, with a message on stderr.

mwt draws no frame of its own and uses no libdecor: frames are the compositor's job,
asked for through xdg-decoration. Where that is missing, as in GNOME and Weston, or the
compositor answers that the client draws them, the window has no frame, no title bar and
no border.

HiDPI needs `wl_compositor` version 6, which tells a surface its scale. Where a
compositor offers only an older one, mwt draws at scale 1, blurry on a HiDPI output.

A window of another width lays the lines of the main screen and of the history out anew:
rows that went on in the next are one line, wrapped where the new width ends. Only what
autowrap joined is one line; rows a program broke itself (vim, a table) stay rows and
are wrapped each on its own. Rows of one line that a program moved apart, with a scroll
region or with lines put in or taken out between them, are no longer one; rows that move
together stay one line. In a window one column wide, wide characters are gone, as they
are when written there. A line that ended in one behind erased blanks ends with an empty
row from then on.

Blanks a program wrote at the end of a line are text like any character, also where
nothing shows of them: a line padded with blanks takes the rows its length needs in a
narrower window, as it does in a terminal of that width given the same output. `top` and
`ps` write lines of 79 characters and a blank, which are two rows at 79 columns. Blanks
an erase left are no text and are not laid out, before the cursor either: a cursor
behind the end of its line is as far behind it in another width as the row has room for,
and in the last column where it has none. Narrower and wider again, it is back in its
column as long as the program wrote nothing meanwhile; once it wrote, it goes on from
the column it found the cursor in. A row that holds nothing but what an erase left stays
an empty row. A copy leaves the blanks at the end of a line out, written or not.

Blanks a row was erased with in a background color, up to its last column (`CSI K`
after `CSI 44 m`), are no text either: they are put behind the line's text again, up to
the new last column. The row keeps that color until its end is erased again. A wider
window shows it right of the text again, also where the text filled the row in between
or a program wrote over the blanks later, into the last column too: a terminal that
wide would show it there. A line of several rows has the color of its last row, in the
cell a wide character left over as well. Blanks of an erase in a color that end before
the last column are text, as a bar of blanks a program wrote is: it takes the rows its
width needs, as a status line in reverse does.

Without autowrap (`CSI ? 7 l`) there is no place behind a full row: a cursor behind
text that fills a row of the new width is on its last character. A wider window takes it
back behind the text only while nothing was written since (RESIZE.md K1); after a
write it stays on that character. Behind the alternate screen the main screen's cursor and its saved one
keep that place all the same: autowrap is then the full-screen program's.

Text that reached the last row of the screen still does afterwards: narrower, the rows
that no longer fit go into the history from the top, and wider, they come back. Text
that ended further up moves with its rows, and nothing comes back from the history, so
a screen that was erased (`CSI 2 J`) stays so. What no longer fits below the cursor is
lost, once the cursor's row is the first: the cursor stays on the screen. The last row
ends its line then, in a shorter window as well: what is written below it later is a
line of its own.

A resize remembers where it found the cursor, a saved cursor and the first row of the
screen, and the next one starts from there, not from where a narrower or shorter window
left them. The cursors' places hold until the program writes to the main screen; what a
full-screen program draws on the alternate one does not count. The first row holds until
rows of the main screen scroll, or its text ends in another row than the resize left it
in. So a screen that was erased and partly filled again is the same after narrower and
wider, also at a prompt: bash and zsh write the prompt again after every change of size,
and that scrolls nothing. And nothing a window cut is remembered: rows past the end of
the history, rows below the screen, a wide character at one column.

Narrower, the same text takes more rows. Where the history is full, its oldest lines
fall off its far end for them, and a wider window does not bring them back: narrower
and wider again can leave less history than before.

A shorter window keeps the end of the text on the screen, as a narrower one does: rows
go into the history from the top, as far as the cursor's row stays, and only what is
below the screen then is cut off. A taller one takes the newest lines of the history
back onto the screen, as xterm does, also above a screen that was erased while its
history stayed; shorter and taller again, it is the screen it was. Behind the alternate
screen the main one gives and takes lines the same way; xterm leaves it as it is there.
A shorter window there lost the first lines in xterm 390, not the last: six lines, 1049h,
three rows, 1049l with the cursor in the last row shows the last three (one case, not
xterm 407; Review 2026-11-29, scenario M3).

A cursor a program saved (DECSC, `CSI s`, `?1048`, `?1049`) goes with the text of its
row in a resize, to the nearest row where that is no longer on the screen, and back to
its own when that row comes back from the history and the program wrote nothing. A row
a shorter window cut below the screen is gone: the cursor stays in the last row, also
in a taller window again. Without one, DECRC goes to the first row and column, as in
any window of that size.

The alternate screen is not laid out anew: its program draws it again. A narrower
window cuts it off, and behind it the main screen is laid out all the same. A resize
leaves the tab stops alone, as xterm does: they are kept for 4096 columns, so a
narrower window and back loses none, and a wider one gets no new ones. foot and kitty
set them back to every eighth column, Alacritty keeps those that still fit.


## Selection and paste

The selected text reaches only as far as the scrollback, 5000 lines (`config.h`).

A selection goes with text that scrolls in place, as in less, and loses the lines that
scroll out (RULES.md SEL19). It ends when the program writes into one of its lines, by
the line, as xterm and kitty, or switches screens (RULES.md SEL18). The primary
selection keeps what was selected, so a middle click still pastes it; Ctrl+Shift+C then
copies nothing, as nothing is selected. In top, whose numbers change every second,
select and paste with the middle button.

A paste over 64 MiB is dropped whole, with a message on stderr. It counts as UTF-8,
where a byte that was none is taken as Latin-1 and takes two, and together with what
still waits for the program: a program that does not read takes 64 MiB of pastes at
most. Of the controls only tab, CR and LF are pasted, LF and CR LF as CR; C1 controls
are dropped as well, also as UTF-8.

The clipboard and the primary selection are offered and taken as UTF-8 only
(`text/plain;charset=utf-8`, `UTF8_STRING`, `text/plain`, `TEXT`). X11's `STRING`,
which is Latin-1, is left out: a client that has only that cannot paste into mwt.

With Ctrl+Shift+letter on non-Latin layouts without a Latin second layout, the key's
QWERTY position counts.


## Links

URLs are found by their scheme in the text shown: http, https, ftp, file and mailto.
Hidden text (SGR 8) ends one, so what opens is what is seen. OSC 8 hyperlinks are not
supported; their text is shown, the target is dropped. A URL without a scheme
(`www.example.org`) is no link. Where it ends is a guess: at a blank, a control, box
drawing or one of ``<>"`{}|\^``, without punctuation at its end or a closing bracket it
did not open. Lines that wrap are joined, lines a program broke itself (vim, a table)
are not, nor the screen with the history once it was cleared. A wide character that did
not fit at the end of a line goes on with the URL, unless the cell left over is anything
but a blank of what the row's end was erased in: one in another background or with an
attribute, or anything written there earlier, a blank too. That cell is text then, also
in a copy and in another width. A URL is looked for at most 4096 cells either way.

Ctrl+click opens the URL in the text at the click, which output may have changed since
the underline was drawn. While a program has the mouse, Ctrl+click is the program's;
Shift+Ctrl+click opens. The underline shows only while the pointer is over the window: a
compositor that hides the pointer after a while (sway's `hide_cursor`) takes it away.

The opener gets an xdg-activation token in `XDG_ACTIVATION_TOKEN`, made for the
Ctrl+click or for the click or key that chose Open link. Whether the browser comes to
the front is the compositor's choice: sway only marks it urgent unless
`focus_on_window_activation` says otherwise, mwc gives the focus while mwt still has the
keyboard. The token is in `DESKTOP_STARTUP_ID` too, which GTK 3 reads. Without
xdg-activation the opener gets no token. mwt waits up to a second for the opener's exec,
not for the opener. Its stdin and stdout are `/dev/null`, its stderr is mwt's.

An opener that is not there, or may not be run, shows a toast at the top of the window
for three seconds, such as "xdg-open: not found", and a line on stderr; there is no
fallback to another program. One that starts but fails later, as xdg-open without a
browser, shows nothing: its messages go to mwt's stderr. A urlLauncher mwt cannot use
(no command, too long, more than 30 words) shows "urlLauncher: cannot be used". The toast
covers the text under it while it shows, and clicks go through it. It is English
whatever the locale. A text over 64 cells or wider than the window is cut from the
left, so that the reason stays; each character takes one cell, a wide one too. In a
window too small for it, it shows once the window is larger again, within its three
seconds. It is drawn anew for a zoom, a scale or a size; a zoom that keeps the cell size
and the baseline keeps the glyphs it had. Without `wl_subcompositor` only stderr says
so.

A token mwt was itself started with (`XDG_ACTIVATION_TOKEN`, or else
`DESKTOP_STARTUP_ID`) is taken out of the environment, so neither the shell nor the
opener gets it, and mwt asks for the focus with it once its window shows. sway gives a
new window the focus anyway; where `no_focus` keeps it away, `focus_on_window_activation`
decides. A token over 1024 bytes is dropped.


## Replies and the line discipline

A program that stops output with `tcflow(TCOOFF)` is the only one that can start it
again. The stop is in the kernel; no key helps.

An unterminated DCS or OSC (ESC P or ESC ] without its end) swallows output up to the
next ESC, CAN or SUB, an OSC also up to BEL. bash usually ends it with the sequence of
its next prompt.

An OSC holds 1023 bytes, its number among them. A longer title is cut at a whole
character; a longer color query gets no answer.


## Keypad mode

The application keypad mode (ESC =, ESC >, CSI ? 66 h and l) is kept and reported by
DECRQM but does not change the keys. With NumLock the digits send digits and Enter sends
`\r`; without it xkb gives KP_Home, KP_Up and so on, which send
the normal cursor and tilde sequences. This is xterm's behaviour with its default mode
1035. If the mode took effect, the keypad would send ESC O q instead of 1 as soon as a
curses program starts (`smkx` in `mwt.info` turns it on), and without `ka1`, `kent` and
the like in the terminfo no program would understand it. `kb2` in `mwt.info` is the
keypad's 5 without NumLock, ESC O E under `smkx` as cursor keys go; xterm's entries have
the keypad mode's ESC O u. With NumLock a keypad key is a cursor key only with Shift, so
`kUP5` and the like come from it only without NumLock; Ctrl+8 there sends DEL, Alt+8
ESC 8. From xkeyboard-config 2.49 on Shift leaves the digit as well, unless the keymap
has the option `numpad:microsoft` or `numpad:pc`.


## Character widths

mwt counts as glibc and bash do, code point by code point with `wcwidth()`. Characters
without width (ZWJ, VS16, combining accents) are dropped, also when copying. tmux 3.8
counts ❤️ (with VS16), skin tones such as 👍🏽 and ZWJ sequences such as 👨‍👩‍👧
differently, vim 9.2 flags and Hangul jamo; there the cursor drifts. `make width` shows where. To a query for mode 2027
(CSI ? 2027 $ p) mwt answers "unknown"; see TODO.


## Sequences left out

DECRQM reports the modes mwt knows of but does not have as permanently reset (4).
Mode 1048 (save and restore the cursor) works, but DECRQM answers "unknown" for it:
xterm reports whether a cursor is saved, which mwt does not keep track of.

There is no newline mode (LNM, `CSI 20 h`): a line feed never returns the carriage,
Return sends CR, and DECRQM reports the mode as permanently reset.

Of the VT100's own sequences, the alignment pattern (DECALN, `ESC # 8`) and DECID
(`ESC Z`) are left out too: only test programs send them.

The cursor never blinks: the blinking styles of DECSCUSR (1, 3, 5) are drawn steady,
and DECRQM reports mode 12 as permanently reset.

Of SGR, blinking (5, 6) is ignored. In a selection and under a block cursor the
underline has the text's color (RULES.md LOOK11).

A cell has 16 bits for the underline's color, the number of one of up to 65535 a
terminal keeps; a cell of 20 bytes with the color itself made the VT core 13 to 17 %
slower. A program that sends more colors than fit loses new ones until those no cell
holds are let go (RULES.md VT40).

The wheel in the alternate screen sends arrow keys when no program has the mouse, as
xterm's alternate scroll mode (1007). In mwt it is always on: `CSI ? 1007 l` is ignored
and DECRQM answers "unknown".

Shift+PgUp and Shift+PgDn reach the program only in the alternate screen, Shift+Home
and Shift+End also when it has the mouse; otherwise they scroll the history. `kPRV`,
`kNXT`, `kHOM` and `kEND` in `mwt.info` hold only then. There is no `kIC`: Shift+Insert
always pastes. The keys of the keypad with NumLock and Shift always reach the program,
as in xterm.

Of the VT420 and xterm features esctest checks, these are left out, so most of what
`make esctest` reports fails by design: left and right margins (DECLRMM, DECSLRM),
rectangle operations (DECCRA, DECFRA, DECERA), inserting and deleting columns (DECIC,
DECDC, DECBI, DECFI), protected areas and selective erase (DECSCA, SPA, EPA, DECSED,
DECSEL), window operations beyond CSI 18 t, setting colors (OSC 4, 10 to 19, 104),
reverse wraparound (`?45`), 132 columns (DECCOLM), reverse screen (DECSCNM), double size
lines (`ESC # 3` to `6`), national character sets and G2 and G3, XTSAVE and XTRESTORE,
DECSCL, and the DECDSR reports for printer, keyboard and locator.

DA2 answers `CSI > 1 ; 10 ; 0 c`, a VT220 as DA does, with a version below xterm's:
esctest wants xterm's 41 and 314 or more, and programs like vim would take mwt for xterm.

Combining characters are discarded, see Character widths. Setting colors through OSC is
ignored; queries are answered.

REP past two screenfuls and a row leaves the screen as all the copies would, but puts
fewer lines in the history: 8 bytes could ask for 65535 rows of work. DECSTR resets all of
SGR, as DEC has it; xterm keeps faint, crossed out and double underline. A tab back
(CBT) at the end of a full line moves the cursor and the next character is written
there; in xterm 407 it goes to the next line all the same, as after a tab forward, which
leaves the wrap pending in mwt too. DECSTR sends the saved cursor it resets home with no wrap pending;
xterm keeps the cursor's pending wrap in it, so that DECRC and a character go to the
next line, which foot, kitty and Alacritty do not. Kept, it took a wrap to another
width that the same bytes do not leave there (RESIZE.md C5).

A character that is not ASCII ends a sequence. xterm puts a combining mark on the
character before, ignores a C1, and reads U+00A0 to U+00FF as their ASCII counterparts.
SUB is dropped where xterm prints ␦.


## Input

mwt binds the first seat the compositor announces. Other globals that go away
(clipboard, primary selection, decorations, activation, the viewporter for the mouse
pointer) are kept; what mwt asks of them then does nothing.

A mouse that goes off the seat with its button down on an item of the context menu runs
the item where the compositor sends the release itself, as sway does: mwt cannot tell
it from one let go. Where a compositor does not, the menu closes first and the releases
mwt makes up run nothing.

With Ctrl, a letter of a layout that is not Latin is taken as the Latin letter in its
place, so Ctrl+C interrupts on a Russian layout. In a keymap with no Latin layout (a
Latin one has a-z on most letter keys), so are the keys of `` ` [ \ ] / `` on QWERTY,
and of `@ [ ] \ ^` on JIS where the layout has kana, without and with Shift, for the
controls they make: Ctrl+\ raises SIGQUIT on a Ukrainian layout, Ctrl+Shift+ё is RS. Not
AltGr's levels, and not a key another layout of the keymap has ASCII on: xkbcommon takes
that one. The keys of `; ' , .` make none and keep their letter, as ж on Russian does.
With a Latin layout beside it, xkbcommon gives for Ctrl what that layout has on the key:
ESC and GS for the keys of [ and ] beside `us`, the letter and `+` beside `de`. Beside
`us` that holds for Latin layouts too: Ctrl+Shift on the key of § on `fr,us` is Ctrl+?
there.

Ctrl+? sends DEL, unless Ctrl+Shift on the key of `?` is a shortcut of mwt: on the key of
`+`, `=`, `-` or `0` it zooms, in on the Danish, Finnish, Norwegian, Swedish, Estonian
and Faroese layouts, `pl(qwertz)` and `ro(winkeys)`, out on `fr(ergol)`, back on
Mongolian; on the key of A, C or V, where a layout that is not Latin may have `?`
(`ca(ike)`), it selects, copies or pastes.


## Bell

BEL makes no sound and does not flash. Without the focus the window asks for attention
through xdg-activation, once until it gets the focus back: sway marks it urgent, GNOME
shows it is ready. KWin gives it the focus instead when no window is active, or when its
focus stealing prevention is off. With the focus nothing happens, nor before the window
first shows or while mwt's menu is open. mwc marks the desktop of a window on another
desktop urgent (ext-workspace-v1) and shows nothing on the current one. Compositors
without xdg-activation show nothing.


## Fonts

A character the font has only in a bold or italic face, as U+27BF only in DejaVu Sans
Mono Bold, is drawn from another font in the other styles, and from that face only when
no font on the system has it.

A glyph of the font may reach a cell into its neighbours, as an italic does.

A glyph from another font is drawn smaller where it does not fit its one or two cells,
and not at all where it would be less than a pixel high then: U+FDFD from Noto Sans
Arabic, about 12 cells wide, at 6 pt. Characters a monospaced font has come from it
rather than from a proportional one, but only as fontconfig tells them apart: Noto Sans
Mono sets no spacing and counts as proportional.

Box drawing and block elements, U+2500 to U+259F, and the DEC scan lines U+23BA to
U+23BD come from mwt and not from the font: lines in the middle of the cell, as thick as
the font's underline and at least a pixel a scale, heavy lines and light ones in bold
twice that, double lines two light strokes also in bold. A font's own design of them is
not used, nor its italic. Arcs and diagonals are thinner to the eye than straight lines,
being smoothed. A cell narrower than two pixels a dash runs some of the dashes of ┄ and ┈
together.

Out of memory a glyph may be blank. Left so by its bitmap or by the list of the system's
fonts, tried again at most once a second, it shows once its row is drawn again; where
loading the fallback face failed, only once the glyph cache empties or the font is
zoomed.


## Installation

`make install` puts the terminfo entry in `/usr/share/terminfo` whatever `PREFIX` is,
since ncurses does not look under `/usr/local`.

Without the entry mwt falls back to `TERM=xterm-256color`, which promises more than mwt
does: changing colors (`ccc`, `initc`, `oc`, `Cs`, `Cr`), a visual bell (`flash`,
reverse screen), meta mode (`km`, `smm`, `rmm`), blinking text (`blink`), left and right
margins (`smglr`, `smglp`, `smgrp`, `mgc`), the printer (`mc0`, `mc4`, `mc5`, `mc5i`),
memory lock (`meml`, `memu`), setting the selection (`Ms`), `kIC`, which pastes (see
Sequences left out), and the keypad keys `ka1` to `kc3`, which mwt sends as the normal
cursor keys (see Keypad mode). Install the entry.
