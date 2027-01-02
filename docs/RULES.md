# Rules

What the headless modules promise: `box.c`, `input.c`, `paste.c`, `sel.c`, `shell.c`,
`frame.c`, `term.c`, `keyboard.c`, `pointer.c`, `cells.c`, `util.c`, the VT core,
`vt.c`, what a cell looks like, `look.c`, and the window's pictures, `draw.c`; and of
`mwt.c` and of `board.c`, `buffers.c`, `seat.c`, `show.c` and `window.c`, which speak
Wayland for it, what their black-box tests hold (2.11). What `vt_resize()` does, and
what writing, erasing and moving rows do to their joins, is in RESIZE.md. A rule has a
name (`SEL8`, `INPUT22`) that a comment at the code and a test name.

The rules of some modules are in their headers (2). `tests/rule_names.py -l` lists
every rule with its place and its first words, `-l LOOK` those of a module.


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
  in `sel.c` or `sel.h` and in `test_sel.c`; `MWT1` in `mwt.c`, or in a module that
  speaks Wayland for it, and in a black-box test of `tests/`. No name here can be
  read as one of RESIZE.md, whose names are one capital and a number.
- A number is given once. A rule that goes leaves its number unused: a gap
  in the numbers is a rule that went. A new rule gets the next number of its
  module, wherever it stands in the text.
- A rule stands in one place, and all rules of a module in the same: in its
  header, or here. The module decides, not the rule: a key that depends on a
  mode of the VT core is an `INPUT` rule and stands with those. In a header a
  rule is at the function or type it is about, in a comment line that begins
  with its name and a full stop, as `SHELL8.`; here it is a list item of
  section 2 that begins with its name in bold and a full stop. The VT core's,
  the selection's and the drawing's stay here, since they are read together,
  the keys', the mouse's, the boxes' and those of a cell's look, since they are
  tables, and `mwt.c` has no header.
- A comment says what the code, its names, the rule and the tests do not: why it is
  done so, and what breaks otherwise. Where a rule says it, its name is enough. Two
  lines or so, in whole sentences; that of a function may begin with its verb
  ("Returns"). Behind a field or a condition a phrase will do, if it reads alone. A
  measurement only where it keeps someone from undoing the code.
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

The rules of these modules are in their headers (1.2), those of the others below:
`BOARD` in `board.h`, `CELLS` in `cells.h`, `CLIP` in `clip.h`, `FRAME` in `frame.h`,
`KEYBOARD` in `keyboard.h`, `PASTE` in `paste.h`, `POINTER` in `pointer.h`, `SHELL` in
`shell.h`, `UTIL` in `util.h`.

### 2.1 box: what fills a cell and is not the font's

`box.h`, `box.c`, `test_box.c`. `font.c` asks it before the font.

Lines and blocks are drawn to fill the cell rather than taken from the font. Noto
Sans Mono's │ and █ stop 1 to 3 px short, and tmux borders and htop meters came out
dashed.

#### What is drawn here

- **BOX2.** Drawn here are the characters of this table, and nothing else:

  | characters | what | strokes | |
  |---|---|---|---|
  | U+2500 to U+257F but those below | lines | by their names: light, heavy, double | BOX5, BOX6 |
  | ┄ ┅ ┆ ┇ ┈ ┉ ┊ ┋ ╌ ╍ ╎ ╏ | dashed lines | by their names: light, heavy | BOX7 |
  | ╭ ╮ ╯ ╰ | rounded corners | light | BOX8 |
  | ╱ ╲ ╳ | diagonals | light | BOX8 |
  | U+2580 to U+259F | blocks | none | BOX9 |
  | U+23BA to U+23BD | the DEC scan lines | light | BOX10 |

  The blocks are drawn in their colors as they are (LOOK5). Pixel art from ▀ and ▄
  means its colors: one made readable would be wrong.
- **BOX3.** A drawing fills its w * h bytes: what it does not cover is 0.

#### Strokes

- **BOX1.** The light stroke is the font's underline thickness, rounded; for a font
  that has none, a tenth of the cell's width. It is a pixel at least.
- **BOX4.** No stroke is wider than its cell. The limits are by the cell's smaller
  side, rounded down, and a stroke is a pixel at least:

  | stroke | as thick as | at most | in bold |
  |---|---|---|---|
  | light | BOX1 says | half the side | heavy |
  | heavy | two light ones | the side | the same |
  | each of the two of a double line | a light one | a third of the side | the same |

#### Lines

- **BOX5.** A line's arms run from the middle of the cell to its edges, each in its
  own weight, so that neighbors join. A stroke of any weight sits in the middle by
  one rule, so a heavy one covers a light one.
- **BOX6.** A double line is two strokes, a stroke apart. Its strokes do not touch.
  Where it meets another line in the cell:

  | meets | as in | drawn |
  |---|---|---|
  | a single line, a double one across it | ╪ ╫ | both go through |
  | a single arm, a double line across its end | ╤ ╧ ╟ ╢ | the arm ends at the near stroke |
  | a single arm or line, a double arm that ends there | ╒ ╓ ╞ ╥ | the single one goes on to the far stroke, the double one starts at the single one |
  | double arms | ╔ ╠ ╦ ╬ | each stroke turns into the one it faces; one that faces none goes on to the far stroke |

  So the middle of ╬ is open.
- **BOX7.** Dashed lines have so many dashes in the cell:

  | dashes | across, light and heavy | down, light and heavy |
  |---|---|---|
  | two | ╌ ╍ | ╎ ╏ |
  | three | ┄ ┅ | ┆ ┇ |
  | four | ┈ ┉ | ┊ ┋ |

  Each dash has an equal share of the cell. A quarter of a share, rounded down but a
  pixel at least, is its gap. The gap is split over both ends of the dash, the odd
  pixel behind it, so that a row of them keeps its rhythm. A dash keeps a pixel.
  Where a cell has less than two pixels for each dash, some of the dashes of ┄ and ┈
  run together.
- **BOX8.** A rounded corner is the center lines of its two arms joined by a quarter
  circle. The circle is as large as the cell allows, of one radius for all four
  corners. Each corner leaves the cell where the straight lines do, so on a cell of
  even size they are not mirror images. A diagonal runs from corner to corner, and
  ╳ is both. All are as thick as the light stroke. They look thinner than straight
  lines, being smoothed.
- **BOX10.** The scan lines ⎺ ⎻ ⎼ ⎽ are lines 1, 3, 7 and 9 of nine across the cell,
  and lie in it. Line 5 would be ─.

#### Blocks

