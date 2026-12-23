/* input.h - what keys and the mouse send, without Wayland: mwt.c feeds it the
 * xkb state and does what it says, test_input checks it headless.
 *
 * The rules of input.c are here, INPUT1 to INPUT38 (RULES.md 1.2). The program,
 * its mouse and how cells are counted are RULES.md 1.3's. */
#ifndef INPUT_H
#define INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include "vt.h"

/* ---- the keyboard's state ------------------------------------------------ */

/* VT_MOD_* bits of what is held in st; 0 without a state.
 *
 * INPUT1. The modifiers of a key or a mouse report are Shift, Alt and Ctrl as
 * they are in effect: held, latched or locked. */
unsigned input_mods(struct xkb_state *st);

/* The keyboard left, as wl_keyboard.leave says.
 *
 * INPUT2. When the keyboard leaves, every key counts as let go and what was
 * latched ends. Caps Lock, NumLock and the layout stay. */
void input_leave(struct xkb_state *st);

/* The locale whose compose table mwt takes.
 *
 * INPUT38. The compose table is the one of the locale the environment names for
 * LC_CTYPE: LC_ALL, else LC_CTYPE, else LANG, the first that is set and not
 * empty, else C. Not the locale mwt sets (UTIL16): the tables come with libX11
 * and are there where the glibc locale is not installed, and in C.UTF-8, which
 * mwt then sets, a user would get that one's table. */
const char *input_compose_locale(void);

/* ---- which key it is ----------------------------------------------------- */

/* The vt_key() a keysym stands for, or VT_KEY_COUNT.
 *
 * INPUT3. The special keys are the cursor keys, Home, End, Insert, Delete,
 * PgUp, PgDn, Backspace, Enter, Tab, Shift+Tab (ISO_Left_Tab), Escape, the
 * keypad's Begin, Menu and F1 to F12. A keypad key that gives one of them is
 * that key. Their bytes are the VT core's (vt_key()), by its modes. */
enum vt_key input_vt_key(xkb_keysym_t sym);

/* With Ctrl, the character of a Latin layout a key means, for the control it
 * makes; sym when there is none. shift: Shift is held.
 *
 * INPUT5. With Ctrl, a key whose character is not ASCII stands for the Latin
 * letter another layout of the keymap has on it. A key that gives ASCII stays
 * what it is. Beside a Latin layout, a key no layout has a Latin letter on
 * stays what it is too. A layout is Latin when at least 13 of the 26 letter
 * keys give Latin letters.
 *
 * INPUT6. In a keymap without a Latin layout such a key stands for the letter
 * QWERTY has at its place, and the keys QWERTY has ` [ \ ] / on stand for
 * those, without Shift and with it; on a kana layout by the places of the JIS
 * keyboard. Which of the two is by Shift alone: Caps Lock moves none of them,
 * as on QWERTY. Not at a level reached with AltGr, nor where a layout of the
 * keymap has ASCII there.
 *
 * Without it Ctrl+C would interrupt nothing on a Russian or Greek layout, nor
 * Ctrl+\ raise SIGQUIT.
 *
 * With a Latin layout beside the active one xkbcommon gives for Ctrl what that
 * one has on the key: ESC and GS for the keys of [ and ] beside us, the letter
 * and + beside de. Beside us that holds for Latin layouts too: Ctrl+Shift on
 * the key of § on fr,us is Ctrl+? there.
 *
 * Caps Lock still counts on a key a layout without Latin letters has ASCII on,
 * as xkbcommon takes that one. On us(chr) and il(biblical) Caps Lock moves it
 * to a level without ASCII, and Ctrl sends the character there as text,
 * Ctrl+Shift the control of the first level: Ctrl+Caps Lock on the key of ` on
 * us(chr) sends Ꮚ, not NUL, and so on the number row of both and on the keys of
 * [ and ] on il(biblical). On kz(ext) both levels of the key of \ are ASCII and
 * Caps Lock swaps them: Ctrl sends 0x1F, Ctrl+Shift 0x1C. With xkeyboard-config
 * 2.41 (Ubuntu 24.04) Ctrl+Shift+Caps Lock on the key of \ sends nothing on
 * dz(ber) and six variants of ma(tifinagh); 2.49 sends 0x1C. Left so on
 * purpose: mwt is made for German and English, and a fix needs a second
 * xkbcommon state for every Ctrl on those keys. */
xkb_keysym_t input_ctrl_latin(struct xkb_keymap *km, xkb_keycode_t code, xkb_keysym_t sym,
			      bool shift);

/* ---- a key press --------------------------------------------------------- */

