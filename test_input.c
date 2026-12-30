/* test_input.c - keys and mouse reports without a compositor: keymaps compiled
 * from layout names, as a compositor would send them; make check */
#define _GNU_SOURCE
#include <linux/input-event-codes.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "input.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* bytes as C escapes, for the failure message */
static const char *esc(const char *s, size_t n)
{
	static char out[4][256];
	static int k;
	char *o = out[k++ % 4];
	size_t j = 0;
	for (size_t i = 0; i < n && j < 250; i++) {
		unsigned char c = (unsigned char)s[i];
		j += (size_t)snprintf(o + j, 256 - j, c >= 0x20 && c < 0x7f && c != '\\' ?
				      "%c" : "\\x%02x", c);
	}
	o[j] = 0;
	return o;
}

static void check_bytes(const char *file, int line, const char *what, const char *got,
			size_t n, const char *want, size_t wn)
{
	checks++;
	if (n == wn && !memcmp(got, want, n))
		return;
	failures++;
	fprintf(stderr, "%s:%d: FAIL: %s: \"%s\", expected \"%s\"\n", file, line, what,
		esc(got, n), esc(want, wn));
}

/* want is a literal, so sizeof counts an embedded NUL */
#define CHECK_SEND(o, want) do { \
	struct key_out o_ = (o); /* once: a key through compose changes its state */ \
	CHECK(o_.act == DO_SEND); \
	check_bytes(__FILE__, __LINE__, #o, o_.buf, o_.n, want, sizeof want - 1); \
} while (0)

static void nop_write(void *ud, const char *b, size_t n) { (void)ud; (void)b; (void)n; }
static void nop_title(void *ud, const char *s) { (void)ud; (void)s; }

static struct vt *vt;
static struct xkb_context *ctx;

static void mode(const char *seq)
{
	vt_write(vt, seq, strlen(seq));
}

struct kb {
	struct xkb_keymap *km;
	struct xkb_state *st;
};

/* numpad:microsoft: Shift takes NumLock off the keypad, which xkeyboard-config
 * 2.49 no longer does by itself; older ones know the option too */
static struct kb kb_new(const char *layout, const char *variant)
{
	struct xkb_rule_names names = { .layout = layout, .variant = variant,
					.options = "numpad:microsoft" };
	struct kb k = { xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS),
			NULL };
	if (!k.km) {
		fprintf(stderr, "test_input: no keymap for layout %s; xkeyboard-config?\n", layout);
		exit(1);
	}
	k.st = xkb_state_new(k.km);
	return k;
}

/* a keymap for another model, as jp106 for the keys only JIS has */
static struct kb kb_model(const char *model, const char *layout, const char *variant)
{
	struct xkb_rule_names names = { .model = model, .layout = layout, .variant = variant };
	struct kb k = { xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS),
			NULL };
	if (!k.km) {
		fprintf(stderr, "test_input: no keymap for %s %s; xkeyboard-config?\n", model, layout);
		exit(1);
	}
	k.st = xkb_state_new(k.km);
	return k;
}

/* the keysym at level (0 none, 1 Shift, 2 AltGr) of layout 0 */
static xkb_keysym_t sym_at(const struct kb *k, int key, int level)
{
	const xkb_keysym_t *syms;
	return xkb_keymap_key_get_syms_by_level(k->km, (xkb_keycode_t)(key + 8), 0,
						(xkb_level_index_t)level, &syms) == 1 ? syms[0]
										     : XKB_KEY_NoSymbol;
}

/* us with the keys given changed: from parts every xkeyboard-config has, as
 * older ones (Ubuntu 24.04) lack options such as fkeys:basic_13-24 */
static struct kb kb_text(const char *keys)
{
	char text[2048];
	snprintf(text, sizeof text,
		 "xkb_keymap {\n"
		 "  xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
		 "  xkb_types { include \"complete\" };\n"
		 "  xkb_compat { include \"complete\" };\n"
		 "  xkb_symbols { include \"pc+us\"\n%s  };\n"
		 "};\n", keys);
	struct kb k = { xkb_keymap_new_from_string(ctx, text, XKB_KEYMAP_FORMAT_TEXT_V1,
						   XKB_KEYMAP_COMPILE_NO_FLAGS), NULL };
	if (!k.km) {
		fprintf(stderr, "test_input: the keymap does not compile:\n%s", keys);
		exit(1);
	}
	k.st = xkb_state_new(k.km);
	return k;
}

/* us with F13 to F24 on their keys, which xkb's rules give XF86 keysyms */
static struct kb kb_fkeys(void)
{
	return kb_text(
		"    key <FK13> { [ F13 ] }; key <FK14> { [ F14 ] }; key <FK15> { [ F15 ] };\n"
		"    key <FK16> { [ F16 ] }; key <FK17> { [ F17 ] }; key <FK18> { [ F18 ] };\n"
		"    key <FK19> { [ F19 ] }; key <FK20> { [ F20 ] }; key <FK21> { [ F21 ] };\n"
		"    key <FK22> { [ F22 ] }; key <FK23> { [ F23 ] }; key <FK24> { [ F24 ] };\n");
}

static void kb_free(struct kb *k)
{
	xkb_state_unref(k->st);
	xkb_keymap_unref(k->km);
}

enum { NUM = 8, CAPS = 16 }; /* NumLock and Caps Lock, next to the VT_MOD_* bits */

/* VT_MOD_* and NUM held, layout group locked, as wl_keyboard.modifiers sets them */
static void hold(struct kb *k, unsigned mods, unsigned group)
{
	xkb_mod_mask_t dep = 0, lock = 0;
	if (mods & VT_MOD_SHIFT)
		dep |= 1u << xkb_keymap_mod_get_index(k->km, XKB_MOD_NAME_SHIFT);
	if (mods & VT_MOD_ALT)
		dep |= 1u << xkb_keymap_mod_get_index(k->km, XKB_MOD_NAME_ALT);
	if (mods & VT_MOD_CTRL)
		dep |= 1u << xkb_keymap_mod_get_index(k->km, XKB_MOD_NAME_CTRL);
	if (mods & NUM)
		lock |= 1u << xkb_keymap_mod_get_index(k->km, XKB_MOD_NAME_NUM);
	if (mods & CAPS)
		lock |= 1u << xkb_keymap_mod_get_index(k->km, XKB_MOD_NAME_CAPS);
	xkb_state_update_mask(k->st, dep, 0, lock, 0, 0, group);
}

/* the evdev key with mods, layout group 0, no compose */
static struct key_out key(struct kb *k, int evdev, unsigned mods)
{
	struct key_out o;
	hold(k, mods, 0);
	input_key(k->st, NULL, vt, (xkb_keycode_t)evdev + 8, &o);
	return o;
}

/* the same with AltGr */
static struct key_out key_altgr(struct kb *k, int evdev, unsigned mods)
{
	struct key_out o;
	hold(k, mods, 0);
	xkb_state_update_mask(k->st,
			      xkb_state_serialize_mods(k->st, XKB_STATE_MODS_DEPRESSED) |
			      1u << xkb_keymap_mod_get_index(k->km, "Mod5"), 0, 0, 0, 0, 0);
	input_key(k->st, NULL, vt, (xkb_keycode_t)evdev + 8, &o);
	return o;
}

enum { S = VT_MOD_SHIFT, A = VT_MOD_ALT, C = VT_MOD_CTRL };

/* INPUT3 */
static void test_vt_key_map(void)
{
	static const struct { xkb_keysym_t sym; enum vt_key key; } map[] = {
		{ XKB_KEY_Up, VT_KEY_UP }, { XKB_KEY_KP_Up, VT_KEY_UP },
		{ XKB_KEY_Down, VT_KEY_DOWN }, { XKB_KEY_KP_Down, VT_KEY_DOWN },
		{ XKB_KEY_Right, VT_KEY_RIGHT }, { XKB_KEY_KP_Right, VT_KEY_RIGHT },
		{ XKB_KEY_Left, VT_KEY_LEFT }, { XKB_KEY_KP_Left, VT_KEY_LEFT },
		{ XKB_KEY_Home, VT_KEY_HOME }, { XKB_KEY_KP_Home, VT_KEY_HOME },
		{ XKB_KEY_End, VT_KEY_END }, { XKB_KEY_KP_End, VT_KEY_END },
		{ XKB_KEY_Insert, VT_KEY_INSERT }, { XKB_KEY_KP_Insert, VT_KEY_INSERT },
		{ XKB_KEY_Delete, VT_KEY_DELETE }, { XKB_KEY_KP_Delete, VT_KEY_DELETE },
		{ XKB_KEY_Prior, VT_KEY_PAGE_UP }, { XKB_KEY_KP_Prior, VT_KEY_PAGE_UP },
		{ XKB_KEY_Next, VT_KEY_PAGE_DOWN }, { XKB_KEY_KP_Next, VT_KEY_PAGE_DOWN },
		{ XKB_KEY_BackSpace, VT_KEY_BACKSPACE },
		{ XKB_KEY_Return, VT_KEY_ENTER }, { XKB_KEY_KP_Enter, VT_KEY_ENTER },
		{ XKB_KEY_Tab, VT_KEY_TAB }, { XKB_KEY_ISO_Left_Tab, VT_KEY_BACKTAB },
		{ XKB_KEY_Escape, VT_KEY_ESCAPE },
		{ XKB_KEY_F1, VT_KEY_F1 }, { XKB_KEY_F5, VT_KEY_F5 }, { XKB_KEY_F12, VT_KEY_F12 },
		/* text, and keys mwt does not encode */
		{ XKB_KEY_a, VT_KEY_COUNT }, { XKB_KEY_space, VT_KEY_COUNT },
		{ XKB_KEY_F13, VT_KEY_COUNT }, { XKB_KEY_KP_5, VT_KEY_COUNT },
		{ XKB_KEY_KP_Begin, VT_KEY_BEGIN }, { XKB_KEY_Menu, VT_KEY_MENU },
		{ XKB_KEY_NoSymbol, VT_KEY_COUNT },
	};
	for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
		checks++;
		if (input_vt_key(map[i].sym) != map[i].key) {
			failures++;
			fprintf(stderr, "FAIL: keysym 0x%x is vt_key %d, expected %d\n",
				map[i].sym, input_vt_key(map[i].sym), map[i].key);
		}
	}
	for (xkb_keysym_t s = XKB_KEY_F1; s <= XKB_KEY_F12; s++)
		CHECK((int)input_vt_key(s) == VT_KEY_F1 + (int)(s - XKB_KEY_F1));
}

static void test_text(void)
{
	struct kb k = kb_new("us", NULL);
	CHECK_SEND(key(&k, KEY_A, 0), "a");
	CHECK_SEND(key(&k, KEY_A, S), "A");
	CHECK_SEND(key(&k, KEY_A, A), "\033a");
	CHECK_SEND(key(&k, KEY_A, S | A), "\033A");
	CHECK_SEND(key(&k, KEY_1, S), "!");
	CHECK_SEND(key(&k, KEY_SPACE, 0), " ");
	/* Ctrl makes control bytes, Alt puts ESC before them (INPUT10, INPUT14) */
	CHECK_SEND(key(&k, KEY_A, C), "\x01");
	CHECK_SEND(key(&k, KEY_C, C), "\x03");
	CHECK_SEND(key(&k, KEY_Z, C), "\x1a");
	CHECK_SEND(key(&k, KEY_C, C | A), "\033\x03");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "\033");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C), "\x1c");
	/* Ctrl+? is DEL, as xterm (INPUT11) */
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\x7f");
	CHECK_SEND(key(&k, KEY_SLASH, C | S | A), "\033\x7f");
	CHECK_SEND(key(&k, KEY_SLASH, S), "?");
	CHECK_SEND(key(&k, KEY_SLASH, C), "\x1f"); /* Ctrl+/ stays US */
	CHECK_SEND(key(&k, KEY_SLASH, C | A), "\033\x1f");
	/* Ctrl+Shift+letter that is no shortcut: the control byte as without Shift */
	CHECK_SEND(key(&k, KEY_B, C | S), "\x02");
	/* NUL from Ctrl+Space, Ctrl+2 and Ctrl+@: xkbcommon gives it itself */
	CHECK_SEND(key(&k, KEY_SPACE, C), "\0");
	CHECK_SEND(key(&k, KEY_2, C), "\0");
	CHECK_SEND(key(&k, KEY_2, C | S), "\0");
	CHECK_SEND(key(&k, KEY_SPACE, C | A), "\033\0");
	/* keys without text send nothing */
	CHECK(key(&k, KEY_LEFTSHIFT, 0).act == DO_NONE);
	CHECK(key(&k, KEY_PAUSE, 0).act == DO_NONE);
	CHECK(key(&k, KEY_CAPSLOCK, 0).act == DO_NONE);
	kb_free(&k);
}