- **BOX9.** Blocks are drawn by eighths of the cell, from its top and its left edge:

  | characters | cover |
  |---|---|
  | ▀ | the upper half |
  | ▁ ▂ ▃ ▄ ▅ ▆ ▇ █ | the lower one to eight eighths |
  | ▉ ▊ ▋ ▌ ▍ ▎ ▏ | the left seven to one eighths |
  | ▐ | the right half |
  | ▔ | the upper eighth |
  | ▕ | the right eighth |
  | ▘ ▝ ▖ ▗ | a quadrant: upper left, upper right, lower left, lower right |
  | ▚ ▞ | upper left and lower right, upper right and lower left |
  | ▟ ▙ ▜ ▛ | all but upper left, upper right, lower left, lower right |
  | ░ ▒ ▓ | all of it evenly, by a quarter, a half and three quarters |

  Where an eighth ends is rounded the same way for every block, so that a block and
  its complement tile the cell.

#### A character no font has

- **BOX11.** A character no font has is an empty box, but one that is blank by itself
  (BOX13). The box stands on the baseline, three quarters of the ascent high and a
  pixel at least, in one cell or two. It is an eighth of a cell, rounded, off their
  edges, so that two side by side are two. Its line is the light stroke; in the
  smallest cells it is filled. It is not a font's own .notdef, which may be blank.
- **BOX13.** These are blank by themselves: without a font for one there is nothing
  to show.

  | characters | |
  |---|---|
  | U+00A0, U+1680, U+2000 to U+200A, U+202F, U+205F, U+3000 | the spaces (Zs) above U+0020 |
  | U+2028, U+2029 | the line and the paragraph separator |
  | U+2800 | Braille without a dot |
  | U+115F, U+3164, U+FFA0 | Hangul's fillers that take a cell |

  The fourth filler, U+1160, has width 0 and is in no cell (VT10).

#### A glyph of another font

- **BOX12.** A glyph of another font lies in its cells, by how it fit them at the
  font's size. One that did not is drawn smaller:

  | it was | across | down |
  |---|---|---|
  | small enough | centered by its advance, as a monospaced font would place it | on its baseline |
  | too wide | centered by its ink | on its baseline |
  | too tall, maybe too wide as well | centered by its ink | centered by its ink |

  One without an advance stays where the font has it. Any is moved into the cells
  where it sticks out. A letter a little too wide keeps its baseline, in line with
  the others of its word. A proportional font draws ① or a hanja wider than the
  grid, and taller than its row.

### 2.2 input: keys, the mouse and the wheel

`input.h`, `input.c`, `test_input.c`. `keyboard.c` asks it with the xkb state,
`pointer.c` with the cell and the button, and `mwt.c` does what a key asks.

A key is named here by what it gives on `us`: "the key of `[`" is the one right
of `p`, whatever the layout has there. A **Latin layout** gives Latin letters on
at least 13 of the 26 letter keys. A **kana layout** has kana on the key of `a`.

#### The keyboard's state

- **INPUT1.** The modifiers of a key or a mouse report are Shift, Alt and Ctrl
  as they are in effect: held, latched or locked.
- **INPUT2.** When the keyboard leaves, every key counts as let go and what was
  latched ends. Caps Lock, NumLock and the layout stay.
- **INPUT38.** The compose table is the one of the locale the environment names
  for `LC_CTYPE`. That is the first of `LC_ALL`, `LC_CTYPE` and `LANG` that is
  set and not empty, else `C`. It is not the locale mwt sets (UTIL16): the tables
  come with libX11 and are there where the glibc locale is not installed. mwt
  then runs in `C.UTF-8`, and a user would get that one's table.

#### Which key it is

- **INPUT3.** The special keys are the cursor keys, Home, End, Insert, Delete,
  PgUp, PgDn, Backspace, Enter, Tab, Shift+Tab (`ISO_Left_Tab`), Escape, the
  keypad's Begin, Menu and F1 to F12. A keypad key that gives one of them is that
  key. Their bytes are the VT core's (`vt_key()`), by its modes.
- **INPUT4.** F13 to F24 are F1 to F12 with Shift. `kf13` to `kf24` are so in
  xterm's terminfo and in `mwt.info`; xterm itself sends `CSI 25 ~` and on.
- **INPUT5.** With Ctrl, a key whose character is not ASCII stands for the Latin
  letter another layout of the keymap has on it. A key that gives ASCII stays
  what it is. Beside a Latin layout, a key no layout has a Latin letter on stays
  what it is too.
