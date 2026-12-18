/* input.c - keys and mouse reports; see input.h */
#define _GNU_SOURCE
#include <linux/input-event-codes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "input.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define LEN(a) (sizeof(a) / sizeof((a)[0]))

/* As setlocale(LC_CTYPE, "") reads the environment, not the locale mwt sets:
 * the tables are libX11's, there where the glibc locale is not (INPUT38). */
const char *input_compose_locale(void)
{
	const char *vars[] = { "LC_ALL", "LC_CTYPE", "LANG" };
	for (size_t i = 0; i < LEN(vars); i++) {
		const char *v = getenv(vars[i]);
		if (v && *v)
			return v;
	}
	return "C";
}

/* effective: held, latched and locked alike (INPUT1) */
static bool mod_active(struct xkb_state *st, const char *name)
{
	return xkb_state_mod_name_is_active(st, name, XKB_STATE_MODS_EFFECTIVE) > 0;
}

unsigned input_mods(struct xkb_state *st)
{
	if (!st)
		return 0;
	return (mod_active(st, XKB_MOD_NAME_SHIFT) ? VT_MOD_SHIFT : 0) |
	       (mod_active(st, XKB_MOD_NAME_ALT) ? VT_MOD_ALT : 0) |
	       (mod_active(st, XKB_MOD_NAME_CTRL) ? VT_MOD_CTRL : 0);
}

void input_leave(struct xkb_state *st)
{
	if (!st)
		return;
	xkb_state_update_mask(st, 0, 0, xkb_state_serialize_mods(st, XKB_STATE_MODS_LOCKED), 0, 0,
			      xkb_state_serialize_layout(st, XKB_STATE_LAYOUT_LOCKED));
}

/* The keypad ones with NumLock off are the same keys: see CAVEATS.md on the
 * keypad mode. */
enum vt_key input_vt_key(xkb_keysym_t sym)
{
	switch (sym) {
	case XKB_KEY_Up: case XKB_KEY_KP_Up: return VT_KEY_UP;
	case XKB_KEY_Down: case XKB_KEY_KP_Down: return VT_KEY_DOWN;
	case XKB_KEY_Right: case XKB_KEY_KP_Right: return VT_KEY_RIGHT;
	case XKB_KEY_Left: case XKB_KEY_KP_Left: return VT_KEY_LEFT;
	case XKB_KEY_Home: case XKB_KEY_KP_Home: return VT_KEY_HOME;
	case XKB_KEY_End: case XKB_KEY_KP_End: return VT_KEY_END;
	case XKB_KEY_Insert: case XKB_KEY_KP_Insert: return VT_KEY_INSERT;
	case XKB_KEY_Delete: case XKB_KEY_KP_Delete: return VT_KEY_DELETE;
	case XKB_KEY_Prior: case XKB_KEY_KP_Prior: return VT_KEY_PAGE_UP;
	case XKB_KEY_Next: case XKB_KEY_KP_Next: return VT_KEY_PAGE_DOWN;
	case XKB_KEY_BackSpace: return VT_KEY_BACKSPACE;
	case XKB_KEY_Return: case XKB_KEY_KP_Enter: return VT_KEY_ENTER;
	case XKB_KEY_Tab: return VT_KEY_TAB;
	case XKB_KEY_ISO_Left_Tab: return VT_KEY_BACKTAB;
	case XKB_KEY_Escape: return VT_KEY_ESCAPE;
	case XKB_KEY_KP_Begin: return VT_KEY_BEGIN;
	case XKB_KEY_Menu: return VT_KEY_MENU;
	}
	if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12)
		return (enum vt_key)(VT_KEY_F1 + (sym - XKB_KEY_F1));
	return VT_KEY_COUNT;
}

static const struct { int first; const char *row; } letter_rows[] = {
	{ KEY_Q, "qwertyuiop" }, { KEY_A, "asdfghjkl" }, { KEY_Z, "zxcvbnm" },
};

