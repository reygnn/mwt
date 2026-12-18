# Resize

What `vt_resize()` does to the screens and the history when the window gets
another size, and what writing does to the joins it keeps: the rules, and what
the tests check. Rules have identifiers (`J3`, `E1`) that code comments, tests
and mutants name. Another width lays the lines of the history out anew; the
rows of both screens are cut on the right or padded there, as xterm does. The
rows of the main screen above a prompt its shell marked are laid out with the
history.


## 1. Model

### 1.1 Terms

- **Blank**: a cell with a space, the default foreground and no attribute.
  It has a background. A **default blank** has the default background.
- **Written cell**: one a print operation put there (`ATTR_TEXT`). Erasing
  makes it a blank that is not written, an **erased blank**, in any
  background.
- **Join** of a row: 0, or the number of its cells after which the line goes
  on in the next row.
- **Gap cell**: a cell at or behind the join of a row that has one. Not part
  of the line.
- **Content** of a row: its cells up to the last one that is written or is no
  default blank, and with a join at least up to the join. A blank a program
  wrote at the end of a line is content: the history keeps it with its row
  (H1), and its row counts as text for `e` (2.6). A copy leaves it out all
  the same (SEL8).
- **Line**: a longest run of rows in which each but the last has a join, over
  the history and the main screen together. A selection copies it as one
  line.
- **Cells of a line**: of each row but its last the cells before the join, of
  its last row its content. Another width lays the history's out anew (R1),
  and those of the rows above a marked prompt (P3), but the one R5 cuts.

### 1.2 State of the main screen

| | State | Set by |
|---|---|---|
| S1 | per row: the cells | 2.1, 2.2, 2.4 |
| S2 | per row: the join | J rules, 2.4 |
| S3 | per cell: written or not | W1, E rules |
| S4 | the cursor: column, row, wrap pending | |
| S5 | the saved cursor, the same three, or none: never set since the last reset | `DECSC`, `SCOSC`, 1048, 1049; `RIS` and `DECSTR` make it none |
| S6 | behind the alternate screen: the row of the main one the cursor left | X2 |
| S7 | the history: rows at most the current width, each with its join | H rules |
| S8 | the tab stops, for 4096 columns, also beyond the last one; a resize leaves them alone | `HTS`, `TBC`, `RIS` |
| S9 | per row: whether a shell's prompt begins in it | P1, P2 |

The alternate screen has cells, joins, a cursor and a saved cursor by the
same rules W, E and J. It has no history (X1).

### 1.3 Invariants

They hold after every operation and after every resize.

- **I1.** `0 <= join <= cols` for every row.
- **I2.** The gap cells of a row with a join are erased blanks.
- **I3.** The last row of a screen has no join.
- **I4.** A cell that is not written is a blank.
- **I5.** The two halves of a wide glyph are in one row, next to each other.
- **I6.** The cursor is on the screen.
- **I7.** Nothing is kept that the screens and the history do not show, but
  the tab stops beyond the last column (S8). No row of the history is longer
  than the screen is wide.


## 2. Rules

### 2.1 Writing

- **W1.** A printed character makes its cell, or its two cells, written, with
  the cursor's colours and attributes. So does each repetition of `REP`. Its
  count is cut to two screenfuls and a row of copies, which makes every row
  of the region new from any row the cursor starts in: the screen ends as
  with all the copies, cells, joins and the cursor, and the history gets
  fewer rows (H1; CAVEATS).
- **W2.** Without autowrap, a character that does not fit is printed into the
  last cell of the row, a wide glyph into the last two, over what is there;
  the cursor stays in the last column. No join is set.
- **W3.** A character of width 0 is dropped, one wider than the screen is too.

### 2.2 Erasing

- **E1.** An erase of the cells `[a, b)` of a row makes them blanks that are
  not written, in `B`: the cursor's background colour as `SGR` set it.
  Reverse and the other attributes do not count. So for `EL`, `ED`, `ECH`,
  the blanks `ICH` puts in and `DCH` brings in at the end of the row, and
  every row made new: by scrolling, `IL`, `DL`, `SU`, `SD`, `RI`, `RIS`. So
  for every row of the alternate screen that 1049 erases on entering it and
  1047 on leaving it; 47 erases nothing.
