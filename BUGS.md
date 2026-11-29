# Bugs

What goes wrong and is not fixed yet. A bug fixed leaves this file with its fix, which
has a test that fails without it. Decisions where no clear rule says what is right are
in CAVEATS.md.


## In mwt

### The shell

`mwt -e` always exits with 0, also when the command fails or does not start. The error
message goes to the window, which closes at once, so it is hardly seen.

If `$SHELL` is not executable or not an absolute path (`SHELL=bash`), the window closes
at once. Only an empty or unset `$SHELL` falls back to the passwd entry.

`tests/evil.sh` checks both as they are now and reports a gap once they change.

### Window size

In a window one column wide, a wide character that ended a line leaves the blanks before
it in the line. `a\e[2C漢` at 5x3, resized to 1x3, gives the rows `a`, a blank and an
empty one, with the cursor behind the blank and a wrap pending. By docs/RESIZE.md L6 the
blanks go with the character: the rows `a` and an empty one, the cursor in column 0 and
no wrap pending.

A row of a line that goes into the history before the line's last row keeps its own
tail there, and the gap cell a wide character left. `\e[41m\e[2K\e[mabcde漢\r\n` at
6x2 leaves a red tail and a red gap cell on the row in the history. By docs/RESIZE.md H1
such a row has the line's tail; only the next change of width gives it that. Either
`push_hist()` does, or H1 says what the code does.

A cursor saved behind the alternate screen loses its pending wrap when the program there
turned autowrap off. `\e[40G\eMq\e[?1049h\e[?7l` at 18x8, then 16x8, 27x8 and 18x8:
after `\e[?1049l` the next character writes over the `q`. The place behind the
alternate screen keeps its pending wrap without autowrap (docs/RESIZE.md X2), the saved
cursor does not, as C3 reads the autowrap mode of the moment. Either C3 reads the main
screen's for the saved cursor, or this is a decision for CAVEATS.md.

With a command line typed and not yet entered that takes a row more in the narrower
window, the shell writes it again in the last row and the screen scrolls; wider again,
the rows from before an erase are back above the text (docs/RESIZE.md, M4 and K4).

### Selection and links

A selection or an underlined link below a scroll region that starts in the first row of
the main screen stays on its pixels when the region scrolls. The region pushes its rows
into the history, so the lines below it get new numbers while their rows are not drawn
anew: the selection is on other cells than the picture shows, and a later redraw of one
of those rows mixes the two. Where the whole picture moves (`move_whole()`), as for
emacs and vim with a status line, those rows are drawn anew; with many rows below the
region, 6 of 24, it shows. Found by reading, not confirmed by running.

### Sequences

REP past a screenful and a row leaves the screen as all the copies would, but puts
fewer lines in the history.

### Input

Should the seat mwt bound go away, another one the compositor announced already is not
taken up; only a seat announced later is.

With Ctrl, keys outside the three rows of letters are not taken as their Latin key.
With only a layout that is not Latin in the keymap, Ctrl on them sends what the layout
has there: on a Ukrainian layout Ctrl+\ gives ґ rather than raising SIGQUIT.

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