- **INPUT6.** In a keymap without a Latin layout such a key stands for the letter
  QWERTY has at its place. The keys of this table stand for what QWERTY has there,
  or JIS on a kana layout. Where a place is empty the key stays what it is:

  | the key of | QWERTY | with Shift | JIS | with Shift |
  |---|---|---|---|---|
  | `` ` `` | `` ` `` | `~` | | |
  | `=` | | | `^` | `~` |
  | `[` | `[` | `{` | `@` | `` ` `` |
  | `]` | `]` | `}` | `[` | `{` |
  | `\` | `\` | `\|` | `]` | `}` |
  | `/` | `/` | `?` | `/` | `?` |
  | ¥, on JIS alone | | | `\` | `\|` |
  | ろ, on JIS alone | | | `\` | `_` |

  Which of the two is by Shift alone: Caps Lock moves none of them, as on QWERTY.
  Not at a level reached with AltGr, nor where a layout of the keymap has ASCII
  there.

Without these two Ctrl+C would interrupt nothing on a Russian or Greek layout,
nor would Ctrl+`\` raise SIGQUIT.

Beside a Latin layout xkbcommon itself gives for Ctrl what that one has on the
key. Beside `us` the keys of `[` and `]` send ESC and GS; beside `de` they stand
for a letter and `+`. That holds for Latin layouts too: on `fr,us` Ctrl+Shift on
the key of `/`, which has `§` there, is Ctrl+`?`.

Caps Lock still counts on a key where a layout without Latin letters has ASCII,
since xkbcommon takes that one:

| layout | the key of | Ctrl+Caps Lock | Ctrl+Shift+Caps Lock |
|---|---|---|---|
| `us(chr)` | `` ` `` | `Ꮚ` as text, not NUL | NUL, the first level's |
| `us(chr)`, `il(biblical)` | the digits | their other character, as text | what Ctrl alone sends, as ESC for `3` |
| `il(biblical)` | `[` and `]` | their other character, as text | the first level's control |
| `kz(ext)` | `\` | 0x1F, as with Shift | 0x1C, as without |
| `dz(ber)`, six variants of `ma(tifinagh)` | `\` | as without Caps Lock | nothing with xkeyboard-config 2.41, 0x1C with 2.49 |

That is left so on purpose. mwt is made for German and English, and a fix needs a
second xkbcommon state for every Ctrl on those keys.

#### The keys mwt takes for itself

- **INPUT7.** Ctrl+Shift with `a` selects all, with `c` copies, with `v` pastes
  the clipboard. The key is found by its base letter through INPUT5. A key that
  gives a special key is none of them.
- **INPUT8.** With Shift and neither Ctrl nor Alt:

  | key | does | goes to the program instead |
  |---|---|---|
  | Insert | pastes the primary selection | never |
  | PgUp, PgDn | moves the view a page | in the alternate screen |
  | Home, End | moves the view to the top, the bottom | in the alternate screen, and where the mouse is the program's |

  The alternate screen has no history to move the view in.
- **INPUT9.** A Shift that turns a keypad key back into its cursor key under
  NumLock does not paste or move the view: the key goes out with Shift. That holds
  for the keypad's keys only. As xterm, whose Shift+Insert and Shift+PgUp are the
  keys of their own.
- **INPUT37.** With Ctrl and Shift and without Alt, PgUp makes the font a step
  larger, PgDn a step smaller, and Home gives the one mwt started with. That holds
  in the alternate screen too, and where the mouse is the program's. The keypad's
  keys count as for INPUT8, but not through the Shift of INPUT9. With Alt as well
  they go to the program. They are st's keys, and no character's, so no layout
  moves them.

#### What a key sends

- **INPUT15.** Every press has one answer, and nothing of the press before is
  left in it.
- **INPUT10.** With Ctrl, a key sends the control of the character it stands for
  (INPUT5), as xkbcommon gives them:

  | character | sends |
  |---|---|
  | `a` to `z` | 0x01 to 0x1A |
  | Space, `2`, `@`, `` ` `` | NUL |
  | `3`, `[`, `{` | 0x1B |
  | `4`, `\`, `\|` | 0x1C |
  | `5`, `]`, `}` | 0x1D |
  | `6`, `^`, `~` | 0x1E |
  | `7`, `/`, `_` | 0x1F |
  | `8` | 0x7F |

  Alt still applies (INPUT14).
- **INPUT11.** Ctrl+`?` sends DEL. `?` without Ctrl is `?`.
- **INPUT12.** With neither Ctrl nor Alt a key goes through compose. While a
  sequence is open nothing is sent, one that is canceled sends nothing, one that
  is complete sends its text.
- **INPUT13.** A key that does not go through compose ends what a dead key began.
  One that does leaves it. Else that dead key would still change a letter typed
  much later, and would swallow a Ctrl+C.
- **INPUT14.** Alt sends ESC before the key's bytes. A text of 64 bytes or more,
  composed or the key's own, is not sent, and the answer says so (`DO_TOO_LONG`)
  for the line mwt writes on stderr. It is not sent in part: that could end inside
  a character.

#### modifyOtherKeys

The program sets the level (VT43). The **form** is `CSI 27 ; m ; c ~`: `m` is 1,
plus 1 for Shift, 2 for Alt and 4 for Ctrl, as for the special keys, and `c` is a
code point. What goes out, "as without" being what level 0 sends:

| key | with | level 1 (INPUT34) | level 2 (INPUT35) |
|---|---|---|---|
| one that INPUT10 makes a control of | Ctrl | as without | form |
| another character | Ctrl | form | form |
| `?` | Ctrl | form | form |
| any character | Alt, without Ctrl | as without | form |
| `@` to `~`, Space | Shift alone | as without | form |
| another, as `!`, `:`, `Ж`, `Ä` | Shift alone | as without | as without |
| Enter, `c` 13 | Ctrl or Shift | form | form |
| Enter | Alt alone | as without | form |
| Tab, `c` 9 | Ctrl, without Shift | form | form |
| Tab | Alt alone | as without | form |
| Tab | Shift alone | `CSI Z` | `CSI Z` |
| Tab | Shift with Ctrl or Alt | `CSI Z` | form |
| Backspace, `c` 127 | Ctrl alone | as without | as without |
| Backspace | any other | as without | form |
| Escape, `c` 27 | any | as without | form |
| another special key, the keypad | any | as without | as without |

- **INPUT34.** At level 1 a key with Ctrl goes out in the form where Ctrl leaves
  its character as it is, and Ctrl+`?` too, which is DEL without it. `c` is the
  character with Shift and Caps Lock. Where xkbcommon takes it from a Latin layout
  beside the active one, it is that one: on `ru,us` Ctrl on the key of `;` is
  Ctrl+`;`. Enter and Tab go out as the table says. Shift+Tab stays `CSI Z` also
  where the keymap has Tab with Shift.
- **INPUT35.** At level 2 every key that gives a character goes out in the form
  with Shift, Alt or Ctrl, but as the table says for Shift alone. So do Enter, Tab,
  Backspace and Escape. A text compose made goes out as it is. For a key INPUT10
  makes a control of, `c` is the character Ctrl makes the control of, in the case
  the key has with Shift and Caps Lock. It is upper case where the key's character
  is, or where that has no case and Shift is held:

  | layout | the key of | with | `c` |
  |---|---|---|---|
  | `us` | `b` | Ctrl | `b` |
  | `us` | `b` | Ctrl+Shift | `B` |
  | `ara`, no case | `q` | Ctrl+Shift | `Q` |
  | `tr`, `İ` there | `'` | Ctrl+Shift | `I` |
  | `ru,us`, `х` there | `[` | Ctrl | `[`, which xkbcommon takes from `us` |

  Whether a character has a case is what xkbcommon's table says, the full one from
  1.8.0 on. Before it Caps Lock with Ctrl on `İ` of `tr` is `i`, Ctrl+Shift on `ge`
  is `W`, and Ctrl+`q` on `us(chr)` is `q`.
- **INPUT36.** INPUT7, INPUT8 and INPUT37 hold at every level. The special keys
  but Enter, Tab, Backspace and Escape keep their forms, and so do the keypad's
  keysyms (`KP_`), Enter among them, on whichever key, as xterm's.

As xterm, but for these:

| keys | xterm | mwt | |
|---|---|---|---|
| Ctrl+Alt+`;` | `m` without Alt, with `metaSendsEscape` | `CSI 27;7;59~` | Emacs reads that as Ctrl+Alt+`;` |
| Escape with Ctrl+Alt or Alt+Shift, level 1 | the form, as `CSI 27;5;27~` | ESC ESC | as without it |
| Ctrl+Alt+Shift+Space, level 1 | `CSI 27;6;32~` | ESC NUL | as without it |
| Backspace, level 2 | `c` 8 | `c` 127 | 8 is xterm's `^H`; mwt's key sends 127 alone |

Backspace with Ctrl alone is as xterm's: vim inserts `^_` for its form.

