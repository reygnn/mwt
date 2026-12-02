/* look.c - what a cell looks like (RULES.md 2.10) */
#include "look.h"

#include "box.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* how much of the text's colour a dim one keeps, of 255 (LOOK6) */
#define DIM_ALPHA 140

/* LOOK1: xterm's cube and greys */
void look_palette(uint32_t pal[256], const uint32_t sixteen[16])
{
	static const uint8_t lv[6] = { 0, 95, 135, 175, 215, 255 };
	for (int i = 0; i < 16; i++)
		pal[i] = sixteen[i];
	for (int i = 0; i < 216; i++)
		pal[16 + i] = (uint32_t)lv[i / 36] << 16 | lv[i / 6 % 6] << 8 | lv[i % 6];
	for (int i = 0; i < 24; i++) {
		uint32_t v = 8 + i * 10;
		pal[232 + i] = v << 16 | v << 8 | v;
	}
}

uint32_t look_rgb(uint32_t c, const uint32_t pal[256], const struct rc_colors *col) /* LOOK2 */
{
	if (COL_IS_RGB(c))
		return c & 0xffffff;
	if (c == COL_DEFAULT_FG)
		return col->fg;
	if (c == COL_DEFAULT_BG)
		return col->bg;
	return pal[c & 0xff];
}

uint32_t look_mix(uint32_t bg, uint32_t fg, unsigned a) /* LOOK6 */
{
	uint32_t out = 0;
	for (int s = 0; s <= 16; s += 8) {
		uint32_t f = fg >> s & 0xff, b = bg >> s & 0xff;
		out |= (f * a + b * (255 - a)) / 255 << s;
	}
	return out;
}

bool look_cursor_shown(const struct vt *vt) /* LOOK7 */
{
	return !(vt->mode & MODE_HIDECURSOR) && vt->view == 0;
}

/* rc_readable() for one cell; neighbours mostly share their colours, so the
 * last answer is kept, for the colours it was asked with */
static uint32_t readable(uint32_t fg, uint32_t bg, const struct rc_colors *col)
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
		last = rc_readable(fg, bg, col);
		have = true;
	}
	return last;
}

void look_cell(struct look *out, struct cell c, unsigned flags, enum cursor_style shape,
	       const uint32_t pal[256], const struct rc_colors *col)
{
	bool selected = flags & LOOK_SELECTED, cur = flags & LOOK_CURSOR;
	if (flags & LOOK_LINK) /* the URL under the pointer (LOOK9) */
		c.attr |= ATTR_UNDERLINE;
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
	/* LOOK4: one that stands out from the cell (RC9) */
	out->cursor = LOOK_NONE;
	out->cursor_color = cur ? rc_cursor(col->cursor, fg, bg, col) : 0;
	bool block = cur && (flags & LOOK_FOCUSED) && shape == CURSOR_BLOCK;
	if (block) {
		out->cursor = LOOK_BLOCK;
		fg = bg;
		bg = out->cursor_color;
	} else if (cur) {
		out->cursor = !(flags & LOOK_FOCUSED) ? LOOK_BOX :
			      shape == CURSOR_UNDERLINE ? LOOK_UNDERLINE : LOOK_BAR;
	}
	/* LOOK8: invisible hides the lines too, as xterm: hidden input fields */
	bool hidden = c.attr & ATTR_INVISIBLE;
	out->glyph = c.cp > ' ' && !hidden;
	out->underline = (c.attr & ATTR_UNDERLINE) && !hidden;
	out->strike = (c.attr & ATTR_STRIKE) && !hidden;
	out->ink = out->glyph || out->underline || out->strike;
	out->style = (c.attr & ATTR_BOLD ? 1 : 0) | (c.attr & ATTR_ITALIC ? 2 : 0); /* LOOK9 */
	/* a blank's colours only for its background: no readable() for it, which
	 * would evict the one entry between two words */
	if (out->ink && !(flags & LOOK_BG_ONLY)) {
		/* LOOK5: blocks as they are: in pixel art from ▀ and ▄ both colours
		 * are pixels, and a readable one would be a wrong one */
		if ((!selected && !box_block(c.cp)) || block)
			fg = readable(fg, bg, col);
		if ((c.attr & ATTR_DIM) && !selected && !block)
			fg = look_mix(bg, fg, DIM_ALPHA);
	}
	out->fg = fg;
	out->bg = bg;
}

/* LOOK10: a line is as thick as a pixel of the scale */
int look_thick(int scale)
{
	return MAX(1, scale);
}

/* below the baseline, but in the row at the smallest sizes */
int look_underline_y(int ascent, int ch, int scale)
{
	int thick = look_thick(scale);
	return MIN(ascent + thick, ch - thick);
}

int look_strike_y(int ascent)
{
	return ascent * 2 / 3;
}

/* inside its cell at the smallest sizes too: the glyph of the next cell would
 * draw over what leaned into it, and the row above is drawn already */
int look_cursor_rects(enum look_cursor shape, int w, int ch, int scale, struct look_rect r[4])
{
	int thick = look_thick(scale), tx = MIN(thick, w), ty = MIN(thick, ch);
	switch (shape) {
	case LOOK_BOX:
		r[0] = (struct look_rect){ 0, 0, w, ty };
		r[1] = (struct look_rect){ 0, ch - ty, w, ty };
		r[2] = (struct look_rect){ 0, 0, tx, ch };
		r[3] = (struct look_rect){ w - tx, 0, tx, ch };
		return 4;
	case LOOK_UNDERLINE: {
		int h = MIN(2 * thick, ch);
		r[0] = (struct look_rect){ 0, ch - h, w, h };
		return 1;
	}
	case LOOK_BAR:
		r[0] = (struct look_rect){ 0, 0, MIN(2 * thick, w), ch };
		return 1;
	default:
		return 0;
	}
}
