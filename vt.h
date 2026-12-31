/* vt.h - terminal state machine and screen grid, independent of any display */
#ifndef VT_H
#define VT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* colors: 0..255 palette index, or one of the specials, or RGB with flag */
#define COL_DEFAULT_FG 256u
#define COL_DEFAULT_BG 257u
#define COL_RGB        (1u << 24)
#define COL_IS_RGB(c)  ((c) & COL_RGB)
/* only for vt_callbacks.color: the cursor's color, OSC 12 */
#define COL_CURSOR     258u
/* The most colors of underlines a terminal keeps (VT40): cell.ul is 1 to
 * this, or 0 for the text's color */
#define VT_UL_MAX      65535

enum {
	ATTR_BOLD      = 1 << 0,
	ATTR_DIM       = 1 << 1,
	ATTR_ITALIC    = 1 << 2,
	ATTR_UNDERLINE = 1 << 3,
	ATTR_APART     = 1 << 4,  /* cp came as a base and marks, and is copied as
	                           * them: vt_apart() (VT47) */
	ATTR_REVERSE   = 1 << 5,
	ATTR_INVISIBLE = 1 << 6,
	ATTR_STRIKE    = 1 << 7,
	ATTR_WIDE      = 1 << 8,  /* left half of a double-width glyph */
	ATTR_WDUMMY    = 1 << 9,  /* right half, cp is 0 */
	/* blink (SGR 5, 6) has none, it was never drawn */
	/* 1 << 10 free: that a line goes on in the next row is the row's, row.wrap */
	ATTR_DECGFX    = 1 << 11, /* cp came from DEC special graphics, for DECRQCRA */
	ATTR_TEXT      = 1 << 12, /* written, not left by an erase: of two blanks
	                           * in a background color, the one that is text */
	/* 1 << 13 to 1 << 15: the underline's form, ATTR_UL_FORM() */
};
/* The form of the underline of a cell with ATTR_UNDERLINE, in the three
 * highest bits of its attr; without ATTR_UNDERLINE they are 0 (VT19). */
enum ul_form { UL_LINE, UL_DOUBLE, UL_CURLY, UL_DOTTED, UL_DASHED };
#define ATTR_UL_SHIFT   13
#define ATTR_UL_MASK    (7 << ATTR_UL_SHIFT)
#define ATTR_UL_FORM(a) ((enum ul_form)((a) >> ATTR_UL_SHIFT & 7))

/* What the modules take from a cell (RULES.md VT1, VT2): cp is 0 in a right
 * half and nowhere else, a blank is U+0020; no cell holds a control, DEL or a
 * C1 control, nor, in a UTF-8 locale, a character without width.
 *
 * 16 bytes: with the underline's color itself in it, 20 of them, the VT core was
 * 13 to 17 % slower, so it has the color's number (VT40). */
struct cell {
	uint32_t cp;
	uint32_t fg, bg;
	uint16_t attr;
	uint16_t ul; /* the underline's color, vt_underline() (VT40) */
};

enum {
	MODE_APPCURSOR  = 1 << 0,  /* DECCKM */
	MODE_APPKEYPAD  = 1 << 1,  /* DECKPAM */
	/* 1 << 2 free: origin mode (DECOM) is the cursor's, c.origin */
	MODE_AUTOWRAP   = 1 << 3,  /* DECAWM */
	MODE_INSERT     = 1 << 4,  /* IRM */
	MODE_HIDECURSOR = 1 << 5,  /* !DECTCEM */
	MODE_ALTSCREEN  = 1 << 6,
	MODE_BRACKETED  = 1 << 7,  /* 2004 */
	MODE_MOUSE_BTN  = 1 << 8,  /* 1000 */
	MODE_MOUSE_DRAG = 1 << 9,  /* 1002 */
	MODE_MOUSE_ANY  = 1 << 10, /* 1003 */
	MODE_MOUSE_SGR  = 1 << 11, /* 1006 */
	MODE_FOCUS      = 1 << 12, /* 1004 */
	MODE_MOK1       = 1 << 13, /* modifyOtherKeys 1, CSI > 4 ; 1 m (VT43) */
	MODE_MOK2       = 1 << 14, /* modifyOtherKeys 2, never with MODE_MOK1 */
	MODE_SYNC       = 1 << 15, /* 2026, synchronized output */
};
#define MODE_MOUSE (MODE_MOUSE_BTN | MODE_MOUSE_DRAG | MODE_MOUSE_ANY)

