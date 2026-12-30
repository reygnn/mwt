/* sel_priv.h - what a selection keeps, and the steps its functions are made of.
 * For sel.c and the tests that look inside; every other module has the
 * functions of sel.h (RULES.md CHECK8) */
#ifndef SEL_PRIV_H
#define SEL_PRIV_H

#include "sel.h"

/* by click count: one click, a double click, a triple click */
enum { SEL_CHAR = 1, SEL_WORD, SEL_LINE };

/* the last press of the left button, to count clicks */
struct clicks {
	uint32_t time;
	int count, col;
	int64_t abs; /* INT64_MIN for on no cell */
};

/* Anchor (aa, ac) and moving end (ea, ec), as the pointer left them, and from
 * them the range as drawn and copied (sel_fit()): both ends included, its begin
 * (ra, ca) before its end (rb, cb). All four go with their text. */
struct sel {
	bool active, dragging;
	int mode;
	int64_t aa, ea;
	int ac, ec;
	int64_t ra, rb;
	int ca, cb;
	struct clicks clicks;
};

/* The range from the anchor and the end: a word selection grown to whole words
 * at both ends, a line selection to whole lines (cb INT_MAX), each over the rows
 * its line wraps into. What sets an end does it; whoever sets one by hand calls
 * it. SEL1 to SEL4. */
void sel_fit(const struct vt *vt, struct sel *s);

/* The rows shown of absolute lines a to b get drawn anew (SEL9). */
void sel_mark_lines(struct vt *vt, int64_t a, int64_t b);

/* sel_renumber() without the VT core told what s holds then */
bool sel_renumber_ends(struct sel *s, int64_t from, int64_t n);
/* sel_renumber() for one line: *abs follows its text (SEL16). */
void sel_renumber_line(int64_t *abs, int64_t from, int64_t n);

/* sel_rows_moved() for the selection alone, and for the press before alone;
 * neither marks a row. Without vt it is not asked whether output changed a line
 * that went. SEL19, SEL11. */
enum sel_moved sel_moved(struct sel *s, const struct vt *vt, int64_t lo, int64_t hi, int64_t n);
void sel_clicks_moved(struct clicks *c, int64_t lo, int64_t hi, int64_t n);

#endif
