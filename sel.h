/* sel.h - the selection over the VT core's lines, without Wayland: pointer.c gives
 * it the presses and the drags, term.c the output, and draw.c draws it. test_sel
 * checks it headless. Lines are absolute (vt_abs_line()), so a selection stays on
 * its text while the screen scrolls. */
#ifndef SEL_H
#define SEL_H

#include <stdbool.h>
#include <stdint.h>

#include "vt.h"

/* A selection and the last press of the left button, which the next one may
 * count on from. What it keeps is in sel_priv.h, for sel.c and the tests that
 * look inside (CHECK8). */
struct sel;

/* none selected and no press before (SEL24); NULL without the memory */
struct sel *sel_new(void);
void sel_free(struct sel *s);

/* something is selected */
bool sel_active(const struct sel *s);
/* the button is held since a press: what the pointer does next is a drag */
bool sel_dragging(const struct sel *s);

/* The range as drawn and copied, both ends included, its begin (ba, bc) before
 * its end (ea, ec): a word or a line may reach rows above and below the cells
 * the pointer was on, where its line wraps, and ec is INT_MAX for a whole row. */
struct sel_range {
	int64_t ba, ea;
	int bc, ec;
};
/* The range of s, false and all 0 with nothing selected (SEL1). */
bool sel_range(const struct sel *s, struct sel_range *r);

/* Whether the cell at line abs, column col, span columns wide, is in r (SEL1,
 * SEL5). */
bool sel_covers(const struct sel_range *r, int64_t abs, int col, int span);

/* The selected text as UTF-8: trailing blanks go, a line that wraps joins the
 * next. NULL when nothing is selected or out of memory; the caller frees it.
 * SEL5 to SEL8. */
char *sel_text(const struct vt *vt, const struct sel *s);

/* The rows a selection is shown on get drawn anew; nothing when it is not
 * active. Before it changes or goes, and after: marking all redrew the window at
 * every click. SEL10. */
void sel_mark(struct vt *vt, const struct sel *s);

/* A press of the left button at line abs, column col, at time ms: a click on the
 * cell of the last one within double_ms counts on, up to three, then from one.
 * Starts a drag; a double or triple click selects at once. SEL11, SEL12. */
void sel_press(const struct vt *vt, struct sel *s, uint32_t time, int64_t abs, int col,
	       uint32_t double_ms);

/* Shift and the left button: the end moves there, the anchor stays (SEL13). */
void sel_extend(const struct vt *vt, struct sel *s, int64_t abs, int col);

/* The pointer, dragging, is at abs, col: true when the selection changed, and
 * then the rows it changed are marked (SEL14, SEL15). */
bool sel_drag(struct vt *vt, struct sel *s, int64_t abs, int col);

/* The button is let go: the drag is over, and what it selected stays. Whether
 * something is selected (SEL25). */
bool sel_let_go(struct sel *s);

/* The selection ends, also one being dragged, and the rows it was on are
 * marked; the press before stays. Whether there was one (SEL25). */
bool sel_end(struct vt *vt, struct sel *s);

/* After output, once sel_overwritten() was asked: a word or a line being dragged
 * grows over the text as it is now, and the rows where that changed it are
 * marked. One that is done keeps its range: output that changes it ends it
 * (SEL22). */
void sel_refit(struct vt *vt, struct sel *s);

/* The VT core tells when a line moves that s or the press before is on, and of
 * no other (vt_hold()): to be said before each vt_write(). As the lines move in
 * it, sel_renumber() and sel_rows_moved() say it anew (SEL26). */
void sel_hold(struct vt *vt, const struct sel *s);

/* Lines from from on count n more (vt_callbacks.renumber): both ends of s
 * follow their text (SEL16), and so does the press before (SEL11). True when
 * that puts new lines into s: one that is done with a line before from and one
 * at or behind it. The lines behind moved on and those that came in between
 * were not selected: the caller ends it (SEL19). */
bool sel_renumber(struct vt *vt, struct sel *s, int64_t from, int64_t n);

/* What became of a selection where lines lo to hi scrolled in place by n. One
 * that is done goes with its text: SEL_STAYS. Lines of it that went are no
 * longer part of it, and it begins in column 0 of the first that stayed or
 * ends with the last that stayed: SEL_CUT. Outside lo to hi it is not touched.
 * SEL_ENDS when it lies across lo or hi, where other lines came in between its
 * own, when all of it went, or when output changed a line of it that went
 * (vt_went_changed()): the caller ends it. Of one being dragged each end in the
 * lines that stayed goes along, one in a line that went goes to the nearest
 * that stayed, column 0 of the first or the end of the last, and it never ends:
 * lines that come in between its ends are part of it (SEL19). */
enum sel_moved { SEL_STAYS, SEL_ENDS, SEL_CUT };

/* Lines lo to hi scrolled in place by n, as vt_callbacks.moved says it: the
 * selection and the press before go with their text, and the rows the
 * selection was on are marked and those it is on after. The press where its
 * line went is on no cell, so the next counts one (SEL11). With SEL_ENDS the
 * caller ends s, and the rows its lines that stayed went to are marked too,
 * where their pixels go with the block; *went says whether it had such lines (SEL21). */
enum sel_moved sel_rows_moved(struct vt *vt, struct sel *s, int64_t lo, int64_t hi, int64_t n,
			      bool *went);

/* The terminal was resized, or had no memory for it and stays as it was: s
 * ends as with sel_end(), and the next press counts one (SEL20). */
void sel_resized(struct vt *vt, struct sel *s);

/* Whether output ends s: one that is done, not one being dragged, where
 * vt_changed() says one of its lines changed; and any, also one being
 * dragged, where vt_switched() says the screens were switched (SEL18). */
bool sel_overwritten(const struct sel *s, const struct vt *vt);

/* Everything down to the last line with text, the scrollback and the screen,
 * on the alternate screen only that; false when there is no text. The rows
 * selected before and after are marked (SEL17). */
bool sel_all(struct vt *vt, struct sel *s);

#endif
