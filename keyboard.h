/* keyboard.h - the keyboard at the window: its keymap, the modifiers, the focus and
 * the repeat of a key held. Without Wayland: seat.c hands the events on, mwt.c does
 * what a key asks and has the timer, through callbacks. What a key is, is input.c's.
 * test_keyboard checks it.
 *
 * The rules of keyboard.c are here, KEYBOARD1 to KEYBOARD6 (RULES.md 1.2). */
#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>

#include "input.h"
#include "vt.h"

struct keyboard_callbacks {
	/* What a press asks for, input_key()'s answer. repeat: the key is held, and
	 * this is not its first. */
	void (*key)(void *ud, const struct key_out *k, bool repeat);
	/* The focus came or went: the window looks otherwise */
	void (*focus)(void *ud, bool on);
	/* n bytes of a report, for the program; the view stays */
	void (*report)(void *ud, const char *s, size_t n);
	/* keyboard_tick() is due in delay_ms milliseconds, then rate times a second,
	 * set anew where it ran; a rate of 0: no more. */
	void (*timer)(void *ud, int delay_ms, int rate);
	void *ud;
};

/* The keymap and what is held, in keyboard_priv.h, for keyboard.c and the tests that
 * look inside (CHECK8). */
struct keyboard;

/* A keyboard without a keymap and without the focus, whose keys are asked of vt's
 * modes and composed as the locale says (INPUT38). ctx and vt are the caller's and
 * outlive it. NULL without the memory. */
struct keyboard *keyboard_new(const struct keyboard_callbacks *cb, const struct vt *vt,
			      struct xkb_context *ctx);
void keyboard_free(struct keyboard *k);

/* ---- its keymap and modifiers --------------------------------------------- */

/* The keymap in the n bytes at map, as text.
 *
 * KEYBOARD1. It is taken whole or not at all: one that does not compile leaves the
 * one before, and its keys go on. It ends at a NUL, or at n where the compositor's
 * is missing. Before the first a key does nothing. A key held as a new one comes goes
 * on repeating, as the key it is in that. */
void keyboard_keymap(struct keyboard *k, const char *map, size_t n);

/* wl_keyboard.modifiers */
void keyboard_modifiers(struct keyboard *k, uint32_t depressed, uint32_t latched, uint32_t locked,
			uint32_t group);

/* The VT_MOD_* bits in effect (INPUT1), for the pointer's events too */
unsigned keyboard_mods(const struct keyboard *k);

/* ---- the focus ------------------------------------------------------------- */

/* KEYBOARD2. The focus coming and going is told as it happens, and in mode 1004 the
 * program is sent CSI I and CSI O. It goes once: a keyboard that goes where the
 * focus is gone already tells nothing. With it the repeat ends (KEYBOARD4), and the
 * keys held count as let go (INPUT2).
 *
 * keyboard_leave() is for a keyboard that is gone too, of which no leave comes. */
void keyboard_enter(struct keyboard *k);
void keyboard_leave(struct keyboard *k);
bool keyboard_focused(const struct keyboard *k);

/* ---- keys and their repeat ------------------------------------------------- */

/* The evdev key was pressed or let go.
 *
 * KEYBOARD3. A press does what input_key() says, at once. Held, it does so again
 * after the delay and then at the rate, where the keymap has the key repeat and the
 * rate is not 0. A delay of 0 is a millisecond.
 *
 * KEYBOARD4. The key pressed last repeats, of those that do. Its release ends that,
 * and so does the focus going. The release of another key does not, nor does the
 * press of one that does not repeat, as Shift. */
void keyboard_key(struct keyboard *k, uint32_t evdev, bool press);

/* wl_keyboard.repeat_info.
 *
 * KEYBOARD5. 25 a second after 600 ms until the compositor says. What it says holds
 * from the next press on. Only a rate of 0 holds at once: it ends a repeat that
 * runs. */
void keyboard_repeat(struct keyboard *k, int rate, int delay_ms);
#define REPEAT_RATE_DEFAULT 25   /* per second */
#define REPEAT_DELAY_DEFAULT 600 /* ms */

/* The timer ran out n times since it was asked last.
 *
 * KEYBOARD6. Each is a repeat, at most REPEAT_BURST_MAX at once and the rest not made
 * up: a key held through a long stall of the event loop does not flood the
 * program. */
#define REPEAT_BURST_MAX 32
void keyboard_tick(struct keyboard *k, uint64_t n);

#endif