/* Whether a layout of the keymap is Latin: a-z on most of the 26 letter keys
 * (lv(ergonomic) has š on the key of A). Then xkbcommon gives Ctrl on the other
 * keys as that layout has them, and a letter without a Latin place stays.
 * (INPUT5) */
static bool latin_layout(struct xkb_keymap *km)
{
	xkb_layout_index_t layouts = xkb_keymap_num_layouts(km);
	for (xkb_layout_index_t l = 0; l < layouts; l++) {
		int latin = 0;
		for (size_t i = 0; i < LEN(letter_rows); i++)
			for (int k = 0; letter_rows[i].row[k]; k++) {
				const xkb_keysym_t *syms;
				xkb_keycode_t code = (xkb_keycode_t)(letter_rows[i].first + k + 8);
				if (l < xkb_keymap_num_layouts_for_key(km, code) &&
				    xkb_keymap_key_get_syms_by_level(km, code, l, 0, &syms) == 1 &&
				    syms[0] >= XKB_KEY_a && syms[0] <= XKB_KEY_z)
					latin++;
			}
		if (latin >= 13)
			return true;
	}
	return false;
}

/* Whether a layout has kana on the key of A: jp(kana), whose keys of @ [ ] \
 * are not where QWERTY has them. */
static bool kana_layout(struct xkb_keymap *km)
{
	xkb_keycode_t a = KEY_A + 8;
	xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(km, a);
	for (xkb_layout_index_t l = 0; l < layouts; l++) {
		const xkb_keysym_t *syms;
		if (xkb_keymap_key_get_syms_by_level(km, a, l, 0, &syms) == 1 &&
		    syms[0] >= XKB_KEY_kana_fullstop && syms[0] <= XKB_KEY_semivoicedsound)
			return true;
	}
	return false;
}

/* Whether sym is on the key without AltGr: at the first or second level of a
 * layout, or as Caps Lock makes the sym there upper case (INPUT6) */
static bool shift_level(struct xkb_keymap *km, xkb_keycode_t code, xkb_keysym_t sym)
{
	xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(km, code);
	for (xkb_layout_index_t l = 0; l < layouts; l++)
		for (xkb_level_index_t v = 0; v < 2; v++) {
			const xkb_keysym_t *syms;
			if (xkb_keymap_key_get_syms_by_level(km, code, l, v, &syms) == 1 &&
			    (syms[0] == sym || xkb_keysym_to_upper(syms[0]) == sym))
				return true;
		}
	return false;
}

/* Whether a layout has ASCII on the key at level: then xkbcommon gives Ctrl
 * from that one, as from a Latin layout (ru,il: il's ] on the key of х). */
static bool ascii_elsewhere(struct xkb_keymap *km, xkb_keycode_t code, int level)
{
	xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(km, code);
	for (xkb_layout_index_t l = 0; l < layouts; l++) {
		const xkb_keysym_t *syms;
		if (xkb_keymap_key_get_syms_by_level(km, code, l, (xkb_level_index_t)level,
						     &syms) == 1 &&
		    xkb_keysym_to_utf32(syms[0]) >= 0x20 && xkb_keysym_to_utf32(syms[0]) < 0x7f)
			return true;
	}
	return false;
}

/* Without Ctrl+C a Russian or Greek layout would interrupt nothing. Keys without
 * a Latin place keep what they are, like the German umlauts. */
