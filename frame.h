/* frame.h - when a frame of the window goes out and in which of its two
 * buffers, and what synchronized output holds back: the state of the window
 * towards the compositor, without Wayland. draw.c draws the picture, buffers.c has
 * its memory and window.c tells the compositor, which show.c asks them for in the
 * callbacks. test_frame checks it.
 *
 * The rules of frame.c are here, FRAME1 to FRAME8 (RULES.md 1.2). */
#ifndef FRAME_H
#define FRAME_H

#include <stdbool.h>

#include "draw.h"
#include "vt.h"

/* What frame_draw() and the timer need done */
struct frame_callbacks {
	/* Picture i, 0 or 1, made anew at w x h pixels, and draw_picture_new()
	 * told. False without the memory: the old one stays. */
	bool (*picture)(void *ud, int i, int w, int h);
	/* Picture i, not the one shown and not held, is done with: its memory
	 * goes, and draw_picture_gone() is told (FRAME8). */
	void (*gone)(void *ud, int i);
	/* Picture i, just drawn from in, goes to the compositor, with a frame
	 * callback asked for, the one asked for before it done with (MWT4).
	 * Whether frame_done() will come: false without the memory for one. */
	bool (*commit)(void *ud, const struct draw_in *in, int i);
	/* The commit alone that a configure acked waits for: the picture shown
	 * stays, and so does the wait for its frame callback. */
	void (*commit_shown)(void *ud);
	/* frame_time_up() is due in ms milliseconds, set anew where it was; 0:
	 * no more. False where it cannot be set. */
	bool (*timer)(void *ud, int ms);
	void *ud;
};

/* What a window has out and what it waits for, in frame_priv.h, for frame.c and
 * the tests that look inside (CHECK8). */
struct frame;

/* Of the pictures of d, drawn from vt; both are the caller's and outlive it. NULL
 * without the memory. */
struct frame *frame_new(const struct frame_callbacks *cb, struct draw *d, struct vt *vt);
void frame_free(struct frame *f);

/* ---- what happened ------------------------------------------------------- */

/* Something a frame shows is new: the selection, the view, the focus, the grid */
void frame_changed(struct frame *f);
/* A configure is acked: there is a commit to be made for it */
void frame_configure(struct frame *f);
/* Output was taken by the VT core: something is new, and 2026 may be set or
 * reset (FRAME2) */
void frame_output(struct frame *f);
/* The frame callback of the last commit came */
void frame_done(struct frame *f);
/* The compositor let go of picture i, one that went out.
 *
 * FRAME8. Besides the picture shown the window keeps one of the same size, or one
 * the compositor holds. Another is given back at once: as it is let go of, or as a
 * frame of a new size goes out. So nothing of a larger window stays, whenever the
 * compositor lets go of its buffers, and if nothing is drawn after. */
void frame_released(struct frame *f, int i);
/* The timer ran out: 2026 ends (FRAME6) */
void frame_time_up(struct frame *f);

/* ---- when a frame goes out ----------------------------------------------- */

/* Whether a configure was acked yet: before the first the window has no size. */
bool frame_configured(const struct frame *f);

/* Whether a frame can go out now.
 *
 * FRAME3. A frame is due once something is new and the first configure is
 * acked, and the last frame's callback has come (MWT4). A configure acked does
 * not wait for that, nor does a frame after one that got no callback. */
bool frame_due(const struct frame *f);

/* The same where only a frame whose callback came is to be drawn, before more
 * output is read.
 *
 * FRAME4. While a callback is out this is false for a configure acked too: its
 * frame comes after the output read then, with what that did, 2026 set anew
 * among it (FRAME6). */
bool frame_due_done(const struct frame *f);

/* A frame of w x h pixels drawn from in, where one is due.
 *
 * FRAME5. What it says, and what is left to do:
 *
 *   drawn       the picture went out; nothing is left
 *   nothing     the picture shown is right as it is (DRAW3); nothing is left
 *   held        2026 keeps the picture shown (FRAME7); it is due still
 *   no buffer   both are held (FRAME1), or there is no memory for one of the
 *               size: it is due still, and the picture shown stays
 *
 * So the caller asks again after each event, and a buffer let go of is drawn in
 * without more output. */
enum frame_result { FRAME_DRAWN, FRAME_NOTHING, FRAME_HELD, FRAME_NO_BUFFER };
enum frame_result frame_draw(struct frame *f, const struct draw_in *in, int w, int h);

/* The buffer a frame is drawn into, 0 or 1, or -1 for none until a release:
 * last the one shown last, -1 before any; busy, which the compositor holds;
 * sized, which have the size of the frame; acked, a configure answered and not
 * yet committed.
 *
 * FRAME1. Of the window's two buffers a frame is drawn into the first of these:
 *
 *   a free one of the frame's size
 *   a free one, made anew
 *   the one not shown, made anew: where acked, and it is not of the frame's size
 *   none, until a release
 *
 * Of two free ones alike the one shown last, or the first before any. Two free
 * ones of different sizes do not come about, FRAME8 leaves none; the order is
 * right without that too.
 *
 * Anew though held, as waiting would stall each resize: sway holds the buffer
 * shown until the configure is committed, or for its timeout of 200 ms. The
 * compositor keeps the memory it holds. */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked);

/* ---- synchronized output ------------------------------------------------- */

/* FRAME7. While mode 2026 is set the picture shown stays (MWT2). Before the first
 * there is none to keep, and the window shows what came: a compositor may send
 * the first configure after mwt has read its program's output. A configure
 * acked meanwhile gets its commit all the same, with the picture shown, as some
 * compositors wait for that commit; a frame callback still out is waited for as
 * before.
 *
 * FRAME6. mwt ends the mode itself in three cases. What it held back is new
 * then, and a frame due (FRAME3):
 *
 *   a second after it was set (VT45, FRAME2), so that a program that ended
 *   between the two does not freeze the window: foot 1 s, Alacritty 150 ms and
 *   kitty 2 s, and all three reset the mode so that DECRQM answers 2 then
 *
 *   for a new size of the window or of the cells (a zoom), as in foot: the
 *   picture shown does not fit that. It is asked when the frame is drawn: a set
 *   that comes after the new size, before its first picture, ends as well, so
 *   that no configure is committed with a picture of another size, and so does
 *   one before the first picture of new cells. While the pointer resizes the
 *   window that is each size it goes through, though the grid follows only once
 *   it rests
 *
 *   for good where the timer cannot be set: a hold that nothing ends would
 *   freeze the window. There is no 2026 from then on (vt_set_sync_off(), VT21).
 *   In the read with that first set it was taken, and ends at its end. */

/* set: 2026 is set; n: vt_sync_n(); *armed: the n it was armed for last, which
 * takes n then.
 *
 * FRAME2. After output the timer of synchronized output (FRAME6) is armed anew
 * where 2026 is set and sync_n (VT45) has counted on since it was armed last,
 * kept where it has not, and off where 2026 is reset. So it runs from the first
 * DECSET of 2026 and starts anew after a reset, also both within one read. */
#define SYNC_HOLD_MS 1000
enum sync_timer { SYNC_KEEP, SYNC_ARM, SYNC_OFF };
enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed);

#endif
