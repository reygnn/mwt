/* sel.h - the selection over the VT core's lines, without Wayland: mwt.c feeds
 * it the pointer and draws it, test_sel checks it headless. Lines are absolute
 * (vt_abs_line), so a selection stays on its text while the screen scrolls. */
#ifndef SEL_H
#define SEL_H

#include <stdbool.h>
#include <stdint.h>

#include "vt.h"

/* by click count: one click, a double click, a triple click */
enum { SEL_CHAR = 1, SEL_WORD, SEL_LINE };

/* Anchor (aa, ac) and moving end (ea, ec), as the pointer left them, and from
 * them the range as drawn and copied (sel_fit()): both ends included, its begin
 * (ra, ca) before its end (rb, cb). A word or a line may reach rows above and
 * below the two ends, where its line wraps. All four go with their text. */
struct sel {
	bool active, dragging;
	int mode;
	int64_t aa, ea;
	int ac, ec;
	int64_t ra, rb;
	int ca, cb;
};

/* the last press of the left button, to count clicks */
struct clicks {
	uint32_t time;
	int count, col;
	int64_t abs;
};

/* The range from the anchor and the end: a word selection grown to whole words
 * at both ends, a line selection to whole lines (cb INT_MAX), each over the rows
 * its line wraps into. What sets an end does it; whoever sets one by hand calls
 * it. SEL1 to SEL4. */
void sel_fit(const struct vt *vt, struct sel *s);

/* Whether the cell at line abs, column col, span columns wide, is in the range
 * (SEL1, SEL5). */
bool sel_covers(int64_t ba, int bc, int64_t ea, int ec, int64_t abs, int col, int span);

/* The selected text as UTF-8: trailing blanks go, a line that wraps joins the
 * next. NULL when nothing is selected or out of memory; the caller frees it.
 * SEL5 to SEL8. */
char *sel_text(const struct vt *vt, const struct sel *s);

/* The rows shown of absolute lines a to b get drawn anew (SEL9). */
void sel_mark_lines(struct vt *vt, int64_t a, int64_t b);

/* The rows a selection is shown on get drawn anew; nothing when it is not
 * active. Before it changes or goes, and after: marking all redrew the window at
 * every click. SEL10. */
void sel_mark(struct vt *vt, const struct sel *s);

/* A press of the left button at line abs, column col, at time ms: a click on the
 * cell of the last one within double_ms counts on, up to three, then from one.
 * Starts a drag; a double or triple click selects at once. SEL11, SEL12. */
void sel_press(const struct vt *vt, struct sel *s, struct clicks *c, uint32_t time,
	       int64_t abs, int col, uint32_t double_ms);

/* Shift and the left button: the end moves there, the anchor stays (SEL13). */
void sel_extend(const struct vt *vt, struct sel *s, int64_t abs, int col);

/* The pointer, dragging, is at abs, col: true when the selection changed, and
 * then the rows it changed are marked (SEL14, SEL15). */
bool sel_drag(struct vt *vt, struct sel *s, int64_t abs, int col);

/* After output, once sel_overwritten() was asked: a word or a line being dragged
 * grows over the text as it is now, and the rows where that changed it are
 * marked. One that is done keeps its range: output that changes it ends it
 * (SEL22). */
void sel_refit(struct vt *vt, struct sel *s);

/* Lines from from on count n more (vt_callbacks.renumber): *abs follows its
 * text, and so do both ends of s (SEL16). True when that puts new lines into
 * s: one that is done with a line before from and one at or behind it. The
 * lines behind moved on and those that came in between were not selected:
 * the caller ends it (SEL19). */
void sel_renumber_line(int64_t *abs, int64_t from, int64_t n);
bool sel_renumber(struct sel *s, int64_t from, int64_t n);

/* Lines lo to hi scrolled in place by n, as vt_callbacks.moved says it. A
 * selection that is done goes with its text: SEL_STAYS. Lines of it that
 * went are no longer part of it, and it begins in column 0 of the first that
 * stayed or ends with the last that stayed: SEL_CUT. Outside lo to hi it is
 * not touched. SEL_ENDS when it lies across lo or hi, where other lines came
 * in between its own, when all of it went, or, with vt, when output changed a
 * line of it that went (vt_went_changed()): the caller ends it. Of one
 * being dragged each end in the lines that stayed goes along, one in a line
 * that went goes to the nearest that stayed, column 0 of the first or the
 * end of the last, and it never ends: lines that come in between its ends
 * are part of it (SEL19). */
enum sel_moved { SEL_STAYS, SEL_ENDS, SEL_CUT };
enum sel_moved sel_moved(struct sel *s, const struct vt *vt, int64_t lo, int64_t hi, int64_t n);
/* The same lines for the press before: it goes with its text, and where its
 * line went no press is on its cell, so the next counts one (SEL11). */
void sel_clicks_moved(struct clicks *c, int64_t lo, int64_t hi, int64_t n);

/* vt_callbacks.moved for a selection that is drawn and the press before it:
 * sel_clicks_moved() and sel_moved() for lines lo to hi scrolled in place by
 * n, and the rows marked that the selection was on and those it is on after.
 * Returns what sel_moved() says: with SEL_ENDS the caller ends s, and the rows
 * its lines that stayed went to are marked too, where their pixels go with
 * the block; *went says whether it had such lines (SEL21). */
enum sel_moved sel_rows_moved(struct vt *vt, struct sel *s, struct clicks *c, int64_t lo,
			      int64_t hi, int64_t n, bool *went);

/* The terminal was resized: s ends, also one being dragged, and the next
 * press counts one (SEL20). */
void sel_resized(struct sel *s, struct clicks *c);

/* Whether output ends s: one that is done, not one being dragged, where
 * vt_changed() says one of its lines changed; and any, also one being
 * dragged, where vt_switched() says the screens were switched (SEL18). */
bool sel_overwritten(const struct sel *s, const struct vt *vt);

/* Everything down to the last line with text, the scrollback and the screen,
 * on the alternate screen only that; false when there is no text (SEL17). */
bool sel_all(const struct vt *vt, struct sel *s);

#endif