xkb_keysym_t input_ctrl_latin(struct xkb_keymap *km, xkb_keycode_t code, xkb_keysym_t sym,
			      bool shift)
{
	if (xkb_keysym_to_utf32(sym) < 0x80) /* ASCII, or no text at all */
		return sym;
	xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(km, code);
	for (xkb_layout_index_t l = 0; l < layouts; l++) {
		const xkb_keysym_t *syms;
		if (xkb_keymap_key_get_syms_by_level(km, code, l, 0, &syms) == 1 &&
		    syms[0] >= XKB_KEY_a && syms[0] <= XKB_KEY_z)
			return syms[0];
	}
	/* The rest only for a keymap with no Latin layout: on de the key of [ is
	 * ü, and stays ü. (INPUT5, INPUT6) */
	if (latin_layout(km))
		return sym;
	int key = (int)code - 8;
	for (size_t i = 0; i < LEN(letter_rows); i++) {
		int k = key - letter_rows[i].first;
		if (k >= 0 && k < (int)strlen(letter_rows[i].row))
			return (xkb_keysym_t)letter_rows[i].row[k];
	}
	/* The keys whose character on QWERTY, or on JIS for kana, Ctrl makes a
	 * control of, without and with Shift; ; ' , . make none. Not for AltGr's
	 * levels, nor where a layout has ASCII there for xkbcommon to take.
	 * (INPUT6) */
	static const struct { int key; xkb_keysym_t sym[2]; } qwerty[] = {
		{ KEY_GRAVE, { XKB_KEY_grave, XKB_KEY_asciitilde } },
		{ KEY_LEFTBRACE, { XKB_KEY_bracketleft, XKB_KEY_braceleft } },
		{ KEY_BACKSLASH, { XKB_KEY_backslash, XKB_KEY_bar } },
		{ KEY_RIGHTBRACE, { XKB_KEY_bracketright, XKB_KEY_braceright } },
		{ KEY_SLASH, { XKB_KEY_slash, XKB_KEY_question } },
	}, jis[] = {
		{ KEY_EQUAL, { XKB_KEY_asciicircum, XKB_KEY_asciitilde } },
		{ KEY_YEN, { XKB_KEY_backslash, XKB_KEY_bar } },
		{ KEY_LEFTBRACE, { XKB_KEY_at, XKB_KEY_grave } },
		{ KEY_RIGHTBRACE, { XKB_KEY_bracketleft, XKB_KEY_braceleft } },
		{ KEY_BACKSLASH, { XKB_KEY_bracketright, XKB_KEY_braceright } },
		{ KEY_SLASH, { XKB_KEY_slash, XKB_KEY_question } },
		{ KEY_RO, { XKB_KEY_backslash, XKB_KEY_underscore } },
	};
	bool kana = kana_layout(km);
	size_t n = kana ? LEN(jis) : LEN(qwerty);
	for (size_t i = 0; i < n; i++) {
		if (key != (kana ? jis[i].key : qwerty[i].key))
			continue;
		/* by Shift alone: Caps Lock moves no key of QWERTY's to its
		 * other character */
		if (!shift_level(km, code, sym) || ascii_elsewhere(km, code, shift))
			return sym;
		return kana ? jis[i].sym[shift] : qwerty[i].sym[shift];
	}
	return sym;
}

/* The control Ctrl makes of a Latin letter or of @ [ \ ] ^ _ ` { | } ~ / ?, as
 * xkbcommon does on QWERTY, and DEL for ? as mwt has it (key_bytes): what
 * input_ctrl_latin() gives in place of a key's own. (INPUT10, INPUT11) */
static char ctrl_char(xkb_keysym_t latin)
{
	if (latin == XKB_KEY_slash)
		return 0x1f;
	if (latin == XKB_KEY_question)
		return 0x7f;
	return (char)(latin & 0x1f);
}

/* the first keysym of the key's first level, in the layout now active */
static xkb_keysym_t base_sym(struct xkb_state *st, xkb_keycode_t code)
{
	const xkb_keysym_t *syms;
	xkb_layout_index_t layout = xkb_state_key_get_layout(st, code);
	if (xkb_keymap_key_get_syms_by_level(xkb_state_get_keymap(st), code, layout, 0,
					     &syms) > 0)
		return syms[0];
	return XKB_KEY_NoSymbol;
}

static void send(struct key_out *out, bool alt, const char *s, size_t n)
{
	size_t o = 0;
	if (alt)
		out->buf[o++] = '\033';
	memcpy(out->buf + o, s, n);
	out->act = DO_SEND;
	out->n = o + n;
}

