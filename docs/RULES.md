# Rules

What the headless modules promise: `box.c`, `input.c`, `link.c`, `paste.c`,
`rc.c`, `sel.c`, `shell.c`, `util.c`, the VT core, `vt.c`, and what a cell
looks like, `look.c`. What `vt_resize()` does, and what writing, erasing and
moving rows do to their joins and tails, is in RESIZE.md. A rule has a name
(`SEL8`, `INPUT22`) that a comment at the code, a test and a mutant name.


## 1. Model

### 1.1 What has a rule

What a user, the program on the pty or another module can tell: what a
function of a header answers, what goes to the pty, what is copied, what is
drawn, what is read from a file. How it is done inside has none.

- Code does what a rule says. A test holds what a rule says, and nothing
  else.
- Where no rule says what is right, the rule is written first, as a question
  in section 4, and the test waits for the answer. A test that would hold what
  the code happens to do is the sign that a rule is missing.
- Code for a case mwt does not reach has a rule that says what the case is,
  or it goes. A test that needs a state mwt cannot be in (a cell written by
  hand, a descriptor that blocks) is the same sign.

### 1.2 Names

- A rule's name is its module's file name in capitals and a number: `SEL8` is
  in `sel.c` or `sel.h` and in `test_sel.c`. No name here can be read as one of
  RESIZE.md, whose names are one capital and a number.
- A number is given once. A rule that goes leaves its number unused, and the
  line stays, saying when it went. A new rule gets the next number of its
  module, wherever it stands in the text.
- A rule is a list item of section 2 that begins with its name in bold and a
  full stop.
- A rule's words may be made clearer under its name. When what holds changes,
  the rule keeps its name and section 4 says what changed, and since when.
- A word a rule makes clearer is followed to every place that does what it
  says, in the code and in the tests, not only to the one that led to it:
  RC2's blanks were defined for the edges of a line, while the name was
  still checked for a space and a tab only (DEC28).
- The VT core's rules are `VT1` and on (2.9). A terminal's name is none:
  `VT52`, `VT100`, `VT102`, `VT220`, `VT320`, `VT420` and `VT520` are the
  terminals, and the number 52 is not given. Questions are
  `DEC1` and on (section 4), measurements `MEAS1` and on (section 5), what the
  tests check `CHECK1` and on (section 3).

### 1.3 Terms

- **Row**: a row of the history or the screen, known by its absolute number
  (`vt_abs_line()`), which stays with its text while the screen scrolls. The
  headers call it a line.
- **Line**: rows joined where they wrap, as RESIZE.md 1.1. A row **goes on**
  when the next row is of the same line (`vt_abs_wraps()`).
- **Blank**: a cell whose character is U+0020, whatever its colors.
- **Right half**: the second cell of a wide character (`ATTR_WDUMMY`). The
  first is its left half.
- **The program**: what runs on the pty. **Its mouse**: a mouse mode is on
  (`MODE_MOUSE`).
- **Cells are counted from 0**, columns and rows, unless a rule says
  otherwise.


## 2. Rules

### 2.1 box: box drawing and block elements

`box.h`, `box.c`, `test_box.c`.

- **BOX1.** The light stroke is the font's underline thickness, rounded; for
  a font that has none, a tenth of the cell's width. It is at least one pixel
  for each unit of the scale.
- **BOX2.** Drawn here are U+2500 to U+259F and U+23BA to U+23BD, and nothing
  else. Of those U+2580 to U+259F are blocks: drawn in their colors as they
  are.
- **BOX3.** A drawing fills its `w * h` bytes: what it does not cover is 0.
- **BOX4.** A heavy stroke is twice the light one, and bold makes light
  strokes heavy. A light stroke is at most half the cell's smaller side, a
  heavy one at most all of it.
- **BOX5.** A line's arms run from the middle of the cell to its edges, each
  in its own weight, so that neighbours join. A stroke of any weight sits in
  the middle by one rule, so a heavy one covers a light one.
- **BOX6.** A double line is two strokes a stroke apart, each as thick as the
  light stroke, or thinner where the three would not fit the cell; bold does
  not change it, and its strokes do not touch. A line that crosses a straight
  double line goes through it; an arm that ends at one ends at its near
  stroke; at a corner of double lines each stroke turns into the one it
  faces, and the middle of a cross of them is open.
- **BOX7.** Dashed lines have two, three or four dashes across the cell, in
  the weight of their name, with the gap split over both ends, the odd pixel
  behind the dash, so that a row of them keeps its rhythm. A dash keeps a
  pixel.
- **BOX8.** A rounded corner is the centre lines of its two arms joined by a
  quarter circle as large as the cell allows, of one radius for all four
  corners; each leaves the cell where the straight lines do, so on a cell of
  even size they are not mirror images. A diagonal runs from corner to corner, and the cross is both. They are as thick
  as the light stroke.
- **BOX9.** Halves, eighths and quadrants: an eighth of the cell is rounded
  the same way for every block, so that a block and its complement tile the
  cell. A shade is an even cover of a quarter, a half and three quarters.
- **BOX10.** The scan lines U+23BA to U+23BD are lines 1, 3, 7 and 9 of nine
  across the cell, in the weight of the light stroke, and lie in it.

### 2.2 input: keys and the mouse

`input.h`, `input.c`, `test_input.c`.

Keys:

- **INPUT1.** The modifiers of a key or a mouse report are Shift, Alt and
  Ctrl as they are in effect: held, latched or locked.
- **INPUT2.** When the keyboard leaves, every key counts as let go and what
  was latched ends. Caps Lock, NumLock and the layout stay.
- **INPUT3.** The special keys are the cursor keys, Home, End, Insert,
  Delete, PgUp, PgDn, Backspace, Enter, Tab, Shift+Tab (`ISO_Left_Tab`),
  Escape, the keypad's Begin, Menu and F1 to F12. A keypad key that gives one of
  them is that key. Their bytes are the VT core's (`vt_key()`), by its modes.
- **INPUT4.** F13 to F24 are F1 to F12 with Shift.
- **INPUT5.** With Ctrl, a key whose character is not ASCII stands for the
  Latin letter another layout of the keymap has on it. A key that gives ASCII
  stays what it is. Beside a Latin layout, a key no layout has a Latin letter
  on stays what it is too. A layout is Latin when at least 13 of the 26 letter
  keys give Latin letters.
- **INPUT6.** In a keymap without a Latin layout such a key stands for the
  letter QWERTY has at its place, and the keys QWERTY has `` ` [ \ ] / `` on
  stand for those, without Shift and with it; on a kana layout by the places
  of the JIS keyboard. Not at a level reached with AltGr, nor where a layout of
  the keymap has ASCII there.
- **INPUT7.** Ctrl+Shift with A, C, V, `+` or `=`, `-`, 0 selects all,
  copies, pastes the clipboard, zooms in, zooms out, sets the zoom back. The
  key is found by its base letter through INPUT5, and a key that gives a
  special key is none of them.
- **INPUT8.** With Shift and neither Ctrl nor Alt: Insert pastes the primary
  selection; PgUp and PgDn move the view by a page; Home and End move it to the
  top and the bottom. In the alternate screen PgUp, PgDn, Home and End go to
  the program, and Home and End also where the mouse is the program's.
- **INPUT9.** A Shift that turns a keypad key back into its cursor key under
  NumLock does not paste or move the view. That holds for the keypad's keys
  only.
- **INPUT10.** With Ctrl, a key that stands for a Latin letter or one of
  ``@ [ \ ] ^ _ ` { | } ~`` (INPUT5) sends its control character; `/` sends
  0x1F. Alt still applies.
- **INPUT11.** Ctrl+`?` sends DEL. `?` without Ctrl is `?`.
- **INPUT12.** With neither Ctrl nor Alt a key goes through compose: while a
  sequence is open nothing is sent, a sequence that is cancelled sends nothing,
  one that is complete sends its text.
- **INPUT13.** A key that does not go through compose ends what a dead key
  began. One that does leaves it.
