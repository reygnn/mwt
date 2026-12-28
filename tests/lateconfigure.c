/* tests/lateconfigure.c - LD_PRELOAD for wayland.py test_sync_first and
 * test_sync_stop_first: the first configure of the xdg_surface comes to mwt
 * 300 ms late, as from a compositor that sends it after mwt's first roundtrip,
 * which sway does not: mwt has read its program's output by then. It is
 * handed over at mwt's next wl_display_prepare_read() after that time, where
 * the program's output wakes mwt. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

struct wl_proxy;
struct wl_display;
const char *wl_proxy_get_class(struct wl_proxy *p);

typedef void (*configure_fn)(void *, struct wl_proxy *, uint32_t);
static configure_fn real_configure;
static void *real_data;
static struct wl_proxy *surface;
static uint32_t serial;
static int state; /* 0 none yet, 1 held, 2 handed over */
static struct timespec held_at;

static void late(void *d, struct wl_proxy *xs, uint32_t s)
{
	(void)d;
	if (state < 2) { /* a newer one while held: only it is acked */
		if (state == 0)
			clock_gettime(CLOCK_MONOTONIC, &held_at);
		state = 1;
		surface = xs;
		serial = s;
		return;
	}
	real_configure(real_data, xs, s);
}
static void (*ours[])(void) = { (void (*)(void))late };

int wl_proxy_add_listener(struct wl_proxy *p, void (**impl)(void), void *data)
{
	int (*real)(struct wl_proxy *, void (**)(void), void *) =
		(int (*)(struct wl_proxy *, void (**)(void), void *))dlsym(RTLD_NEXT, "wl_proxy_add_listener");
	if (!strcmp(wl_proxy_get_class(p), "xdg_surface")) {
		real_configure = (configure_fn)impl[0];
		real_data = data;
		return real(p, ours, NULL);
	}
	return real(p, impl, data);
}

int wl_display_prepare_read(struct wl_display *d)
{
	int (*real)(struct wl_display *) =
		(int (*)(struct wl_display *))dlsym(RTLD_NEXT, "wl_display_prepare_read");
	if (state == 1) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec - held_at.tv_sec) * 1000 + (now.tv_nsec - held_at.tv_nsec) / 1000000 >= 300) {
			state = 2;
			real_configure(real_data, surface, serial);
		}
	}
	return real(d);
}
