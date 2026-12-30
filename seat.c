/* seat.c - see seat.h */
#include <stdbool.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-cursor.h>

#include "fail.h"
#include "seat.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof((a)[0]))

struct seat {
	struct keyboard *keys;
	struct pointer *ptr;
	struct board *board;
	struct pointer_in (*window)(void *ud);
	void *ud;

	struct wl_seat *seat; /* NULL: there is none */
	uint32_t name;        /* its registry name */
	struct wl_keyboard *keyboard;
	struct wl_pointer *pointer;
	uint32_t serial;

	struct wl_compositor *compositor;
	struct wl_shm *shm;
	struct {
		struct wl_cursor_theme *theme; /* kept: the image's buffer is its */
		struct wl_cursor_image *image; /* NULL: the compositor's pointer */
		struct wl_surface *surface;
		int hx, hy;                    /* hotspot */
		bool retry;                    /* the last load failed: again on the next enter */
	} cursor;
};

struct seat *seat_new(struct keyboard *keys, struct pointer *ptr, struct board *board,
		      struct pointer_in (*window)(void *ud), void *ud)
{
	struct seat *s = calloc(1, sizeof *s);
	if (!s)
		return NULL;
	s->keys = keys;
	s->ptr = ptr;
	s->board = board;
	s->window = window;
	s->ud = ud;
	return s;
}

uint32_t seat_serial(const struct seat *s)
{
	return s->serial;
}

/* ---- the image of the pointer --------------------------------------------- */

/* The first image of the first of names the theme has, or NULL. */
static struct wl_cursor_image *cursor_find(struct wl_cursor_theme *theme,
					   const char *const *names, size_t n)
{
	for (size_t i = 0; theme && i < n; i++) {
		struct wl_cursor *c = wl_cursor_theme_get_cursor(theme, names[i]);
		if (c && c->image_count)
			return c->images[0];
	}
	return NULL;
}

/* img on the pointer's surface, made if need be; false when there is none or no
 * buffer. */
static bool cursor_put(struct seat *s, struct wl_cursor_image *img)
{
	struct wl_buffer *wb = img ? wl_cursor_image_get_buffer(img) : NULL;
	if (!wb)
		return false;
	if (!s->cursor.surface)
		s->cursor.surface = wl_compositor_create_surface(s->compositor);
	if (!s->cursor.surface) /* out of memory: the compositor's pointer, tried again */
		return false;
	s->cursor.hx = (int)img->hotspot_x;
	s->cursor.hy = (int)img->hotspot_y;
	wl_surface_attach(s->cursor.surface, wb, 0, 0);
	wl_surface_damage_buffer(s->cursor.surface, 0, 0, INT32_MAX, INT32_MAX);
	wl_surface_commit(s->cursor.surface);
	s->cursor.image = img;
	return true;
}

/* The theme, loaded once: at the start and, should that fail, at each enter
 * until it works. */
static void load_cursor(struct seat *s)
{
	int px = pointer_size(getenv("XCURSOR_SIZE"));
	struct wl_cursor_theme *theme = wl_cursor_theme_load(getenv("XCURSOR_THEME"), px, s->shm);
	static const char *const text[] = { "text", "xterm", "left_ptr", "default" };
	s->cursor.retry = !cursor_put(s, cursor_find(theme, text, LEN(text)));
	if (s->cursor.retry) {
		if (theme)
			wl_cursor_theme_destroy(theme);
		return;
	}
	s->cursor.theme = theme;
}

void seat_cursor(struct seat *s, struct wl_compositor *compositor, struct wl_shm *shm)
{
	s->compositor = compositor;
	s->shm = shm;
	load_cursor(s);
}

/* ---- keyboard --------------------------------------------------------------- */

static void kb_keymap(void *d, struct wl_keyboard *kb, uint32_t fmt, int fd, uint32_t size)
{
	(void)kb;
	struct seat *s = d;
	if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
		close(fd);
		return;
	}
	char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (map == MAP_FAILED)
		return;
	keyboard_keymap(s->keys, map, size);
	munmap(map, size);
}

static void kb_enter(void *d, struct wl_keyboard *kb, uint32_t serial,
		     struct wl_surface *surface, struct wl_array *keys)
{
	(void)kb; (void)keys; (void)surface;
	struct seat *s = d;
	s->serial = serial;
	keyboard_enter(s->keys);
}

static void kb_leave(void *d, struct wl_keyboard *kb, uint32_t serial, struct wl_surface *surface)
{
	(void)kb; (void)serial; (void)surface;
	struct seat *s = d;
	keyboard_leave(s->keys);
}

static void kb_key(void *d, struct wl_keyboard *kb, uint32_t serial, uint32_t time,
		   uint32_t key, uint32_t state)
{
	(void)kb; (void)time;
	struct seat *s = d;
	s->serial = serial; /* first: a copy is made with it */
	keyboard_key(s->keys, key, state == WL_KEYBOARD_KEY_STATE_PRESSED);
}

static void kb_modifiers(void *d, struct wl_keyboard *kb, uint32_t serial, uint32_t dep,
			 uint32_t lat, uint32_t lock, uint32_t group)
{
	(void)kb; (void)serial;
	struct seat *s = d;
	keyboard_modifiers(s->keys, dep, lat, lock, group);
}

