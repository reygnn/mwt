/* tests/reseat.c - LD_PRELOAD for tests/wayland.py: the seat goes and another
 * comes. Once the file RESEAT names is there, mwt's registry listener is told,
 * before its next wait, that the seat went and that a seat came: the same
 * global, which the compositor lets mwt bind again. The file goes with it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client-core.h>

struct wl_registry;
struct registry_listener {
	void (*global)(void *, struct wl_registry *, uint32_t, const char *, uint32_t);
	void (*global_remove)(void *, struct wl_registry *, uint32_t);
};
static const struct registry_listener *real_listener;
static void *seat_data;
static struct wl_registry *seat_registry;
static uint32_t seat_name, seat_version;

static void global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t ver)
{
	if (!strcmp(iface, "wl_seat") && !seat_registry) {
		seat_data = d;
		seat_registry = r;
		seat_name = name;
		seat_version = ver;
	}
	real_listener->global(d, r, name, iface, ver);
}

static void global_remove(void *d, struct wl_registry *r, uint32_t name)
{
	real_listener->global_remove(d, r, name);
}

static const struct registry_listener listener = { global, global_remove };

int wl_proxy_add_listener(struct wl_proxy *p, void (**impl)(void), void *data)
{
	static int (*real)(struct wl_proxy *, void (**)(void), void *);
	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "wl_proxy_add_listener");
	if (!strcmp(wl_proxy_get_class(p), "wl_registry")) {
		real_listener = (const struct registry_listener *)impl;
		impl = (void (**)(void))&listener;
	}
	return real(p, impl, data);
}

int wl_display_prepare_read(struct wl_display *display)
{
	static int (*real)(struct wl_display *);
	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "wl_display_prepare_read");
	const char *file = getenv("RESEAT");
	if (file && seat_registry && unlink(file) == 0) {
		real_listener->global_remove(seat_data, seat_registry, seat_name);
		real_listener->global(seat_data, seat_registry, seat_name, "wl_seat", seat_version);
	}
	return real(display);
}

__attribute__((constructor)) static void install(void)
{
	unsetenv("LD_PRELOAD"); /* mwt's shell does without */
}