- **E2.** `ICH` and insert mode shift cells to the right; those pushed past
  the last column are lost. A wide glyph the shift cuts at the last column is
  erased, as by E4. A print in insert mode puts in written cells (W1). With
  the cursor on the right half of a wide glyph, the shift would split it:
  both halves are erased first, in `B`, as by E4. On its left half the glyph
  moves whole.
- **E3.** `DCH` removes cells and shifts the rest left; E1 applies to the
  blanks at the end.
- **E4.** Half a wide glyph that is written over or erased takes the other
  half with it: that cell is erased in the cursor's background.

### 2.3 Joins

- **J1.** With autowrap, a character printed while a wrap is pending sets the
  join of the cursor's row to `cols` and goes to the next row. Not where the
  cursor stays in its row: in the last row of the screen below a scroll
  region, the character goes to the first column of the same row, and no join
  is set. The same holds for J2.
- **J2.** With autowrap, a wide glyph that does not fit in the last cell goes
  to the next row. The join of the row it leaves is `cols - 1` if the last
  cell is an erased blank, and `cols` if it is not.
- **J3.** The join of a row is cleared when
  - (a) the last cell before it is written or erased, other than by a shift
    (J4),
  - (b) a cell behind it is written: I2 is kept by ending the line,
  - (c) `EL`, `ED` or `ECH` erases the row's last column,
  - (d) `DCH` removes cells before it.
- **J4.** `ICH` and insert mode before the join move it right by the cells
  put in, to `cols` at most. J3a then applies to the cells put in, with the
  join where it is now; not to a wide glyph the shift cut (E2).
- **J5.** When rows move (`IL`, `DL`, `SU`, `SD`, `RI`, and `LF`, `VT`, `FF`,
  `IND`, `NEL` and a print that wraps (J1, J2) at the bottom of a scroll
  region), a row keeps its join only if the row that follows it afterwards
  is the row that followed it before. The newest line of the history counts
  as the row before the first row of the screen, and a row that scrolls into
  the history is still followed by the one that was below it. One exception:
  the row J1 or J2 has just set a join on keeps it, the line goes on in the
  new row.
- **J6.** What is written into or erased in the row a line went on into does
  not clear the join of the row before it, as in xterm: an operation clears
  its own row's join, not the one before. A line editor erases the row and
  writes it again, and the line goes on. That holds for a join short of the
  last column too, by J2, R1, R2, R3, R4 or R5.
- **J7.** When the screen is erased from its first cell (`ED 0` with the
  cursor in the first row and column of the screen, also under `DECOM`,
  `ED 1`, `ED 2`, `RIS`), the newest line of the history ends: it does not go
  on in the first row. `EL` in the first row does not do that, by J6.

### 2.4 Another width

- **R1.** Every line of the history but the one R5 cuts is laid out anew: its
  cells (1.1), in their order and as they are, written or not, fill rows of
  the new width from the left, and each row but the line's last gets a join. A
  line without cells is one row, and so is one whose cells R2 drops all: no
  row of it is left to join. A line that went on into a row that is empty now,
  its last, ends in an empty row still: the row its cells end in gets a join
  where they end, short of the last column too. The cells behind a line's end
  are default blanks, not written. The rows a shorter window moves into the
  history (V3) are laid out with it, as rows of the history, or cut with
  the line R5 cuts; so are the rows above a marked prompt (P3).
- **R2.** A wide glyph that does not fit in the last cell of a row goes to
  the next row, as by J2: that cell is a default blank, and the join is
  `cols - 1`. In a window one column wide a wide glyph has no room and is
  dropped, as W3 drops one wider than the screen.
- **R3.** The rows of the alternate screen are not laid out anew: they are cut
  on the right at the new width, or padded there with default blanks that
  are not written. A wide glyph cut in half is erased to a default blank. A
  join behind the cut is cleared; one that fits stays where it was, also
  short of the last column in a wider window, with the padding behind it
  (I2).
