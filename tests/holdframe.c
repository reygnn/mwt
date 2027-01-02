/* tests/holdframe.c - LD_PRELOAD for wayland.py test_sync_new_size and
 * test_sync_stop_new_size: while the file that MWT_HOLD_FRAME names exists, a frame
 * callback that mwt asks for never comes. So a configure can come before it. With
 * sway alone it cannot: sway sends the callback with each configure, and then mwt
 * draws before it reads the pty. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct wl_proxy;
const char *wl_proxy_get_class(struct wl_proxy *p);

static void no_done(void *d, struct wl_proxy *cb, uint32_t t)
{
	(void)d;
	(void)cb;
	(void)t;
}
static void (*held[])(void) = { (void (*)(void))no_done };

int wl_proxy_add_listener(struct wl_proxy *p, void (**impl)(void), void *data)
{
	static int (*real)(struct wl_proxy *, void (**)(void), void *);
	const char *f = getenv("MWT_HOLD_FRAME");
	if (!real)
		real = (int (*)(struct wl_proxy *, void (**)(void), void *))dlsym(RTLD_NEXT, "wl_proxy_add_listener");
	if (f && access(f, F_OK) == 0 && !strcmp(wl_proxy_get_class(p), "wl_callback"))
		impl = held;
	return real(p, impl, data);
}