/* What a key press asks mwt to do.
 *
 * INPUT7. Ctrl+Shift with A, C or V selects all, copies, pastes the clipboard.
 * The key is found by its base letter through INPUT5, and a key that gives a
 * special key is none of them.
 *
 * INPUT8. With Shift and neither Ctrl nor Alt: Insert pastes the primary
 * selection; PgUp and PgDn move the view by a page; Home and End move it to the
 * top and the bottom. In the alternate screen PgUp, PgDn, Home and End go to
 * the program, and Home and End also where the mouse is the program's.
 *
 * The alternate screen has no history to move the view in.
 *
 * INPUT9. A Shift that turns a keypad key back into its cursor key under
 * NumLock does not paste or move the view. That holds for the keypad's keys
 * only.
 *
 * As xterm, whose Shift+Insert and Shift+PgUp are the keys of their own. The key
 * still goes out with Shift.
 *
 * INPUT37. With Ctrl and Shift and without Alt, PgUp, PgDn and Home are the
 * zoom's: the font a step larger, a step smaller, and the one mwt started with.
 * Also in the alternate screen and where the mouse is the program's; the
 * keypad's keys as INPUT8 has them, and not through the Shift of INPUT9. With
 * Alt as well they go to the program. They are st's keys, and no character's,
 * so no layout moves them. */
enum key_do {
	DO_NONE,          /* nothing, or a dead key waiting for the next */
	DO_SEND,          /* buf, n bytes, to the program */
	DO_TOO_LONG,      /* a text that does not fit in buf, not sent (INPUT14) */
	DO_SELECT_ALL,    /* Ctrl+Shift+A */
	DO_COPY,          /* Ctrl+Shift+C */
	DO_PASTE,         /* Ctrl+Shift+V, the clipboard */
	DO_PASTE_PRIMARY, /* Shift+Insert */
	DO_VIEW_PAGE_UP, DO_VIEW_PAGE_DOWN, /* Shift+PgUp, Shift+PgDn */
	DO_VIEW_TOP, DO_VIEW_BOTTOM,        /* Shift+Home, Shift+End */
	DO_ZOOM_IN, DO_ZOOM_OUT,            /* Ctrl+Shift+PgUp, Ctrl+Shift+PgDn */
	DO_ZOOM_RESET,                      /* Ctrl+Shift+Home */
};

/* The answer to a press.
 *
 * INPUT15. Every press has one answer, and nothing of the press before is left
 * in it. */
struct key_out {
	enum key_do act;
	size_t n;
	char buf[80];
};

/* A press of code in st, through compose when it is not NULL. The modes of vt
 * decide the bytes of special keys and which shortcuts apply. The keys mwt takes
 * for itself, INPUT7 to INPUT9 and INPUT37, are at enum key_do.
 *
 * INPUT4. F13 to F24 are F1 to F12 with Shift.
 *
 * So kf13 to kf24 are in xterm's terminfo and in mwt.info; xterm itself sends
 * CSI 25 ~ and on for them.
 *
 * INPUT10. With Ctrl, a key that stands for a Latin letter or one of
 * @ [ \ ] ^ _ ` { | } ~ (INPUT5) sends its control character; '/' sends 0x1F,
 * Space and '2' send NUL, as xkbcommon gives them. Alt still applies.
 *
 * INPUT11. Ctrl+? sends DEL. '?' without Ctrl is '?'.
 *
 * INPUT12. With neither Ctrl nor Alt a key goes through compose: while a
 * sequence is open nothing is sent, a sequence that is canceled sends nothing,
 * one that is complete sends its text.
 *
 * INPUT13. A key that does not go through compose ends what a dead key began.
 * One that does leaves it.
 *
 * Else that dead key would still change a letter typed much later, and would
 * swallow a Ctrl+C.
 *
 * INPUT14. Alt sends ESC before the key's bytes. What does not fit in the
 * answer is not sent in part: a text of 64 bytes or more, composed or the key's
 * own, is not sent, and the answer says so (DO_TOO_LONG), for the line mwt
 * writes on stderr: a part could end inside a character.
 *
 * INPUT34. With modifyOtherKeys at level 1 (VT43), a key with Ctrl whose
 * character Ctrl leaves as it is goes out as CSI 27 ; m ; c ~: c the code point
 * of the character, with Shift and Caps Lock, m 1 plus 1 for Shift, 2 for Alt,
 * 4 for Ctrl, as for the special keys. The character is the one xkbcommon gives
 * with Ctrl where it takes it from a Latin layout beside the active one, as for
 * Ctrl+? (INPUT11): on ru,us Ctrl on the key of ';' is Ctrl+;. So does Ctrl+?,
 * which is DEL without it (INPUT11). Enter and Tab with Ctrl or Shift go out so
 * with c 13 and 9; Shift+Tab stays CSI Z, with Ctrl too, also where the keymap
 * has Tab with Shift. The rest as without it. As xterm, but for Alt, which
 * xterm with metaSendsEscape leaves out of m: Emacs reads Ctrl+Alt+; as
 * CSI 27 ; 7 ; 59 ~.
 *
 * The other way round, xterm puts Escape with Ctrl+Alt (CSI 27;5;27~) or
 * Alt+Shift and Ctrl+Alt+Shift+Space (CSI 27;6;32~) into the form, where mwt
 * sends ESC ESC and ESC NUL, as without it.
 *
 * INPUT35. At level 2 every key with Shift, Alt or Ctrl that gives a character
 * goes out so, the controls of INPUT10 too, c the character Ctrl makes the
 * control of (INPUT5), in the case the key has with Shift and Caps Lock: upper
 * case where the key's character is, or where it has no case and Shift is held,
 * so Ctrl+Shift on the key of q on ara is 'Q' and Ctrl+Shift+İ on tr is 'I'.
 * Whether a character has a case is what xkbcommon's table says, and follows
 * its version, the full table from 1.8.0 on: before it Caps Lock with Ctrl on
 * the key of İ on tr is 'i', Ctrl+Shift on ge 'W', Ctrl+q on us(chr) 'q'; where
 * xkbcommon takes that character from a layout beside the active one (INPUT11),
 * that one: on ru,us Ctrl on the key of 'х' is Ctrl+[. With Shift alone only a
 * character from '@' to '~' and Space goes out so, as xterm; '!', ':', 'Ж' or
 * 'Ä' go out as they are. So do Enter, Tab, Backspace and Escape with any of
 * them, c 13, 9, 127 and 27, what each sends alone: xterm's 8 for Backspace is
 * its ^H. Shift+Tab with Shift alone stays CSI Z, Backspace with Ctrl alone
 * sends what it sends without, as xterm: vim inserts ^_ for its form. A text
 * compose made goes out as it is.
 *
 * INPUT36. The shortcuts (INPUT7), Shift's keys (INPUT8) and the zoom's
 * (INPUT37) stay mwt's at every level, and the special keys of INPUT3 but
 * Enter, Tab, Backspace and Escape keep their forms; so do the keypad's keysyms
 * (KP_), Enter among them, on whichever key, as xterm's. */
