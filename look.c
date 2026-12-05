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

/* LOOK11: the underline's colour as a cell keeps it (VT20), five bits a
 * channel made eight by their highest bits again */
static uint32_t ul_rgb(uint16_t ul, const uint32_t pal[256])
{
	if (!(ul & UL_RGB))
		return pal[ul & 0xff];
	uint32_t r = ul >> 10 & 31, g = ul >> 5 & 31, b = ul & 31;
	return (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}

void look_cell(struct look *out, struct cell c, unsigned flags, enum cursor_style shape,
	       const uint32_t pal[256], const struct rc_colors *col)
{
	bool selected = flags & LOOK_SELECTED, cur = flags & LOOK_CURSOR;
	if (flags & LOOK_LINK) { /* the URL under the pointer: a line as the text (LOOK9, LOOK11) */
		c.attr = (c.attr & ~ATTR_UL_MASK) | ATTR_UNDERLINE;
		c.ul = 0;
	}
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
	/* LOOK11: its own colour, readable on the cell as the text is (LOOK5),
	 * so not under a block element; the text's in a selection and under a
	 * block cursor, which take the cell's colours; dim (LOOK6) is the text's */
	out->ul_form = ATTR_UL_FORM(c.attr);
	out->ul = fg;
	if (out->underline && c.ul && !selected && !block && !(flags & LOOK_BG_ONLY)) {
		out->ul = ul_rgb(c.ul, pal);
		if (!box_block(c.cp))
			out->ul = rc_readable(out->ul, bg, col);
	}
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

/* LOOK11: the i-th piece in the cell of a row of pieces on pixels long, off
 * pixels apart, counted from the grid's edge */
static bool piece(int i, int px, int w, int on, int off, int *x, int *len)
{
	int period = on + off, k = px / period;
	if (k * period + on <= px) /* the first one ends before the cell */
		k++;
	int start = (k + i) * period;
	if (start >= px + w)
		return false;
	int x0 = MAX(start, px), x1 = MIN(start + on, px + w);
	*x = x0 - px;
	*len = x1 - x0;
	return true;
}

bool look_underline_rect(enum ul_form form, int i, int px, int w, int ascent, int ch,
			 int scale, struct look_rect *r)
{
	int t = look_thick(scale), y = look_underline_y(ascent, ch, scale);
	int x = 0, len = w;
	if (i < 0 || w <= 0 || px < 0)
		return false;
	switch (form) {
	case UL_DOUBLE: {
		/* a line apart, the lower one in the cell */
		int y2 = MIN(y + 2 * t, ch - t), y1 = y2 - 2 * t;
		if (y1 < 0)
			break;
		if (i > 1)
			return false;
		*r = (struct look_rect){ 0, i ? y2 : y1, w, t };
		return true;
	}
	case UL_DOTTED: /* squares a square apart */
		if (!piece(i, px, w, t, t, &x, &len))
			return false;
		*r = (struct look_rect){ x, y, len, t };
		return true;
	case UL_DASHED: /* four squares long, four apart */
		if (!piece(i, px, w, 4 * t, 4 * t, &x, &len))
			return false;
		*r = (struct look_rect){ x, y, len, t };
		return true;
	case UL_CURLY: {
		/* squares down two steps and up again, three lines high, in the cell */
		static const int step[4] = { 0, 1, 2, 1 };
		int top = MIN(y, ch - 3 * t);
		if (top < 0)
			break;
		if (!piece(i, px, w, t, 0, &x, &len))
			return false;
		*r = (struct look_rect){ x, top + step[(px + x) / t & 3] * t, len, t };
		return true;
	}
	default:
		break;
	}
	/* UL_LINE, and what has no room for its form */
	if (i)
		return false;
	*r = (struct look_rect){ 0, y, w, t };
	return true;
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