/* INPUT3, INPUT4 */
static void test_special_keys(void)
{
	struct kb k = kb_new("us", NULL);
	CHECK_SEND(key(&k, KEY_UP, 0), "\033[A");
	CHECK_SEND(key(&k, KEY_UP, C), "\033[1;5A");
	CHECK_SEND(key(&k, KEY_LEFT, S | A | C), "\033[1;8D");
	CHECK_SEND(key(&k, KEY_ENTER, 0), "\r");
	CHECK_SEND(key(&k, KEY_ENTER, A), "\033\r");
	CHECK_SEND(key(&k, KEY_TAB, 0), "\t");
	CHECK_SEND(key(&k, KEY_TAB, S), "\033[Z"); /* ISO_Left_Tab */
	CHECK_SEND(key(&k, KEY_BACKSPACE, 0), "\x7f");
	CHECK_SEND(key(&k, KEY_BACKSPACE, C), "\b");
	CHECK_SEND(key(&k, KEY_ESC, 0), "\033");
	CHECK_SEND(key(&k, KEY_F1, 0), "\033OP");
	CHECK_SEND(key(&k, KEY_F5, S), "\033[15;2~");
	CHECK_SEND(key(&k, KEY_DELETE, 0), "\033[3~");
	CHECK_SEND(key(&k, KEY_PAGEUP, 0), "\033[5~");
	CHECK_SEND(key(&k, KEY_HOME, 0), "\033[H");
	/* the keypad without NumLock is the cursor block, with it digits */
	CHECK_SEND(key(&k, KEY_KP8, 0), "\033[A");
	CHECK_SEND(key(&k, KEY_KP8, NUM), "8");
	CHECK_SEND(key(&k, KEY_KP9, 0), "\033[5~");
	CHECK_SEND(key(&k, KEY_KPENTER, 0), "\r");
	/* the keypad's 5 and Menu, as xterm */
	CHECK_SEND(key(&k, KEY_KP5, 0), "\033[E");
	CHECK_SEND(key(&k, KEY_KP5, C), "\033[1;5E");
	CHECK_SEND(key(&k, KEY_KP5, NUM), "5");
	CHECK_SEND(key(&k, KEY_COMPOSE, 0), "\033[29~");
	CHECK_SEND(key(&k, KEY_COMPOSE, A), "\033[29;3~");
	/* F13 and up are XF86 keys in xkb's default keymaps */
	CHECK(key(&k, KEY_F13, 0).act == DO_NONE);
	kb_free(&k);
	/* where they are F13 to F24: Shift+F1 to F12, kf13 to kf24 of mwt.info and of
	 * xterm's terminfo (xterm itself sends CSI 25 ~ and on) */
	k = kb_fkeys();
	CHECK_SEND(key(&k, KEY_F13, 0), "\033[1;2P");
	CHECK_SEND(key(&k, KEY_F16, 0), "\033[1;2S");
	CHECK_SEND(key(&k, KEY_F17, 0), "\033[15;2~");
	CHECK_SEND(key(&k, KEY_F24, 0), "\033[24;2~");
	CHECK_SEND(key(&k, KEY_F13, C), "\033[1;6P");
	CHECK_SEND(key(&k, KEY_F1, 0), "\033OP");
	CHECK_SEND(key(&k, KEY_A, S), "A");
	kb_free(&k);
	/* the modes of the terminal: DECCKM; newline mode (LNM) is left out */
	k = kb_new("us", NULL);
	mode("\033[?1h");
	CHECK_SEND(key(&k, KEY_UP, 0), "\033OA");
	CHECK_SEND(key(&k, KEY_UP, C), "\033[1;5A");
	mode("\033[?1l\033[20h");
	CHECK_SEND(key(&k, KEY_ENTER, 0), "\r");
	mode("\033[20l");
	kb_free(&k);
}

/* INPUT7 to INPUT9 */
static void test_shortcuts(void)
{
	struct kb k = kb_new("us", NULL);
	CHECK(key(&k, KEY_A, C | S).act == DO_SELECT_ALL);
	CHECK(key(&k, KEY_C, C | S).act == DO_COPY);
	CHECK(key(&k, KEY_V, C | S).act == DO_PASTE);
	CHECK(key(&k, KEY_C, C | S | A).act == DO_COPY);
	/* not without Shift, or without Ctrl */
	CHECK_SEND(key(&k, KEY_C, C), "\x03");
	CHECK_SEND(key(&k, KEY_V, S), "V");
	CHECK_SEND(key(&k, KEY_EQUAL, C), "=");

	/* Shift alone: the scrollback and the primary selection */
	CHECK(key(&k, KEY_INSERT, S).act == DO_PASTE_PRIMARY);
	CHECK(key(&k, KEY_PAGEUP, S).act == DO_VIEW_PAGE_UP);
	CHECK(key(&k, KEY_PAGEDOWN, S).act == DO_VIEW_PAGE_DOWN);
	CHECK(key(&k, KEY_HOME, S).act == DO_VIEW_TOP);
	CHECK(key(&k, KEY_END, S).act == DO_VIEW_BOTTOM);
	CHECK(key(&k, KEY_KP9, S).act == DO_VIEW_PAGE_UP);
	CHECK(key(&k, KEY_KP7, S).act == DO_VIEW_TOP);
	CHECK(key(&k, KEY_KP0, S).act == DO_PASTE_PRIMARY);
	/* With NumLock, Shift makes the digit a cursor key again: no paste and no
	 * jump in the history, the key goes out with Shift, as xterm 407 sends it */
	CHECK_SEND(key(&k, KEY_KP0, S | NUM), "\033[2;2~");
	CHECK_SEND(key(&k, KEY_KP7, S | NUM), "\033[1;2H");
	CHECK_SEND(key(&k, KEY_KP1, S | NUM), "\033[1;2F");
	CHECK_SEND(key(&k, KEY_KP9, S | NUM), "\033[5;2~");
	CHECK_SEND(key(&k, KEY_KP8, S | NUM), "\033[1;2A");
	CHECK_SEND(key(&k, KEY_KP8, S | C | NUM), "\033[1;6A");
	CHECK_SEND(key(&k, KEY_KP5, S | NUM), "\033[1;2E"); /* KP_Begin */
	/* the keys of their own keep Shift with NumLock */
	CHECK(key(&k, KEY_INSERT, S | NUM).act == DO_PASTE_PRIMARY);
	CHECK(key(&k, KEY_PAGEUP, S | NUM).act == DO_VIEW_PAGE_UP);
	CHECK_SEND(key(&k, KEY_UP, S | NUM), "\033[1;2A");
	CHECK(key(&k, KEY_C, C | S | NUM).act == DO_COPY);
	kb_free(&k);
	/* by the base letter: a key with nothing on its first level has none, an a
	 * with Shift makes it no select all */
	k = kb_text("    replace key <AC01> { type = \"TWO_LEVEL\", [ NoSymbol, a ] };\n");
	CHECK(sym_at(&k, KEY_A, 0) == XKB_KEY_NoSymbol && sym_at(&k, KEY_A, 1) == XKB_KEY_a);
	CHECK(key(&k, KEY_A, C | S).act != DO_SELECT_ALL);
	kb_free(&k);
	/* a keypad key whose Shift level is the same key: xkb counts Shift as used,
	 * but without NumLock it is still Shift+PgUp */
	k = kb_text("    key <KP9> { type = \"TWO_LEVEL\", [ KP_Prior, KP_Prior ] };\n");
	hold(&k, S, 0);
	CHECK(xkb_state_mod_index_is_consumed(k.st, KEY_KP9 + 8,
		xkb_keymap_mod_get_index(k.km, XKB_MOD_NAME_SHIFT)) > 0);
	CHECK(key(&k, KEY_KP9, S).act == DO_VIEW_PAGE_UP);
	kb_free(&k);
	/* Neo's layer 4 is a NumLock on letter keys: Shift there is no keypad's,
	 * Shift+PgUp from it pages back, Caps Lock or not */
	k = kb_new("de", "neo");
	hold(&k, S | NUM | CAPS, 0);
	CHECK(xkb_state_key_get_one_sym(k.st, KEY_Q + 8) == XKB_KEY_Prior);
	CHECK(key(&k, KEY_Q, S | NUM | CAPS).act == DO_VIEW_PAGE_UP);
	CHECK(key(&k, KEY_Q, S | NUM).act == DO_VIEW_PAGE_UP);
	/* Ctrl+Shift there is no shortcut of the base letter (a, c, v; ä as c) */
	CHECK_SEND(key(&k, KEY_D, C | S | NUM), "\033[1;6B");
	CHECK_SEND(key(&k, KEY_R, C | S | NUM), "\033[3;6~");
	CHECK_SEND(key(&k, KEY_C, C | S | NUM), "\033[2;6~");
	CHECK_SEND(key(&k, KEY_W, C | S | NUM), "\b");
	/* the zoom goes by the keysym, so layer 4's PgUp, PgDn and Home zoom
	 * (INPUT37) */
	CHECK(key(&k, KEY_Q, C | S | NUM).act == DO_ZOOM_IN);
	/* the letters themselves still are */
	CHECK(key(&k, KEY_D, C | S).act == DO_SELECT_ALL);
	kb_free(&k);
	k = kb_new("us", NULL);
	/* with Ctrl or Alt they go to the program; Ctrl+Shift+PgUp is the
	 * zoom's (INPUT37) */
	CHECK_SEND(key(&k, KEY_PAGEUP, C), "\033[5;5~");
	CHECK_SEND(key(&k, KEY_PAGEUP, S | A), "\033[5;4~");
	CHECK_SEND(key(&k, KEY_INSERT, S | C), "\033[2;6~");
	/* a program that takes the mouse keeps Shift+Home and End, not PgUp */
	mode("\033[?1000h");
	CHECK_SEND(key(&k, KEY_HOME, S), "\033[1;2H");
	CHECK_SEND(key(&k, KEY_END, S), "\033[1;2F");
	CHECK(key(&k, KEY_PAGEUP, S).act == DO_VIEW_PAGE_UP);
	mode("\033[?1000l");
	/* the alternate screen has no scrollback: all four go to the program */
	mode("\033[?1049h");
	CHECK_SEND(key(&k, KEY_PAGEUP, S), "\033[5;2~");
	CHECK_SEND(key(&k, KEY_PAGEDOWN, S), "\033[6;2~");
	CHECK_SEND(key(&k, KEY_HOME, S), "\033[1;2H");
	CHECK_SEND(key(&k, KEY_END, S), "\033[1;2F");
	CHECK(key(&k, KEY_INSERT, S).act == DO_PASTE_PRIMARY);
	mode("\033[?1049l");
	CHECK(key(&k, KEY_PAGEUP, S).act == DO_VIEW_PAGE_UP);
	kb_free(&k);

	k = kb_new("de", NULL);
	CHECK(key(&k, KEY_C, C | S).act == DO_COPY);
	/* z and y swap places on de, the shortcut goes by the letter */
	CHECK(key(&k, KEY_A, C | S).act == DO_SELECT_ALL);
	CHECK_SEND(key(&k, KEY_Y, C), "\x1a");
	kb_free(&k);
}

