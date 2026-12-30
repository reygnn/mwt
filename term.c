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

void term_write(void *term, const char *s, size_t n)
{
	const struct term *t = term;
	while (n) {
		sel_hold(t->vt, t->sel); /* what the callbacks above are told of (SEL26) */
		size_t k = vt_write(t->vt, s, n);
		s += k;
		n -= k;
		if (!vt_sync_stopped(t->vt))
			continue; /* all of it taken */
		term_written(t);
		if (frame_due(t->frame))
			t->picture(t->ud);
	}
}