- **R4.** The rows of the main screen are not laid out anew either, but those
  above a marked prompt (P3), also behind the alternate screen: each is cut or
  padded as R3 has it. A program
  draws the screen again after a resize by the rows it has there: a shell's
  line editor moves up by the rows it counted for its command line and its
  prompt (bash 5.3, fish 4.9), and a pager that leaves the alternate screen
  alone (`less -X`, less 710) draws over its rows with `ED 2`. Laid out anew,
  those rows would be others, and the program would draw over the text above,
  leave its prompt twice, or take rows back from the history that its `ED 2`
  then erases. What a row of the screen loses to the cut is not there again in
  a wider window. The rows a taller window takes back from the history (V2)
  are the history's, as R1 and R5 leave them.
- **R5.** A line of the history that goes on into a row of the screen R4
  keeps is not laid out anew either: its rows are cut or padded as R3 has it,
  in the history too. A line editor's command line taller than the window
  begins in the history, and the editor counts those rows as well: laid out,
  a taller window would take back others than it counted (V2). Output that
  ends without a line feed is such a line too where the prompt follows in its
  row, or where fish's mark of a missing line feed wraps into it: mwt cannot
  tell it from a command line. Nor is a line laid out that goes on into the
  row a marked prompt begins in (P3): its last rows are kept as rows.

### 2.5 The cursor

- **C1.** The cursor, the alternate screen's cursor and both saved cursors
  keep their column, the last at most. A pending wrap stays only at the same
  width and in a row that was not clamped (C2, X1): the cursor is in the
  last column still, and dropped, the next character wrote over the one
  before it.
- **C2.** The main screen's saved cursor moves with its rows (2.6). One whose
  row is not on the screen then is moved to the nearest row of the screen, in
  its column, no wrap pending. One in a row P3 laid out moves by as many rows
  as those from the prompt on do. No saved cursor (S5) stays none: `DECRC`
  then goes home with no wrap pending, as on a terminal of the new size that
  was given the same bytes.

### 2.6 Which rows the screen shows

