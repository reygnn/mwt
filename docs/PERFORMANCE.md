# Performance

mwt against other terminals, measured 2026-11-28 with `make terms` (`tests/terms.sh`).

## Setup

| | |
|---|---|
| CPU | Intel Core i5-1135G7, 4 cores, 8 threads |
| GPU | Intel Iris Xe (the CPU's), through `/dev/dri/renderD128` |
| Host | Arch Linux, kernel 7.3.6 |
| Container | Podman 6.2.0, Arch Linux, no network |
| Compositor | sway 1.12, wlroots 0.20.2, headless backend, gles2 renderer |
| GL | Mesa 26.3.1 |
| X11 clients | Xwayland 24.1.15 |
| Output | 1920x1080, scale 1 |
| Font | DejaVu Sans Mono 10 (ttf-dejavu 2.37) in every terminal |
| Window | tiled over the whole output: 239x63 cells (urxvt 211x63) |

| Terminal | Version | Draws with |
|---|---|---|
| mwt | `b7a3350` (feature/flood-blit) | CPU, wl_shm |
| mwt | `ee28db4` (main, 2026-11-28 morning) | CPU, wl_shm |
| foot | 1.28.0 | CPU, wl_shm, render threads |
| Alacritty | 0.17.0 | OpenGL |
| kitty | 0.51.1 | OpenGL |
| xterm | 411 | X11, through Xwayland |
| urxvt | rxvt-unicode 9.32 | X11, through Xwayland |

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
| screen | whole screens on the alternate screen: a cursor address and 200 characters a row |

| Terminal | text | sgr | cjk | yes | seq | screen |
|---|---|---|---|---|---|---|
| mwt `b7a3350` | 123.2 | 143.3 | 187.5 | 7.7 | 29.4 | 171.5 |
| mwt `ee28db4` | 118.2 | 137.1 | 110.4 | 7.5 | 28.2 | 132.9 |
| foot | 166.6 | 205.0 | 86.8 | 10.6 | 34.9 | 230.9 |
| Alacritty | 95.1 | 119.3 | 124.2 | 10.1 | 36.7 | 138.8 |
| kitty | 99.8 | 89.6 | 95.3 | 2.0 | 7.9 | 221.4 |
| xterm | 37.3 | 40.9 | 51.1 | 1.6 | 5.8 | 25.2 |
| urxvt | 97.0 | 51.3 | 86.5 | 9.9 | 38.7 | 118.0 |

The pty alone, without a terminal, passes yes at 12.6 MB/s and seq at 38 MB/s on this
machine. Between runs the same build differs by up to 6 % (text) and 15 % (sgr).

## Daily use

CPU of the terminal's process, all its threads (`/proc/PID/task/*/schedstat`).

| Load | |
|---|---|
| cell, scroll, full | `tests/profpaced.py` for 8 s at 60 Hz: one cell a frame, one line a frame, the whole screen a frame; % of one core |
| emacs | emacs 31.1 `-nw -Q` on `vt.c`, keys from wtype: 400 characters typed, 400 C-n with `scroll-conservatively` 101 (a line scrolled each), 60 C-v; ms a key |

| Terminal | cell | scroll | full | emacs type | emacs line | emacs page |
|---|---|---|---|---|---|---|
| mwt `b7a3350` | 1.0 % | 1.6 % | 29.1 % | 0.22 ms | 0.59 ms | 0.95 ms |
| mwt `ee28db4` | 1.1 % | 27.5 % | 45.9 % | 0.24 ms | 2.09 ms | 1.01 ms |
| foot | 2.6 % | 6.1 % | 233.8 % | 0.52 ms | 1.34 ms | 5.36 ms |
| Alacritty | 7.6 % | 11.7 % | 18.1 % | 1.65 ms | 3.25 ms | 3.78 ms |
| kitty | 4.1 % | 4.5 % | 40.7 % | 0.83 ms | 8.50 ms | 9.40 ms |
| xterm | 0.7 % | 1.4 % | 11.6 % | 0.25 ms | 0.23 ms | 0.38 ms |
| urxvt | 0.8 % | 4.9 % | 10.3 % | 0.23 ms | 0.09 ms | 0.10 ms |

## Limits

- xterm and urxvt draw through Xwayland, whose CPU is not counted.
- The compositor's CPU is not counted for any terminal.
- Frames are counted for mwt only, by `make profile` (sway with pixman): 480 of 480 at
  60 Hz in each paced load. The others may draw fewer.
- A headless output and an integrated GPU: Alacritty and kitty may do better with a
  dedicated one.
