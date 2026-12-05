/* test_look.c - what a cell looks like, without a window: make check */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "look.h"

static int fails, checks;

#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* min_contrast 1: rc_readable() leaves every colour (RC8) */
static struct rc_colors col = { 0xdcdccc, 0x1e1e1e, 0x00ff00, 0x101010, 0xa0a0a0, {
	0x000000, 0xcc6666, 0x8fa86a, 0xd8b45e, 0x6c8fb8, 0xa87cb0, 0x6aa8a0, 0xc8c8c8,
	0x5a5a5a, 0xe08080, 0xa8c88a, 0xf0d080, 0x90b0d8, 0xc89ad0, 0x8ac8c0, 0xf4f4f4 }, 1, "" };
static uint32_t pal[256];

static struct cell cell(uint32_t cp, uint32_t fg, uint32_t bg, uint16_t attr)
{
	return (struct cell){ cp, fg, bg, attr, 0 };
}

/* a cell whose underline has the colour ul, as vt_underline() gives it */
static struct look lookul(struct cell c, uint32_t ul, unsigned flags, enum cursor_style shape)
{
	struct look lk;
	look_cell(&lk, c, ul, flags, shape, pal, &col);
	return lk;
}

static struct look look(struct cell c, unsigned flags, enum cursor_style shape)
{
	return lookul(c, COL_DEFAULT_FG, flags, shape);
}

/* LOOK1 */
static void test_palette(void)
{
	static const uint8_t lv[6] = { 0, 95, 135, 175, 215, 255 };
	for (int i = 0; i < 16; i++)
		CHECK(pal[i] == col.palette[i]);
	for (int r = 0; r < 6; r++)
		for (int g = 0; g < 6; g++)
			for (int b = 0; b < 6; b++)
				CHECK(pal[16 + 36 * r + 6 * g + b] ==
				      ((uint32_t)lv[r] << 16 | (uint32_t)lv[g] << 8 | lv[b]));
	for (int i = 0; i < 24; i++) {
		uint32_t v = 8 + 10 * (uint32_t)i;
		CHECK(pal[232 + i] == (v << 16 | v << 8 | v));
	}
	CHECK(pal[196] == 0xff0000 && pal[231] == 0xffffff && pal[255] == 0xeeeeee);
}

/* LOOK2 */
static void test_rgb(void)
{
	CHECK(look_rgb(COL_DEFAULT_FG, pal, &col) == col.fg);
	CHECK(look_rgb(COL_DEFAULT_BG, pal, &col) == col.bg);
	CHECK(look_rgb(1, pal, &col) == 0xcc6666);
	CHECK(look_rgb(200, pal, &col) == pal[200]);
	CHECK(look_rgb(COL_RGB | 0x123456, pal, &col) == 0x123456);
	CHECK(look_rgb(COL_RGB, pal, &col) == 0);
	struct look lk = look(cell('a', 2, COL_RGB | 0x0a0b0c, 0), 0, CURSOR_BLOCK);
	CHECK(lk.fg == 0x8fa86a && lk.bg == 0x0a0b0c);
}

/* LOOK3 */
static void test_reverse_selection(void)
{
	struct look lk = look(cell('a', 1, 4, ATTR_REVERSE), 0, CURSOR_BLOCK);
	CHECK(lk.fg == 0x6c8fb8 && lk.bg == 0xcc6666);
	lk = look(cell(' ', 1, 4, ATTR_REVERSE), 0, CURSOR_BLOCK);
	CHECK(lk.bg == 0xcc6666);
	lk = look(cell('a', 1, 4, 0), LOOK_SELECTED, CURSOR_BLOCK);
	CHECK(lk.fg == col.sel_fg && lk.bg == col.sel_bg);
	lk = look(cell('a', 1, 4, ATTR_REVERSE), LOOK_SELECTED, CURSOR_BLOCK);
	CHECK(lk.fg == col.sel_fg && lk.bg == col.sel_bg);
}

