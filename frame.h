/* frame.h - when a frame of the window goes out and in which of its two
 * buffers, for mwt.c, without Wayland; test_frame checks it.
 *
 * The rules of frame.c are here, FRAME1 and FRAME2 (RULES.md 1.2). */
#ifndef FRAME_H
#define FRAME_H

#include <stdbool.h>

/* The buffer a frame is drawn into, 0 or 1, or -1 for none until a release:
 * last the one shown last, -1 before any; busy, which the compositor holds;
 * sized, which have the size of the frame; acked, a configure answered and not
 * yet committed.
 *
 * FRAME1. Of the window's two buffers a frame is drawn into the first of these:
 *
 *   the one shown last, where it is free
 *   a free one, the first of two
 *   the one not shown, made anew: where acked, and it is not of the frame's size
 *   none, until a release
 *
 * Made anew, as waiting would stall each resize: sway holds the buffer shown until
 * the configure is committed, or for its timeout of 200 ms. The compositor keeps
 * the memory it holds. */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked);

/* ---- synchronized output ------------------------------------------------- */

/* set: 2026 is set; n: vt_sync_n(); *armed: the n it was armed for last, which
 * takes n then.
 *
 * FRAME2. After output the timer of synchronized output (MWT2) is armed anew
 * where 2026 is set and sync_n (VT45) has counted on since it was armed last,
 * kept where it has not, and off where 2026 is reset. So it runs from the first
 * DECSET of 2026 and starts anew after a reset, also both within one read. */
#define SYNC_HOLD_MS 1000
enum sync_timer { SYNC_KEEP, SYNC_ARM, SYNC_OFF };
enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed);

#endif