- **INPUT14.** Alt sends ESC before the key's bytes. What does not fit in the
  answer is not sent in part: a text of 64 bytes or more, composed or the
  key's own, is not sent, and the answer says so (`DO_TOO_LONG`), for the toast
  mwt shows (DEC8).
- **INPUT15.** Every press has one answer, and nothing of the press before is
  left in it.

The mouse:

- **INPUT16.** The mouse goes to the program while it is its mouse and Shift
  is not held. The SGR form alone is no mouse mode, and no other modifier takes
  the mouse back.
- **INPUT17.** A report has its button's code with 4 added for Shift, 8 for
  Alt, 16 for Ctrl, and the cell counted from 1. In the SGR form it is `CSI <
  code ; column ; row`, then `M` for a press and `m` for a release.
- **INPUT18.** In the X10 form it is `CSI M` and three bytes, each 32 more
  than its value. A release is button 3 with the modifiers kept. A cell from
  223 on, counted from 0, is sent as byte 0.
- **INPUT19.** A report is whole or not there: 0 when `buf` has no room for
  it.
- **INPUT20.** The buttons are left, middle and right with codes 0 to 2, and
  four side buttons (`BTN_SIDE`, `BTN_EXTRA`, `BTN_FORWARD`, `BTN_BACK`) with
  codes 128 to 131. Any other is not reported.
- **INPUT21.** Who a button's events go to is decided at its press: its
  release goes there too, whatever happens in between. A side button the
  program does not get is not held.
- **INPUT22.** No button report without a mouse mode, for a press as for a
  release: the program may have turned the mouse off while the button was
  held (DEC3).
- **INPUT23.** A move goes to the program while it holds a button; while no
  button is held, when the mouse is its.
- **INPUT24.** A move changes the report when the cell does. In the X10 form
  all cells from 223 on are one, by column and by row.
- **INPUT25.** A move to another cell is reported in mode 1003 always, in
  mode 1002 while a button is held, in mode 1000 never. Its code is 32 more
  than that of the first button held of left, middle, right, the side
  buttons; 35 with none.
- **INPUT26.** The cell at the pointer is the one its pixel lies in, by the
  scale, the padding and the cell's size, and clamped to the grid.
- **INPUT27.** A step of the wheel: where the mouse goes to the program
  (INPUT16), a report; else in the alternate screen, arrow keys; else it moves
  the view. With Shift in the alternate screen of a program that has the mouse,
  nothing. Sideways it only reports.
- **INPUT28.** The wheel's codes are 64 up, 65 down, 66 left, 67 right.
- **INPUT29.** Within a frame of the pointer the notches of an axis add up,
  and so do its pixels. Notches count where there are any, and the pixels that
  came with them do not. Without a notch the pixels add up over frames to a
  step every `step` pixels, whole steps only.
- **INPUT30.** A frame gives at most 10 steps either way. What is past that
  goes.
- **INPUT31.** When the finger leaves the touchpad, what built up goes, after
  that frame's own steps.
- **INPUT32.** A frame starts afresh: nothing of its values, notches or stop
  is left for the next. There are two axes, vertical and horizontal, each on
  its own; any other is not counted.

### 2.3 link: URLs in the text

`link.h`, `link.c`, `test_link.c`.

- **LINK1.** A URL begins with `http://`, `https://`, `ftp://`, `file://` or
  `mailto:`, in any case, with something after it, and not straight behind an
  ASCII letter or digit.
- **LINK2.** It ends before a blank or a control, DEL, the C1 controls and
  the no-break space (of those VT2 lets only the blanks into a cell), one of ``< > " ` { } | \ ^``, U+2500 to U+259F, the
  spaces U+2000 to U+200B, the angle brackets U+27E8 and U+27E9, and CJK and
  fullwidth punctuation, not the letters and digits among them.
- **LINK3.** Punctuation at its end is not part of it: `. , : ; ! ? ' *`. Nor
  is a closing `)` or `]` it did not open. One it opened is, each kind counted
  on its own.
- **LINK4.** A URL runs over the rows of a line. It is looked for `LINK_SPAN`
  cells either side of the cell, and one longer than that is cut there; what is
  cut at its start is no URL. The alternate screen is not a line with the
  history.
- **LINK5.** The URL at a cell is the run of URL characters the cell is in,
  from the first scheme in it at or before the cell: a scheme further on, as
  in a query, is part of it. None where the cell is before the scheme or behind
  the URL's end. On a right half it is the left half's.
- **LINK6.** Hidden text is no URL and ends one.
- **LINK7.** The answer is the URL's first and last cell and, when asked for,
  its text as UTF-8, each wide character once. Out of memory is no URL.
- **LINK8.** Two links are the same when their four positions are.
- **LINK9.** The opener's command is `spec` split at blanks and tabs into
  words, without quotes and without a shell, then the URL, then NULL. None
  when `spec` has no word, does not fit or has too many words.

### 2.4 paste: what a paste becomes

`paste.h`, `paste.c`, `test_paste.c`.

- **PASTE1.** Valid UTF-8 has no overlong form, no surrogate, nothing past
  U+10FFFF, and no sequence that its buffer cuts.
- **PASTE2.** A code point is appended as UTF-8 and the buffer grows as
  needed. Out of memory leaves it as it was.
- **PASTE3.** A paste is read a turn at a time: `PASTE_MORE` when the source
  has no more now or the turn is used, `PASTE_OK` at its end. A turn is used
  once `turn` bytes have come; the read that passes it is taken whole.
- **PASTE4.** A paste of `max` bytes fits; one byte more is
  `PASTE_TOO_LARGE`, and no more than that is read or kept.
- **PASTE5.** Out of memory is `PASTE_NOMEM`, and nothing is lost track of.
- **PASTE6.** What a source sent becomes UTF-8. A byte that is not part of
  valid UTF-8 is the Latin-1 character of its value, so nothing pasted is lost.
- **PASTE7.** The C1 controls, U+0080 to U+009F, go. U+00A0 stays.
- **PASTE8.** `max` bytes of the decoded text fit; more is
  `PASTE_TOO_LARGE`.
- **PASTE9.** On its way to the program, of the controls only tab and CR
  stay: a line feed becomes CR, CR LF one CR, the others and DEL go. Every
  other byte stays.
- **PASTE10.** With bracketed paste the text goes between `ESC [ 200 ~` and
  `ESC [ 201 ~`.
- **PASTE11.** Of what has gone to the pty it is known whether an opening
  bracket went out and its closing one not, however the writes cut it.
- **PASTE12.** The text types offered and taken are, best first,
  `text/plain;charset=utf-8`, `UTF8_STRING`, `text/plain` and `TEXT`, by their
  whole names. Any other is none of them.

### 2.5 rc: the mwtrc

`rc.h`, `rc.c`, `test_rc.c`.

- **RC1.** A color is `#rgb`, `#rrggbb`, or `rgb:r/g/b` with one to four hex
  digits a channel, `rgb:` in any case, and nothing after it. A channel of
  other than two digits is scaled to 8 bits, rounded.
- **RC2.** A line is `Mwt*resource: value` or `Mwt*app-id*resource: value`.
  `*` and `.` both separate, `Mwt`, the app-id and the resource are read in
  any case of their ASCII letters, in every locale. Blanks (space, tab and
  the other ASCII ones) before the line, before the colon and around the
  value do not count. Inside the name a blank, a control or DEL makes a bad
  line, as no app-id holds one (UTIL17). A line that begins with `!`
  and an empty one are skipped.
- **RC3.** The resources are `foreground`, `background`, `cursorColor`,
  `selectionForeground`, `selectionBackground`, `color0` to `color15`,
  `minimumContrast` and `urlLauncher`.
- **RC4.** A line for the window's app-id wins over one without, later lines
  over earlier ones, for every resource. A line for another app-id does not
  count.
