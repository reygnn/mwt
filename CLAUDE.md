# mwt

Project rules. The rules for all C projects, mwc as their reference, are in the global
CLAUDE.md.


## Build and test

The host has no sway, grim, wtype or clang; what needs them runs in Podman. The tests
under sway need the image's sway (Arch); sway 1.9 takes vinput's devices off the seat at
any `swaymsg seat` command, which they no longer work around (five checks of
`tests/mouse.py` fail), and sends a leave and an enter for each `wtype` call, which ends
a dead key (one of `tests/keyboard.py`). Tests that
use mwc's `vinput` need `MWC_DIR`, which defaults to `../mwc`, beside mwt:
`MWC_DIR=~/data/C-Projects/mwc make evil`. What runs in a container takes mwc's sources
at the commit `tests/mwc.commit` names, out of that repository, whatever is checked out
there (`tests/mwc-src.sh`); the CI checks the same commit out. `MWC_COMMIT=worktree`
takes `MWC_DIR` as it is, for mwt against an mwc in work. A new commit in
`tests/mwc.commit` wants `make evil`, `make oldwayland` and `make fonts` run with it.
On the host (`make wayland` and the like) `VINPUT` is the one built in `MWC_DIR`.
`PODMAN` names another program than podman for `tests/container.sh`, as the CI's docker.

| Target | |
|---|---|
| `make` | mwt |
| `make check` | the unit tests, `test_resize`, the kept fuzz findings and scenes (`tests/fuzz-regress`, `tests/fuzz-sel-regress`, `tests/fuzz-draw-regress`) under ASan and UBSan, mwt's command line, how it ends with its display and its window and what it keeps of its buffers (`tests/display.py`), what it does with a keyboard, a pointer and the clipboard (`tests/seat.py`, against the same compositor of the tests' own), what it asks for its window and makes of its sizes (`tests/window.py`, the same), and checks of the project itself: `compose.h` against Unicode (`tests/compose.py` writes it), the rules' names (CHECK1), that no module looks into another (CHECK8), what the containers take, the user's flags; headless, the Makefile lists them |
| `make analyze` | GCC's static analyzer (`-fanalyzer`) over each module, a finding fails; a quarter of a minute |
| `make replay` | about 290 recorded VT100 animations and ANSI files through the VT core; `REPORT=1` lists what mwt lacks |
| `make fuzz` | libFuzzer, `FUZZ_TIME` seconds (600), on the VT core; `FUZZ=sel` on the selection (RULES.md CHECK7), `FUZZ=draw` on the drawing and when a frame goes out (CHECK12); clang on the host or the `make evil` container |
| `make terminfo` | each capability of `mwt.info` against the VT core; python3 and ncurses |
| `make programs` | what bash, fish, zsh and `less -X` draw after a resize, on a pty behind the VT core (`tests/programs.py`, RESIZE.md A12); needs python3 and ncurses, a program not installed is left out; six minutes; in `make evil` with `headless` |
| `make xterm` | the VT core against xterm under Xvfb (`tests/xterm.py`, RULES.md CHECK13): `XTERM_CASES` (3000) random cases, `XTERM_SEED` (random, printed) for the same ones again; what differs for a reason is in `KNOWN` there, made with xterm 390; under a minute; needs xterm and Xvfb, or `tests/container.sh xterm`, not in `make evil` |
| `make keys` | what mwt sends for keys and the mouse, against `mwt.info`, under headless sway |
| `make bell` | BEL marks the window urgent without the focus, once, under headless sway |
| `make wayland` | what mwt asks of the compositor and answers it, from its Wayland log, also with a compositor or a libwayland that fails it (`tests/wayland.py`), under headless sway |
| `make pixel` | what mwt draws, by screenshot, and synchronized output (mode 2026), what waits within its hold made ten seconds (`tests/slowtimer.c`), under headless sway |
| `make mouse` | the mouse modes, under headless sway |
| `make keyboard` | dead keys, Compose and key repeat, under headless sway |
| `make emacs` | what Emacs reads for keys with the README's lines, modifyOtherKeys among them (RULES.md INPUT34), under headless sway; needs emacs |
| `make vim` | what Vim, with the README's line, and Neovim read for keys at modifyOtherKeys level 2 (RULES.md INPUT35), under headless sway; needs vim and nvim |
| `make test` | black-box tests under headless sway (`tests/run.sh`) |
| `make width` | where mwt and bash, vim or tmux count widths differently, under headless sway; needs vim and tmux; fails on a `GAP` |
| `make esctest` | esctest in `mwt-esctest`, a report; most failures are by design (CAVEATS.md); needs sway and python3 |
| `make evil` | all tests plus adversarial cases in Podman, also with sanitizers, most unit tests under MemorySanitizer too (`msan`); the timing cases first and alone, then four containers at once (`EVIL_JOBS=1` for one, in order); `tests/container.sh SECTION...` runs sections of `tests/container-run.sh` |
| `make fonts` | fallback faces, styles, box drawing, a `.ttc`, glyphs out of memory and a font's size in a locale with a decimal comma, in an image with more fonts, in Podman (`tests/fonts-run.sh`) |
| `make oldwayland` | the title floods against libwayland 1.22 (Ubuntu 24.04) in Podman |
| `make bench` | the VT core of the working tree against `main` (`BASE`), from memory, as RESIZE.md M1 says (`tests/bench.py`); about half a minute; fails for a load slower by `LIMIT` (3) % or more |
| `make irefs` | the instructions the VT core runs for `make bench`'s loads and two with a selection being dragged, `BASE` (`main`) against the working tree, under valgrind in the `make evil` container: whether a loss is more work; about a minute; measures only |
| `make profile` | where mwt spends its time, in the `make evil` container; `PROFILE_WORK` picks loads (`tests/profile-run.sh`); about 3 minutes; measures only |
| `make gles` | `make pixel` and `tests/redraw.py` with each frame against a full redraw, under sway's gles2 renderer on the GPU, which lets go of a buffer at once: the one-buffer path `make evil` never takes; needs `/dev/dri/renderD128` |
| `make redraw` | random scenes of output, resizes, zooms, selections and the view scrolled back, each frame against a full redraw (`tests/redraw.py`), and every way a frame comes to its picture taken (RULES.md CHECK11), under headless sway in Podman; `REDRAW_SECONDS` (120) and `REDRAW_SEED` (random, printed); also in `make evil`, where they go into the container, and in `make gles` |
| `make terms` | mwt against foot, Alacritty, kitty, xterm, urxvt and st: throughput and CPU in daily use, in Podman, with the GPU where there is one (docs/PERFORMANCE.md); about 40 minutes; measures only |
| `make install`, `make uninstall` | the user's |

