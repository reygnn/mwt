/* draw_priv.h - what the drawing keeps: the window's two pictures and what is
 * known of them. For draw.c and the tests that look inside; every other module
 * has the functions of draw.h (RULES.md CHECK8) */
#ifndef DRAW_PRIV_H
#define DRAW_PRIV_H

#include <stddef.h>

#include "draw.h"

/* A picture's memory: w x h pixels in a pool, which a scroll moves it on in */
struct draw_buf {
	uint32_t *pool_data;
	int pool_h;               /* pixel rows */
	uint32_t *data;           /* the picture, w x h, in the pool */
	int w, h;
	size_t size;
	bool fresh;               /* made anew, no frame drawn in it yet */
};

struct draw {
	struct draw_callbacks cb;
	struct draw_buf bufs[2];
	int shown;         /* of bufs: the one of the last frame, -1 before any */
	struct sel_range sp; /* the selection as a frame draws it, from draw_begin(), */
	bool sel;            /* and whether there is one */
	uint8_t *differ;   /* per pixel row: may differ between the two buffers */
	int differ_h;
	/* the other buffer's pixel rows lag_y0 to lag_y1 (not included) are to move
	 * up by lag_px before differ holds for them: what a scroll moved in the last */
	int lag_y0, lag_y1, lag_px;
	bool cells_new;    /* other cells, not yet drawn whole */
	int last_cols, last_rows; /* the grid of the last frame drawn */
	int last_cx, last_cy; /* the cursor as the last frame drawn had it */
	bool last_shown, last_focused;
	enum cursor_style last_style;
	/* the rows of the picture shown (row_shown()); next_marks and next_ok
	 * the marks of rows as they are now, while a frame is drawn */
	struct pic_row *pic;
	struct cell *pic_mem;
	struct row_marks *next_marks;
	bool *next_ok;
	int pic_cols, pic_rows;
};

#ifdef MWT_CHECK_REDRAW
/* draw_check() of any pixels b, as those a compositor would show, against the
 * frame begun last */
bool draw_check_buf(const struct draw *d, const struct draw_in *in, const struct draw_buf *b,
		    int *x, int *y);
#endif

#endif