static enum key_do shortcut(xkb_keysym_t latin)
{
	switch (latin) {
	case XKB_KEY_a: return DO_SELECT_ALL;
	case XKB_KEY_c: return DO_COPY;
	case XKB_KEY_v: return DO_PASTE;
	}
	return DO_NONE;
}

/* Shift alone: the scrollback and the primary selection. The alternate screen
 * has no scrollback, these go to the program there; Home and End also go to one
 * that takes the mouse (not by input_mouse_mode: Shift always turns that off).
 * (INPUT8) */
static enum key_do shift_key(xkb_keysym_t sym, unsigned vt_mode)
{
	switch (sym) {
	case XKB_KEY_Insert: case XKB_KEY_KP_Insert:
		return DO_PASTE_PRIMARY;
	case XKB_KEY_Prior: case XKB_KEY_KP_Prior:
		return vt_mode & MODE_ALTSCREEN ? DO_NONE : DO_VIEW_PAGE_UP;
	case XKB_KEY_Next: case XKB_KEY_KP_Next:
		return vt_mode & MODE_ALTSCREEN ? DO_NONE : DO_VIEW_PAGE_DOWN;
	}
	if (vt_mode & (MODE_ALTSCREEN | MODE_MOUSE))
		return DO_NONE;
	switch (sym) {
	case XKB_KEY_Home: case XKB_KEY_KP_Home: return DO_VIEW_TOP;
	case XKB_KEY_End: case XKB_KEY_KP_End: return DO_VIEW_BOTTOM;
	}
	return DO_NONE;
}

/* Ctrl+Shift: the font's size, with st's keys. They are no character's, so
 * no layout moves them. (INPUT37) */
static enum key_do zoom_key(xkb_keysym_t sym)
{
	switch (sym) {
	case XKB_KEY_Prior: case XKB_KEY_KP_Prior: return DO_ZOOM_IN;
	case XKB_KEY_Next: case XKB_KEY_KP_Next: return DO_ZOOM_OUT;
	case XKB_KEY_Home: case XKB_KEY_KP_Home: return DO_ZOOM_RESET;
	}
	return DO_NONE;
}

/* With NumLock a keypad key is a digit, and Shift turns it back into its cursor
 * key. That Shift does not paste or scroll, as xterm, whose Shift+Insert and
 * Shift+PgUp are the keys of their own; the key still goes out with Shift. xkb
 * counts Shift as used without NumLock too, where it changes nothing. (INPUT9) */
static bool keypad_shift(struct xkb_state *st, xkb_keycode_t code, xkb_keysym_t sym)
{
	struct xkb_keymap *km = xkb_state_get_keymap(st);
	/* only the keypad: Neo's layer 4 is a NumLock too, on letter keys */
	return sym >= XKB_KEY_KP_Space && sym <= XKB_KEY_KP_Equal &&
	       xkb_state_mod_name_is_active(st, XKB_MOD_NAME_NUM, XKB_STATE_MODS_EFFECTIVE) > 0 &&
	       xkb_state_mod_index_is_consumed(st, code,
					       xkb_keymap_mod_get_index(km, XKB_MOD_NAME_SHIFT)) > 0;
}

static int mok_level(unsigned vt_mode)
{
	return vt_mode & MODE_MOK2 ? 2 : vt_mode & MODE_MOK1 ? 1 : 0;
}

/* modifyOtherKeys' form, CSI 27 ; m ; code ~, m as for the special keys
 * (INPUT34) */
static void send_mok(struct key_out *out, unsigned mods, uint32_t cp)
{
	int n = snprintf(out->buf, sizeof out->buf, "\033[27;%u;%u~", 1 + mods, (unsigned)cp);
	out->act = DO_SEND;
	out->n = (size_t)n;
}