The rows of the history and the main screen are numbered from the screen's
first row, the history's above it negative; at another width the rows before
row `p` (P3; 0 without a marked prompt, the history's rows then) as R1 and R5
leave them, counted back from `p`. The screen shows `r1` of them from row `t`
on; the rows before `t` are the history then. Read from the screen before the
resize: its height `r0`, and `e`, the last of its rows that has content or
goes on, or the cursor's row if that is lower. While the alternate screen is
shown, S6 stands for the cursor's row. In this order:

- **V1.** `t = 0`: the screen starts where it started.
- **V2.** `t = t - max(0, r1 - r0)`: a taller window takes that many more
  rows from the history, above a screen whose text did not reach its last
  row too.
- **V3.** `t = max(t, e - (r1 - 1), -h)`, `h` the rows of the history: the end
  of the text is on the screen, and no row is shown the history does not have.
  A shorter window moves rows into the history from the top. At another width
  `h` counts the rows R1 and R5 leave before H3 removes any: a taller window
  takes back rows the limit would have removed. With a marked prompt `-h` is
  `p - h`, `h` the rows before row `p` then: where those are fewer than were
  above it, the rows from `p` on move up (P4).
- **V4.** `t = min(t, c)`, `c` the cursor's row: it is on the screen, and that
  wins over the end.
- **V5.** Rows below the screen are lost. Rows the history and the screen do
  not have are new: blank, no join.

### 2.7 The history

- **H1.** A row that leaves the first row of the screen upwards is added to
  the history, with its join: to its newest line if that goes on, as a new
  line otherwise. That is `LF`, `IND` and `NEL` at the bottom of a region that
  starts in the first row, `SU` there, and `DL` in the first row; `VT` and
  `FF` as `LF`, and a print that wraps there (J1, J2); and a shorter
  window (V3). Not on the alternate screen, and not what `ED 2`
  erases, as in xterm, foot and kitty: a program that draws the main screen
  anew with `ED 2` would fill the history with its pictures. Out of memory,
  the row goes in without content and without a join. The row keeps its
  content (1.1); its default blanks behind that are there again where it is
  shown.
- **H2.** A resize changes no row the history keeps but by R1, R5 and H3, and
  none at the same width; V2 and V3 move rows out of it and into it.
- **H3.** The limit counts rows. Rows beyond it are removed: the oldest line
  loses its first rows, and lacks its beginning from then on.
- **H4.** `ED 3` empties the history, from either screen. The first row of the
  screen then begins a line.
- **H5.** Rows have numbers that count on from the oldest row of the history
  (`vt_abs_first()`). A resize at the same width gives no row another number:
  the rows a shorter window moves into the history count on as H1 has it, and
  those a taller one takes back from it count back. At another width the first
  row R1 or R5 leaves takes the number of the oldest row of the history, of the
  screen's first row where the history is empty, and the others count on from
  it, also those a shorter window moves in. The rows H3 removes take theirs
  with them. H1 gives the rows it moves up no other number: they count on with
  their text. A row below a region that starts in the first row stays where it
  is and counts as many more as H1 took from the region
  (`vt_callbacks.renumber`). Without a history the numbers do not count on.
- **H6.** A taller window shows rows of the history on the screen again (V2).

### 2.8 The alternate screen

- **X1.** Its rows are cut and padded by R3. A shorter one loses rows at the
  bottom, and at the top only as many as its cursor's row needs to stay on
  it; a taller one gets new rows at the bottom. While it is shown that is the
  cursor. Behind the main screen it has none, 47 and 1047 leave the cursor
  to the main screen: its saved cursor (`DECSC` there) stands for it, the
  first row if none was saved. So the same two screens can keep other rows
  by which one is shown. The join of the row that is then the last is
  cleared (I3). Its cursor and its saved cursor move with its rows, onto the
  screen, by C1. Nothing of it is kept for another size: full-screen
  programs draw anew.
- **X2.** While it is shown, S6 holds the row of the main screen's cursor as
  it was when the alternate screen was entered, and moves with the main
  screen's rows. It stands for the cursor in `e` and `c` (2.6). It never
  becomes the cursor itself: leaving mode 1049 restores the main screen's
  saved cursor (S5), which 1049 set on entering and C2 moved; modes 47 and
  1047 save none and leave the cursor where the alternate screen had it.

### 2.9 Every operation, and the rules it falls under

| Operation | Rules |
|---|---|
| print, `REP` | W1 to W3, E4, J1, J2, J3a, J3b; in insert mode E2, J4; a wrap at the bottom of the region as `LF` |
| `CR` `BS` `HT` `CHT` `CBT`, cursor movement, `DECOM` | cursor only |
| `LF` `VT` `FF` `IND` `NEL` | cursor; at the bottom of the region E1, J5, H1 |
| `RI` | cursor; at the top of the region E1, J5 |
| `EL 0`, `EL 1`, `EL 2`, `ECH` | E1, E4, J3a, J3c, J6; drop a pending wrap |
| `ED 0`, `ED 1`, `ED 2` | as `EL`, row by row; J7; P2 |
| `ED 3` | H4 |
| `OSC 133 ; A` | P1; the rows that move after it take the mark along (P2) |
| `ICH` | E2, E1, E4, J4, J3a; drops a pending wrap |
| `DCH` | E3, E1, E4, J3d; drops a pending wrap |
| `IL` `DL` `SU` `SD` | E1, J5; `SU` and `DL` from the first row H1; `IL` and `DL` the cursor to column 0 |
| `DECSTBM` | the cursor home; a resize resets the region, and keeps `DECOM` |
| `DECSC` `DECRC` `SCOSC` `SCORC`, 1048 | S5, cursor; without a saved one, `DECRC` goes home |
| 47, 1047, 1049 | X1, X2; 1049 entering and 1047 leaving E1 on the alternate screen |
| `DECAWM` | W2, J1, J2 read it |
| `RIS` | leaves the alternate screen without `DECRC`; all rows of both screens new (E1), no marks (P2), J7, cursor home, no saved cursors, modes, tab stops, region; not the history |
| `DECSTR` | `IRM`, `DECCKM`, `DECKPAM` and modifyOtherKeys off, `DECAWM` and `DECTCEM` on, the cursor's shape; region; the cursor's attributes, character sets and `DECOM`; the cursor stays where it is, a pending wrap too; the saved cursor of the screen that is shown goes home with no wrap pending, and on the main screen counts as none (S5); xterm keeps the cursor's pending wrap in it (CAVEATS) |
| `HTS` `TBC` | nothing here; a resize leaves the tab stops alone, as xterm: they are kept for 4096 columns, a narrower window and back loses none, a wider one gets no new ones, and `TBC 3` clears those beyond the screen too |
| `vt_scroll_view()` | nothing here; a resize resets the view |
| `vt_resize()` | the size clamped (A4); R1 to R5, P2 to P4, C1, C2, V1 to V5, H1 to H3, H5, H6, X1, X2; to the size it has none of them, and nothing is reset (A4) |

### 2.10 A marked prompt

A shell can say where its prompt begins: fish does from 4.0 on, bash and zsh
with the mark at the start of their prompt (CAVEATS). What is above that row
the shell has left behind and does not draw again; from it on it draws by the
rows it counted (R4).

- **P1.** `OSC 133 ; A` marks the row of the main screen the cursor is in
  (S9): a prompt begins there. What follows the `A` behind a `;` is passed
  over, but `k=s`: kitty's scripts for the shells mark the rows a command line
  goes on in with it, and such a row gets no mark. One that VT9 of RULES.md
  cut marks nothing: the part cut may hold the `k=s`. On the alternate screen
  nothing is marked. `B`, `C` and `D` of `OSC 133` do nothing.
- **P2.** The mark is its row's. It moves with the row (scrolling, `IL`, `DL`,
  `SU`, `SD`, `RI`, and a resize that keeps the row on the screen), and it goes
  with it: a row made new (E1) has none, the history keeps none, and a row a
  taller window takes back from it (V2) has none. `ED 0` takes it from the
  rows below the cursor's, `ED 1` from those above it, `ED 2` and `RIS` from
  every row. What else is written or erased in the row leaves it: a line
  editor erases its prompt's row and writes it again, with the mark or
  without.
