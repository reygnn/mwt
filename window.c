/* window.c - see window.h */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "mwc-size-grid-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include "fail.h"
#include "vt.h"
#include "window.h"

struct window {
	struct window_callbacks cb;
	const struct window_globals *g;
	struct wl_surface *surface;
	struct xdg_surface *xsurface;
	struct xdg_toplevel *toplevel;
	struct zxdg_toplevel_decoration_v1 *decoration;
	struct mwc_size_grid_v1 *grid; /* NULL if the compositor does not ask for cells */
	struct wl_callback *frame;     /* the last frame's callback (MWT4) */

	struct size_asked asked;       /* what the next xdg_surface.configure acknowledges */
	bool resizing;
	int min_w, min_h;              /* as sent last */
	char title[VT_OSC_MAX];        /* the last one set */
	bool title_new;                /* not sent yet */
	bool attention;                /* asked for, not given yet */
};

struct window *window_new(const struct window_callbacks *cb, const struct window_globals *g)
{
	struct window *w = calloc(1, sizeof *w);
	if (!w)
		return NULL;
	w->cb = *cb;
	w->g = g;
	return w;
}

/* ---- what comes of the compositor -------------------------------------------- */

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial)
{
	struct window *w = d;
	xdg_surface_ack_configure(xs, serial);
	w->asked.on_grid = w->grid; /* the manager may have made no grid */
	w->cb.configure(w->cb.ud, w->asked, w->resizing);
}
static const struct xdg_surface_listener xs_listener = { xs_configure };

static void tl_configure(void *d, struct xdg_toplevel *tl, int32_t width, int32_t height,
			 struct wl_array *states)
{
	(void)tl;
	struct window *w = d;
	w->asked.w = width;
	w->asked.h = height;
	w->resizing = false;
	const uint32_t *s;
	wl_array_for_each(s, states)
		if (*s == XDG_TOPLEVEL_STATE_RESIZING)
			w->resizing = true;
}
static void tl_close(void *d, struct xdg_toplevel *tl)
{
	(void)tl;
	struct window *w = d;
	w->cb.close(w->cb.ud);
}
static void tl_bounds(void *d, struct xdg_toplevel *tl, int32_t width, int32_t height)
{
	(void)tl;
	struct window *w = d;
	w->asked.bounds_w = width;
	w->asked.bounds_h = height;
}
static void tl_caps(void *d, struct xdg_toplevel *tl, struct wl_array *c)
{
	(void)d; (void)tl; (void)c;
}
static const struct xdg_toplevel_listener tl_listener = {
	tl_configure, tl_close, tl_bounds, tl_caps,
};

/* ---- it opens ------------------------------------------------------------------ */

void window_open(struct window *w, const struct window_ask *ask)
{
	/* A Wayland message has little room: a long string would overflow its size
	 * field. */
	static char app_id[VT_OSC_MAX], title[VT_OSC_MAX];
	snprintf(app_id, sizeof app_id, "%.*s", (int)utf8_clip(ask->app_id, sizeof app_id - 1), ask->app_id);
	snprintf(title, sizeof title, "%.*s", (int)utf8_clip(ask->title, sizeof title - 1), ask->title);

	w->surface = made(wl_compositor_create_surface(w->g->compositor));
	w->xsurface = made(xdg_wm_base_get_xdg_surface(w->g->wm_base, w->surface));
	xdg_surface_add_listener(w->xsurface, &xs_listener, w);
	w->toplevel = made(xdg_surface_get_toplevel(w->xsurface));
	xdg_toplevel_add_listener(w->toplevel, &tl_listener, w);
	xdg_toplevel_set_app_id(w->toplevel, app_id);
	xdg_toplevel_set_title(w->toplevel, title);
	if (ask->maximized)
		xdg_toplevel_set_maximized(w->toplevel);
	window_min_size(w, ask->min_w, ask->min_h);
	if (w->g->size_grid)
		w->grid = lacking(mwc_size_grid_manager_v1_get_size_grid(w->g->size_grid, w->toplevel),
				  "size grid");
	window_cells(w, ask->pad, ask->cw, ask->ch);
	if (w->g->decoration) {
		w->decoration = lacking(zxdg_decoration_manager_v1_get_toplevel_decoration(
			w->g->decoration, w->toplevel), "decoration");
		if (w->decoration) /* otherwise as without the manager */
			zxdg_toplevel_decoration_v1_set_mode(w->decoration,
				ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	}
	wl_surface_commit(w->surface);
}

/* ---- sizes --------------------------------------------------------------------- */

void window_min_size(struct window *win, int w, int h)
{
	if (win->toplevel && (w != win->min_w || h != win->min_h)) {
		xdg_toplevel_set_min_size(win->toplevel, w, h);
		win->min_w = w;
		win->min_h = h;
	}
}

void window_cells(struct window *w, int pad, int cw, int ch)
{
	if (w->grid)
		mwc_size_grid_v1_set_grid(w->grid, 2 * pad, 2 * pad, cw, ch);
}

/* ---- its title, and attention --------------------------------------------------- */

void window_title(struct window *w, const char *title)
{
	snprintf(w->title, sizeof w->title, "%s", title);
	w->title_new = true;
}

bool window_send_title(struct window *w)
{
	bool sent = w->title_new && w->toplevel;
	if (sent)
		xdg_toplevel_set_title(w->toplevel, w->title);
	w->title_new = false;
	return sent;
}

/* The token has no serial, so sway marks the window urgent rather than focus it, and
 * mwc marks its desktop if another one is shown. */
static void token_done(void *d, struct xdg_activation_token_v1 *tok, const char *token)
{
	struct window *w = d;
	xdg_activation_v1_activate(w->g->activation, token, w->surface);
	xdg_activation_token_v1_destroy(tok);
}
static const struct xdg_activation_token_v1_listener token_listener = { token_done };

void window_attention(struct window *w)
{
	if (w->attention || !w->g->activation)
		return;
	struct xdg_activation_token_v1 *tok = xdg_activation_v1_get_activation_token(w->g->activation);
	if (!tok) /* out of memory: the next BEL asks again */
		return;
	w->attention = true;
	xdg_activation_token_v1_add_listener(tok, &token_listener, w);
	xdg_activation_token_v1_set_surface(tok, w->surface);
	xdg_activation_token_v1_commit(tok);
}

void window_attention_given(struct window *w)
{
	w->attention = false;
}

/* ---- a picture ------------------------------------------------------------------- */

static void callback_done(void *d, struct wl_callback *cb, uint32_t time)
{
	(void)time;
	struct window *w = d;
	wl_callback_destroy(cb);
	w->frame = NULL;
	w->cb.frame_done(w->cb.ud);
}
static const struct wl_callback_listener callback_listener = { callback_done };

void window_damage(struct window *win, int x, int y, int w, int h)
{
	wl_surface_damage_buffer(win->surface, x, y, w, h);
}

bool window_show(struct window *w, struct wl_buffer *picture)
{
	wl_surface_attach(w->surface, picture, 0, 0);
	if (w->frame) /* drawn for a configure before the last frame was done (MWT4) */
		wl_callback_destroy(w->frame);
	w->frame = wl_surface_frame(w->surface);
	if (w->frame) /* otherwise no pacing: the next change draws (MWT4) */
		wl_callback_add_listener(w->frame, &callback_listener, w);
	wl_surface_commit(w->surface);
	return w->frame;
}

void window_commit(struct window *w)
{
	wl_surface_commit(w->surface);
}
