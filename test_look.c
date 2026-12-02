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
	return (struct cell){ cp, fg, bg, attr };
}

static struct look look(struct cell c, unsigned flags, enum cursor_style shape)
{
	struct look lk;
	look_cell(&lk, c, flags, shape, pal, &col);
	return lk;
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
	printf("test_look: %d/%d checks passed\n", checks - fails, checks);
	return fails != 0;
}
