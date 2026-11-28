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
| Font | DejaVu Sans Mono 10 (ttf-dejavu 2.37) in every terminal; CJK from WenQuanYi Zen Hei (wqy-zenhei 0.9.45) by fallback |
| Window | tiled over the whole output: 239x63 cells (urxvt 211x63) |

| Terminal | Version | Draws with |
|---|---|---|
| mwt | `165fa49` | CPU, wl_shm |
| mwt | `ee28db4` (2026-11-28 morning) | CPU, wl_shm |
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
| mwt `165fa49` | 123.0 | 140.8 | 179.9 | 7.2 | 29.1 | 171.6 |
| mwt `ee28db4` | 117.7 | 136.4 | 88.2 | 7.4 | 29.0 | 133.5 |
| foot | 164.3 | 192.0 | 84.3 | 10.9 | 34.3 | 227.6 |
| Alacritty | 101.0 | 113.7 | 119.7 | 10.2 | 37.2 | 145.3 |
| kitty | 101.5 | 88.7 | 93.0 | 2.0 | 8.1 | 221.4 |
| xterm | 38.1 | 42.5 | 49.4 | 1.6 | 5.8 | 25.4 |
| urxvt | 95.8 | 51.7 | – | 10.0 | 38.4 | 123.0 |

- urxvt did not get through 100 MB of cjk in 3 minutes.
- The same build differs between runs by up to 6 % (text) and 15 % (sgr). Between the
  two mwt builds only cjk and screen differ by more than that; text, sgr, yes and seq
  are within it.
- The pty alone, without a terminal, passes yes at 12.6 MB/s and seq at 38 MB/s.
- mwt pauses 50 µs after a read of less than 1 KiB (`READ_PAUSE_US`): with yes and seq
  that halves its CPU, and they end 25 to 35 % later.

## Daily use

The paced loads of `make profile` (`tests/profpaced.py`) for 8 s at 60 Hz: cell, one cell
a frame; scroll, one line a frame; full, the whole screen a frame. CPU of the terminal's
process, all its threads, and of sway meanwhile (`/proc/PID/task/*/schedstat`), % of one
core.

| Terminal | cell | scroll | full | sway: cell | sway: scroll | sway: full |
|---|---|---|---|---|---|---|
| mwt `165fa49` | 1.1 % | 1.6 % | 29.3 % | 2.3 % | 7.5 % | 7.8 % |
| mwt `ee28db4` | 1.1 % | 27.6 % | 47.0 % | 2.3 % | 7.1 % | 5.1 % |
| foot | 2.6 % | 6.1 % | 232.5 % | 2.1 % | 7.4 % | 7.8 % |
| Alacritty | 7.4 % | 11.7 % | 18.5 % | 1.2 % | 1.2 % | 1.2 % |
| kitty | 3.9 % | 4.4 % | 41.2 % | 1.3 % | 1.4 % | 1.1 % |
| xterm | 0.7 % | 1.4 % | 11.2 % | 1.2 % | 1.2 % | 1.2 % |
| urxvt | 0.9 % | 4.8 % | 9.7 % | 1.2 % | 1.2 % | 1.0 % |

In each load each terminal took all 480 updates in time. Frames committed (WAYLAND_DEBUG,
in a second run; a few at the start included): mwt, foot and Alacritty 483 to 485 in each
load, kitty 981 to 1001. Not counted for xterm and urxvt, which are X11 clients.

emacs 31.1 `-nw -Q` on `vt.c`, keys from wtype: 400 characters typed; 400 C-n with
`scroll-conservatively` 101, the cursor at the bottom first, so that each scrolls a line;
60 C-v. CPU of the terminal a key, ms.

| Terminal | type | line | page |
|---|---|---|---|
| mwt `165fa49` | 0.23 | 0.61 | 0.91 |
| mwt `ee28db4` | 0.25 | 2.45 | 1.06 |
| foot | 0.53 | 1.42 | 5.34 |
| Alacritty | 1.64 | 3.23 | 3.79 |
| kitty | 0.79 | 8.49 | 9.50 |
| xterm | 0.25 | 0.23 | 0.38 |
| urxvt | 0.22 | 0.09 | 0.11 |

Ctrl+C from wtype while `yes` runs, until it has stopped, median of 5; and PSS after the
scroll load.

| Terminal | Ctrl+C | PSS |
|---|---|---|
| mwt `165fa49` | 14 ms | 14.5 MB |
| mwt `ee28db4` | 14 ms | 10.7 MB |
| foot | 14 ms | 12.4 MB |
| Alacritty | 28 ms | 52.3 MB |
| kitty | 197 ms | 83.5 MB |
| xterm | over 6 s | 13.4 MB |
| urxvt | 17 ms | 15.2 MB |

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
