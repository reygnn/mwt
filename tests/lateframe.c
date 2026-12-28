/* tests/lateframe.c - LD_PRELOAD for wayland.py test_old_callback: while the
 * file MWT_LATE_FRAME names exists, a frame callback comes to mwt only once mwt
 * has asked for a newer one, as from a compositor whose done crosses the commit
 * of the next frame on its way; the newest is kept. With the file gone what is
 * kept comes. Each before mwt's next wait, and none that mwt destroyed. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct wl_proxy;
struct wl_display;
const char *wl_proxy_get_class(struct wl_proxy *p);

typedef void (*done_fn)(void *, struct wl_proxy *, uint32_t);
static done_fn real_done;
static struct wl_proxy *newest;
static struct {
	struct wl_proxy *cb;
	void *data;
	uint32_t time;
} kept[16];
static int nkept;

static int holding(void)
{
	const char *f = getenv("MWT_LATE_FRAME");
	return f && access(f, F_OK) == 0;
}

static void done(void *d, struct wl_proxy *cb, uint32_t time)
{
	if (!holding()) {
		real_done(d, cb, time);
		return;
	}
	if (nkept == (int)(sizeof kept / sizeof kept[0])) {
		fputs("lateframe: more callbacks than it keeps\n", stderr);
		abort();
	}
	kept[nkept].cb = cb;
	kept[nkept].data = d;
	kept[nkept++].time = time;
}
static void (*ours[])(void) = { (void (*)(void))done };

int wl_proxy_add_listener(struct wl_proxy *p, void (**impl)(void), void *data)
{
	int (*real)(struct wl_proxy *, void (**)(void), void *) =
		(int (*)(struct wl_proxy *, void (**)(void), void *))dlsym(RTLD_NEXT, "wl_proxy_add_listener");
	if (!strcmp(wl_proxy_get_class(p), "wl_callback")) {
		real_done = (done_fn)impl[0];
		newest = p;
		impl = ours;
	}
	return real(p, impl, data);
}

static void drop(int i)
{
	nkept--;
	memmove(kept + i, kept + i + 1, (size_t)(nkept - i) * sizeof kept[0]);
}

void wl_proxy_destroy(struct wl_proxy *p)
{
	void (*real)(struct wl_proxy *) = (void (*)(struct wl_proxy *))dlsym(RTLD_NEXT, "wl_proxy_destroy");
	for (int i = 0; i < nkept; i++)
		if (kept[i].cb == p) {
			drop(i);
			break;
		}
	real(p);
}

int wl_display_prepare_read(struct wl_display *display)
{
	int (*real)(struct wl_display *) =
		(int (*)(struct wl_display *))dlsym(RTLD_NEXT, "wl_display_prepare_read");
	int all = !holding();
	for (int i = 0; i < nkept;) {
		if (!all && kept[i].cb == newest) {
			i++;
			continue;
		}
		struct wl_proxy *cb = kept[i].cb;
		void *data = kept[i].data;
		uint32_t time = kept[i].time;
		drop(i);
		real_done(data, cb, time);
	}
	return real(display);
}