/* INPUT37: Ctrl+Shift with PgUp, PgDn and Home is the zoom */
static void test_zoom_keys(void)
{
	struct kb k = kb_new("us", NULL);
	CHECK(key(&k, KEY_PAGEUP, C | S).act == DO_ZOOM_IN);
	CHECK(key(&k, KEY_PAGEDOWN, C | S).act == DO_ZOOM_OUT);
	CHECK(key(&k, KEY_HOME, C | S).act == DO_ZOOM_RESET);
	/* End is none of them */
	CHECK_SEND(key(&k, KEY_END, C | S), "\033[1;6F");
	/* with Alt as well, the three are the program's */
	CHECK_SEND(key(&k, KEY_PAGEUP, C | S | A), "\033[5;8~");
	CHECK_SEND(key(&k, KEY_PAGEDOWN, C | S | A), "\033[6;8~");
	CHECK_SEND(key(&k, KEY_HOME, C | S | A), "\033[1;8H");
	/* and with Ctrl alone; Shift alone is the view's (INPUT8) */
	CHECK_SEND(key(&k, KEY_PAGEUP, C), "\033[5;5~");
	CHECK_SEND(key(&k, KEY_PAGEDOWN, C), "\033[6;5~");
	CHECK_SEND(key(&k, KEY_HOME, C), "\033[1;5H");
	CHECK(key(&k, KEY_PAGEDOWN, S).act == DO_VIEW_PAGE_DOWN);
	CHECK(key(&k, KEY_HOME, S).act == DO_VIEW_TOP);
	/* the keypad's keys without NumLock; with it Shift only makes the key
	 * a cursor key again, and that one goes out (INPUT9) */
	CHECK(key(&k, KEY_KP9, C | S).act == DO_ZOOM_IN);
	CHECK(key(&k, KEY_KP3, C | S).act == DO_ZOOM_OUT);
	CHECK(key(&k, KEY_KP7, C | S).act == DO_ZOOM_RESET);
	CHECK_SEND(key(&k, KEY_KP9, C | S | NUM), "\033[5;6~");
	CHECK_SEND(key(&k, KEY_KP3, C | S | NUM), "\033[6;6~");
	CHECK_SEND(key(&k, KEY_KP7, C | S | NUM), "\033[1;6H");
	/* where Shift's keys go to the program, in the alternate screen and
	 * with the mouse the program's, the zoom is still mwt's */
	mode("\033[?1049h\033[?1000h");
	CHECK_SEND(key(&k, KEY_PAGEUP, S), "\033[5;2~");
	CHECK(key(&k, KEY_PAGEUP, C | S).act == DO_ZOOM_IN);
	CHECK(key(&k, KEY_PAGEDOWN, C | S).act == DO_ZOOM_OUT);
	CHECK(key(&k, KEY_HOME, C | S).act == DO_ZOOM_RESET);
	mode("\033[?1049l\033[?1000l");
	kb_free(&k);
	/* no layout moves them: they are no character's key */
	k = kb_new("de", NULL);
	CHECK(key(&k, KEY_PAGEUP, C | S).act == DO_ZOOM_IN);
	CHECK(key(&k, KEY_HOME, C | S).act == DO_ZOOM_RESET);
	kb_free(&k);
}

/* INPUT5, INPUT6, INPUT10, INPUT11 */
static void test_non_latin(void)
{
	struct kb k = kb_new("ru", NULL);
	CHECK_SEND(key(&k, KEY_C, 0), "с");
	/* Ctrl on a Cyrillic letter: its place on QWERTY */
	CHECK_SEND(key(&k, KEY_C, C), "\x03");
	CHECK_SEND(key(&k, KEY_Z, C), "\x1a");
	CHECK_SEND(key(&k, KEY_P, C), "\x10"); /* the last key of a row too */
	CHECK_SEND(key(&k, KEY_C, C | A), "\033\x03");
	CHECK(key(&k, KEY_C, C | S).act == DO_COPY);
	CHECK(key(&k, KEY_V, C | S).act == DO_PASTE);
	CHECK(key(&k, KEY_A, C | S).act == DO_SELECT_ALL);
	/* Alt alone keeps the letter */
	CHECK_SEND(key(&k, KEY_C, A), "\033с");
	/* х, ъ and ё are where [, ] and ` are: with no Latin layout in the keymap
	 * Ctrl makes the controls of those, ESC, GS and NUL, as us,ru below
	 * does through xkbcommon. ж, э, б and ю, where ; ' , . are, make none on
	 * QWERTY either: they stay. */
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "\033");
	CHECK_SEND(key(&k, KEY_RIGHTBRACE, C), "\x1d");
	CHECK(key(&k, KEY_GRAVE, C).n == 1 && key(&k, KEY_GRAVE, C).buf[0] == 0);
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C | A), "\033\033");
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "ж");
	CHECK_SEND(key(&k, KEY_APOSTROPHE, C), "э");
	CHECK_SEND(key(&k, KEY_COMMA, C), "б");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, 0), "х");
	/* with Shift, the shifted character's control: ~ is RS, as us,ru gives */
	CHECK_SEND(key(&k, KEY_GRAVE, C | S), "\x1e");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C | S), "\033");
	kb_free(&k);

	/* A layout with ASCII on the key, Latin or not, is xkbcommon's to take:
	 * gr's ` and ~ beside ru, il's ] (mirrored) on the key of х. */
	k = kb_new("ru,gr", NULL);
	CHECK_SEND(key(&k, KEY_GRAVE, C | S), "\x1e");
	kb_free(&k);
	k = kb_new("ru,il", NULL);
	{
		struct kb u = kb_new("il", NULL);
		struct key_out want = key(&u, KEY_LEFTBRACE, C);
		CHECK(want.n == 1 && key(&k, KEY_LEFTBRACE, C).n == 1 &&
		      key(&k, KEY_LEFTBRACE, C).buf[0] == want.buf[0]);
		kb_free(&u);
	}
	kb_free(&k);

	/* AltGr's levels keep their character: only the keys' first two levels
	 * stand for QWERTY's */
	k = kb_new("in", "deva");
	{
		xkb_keysym_t third = sym_at(&k, KEY_LEFTBRACE, 2);
		CHECK(third != XKB_KEY_NoSymbol && xkb_keysym_to_utf32(third) >= 0x80);
		CHECK(input_ctrl_latin(k.km, KEY_LEFTBRACE + 8, third, false) == third);
		CHECK(input_ctrl_latin(k.km, KEY_LEFTBRACE + 8, sym_at(&k, KEY_LEFTBRACE, 0), false) ==
		      XKB_KEY_bracketleft);
	}
	kb_free(&k);

	/* By Shift alone: Caps Lock moves no key to QWERTY's other character,
	 * as it moves none of them on us */
	k = kb_new("ru", NULL);
	CHECK_SEND(key(&k, KEY_GRAVE, C), "\0");
	CHECK_SEND(key(&k, KEY_GRAVE, C | CAPS), "\0");
	CHECK_SEND(key(&k, KEY_GRAVE, C | S), "\x1e");
	CHECK_SEND(key(&k, KEY_GRAVE, C | S | CAPS), "\x1e");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C | CAPS), "\033");
	kb_free(&k);
	k = kb_new("bg", "bas_phonetic");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C), "\x1c");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C | CAPS), "\x1c");
	kb_free(&k);
	static const char *const slash[] = { "am", "bg", "mn" };
	for (size_t i = 0; i < sizeof slash / sizeof *slash; i++) {
		k = kb_new(slash[i], NULL);
		CHECK_SEND(key(&k, KEY_SLASH, C), "\x1f");
		CHECK_SEND(key(&k, KEY_SLASH, C | CAPS), "\x1f");
		kb_free(&k);
	}
	/* a key of one level, whose character Caps Lock makes one no level has */
	{
		const char *text = "xkb_keymap {\n"
			"  xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
			"  xkb_types { include \"complete\" };\n"
			"  xkb_compat { include \"complete\" };\n"
			"  xkb_symbols { include \"pc+ru\"\n"
			"    replace key <AD11> { type = \"ONE_LEVEL\", [ Cyrillic_ha ] };\n  };\n"
			"};\n";
		struct kb one = { xkb_keymap_new_from_string(ctx, text, XKB_KEYMAP_FORMAT_TEXT_V1,
							     XKB_KEYMAP_COMPILE_NO_FLAGS), NULL };
		CHECK(one.km);
		if (one.km) {
			one.st = xkb_state_new(one.km);
			hold(&one, C | CAPS, 0);
			CHECK(xkb_state_key_get_one_sym(one.st, KEY_LEFTBRACE + 8) ==
			      XKB_KEY_Cyrillic_HA);
			CHECK_SEND(key(&one, KEY_LEFTBRACE, C | CAPS), "\033");
			kb_free(&one);
		}
	}

	/* lv(ergonomic) is Latin though its key of A has š: Ctrl keeps š, ž and ķ,
	 * as de keeps ü */
	k = kb_new("lv", "ergonomic");
	CHECK(sym_at(&k, KEY_A, 0) == XKB_KEY_scaron);
	CHECK_SEND(key(&k, KEY_A, C), "š");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "ž");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C), "ķ");
	kb_free(&k);

	/* found by us's a beside ru (INPUT5, INPUT7) */
	k = kb_new("ru,us", ",");
	CHECK(key(&k, KEY_A, C | S).act == DO_SELECT_ALL);
	kb_free(&k);

	/* 12 Latin letters of the 26, a and z among them, do not make a layout
	 * Latin, 13 do: Ctrl+х is ESC, and then х (INPUT5) */
	for (int n = 12; n <= 13; n++) {
		char text[1024];
		snprintf(text, sizeof text, "xkb_keymap {\n"
			"  xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
			"  xkb_types { include \"complete\" };\n"
			"  xkb_compat { include \"complete\" };\n"
			"  xkb_symbols { include \"pc+ru\"\n"
			"    key <AC01> { [ a, A ] }; key <AB01> { [ z, Z ] };\n"
			"    key <AD01> { [ q, Q ] }; key <AD02> { [ w, W ] };\n"
			"    key <AD03> { [ e, E ] }; key <AD04> { [ r, R ] };\n"
			"    key <AD05> { [ t, T ] }; key <AD06> { [ y, Y ] };\n"
			"    key <AD07> { [ u, U ] }; key <AD08> { [ i, I ] };\n"
			"    key <AD09> { [ o, O ] }; key <AD10> { [ p, P ] };\n%s  };\n"
			"};\n", n == 13 ? "    key <AC02> { [ s, S ] };\n" : "");
		struct kb some = { xkb_keymap_new_from_string(ctx, text, XKB_KEYMAP_FORMAT_TEXT_V1,
							      XKB_KEYMAP_COMPILE_NO_FLAGS), NULL };
		CHECK(some.km);
		if (!some.km)
			continue;
		some.st = xkb_state_new(some.km);
		if (n == 12)
			CHECK_SEND(key(&some, KEY_LEFTBRACE, C), "\033");
		else
			CHECK_SEND(key(&some, KEY_LEFTBRACE, C), "х");
		kb_free(&some);
	}

	/* one Latin letter does not make Cyrillic Latin: Ctrl+х is ESC still */
	{
		const char *text = "xkb_keymap {\n"
			"  xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
			"  xkb_types { include \"complete\" };\n"
			"  xkb_compat { include \"complete\" };\n"
			"  xkb_symbols { include \"pc+ru\"\n    key <AC01> { [ a, A ] };\n  };\n"
			"};\n";
		struct kb one = { xkb_keymap_new_from_string(ctx, text, XKB_KEYMAP_FORMAT_TEXT_V1,
							     XKB_KEYMAP_COMPILE_NO_FLAGS), NULL };
		CHECK(one.km);
		if (one.km) {
			one.st = xkb_state_new(one.km);
			CHECK_SEND(key(&one, KEY_LEFTBRACE, C), "\033");
			kb_free(&one);
		}
	}

	/* gr's « on the ISO key is no QWERTY key: it stays */
	k = kb_new("gr", NULL);
	CHECK(xkb_keysym_to_utf32(sym_at(&k, KEY_102ND, 0)) >= 0x80);
	CHECK(input_ctrl_latin(k.km, KEY_102ND + 8, sym_at(&k, KEY_102ND, 0), false) ==
	      sym_at(&k, KEY_102ND, 0));
	kb_free(&k);

	/* JIS with kana: the keys of @ [ ] \ ^ are where jp106 has them; the \
	 * of the key RO raises SIGQUIT */
	k = kb_model("jp106", "jp", "kana");
	CHECK(xkb_keysym_to_utf32(sym_at(&k, KEY_RO, 0)) >= 0x80);
	CHECK_SEND(key(&k, KEY_RO, C), "\x1c");
	CHECK(key(&k, KEY_LEFTBRACE, C).n == 1 && key(&k, KEY_LEFTBRACE, C).buf[0] == 0);
	CHECK_SEND(key(&k, KEY_RIGHTBRACE, C), "\033");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C), "\x1d");
	kb_free(&k);

	/* ua has ґ where \ is: Ctrl+\ raises SIGQUIT, FS */
	k = kb_new("ua", NULL);
	CHECK_SEND(key(&k, KEY_BACKSLASH, 0), "ґ");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C), "\x1c");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "\033");
	CHECK_SEND(key(&k, KEY_RIGHTBRACE, C), "\x1d");
	CHECK_SEND(key(&k, KEY_C, C), "\x03");
	kb_free(&k);
	/* th has a letter where / is: Ctrl+/ is US, as xkbcommon makes it on us */
	k = kb_new("th", NULL);
	CHECK(xkb_keysym_to_utf32(xkb_state_key_get_one_sym(k.st, KEY_SLASH + 8)) >= 0x80);
	CHECK_SEND(key(&k, KEY_SLASH, C), "\x1f");
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\x7f"); /* Ctrl+? is DEL, as th,us */
	kb_free(&k);

	k = kb_new("gr", NULL);
	CHECK_SEND(key(&k, KEY_C, C), "\x03");
	CHECK_SEND(key(&k, KEY_W, C), "\x17"); /* final sigma */
	CHECK_SEND(key(&k, KEY_Q, C), ";"); /* gr has ';' there: ASCII stays */
	CHECK(key(&k, KEY_C, C | S).act == DO_COPY);
	kb_free(&k);

	/* two layouts, the Cyrillic one active: [ of the Latin one, which xkbcommon
	 * gives for Ctrl itself */
	k = kb_new("us,ru", NULL);
	{
		struct key_out o2;
		hold(&k, C, 1);
		input_key(k.st, NULL, vt, KEY_LEFTBRACE + 8, &o2);
		CHECK_SEND(o2, "\033");
	}
	kb_free(&k);

	/* two layouts, the Cyrillic one active: the letter of the Latin one */
	k = kb_new("us,ru", NULL);
	struct key_out o;
	hold(&k, 0, 1);
	input_key(k.st, NULL, vt, KEY_C + 8, &o);
	CHECK_SEND(o, "с");
	hold(&k, C, 1);
	input_key(k.st, NULL, vt, KEY_C + 8, &o);
	CHECK_SEND(o, "\x03");
	hold(&k, C | S, 1);
	input_key(k.st, NULL, vt, KEY_V + 8, &o);
	CHECK(o.act == DO_PASTE);
	CHECK(input_ctrl_latin(k.km, KEY_C + 8, XKB_KEY_Cyrillic_es, false) == XKB_KEY_c);
	kb_free(&k);

	/* on de the swapped z and y follow the layout, not QWERTY */
	k = kb_new("ru,de", NULL);
	CHECK(input_ctrl_latin(k.km, KEY_Y + 8, XKB_KEY_Cyrillic_en, false) == XKB_KEY_z);
	kb_free(&k);

	/* Ctrl+? where ? needs no Shift */
	k = kb_text("    key <AB10> { [ question, slash ] };\n");
	CHECK_SEND(key(&k, KEY_SLASH, C), "\x7f");
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\x1f");
	kb_free(&k);
	/* beside us xkbcommon takes Ctrl on any key as us has it: Ctrl+Shift on the
	 * key of § on fr is Ctrl+? (RULES.md, below INPUT6) */
	k = kb_new("fr,us", NULL);
	CHECK(xkb_state_key_get_one_sym(k.st, KEY_SLASH + 8) == XKB_KEY_exclam);
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\x7f");
	CHECK_SEND(key(&k, KEY_SLASH, C), "!"); /* ASCII: no fallback */
	kb_free(&k);
	/* Ctrl+? where ? comes from the Latin layout of the keymap: DEL too */
	k = kb_new("ara,us", NULL);
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\x7f");
	kb_free(&k);
	k = kb_new("th,us", NULL);
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\x7f");
	kb_free(&k);

	/* letters without a Latin place stay what they are, also with Ctrl;
	 * German ü is where [ is, and stays ü */
	k = kb_new("de", NULL);
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "ö");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "ü");
	CHECK_SEND(key(&k, KEY_RIGHTBRACE, C), "+");
	CHECK(input_ctrl_latin(k.km, KEY_SEMICOLON + 8, XKB_KEY_odiaeresis, false) ==
	      XKB_KEY_odiaeresis);
	CHECK(input_ctrl_latin(k.km, KEY_A + 8, XKB_KEY_a, false) == XKB_KEY_a);
	CHECK(input_ctrl_latin(k.km, KEY_UP + 8, XKB_KEY_Up, false) == XKB_KEY_Up);
	kb_free(&k);
}

