/* tests/failproxy.c - LD_PRELOAD for tests/wayland.py: libwayland has no memory for
 * an object. A request that makes an object of an interface named in
 * FAIL_PROXY="wl_keyboard,wl_pointer" gives NULL and ENOMEM, as libwayland does
 * when its calloc fails; with FAIL_PROXY_WHILE only while that file is there; with
 * FAIL_PROXY_TIMES=n only the first n requests that would fail, of all those
 * interfaces together. Every other request goes on to libwayland with its
 * arguments, read by the request's signature as libwayland reads them: the
 * interface of the object it is sent to is one a request before it made an object
 * of. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client-core.h>
#include <wayland-util.h>

extern const struct wl_interface wl_display_interface;
#define KNOWN 128
static const struct wl_interface *known[KNOWN] = { &wl_display_interface };

static const struct wl_interface *interface_of(struct wl_proxy *p)
{
	const char *name = wl_proxy_get_class(p);
	for (int i = 0; i < KNOWN && known[i]; i++)
		if (!strcmp(known[i]->name, name))
			return known[i];
	fprintf(stderr, "failproxy: a request to %s, which no request made\n", name);
	abort();
}

/* An interface a request made an object of, and with it those its events and
 * requests name: an object the compositor makes, as a wl_data_offer, is sent
 * requests too. */
static void learn(const struct wl_interface *iface)
{
	int i = 0;
	while (i < KNOWN - 1 && known[i] && known[i] != iface)
		i++;
	if (known[i] == iface)
		return;
	if (i == KNOWN - 1) {
		fprintf(stderr, "failproxy: more than %d interfaces\n", KNOWN - 1);
		abort();
	}
	known[i] = iface;
	for (int m = 0; m < iface->event_count + iface->method_count; m++) {
		const struct wl_message *msg = m < iface->event_count ? &iface->events[m] :
			&iface->methods[m - iface->event_count];
		int arg = 0;
		for (const char *s = msg->signature; *s; s++) {
			if (*s == '?' || (*s >= '0' && *s <= '9'))
				continue;
			if (msg->types && msg->types[arg])
				learn(msg->types[arg]);
			arg++;
		}
	}
}

static int fails(const char *iface)
{
	const char *s = getenv("FAIL_PROXY"), *file = getenv("FAIL_PROXY_WHILE");
	const char *times = getenv("FAIL_PROXY_TIMES");
	static long failed;
	size_t n = strlen(iface);
	if (file && access(file, F_OK))
		return 0;
	while (s && *s) {
		if (!strncmp(s, iface, n) && (!s[n] || s[n] == ',')) {
			if (!times)
				return 1;
			if (atol(times) < 1) { /* would fail nothing: a test with it holds nothing */
				fprintf(stderr, "failproxy: FAIL_PROXY_TIMES is not 1 or more\n");
				abort();
			}
			return failed++ < atol(times);
		}
		s = strchr(s, ',');
		s = s ? s + 1 : NULL;
	}
	return 0;
}

struct wl_proxy *wl_proxy_marshal_flags(struct wl_proxy *proxy, uint32_t opcode,
					const struct wl_interface *interface, uint32_t version,
					uint32_t flags, ...)
{
	union wl_argument args[20]; /* libwayland's most (WL_CLOSURE_MAX_ARGS) */
	int n = 0;
	va_list ap;
	if (interface) {
		if (fails(interface->name)) {
			errno = ENOMEM;
			return NULL;
		}
		learn(interface);
	}
	va_start(ap, flags);
	for (const char *s = interface_of(proxy)->methods[opcode].signature; *s; s++) {
		switch (*s) {
		case 'i': args[n++].i = va_arg(ap, int32_t); break;
		case 'u': args[n++].u = va_arg(ap, uint32_t); break;
		case 'f': args[n++].f = va_arg(ap, wl_fixed_t); break;
		case 'h': args[n++].h = va_arg(ap, int32_t); break;
		case 's': args[n++].s = va_arg(ap, const char *); break;
		case 'a': args[n++].a = va_arg(ap, struct wl_array *); break;
		case 'o': case 'n': args[n++].o = va_arg(ap, struct wl_object *); break;
		default: break; /* a version, or ?: no argument */
		}
	}
	va_end(ap);
	return wl_proxy_marshal_array_flags(proxy, opcode, interface, version, flags, args);
}

__attribute__((constructor)) static void install(void)
{
	unsetenv("LD_PRELOAD"); /* mwt's shell does without */
}
