/* util.h - small pieces of mwt.c without Wayland: the -g argument, the
 * standard fds. test_util checks them. */
#ifndef UTIL_H
#define UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { GEOM_OK, GEOM_SYNTAX, GEOM_RANGE };

/* COLSxROWS, each from 1 to its max, into cols and rows on GEOM_OK. As strtol
 * reads them: a sign and leading blanks are taken (UTIL1). */
int parse_geometry(const char *s, int max_cols, int max_rows, int *cols, int *rows);


/* The window's size for a grid of cols x rows, cells of cw x ch and pad on
 * each side (UTIL3). */
void snap_size(int cols, int rows, int cw, int ch, int pad, int *w, int *h);

/* cols and rows made to fit configure_bounds of bw x bh pixels (0: no bound),
 * with cells of cw x ch and pad on each side; one cell at least, never more
 * than it was (UTIL4). KWin and mutter send bounds, sway does not. */
void fit_bounds(int *cols, int *rows, int bw, int bh, int pad, int cw, int ch);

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

/* XDG_ACTIVATION_TOKEN and DESKTOP_STARTUP_ID taken out of the environment: a
 * token mwt was started with is for its window, which does not use it, and the
 * shell would hand it on, stale, to what it starts (UTIL11). */
void start_token_drop(void);

/* UTIL16: the environment's locale, with its LC_CTYPE C.UTF-8 where that is
 * not UTF-8. False when it is not UTF-8 still: the VT core then knows no
 * widths, and VT2 does not hold. */
bool utf8_locale(void);


/* UTIL17: an app-id for -a holds no blank, colon or control: a Wayland
 * app-id is a reverse-DNS name without them. */
bool app_id_ok(const char *s);


/* UTIL18: the mouse pointer's size from XCURSOR_SIZE (NULL when it is not
 * set): the number it holds, as strtol() reads all of it, from 1 on and at
 * most POINTER_SIZE_MAX, which a larger one gives; anything else gives
 * POINTER_SIZE_DEFAULT. No theme has more. */
#define POINTER_SIZE_DEFAULT 24
#define POINTER_SIZE_MAX 256
int pointer_size(const char *xcursor_size);

/* The buffer a frame is drawn into, 0 or 1, or -1 for none until a release:
 * last the one shown last, -1 before any; busy, which the compositor holds;
 * sized, which have the size of the frame; acked, a configure answered and not
 * yet committed (UTIL19). */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked);

/* mwt's options for getopt; -e ends them, the rest is the command. */
#define MWT_OPTS "+f:a:T:g:mehv"

/* UTIL20: what the timer of synchronized output does after output: armed
 * anew where the mode is set and set more times (n, vt.sync_n) than when it
 * was armed last (*armed, which takes n then), kept where it is set and was
 * armed for this time, off where it is reset. */
#define SYNC_HOLD_MS 1000
enum sync_timer { SYNC_KEEP, SYNC_ARM, SYNC_OFF };
enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed);

/* UTIL21: whether the n bytes at s, the rest of what came at once after the
 * reset that ended a picture, hold a newer whole one: a set of 2026, and a
 * reset after it with no RIS between, as the VT core takes one. */
bool sync_newer(const char *s, size_t n);

#endif
