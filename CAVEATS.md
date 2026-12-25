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
open.

When the window closes, the shell gets SIGHUP. mwt waits two seconds for it and then
exits. A shell that ignores the signal (nohup) or takes longer to clean up runs on
without a terminal; mwt does not kill it.

A program that keeps debuggers away with `PTRACE_TRACEME` and is started with `mwt -e`
stops at the first signal, a resize being one, and stands until the window is closed.
Started from a shell it does not.

Output that floods the window, as `yes` or `cat` of a large file, ends 25 to 35 % later
than it could: mwt pauses between short reads, which halves the CPU it takes.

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
right and bottom stays background, as in Alacritty and kitty.

While the pointer resizes the window, the grid and the shell follow only once the size
has rested 100 ms (`resize_delay_ms` in `config.h`) or the resize ends. Meanwhile the
window shows the grid it has, cut at its edge or with background beside it.

Ctrl+Shift+PgUp and Ctrl+Shift+PgDn make the font a point larger or smaller, down to 4
and up to 96, and Ctrl+Shift+Home gives back the one mwt started with (`zoom_step_pt`,
`zoom_min_pt` and `zoom_max_pt` in `config.h`). The window keeps its size and the grid
changes, as in a resize: what a larger font cuts off the screen does not come back with
the smaller one, and a scrollback that is full loses its oldest rows where fewer columns
need more of them. The three keys are mwt's in every mode; with Alt as well they go to
the program.

Without the memory for a new size, the grid and the picture stay at the old one, and the
rest of the window is empty until a later size works.

In a window of another width the lines of the history are wrapped anew: rows that
autowrap joined are one line. Rows a program broke itself (`ls` in columns, a table) stay
rows and are wrapped each on its own. Blanks a program wrote at the end of a line are
text like any character: `top` writes lines of 79 characters and a blank, which take two
rows at 79 columns. In a window one column wide a wide character is gone.

The rows of the screen are cut on the right or padded there, as in a terminal without
reflow, and what a narrower window cuts off is not there again in a wider one. Programs
draw the screen again by the rows they have there; wrapped anew, a prompt would show
twice, or the shell's editor draw over the output above it (docs/RESIZE.md, R4). A line
of the history that goes on onto the screen is cut the same way.

Above a prompt its shell marked, the rows of the screen are wrapped anew too:
`OSC 133 ; A` says in which row the prompt begins. fish sends the mark from 4.0 on. bash
and zsh send it with the mark at the start of their prompt:
`PS1='\[\e]133;A\a\]'"$PS1"` at the end of `.bashrc`, `PS1=$'%{\e]133;A\a%}'"$PS1"` at the
end of `.zshrc`. The rows from the prompt on are cut as without the mark, a command that
runs and what it has printed among them.

A shorter window moves rows into the history from the top, as far as the cursor's row
stays, and only what is below the screen then is cut off. A taller one takes the newest
rows of the history back onto the screen, as xterm does, also above a screen that was
erased. The scrollback's limit counts rows: a full history of lines as wide as the window
holds about half of them at half the width, and the oldest do not come back. The
alternate screen is cut as well, and its program draws it again.

A resize leaves the tab stops alone, as xterm does.


## Selection and paste

The selected text reaches only as far as the scrollback, 1000 lines (`config.h`).

A selection goes with text that scrolls in place, as in less, and loses the lines that
scroll out (RULES.md SEL19). It ends when the program writes into one of its lines, by
the line, as xterm and kitty, or switches screens (RULES.md SEL18). The primary
selection keeps what was selected, so a middle click still pastes it; Ctrl+Shift+C then
copies nothing, as nothing is selected. In top, whose numbers change every second,
select and paste with the middle button.

A paste over 64 MiB is dropped whole, with a message on stderr; what still waits for a
program that does not read counts too. A paste is also dropped, with a message, when
there is no memory or no pipe for it (RULES.md MWT3). Of the controls only tab, CR and
LF are pasted, LF as CR.