- **P3.** At another width, with `p` the lowest marked row of the main screen
  at or above the cursor's row (S6's behind the alternate screen), the rows
  above row `p` are laid out anew with the history, as rows of it (R1, R2),
  and R4 keeps the rows from `p` on. A line that goes on into row `p` is cut
  (R5). Without such a row, or with it the first one, `p` is 0 and R4 keeps
  every row. A mark below the cursor's row does not count: what moved the
  cursor above its prompt draws by rows there. Where a shorter window starts
  the screen below row `p` (V3), the row goes into the history and its mark
  with it (P2): what holds without the mark holds, and the shell draws no
  more in the rows it left there.
- **P4.** The rows from `p` on are where V1 to V4 have them (2.6), as without
  the mark, and above them the screen shows the last of the rows laid out: as
  many as were above row `p`, with those a taller window adds (V2) and
  without those a shorter one moves into the history (V3), or all there are if
  they are fewer. Then the rows from `p` on move up, the cursors with them, and
  rows at the bottom are new (V5). The rows laid out that the screen does not
  show are the history. None of them has a mark (P2).

A pending wrap (S4) is dropped by `CR`, `BS`, `CBT`, `LF`, `VT`, `FF`, `IND`,
`NEL`, `RI`, every cursor movement (`CUU`, `CUD`, `CUF`, `CUB`, `CNL`, `CPL`,
`CHA`, `HPA`, `VPA`, `CUP`), `IL` and `DL` with the cursor in the region, a
`DECSTBM` that sets one, `DECOM` and the erases (`EL`, `ED 0` to `ED 2`,
`ECH`, `ICH`, `DCH`), and by a resize to another width (C1). `IL` and `DL`
outside the region and a `DECSTBM` that is not valid (`CSI 2 ; 2 r`) do
nothing and keep it. It stays with `HT`, `CHT`, `SU`, `SD`, `ED 3`, `SGR`,
`DECSC`, `DECAWM`, `IRM`, `HTS`, `SO`, `SI`, `BEL`, `DECSCUSR`, `DECSTR`, and
47, 1047 and 1049 either way, and with every operation not named here; xterm
390 does the same, but for `CBT` (CAVEATS). A wrap that stays belongs to the
cursor, not to its row: after `SU` it is in a row made new, and the next
character sets that row's join (J1), as `DECRC` and leaving 1049 can bring a
wrap back to a row its text does not fill.


## 3. What the tests check

