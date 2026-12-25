/* util.h - small pieces of mwt.c without Wayland, which test_util checks: the
 * command line, sizes, the buffers and their pool, the start, and the timer of
 * synchronized output.
 *
 * The rules of util.c are here, UTIL1 to UTIL25 (RULES.md 1.2). */
#ifndef UTIL_H
#define UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- the command line --------------------------------------------------- */

/* mwt's options for getopt; -e ends them, the rest is the command. */
#define MWT_OPTS "+f:a:T:g:mehv"

/* UTIL1. -g takes COLSxROWS, each from 1 to its maximum, and nothing after it.
 * As strtol() reads a number: a sign and blanks before it are taken. */
enum { GEOM_OK, GEOM_SYNTAX, GEOM_RANGE };
int parse_geometry(const char *s, int max_cols, int max_rows, int *cols, int *rows);

/* How much of s fits in max bytes: -T and -a go out in one Wayland message,
 * whose size field is 16 bits.
 *
 * UTIL9. A text is cut to a number of bytes without cutting a UTF-8 sequence. */
size_t utf8_clip(const char *s, size_t max);

/* UTIL17. An app-id holds no blank, colon or control: -a with one does not start
 * mwt, as a Wayland app-id is a reverse-DNS name without them. */
bool app_id_ok(const char *s);

/* ---- sizes --------------------------------------------------------------- */

/* UTIL3. The window's size for a grid is its cells, cw x ch, and the padding on
 * each side. */
void snap_size(int cols, int rows, int cw, int ch, int pad, int *w, int *h);

/* UTIL4. A grid is made to fit the bounds a compositor sends, bw x bh pixels,
 * with the padding on each side: never larger than it was, one cell at least. A
 * bound of 0 is none.
 *
 * KWin and mutter send bounds, sway does not. */
void fit_bounds(int *cols, int *rows, int bw, int bh, int pad, int cw, int ch);

/* UTIL22. A window's grid is the whole cells that fit in its w x h pixels with
 * the padding on each side: one at least, max_cols x max_rows at most. */
void grid_size(int w, int h, int pad, int cw, int ch, int max_cols, int max_rows,
	       int *cols, int *rows);

/* What a configure asks for, and what mwt picks a size of its own from. */
struct size_asked {
	int w, h;               /* the configure's; 0 or less for none */
	bool first;             /* the window has no size yet */
	int cols, rows;         /* -g, for the first */
	int bounds_w, bounds_h; /* the compositor's, for the first (UTIL4) */
	bool on_grid;           /* it picks sizes in whole cells (mwc_size_grid_v1) */
};

/* The window's size after a configure, over the one it has in *w and *h.
 *
 * UTIL23. A configure that lacks the width or the height leaves both to mwt:
 *
 *   the configure gives   the window             its size
 *   both                  any                    as given
 *   not both              has no size yet        -g's grid, made to fit the bounds
 *   not both              has one, on_grid       that one, cut to whole cells
 *   not both              has one, not on_grid   that one
 *
 * mwc repeats 0 until it picks a size, and then the window's is on its grid
 * already. But it also sends 0 where a window leaves a state it came up in, with
 * -m, and has no size saved: what it has then is the maximized one. */
void window_size(const struct size_asked *a, int pad, int cw, int ch, int *w, int *h);

/* The font's size in points after a zoom from pt: delta steps, or start, the
 * size mwt started with, for 0. pt itself where the font stays.
 *
 * UTIL24. No step of a zoom ends past the limit it goes toward, min or max: the
 * font stays as it is then. One started beyond them steps toward them, and goes
 * back to where it started. */
double zoom_size(double pt, double start, int delta, double step, double min, double max);

/* UTIL18. The mouse pointer's size is the number XCURSOR_SIZE holds, as strtol()
 * reads all of it, from 1 on, and 256 for a larger one; without it (NULL), or
 * with anything else, 24.
 *
 * No theme has more than 256. */
#define POINTER_SIZE_DEFAULT 24
#define POINTER_SIZE_MAX 256
int pointer_size(const char *xcursor_size);

/* ---- the window's buffers ------------------------------------------------ */

/* The buffer a frame is drawn into, 0 or 1, or -1 for none until a release:
 * last the one shown last, -1 before any; busy, which the compositor holds;
 * sized, which have the size of the frame; acked, a configure answered and not
 * yet committed.
 *
 * UTIL19. Of the window's two buffers a frame is drawn into the first of these:
 *
 *   the one shown last, where it is free
 *   a free one, the first of two
 *   the one not shown, made anew: where acked, and it is not of the frame's size
 *   none, until a release
 *
 * Made anew, as waiting would stall each resize: sway holds the buffer shown until
 * the configure is committed, or for its timeout of 200 ms. The compositor keeps
 * the memory it holds. */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked);

