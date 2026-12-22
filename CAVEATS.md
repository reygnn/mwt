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

mwt ends when the shell ends, also while jobs it left in the background keep the pty
open. It learns of the end through a pidfd; without one (Linux before 5.3, or a seccomp
filter that denies it) it asks every 250 ms. SIGCHLD is set back to its default, so that
the kernel does not reap the shell where what started mwt left it ignored.

When the window closes, the shell gets SIGHUP. mwt waits two seconds for it and then
exits. A shell that ignores the signal (nohup) or takes longer to clean up runs on
without a terminal; mwt does not kill it.

A program that makes mwt its tracer (`PTRACE_TRACEME`, as some do to keep a debugger
away) and is mwt's own child, as with `mwt -e`, stops at the first signal it gets, a
resize being one, and stands until the window is closed: mwt is no debugger and does
not let it go on. Once mwt has ended it gets the SIGHUP as any other. Under a shell the
shell is its tracer, not mwt.

Output that floods the window, as `yes` or `cat` of a large file, is read in pieces with
a pause of 50 µs between short reads. That halves the CPU mwt takes, and such a flood
ends 25 to 35 % later than without the pause. An echo of typed input waits once. A frame
callback that has just come is drawn before the pty is read again: in a flood the
picture keeps up, and the output waits that much longer.

A token mwt was started with (`XDG_ACTIVATION_TOKEN`, `DESKTOP_STARTUP_ID`) is
taken out of the shell's environment and not used: the compositor decides
whether a new window gets the focus.


## Window size

`-g` and the window are limited to a grid of 4096x2048 and a buffer under 2 GiB. With a
9x18 pixel font that is about 1800x1800 cells; `-g` refuses more with exit code 125, and
the grid stays at 4096x2048 in the largest window.

mwt draws no frame of its own and uses no libdecor: frames are the compositor's job,
asked for through xdg-decoration. Where that is missing, as in GNOME and Weston, or the
compositor answers that the client draws them, the window has no frame, no title bar and
no border.

mwt draws at scale 1. On an output with a larger one the compositor scales the picture
up, which blurs it.