/* LOOK4 */
static void test_cursor(void)
{
	struct cell c = cell('a', 1, 4, 0);
	struct look lk = look(c, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.cursor == LOOK_BLOCK && lk.bg == 0x00ff00 && lk.fg == 0x6c8fb8);
	CHECK(lk.cursor_color == rc_cursor(col.cursor, 0xcc6666, 0x6c8fb8, &col));
	lk = look(c, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_UNDERLINE);
	CHECK(lk.cursor == LOOK_UNDERLINE && lk.fg == 0xcc6666 && lk.bg == 0x6c8fb8);
	CHECK(lk.cursor_color == 0x00ff00);
	lk = look(c, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BAR);
	CHECK(lk.cursor == LOOK_BAR && lk.bg == 0x6c8fb8);
	for (int s = CURSOR_BLOCK; s <= CURSOR_BAR; s++) {
		lk = look(c, LOOK_CURSOR, (enum cursor_style)s);
		CHECK(lk.cursor == LOOK_BOX && lk.fg == 0xcc6666 && lk.bg == 0x6c8fb8);
	}
	lk = look(c, LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.cursor == LOOK_NONE && lk.bg == 0x6c8fb8);
	/* RC9: on a cell in the cursor's colour, the cell reversed */
	lk = look(cell('a', COL_RGB | 0x202020, COL_RGB | 0x00ff00, 0), LOOK_CURSOR | LOOK_FOCUSED,
		  CURSOR_BLOCK);
	CHECK(lk.bg == 0x202020 && lk.fg == 0x00ff00);
	/* in the selection, from the selection's colours */
	lk = look(c, LOOK_CURSOR | LOOK_FOCUSED | LOOK_SELECTED, CURSOR_BLOCK);
	CHECK(lk.fg == col.sel_bg && lk.bg == 0x00ff00);
}

/* LOOK5: readable, but in the selection and for blocks; under a block cursor
 * always */
static void test_readable(void)
{
	col.min_contrast = 4.5f;
	struct cell dark = cell('a', COL_RGB | 0x303030, COL_RGB | 0x202020, 0);
	uint32_t want = rc_readable(0x303030, 0x202020, &col);
	CHECK(want != 0x303030);
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == want);
	dark.cp = 0x2580;
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == 0x303030);
	dark.cp = 0x259f;
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == 0x303030);
	dark.cp = 0x2500;
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == want);
	col.sel_fg = 0x303030;
	col.sel_bg = 0x202020;
	CHECK(look(dark, LOOK_SELECTED, CURSOR_BLOCK).fg == 0x303030);
	/* a block cursor: the cell's background as text on the cursor's colour,
	 * 2.9 to 1 for this grey on green, made readable */
	col.sel_bg = 0x808080;
	struct look lk = look(dark, LOOK_SELECTED | LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.bg == 0x00ff00 && lk.fg == rc_readable(0x808080, 0x00ff00, &col) &&
	      lk.fg != 0x808080);
	lk = look(cell(0x2580, COL_RGB | 0x101010, COL_RGB | 0x808080, 0),
		  LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.bg == 0x00ff00 && lk.fg == rc_readable(0x808080, 0x00ff00, &col) &&
	      lk.fg != 0x808080);
	col.sel_fg = 0x101010;
	col.sel_bg = 0xa0a0a0;
	/* the colours it was asked with, each time: the same cell once more
	 * after the minimum contrast changed */
	dark.cp = 'a';
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == want);
	col.min_contrast = 1;
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == 0x303030);
}

/* LOOK6 */
static void test_dim(void)
{
	for (unsigned a = 0; a < 256; a += 5)
		for (unsigned v = 0; v < 256; v += 3) {
			uint32_t fg = v << 16 | (255 - v) << 8 | v / 2, bg = (255 - v) << 16 | v << 8 | 77;
			uint32_t want = 0;
			for (int s = 0; s <= 16; s += 8)
				want |= ((fg >> s & 0xff) * a + (bg >> s & 0xff) * (255 - a)) / 255 << s;
			CHECK(look_mix(bg, fg, a) == want);
		}
	struct cell c = cell('a', COL_RGB | 0xffffff, COL_RGB | 0x000000, ATTR_DIM);
	CHECK(look(c, 0, CURSOR_BLOCK).fg == 0x8c8c8c);
	c.fg = COL_RGB | 0xfffffe;
	CHECK(look(c, 0, CURSOR_BLOCK).fg == 0x8c8c8b);
	CHECK(look(c, LOOK_SELECTED, CURSOR_BLOCK).fg == col.sel_fg);
	struct look lk = look(c, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.fg == 0x000000);
	lk = look(c, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BAR);
	CHECK(lk.fg == 0x8c8c8b);
	/* after LOOK5: the readable colour is dimmed */
	col.min_contrast = 4.5f;
	c = cell('a', COL_RGB | 0x303030, COL_RGB | 0x202020, ATTR_DIM);
	CHECK(look(c, 0, CURSOR_BLOCK).fg ==
	      look_mix(0x202020, rc_readable(0x303030, 0x202020, &col), 140));
	col.min_contrast = 1;
}

