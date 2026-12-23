# mwt

Project rules. The rules for all C projects, mwc as their reference, are in the global
CLAUDE.md.


## Build and test

The host has no sway, grim, wtype or clang; what needs them runs in Podman. The tests
under sway need the image's sway (Arch); sway 1.9 takes vinput's devices off the seat at
any `swaymsg seat` command, which they no longer work around. Tests that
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
| `make check` | `test_vt`, `test_look`, `test_input`, `test_paste`, `test_sel`, `test_shell`, `test_util`, `test_box`, `test_draw`, `test_resize` and the kept fuzz findings in `tests/fuzz-regress` and `tests/fuzz-sel-regress` and the scenes in `tests/fuzz-draw-regress`, under ASan and UBSan, mwt's command line (`tests/args.sh`), that `compose.h` is what Unicode gives (`tests/compose.py`, which writes it), that no rule is named that RULES.md, RESIZE.md and the headers do not have, and none stands twice (RULES.md CHECK1, `tests/rule_names.py`), which modules `make mutants` takes for a change, that a UI mutant runs its own mwt and where a mutant has its place (`tests/mutants_select.py`), what `tests/container.sh` hands to the container and which of mwc's sources each script that runs one mounts: the commit asked for, whole, readable by others and gone after, or with `MWC_COMMIT=worktree` `MWC_DIR` as it is and left so (`tests/container_env.sh`), and the user's CPPFLAGS, CFLAGS and LDFLAGS in each line building mwt (`tests/buildflags.sh`), headless |
| `make analyze` | GCC's static analyzer (`-fanalyzer`) over each module, a finding fails; a quarter of a minute |
| `make replay` | about 290 recorded VT100 animations and ANSI files through the VT core; `REPORT=1` lists what mwt lacks |
| `make fuzz` | libFuzzer on the VT core, `FUZZ_TIME` seconds (600); `FUZZ=sel` on the selection over it (`tests/fuzz_sel.c`): the same however output falls into reads, no text it did not hold, at sizes and with resizes from the input, no run over five seconds; `FUZZ=draw` on the drawing (`tests/fuzz_draw.c`): scenes of output, frames, pictures held and let go of, configures, grids, cells, selections and the view, each frame and what a compositor shows of it against a full redraw (RULES.md CHECK12); clang on the host or the `make evil` container |
| `make mutants` | each change in `tests/mutants.json` to a headless module must fail that module's tests: each named by the rule it breaks: in `vt.c` one of RESIZE.md or of RULES.md 2.9 (`VT`), against `test_vt`, `test_resize` or `fuzz_regress`; in the others one of RULES.md, in `draw.c` against `test_draw`; only the modules changed since the branch left `main`, as `make evil` does, `ALL=1` all of them, about 7 minutes; each built from the objects of all tests built once, a test ended at its first `FAIL` line |
| `make mutants-ui` | each change to `mwt.c` in `tests/mutants-ui.json`, or to another module where only a compositor shows it, must fail the black-box test it names (bell, keys, mouse, pixel, keyboard, wayland, redraw, `tests/run.sh`, `tests/args.sh`, `tests/evil-mwc.sh` under mwc), each first passing without a change; a mutant's test ends at its first failed check (`MWT_FAIL_FAST`); only those a change touches (`ui_selected` in `tests/mutants.py`: new entries, their line in `mwt.c`, their test, all for the harness), `ALL=1` all of them, four at once, about 7 minutes; in the image of `make evil` |
| `make terminfo` | each capability of `mwt.info` against the VT core; python3 and ncurses |
| `make programs` | what bash, fish, zsh and `less -X` draw after a resize, bash and zsh with their prompt marked (OSC 133) too, on a pty behind the VT core (`tests/vtpty.c`, `tests/programs.py`), for every way a window changes: no prompt more, no row drawn over, the history's lines kept and with a marked prompt those above it, the next command runs (RESIZE.md A12); a program not installed is left out; six minutes; in `make evil` with `headless` |
| `make xterm` | the VT core against xterm under Xvfb (`tests/xterm.py`): `XTERM_CASES` (3000) random cases out of the sequences mwt has, the screen, the cursor, the region, the modes, the character sets, the tab stops and the answers to queries the same after each; a difference is cut down to the sequences that make it and printed for `printf`; what differs for a reason is in `KNOWN` there, made with xterm 390; `XTERM_SEED` (random, printed) for the same cases again; under a minute; needs xterm and Xvfb, or `tests/container.sh xterm`, not in `make evil` |
| `make keys` | what mwt sends for keys and the mouse, against `mwt.info`, under headless sway |
| `make bell` | BEL marks the window urgent without the focus, once, under headless sway |
| `make wayland` | a hidden window's configure, the min size, long `-T` and `-a`, from mwt's Wayland log; the start token kept from the shell; a signal with a handler while mwt waits (`tests/sighandler.c`); the protocol versions mwt needs, offered lower by `tests/oldglobals.c`; libwayland without memory for an object (`tests/failproxy.c`), each said once, for a seat that comes after one that went again (`tests/reseat.c`, RULES.md MWT1); a frame that is due while the compositor holds both buffers, begun and not drawn (`tests/holdrelease.c`, RULES.md DRAW3); synchronized output with a configure, its hold made ten seconds (`tests/slowtimer.c`), also of a new size (`tests/holdframe.c`), and before the first picture with a configure that comes late (`tests/lateconfigure.c`), and without a timer or with one that cannot be set (`tests/failtimerfd.c`, RULES.md MWT2), under headless sway |
| `make pixel` | what mwt draws, by screenshot, and synchronized output (mode 2026), what waits within its hold made ten seconds (`tests/slowtimer.c`), under headless sway |
| `make mouse` | the mouse modes, under headless sway |
| `make keyboard` | dead keys, Compose and key repeat, under headless sway |
| `make emacs` | what Emacs reads for keys with the README's lines, modifyOtherKeys among them (RULES.md INPUT34), under headless sway; needs emacs |
| `make vim` | what Vim, with the README's line, and Neovim read for keys at modifyOtherKeys level 2 (RULES.md INPUT35), under headless sway; needs vim and nvim |
| `make test` | black-box tests under headless sway (`tests/run.sh`) |
| `make width` | where mwt and bash, vim or tmux count widths differently |
| `make esctest` | esctest in `mwt-esctest`, a report; most failures are by design (CAVEATS.md) |
| `make evil` | all tests plus adversarial cases in Podman, also with sanitizers, the unit tests but `test_input` and the kept fuzz findings under MemorySanitizer (`msan`), and the mutants of the modules changed since `main` (about 16 minutes with all of them, `ALL=1`; the shard of headless, redraw and esctest is the longest): the timing cases first and alone, then the rest in four containers at once (`EVIL_JOBS=1` for one, in order), each section with its time; `tests/container.sh SECTION...` runs sections of `tests/container-run.sh` |
| `make fonts` | fallback faces, styles, box drawing, a `.ttc` and glyphs out of memory (`font_oom`, `font_ftmem`, `font_cache`, `font_lookup`, `font_style`, `font_ttc`, `font_fallback`) in an image with more fonts; a font's size in a locale with a decimal comma (`tests/comma.py`, util.h UTIL16), there as its fontconfig (2.17) reads such a size wrong where 2.18 does not |
| `make oldwayland` | the title floods against libwayland 1.22 (Ubuntu 24.04) in Podman |
| `make bench` | the VT core of the working tree against `main` (`BASE`), from memory, on ASCII, seq, SGR, a scrolling region, CJK, the alternate screen scrolling and IL and DL in turn, at four code offsets as RESIZE.md M1 says (`tests/bench.py`); about half a minute; fails for a load slower by `LIMIT` (3) % or more |
| `make irefs` | the instructions the VT core runs for `make bench`'s loads, `BASE` (`main`) against the working tree, counted by valgrind's cachegrind in the `make evil` container: the same count or a lower one says a loss is not more work; about a minute; measures only |
| `make profile` | where mwt spends its time, in the `make evil` container, among others at 60 Hz with the whole screen new (`full`), the same screen again (`same`) and a region scrolled as Emacs does with its mode line (`region`); measures only |
| `make gles` | `make pixel` and `tests/redraw.py` with each frame against a full redraw, under sway's gles2 renderer on the GPU, which lets go of a buffer at once: the one-buffer path `make evil` never takes; needs `/dev/dri/renderD128` |
| `make redraw` | a window made smaller with the pointer while output comes, random scenes of output, resizes, zooms, selections and the view scrolled back, each frame against a full redraw (`-DMWT_CHECK_REDRAW`, `tests/redraw.py`), and each way a frame comes to its picture taken by a scene (`enum way` in `draw.h`, `WANT` in `tests/redraw.py`), under headless sway in Podman; `REDRAW_SECONDS` (120) and `REDRAW_SEED`, the first scene (random, printed), also in `make evil`, where `ALL`, `MUTANTS_JOBS`, `MUTANTS_BASE` and they go into the container, and in `make gles` |
| `make terms` | mwt against foot, Alacritty, kitty, xterm, urxvt and st: throughput and CPU in daily use, with the GPU where there is one (docs/PERFORMANCE.md); measures only |
| `make install`, `make uninstall` | the user's |

