# Rules

What the headless modules promise: `box.c`, `input.c`, `paste.c`,
`sel.c`, `shell.c`, `util.c`, the VT core, `vt.c`, what a cell looks
like, `look.c`, and the window's pictures, `draw.c`; and of `mwt.c` what its black-box tests hold (2.11). What `vt_resize()` does, and what writing, erasing and
moving rows do to their joins, is in RESIZE.md. A rule has a name
(`SEL8`, `INPUT22`) that a comment at the code, a test and a mutant name.


## 1. Model

### 1.1 What has a rule

What a user, the program on the pty or another module can tell: what a
function of a header answers, what goes to the pty, what is copied, what is
drawn, what is read from a file. How it is done inside has none.

- Code does what a rule says. A test holds what a rule says, and nothing
  else.
- Where no rule says what is right, the rule is written first, as a question
  in section 4, and the test waits for the answer. The answer is the rule's
  text, with its reason, and the question goes. A test that would hold what
  the code happens to do is the sign that a rule is missing.
- Code for a case mwt does not reach has a rule that says what the case is,
  or it goes. A test that needs a state mwt cannot be in (a cell written by
  hand, a descriptor that blocks) is the same sign.

### 1.2 Names

- A rule's name is its module's file name in capitals and a number: `SEL8` is
  in `sel.c` or `sel.h` and in `test_sel.c`; `MWT1` in `mwt.c` and in a
  black-box test of `tests/`. No name here can be read as one of
  RESIZE.md, whose names are one capital and a number.
- A number is given once. A rule that goes leaves its number unused: a gap
  in the numbers is a rule that went. A new rule gets the next number of its
  module, wherever it stands in the text.
- A rule is a list item of section 2 that begins with its name in bold and a
  full stop.
- A rule's words may be made clearer under its name. When what holds changes,
  the rule keeps its name and says what holds now; what held before is not
  kept.
- A word a rule makes clearer is followed to every place that does what it
  says, in the code and in the tests, not only to the one that led to it:
  a blank defined as every ASCII blank is checked so wherever blanks are
  looked for, not only where the rule was written.
- The VT core's rules are `VT1` and on (2.9). A terminal's name is none:
  `VT52`, and `VT` with three digits as `VT100`, are terminals, and those
  numbers are not given. Measurements are `MEAS1` and
  on (section 5), what the tests check `CHECK1` and on (section 3). A
  question of section 4 has no name: nothing points to one.

### 1.3 Terms

- **Row**: a row of the history or the screen, known by its absolute number
  (`vt_abs_line()`), which stays with its text while the screen scrolls. The
  headers call it a line.
- **What holds a row**: the selection's ends and its range (SEL16, SEL19), the press before a
  double click (SEL11) and the view scrolled back (VT32, which only a scroll into the
  history moves). Each says what a renumber and a scroll in place do to it;
  a new way that rows move is followed to each of them (1.2).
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
  a font that has none, a tenth of the cell's width. It is a pixel at least.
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
  of the JIS keyboard. Which of the two is by Shift alone: Caps Lock moves
  none of them, as on QWERTY. Not at a level reached with AltGr, nor where a
  layout of the keymap has ASCII there.
- **INPUT7.** Ctrl+Shift with A, C or V selects all, copies, pastes the
  clipboard. The key is found by its base letter through INPUT5, and a key that gives a
  special key is none of them.
- **INPUT8.** With Shift and neither Ctrl nor Alt: Insert pastes the primary
  selection; PgUp and PgDn move the view by a page; Home and End move it to the
  top and the bottom. In the alternate screen PgUp, PgDn, Home and End go to
  the program, and Home and End also where the mouse is the program's.
- **INPUT9.** A Shift that turns a keypad key back into its cursor key under
  NumLock does not paste or move the view. That holds for the keypad's keys
  only.
- **INPUT37.** With Ctrl and Shift and without Alt, PgUp, PgDn and Home are
  the zoom's: the font a step larger, a step smaller, and the one mwt started
  with. Also in the alternate screen and where the mouse is the program's;
  the keypad's keys as INPUT8 has them, and not through the Shift of INPUT9.
  With Alt as well they go to the program. They are st's keys, and no
  character's, so no layout moves them.
