/* test_keyboard.c - keyboard.c, the keyboard at the window, with a keymap compiled
 * here as a compositor would send it, and callbacks that note what they are asked:
 * make check */
#define _GNU_SOURCE
#include <linux/input-event-codes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-compose.h>

#include "keyboard_priv.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* What keyboard.c called since the last asked() is told, in order; ^ is ESC. A key
 * is its bytes or the number of what it asks, with + for a repeat. */
#define ASKED(want) do { checks++; if (strcmp(w.log, want)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: asked for '%s', not '%s'\n", __FILE__, __LINE__, w.log, want); } \
	w.log[0] = '\0'; } while (0)

/* the modifiers' bits, as wl_keyboard.modifiers has them in this keymap */
enum { SHIFT = 1, CTRL = 4 };

static struct xkb_context *ctx;
static char *us, *de, *two; /* keymaps as text: two has both */

static struct {
	struct vt *vt;
	struct keyboard *k;
	char log[1000];
} w;

/* calloc that fails, when asked */
void *__real_calloc(size_t n, size_t sz);
static bool no_calloc;
void *__wrap_calloc(size_t n, size_t sz) { return no_calloc ? NULL : __real_calloc(n, sz); }

/* xkb_state_new that fails, when asked */
struct xkb_state *__real_xkb_state_new(struct xkb_keymap *km);
static bool no_state;
struct xkb_state *__wrap_xkb_state_new(struct xkb_keymap *km)
{
	return no_state ? NULL : __real_xkb_state_new(km);
}

static void asked(const char *fmt, ...)
{
	size_t n = strlen(w.log);
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(w.log + n, sizeof w.log - n, fmt, ap);
	va_end(ap);
}

static void bytes(const char *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		asked("%c", s[i] == '\033' ? '^' : s[i]);
}

static void key(void *ud, const struct key_out *k, bool repeat)
{
	CHECK(ud == &w);
	if (k->act == DO_SEND)
		bytes(k->buf, k->n);
	else
		asked("do%d", k->act);
	asked(repeat ? "+ " : " ");
}
static void focus(void *ud, bool on)
{
	CHECK(ud == &w && keyboard_focused(w.k) == on);
	asked(on ? "in " : "out ");
}
static void report(void *ud, const char *s, size_t n)
{
	CHECK(ud == &w);
	asked("r");
	bytes(s, n);
	asked(" ");
}
static void timer(void *ud, int delay_ms, int rate)
{
	CHECK(ud == &w);
	if (rate)
		asked("timer%d/%d ", delay_ms, rate);
	else
		asked("stop ");
}
static void reply(void *ud, const char *b, size_t n) { (void)ud, (void)b, (void)n; }
static void title(void *ud, const char *s) { (void)ud, (void)s; }

static void say(const char *s)
{
	vt_write(w.vt, s, strlen(s));
}

static void give(const char *map)
{
	keyboard_keymap(w.k, map, strlen(map) + 1);
}

static void begin(const char *map)
{
	memset(&w, 0, sizeof w);
	const struct vt_callbacks vcb = { .write = reply, .title = title };
	const struct keyboard_callbacks cb = { key, focus, report, timer, &w };
	w.vt = vt_new(20, 5, 10, &vcb);
	w.k = w.vt ? keyboard_new(&cb, w.vt, ctx) : NULL;
	if (!w.k)
		abort();
	if (map)
		give(map);
}

static void end(void)
{
	ASKED("");
	keyboard_free(w.k);
	vt_free(w.vt);
}

static void tap(uint32_t code)
{
	keyboard_key(w.k, code, true);
	keyboard_key(w.k, code, false);
}