A window takes the size a configure gives, floating too, and what the cells leave at the
right and bottom stays background, as in Alacritty and kitty. A size of whole cells of
mwt's own would come back from sway as a configure, which during a drag could come after
a later size and leave the window short of the pointer. Only the first size, for `-g`, is
mwt's. Under mwc the sizes of a resize are of whole cells all the same: mwt tells mwc its
cells (mwc_size_grid_v1, mwc's own protocol) and mwc picks them, so the size still comes
from the compositor alone.

While the pointer resizes the window (the configure says `resizing`), the grid and the
shell follow only once the size has rested 100 ms (`resize_delay_ms` in `config.h`) or
the resize ends, as foot's `resize-delay-ms`. The shell draws once and not for every
step, and the sizes in between change nothing. Meanwhile the window shows the grid it
has, cut at its edge or with background beside it. sway sends `resizing` for every
resize with the pointer; mwc only with `moveOpaque`, without it there is one size at
the release.

Ctrl+Shift+PgUp and Ctrl+Shift+PgDn make the font a point larger or smaller, down to 4
and up to 96, and Ctrl+Shift+Home gives back the one mwt started with (st's keys;
`zoom_step_pt`, `zoom_min_pt` and `zoom_max_pt` in `config.h`). The window keeps its size,
as every size is the compositor's, so it is the grid that changes: to the program and to
the text a zoom is a window of another size, with all that follows (docs/RESIZE.md). The
scrollback is wrapped anew, the rows of the screen are cut unless the shell marks its
prompt, and what a larger font cut does not come back with the smaller one. A scrollback
that is full loses its oldest rows where fewer columns need more of them. A press is a
size of its own to the program at once; a key held changes the font with each repeat and
the grid as a resize with the pointer does, once the steps rest `resize_delay_ms`, so the
program gets one size and not one for each repeat (BUGS.md has what bash makes of sizes
that come faster than it reads them). A key repeat slower than `resize_delay_ms` still
sends one size for each. mwc is told the new cells and picks its next sizes of them;
the window it has stays as it is until then, with a strip of background beside the
cells. With Ctrl+Shift the three keys are mwt's in every mode, so `kPRV6`, `kNXT6` and
`kHOM6` are not in `mwt.info`; with Alt as well they go to the program, and so do the
keypad's under NumLock (INPUT9), as Shift+KP0 does without a `kIC`.

The window's minimum size is one cell and the padding around it. A window hidden by the
compositor gets no frame callbacks; a configure it acked is drawn and committed all the
same, as some compositors wait for that commit. Without the memory for a new size, the
grid and the picture stay at the old one, and the rest of the window is empty until a
later size works.

A window of another width lays the lines of the history out anew: rows that autowrap
joined are one line, wrapped where the new width ends. Rows a program broke itself (`ls`
in columns, a table) stay rows and are wrapped each on its own. A wide character that
does not fit at the end of a row goes to the next, as when written; in a window one
column wide it is gone. Blanks a program wrote at the end of a line are text like any
character: `top` writes lines of 79 characters and a blank, which take two rows at 79
columns. So are blanks an erase left in a color: a row erased in blue to its end is a
line of that width. A line that went on into a row that is empty now keeps that empty
row.

The rows of the screen are not laid out anew: they are cut on the right or padded
there, as in a terminal without reflow. The cursor keeps its column, or the last one, and
a pending wrap stays only at the same width. Programs draw the screen again after a
resize by the rows they have there: a shell's line editor goes up the rows it counted
for its prompt and its line (bash 5.3, fish 4.9), and `less -X` (less 710) draws over
its rows with `ED 2`. Laid out anew, those rows would be others: the prompt would show
twice, the editor would draw over the output above it, or rows taken back from the
history would be erased. So the rows of the screen keep their old wraps; once in the
history, the next width lays them out anew. What a narrower window cuts off is not there
again in a wider one. A line of the history that goes on onto the screen is cut the same
way in the history: a command line taller than the window begins there, and the shell
counts those rows too. Output without a line feed at its end is cut so as well when the
prompt follows in its last row, or when fish's mark of a missing line feed wraps into it:
mwt cannot tell it from a command line.

Above a prompt its shell marked, the rows of the screen are laid out anew with the
history: `OSC 133 ; A` says in which row the prompt begins, and what is above it the shell
does not draw again. fish sends the mark from 4.0 on. bash and zsh send it with the mark
at the start of their prompt: `PS1='\[\e]133;A\a\]'"$PS1"` at the end of `.bashrc`,
`PS1=$'%{\e]133;A\a%}'"$PS1"` at the end of `.zshrc`. The rows from the prompt on are cut
as without the mark, a command that runs and what it has printed among them: nothing says
what draws there until the next prompt. So is a line that goes on into the prompt's row.
The prompt stays in its row. Narrower, the rows above it that have no room go into the
history, also where the screen has empty rows below the prompt; wider, rows of the
history come back above it, and where it has none the prompt moves up. A program that
moves the cursor above the prompt it was started from and draws there by rows, without
erasing the screen first, has the rows above the next mark up laid out all the same,
until it draws them again.

Another width alone moves no row between the screen and the history. A shorter window
moves rows into the history from the top, as far as the cursor's row stays, and only
what is below the screen then is cut off; text that ended further up stays where it is.
A taller window takes the newest rows of the history back onto the screen, as xterm
does, also above a screen that was erased while its history stayed. Narrower and back
gives the lines of the history that were, unless its limit cut some on the way. The
limit counts rows: a full history of lines as wide as the window holds about half of
them at half the width, and the oldest do not come back. Behind the alternate screen
the main one is cut the same way and gives and takes rows as if it were shown, the row
the cursor left there standing for the cursor; xterm leaves it as it is there. A
shorter window there lost the first lines in xterm 390, not the last: six lines, 1049h,
three rows, 1049l with the cursor in the last row shows the last three (one case, not
xterm 407).

A cursor a program saved (DECSC, `CSI s`, `?1048`, `?1049`) moves with its row and keeps
its column; one whose row is no longer on the screen goes to its first or its last row.
Without one, DECRC goes to the first row and column, as in any window of that size.

The alternate screen is cut the same way, and its program draws it again. A shorter one
loses rows at the top only as far as its cursor needs.

A resize leaves the tab stops alone, as xterm does: they are kept for 4096 columns, so
a narrower window and back loses none, and a wider one gets no new ones. foot and kitty
set them back to every eighth column, Alacritty keeps those that still fit.


## Selection and paste

The selected text reaches only as far as the scrollback, 1000 lines (`config.h`).

A selection goes with text that scrolls in place, as in less, and loses the lines that
scroll out (RULES.md SEL19). It ends when the program writes into one of its lines, by
the line, as xterm and kitty, or switches screens (RULES.md SEL18). The primary
selection keeps what was selected, so a middle click still pastes it; Ctrl+Shift+C then
copies nothing, as nothing is selected. In top, whose numbers change every second,
select and paste with the middle button.

A word selected by a double click and still held is grown anew, whole, at each move of
the pointer and after each turn of output read (RULES.md SEL22). One over a whole history
of 1000 lines at 400 columns, as `base64 -w0` writes, costs about 2.5 ms each time
(2026-12-18); a common word, and one that is let go, nothing to speak of.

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


## Replies and the line discipline

A program that stops output with `tcflow(TCOOFF)` is the only one that can start it
again. The stop is in the kernel; no key helps.

An unterminated DCS or OSC (ESC P or ESC ] without its end) swallows output up to the
next ESC, CAN or SUB, an OSC also up to BEL. bash usually ends it with the sequence of
its next prompt.

