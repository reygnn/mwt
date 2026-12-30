/* input.h - what keys and the mouse send, without Wayland: keyboard.c
 * asks it with the xkb state, pointer.c with the cell and the button, and mwt.c does
 * what a key asks. test_input checks it headless.
 *
 * The rules, INPUT1 to INPUT38, are in docs/RULES.md 2.2, how cells are
 * counted in 1.3. */
#ifndef INPUT_H
#define INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include "vt.h"

/* ---- the keyboard's state ------------------------------------------------ */

/* The VT_MOD_* bits in effect (INPUT1); 0 without a state. */
unsigned input_mods(struct xkb_state *st);

/* The keyboard left, as wl_keyboard.leave says (INPUT2). */
void input_leave(struct xkb_state *st);

/* The locale whose compose table mwt takes (INPUT38). */
const char *input_compose_locale(void);

/* ---- which key it is ----------------------------------------------------- */

/* The vt_key() a keysym stands for, or VT_KEY_COUNT (INPUT3). */
enum vt_key input_vt_key(xkb_keysym_t sym);

/* With Ctrl, the character of a Latin layout the key means (INPUT5, INPUT6);
 * sym when there is none. shift: Shift is held. */
xkb_keysym_t input_ctrl_latin(struct xkb_keymap *km, xkb_keycode_t code, xkb_keysym_t sym,
			      bool shift);

/* ---- a key press --------------------------------------------------------- */

/* What a key press asks mwt to do. */
enum key_do {
	DO_NONE,          /* nothing, or a dead key waiting for the next */
	DO_SEND,          /* buf, n bytes, to the program */
	DO_TOO_LONG,      /* a text that does not fit in buf, not sent (INPUT14) */
	/* INPUT7: Ctrl+Shift */
	DO_SELECT_ALL,    /* A */
	DO_COPY,          /* C */
	DO_PASTE,         /* V, the clipboard */
	/* INPUT8: Shift */
	DO_PASTE_PRIMARY, /* Insert */
	DO_VIEW_PAGE_UP, DO_VIEW_PAGE_DOWN, /* PgUp, PgDn */
	DO_VIEW_TOP, DO_VIEW_BOTTOM,        /* Home, End */
	/* INPUT37: Ctrl+Shift */
	DO_ZOOM_IN, DO_ZOOM_OUT,            /* PgUp, PgDn */
	DO_ZOOM_RESET,                      /* Home */
};

/* The answer to a press; nothing of the one before is left in it (INPUT15). */
struct key_out {
	enum key_do act;
	size_t n;
	char buf[80];
};

/* A press of code in st, through compose when it is not NULL. The modes of vt
 * decide the bytes of special keys and which shortcuts apply. */
void input_key(struct xkb_state *st, struct xkb_compose_state *compose,
	       const struct vt *vt, xkb_keycode_t code, struct key_out *out);

/* ---- the mouse's reports ------------------------------------------------- */

/* Whether the mouse goes to the program (INPUT16). */
bool input_mouse_mode(unsigned vt_mode, unsigned mods);

/* The report of a button code (INPUT20, INPUT25, INPUT28; 3 for none) with
 * VT_MOD_* mods at the cell col, row: its length, 0 when buf has no room for it
 * (INPUT17 to INPUT19). */
size_t input_mouse(unsigned vt_mode, int code, unsigned mods, bool press, int col,
		   int row, char *buf, size_t cap);

/* The same for a press or release that goes to the program: 0 too without a
 * mouse mode (INPUT22). */
size_t input_button_report(unsigned vt_mode, int code, unsigned mods, bool press,
			   int col, int row, char *buf, size_t cap);

/* ---- its buttons and moves ----------------------------------------------- */

/* The bit of an evdev button in struct buttons, 0 to 2 and 3 to 6 for the side
 * buttons, its code in reports in *code; -1 for one not reported (INPUT20). */
int input_button_bit(uint32_t evdev, int *code);

/* Bit b for button b. */
struct buttons {
	unsigned held;
	unsigned program; /* of those, the ones whose press went to the program */
};

/* A press or release of button b, with the mouse the program's now (mouse) or
 * not: true when it goes to the program (INPUT21). */
bool input_button(struct buttons *bs, int b, bool press, bool mouse);

/* Whether a move goes to the program (INPUT23). */
bool input_move(const struct buttons *bs, bool mouse);

/* Whether a move from cell ocol, orow to col, row changes the report (INPUT24). */
bool input_moved(unsigned vt_mode, int col, int row, int ocol, int orow);

/* The code to report for a move with buttons held (bits as in struct buttons),
 * or -1 when the mode does not report it (INPUT25). moved: input_moved() said so. */
int input_motion(unsigned vt_mode, unsigned buttons, bool moved);

/* The cell at the pointer at px, py (INPUT26). */
void input_cell(double px, double py, int pad, int cw, int ch, int cols, int rows,
		int *col, int *row);

/* Which way a selection dragged with the pointer at py scrolls the view: 1 a row
 * back into the history, -1 a row forward, 0 not (INPUT33). The window is height
 * pixels high, the rest as for input_cell(). */
int input_drag_scroll(double py, int pad, int ch, int rows, int height);

/* ---- the wheel and the touchpad ------------------------------------------ */

/* What a step of the wheel does (INPUT27), and its code (INPUT28). */
enum wheel_do { WHEEL_REPORT, WHEEL_KEYS, WHEEL_SCROLL, WHEEL_NONE };
enum wheel_do input_wheel(unsigned vt_mode, unsigned mods, bool sideways);
int input_wheel_code(bool sideways, bool positive);

/* The wheel and the touchpad within one wl_pointer.frame (INPUT29 to INPUT32).
 * Vertical 0, horizontal 1. */
struct input_axis {
	double value[2];   /* this frame's pixels */
	int discrete[2];   /* this frame's notches */
	bool notched[2];   /* a notch came in this frame */
	bool stopped[2];   /* axis_stop came in this frame */
	double acc[2];     /* distance over frames, not yet a step */
};
void input_axis_value(struct input_axis *ax, unsigned axis, double v);
void input_axis_discrete(struct input_axis *ax, unsigned axis, int n);
void input_axis_stop(struct input_axis *ax, unsigned axis);

/* The frame's steps per axis, one every step pixels, positive down or right. */
void input_axis_frame(struct input_axis *ax, double step, int steps[2]);

#endif
