/* vt_priv.h - what the VT core keeps: its rows, its history, its parser. For
 * vt.c and the tests that look inside; every other module has the functions of
 * vt.h (RULES.md CHECK8) */
#ifndef VT_PRIV_H
#define VT_PRIV_H

#include "vt.h"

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

struct vt_cursor {
	int x, y;
	bool wrapnext;
	struct cell tmpl;     /* attributes for newly written cells */
	int charset[2];       /* G0, G1: 0 = ASCII, 1 = DEC special graphics */
	int gl;               /* which of G0/G1 is active */
	bool origin;
};

#define VT_MAX_PARAMS 24

struct vt {
	int cols, rows;
	struct row **line;        /* current screen (points to pri or alt) */
	struct row **pri, **alt;
	/* The marks, which what draws takes through vt_mark() and the functions
	 * after it (VT44) */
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
	/* the lines held, vt_hold(): a scroll of others is not told (VT39). At
	 * the end, where they move none of the fields a write uses all the time. */
	int64_t hold_lo, hold_hi;
	/* the first and last line, as the move told last counts them, of the rows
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
	bool work_stop;           /* and after much work (VT50) */
	bool work_stopped;        /* it did, for worked */
	int64_t worked;           /* cells written in blocks since the last such stop
	                             or the start of a read (VT50) */
	bool sync_off;            /* no 2026: a set takes nothing, DECRQM says 4
	                             (VT21, VT23) */
};

/* Whether the n bytes at s, which follow a reset of 2026, hold a newer whole
 * picture: vt_write() does not stop at the one that ended then (VT49) */
bool sync_newer(const char *s, size_t n);

#endif