/* The pixel rows of the wl_shm pool for `pictures` pictures of w x h, 0 for
 * none.
 *
 * UTIL7. The pool has the pixel rows of its pictures and room to scroll in, or
 * the rows that fit in INT32_MAX bytes at 4 a pixel, whichever is less. None
 * where not one picture fits, or the width or height is not positive. */
int pool_rows(int w, int h, int pictures);

/* The row of a pool of pool_h a picture of h pixel rows, now at row off, starts
 * at once it moved up by px; *copy where rows px to h of it are to be copied
 * there.
 *
 * UTIL8. A picture scrolls without a copy by starting further on in the pool. At
 * the pool's end it starts at 0 again, and that is a copy. */
int scroll_start(int off, int px, int h, int pool_h, bool *copy);

/* UTIL5. The pixel rows of cell rows top to bot, *y0 to *y1 (not included), and
 * how far n cell rows move them, *px, by the padding and the cell's height. None
 * (false) where they do not all lie in the buffer, h rows high.
 *
 * A grid that did not shrink with its window, vt_resize() out of memory, is
 * taller than the buffer. */
bool shift_span(int pad, int ch, int top, int bot, int n, int h, int *y0, int *y1, int *px);

/* Whether rows top to bot of a grid of rows, moved up by n as a block, take the
 * whole grid with them: its picture is started further on in the pool, and the
 * rows outside the block are drawn anew where they belong, rather than the rows
 * the block keeps copied.
 *
 * UTIL6. A block moved up takes the whole grid with it when it keeps five times
 * as many rows as lie outside it, or more.
 *
 * A row drawn costs about what five rows copied in both buffers do. emacs, vim
 * and less scroll a region above a line or two of their own; a page down keeps
 * two rows, and copies them. */
bool move_whole(int rows, int top, int bot, int n);

/* ---- the start ----------------------------------------------------------- */

/* False when /dev/null cannot be opened.
 *
 * UTIL10. Each of the descriptors 0 to 2 that is closed is opened on /dev/null,
 * and nothing else is left open.
 *
 * Else what mwt opens later would take its place, and a message for stderr would
 * go into the pty or the Wayland socket. */
bool stdio_fill(void);

/* UTIL11. XDG_ACTIVATION_TOKEN and DESKTOP_STARTUP_ID leave the environment
 * before the shell starts: a token mwt was started with is for its window, which
 * does not use it, and the shell would hand it on, stale, to what it starts. */
void start_token_drop(void);

/* Whether there is a terminfo entry for name; sysdirs is the system's
 * directories, up to a NULL.
 *
 * UTIL25. An entry is looked for where ncurses looks: in TERMINFO, in
 * ~/.terminfo, in each directory of TERMINFO_DIRS and in the system's. In each it
 * lies under its first letter, or under that letter's code in two hex digits.
 *
 * An empty directory in TERMINFO_DIRS stands for the system's, which are looked
 * in anyway. */
bool has_terminfo(const char *name, const char *const sysdirs[]);

/* False where mwt cannot start.
 *
 * UTIL16. Of the environment's locale mwt takes LC_CTYPE alone, C.UTF-8 where
 * that is not UTF-8; every other category stays C. So a decimal comma (de_DE,
 * fr_FR) is not fontconfig's: it reads the size in a font's pattern with
 * strtod(), and size=14.5 would end at the point. Where LC_CTYPE is not UTF-8
 * still, mwt does not start: in the C locale wcwidth() knows no width beyond
 * ASCII, and 258 440 of 1 022 137 cells measured held a character without one
 * (VT2). */
bool utf8_locale(void);

/* ---- synchronized output ------------------------------------------------- */

/* set: 2026 is set; n: vt_sync_n(); *armed: the n it was armed for last, which
 * takes n then.
 *
 * UTIL20. After output the timer of synchronized output (MWT2) is armed anew
 * where 2026 is set and sync_n (VT45) has counted on since it was armed last,
 * kept where it has not, and off where 2026 is reset. So it runs from the first
 * DECSET of 2026 and starts anew after a reset, also both within one read. */
#define SYNC_HOLD_MS 1000
enum sync_timer { SYNC_KEEP, SYNC_ARM, SYNC_OFF };
enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed);

/* Whether the n bytes at s hold a newer whole picture.
 *
 * UTIL21. What came at once after the reset that ended a picture (VT46) holds a
 * newer whole one where it sets 2026, ESC [ ? 2026 h, and resets it after that,
 * ESC [ ? 2026 l.
 *
 * A reset without a set before it ends nothing: a program may send one before
 * each set. Nor does one with a RIS between, which resets 2026 itself. A RIS is
 * what the VT core takes as one (VT7): ESC c, also with DEL or C0 controls but CAN
 * and SUB between the two. Another ESC there begins anew, so that a run of them
 * costs no more than its length.
 *
 * A set or reset among other parameters or split over two reads is not seen. The
 * picture is drawn then: one more than needed, never one less. */
bool sync_newer(const char *s, size_t n);

#endif
