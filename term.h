/* term.h - what output of the program does to the window: to the terminal, to the
 * selection over it, and to the frames, in the order these need it. The program's
 * bytes are parsed in vt.c, what a selection does as its lines go is in sel.c, and
 * when a frame goes out in frame.c; none of them knows the others. Without Wayland:
 * mwt.c reads the bytes and draws. test_term checks it, and test_draw and make fuzz
 * FUZZ=draw write all their output through it. */
#ifndef TERM_H
#define TERM_H

#include <stddef.h>
#include <stdint.h>

#include "draw.h"
#include "frame.h"
#include "sel.h"
#include "vt.h"

/* What it is about, all of it the caller's. vt is to have been made with
 * term_moved() and term_renumber() among its callbacks, this as their ud, and to
 * stop at a picture (vt_set_sync_stop()); whether it stops after much work
 * (vt_set_work_stop()) is the caller's to say. */
struct term {
	struct vt *vt;
	struct sel *sel;
	struct draw *draw;
	struct frame *frame;
	/* A picture ended in the middle of output, and a frame is due (frame_due()): to
	 * be drawn and sent at once, before the output after it is written */
	void (*picture)(void *ud);
	void *ud;
};

/* n bytes of output, term a struct term: shell_turn.got. A reset of synchronized
 * output ends a picture of the program's: the last one of what came at once is
 * drawn before the output after it, which may set the mode again, where a frame can
 * go out now (MWT2, VT49). Where none can, it is not drawn. The bytes taken: all
 * but where vt stops for the time they take (VT50, SHELL24). */
size_t term_write(void *term, const char *s, size_t n);

/* The output there was is written: what it changed counts now, for the selection,
 * the frame and the timer of synchronized output. Not where there was none. */
void term_written(const struct term *t);

/* vt_callbacks.renumber. A region from the first row scrolled into the history:
 * what is below it keeps its place on the screen, and so must the selection and
 * the click that may become a double click on it. Without, the selection slipped
 * onto the line above while its pixels stayed. */
void term_renumber(void *term, int64_t from, int64_t n);

/* vt_callbacks.moved. Rows scrolled in place: a selection there goes with its text
 * and loses the lines that went; it ends where it lies across the rows' first or
 * last (SEL19), with the rows marked that it is drawn otherwise on (SEL21). */
void term_moved(void *term, int64_t lo, int64_t hi, int64_t n);

#endif
