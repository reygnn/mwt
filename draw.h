/* draw.h - the pictures of the window in memory, without Wayland: buffers.c makes
 * them, frame.c picks the one of a frame, draw.c draws it from the VT core, the
 * selection and the font, and window.c tells the compositor. Only the rows that
 * changed are drawn, and of two pictures shown in turn each starts as the other
 * ended. What it promises: docs/RULES.md 2.12, DRAW1 and on. */
#ifndef DRAW_H
#define DRAW_H

#include <stdbool.h>
#include <stdint.h>

#include "font.h"
#include "look.h"
#include "sel.h"
#include "vt.h"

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
	/* Before a scroll moves picture i on in its pool: what shows it is to
	 * start at pixel row off of the pool. False where it cannot: the picture
	 * stays where it is, and its rows are copied (DRAW4). */
	bool (*scroll)(void *ud, int i, int off);
	/* a way taken; called only in a build with -DMWT_CHECK_REDRAW */
	void (*way)(void *ud, enum way w);
	void *ud;
};

/* The drawing of a window: its two pictures and what is kept of them from frame
 * to frame, in draw_priv.h, for draw.c and the tests that look inside (CHECK8). The
 * pictures' memory is the caller's (draw_picture_new()). */
struct draw;

/* no picture yet; NULL without the memory */
struct draw *draw_new(const struct draw_callbacks *cb);
/* not the pictures' memory */
void draw_free(struct draw *d);

/* The cells are new, as a zoom makes them: both pictures hold the old cells',
 * so all is drawn anew, a grid that stays too. A new grid needs no word: a
 * frame sees it (DRAW6). */
void draw_cells_new(struct draw *d, struct vt *vt);

/* Picture i, 0 or 1, is made anew: w x h pixels at the start of the pool_h pixel
 * rows at pool, which is the caller's memory. Its next frame draws it whole. The
 * drawing does not use the memory it had before again (DRAW9). */
void draw_picture_new(struct draw *d, int i, uint32_t *pool, int pool_h, int w, int h);

/* The picture shown, 0 or 1: the one of the last draw_frame(). -1 before
 * any (DRAW9). */
int draw_shown(const struct draw *d);
/* Whether picture i is w x h pixels: false before it is made (DRAW9). */
bool draw_picture_is(const struct draw *d, int i, int w, int h);
/* Whether picture i is there and of another size than the one shown (DRAW9). */
bool draw_picture_left(const struct draw *d, int i);
/* Picture i, not the one shown, is there no more: its memory may go (DRAW9). */
void draw_picture_gone(struct draw *d, int i);

/* A frame is drawn in three steps. draw_begin() is the first, before the
 * frame's picture is picked, for a window of w x h pixels: it marks the rows of
 * the cursor where that moved or looks otherwise, takes the selection's lines
 * and ticks off the rows the picture shown has as they are, where it is of
 * that size. False where that leaves nothing new and no configure waits for a
 * commit (acked): no frame. Then the caller picks the picture; with none to be
 * had, the next try begins anew. Then draw_frame(). DRAW3. */
bool draw_begin(struct draw *d, const struct draw_in *in, int w, int h, bool acked);

/* The last step: picture i of the frame draw_begin() began, which is the one
 * shown from here on. It catches up with the one shown before (or is that,
 * where the compositor let go of it), or is drawn anew whole: for a new grid,
 * in a picture made anew, and where the one shown is none of its size. Then the
 * block the VT core moved and the rows marked. What is new in it goes to
 * draw_callbacks.damage as it is drawn. After it the picture is the window
 * drawn from nothing (DRAW1), and what was told new is all that changed
 * (DRAW2). */
void draw_frame(struct draw *d, const struct draw_in *in, int i);

#ifdef MWT_CHECK_REDRAW
/* A way the caller knows of and draw.c does not: WAY_SEL_ENDS */
void draw_took(struct draw *d, enum way w);
/* For the tests: the picture shown, right after its frame, against the whole
 * grid drawn from scratch. The incremental path keeps what an earlier frame
 * drew, copies rows between the pictures and skips rows it is about to draw, and
 * relies on draw_row() covering each pixel of its row. False for a difference,
 * x,y the first pixel that has one. Without the memory for the other picture,
 * true. */
bool draw_check(const struct draw *d, const struct draw_in *in, int *x, int *y);
#else
#define draw_took(d, w) ((void)0)
#endif

#endif
