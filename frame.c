/* frame.c - see frame.h */
#include <stdlib.h>

#include "frame_priv.h"

struct frame *frame_new(const struct frame_callbacks *cb, struct draw *d, struct vt *vt)
{
	struct frame *f = calloc(1, sizeof *f);
	if (!f)
		return NULL;
	f->cb = *cb;
	f->draw = d;
	f->vt = vt;
	return f;
}

void frame_free(struct frame *f)
{
	free(f);
}

void frame_changed(struct frame *f)
{
	f->changed = true;
}

void frame_configure(struct frame *f)
{
	f->configured = true;
	f->acked = true;
	f->changed = true;
}

void frame_done(struct frame *f)
{
	f->waits = false;
}

/* the picture not shown, where it is of no use: FRAME8 */
static void give_back(struct frame *f)
{
	int other = 1 - draw_shown(f->draw);
	if (!f->busy[other] && draw_picture_left(f->draw, other))
		f->cb.gone(f->cb.ud, other);
}

void frame_released(struct frame *f, int i)
{
	f->busy[i] = false;
	give_back(f);
}

bool frame_configured(const struct frame *f)
{
	return f->configured;
}

bool frame_due(const struct frame *f) /* FRAME3, MWT4 */
{
	return f->changed && f->configured && (!f->waits || f->acked);
}

bool frame_due_done(const struct frame *f) /* FRAME4 */
{
	return frame_due(f) && !f->waits;
}

/* FRAME1 */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked)
{
	int i = last == 1, other = 1 - i;
	if (!busy[i] && (sized[i] || busy[other] || !sized[other]))
		return i;
	if (!busy[other])
		return other;
	/* made anew: the compositor keeps what it holds */
	if (acked && last >= 0 && !sized[other])
		return other;
	return -1;
}

enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed) /* FRAME2 */
{
	if (!set)
		return SYNC_OFF;
	if (n == *armed)
		return SYNC_KEEP;
	*armed = n;
	return SYNC_ARM;
}

/* Synchronized output ends: by its time, a new size (FRAME6) */
static void sync_end(struct frame *f)
{
	if (vt_sync_end(f->vt))
		f->changed = true;
	f->cb.timer(f->cb.ud, 0);
}

void frame_time_up(struct frame *f)
{
	sync_end(f);
}

void frame_output(struct frame *f)
{
	f->changed = true;
	switch (sync_timer(vt_mode(f->vt) & MODE_SYNC, vt_sync_n(f->vt), &f->armed)) {
	case SYNC_ARM:
		if (!f->cb.timer(f->cb.ud, SYNC_HOLD_MS)) {
			/* no timer: no hold, rather than one without end (FRAME6) */
			vt_set_sync_off(f->vt, true);
			sync_end(f);
		}
		break;
	case SYNC_OFF:
		sync_end(f);
		break;
	case SYNC_KEEP:
		break;
	}
}

enum frame_result frame_draw(struct frame *f, const struct draw_in *in, int w, int h)
{
	int last = draw_shown(f->draw);
	/* here, not where the size and the cells come, as output read after that
	 * may set 2026 anew before this (FRAME6) */
	if (last >= 0 && (!draw_picture_is(f->draw, last, w, h) || f->cw != in->cw || f->ch != in->ch))
		sync_end(f);
	if ((vt_mode(f->vt) & MODE_SYNC) && last >= 0) { /* FRAME7 */
		if (f->acked)
			f->cb.commit_shown(f->cb.ud);
		f->acked = false;
		return FRAME_HELD;
	}
	if (!draw_begin(f->draw, in, w, h, f->acked)) {
		f->changed = false;
		return FRAME_NOTHING;
	}

	const bool sized[2] = { draw_picture_is(f->draw, 0, w, h), draw_picture_is(f->draw, 1, w, h) };
	int i = frame_buffer(last, f->busy, sized, f->acked);
	if (i < 0 || (!sized[i] && !f->cb.picture(f->cb.ud, i, w, h)))
		return FRAME_NO_BUFFER; /* due still (FRAME5) */
	draw_frame(f->draw, in, i);
	f->waits = f->cb.commit(f->cb.ud, in, i);
	f->busy[i] = true;
	give_back(f);
	f->cw = in->cw;
	f->ch = in->ch;
	f->changed = false;
	f->acked = false;
	return FRAME_DRAWN;
}