#### The mouse's buttons and moves

- **INPUT16.** The mouse goes to the program while it is its mouse and Shift is
  not held: Shift takes it back for selecting. The SGR form alone is no mouse
  mode, and no other modifier takes the mouse back.
- **INPUT20.** The buttons, with xterm's codes:

  | button | code |
  |---|---|
  | left, middle, right | 0, 1, 2 |
  | `BTN_SIDE`, `BTN_EXTRA`, `BTN_FORWARD`, `BTN_BACK` | 128, 129, 130, 131 |

  Any other is not reported. A side button does nothing but for the program.
- **INPUT21.** Who a button's events go to is decided at its press: its release
  goes there too, whatever happens in between. A side button the program does not
  get is not held.
- **INPUT22.** No button report without a mouse mode, for a press as for a
  release: the program may have turned the mouse off while the button was held. As
  xterm.
- **INPUT23.** A move goes to the program while it holds a button. While no button
  is held, it goes there when the mouse is the program's.
- **INPUT24.** A move changes the report when the cell does. In the X10 form all
  cells from 223 on are one, by column and by row.
- **INPUT25.** A move to another cell is reported in mode 1003 always, in mode
  1002 while a button is held, in mode 1000 never. Its code is 32 more than that
  of the first button held of left, middle, right and the side buttons, as xterm
  has it; 35 with none.
- **INPUT26.** The cell at the pointer is the one its pixel lies in, by the
  padding and the cell's size, and clamped to the grid.
- **INPUT33.** A selection dragged with the pointer above the text scrolls the
  view a row back into the history, below it a row forward, and over it not. The
  padding is not the text, nor is what the cells leave of the window below the
  last row, nor what is past the window. Nor is the window's outermost row of
  pixels above and below, padding or not. With padding 0 the text reaches the
  window's edge, and a pointer stopped by the screen's edge is still past it. In a
  window too low for both, above wins.

#### The mouse's reports

- **INPUT17.** A report has its button's code with 4 added for Shift, 8 for Alt
  and 16 for Ctrl, and the cell counted from 1. In the SGR form it is
  `CSI < code ; column ; row`, then `M` for a press and `m` for a release.
- **INPUT18.** In the X10 form it is `CSI M` and three bytes, each 32 more than
  its value. A release is button 3 with the modifiers kept. A cell from 223 on,
  counted from 0, is sent as byte 0.
- **INPUT19.** A report is whole or not there: without room for it there is none.

#### The wheel and the touchpad

- **INPUT27.** A step of the wheel, sideways only where it reports:

  | screen | the program has the mouse | Shift | a step |
  |---|---|---|---|
  | either | yes | no | a report (INPUT16) |
  | alternate | yes | yes | nothing: the program did not ask for the keys |
  | alternate | no | either | arrow keys: there is no history to scroll |
  | main | yes | yes | moves the view |
  | main | no | either | moves the view |

- **INPUT28.** The wheel's codes are 64 up, 65 down, 66 left, 67 right.
- **INPUT29.** Within a frame of the pointer the notches of an axis add up, and so
  do its pixels. Notches count where there are any, and the pixels that came with
  them do not. Without a notch the pixels add up over frames to steps, whole steps
  only. A wheel's notches (`axis_discrete`) and the same move in pixels (`axis`)
  may come in either order by the spec, so the frame is decided at its end.
  wlroots, mutter and KWin send the notch first.
- **INPUT30.** A frame gives at most 10 steps either way. What is past that goes.
- **INPUT31.** When the finger leaves the touchpad, what built up goes, after that
  frame's own steps.
- **INPUT32.** A frame starts afresh: nothing of its values, notches or stop is
  left for the next. There are two axes, vertical and horizontal, each on its own;
  any other is not counted.

### 2.6 sel: the selection

`sel.h`, `sel_priv.h`, `sel.c`, `test_sel.c`.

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
  alternate screen the first row is the screen's. The rows selected before
  and those selected then are marked (SEL10). Without such a row it changes
  nothing.
- **SEL18.** A selection that is done ends where output changed one of its
  lines (VT38), from its first to its last, also beside the columns selected
  and in a row only a word or a line grew over (SEL2, SEL3):
  by the line, as xterm and kitty end it on a character or an erase in a
  selected line (kitty on `ED` only where the erase meets it), where Alacritty
  ends it on `EL` and `ED` alone; and each line by itself, so output above and
  below it does not end it, which xterm, kitty and Alacritty keep too. One
  being dragged does not end by that: its text is taken when it is let go, and
  what comes after ends it then. A line of it that output changed and that
  then scrolled out in place in the same write ends it too, as where the
  change came in a read of its own. One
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
  same cell. So it is where there was no memory for the new size: the old grid
  stays, and the rows it was on are marked, to be drawn without it.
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
- **SEL24.** At first nothing is selected and there is no press before: the
  first press counts one. Without the memory `sel_new()` gives NULL.
- **SEL25.** Letting the button go ends the drag and keeps what it selected;
  it says whether that is something. A click has selected nothing. Ending a
  selection ends the drag too, marks the rows it was on (SEL10) and says
  whether there was a selection or a drag; the press before stays, so the next
  on its cell counts on.
- **SEL26.** `sel_hold()` tells the VT core which lines move something here
  (VT39): from the first to the last of the range, of one selected or being
  dragged, and of the press before (SEL11), as far as there are any. And which
  end it where output changes them (VT38, SEL18): the range of one that is done,
  and of no other. What
  writes says it before each `vt_write()`; in it only the two callbacks change
  them, so `sel_renumber()` and `sel_rows_moved()` say it anew themselves.

### 2.9 vt: the VT core

`vt.h`, `vt_priv.h`, `vt.c`, `test_vt.c`, `test_resize.c`.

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
  and on a DEC graphic. The letter keeps the colors and attributes of its
  base, and the cursor stays. So a color between base and mark, as `grep`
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
  to 47 are the colors 0 to 7 of the foreground and the background, 90 to 97
  and 100 to 107 the colors 8 to 15, 39 and 49 the default ones. Any other
  value does nothing, blink (5, 6) too, and so do sub-parameters SGR does not
  read.
- **VT20.** 38 and 48 take a color: `5;N` the palette's N, `2;R;G;B` the
  color R G B, and with colons `5:N`, `2:R:G:B` and `2:S:R:G:B`, S a color
  space that is passed over. 58 takes one too, the underline's, which 59 ends,
  and SGR 0, kept as it was sent (VT40). Without one the underline has the
  text's color (LOOK11). After 38, 48 or 58 come the kind and the values
  it takes, one for 5, three for 2 and none for another, and the SGR goes on
  after them; with colons they are its sub-parameters. The color is taken
  only with all its values there and none past 255; otherwise the one before
  stays, as in xterm (kitty takes the value modulo 256, foot 255). An empty
  value is 0, as everywhere in CSI; a missing one leaves the color. xterm
  reads both the other way with semicolons, `38;5` as color 0 and `38;5;` as
  none; with colons as mwt.
