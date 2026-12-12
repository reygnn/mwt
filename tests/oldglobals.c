/* tests/oldglobals.c - LD_PRELOAD for tests/wayland.py: the compositor seems
 * to offer older versions. OLD_GLOBALS="wl_seat=4,wl_compositor=3" lowers what
 * mwt's registry listener is told of those globals; mwt then binds them at
 * most at that version, which the compositor takes. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client-core.h>

struct wl_registry;
struct registry_listener {
	void (*global)(void *, struct wl_registry *, uint32_t, const char *, uint32_t);
	void (*global_remove)(void *, struct wl_registry *, uint32_t);
};
static const struct registry_listener *real_listener;

/* the version OLD_GLOBALS gives iface, or ver */
static uint32_t lowered(const char *iface, uint32_t ver)
{
	const char *s = getenv("OLD_GLOBALS");
	size_t n = strlen(iface);
	while (s && *s) {
		if (!strncmp(s, iface, n) && s[n] == '=') {
			uint32_t v = (uint32_t)strtoul(s + n + 1, NULL, 10);
			return v < ver ? v : ver;
		}
		s = strchr(s, ',');
		s = s ? s + 1 : NULL;
	}
	return ver;
}

static void global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t ver)
{
	real_listener->global(d, r, name, iface, lowered(iface, ver));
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

__attribute__((constructor)) static void install(void)
{
	unsetenv("LD_PRELOAD"); /* mwt's shell does without */
}