- **RC5.** A bad line changes nothing and is named on stderr with path and
  line: a NUL byte anywhere in it, also in a comment or a line for another
  app-id; no colon, no `Mwt`, an unknown resource, a value that is not a
  color, a `minimumContrast` that is not digits with at most one point and
  at most two after it, as `4.5` or `.5`, from 0 to 21; a `urlLauncher`
  that is empty or does not fit. A blank, a control or DEL inside the name
  (RC2) is named with the first such byte in hex, as an editor may not show
  it. Their count and the first one's line come back, for the toast mwt
  shows.
- **RC6.** The cursor's color is the first of: a `cursorColor` line, the
  color of a `foreground` line, `config.h`'s `color_cursor`.
- **RC7.** The contrast of two colors is WCAG's ratio, 1 to 21, the same
  either way round.
- **RC8.** Text is drawn in its own color, or, where its contrast to its
  background is below `minimumContrast`, in the theme's foreground or
  background, whichever stands out more, and only if that is better. Text in
  its background's color is left alone.
- **RC9.** The cursor on a cell is drawn in the cursor's color; where that
  hardly stands out from the cell's background (a contrast below 1.5), in the
  cell's foreground; where that does not either, in whichever stands out most
  of the cursor's color, the cell's foreground and the theme's foreground and
  background.
- **RC10.** The mwtrc is `$XDG_CONFIG_HOME/mwt/mwtrc`, or with that unset or
  empty `$HOME/.config/mwt/mwtrc`, of at most 4095 bytes. None when neither
  is set and not empty, or the path does not fit, which is told apart.
- **RC11.** A check of the mwtrc takes every line by RC2, RC3 and RC5, also
  one for another app-id, and names each bad one on stderr as RC5 does, also
  those before a read that fails. Their count and the first one's line come
  back, and the error of a read that failed.
- **RC12.** `mwt -t` checks the mwtrc of RC10 by RC11 and opens no window.
  On stdout `PATH: ok` and exit 0; `PATH: N bad lines` (`1 bad line`) and
  exit 1; with none, exit 0 and `no mwtrc at PATH` where it is not there
  (ENOENT, also a symlink to nothing), `no mwtrc: XDG_CONFIG_HOME and HOME
  are not set` or `no mwtrc: its path is too long` where RC10 gives none.
  Where RC13 cannot open it or a read fails, `mwt: PATH: ` and the error in
  the C locale's words on stderr, nothing on stdout, and 125. Where stdout
  cannot be written, `mwt: stdout: ` and the error on stderr and 125; a
  closed stdout is `/dev/null` (UTIL10), and the exit code alone tells. With
  anything beside it (UTIL19), before any of it acts, `mwt: -t takes no
  other option or command` and the usage on stderr, and 125.
- **RC13.** The mwtrc is read only as a regular file, also through a
  symlink; opening it does not wait on a FIFO and makes no terminal mwt's. One that is not there is
  none. One that is not regular, cannot be opened or fails while read is
  named with its path and the error in the C locale's words (UTIL12), at
  startup in a toast; the lines read before a read that failed stand, and a
  line the failure cut off is none. With bad lines too, the startup's one
  toast names both: the lines of RC5, `; then `, the path and the error.

### 2.6 sel: the selection

`sel.h`, `sel.c`, `test_sel.c`.

- **SEL1.** The range is from the anchor to the end, both included, begun at
  whichever comes first.
- **SEL2.** A line selection runs from column 0 of its first row to the end
  of its last, whatever their length.
- **SEL3.** A word selection grows at both ends over the cells of the same
  kind, blanks or word characters, within the row. A character that is neither
  stays alone.
- **SEL4.** A word character is any above U+007F, and any ASCII above the
  blank but ``" ' ` ( ) [ ] { } < > | ; ,``. A right half is of its left half's
  kind.
- **SEL5.** A wide character is selected whole: with either half in the
  range it is drawn selected, and it is copied once.
- **SEL6.** The text copied is the range row by row, a newline between two
  lines and none at the end. Nothing without an active selection, nor out of
  memory.
- **SEL7.** A row that goes on is copied up to its join and the next row
  follows without a newline. Where the range ends before the join, it ends
  there.
- **SEL8.** A row that goes on is copied with its blanks, as far as the
  range has it. Of a row that ends its line, the blanks after its last
  character are not copied; a blank with a character after it in the row is,
  also when the range ends on it (DEC1).
- **SEL9.** The rows shown of rows `a` to `b`, in either order, are marked
  to be drawn anew, by where the view is, and no other.
- **SEL10.** Marking a selection marks the rows from its anchor to its end.
  Nothing for one that is not active.
- **SEL11.** A press on the cell of the press before, less than `double_ms`
  after it, counts on: one, two, three, then one again. Any other press counts
  one. The clock is unsigned milliseconds and may wrap between two presses.
- **SEL12.** A press begins a drag with anchor and end at its cell, by
  characters, words or lines for a count of one, two or three. A double or
  triple click selects at once, a single click nothing.
- **SEL13.** Shift and the left button move the end to the cell and leave
  the anchor. It is a drag.
- **SEL14.** A drag to another cell moves the end there, selects, and says
  that it changed. A drag to where the end is changes nothing once something
  is selected.
- **SEL15.** A drag marks the rows from the old end to the new and the
  anchor's row; the first drag of a press, the rows from the anchor to the end.
- **SEL16.** When the rows from `from` on count `n` more, each end at or
  behind `from` moves by `n`, and no other.
- **SEL17.** Select all is a line selection from the first row there is to
  the last row with a character that is not a blank, and no drag. On the
  alternate screen the first row is the screen's. Without such a row nothing
  is selected.
- **SEL18.** A selection that is done ends where output changed one of its
  lines (VT38), from its first to its last, also beside the columns
  selected. One being dragged does not: its text is taken when it is let go.
  The primary selection keeps the text it took (DEC24 to DEC26).

### 2.7 shell: the pty and the child

`shell.h`, `shell.c`, `test_shell.c`.

What waits for the pty:

- **SHELL1.** What is written goes to the pty in order: as much as it takes
  now, the rest when it takes more. Nothing is written to a pty that is not
  there.
- **SHELL2.** An error of the pty other than "not now" drops what waits: the
  program is gone.
- **SHELL3.** Out of memory drops what was to be written and says so.
- **SHELL4.** The buffer holds what waits and does not grow by what has gone
  out. Emptied, one larger than `OUT_KEEP` is given back.
- **SHELL5.** A reply is dropped while more than `max` bytes of replies wait.
  Only replies count, and never more than waits in all: one that has gone out
  still counts while as many bytes wait behind it.
- **SHELL6.** A call that a signal interrupted is made again: it is neither
  an error nor the end. mwt installs no handler today, so none is reached;
  the first handler makes them live (DEC5). Four never block, so no signal
  can stop them even then: the opener's three writes of one int into its
  own pipe and the read after a poll that said readable. They keep the loop
  so that all eight read alike; `test_shell` interrupts the other four.
- **SHELL7.** A character raises a signal when the pty has `ISIG` and it is
  its INTR, QUIT or SUSP character. One that is turned off is none.
- **SHELL8.** A key that raises a signal drops what waits, when something
  does: in the buffer, or as a paste still being read. With something in the
  buffer also what the kernel holds for the program unread goes, and a paste
  bracket that went out open is closed.

Reading:

- **SHELL9.** A turn reads until `max` bytes have come or for `ms`
  milliseconds, whichever comes first, but always once; the read that passes
  `max` is taken whole. It ends when `stop_fd` is readable.
- **SHELL10.** A read shorter than `SHELL_SHORT_READ` waits `pause_us` before
  the next, and no other does.
- **SHELL11.** The program is gone at EOF or an error of the read, which is
  EIO on a pty, and not when there is nothing to read now.

The child:

- **SHELL12.** The shell is `argv`; without one `$SHELL`, then the passwd
  entry's, then `/bin/sh`, each tried once. A `$SHELL` that is not an absolute
  path or does not start gives way to the next, with a line on the pty and on
  stderr, and `SHELL` is set to the one that runs.
- **SHELL13.** The child has `TERM`, `COLORTERM=truecolor`, no `LINES` or
  `COLUMNS`, default signals, none blocked, and no descriptor but 0 to 2.