**What "the same state" compares** (`same_state()` in `test_vt.c`): every row
of the main screen with its cells (written or not included), join and mark
(S9); every
row of the history as the row interface gives it; the cursor, the saved
cursor (or that there is none) and S6, each with column, row and pending
wrap; the number of rows in the history and the number of the first one
(H5); the tab stops. Not compared: the alternate screen and its cursors
(X1), the scroll region and the view (a resize resets them), and what is to
be redrawn.

- **A0. Invariants.** I1 to I7 after every operation and every resize, for
  the kept fuzz findings, random streams with resizes in between, and the
  recordings of `make replay`.
- **A1. Another width and back.** For any state and widths `w1 .. wn` of two
  columns at least (R2), at the same height, with nothing written in between,
  where on the way no row falls off the history (H3) and no row R4 keeps or
  of a line R5 cuts has content beyond the width: back at the start, the same
  lines, from the oldest to the last with cells, each with the same cells (R1,
  P3).
- **A4. The same size.** A size is clamped first, to 1 to 4096 columns and 1
  to 2048 rows (`VT_MAX_COLS`, `VT_MAX_ROWS`). A resize to the current size,
  clamped, does nothing: no region or view is reset, and mwt sends no
  `SIGWINCH`. A compositor sends such a configure often (focus, tiling).
- **A6. Out of memory.** With each allocation of a resize failed once: the
  same state as before.
- **A7. Every rule has a test.** Each rule is named in a comment at the code
  that implements it and in a check in `test_vt.c`, or a case of
  `test_resize.c`, that fails with the rule broken; those files, `sel.c`,
  `test_sel.c`, `draw.c` and `mwt.c` name no rule this one does not have. `make check`
  checks the names (`tests/a7.py`); that the check fails with the rule broken,
  `make mutants` (`tests/mutants.json`, a change to `vt.c` for each rule at
  least).
- **A10. The recordings.** `replay.sums` changes only where a rule says so,
  and each change says which sums and by which rule; none is regenerated
  wholesale.
- **A11. The model.** `test_resize.c` resizes random states by the text of
  1.1 and 2.4 to 2.8, written from the rules and not from `vt.c`, up to four
  times with output between them now and then, and compares the main
  screen's rows, joins and marks, the history and its row numbers, the
  alternate screen, the cursors and the saved cursors with `vt_resize()`'s.
- **A12. The programs.** A0 to A11 hold the code against the rules; this holds
  the rules against what programs do with the rows they have on the screen,
  which three sets of rules for another width did not survive. `make programs`
  (`tests/programs.py`) runs bash, fish with a prompt of one row and of two,
  zsh, bash and zsh with their prompt marked (P1), and `less -X` on a pty
  behind the VT core: output that fills the history
  and the screen, a command line of two rows typed and one taller than the
  window, output without a line feed at its end; then every way a window
  changes, narrower, wider, taller, shorter, two at once, and back. After it
  no prompt stands that did not before, every row is a prompt's or a piece of
  one line printed, the lines that were in the history are there with every
  character, with the prompt marked those of the screen above it too (P3),
  and the next command runs. Not counted: the prompts of a command
  line taller than the window, whose beginning its editor leaves in the
  history at a resize, with rows that are only cut too. A rule for another
  width is tried here before it is written down.


## 4. Open questions

Where no rule says what is right: the question, what the code does today,
and what other terminals do. Once it is answered the answer is the rule's
text in section 2, with its reason, and the question goes from here.

None.


## 5. Results

- **M1. Speed.** The VT core on 64 MB of text, run in turn, the median of 5 to
  15 runs. The machine's speed changes between sessions by more than the
  differences; only numbers of one run compare. Where the code lies counts as
  well: the same source with its code moved by 16 to 48 bytes is 1 to 2 %
  faster or slower, CJK text up to 10 %. So each build is measured at four
  such offsets and their mean compared (`make bench`). The offsets move all
  of `vt.c` at once, not its functions against each other: code taken out
  around them moves those, and that made sgr 4 % slower with nothing on its
  way changed. So the functions it goes through are `HOT`, together in
  `.text.hot`, which the offsets move as well. A row's cells start
  16 bytes in: with 12 bytes before them, every fourth cell's 8-byte store in
  `fill_row()` and `put()` went across a cache line, and ASCII text was 3 to
  4 % slower.
