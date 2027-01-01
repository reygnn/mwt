/* show.c - see show.h */
#include "fail.h"
#include "show.h"
#include "util.h"

/* buffers_new()'s released */
static void buffer_released(void *ud, int i)
{
	struct show *s = ud;
	frame_released(s->frame, i);
}

/* ---- frame.h's callbacks ------------------------------------------------- */

/* frame_callbacks.gone */
static void frame_gone(void *ud, int i)
{
	struct show *s = ud;
	buffers_drop(s->bufs, i);
	draw_picture_gone(s->draw, i);
}

/* frame_callbacks.picture */
static bool frame_picture(void *ud, int i, int w, int h)
{
	struct show *s = ud;
	int rows;
	void *mem = buffers_make(s->bufs, i, w, h, &rows);
	if (mem) {
		draw_picture_new(s->draw, i, mem, rows, w, h);
		return true;
	}
	/* nothing shown yet: the window would never appear, the shell would run
	 * unseen */
	if (draw_shown(s->draw) < 0)
		die("no buffer for the first frame");
	return false;
}

/* frame_callbacks.commit */
static bool frame_commit(void *ud, const struct draw_in *in, int i)
{
	struct show *s = ud;
#ifdef MWT_CHECK_REDRAW
	int x, y;
	if (!draw_check(s->draw, in, &x, &y))
		notice("redraw check failed at %d,%d", x, y);
#else
	(void)in;
#endif
	return window_show(s->window, buffers_wl(s->bufs, i));
}

/* frame_callbacks.commit_shown */
static void frame_commit_shown(void *ud)
{
	struct show *s = ud;
	window_commit(s->window);
}

/* frame_callbacks.timer */
static bool frame_timer(void *ud, int ms)
{
	struct show *s = ud;
	return timer_set(s->sync_fd, ms * TIMER_MS, 0);
}

/* ---- draw.h's callbacks -------------------------------------------------- */

/* draw_callbacks.scroll */
static bool draw_scroll(void *ud, int i, int off)
{
	struct show *s = ud;
	return buffers_scroll(s->bufs, i, off);
}

/* draw_callbacks.damage */
static void draw_damage(void *ud, int x, int y, int w, int h)
{
	struct show *s = ud;
	window_damage(s->window, x, y, w, h);
}

#ifdef MWT_CHECK_REDRAW
/* draw_callbacks.way, for tests/redraw.py: each way on stderr the first time
 * this window takes it */
static void draw_way(void *ud, enum way w)
{
	(void)ud;
	static const char *const name[WAY_COUNT] = {
		"full", "catch-up", "lag", "scroll", "scroll-copy", "region", "whole",
		"anew", "too-tall", "same", "shown", "none", "sel-ends",
	};
	static bool said[WAY_COUNT];
	if (!said[w])
		notice("redraw way: %s", name[w]);
	said[w] = true;
}
#endif

/* ---- the picture --------------------------------------------------------- */

bool show_open(struct show *s, struct window *window, struct vt *vt,
	       const struct look_colors *col)
{
	struct draw_callbacks dcb = { .damage = draw_damage, .scroll = draw_scroll, .ud = s };
#ifdef MWT_CHECK_REDRAW
	dcb.way = draw_way;
#endif
	const struct frame_callbacks fcb = { .picture = frame_picture, .gone = frame_gone,
		.commit = frame_commit, .commit_shown = frame_commit_shown, .timer = frame_timer,
		.ud = s };
	*s = (struct show){ .window = window, .col = *col, .sync_fd = timer_new() };
	look_palette(s->palette, s->col.palette);
	vt_set_sync_off(vt, s->sync_fd < 0); /* MWT2 */
	s->bufs = buffers_new(buffer_released, s);
	s->draw = draw_new(&dcb);
	s->frame = s->draw ? frame_new(&fcb, s->draw, vt) : NULL;
	return s->bufs && s->frame;
}

void show_time_up(struct show *s)
{
	if (timer_ticks(s->sync_fd)) /* not set anew since the poll */
		frame_time_up(s->frame);
}