CI (`.github/workflows/check.yml`) runs a `-Werror` build, `make analyze`, `make check`,
`make terminfo`, `make replay` and `make xterm` with GCC, the build and `make check` again with clang,
and the sections `test`, `headless` and `redraw` of `make evil` in its image, with docker
(`PODMAN=docker tests/container.sh test headless redraw`) and mwc checked out beside mwt,
at the commit of `tests/mwc.commit`. A branch pushed as `evil/NAME` also runs the rest of
`make evil`, `make fonts`, `make oldwayland` and `make irefs`, with podman
(`.github/workflows/evil.yml`); `make bench` and `make gles` stay at home.
`make fuzz` runs there only when started by hand (`.github/workflows/fuzz.yml`: Actions,
fuzz, "Run workflow", with the harness and the minutes), on GitHub's machine.

`tests/vt100` and `tests/esctest` are fetched, not kept: the first has no clear license,
esctest is GPL. The containers have no network, so fetch on the host first with
`tests/replay.sh --fetch` and `tests/esctest.sh --fetch`.

`perf` is blocked on the host (`kernel.perf_event_paranoid=4`); `make profile` with
`tests/profsampler.c` stands in. Leave the sysctl alone.


## Structure

| File | |
|---|---|
| `vt.c`, `vt.h`, `vt_priv.h` | parser after Paul Williams' DEC state machine, grid, scrollback; no Wayland, so testable headless; what it keeps is in `vt_priv.h`, for `vt.c` and the tests that look inside |
| `compose.h` | the letters a base and a mark make, for `vt.c`; written by `tests/compose.py` |
| `font.c` | fontconfig and FreeType, four styles, fallback faces, glyph cache |
| `box.c` | what goes into a cell and is not the font's: box drawing and block elements (U+2500 to U+259F) and the DEC scan lines (U+23BA to U+23BD) drawn to fill it, the box for a character no font has, where a fallback face's glyph goes; no FreeType |
| `mwt.c` | the globals, what a key or a button asks for, pty, event loop |
| `draw.c`, `draw.h`, `draw_priv.h` | the pictures of the window in memory: a frame drawn from the VT core, the selection and the font, the rows the picture shown has, two pictures kept alike, a block moved in its pool; damage and the wl_buffer of a scroll through callbacks; no Wayland; what it keeps is in `draw_priv.h`, for `draw.c` and the tests that look inside |
| `input.c` | what keys and the mouse send: xkbcommon with Compose, shortcuts, mouse reports; no Wayland |
| `keyboard.c`, `keyboard.h`, `keyboard_priv.h` | the keyboard at the window: its keymap and modifiers, the focus, the repeat of a key held; xkbcommon, no Wayland, callbacks to `mwt.c`; the keymap and what is held are in `keyboard_priv.h`, for `keyboard.c` and `test_keyboard` |
| `pointer.c`, `pointer.h`, `pointer_priv.h` | what the pointer over the window does: whose a button, a move and a step of the wheel are, the drag that scrolls the view, what is held as it leaves; no Wayland, callbacks to `mwt.c`; where it is and what it holds is in `pointer_priv.h`, for `pointer.c` and `test_pointer` |
| `paste.c` | what a paste becomes: UTF-8 checks, decoding, the control filter, the brackets; the clipboard's types |
| `clip.c`, `clip.h`, `clip_priv.h` | copies and pastes on their way through pipes, fed from the event loop: up to 16 readers of what is copied, one paste read a turn at a time; no Wayland; what is under way is in `clip_priv.h`, for `clip.c` and `test_clip` |
| `options.c`, `options.h` | the command line; its tests are `tests/args.sh` |
| `fail.c`, `fail.h` | what mwt says of itself on stderr and how it ends where it cannot go on; for `mwt.c`, `options.c` and the modules that speak Wayland |
| `window.c`, `window.h` | the window at the compositor: xdg-shell, xdg-decoration, xdg-activation, mwc's size grid, the title, the frame callback and the commit; its tests are `tests/window.py`, `tests/display.py` and `tests/wayland.py` |
| `seat.c`, `seat.h` | the seat: its keyboard and pointer as they come and go, their events handed to `keyboard.c` and `pointer.c`, the image of the pointer; its tests are `tests/seat.py`, `tests/window.py` and `tests/wayland.py` |
| `buffers.c`, `buffers.h` | the memory of the window's two pictures: a pool each, shared through wl_shm, and the wl_buffer in it, moved on by a scroll; its tests are `tests/display.py`, `tests/window.py`, `tests/wayland.py` and `tests/pixel.py` |
| `board.c`, `board.h` | the clipboard and the primary selection at the compositor: their devices, the source of what mwt copied, the offers of other clients; Wayland, nothing of the terminal; its tests are `tests/seat.py` and `tests/wayland.py` |
| `sel.c`, `sel.h`, `sel_priv.h` | the selection over the VT core's lines: words, lines, clicks, drags, its text; what it keeps is in `sel_priv.h`, for `sel.c` and the tests that look inside |
| `shell.c`, `shell.h`, `shell_priv.h` | the shell on its pty: what waits to be written, its output read in turns, the paste dropped for a signal; spawn, reap, hang up; what waits and the child are in `shell_priv.h`, for `shell.c` and `test_shell` |
| `cells.c`, `cells.h` | the window's cells: the font at its size, a cell of it in pixels, a zoom, the window's size and its grid in cells, the pixels the program is told; no Wayland, nothing of the terminal; `mwt.c` and what draws read it, it alone sets it |
| `util.c` | what the others need and is no module's own: `-g`, the window's size and its grid, a zoom's step, whether there is a terminfo entry, `-T` and `-a`, a buffer's pool and a scroll in it, timers (util.h) |
| `frame.c`, `frame.h`, `frame_priv.h` | when a frame goes out and in which of the window's two buffers, its frame callback and a configure waited for, what synchronized output holds back and its timer; the buffer's memory, the commit and the timerfd through callbacks to `show.c`; no Wayland; what it keeps is in `frame_priv.h`, for `frame.c` and the tests that look inside |
| `show.c`, `show.h` | the window's picture from the cells to the compositor: joins `draw.c`, `frame.c`, `buffers.c` and `window.c`, with the colors it is drawn in and the timer of synchronized output; Wayland by those two; its tests are `tests/display.py`, `tests/window.py`, `tests/wayland.py` and `tests/redraw.py` |
| `term.c`, `term.h` | what output of the program does to the window: the terminal written, the selection moved or ended with its lines, the picture drawn that ends amid output, the frame told; over `vt.c`, `sel.c`, `draw.c` and `frame.c`, no Wayland, keeps nothing |
| `look.c` | what a cell looks like: the palette, its colors, reverse, the selection, dim, readable text and the contrast of colors, its style and lines, the cursor's shape and color on it; no Wayland, no FreeType |
| `protocols/` | `mwc-size-grid-v1.xml`, a copy of mwc's own protocol; `make evil` checks it against mwc's (`grid_protocol` in `tests/evil-mwc.sh`) |
| `mwt.info` | terminfo; declares only what `vt.c` really does |
| `config.h`, `version.h` | defaults; the version for `-v` and XTVERSION, with the commit from `build/gitversion.h` (the Makefile) |
| `test_vt.c`, `test_look.c`, `test_input.c`, `test_keyboard.c`, `test_pointer.c`, `test_paste.c`, `test_clip.c`, `test_sel.c`, `test_shell.c`, `test_util.c`, `test_cells.c`, `test_box.c`, `test_frame.c`, `test_term.c`, `test_draw.c` | unit tests, one a module; `test_vt`, `test_paste`, `test_clip`, `test_sel` and `test_draw` fail each allocation once through `--wrap`, `test_draw` draws in `tests/drawsim.h`, the window without a compositor, and with `test_frame` and `test_term` in the font of `tests/simfont.h` |
| `test_resize.c` | `vt_resize()` against a model of the rules in `docs/RESIZE.md`, written from the rules, on random states |
| `tests/replay.c` | plays recordings whole, byte by byte, in chunks and with resizes; the first three must end the same |
| `tests/fuzz_vt.c` | libFuzzer harness; built with `-DFUZZ_STANDALONE` it is `fuzz_regress`. How to keep a finding: its head |
| `tests/fuzz_sel.c`, `tests/selsame.h` | libFuzzer harness for `sel.c` over the VT core, as `term.c` uses them; `-DFUZZ_STANDALONE` makes `fuzz_sel_regress`; the header compares two selections, for `test_sel` too |
| `tests/fuzz_draw.c`, `tests/drawsim.h` | libFuzzer harness for `draw.c`, `frame.c` and `term.c` in the window `test_draw` draws in; `-DFUZZ_STANDALONE` makes `fuzz_draw_regress`, with `-v` it says each command of a scene; `tests/fuzz_draw.dict` has the commands |
| `tests/` | black-box and adversarial tests, from the mt project; `tests/lib.sh` for the shell ones (directory, sway, its config, the screen read back, the states a step waits for), `tests/mwtlib.py` for the Python ones, `tests/swaytree.py` for both |