/* LOOK7 */
static void test_cursor_shown(void)
{
	struct vt vt;
	memset(&vt, 0, sizeof vt);
	CHECK(look_cursor_shown(&vt));
	vt.mode = MODE_HIDECURSOR;
	CHECK(!look_cursor_shown(&vt));
	vt.mode = MODE_AUTOWRAP | MODE_ALTSCREEN;
	CHECK(look_cursor_shown(&vt));
	vt.view = 1;
	CHECK(!look_cursor_shown(&vt));
}

/* LOOK8 and LOOK9 */
static void test_ink(void)
{
	struct look lk = look(cell('!', 1, 4, 0), 0, CURSOR_BLOCK);
	CHECK(lk.glyph && lk.ink && !lk.underline && !lk.strike && lk.style == 0);
	lk = look(cell(' ', 1, 4, 0), 0, CURSOR_BLOCK);
	CHECK(!lk.glyph && !lk.ink);
	lk = look(cell(' ', 1, 4, ATTR_UNDERLINE), 0, CURSOR_BLOCK);
	CHECK(!lk.glyph && lk.ink && lk.underline);
	lk = look(cell(0x4e2d, 1, 4, ATTR_STRIKE), 0, CURSOR_BLOCK);
	CHECK(lk.glyph && lk.strike && !lk.underline);
	lk = look(cell('a', 1, 4, ATTR_INVISIBLE | ATTR_UNDERLINE | ATTR_STRIKE), 0, CURSOR_BLOCK);
	CHECK(!lk.glyph && !lk.ink && !lk.underline && !lk.strike && lk.bg == 0x6c8fb8);
	lk = look(cell('a', 1, 4, ATTR_INVISIBLE), LOOK_CURSOR, CURSOR_BLOCK);
	CHECK(!lk.ink && lk.cursor == LOOK_BOX);
	lk = look(cell('a', 1, 4, ATTR_INVISIBLE), LOOK_LINK, CURSOR_BLOCK);
	CHECK(!lk.underline);
	lk = look(cell('a', 1, 4, 0), LOOK_LINK, CURSOR_BLOCK);
	CHECK(lk.underline && lk.ink);
	lk = look(cell(' ', 1, 4, 0), LOOK_LINK, CURSOR_BLOCK);
	CHECK(lk.underline && lk.ink && !lk.glyph);
	/* style, and no colour from it */
	static const struct { uint16_t attr; int style; } st[] = {
		{ ATTR_BOLD, 1 }, { ATTR_ITALIC, 2 }, { ATTR_BOLD | ATTR_ITALIC, 3 },
		{ ATTR_UNDERLINE, 0 },
	};
	for (size_t i = 0; i < sizeof st / sizeof *st; i++) {
		for (uint32_t fg = 0; fg < 16; fg++) {
			lk = look(cell('a', fg, 4, st[i].attr), 0, CURSOR_BLOCK);
			CHECK(lk.style == st[i].style && lk.fg == pal[fg] && lk.bg == pal[4]);
		}
	}
}

