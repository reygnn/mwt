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

/* A row of a screen: what is the row's own, then its cells, vt.cols of them. */
struct row {
	/* the cells from the left that may differ from a default blank: every
	 * cell from there on is one. An upper bound, and never below wrap. */
	int used;
	/* The line goes on in the next row after this many cells; 0 when it
	 * ends in this one. vt.cols when autowrap set it, one fewer where a
	 * wide glyph did not fit in the last cell, which is not the line's
	 * then. Fewer where a resize laid out a line of the history that went
	 * on into a row that is empty now (RESIZE.md R1), and on both screens
	 * and in the line R5 cuts once the window grew wider (R3, R4, R5). The
	 * cells behind it are blanks an erase left, always: whatever writes
	 * there ends the line in this row (RESIZE.md I2, J3b). */
	int wrap;
	/* Output changed its cells since vt_changed_start() (VT38): a byte in the
	 * padding before c, set where text goes, as cheap as that */
	bool changed;
	/* A shell's prompt begins in this row of the main screen: OSC 133 ; A
	 * came with the cursor in it (RESIZE.md S9, P1). The row's own: it moves
	 * with it and goes with it (P2). Never set on the alternate screen. */
	bool prompt;
	/* 16 bytes into the row, as malloc aligns it: 12 bytes in, every fourth
	 * cell's 8-byte store went across a cache line, and text that scrolls
	 * was 3 % slower */
	_Alignas(16) struct cell c[];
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

struct vt_cursor {
	int x, y;
	bool wrapnext;
	struct cell tmpl;     /* attributes for newly written cells */
	int charset[2];       /* G0, G1: 0 = ASCII, 1 = DEC special graphics */
	int gl;               /* which of G0/G1 is active */
	bool origin;
};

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
	 * moves it along, or it slips onto the text above. Once at the end of a
	 * vt_write() for the moves of one region one after the other. */
	void (*renumber)(void *ud, int64_t from, int64_t n);
	/* Lines lo to hi of the screen written to scrolled in place: by n > 0
	 * up, the text of line l is in l - n now and the first n are gone; by
	 * n < 0 down, in l - n and the last -n are gone. What holds a line there
	 * goes with its text (SEL19). In the order of the renumbers, once for
	 * the moves of the same rows of one screen one way one after the other
	 * (VT39). */
	void (*moved)(void *ud, int64_t lo, int64_t hi, int64_t n);
	void *ud;
};

/* the grid never gets larger: 8K at the smallest font is about 1500x700 */
#define VT_MAX_COLS 4096
#define VT_MAX_ROWS 2048

#define VT_MAX_PARAMS 24
#define VT_OSC_MAX    1024

struct vt {
	int cols, rows;
	struct row **line;        /* current screen (points to pri or alt) */
	struct row **pri, **alt;
	/* The marks: the VT core's, and what draws takes them through vt_mark()
	 * and the functions after it, not by these fields (VT44). */
	bool *dirty;              /* by rows shown: with the view back, screen row + view */
	/* Rows shift_top to shift_bot of the screen moved up by shift_n since the
	 * display last drew, as a block: it moves their pixels and draws what dirty
	 * says, in the rows as they are now. 0 with nothing to move. */
	int shift_n, shift_top, shift_bot;
	bool *tabs;

	struct vt_cursor c, saved_pri, saved_alt;
	bool pri_saved;           /* saved_pri is a place the program saved (DECSC,
	                           * SCOSC, 1048, 1049) and goes with the text in
	                           * a resize. Not since a reset: it is the home
	                           * position then, at any size (RESIZE.md S5). */
	int pri_y;                /* behind the alternate screen: the row the main
	                           * screen's cursor was in when that one took
	                           * over (RESIZE.md S6) */
	int top, bot;             /* scroll region, inclusive */
	unsigned mode;
	enum cursor_style cursor_style;
	uint32_t lastcp;          /* for REP, and LASTCP_EDGE for a mark (vt.c) */

	/* scrollback (main screen only) */
	struct cell **hist;
	int *hist_len;             /* never above cols: laid out at each width */
	int *hist_room;            /* cells a slot holds; grows at one width */
	int *hist_wrap;            /* as row.wrap, never above hist_len */
	int hist_cap, hist_count, hist_head; /* head: index of next slot */
	int view;                 /* lines scrolled back, 0 = live */
	uint64_t scrolled;        /* What the lines are counted from: abs = row +
	                           * scrolled - view. The lines pushed into history,
	                           * less those a taller window took back
	                           * (vt_resize). */