- **VT40.** A terminal keeps up to 65535 colors of underlines, each as 58
  sent it; a cell holds one by its number. When 58 brings a color not kept
  and there is no room, the colors no cell holds go: the cells of both
  screens and of the history's lines count, and the templates of the cursor
  and of both saved cursors; the others keep their colors. That is done at
  most once in 4096 colors not kept, so that a program that sends new ones
  without end makes the terminal look at all its cells only that often. With
  no room after it, or no memory for more, the color is not taken and the
  one before stays, as for a value past 255 (VT20).
- **VT42.** `vt_ul_moved()` counts the clean-ups of VT40 that let a color go,
  also where every kept one keeps its number, as the next new color takes
  a number let go; one that kept all counts nothing. While it stays, a number
  stands for the color it stood for, so that what a cell looked like can be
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
  `vt_set_sync_off()` there is no 2026: a `DECSET` of it takes nothing, counts
  nothing (VT45) and `DECRQM` answers 4 (VT23), as for a mode mwt does not
  have; RIS keeps it off.
- **VT45.** `vt_sync_n()` counts the times 2026 went from reset to set: a `DECSET`
  of 2026 while it is set counts nothing, as kitty's, so that a program that
  sets it again and again cannot hold the picture longer than FRAME6 says.
  Nothing else changes it. `vt_sync_end()` resets the mode for the display
  (FRAME6), counts nothing and says whether it was set.
- **VT46.** `vt_write()` gives the bytes it took. With `vt_set_sync_stop()` it
  stops after the sequence that resets 2026 while it is set (`DECRST`, not
  `RIS`), unless what follows it holds a newer whole picture (VT49).
  `vt_sync_stopped()` says so until the next `vt_write()`, and that goes on from
  there; without, and where there is none, it takes all. The stops change
  nothing else: called on from each, it leaves the VT core as one call without
  the stops does. The display draws the picture the program finished there
  before the bytes after it, which may set 2026 again (MWT2): kitty's and
  Alacritty's show each such picture, foot only those a read ends after.
- **VT49.** What follows a reset that ended a picture (VT46) in the same
  `vt_write()` holds a newer whole one where it sets 2026, `CSI ? 2026 h`, and
  resets it after that, `CSI ? 2026 l`. A reset without a set before it ends
  nothing: a program may send one before each set. Nor does one with a `RIS`
  between, which resets 2026 itself; a `RIS` is what VT7 takes as one, also
  with DEL or C0 controls but CAN and SUB between ESC and `c`. A set or reset
  among other parameters or split over two calls is not seen. It stops then:
  one picture more than needed is drawn, never one less. It costs no more than
  the length of what follows, whatever that is.
- **VT50.** With `vt_set_work_stop()` `vt_write()` stops as well after the
  sequence that brings the cells written in blocks to `VT_WORK_STOP`, 65536.
  What a few bytes can ask much of counts: `REP` the cells it prints, `SU`,
  `SD`, `IL` and `DL` the rows they move out, `ED` 0 to 2 the rows they erase,
  each with all its columns, and `DECRQCRA`, where it is allowed (VT29), the
  whole screen. At 400x100 4 KiB of `REP` took 0.1 s, of the others up to 0.03 s
  with a background color, at 640x180 0.1 s, and no key came in between. The
  caller goes on from there once it has looked at the time (SHELL24). The count
  begins anew with each call, but not after a stop at a picture (VT46), from
  which the caller goes on at once. As with VT46 the stops change nothing else.
  A stop is no picture: the screen may be erased there, and the program about to
  draw it again.
- **VT22.** 47 shows the alternate screen and the main one again, as they
  were. 1047 does the same and erases the alternate screen on leaving it.
  1049 saves the cursor (VT24), shows the alternate screen and erases it;
  reset, it shows the main screen and brings its cursor back. Asking for the
  screen that is shown changes no screen; 1049 still saves or brings back the
  cursor. The cursor goes with the switch as it is, but where the switch
  erases a screen a pending wrap goes, as with `ED 2` (VT17), and as xterm,
  whose switch erases with it. Either switch ends a view scrolled back (VT32).
- **VT23.** `DECRQM` (`CSI ? Pm $ p`, `CSI Pm $ p`) answers
  `CSI ? Pm ; Ps $ y` and `CSI Pm ; Ps $ y`. Ps is 1 for a mode of VT21 that
  is set and 2 for one that is reset; 47, 1047 and 1049 are set while the
  alternate screen is shown, 1048 is unknown. 4 for the modes mwt knows of and
  does not have: 3, 4, 5, 9, 12, 18, 19, 38, 40, 41, 42, 45, 60, 67, 69, 95,
  1001, 1005, 1015 and 1045, 2026 with `vt_set_sync_off()` (VT21), and the ANSI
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
  pending wrap, its colors and attributes, G0 and G1 and which is in use,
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
  screen shown stay; 2026 ends as FRAME6 says, or with `RIS`.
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
  only after `vt_allow_checksum()`, with `DCS Pi ! ~ XXXX ST`: four hex
  digits of the negated sum, modulo 65536, over the rectangle's cells. A cell
  counts its character (a Latin-1 one as its low 7 bits, U+00FF as 0, U+00A0
  as ESC, the graphics as the byte they came in as, the right half of a wide
  one as a blank, any other as ESC) plus 0x08 for invisible, 0x10 underline,
  0x20 reverse and 0x80 bold. The rectangle is counted from 1, in origin mode
  from the top margin and in the region, and kept on the screen; Pg is passed
  over, and with fewer than three parameters the first ones are the
  rectangle's. In origin mode a Pb left out is the bottom margin. A Pt left
  out is the top margin as a row of the screen, counted from the top margin
  again, as in xterm. One with no cells sums to 0. A Pi left out is 0.
  xterm 390 differs: it leaves out a cell not written since the start or since
  ED or EL erased it, which counts as a blank here; it has other codes for the
  graphics; it adds 0x40 for blink, which mwt does not keep, and nothing for a
  double or curly underline; a rectangle past the last row or column sums to 0,
  and is that row or column here; and it does not answer `CSI * y` without any
  parameter, and says 65535 for a Pi left out before others.