- **INPUT10.** With Ctrl, a key that stands for a Latin letter or one of
  ``@ [ \ ] ^ _ ` { | } ~`` (INPUT5) sends its control character; `/` sends
  0x1F, Space and `2` send NUL, as xkbcommon gives them. Alt still applies.
- **INPUT11.** Ctrl+`?` sends DEL. `?` without Ctrl is `?`.
- **INPUT12.** With neither Ctrl nor Alt a key goes through compose: while a
  sequence is open nothing is sent, a sequence that is cancelled sends nothing,
  one that is complete sends its text.
- **INPUT13.** A key that does not go through compose ends what a dead key
  began. One that does leaves it.
- **INPUT38.** The compose table is the one of the locale the environment
  names for LC_CTYPE: LC_ALL, else LC_CTYPE, else LANG, the first that is set
  and not empty, else C. Not the locale mwt sets (UTIL16): the tables come
  with libX11 and are there where the glibc locale is not installed, and in
  C.UTF-8, which mwt then sets, a user would get that one's table.
- **INPUT14.** Alt sends ESC before the key's bytes. What does not fit in the
  answer is not sent in part: a text of 64 bytes or more, composed or the
  key's own, is not sent, and the answer says so (`DO_TOO_LONG`), for the
  line mwt writes on stderr: a part could end inside a character.
- **INPUT15.** Every press has one answer, and nothing of the press before is
  left in it.
- **INPUT34.** With modifyOtherKeys at level 1 (VT43), a key with Ctrl whose
  character Ctrl leaves as it is goes out as `CSI 27 ; m ; c ~`: `c` the code
  point of the character, with Shift and Caps Lock, `m` 1 plus 1 for Shift, 2
  for Alt, 4 for Ctrl, as for the special keys. The character is the one
  xkbcommon gives with Ctrl where it takes it from a Latin layout beside the
  active one, as for Ctrl+`?` (INPUT11): on ru,us Ctrl on the key of `;` is
  Ctrl+`;`. So does Ctrl+`?`, which is DEL without it
  (INPUT11). Enter and Tab with Ctrl or Shift go out so with `c` 13 and 9;
  Shift+Tab stays `CSI Z`, with Ctrl too, also where the keymap has Tab with
  Shift. The rest as without it. As xterm,
  but for Alt, which xterm with `metaSendsEscape` leaves out of `m`: Emacs
  reads Ctrl+Alt+`;` as `CSI 27 ; 7 ; 59 ~`.
- **INPUT35.** At level 2 every key with Shift, Alt or Ctrl that gives a
  character goes out so, the controls of INPUT10 too, `c` the character Ctrl
  makes the control of (INPUT5), in the case the key has with Shift and Caps
  Lock: upper case where the key's character is, or where it has no case and
  Shift is held, so Ctrl+Shift on the key of q on `ara` is `Q` and Ctrl+Shift+İ
  on `tr` is `I`. Whether a character has a case is what xkbcommon's table
  says, and follows its version, the full table from 1.8.0 on: before it
  Caps Lock with Ctrl on the key of İ on `tr` is `i`, Ctrl+Shift on `ge` `W`,
  Ctrl+q on `us(chr)` `q`; where xkbcommon takes that character from a layout beside the active
  one (INPUT11), that one: on ru,us Ctrl on the key of `х` is Ctrl+`[`. With
  Shift alone only a character from `@` to `~` and Space goes out so, as xterm;
  `!`, `:`, `Ж` or `Ä` go out as they are. So do Enter, Tab, Backspace and
  Escape with any of them, `c` 13, 9, 127 and 27, what each sends alone:
  xterm's 8 for Backspace is its `^H`. Shift+Tab with Shift alone stays `CSI
  Z`, Backspace with Ctrl alone sends what it sends without, as xterm: vim
  inserts `^_` for its form. A text compose made goes out as it is.
- **INPUT36.** The shortcuts (INPUT7), Shift's keys (INPUT8) and the zoom's
  (INPUT37) stay mwt's at every level, and the special keys of INPUT3 but Enter, Tab, Backspace and
  Escape keep their forms; so do the keypad's keysyms (`KP_`), Enter among
  them, on whichever key, as xterm's.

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
  held.
- **INPUT23.** A move goes to the program while it holds a button; while no
  button is held, when the mouse is its.
- **INPUT24.** A move changes the report when the cell does. In the X10 form
  all cells from 223 on are one, by column and by row.
- **INPUT25.** A move to another cell is reported in mode 1003 always, in
  mode 1002 while a button is held, in mode 1000 never. Its code is 32 more
  than that of the first button held of left, middle, right, the side
  buttons; 35 with none.
- **INPUT26.** The cell at the pointer is the one its pixel lies in, by the
  padding and the cell's size, and clamped to the grid.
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
- **INPUT33.** A selection dragged with the pointer above the text scrolls
  the view a row back into the history, below it a row forward: in the
  padding, in what the cells leave of the window below the last row, past
  the window, and in the window's outermost row of pixels there, padding or
  not. Over the text it does not scroll. In a window too low
  for both, above wins.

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

### 2.6 sel: the selection

`sel.h`, `sel.c`, `test_sel.c`.

- **SEL1.** The range is from the anchor to the end, both included, begun at
  whichever comes first.
- **SEL2.** A line selection runs from column 0 of the first row of its first
  line to the end of the last row of its last, whatever their length: a line
  that wraps is taken whole from any of its rows, as foot does. On the
  alternate screen no line goes on from the history, which is the main
  screen's.
- **SEL3.** A word selection grows at both ends over the cells of the same
  kind, blanks or word characters, within the line: also into the rows it wraps
  into or out of, as foot does, so a double click takes a URL over two rows
  whole. The cells behind a join are not the line's (RESIZE.md I2); begun there
  it grows only over the cells behind the join. So each cell of a word gives the
  same word. A character that is neither stays alone.
- **SEL4.** A word character is any above U+007F, and any ASCII above the
  blank but ``" ' ` ( ) [ ] { } < > | ; ,``. A right half is of its left half's
  kind.
- **SEL5.** A wide character is selected whole: with either half in the
  range it is drawn selected, and it is copied once.
- **SEL6.** The text copied is the range row by row, a newline between two
  lines and none at the end. A row that is no longer in the history is not
  copied. Nothing without an active selection, nor out of memory.
- **SEL7.** A row that goes on is copied up to its join and the next row
  follows without a newline. Where the range ends before the join, it ends
  there.
- **SEL8.** A row that goes on is copied with its blanks, as far as the range
  has it. Of a row that ends its line, the blanks after its last character are
  not copied; a blank with a character after it in the row is, also when the
  range ends on it. As Alacritty in all of MEAS1; xterm, foot and kitty keep
  the blanks a program wrote at a line's end.
- **SEL9.** The rows shown of rows `a` to `b`, in either order, are marked
  to be drawn anew, by where the view is, and no other.
- **SEL10.** Marking a selection marks the rows of its range, those a word or
  a line grew over (SEL2, SEL3) among them. Nothing for one that is not active.
- **SEL11.** A press on the cell of the press before, less than `double_ms`
  after it, counts on: one, two, three, then one again. Any other press counts
  one. The clock is unsigned milliseconds and may wrap between two presses.
  The cell of the press before is where its text is: it goes with a renumber
  (SEL16) and with rows that scroll in place (SEL19); where its row scrolled
  out, the next press counts one.
- **SEL12.** A press begins a drag with anchor and end at its cell, by
  characters, words or lines for a count of one, two or three. A double or
  triple click selects at once, a single click nothing.
- **SEL13.** Shift and the left button move the end to the cell and leave
  the anchor. It is a drag.
- **SEL14.** A drag to another cell moves the end there, selects, and says
  that it changed. A drag to where the end is changes nothing once something
  is selected.
- **SEL15.** A drag marks the rows from the old begin of the range to the new
  and from its old end to the new; the first drag of a press, the rows of the
  range.
- **SEL16.** When the rows from `from` on count `n` more, each end at or
  behind `from` moves by `n`, those of the range too, and no other.
- **SEL17.** Select all is a line selection (SEL2) from the first row there is to
  the last row with a character that is not a blank, and no drag. On the
  alternate screen the first row is the screen's. Without such a row nothing
  is selected.
- **SEL18.** A selection that is done ends where output changed one of its
  lines (VT38), from its first to its last, also beside the columns selected
  and in a row only a word or a line grew over (SEL2, SEL3):
  by the line, as xterm and kitty end it on a character or an erase in a
  selected line (kitty on `ED` only where the erase meets it), where Alacritty
  ends it on `EL` and `ED` alone; and each line by itself, so output above and
  below it does not end it, which xterm, kitty and Alacritty keep too. One
  being dragged does not end by that: its text is taken when it is let go, and
  what comes after ends it then. A line of it that output changed and that
  then scrolled out in place in the same write ends it too
  (`vt_went_changed()`), as where the change came in a read of its own. One
  that is done ends as well when all its lines have fallen out of the
  history, as when all of it scrolled out in place (SEL19); with some still
  there it keeps those (SEL6). A switch of screens ends any, also one being
  dragged, whose anchor is the other screen's, and also there and back in one
  write (`vt_switched()`): every line shows another screen's for a moment, and
  the screen entered with 1049 or 1047 is erased. xterm, kitty and Alacritty
  end it at a switch. The primary selection keeps the text it took, as xterm's
  default and kitty: a middle click still pastes it, and Ctrl+Shift+C copies
  nothing, as nothing is selected (CAVEATS.md).
- **SEL19.** A selection goes where its text goes, as in xterm, kitty and
  Alacritty: in less, a line further does not end it. Rows `lo` to `hi`
  scrolled in place by `n` (VT39), by a scroll or by `IL` and `DL`, where
  Alacritty takes it along, kitty does not and xterm only in part: one that is
  done and lies in the rows that stayed moves with them. Rows of it that went
  are no longer part of it, as where rows fall out of the history (SEL6): it
  begins in column 0 of the first that stayed, or ends with the last; the
  primary selection keeps all it took. A row that a word or a line grew over is
  a row of it as those of its ends: where the row clicked went and others of the
  word stayed, those are selected still. Outside `lo` to `hi` it is not touched.
  It ends when it lies across `lo` or `hi`, where other rows come in between
  its own, or when all of it went; and when a renumber from one of its rows
  but its first puts new rows into it, which `sel_renumber()` says (SEL16). Of
  one being dragged each end in the rows that stayed moves, and one in rows
  that went goes to the nearest row that stayed: column 0 of the first, or the
  end of the last. So it lands the same however the output falls into reads.
  It does not end: it is what lies between its anchor and its end when it is
  let go, and rows that come in between them are part of it, as they are
  drawn.
- **SEL20.** A resize ends any selection, also one being dragged: another
  width lays the lines of the history out anew and cuts or pads the rows of
  both screens, and another height moves rows between the screen and the
  history (RESIZE.md). The primary selection keeps the text it
  took. The press before goes with it: the next press counts one, also on the
  same cell.
- **SEL21.** When rows `lo` to `hi` scrolled in place (SEL19), the rows a
  selection is drawn on are marked as SEL10 says, before the move for where
  it was and after it for where it is, and no other: the VT core tells the
  move once the rows have turned, and their marks with them (VT39). Of one
  that ends with the move, the rows its lines that stayed went to are marked
  too: their pixels go there with the block, drawn as selected. One none of
  whose lines stayed has no such rows. The press before moves with its text
  (SEL11) in the same step.
- **SEL22.** The range is made from the anchor and the end where one of them is
  set: by a press, by Shift, by a drag, by select all. Of one that is done it
  stays: output that changes it ends it (SEL18). Of one being dragged it is made
  anew after each read, over the text as it is then, and marked as SEL15 says:
  where output ends a line in a row above, the rows it went on in are no longer
  selected, though nothing was written there.

- **SEL23.** A letter that came as a base and marks (VT47) is copied as them,
  base first, and any other as it is. Linux tells the two spellings of a file's
  name apart: where a name came all apart, as a Mac writes it, or all whole,
  the one copied is the file's. One that mixes them, as ü whole and then
  U+0301, is copied whole (ǘ), and a second mark in an order Unicode does not
  decompose to is dropped (VT47).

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
  an error nor the end. mwt installs no signal handler, so none is reached;
  the first handler makes them live.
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
- **SHELL14.** The pty has the size given, in characters and in pixels, and
  `IUTF8`; its master does not block and is close-on-exec.
- **SHELL15.** What does not start ends the child with 127 when it is not
  there, else 126, and says why on the pty and on stderr. A child that cannot
  take the pty does not end with 0.
- **SHELL16.** Without a pty or a fork the answer is no, with the errno of
  what failed, nothing left open and no pty named.
- **SHELL17.** The child is gone when it is reaped here or was already. Then
  its pid is 0, so that no signal goes to a pid that may be another's, and its
  status is kept. One that only stopped is not gone: a child that made mwt
  its tracer stops at each signal it gets, and the kernel tells mwt of that
  stop even without WUNTRACED. mwt is no debugger and does not let it go on;
  it stands until mwt ends.
- **SHELL18.** Waiting reaps the child if it ends within the time given.
- **SHELL19.** Hanging up closes the pty, sends SIGHUP and waits. It says
  whether the child was still running. There is no SIGKILL.
- **SHELL20.** mwt's exit code is the child's; 128 and the signal for one a
  signal ended; 0 when the hangup ended it or its status is not known.

### 2.8 util: small pieces

`util.h`, `util.c`, `test_util.c`.

- **UTIL1.** `-g` takes `COLSxROWS`, each from 1 to its maximum, and nothing
  after it. As `strtol` reads a number: a sign and blanks before it are taken.
- **UTIL3.** The window's size for a grid is its cells and the padding on
  each side.
- **UTIL4.** A grid is made to fit the bounds a compositor sends, with the
  padding on each side: never larger than it was, one cell at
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
- **UTIL11.** `XDG_ACTIVATION_TOKEN` and `DESKTOP_STARTUP_ID` leave the
  environment before the shell starts: a token mwt was started with is for
  its window, which does not use it, and the shell would hand it on, stale,
  to what it starts.
- **UTIL16.** Of the environment's locale mwt takes LC_CTYPE alone, `C.UTF-8`
  where that is not UTF-8; every other category stays C. So a decimal comma
  (de_DE, fr_FR) is not fontconfig's: it reads the size in a font's pattern
  with `strtod()`, and `size=14.5` would end at the point. Where LC_CTYPE is
  not UTF-8 still, mwt does not start:
  in the C locale `wcwidth()` knows no width beyond ASCII, and 258 440 of
  1 022 137 cells measured held a character without one (VT2).
- **UTIL17.** An app-id holds no blank, colon or control: `-a` with one does
  not start mwt, as a Wayland app-id is a reverse-DNS name without them.
- **UTIL18.** The mouse pointer's size is the number `XCURSOR_SIZE` holds, as
  `strtol()` reads all of it, from 1 on, and 256 for a larger one; without
  it, or with anything else, 24.
- **UTIL19.** Of the window's two buffers a frame is drawn into the one shown
  last where the compositor has let go of it, else into a free one, the first
  before any was shown. With both held and a configure answered but not yet
  committed, it goes into the one not shown where that is not of the new size:
  it is made anew at it, and the compositor keeps the memory it holds. Waiting
  for its release would stall each resize: sway holds the buffer shown until
  that commit, or its 200 ms timeout. Else into none, until a release.
- **UTIL20.** After output the timer of synchronized output (MWT2) is armed
  anew where 2026 is set and `sync_n` (VT45) has counted on since it was
  armed last, kept where it has not, and off where 2026 is reset. So it runs
  from the first `DECSET` of 2026 and starts anew after a reset, also both
  within one read.
- **UTIL21.** What came at once after the reset that ended a picture (VT46)
  holds a newer whole one where it sets 2026 and resets it after that, each
  written as `\e[?2026h` and `\e[?2026l`; a reset before such a set ends
  nothing, as a program may send one before each set, and neither does one
  after a RIS between, as RIS resets 2026 itself: `\ec`, also with C0
  controls but CAN and SUB, or DEL, between ESC and `c`, which the VT core
  takes so (VT7); another ESC there begins anew, so that a run of them costs
  no more than its length. A set or reset among other parameters or split over two
  reads is not seen: the picture is drawn then, one more than needed, never
  one less.

### 2.9 vt: the VT core

`vt.h`, `vt.c`, `test_vt.c`, `test_resize.c`.

What `vt_resize()` does, and what printing, erasing and moving rows do to the
rows' joins, is RESIZE.md's; its table 2.9 says which of its rules
an operation falls under and which operations drop a pending wrap. Here is
the rest: what a program on the pty sees, what the display and the other
modules are told, and the bytes of a key. COMPAT.md lists the same by
sequence, for the user. A parameter `Pn` that is a count is 1 when it is 0 or
left out; any other parameter left out is 0.

What the modules take from a cell:

- **VT1.** A cell's code point is 0 in a right half and nowhere else. A blank
  is U+0020.
- **VT2.** No cell holds a control, DEL or a C1 control. In a UTF-8 locale
  none holds a character without width either. mwt runs only in a UTF-8 locale (UTIL16).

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
  width 0 is not printed: a mark goes into the character before (VT47), any
  other is dropped, and so is one wider than the screen (RESIZE.md W3). It is printed
  at the cursor (W1), and in insert mode the cells from there move right
  first (E2). Then the cursor stands behind it; past the last column it stays
  in the last, with a wrap pending where autowrap is on. With autowrap, a
  character printed while a wrap is pending, or one that does not fit in the
  rest of the row, is printed in the first column of the next row, as after
  CR and LF (J1, J2); without, W2.
- **VT47.** A mark of U+0300 to U+036F goes into the character before the
  cursor where Unicode has one letter for the two (`compose.h`, the pairs of
  NFC): u and U+0308 are ü, as a Mac writes file names. That character is in
  the cell left of the cursor, or with a wrap pending in the cursor's; without
  autowrap, in the last column, in the cursor's where it was printed there
  right before, and where a sequence came between, so that nothing tells, the
  mark is dropped. It is dropped too where there is no such letter or cell,
  so also a second mark in another order than Unicode's: e, U+0302 and U+0323
  give ê, where NFC gives ệ,
  and on a DEC graphic. The letter keeps the colours and attributes of its
  base, and the cursor stays. So a colour between base and mark, as `grep`
  puts there, does not part them, and neither does a cursor that went and
  came back: foot 1.16.2 and kitty 0.32.2 go by the cell too; xterm 390 goes
  by what was written last and not after a move. A letter whose parts all came
  apart is marked so (`ATTR_APART`), for the copy (SEL23).
- **VT11.** G0 and G1 are each ASCII or the DEC special graphics. `ESC ( 0`
  and `ESC ) 0` choose the graphics for G0 and G1, `ESC (` and `ESC )` with
  any other final ASCII, and with a second intermediate nothing. While the
  graphics are in use 0x5F is U+00A0 and 0x60 to 0x7E are `◆ ▒ ␉ ␌ ␍ ␊ ° ±
  ␤ ␋ ┘ ┐ ┌ └ ┼ ⎺ ⎻ ─ ⎼ ⎽ ├ ┤ ┴ ┬ │ ≤ ≥ π ≠ £ ·`, as on the VT100. A new
  terminal has ASCII in both and G0 in use.
- **VT12.** `REP` (`CSI Pn b`) prints the character printed last Pn times
  more, as W1 says. It is the one printed right before: a control, a sequence
  that ends, `REP` too, and a character that is not printed end that; a
  character of width 0 that is no format character (U+200B to U+200F, U+202A
  to U+202E, U+2060 to U+206F, U+FEFF) does not, nor a control within a
  sequence. A character the graphics stand for is repeated as the graphics.
  One that `wcwidth()` calls unprintable, which VT10 prints in one cell, is
  not repeated, as in xterm, which repeats only a character with a width;
  its UTF-8 decoder makes U+FFFE, U+FFFF and surrogates U+FFFD, which has one,
  so xterm 390 repeated U+FFFF where mwt keeps it. Alacritty repeats it.

The cursor:

- **VT13.** `CUU` and `CPL` move up Pn rows and stop at the top margin, or at
  the first row from above it; `CUD` and `CNL` move down and stop at
  the bottom margin, or at the last row from below it. `VPR` moves down too
  and stops at the last row alone, as DEC has it (VT510), xterm 390, foot
  1.16.2 and Alacritty 0.13.2; kitty 0.32.2 stops it at the margin. `CNL` and `CPL` go to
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
  screen, `ED 3` empties the history (H4). Other values erase nothing. Every
  `EL` drops a pending wrap, whatever its value, and so do `ED 0` to `ED 2`,
  `ECH`, `ICH` and `DCH`; `ED` with another value keeps it (RESIZE.md 2.9).
  What they erase is blanks in the cursor's background (RESIZE.md 2.2).
- **VT18.** `IL` puts Pn rows in at the cursor's row and `DL` removes Pn
  there, only with the cursor in the region: the rows from it to the bottom
  margin move, and no more than they are. `SU` and `SD` move the region's
  rows up and down by Pn, wherever the cursor is.

Attributes:

- **VT19.** `SGR` sets what the cursor prints with. 0 or none: everything as
  in a new terminal. 1 bold, 2 dim, 3 italic, 4 underline, 7 reverse, 8
  invisible, 9 crossed out; 22 ends bold and dim, 23 italic, 24 underline, 27
  reverse, 28 invisible, 29 crossed out. An underline has one form, the last
  one said: 4 a line, 21 a double one as in ECMA-48 and xterm, and with a
  sub-parameter, as kitty wrote them down and Vim, Neovim and Emacs send them,
  `4:2` a double one, `4:3` a curly, `4:4` a dotted and `4:5` a dashed one;
  `4:0` ends underline, `4:` with any other number is a line. 30 to 37 and 40
  to 47 are the colours 0 to 7 of the foreground and the background, 90 to 97
  and 100 to 107 the colours 8 to 15, 39 and 49 the default ones. Any other
  value does nothing, blink (5, 6) too, and so do sub-parameters SGR does not
  read.
- **VT20.** 38 and 48 take a colour: `5;N` the palette's N, `2;R;G;B` the
  colour R G B, and with colons `5:N`, `2:R:G:B` and `2:S:R:G:B`, S a colour
  space that is passed over. 58 takes one too, the underline's, which 59 ends,
  and SGR 0, kept as it was sent (VT40). Without one the underline has the
  text's colour (LOOK11). After 38, 48 or 58 come the kind and the values
  it takes, one for 5, three for 2 and none for another, and the SGR goes on
  after them; with colons they are its sub-parameters. The colour is taken
  only with all its values there and none past 255; otherwise the one before
  stays, as in xterm (kitty takes the value modulo 256, foot 255). An empty
  value is 0, as everywhere in CSI; a missing one leaves the colour. xterm
  reads both the other way with semicolons, `38;5` as colour 0 and `38;5;` as
  none; with colons as mwt.
- **VT40.** A terminal keeps up to 65535 colours of underlines, each as 58
  sent it; a cell holds one by its number. When 58 brings a colour not kept
  and there is no room, the colours no cell holds go: the cells of both
  screens and of the history's lines count, and the templates of the cursor
  and of both saved cursors; the others keep their colours. That is done at
  most once in 4096 colours not kept, so that a program that sends new ones
  without end makes the terminal look at all its cells only that often. With
  no room after it, or no memory for more, the colour is not taken and the
  one before stays, as for a value past 255 (VT20).
- **VT42.** `ul_moved` counts the clean-ups of VT40 that let a colour go,
  also where every kept one keeps its number, as the next new colour takes
  a number let go; one that kept all counts nothing. While it stays, a number
  stands for the colour it stood for, so that what a cell looked like can be
  told by its number.

Modes:

- **VT21.** `SM` and `RM` set and reset `IRM` (4), and nothing else. `DECSET`
  and `DECRST` (`CSI ? Pm h`, `CSI ? Pm l`) set and reset 1 (cursor keys), 6
  (origin; set or reset, the cursor goes home), 7 (autowrap), 25 (the cursor
  shown), 66 (the keypad, as `ESC =` and `ESC >`), 1000, 1002 and 1003 (the
  mouse; one of them set or reset resets the other two), 1004 (focus), 1006 (SGR
  mouse reports), 2004 (bracketed paste), 2026 (synchronized output, for
  MWT2), and 47, 1047, 1048 and 1049 (VT22, VT24). Each parameter in turn. A
  new terminal has autowrap set, the cursor shown, and the others reset. With
  `sync_off` set there is no 2026: a `DECSET` of it takes nothing, counts
  nothing (VT45) and `DECRQM` answers 4 (VT23), as for a mode mwt does not
  have; RIS keeps `sync_off`.
- **VT45.** `sync_n` counts the times 2026 went from reset to set: a `DECSET`
  of 2026 while it is set counts nothing, as kitty's, so that a program that
  sets it again and again cannot hold the picture longer than MWT2 says.
  Nothing else changes it. `vt_sync_end()` resets the mode for the display
  (MWT2), counts nothing and says whether it was set.
- **VT46.** `vt_write()` gives the bytes it took. With `sync_stop` set it
  stops after the sequence that resets 2026 while it is set (`DECRST`, not
  `RIS`), `sync_ended` says so until the next `vt_write()`, and that goes on from
  there; without, and where there is none, it takes all. The stops change
  nothing else: called on from each, it leaves the VT core as one call without
  `sync_stop` does, and what moved is told before a stop as before the end of
  a call (VT39), as the display draws the selection then. The display draws
  the picture the program finished there before the bytes after it, which may
  set 2026 again (MWT2): kitty's and Alacritty's show each such picture, foot
  only those a read ends after.
- **VT22.** 47 shows the alternate screen and the main one again, as they
  were. 1047 does the same and erases the alternate screen on leaving it.
  1049 saves the cursor (VT24), shows the alternate screen and erases it;
  reset, it shows the main screen and brings its cursor back. Asking for the
  screen that is shown changes no screen; 1049 still saves or brings back the
  cursor. The cursor goes with the switch as it is, but where the switch
  erases a screen a pending wrap goes, as with `ED 2` (VT17), and as xterm,
  whose switch erases with it. Either switch ends a view scrolled back (VT31).
- **VT23.** `DECRQM` (`CSI ? Pm $ p`, `CSI Pm $ p`) answers
  `CSI ? Pm ; Ps $ y` and `CSI Pm ; Ps $ y`. Ps is 1 for a mode of VT21 that
  is set and 2 for one that is reset; 47, 1047 and 1049 are set while the
  alternate screen is shown, 1048 is unknown. 4 for the modes mwt knows of and
  does not have: 3, 4, 5, 9, 12, 18, 19, 38, 40, 41, 42, 45, 60, 67, 69, 95,
  1001, 1005, 1015 and 1045, 2026 with `sync_off` (VT21), and the ANSI
  modes 1 to 20 but 4, 6, 8, 9 and 12: the twelve that the VT510 manual's table of ANSI modes (5-7) marks
  permanently reset, as xterm, and 2, 3 and 20, which mwt does not have. 3 for
  1007, since the wheel scrolls the alternate screen always (CAVEATS.md), for
  1035, since the keypad never takes the keypad mode, and for the ANSI mode
  12, SRM, since set means no local echo and mwt never echoes. 0 for any
  other, so for the ANSI 6, 8 and 9, which that table does not have: 6 and 8
  are DEC modes only (DECOM, DECARM, table 5-8). xterm 390 starts with SRM set
  and answers 1, Alacritty 0; kitty and Alacritty answer 0 for 6, 8 and 9 too.

Cursors and resets:

- **VT24.** `DECSC`, `SCOSC` and setting 1048 save the cursor: its place and a
  pending wrap, its colours and attributes, G0 and G1 and which is in use,
  and origin mode. Each screen has its own. `DECRC`, `SCORC` and resetting
  1048 bring back the one of the screen shown, into the screen; with none
  saved the cursor goes home, as in a new terminal. Where that brings origin
  mode back, a cursor outside the region of now goes to its nearest margin
  (VT13): xterm 390 does so below the region, and above it answers CPR with
  row 65533; foot 1.16.2 leaves it outside either way and answers -3.
- **VT25.** `RIS` (`ESC c`) makes the terminal as new, as RESIZE.md 2.9
  says: the main screen shown, both erased, the modes (2026 too), the cursor, its
  shape, the saved cursors, the region, the tab stops and the character
  sets. The history stays.
- **VT26.** `DECSTR` (`CSI ! p`) does what RESIZE.md 2.9 says, and sets
  modifyOtherKeys (VT43) to 0, as xterm does with the other modes of the keys.
  The mouse modes, focus reports, bracketed paste, synchronized output and the
  screen shown stay; 2026 ends as MWT2 says, or with `RIS`.
- **VT43.** `CSI > 4 ; Pv m` (XTMODKEYS) sets modifyOtherKeys to level `Pv`,
  0 to 2, for INPUT34 and INPUT35; `CSI > 4 m`, `CSI > 4 ; m` and `CSI > m`,
  where xterm resets each of its resources, set 0. A
  level above 2, another resource than 4 or a third parameter change nothing.
  A new terminal, `RIS` and `DECSTR` (VT26) have 0.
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
  first `;` as VT9 kept it, to `vt_callbacks.title`. `OSC 133 ; A` marks the
  row a shell's prompt begins in (RESIZE.md P1), but not one cut by VT9.
  Every other OSC does nothing.

The view and the display:

- **VT32.** `vt_scroll_view()` moves the view back into the history by a
  delta, or forward for a negative one: at most as far as the history has
  rows, and not past the screen. On the
  alternate screen it does nothing. While the view is back it stays on its
  text as rows go into the history, until that reaches the history's oldest
  row. Switching screens, `RIS`, `ED 3` and a resize bring it to the screen.
  `vt_view_abs()` gives the absolute line in a row of the rows shown,
  `vt_screen_abs()` the one in the screen's first row, wherever the view is.
- **VT33.** What the display shows after it drew the picture vt.dirty and
  vt.shift_n told it of is the screen through the view: rows shift_top to
  shift_bot of the old picture moved up by shift_n, and then each row marked
  in vt.dirty drawn anew. `vt_mark_all()` marks every row. A change of the
  cursor's shape marks its row.
- **VT44.** What draws takes the marks of VT33 through functions, not by
  the fields. `vt_mark()` marks a row of the rows shown and `vt_mark_rows()`
  rows a to b, both of them, for what is drawn there besides the cells: the
  cursor, the focus, a selection. `vt_marked()` says whether a row is marked,
  `vt_marked_rows()` how many of rows a to b are, and `vt_drawn()` takes the
  mark of a row that is in the picture. A row the screen does not have is
  never marked, and marking, asking for or taking it does nothing; rows a to
  b are those of them the screen has, none where b is before a. `vt_shift()`
  gives the block of VT33, rows top to bot up by n, n 0 for none, and after
  `vt_shift_taken()` none waits: the display moved its picture by it, or
  marked its rows to draw them anew. The marks stay as they are then, and
  the next scroll starts a block anew.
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
- **VT38.** `vt_changed()` says whether output changed the cells of one of the
  absolute lines asked for, of the screen shown, since `vt_changed_start()`,
  which starts both screens anew. Each line by itself: a line between two that
  changed has not. A character written, an erase (EL, ED, ECH; ED 3 the lines
  the history held, of the main screen), a character inserted or deleted, and
  RIS, which erases both screens. A row whose line ends where it went on, or
  goes on where it ended, has changed as well, for it is copied otherwise
  (SEL8): the row above rows that scroll, or the history's newest above them;
  the history's newest where the screen is erased from its first cell or by
  `RIS` (J7); the last row of a region that scrolls up, and the last that stays of rows
  that scroll down; the row a character leaves that does not fit (J1, J2). A switch of
  screens (47, 1047, 1049, and `RIS` on the alternate screen) changes every
  line, also there and back in one write, so that nothing depends on how the
  output falls into reads, and `vt_switched()` says that there was one. Not a
  scroll. Into the history its lines keep their text and their count moves on,
  a line changed before keeps that in the history, and a changed line below
  the region goes with its text as a renumber says. A line that falls out of
  the history's far end after output changed it has changed still: lines
  from the first to the last such one, which a selection that keeps some of
  its lines meets only where it held one, as lines fall out from the oldest
  on. In place its rows keep
  their text, and what had changed has where it is now; a row that comes in
  new has not, and VT39 says where the rows went. Not a move of the cursor nor
  what only draws anew (DECSCUSR, a soft reset). A resize starts it anew.
- **VT39.** Rows that scroll in place tell `moved`: their first and last line
  as counted then, and by how many rows, up counted positive. The text of line
  `l` is in `l - n` then, and the first `n` of them are gone, scrolled down
  the last. A region's rows for `LF`, `VT`, `FF`, `IND` and `NEL` in its
  bottom margin and a character that wraps there, `RI` in its top margin,
  `SU` and `SD`; those from the cursor's row to the region's last for `IL` and
  `DL` (VT14, VT18, J1); also
  from the first row of the main screen where there is no history to take
  them, not into the history. Scrolls of the same rows of one screen the same
  way, one after the other, are told as one; a move is told at the end of its
  `vt_write()` at the latest, and moves and renumbers in the order they
  happened. While a move or a renumber is told, the screen, the line count and
  the rows' marks (`vt.dirty`, `vt.shift_n`) are as it left them: no scroll
  after it has begun, so that what the display marks for it lands on the rows
  it means (VT33). While it is told, `vt_went_changed()` says whether lines, as the
  move counts them, meet the first to the last that went in it after output
  changed them (VT38): the rows that go are the first or the last of the
  move's, so a selection that keeps some of its lines meets these only where
  it held one. Without the callback nothing is told.


### 2.10 look: what a cell looks like

`look.h`, `look.c`, `test_look.c`.

What `draw.c` draws for a cell of the VT core: its colours, the font's style,
its lines and the cursor on it, and the contrast of colours. How the pixels
get there is `draw.c`'s.

- **LOOK1.** The palette: colours 0 to 15 are those of `config.h`, 16 to
  231 the cube `16 + 36 r + 6 g + b` with the levels 0, 95, 135, 175, 215
  and 255, 232 to 255 the greys `8 + 10 i`.
- **LOOK2.** A cell's colour is the palette's, the default foreground or
  background, or the RGB colour SGR gave (VT19, VT20).
- **LOOK3.** Reverse swaps a cell's two colours. In the selection a cell takes
  the selection's two colours instead, reverse or not.
- **LOOK4.** The cursor on a cell is in the colour LOOK14 gives. With the
  keyboard and the shape a block, the cell is drawn in that colour and its
  text in the cell's background. With the keyboard and another shape it is
  an underline or a bar over the cell; without the keyboard a box around it,
  whatever the shape.
- **LOOK5.** Text is drawn in the colour LOOK13 makes readable on its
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
  colour. Underline and crossed out draw a line across the cell, the underline
  in its form (LOOK11).
- **LOOK10.** A line is a pixel thick. The underline lies
  a line below the baseline, and in the row at the smallest sizes; the
  crossed-out line two thirds of the way down to the baseline. A box cursor
  is a frame of one line, an underline cursor two lines at the bottom of the
  cell, a bar two lines at its left; each inside the cell.
- **LOOK11.** An underline has the form its cell says (VT19): a line; two
  lines a line apart; a wave of squares as wide as a line is thick, down two
  steps and up again, three lines high; dots, such squares a square apart;
  dashes, four squares long and four apart. Dots, dashes and the wave count
  their pixels from the grid's left edge, so they go on evenly from cell to
  cell. Each stays in its cell: the double line and the wave lie higher where
  the cell has no room below, and are a line where it has none for them at
  all. Its colour is the cell's (VT20, VT40), a palette entry as the palette
  has it now, and readable on the cell as the text is (LOOK5): not under the block elements U+2580 to U+259F.
  Without one it is the text's, dim too (LOOK6), and so it is in a selection
  and under a block cursor, which take the cell's colours. Dim leaves a colour
  of its own as it is. Reverse does not turn it, as in kitty.
- **LOOK12.** The contrast of two colors is WCAG's ratio, 1 to 21, the same
  either way round.
- **LOOK13.** Text is drawn in its own color, or, where its contrast to its
  background is below `config.h`'s `min_contrast`, in the theme's foreground or
  background, whichever stands out more, and only if that is better. Text in
  its background's color is left alone.
- **LOOK14.** The cursor on a cell is drawn in the cursor's color; where that
  hardly stands out from the cell's background (a contrast below 1.5), in the
  cell's foreground; where that does not either, in whichever stands out most
  of the cursor's color, the cell's foreground and the theme's foreground and
  background.

### 2.11 mwt: the window

`mwt.c`; its tests are black-box tests in `tests/`, its mutants in
`tests/mutants-ui.json`.

- **MWT1.** The clipboard's and the primary selection's devices are asked for
  once a seat, as the keyboard and the pointer once its capabilities say them:
  where libwayland has no memory for one, mwt goes without it and says so
  once on stderr. A seat that goes and another that comes ask anew. Asking
  again at each global that comes later would say it for each and give
  nothing: after the start a global comes as good as never.
- **MWT2.** Synchronized output: while mode 2026 is set (VT21) the window
  keeps the picture it showed, the VT core goes on taking the output, and the
  reset draws it all at once (the spec, contour-terminal/vt-extensions,
  synchronized-output.md). That holds also where the output sets it again
  right after: what is drawn is the picture at the last reset of what came at
  once that ends one (UTIL21, VT46), where the compositor takes a frame then,
  or else at the next reset where it does.
  What the user does meanwhile (a selection, the view scrolled back, the
  focus) waits with the rest, as in foot, so that no picture is half the
  program's. Before the first picture there is none to keep, and the window
  shows what came: a compositor may send the first configure after mwt has
  read its program's output. A configure acked while the mode is set is committed with
  the picture shown, as some compositors wait for that commit.
  mwt resets the mode itself a second after it was set (VT45, UTIL20), so that
  a program that ended between the two does not freeze the window: foot 1 s,
  Alacritty 150 ms and kitty 2 s, and all three reset the mode so that
  `DECRQM` answers 2 then. A new size of the window or of the cells (a zoom)
  resets it too, as in foot: the picture shown does not fit that. A set that
  comes after the new size, before its first picture, is reset as well, so that
  no configure is committed with a picture of another size, and so is one
  before the first picture of new cells. While the
  pointer resizes the window that is each size it goes through, though the
  grid follows only once it rests. Without a timer (no timerfd, or one that
  cannot be set) mwt does not hold at all: a hold that nothing ends would
  freeze the window. It has no 2026 then (`sync_off`, VT21), and `DECRQM`
  answers 4, as 2 would say it is had: from the start without a timerfd,
  after the read with the first set it cannot time on where the timerfd
  cannot be set (in that read the set was taken, and ends at its end). The title and the bell are not held: they go out as they
  come, as neither is part of the picture.

### 2.12 draw: the window's pictures

`draw.h`, `draw.c`, `test_draw.c`; `tests/drawsim.h` is the window the test
draws in: two pictures, what a compositor holds of them and shows.

A **picture** is the window's pixels in memory, in a pool that has room to
scroll in (UTIL7). A **frame** draws one: `draw_begin()`, then the caller
picks the picture (UTIL19), then `draw_frame()`. The picture **shown** is the
one of the frame before.

- **DRAW1.** After its frame a picture is, pixel for pixel, the window drawn
  from nothing: the theme's background, and on it each row of the view as
  DRAW8 draws it, with the cursor and the selection as they are then. That
  holds however the frame came to it: rows kept from a frame before, rows
  copied from the picture shown, rows moved with a block the VT core moved
  (VT44), in the picture shown last or in the other, in one never drawn in,
  in one of another size.
- **DRAW2.** What `damage` is told, with where `scroll` last started the
  picture in its pool, is enough for what shows it: a compositor that takes
  only those pixels of the frame shows the picture of DRAW1. A picture drawn
  whole is told whole, as one piece. Else a block that moved is told, from
  its first pixel row to its last, and each run of rows drawn, as one piece
  across the picture; nothing else, so that a compositor draws no more anew
  than changed.
- **DRAW3.** `draw_begin()` marks the cursor's row where it was drawn last,
  gone with its block if that moved, and where it is, when it moved, came,
  went or took another shape, or the window got or lost the focus: the shape
  may have been set, the focus have changed, while the cursor was in another
  row, and the cursor be back on its cell before the frame. A marked row that
  the picture shown has as it is now is not drawn: the same cells, the cursor
  on the same column in the same shape and with the same focus, the same
  columns selected, and the numbers of its underlines' colours standing for
  the same colours (VT42). A row drawn with a glyph the font lost, which it
  could not make for want of memory or of the fallback fonts' order and did
  not keep, is not taken as in the picture: marked again, it is drawn, though
  its cells and marks are the same. Until it is marked again it stays as it
  was drawn. With no row left and no configure that waits for
  its commit there is no frame: false, and the picture shown is the window as
  DRAW1 says. A frame begun and not drawn, for want of a picture, is begun
  anew: the cursor drawn last is the one of the last frame drawn, however
  often a frame was begun since, and a move that waits takes its row along
  once.
- **DRAW4.** A block that moved takes the whole picture with it where it is
  the whole grid, or keeps so many rows that UTIL6 says so: the picture
  starts further on in its pool (UTIL8), and `scroll` is asked for that
  start first, in pixel rows from the pool's. Told no, the picture stays
  where it is and the rows are copied in it. A picture that moved lies at
  the start it asked for; at the pool's end that is 0, and the picture is
  there.
- **DRAW5.** Without the memory to know which rows the picture shown has,
  every marked row is drawn; without the memory to know which pixel rows the
  two pictures differ in, the other is copied whole. DRAW1 and DRAW2 hold.
- **DRAW6.** `draw_resize()` gives the VT core the new grid; the next frame
  draws the picture whole, also one of the window's size that had the old
  grid. The selection ends and the press before goes (SEL20), the rows it
  was on drawn without it. Without the memory the old grid stays, the
  selection ends all the same, and it answers false. After
  `draw_cells_new()` the next frame draws its picture whole, though grid and
  size stay and no output comes: both pictures hold the old cells'.
- **DRAW7.** A frame writes nothing outside its picture's pool, whatever the
  grid and the window are: a grid taller or wider than the picture, as while
  a window is made smaller and where there was no memory for the smaller
  grid, a picture smaller than a cell or than the padding.
- **DRAW8.** A row's pixels are its cells', each `cw` wide, a wide character
  two, and `ch` high, from the padding on: the cell's background (LOOK2,
  LOOK3), cells past a line's end, as a line of the history can have,
  blank in the default colours. On it
  the glyph the font gives for the character and the style, its baseline
  `ascent` below the cell's top, each pixel the text's colour and the
  background mixed by the glyph's coverage: 255 the colour, 0 the
  background, between them each channel's
  `(colour * a + background * (255 - a)) / 255`, cut off. A glyph is drawn
  in its row only, in the grid's columns only, and no further than a cell
  beyond its own on either side: an italic leans into the next cell, a glyph
  far too wide would cover the text beside it. Where one leans into the next
  cell, that cell's glyph is mixed over its pixels. Then the underline in its
  form and colour (LOOK11), the crossed-out line in the text's (LOOK10), and
  the cursor: a block by the cell's colours (LOOK4), another shape as its
  lines in the cursor's colour (LOOK10, LOOK14), with the focus `draw_in`
  says. The padding keeps the theme's background.


