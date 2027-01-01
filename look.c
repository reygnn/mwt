/* look.c - see look.h */
#include <math.h>

#include "look.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* LOOK1: xterm's cube and grays */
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

uint32_t look_told(uint32_t c, const uint32_t pal[256], const struct look_colors *col) /* LOOK15 */
{
	return c == COL_CURSOR ? col->cursor : look_rgb(c, pal, col);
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
	return !(vt_mode(vt) & MODE_HIDECURSOR) && vt_view(vt) == 0;
}

/* LOOK10: a line is a pixel thick */
#define LINE 1

/* below the baseline, but in the row at the smallest sizes */
int look_underline_y(int ascent, int ch)
{
	int thick = LINE;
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
			 struct look_rect *r)
{
	int t = LINE, y = look_underline_y(ascent, ch);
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
int look_cursor_rects(enum look_cursor shape, int w, int ch, struct look_rect r[4])
{
	int thick = LINE; /* a cell is a pixel at least: a line fits */
	switch (shape) {
	case LOOK_BOX:
		r[0] = (struct look_rect){ 0, 0, w, thick };
		r[1] = (struct look_rect){ 0, ch - thick, w, thick };
		r[2] = (struct look_rect){ 0, 0, thick, ch };
		r[3] = (struct look_rect){ w - thick, 0, thick, ch };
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

/* One 8-bit sRGB channel, linearized; a table, as truecolor text can change
 * colors at every cell. */
static double lin(uint32_t v)
{
	static double table[256];
	static bool built;
	if (!built) {
		for (int i = 0; i < 256; i++) {
			double x = i / 255.0;
			table[i] = x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
		}
		built = true;
	}
	return table[v & 0xff];
}

static double luminance(uint32_t c)
{
	return 0.2126 * lin(c >> 16 & 0xff) + 0.7152 * lin(c >> 8 & 0xff) +
	       0.0722 * lin(c & 0xff);
}

/* either way round (LOOK12) */
double look_contrast(uint32_t a, uint32_t b)
{
	double la = luminance(a), lb = luminance(b);
	return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

/* LOOK13 */
uint32_t look_legible(uint32_t fg, uint32_t bg, const struct look_colors *c)
{
	if (c->min_contrast <= 1 || fg == bg)
		return fg;
	double have = look_contrast(fg, bg);
	if (have >= c->min_contrast)
		return fg;
	double with_fg = look_contrast(c->fg, bg), with_bg = look_contrast(c->bg, bg);
	uint32_t best = with_fg >= with_bg ? c->fg : c->bg;
	return fmax(with_fg, with_bg) > have ? best : fg;
}

/* Below this two colors read as one: white on #e5e5e5 is 1.27 (LOOK14). */
#define CURSOR_MIN_CONTRAST 1.5

uint32_t look_cursor_rgb(uint32_t cursor, uint32_t fg, uint32_t bg, const struct look_colors *c)
{
	if (look_contrast(cursor, bg) >= CURSOR_MIN_CONTRAST)
		return cursor;
	if (look_contrast(fg, bg) >= CURSOR_MIN_CONTRAST)
		return fg;
	uint32_t best = cursor;
	double have = look_contrast(cursor, bg);
	uint32_t cand[3] = { fg, c->fg, c->bg };
	for (int i = 0; i < 3; i++)
		if (look_contrast(cand[i], bg) > have) {
			best = cand[i];
			have = look_contrast(cand[i], bg);
		}
	return best;
}
