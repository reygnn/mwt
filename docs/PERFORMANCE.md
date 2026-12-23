# Performance

mwt against other terminals, measured 2026-12-19 with `make terms` (`tests/terms.sh`).

## Setup

| | |
|---|---|
| CPU | Intel Core i5-1135G7, 4 cores, 8 threads |
| GPU | Intel Iris Xe (the CPU's), through `/dev/dri/renderD128` |
| Host | Arch Linux, kernel 7.3.9 |
| Container | Podman 6.2.1, Arch Linux, no network |
| Compositor | sway 1.12, wlroots 0.20.3, headless backend, gles2 renderer |
| GL | Mesa 26.3.2 |
| X11 clients | Xwayland 26.1.0 |
| Output | 1920x1080, scale 1 |
| Font | DejaVu Sans Mono 10 (ttf-dejavu 2.37) in every terminal; CJK from WenQuanYi Zen Hei (wqy-zenhei 0.9.45) by fallback |
| Window | tiled over the whole output: 239x63 cells (foot, Alacritty and kitty 240x63, urxvt 211x63) |

| Terminal | Version | Draws with |
|---|---|---|
| mwt | of 2026-12-19 (5c38df6) | CPU, wl_shm |
| foot | 1.28.0 | CPU, wl_shm, render threads |
| Alacritty | 0.17.0 | OpenGL, on the GPU (render node open) |
| kitty | 0.51.1 | OpenGL, on the GPU (render node open) |
| xterm | 414 | X11, through Xwayland |
| urxvt | rxvt-unicode 9.32 | X11, through Xwayland |
| st | 0.9.3, built from its tag | X11, through Xwayland |

mwt built with gcc 16.2.1, `-O2`.

## Throughput

`cat` of 100 MB in the terminal; MB/s as `cat` sees it, from its start to its end. The
loads are those of `make profile` (`tests/profgen.py`). Median of 3 runs.

| Load | |
|---|---|
| text | lines of 190 ASCII characters |
| sgr | lines of 30 runs of 5 characters, each in another 256-color foreground |
| cjk | lines of 95 CJK characters |
| yes | `y` and a line feed |
| seq | numbers, one a line |
| screen | on the alternate screen, 55 rows of 200 characters at a time, each after a cursor address: 73 % of the cells at 239x63 |

| Terminal | text | sgr | cjk | yes | seq | screen |
|---|---|---|---|---|---|---|
| mwt | 119.5 | 141.3 | 170.2 | 8.8 | 30.7 | 155.0 |
| mwt, again | 123.5 | 143.6 | 177.6 | 8.4 | 30.5 | 164.7 |
| foot | 163.9 | 192.0 | 83.4 | 10.7 | 35.1 | 216.6 |
| Alacritty | 97.9 | 118.6 | 118.4 | 10.8 | 39.6 | 138.0 |
| kitty | 99.7 | 88.6 | 94.0 | 2.0 | 7.9 | 225.9 |
| xterm | 38.3 | 43.5 | 45.4 | 1.5 | 5.5 | 25.0 |
| urxvt | 88.4 | 47.0 | – | 10.3 | 39.6 | 117.2 |
| st | 51.0 | 52.0 | 76.5 | 2.8 | 9.7 | 62.7 |

- urxvt did not get through 100 MB of cjk in 3 minutes.
- Throughput is the time until `cat` ends: what a terminal leaves to Xwayland or sway
  counts where the terminal waits for it, and its CPU does not.
- mwt and mwt again are the same code, built twice in one run: 1 to 6 % apart, 6 % in
  screen (2026-12-19); 1 to 3 % and 9 % in cjk on 2026-12-14, on 2026-12-12 8 % in sgr
  and 45 % in yes. The same build differs
  between runs by up to 6 % (text) and 15 % (sgr) (2026-11-28).
  Against 2026-12-14 (5a743c9), mwt of 5c38df6, with synchronized output, is within
  that spread on every load. Against 2026-12-12 (841cc0e), 5a743c9 was too.
  In a run of 2026-12-19 the branch of synchronized output against main before it was
  6.7 % behind in sgr, 3 % in seq and cjk, ahead in text, yes and screen. Over 60
  layouts of the VT core, random padding before each of its functions rather than
  `make bench`'s offsets of all of it (RESIZE.md M1), its cost is 1.2 % in seq and
  none in sgr.
  In three runs of 2026-12-12, mwt before 841cc0e and after differed by up to 10 %
  either way (cjk), within the spread.
  A build with the same VT core and a shorter `mwt.c` passed cjk 6 to 10 % slower in
  runs of 9, and the other loads within the spread: where the code lies moves cjk most
  (`make bench`).
- Marks that go into a letter (RULES.md VT47) cost the VT core time where text has
  them. The first form looked each letter up linearly, at every mark and every cell
  copied: file names as a Mac writes them ran at 17 MB/s against 129 with the marks
  dropped, Vietnamese with two marks a letter at 5 against 112. Looked up by halves
  in a second table, 94 and 58 (2026-12-21, one shared machine, best of three).
  `make bench` has the load `nfd` since; the other loads run the same instructions as
  before (`make irefs`), `nfd` 16 % more than with the marks dropped.
- The pty alone, without a terminal, passes yes at 12.6 MB/s and seq at 38 MB/s
  (2026-11-28).
- mwt pauses 50 µs after a read of less than 1 KiB (`READ_PAUSE_US`): with yes and seq
  that halves its CPU, and they end 25 to 35 % later.

## Daily use

The paced loads of `make profile` (`tests/profpaced.py`) for 8 s at 60 Hz: cell, one cell
a frame; scroll, one line a frame; full, the whole screen a frame. CPU of the terminal's
process, all its threads, of sway and of Xwayland meanwhile
(`/proc/PID/task/*/schedstat`), % of one core.

| Terminal | cell | scroll | full |
|---|---|---|---|
| mwt | 1.0 % | 1.7 % | 29.8 % |
| foot | 2.6 % | 6.0 % | 228.7 % |
| Alacritty | 7.6 % | 11.3 % | 18.0 % |
| kitty | 3.8 % | 4.2 % | 39.9 % |
| xterm | 0.7 % | 1.3 % | 11.0 % |
| urxvt | 0.9 % | 4.5 % | 9.5 % |
| st | 1.0 % | 4.7 % | 9.3 % |

| Terminal | sway: cell | sway: scroll | sway: full | Xwayland: cell | Xwayland: scroll | Xwayland: full |
|---|---|---|---|---|---|---|
| mwt | 1.9 % | 7.4 % | 7.3 % | – | – | – |
| foot | 2.0 % | 7.5 % | 7.7 % | – | – | – |
| Alacritty | 1.2 % | 1.2 % | 1.2 % | – | – | – |
| kitty | 1.3 % | 1.3 % | 1.1 % | – | – | – |
| xterm | 1.2 % | 1.2 % | 1.1 % | 2.5 % | 3.7 % | 13.4 % |
| urxvt | 1.3 % | 1.2 % | 1.1 % | 2.8 % | 15.7 % | 19.8 % |
| st | 1.2 % | 1.2 % | 1.1 % | 2.6 % | 10.2 % | 12.6 % |

sway uploads a wl_shm buffer to the GPU: mwt and foot cost it more than the terminals
that draw with OpenGL or through Xwayland.

In each load each terminal took all 480 updates in time. Frames committed (WAYLAND_DEBUG,
in a second run; a few at the start included): mwt, foot and Alacritty 483 to 485 in each
load, kitty 985 to 1007. Not counted for xterm, urxvt and st, which are X11 clients.

emacs 31.1 `-nw -Q` on `vt.c` of the tree measured (2815 lines), keys from mwc's `vinput`: 390 characters typed; 400 C-n
with `scroll-conservatively` 101, the cursor at the bottom first, so that each scrolls a
line; 60 C-v. CPU a key, ms: of the terminal, and of it, sway and Xwayland together
(all), which counts what an X11 terminal leaves to Xwayland. sway's share includes the
keys, the same for each terminal.

| Terminal | type | line | page | all: type | all: line | all: page |
|---|---|---|---|---|---|---|
| mwt | 0.19 | 0.42 | 0.81 | 0.51 | 1.72 | 1.57 |
| foot | 0.48 | 0.96 | 4.76 | 0.79 | 2.25 | 5.68 |
| Alacritty | 1.61 | 2.55 | 3.11 | 1.91 | 2.84 | 3.46 |
| kitty | 0.63 | 0.92 | 1.27 | 0.88 | 1.21 | 1.56 |
| xterm | 0.18 | 0.31 | 0.70 | 0.79 | 1.35 | 2.50 |
| urxvt | 0.17 | 0.55 | 0.35 | 0.75 | 6.64 | 2.73 |
| st | 0.25 | 1.02 | 0.59 | 1.55 | 4.98 | 2.72 |

mwt's line and page rose from 0.39 and 0.70 ms (5a743c9, 2026-12-14) to 0.42 and 0.81
before synchronized output: main of b77c702 took 0.42 and 0.82 in a run of 2026-12-19
beside it, the branch 0.42 and 0.84. Most of it is the load: emacs opened vt.c of the
tree measured, 2500 lines then and 2815 now, and 48 of the 60 C-v move instead of 43.
Counted with cachegrind (emacs 29.3, sway 1.9), the longer file costs mwt 13 % more
instructions for page, the code since 5a743c9 2 to 3 %. Since then emacs opens the
same file in each run, `vt.c` and `mwt.c` of 5c38df6 (4968 lines): numbers before and
after that do not compare.

Until 2026-12-12 the keys came from wtype, which is not fit for it: each call is a new
keyboard with its own keymap, which a Wayland terminal compiles again (kitty's line was
8.16 ms), and xterm, urxvt and st got other keys than those sent (C-n and C-v as
Escape). Those numbers are gone.

On 2026-12-07 mwt's full rose when the look of a cell became a call into `look.c` for
each cell and pass; since then it is inline again: full 4.08 to 3.82 ms CPU a frame in
`make profile`. Against the build of 2026-11-28 in one run of `make terms`, full was
still 30.4 against 28.9 %: the underline of its own color and form and the rest of
`look.c`.

Ctrl+C from `vinput` while `yes` runs, until it has stopped, median of 5; and PSS after the
scroll load. mwt took 11 ms, 7 on 2026-12-14 and 11 on 2026-12-12: below that the terminals do not differ. With wtype,
until 2026-12-12, its start counted too (mwt 14 ms).

| Terminal | Ctrl+C | PSS |
|---|---|---|
| mwt | 11 ms | 14.8 MB |
| foot | 8 ms | 12.4 MB |
| Alacritty | 18 ms | 55.5 MB |
| kitty | 255 ms | 91.3 MB |
| xterm | over 6 s | 13.5 MB |
| urxvt | 10 ms | 15.2 MB |
| st | 3 ms | 6.8 MB |

## Limits

- Under gles2 sway lets go of a wl_shm buffer at once, so mwt draws in one buffer; under
  pixman, which `make evil` and `make profile` run under, it alternates between two.
  `make gles` runs `make pixel` under gles2 for that path.
- xterm, urxvt and st draw through Xwayland: its CPU is counted beside sway's, and in
  emacs' all; in throughput only as far as the terminal waits for it.
- Xwayland's PSS is not counted.
- Frames are counted from the client's commits, not from what sway shows.
- CPU a key is not latency.
- PSS counts the wl_shm pools, shared with sway, at half; GPU memory is not counted.
- A headless output and an integrated GPU: Alacritty and kitty may do better with a
  dedicated one.
- A word selected by a double click and still held is grown anew, whole, at each move of
  the pointer and after each turn of output read (RULES.md SEL22). One over a whole history
  of 1000 lines at 400 columns, as `base64 -w0` writes, costs about 2.5 ms each time
  (2026-12-18); a common word, and one that is let go, nothing to speak of.
