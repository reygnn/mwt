# Performance

mwt against other terminals, measured 2026-12-12 with `make terms` (`tests/terms.sh`).

## Setup

| | |
|---|---|
| CPU | Intel Core i5-1135G7, 4 cores, 8 threads |
| GPU | Intel Iris Xe (the CPU's), through `/dev/dri/renderD128` |
| Host | Arch Linux, kernel 7.3.8 |
| Container | Podman 6.2.1, Arch Linux, no network |
| Compositor | sway 1.12, wlroots 0.20.2, headless backend, gles2 renderer |
| GL | Mesa 26.3.1 |
| X11 clients | Xwayland 24.1.15 |
| Output | 1920x1080, scale 1 |
| Font | DejaVu Sans Mono 10 (ttf-dejavu 2.37) in every terminal; CJK from WenQuanYi Zen Hei (wqy-zenhei 0.9.45) by fallback |
| Window | tiled over the whole output: 239x63 cells (foot, Alacritty and kitty 240x63, urxvt 211x63) |

| Terminal | Version | Draws with |
|---|---|---|
| mwt | of 2026-12-12 (841cc0e) | CPU, wl_shm |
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
| mwt | 121.3 | 136.9 | 166.5 | 11.0 | 32.5 | 161.6 |
| mwt, again | 122.5 | 148.4 | 171.4 | 7.6 | 26.2 | 166.7 |
| foot | 166.9 | 190.9 | 84.6 | 10.6 | 34.2 | 231.1 |
| Alacritty | 100.5 | 117.8 | 114.9 | 10.3 | 37.9 | 143.3 |
| kitty | 101.7 | 89.1 | 94.0 | 2.1 | 7.8 | 222.0 |
| xterm | 39.7 | 41.9 | 48.7 | 1.6 | 5.7 | 25.0 |
| urxvt | 91.0 | 46.9 | – | 10.2 | 39.9 | 121.7 |
| st | 48.3 | 52.1 | 78.3 | 3.0 | 10.0 | 65.3 |

- urxvt did not get through 100 MB of cjk in 3 minutes.
- Throughput is the time until `cat` ends: what a terminal leaves to Xwayland or sway
  counts where the terminal waits for it, and its CPU does not.
- mwt and mwt again are the same code, built twice in one run: 8 % apart in sgr,
  45 % in yes. The same build differs between runs by up to 6 % (text) and 15 % (sgr)
  (2026-11-28).
  In three runs of 2026-12-12, mwt before 841cc0e and after differed by up to 10 %
  either way (cjk), within the spread.
  A build with the same VT core and a shorter `mwt.c` passed cjk 6 to 10 % slower in
  runs of 9, and the other loads within the spread: where the code lies moves cjk most
  (`make bench`).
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
| mwt | 1.1 % | 1.6 % | 29.7 % |
| foot | 2.7 % | 6.0 % | 229.8 % |
| Alacritty | 7.5 % | 11.6 % | 18.4 % |
| kitty | 4.0 % | 4.4 % | 40.2 % |
| xterm | 0.7 % | 1.4 % | 10.9 % |
| urxvt | 0.9 % | 4.5 % | 9.9 % |
| st | 1.0 % | 4.8 % | 9.3 % |

| Terminal | sway: cell | sway: scroll | sway: full | Xwayland: cell | Xwayland: scroll | Xwayland: full |
|---|---|---|---|---|---|---|
| mwt | 2.3 % | 7.6 % | 7.5 % | – | – | – |
| foot | 2.1 % | 7.3 % | 7.7 % | – | – | – |
| Alacritty | 1.2 % | 1.2 % | 1.2 % | – | – | – |
| kitty | 1.4 % | 1.4 % | 1.1 % | – | – | – |
| xterm | 1.2 % | 1.2 % | 1.1 % | 2.6 % | 3.7 % | 13.9 % |
| urxvt | 1.2 % | 1.2 % | 1.0 % | 2.9 % | 19.1 % | 17.6 % |
| st | 1.2 % | 1.2 % | 1.1 % | 2.7 % | 11.1 % | 12.6 % |

sway uploads a wl_shm buffer to the GPU: mwt and foot cost it more than the terminals
that draw with OpenGL or through Xwayland.

In each load each terminal took all 480 updates in time. Frames committed (WAYLAND_DEBUG,
in a second run; a few at the start included): mwt, foot and Alacritty 483 to 485 in each
load, kitty 979 to 1003. Not counted for xterm, urxvt and st, which are X11 clients.

emacs 31.1 `-nw -Q` on `vt.c`, keys from mwc's `vinput`: 390 characters typed; 400 C-n
with `scroll-conservatively` 101, the cursor at the bottom first, so that each scrolls a
line; 60 C-v. CPU a key, ms: of the terminal, and of it, sway and Xwayland together
(all), which counts what an X11 terminal leaves to Xwayland. sway's share includes the
keys, the same for each terminal.

| Terminal | type | line | page | all: type | all: line | all: page |
|---|---|---|---|---|---|---|
| mwt | 0.19 | 0.43 | 0.73 | 0.52 | 1.77 | 1.39 |
| foot | 0.49 | 1.00 | 4.28 | 0.80 | 2.36 | 5.15 |
| Alacritty | 1.59 | 2.61 | 3.52 | 1.90 | 2.91 | 3.87 |
| kitty | 0.63 | 0.94 | 1.23 | 0.89 | 1.24 | 1.54 |
| xterm | 0.17 | 0.32 | 0.74 | 0.82 | 1.40 | 2.66 |
| urxvt | 0.17 | 0.58 | 0.32 | 0.78 | 6.19 | 2.64 |
| st | 0.24 | 0.88 | 0.65 | 1.54 | 4.66 | 2.90 |

Until 2026-12-12 the keys came from wtype, which is not fit for it: each call is a new
keyboard with its own keymap, which a Wayland terminal compiles again (kitty's line was
8.16 ms), and xterm, urxvt and st got other keys than those sent (C-n and C-v as
Escape). Those numbers are gone.

On 2026-12-07 mwt's full rose when the look of a cell became a call into `look.c` for
each cell and pass; since then it is inline again: full 4.08 to 3.82 ms CPU a frame in
`make profile`. Against the build of 2026-11-28 in one run of `make terms`, full was
still 30.4 against 28.9 %: the underline of its own colour and form and the rest of
`look.c`.

Ctrl+C from `vinput` while `yes` runs, until it has stopped, median of 5; and PSS after the
scroll load. mwt again took 11 ms: below that the terminals do not differ. With wtype,
until 2026-12-12, its start counted too (mwt 14 ms).

| Terminal | Ctrl+C | PSS |
|---|---|---|
| mwt | 7 ms | 15.0 MB |
| foot | 8 ms | 12.4 MB |
| Alacritty | 18 ms | 51.4 MB |
| kitty | 210 ms | 83.7 MB |
| xterm | over 6 s | 13.3 MB |
| urxvt | 10 ms | 15.3 MB |
| st | 7 ms | 7.1 MB |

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
