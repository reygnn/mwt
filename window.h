/* window.h - the window at the compositor: xdg-shell, its decoration, its title and
 * the sizes it is told of, the attention a BEL asks for, and the commit of a
 * picture. Wayland and nothing of the terminal: mwt.c says what size the window has
 * and when a picture goes out. tests/window.py checks it, and tests/wayland.py
 * where libwayland has no memory. */
#ifndef WINDOW_H
#define WINDOW_H

#include <stdbool.h>
#include <wayland-client.h>

#include "util.h"

/* What the compositor has, as mwt.c binds it; the first two there has to be, NULL
 * for another it lacks. */
struct window_globals {
	struct wl_compositor *compositor;
	struct xdg_wm_base *wm_base;
	struct zxdg_decoration_manager_v1 *decoration;
	struct mwc_size_grid_manager_v1 *size_grid; /* mwc's own */
	struct xdg_activation_v1 *activation;
};

struct window_callbacks {
	/* A configure, acked: what it asks for, but first, cols and rows, which are
	 * the caller's to say. resizing: with the pointer. */
	void (*configure)(void *ud, struct size_asked asked, bool resizing);
	/* The user closed it */
	void (*close)(void *ud);
	/* The callback of the picture shown last: the next may go out */
	void (*frame_done)(void *ud);
	void *ud;
};

struct window;

/* Not open. g is the caller's, outlives it, and is read as it is needed. NULL
 * without the memory. */
struct window *window_new(const struct window_callbacks *cb, const struct window_globals *g);

/* What the compositor is told before the first commit, so that the window comes up
 * as it is to be: maximized, not moved there; with sizes of whole cells from the
 * first one on. */
struct window_ask {
	const char *app_id, *title;
	bool maximized;
	int min_w, min_h;
	int pad, cw, ch;
};
void window_open(struct window *w, const struct window_ask *ask);

/* ---- sizes ----------------------------------------------------------------- */

/* The smallest size it may have. Sent when it is another than the last. */
void window_min_size(struct window *win, int w, int h);

/* The cells, where the compositor asks for them (mwc): it then picks sizes of whole
 * cells in a resize, and mwt goes on taking each size as it comes. The size the
 * window has stays (mwc_size_grid_v1.set_grid). */
void window_cells(struct window *w, int pad, int cw, int ch);

/* ---- its title, and attention ----------------------------------------------- */

/* Only noted: a program may set thousands in one read, and each would be a request.
 * window_send_title() sends the last one, true when it sent one. It is for once the
 * compositor has read all mwt sent before: one that falls behind would otherwise get
 * one more each turn, and libwayland before 1.23 ends the connection when its buffer
 * is full. */
void window_title(struct window *w, const char *title);
bool window_send_title(struct window *w);

/* Asks the compositor for the user's attention, once until they gave it: a program
 * ringing in a loop sends no more. For a window that shows: compositors take one
 * from before that as where to start it (sway: the workspace focused now). */
void window_attention(struct window *w);
void window_attention_given(struct window *w);

/* ---- a picture ------------------------------------------------------------- */

/* A part of the next picture that is new, in its pixels */
void window_damage(struct window *win, int x, int y, int w, int h);

/* The picture shown from now on. False without a frame callback, for lack of
 * memory: no frame_done() comes (MWT4). */
bool window_show(struct window *w, struct wl_buffer *picture);

/* A commit of what is shown already, for a configure acked */
void window_commit(struct window *w);

#endif
