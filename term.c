/* term.c - see term.h */
#include <stdbool.h>

#include "term.h"

/* The two callbacks come of vt_write() only: term_written() after it tells the frame
 * that something is new, also where a selection ends here. */

void term_renumber(void *term, int64_t from, int64_t n)
{
	const struct term *t = term;
	/* new lines came in between its lines: not what was selected (SEL19) */
	if (sel_renumber(t->vt, t->sel, from, n))
		sel_end(t->vt, t->sel);
}

void term_moved(void *term, int64_t lo, int64_t hi, int64_t n)
{
	const struct term *t = term;
	bool went;
	if (sel_rows_moved(t->vt, t->sel, lo, hi, n, &went) == SEL_ENDS) {
		if (went)
			draw_took(t->draw, WAY_SEL_ENDS);
		sel_end(t->vt, t->sel);
	}
}

void term_written(const struct term *t)
{
	/* the program wrote into a selected line or switched screens: the
	 * selection goes, the primary selection keeps what was selected (SEL18) */
	if (sel_overwritten(t->sel, t->vt))
		sel_end(t->vt, t->sel);
	sel_refit(t->vt, t->sel); /* one being dragged, over the text as it is now (SEL22) */
	vt_changed_start(t->vt);
	frame_output(t->frame);
}

size_t term_write(void *term, const char *s, size_t n)
{
	const struct term *t = term;
	size_t at = 0;
	while (at < n) {
		sel_hold(t->vt, t->sel); /* what the callbacks above are told of (SEL26) */
		at += vt_write(t->vt, s + at, n - at);
		if (!vt_sync_stopped(t->vt))
			break; /* all of it taken, or as much as goes at once (VT50) */
		term_written(t);
		if (frame_due(t->frame))
			t->picture(t->ud);
	}
	return at;
}
