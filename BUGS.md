# Bugs

What goes wrong and is not fixed yet. A bug fixed leaves this file with its fix, which
has a test that fails without it. Decisions where no clear rule says what is right are
in CAVEATS.md.


## In mwt

### Window size

In a window one column wide, a wide character that ended a line leaves the blanks before
it in the line. `a\e[2C漢` at 5x3, resized to 1x3, gives the rows `a` and two blanks,
with the cursor in the last of them and a wrap pending. By docs/RESIZE.md L6 the blanks
go with the character: the rows `a` and an empty one, the cursor in column 0 and no wrap
pending.

Another height alone takes a saved cursor back to the row the last resize kept, also
when that row went below the screen or beyond the history's limit: by docs/RESIZE.md K2
it has no row left, and the place the state shows stands for it, as another width has
it. `\e[3;1H\e7\e[H` at 3x4, resized to 13x1 and then 13x6, puts the saved cursor back
into row 2, of rows that are new. Found by test_reflow.

A start of the screen that a resize kept below the screen, where V5 moved the screen up
for the cursor and the start's row went, is the oldest row of the history at another
width, and goes on as kept at the same width; by docs/RESIZE.md K2 it went with the rows
cut there, and the start the state shows stands for it. Found by test_reflow.

Another height alone takes the cursors' columns and wraps as the state has them. By
docs/RESIZE.md K5 it reads the columns the last resize kept, by C3, and by C5 a saved
cursor moved onto the screen has no wrap pending. Three examples, found by test_reflow:
`\e[4;1Habcd\e7\e[H` at 4x5, resized to 4x2, saves 3,3 with a wrap pending and gives
3,1 still pending, and an `x` after DECRC goes to a new row and scrolls the screen
instead of into the last column; `abcd\e7\r\n\nx` at 4x3, resized to 4x1, keeps the
wrap of a saved cursor whose row went into the history; and
`abcde\e7\r\e[41m\e[2K\e[m\e[?7l\e[?47h` at 5x1, resized to 5x5 and then 5x2, keeps
4,0 pending behind a row that is no longer full.

With a command line typed and not yet entered that takes a row more in the narrower
window, the shell writes it again in the last row and the screen scrolls; wider again,
the rows from before an erase are back above the text (docs/RESIZE.md, M4 and K4).

### Input

Should the seat mwt bound go away, another one the compositor announced already is not
taken up; only a seat announced later is.

### Fonts

A face that maps a character to an empty glyph counts as having it. DejaVu Sans Mono
Oblique does so for U+1D3D, which is blank in italic and bold italic.

Accents above the font's ascent, as on Ǖ, are cut at the row.


## Outside mwt

Each with the program and version it was seen with, and where it is reported upstream.

bash draws its line again after a resize, by the rows it counted at the old width:
readline does not know that the line was laid out anew. After many columns in one step,
as in a tiling compositor, the line with the prompt can show twice; dragged column by
column it does not. Seen with bash 5.3, a line of 50 to 75 characters and a window
going from 80 to 40 columns. Every terminal that lays lines out anew has it (GNOME
Terminal, Alacritty, kitty, WezTerm); not fixed upstream as of bash 5.3. Reported on
bug-bash in 2017 (https://lists.gnu.org/archive/html/bug-bash/2017-06/msg00094.html)
and for Ubuntu as LP #1927063 (https://bugs.launchpad.net/bugs/1927063).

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