Every other module gets at the terminal through the functions in `vt.h` (RULES.md
VT32, VT44, VT48), and `mwt.c` at the drawing through those in `draw.h` (DRAW9), at
the frames through those in `frame.h`, at the selection through those in `sel.h`, at
the shell through those in `shell.h`, at the keyboard through those in `keyboard.h`,
at the pointer through those in `pointer.h` and at the copies and pastes under way
through those in `clip.h`: `struct vt`, `struct draw`, `struct frame`, `struct sel`,
`struct keyboard`, `struct pointer`, `struct out`, `struct child` and `struct clip`
are defined in `X_priv.h` of their module alone, which only its `X.c` and tests
include (CHECK8).

Only rows that look otherwise than when they were drawn last are drawn, and a frame
without one goes out not at all (DRAW3). A block that moved up is not drawn anew: the
whole picture starts further on in its pool, or the block is copied (DRAW4; util.h
UTIL6, UTIL8). With two buffers the one drawn in first gets the rows it lacks from the
one shown. Output follows frame callbacks (MWT4). A buffer of another size than the one
shown goes once the compositor lets go of it (FRAME8).

A compositor that draws with GL lets go of a buffer at once and gets the same one again;
sway's pixman renderer, which `make evil` runs under, holds the one shown:
`make gles` is for the first. A build with `-DMWT_CHECK_REDRAW` compares each frame with
a full redraw (CHECK11); `make evil` runs `make pixel` and `tests/redraw.py` with it.