An OSC holds 1023 bytes, its number among them. A longer title is cut at a whole
character; a longer color query gets no answer. Of the titles a program sets, only the
last goes to the compositor, once a turn of the event loop and only once it has read what
mwt sent before: a flood of titles costs no messages. `-T` and `-a` are cut to 1023
bytes too, at a whole character, as each goes out in one Wayland message.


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
without width (ZWJ, VS16) are dropped, also when copying. A combining accent goes into
the letter before it where Unicode has one letter for both, as ü for u and U+0308, and is
copied as it came; that is all of Latin, Greek and Cyrillic with such a letter. A name that
mixes both spellings, or has two accents in another order than Unicode's, is not copied as
it came (RULES.md SEL23). Any other
accent, also a second one Unicode has no letter for, is dropped, and so are the voicing
marks of kana and Hangul jamo that come apart. tmux 3.8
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
and DECRQM answers "permanently set".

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

Combining characters that make no letter with the one before are discarded, see Character
widths. Setting colors through OSC is
ignored; queries are answered.

REP past two screenfuls and a row leaves the screen as all the copies would, but puts
fewer lines in the history: 8 bytes could ask for 65535 rows of work. DECSTR resets all of
SGR, as DEC has it; xterm keeps faint, crossed out and double underline. A tab back
(CBT) at the end of a full line moves the cursor and the next character is written
there; in xterm 407 it goes to the next line all the same, as after a tab forward, which
leaves the wrap pending in mwt too. DECSTR sends the saved cursor it resets home with no wrap pending;
xterm keeps the cursor's pending wrap in it, so that DECRC and a character go to the
next line, which foot, kitty and Alacritty do not.

A character that is not ASCII ends a sequence. xterm puts a combining mark on the
character before, ignores a C1, and reads U+00A0 to U+00FF as their ASCII counterparts.
SUB is dropped where xterm prints ␦.


## Input