enum cursor_style { CURSOR_BLOCK, CURSOR_UNDERLINE, CURSOR_BAR };

struct vt_callbacks {
	void (*write)(void *ud, const char *buf, size_t len); /* reply to pty */
	void (*title)(void *ud, const char *title);
	void (*bell)(void *ud);
	/* 0xRRGGBB of a palette index, COL_DEFAULT_FG, COL_DEFAULT_BG or COL_CURSOR,
	 * for OSC 4/10/11/12 queries; without it they get no answer */
	uint32_t (*color)(void *ud, uint32_t c);
	/* A region from the first row of the main screen pushed n rows into the
	 * history and the rows below it stayed: their lines, from line from on as
	 * they were counted, count n more now. What holds a line (a selection)
	 * moves it along, or it slips onto the text above. Told at once, once the
	 * rows have turned, and only where one of those lines is held: vt_hold(). */
	void (*renumber)(void *ud, int64_t from, int64_t n);
	/* Lines lo to hi of the screen written to scrolled in place: by n > 0
	 * up, the text of line l is in l - n now and the first n are gone; by
	 * n < 0 down, in l - n and the last -n are gone. What holds a line there
	 * goes with its text (SEL19). Told as renumber is, where one of lines lo
	 * to hi is held (VT39). */
	void (*moved)(void *ud, int64_t lo, int64_t hi, int64_t n);
	void *ud;
};

/* the grid never gets larger: 8K at the smallest font is about 1500x700 */
#define VT_MAX_COLS 4096
#define VT_MAX_ROWS 2048
/* room for the longest OSC kept, and so for any title (VT9, VT31) */
#define VT_OSC_MAX  1024

/* A terminal. What it keeps is in vt_priv.h, for vt.c and the tests that look
 * inside; what another module needs to know it asks the functions here (VT48,
 * CHECK8). */
struct vt;

/* sizes are clamped to 1..VT_MAX_*; NULL when out of memory */
struct vt *vt_new(int cols, int rows, int histsize, const struct vt_callbacks *cb);
/* takes no NULL */
void vt_free(struct vt *vt);
/* The bytes taken: all, or with vt_set_sync_stop() up to the end of the
 * sequence that reset 2026 while it was set, the last in buf that ends a
 * picture (VT46), and with vt_set_work_stop() up to the end of a sequence
 * that comes after much work (VT50) */
size_t vt_write(struct vt *vt, const char *buf, size_t len);
/* Another width lays the lines of the history out anew; the rows of both
 * screens are cut on the right or padded there (docs/RESIZE.md 2.4). Another
 * height moves rows into the history and back. False when out of memory, and
 * then nothing has changed. */
bool vt_resize(struct vt *vt, int cols, int rows);
/* vt_write() stops after the sequence that brings the cells written in blocks to
 * VT_WORK_STOP (VT50); not before it is set */
void vt_set_work_stop(struct vt *vt, bool on);
#ifndef VT_WORK_STOP /* the fuzzers have it low, their grids and pieces are small */
#define VT_WORK_STOP 65536
#endif
void vt_reset(struct vt *vt);

/* line as shown at screen row r with the current view offset;
 * *len receives the number of valid cells (may be < cols for history) */
