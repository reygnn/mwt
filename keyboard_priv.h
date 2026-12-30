/* keyboard_priv.h - the keymap and what is held. For keyboard.c and the tests that
 * look inside; every other module has the functions of keyboard.h (RULES.md
 * CHECK8) */
#ifndef KEYBOARD_PRIV_H
#define KEYBOARD_PRIV_H

#include "keyboard.h"

struct keyboard {
	struct keyboard_callbacks cb;
	const struct vt *vt;
	struct xkb_context *ctx;
	struct xkb_keymap *keymap;         /* NULL before the first, */
	struct xkb_state *state;           /* and so this */
	struct xkb_compose_state *compose; /* NULL where the locale has no table */
	bool focused;
	int rate, delay;                   /* of a repeat: a second, ms */
	xkb_keycode_t held;                /* the key that repeats, 0 for none */
};

#endif
