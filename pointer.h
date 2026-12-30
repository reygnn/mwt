/* pointer.h - what the pointer over the window does: whose a button, a move and
 * a step of the wheel are, the program's or the selection's, and the view's scroll
 * as a drag goes past the text. Without Wayland: seat.c hands the events on, mwt.c does
 * what the callbacks say. What a report is made of is input.c's, what a selection
 * takes sel.c's. test_pointer checks it.
 *
 * The rules of pointer.c are here, POINTER1 to POINTER7 (RULES.md 1.2). */
#ifndef POINTER_H
#define POINTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sel.h"
#include "vt.h"

struct pointer_callbacks {
	/* n bytes of a report, for the program; the view stays */
	void (*report)(void *ud, const char *s, size_t n);
	/* n bytes as from a key: the view goes back to the screen */
	void (*key)(void *ud, const char *s, size_t n);
	/* The selection or the view is another: there is a frame to draw */
	void (*changed)(void *ud);
	/* What is selected goes to the primary selection */
	void (*copy)(void *ud);
	/* The primary selection goes to the program */
	void (*paste)(void *ud);
	/* pointer_tick() is due every so often from now on, or no more. Called only
	 * where that changes, so a timer that runs is not set anew. */
	void (*timer)(void *ud, bool on);
	void *ud;
};

/* How far things go, of config.h */
struct pointer_config {
	int wheel_lines;       /* rows, or arrow keys, a step of the wheel */
	double touchpad_step;  /* pixels a step */
	uint32_t double_ms;    /* sel_press()'s */
};

/* The window at an event: what it shows, how large its cells are, how high it is
 * in pixels, and the VT_MOD_* bits in effect (input_mods()). */
struct pointer_in {
	struct vt *vt;
	struct sel *sel;
	int pad, cw, ch, height;
	unsigned mods;
};

/* Where the pointer is and what it holds, in pointer_priv.h, for pointer.c and the
 * tests that look inside (CHECK8). */
struct pointer;

/* not over the window, nothing held; NULL without the memory */
struct pointer *pointer_new(const struct pointer_callbacks *cb, const struct pointer_config *cfg);
void pointer_free(struct pointer *p);

/* ---- where it is --------------------------------------------------------- */

/* At x, y in the window's pixels, on the cell INPUT26 says. No move: nothing is
 * reported, and no drag goes on. */
void pointer_enter(struct pointer *p, const struct pointer_in *in, double x, double y);

/* It left the window, or there is none any more.
 *
 * POINTER1. The buttons held count as let go then, each as if its release had come
 * where the pointer was last, in the order of struct buttons: their release goes to
 * no one, or comes to a window that does not know of the press. A program in mouse
 * mode would wait for it, and a drag would go on with the pointer's return, its view
 * scrolling at an edge with no button down. sway's hide_cursor when-typing leaves a
 * window so at any key. A release that comes after all is of no button held. */
void pointer_leave(struct pointer *p, const struct pointer_in *in);

/* The grid or the cells are new.
 *
 * POINTER2. The cell of a pointer over the window is that of the grid there is now,
 * though it did not move: a smaller grid clamps it. */
void pointer_resized(struct pointer *p, const struct pointer_in *in);

/* It moved.
 *
 * POINTER3. A move is the program's where INPUT23 says, reported where INPUT25
 * does. Any other moves the end of a selection being dragged (SEL14), and does
 * nothing without one. */
void pointer_motion(struct pointer *p, const struct pointer_in *in, double x, double y);

/* ---- its buttons ---------------------------------------------------------- */

/* The evdev button, at time in milliseconds.
 *
 * POINTER4. What a button that is not the program's (INPUT21) does:
 *
 *   left, pressed             begins a selection there (SEL11, SEL12)
 *   left, pressed with Shift  extends the one there is (SEL13); without one it
 *                             begins one
 *   left, let go              ends the drag; what is selected is copied
 *   middle, pressed           pastes the primary selection
 *   any other                 nothing */
void pointer_button(struct pointer *p, const struct pointer_in *in, uint32_t time,
		    uint32_t evdev, bool press);

/* The timer is due.
 *
 * POINTER5. While a selection is dragged above the text or below it (INPUT33) the
 * view scrolls a row a tick, and the selection's end goes with it, whether the
 * pointer moves or rests: how often it moves changes nothing. The move past the text
 * starts the timer. A tick that finds no way to go stops it: the drag ended, the
 * pointer is back over the text or gone, a resize ended the selection (SEL20), or
 * the view is at the end of the history. */
void pointer_tick(struct pointer *p, const struct pointer_in *in);

/* ---- the wheel and the touchpad ------------------------------------------- */

/* What comes of an axis within a frame, INPUT29 to INPUT32 */
void pointer_axis(struct pointer *p, unsigned axis, double v);
void pointer_axis_discrete(struct pointer *p, unsigned axis, int n);
void pointer_axis_stop(struct pointer *p, unsigned axis);

/* wl_pointer.frame: what came of the axes is done now.
 *
 * POINTER6. A step does what INPUT27 says. As a report it is a press at the
 * pointer's cell, and sideways a release behind it: buttons 6 and 7 come up again,
 * as in xterm, 4 and 5 do not. As arrow keys it is wheel_lines of them.
 *
 * POINTER7. A step that moves the view moves it by wheel_lines rows, with Shift by a
 * page less a row. */
void pointer_frame(struct pointer *p, const struct pointer_in *in);

#endif
