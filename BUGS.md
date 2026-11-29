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

In a window one column wide, a line that ended in a wide character behind erased blanks
ends with an empty row from then on.

With a command line typed and not yet entered that takes a row more in the narrower
window, the shell writes it again in the last row and the screen scrolls; wider again,
the rows from before an erase are back above the text (docs/RESIZE.md, M4 and K4).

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

bash draws its line again after a resize, by the rows it counted at the old width:
readline does not know that the line was laid out anew. After many columns in one step,
as in a tiling compositor, the line with the prompt can show twice; dragged column by
column it does not. Seen with bash 5.3, a line of 50 to 75 characters and a window
going from 80 to 40 columns.

Programs can ask the terminal for replies (DA, DSR). If the program exits first, the
replies end up on the shell's command line.

If nobody reads the replies, as with `cat` of a recorded file, the kernel's line
discipline echoes them back into the running output. That shows as `^[[>1;10;0c` on
the screen. If a piece of output ends in ESC and the echo after it starts with `c`, the
result is ESC c: a reset, which also leaves the alternate screen, so what follows lands
on the normal screen and in the history. mwt only sees the mixed stream and cannot tell
echo from output; neither can xterm. The remedy:

    stty -echo; cat file; stty echo