/* INPUT6's table, each key on a layout that has no ASCII there; the two
 * characters are those without and with Shift */
static void test_places(void)
{
	static const struct {
		const char *layout; /* NULL: jp(kana) on jp106 */
		int key;
		const char *stands_for;
	} t[] = {
		{ "ru", KEY_GRAVE, "`~" },
		{ "ru", KEY_LEFTBRACE, "[{" },
		{ "ru", KEY_RIGHTBRACE, "]}" },
		{ "ua", KEY_BACKSLASH, "\\|" },
		{ "th", KEY_SLASH, "/?" },
		{ NULL, KEY_EQUAL, "^~" },
		{ NULL, KEY_LEFTBRACE, "@`" },
		{ NULL, KEY_RIGHTBRACE, "[{" },
		{ NULL, KEY_BACKSLASH, "]}" },
		{ NULL, KEY_SLASH, "/?" },
		{ NULL, KEY_YEN, "\\|" },
		{ NULL, KEY_RO, "\\_" },
	};
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
		struct kb k = t[i].layout ? kb_new(t[i].layout, NULL) :
			      kb_model("jp106", "jp", "kana");
		xkb_keysym_t sym = sym_at(&k, t[i].key, 0);
		CHECK(xkb_keysym_to_utf32(sym) >= 0x80);
		for (int shift = 0; shift < 2; shift++) {
			/* an ASCII character is its own keysym */
			char got = (char)input_ctrl_latin(k.km, (xkb_keycode_t)t[i].key + 8, sym,
							  shift);
			check_bytes(__FILE__, __LINE__, t[i].stands_for, &got, 1,
				    &t[i].stands_for[shift], 1);
		}
		kb_free(&k);
	}
}

/* INPUT10's table on us: the control without and with Shift, -1 for a key that
 * Ctrl leaves as it is */
static void test_controls(void)
{
	static const struct { int key, plain, shift; } t[] = {
		{ KEY_SPACE, 0, 0 }, { KEY_2, 0, 0 }, { KEY_GRAVE, 0, 0x1e },
		{ KEY_3, 0x1b, -1 }, { KEY_LEFTBRACE, 0x1b, 0x1b },
		{ KEY_4, 0x1c, -1 }, { KEY_BACKSLASH, 0x1c, 0x1c },
		{ KEY_5, 0x1d, -1 }, { KEY_RIGHTBRACE, 0x1d, 0x1d },
		{ KEY_6, 0x1e, 0x1e },
		{ KEY_7, 0x1f, -1 }, { KEY_SLASH, 0x1f, 0x7f }, { KEY_MINUS, -1, 0x1f },
		{ KEY_8, 0x7f, -1 },
		{ KEY_1, -1, -1 }, { KEY_9, -1, -1 }, { KEY_0, -1, -1 },
	};
	struct kb k = kb_new("us", NULL);
	for (size_t i = 0; i < sizeof t / sizeof *t; i++)
		for (int shift = 0; shift < 2; shift++) {
			unsigned mods = shift ? C | S : C;
			int want = shift ? t[i].shift : t[i].plain;
			char c = (char)want;
			if (want < 0)
				c = (char)sym_at(&k, t[i].key, shift);
			struct key_out o = key(&k, t[i].key, mods);
			check_bytes(__FILE__, __LINE__, esc(&c, 1), o.buf, o.n, &c, 1);
		}
	kb_free(&k);
}

/* INPUT14: a text of 64 bytes or more is not sent at all, composed or the key's
 * own; one of 63 is sent whole. INPUT15: nothing of it left for the next */
static void test_text_long(void)
{
	char seq[512], want[128];
	/* q q: 61 letters and a euro sign, 64 bytes; w w: 60 letters and it, 63 */
	memset(want, 'x', 61);
	strcpy(want + 61, "\xe2\x82\xac");
	snprintf(seq, sizeof seq, "<q> <q> : \"%s\"\n<w> <w> : \"%s\"\n", want, want + 1);
	struct xkb_compose_table *tab = xkb_compose_table_new_from_buffer(ctx, seq, strlen(seq),
		"C", XKB_COMPOSE_FORMAT_TEXT_V1, XKB_COMPOSE_COMPILE_NO_FLAGS);
	CHECK(tab);
	if (tab) {
		struct xkb_compose_state *cs = xkb_compose_state_new(tab, XKB_COMPOSE_STATE_NO_FLAGS);
		struct kb k = kb_new("us", NULL);
		struct key_out o;
		hold(&k, 0, 0);
		input_key(k.st, cs, vt, KEY_Q + 8, &o);
		CHECK(o.act == DO_NONE);
		input_key(k.st, cs, vt, KEY_Q + 8, &o);
		CHECK(o.act == DO_TOO_LONG && o.n == 0);
		input_key(k.st, cs, vt, KEY_W + 8, &o);
		input_key(k.st, cs, vt, KEY_W + 8, &o);
		CHECK(o.act == DO_SEND && o.n == 63 && !memcmp(o.buf, want + 1, 63));
		/* nothing of it is left for the next key */
		input_key(k.st, cs, vt, KEY_A + 8, &o);
		CHECK_SEND(o, "a");
		kb_free(&k);
		xkb_compose_state_unref(cs);
		xkb_compose_table_unref(tab);
	}
	/* a key with 16 keysyms of 4 bytes on its level, no compose: 64 bytes;
	 * with 15, 60 */
	char keys[1024] = "    key <AC01> { [ { ";
	for (int i = 0; i < 16; i++)
		strcat(keys, i ? ", U1F600" : "U1F600");
	strcat(keys, " } ] };\n    key <AC02> { [ { ");
	for (int i = 0; i < 15; i++)
		strcat(keys, i ? ", U1F600" : "U1F600");
	strcat(keys, " } ] };\n");
	struct kb k = kb_text(keys);
	struct key_out o = key(&k, KEY_A, 0);
	CHECK(o.act == DO_TOO_LONG && o.n == 0);
	o = key(&k, KEY_S, 0);
	CHECK(o.act == DO_SEND && o.n == 60);
	kb_free(&k);
}