- **SHELL14.** The pty has the size given and `IUTF8`; its master does not
  block and is close-on-exec.
- **SHELL15.** What does not start ends the child with 127 when it is not
  there, else 126, and says why on the pty and on stderr. A child that cannot
  take the pty does not end with 0.
- **SHELL16.** Without a pty or a fork the answer is no, with the errno of
  what failed, nothing left open and no pty named.
- **SHELL17.** The child is gone when it is reaped here or was already. Then
  its pid is 0, so that no signal goes to a pid that may be another's, and its
  status is kept.
- **SHELL18.** Waiting reaps the child if it ends within the time given.
- **SHELL19.** Hanging up closes the pty, sends SIGHUP and waits. It says
  whether the child was still running. There is no SIGKILL.
- **SHELL20.** mwt's exit code is the child's; 128 and the signal for one a
  signal ended; 0 when the hangup ended it or its status is not known.

The opener:

- **SHELL21.** A link's opener runs in a session of its own, with stdin and
  stdout on `/dev/null`, mwt's stderr, default signals, none blocked, and no
  other descriptor.
- **SHELL22.** It has `XDG_ACTIVATION_TOKEN` and `DESKTOP_STARTUP_ID` set to
  the token given, and neither without one: mwt's own do not reach it.
- **SHELL23.** It leaves no zombie and is no child mwt waits for: the child
  between ends at once and is reaped.
- **SHELL24.** The answer is no, with an errno, when the pipe or either fork
  fails, the child between dies before its fork, or the opener cannot be run:
  then with the errno of its exec, waited for up to a second.

### 2.8 util: small pieces

`util.h`, `util.c`, `test_util.c`.

- **UTIL1.** `-g` takes `COLSxROWS`, each from 1 to its maximum, and nothing
  after it. As `strtol` reads a number: a sign and blanks before it are taken.
- **UTIL2.** In the menu, Down goes to the next item that can be chosen and
  Up to the one before, round the end. From none, Down is the first and Up the
  last. Where none can be chosen it stays.
- **UTIL3.** The window's size for a grid is rounded up to whole logical
  pixels, so that the buffer holds the grid with its padding on each side.
- **UTIL4.** A grid is made to fit the bounds a compositor sends, by the
  scale, with the padding on each side: never larger than it was, one cell at
  least. A bound of 0 is none.
- **UTIL5.** The pixel rows of cell rows `top` to `bot` and how far `n` cell
  rows move them, by the padding and the cell's height. None where they do not
  all lie in the buffer.
- **UTIL6.** A block moved up takes the whole grid with it when it keeps
  five times as many rows as lie outside it, or more.
- **UTIL7.** The pool has the pixel rows of its pictures and room to scroll
  in, or the rows that fit in `INT32_MAX` bytes at 4 a pixel, whichever is
  less. None where not one picture fits, or the width or height is not
  positive.
- **UTIL8.** A picture scrolls without a copy by starting further on in the
  pool. At the pool's end it starts at 0 again, and that is a copy.
- **UTIL9.** A text is cut to a number of bytes without cutting a UTF-8
  sequence.
- **UTIL10.** Each of the descriptors 0 to 2 that is closed is opened on
  `/dev/null`, and nothing else is left open.
- **UTIL11.** The token mwt was started with is `XDG_ACTIVATION_TOKEN`'s,
  else `DESKTOP_STARTUP_ID`'s, and both names leave the environment. An empty
  one or one over `TOKEN_MAX` bytes is none; one of `TOKEN_MAX` is one.
- **UTIL12.** A toast's text is `name: not found` for ENOENT, else the name
  and the error as the C locale says it.
- **UTIL13.** A toast shows the end of its text: the last code points are
  kept, as many as asked for, and a byte that is not part of valid UTF-8
  (PASTE1) is U+FFFD.
- **UTIL14.** A toast that does not fit is cut from the left: an ellipsis,
  then the end. One that fits is not cut.
- **UTIL15.** A toast is as wide as its cells and the padding, at most the
  window less the margins, centered, below the top margin, in logical pixels
  rounded up. None when not one cell fits or the box is too high.
- **UTIL16.** The locale is the environment's, with its LC_CTYPE `C.UTF-8`
  where that is not UTF-8. Where it is not UTF-8 still, mwt does not start
  (DEC9).
- **UTIL17.** An app-id holds no blank, colon or control: `-a` with one does
  not start mwt, as no mwtrc line could name it. A blank, a control or DEL
  makes a bad line (RC2, DEC10, DEC28), a colon ends the name, a newline the
  line.
- **UTIL18.** The mouse pointer's size is the number `XCURSOR_SIZE` holds, as
  `strtol()` reads all of it, from 1 on, and 256 for a larger one; without
  it, or with anything else, 24.
- **UTIL19.** `-t` is among mwt's options as getopt reads them: also in a
  cluster, not as the argument of `-f`, `-a`, `-T` or `-g`, not after `-e`,
  `--` or the first word that is no option. Alone it is `mwt -t` (RC12);
  with anything beside it, also `-t` again or `--`, so said.

### 2.9 vt: the VT core

`vt.h`, `vt.c`, `test_vt.c`, `test_reflow.c`.

What `vt_resize()` does, and what printing, erasing and moving rows do to the
rows' joins and tails, is RESIZE.md's; its table 2.10 says which of its rules
an operation falls under and which operations drop a pending wrap. Here is
the rest: what a program on the pty sees, what the display and the other
modules are told, and the bytes of a key. COMPAT.md lists the same by
sequence, for the user. A parameter `Pn` that is a count is 1 when it is 0 or
left out; any other parameter left out is 0.

What the modules take from a cell:

- **VT1.** A cell's code point is 0 in a right half and nowhere else. A blank
  is U+0020 (DEC4).
- **VT2.** No cell holds a control, DEL or a C1 control. In a UTF-8 locale
  none holds a character without width either; then LINK2 never meets U+200B
  in a row. mwt runs only in a UTF-8 locale (UTIL16, DEC9).

Bytes and sequences:

- **VT3.** What `vt_write()` gets is UTF-8, and a character may be split
  over two calls. A byte that begins no character (0x80 to 0xC1, 0xF5 to
  0xFF), a sequence cut short, an overlong one, a surrogate and one past
  U+10FFFF are each U+FFFD; the byte that cut a sequence short is read anew.
- **VT4.** Outside a sequence a C0 control does what VT5 says, DEL and the C1
  controls (U+0080 to U+009F) do nothing, and every other character is
  printed (VT10). A C1 control is no control: U+009B is no CSI.
- **VT5.** BEL rings the bell (`vt_callbacks.bell`). BS moves the cursor one
  column left, not past the first. HT is VT15's. LF, VT and FF are an index
  (VT14) and never a carriage return. CR moves the cursor to the first
  column. SO puts G1 into use, SI G0 (VT11). Every other C0 control does
  nothing, NUL and ENQ too.
- **VT6.** ESC begins an escape sequence wherever it comes, and ends what was
  begun: an OSC string it ends is complete (ESC is the first byte of ST), any
  other sequence is dropped. CAN and SUB end any sequence or string without
  effect, and print nothing.
- **VT7.** An escape sequence is ESC, intermediates from 0x20 to 0x2F and a
  final from 0x30 to 0x7E. A control sequence is `ESC [`, one private marker
  (`<`, `=`, `>` or `?`) or none, parameters of digits, `;` and `:`,
  intermediates, and a final from 0x40 to 0x7E. A marker after a parameter,
  or a parameter byte after an intermediate, makes the sequence do nothing up
  to its final. A character that is not ASCII ends either without effect and
  is not printed. DEL in them is ignored. A C0 control but ESC, CAN and SUB
  does in them what VT5 says, and the sequence goes on.
- **VT8.** A parameter counts to 65535 and stays there. The first 24 are
  read; those after them are dropped and the sequence still acts. `:` marks
  sub-parameters, which only SGR takes: any other sequence with one does
  nothing, and so does SGR with a marker or an intermediate. A sequence this
  section does not name, or names with other markers, intermediates or
  parameters, does nothing.