static void test_keymap(void) /* KEYBOARD1 */
{
	begin(NULL);
	keyboard_modifiers(w.k, SHIFT, 0, 0, 0);
	CHECK(keyboard_mods(w.k) == 0);
	tap(KEY_Y);
	keyboard_enter(w.k);
	keyboard_leave(w.k);
	ASKED("in stop out ");
	give("xkb_keymap {");
	tap(KEY_Y);
	ASKED(""); /* nor a repeat */

	keyboard_repeat(w.k, 0, 0);
	give(us);
	tap(KEY_Y);
	give("xkb_keymap {");
	tap(KEY_Y);
	no_state = true;
	give(de);
	no_state = false;
	tap(KEY_Y);
	ASKED("y y y ");
	give(de);
	tap(KEY_Y);
	ASKED("z ");

	/* without the NUL at its end, nothing past it is read (ASan) */
	size_t n = strlen(us);
	char *bare = malloc(n);
	if (!bare)
		abort();
	memcpy(bare, us, n);
	keyboard_keymap(w.k, bare, n);
	free(bare);
	tap(KEY_Y);
	ASKED("y ");
	/* and past a NUL nothing either */
	if (asprintf(&bare, "%s%c%s", us, 0, "xkb_keymap {") < 0)
		abort();
	give(de);
	keyboard_keymap(w.k, bare, n + 13);
	free(bare);
	tap(KEY_Y);
	ASKED("y ");
	end();
}

static void test_modifiers(void)
{
	begin(us);
	keyboard_repeat(w.k, 0, 0);
	keyboard_modifiers(w.k, SHIFT, 0, 0, 0);
	CHECK(keyboard_mods(w.k) == VT_MOD_SHIFT);
	tap(KEY_A);
	keyboard_modifiers(w.k, 0, SHIFT, 0, 0);
	tap(KEY_B);
	keyboard_modifiers(w.k, 0, 0, SHIFT, 0);
	tap(KEY_C);
	keyboard_modifiers(w.k, SHIFT | CTRL, 0, 0, 0);
	CHECK(keyboard_mods(w.k) == (VT_MOD_SHIFT | VT_MOD_CTRL));
	ASKED("A B C ");

	/* the layout in effect, of a keymap with two */
	give(two);
	keyboard_modifiers(w.k, 0, 0, 0, 1);
	tap(KEY_Y);
	keyboard_modifiers(w.k, 0, 0, 0, 0);
	tap(KEY_Y);
	ASKED("z y ");

	give(us);
	keyboard_modifiers(w.k, SHIFT | CTRL, 0, 0, 0);
	keyboard_key(w.k, KEY_C, true);
	char want[20];
	snprintf(want, sizeof want, "do%d ", DO_COPY);
	ASKED(want);
	end();
}

static void test_focus(void) /* KEYBOARD2 */
{
	begin(us);
	CHECK(!keyboard_focused(w.k));
	keyboard_enter(w.k);
	CHECK(keyboard_focused(w.k));
	keyboard_leave(w.k);
	CHECK(!keyboard_focused(w.k));
	ASKED("in stop out ");
	keyboard_leave(w.k); /* the keyboard goes after */
	ASKED("stop ");
	say("\033[?1004h");
	keyboard_enter(w.k);
	keyboard_leave(w.k);
	keyboard_leave(w.k);
	ASKED("in r^[I stop out r^[O stop ");

	/* INPUT2: the modifiers, and a dead key waiting for the next */
	keyboard_repeat(w.k, 0, 0);
	static const char table[] = "<a> <b> : \"x\"\n";
	struct xkb_compose_table *ct = xkb_compose_table_new_from_buffer(ctx, table, sizeof table - 1,
		"C.UTF-8", XKB_COMPOSE_FORMAT_TEXT_V1, XKB_COMPOSE_COMPILE_NO_FLAGS);
	if (!ct)
		abort();
	xkb_compose_state_unref(w.k->compose);
	w.k->compose = xkb_compose_state_new(ct, XKB_COMPOSE_STATE_NO_FLAGS);
	xkb_compose_table_unref(ct);
	tap(KEY_A);
	ASKED("");
	tap(KEY_B);
	ASKED("x ");
	tap(KEY_A);
	keyboard_modifiers(w.k, SHIFT, 0, 0, 0);
	keyboard_leave(w.k);
	CHECK(keyboard_mods(w.k) == 0);
	tap(KEY_B);
	ASKED("stop b ");
	end();
}