/* INPUT12, INPUT13, INPUT15 */
static void test_compose(void)
{
	struct xkb_compose_table *tab = xkb_compose_table_new_from_locale(ctx,
		"en_US.UTF-8", XKB_COMPOSE_COMPILE_NO_FLAGS);
	if (!tab) {
		failures++;
		fprintf(stderr, "FAIL: no compose table for en_US.UTF-8 (libx11-data?)\n");
		return;
	}
	struct xkb_compose_state *cs = xkb_compose_state_new(tab, XKB_COMPOSE_STATE_NO_FLAGS);
	struct kb k = kb_new("de", NULL);
	struct key_out o;
#define PRESS(evdev, mods) (hold(&k, mods, 0), input_key(k.st, cs, vt, (evdev) + 8, &o), o)
	/* the dead circumflex left of 1, then a letter */
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_A, 0), "â");
	/* a modifier after it sends nothing, as Shift for a capital */
	CHECK(PRESS(KEY_LEFTSHIFT, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_A, 0), "a");
	{ /* INPUT15: nothing of the press before, its count neither */
		struct key_out o2 = PRESS(KEY_EQUAL, 0); /* dead acute */
		CHECK(o2.act == DO_NONE && o2.n == 0);
	}
	CHECK_SEND(PRESS(KEY_E, S), "É");
	/* a key that does not go through compose ends what the dead key began:
	 * Ctrl+C must interrupt, and the next letter be plain */
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_C, C), "\x03");
	CHECK_SEND(PRESS(KEY_A, 0), "a");
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_UP, 0), "\033[A");
	CHECK_SEND(PRESS(KEY_A, 0), "a");
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_A, A), "\033a");
	CHECK_SEND(PRESS(KEY_A, 0), "a");
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK(PRESS(KEY_C, C | S).act == DO_COPY);
	CHECK_SEND(PRESS(KEY_A, 0), "a");
	/* a modifier on its own keeps the dead key waiting, as Shift for É above */
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK(PRESS(KEY_LEFTSHIFT, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_O, 0), "ô");
	/* twice the dead key: the character itself */
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_GRAVE, 0), "^");
	/* no sequence: both keys are swallowed, the next is plain */
	CHECK(PRESS(KEY_GRAVE, 0).act == DO_NONE);
	CHECK(PRESS(KEY_Q, 0).act == DO_NONE);
	CHECK_SEND(PRESS(KEY_Q, 0), "q");
#undef PRESS
	kb_free(&k);
	xkb_compose_state_unref(cs);
	xkb_compose_table_unref(tab);
}

/* INPUT1; latched in test_leave */
static void test_mods(void)
{
	struct kb k = kb_new("us", NULL);
	CHECK(input_mods(NULL) == 0);
	hold(&k, 0, 0);
	CHECK(input_mods(k.st) == 0);
	hold(&k, S | C, 0);
	CHECK(input_mods(k.st) == (S | C));
	hold(&k, A | NUM, 0);
	CHECK(input_mods(k.st) == A);
	/* locked counts as held */
	xkb_state_update_mask(k.st, 0, 0,
			      1u << xkb_keymap_mod_get_index(k.km, XKB_MOD_NAME_SHIFT) |
			      1u << xkb_keymap_mod_get_index(k.km, XKB_MOD_NAME_CTRL), 0, 0, 0);
	CHECK(input_mods(k.st) == (S | C));
	kb_free(&k);
}

/* whether the report is exactly want, a literal that may hold a 0 byte */
static bool rep_is(unsigned m, int code, unsigned mods, bool press, int col, int row,
		   const char *want, size_t wn)
{
	char buf[64];
	size_t n = input_mouse(m, code, mods, press, col, row, buf, sizeof buf);
	return n == wn && !memcmp(buf, want, n);
}
#define REPORT(m, code, mods, press, col, row, want) \
	CHECK(rep_is(m, code, mods, press, col, row, want, sizeof want - 1))

/* INPUT16 to INPUT19 */
static void test_mouse(void)
{
	enum { BTN = MODE_MOUSE_BTN, DRAG = MODE_MOUSE_DRAG, ANY = MODE_MOUSE_ANY,
	       SGR = MODE_MOUSE_SGR };
	CHECK(!input_mouse_mode(0, 0));
	CHECK(!input_mouse_mode(SGR, 0));
	CHECK(input_mouse_mode(BTN, 0));
	CHECK(input_mouse_mode(DRAG, A | C));
	CHECK(input_mouse_mode(ANY | SGR, 0));
	CHECK(!input_mouse_mode(BTN, S));
	CHECK(!input_mouse_mode(ANY, S | C));

	/* X10 encoding: 32 + code, 32 + column, 32 + row, from 1 */
	REPORT(BTN, 0, 0, true, 0, 0, "\033[M !!");
	REPORT(BTN, 2, 0, true, 9, 4, "\033[M\"*%");
	/* a release is button 3, whichever went up */
	REPORT(BTN, 2, 0, false, 0, 0, "\033[M#!!");
	REPORT(BTN, 32, 0, false, 0, 0, "\033[M#!!"); /* only button 3 and the modifiers */
	/* Shift 4, Alt 8, Ctrl 16 */
	REPORT(BTN, 0, S, true, 0, 0, "\033[M$!!");
	REPORT(BTN, 1, A | C, true, 0, 0, "\033[M9!!");
	REPORT(BTN, 64, 0, true, 0, 0, "\033[M`!!");
	REPORT(BTN, 65, C, true, 0, 0, "\033[Mq!!");
	/* up to cell 223, the last byte 255; past it 0, as xterm, press and
	 * release alike */
	REPORT(BTN, 0, 0, true, 222, 222, "\033[M \xff\xff");
	REPORT(BTN, 0, 0, true, 223, 0, "\033[M \0!");
	REPORT(BTN, 0, 0, true, 0, 223, "\033[M !\0");
	REPORT(BTN, 0, 0, false, 300, 5, "\033[M#\0&");
	REPORT(BTN, 2, C, false, 5, 1000, "\033[M3&\0");
	REPORT(BTN, 32, 0, true, 250, 250, "\033[M@\0\0");

	/* SGR: decimal, the release keeps the button and ends in m */
	REPORT(BTN | SGR, 0, 0, true, 0, 0, "\033[<0;1;1M");
	REPORT(BTN | SGR, 2, 0, false, 9, 4, "\033[<2;10;5m");
	REPORT(BTN | SGR, 35, S | A | C, true, 0, 0, "\033[<63;1;1M");
	REPORT(BTN | SGR, 64, 0, true, 499, 299, "\033[<64;500;300M");
	REPORT(BTN | SGR, 0, 0, true, 9999, 9999, "\033[<0;10000;10000M");

	/* no room: nothing rather than a cut report */
	char small[16];
	CHECK(input_mouse(BTN | SGR, 0, 0, true, 0, 0, small, 9) == 0);
	CHECK(input_mouse(BTN | SGR, 0, 0, true, 0, 0, small, 10) == 9);
	CHECK(input_mouse(BTN | SGR, 0, 0, true, 0, 0, small, 0) == 0);
	CHECK(input_mouse(BTN, 0, 0, true, 0, 0, small, 6) == 0);
	CHECK(input_mouse(BTN, 0, 0, true, 0, 0, small, 7) == 6);
}

/* INPUT25 */
static void test_motion(void)
{
	enum { BTN = MODE_MOUSE_BTN, DRAG = MODE_MOUSE_DRAG, ANY = MODE_MOUSE_ANY };
	/* only to another cell */
	CHECK(input_motion(ANY, 0, false) == -1);
	/* 1000 reports no moves, 1002 only with a button, 1003 always */
	CHECK(input_motion(BTN, 1, true) == -1);
	CHECK(input_motion(DRAG, 0, true) == -1);
	CHECK(input_motion(DRAG, 1, true) == 32);
	CHECK(input_motion(ANY, 0, true) == 35);
	CHECK(input_motion(ANY | DRAG, 0, true) == 35);
	/* with several held: left before middle before right */
	CHECK(input_motion(DRAG, 2, true) == 33);
	CHECK(input_motion(DRAG, 4, true) == 34);
	CHECK(input_motion(DRAG, 6, true) == 33);
	CHECK(input_motion(DRAG, 5, true) == 32);
	CHECK(input_motion(DRAG, 7, true) == 32);
}

/* INPUT21, INPUT23 */
static void test_buttons(void)
{
	struct buttons bs = { 0 };
	/* the program's from the press to the release, also if Shift came between */
	CHECK(input_button(&bs, 0, true, true));
	CHECK(bs.held == 1 && bs.program == 1);
	CHECK(input_move(&bs, false));
	CHECK(input_button(&bs, 0, false, false));
	CHECK(bs.held == 0 && bs.program == 0);
	/* and the other way: a Shift drag stays a selection when Shift goes first */
	CHECK(!input_button(&bs, 0, true, false));
	CHECK(!input_move(&bs, true));
	CHECK(!input_button(&bs, 0, false, true));
	/* each button its own */
	CHECK(input_button(&bs, 1, true, true));
	CHECK(!input_button(&bs, 0, true, false));
	CHECK(bs.held == 3 && bs.program == 2);
	CHECK(input_move(&bs, false)); /* the program holds one */
	CHECK(input_button(&bs, 1, false, false));
	CHECK(!input_move(&bs, true)); /* only the selection's is held */
	CHECK(!input_button(&bs, 0, false, true));
	/* none held: as the mode is now */
	CHECK(input_move(&bs, true) && !input_move(&bs, false));
	/* a release without its press: not the program's */
	CHECK(!input_button(&bs, 2, false, true));
	CHECK(bs.held == 0 && bs.program == 0);
	/* a side button without a mouse mode does nothing, and holds nothing */
	CHECK(!input_button(&bs, 3, true, false));
	CHECK(bs.held == 0 && input_move(&bs, true));
	CHECK(!input_button(&bs, 3, false, true));
	CHECK(input_button(&bs, 4, true, true) && bs.held == 1u << 4);
	CHECK(input_button(&bs, 4, false, false) && bs.held == 0);
	/* a press again: decided anew */
	CHECK(input_button(&bs, 2, true, true));
	CHECK(!input_button(&bs, 2, true, false) && bs.program == 0);
	CHECK(!input_button(&bs, 2, false, true));
}

/* INPUT20, INPUT25 for the side buttons */
static void test_button_bits(void)
{
	static const struct { uint32_t evdev; int bit, code; } map[] = {
		{ BTN_LEFT, 0, 0 }, { BTN_MIDDLE, 1, 1 }, { BTN_RIGHT, 2, 2 },
		{ BTN_SIDE, 3, 128 }, { BTN_EXTRA, 4, 129 }, { BTN_FORWARD, 5, 130 },
		{ BTN_BACK, 6, 131 },
	};
	for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
		int code = -9;
		CHECK(input_button_bit(map[i].evdev, &code) == map[i].bit && code == map[i].code);
	}
	int code = -9;
	CHECK(input_button_bit(BTN_TASK, &code) == -1 && code == -9);
	CHECK(input_button_bit(BTN_TOUCH, &code) == -1);
	CHECK(input_button_bit(0, &code) == -1);
	/* as xterm reports them, with modifiers and the wheel sideways */
	enum { BTN = MODE_MOUSE_BTN, SGR = MODE_MOUSE_SGR };
	REPORT(BTN | SGR, 128, 0, true, 0, 0, "\033[<128;1;1M");
	REPORT(BTN | SGR, 131, C, false, 4, 2, "\033[<147;5;3m");
	REPORT(BTN, 129, 0, true, 0, 0, "\033[M\xa1!!");
	/* the X10 release is button 3 with the modifiers, the side buttons too */
	REPORT(BTN, 129, 0, false, 0, 0, "\033[M#!!");
	REPORT(BTN, 131, S | C, false, 0, 0, "\033[M7!!");
	REPORT(BTN | SGR, 66, 0, true, 0, 0, "\033[<66;1;1M");
	REPORT(BTN | SGR, 67, S, true, 0, 0, "\033[<71;1;1M");
	/* a move with a side button held is a drag of it: 160 for button 8 */
	CHECK(input_motion(MODE_MOUSE_DRAG, 1u << 3, true) == 160);
	CHECK(input_motion(MODE_MOUSE_DRAG, 1u << 6, true) == 163);
	CHECK(input_motion(MODE_MOUSE_DRAG, 1u << 6 | 1u << 4, true) == 161);
	CHECK(input_motion(MODE_MOUSE_DRAG, 1u << 5 | 4, true) == 34);
}

