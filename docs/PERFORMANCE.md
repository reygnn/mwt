# Performance

mwt against other terminals, measured 2026-12-14 with `make terms` (`tests/terms.sh`).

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
| mwt | of 2026-12-14 (5a743c9) | CPU, wl_shm |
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
| mwt | 123.6 | 149.9 | 183.4 | 8.6 | 29.8 | 163.3 |
| mwt, again | 126.9 | 151.3 | 168.3 | 8.7 | 30.7 | 166.4 |
| foot | 163.0 | 191.4 | 84.1 | 10.8 | 34.1 | 222.0 |
| Alacritty | 101.8 | 118.9 | 112.3 | 10.7 | 39.0 | 139.5 |
| kitty | 101.0 | 89.0 | 93.9 | 2.0 | 7.8 | 224.0 |
| xterm | 38.6 | 43.8 | 51.3 | 1.6 | 5.7 | 25.9 |
| urxvt | 102.0 | 53.2 | – | 10.1 | 38.3 | 121.0 |
| st | 49.1 | 52.0 | 84.1 | 3.0 | 10.4 | 63.8 |

- urxvt did not get through 100 MB of cjk in 3 minutes.
- Throughput is the time until `cat` ends: what a terminal leaves to Xwayland or sway
  counts where the terminal waits for it, and its CPU does not.
- mwt and mwt again are the same code, built twice in one run: 1 to 3 % apart, 9 % in
  cjk (2026-12-14); on 2026-12-12 8 % in sgr and 45 % in yes. The same build differs
  between runs by up to 6 % (text) and 15 % (sgr) (2026-11-28).
  Against 2026-12-12 (841cc0e), mwt of 5a743c9 is within that spread on every load.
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
| mwt | 1.1 % | 1.7 % | 29.5 % |
| foot | 2.7 % | 6.0 % | 224.4 % |
| Alacritty | 7.6 % | 12.0 % | 18.6 % |
| kitty | 3.8 % | 4.4 % | 40.9 % |
| xterm | 0.7 % | 1.4 % | 11.4 % |
| urxvt | 0.8 % | 5.0 % | 12.6 % |
| st | 1.0 % | 4.6 % | 9.1 % |

| Terminal | sway: cell | sway: scroll | sway: full | Xwayland: cell | Xwayland: scroll | Xwayland: full |
|---|---|---|---|---|---|---|
| mwt | 2.3 % | 7.5 % | 7.6 % | – | – | – |
| foot | 2.1 % | 7.4 % | 8.0 % | – | – | – |
| Alacritty | 1.3 % | 1.2 % | 1.2 % | – | – | – |
| kitty | 1.3 % | 1.3 % | 1.1 % | – | – | – |
| xterm | 1.3 % | 1.2 % | 1.2 % | 2.7 % | 3.7 % | 13.7 % |
| urxvt | 1.3 % | 1.2 % | 1.1 % | 2.9 % | 16.1 % | 20.9 % |
| st | 1.2 % | 1.2 % | 1.2 % | 2.7 % | 10.5 % | 12.5 % |

sway uploads a wl_shm buffer to the GPU: mwt and foot cost it more than the terminals
that draw with OpenGL or through Xwayland.

In each load each terminal took all 480 updates in time. Frames committed (WAYLAND_DEBUG,
in a second run; a few at the start included): mwt, foot and Alacritty 483 to 485 in each
load, kitty 975 to 979. Not counted for xterm, urxvt and st, which are X11 clients.

emacs 31.1 `-nw -Q` on `vt.c`, keys from mwc's `vinput`: 390 characters typed; 400 C-n
with `scroll-conservatively` 101, the cursor at the bottom first, so that each scrolls a
line; 60 C-v. CPU a key, ms: of the terminal, and of it, sway and Xwayland together
(all), which counts what an X11 terminal leaves to Xwayland. sway's share includes the
keys, the same for each terminal.

| Terminal | type | line | page | all: type | all: line | all: page |
|---|---|---|---|---|---|---|
| mwt | 0.20 | 0.39 | 0.70 | 0.52 | 1.59 | 1.37 |
| foot | 0.47 | 0.88 | 4.65 | 0.77 | 2.05 | 5.51 |
| Alacritty | 1.60 | 2.47 | 3.40 | 1.90 | 2.75 | 3.78 |
| kitty | 0.63 | 0.87 | 1.20 | 0.89 | 1.17 | 1.50 |
| xterm | 0.18 | 0.31 | 0.66 | 0.81 | 1.35 | 2.52 |
| urxvt | 0.17 | 0.48 | 0.30 | 0.75 | 4.72 | 2.39 |
| st | 0.23 | 0.84 | 0.55 | 1.51 | 4.34 | 2.53 |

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
scroll load. mwt again took 4 ms, on 2026-12-12 11 ms: below that the terminals do not differ. With wtype,
until 2026-12-12, its start counted too (mwt 14 ms).

| Terminal | Ctrl+C | PSS |
|---|---|---|
| mwt | 7 ms | 14.7 MB |
| foot | 8 ms | 12.4 MB |
| Alacritty | 18 ms | 54.0 MB |
| kitty | 229 ms | 83.6 MB |
| xterm | over 6 s | 13.2 MB |
| urxvt | 7 ms | 15.2 MB |
| st | 4 ms | 6.8 MB |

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