## 3. What the tests check

- **CHECK1. A rule named is there.** Code, tests, mutants, `KNOWN` of
  `tests/xterm.py` and the documents name no rule that RULES.md or RESIZE.md
  does not have: one that went, or a typo. `tests/rule_names.py` checks it at
  every `make check`. That a rule is named at its code and in a test is a
  habit, and nothing checks it.
- **CHECK4. Reached.** A test puts the module in states mwt can be in. Where
  it cannot, the rule says what the case is for (SHELL6).
- **CHECK5. Whoever runs them.** The tests and the mutants give the same
  answer for root and for any other user.
- **CHECK6. Each case.** Where a rule lists cases, a test holds each one, and
  each that code of its own handles has a mutant that breaks it alone. One
  mutant for the rule is caught by its first case and says nothing of the
  others.
- **CHECK7. However output falls into reads.** What output does is the same
  whether it comes in one read or a byte at a time: `test_sel.c` writes
  random output, scrolls, regions, erases and switches both ways, as
  `read_pty()` handles a read, and compares the selection, done or dragged,
  and the press before. `make fuzz FUZZ=sel` does it under libFuzzer
  (`tests/fuzz_sel.c`), with reads of the lengths the input says too, at
  sizes and with resizes the input says, and that a selection that is done
  copies only what it held; its findings stay in `tests/fuzz-sel-regress`.