## Rules

- Code never guesses. What the headless modules promise is in `docs/RULES.md` or
  their headers (RULES.md 2; `tests/rule_names.py -l` lists it all), what
  `vt_resize()` does in `docs/RESIZE.md`: each rule named at its code and
  in a test. A test holds only what a rule says; where none says what is right, the rule goes to section 4 of RULES.md or RESIZE.md as a question first.
- A fix comes with a test. Every new test has failed once: break the code it
  holds, or take the fix out, see it fail, put the code back.
- US spelling in code, comments and documents: color, gray, center, behavior. Names
  that others gave stay, as Wayland's `cancelled`.
- `mwt.info` promises nothing `vt.c` doesn't do; `make terminfo` and `make keys` check
  it.
- A fuzz finding stays in `tests/fuzz-regress` (`tests/fuzz-sel-regress`, `tests/fuzz-draw-regress`) after its fix.
- A change to what the VT core does for each character, line feed or line into
  the history (`put()`, `scroll_up()`, `push_hist()`, the resize) or to the
  drawing is measured against `main` before its commit: `make bench`, for the
  drawing `make profile`. A load slower by 3 % or more, which `make bench`
  fails for (`LIMIT`, as printed), goes to the user with its numbers first. A
  smaller loss the same at all four offsets is named in the report, though
  `make bench` passes, with the instructions counted beside it (`make irefs`):
  the same count or a lower one says the loss is not more work. Neither is a reason for an
  attribute or a hint on the code (`HOT` is the one there is, RESIZE.md M1).
  Tests do not show it: a change that passed them made a scrolling
  region 10 % slower.