/* The code of Enter, Tab, Backspace and Escape in that form, what each sends
 * alone (Backspace DEL, as mwt has it); 0 for another key. Tab is also
 * Shift+Tab's. Level 1 takes Enter and Tab with Ctrl or Shift, level 2 the four
 * with any, but Shift+Tab with Shift alone: that stays CSI Z. (INPUT34,
 * INPUT35) */
static uint32_t mok_special(enum vt_key key, unsigned mods, int level)
{
	static const uint32_t code[VT_KEY_COUNT] = {
		[VT_KEY_ENTER] = 13, [VT_KEY_TAB] = 9, [VT_KEY_BACKTAB] = 9,
		[VT_KEY_BACKSPACE] = 127, [VT_KEY_ESCAPE] = 27,
	};
	if (!mods || !code[key])
		return 0;
	/* Shift+Tab also where the keymap has no ISO_Left_Tab, as vt_key() */
	if (key == VT_KEY_TAB && (mods & VT_MOD_SHIFT))
		key = VT_KEY_BACKTAB;
	/* Ctrl+Backspace with Ctrl alone as without it, as xterm: vim would
	 * insert ^_ for its form */
	if (level == 2)
		return (key == VT_KEY_BACKTAB && mods == VT_MOD_SHIFT) ||
		       (key == VT_KEY_BACKSPACE && mods == VT_MOD_CTRL) ? 0 : code[key];
	if (level == 1 && (key == VT_KEY_ENTER || key == VT_KEY_TAB) &&
	    (mods & (VT_MOD_CTRL | VT_MOD_SHIFT)))
		return code[key];
	return 0;
}

/* The ASCII keysym xkbcommon makes Ctrl's control of where the key's own is not
 * ASCII: the first layout's with one at the level the state gives it there, as
 * xkbcommon takes it (ru,us: us's [ on the key of х). NoSymbol for none. */
static xkb_keysym_t ctrl_fallback(struct xkb_state *st, xkb_keycode_t code)
{
	struct xkb_keymap *km = xkb_state_get_keymap(st);
	xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(km, code);
	for (xkb_layout_index_t l = 0; l < layouts; l++) {
		const xkb_keysym_t *syms;
		if (xkb_keymap_key_get_syms_by_level(km, code, l,
						     xkb_state_key_get_level(st, code, l),
						     &syms) == 1 && syms[0] <= 0x7f)
			return syms[0];
	}
	return XKB_KEY_NoSymbol;
}

/* Shift alone puts a character into the form at level 2 only from @ to ~ and
 * Space, as xterm: the others say with Shift nothing their character does not
 * (INPUT35) */
static bool mok_shift_alone(unsigned mods, uint32_t cp)
{
	return mods != VT_MOD_SHIFT || cp == ' ' || (cp >= 0x40 && cp <= 0x7e);
}

