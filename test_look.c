/* test_look.c - what a cell looks like, without a window: make check */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "look.h"

static int fails, checks;

#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* min_contrast 1: look_legible() leaves every color (LOOK13) */
static struct look_colors col = { 0xdcdccc, 0x1e1e1e, 0x00ff00, 0x101010, 0xa0a0a0, {
	0x000000, 0xcc6666, 0x8fa86a, 0xd8b45e, 0x6c8fb8, 0xa87cb0, 0x6aa8a0, 0xc8c8c8,
	0x5a5a5a, 0xe08080, 0xa8c88a, 0xf0d080, 0x90b0d8, 0xc89ad0, 0x8ac8c0, 0xf4f4f4 }, 1 };
static uint32_t pal[256];

static struct cell cell(uint32_t cp, uint32_t fg, uint32_t bg, uint16_t attr)
{
	return (struct cell){ cp, fg, bg, attr, 0 };
}

/* a cell whose underline has the color ul, as vt_underline() gives it */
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
	/* from sixteen colors with nothing behind them */
	uint32_t sixteen[16], again[256];
	memcpy(sixteen, col.palette, sizeof sixteen);
	look_palette(again, sixteen);
	CHECK(!memcmp(again, pal, sizeof again));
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
	/* LOOK15 */
	CHECK(col.cursor != col.fg && col.cursor != col.bg);
	CHECK(look_told(COL_CURSOR, pal, &col) == col.cursor);
	CHECK(look_told(COL_DEFAULT_FG, pal, &col) == col.fg);
	CHECK(look_told(COL_DEFAULT_BG, pal, &col) == col.bg);
	CHECK(look_told(1, pal, &col) == 0xcc6666 && look_told(200, pal, &col) == pal[200]);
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
	CHECK(lk.cursor_color == look_cursor_rgb(col.cursor, 0xcc6666, 0x6c8fb8, &col));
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
	/* LOOK14: on a cell in the cursor's color, the cell reversed */
	lk = look(cell('a', COL_RGB | 0x202020, COL_RGB | 0x00ff00, 0), LOOK_CURSOR | LOOK_FOCUSED,
		  CURSOR_BLOCK);
	CHECK(lk.bg == 0x202020 && lk.fg == 0x00ff00);
	/* in the selection, from the selection's colors */
	lk = look(c, LOOK_CURSOR | LOOK_FOCUSED | LOOK_SELECTED, CURSOR_BLOCK);
	CHECK(lk.fg == col.sel_bg && lk.bg == 0x00ff00);
}

/* LOOK5: readable, but in the selection and for blocks; under a block cursor
 * always */
static void test_readable(void)
{
	col.min_contrast = 4.5f;
	struct cell dark = cell('a', COL_RGB | 0x303030, COL_RGB | 0x202020, 0);
	uint32_t want = look_legible(0x303030, 0x202020, &col);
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
	/* a block cursor: the cell's background as text on the cursor's color,
	 * 2.9 to 1 for this gray on green, made readable */
	col.sel_bg = 0x808080;
	struct look lk = look(dark, LOOK_SELECTED | LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.bg == 0x00ff00 && lk.fg == look_legible(0x808080, 0x00ff00, &col) &&
	      lk.fg != 0x808080);
	lk = look(cell(0x2580, COL_RGB | 0x101010, COL_RGB | 0x808080, 0),
		  LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.bg == 0x00ff00 && lk.fg == look_legible(0x808080, 0x00ff00, &col) &&
	      lk.fg != 0x808080);
	col.sel_fg = 0x101010;
	col.sel_bg = 0xa0a0a0;
	/* the colors it was asked with, each time: the same cell once more
	 * after the minimum contrast changed */
	dark.cp = 'a';
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == want);
	col.min_contrast = 1;
	CHECK(look(dark, 0, CURSOR_BLOCK).fg == 0x303030);
	/* and after each other color alone changed: the text's, the one behind
	 * it, the theme's two */
	struct look_colors c = { .fg = 0xdcdccc, .bg = 0x1e1e1e, .min_contrast = 4.5f };
	CHECK(look_readable(0x303030, 0x202020, &c) == 0xdcdccc);
	CHECK(look_readable(0xe0e0e0, 0x202020, &c) == 0xe0e0e0);
	CHECK(look_readable(0xe0e0e0, 0xffffff, &c) == 0x1e1e1e);
	c.bg = 0x000000;
	CHECK(look_readable(0xe0e0e0, 0xffffff, &c) == 0x000000);
	CHECK(look_readable(0x303030, 0x202020, &c) == 0xdcdccc);
	c.fg = 0xffffff;
	CHECK(look_readable(0x303030, 0x202020, &c) == 0xffffff);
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
	/* after LOOK5: the readable color is dimmed */
	col.min_contrast = 4.5f;
	c = cell('a', COL_RGB | 0x303030, COL_RGB | 0x202020, ATTR_DIM);
	CHECK(look(c, 0, CURSOR_BLOCK).fg ==
	      look_mix(0x202020, look_legible(0x303030, 0x202020, &col), 140));
	col.min_contrast = 1;
}