- **VT9.** An OSC string is `ESC ]` up to BEL or ESC (VT6). It holds the
  characters from U+0020 on but DEL and the C1 controls; the others are left
  out. It keeps 1023 bytes of UTF-8: from the first character that does not
  fit on, none is kept. It does something only with a number of at most 999,
  however many zeros lead it, and nothing else before its first `;`. DCS,
  SOS, PM and APC (`ESC P`, `ESC X`, `ESC ^`, `ESC _`) are swallowed up to
  ESC, CAN or SUB, a BEL in them too, and do nothing.

Printing:

- **VT10.** A character is as wide as `wcwidth()` says in the locale; below
  U+0300, and where it says the character cannot be printed, one cell. One of
  width 0, or wider than the screen, is dropped (RESIZE.md W4). It is printed
  at the cursor (W1), and in insert mode the cells from there move right
  first (E3). Then the cursor stands behind it; past the last column it stays
  in the last, with a wrap pending where autowrap is on. With autowrap, a
  character printed while a wrap is pending, or one that does not fit in the
  rest of the row, is printed in the first column of the next row, as after
  CR and LF (J1, J2); without, W3.
- **VT11.** G0 and G1 are each ASCII or the DEC special graphics. `ESC ( 0`
  and `ESC ) 0` choose the graphics for G0 and G1, `ESC (` and `ESC )` with
  any other final ASCII, and with a second intermediate nothing. While the
  graphics are in use 0x5F is U+00A0 and 0x60 to 0x7E are `◆ ▒ ␉ ␌ ␍ ␊ ° ±
  ␤ ␋ ┘ ┐ ┌ └ ┼ ⎺ ⎻ ─ ⎼ ⎽ ├ ┤ ┴ ┬ │ ≤ ≥ π ≠ £ ·`, as on the VT100. A new
  terminal has ASCII in both and G0 in use.
- **VT12.** `REP` (`CSI Pn b`) prints the character printed last Pn times
  more, as W1 says. It is the one printed right before: a control, a
  sequence that ends, `REP` too, and a character that is not printed end
  that; a character of width 0 that is no format character (U+200B to
  U+200F, U+202A to U+202E, U+2060 to U+206F, U+FEFF) does not, nor a
  control within a sequence. A character the graphics stand for is repeated
  as the graphics. One that `wcwidth()` calls unprintable, which VT10 prints
  in one cell, is not repeated (DEC11).

The cursor:

- **VT13.** `CUU` and `CPL` move up Pn rows and stop at the top margin, or at
  the first row from above it; `CUD`, `VPR` and `CNL` move down and stop at
  the bottom margin, or at the last row from below it. `CNL` and `CPL` go to
  the first column too. `CUF` and `HPR` move right, `CUB` left, and stop at
  the edge; `CHA` and `HPA` go to column Pn. `CUP` and `HVP` go to row and
  column, `VPA` to a row, counted from 1 and from the top margin in origin
  mode, and stop at the screen's edges. In origin mode none of them leaves
  the region.
- **VT14.** `LF`, `VT`, `FF` and `IND` move the cursor down a row; in the
  bottom margin the region scrolls up a row instead (H1), and in the last row
  below the region nothing moves. `NEL` is `IND` and `CR`. `RI` moves up a
  row; in the top margin the region scrolls down a row, and in the first row
  above it nothing moves. The rows a scroll brings in are erased (E1).
- **VT15.** Tab stops are at every eighth column, the first at column 8
  counted from 0, in a new terminal and after `RIS`. `HTS` sets one at the
  cursor's column, `TBC 0` clears it, `TBC 3` clears them all; any other
  `TBC` does nothing. `HT` and `CHT` go to the next stop, Pn times, and stop
  at the last column; `CBT` goes back to the stop before, Pn times, and stops
  at the first.
- **VT16.** `DECSTBM` (`CSI Pt ; Pb r`) sets the scroll region from row Pt to
  row Pb, counted from 1, the whole screen for those left out; a Pb below the
  screen is its last row. One whose top is not above its bottom does nothing.
  One that is set takes the cursor home (VT13). A new terminal's region is the
  whole screen.

Editing:

- **VT17.** `ICH` puts Pn blanks in at the cursor, `DCH` removes Pn cells
  there, `ECH` erases Pn cells from it, each to the row's end at most. `EL 0`
  erases from the cursor to the row's end, `EL 1` from its start to the
  cursor, `EL 2` the row; `ED 0`, `ED 1` and `ED 2` do the same over the
  screen, `ED 3` empties the history (H4). Other values do nothing. What they
  erase is blanks in the cursor's background (RESIZE.md 2.2).
- **VT18.** `IL` puts Pn rows in at the cursor's row and `DL` removes Pn
  there, only with the cursor in the region: the rows from it to the bottom
  margin move, and no more than they are. `SU` and `SD` move the region's
  rows up and down by Pn, wherever the cursor is.

Attributes:

- **VT19.** `SGR` sets what the cursor prints with. 0 or none: everything as
  in a new terminal. 1 bold, 2 dim, 3 italic, 4 and 21 underline, 7 reverse,
  8 invisible, 9 crossed out; 22 ends bold and dim, 23 italic, 24 underline,
  27 reverse, 28 invisible, 29 crossed out. `4:0` ends underline, `4:` with
  another number begins it. 30 to 37 and 40 to 47 are the colours 0 to 7 of
  the foreground and the background, 90 to 97 and 100 to 107 the colours 8 to
  15, 39 and 49 the default ones. Any other value does nothing, blink (5, 6)
  too, and so do sub-parameters SGR does not read.
- **VT20.** 38 and 48 take a colour: `5;N` the palette's N, `2;R;G;B` the
  colour R G B, and with colons `5:N`, `2:R:G:B` and `2:S:R:G:B`, S a colour
  space that is passed over. 58 takes one too and drops it. After 38, 48 or
  58 come the kind and the values it takes, one for 5, three for 2 and none
  for another, and the SGR goes on after them; with colons they are its
  sub-parameters. The colour is taken only with all its values there and
  none past 255; otherwise the one before stays (DEC12). An empty value is
  0, as everywhere in CSI; a missing one leaves the colour. xterm reads both
  the other way with semicolons, `38;5` as colour 0 and `38;5;` as none;
  with colons as mwt.

Modes:

- **VT21.** `SM` and `RM` set and reset `IRM` (4), and nothing else. `DECSET`
  and `DECRST` (`CSI ? Pm h`, `CSI ? Pm l`) set and reset 1 (cursor keys), 6
  (origin; set or reset, the cursor goes home), 7 (autowrap), 25 (the cursor
  shown), 66 (the keypad, as `ESC =` and `ESC >`), 1000, 1002 and 1003 (the
  mouse; one of them set or reset resets the other two), 1004 (focus), 1006 (SGR
  mouse reports), 2004 (bracketed paste), and 47, 1047, 1048 and 1049
  (VT22, VT24). Each parameter in turn. A new terminal has autowrap set, the
  cursor shown, and the others reset.
- **VT22.** 47 shows the alternate screen and the main one again, as they
  were. 1047 does the same and erases the alternate screen on leaving it.
  1049 saves the cursor (VT24), shows the alternate screen and erases it;
  reset, it shows the main screen and brings its cursor back. Asking for the
  screen that is shown changes no screen; 1049 still saves or brings back the
  cursor. The cursor goes with the switch as it is. Either switch ends a view
  scrolled back (VT31).
- **VT23.** `DECRQM` (`CSI ? Pm $ p`, `CSI Pm $ p`) answers `CSI ? Pm ; Ps $ y`
  and `CSI Pm ; Ps $ y`. Ps is 1 for a mode of VT21 that is set and 2 for
  one that is reset; 47, 1047 and 1049 are set while the alternate screen is
  shown, 1048 is unknown. 4 for the modes mwt knows of and does not have:
  3, 4, 5, 9, 12, 18, 19, 38, 40, 41, 42, 45, 60, 67, 69, 95, 1001, 1005,
  1015 and 1045, and the ANSI modes 1 to 20 but 4, 6, 8, 9 and 12 (DEC13).
  3 for 1035, since the keypad never takes the keypad mode, and for the ANSI
  mode 12, SRM, since set means no local echo and mwt never echoes (DEC13).
  0 for any other.