void input_key(struct xkb_state *st, struct xkb_compose_state *compose,
	       const struct vt *vt, xkb_keycode_t code, struct key_out *out);

/* ---- the mouse's reports ------------------------------------------------- */

/* Whether the mouse goes to the program.
 *
 * INPUT16. The mouse goes to the program while it is its mouse and Shift is not
 * held. The SGR form alone is no mouse mode, and no other modifier takes the
 * mouse back.
 *
 * Shift takes it back for selecting. */
bool input_mouse_mode(unsigned vt_mode, unsigned mods);

/* The report of button code (0 to 2, 128 to 131 for the side buttons, 3 for
 * none, +32 for a move, 64 to 67 for the wheel) with VT_MOD_* mods at the cell
 * col, row: its length. Both forms as xterm.
 *
 * INPUT17. A report has its button's code with 4 added for Shift, 8 for Alt, 16
 * for Ctrl, and the cell counted from 1. In the SGR form it is
 * CSI < code ; column ; row, then 'M' for a press and m for a release.
 *
 * INPUT18. In the X10 form it is CSI M and three bytes, each 32 more than its
 * value. A release is button 3 with the modifiers kept. A cell from 223 on,
 * counted from 0, is sent as byte 0.
 *
 * INPUT19. A report is whole or not there: 0 when buf has no room for it. */
size_t input_mouse(unsigned vt_mode, int code, unsigned mods, bool press, int col,
		   int row, char *buf, size_t cap);

/* The report of a press or release that goes to the program, as input_mouse().
 *
 * INPUT22. No button report without a mouse mode, for a press as for a release:
 * the program may have turned the mouse off while the button was held.
 *
 * As xterm. */
size_t input_button_report(unsigned vt_mode, int code, unsigned mods, bool press,
			   int col, int row, char *buf, size_t cap);

/* ---- its buttons and moves ----------------------------------------------- */

/* The bit of an evdev button in struct buttons, its code in reports in *code;
 * -1 for one that is not reported. The side buttons are xterm's 8 to 11 and have
 * bits 3 to 6.
 *
 * INPUT20. The buttons are left, middle and right with codes 0 to 2, and four
 * side buttons (BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK) with codes 128 to
 * 131. Any other is not reported. */
int input_button_bit(uint32_t evdev, int *code);

/* Bit b for button b.
 *
 * INPUT21. Who a button's events go to is decided at its press: its release
 * goes there too, whatever happens in between. A side button the program does
 * not get is not held.
 *
 * A side button does nothing but for the program. */
