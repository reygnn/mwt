/* look.h - what a cell looks like: its colors, the font's style, its lines and
 * the cursor on it, and the contrast of colors, from the VT core's cell and the
 * colors of config.h. No Wayland, no FreeType: draw.c draws what this says, and
 * how the pixels get there is its.
 *
 * The rules, LOOK1 to LOOK14, are in docs/RULES.md 2.10. */
#ifndef MWT_LOOK_H
#define MWT_LOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "box.h"
#include "vt.h"

/* The colors of config.h */
struct look_colors {
	uint32_t fg, bg, cursor, sel_fg, sel_bg; /* 0xrrggbb */
	uint32_t palette[16];                    /* colors 0 to 15 */
	float min_contrast;                      /* <= 1: off */
};

/* The contrast of two colors, 0xrrggbb: 1 to 21 (LOOK12). */
double look_contrast(uint32_t a, uint32_t b);

/* The color to draw text of color fg in on bg: fg made readable (LOOK13). */
uint32_t look_legible(uint32_t fg, uint32_t bg, const struct look_colors *c);

/* The cursor's color on a cell drawn fg on bg (LOOK14). */
uint32_t look_cursor_rgb(uint32_t cursor, uint32_t fg, uint32_t bg, const struct look_colors *c);

/* A color as a program that asks is told it: a cell's, or COL_CURSOR (LOOK15). */
uint32_t look_told(uint32_t c, const uint32_t pal[256], const struct look_colors *col);

/* The 256 colors, from the first sixteen (LOOK1). */
void look_palette(uint32_t pal[256], const uint32_t sixteen[16]);

/* look_rgb(), look_readable() and look_cell() are here, inline: draw_row()
 * asks for each cell twice, and a call into look.c for each took a full
 * screen at 60 Hz 7 % more CPU than the same lines inline. Each
 * file that includes this has its own look_readable() cache. */

/* 0xrrggbb of a cell's color (LOOK2). */
static inline uint32_t look_rgb(uint32_t c, const uint32_t pal[256], const struct look_colors *col)
{
	if (COL_IS_RGB(c))
		return c & 0xffffff;
	if (c == COL_DEFAULT_FG)
		return col->fg;
	if (c == COL_DEFAULT_BG)
		return col->bg;
	return pal[c & 0xff];
}

/* fg mixed into bg by a of 255, each channel rounded down (LOOK6) */
uint32_t look_mix(uint32_t bg, uint32_t fg, unsigned a);

/* how much of the text's color a dim one keeps, of 255 (LOOK6) */
#define DIM_ALPHA 140

/* Whether the cursor is drawn at all (LOOK7). */
bool look_cursor_shown(const struct vt *vt);

enum {
	LOOK_SELECTED = 1 << 0, /* in the selection */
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
	uint32_t ul;              /* and its color (LOOK11) */
	enum look_cursor cursor;
	uint32_t cursor_color;    /* for LOOK_BOX, LOOK_UNDERLINE and LOOK_BAR */
};

/* look_legible() for one cell; neighbors mostly share their colors, so the
 * last answer is kept, for the colors it was asked with */
static inline uint32_t look_readable(uint32_t fg, uint32_t bg, const struct look_colors *col)
{
	static uint32_t last_fg, last_bg, last_tfg, last_tbg, last;
	static float last_min;
	static bool have;
	if (!have || fg != last_fg || bg != last_bg || col->fg != last_tfg ||
	    col->bg != last_tbg || col->min_contrast != last_min) {
		last_fg = fg;
		last_bg = bg;
		last_tfg = col->fg;
		last_tbg = col->bg;
		last_min = col->min_contrast;
		last = look_legible(fg, bg, col);
		have = true;
	}
	return last;
}

/* What a cell looks like: its colors, by the table of RULES.md 2.10, its glyph and
 * its lines (LOOK3 to LOOK9). flags are the LOOK_* bits true of it, shape the
 * cursor's, ul its underline's color as vt_underline() gives it (LOOK11). */
static inline void look_cell(struct look *out, struct cell c, uint32_t ul, unsigned flags,
				     enum cursor_style shape, const uint32_t pal[256],
				     const struct look_colors *col)
{
	bool selected = flags & LOOK_SELECTED, cur = flags & LOOK_CURSOR;
	uint32_t fg = look_rgb(c.fg, pal, col), bg = look_rgb(c.bg, pal, col);
	if (c.attr & ATTR_REVERSE) { /* LOOK3 */
		uint32_t tmp = fg;
		fg = bg;
		bg = tmp;
	}
	if (selected) {
		fg = col->sel_fg;
		bg = col->sel_bg;
	}
	/* LOOK4 */
	out->cursor = LOOK_NONE;
	out->cursor_color = cur ? look_cursor_rgb(col->cursor, fg, bg, col) : 0;
	bool block = cur && (flags & LOOK_FOCUSED) && shape == CURSOR_BLOCK;
	if (block) {
		out->cursor = LOOK_BLOCK;
		fg = bg;
		bg = out->cursor_color;
	} else if (cur) {
		out->cursor = !(flags & LOOK_FOCUSED) ? LOOK_BOX :
			      shape == CURSOR_UNDERLINE ? LOOK_UNDERLINE : LOOK_BAR;
	}
	/* LOOK8 */
	bool hidden = c.attr & ATTR_INVISIBLE;
	out->glyph = c.cp > ' ' && !hidden;
	out->underline = (c.attr & ATTR_UNDERLINE) && !hidden;
	out->strike = (c.attr & ATTR_STRIKE) && !hidden;
	out->ink = out->glyph || out->underline || out->strike;
	out->style = (c.attr & ATTR_BOLD ? 1 : 0) | (c.attr & ATTR_ITALIC ? 2 : 0); /* LOOK9 */
	/* a blank's colors only for its background: no look_readable() for it, which
	 * would evict the one entry between two words */
	if (out->ink && !(flags & LOOK_BG_ONLY)) {
		/* LOOK5 */
		if ((!selected && !box_block(c.cp)) || block)
			fg = look_readable(fg, bg, col);
		if ((c.attr & ATTR_DIM) && !selected && !block) /* LOOK6 */
			fg = look_mix(bg, fg, DIM_ALPHA);
	}
	out->fg = fg;
	out->bg = bg;
	/* LOOK11: its color */
	out->ul_form = ATTR_UL_FORM(c.attr);
	out->ul = fg;
	if (out->underline && ul != COL_DEFAULT_FG && !selected && !block && !(flags & LOOK_BG_ONLY)) {
		out->ul = look_rgb(ul, pal, col);
		if (!box_block(c.cp))
			out->ul = look_legible(out->ul, bg, col);
	}
}

/* Where the lines and the cursor go in a cell of ch pixels whose baseline
 * is ascent pixels down, w pixels wide (one or two cells): LOOK10. */
struct look_rect { int x, y, w, h; };
int look_underline_y(int ascent, int ch);
int look_strike_y(int ascent);
/* The i-th rectangle, from 0 and from the left, of an underline of a form in
 * a cell whose left edge is px pixels from the grid's; false when it has no
 * more (LOOK11). */
bool look_underline_rect(enum ul_form form, int i, int px, int w, int ascent, int ch,
			 struct look_rect *r);
/* The rectangles of a cursor that is not a block, in the cell: their count,
 * up to four (LOOK10). */
int look_cursor_rects(enum look_cursor shape, int w, int ch, struct look_rect r[4]);

#endif