Cursors and resets:

- **VT24.** `DECSC`, `SCOSC` and setting 1048 save the cursor: its place and a
  pending wrap, its colours and attributes, G0 and G1 and which is in use,
  and origin mode. Each screen has its own. `DECRC`, `SCORC` and resetting
  1048 bring back the one of the screen shown, into the screen; with none
  saved the cursor goes home, as in a new terminal.
- **VT25.** `RIS` (`ESC c`) makes the terminal as new, as RESIZE.md 2.10
  says: the main screen shown, both erased, the modes, the cursor, its
  shape, the saved cursors, the region, the tab stops and the character
  sets. The history stays.
- **VT26.** `DECSTR` (`CSI ! p`) does what RESIZE.md 2.10 says. The mouse
  modes, focus reports, bracketed paste and the screen shown stay.
- **VT27.** `DECSCUSR` (`CSI Ps SP q`): 0 to 2 a block, 3 and 4 an underline,
  5 and 6 a bar; above 6 the shape stays. A new terminal's is a block.

Replies, through `vt_callbacks.write`:

- **VT28.** `DA` (`CSI c`, `CSI 0 c`) answers `CSI ? 62 ; 22 c`, `DA2` (`CSI >
  c`, `CSI > 0 c`) `CSI > 1 ; 10 ; 0 c`, `XTVERSION` (`CSI > q`, `CSI > 0 q`)
  `DCS > | mwt(` the version of `-v` `) ST`. `DSR 5` answers `CSI 0 n`. `DSR
  6` answers `CSI Pr ; Pc R`, `CSI ? 6 n` `CSI ? Pr ; Pc R`: the cursor's row
  and column, counted from 1, the row from the top margin in origin mode.
  `CSI 18 t` answers `CSI 8 ; rows ; cols t`. The same with another
  parameter answers nothing.
- **VT29.** `DECRQCRA` (`CSI Pi ; Pg ; Pt ; Pl ; Pb ; Pr * y`) is answered
  only where `allow_checksum` is set, with `DCS Pi ! ~ XXXX ST`: four hex
  digits of the negated sum, modulo 65536, over the rectangle's cells, as
  xterm counts them. A cell counts its character (a Latin-1 one as its low 7
  bits, U+00FF as 0, the graphics as the byte they came in as, the right
  half of a wide one as a blank, any other as ESC) plus 0x08 for invisible, 0x10 underline, 0x20 reverse and
  0x80 bold. The rectangle is counted from 1, in origin mode from the top
  margin and in the region, and kept on the screen; Pg is passed over, and
  with fewer than three parameters the first ones are the rectangle's. One
  with no cells sums to 0.
- **VT30.** `OSC 4`, `OSC 10`, `OSC 11` and `OSC 12` ask for colours with `?`,
  and are answered with what `vt_callbacks.color` gives, as
  `OSC Ps ; rgb:RRRR/GGGG/BBBB` with each byte doubled, ended as the
  question was, with BEL or ST. `OSC 4` takes pairs of an index from 0 to 255
  and `?`; a pair with another is passed over. `OSC 10` to `OSC 12` take a
  list whose next entry is the next number, up to 12. A colour that is not
  `?` is not set. A string cut by VT9, or no callback, is not answered.
- **VT31.** `OSC 0` and `OSC 2` give the window title, what follows their
  first `;` as VT9 kept it, to `vt_callbacks.title`. Every other OSC does
  nothing.

The view and the display:

- **VT32.** `vt_scroll_view()` moves the view back into the history by a
  delta, or forward for a negative one: at most as far as the history has
  rows, and not past the screen. On the
  alternate screen it does nothing. While the view is back it stays on its
  text as rows go into the history, until that reaches the history's oldest
  row. Switching screens, `RIS`, `ED 3` and a resize bring it to the screen.
- **VT33.** What the display shows after it drew the picture vt.dirty and
  vt.shift_n told it of is the screen through the view: rows shift_top to
  shift_bot of the old picture moved up by shift_n, and then each row marked
  in vt.dirty drawn anew. `vt_mark_all()` marks every row. A change of the
  cursor's shape marks its row.
- **VT34.** `vt_new()` clamps its size to 1 to 4096 columns and 1 to 2048
  rows, and a negative history to none; out of memory it gives NULL and has
  nothing allocated. The terminal is as after `RIS`.

Keys (`vt_key()`):

- **VT35.** The modifier parameter m is 1, plus 1 for Shift, 2 for Alt and 4
  for Ctrl. Up, Down, Right, Left, Home, End and the keypad's Begin send
  `CSI A`, `B`, `C`, `D`, `H`, `F` and `E`, or `SS3` and the same letter with the cursor
  keys mode set; with a modifier `CSI 1 ; m` and the letter in either mode.
  F1 to F4 send `SS3 P` to `SS3 S`, with a modifier `CSI 1 ; m P` to `S`.
  Insert, Delete, PgUp, PgDn, Menu and F5 to F12 send `CSI n ~` with n 2, 3,
  5, 6, 29, 15, 17, 18, 19, 20, 21, 23 and 24, with a modifier `CSI n ; m ~`.
  The keypad mode changes none of them.
- **VT36.** Backspace sends DEL, with Ctrl BS. Enter sends CR, Tab HT, Tab
  with Shift and the BackTab key `CSI Z`, Escape ESC. Alt puts ESC before
  them, but before `CSI Z` of BackTab. Other modifiers change none of them.
- **VT37.** `vt_key()` writes nothing and gives 0 for a key it does not know,
  or where the bytes do not fit; 16 bytes always fit.
- **VT38.** `vt_changed()` says whether output changed the cells of one of
  the absolute lines asked for, of the screen shown, since
  `vt_changed_start()`, which starts both screens anew. Each line by itself:
  a line between two that changed has not. A character written, an erase
  (EL, ED, ECH; ED 3 the lines the history held, of the main screen), a
  character or a line inserted or deleted, a region scrolled in place, also
  one from the first row without a history to take its rows, and RIS, which
  erases both screens. A switch of screens (47, 1047, 1049), also there and
  back, changes every line. Not a scroll into the history: its lines keep
  their text and their count moves on, a line changed before keeps that in
  the history, and a changed line below the region goes with its text as a
  renumber says. Not a move of the cursor nor what only draws anew
  (DECSCUSR, a soft reset). A resize starts it anew.


### 2.10 look: what a cell looks like

`look.h`, `look.c`, `test_look.c`.

What `mwt.c` draws for a cell of the VT core: its colours, the font's style,
its lines and the cursor on it. How the pixels get there is `mwt.c`'s; the
contrast of colours is rc's (RC7 to RC9).

- **LOOK1.** The palette: colours 0 to 15 are those of `config.h` and the
  mwtrc, 16 to 231 the cube `16 + 36 r + 6 g + b` with the levels 0, 95, 135,
  175, 215 and 255, 232 to 255 the greys `8 + 10 i`.
- **LOOK2.** A cell's colour is the palette's, the default foreground or
  background, or the RGB colour SGR gave (VT19, VT20).
- **LOOK3.** Reverse swaps a cell's two colours. In the selection a cell takes
  the selection's two colours instead, reverse or not.
- **LOOK4.** The cursor on a cell is in the colour RC9 gives. With the
  keyboard and the shape a block, the cell is drawn in that colour and its
  text in the cell's background. With the keyboard and another shape it is
  an underline or a bar over the cell; without the keyboard a box around it,
  whatever the shape.
- **LOOK5.** Text is drawn in the colour RC8 makes readable on its
  background, but in the selection and for the block elements U+2580 to
  U+259F, whose two colours are both pixels; under a block cursor always.