struct buttons {
	unsigned held;
	unsigned program; /* of those, the ones whose press went to the program */
};

/* A press or release of button b, with the mouse the program's now (mouse) or
 * not: true when it goes to the program (INPUT21). */
bool input_button(struct buttons *bs, int b, bool press, bool mouse);

/* Whether a move goes to the program.
 *
 * INPUT23. A move goes to the program while it holds a button; while no button
 * is held, when the mouse is its. */
bool input_move(const struct buttons *bs, bool mouse);

/* Whether a move from cell ocol, orow to col, row changes the report.
 *
 * INPUT24. A move changes the report when the cell does. In the X10 form all
 * cells from 223 on are one, by column and by row. */
bool input_moved(unsigned vt_mode, int col, int row, int ocol, int orow);

/* The code to report for a move with buttons held (bits as in struct buttons),
 * or -1 when the mode does not report it. moved: input_moved() said so.
 *
 * INPUT25. A move to another cell is reported in mode 1003 always, in mode 1002
 * while a button is held, in mode 1000 never. Its code is 32 more than that of
 * the first button held of left, middle, right, the side buttons; 35 with none.
 *
 * The first button as xterm has it. */
int input_motion(unsigned vt_mode, unsigned buttons, bool moved);

/* The cell at the pointer at px, py.
 *
 * INPUT26. The cell at the pointer is the one its pixel lies in, by the padding
 * and the cell's size, and clamped to the grid. */
void input_cell(double px, double py, int pad, int cw, int ch, int cols, int rows,
		int *col, int *row);

/* Which way a selection dragged with the pointer at py scrolls the view: 1 a
 * row back into the history, -1 a row forward, 0 not; a window height pixels
 * high, the rest as for input_cell().
 *
 * INPUT33. A selection dragged with the pointer above the text scrolls the view
 * a row back into the history, below it a row forward: in the padding, in what
 * the cells leave of the window below the last row, past the window, and in the
 * window's outermost row of pixels there, padding or not. Over the text it does
 * not scroll. In a window too low for both, above wins.
 *
 * With padding 0 the text reaches the window's edge, and a pointer stopped by the
 * screen's edge is still past it. */
int input_drag_scroll(double py, int pad, int ch, int rows, int height);

/* ---- the wheel and the touchpad ------------------------------------------ */

/* What a step of the wheel does.
 *
 * INPUT27. A step of the wheel: where the mouse goes to the program (INPUT16),
 * a report; else in the alternate screen, arrow keys; else it moves the view.
 * With Shift in the alternate screen of a program that has the mouse, nothing.
 * Sideways it only reports.
 *
 * The alternate screen has no history to scroll, and a program that has the
 * mouse did not ask for the keys. */
enum wheel_do { WHEEL_REPORT, WHEEL_KEYS, WHEEL_SCROLL, WHEEL_NONE };
enum wheel_do input_wheel(unsigned vt_mode, unsigned mods, bool sideways);

/* Its code, as xterm.
 *
 * INPUT28. The wheel's codes are 64 up, 65 down, 66 left, 67 right. */
int input_wheel_code(bool sideways, bool positive);

/* The wheel and the touchpad within one wl_pointer.frame. Vertical 0, horizontal
 * 1.
 *
 * INPUT29. Within a frame of the pointer the notches of an axis add up, and so
 * do its pixels. Notches count where there are any, and the pixels that came
 * with them do not. Without a notch the pixels add up over frames to a step
 * every `step` pixels, whole steps only.
 *
 * A wheel's notches (axis_discrete) and the same move in pixels (axis) may come
 * in either order by the spec; wlroots, mutter and KWin send the notch first. So
 * the frame is decided at its end. */
struct input_axis {
	double value[2];   /* this frame's pixels */
	int discrete[2];   /* this frame's notches */
	bool notched[2];   /* a notch came in this frame */
	bool stopped[2];   /* axis_stop came in this frame */
	double acc[2];     /* distance over frames, not yet a step */
};
void input_axis_value(struct input_axis *ax, unsigned axis, double v);
void input_axis_discrete(struct input_axis *ax, unsigned axis, int n);

/* INPUT31. When the finger leaves the touchpad, what built up goes, after that
 * frame's own steps. */
void input_axis_stop(struct input_axis *ax, unsigned axis);

/* The frame's steps per axis, positive down or right.
 *
 * INPUT30. A frame gives at most 10 steps either way. What is past that goes.
 *
 * INPUT32. A frame starts afresh: nothing of its values, notches or stop is
 * left for the next. There are two axes, vertical and horizontal, each on its
 * own; any other is not counted. */
void input_axis_frame(struct input_axis *ax, double step, int steps[2]);

#endif