const struct cell *vt_view_line(const struct vt *vt, int r, int *len);
/* The color of underline color number k, 1 and up (VT40) */
uint32_t vt_ul_color(const struct vt *vt, unsigned k);
/* The color of a cell's underline as 58 gave it: a palette index or COL_RGB
 * with R G B; COL_DEFAULT_FG for the text's (VT20, VT40). Inline: asked for each
 * cell drawn, and hardly one has a color of its own. */
static inline uint32_t vt_underline(const struct vt *vt, struct cell c)
{
	return c.ul ? vt_ul_color(vt, c.ul) : COL_DEFAULT_FG;
}
/* Clean-ups that let an underline's color go: while the count stays, a number
 * in cell.ul stands for the color it stood for (VT42) */
unsigned vt_ul_moved(const struct vt *vt);
/* The absolute line in row r of the rows shown, and the one in the screen's first
 * row, wherever the view is (VT32): how lines are counted is the VT core's. A
 * selection holds its lines so. */
int64_t vt_view_abs(const struct vt *vt, int r);
int64_t vt_screen_abs(const struct vt *vt);

/* ---- what the terminal says of itself (VT48) --------------------------- */

/* its size in cells */
int vt_cols(const struct vt *vt);
int vt_rows(const struct vt *vt);
/* the modes set, MODE_* */
unsigned vt_mode(const struct vt *vt);
/* the cursor's column and row on the screen, from 0, wherever the view is, and
 * its shape; whether it is drawn says look_cursor_shown() */
int vt_cursor_x(const struct vt *vt);
int vt_cursor_y(const struct vt *vt);
enum cursor_style vt_cursor_style(const struct vt *vt);
/* the rows the view is scrolled back, 0 at the screen (VT32) */
int vt_view(const struct vt *vt);
/* the rows the history holds: as far back as the view goes, but on the
 * alternate screen, where it stays at 0 and the history is kept */
int vt_history(const struct vt *vt);

/* DECRQCRA is answered, which lets programs read the screen (VT29); not
 * before it is allowed */
void vt_allow_checksum(struct vt *vt, bool on);

/* ---- synchronized output (2026) ---------------------------------------- */

/* vt_write() stops after a reset of 2026, where what follows holds no newer
 * whole picture (VT46, VT49); not before it is set */
void vt_set_sync_stop(struct vt *vt, bool on);
/* There is no 2026: a set takes nothing, DECRQM says 4 (VT21, VT23) */
void vt_set_sync_off(struct vt *vt, bool on);
/* the times 2026 went from reset to set (VT45) */
unsigned vt_sync_n(const struct vt *vt);
/* the last vt_write() stopped at a reset of 2026 (VT46) */
bool vt_sync_stopped(const struct vt *vt);
/* Synchronized output ends without the program's reset, as by its time
 * (FRAME6); whether it was set (VT45) */
bool vt_sync_end(struct vt *vt);

/* the cells of an absolute line, NULL for one that is not there */
const struct cell *vt_abs_line(const struct vt *vt, int64_t abs, int *len);
int64_t vt_abs_first(const struct vt *vt); /* oldest abs line in history */
/* The base and the marks letter cp is made of, in the order they came, into out;
 * how many, 1 for one that is none (VT47). For a cell with ATTR_APART. */
#define VT_APART_MAX 4
int vt_apart(uint32_t cp, uint32_t out[VT_APART_MAX]);
/* Whether line abs goes on in the next: the cells it has before its wrap
 * (row.wrap), or 0. That is what the row says, kept right as it changes;
 * nothing is looked at here. */
int vt_abs_wraps(const struct vt *vt, int64_t abs);
void vt_scroll_view(struct vt *vt, int delta); /* +up into history */
/* Lines lo to hi are watched, by a selection that output into them ends:
 * vt_changed() says whether it did. INT64_MAX to INT64_MIN for none, as at first.
 * Said as vt_hold() is, before a vt_write() and anew in the callback, as the lines
 * moved; what changed until then stays said (VT38). */