static void test_repeat(void) /* KEYBOARD3, KEYBOARD4, KEYBOARD5 */
{
	begin(us);
	keyboard_key(w.k, KEY_A, true);
	ASKED("a timer600/25 "); /* KEYBOARD5 */
	keyboard_tick(w.k, 1);
	keyboard_tick(w.k, 2);
	ASKED("a+ a+ a+ ");
	keyboard_repeat(w.k, 40, 200);
	keyboard_tick(w.k, 1); /* the one held goes on as it was */
	ASKED("a+ ");
	keyboard_key(w.k, KEY_B, true);
	ASKED("b timer200/40 ");
	keyboard_tick(w.k, 1);
	keyboard_key(w.k, KEY_A, false);
	keyboard_tick(w.k, 1);
	keyboard_key(w.k, KEY_LEFTSHIFT, true);
	keyboard_tick(w.k, 1);
	ASKED("b+ b+ b+ ");
	keyboard_key(w.k, KEY_B, false);
	keyboard_tick(w.k, 1); /* one that ran out before it was stopped */
	keyboard_key(w.k, KEY_B, false);
	ASKED("stop ");

	keyboard_enter(w.k);
	keyboard_key(w.k, KEY_A, true);
	keyboard_leave(w.k);
	keyboard_tick(w.k, 1);
	ASKED("in a timer200/40 stop out ");
	keyboard_key(w.k, KEY_A, false);

	keyboard_repeat(w.k, 40, 0);
	keyboard_key(w.k, KEY_A, true);
	keyboard_key(w.k, KEY_A, false);
	ASKED("a timer1/40 stop ");
	keyboard_repeat(w.k, 0, 200);
	keyboard_key(w.k, KEY_A, true);
	keyboard_tick(w.k, 1);
	ASKED("a ");
	/* a rate of 0 with a key held: it ends, and the next one does not begin */
	keyboard_repeat(w.k, 40, 200);
	keyboard_key(w.k, KEY_A, true);
	keyboard_repeat(w.k, 0, 200);
	keyboard_tick(w.k, 1);
	keyboard_key(w.k, KEY_B, true);
	keyboard_tick(w.k, 1);
	ASKED("a timer200/40 stop b ");
	keyboard_repeat(w.k, 40, 200); /* nor does it go on once there is a rate again */
	keyboard_tick(w.k, 1);
	ASKED("");
	end();
}

/* KEYBOARD1: a key held as the keymap changes */
static void test_keymap_held(void)
{
	begin(us);
	keyboard_key(w.k, KEY_Y, true);
	give(de);
	keyboard_tick(w.k, 1);
	keyboard_key(w.k, KEY_Y, false);
	ASKED("y timer600/25 z+ stop ");
	end();
}

static void test_stall(void) /* KEYBOARD6 */
{
	begin(us);
	keyboard_key(w.k, KEY_A, true);
	w.log[0] = '\0';
	keyboard_tick(w.k, REPEAT_BURST_MAX - 1);
	CHECK(strlen(w.log) == 3 * (REPEAT_BURST_MAX - 1));
	w.log[0] = '\0';
	keyboard_tick(w.k, REPEAT_BURST_MAX + 1);
	CHECK(strlen(w.log) == 3 * REPEAT_BURST_MAX);
	w.log[0] = '\0';
	keyboard_tick(w.k, UINT64_MAX);
	CHECK(strlen(w.log) == 3 * REPEAT_BURST_MAX);
	w.log[0] = '\0';
	keyboard_tick(w.k, 0);
	end();
}

static void test_no_memory(void)
{
	no_calloc = true;
	struct keyboard *k = keyboard_new(&(struct keyboard_callbacks){ 0 }, NULL, ctx);
	no_calloc = false;
	CHECK(!k);
	keyboard_free(k); /* as free() */
}

static char *keymap(const char *layout)
{
	struct xkb_rule_names names = { .layout = layout };
	struct xkb_keymap *km = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
	char *s = km ? xkb_keymap_get_as_string(km, XKB_KEYMAP_FORMAT_TEXT_V1) : NULL;
	xkb_keymap_unref(km);
	if (!s) {
		fprintf(stderr, "test_keyboard: no keymap %s\n", layout);
		exit(1);
	}
	return s;
}

int main(void)
{
	ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!ctx)
		abort();
	xkb_context_set_log_level(ctx, XKB_LOG_LEVEL_CRITICAL); /* keymaps that do not compile */
	us = keymap("us");
	de = keymap("de");
	two = keymap("us,de");
	test_keymap();
	test_modifiers();
	test_focus();
	test_repeat();
	test_keymap_held();
	test_stall();
	test_no_memory();
	free(us);
	free(de);
	free(two);
	xkb_context_unref(ctx);
	printf("test_keyboard: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