- **LOOK6.** Dim text is its colour mixed into the background, 140 of 255,
  each channel rounded down; after LOOK5, and neither in the selection nor
  under a block cursor.
- **LOOK7.** The cursor is drawn where `DECTCEM` shows it and the view is at
  the screen.
- **LOOK8.** A glyph is drawn for a character above U+0020. Invisible draws
  neither the glyph nor the lines: only the background, and the cursor.
- **LOOK9.** Bold and italic choose the font's style; neither changes a
  colour. Underline and crossed out draw a line across the cell. The URL
  under the pointer is underlined.
- **LOOK10.** A line is as thick as a pixel of the scale. The underline lies
  a line below the baseline, and in the row at the smallest sizes; the
  crossed-out line two thirds of the way down to the baseline. A box cursor
  is a frame of one line, an underline cursor two lines at the bottom of the
  cell, a bar two lines at its left; each inside the cell.


## 3. What the tests check

- **CHECK1. Names.** Every rule of section 2 is named in a comment of its
  module's `.c` or `.h` and in its module's test; the VT core's in `vt.c` or
  `vt.h` and in `test_vt.c` or `test_reflow.c`. `test_reflow.c` checks `VT1`
  and `VT2` over every cell after each resize and in a run over the controls
  and the code points without width.
  `tests/fuzz_vt.c` checks them after each write too, but that counts only in
  `make fuzz`: the few kept findings `make check` plays have neither. `tests/a7.py` checks the
  names, for RESIZE.md and for this file.
- **CHECK2. A mutant a rule.** Every rule has a change in `tests/mutants.json`
  that breaks it and that a test fails for. A mutant's name begins with the
  rule it breaks, or with several joined by `/`. `make mutants` checks both.
- **CHECK3. No mutant without a rule.** A change that no rule names is a
  behaviour without a rule: 1.1.
- **CHECK4. Reached.** A test puts the module in states mwt can be in. Where
  it cannot, the rule says what the case is for (SHELL6).
- **CHECK5. Whoever runs them.** The tests and the mutants give the same
  answer for root and for any other user.
- **CHECK6. Each case.** Where a rule lists cases, a test holds each one, and
  each that code of its own handles has a mutant that breaks it alone. One
  mutant for the rule is caught by its first case and says nothing of the
  others (DEC28).


## 4. Decisions

DEC1 to DEC10 decided on 2026-12-01, DEC11 to DEC13 on 2026-12-02, DEC14 to DEC26 on
2026-12-03, DEC27 to DEC30 on 2026-12-04.

| | Question | Decided |
|---|---|---|
| DEC1 | Which blanks of a selection are copied? | SEL8, by the row, which is what Alacritty does in all fifteen cases of MEAS1 and in 150 random ones. Before, mwt dropped the blanks at the end of what the range had of its last row, whatever followed them: in A, E, M and N it was alone among the five. Not the blanks by the line ("none after which the line has only blanks"): that is no terminal's, and J, where a row that goes on ends in blanks, is copied with them by all four. Blanks a program wrote at a line's end are dropped, as Alacritty; xterm, foot and kitty keep them, which `ATTR_TEXT` would allow. |
| DEC2 | Does the cursor follow the built-in foreground? | No, RC6. `config.h` has `color_cursor` beside `color_fg`; a cursor that followed `color_fg` would leave it without effect. `rc.h` and README say a `foreground` line. |
| DEC3 | Is a press reported without a mouse mode? | No, INPUT22. `mwt.c` asks only with one; the rule is now the function's, for a press as for a release. |
| DEC4 | What is a cell of code point 0 that is no right half? | Nothing the VT core makes, VT1, checked by `test_reflow` over every cell, and by `fuzz_vt.c` in `make fuzz`. The three places in `sel.c` that read it as a blank went, with the test that wrote such a cell by hand. In 423 261 cells of random output and resizes, code point 0 was in 797, all right halves. |
| DEC5 | Does a call that a signal interrupted go on? | Yes, SHELL6, at all eight places. mwt installs no signal handler, so none is reached; the first handler makes them live. |
| DEC6 | Does `input_key()` send NUL for Ctrl+Space where xkbcommon gives no byte? | No, the branch went. `xkb_state_key_get_utf8()` gives the byte itself since xkbcommon 0.4.1, the release that brought the function, and the Compose calls mwt makes need 0.5.0. |
| DEC7 | What does `out_reply()`'s `max` count? | Bytes, SHELL5, as `shell.h` now says. |
| DEC8 | What becomes of a key's text that does not fit? | Nothing is sent, INPUT14, where `input_key()` has the text, whichever gave it. Before, the first 63 bytes of 64 or more were sent, which could end inside a character. 63 bytes stay enough: a Compose line of the user's own that is longer sends nothing. |
| DEC9 | Is VT2 the VT core's rule? | Yes, with its condition, checked with VT1. In the C locale `wcwidth()` knows no width and 258 440 of 1 022 137 cells held a character without one; so mwt does not start where neither the environment's locale nor `C.UTF-8` is UTF-8 (UTIL16). `url_char()` keeps its ranges. |
| DEC10 | Does a blank in an app-id make a mwtrc line bad, though `-a` took one? | Yes, RC2, and `-a` takes none (UTIL17). Wayland app-ids are reverse-DNS names without blanks; before, `-a "my app"` and `Mwt*my app*foreground` matched, while the same line was skipped silently for every other window. |
| DEC11 | Does `REP` repeat a character that `wcwidth()` calls unprintable? | No, VT12, as xterm: its `CASE_REP` repeats only a character of a width above 0, and an unassigned one such as U+0378 has none. VT10 prints it in one cell. xterm 390 did repeat U+FFFF in a measurement, because its UTF-8 decoder makes U+FFFE, U+FFFF and surrogates U+FFFD, which has a width; mwt keeps U+FFFF. Alacritty repeats it, kitty and foot do not print it. |
| DEC12 | What does `SGR` take for a colour value past 255 (`38;5;300`, `38;2;300;0;0`)? | No colour, VT20, the rest of the `SGR` still acts, as xterm's `parse_extended_colors` (390 and 413). Before, the value was taken modulo 256, an `& 0xff` rather than a decision: 256 was black, 300 the palette's 44, as kitty; foot takes 255. With it a 38 or 48 of another kind than 5 or 2 no longer ends the `SGR`: xterm reads the kind, no values, and goes on. |
| DEC13 | Why do the ANSI modes 6, 8 and 9 answer 0 to `DECRQM`, where the others of 1 to 20 that mwt lacks answer 4? | They are no ANSI modes: table 5-7 of the VT510 manual, the ANSI modes for `DECRQM`, `DECRPM`, `SM` and `RM` (vt100.net/docs/vt510-rm/DECRQM.html), has 17, 1 to 5, 7 and 10 to 20; 6 and 8 are DEC modes only (DECOM, DECARM, table 5-8). So 0, unknown (VT23). The twelve it marks permanently reset, 1, 5, 7, 10, 11 and 13 to 19, answer 4, as in xterm's `do_ansi_rqm` (390 and 413), which follows the table. 2, 3 and 20, which mwt does not have, answer 4 too; xterm has them and reports their state. 12, SRM, answers 3, permanently set: set is local echo off and the default (vt100.net/docs/vt510-rm/SRM.html), and mwt never echoes; 4 would say it always does, the polarity the name "local echo" invites to get wrong (VTE had a bug "SRM comments inverted"). Before, it answered 0; xterm 390 has the mode, starts with it set and answers 1, Alacritty answers 0. kitty and Alacritty answer 0 for 6, 8 and 9 too, foot does not answer. |
| DEC14 | Does `mwt -t` take other options, such as `-a`? | No, RC12 and UTIL19: with any other option or a command beside it, the usage and 125, also with `-v` or `-h` before it, which do not act then. It checks every line, also those for another app-id (RC11), so `-a` would change nothing. |
| DEC15 | What does `mwt -t` do where RC10 gives no path? | Exit 0 with `no mwtrc: XDG_CONFIG_HOME and HOME are not set` or `no mwtrc: its path is too long`, RC12: as at startup, which then takes `config.h`'s colours, there is no mwtrc and so no bad one. |
| DEC16 | Does a read of the mwtrc that fails at startup show? | Yes, RC13, in a toast as one that cannot be opened; the lines read before it stand. Before, a file whose read failed, as one on a disk with errors, gave no toast and no line on stderr, and a cut line was taken. |
| DEC17 | What of a mwtrc that is a FIFO or a device? | It is read only as a regular file, RC13; another is named as not one, at startup in a toast, under `-t` with 125. Before, a FIFO without a writer held mwt before its window. |
| DEC18 | Does `mwt -t` fail where stdout cannot be written? | Yes, 125, RC12: its exit code stands for what it said, and `PATH: ok` that never arrived is no answer. |
| DEC19 | What is a line with a NUL byte? | A bad line, RC5. Before, the line ended at the NUL: `Mwt*foreground: #fff` followed by a NUL and anything was good, a line starting with a NUL empty. |
| DEC20 | Does the locale change how the mwtrc is read? | No, RC2 and RC5. Before, `strtod()` and `strcasecmp()` read it in the locale mwt sets (UTIL16): under `de_DE.UTF-8` a `minimumContrast` of `4.5` was bad and `4,5` good, under `tr_TR.UTF-8` `MWT*MINIMUMCONTRAST` an unknown resource and `-a INDIGO` no match for `Mwt*indigo*`. `mwt -t`, which runs before the locale is set, would have said otherwise. |
| DEC21 | What is a number for `minimumContrast`? | Digits with at most one point, RC5: `4.5`, `21`, `.5`. Not a sign, an exponent or hex, which `strtod()` took (`+4.5`, `0x1p2`, `4.5e0`); none is needed for a ratio from 0 to 21, and README shows `4.5`. |
| DEC22 | Which lines does a NUL byte make bad? | Every one, RC5, also a comment and a line for another app-id, at startup as under `-t`: such a file is damaged, which a toast should say. |
| DEC23 | Which toast shows at startup when there are bad lines and a read fails? | One that names both, RC13: before the first frame mwt keeps one toast, and the bad lines would else be on stderr only. |
| DEC24 | Does a selection stay on text the program overwrites? | No, SEL18: it ends. Before, it stayed on the new text, a middle click pasted the old one, taken when it was let go, and Ctrl+Shift+C the new one, which nobody selected. xterm 390 and kitty 0.32.2 end it on a character or an erase in a selected line, Alacritty 0.13.2 on an erase only (their sources, read). The same in xterm 413, kitty 0.51.1 and Alacritty 0.17.0 (their sources, read on 2026-12-04); kitty ends it on ED since 0.35.0 only where the erase meets it, Alacritty not on ECH, ICH or DCH. |
| DEC25 | What counts as overwriting? | Output into a selected line, VT38, whatever it writes and in whichever column: as xterm and kitty, by the line. Comparing the cells would cost a look at every character and not save top, whose numbers change anyway; curses programs write only cells that change. A scroll into the history moves the selection along (SEL16). |
| DEC26 | What of the primary selection and of a drag? | The primary selection keeps what was selected, as xterm's default (keepSelection) and kitty: in top, select and middle click still works. A drag goes on: the text is taken when it is let go, and then the selection is ended by what comes after. Ctrl+Shift+C after an overwrite copies nothing (CAVEATS.md). |
| DEC27 | How many digits after the point does `minimumContrast` take? | Two, RC5: `4.5`, `0.25`, not `4.555`. A third changes nothing one can see in a ratio from 0 to 21. Before, any count was read, and from the 325th on wrongly: `1.` with 325 zeros was 10, and a second point after 324 digits was taken. |
| DEC28 | Which bytes inside the name make a mwtrc line bad? | Each that `-a` refuses in an app-id, RC2 and UTIL17: a blank, a control and DEL; a colon ends the name. Before, only a space and a tab did: a line with VT, FF, CR or another control in its app-id could never apply, as no window has such an app-id, and `mwt -t` said ok. |
| DEC29 | Does output above and below a selection, in one read, end it? | No, SEL18 and VT38: only output into one of its lines does, each line by itself. Before, VT38 gave the lines changed as one range, which took in the lines between: a program that wrote above the selection and then its status line below ended it. xterm, kitty and Alacritty keep it, as mwt did when the two came in two reads. |
| DEC30 | Does a switch of screens there and back, in one read, end a selection? | Yes, VT38: every line shows another screen's for a moment, and the screen entered with 1049 or 1047 is erased. Before, mwt compared only the screen shown before and after a read, and VT38 counted no switch: the selection stayed on empty lines. xterm, kitty and Alacritty end it there, by the review of 2026-12-04; Alacritty's `swap_alt` does at every switch (read). |