/* true when compose took the key */
static bool key_bytes(struct xkb_state *st, struct xkb_compose_state *compose,
		      const struct vt *vt, xkb_keycode_t code, struct key_out *out)
{
	xkb_keysym_t sym = xkb_state_key_get_one_sym(st, code);
	unsigned mods = input_mods(st);
	bool ctrl = mods & VT_MOD_CTRL, alt = mods & VT_MOD_ALT, shift = mods & VT_MOD_SHIFT;
	unsigned kmods = mods;

	/* by the key's base letter, but not for a cursor or editing key: Neo's
	 * layer 4 has Down on the a key and Delete on the c key (INPUT7). These,
	 * Shift's keys and the zoom's come before modifyOtherKeys (INPUT36). */
	if (ctrl && shift && input_vt_key(sym) == VT_KEY_COUNT) {
		out->act = shortcut(input_ctrl_latin(xkb_state_get_keymap(st), code,
						     base_sym(st, code), false));
		if (out->act != DO_NONE)
			return false;
	}
	if (shift && !ctrl && !alt && !keypad_shift(st, code, sym)) {
		out->act = shift_key(sym, vt->mode);
		if (out->act != DO_NONE)
			return false;
	}
	/* the zoom, in the alternate screen too; with Alt the key is the
	 * program's (INPUT37) */
	if (ctrl && shift && !alt && !keypad_shift(st, code, sym)) {
		out->act = zoom_key(sym);
		if (out->act != DO_NONE)
			return false;
	}

	enum vt_key key = input_vt_key(sym);
	/* Shift+F1 to F12, as kf13 to kf24 of xterm's terminfo and of mwt.info;
	 * xterm itself sends CSI 25 ~ and on for them (INPUT4) */
	if (sym >= XKB_KEY_F13 && sym <= XKB_KEY_F24) {
		key = (enum vt_key)(VT_KEY_F1 + (sym - XKB_KEY_F13));
		kmods |= VT_MOD_SHIFT;
	}
	/* the keypad keeps its forms, as xterm's (INPUT36) */
	int level = sym >= XKB_KEY_KP_Space && sym <= XKB_KEY_KP_Equal ? 0 : mok_level(vt->mode);
	if (key != VT_KEY_COUNT) {
		/* the other special keys as without (INPUT36) */
		uint32_t mok = mok_special(key, mods, level);
		if (mok) {
			send_mok(out, mods, mok);
			return false;
		}
		out->n = vt_key(vt, key, kmods, out->buf, sizeof out->buf);
		out->act = DO_SEND;
		return false;
	}

	if (ctrl) {
		xkb_keysym_t latin = input_ctrl_latin(xkb_state_get_keymap(st), code, sym, shift);
		if (latin != sym) {
			/* by the character the key stands for, in the key's case:
			 * Ctrl+? as level 1 has it, a control at level 2 (INPUT34,
			 * INPUT35) */
			/* a character without case, as Arabic's, by Shift; not by
			 * xkbcommon's table alone, which has İ only from 1.8.0 on */
			bool upper = xkb_keysym_to_lower(sym) != sym ||
				     (xkb_keysym_to_upper(sym) == sym && shift);
			uint32_t cp = xkb_keysym_to_utf32(upper ? xkb_keysym_to_upper(latin) : latin);
			if (cp && (level == 2 || (level == 1 && latin == XKB_KEY_question))) {
				send_mok(out, mods, cp);
				return false;
			}
			char c = ctrl_char(latin);
			send(out, alt, &c, 1);
			return false;
		}
	}

	char buf[64];
	/* what goes out is shorter than buf (INPUT14), with ESC before it */
	_Static_assert(sizeof buf <= sizeof out->buf, "a key's text and ESC fit in key_out");
	int n = 0;
	bool fed = false, composed = false;
	/* INPUT12: only plain keys, so Ctrl+C is never swallowed */
	if (compose && !ctrl && !alt) {
		fed = true;
		xkb_compose_state_feed(compose, sym);
		switch (xkb_compose_state_get_status(compose)) {
		case XKB_COMPOSE_COMPOSING:
			return true;
		case XKB_COMPOSE_CANCELLED:
			xkb_compose_state_reset(compose);
			return true;
		case XKB_COMPOSE_COMPOSED:
			n = xkb_compose_state_get_utf8(compose, buf, sizeof buf);
			xkb_compose_state_reset(compose);
			composed = true;
			break;
		case XKB_COMPOSE_NOTHING:
			break;
		}
	}
	if (!n)
		n = xkb_state_key_get_utf8(st, code, buf, sizeof buf);
	/* INPUT14: both give what the whole text needs; one that does not fit is
	 * not sent cut, which could end inside a character. NUL for Ctrl+Space
	 * comes from xkbcommon itself, since 0.4.1. */
	if (n >= (int)sizeof buf)
		out->act = DO_TOO_LONG;
	if (n <= 0 || n >= (int)sizeof buf)
		return fed;
	/* Not what compose made. Level 1 where Ctrl leaves the key's character
	 * as it is, Ctrl+? too; level 2 with any modifier. (INPUT34, INPUT35) */
	char own[8];
	int k = xkb_keysym_to_utf8(sym, own, sizeof own); /* with its NUL */
	bool kept = k > 1 && n == k - 1 && !memcmp(buf, own, (size_t)n);
	uint32_t cp = xkb_keysym_to_utf32(sym);
	/* with Ctrl the character xkb takes from a Latin layout beside the
	 * active one stands for the key, as for Ctrl+? (INPUT11) */
	if (ctrl && n == 1 && *buf >= 0x20 && *buf < 0x7f)
		cp = (uint32_t)*buf, kept = true;
	/* and the one it made a control of, for level 2, by the keysym as
	 * xkbcommon decides: a dead key's has no code point (INPUT35) */
	else if (ctrl && n == 1 && sym > 0x7f) {
		xkb_keysym_t fb = ctrl_fallback(st, code);
		if (fb)
			cp = xkb_keysym_to_utf32(fb);
	}
	if (cp && !composed && mods &&
	    ((level == 2 && mok_shift_alone(mods, cp)) || (level == 1 && ctrl && kept))) {
		send_mok(out, mods, cp);
		return fed;
	}
	/* Ctrl+? is DEL, as xterm; by what xkb made of the key, so also where its
	 * Ctrl fallback takes ? from a Latin layout beside the active one (INPUT11) */
	if (ctrl && n == 1 && buf[0] == '?')
		buf[0] = 0x7f;
	send(out, alt, buf, (size_t)n);
	return fed;
}

