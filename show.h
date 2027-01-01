/* show.h - the window's picture, from the cells to the compositor: joins draw.c, which
 * draws it, frame.c, which says when it goes out and in which buffer, buffers.c, which
 * has its memory, and window.c, which sends it. Of these only frame.c knows another,
 * draw.c. With the colors it is drawn in and the timer of synchronized output. What
 * goes out when is their rules' (DRAW, FRAME, MWT2, MWT4); tests/display.py,
 * tests/window.py and tests/wayland.py check that it is brought together right. */
#ifndef SHOW_H
#define SHOW_H

#include <stdbool.h>
#include <stdint.h>

#include "buffers.h"
#include "draw.h"
#include "frame.h"
#include "look.h"
#include "vt.h"
#include "window.h"

/* What it brings together. mwt.c tells frame what is new and has it draw, tells draw
 * of new cells, and bufs of the compositor's wl_shm. */
struct show {
	struct window *window; /* the caller's */
	struct draw *draw;
	struct frame *frame;
	struct buffers *bufs;   /* draw_shown() of them the one shown */
	struct look_colors col; /* config.h's */
	uint32_t palette[256];  /* 0 to 15 from col, the rest fixed */
	int sync_fd;            /* synchronized output ends (FRAME6): then show_time_up() */
};

/* Without a picture, for the window and the terminal, which both outlive it, as s
 * stays where it is. Without a timer vt has no 2026 (MWT2). False without the memory;
 * where there is none for the first picture, mwt ends as it is drawn. */
bool show_open(struct show *s, struct window *window, struct vt *vt,
	       const struct look_colors *col);

/* sync_fd is readable */
void show_time_up(struct show *s);

#endif
