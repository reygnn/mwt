/* tests/firstresizing.c - LD_PRELOAD for wayland.py test_first_resizing: the first
 * configure of the xdg_toplevel says that the pointer resizes the window. A
 * compositor may send that if it starts a window in a tile that is being resized.
 * sway sends it only for a window that it shows. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

struct wl_proxy;
const char *wl_proxy_get_class(struct wl_proxy *p);
struct wl_array {
	size_t size, alloc;
	void *data;
};

#define RESIZING 3 /* XDG_TOPLEVEL_STATE_RESIZING */
#define EVENTS 4   /* of xdg_toplevel at version 5, the highest that mwt binds */

typedef void (*configure_fn)(void *, struct wl_proxy *, int32_t, int32_t, struct wl_array *);
static configure_fn real_configure;
static void (*ours[EVENTS])(void);

static void configure(void *d, struct wl_proxy *tl, int32_t w, int32_t h, struct wl_array *states)
{
	static int told;
	uint32_t s[16];
	if (!told && states->size < sizeof s) {
		if (states->size)
			memcpy(s, states->data, states->size);
		s[states->size / sizeof s[0]] = RESIZING;
		struct wl_array more = { states->size + sizeof s[0], 0, s };
		told = 1;
		real_configure(d, tl, w, h, &more);
		return;
	}
	real_configure(d, tl, w, h, states);
}

int wl_proxy_add_listener(struct wl_proxy *p, void (**impl)(void), void *data)
{
	int (*real)(struct wl_proxy *, void (**)(void), void *) =
		(int (*)(struct wl_proxy *, void (**)(void), void *))dlsym(RTLD_NEXT, "wl_proxy_add_listener");
	if (!strcmp(wl_proxy_get_class(p), "xdg_toplevel")) {
		memcpy(ours, impl, sizeof ours);
		real_configure = (configure_fn)impl[0];
		ours[0] = (void (*)(void))configure;
		impl = ours;
	}
	return real(p, impl, data);
}