/* Without the reset that dead key would still change a letter typed much later,
 * and would swallow a Ctrl+C. (INPUT13) */
void input_key(struct xkb_state *st, struct xkb_compose_state *compose,
	       const struct vt *vt, xkb_keycode_t code, struct key_out *out)
{
	out->act = DO_NONE; /* INPUT15: nothing of the press before */
	out->n = 0;
	if (!key_bytes(st, compose, vt, code, out) && compose)
		xkb_compose_state_reset(compose);
}

bool input_mouse_mode(unsigned vt_mode, unsigned mods)
{
	return (vt_mode & MODE_MOUSE) && !(mods & VT_MOD_SHIFT);
}

size_t input_mouse(unsigned vt_mode, int code, unsigned mods, bool press, int col,
		   int row, char *buf, size_t cap)
{
	code |= (mods & VT_MOD_SHIFT ? 4 : 0) | (mods & VT_MOD_ALT ? 8 : 0) |
		(mods & VT_MOD_CTRL ? 16 : 0);
	int x = col + 1, y = row + 1, n;
	if (vt_mode & MODE_MOUSE_SGR) {
		n = snprintf(buf, cap, "\033[<%d;%d;%d%c", code, x, y, press ? 'M' : 'm');
	} else {
		if (!press)
			code = (code & (4 | 8 | 16)) | 3; /* button 3, the modifiers kept */
		/* snprintf counts the NUL of %c, so a 0 byte does not cut it */
		n = snprintf(buf, cap, "\033[M%c%c%c", 32 + code, x > 223 ? 0 : 32 + x,
			     y > 223 ? 0 : 32 + y);
	}
	return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

int input_button_bit(uint32_t evdev, int *code)
{
	static const uint32_t order[] = {
		BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK,
	};
	for (int i = 0; i < (int)LEN(order); i++)
		if (order[i] == evdev) {
			*code = i < 3 ? i : 128 + i - 3;
			return i;
		}
	return -1;
}

bool input_button(struct buttons *bs, int b, bool press, bool mouse)
{
	unsigned bit = 1u << b;
	if (b > 2 && press && !mouse)
		return false;
	bool to_program = press ? mouse : (bs->program & bit) != 0;
	if (press) {
		bs->held |= bit;
		bs->program = mouse ? bs->program | bit : bs->program & ~bit;
	} else {
		bs->held &= ~bit;
		bs->program &= ~bit;
	}
	return to_program;
}

bool input_moved(unsigned vt_mode, int col, int row, int ocol, int orow)
{
	if (!(vt_mode & MODE_MOUSE_SGR)) {
		col = MIN(col, 223);
		row = MIN(row, 223);
		ocol = MIN(ocol, 223);
		orow = MIN(orow, 223);
	}
	return col != ocol || row != orow;
}

size_t input_button_report(unsigned vt_mode, int code, unsigned mods, bool press,
			   int col, int row, char *buf, size_t cap)
{
	/* INPUT22: the program may have turned the mouse off while it was held */
	if (!(vt_mode & MODE_MOUSE))
		return 0;
	return input_mouse(vt_mode, code, mods, press, col, row, buf, cap);
}

enum wheel_do input_wheel(unsigned vt_mode, unsigned mods, bool sideways)
{
	if (input_mouse_mode(vt_mode, mods))
		return WHEEL_REPORT;
	if (sideways)
		return WHEEL_NONE;
	if (vt_mode & MODE_ALTSCREEN)
		return vt_mode & MODE_MOUSE ? WHEEL_NONE : WHEEL_KEYS;
	return WHEEL_SCROLL;
}

int input_wheel_code(bool sideways, bool positive)
{
	return 64 + (sideways ? 2 : 0) + (positive ? 1 : 0);
}

bool input_move(const struct buttons *bs, bool mouse)
{
	return bs->held ? (bs->held & bs->program) != 0 : mouse;
}

int input_motion(unsigned vt_mode, unsigned buttons, bool moved)
{
	if (!moved || !((vt_mode & MODE_MOUSE_ANY) || ((vt_mode & MODE_MOUSE_DRAG) && buttons)))
		return -1;
	for (int i = 0; i < 7; i++)
		if (buttons & 1u << i)
			return 32 + (i < 3 ? i : 128 + i - 3);
	return 32 + 3;
}

void input_cell(double px, double py, int pad, int cw, int ch, int cols, int rows,
		int *col, int *row)
{
	int x = (int)px - pad, y = (int)py - pad;
	*col = x < 0 ? 0 : MIN(x / cw, cols - 1);
	*row = y < 0 ? 0 : MIN(y / ch, rows - 1);
}

/* (INPUT33) the window's outermost rows of pixels count with padding 0 too,
 * where the text reaches the edge: a pointer stopped by the screen's edge is
 * still past it */
int input_drag_scroll(double py, int pad, int ch, int rows, int height)
{
	if (py < 1 || py < pad)
		return 1;
	if (py >= height - 1 || py >= pad + rows * ch)
		return -1;
	return 0;
}

void input_axis_value(struct input_axis *ax, unsigned axis, double v)
{
	if (axis < 2)
		ax->value[axis] += v;
}

void input_axis_discrete(struct input_axis *ax, unsigned axis, int n)
{
	if (axis < 2) {
		ax->discrete[axis] += n;
		ax->notched[axis] = true;
	}
}

void input_axis_stop(struct input_axis *ax, unsigned axis)
{
	if (axis < 2)
		ax->stopped[axis] = true;
}

void input_axis_frame(struct input_axis *ax, double step, int steps[2])
{
	for (int a = 0; a < 2; a++) {
		double n;
		if (ax->notched[a]) {
			n = ax->discrete[a];
		} else {
			/* whole steps of what built up; past 10 the rest goes too */
			double total = ax->acc[a] + ax->value[a];
			n = trunc(total / step);
			ax->acc[a] = fabs(n) > 10 ? 0 : total - n * step;
		}
		/* the stop of this frame comes after its own motion */
		if (ax->stopped[a])
			ax->acc[a] = 0;
		steps[a] = n < -10 ? -10 : n > 10 ? 10 : (int)n;
		ax->value[a] = 0;
		ax->discrete[a] = 0;
		ax->notched[a] = false;
		ax->stopped[a] = false;
	}
}