mwt binds the first seat the compositor announces. Other globals that go away
(clipboard, primary selection, decorations, activation) are kept; what mwt asks of them then does nothing.

Where libwayland has no memory for the seat, the keyboard, the pointer, the clipboard,
the primary selection, the decoration, the activation or mwc's size grid, mwt runs
without it and says so on stderr, for the clipboard and the primary selection once
a seat (RULES.md MWT1): a window without a keyboard still shows what its program
writes. Without memory for what
a window needs, mwt ends with 125.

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

Caps Lock still counts on a key a layout without Latin letters has ASCII on, as
xkbcommon takes that one. On `us(chr)` and `il(biblical)` Caps Lock moves it to a level
without ASCII, and Ctrl sends the character there as text, Ctrl+Shift the control of the
first level: Ctrl+Caps Lock on the key of `` ` `` on `us(chr)` sends Ꮚ, not NUL, and so
on the number row of both and on the keys of `[` and `]` on `il(biblical)`. On `kz(ext)`
both levels of the key of `\` are ASCII and Caps Lock swaps them: Ctrl sends 0x1F,
Ctrl+Shift 0x1C. With xkeyboard-config 2.41 (Ubuntu 24.04) Ctrl+Shift+Caps Lock on the
key of `\` sends nothing on `dz(ber)` and six variants of `ma(tifinagh)`; 2.49 sends
0x1C. Left so on purpose: mwt is made for German and English, and a fix needs a second
xkbcommon state for every Ctrl on those keys.

mwt has no input method: it does not bind `zwp_text_input_manager_v3`, so fcitx5 and
IBus do not reach it, and Chinese, Japanese and Korean can be pasted but not typed.
Dead keys and Compose are xkbcommon's and work, with the table of the locale the
environment names (RULES.md INPUT38). Left out
on purpose: mwt is made for German and English, and a preedit string is text in the
grid that is not the program's.

Keys repeat at the compositor's rate and delay, 25 a second after 600 ms until it tells
them. A delay of 0 repeats at once, a rate of 0 does not repeat. After the event loop was
held up, a key sends at most 32 of the repeats it owes.

When the pointer leaves with a button down, or the seat loses its pointer, the buttons
held count as let go: a program that had their press gets their release. A sideways
wheel step sends a press and a release, as xterm does for buttons 6 and 7; a step up or
down a press only.

A selection dragged past the top or the bottom of the text scrolls a row every 25 ms
(`drag_scroll_ms` in `config.h`) while the pointer rests there. It stops when the drag
ends, the pointer is back over the text or gone, the window changes size, or the history
ends.

With modifyOtherKeys at level 1 Alt counts in the form, where xterm 414 with
`metaSendsEscape` leaves it out: there Alt+Shift+Enter is `CSI 27;2;13~`, which Emacs
reads as S-RET, and Ctrl+Alt+Tab is ESC TAB. The other way round, xterm puts Escape
with Ctrl+Alt (`CSI 27;5;27~`) or Alt+Shift and Ctrl+Alt+Shift+Space (`CSI 27;6;32~`)
into the form, where mwt sends ESC ESC and ESC NUL, as without it. mwt's form is the one that brings Alt
along, but Emacs' table has no `CSI 27;4;13~` and `CSI 27;8;13~` and types them as text
without the README's lines. Where a character needs Shift on the layout, the form has
Shift in it, as in xterm: Ctrl+; on `de` is `CSI 27;6;59~`, Emacs knows `;` only as
`CSI 27;5;59~` from `us`. So do `C-+`, `C-#`, `C-<` and the umlauts on `de`.

Ctrl+? sends DEL, unless Ctrl+Shift on the key of `?` is a shortcut of mwt: on the key of
A, C or V, where a layout that is not Latin may have `?` (`ca(ike)`), it selects, copies
or pastes.


## Bell

