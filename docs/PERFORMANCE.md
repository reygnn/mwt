# Performance

mwt against other terminals, measured 2026-12-07 with `make terms` (`tests/terms.sh`).

## Setup

| | |
|---|---|
| CPU | Intel Core i5-1135G7, 4 cores, 8 threads |
| GPU | Intel Iris Xe (the CPU's), through `/dev/dri/renderD128` |
| Host | Arch Linux, kernel 7.3.6 |
| Container | Podman 6.2.1, Arch Linux, no network |
| Compositor | sway 1.12, wlroots 0.20.2, headless backend, gles2 renderer |
| GL | Mesa 26.3.1 |
| X11 clients | Xwayland 24.1.15 |
| Output | 1920x1080, scale 1 |
| Font | DejaVu Sans Mono 10 (ttf-dejavu 2.37) in every terminal; CJK from WenQuanYi Zen Hei (wqy-zenhei 0.9.45) by fallback |
| Window | tiled over the whole output: 239x63 cells (urxvt 211x63) |

| Terminal | Version | Draws with |
|---|---|---|
| mwt | of 2026-12-07 | CPU, wl_shm |
| foot | 1.28.0 | CPU, wl_shm, render threads |
| Alacritty | 0.17.0 | OpenGL, on the GPU (render node open) |
| kitty | 0.51.1 | OpenGL, on the GPU (render node open) |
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
| screen | on the alternate screen, 55 rows of 200 characters at a time, each after a cursor address: 73 % of the cells at 239x63 |

| Terminal | text | sgr | cjk | yes | seq | screen |
|---|---|---|---|---|---|---|
| mwt | 129.4 | 144.8 | 184.0 | 7.5 | 28.2 | 166.0 |
| foot | 164.8 | 193.5 | 85.2 | 10.4 | 34.7 | 231.2 |
| Alacritty | 101.7 | 116.1 | 113.2 | 10.1 | 37.7 | 143.5 |
| kitty | 101.9 | 90.3 | 92.8 | 2.1 | 7.9 | 221.8 |
| xterm | 37.5 | 41.8 | 52.6 | 1.6 | 5.8 | 25.0 |
| urxvt | 98.1 | 53.5 | – | 10.1 | 39.0 | 124.6 |

- urxvt did not get through 100 MB of cjk in 3 minutes.
- The same build differs between runs by up to 6 % (text) and 15 % (sgr) (2026-11-28).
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
process, all its threads, and of sway meanwhile (`/proc/PID/task/*/schedstat`), % of one
core.

| Terminal | cell | scroll | full | sway: cell | sway: scroll | sway: full |
|---|---|---|---|---|---|---|
| mwt | 1.1 % | 1.7 % | 30.2 % | 2.3 % | 7.3 % | 7.5 % |
| foot | 2.6 % | 6.0 % | 232.3 % | 2.1 % | 7.3 % | 7.7 % |
| Alacritty | 7.5 % | 11.9 % | 18.2 % | 1.3 % | 1.3 % | 1.2 % |
| kitty | 3.9 % | 4.5 % | 40.1 % | 1.4 % | 1.4 % | 1.1 % |
| xterm | 0.7 % | 1.3 % | 11.4 % | 1.2 % | 1.2 % | 1.1 % |
| urxvt | 0.9 % | 5.0 % | 10.5 % | 1.2 % | 1.2 % | 1.1 % |

In each load each terminal took all 480 updates in time. Frames committed (WAYLAND_DEBUG,
in a second run; a few at the start included): mwt, foot and Alacritty 483 to 485 in each
load, kitty 975 to 1005. Not counted for xterm and urxvt, which are X11 clients.

emacs 31.1 `-nw -Q` on `vt.c`, keys from wtype: 400 characters typed; 400 C-n with
`scroll-conservatively` 101, the cursor at the bottom first, so that each scrolls a line;
60 C-v. CPU of the terminal a key, ms.

| Terminal | type | line | page |
|---|---|---|---|
| mwt | 0.23 | 0.64 | 1.09 |
| foot | 0.52 | 1.35 | 6.45 |
| Alacritty | 1.63 | 3.35 | 2.94 |
| kitty | 0.81 | 8.28 | 9.53 |
| xterm | 0.24 | 0.23 | 0.38 |
| urxvt | 0.22 | 0.09 | 0.11 |

mwt's full and page rose when the look of a cell became a call into `look.c` for each
cell and pass; this build has it inline again: full 4.08 to 3.82 ms CPU a frame in `make
profile`. Against the build of 2026-11-28 in one run of `make terms`, full is still 30.4
against 28.9 % and page 1.12 against 1.02 ms: the underline of its own colour and form
and the rest of `look.c`.

Ctrl+C from wtype while `yes` runs, until it has stopped, median of 5; and PSS after the
scroll load.

| Terminal | Ctrl+C | PSS |
|---|---|---|
| mwt | 17 ms | 14.6 MB |
| foot | 18 ms | 12.3 MB |
| Alacritty | 27 ms | 50.5 MB |
| kitty | 229 ms | 83.6 MB |
| xterm | over 6 s | 13.6 MB |
| urxvt | 14 ms | 15.2 MB |

## Limits

- Under gles2 sway lets go of a wl_shm buffer at once, so mwt draws in one buffer; under
  pixman, which `make evil` and `make profile` run under, it alternates between two.
  `make gles` runs `make pixel` under gles2 for that path.
- xterm and urxvt draw through Xwayland, whose CPU is not counted; sway's column is low
  for them for that reason.
- Frames are counted from the client's commits, not from what sway shows.
- CPU a key is not latency.
- PSS counts the wl_shm pools, shared with sway, at half; GPU memory is not counted.
- A headless output and an integrated GPU: Alacritty and kitty may do better with a
  dedicated one.