void vt_watch(struct vt *vt, int64_t lo, int64_t hi);
/* Whether output changed the cells of a line while it was watched, since
 * vt_changed_start() (VT38) */
bool vt_changed(const struct vt *vt);
/* Whether the screens were switched since vt_changed_start(), also there and
 * back (VT38). */
bool vt_switched(const struct vt *vt);
/* Lines lo to hi are held, by a selection: cb.renumber and cb.moved tell the
 * scrolls that reach one of them, and no other, which so cost no call. More
 * lines than are held do no harm. INT64_MAX to INT64_MIN for none, as at
 * first. Said before a vt_write() and anew in the callback, as the lines
 * moved (VT39). */
void vt_hold(struct vt *vt, int64_t lo, int64_t hi);
/* Nothing changed and no switch from here on (VT38). */
void vt_changed_start(struct vt *vt);
void vt_mark_all(struct vt *vt);

/* ---- the marks, as what draws takes them (VT33, VT44) ------------------ */

/* Row r of the rows shown is drawn anew with the next picture: for what is
 * drawn there besides its cells, the cursor, the focus, a selection. A row
 * the screen does not have is none (VT44). */
void vt_mark(struct vt *vt, int r);
/* rows a to b, those of them the screen has (VT44) */
void vt_mark_rows(struct vt *vt, int a, int b);
/* whether row r is marked; one the screen does not have never is (VT44) */
bool vt_marked(const struct vt *vt, int r);
/* how many of rows a to b are marked (VT44) */
int vt_marked_rows(const struct vt *vt, int a, int b);
/* Row r is in the picture as the screen has it: its mark goes (VT44) */
void vt_drawn(struct vt *vt, int r);

/* The block the VT core moved since the display last took one (VT33): rows
 * top to bot of the screen up by n. n is 0 for none, and top and bot say
 * nothing then (VT44). */
struct vt_shift {
	int top, bot, n;
};
struct vt_shift vt_shift(const struct vt *vt);
/* The display took the block: it moved its picture by it, or marked its rows
 * to draw them anew. None waits (VT44). */
void vt_shift_taken(struct vt *vt);

/* Keys that send an escape sequence or a control byte rather than text. The
 * display side maps its own key codes (xkb keysyms in input.c) onto these; the
 * bytes themselves depend only on the key, the modifiers and the terminal's
 * modes, so they are worked out here and tested without a display. */
enum vt_key {
	VT_KEY_UP, VT_KEY_DOWN, VT_KEY_RIGHT, VT_KEY_LEFT, VT_KEY_HOME, VT_KEY_END,
	VT_KEY_BEGIN, /* the keypad's 5 without NumLock */
	VT_KEY_INSERT, VT_KEY_DELETE, VT_KEY_PAGE_UP, VT_KEY_PAGE_DOWN, VT_KEY_MENU,
	VT_KEY_F1, VT_KEY_F2, VT_KEY_F3, VT_KEY_F4, VT_KEY_F5, VT_KEY_F6,
	VT_KEY_F7, VT_KEY_F8, VT_KEY_F9, VT_KEY_F10, VT_KEY_F11, VT_KEY_F12,
	VT_KEY_BACKSPACE, VT_KEY_ENTER, VT_KEY_TAB,
	VT_KEY_BACKTAB, /* ISO_Left_Tab: what Shift+Tab gives on most layouts */
	VT_KEY_ESCAPE,
	VT_KEY_COUNT
};
enum { VT_MOD_SHIFT = 1, VT_MOD_ALT = 2, VT_MOD_CTRL = 4 };

/* The bytes for a key with VT_MOD_* bits, written to buf (not terminated):
 * their count, or 0 for no key or no room. 16 bytes are always enough. */
size_t vt_key(const struct vt *vt, enum vt_key key, unsigned mods, char *buf, size_t cap);

#endif