BEL makes no sound and does not flash. Without the focus the window asks for attention
through xdg-activation, once until it gets the focus back: sway marks it urgent. With
the focus nothing happens, nor before the window first shows.
mwc marks the desktop of a window on another desktop urgent
(ext-workspace-v1) and shows nothing on the current one. Compositors without
xdg-activation show nothing.


## Fonts

A character the font has only in a bold or italic face, as U+27BF only in DejaVu Sans
Mono Bold, is drawn from another font in the other styles, and from that face only when
no font on the system has it.

Regular takes the style a `-f` names; bold, italic and bold italic are regular's pattern
with weight and slant set, and its width kept. A character missing in bold is taken
from regular, in italic from regular, in bold italic from bold, then italic, then
regular, and only then from other fonts; bold is made up from a face that is not bold,
and the slant is lost. A family that is not monospaced gets a warning on stderr. The size
goes to fontconfig in points and in pixels, so that it picks the optical size. The cell
is as wide as `M`, loaded as the glyphs are.

A glyph of the font may reach a cell into its neighbours, as an italic does. It is cut
at its row, not at its cell.

At most 16 fallback faces are open; a new one takes the place of the one used longest
ago, and its glyphs drawn stay. The glyph cache is emptied at 65536 glyphs or 64 MiB of
bitmaps. A character no font has is in it as any other, so it is looked up once and
again after the cache was emptied, not each time it is drawn. The cache's hash takes
a random seed, so output cannot choose characters that collide.

A character no font has, or only one mwt cannot draw, as a color emoji without an
outline, is an empty box in its one or two cells: it shows that something is there, which
a copy has. Spaces stay blank whether a font has them or not, and so do Braille without a
dot and Hangul's fillers. The box is mwt's own, the same in every font and style.

A glyph from another font is drawn smaller where it does not fit its one or two cells,
and not at all where it would be less than a pixel high then: U+FDFD from Noto Sans
Arabic, about 12 cells wide, at 6 pt. Characters a monospaced font has come from it
rather than from a proportional one, but only as fontconfig tells them apart: Noto Sans
Mono sets no spacing and counts as proportional.

Box drawing and block elements, U+2500 to U+259F, and the DEC scan lines U+23BA to
U+23BD come from mwt and not from the font: lines in the middle of the cell, as thick as
the font's underline and at least a pixel, heavy lines and light ones in bold
twice that, double lines two light strokes also in bold. A font's own design of them is
not used, nor its italic. Arcs and diagonals are thinner to the eye than straight lines,
being smoothed. A cell narrower than two pixels a dash runs some of the dashes of ┄ and ┈
together.

Out of memory a glyph may be blank: for its bitmap or for FreeType loading it, or for its
fallback face or the list of the system's fonts, which are tried again at most once a
second. It shows once its row is drawn again. FreeType does not say when memory fails while its
autohinter measures a face, once for each face: its glyphs may then look otherwise until
the font is opened anew, by a zoom step and back or a new mwt.


## Installation

`make install` puts the terminfo entry in `/usr/share/terminfo` whatever `PREFIX` is,
since ncurses does not look under `/usr/local`. `TERMINFODIR` names another directory,
one ncurses searches: `~/.terminfo`, or one of `infocmp -D`. The entry is installed
first: where its directory cannot be written, `mwt` is not installed either.

Without the entry mwt falls back to `TERM=xterm-256color`, which promises more than mwt
does: changing colors (`ccc`, `initc`, `oc`, `Cs`, `Cr`), a visual bell (`flash`,
reverse screen), meta mode (`km`, `smm`, `rmm`), blinking text (`blink`), left and right
margins (`smglr`, `smglp`, `smgrp`, `mgc`), the printer (`mc0`, `mc4`, `mc5`, `mc5i`),
memory lock (`meml`, `memu`), setting the selection (`Ms`), `kIC`, which pastes (see
Sequences left out), and the keypad keys `ka1` to `kc3`, which mwt sends as the normal
cursor keys (see Keypad mode). Install the entry.