- **VT30.** `OSC 4`, `OSC 10`, `OSC 11` and `OSC 12` ask for colors with `?`,
  and are answered with what `vt_callbacks.color` gives, as
  `OSC Ps ; rgb:RRRR/GGGG/BBBB` with each byte doubled, ended as the
  question was, with BEL or ST. `OSC 4` takes pairs of an index from 0 to 255
  and `?`; a pair with another is passed over. `OSC 10` to `OSC 12` take a
  list whose next entry is the next number, up to 12. A color that is not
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
- **VT33.** What the display shows after it drew the picture the
  marks and the block that moved told it of (VT44) is the screen through the
  view: the block's rows of the old picture moved up as `vt_shift()` says, and
  then each row marked drawn anew. `vt_mark_all()` marks every row. A change of the
  cursor's shape marks its row.
- **VT44.** What draws takes the marks of VT33 through functions.
  `vt_mark()` marks a row of the rows shown and `vt_mark_rows()`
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
- **VT48.** What the other modules need to know of the terminal they ask.
  `vt_cols()` and `vt_rows()` give its size, `vt_mode()` the modes set, as
  `MODE_*`, `vt_cursor_x()` and `vt_cursor_y()` the cursor's column and row on
  the screen, wherever the view is, with a wrap pending the last column, and
  `vt_cursor_style()` its shape. `vt_view()` gives the rows the view is
  scrolled back, 0 at the screen, and `vt_history()` those the history holds,
  also on the alternate screen, where the view does not go to them (VT32).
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
- **VT38.** A selection ends where output changes a line of it (SEL18), and
  the VT core knows no more of it than `vt_watch()` says: the first and the last
  line watched, at first none. `vt_changed()` says whether output changed the
  cells of a line while it was watched, since `vt_changed_start()`. It is noted
  as the line changes, so it holds wherever that goes then: along in place, out
  of the region, into the history, out of its far end. Each line by itself: one
  between two that changed has not. A character written, an erase (EL, ED, ECH;
  ED 3 the lines the history held, of the main screen), a character inserted or
  deleted, and RIS, which erases the screen. A row whose line ends where it went
  on, or goes on where it ended, has changed as well, for it is copied otherwise
  (SEL8): the row above rows that scroll, or the history's newest above them;
  the history's newest where the screen is erased from its first cell or by
  `RIS` (J7); the last row of a region that scrolls up, and the last that stays of rows
  that scroll down; the row a character leaves that does not fit (J1, J2). Not a
  scroll, whose lines keep their text: who watches one is told where it is
  then (VT39), and says it anew. Not a move of the cursor nor what only draws
  anew (DECSCUSR, a soft reset). A switch of screens (47, 1047, 1049, and `RIS`
  on the alternate screen) is said by `vt_switched()`, watched or not, also there
  and back in one write, so that nothing depends on how the output falls into
  reads. A resize starts both anew.
- **VT39.** What scrolls is told to whoever holds its lines: `vt_hold()` says
  which, from the first to the last, and a scroll that reaches none of them is
  not told. At first there are none.

  | rows that scroll | told | reaches a line held |
  |---|---|---|
  | into the history (RESIZE.md H1) | `renumber`: from which line on the lines below them, as counted then, count more, and by how many (H5) | from that line on |
  | in place | `moved`: their first and last line, as counted then, and by how many rows, up counted positive | among them |

  In place: the text of line `l` is in `l - n` then, and the first `n` of them
  are gone, scrolled down the last. A region's rows for `LF`, `VT`, `FF`,
  `IND` and `NEL` in its bottom margin and a character that wraps there, `RI`
  in its top margin, `SU` and `SD`; those from the cursor's row to the
  region's last for `IL` and `DL` (VT14, VT18, J1); also from the first row
  of the main screen where there is no history to take them. Each scroll is
  told by itself, at once: the screen, the line count, the rows' marks and the
  block that moved (VT44) are as it left them, so that what the display marks
  for it lands on the rows it means (VT33). Without the callback nothing is
  told.


### 2.10 look: what a cell looks like

`look.h`, `look.c`, `test_look.c`. `draw.c` draws what it says.

#### Colors

- **LOOK1.** The palette: colors 0 to 15 are those of `config.h`. 16 to 231 are
  the cube 16 + 36 r + 6 g + b with the levels 0, 95, 135, 175, 215 and 255. 232 to
  255 are the grays 8 + 10 i.
- **LOOK2.** A cell's color is the palette's, the default foreground or background,
  or the RGB color SGR gave (VT19, VT20).
- **LOOK15.** A program that asks for a color (VT30) is told the palette's or,
  for the text, the background and the cursor, that of `config.h`, not what LOOK13
  and LOOK14 make of them.
- **LOOK12.** The contrast of two colors is WCAG's ratio, 1 to 21, the same either
  way round.
- **LOOK13.** Text is made **readable** where its contrast to its background is
  below `config.h`'s `min_contrast`. It is then drawn in the theme's foreground or
  background, whichever stands out more, and only if that is better. Text in its
  background's color is left alone: that hides it on purpose.
- **LOOK14.** The cursor on a cell is drawn in the first of these that stands out
  from the cell's background, with a contrast of 1.5 or more:

  1. the cursor's color;
  2. the cell's foreground: the cell is then reversed, as xterm draws it.

  Where neither does, it is whichever stands out most of these two and the theme's
  foreground and background. The first fails on a reverse cell with the cursor in
  the foreground's color, say.

#### A cell's colors

Reverse comes first. Of the rows of this table the lowest that is true of a cell
counts, so a block cursor goes before the selection:

| the cell | background | text | Dim (LOOK6) | underline with a color of its own |
|---|---|---|---|---|
| any other | its own | its own, readable | yes | that color, readable |
| a block element, U+2580 to U+259F | its own | its own, as it is | yes | that color, as it is |
| in the selection | the selection's | the selection's, as it is | no | as the text |
| under a block cursor | the cursor's (LOOK14) | the background without the cursor, its own or the selection's, readable | no | as the text |

- **LOOK3.** Reverse swaps a cell's two colors. In the selection a cell takes the
  selection's two colors instead, reverse or not.
- **LOOK4.** The cursor has the color LOOK14 gives. Its shape is by the keyboard:

  | the window has the keyboard | the shape set | the cursor |
  |---|---|---|
  | yes | block | the cell in its color, the text in the background the cell has without it |
  | yes | underline, bar | that, over the cell |
  | no | any | a box around the cell |

- **LOOK5.** Text is made readable (LOOK13), but not in the selection, and not for
  the block elements, whose two colors are both pixels. Under a block cursor it
  always is.
- **LOOK6.** Dim text is its color mixed into the background, 140 of 255, each
  channel rounded down. That comes after LOOK5. In the selection and under a block
  cursor nothing is dimmed.
- **LOOK7.** The cursor is drawn where DECTCEM shows it and the view is at the
  screen.