static void kb_repeat_info(void *d, struct wl_keyboard *kb, int32_t rate, int32_t delay)
{
	(void)kb;
	struct seat *s = d;
	keyboard_repeat(s->keys, rate, delay);
}

static const struct wl_keyboard_listener kb_listener = {
	kb_keymap, kb_enter, kb_leave, kb_key, kb_modifiers, kb_repeat_info,
};

/* ---- pointer ---------------------------------------------------------------- */

static void ptr_enter(void *d, struct wl_pointer *p, uint32_t serial,
		      struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y)
{
	(void)surface; /* the window: mwt has no other a pointer can be over */
	struct seat *s = d;
	const struct pointer_in in = s->window(s->ud);
	pointer_enter(s->ptr, &in, wl_fixed_to_double(x), wl_fixed_to_double(y));
	if (s->cursor.retry)
		load_cursor(s);
	if (s->cursor.image) /* else the compositor's pointer stays */
		wl_pointer_set_cursor(p, serial, s->cursor.surface, s->cursor.hx, s->cursor.hy);
}

static void ptr_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *surface)
{
	(void)p; (void)serial; (void)surface;
	struct seat *s = d;
	const struct pointer_in in = s->window(s->ud);
	pointer_leave(s->ptr, &in);
}

static void ptr_motion(void *d, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y)
{
	(void)p; (void)time;
	struct seat *s = d;
	const struct pointer_in in = s->window(s->ud);
	pointer_motion(s->ptr, &in, wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void ptr_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t time,
		       uint32_t button, uint32_t state)
{
	(void)p;
	struct seat *s = d;
	s->serial = serial; /* first: a copy is made with it */
	const struct pointer_in in = s->window(s->ud);
	pointer_button(s->ptr, &in, time, button, state == WL_POINTER_BUTTON_STATE_PRESSED);
}

static void ptr_axis(void *d, struct wl_pointer *p, uint32_t time, uint32_t axis, wl_fixed_t v)
{
	(void)p; (void)time;
	struct seat *s = d;
	pointer_axis(s->ptr, axis, wl_fixed_to_double(v));
}

static void ptr_frame(void *d, struct wl_pointer *p)
{
	(void)p;
	struct seat *s = d;
	const struct pointer_in in = s->window(s->ud);
	pointer_frame(s->ptr, &in);
}
static void ptr_axis_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void ptr_axis_stop(void *d, struct wl_pointer *p, uint32_t tm, uint32_t a)
{
	(void)p; (void)tm;
	struct seat *s = d;
	pointer_axis_stop(s->ptr, a);
}
/* A wheel's notches, 10 or 15 pixels each in the axis event of the same frame
 * (mutter, wlroots and KWin), which touchpad_step's 10 would make one or 1.5
 * steps: where a frame has notches, they count and the pixels do not (INPUT29). */
static void ptr_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t n)
{
	(void)p;
	struct seat *s = d;
	pointer_axis_discrete(s->ptr, a, n);
}

/* bound at version 5, so the newer events are never sent */
static const struct wl_pointer_listener ptr_listener = {
	.enter = ptr_enter, .leave = ptr_leave, .motion = ptr_motion,
	.button = ptr_button, .axis = ptr_axis, .frame = ptr_frame,
	.axis_source = ptr_axis_source, .axis_stop = ptr_axis_stop,
	.axis_discrete = ptr_axis_discrete,
};

/* ---- the seat --------------------------------------------------------------- */

/* Out of memory for a keyboard or a pointer there is none, until the seat
 * tells its capabilities again: as good as never, so stderr says it. */
static void seat_caps(void *d, struct wl_seat *seat, uint32_t caps)
{
	struct seat *s = d;
	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !s->keyboard) {
		s->keyboard = lacking(wl_seat_get_keyboard(seat), "keyboard");
		if (s->keyboard)
			wl_keyboard_add_listener(s->keyboard, &kb_listener, s);
	} else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && s->keyboard) {
		/* no leave comes for a keyboard that is gone: the focus goes with it */
		keyboard_leave(s->keys);
		wl_keyboard_release(s->keyboard);
		s->keyboard = NULL;
	}
	if ((caps & WL_SEAT_CAPABILITY_POINTER) && !s->pointer) {
		s->pointer = lacking(wl_seat_get_pointer(seat), "pointer");
		if (s->pointer)
			wl_pointer_add_listener(s->pointer, &ptr_listener, s);
	} else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && s->pointer) {
		const struct pointer_in in = s->window(s->ud);
		pointer_leave(s->ptr, &in); /* no leave comes for one that is gone */
		wl_pointer_release(s->pointer);
		s->pointer = NULL;
	}
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_listener = { seat_caps, seat_name };

void seat_global(struct seat *s, struct wl_registry *r, uint32_t name, uint32_t version)
{
	if (s->seat)
		return;
	if (version < 5)
		die("wl_seat version 5 required");
	s->seat = lacking(wl_registry_bind(r, name, &wl_seat_interface, 5), "seat");
	if (!s->seat) /* as before one came */
		return;
	s->name = name;
	wl_seat_add_listener(s->seat, &seat_listener, s);
	board_seat(s->board, s->seat);
}

void seat_global_gone(struct seat *s, uint32_t name)
{
	if (!s->seat || name != s->name)
		return;
	seat_caps(s, s->seat, 0);
	board_seat_gone(s->board);
	wl_seat_release(s->seat);
	s->seat = NULL;
}
