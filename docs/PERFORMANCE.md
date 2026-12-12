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
| mwt | 125.9 | 153.7 | 184.8 | 7.6 | 28.7 | 162.3 |
| foot | 166.9 | 188.4 | 84.6 | 10.5 | 33.5 | 230.1 |
| Alacritty | 93.5 | 117.2 | 116.9 | 10.2 | 36.3 | 129.1 |
| kitty | 100.7 | 89.2 | 93.7 | 2.0 | 7.9 | 221.0 |
| xterm | 39.1 | 42.1 | 50.4 | 1.6 | 5.9 | 25.2 |
| urxvt | 94.9 | 58.4 | – | 10.1 | 39.1 | 117.3 |
| st | 49.7 | 52.2 | 80.5 | 2.9 | 9.6 | 63.9 |

- urxvt did not get through 100 MB of cjk in 3 minutes.
- Throughput is the time until `cat` ends: what a terminal leaves to Xwayland or sway
  counts where the terminal waits for it, and its CPU does not.
- The same build differs between runs by up to 6 % (text) and 15 % (sgr) (2026-11-28).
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
| mwt | 1.1 % | 1.6 % | 29.8 % |
| foot | 2.3 % | 4.6 % | 181.3 % |
| Alacritty | 7.4 % | 11.8 % | 17.8 % |
| kitty | 3.8 % | 4.2 % | 41.2 % |
| xterm | 0.7 % | 1.3 % | 11.2 % |
| urxvt | 0.8 % | 4.5 % | 9.4 % |
| st | 1.0 % | 4.9 % | 9.1 % |

| Terminal | sway: cell | sway: scroll | sway: full | Xwayland: cell | Xwayland: scroll | Xwayland: full |
|---|---|---|---|---|---|---|
| mwt | 2.2 % | 7.3 % | 7.6 % | – | – | – |
| foot | 1.8 % | 6.1 % | 6.6 % | – | – | – |
| Alacritty | 1.2 % | 1.2 % | 1.2 % | – | – | – |
| kitty | 1.3 % | 1.3 % | 1.0 % | – | – | – |
| xterm | 1.2 % | 1.2 % | 1.1 % | 2.5 % | 3.7 % | 13.2 % |
| urxvt | 1.2 % | 1.2 % | 1.0 % | 2.8 % | 17.0 % | 17.5 % |
| st | 1.1 % | 1.1 % | 1.1 % | 2.6 % | 10.9 % | 12.1 % |

sway uploads a wl_shm buffer to the GPU: mwt and foot cost it more than the terminals
that draw with OpenGL or through Xwayland.

In each load each terminal took all 480 updates in time. Frames committed (WAYLAND_DEBUG,
in a second run; a few at the start included): mwt, foot and Alacritty 483 to 485 in each
load, kitty 985 to 1007. Not counted for xterm, urxvt and st, which are X11 clients.

emacs 31.1 `-nw -Q` on `vt.c`, keys from wtype: 400 characters typed; 400 C-n with
`scroll-conservatively` 101, the cursor at the bottom first, so that each scrolls a line;
60 C-v. CPU a key, ms: of the terminal, and of it, sway and Xwayland together (all),
which counts what an X11 terminal leaves to Xwayland. sway's share includes the keys
from wtype, the same for each terminal.

| Terminal | type | line | page | all: type | all: line | all: page |
|---|---|---|---|---|---|---|
| mwt | 0.14 | 0.27 | 0.74 | 0.42 | 2.05 | 2.36 |
| foot | 0.52 | 1.39 | 4.78 | 0.93 | 5.29 | 8.52 |
| Alacritty | 1.66 | 3.14 | 4.06 | 1.97 | 5.95 | 7.18 |
| kitty | 0.81 | 8.16 | 9.56 | 1.16 | 10.85 | 12.44 |
| xterm | 0.25 | 0.22 | 0.37 | 1.25 | 4.52 | 9.62 |
| urxvt | 0.22 | 0.09 | 0.11 | 1.21 | 4.33 | 9.50 |
| st | 0.31 | 0.12 | 0.13 | 2.19 | 4.60 | 9.52 |

mwt's own numbers vary between runs: line was 0.64 and page 0.95 to 0.99 in the two runs
before, the same build.

On 2026-12-07: mwt's full and page rose when the look of a cell became a call into `look.c` for each
cell and pass; this build has it inline again: full 4.08 to 3.82 ms CPU a frame in `make
profile`. Against the build of 2026-11-28 in one run of `make terms`, full is still 30.4
against 28.9 % and page 1.12 against 1.02 ms: the underline of its own colour and form
and the rest of `look.c`.

Ctrl+C from wtype while `yes` runs, until it has stopped, median of 5; and PSS after the
scroll load.

| Terminal | Ctrl+C | PSS |
|---|---|---|
| mwt | 14 ms | 14.7 MB |
| foot | 18 ms | 12.3 MB |
| Alacritty | 25 ms | 51.4 MB |
| kitty | 272 ms | 84.8 MB |
| xterm | over 6 s | 13.4 MB |
| urxvt | 14 ms | 15.4 MB |
| st | 14 ms | 7.1 MB |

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