/* LOOK10 */
static void test_geometry(void)
{
	CHECK(look_thick(0) == 1 && look_thick(1) == 1 && look_thick(2) == 2 && look_thick(3) == 3);
	CHECK(look_underline_y(12, 16, 1) == 13);
	CHECK(look_underline_y(24, 32, 2) == 26);
	CHECK(look_underline_y(10, 11, 1) == 10);   /* in the row */
	CHECK(look_underline_y(10, 10, 2) == 8);
	CHECK(look_strike_y(12) == 8 && look_strike_y(13) == 8 && look_strike_y(14) == 9);
	struct look_rect r[4];
	CHECK(look_cursor_rects(LOOK_NONE, 8, 16, 1, r) == 0);
	CHECK(look_cursor_rects(LOOK_BLOCK, 8, 16, 1, r) == 0);
	CHECK(look_cursor_rects(LOOK_UNDERLINE, 8, 16, 1, r) == 1);
	CHECK(r[0].x == 0 && r[0].y == 14 && r[0].w == 8 && r[0].h == 2);
	CHECK(look_cursor_rects(LOOK_UNDERLINE, 16, 32, 2, r) == 1);
	CHECK(r[0].x == 0 && r[0].y == 28 && r[0].w == 16 && r[0].h == 4);
	CHECK(look_cursor_rects(LOOK_BAR, 8, 16, 2, r) == 1);
	CHECK(r[0].x == 0 && r[0].y == 0 && r[0].w == 4 && r[0].h == 16);
	CHECK(look_cursor_rects(LOOK_BOX, 8, 16, 2, r) == 4);
	CHECK(r[0].x == 0 && r[0].y == 0 && r[0].w == 8 && r[0].h == 2);
	CHECK(r[1].x == 0 && r[1].y == 14 && r[1].w == 8 && r[1].h == 2);
	CHECK(r[2].x == 0 && r[2].y == 0 && r[2].w == 2 && r[2].h == 16);
	CHECK(r[3].x == 6 && r[3].y == 0 && r[3].w == 2 && r[3].h == 16);
	/* inside the cell at the smallest sizes */
	for (int w = 1; w <= 4; w++)
		for (int ch = 1; ch <= 4; ch++)
			for (int scale = 1; scale <= 3; scale++)
				for (int s = LOOK_BOX; s <= LOOK_BAR; s++) {
					int n = look_cursor_rects((enum look_cursor)s, w, ch, scale, r);
					CHECK(n > 0);
					for (int i = 0; i < n; i++)
						CHECK(r[i].x >= 0 && r[i].y >= 0 && r[i].w > 0 &&
						      r[i].h > 0 && r[i].x + r[i].w <= w &&
						      r[i].y + r[i].h <= ch);
				}
	for (int ch = 1; ch <= 8; ch++)
		for (int a = 0; a <= ch; a++)
			for (int scale = 1; scale <= 3; scale++) {
				int y = look_underline_y(a, ch, scale), t = look_thick(scale);
				if (ch >= t)
					CHECK(y >= 0 && y + t <= ch);
			}
}

/* a cell with an underline of a form */
static struct cell ucell(uint32_t cp, uint32_t fg, uint32_t bg, uint16_t attr, enum ul_form form)
{
	return cell(cp, fg, bg, attr | ATTR_UNDERLINE | form << ATTR_UL_SHIFT);
}

/* The pixels of an underline in a cell, as look_underline_rect() gives them:
 * ink[y][x] set, each rectangle in the cell, as thick as a line, behind the
 * one before and not over it. The count of rectangles, -1 for a bad one. */
#define UW 96
#define UH 48
static int ul_ink(enum ul_form form, int px, int w, int ascent, int ch, int scale,
		  unsigned char ink[UH][UW])
{
	struct look_rect r;
	int n = 0, last_x1 = 0, last_y = -1;
	memset(ink, 0, UH * UW);
	for (; look_underline_rect(form, n, px, w, ascent, ch, scale, &r); n++) {
		if (n > UW || r.x < 0 || r.w <= 0 || r.x + r.w > w || r.y < 0 || r.h != look_thick(scale) ||
		    r.y + r.h > ch)
			return -1;
		if (form != UL_DOUBLE && n && r.x < last_x1)
			return -1;
		if (form == UL_DOUBLE && n && r.y <= last_y)
			return -1;
		last_x1 = r.x + r.w;
		last_y = r.y;
		for (int y = r.y; y < r.y + r.h; y++)
			for (int x = r.x; x < r.x + r.w; x++)
				ink[y][x]++;
	}
	for (int y = 0; y < UH; y++)
		for (int x = 0; x < UW; x++)
			if (ink[y][x] > 1)
				return -1; /* a pixel twice */
	return n;
}