	/* parser */
	int state;
	uint32_t utf8_cp;
	uint32_t utf8_min;        /* the least value the sequence may encode */
	int utf8_need;
	int params[VT_MAX_PARAMS];
	bool subparam[VT_MAX_PARAMS]; /* param was preceded by ':' */
	int nparams;
	bool params_full;         /* a separator past the last slot: drop the rest */
	bool colon;               /* a ':' among the parameters: sub-parameters */
	char priv;                /* '?', '>', '<', '=' or 0 */
	char inter[2];
	int ninter;
	char osc[VT_OSC_MAX];
	int osc_len;
	bool osc_full;            /* it did not fit: cut there for good */
	bool osc_bel;             /* the OSC ended with BEL, a reply ends the same */

	struct vt_callbacks cb;
	bool allow_checksum;      /* answer DECRQCRA; it lets programs read the screen */
	/* cb.renumber waiting for the end of vt_write(), renum_n 0 for none, and
	 * the from that goes on with it (-1 for none); whether there is a history
	 * and a callback for it. At the end, where it moves none of the fields a
	 * write uses all the time. */
	int64_t renum_from, renum_n, renum_next;
	bool renum_on;
	/* cb.moved waiting as cb.renumber does, mv_n 0 for none; only one of
	 * the two waits, so that they are told in the order they happened */
	int64_t mv_lo, mv_hi, mv_n;
	bool mv_alt;
	/* the first and last line, as the waiting move counts them, of the rows
	 * that went in it with their changed set; INT64_MAX and INT64_MIN for
	 * none (VT39). The rows that go are the first or the last of the move's,
	 * so a selection that keeps some meets these only where it held one. */
	int64_t went_lo, went_hi;
	/* What output changed besides the rows' own changed, since
	 * vt_changed_start() (VT38): hist_chg, per slot, whether a line that
	 * went into the history from chg_from on was changed; the history's
	 * lines ED 3 erased, from erased_lo to below erased_hi; a switch of
	 * screens. */
	uint8_t *hist_chg;
	int64_t chg_from, erased_lo, erased_hi;
	/* the first and last line that fell out of the history's far end after
	 * output changed it, since vt_changed_start(); INT64_MAX and INT64_MIN
	 * for none. Lines fall out from the oldest on, so a selection that keeps
	 * some meets these only where it held one (VT38). */
	int64_t fell_lo, fell_hi;
	bool chg_switched;

	/* The colors of underlines (VT40): cell.ul k is ul_col[k - 1], of
	 * ul_n; ul_hash finds a color's k, ul_hcap slots, 0 for none. ul_new:
	 * colors not kept that 58 brought since the last clean-up. */
	uint32_t *ul_col;
	uint16_t *ul_hash;
	int ul_n, ul_cap, ul_hcap, ul_new;
	unsigned ul_moved;         /* clean-ups that let a color go (VT42) */

	unsigned sync_n;          /* times 2026 went from reset to set (VT45) */
	bool sync_stop;           /* vt_write() stops after a reset of 2026 (VT46) */
	bool sync_ended;          /* the last vt_write() stopped there, until the next
	                             vt_write() (VT46) */
	bool sync_off;            /* no 2026: a set takes nothing, DECRQM says 4
	                             (VT21, VT23) */
};

/* sizes are clamped to 1..VT_MAX_*; NULL when out of memory */
struct vt *vt_new(int cols, int rows, int histsize, const struct vt_callbacks *cb);
/* takes no NULL */
void vt_free(struct vt *vt);
/* The bytes taken: all, or with sync_stop up to the end of the sequence
 * that reset 2026 while it was set (VT46) */
size_t vt_write(struct vt *vt, const char *buf, size_t len);
/* Another width lays the lines of the history out anew; the rows of both
 * screens are cut on the right or padded there (docs/RESIZE.md 2.4). Another
 * height moves rows into the history and back. False when out of memory, and
 * then nothing has changed. */
bool vt_resize(struct vt *vt, int cols, int rows);
void vt_reset(struct vt *vt);

/* line as shown at screen row r with the current view offset;
 * *len receives the number of valid cells (may be < cols for history) */
