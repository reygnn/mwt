/* buffers.h - the memory of the window's two pictures, shared with the compositor
 * through wl_shm: a pool for each and the wl_buffer in it. Which of them a frame
 * takes is frame.c's, what is drawn in it draw.c's; both know them by the same
 * numbers. tests/display.py and tests/window.py check it, and tests/wayland.py
 * without memory. */
#ifndef BUFFERS_H
#define BUFFERS_H

#include <stdbool.h>
#include <wayland-client.h>

struct buffers;

/* Without a picture. released: the compositor lets go of i. NULL without the
 * memory. */
struct buffers *buffers_new(void (*released)(void *ud, int i), void *ud);
void buffers_shm(struct buffers *b, struct wl_shm *shm); /* before any is made */

/* Whether wl_shm holds a picture of that size: its pools' are int32 */
bool buffers_fit(int w, int h);

/* Picture i anew, w x h: its memory, with room for *rows rows of pixels, of which
 * it is the first h. The one there was goes, with its memory. NULL where there is
 * none to be had, and stderr says why, once until one is made again; the one there
 * was stays then. */
void *buffers_make(struct buffers *b, int i, int w, int h, int *rows);

/* Picture i goes, with its memory; nothing where there is none */
void buffers_drop(struct buffers *b, int i);

/* Picture i begins at row off of its memory from now on. The compositor has let go
 * of it, or it would not be drawn in. False without the memory for a wl_buffer,
 * the old one kept. */
bool buffers_scroll(struct buffers *b, int i, int off);

/* What to attach for picture i */
struct wl_buffer *buffers_wl(const struct buffers *b, int i);

#endif
