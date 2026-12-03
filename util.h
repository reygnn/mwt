/* util.h - small pieces of mwt.c without Wayland: the -g argument, the
 * context menu's keys, the standard fds. test_util checks them. */
#ifndef UTIL_H
#define UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { GEOM_OK, GEOM_SYNTAX, GEOM_RANGE };

/* COLSxROWS, each from 1 to its max, into cols and rows on GEOM_OK. As strtol
 * reads them: a sign and leading blanks are taken (UTIL1). */
int parse_geometry(const char *s, int max_cols, int max_rows, int *cols, int *rows);

/* The menu item Up (dir < 0) or Down (dir > 0) goes to from hover, -1 for none,
 * among n items, bit i of enabled set for each that can be chosen: the next one
 * that can, round the end. Down from none is the first, Up the last. hover when
 * none can be chosen (UTIL2). */
int menu_next(int hover, int n, int dir, unsigned enabled);

#include <stddef.h>

/* The window's logical size for a grid of cols x rows, cells of cw x ch and pad
 * on each side in buffer pixels of the scale: rounded up, so that the buffer,
 * w * scale by h * scale, holds the grid (UTIL3). */
void snap_size(int cols, int rows, int cw, int ch, int pad, int scale, int *w, int *h);

/* cols and rows made to fit configure_bounds of bw x bh logical pixels (0: no
 * bound), with cells of cw x ch and pad on each side in buffer pixels of the
 * scale; one cell at least, never more than it was (UTIL4). KWin and mutter
 * send bounds, sway does not. */
void fit_bounds(int *cols, int *rows, int bw, int bh, int scale, int pad, int cw, int ch);

/* The pixel rows of cell rows top to bot, below pad and ch high, in *y0 to *y1
 * (not included), and in *px how far n of them move them: false where they do
 * not all lie in a buffer h rows high. A grid that did not shrink with its
 * window, vt_resize() out of memory, is taller than the buffer (UTIL5). */
bool shift_span(int pad, int ch, int top, int bot, int n, int h, int *y0, int *y1, int *px);

/* Rows top to bot of a grid of rows moved up by n as a block: whether the whole
 * grid moves with them, its picture started further on in the pool, and the rows
 * outside the block are drawn anew where they belong, rather than the rows the
 * block keeps copied. So when the block keeps five times as many rows as there
 * are outside it: emacs, vim and less scroll a region above a line or two of
 * their own, and a row drawn costs about what five rows copied in both buffers
 * do. A page down keeps two rows, and copies them (UTIL6). */
bool move_whole(int rows, int top, int bot, int n);

/* The pixel rows of the wl_shm pool for a picture of w x h: h for each of
 * `pictures`, room to scroll in (scroll_start()), or as many as the 2 GiB of a
 * pool hold. 0 where not one picture fits, or there is none (UTIL7). */
int pool_rows(int w, int h, int pictures);

/* Scrolling without a copy: a picture of h pixel rows at row off of a pool of
 * pool_h moves up by px when it starts px rows further on. The row it starts at
 * then: at the pool's end 0 again, where rows px to h of it are to be copied
 * (*copy) (UTIL8). */
int scroll_start(int off, int px, int h, int pool_h, bool *copy);

/* How much of s fits in max bytes without cutting a UTF-8 sequence: -T and -a
 * go out in one Wayland message, whose size field is 16 bits (UTIL9). */
size_t utf8_clip(const char *s, size_t max);

/* Each of fds 0 to 2 that is closed opened on /dev/null, so that nothing mwt
 * opens later takes its place: a message for stderr would go into the pty or
 * the Wayland socket. False when /dev/null cannot be opened (UTIL10). */
bool stdio_fill(void);

/* The xdg-activation token mwt was started with, from XDG_ACTIVATION_TOKEN or
 * else DESKTOP_STARTUP_ID, and both names taken out of the environment: the
 * token is for mwt's window, and the shell would hand it on, stale, to what it
 * starts. An empty one, or one over TOKEN_MAX bytes, counts as none: no token
 * is that long. NULL for none or no memory (UTIL11). */
#define TOKEN_MAX 1024
char *startup_token(void);

/* A toast, as mwc shows one: a line of text in a box at the top of the window,
 * centered, for a while. Its sizes in logical pixels. */
#define TOAST_PAD 12    /* around the text */
#define TOAST_MARGIN 16 /* from the window's top and sides */
#define TOAST_MS 3000
#define TOAST_MAX 64    /* cells shown at most */
#define TOAST_TEXT 256  /* code points kept */

/* "name: not found" for ENOENT, else "name: " and strerror(err) as the C locale
 * says it, in buf: the toast is English whatever the locale, as mwt's own
 * words in it are (UTIL12). */
void toast_text(char *buf, size_t size, const char *name, int err);

/* The last max code points of s into cp, as the end says what went wrong:
 * what is not UTF-8 one U+FFFD a byte. Their count (UTIL13). */
int toast_cps(const char *s, uint32_t *cp, int max);

/* n code points cut to fit from the left, so that the end, which says what went
 * wrong, stays: an ellipsis, then the last fit - 1. The count left (UTIL14). */
int toast_fit(uint32_t *cp, int n, int fit);

/* Where a toast of n cells goes in a window of win_w x win_h, with cells of cw x
 * ch buffer pixels at scale: n cut to what fits between the margins, the box in
 * logical pixels, rounded up. False when not one cell fits, or the box is too
 * high (UTIL15). */
struct toast_box { int n, x, y, w, h; };
bool toast_place(int n, int win_w, int win_h, int cw, int ch, int scale,
		 struct toast_box *b);


/* UTIL16: the environment's locale, with its LC_CTYPE C.UTF-8 where that is
 * not UTF-8. False when it is not UTF-8 still: the VT core then knows no
 * widths, and VT2 does not hold. */
bool utf8_locale(void);


/* UTIL17: an app-id for -a holds no blank, colon or control: no mwtrc line
 * could name it, as a blank makes a bad line (RC2), a colon ends the name and
 * a newline the line. */
bool app_id_ok(const char *s);


/* UTIL18: the mouse pointer's size from XCURSOR_SIZE (NULL when it is not
 * set): the number it holds, as strtol() reads all of it, from 1 on and at
 * most POINTER_SIZE_MAX, which a larger one gives; anything else gives
 * POINTER_SIZE_DEFAULT. No theme has more, and the size times the scale stays
 * an int. */
#define POINTER_SIZE_DEFAULT 24
#define POINTER_SIZE_MAX 256
int pointer_size(const char *xcursor_size);


/* mwt's options for getopt; -e ends them, the rest is the command. -t is
 * option_t()'s, which runs first. */
#define MWT_OPTS "+f:a:T:g:ehv"

/* UTIL19: whether argv has -t among its options, read as getopt reads
 * MWT_OPTS: in a cluster, not as the argument of an option that takes one, not
 * after -e, -- or the first word that is no option. 0 without, 1 for -t alone,
 * -1 for -t with another option or a command. */
int option_t(int argc, char *const argv[]);

#endif