CI (`.github/workflows/check.yml`) runs a `-Werror` build, `make analyze`, `make check`,
`make terminfo`, `make replay` and `make xterm` with GCC, the build and `make check` again with clang,
and the sections `headless` and `redraw` of `make evil` in its image, with docker
(`PODMAN=docker tests/container.sh headless redraw`) and mwc checked out beside mwt,
at the commit of `tests/mwc.commit`.

`tests/vt100` and `tests/esctest` are fetched, not kept: the first has no clear license,
esctest is GPL. The containers have no network, so fetch on the host first with
`tests/replay.sh --fetch` and `tests/esctest.sh --fetch`.

`perf` is blocked on the host (`kernel.perf_event_paranoid=4`); `make profile` with
`tests/profsampler.c` stands in. Leave the sysctl alone.


## Structure

| File | |
|---|---|
| `vt.c`, `vt.h` | parser after Paul Williams' DEC state machine, grid, scrollback; no Wayland, so testable headless |
| `compose.h` | the letters a base and a mark make, for `vt.c`; written by `tests/compose.py` |
| `font.c` | fontconfig and FreeType, four styles, fallback faces, glyph cache |
| `box.c` | box drawing and block elements (U+2500 to U+259F) and the DEC scan lines (U+23BA to U+23BD) drawn to fill the cell; no FreeType |
| `mwt.c` | Wayland (xdg-shell, xdg-decoration, xdg-activation, wl_shm, data device, primary selection, mwc's size grid), keyboard and pointer events, pty, event loop; of a frame the buffer it is drawn in, its pool and wl_buffer, and the commit |
| `draw.c`, `draw.h` | the pictures of the window in memory: a frame drawn from the VT core, the selection and the font, the rows the picture shown has, two pictures kept alike, a block moved in its pool; damage and the wl_buffer of a scroll through callbacks; no Wayland |
| `input.c` | what keys and the mouse send: xkbcommon with Compose, shortcuts, mouse reports; no Wayland |
| `paste.c` | what a paste becomes: UTF-8 checks, decoding, the control filter, the brackets; the clipboard's types |
| `sel.c` | the selection over the VT core's lines: words, lines, clicks, drags, its text |
| `shell.c` | the shell on its pty: what waits to be written, its output read in turns, the paste dropped for a signal; spawn, reap, hang up |
| `util.c` | `-g`, the first size within the compositor's bounds, cutting `-T` and `-a`, the token mwt was started with, the mouse pointer's size, the size of a buffer's pool, where a scroll starts the picture in it and when the whole picture moves, the timer of synchronized output and whether a read holds a newer whole picture (`sync_newer()`) |
| `look.c` | what a cell looks like: the palette, its colors, reverse, the selection, dim, readable text and the contrast of colors, its style and lines, the cursor's shape and color on it; no Wayland, no FreeType |
| `protocols/` | `mwc-size-grid-v1.xml`, a copy of mwc's own protocol; `make evil` checks it against mwc's (`grid_protocol` in `tests/evil-mwc.sh`) |
| `mwt.info` | terminfo; declares only what `vt.c` really does |
| `config.h`, `version.h` | defaults; the version for `-v` and XTVERSION, with the commit from `build/gitversion.h` (the Makefile) |
| `test_vt.c`, `test_look.c`, `test_input.c`, `test_paste.c`, `test_sel.c`, `test_shell.c`, `test_util.c`, `test_box.c`, `test_draw.c` | unit tests; `test_vt`, `test_paste` and `test_sel` fail each allocation once through `--wrap`, `test_input` compiles keymaps from layout names, `test_shell` runs real ptys, pipes and processes, `test_util` checks UTIL21 against the VT core, `test_draw` draws in `tests/drawsim.h`, the window without a compositor: two pictures, what a compositor holds of them and shows, a font made from code points; each frame and what a compositor shows of it against a full redraw (RULES.md DRAW1, DRAW2), a row's pixels, each allocation of `draw.c` failed, every way a frame comes to its picture (CHECK11) |
| `test_resize.c` | `vt_resize()` against a model of the rules in `docs/RESIZE.md`, written from the rules, on random states |
| `tests/replay.c` | plays recordings whole, byte by byte, in chunks and with resizes; the first three must end the same |
| `tests/fuzz_vt.c` | libFuzzer harness; built with `-DFUZZ_STANDALONE` it is `fuzz_regress`. How to keep a finding: its head |
| `tests/fuzz_sel.c` | libFuzzer harness for `sel.c` over the VT core, as `read_pty()` uses them; `-DFUZZ_STANDALONE` makes `fuzz_sel_regress` |
| `tests/fuzz_draw.c`, `tests/drawsim.h` | libFuzzer harness for `draw.c` in the window without a compositor that `test_draw` draws in; `-DFUZZ_STANDALONE` makes `fuzz_draw_regress`, which says the ways its scenes take and with `-v` each command of a scene; `tests/fuzz_draw.dict` has the commands |
| `tests/` | black-box and adversarial tests, from the mt project; `tests/lib.sh` for the shell ones (directory, sway, its config, the screen read back, the states a step waits for), `tests/mwtlib.py` for the Python ones, `tests/swaytree.py` for both |

What draws takes the VT core's marks through `vt_mark()`, `vt_marked()`,
`vt_drawn()`, `vt_shift()` and the functions beside them in `vt.h` (RULES.md
VT44), not by `vt.dirty` and `vt.shift_n`, and absolute lines through
`vt_view_abs()` and `vt_screen_abs()` (VT32), not by `vt.scrolled`; `mwt.c`, `draw.c`
and `sel.c` poison the names (RULES.md CHECK8).
Only changed rows are drawn, and of those only the ones that look otherwise than
when they were drawn last: their cells, the cursor, the selection on
them (`row_shown()`); a frame where none does goes out not at all. Rows that only
moved up as a block (`vt.shift_n`) are not drawn: the whole screen moves by starting the picture further on in its
buffer's pool, in a wl_buffer at that offset, and is copied only at the pool's end
(`buffer_scroll()`); so does a scroll region that keeps many rows, and the few
rows outside it are drawn anew (`move_whole()`); another region is moved by a
memmove. With double buffering,
rows that differ from the buffer shown last are copied first, after the same
move. A compositor that draws with GL lets go of a buffer at once and gets the
same one again: it scrolls in place, and the other takes the whole picture
should it be used. sway's pixman renderer, which `make evil` runs under, holds the
buffer shown; `make gles` runs `make pixel` under its gles2 renderer for that path. Output follows frame callbacks. A build with
`-DMWT_CHECK_REDRAW` compares each frame with a full redraw and says each way a
frame comes to its picture the first time it is taken; `make evil` runs `make
pixel` and `tests/redraw.py` with it, which asks for every way.


## Rules

- Code never guesses. What the headless modules promise is in `docs/RULES.md` or
  their headers (RULES.md 2; `tests/rule_names.py -l` lists it all), what
  `vt_resize()` does in `docs/RESIZE.md`: each rule named at its code, in a
  test and in a mutant. A test holds only what a rule says; where none says what
  is right, the rule goes to section 4 of RULES.md or RESIZE.md as a question first.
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
  Tests and mutants do not show it: a change that passed them made a scrolling
  region 10 % slower.
