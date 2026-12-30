/* frame_priv.h - what a window has out and what it waits for. For frame.c and the
 * tests that look inside; every other module has the functions of frame.h (RULES.md
 * CHECK8) */
#ifndef FRAME_PRIV_H
#define FRAME_PRIV_H

#include "frame.h"

struct frame {
	struct frame_callbacks cb;
	struct draw *draw;
	struct vt *vt;
	bool changed;    /* something is new since the last frame */
	bool configured; /* the first configure was acked */
	bool acked;      /* a configure acked and not yet committed */
	bool waits;      /* the last frame's callback is out */
	bool busy[2];    /* the pictures the compositor holds */
	int cw, ch;      /* the cells of the picture shown */
	unsigned armed;  /* the vt_sync_n() the timer was armed for */
};

#endif