/* LOOK7 */
static void test_cursor_shown(void)
{
	struct vt *vt = vt_new(10, 2, 5, &(struct vt_callbacks){ 0 });
	CHECK(vt);
	if (!vt)
		return;
	CHECK(look_cursor_shown(vt));
	vt_write(vt, "\033[?25l", 6);
	CHECK(!look_cursor_shown(vt));
	vt_write(vt, "\033[?25h\033[?1049h", 14);
	CHECK(look_cursor_shown(vt));
	vt_write(vt, "\033[?1049l\n\n\n", 11);
	CHECK(look_cursor_shown(vt));
	vt_scroll_view(vt, 1);
	CHECK(!look_cursor_shown(vt));
	vt_free(vt);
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
	/* style, and no color from it */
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
	CHECK(look_underline_y(12, 16) == 13);
	CHECK(look_underline_y(10, 11) == 10);   /* in the row */
	CHECK(look_underline_y(10, 10) == 9);
	CHECK(look_strike_y(12) == 8 && look_strike_y(13) == 8 && look_strike_y(14) == 9);
	struct look_rect r[4];
	CHECK(look_cursor_rects(LOOK_NONE, 8, 16, r) == 0);
	CHECK(look_cursor_rects(LOOK_BLOCK, 8, 16, r) == 0);
	CHECK(look_cursor_rects(LOOK_UNDERLINE, 8, 16, r) == 1);
	CHECK(r[0].x == 0 && r[0].y == 14 && r[0].w == 8 && r[0].h == 2);
	CHECK(look_cursor_rects(LOOK_BAR, 8, 16, r) == 1);
	CHECK(r[0].x == 0 && r[0].y == 0 && r[0].w == 2 && r[0].h == 16);
	CHECK(look_cursor_rects(LOOK_BOX, 8, 16, r) == 4);
	CHECK(r[0].x == 0 && r[0].y == 0 && r[0].w == 8 && r[0].h == 1);
	CHECK(r[1].x == 0 && r[1].y == 15 && r[1].w == 8 && r[1].h == 1);
	CHECK(r[2].x == 0 && r[2].y == 0 && r[2].w == 1 && r[2].h == 16);
	CHECK(r[3].x == 7 && r[3].y == 0 && r[3].w == 1 && r[3].h == 16);
	/* inside the cell at the smallest sizes */
	for (int w = 1; w <= 4; w++)
		for (int ch = 1; ch <= 4; ch++)
			for (int s = LOOK_BOX; s <= LOOK_BAR; s++) {
				int n = look_cursor_rects((enum look_cursor)s, w, ch, r);
				CHECK(n > 0);
				for (int i = 0; i < n; i++)
					CHECK(r[i].x >= 0 && r[i].y >= 0 && r[i].w > 0 &&
					      r[i].h > 0 && r[i].x + r[i].w <= w &&
					      r[i].y + r[i].h <= ch);
			}
	for (int ch = 1; ch <= 8; ch++)
		for (int a = 0; a <= ch; a++) {
			int y = look_underline_y(a, ch);
			CHECK(y >= 0 && y + 1 <= ch);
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
static int ul_ink(enum ul_form form, int px, int w, int ascent, int ch,
		  unsigned char ink[UH][UW])
{
	struct look_rect r;
	int n = 0, last_x1 = 0, last_y = -1;
	memset(ink, 0, UH * UW);
	for (; look_underline_rect(form, n, px, w, ascent, ch, &r); n++) {
		if (n > UW || r.x < 0 || r.w <= 0 || r.x + r.w > w || r.y < 0 || r.h != 1 ||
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

/* LOOK11: the underline's color and its forms */
static void test_underline(void)
{
	/* the form is the cell's, a line where it says none */
	for (int f = UL_LINE; f <= UL_DASHED; f++) {
		struct look lk = lookul(ucell('a', 1, 4, 0, f), COL_DEFAULT_FG, 0, CURSOR_BLOCK);
		CHECK(lk.underline && lk.ul_form == (enum ul_form)f && lk.ul == lk.fg && lk.fg == pal[1]);
	}
	/* its color: a palette entry, or five bits a channel made eight; not the
	 * text's, which stays, and without a color of its own the text's, dim too */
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
	/* reverse turns the cell's colors, not the line's */
	lk = lookul(ucell('a', 1, 4, ATTR_REVERSE, UL_LINE), 9, 0, CURSOR_BLOCK);
	CHECK(lk.ul == pal[9] && lk.fg == pal[4] && lk.bg == pal[1]);
	/* a selection and a block cursor take the cell's colors, the line's too */
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_SELECTED, CURSOR_BLOCK);
	CHECK(lk.ul == col.sel_fg && lk.ul == lk.fg && lk.ul_form == UL_CURLY);
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BLOCK);
	CHECK(lk.cursor == LOOK_BLOCK && lk.ul == lk.fg && lk.ul == pal[4]);
	/* a cursor that is no block leaves it its color */
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_CURSOR | LOOK_FOCUSED, CURSOR_BAR);
	CHECK(lk.ul == pal[9]);
	lk = lookul(ucell('a', 1, 4, 0, UL_CURLY), 9, LOOK_CURSOR, CURSOR_BLOCK);
	CHECK(lk.cursor == LOOK_BOX && lk.ul == pal[9]);
	/* invisible: no line; only the background asked for: no color worked out */
	lk = lookul(ucell('a', 1, 4, ATTR_INVISIBLE, UL_CURLY), 9, 0, CURSOR_BLOCK);
	CHECK(!lk.underline && !lk.ink);
	/* readable on the cell as the text is (LOOK5) */
	float was = col.min_contrast;
	col.min_contrast = 4.5f;
	struct cell dark = ucell('a', 7, COL_RGB | 0x202020, 0, UL_LINE);
	uint32_t dim = COL_RGB | 0x313131;
	lk = lookul(dark, dim, 0, CURSOR_BLOCK);
	CHECK(lk.ul == look_legible(0x313131, 0x202020, &col) && lk.ul != 0x313131);
	lk = lookul(dark, dim, LOOK_BG_ONLY, CURSOR_BLOCK);
	CHECK(lk.ul == pal[7] && lk.bg == 0x202020);
	/* but under a block element, whose colors are both pixels, as it is */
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
		for (int ch = 1; ch <= 40; ch += 3)
			for (int a = 0; a <= ch; a += 2)
				for (int w = 1; w <= 31; w += 5)
					for (int px = 0; px <= 4 * w; px += w) {
						int n = ul_ink(f, px, w, a, ch, ink);
						if (n < (f == UL_DASHED || f == UL_DOTTED ? 0 : 1)) { /* a narrow cell may lie in a gap */
							fprintf(stderr, "form %d ch %d ascent %d w %d px %d: %d\n", f, ch, a, w, px, n);
							CHECK(!"LOOK11");
						}
					}
	/* a line: one rectangle across the cell, where look_underline_y() says */
	struct look_rect r;
	CHECK(look_underline_rect(UL_LINE, 0, 30, 10, 12, 16, &r) && r.x == 0 && r.y == 13 && r.w == 10 && r.h == 1);
	CHECK(!look_underline_rect(UL_LINE, 1, 30, 10, 12, 16, &r));
	/* double: a second line a line below, both across the cell */
	CHECK(look_underline_rect(UL_DOUBLE, 0, 30, 10, 12, 18, &r) && r.x == 0 && r.y == 13 && r.w == 10 && r.h == 1);
	CHECK(look_underline_rect(UL_DOUBLE, 1, 30, 10, 12, 18, &r) && r.x == 0 && r.y == 15 && r.w == 10 && r.h == 1);
	CHECK(!look_underline_rect(UL_DOUBLE, 2, 30, 10, 12, 18, &r));
	/* no room below: both a line higher, the lower one the cell's last */
	CHECK(look_underline_rect(UL_DOUBLE, 0, 0, 10, 12, 15, &r) && r.y == 12);
	CHECK(look_underline_rect(UL_DOUBLE, 1, 0, 10, 12, 15, &r) && r.y == 14);
	/* no room for two: a line */
	CHECK(ul_ink(UL_DOUBLE, 0, 10, 1, 2, ink) == 1 && ul_ink(UL_DOUBLE, 0, 10, 2, 3, ink) == 2);
	/* dotted: every other pixel of the grid, whatever the cell's edge */
	for (int px = 0; px < 40; px += 7) {
		CHECK(ul_ink(UL_DOTTED, px, 9, 12, 16, ink) > 0);
		for (int x = 0; x < 9; x++)
			CHECK(ink[13][x] == ((px + x) % 2 == 0) && !ink[12][x] && !ink[14][x]);
	}
	/* dashed: four on, four off */
	for (int px = 0; px < 40; px += 5) {
		CHECK(ul_ink(UL_DASHED, px, 11, 12, 16, ink) >= 0);
		for (int x = 0; x < 11; x++)
			CHECK(ink[13][x] == ((px + x) % 8 < 4));
	}
	CHECK(ul_ink(UL_DASHED, 4, 4, 12, 16, ink) == 0); /* a cell in the gap has none */
	/* curly: down two steps and up again, three lines high */
	for (int px = 0; px < 40; px += 3) {
		CHECK(ul_ink(UL_CURLY, px, 10, 12, 18, ink) == 10);
		for (int x = 0; x < 10; x++) {
			int row = (int[]){ 0, 1, 2, 1 }[(px + x) % 4];
			for (int y = 12; y < 18; y++)
				CHECK(ink[y][x] == (y == 13 + row));
		}
	}
	/* no room below: higher, its last line the cell's last; none for three lines: a line */
	CHECK(ul_ink(UL_CURLY, 0, 8, 12, 15, ink) == 8 && ink[12][0] && ink[14][2] && !ink[11][0]);
	CHECK(ul_ink(UL_CURLY, 0, 8, 1, 2, ink) == 1 && ink[1][0] && ink[1][7]);
	CHECK(ul_ink(UL_CURLY, 0, 8, 1, 3, ink) == 8 && ink[0][0] && ink[2][2] && !ink[2][0]);
	/* from cell to cell: two cells side by side show what one of both widths shows */
	for (int f = UL_LINE; f <= UL_DASHED; f++)
		for (int w = 5; w <= 23; w += 3)
			for (int col0 = 0; col0 < 9; col0++) {
				int px = col0 * w;
				CHECK(ul_ink(f, px, 2 * w, 20, 30, two) >= 0);
				CHECK(ul_ink(f, px, w, 20, 30, ink) >= 0);
				bool same = true;
				for (int y = 0; y < 30; y++)
					for (int x = 0; x < w; x++)
						same &= !ink[y][x] == !two[y][x];
				CHECK(ul_ink(f, px + w, w, 20, 30, ink) >= 0);
				for (int y = 0; y < 30; y++)
					for (int x = 0; x < w; x++)
						same &= !ink[y][x] == !two[y][x + w];
				CHECK(same);
			}
	/* nothing for a cell without width, a piece below 0 or left of the grid */
	CHECK(!look_underline_rect(UL_LINE, 0, 0, 0, 12, 16, &r) && !look_underline_rect(UL_LINE, -1, 0, 8, 12, 16, &r));
	CHECK(!look_underline_rect(UL_CURLY, 0, -4, 8, 12, 16, &r));
}

/* The table of RULES.md 2.10 (LOOK3 to LOOK6, LOOK11): each kind of cell with and
 * without Reverse, Dim and a color of its own for the underline. */
static void colors_table(float min_contrast)
{
	enum { FOCUS = LOOK_CURSOR | LOOK_FOCUSED, SEL = LOOK_SELECTED };
	enum { BLOCK = CURSOR_BLOCK, UNDER = CURSOR_UNDERLINE, BAR = CURSOR_BAR };
	enum colors { CELL, SELECTION, CURSOR };
	static const struct {
		const char *name;
		uint32_t cp;
		unsigned flags;
		int shape;
		enum look_cursor cursor;
		enum colors colors;
		bool readable, dim, own_ul;
	} t[] = {
		{ "text", 'a', 0, BLOCK, LOOK_NONE, CELL, 1, 1, 1 },
		{ "before the blocks", 0x257f, 0, BLOCK, LOOK_NONE, CELL, 1, 1, 1 },
		{ "first block", 0x2580, 0, BLOCK, LOOK_NONE, CELL, 0, 1, 1 },
		{ "last block", 0x259f, 0, BLOCK, LOOK_NONE, CELL, 0, 1, 1 },
		{ "after the blocks", 0x25a0, 0, BLOCK, LOOK_NONE, CELL, 1, 1, 1 },
		{ "selected", 'a', SEL, BLOCK, LOOK_NONE, SELECTION, 0, 0, 0 },
		{ "selected block", 0x2580, SEL, BLOCK, LOOK_NONE, SELECTION, 0, 0, 0 },
		{ "cursor", 'a', FOCUS, BLOCK, LOOK_BLOCK, CURSOR, 1, 0, 0 },
		{ "cursor on a block", 0x2580, FOCUS, BLOCK, LOOK_BLOCK, CURSOR, 1, 0, 0 },
		{ "cursor, selected", 'a', FOCUS | SEL, BLOCK, LOOK_BLOCK, CURSOR, 1, 0, 0 },
		{ "underline cursor", 'a', FOCUS, UNDER, LOOK_UNDERLINE, CELL, 1, 1, 1 },
		{ "bar cursor", 'a', FOCUS, BAR, LOOK_BAR, CELL, 1, 1, 1 },
		{ "bar, selected", 'a', FOCUS | SEL, BAR, LOOK_BAR, SELECTION, 0, 0, 0 },
		{ "no focus", 'a', LOOK_CURSOR, BLOCK, LOOK_BOX, CELL, 1, 1, 1 },
		{ "no focus, bar", 'a', LOOK_CURSOR, BAR, LOOK_BOX, CELL, 1, 1, 1 },
		{ "no focus, selected", 'a', LOOK_CURSOR | SEL, BLOCK, LOOK_BOX, SELECTION, 0, 0, 0 },
	};
	/* grays too close to be readable on each other, or on the cursor's green */
	const uint32_t own_fg = 0x6a6a6a, own_bg = 0x7a7a7a, own_ul = 0x747474;
	const struct look_colors was = col;
	col.min_contrast = min_contrast;
	col.sel_fg = 0x909090;
	col.sel_bg = 0x808080;
	for (size_t i = 0; i < sizeof t / sizeof *t; i++)
		for (int bits = 0; bits < 8; bits++) {
			bool rev = bits & 1, dim = bits & 2, ul = bits & 4;
			uint32_t fg = rev ? own_bg : own_fg, bg = rev ? own_fg : own_bg;
			if (t[i].flags & SEL) {
				fg = col.sel_fg;
				bg = col.sel_bg;
			}
			if (t[i].colors == CURSOR) {
				fg = bg;
				bg = col.cursor;
			}
			uint32_t text = t[i].readable ? look_legible(fg, bg, &col) : fg;
			/* made readable it is another color, or the row tells nothing */
			CHECK((text != fg) == (t[i].readable && min_contrast > 1));
			if (dim && t[i].dim)
				text = look_mix(bg, text, 140);
			uint32_t line = !ul || !t[i].own_ul ? text :
					t[i].readable ? look_legible(own_ul, bg, &col) : own_ul;
			unsigned attr = ATTR_UNDERLINE | (rev ? ATTR_REVERSE : 0) |
					(dim ? ATTR_DIM : 0);
			struct look lk = lookul(cell(t[i].cp, COL_RGB | own_fg, COL_RGB | own_bg,
						     (uint16_t)attr),
						ul ? COL_RGB | own_ul : COL_DEFAULT_FG,
						t[i].flags, (enum cursor_style)t[i].shape);
			checks++;
			if (lk.bg == bg && lk.fg == text && lk.ul == line && lk.cursor == t[i].cursor)
				continue;
			fails++;
			fprintf(stderr, "FAIL %s:%d: %s%s%s%s, contrast %.1f: "
				"bg %06x fg %06x ul %06x cursor %d, expected %06x %06x %06x %d\n",
				__FILE__, __LINE__, t[i].name, rev ? ", reverse" : "",
				dim ? ", dim" : "", ul ? ", own ul" : "", (double)min_contrast,
				lk.bg, lk.fg, lk.ul, (int)lk.cursor, bg, text, line,
				(int)t[i].cursor);
		}
	col = was;
}

/* with it off too: made readable, two colors may become the same */
static void test_colors_table(void)
{
	colors_table(1);
	colors_table(4.5f);
}

static bool near(double a, double b)
{
	return a > b - 0.005 && a < b + 0.005;
}

/* paper, a light theme, where htop writes color0 on color2, color4 and color6
 * (LOOK12, LOOK13) */
static void test_contrast(void)
{
	CHECK(near(look_contrast(0x000000, 0xffffff), 21));
	CHECK(near(look_contrast(0xffffff, 0x000000), 21));
	CHECK(near(look_contrast(0x777777, 0x777777), 1));
	CHECK(near(look_contrast(0x38322b, 0xf6efe3), 11.07));
	CHECK(near(look_contrast(0x38322b, 0x2a5e1e), 1.64));
	CHECK(near(look_contrast(0x38322b, 0x0a7575), 2.30));
	CHECK(near(look_contrast(0xf6efe3, 0x175d9b), 5.97));

	struct look_colors paper = { .fg = 0x38322b, .bg = 0xf6efe3, .min_contrast = 3 };
	/* black on green, cyan, blue: the cream of the background */
	CHECK(look_legible(0x38322b, 0x2a5e1e, &paper) == 0xf6efe3);
	CHECK(look_legible(0x38322b, 0x0a7575, &paper) == 0xf6efe3);
	CHECK(look_legible(0x38322b, 0x175d9b, &paper) == 0xf6efe3);
	/* text colors on the cream stay, color8 with 4.62 too */
	CHECK(look_legible(0x706b64, 0xf6efe3, &paper) == 0x706b64);
	CHECK(look_legible(0x38322b, 0xf6efe3, &paper) == 0x38322b);
	/* a light yellow of the 256 colors on the cream: the dark foreground */
	CHECK(look_legible(0xffff5f, 0xf6efe3, &paper) == 0x38322b);
	/* the same color on itself hides text on purpose */
	CHECK(look_legible(0x2a5e1e, 0x2a5e1e, &paper) == 0x2a5e1e);
	/* neither theme color does better: fg stays */
	struct look_colors gray = { .fg = 0x787878, .bg = 0x767676, .min_contrast = 3 };
	CHECK(look_legible(0x5f5f5f, 0x777777, &gray) == 0x5f5f5f);
	/* off at 1 and below */
	paper.min_contrast = 1;
	CHECK(look_legible(0x38322b, 0x2a5e1e, &paper) == 0x38322b);
	paper.min_contrast = 0;
	CHECK(look_legible(0x38322b, 0x2a5e1e, &paper) == 0x38322b);
	/* indigo3: white on its pastel blue, as mc draws its panels */
	struct look_colors indigo3 = { .fg = 0xd8dbe0, .bg = 0x111c40, .min_contrast = 3 };
	CHECK(look_legible(0xbec1c8, 0x88bbe0, &indigo3) == 0x111c40);
}

/* LOOK14 */
static void test_cursor_color(void)
{
	struct look_colors def = { .fg = 0xdcdccc, .bg = 0x1e1e1e, .cursor = 0xdcdccc };
	struct look_colors paper = { .fg = 0x38322b, .bg = 0xf6efe3, .cursor = 0x38322b };
	struct look_colors indigo3 = { .fg = 0xd8dbe0, .bg = 0x111c40, .cursor = 0xd8dbe0 };
	/* the defaults: the cursor in the foreground color on the background */
	CHECK(look_cursor_rgb(0xdcdccc, 0xdcdccc, 0x1e1e1e, &def) == 0xdcdccc);
	/* a reverse cell: on the foreground color, the cell's text color */
	CHECK(look_cursor_rgb(0xdcdccc, 0x1e1e1e, 0xdcdccc, &def) == 0x1e1e1e);
	/* indigo3 on a status line in its foreground */
	CHECK(look_cursor_rgb(0xd8dbe0, 0x111c40, 0xd8dbe0, &indigo3) == 0x111c40);
	/* close is as bad: a light gray bar, 1.27 */
	CHECK(look_cursor_rgb(0xffffff, 0x000000, 0xe5e5e5, &def) == 0x000000);
	/* paper's dark cursor on green, 1.64, stands out enough */
	CHECK(look_cursor_rgb(0x38322b, 0xf6efe3, 0x2a5e1e, &paper) == 0x38322b);
	/* both poor, the text color a little better (1.47): the theme's cream */
	CHECK(look_cursor_rgb(0x38322b, 0x444444, 0x2a2a2a, &paper) == 0xf6efe3);
	/* white text on light gray (1.26) under the default cursor: its background */
	CHECK(look_cursor_rgb(0xdcdccc, 0xffffff, 0xe5e5e5, &def) == 0x1e1e1e);
	/* text hidden in its own gray: the theme's dark background does most, 3.77
	 * against 3.15 for its foreground */
	CHECK(look_cursor_rgb(0x777777, 0x787878, 0x787878, &def) == 0x1e1e1e);
	/* nothing does better than the cursor: it stays */
	struct look_colors gray = { .fg = 0x787878, .bg = 0x787878, .cursor = 0x777777 };
	CHECK(look_cursor_rgb(0x777777, 0x787878, 0x787878, &gray) == 0x777777);
	/* the reversed cell stands out (1.64) though the theme's cream would do
	 * more: as xterm, the cell's text color */
	CHECK(look_cursor_rgb(0x2a5e1e, 0x38322b, 0x2a5e1e, &paper) == 0x38322b);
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
	test_colors_table();
	test_contrast();
	test_cursor_color();
	printf("test_look: %d/%d checks passed\n", checks - fails, checks);
	return fails != 0;
}