## 5. Results

- **MEAS1.** What a drag copies, 20 columns, the primary selection. xterm
  390, foot 1.16.2, kitty 0.32.2, Alacritty 0.13.2, each measured; mwt by
  `sel_text()` at `d9ff9e6`. `␠` is a blank, `␠17` seventeen of them, `/` a
  newline. B20 is 20 blanks the program wrote.

  | | written, and selected | mwt | xterm | foot | kitty | Alacritty |
  |---|---|---|---|---|---|---|
  | A | `abc x`: to the blank before `x` | `abc` | `abc␠` | `abc␠` | `abc␠` | `abc␠` |
  | B | `abc`: to ten cells past it | `abc` | `abc/` | `abc` | `abc` | `abc` |
  | C | `abc␠␠␠`, newline: past the blanks | `abc` | `abc␠␠␠/` | `abc␠␠␠` | `abc␠␠␠` | `abc` |
  | D | 17 `a`, `bc␠`, `xyz`: the first row | to the blank | the same | the same | the same | the same |
  | E | `abc`, B20, `x`: to the second cell of the second row | `abc␠17` | `abc␠19` | `abc␠19` | `abc␠19` | `abc␠19` |
  | F | D's line: from column 15 to `y` | `aabc␠xy` | the same | the same | the same | the same |
  | G | E's line: all | `abc␠20x` | `abc␠20x/` | `abc␠20x` | `abc␠20x` | `abc␠20x` |
  | H | `abc␠␠␠`, newline, `de`: all | `abc/de` | `abc␠␠␠/de` | `abc␠␠␠/de` | `abc␠␠␠/de` | `abc/de` |
  | I | `abc`, B20, newline, `de`: all | `abc␠17/de` | `abc␠20/de` | `abc␠20/de` | `abc␠20/de` | `abc␠17/de` |
  | J | `abc`, B20: the first row | `abc␠17` | `abc␠17` | `abc␠17` | `abc␠17` | `abc␠17` |
  | K | `abc`, B20: both rows | `abc␠17` | `abc␠20/` | `abc␠20` | `abc␠20` | `abc␠17` |
  | L | E's line: the first row | `abc␠17` | `abc␠17` | `abc␠17` | `abc␠17` | `abc␠17` |
  | M | E's line: to column 10 | `abc` | `abc␠8` | `abc␠8` | `abc␠8` | `abc␠8` |
  | N | `abc`, B20: to column 10 | `abc` | `abc␠8` | `abc␠8` | `abc␠8` | `abc␠8` |
  | O | `abc␠␠␠`: to the second blank | `abc` | `abc␠␠` | `abc␠␠` | `abc␠␠` | `abc` |

  mwt is not as Alacritty in A, E, M and N, and there it is not as any of
  the four. With SEL8 it is as Alacritty in all fifteen. With the blanks
  taken by the line instead it is not as Alacritty in I, J, K and N, and in
  J and N not as any of the four.

  150 random texts and ranges, Alacritty against `sel_text()`: in 55
  Alacritty selects nothing and mwt copies nothing but blanks and newlines.
  Of the other 95 mwt today copies other blanks in 19, with SEL8 in none. In
  6, with or without SEL8, mwt ends in a newline Alacritty does not have:
  the range ends in an empty row. That is SEL6's, not SEL8's.