#### A cell's glyph and lines

- **LOOK8.** A glyph is drawn for a character above U+0020. Invisible draws neither
  the glyph nor the lines: only the background, and the cursor. Without the lines
  as in xterm: programs hide input fields so.
- **LOOK9.** Bold and italic choose the font's style; neither changes a color.
  Underline and crossed out draw a line across the cell, the underline in its form
  (LOOK11).
- **LOOK10.** A line is a pixel thick. Each of these stays inside the cell:

  | | where |
  |---|---|
  | underline | a line below the baseline; in the row at the smallest sizes |
  | crossed out | two thirds of the way down to the baseline |
  | box cursor | a frame of one line |
  | underline cursor | two lines at the bottom of the cell |
  | bar cursor | two lines at its left |

- **LOOK11.** An underline has the form its cell says (VT19). A square is as wide as
  a line is thick:

  | form | drawn as |
  |---|---|
  | line | one line |
  | double | two lines a line apart |
  | curly | a wave of squares, down two steps and up again, three lines high |
  | dotted | squares a square apart |
  | dashed | dashes four squares long and four apart |

  Curly, dotted and dashed count their pixels from the grid's left edge, so they go
  on evenly from cell to cell. Double and curly lie higher where the cell has no
  room below, and are one line in a cell less than three lines high.

  The underline's color is the cell's (VT20, VT40), a palette entry as the palette
  has it now. Without one it is the text's, dim too. Dim leaves a color of its own
  as it is, and Reverse does not turn it, as in kitty.

### 2.11 mwt: the window

`mwt.c`, and what speaks Wayland for it: `window.c`, `buffers.c`, `seat.c`, `board.c`
and `show.c`, which joins the first two with `draw.c` and `frame.c`. The tests are
black-box tests in `tests/`, MWT5's and MWT6's in `tests/display.py`, which is the
compositor itself, and there too that a buffer given back goes with its pool and its
memory (FRAME8). `tests/seat.py` is that compositor with a seat: MWT1 to MWT3, and
what mwt hands on of the keyboard, the pointer and the clipboard, and
`tests/window.py` what it asks of a compositor for its window and does with the sizes
that come, all in `make check`. The picture MWT2 has drawn amid output is `term.c`'s,
and `test_term.c` checks it.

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
  once that ends one (VT46, VT49), where the compositor takes a frame then,
  or else at the next reset where it does.
  What the user does meanwhile (a selection, the view scrolled back, the
  focus) waits with the rest, as in foot, so that no picture is half the
  program's. What the window has to do for the compositor meanwhile, and where
  mwt ends the mode itself, `frame.h` says (FRAME7, FRAME6). Without a timerfd
  there is no 2026 from the start (`vt_set_sync_off()`, VT21), as a hold that
  nothing ends would freeze the window, and `DECRQM` answers 4, as 2 would say
  it is had. The title and the bell are not held: they go out as they come, as
  neither is part of the picture.
- **MWT3.** A paste that cannot go to the program is dropped whole, and stderr
  says why: larger than 64 MiB, or that much waiting for the program with it, no
  memory, or no pipe to read it through. mwt goes on, and the next one is as
  any. Where the clipboard has no text mwt takes (PASTE12) there is no paste,
  and nothing is said.
- **MWT4.** After a frame the next one waits for that frame's callback, so that mwt
  draws no more often than the compositor takes frames. The callback of a frame
  before it ends no wait. Two frames wait for none: one for a configure acked, as
  a hidden window gets no callback and some compositors wait for that commit, and
  one after a frame that got no callback for lack of memory, as nothing would end
  the wait.
- **MWT5.** Once the display is gone mwt ends with 125 and says so on stderr, with
  the protocol error where the compositor sent one, however much came before it:
  what is still unread is taken first, or a report of the end would lack its
  reason.
- **MWT6.** The command starts only for a window that is there. Closed before that,
  mwt ends with 0, and with the display gone, with 125 (MWT5); nothing was started
  then, as it would be hung up at once.

### 2.12 draw: the window's pictures

`draw.h`, `draw_priv.h`, `draw.c`, `test_draw.c`; `tests/drawsim.h` is the
window the test draws in: two pictures, what a compositor holds of them and
shows.

A **picture** is the window's pixels in memory, in a pool that has room to
scroll in (UTIL7). A **frame** draws one: `draw_begin()`, then `frame.c`
picks the picture (FRAME1), then `draw_frame()`. The picture **shown** is the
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
  columns selected, and the numbers of its underlines' colors standing for
  the same colors (VT42). A row drawn with a glyph the font lost, which it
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
- **DRAW6.** A frame of another grid than the last frame's draws the picture
  whole, also one of the window's size that had the old grid. It sees that
  itself: nobody tells it of a resize. A grid that changed and is back before a
  frame is the one of the picture shown, and its rows are drawn as they are
  marked. After `draw_cells_new()` the next frame draws its picture whole, though
  grid and size stay and no output comes: both pictures hold the old cells'.
- **DRAW7.** A frame writes nothing outside its picture's pool, whatever the
  grid and the window are: a grid taller or wider than the picture, as while
  a window is made smaller and where there was no memory for the smaller
  grid, a picture smaller than a cell or than the padding.
- **DRAW8.** A row's pixels are its cells', each `cw` wide, a wide character
  two, and `ch` high, from the padding on: the cell's background (LOOK2,
  LOOK3), cells past a line's end, as a line of the history can have,
  blank in the default colors. On it
  the glyph the font gives for the character and the style, its baseline
  `ascent` below the cell's top, each pixel the text's color and the
  background mixed by the glyph's coverage: 255 the color, 0 the
  background, between them each channel's
  `(color * a + background * (255 - a)) / 255`, cut off. A glyph is drawn
  in its row only, in the grid's columns only, and no further than a cell
  beyond its own on either side: an italic leans into the next cell, a glyph
  far too wide would cover the text beside it. Where one leans into the next
  cell, that cell's glyph is mixed over its pixels. Then the underline in its
  form and color (LOOK11), the crossed-out line in the text's (LOOK10), and
  the cursor: a block by the cell's colors (LOOK4), another shape as its
  lines in the cursor's color (LOOK10, LOOK14), with the focus `draw_in`
  says. The padding keeps the theme's background.
- **DRAW9.** The two pictures are the drawing's, 0 and 1, and their memory the
  caller's. `draw_picture_new()` says that one was made anew, in which memory and
  of which size: its next frame draws it whole, also where it is the one shown.
  `draw_shown()` gives the one shown, that of the last `draw_frame()`, and -1
  before any; a frame begun and not drawn leaves it. `draw_picture_is()` says
  whether one has a size, which none has before it is made, and
  `draw_picture_left()` whether one has another than the one shown.
  `draw_picture_gone()` says that the one not shown is there no more, as before
  it was made. Without the memory `draw_new()` gives NULL.


