/* look.h - what a cell looks like: its colors, the font's style, its lines and
 * the cursor on it, and the contrast of colors, from the VT core's cell and the
 * colors of config.h. No Wayland, no FreeType: draw.c draws what this says, and
 * how the pixels get there is its.
 *
 * The rules of look.c are here, LOOK1 to LOOK14 (RULES.md 1.2). */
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

/* LOOK12. The contrast of two colors (0xrrggbb) is WCAG's ratio, 1 to 21, the
 * same either way round. */
double look_contrast(uint32_t a, uint32_t b);

/* The color to draw text of color fg in on bg.
 *
 * LOOK13. Text is drawn in its own color, or, where its contrast to its
 * background is below config.h's min_contrast, in the theme's foreground or
 * background, whichever stands out more, and only if that is better. Text in its
 * background's color is left alone.
 *
 * That hides text on purpose. */
uint32_t look_legible(uint32_t fg, uint32_t bg, const struct look_colors *c);

/* The cursor's color on a cell drawn fg on bg.
 *
 * LOOK14. The cursor on a cell is drawn in the cursor's color; where that hardly
 * stands out from the cell's background (a contrast below 1.5), in the cell's
 * foreground; where that does not either, in whichever stands out most of the
 * cursor's color, the cell's foreground and the theme's foreground and
 * background.
 *
 * It hardly stands out on a reverse cell with the cursor in the foreground's
 * color, say. In the cell's foreground the cell is reversed, as xterm draws it. */
uint32_t look_cursor_rgb(uint32_t cursor, uint32_t fg, uint32_t bg, const struct look_colors *c);

/* LOOK1. The palette: colors 0 to 15 are those of config.h, 16 to 231 the cube
 * 16 + 36 r + 6 g + b with the levels 0, 95, 135, 175, 215 and 255, 232 to 255
 * the grays 8 + 10 i. */
void look_palette(uint32_t pal[256], const uint32_t sixteen[16]);

/* look_rgb(), look_readable() and look_cell() are here, inline: draw_row()
 * asks for each cell twice, and a call into look.c for each took a full
 * screen at 60 Hz 7 % more CPU than the same lines inline in mwt.c. Each
 * file that includes this has its own look_readable() cache. */

/* 0xrrggbb of a cell's color.
 *
 * LOOK2. A cell's color is the palette's, the default foreground or background,
 * or the RGB color SGR gave (VT19, VT20). */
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

/* LOOK7. The cursor is drawn where DECTCEM shows it and the view is at the
 * screen. */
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

/* A cell with what flags says of it, the cursor in its shape, ul its
 * underline's color as vt_underline() gives it (LOOK11).
 *
 * LOOK3. Reverse swaps a cell's two colors. In the selection a cell takes the
 * selection's two colors instead, reverse or not.
 *
 * LOOK4. The cursor on a cell is in the color LOOK14 gives. With the keyboard
 * and the shape a block, the cell is drawn in that color and its text in the
 * cell's background. With the keyboard and another shape it is an underline or a
 * bar over the cell; without the keyboard a box around it, whatever the shape.
 *
 * LOOK5. Text is drawn in the color LOOK13 makes readable on its background, but
 * in the selection and for the block elements U+2580 to U+259F, whose two colors
 * are both pixels; under a block cursor always.
 *
 * LOOK6. Dim text is its color mixed into the background, 140 of 255, each
 * channel rounded down; after LOOK5, and neither in the selection nor under a
 * block cursor.
 *
 * LOOK8. A glyph is drawn for a character above U+0020. Invisible draws neither
 * the glyph nor the lines: only the background, and the cursor.
 *
 * Without the lines as in xterm: programs hide input fields so.
 *
 * LOOK9. Bold and italic choose the font's style; neither changes a color.
 * Underline and crossed out draw a line across the cell, the underline in its
 * form (LOOK11). */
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
 * is ascent pixels down, w pixels wide (one or two cells).
 *
 * LOOK10. A line is a pixel thick. The underline lies a line below the baseline,
 * and in the row at the smallest sizes; the crossed-out line two thirds of the
 * way down to the baseline. A box cursor is a frame of one line, an underline
 * cursor two lines at the bottom of the cell, a bar two lines at its left; each
 * inside the cell. */
struct look_rect { int x, y, w, h; };
int look_underline_y(int ascent, int ch);
int look_strike_y(int ascent);
/* The i-th rectangle, from 0 and from the left, of an underline of a form in
 * a cell whose left edge is px pixels from the grid's; false when it has no
 * more.
 *
 * LOOK11. An underline has the form its cell says (VT19): a line; two lines a
 * line apart; a wave of squares as wide as a line is thick, down two steps and up
 * again, three lines high; dots, such squares a square apart; dashes, four
 * squares long and four apart. Dots, dashes and the wave count their pixels from
 * the grid's left edge, so they go on evenly from cell to cell. Each stays in its
 * cell: the double line and the wave lie higher where the cell has no room below,
 * and are a line where it has none for them at all. Its color is the cell's
 * (VT20, VT40), a palette entry as the palette has it now, and readable on the
 * cell as the text is (LOOK5): not under the block elements U+2580 to U+259F.
 * Without one it is the text's, dim too (LOOK6), and so it is in a selection and
 * under a block cursor, which take the cell's colors. Dim leaves a color of its
 * own as it is. Reverse does not turn it, as in kitty. */
bool look_underline_rect(enum ul_form form, int i, int px, int w, int ascent, int ch,
			 struct look_rect *r);
/* The rectangles of a cursor that is not a block, in the cell: their count,
 * up to four (LOOK10). */
int look_cursor_rects(enum look_cursor shape, int w, int ch, struct look_rect r[4]);

#endif