The clipboard and the primary selection are offered and taken as UTF-8 only. X11's
`STRING`, which is Latin-1, is left out: a client that has only that cannot paste into
mwt.

With Ctrl+Shift+letter on non-Latin layouts without a Latin second layout, the key's
QWERTY position counts.


## Replies and the line discipline

A program that stops output with `tcflow(TCOOFF)` is the only one that can start it
again. The stop is in the kernel; no key helps.

An unterminated DCS or OSC (ESC P or ESC ] without its end) swallows output up to the
next ESC, CAN or SUB, an OSC also up to BEL. bash usually ends it with the sequence of
its next prompt.

An OSC holds 1023 bytes, its number among them. A longer title is cut at a whole
character, as `-T` and `-a` are; a longer color query gets no answer.


## Keypad mode

The application keypad mode (ESC =, ESC >, CSI ? 66 h and l) is kept and reported by
DECRQM but does not change the keys. With NumLock the digits send digits and Enter sends
`\r`; without it they send the normal cursor and tilde sequences. This is xterm's
behavior with its default mode 1035. If the mode took effect, the keypad would send
ESC O q instead of 1 as soon as a curses program starts (`smkx` in `mwt.info` turns it
on). With NumLock a keypad key is a cursor key only with Shift: Ctrl+8 there sends DEL,
Alt+8 ESC 8.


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

Of the VT100's own sequences, the newline mode (LNM), the alignment pattern (DECALN,
`ESC # 8`) and DECID (`ESC Z`) are left out too: only test programs send the last two.

The cursor never blinks: the blinking styles of DECSCUSR are drawn steady. Blinking text
(SGR 5, 6) is ignored.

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

Setting colors through OSC is ignored; queries are answered.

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

Where libwayland has no memory for the seat, the clipboard and the like, mwt runs without
it and says so on stderr (RULES.md MWT1). Without memory for what a window needs, mwt
ends with 125.

Ctrl+C interrupts on a Russian layout: Ctrl takes the Latin letter in the key's place.
Caps Lock with Ctrl can give another character on a few layouts without Latin letters;
left so, as mwt is made for German and English (RULES.md, INPUT5 and INPUT6).

mwt has no input method: it does not bind `zwp_text_input_manager_v3`, so fcitx5 and
IBus do not reach it, and Chinese, Japanese and Korean can be pasted but not typed.
Dead keys and Compose are xkbcommon's and work, with the table of the locale the
environment names (INPUT38). Left out
on purpose: mwt is made for German and English, and a preedit string is text in the
grid that is not the program's.

Keys repeat at the compositor's rate and delay, 25 a second after 600 ms until it tells
them.

With modifyOtherKeys at level 1 Alt counts in the form, where xterm 414 with
`metaSendsEscape` leaves it out. Emacs' table has no `CSI 27;4;13~` (Alt+Shift+Enter) and
`CSI 27;8;13~` (Ctrl+Alt+Shift+Enter) and types them as text without the README's lines.
Where a character needs Shift on the layout, the form has Shift in it, as in xterm, and
where it does not, not: Ctrl+; on `ch` is `CSI 27;6;59~`, Emacs knows `;` only as
`CSI 27;5;59~` from `us`. So it is with `C-=`, `C-#`, `C-$` and `C-<` on `ch`; the README
has lines for the five. It has none for the umlauts, nor for `C-+` and `C-'` on `de`,
which Emacs knows from `ch` as from `us`.


## Bell

BEL makes no sound and does not flash. Without the focus the window asks for attention
through xdg-activation, once until it gets the focus back: sway marks it urgent. With
the focus nothing happens, nor before the window first shows. Compositors without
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

A glyph of the font may reach a cell into its neighbors, as an italic does. It is cut
at its row, not at its cell.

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
U+23BD come from mwt and not from the font (RULES.md 2.1): a font's own design of them is not
used, nor its italic.

Out of memory a glyph may be blank until its row is drawn again.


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