- **CHECK8. The marks and the lines through their functions.** `mwt.c`,
  `draw.c` and `sel.c` poison the names of `vt.dirty`, `vt.shift_n`,
  `vt.shift_top`, `vt.shift_bot` and `vt.scrolled` (`#pragma GCC poison`): they
  do not build with one in their code, and take the marks as VT44 says, the
  lines as VT32.
- **CHECK11. Every way a frame comes to its picture.** `enum way` of `draw.h`
  lists them, and a build with `-DMWT_CHECK_REDRAW` tells each as it is
  taken. That each picture is the window drawn from nothing (DRAW1, DRAW2)
  says nothing of a way no scene took: `test_draw.c` has a scene for each
  way, checks there that it was taken, and fails for a way none took;
  `tests/redraw.py` asks the same of its scenes under sway (`WANT`).
- **CHECK12. Any scene.** DRAW1, DRAW2 and DRAW7 hold for whatever a program
  writes and a compositor does, not for the scenes of `test_draw.c` alone:
  `make fuzz FUZZ=draw` plays scenes under libFuzzer (`tests/fuzz_draw.c`) in
  the window of `tests/drawsim.h`, which does only what a compositor can: a
  picture is picked by UTIL19 and not drawn in while it is held, a size comes
  with a configure, the grid follows at once or later, and grid and cells
  change through `draw_resize()` and `draw_cells_new()`. Its findings stay in
  `tests/fuzz-draw-regress`, which `make check` plays through the same
  checks, saying the ways those scenes take.
- **CHECK13. Against xterm.** A rule can be wrong, and a test made from it is
  wrong with it: `make xterm` (`tests/xterm.py`) asks a terminal not written
  from these rules, with random output. Where the two differ the rule is
  looked at first. It is put right, with a test of its own, or the
  difference gets a line in `KNOWN` there that says why it stays. The first
  it found was `VPR`, which stopped at the bottom margin (VT13).


## 4. Open questions

Where no rule says what is right (1.1): the question, what the code does
today, and what other terminals do. Once it is answered the answer is the
rule's text in section 2, with its reason, and the question goes from here.

None.


## 5. Results

- **MEAS1.** What a drag copies, 20 columns, the primary selection. xterm
  390, foot 1.16.2, kitty 0.32.2, Alacritty 0.13.2, each measured; mwt by
  `sel_text()` before SEL8 (2026-12-01). `␠` is a blank, `␠17` seventeen of them, `/` a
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
  Of the other 95 mwt before SEL8 copied other blanks in 19, with SEL8 in none. In
  6, with or without SEL8, mwt ends in a newline Alacritty does not have:
  the range ends in an empty row. That is SEL6's, not SEL8's.