const struct cell *vt_view_line(const struct vt *vt, int r, int *len);
/* The color of a cell's underline as 58 gave it: a palette index or COL_RGB
 * with R G B; COL_DEFAULT_FG for the text's (VT20, VT40). */
static inline uint32_t vt_underline(const struct vt *vt, struct cell c)
{
	return c.ul ? vt->ul_col[c.ul - 1] : COL_DEFAULT_FG;
}
/* The absolute line in row r of the rows shown, and the one in the screen's first
 * row, wherever the view is (VT32): how lines are counted is known here alone. A
 * selection holds its lines so. */
static inline int64_t vt_view_abs(const struct vt *vt, int r)
{
	return (int64_t)vt->scrolled - vt->view + r;
}
static inline int64_t vt_screen_abs(const struct vt *vt)
{
	return (int64_t)vt->scrolled;
}
/* Synchronized output (2026) ends without the program's reset, as by its time
 * (MWT2); whether it was set (VT45) */
static inline bool vt_sync_end(struct vt *vt)
{
	bool was = vt->mode & MODE_SYNC;
	vt->mode &= ~MODE_SYNC;
	return was;
}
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
/* Whether output changed the cells of one of the absolute lines lo to hi of
 * the screen shown since vt_changed_start(), or switched screens (VT38). */
bool vt_changed(const struct vt *vt, int64_t lo, int64_t hi);
/* Whether the screens were switched since vt_changed_start(), also there and
 * back (VT38). */
bool vt_switched(const struct vt *vt);
/* While cb.moved tells a move: whether lines lo to hi, as the move counts
 * them, meet the first to the last line that went in it changed (VT39). */
bool vt_went_changed(const struct vt *vt, int64_t lo, int64_t hi);
/* Nothing changed from here on, on either screen (VT38). */
void vt_changed_start(struct vt *vt);
void vt_mark_all(struct vt *vt);

/* ---- the marks, as what draws takes them (VT33, VT44) ------------------
 * vt.dirty and vt.shift_* are the VT core's. The display and the selection
 * read and change them through these alone, so that what a mark is can
 * change in one place; mwt.c, draw.c and sel.c poison the names, and the
 * compiler holds them to it (CHECK8).
 * Inline: a frame asks for every row, and vt.c's code stays where it is. */

/* Row r of the rows shown is drawn anew with the next picture: for what is
 * drawn there besides its cells, the cursor, the focus, a selection. A row
 * the screen does not have is none (VT44). */
static inline void vt_mark(struct vt *vt, int r)
{
	if (r >= 0 && r < vt->rows)
		vt->dirty[r] = true;
}

/* rows a to b, those of them the screen has (VT44) */
static inline void vt_mark_rows(struct vt *vt, int a, int b)
{
	for (int r = a < 0 ? 0 : a; r <= b && r < vt->rows; r++)
		vt->dirty[r] = true;
}

/* whether row r is marked; one the screen does not have never is (VT44) */
static inline bool vt_marked(const struct vt *vt, int r)
{
	return r >= 0 && r < vt->rows && vt->dirty[r];
}

/* how many of rows a to b are marked (VT44) */
static inline int vt_marked_rows(const struct vt *vt, int a, int b)
{
	int n = 0;
	for (int r = a < 0 ? 0 : a; r <= b && r < vt->rows; r++)
		n += vt->dirty[r];
	return n;
}

/* Row r is in the picture as the screen has it: its mark goes (VT44) */
static inline void vt_drawn(struct vt *vt, int r)
{
	if (r >= 0 && r < vt->rows)
		vt->dirty[r] = false;
}

/* The block the VT core moved since the display last took one (VT33): rows
 * top to bot of the screen up by n. n is 0 for none, and top and bot say
 * nothing then (VT44). */
struct vt_shift {
	int top, bot, n;
};
static inline struct vt_shift vt_shift(const struct vt *vt)
{
	return (struct vt_shift){ vt->shift_top, vt->shift_bot, vt->shift_n };
}

/* The display took the block: it moved its picture by it, or marked its rows
 * to draw them anew. None waits (VT44). */
static inline void vt_shift_taken(struct vt *vt)
{
	vt->shift_n = 0;
}

/* Keys that send an escape sequence or a control byte rather than text. The
 * display side maps its own key codes (xkb keysyms in mwt.c) onto these; the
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
