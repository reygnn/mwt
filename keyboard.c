/* keyboard.c - see keyboard.h */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>

#include "keyboard_priv.h"

#define EVDEV_OFFSET 8 /* an xkb keycode is the evdev one and this */

struct keyboard *keyboard_new(const struct keyboard_callbacks *cb, const struct vt *vt,
			      struct xkb_context *ctx)
{
	struct keyboard *k = calloc(1, sizeof *k);
	if (!k)
		return NULL;
	k->cb = *cb;
	k->vt = vt;
	k->ctx = ctx;
	k->rate = REPEAT_RATE_DEFAULT; /* KEYBOARD5 */
	k->delay = REPEAT_DELAY_DEFAULT;
	struct xkb_compose_table *ct = xkb_compose_table_new_from_locale(ctx, input_compose_locale(),
									 XKB_COMPOSE_COMPILE_NO_FLAGS);
	if (ct) {
		k->compose = xkb_compose_state_new(ct, XKB_COMPOSE_STATE_NO_FLAGS);
		xkb_compose_table_unref(ct);
	}
	return k;
}

void keyboard_free(struct keyboard *k)
{
	if (!k)
		return;
	xkb_compose_state_unref(k->compose);
	xkb_state_unref(k->state);
	xkb_keymap_unref(k->keymap);
	free(k);
}

/* ---- its keymap and modifiers --------------------------------------------- */

void keyboard_keymap(struct keyboard *k, const char *map, size_t n) /* KEYBOARD1 */
{
	struct xkb_keymap *km = xkb_keymap_new_from_buffer(k->ctx, map, strnlen(map, n),
		XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
	if (!km)
		return;
	struct xkb_state *st = xkb_state_new(km);
	if (!st) {
		xkb_keymap_unref(km);
		return;
	}
	xkb_state_unref(k->state);
	xkb_keymap_unref(k->keymap);
	k->keymap = km;
	k->state = st;
}

void keyboard_modifiers(struct keyboard *k, uint32_t depressed, uint32_t latched, uint32_t locked,
			uint32_t group)
{
	if (k->state)
		xkb_state_update_mask(k->state, depressed, latched, locked, 0, 0, group);
}

unsigned keyboard_mods(const struct keyboard *k)
{
	return input_mods(k->state);
}

/* ---- keys and their repeat ------------------------------------------------- */

static void stop_repeat(struct keyboard *k)
{
	k->held = 0;
	k->cb.timer(k->cb.ud, 0, 0);
}

/* a press, or a repeat of it */
static void press_key(struct keyboard *k, xkb_keycode_t code, bool repeat)
{
	if (!k->state)
		return; /* no keymap yet, and nothing composed: KEYBOARD1 */
	struct key_out out;
	input_key(k->state, k->compose, k->vt, code, &out);
	if (out.act != DO_NONE)
		k->cb.key(k->cb.ud, &out, repeat);
}

void keyboard_key(struct keyboard *k, uint32_t evdev, bool press)
{
	xkb_keycode_t code = evdev + EVDEV_OFFSET;
	if (!press) {
		if (code == k->held)
			stop_repeat(k); /* KEYBOARD4 */
		return;
	}
	press_key(k, code, false);
	if (k->rate > 0 && k->keymap && xkb_keymap_key_repeats(k->keymap, code)) {
		k->held = code;
		k->cb.timer(k->cb.ud, k->delay > 1 ? k->delay : 1, k->rate); /* KEYBOARD3 */
	}
}

void keyboard_repeat(struct keyboard *k, int rate, int delay_ms)
{
	k->rate = rate;
	k->delay = delay_ms;
	if (rate <= 0 && k->held)
		stop_repeat(k); /* KEYBOARD5 */
}

void keyboard_tick(struct keyboard *k, uint64_t n) /* KEYBOARD6 */
{
	if (n > REPEAT_BURST_MAX)
		n = REPEAT_BURST_MAX;
	while (k->held && n--)
		press_key(k, k->held, true);
}

/* ---- the focus: KEYBOARD2 --------------------------------------------------- */

static void focus(struct keyboard *k, bool on)
{
	k->focused = on;
	k->cb.focus(k->cb.ud, on);
	if (vt_mode(k->vt) & MODE_FOCUS)
		k->cb.report(k->cb.ud, on ? "\033[I" : "\033[O", 3);
}

void keyboard_enter(struct keyboard *k)
{
	focus(k, true);
}

void keyboard_leave(struct keyboard *k)
{
	stop_repeat(k);
	if (k->compose)
		xkb_compose_state_reset(k->compose);
	/* Shift let go elsewhere would still count, for Shift+wheel or a click */
	input_leave(k->state);
	if (k->focused)
		focus(k, false);
}

bool keyboard_focused(const struct keyboard *k)
{
	return k->focused;
}