## 3. What the tests check

- **CHECK1. A rule named is there, and once.** Code, tests, `KNOWN` of
  `tests/xterm.py` and the documents name no rule that RULES.md, RESIZE.md or a
  header does not have: one that went, or a typo. No rule of RULES.md or a
  header stands in two places, and no module's rules in more than one file, a
  header only its own (1.2). `tests/rule_names.py` checks that at every
  `make check`. That a rule is named at its code and in a test is a
  habit, and nothing checks it.
- **CHECK4. Reached.** A test puts the module in states mwt can be in. Where
  it cannot, the rule says what the case is for (SHELL6).
- **CHECK5. Whoever runs them.** The tests give the same answer for root
  and for any other user.
- **CHECK6. Each case.** Where a rule lists cases, a test holds each one. A new
  or changed test of a limit holds the value before it, the limit itself and
  the one after.
- **CHECK7. However output falls into reads.** What output does is the same
  whether it comes in one read or a byte at a time: `test_sel.c` writes
  random output, scrolls, regions, erases and switches both ways, as
  `term.c` handles a read, and compares the selection, done or dragged,
  and the press before. `make fuzz FUZZ=sel` does it under libFuzzer
  (`tests/fuzz_sel.c`), with reads of the lengths the input says too, at
  sizes and with resizes the input says, and that a selection that is done
  copies only what it held; its findings stay in `tests/fuzz-sel-regress`.
- **CHECK8. What a module keeps is its own.** It is in `X_priv.h`, which only
  `X.c` includes and the tests that look inside: `vt.h` names `struct vt`,
  `draw.h` `struct draw`, `frame.h` `struct frame`, `keyboard.h` `struct keyboard`,
  `pointer.h` `struct pointer`, `clip.h` `struct clip`, `sel.h` `struct sel` and
  `shell.h` `struct out` and `struct child`, and none says what is in it, so
  that code of another module that reads or sets a field does not build. Of the
  VT core it takes the marks as VT44 says, the lines as VT32 and the rest as
  VT48, of the drawing what DRAW3, DRAW6 and DRAW9 say, of copies and pastes
  under way, the selection, the frames, the keyboard, the pointer and the shell what
  the `CLIP`, `SEL`, `FRAME`, `KEYBOARD`, `POINTER` and `SHELL` rules
  say, and what they keep can change without it. `tests/private.sh` checks at every
  `make check` that no other module includes such a header. `board.c`,
  `buffers.c`, `seat.c` and `window.c` have none: what each keeps is in the file
  itself, as no test looks inside. `term.c` keeps nothing: `struct term` names
  what it brings together, and is `mwt.c`'s. `struct cells` is there to be read:
  only `cells.c` sets it. `struct show` names what it brings together, as
  `struct term` does.
- **CHECK11. Every way a frame comes to its picture.** `enum way` of `draw.h`
  lists them, and a build with `-DMWT_CHECK_REDRAW` tells each as it is
  taken. That each picture is the window drawn from nothing (DRAW1, DRAW2)
  says nothing of a way no scene took: `test_draw.c` has a scene for each
  way, checks there that it was taken, and fails for a way none took;
  `tests/redraw.py` asks the same of its scenes under sway (`WANT`).
- **CHECK12. Any scene.** DRAW1, DRAW2 and DRAW7 hold for whatever a program
  writes and a compositor does, not for the scenes of `test_draw.c` alone, and
  so do the `FRAME` rules and MWT4 for when a frame goes out:
  `make fuzz FUZZ=draw` plays scenes under libFuzzer (`tests/fuzz_draw.c`) in
  the window of `tests/drawsim.h`, which does only what a compositor can: a size
  comes with a configure, the grid follows at once or later, and grid and cells
  change as in `mwt.c`. Its output goes through `term.c`. What the compositor
  holds and waits for is kept there apart from `frame.c`, and what that does is
  held against it. Its findings stay in `tests/fuzz-draw-regress`, which
  `make check` plays through the same checks, saying the ways those scenes take.
  That `mwt.c` tells `frame.c` of each thing that is new it does not see: the
  black-box tests do.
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
  390, foot 1.16.2, kitty 0.32.2, Alacritty 0.13.2, each measured
  (2026-12-01). mwt copies what Alacritty does in all fifteen (SEL8). `␠` is a blank,
  `␠17` seventeen of them, `/` a newline. B20 is 20 blanks the program wrote.

  | | written, and selected | xterm | foot | kitty | Alacritty |
  |---|---|---|---|---|---|
  | A | `abc x`: to the blank before `x` | `abc␠` | `abc␠` | `abc␠` | `abc␠` |
  | B | `abc`: to ten cells past it | `abc/` | `abc` | `abc` | `abc` |
  | C | `abc␠␠␠`, newline: past the blanks | `abc␠␠␠/` | `abc␠␠␠` | `abc␠␠␠` | `abc` |
  | D | 17 `a`, `bc␠`, `xyz`: the first row | with the blank | with the blank | with the blank | with the blank |
  | E | `abc`, B20, `x`: to the second cell of the second row | `abc␠19` | `abc␠19` | `abc␠19` | `abc␠19` |
  | F | D's line: from column 15 to `y` | `aabc␠xy` | `aabc␠xy` | `aabc␠xy` | `aabc␠xy` |
  | G | E's line: all | `abc␠20x/` | `abc␠20x` | `abc␠20x` | `abc␠20x` |
  | H | `abc␠␠␠`, newline, `de`: all | `abc␠␠␠/de` | `abc␠␠␠/de` | `abc␠␠␠/de` | `abc/de` |
  | I | `abc`, B20, newline, `de`: all | `abc␠20/de` | `abc␠20/de` | `abc␠20/de` | `abc␠17/de` |
  | J | `abc`, B20: the first row | `abc␠17` | `abc␠17` | `abc␠17` | `abc␠17` |
  | K | `abc`, B20: both rows | `abc␠20/` | `abc␠20` | `abc␠20` | `abc␠17` |
  | L | E's line: the first row | `abc␠17` | `abc␠17` | `abc␠17` | `abc␠17` |
  | M | E's line: to column 10 | `abc␠8` | `abc␠8` | `abc␠8` | `abc␠8` |
  | N | `abc`, B20: to column 10 | `abc␠8` | `abc␠8` | `abc␠8` | `abc␠8` |
  | O | `abc␠␠␠`: to the second blank | `abc␠␠` | `abc␠␠` | `abc␠␠` | `abc` |