/* INPUT24 */
static void test_moved(void)
{
	enum { ANY = MODE_MOUSE_ANY, SGR = MODE_MOUSE_SGR };
	CHECK(!input_moved(ANY, 5, 5, 5, 5));
	CHECK(input_moved(ANY, 6, 5, 5, 5) && input_moved(ANY, 5, 4, 5, 5));
	/* X10 has one byte for every cell from 223 on: no new report among them */
	CHECK(input_moved(ANY, 223, 5, 222, 5));
	CHECK(!input_moved(ANY, 224, 5, 223, 5));
	CHECK(!input_moved(ANY, 400, 300, 230, 250));
	CHECK(input_moved(ANY, 400, 5, 400, 6));
	CHECK(input_moved(ANY, 222, 5, 400, 5));
	/* SGR has them all */
	CHECK(input_moved(ANY | SGR, 224, 5, 223, 5));
}

static void test_button_report(void)
{
	enum { BTN = MODE_MOUSE_BTN, SGR = MODE_MOUSE_SGR };
	char buf[64];
	/* a drag out past column 223: press and release, the release with 0 */
	CHECK(input_button_report(BTN, 0, 0, true, 200, 2, buf, sizeof buf) == 6 &&
	      !memcmp(buf, "\033[M \xe9#", 6));
	CHECK(input_button_report(BTN, 0, 0, false, 400, 2, buf, sizeof buf) == 6 &&
	      !memcmp(buf, "\033[M#\0#", 6));
	/* the program turned the mouse off before the button came up: no release
	 * typed into the shell */
	CHECK(input_button_report(0, 0, 0, false, 5, 2, buf, sizeof buf) == 0);
	CHECK(input_button_report(SGR, 0, 0, false, 5, 2, buf, sizeof buf) == 0);
	CHECK(input_button_report(MODE_MOUSE_ANY, 0, 0, false, 5, 2, buf, sizeof buf) == 6);
	/* INPUT22: nor a press, which pointer.c asks for only with a mode */
	CHECK(input_button_report(0, 0, 0, true, 5, 2, buf, sizeof buf) == 0);
	CHECK(input_button_report(SGR, 0, 0, true, 5, 2, buf, sizeof buf) == 0);
	CHECK(input_button_report(BTN | SGR, 0, 0, true, 5, 2, buf, sizeof buf) == 9 &&
	      !memcmp(buf, "\033[<0;6;3M", 9));
	size_t n = input_button_report(BTN | SGR, 1, 0, false, 300, 2, buf, sizeof buf);
	CHECK(n == 11 && !memcmp(buf, "\033[<1;301;3m", 11));
}

/* INPUT27, INPUT28 */
static void test_wheel(void)
{
	enum { ALT = MODE_ALTSCREEN, BTN = MODE_MOUSE_BTN, ANY = MODE_MOUSE_ANY };
	CHECK(input_wheel(0, 0, false) == WHEEL_SCROLL);
	CHECK(input_wheel(0, S, false) == WHEEL_SCROLL);
	CHECK(input_wheel(BTN, 0, false) == WHEEL_REPORT);
	CHECK(input_wheel(BTN, C, false) == WHEEL_REPORT);
	CHECK(input_wheel(BTN, S, false) == WHEEL_SCROLL);
	CHECK(input_wheel(ALT, 0, false) == WHEEL_KEYS);
	CHECK(input_wheel(ALT, S, false) == WHEEL_KEYS);
	CHECK(input_wheel(ALT | ANY, 0, false) == WHEEL_REPORT);
	/* Shift took the mouse back, and there is no history to scroll */
	CHECK(input_wheel(ALT | BTN, S, false) == WHEEL_NONE);
	CHECK(input_wheel(ALT | ANY, S | C, false) == WHEEL_NONE);
	/* sideways only to a program that has the mouse */
	CHECK(input_wheel(BTN, 0, true) == WHEEL_REPORT);
	CHECK(input_wheel(BTN, S, true) == WHEEL_NONE);
	CHECK(input_wheel(0, 0, true) == WHEEL_NONE);
	CHECK(input_wheel(ALT, 0, true) == WHEEL_NONE);
	CHECK(input_wheel_code(false, false) == 64 && input_wheel_code(false, true) == 65);
	CHECK(input_wheel_code(true, false) == 66 && input_wheel_code(true, true) == 67);
}

/* INPUT2, and INPUT1 for a latched Shift */
static void test_leave(void)
{
	struct kb k = kb_new("de,ru", NULL);
	/* Shift and Ctrl held, Caps Lock on, the second layout locked */
	hold(&k, S | C | CAPS, 0);
	xkb_state_update_mask(k.st, xkb_state_serialize_mods(k.st, XKB_STATE_MODS_DEPRESSED),
			      0, xkb_state_serialize_mods(k.st, XKB_STATE_MODS_LOCKED), 0, 0, 1);
	CHECK(input_mods(k.st) == (S | C));
	input_leave(k.st);
	CHECK(input_mods(k.st) == 0);
	CHECK(xkb_state_mod_name_is_active(k.st, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_EFFECTIVE) > 0);
	CHECK(xkb_state_serialize_layout(k.st, XKB_STATE_LAYOUT_LOCKED) == 1);
	/* a latched Shift (sticky keys) goes too */
	xkb_state_update_mask(k.st, 0, xkb_state_serialize_mods(k.st, XKB_STATE_MODS_LOCKED) |
			      1u << xkb_keymap_mod_get_index(k.km, XKB_MOD_NAME_SHIFT),
			      xkb_state_serialize_mods(k.st, XKB_STATE_MODS_LOCKED), 0, 0, 1);
	CHECK(input_mods(k.st) == S);
	input_leave(k.st);
	CHECK(input_mods(k.st) == 0);
	input_leave(NULL);
	kb_free(&k);
}

/* INPUT29 to INPUT32 */
static void test_axis(void)
{
	struct input_axis ax = { 0 };
	int st[2];
	/* sway: the notch first, then its 15 pixels: one notch, one step */
	input_axis_discrete(&ax, 0, 1);
	input_axis_value(&ax, 0, 15);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 1 && st[1] == 0);
	/* pixels before the notch in the same frame, as the spec allows: still one */
	input_axis_value(&ax, 0, 10);
	input_axis_discrete(&ax, 0, 1);
	input_axis_value(&ax, 0, 5);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 1);
	/* and the pixels of a notch do not build up toward the touchpad's steps */
	input_axis_value(&ax, 0, 9);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 0);
	input_axis_value(&ax, 0, 1);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 1);
	/* a touchpad: 4 pixels a frame, a step every 10, up as down */
	int sum = 0;
	for (int i = 0; i < 5; i++) {
		input_axis_value(&ax, 0, -4);
		input_axis_frame(&ax, 10, st);
		sum += st[0];
	}
	CHECK(sum == -2);
	/* the finger lifted: what was not a step goes */
	input_axis_value(&ax, 0, -14);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == -1);
	input_axis_stop(&ax, 0);
	input_axis_frame(&ax, 10, st);
	input_axis_value(&ax, 0, -8);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 0);
	input_axis_stop(&ax, 0);
	input_axis_frame(&ax, 10, st);
	/* the last motion and the stop in one frame: the stop comes after it */
	input_axis_value(&ax, 0, -8);
	input_axis_value(&ax, 0, -6);
	input_axis_stop(&ax, 0);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == -1);
	input_axis_value(&ax, 0, -8);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 0);
	input_axis_stop(&ax, 0);
	input_axis_frame(&ax, 10, st);
	/* two notches back, sideways, in one frame */
	input_axis_discrete(&ax, 1, -1);
	input_axis_discrete(&ax, 1, -1);
	input_axis_value(&ax, 1, -30);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 0 && st[1] == -2);
	/* at most 10 either way, and what was past them does not come later */
	input_axis_discrete(&ax, 0, 500);
	input_axis_value(&ax, 1, 1e9);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 10 && st[1] == 10);
	input_axis_value(&ax, 1, 5);
	input_axis_frame(&ax, 10, st);
	CHECK(st[1] == 0);
	input_axis_stop(&ax, 1);
	input_axis_frame(&ax, 10, st);
	input_axis_value(&ax, 1, -125);
	input_axis_frame(&ax, 10, st);
	CHECK(st[1] == -10);
	input_axis_value(&ax, 1, -5);
	input_axis_frame(&ax, 10, st);
	CHECK(st[1] == 0);
	input_axis_stop(&ax, 1);
	input_axis_frame(&ax, 10, st);
	/* ten steps are not past ten: half a step more waits for the next frame
	 * (INPUT30) */
	input_axis_value(&ax, 1, 105);
	input_axis_frame(&ax, 10, st);
	CHECK(st[1] == 10);
	input_axis_value(&ax, 1, 5);
	input_axis_frame(&ax, 10, st);
	CHECK(st[1] == 1);
	/* after a stop the next touch builds up over frames again */
	input_axis_value(&ax, 0, 6);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 0);
	input_axis_value(&ax, 0, 6);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 1);
	/* an axis past the two is left out, its stop too */
	input_axis_value(&ax, 2, 50);
	input_axis_discrete(&ax, 2, 3);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 0 && st[1] == 0);
	input_axis_value(&ax, 0, 6);
	input_axis_stop(&ax, 2);
	input_axis_frame(&ax, 10, st);
	input_axis_value(&ax, 0, 6);
	input_axis_frame(&ax, 10, st);
	CHECK(st[0] == 1);
}

/* INPUT26 */
static void test_cell(void)
{
	int c, r;
	/* padding 4, cells 10x20, an 80x24 grid */
#define CELL(x, y) input_cell(x, y, 4, 10, 20, 80, 24, &c, &r)
	CELL(0, 0);
	CHECK(c == 0 && r == 0);
	CELL(-5, -5);
	CHECK(c == 0 && r == 0);
	CELL(-50, -50); /* more than a cell out: still the first */
	CHECK(c == 0 && r == 0);
	CELL(13.9, 23.9); /* the pixel 13, 23: still the first cell */
	CHECK(c == 0 && r == 0);
	CELL(14, 24);
	CHECK(c == 1 && r == 1);
	CELL(803.9, 483.9);
	CHECK(c == 79 && r == 23);
	CELL(1e6, 1e6);
	CHECK(c == 79 && r == 23);
#undef CELL
	input_cell(0, 0, 0, 7, 15, 1, 1, &c, &r);
	CHECK(c == 0 && r == 0);
	input_cell(100, 100, 0, 7, 15, 1, 1, &c, &r);
	CHECK(c == 0 && r == 0);
}

