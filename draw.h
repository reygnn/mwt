/* draw.h - the pictures of the window in memory, without Wayland: mwt.c picks
 * the buffer of a frame and tells the compositor, draw.c draws the frame from
 * the VT core, the selection and the font. Only the rows that changed are
 * drawn, and of two pictures shown in turn each starts as the other ended.
 * What it promises: docs/RULES.md 2.12, DRAW1 and on. */
#ifndef DRAW_H
#define DRAW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "font.h"
#include "look.h"
#include "sel.h"
#include "vt.h"

/* A picture's memory: w x h pixels in a pool, which a scroll moves it on in */
struct draw_buf {
	uint32_t *pool_data;
	int pool_h;               /* pixel rows */
	uint32_t *data;           /* the picture, w x h, in the pool */
	int w, h;
	size_t size;
};

/* What a picture is drawn from */
struct draw_in {
	struct vt *vt;
	const struct sel *sel;
	struct font *font;
	int cw, ch, ascent, pad;
	const uint32_t *palette; /* 256 */
	const struct look_colors *col;
	bool focused;
};

/* Each way a frame comes to its picture: a build with -DMWT_CHECK_REDRAW says
 * each as it takes it (draw_callbacks.way). The check of each frame against a
 * full redraw (draw_check()) says nothing of a way no scene took; with these
 * a test asks for every one. */
enum way {
	WAY_FULL,        /* all of it drawn anew */
	WAY_CATCH_UP,    /* the rows that differ copied from the buffer shown */
	WAY_LAG,         /* what a scroll moved in the buffer shown moved here too */
	WAY_SCROLL,      /* the picture started further on in its pool */
	WAY_SCROLL_COPY, /* and at the pool's end copied to its start */
	WAY_REGION,      /* the rows of a region copied */
	WAY_WHOLE,       /* the whole picture moved for a block with rows outside it */
	WAY_ANEW,        /* a block that moved, each of its rows marked: drawn anew */
	WAY_TOO_TALL,    /* a block in a grid taller than the buffer: drawn anew */
	WAY_SAME,        /* a block moved in the buffer shown last */
	WAY_SHOWN,       /* a row marked that the picture has as it is */
	WAY_NONE,        /* nothing new: no commit */
	WAY_SEL_ENDS,    /* a move ended the selection: the rows it went to marked */
	WAY_COUNT
};

struct draw_callbacks {
	/* w x h pixels of the picture at x,y are new; as a frame is drawn. All
	 * of them together are what the frame changed (DRAW2). */
	void (*damage)(void *ud, int x, int y, int w, int h);
	/* Before a scroll moves b on in its pool: what shows it is to start at
	 * pixel row off of the pool. False where it cannot: b stays where it is,
	 * and its rows are copied (DRAW4). */
	bool (*scroll)(void *ud, const struct draw_buf *b, int off);
	/* a way taken; called only in a build with -DMWT_CHECK_REDRAW */
	void (*way)(void *ud, enum way w);
	void *ud;
};

#ifdef MWT_CHECK_REDRAW
#define way(d, w) ((d)->cb.way((d)->cb.ud, w))
#else
#define way(d, w) ((void)0)
#endif

/* The selection's lines as a frame draws it, from draw_begin() */
struct draw_span {
	int64_t ba, ea;
	int bc, ec;
};

/* What the drawing keeps from frame to frame */
struct draw {
	struct draw_callbacks cb;
	struct draw_buf bufs[2];
	uint8_t *differ;   /* per pixel row: may differ between the two buffers */
	int differ_h;
	/* the other buffer's pixel rows lag_y0 to lag_y1 (not included) are to move
	 * up by lag_px before differ holds for them: what a scroll moved in the last */
	int lag_y0, lag_y1, lag_px;
	bool grid_new;     /* a new grid not yet drawn whole */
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

/* The cells are new, as a zoom makes them: the old cells' picture is in both
 * buffers, and the rows as shown (row_shown()) are that picture's: all drawn
 * anew, a grid that stays too (DRAW6). */
void draw_cells_new(struct draw *d, struct vt *vt);

/* The grid at cols x rows, with what hangs on it: drawn whole, the selection
 * and the clicks. False without the memory: the old grid stays, the rest of
 * the window empty (DRAW6). */
bool draw_resize(struct draw *d, struct vt *vt, struct sel *sel, struct clicks *clicks,
		 int cols, int rows);

#ifdef MWT_CHECK_REDRAW
/* For the tests: the picture b of a frame against the whole grid drawn from
 * scratch. The incremental path keeps what an earlier frame drew, copies rows
 * between the buffers and skips rows it is about to draw, and relies on
 * draw_row() covering each pixel of its row. False for a difference, x,y the
 * first pixel that has one. Without the memory for the other picture, true. */
bool draw_check(const struct draw_in *in, const struct draw_buf *b,
		const struct draw_span *sp, int *x, int *y);
#endif

/* A frame is drawn in three steps. draw_begin() is the first, before the
 * frame's buffer is picked: it marks the rows of the cursor where that moved
 * or looks otherwise, which buffer_catch_up() must find marked, takes the selection's lines (sp) and
 * ticks off the rows the picture shown has as they are: last, where it is
 * w x h pixels, NULL for none. False where that leaves nothing new and no
 * configure waits for a commit (acked): no frame. Then the caller picks the
 * buffer; with none to be had, the next try begins anew. Then draw_frame().
 * DRAW3. */
bool draw_begin(struct draw *d, const struct draw_in *in, const struct draw_buf *last,
		int w, int h, bool acked, struct draw_span *sp);

/* The last step: the picture b of the frame draw_begin() began, with sp from
 * there. It catches up with last, the one shown (b itself where the
 * compositor let go of it, NULL for none), or is drawn anew whole: for a new
 * grid, in a b made for this frame (fresh), and where last is none of its
 * size. Then the block the VT core moved and the rows marked. What is new in
 * it goes to draw_callbacks.damage as it is drawn. After it b is the window
 * drawn from nothing (DRAW1), and what was told new is all that changed
 * (DRAW2). */
void draw_frame(struct draw *d, const struct draw_in *in, struct draw_buf *b,
		const struct draw_buf *last, bool fresh, const struct draw_span *sp);

#endif