/* LOOK11: the underline's colour and its forms */
static void test_underline(void)
{
	/* the form is the cell's, a line where it says none */
	for (int f = UL_LINE; f <= UL_DASHED; f++) {
		struct look lk = lookul(ucell('a', 1, 4, 0, f), COL_DEFAULT_FG, 0, CURSOR_BLOCK);
		CHECK(lk.underline && lk.ul_form == (enum ul_form)f && lk.ul == lk.fg && lk.fg == pal[1]);
	}
	/* its colour: a palette entry, or five bits a channel made eight; not the
	 * text's, which stays, and without a colour of its own the text's, dim too */
	struct look lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, 0, CURSOR_BLOCK);
	CHECK(lk.ul == pal[9] && lk.fg == pal[1] && lk.bg == pal[4] && lk.ul_form == UL_CURLY);
	lk = lookul(ucell('a', 1, 4, 0, UL_LINE), 200, 0, CURSOR_BLOCK);
	CHECK(lk.ul == pal[200]);
	lk = lookul(ucell('a', 1, 4, 0, UL_LINE), 0, 0, CURSOR_BLOCK);
	CHECK(lk.ul == pal[0]);
	/* R G B as it is, the lowest bits too */
	lk = lookul(ucell('a', 1, 4, 0, UL_LINE), COL_RGB | 0xff8107, 0, CURSOR_BLOCK);
	CHECK(lk.ul == 0xff8107);
	lk = lookul(ucell('a', 1, 4, 0, UL_LINE), COL_RGB, 0, CURSOR_BLOCK);
	CHECK(lk.ul == 0x000000);
	lk = lookul(ucell('a', 1, 4, 0, UL_LINE), COL_RGB | 0xffffff, 0, CURSOR_BLOCK);
	CHECK(lk.ul == 0xffffff);
	lk = lookul(ucell('a', 1, 4, ATTR_DIM, UL_LINE), COL_DEFAULT_FG, 0, CURSOR_BLOCK);
	CHECK(lk.ul == lk.fg && lk.fg != pal[1]);
	lk = lookul(ucell('a', 1, 4, ATTR_DIM, UL_LINE), 9, 0, CURSOR_BLOCK);
	CHECK(lk.ul == pal[9]); /* dim is the text's */
	/* reverse turns the cell's colours, not the line's */
	lk = lookul(ucell('a', 1, 4, ATTR_REVERSE, UL_LINE), 9, 0, CURSOR_BLOCK);
	CHECK(lk.ul == pal[9] && lk.fg == pal[4] && lk.bg == pal[1]);
	/* a selection and a block cursor take the cell's colours, the line's too */
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_SELECTED, CURSOR_BLOCK);
	CHECK(lk.ul == col.sel_fg && lk.ul == lk.fg && lk.ul_form == UL_CURLY);
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.cursor == LOOK_BLOCK && lk.ul == lk.fg && lk.ul == pal[4]);
	/* a cursor that is no block leaves it its colour */
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BAR);
	CHECK(lk.ul == pal[9]);
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_CURSOR, CURSOR_BLOCK);
	CHECK(lk.cursor == LOOK_BOX && lk.ul == pal[9]);
	/* the URL under the pointer: a line in the text's colour, whatever the cell has */
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_LINK, CURSOR_BLOCK);
	CHECK(lk.underline && lk.ul_form == UL_LINE && lk.ul == lk.fg && lk.fg == pal[1]);
	lk = look(cell('a', 1, 4, 0), LOOK_LINK, CURSOR_BLOCK);
	CHECK(lk.underline && lk.ul_form == UL_LINE && lk.ul == pal[1]);
	/* invisible: no line; only the background asked for: no colour worked out */
	lk = lookul(ucell('a', 1, 4, ATTR_INVISIBLE, UL_CURLY), 9, 0, CURSOR_BLOCK);
	CHECK(!lk.underline && !lk.ink);
	/* readable on the cell as the text is (LOOK5) */
	float was = col.min_contrast;
	col.min_contrast = 4.5f;
	struct cell dark = ucell('a', 7, COL_RGB | 0x202020, 0, UL_LINE);
	uint32_t dim = COL_RGB | 0x313131;
	lk = lookul(dark, dim, 0, CURSOR_BLOCK);
	CHECK(lk.ul == rc_readable(0x313131, 0x202020, &col) && lk.ul != 0x313131);
	lk = lookul(dark, dim, LOOK_BG_ONLY, CURSOR_BLOCK);
	CHECK(lk.ul == pal[7] && lk.bg == 0x202020);
	/* but under a block element, whose colours are both pixels, as it is */
	dark.cp = 0x2580;
	lk = lookul(dark, dim, 0, CURSOR_BLOCK);
	CHECK(lk.ul == 0x313131);
	dark.cp = 0x259f;
	lk = lookul(dark, dim, 0, CURSOR_BLOCK);
	CHECK(lk.ul == 0x313131);
	dark.cp = 0x25a0; /* the first past them is text again */
	lk = lookul(dark, dim, 0, CURSOR_BLOCK);
	CHECK(lk.ul != 0x313131);
	col.min_contrast = was;

	/* the forms, in cells of many sizes: every rectangle in its cell */
	static unsigned char ink[UH][UW], two[UH][UW];
	for (int f = UL_LINE; f <= UL_DASHED; f++)
		for (int scale = 1; scale <= 3; scale++)
			for (int ch = scale; ch <= 40; ch += 3) /* a cell is as high as a line at least */
				for (int a = 0; a <= ch; a += 2)
					for (int w = 1; w <= 31; w += 5)
						for (int px = 0; px <= 4 * w; px += w) {
							int n = ul_ink(f, px, w, a, ch, scale, ink);
							if (n < (f == UL_DASHED || f == UL_DOTTED ? 0 : 1)) { /* a narrow cell may lie in a gap */
								fprintf(stderr, "form %d scale %d ch %d ascent %d w %d px %d: %d\n", f, scale, ch, a, w, px, n);
								CHECK(!"LOOK11");
							}
						}
	/* a line: one rectangle across the cell, where look_underline_y() says */
	struct look_rect r;
	CHECK(look_underline_rect(UL_LINE, 0, 30, 10, 12, 16, 1, &r) && r.x == 0 && r.y == 13 && r.w == 10 && r.h == 1);
	CHECK(!look_underline_rect(UL_LINE, 1, 30, 10, 12, 16, 1, &r));
	CHECK(look_underline_rect(UL_LINE, 0, 0, 20, 24, 32, 2, &r) && r.y == 26 && r.w == 20 && r.h == 2);
	/* double: a second line a line below, both across the cell */
	CHECK(look_underline_rect(UL_DOUBLE, 0, 30, 10, 12, 18, 1, &r) && r.x == 0 && r.y == 13 && r.w == 10 && r.h == 1);
	CHECK(look_underline_rect(UL_DOUBLE, 1, 30, 10, 12, 18, 1, &r) && r.x == 0 && r.y == 15 && r.w == 10 && r.h == 1);
	CHECK(!look_underline_rect(UL_DOUBLE, 2, 30, 10, 12, 18, 1, &r));
	CHECK(look_underline_rect(UL_DOUBLE, 1, 0, 10, 24, 36, 2, &r) && r.y == 30 && r.h == 2);
	/* no room below: both a line higher, the lower one the cell's last */
	CHECK(look_underline_rect(UL_DOUBLE, 0, 0, 10, 12, 15, 1, &r) && r.y == 12);
	CHECK(look_underline_rect(UL_DOUBLE, 1, 0, 10, 12, 15, 1, &r) && r.y == 14);
	/* no room for two: a line */
	CHECK(ul_ink(UL_DOUBLE, 0, 10, 1, 2, 1, ink) == 1 && ul_ink(UL_DOUBLE, 0, 10, 2, 3, 1, ink) == 2);
	CHECK(ul_ink(UL_DOUBLE, 0, 10, 4, 5, 2, ink) == 1);
	/* dotted: every other pixel of the grid, whatever the cell's edge */
	for (int px = 0; px < 40; px += 7) {
		CHECK(ul_ink(UL_DOTTED, px, 9, 12, 16, 1, ink) > 0);
		for (int x = 0; x < 9; x++)
			CHECK(ink[13][x] == ((px + x) % 2 == 0) && !ink[12][x] && !ink[14][x]);
	}
	CHECK(ul_ink(UL_DOTTED, 3, 12, 24, 32, 2, ink) > 0);
	for (int x = 0; x < 12; x++)
		CHECK(ink[26][x] == ((3 + x) / 2 % 2 == 0) && ink[27][x] == ink[26][x] && !ink[28][x] && !ink[25][x]);
	/* dashed: four on, four off */
	for (int px = 0; px < 40; px += 5) {
		CHECK(ul_ink(UL_DASHED, px, 11, 12, 16, 1, ink) >= 0);
		for (int x = 0; x < 11; x++)
			CHECK(ink[13][x] == ((px + x) % 8 < 4));
	}
	CHECK(ul_ink(UL_DASHED, 4, 4, 12, 16, 1, ink) == 0); /* a cell in the gap has none */
	CHECK(ul_ink(UL_DASHED, 0, 20, 24, 32, 2, ink) == 2);
	for (int x = 0; x < 20; x++)
		CHECK(ink[26][x] == (x % 16 < 8) && ink[27][x] == ink[26][x]);
	/* curly: down two steps and up again, three lines high */
	for (int px = 0; px < 40; px += 3) {
		CHECK(ul_ink(UL_CURLY, px, 10, 12, 18, 1, ink) == 10);
		for (int x = 0; x < 10; x++) {
			int row = (int[]){ 0, 1, 2, 1 }[(px + x) % 4];
			for (int y = 12; y < 18; y++)
				CHECK(ink[y][x] == (y == 13 + row));
		}
	}
	CHECK(ul_ink(UL_CURLY, 0, 16, 24, 36, 2, ink) == 8);
	for (int x = 0; x < 16; x++) {
		int row = (int[]){ 0, 1, 2, 1 }[x / 2 % 4];
		for (int y = 24; y < 36; y++)
			CHECK(ink[y][x] == (y >= 26 + 2 * row && y < 28 + 2 * row));
	}
	/* no room below: higher, its last line the cell's last; none for three lines: a line */
	CHECK(ul_ink(UL_CURLY, 0, 8, 12, 15, 1, ink) == 8 && ink[12][0] && ink[14][2] && !ink[11][0]);
	CHECK(ul_ink(UL_CURLY, 0, 8, 1, 2, 1, ink) == 1 && ink[1][0] && ink[1][7]);
	CHECK(ul_ink(UL_CURLY, 0, 8, 4, 5, 2, ink) == 1);
	/* from cell to cell: two cells side by side show what one of both widths shows */
	for (int f = UL_LINE; f <= UL_DASHED; f++)
		for (int scale = 1; scale <= 3; scale++)
			for (int w = 5; w <= 23; w += 3)
				for (int col0 = 0; col0 < 9; col0++) {
					int px = col0 * w;
					CHECK(ul_ink(f, px, 2 * w, 20, 30, scale, two) >= 0);
					CHECK(ul_ink(f, px, w, 20, 30, scale, ink) >= 0);
					bool same = true;
					for (int y = 0; y < 30; y++)
						for (int x = 0; x < w; x++)
							same &= !ink[y][x] == !two[y][x];
					CHECK(ul_ink(f, px + w, w, 20, 30, scale, ink) >= 0);
					for (int y = 0; y < 30; y++)
						for (int x = 0; x < w; x++)
							same &= !ink[y][x] == !two[y][x + w];
					CHECK(same);
				}
	/* nothing for a cell without width, a piece below 0 or left of the grid */
	CHECK(!look_underline_rect(UL_LINE, 0, 0, 0, 12, 16, 1, &r) && !look_underline_rect(UL_LINE, -1, 0, 8, 12, 16, 1, &r));
	CHECK(!look_underline_rect(UL_CURLY, 0, -4, 8, 12, 16, 1, &r));
}

int main(void)
{
	look_palette(pal, col.palette);
	test_palette();
	test_rgb();
	test_reverse_selection();
	test_cursor();
	test_readable();
	test_dim();
	test_cursor_shown();
	test_ink();
	test_geometry();
	test_underline();
	printf("test_look: %d/%d checks passed\n", checks - fails, checks);
	return fails != 0;
}