/* INPUT33 */
static void test_drag_scroll(void)
{
	/* padding 4, rows of 20, 24 of them: the text from 4 to 484, a window of
	 * 492 */
#define DS(y) input_drag_scroll(y, 4, 20, 24, 492)
	CHECK(DS(-100) == 1);
	CHECK(DS(0) == 1);
	CHECK(DS(3.9) == 1);  /* the padding */
	CHECK(DS(4) == 0);    /* the first row of the text */
	CHECK(DS(250) == 0);
	CHECK(DS(483.9) == 0); /* the last */
	CHECK(DS(484) == -1); /* below it, the padding */
	CHECK(DS(489.5) == -1);
	CHECK(DS(1000) == -1);
#undef DS
	/* padding 0, the text to the window's edges: the outermost rows of
	 * pixels count still, and only they */
#define DS(y) input_drag_scroll(y, 0, 10, 10, 100)
	CHECK(DS(0) == 1);
	CHECK(DS(0.9) == 1);
	CHECK(DS(1) == 0);
	CHECK(DS(98.9) == 0);
	CHECK(DS(99) == -1);
	CHECK(DS(-3) == 1);
	CHECK(DS(150) == -1);
#undef DS
	/* padding 2, a strip of 6 below the cells' bottom padding: below the
	 * text, as the padding is */
#define DS(y) input_drag_scroll(y, 2, 10, 3, 40)
	CHECK(DS(31.9) == 0);
	CHECK(DS(32) == -1);
	CHECK(DS(36) == -1);  /* the strip */
	CHECK(DS(39) == -1);
#undef DS
	/* a window of one row of pixels: above and below at once, above wins */
	CHECK(input_drag_scroll(0, 0, 10, 1, 1) == 1);
	CHECK(input_drag_scroll(0.5, 0, 1, 1, 1) == 1);
}

/* modifyOtherKeys, by levels as CSI > 4 ; Pv m sets them (VT43) */
static void test_mok(void)
{
	struct kb k = kb_new("us", NULL);
	/* level 0: as without */
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), ";");
	CHECK_SEND(key(&k, KEY_ENTER, C), "\r");
	/* INPUT34: level 1, Ctrl where it leaves the character */
	mode("\033[>4;1m");
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "\033[27;5;59~");
	CHECK_SEND(key(&k, KEY_DOT, C), "\033[27;5;46~");
	CHECK_SEND(key(&k, KEY_EQUAL, C), "\033[27;5;61~");
	CHECK_SEND(key(&k, KEY_1, C), "\033[27;5;49~");
	CHECK_SEND(key(&k, KEY_5, C | S), "\033[27;6;37~"); /* C-% */
	CHECK_SEND(key(&k, KEY_SEMICOLON, C | S), "\033[27;6;58~");
	CHECK_SEND(key(&k, KEY_SEMICOLON, C | A), "\033[27;7;59~"); /* Alt in m */
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\033[27;6;63~"); /* Ctrl+? */
	CHECK_SEND(key(&k, KEY_ENTER, C), "\033[27;5;13~");
	CHECK_SEND(key(&k, KEY_ENTER, S), "\033[27;2;13~");
	CHECK_SEND(key(&k, KEY_ENTER, C | A), "\033[27;7;13~");
	CHECK_SEND(key(&k, KEY_TAB, C), "\033[27;5;9~");
	CHECK_SEND(key(&k, KEY_TAB, C | A), "\033[27;7;9~");
	CHECK_SEND(key(&k, KEY_KPPLUS, C), "+");
	/* the controls of INPUT10, Alt alone, the rest as without */
	CHECK_SEND(key(&k, KEY_A, C), "\x01");
	CHECK_SEND(key(&k, KEY_A, C | A), "\033\x01");
	CHECK_SEND(key(&k, KEY_SLASH, C), "\x1f");
	CHECK_SEND(key(&k, KEY_2, C), "\0");
	CHECK_SEND(key(&k, KEY_3, C), "\033");
	CHECK_SEND(key(&k, KEY_SPACE, C), "\0");
	CHECK_SEND(key(&k, KEY_SEMICOLON, A), "\033;");
	CHECK_SEND(key(&k, KEY_A, S), "A");
	CHECK_SEND(key(&k, KEY_SEMICOLON, 0), ";");
	CHECK_SEND(key(&k, KEY_ENTER, A), "\033\r");
	CHECK_SEND(key(&k, KEY_TAB, S), "\033[Z");
	CHECK_SEND(key(&k, KEY_TAB, C | S), "\033[Z");
	CHECK_SEND(key(&k, KEY_BACKSPACE, C), "\b");
	CHECK_SEND(key(&k, KEY_BACKSPACE, S), "\x7f");
	CHECK_SEND(key(&k, KEY_ESC, C), "\033");
	CHECK_SEND(key(&k, KEY_UP, C), "\033[1;5A");
	/* INPUT35: level 2, every modifier, the controls by their character */
	mode("\033[>4;2m");
	CHECK_SEND(key(&k, KEY_A, C), "\033[27;5;97~");
	CHECK_SEND(key(&k, KEY_B, C | S), "\033[27;6;66~");
	CHECK_SEND(key(&k, KEY_A, S), "\033[27;2;65~");
	CHECK_SEND(key(&k, KEY_A, A), "\033[27;3;97~");
	CHECK_SEND(key(&k, KEY_A, C | A), "\033[27;7;97~");
	CHECK_SEND(key(&k, KEY_SPACE, C), "\033[27;5;32~");
	CHECK_SEND(key(&k, KEY_SPACE, S), "\033[27;2;32~");
	CHECK_SEND(key(&k, KEY_2, C), "\033[27;5;50~");
	CHECK_SEND(key(&k, KEY_SLASH, C), "\033[27;5;47~");
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\033[27;6;63~");
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "\033[27;5;59~");
	CHECK_SEND(key(&k, KEY_ENTER, S), "\033[27;2;13~");
	CHECK_SEND(key(&k, KEY_ENTER, A), "\033[27;3;13~");
	CHECK_SEND(key(&k, KEY_TAB, C), "\033[27;5;9~");
	CHECK_SEND(key(&k, KEY_TAB, C | S), "\033[27;6;9~");
	CHECK_SEND(key(&k, KEY_TAB, A), "\033[27;3;9~");
	CHECK_SEND(key(&k, KEY_TAB, S), "\033[Z");
	CHECK_SEND(key(&k, KEY_BACKSPACE, S), "\033[27;2;127~");
	CHECK_SEND(key(&k, KEY_BACKSPACE, C | S), "\033[27;6;127~");
	CHECK_SEND(key(&k, KEY_BACKSPACE, C | A), "\033[27;7;127~");
	CHECK_SEND(key(&k, KEY_ESC, A), "\033[27;3;27~");
	/* Backspace with Ctrl alone as without, as xterm */
	CHECK_SEND(key(&k, KEY_BACKSPACE, C), "\b");
	/* Shift alone only from @ to ~ and Space, as xterm */
	CHECK_SEND(key(&k, KEY_1, S), "!");
	CHECK_SEND(key(&k, KEY_SEMICOLON, S), ":");
	CHECK_SEND(key(&k, KEY_APOSTROPHE, S), "\"");
	CHECK_SEND(key(&k, KEY_SLASH, S), "?");
	CHECK_SEND(key(&k, KEY_2, S), "\033[27;2;64~"); /* @ */
	CHECK_SEND(key(&k, KEY_GRAVE, S), "\033[27;2;126~"); /* ~ */
	CHECK_SEND(key(&k, KEY_LEFTBRACE, S), "\033[27;2;123~");
	CHECK_SEND(key(&k, KEY_1, S | A), "\033[27;4;33~");
	CHECK_SEND(key(&k, KEY_1, S | C), "\033[27;6;33~");
	/* without a modifier, and the other special keys, as without */
	CHECK_SEND(key(&k, KEY_A, 0), "a");
	CHECK_SEND(key(&k, KEY_ENTER, 0), "\r");
	CHECK_SEND(key(&k, KEY_TAB, 0), "\t");
	CHECK_SEND(key(&k, KEY_BACKSPACE, 0), "\x7f");
	CHECK_SEND(key(&k, KEY_ESC, 0), "\033");
	CHECK_SEND(key(&k, KEY_UP, S), "\033[1;2A");
	CHECK_SEND(key(&k, KEY_F5, C), "\033[15;5~");
	/* INPUT36: the keypad as without, as xterm */
	CHECK_SEND(key(&k, KEY_KPPLUS, C), "+");
	CHECK_SEND(key(&k, KEY_KPPLUS, S), "+");
	CHECK_SEND(key(&k, KEY_KP1, C | NUM), "1");
	CHECK_SEND(key(&k, KEY_KPENTER, C), "\r");
	/* INPUT36: the shortcuts, Shift's keys and the zoom's stay mwt's */
	CHECK(key(&k, KEY_C, C | S).act == DO_COPY);
	CHECK(key(&k, KEY_INSERT, S).act == DO_PASTE_PRIMARY);
	CHECK(key(&k, KEY_PAGEUP, S).act == DO_VIEW_PAGE_UP);
	CHECK(key(&k, KEY_PAGEUP, C | S).act == DO_ZOOM_IN);
	CHECK(key(&k, KEY_PAGEDOWN, C | S).act == DO_ZOOM_OUT);
	CHECK(key(&k, KEY_HOME, C | S).act == DO_ZOOM_RESET);
	kb_free(&k);
	/* by the Latin letter Ctrl stands for (INPUT5, INPUT6), in the key's
	 * case, as us: Ctrl+Shift+B and with Caps Lock 66 */
	k = kb_new("us", NULL);
	CHECK_SEND(key(&k, KEY_B, C | CAPS), "\033[27;5;66~");
	kb_free(&k);
	k = kb_new("ru", NULL);
	CHECK_SEND(key(&k, KEY_A, C), "\033[27;5;97~"); /* ф, a on QWERTY */
	CHECK_SEND(key(&k, KEY_B, C | S), "\033[27;6;66~");
	CHECK_SEND(key(&k, KEY_B, C | CAPS), "\033[27;5;66~");
	mode("\033[>4;1m");
	CHECK_SEND(key(&k, KEY_A, C), "\x01");

	kb_free(&k);
	/* Ctrl+? where QWERTY has it (INPUT6), and where xkb takes it from us
	 * (INPUT11), as on us */
	k = kb_new("th", NULL);
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\033[27;6;63~");
	CHECK_SEND(key(&k, KEY_SLASH, C), "\x1f");
	kb_free(&k);
	k = kb_new("fr,us", NULL);
	CHECK_SEND(key(&k, KEY_SLASH, C | S), "\033[27;6;63~");
	CHECK_SEND(key(&k, KEY_SLASH, C), "\033[27;5;33~"); /* ! */
	kb_free(&k);
	/* where xkbcommon takes Ctrl from us: ж is ; (INPUT34) */
	k = kb_new("ru,us", NULL);
	mode("\033[>4;1m");
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "\033[27;5;59~");
	CHECK_SEND(key(&k, KEY_DOT, C), "\033[27;5;46~");
	CHECK_SEND(key(&k, KEY_A, C), "\x01");
	mode("\033[>4;2m");
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "\033[27;5;59~");
	CHECK_SEND(key(&k, KEY_SEMICOLON, 0), "ж");
	CHECK_SEND(key(&k, KEY_SEMICOLON, S), "Ж"); /* Shift alone, not @ to ~ */
	CHECK_SEND(key(&k, KEY_SEMICOLON, S | A), "\033[27;4;1046~");
	/* х is us's [ for xkbcommon's Ctrl: ESC at level 0, its [ in the form */
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "\033[27;5;91~");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C | S), "\033[27;6;123~");
	mode("\033[>4;1m");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "\033");
	mode("\033[>4m");
	CHECK_SEND(key(&k, KEY_LEFTBRACE, C), "\033");
	kb_free(&k);
	/* the case of a character without one by Shift; İ is I (INPUT35) */
	k = kb_new("ara", NULL);
	mode("\033[>4;2m");
	CHECK_SEND(key(&k, KEY_Q, C | S), "\033[27;6;81~");
	CHECK_SEND(key(&k, KEY_Q, C), "\033[27;5;113~");
	kb_free(&k);
	k = kb_new("tr", NULL);
	CHECK_SEND(key(&k, KEY_APOSTROPHE, C | S), "\033[27;6;73~");
	CHECK_SEND(key(&k, KEY_APOSTROPHE, C), "\033[27;5;105~");
	kb_free(&k);
	/* a dead key: xkbcommon makes NUL of us's ` there, its form has ` */
	k = kb_new("de,us", NULL);
	CHECK_SEND(key(&k, KEY_GRAVE, C), "\033[27;5;96~");
	mode("\033[>4m");
	CHECK_SEND(key(&k, KEY_GRAVE, C), "\0");
	mode("\033[>4;2m");
	kb_free(&k);
	/* Shift alone on de: Ä and / as they are (INPUT35) */
	k = kb_new("de", NULL);
	mode("\033[>4;2m");
	CHECK_SEND(key(&k, KEY_APOSTROPHE, S), "Ä");
	CHECK_SEND(key(&k, KEY_7, S), "/");
	CHECK_SEND(key(&k, KEY_A, S), "\033[27;2;65~");
	kb_free(&k);
	/* AltGr is no modifier (INPUT1): de's @ alone, with Ctrl in the form */
	k = kb_new("de", NULL);
	CHECK_SEND(key_altgr(&k, KEY_Q, 0), "@");
	kb_free(&k);
	/* ch, the README's lines for Emacs: ; and = with Shift, # with AltGr, $ and <
	 * without; + with Shift as on us (INPUT34) */
	k = kb_new("ch", NULL);
	mode("\033[>4;1m");
	CHECK_SEND(key(&k, KEY_COMMA, C | S), "\033[27;6;59~");
	CHECK_SEND(key(&k, KEY_0, C | S), "\033[27;6;61~");
	CHECK_SEND(key_altgr(&k, KEY_3, C), "\033[27;5;35~");
	CHECK_SEND(key(&k, KEY_BACKSLASH, C), "\033[27;5;36~");
	CHECK_SEND(key(&k, KEY_102ND, C), "\033[27;5;60~");
	CHECK_SEND(key(&k, KEY_1, C | S), "\033[27;6;43~");
	/* there [ ] \ and @ come with AltGr, and their controls with it as before */
	for (int level = 0; level < 2; level++) {
		mode(level ? "\033[>4;1m" : "\033[>4m");
		CHECK_SEND(key_altgr(&k, KEY_LEFTBRACE, C), "\033");
		CHECK_SEND(key_altgr(&k, KEY_RIGHTBRACE, C), "\x1d");
		CHECK_SEND(key_altgr(&k, KEY_102ND, C), "\x1c");
		CHECK_SEND(key_altgr(&k, KEY_2, C), "\0");
	}
	kb_free(&k);
	/* Tab with Shift where the keymap has no ISO_Left_Tab: CSI Z (INPUT34) */
	k = kb_text("    key <TAB> { [ Tab, Tab ] };\n");
	mode("\033[>4;1m");
	CHECK_SEND(key(&k, KEY_TAB, S), "\033[Z");
	CHECK_SEND(key(&k, KEY_TAB, C | S), "\033[Z");
	CHECK_SEND(key(&k, KEY_TAB, C), "\033[27;5;9~");
	mode("\033[>4;2m");
	CHECK_SEND(key(&k, KEY_TAB, S), "\033[Z");
	CHECK_SEND(key(&k, KEY_TAB, C | S), "\033[27;6;9~");
	kb_free(&k);
	/* the first and the last of the keypad's keysyms keep their forms (INPUT36) */
	k = kb_text("    key <FK13> { [ KP_Space ] }; key <FK14> { [ KP_Equal ] };\n");
	CHECK_SEND(key(&k, KEY_F13, A), "\033 ");
	CHECK_SEND(key(&k, KEY_F14, A), "\033=");
	kb_free(&k);
	/* a character Ctrl leaves that is not ASCII */
	k = kb_new("de", NULL);
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), "\033[27;5;246~"); /* ö */
	kb_free(&k);
	mode("\033[>4m");
	k = kb_new("us", NULL);
	CHECK_SEND(key(&k, KEY_SEMICOLON, C), ";");
	kb_free(&k);
}

