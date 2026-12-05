/* look.h - what a cell looks like: its colours, its style, its lines and the
 * cursor on it, from the VT core's cell and the colours of rc.h. No Wayland,
 * no FreeType: mwt.c draws what this says (RULES.md 2.10). */
#ifndef MWT_LOOK_H
#define MWT_LOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "rc.h"
#include "vt.h"

/* The 256 colours: the 16 of rc.h, a 6x6x6 cube and 24 greys (LOOK1). */
void look_palette(uint32_t pal[256], const uint32_t sixteen[16]);

/* 0xrrggbb of a cell's colour: a palette index, a default or RGB (LOOK2). */
uint32_t look_rgb(uint32_t c, const uint32_t pal[256], const struct rc_colors *col);

/* fg mixed into bg by a of 255, each channel rounded down (LOOK6) */
uint32_t look_mix(uint32_t bg, uint32_t fg, unsigned a);

/* The VT core's cursor is drawn: shown by DECTCEM, the view at the screen (LOOK7). */
bool look_cursor_shown(const struct vt *vt);

enum {
	LOOK_SELECTED = 1 << 0, /* in the selection */
	LOOK_LINK     = 1 << 1, /* in the URL under the pointer */
	LOOK_CURSOR   = 1 << 2, /* the cursor is on it, and look_cursor_shown() */
	LOOK_FOCUSED  = 1 << 3, /* the window has the keyboard */
	LOOK_BG_ONLY  = 1 << 4, /* only bg is asked for: fg is not made readable */
};

enum look_cursor { LOOK_NONE, LOOK_BLOCK, LOOK_BOX, LOOK_UNDERLINE, LOOK_BAR };

struct look {
	uint32_t fg, bg;          /* 0xrrggbb; fg only where ink is set */
	bool ink;                 /* a glyph or a line is drawn over bg */
	bool glyph;               /* the character is drawn */
	int style;                /* the font's: 1 bold, 2 italic, 3 both */
	bool underline, strike;
	enum ul_form ul_form;     /* where underline is set: the line's form */
	uint32_t ul;              /* and its colour (LOOK11) */
	enum look_cursor cursor;
	uint32_t cursor_color;    /* for LOOK_BOX, LOOK_UNDERLINE and LOOK_BAR */
};

/* A cell with what flags says of it, the cursor in its shape, ul its
 * underline's colour as vt_underline() gives it (LOOK3 to LOOK9, LOOK11). */
void look_cell(struct look *out, struct cell c, uint32_t ul, unsigned flags,
	       enum cursor_style shape, const uint32_t pal[256], const struct rc_colors *col);

/* Where the lines and the cursor go in a cell of ch pixels whose baseline
 * is ascent pixels down, at a scale, w pixels wide (one or two cells). */
struct look_rect { int x, y, w, h; };
int look_thick(int scale);
int look_underline_y(int ascent, int ch, int scale);
int look_strike_y(int ascent);
/* The i-th rectangle, from 0 and from the left, of an underline of a form in
 * a cell whose left edge is px pixels from the grid's; false when it has no
 * more. Dots, dashes and the wave count their pixels from the grid's edge, so
 * they go on from cell to cell (LOOK11). */
bool look_underline_rect(enum ul_form form, int i, int px, int w, int ascent, int ch,
			 int scale, struct look_rect *r);
/* The rectangles of a cursor that is not a block, in the cell: their count,
 * up to four (LOOK10). */
int look_cursor_rects(enum look_cursor shape, int w, int ch, int scale, struct look_rect r[4]);

#endif
