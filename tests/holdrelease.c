/* tests/holdrelease.c - LD_PRELOAD for tests/wayland.py: a compositor that
 * holds on to mwt's buffers. While the file HOLD_RELEASE names is there, a
 * wl_buffer's release is kept from mwt's listener; with the file gone mwt is
 * told of those kept, before its next wait. For a window that keeps its size
 * and scrolls nothing meanwhile: a buffer mwt made anew while its release was
 * kept would be told of it all the same. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client-core.h>

struct wl_buffer;
struct buffer_listener {
	void (*release)(void *, struct wl_buffer *);
};
static const struct buffer_listener *real_listener;
static struct {
	void *data;
	struct wl_buffer *wb;
} kept[64];
static int nkept;

static int holding(void)
{
	const char *file = getenv("HOLD_RELEASE");
	return file && access(file, F_OK) == 0;
}

static void release(void *d, struct wl_buffer *wb)
{
	if (holding() && nkept < (int)(sizeof kept / sizeof kept[0])) {
		kept[nkept].data = d;
		kept[nkept++].wb = wb;
		return;
	}
	real_listener->release(d, wb);
}

static const struct buffer_listener listener = { release };

int wl_proxy_add_listener(struct wl_proxy *p, void (**impl)(void), void *data)
{
	static int (*real)(struct wl_proxy *, void (**)(void), void *);
	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "wl_proxy_add_listener");
	if (!strcmp(wl_proxy_get_class(p), "wl_buffer")) {
		real_listener = (const struct buffer_listener *)impl;
		impl = (void (**)(void))&listener;
	}
	return real(p, impl, data);
}

int wl_display_prepare_read(struct wl_display *display)
{
	static int (*real)(struct wl_display *);
	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "wl_display_prepare_read");
	if (nkept && !holding()) {
		for (int i = 0; i < nkept; i++)
			real_listener->release(kept[i].data, kept[i].wb);
		nkept = 0;
	}
	return real(display);
}

__attribute__((constructor)) static void install(void)
{
	unsetenv("LD_PRELOAD"); /* mwt's shell does without */
}