/* the table of RULES.md 2.2: a key with each set of modifiers at levels 1 and 2,
 * F in the form, w as without it */
static void test_mok_table(void)
{
	static const struct {
		const char *name;
		int key;
		unsigned plain, shift; /* the form's c, without and with Shift */
		const char *level[2];
	} t[] = {
		/* m:  2345678: S A SA C CS CA CAS */
		{ "b", KEY_B, 'b', 'B', { "wwwwwww", "FFFFFFF" } },
		{ "2", KEY_2, '2', '@', { "wwwwwww", "FFFFFFF" } },
		{ "Space", KEY_SPACE, ' ', ' ', { "wwwwwww", "FFFFFFF" } },
		{ ";", KEY_SEMICOLON, ';', ':', { "wwwFFFF", "wFFFFFF" } },
		{ "3", KEY_3, '3', '#', { "wwwwFwF", "wFFFFFF" } },
		{ "/", KEY_SLASH, '/', '?', { "wwwwFwF", "wFFFFFF" } },
		{ "Enter", KEY_ENTER, 13, 13, { "FwFFFFF", "FFFFFFF" } },
		{ "Tab", KEY_TAB, 9, 9, { "wwwFwFw", "wFFFFFF" } },
		{ "Backspace", KEY_BACKSPACE, 127, 127, { "wwwwwww", "FFFwFFF" } },
		{ "Escape", KEY_ESC, 27, 27, { "wwwwwww", "FFFFFFF" } },
		{ "Up", KEY_UP, 0, 0, { "wwwwwww", "wwwwwww" } },
		{ "keypad Enter", KEY_KPENTER, 0, 0, { "wwwwwww", "wwwwwww" } },
		{ "keypad =", KEY_KPEQUAL, 0, 0, { "wwwwwww", "wwwwwww" } },
	};
	struct kb k = kb_new("us", NULL);
	for (size_t i = 0; i < sizeof t / sizeof *t; i++)
		for (unsigned mods = 1; mods < 8; mods++) {
			mode("\033[>4m");
			struct key_out without = key(&k, t[i].key, mods);
			CHECK(without.act == DO_SEND);
			for (int l = 0; l < 2; l++) {
				mode(l ? "\033[>4;2m" : "\033[>4;1m");
				struct key_out o = key(&k, t[i].key, mods);
				char what[64], form[32];
				snprintf(what, sizeof what, "%s, m %u, level %d", t[i].name,
					 1 + mods, l + 1);
				int n = snprintf(form, sizeof form, "\033[27;%u;%u~", 1 + mods,
						 mods & S ? t[i].shift : t[i].plain);
				bool in_form = t[i].level[l][mods - 1] == 'F';
				check_bytes(__FILE__, __LINE__, what, o.buf, o.n,
					    in_form ? form : without.buf,
					    in_form ? (size_t)n : without.n);
			}
		}
	mode("\033[>4m");
	kb_free(&k);
}

/* a composed text as it is at level 2, the keys after it in the form (INPUT35) */
static void test_mok_compose(void)
{
	struct xkb_compose_table *table = xkb_compose_table_new_from_locale(ctx, "en_US.UTF-8",
		XKB_COMPOSE_COMPILE_NO_FLAGS);
	if (!table) {
		fprintf(stderr, "test_input: no compose table for en_US.UTF-8\n");
		failures++;
		return;
	}
	struct xkb_compose_state *cs = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
	struct kb k = kb_new("de", NULL);
	struct key_out o;
	mode("\033[>4;2m");
	hold(&k, 0, 0);
	input_key(k.st, cs, vt, KEY_EQUAL + 8, &o); /* dead acute */
	CHECK(o.act == DO_NONE);
	hold(&k, S, 0);
	input_key(k.st, cs, vt, KEY_E + 8, &o);
	CHECK_SEND(o, "É");
	input_key(k.st, cs, vt, KEY_E + 8, &o);
	CHECK_SEND(o, "\033[27;2;69~");
	mode("\033[>4m");
	kb_free(&k);
	xkb_compose_state_unref(cs);
	xkb_compose_table_unref(table);
}

/* Ctrl at level 2 names the key's own letter where that is ASCII, not the one
 * the layout before it has there: de's Y is us's Z key (INPUT35) */
static void test_mok_second_layout(void)
{
	struct kb k = kb_new("us,de", ",");
	struct key_out o;
	mode("\033[>4;2m");
	hold(&k, C, 1);
	input_key(k.st, NULL, vt, KEY_Z + 8, &o);
	CHECK_SEND(o, "\033[27;5;121~");
	input_key(k.st, NULL, vt, KEY_Y + 8, &o);
	CHECK_SEND(o, "\033[27;5;122~");
	mode("\033[>4m");
	kb_free(&k);
	/* a keysym that is a code point is no keypad key, whose forms stay */
	k = kb_text("    key <AC02> { [ U1E9E ] };\n");
	mode("\033[>4;2m");
	CHECK_SEND(key(&k, KEY_S, A), "\033[27;3;7838~");
	mode("\033[>4m");
	kb_free(&k);
}

/* INPUT38: each of the three in its place, an empty one as none, and the
 * environment's name, not the locale the process runs in. */
static void test_compose_locale(void)
{
	const char *vars[] = { "LC_ALL", "LC_CTYPE", "LANG" };
	char *old[3];
	for (int i = 0; i < 3; i++) {
		const char *v = getenv(vars[i]);
		old[i] = v ? strdup(v) : NULL;
		unsetenv(vars[i]);
	}
	CHECK(!strcmp(input_compose_locale(), "C"));
	setenv("LANG", "de_CH.UTF-8", 1);
	CHECK(!strcmp(input_compose_locale(), "de_CH.UTF-8"));
	setenv("LC_CTYPE", "", 1);
	CHECK(!strcmp(input_compose_locale(), "de_CH.UTF-8"));
	setenv("LC_CTYPE", "fr_FR.UTF-8", 1);
	CHECK(!strcmp(input_compose_locale(), "fr_FR.UTF-8"));
	setenv("LC_ALL", "", 1);
	CHECK(!strcmp(input_compose_locale(), "fr_FR.UTF-8"));
	setenv("LC_ALL", "el_GR.UTF-8", 1);
	CHECK(!strcmp(input_compose_locale(), "el_GR.UTF-8"));
	/* where the environment's locale is not installed mwt runs in C.UTF-8 */
	unsetenv("LC_ALL");
	unsetenv("LC_CTYPE");
	setenv("LANG", "xx_YY.ISO-8859-1", 1);
	setlocale(LC_CTYPE, "C.UTF-8");
	CHECK(!strcmp(input_compose_locale(), "xx_YY.ISO-8859-1"));
	setlocale(LC_CTYPE, "C");
	for (int i = 0; i < 3; i++) {
		if (old[i])
			setenv(vars[i], old[i], 1);
		else
			unsetenv(vars[i]);
		free(old[i]);
	}
}

int main(void)
{
	struct vt_callbacks cb = { .write = nop_write, .title = nop_title };
	vt = vt_new(80, 24, 100, &cb);
	ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!vt || !ctx) {
		fprintf(stderr, "test_input: no vt or xkb context\n");
		return 1;
	}
	test_vt_key_map();
	test_axis();
	test_leave();
	test_text();
	test_special_keys();
	test_shortcuts();
	test_zoom_keys();
	test_non_latin();
	test_places();
	test_controls();
	test_compose();
	test_mok();
	test_mok_table();
	test_mok_compose();
	test_mok_second_layout();
	test_compose_locale();
	test_text_long();
	test_mods();
	test_mouse();
	test_motion();
	test_buttons();
	test_button_bits();
	test_button_report();
	test_moved();
	test_wheel();
	test_cell();
	test_drag_scroll();
	vt_free(vt);
	xkb_context_unref(ctx);
	printf("test_input: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
