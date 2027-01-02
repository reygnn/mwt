/* test_draw.c - the pictures of the window without a compositor: make check.
 *
 * tests/drawsim.h is the window. It compares each picture, and what a compositor
 * would show of it, with a full redraw (RULES.md DRAW1, DRAW2). The scenes here are
 * those that the rules name, each way to get a picture (CHECK11), the pixels of a
 * row, draw.c without memory, and random scenes. */
#define _GNU_SOURCE
#include <stdint.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tests/drawsim.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* Makes allocations fail while draw.c runs: one, once countdown others have
 * succeeded, or each of them with all_fail. -1 is for none. */
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t sz);
void *__real_realloc(void *p, size_t n);
static long countdown = -1;
static bool all_fail, injected;
static bool inject(void)
{
	if (!sim_drawing)
		return false;
	if (!all_fail && (countdown < 0 || countdown-- > 0))
		return false;
	injected = true;
	return true;
}
void *__wrap_malloc(size_t n) { return inject() ? NULL : __real_malloc(n); }
void *__wrap_calloc(size_t n, size_t sz) { return inject() ? NULL : __real_calloc(n, sz); }
void *__wrap_realloc(void *p, size_t n) { return inject() ? NULL : __real_realloc(p, n); }

static uint64_t rng = 0x2545f4914f6cdd1du;
static unsigned rnd(unsigned n)
{
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (unsigned)(rng % n);
}

enum { CW = 7, CH = 11, ASCENT = 8, PAD = 2 };

static struct sim s;
static unsigned was[WAY_COUNT], total[WAY_COUNT];

static void start(int cols, int rows, int hist)
{
	if (!sim_new(&s, 2 * PAD + cols * CW, 2 * PAD + rows * CH, CW, CH, ASCENT, PAD, hist)) {
		fprintf(stderr, "test_draw: no vt\n");
		exit(1);
	}
	memset(was, 0, sizeof was);
}

static void end(void)
{
	for (int w = 0; w < WAY_COUNT; w++)
		total[w] += s.ways[w];
	sim_free(&s);
}

/* Returns how often a way was taken since the last call. */
static unsigned took(enum way w)
{
	unsigned n = s.ways[w] - was[w];
	was[w] = s.ways[w];
	return n;
}

static void taken(void)
{
	memcpy(was, s.ways, sizeof was);
}

/* DRAW1, DRAW2. Returns whether the checks of a frame passed, and reports a failure
 * once for each window. */
static bool right(int line_no)
{
	checks++;
	if (!s.failed[0])
		return true;
	if (s.failed[0] != '!') {
		fprintf(stderr, "test_draw.c:%d: FAIL: %s\n", line_no, s.failed);
		failures++;
		s.failed[0] = '!';
	}
	return false;
}

/* A frame for a compositor that holds the picture it shows and lets go of the other
 * one, like sway with its pixman renderer. */
static int frame_at(int line_no)
{
	int r = sim_frame(&s);
	if (r == FRAME_DRAWN)
		sim_release(&s, 1 - s.last);
	right(line_no);
	return r;
}
#define frame() frame_at(__LINE__)

/* A frame for a compositor that lets go of the picture shown at once, like one that
 * draws with GL. */
static int frame_gl_at(int line_no)
{
	int r = sim_frame(&s);
	if (r == FRAME_DRAWN)
		sim_release(&s, s.last);
	right(line_no);
	return r;
}
#define frame_gl() frame_gl_at(__LINE__)

static void say(const char *text)
{
	sim_puts(&s, text);
}

/* Returns whether rectangle i of the last frame's damage covers the rows r0 to r1 of
 * cells, over the whole width. */
static bool damaged_rows(int i, int r0, int r1)
{
	return i < s.ndamage && s.damage[i].x == 0 && s.damage[i].y == PAD + r0 * CH &&
	       s.damage[i].w == s.w && s.damage[i].h == (r1 - r0 + 1) * CH;
}

static bool damaged_all(void)
{
	return s.ndamage == 1 && s.damage[0].x == 0 && s.damage[0].y == 0 &&
	       s.damage[0].w == s.w && s.damage[0].h == s.h;
}

static void fill(int rows)
{
	char b[32];
	for (int i = 0; i < rows; i++) {
		snprintf(b, sizeof b, "%srow %d", i ? "\r\n" : "", i);
		say(b);
	}
}

static uint32_t px(int x, int y)
{
	const struct draw_buf *b = &s.d->bufs[s.last];
	return b->data[(size_t)y * b->w + x];
}

static bool padding(int cols, int rows);

/* Draws into both pictures once. The second frame is for a configure of the same
 * size, which gets one even with nothing new. */
static void both(void)
{
	frame();
	sim_configure(&s, s.w, s.h);
	frame();
	taken();
}

/* Tests the checks of DRAW1 themselves: they find a single pixel that differs, and
 * where it is. */
static void test_check(void)
{
	int x = -1, y = -1;
	start(20, 4, 0);
	fill(4);
	both();
	CHECK(draw_check(s.d, &s.in, &x, &y));
	uint32_t *p = &s.d->bufs[s.last].data[(size_t)17 * s.w + 30];
	*p ^= 1;
	CHECK(!draw_check(s.d, &s.in, &x, &y) && x == 30 && y == 17);
	*p ^= 1;
	CHECK(draw_check(s.d, &s.in, &x, &y));
	end();
}

/* DRAW1, DRAW2, DRAW3 */
static void test_frames(void)
{
	start(20, 8, 0);
	CHECK(draw_shown(s.d) == -1); /* DRAW9 */
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	CHECK(px(0, 0) == (0xff000000 | s.col.bg));
	/* The other picture was never drawn in, so all of it is drawn too. */
	say("hello");
	CHECK(frame() == FRAME_DRAWN && damaged_all() && s.last == 1);
	CHECK(took(WAY_FULL) == 1);
	/* The first picture again. */
	say("\r\nthere");
	CHECK(frame() == FRAME_DRAWN && s.last == 0);
	CHECK(took(WAY_CATCH_UP) == 1);
	CHECK(!took(WAY_FULL));
	CHECK(s.ndamage == 1 && damaged_rows(0, 0, 1));
	/* Nothing new. */
	unsigned frames = s.frames;
	CHECK(frame() == FRAME_NOTHING && s.frames == frames);
	CHECK(took(WAY_NONE) == 1);
	/* The same text again. */
	say("\rthere");
	CHECK(frame() == FRAME_NOTHING);
	CHECK(took(WAY_SHOWN) == 1);
	CHECK(took(WAY_NONE) == 1);
	/* Rows 2 and 3, row 6, and row 1, which the cursor left. */
	say("\033[3;1Htwo\r\nthree\033[7;1Hsix");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 2 && damaged_rows(0, 1, 3) && damaged_rows(1, 6, 6));
	say("\033[1;1Hzero\033[5;1Hfour");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 3 && damaged_rows(0, 0, 0) &&
	      damaged_rows(1, 4, 4) && damaged_rows(2, 6, 6));
	/* The compositor waits for a commit after a configure, so there is a frame
	 * with nothing new. */
	sim_configure(&s, s.w, s.h);
	taken();
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 0);
	CHECK(!took(WAY_NONE));
	end();
}

/* DRAW3 */
static void test_cursor(void)
{
	start(20, 8, 0);
	say("ab");
	both();
	say("\033[4;6H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 2 && damaged_rows(0, 0, 0) && damaged_rows(1, 3, 3));
	say("\033[?25l");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 3, 3));
	say("\033[1;1H"); /* hidden, moved: nothing to draw */
	CHECK(frame() == FRAME_NOTHING);
	say("\033[?25h");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	say("\033[5 q");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	say("\033[3 q");
	CHECK(frame() == FRAME_DRAWN);
	sim_focus(&s, false);
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	sim_focus(&s, true);
	CHECK(frame() == FRAME_DRAWN);
	say("\033[2 q\033[2;1H\xe4\xb8\xad\xe6\x96\x87\033[2;1H");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[2;2H");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[2;4H");
	CHECK(frame() == FRAME_DRAWN);
	/* The shape changes while the cursor is in another row, and it is back on
	 * its cell before the frame. vim does that for Esc in the first column. */
	say("\033[6 q\033[3;4H");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[6;1H\033[2 q\033[3;4H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 2, 2));
	CHECK(px(PAD + 3 * CW + CW - 1, PAD + 2 * CH) == (0xff000000 | s.col.cursor));
	/* The focus goes while the cursor is in another row. */
	say("\033[6;1H");
	sim_focus(&s, false);
	say("\033[3;4H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 2, 2));
	CHECK(px(PAD + 3 * CW + 1, PAD + 2 * CH + 1) == (0xff000000 | s.col.bg));
	sim_focus(&s, true);
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 2, 2));
	/* The row that shows the cursor scrolls with the screen. Then a region
	 * scrolls twice, while the cursor is shown outside it. */
	say("\033[8;1H\n\n");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[2;5r\033[5;1H\n\033[7;1H");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[5;1H\n\033[r");
	CHECK(frame() == FRAME_DRAWN);
	end();
}

/* DRAW1, DRAW4 */
static void test_scroll(void)
{
	start(20, 8, 20);
	fill(8);
	both();
	say("\r\nnine");
	CHECK(frame() == FRAME_DRAWN && s.start[s.last] == CH);
	CHECK(took(WAY_SCROLL) == 1);
	CHECK(!took(WAY_WHOLE)); /* that is for a block with rows outside it */
	CHECK(s.d->bufs[s.last].data == s.d->bufs[s.last].pool_data + (size_t)CH * s.w);
	CHECK(s.ndamage == 2 && damaged_rows(0, 0, 7) && damaged_rows(1, 6, 7));
	say("\r\nten");
	CHECK(frame() == FRAME_DRAWN && s.start[s.last] == 2 * CH);
	CHECK(took(WAY_LAG) == 1);
	CHECK(took(WAY_SCROLL) == 2);
	/* The pool has room for two pictures, so its end comes after a little more
	 * than eight rows. */
	for (int i = 0; i < 20; i++) {
		say("\r\nmore");
		CHECK(frame() == FRAME_DRAWN);
	}
	CHECK(took(WAY_SCROLL_COPY) >= 2);
	CHECK(took(WAY_SCROLL) > 20);
	CHECK(s.start[0] <= s.d->bufs[0].pool_h - s.h && s.start[1] <= s.d->bufs[1].pool_h - s.h);
	/* The callback refuses, so the rows are copied in place. */
	s.no_scroll = true;
	int at[2] = { s.start[0], s.start[1] };
	taken();
	for (int i = 0; i < 3; i++) {
		say("\r\nstay");
		CHECK(frame() == FRAME_DRAWN);
	}
	CHECK(!took(WAY_SCROLL));
	CHECK(!took(WAY_SCROLL_COPY));
	CHECK(took(WAY_REGION) >= 3);
	CHECK(s.start[0] == at[0] && s.start[1] == at[1]);
	CHECK(s.d->bufs[0].data == s.d->bufs[0].pool_data + (size_t)at[0] * s.w);
	CHECK(s.d->bufs[1].data == s.d->bufs[1].pool_data + (size_t)at[1] * s.w);
	s.no_scroll = false;
	say("\r\non");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_SCROLL) + took(WAY_SCROLL_COPY) >= 1);
	end();

	/* DRAW3. The last row moved up and is written again as it was, with the
	 * cursor behind it. Only the new row is drawn. */
	start(20, 8, 20);
	fill(8);
	both();
	say("\r\n\033[7;1Hrow 7");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 2 && damaged_rows(0, 0, 7) && damaged_rows(1, 7, 7));
	CHECK(took(WAY_SHOWN) == 1);
	end();

	/* The pool has room for one picture, so each scroll comes to its end. */
	start(20, 8, 20);
	s.pictures = 1;
	fill(8);
	both();
	say("\r\nnine");
	CHECK(frame() == FRAME_DRAWN && s.start[s.last] == 0);
	CHECK(took(WAY_SCROLL_COPY) == 1);
	CHECK(!took(WAY_SCROLL));
	end();
}

/* DRAW1 */
static void test_region(void)
{
	start(20, 12, 0);
	fill(12);
	both();
	/* Rows 2 to 9 scroll. Four rows lie outside, and the block keeps less than
	 * five times as many. */
	say("\033[3;10r\033[10;1H\nin");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_REGION) == 1);
	CHECK(!took(WAY_WHOLE));
	CHECK(!took(WAY_SCROLL));
	CHECK(s.start[0] == 0 && s.start[1] == 0);
	/* The rows that moved, the row that came, and the row that the cursor left. */
	CHECK(s.ndamage == 3 && damaged_rows(0, 2, 9) && damaged_rows(1, 9, 9) &&
	      damaged_rows(2, 11, 11));
	CHECK(frame() == FRAME_NOTHING);
	say("\ntwo");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_LAG) == 1);
	CHECK(took(WAY_REGION) == 2);
	/* Rows 0 to 10, with one row outside. */
	say("\033[1;11r\033[11;1H\nwhole");
	CHECK(frame() == FRAME_DRAWN && s.start[s.last] == CH);
	CHECK(took(WAY_WHOLE) == 1);
	CHECK(took(WAY_SCROLL) >= 1);
	/* The whole picture, as it moved. The row that the cursor left, which went
	 * up with the block. The new row, together with the one outside the block. */
	CHECK(s.ndamage == 3 && damaged_rows(0, 0, 11) && damaged_rows(1, 8, 8) &&
	      damaged_rows(2, 10, 11));
	CHECK(frame() == FRAME_NOTHING);
	say("\nagain");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_WHOLE) == 1);
	/* Rows 1 to 11, with one row outside. */
	say("\033[2;12r\033[12;1H\nabove");
	int at = s.start[1 - s.last];
	CHECK(frame() == FRAME_DRAWN && s.start[s.last] == at + 2 * CH);
	CHECK(took(WAY_WHOLE) == 1);
	/* The whole picture, the row outside the block, the row that the cursor
	 * left, which went up with the block, and the new row. */
	CHECK(s.ndamage == 4 && damaged_rows(0, 0, 11) && damaged_rows(1, 0, 0) &&
	      damaged_rows(2, 9, 9) && damaged_rows(3, 11, 11));
	/* Down. */
	say("\033[r\033[1;11r\033[1;1H\033M");
	CHECK(frame() == FRAME_DRAWN);
	/* Scrolls by more than the block's rows in one frame, so each row is new. */
	taken();
	say("\033[r\033[12;1H");
	for (int i = 0; i < 30; i++)
		say("\r\nflood");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_ANEW) == 1);
	CHECK(!took(WAY_SCROLL));
	CHECK(!took(WAY_REGION));
	/* IL and DL. */
	say("\033[4;1H\033[2L");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[3M");
	CHECK(frame() == FRAME_DRAWN);
	/* DRAW1. The block keeps many rows, but each is written anew before the
	 * frame, so nothing moves. The row outside it, which the frame before
	 * changed, is caught up from the picture shown. */
	say("\033[r\033[12;1Hstatus\033[1;1H");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[1;11r\033[11;1H\n\033[H");
	for (int i = 0; i < 11; i++)
		say(i ? "\r\nnew" : "new");
	taken();
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_ANEW) == 1 && took(WAY_CATCH_UP) == 1);
	end();
}

/* DRAW1, DRAW7. The grid is taller than its picture, as while the pointer makes the
 * window smaller. What does not fit is drawn anew instead of moved, and nothing is
 * drawn beyond the picture. Also a window smaller than a cell or its padding. */
static void test_too_tall(void)
{
	start(20, 8, 20);
	fill(8);
	both();
	sim_configure(&s, s.w - 3 * CW - 2, s.h - 3 * CH - 4);
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	say("\r\nnine");
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	taken();
	say("\r\nten");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_TOO_TALL) == 1);
	CHECK(!took(WAY_SCROLL));
	CHECK(!took(WAY_REGION));
	say("\033[2;8r\033[8;1H\nregion");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_TOO_TALL) == 1);
	/* A region that lies within the picture moves. */
	say("\033[1;3r\033[3;1H\nabove\033[r");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_REGION) == 1);
	/* The grid follows. */
	CHECK(sim_grid(&s) && vt_cols(s.vt) == 16 && vt_rows(s.vt) == 4);
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	end();

	for (int w = 1; w <= 2 * PAD + CW + 1; w += 2)
		for (int h = 1; h <= 2 * PAD + CH + 1; h += 3) {
			start(3, 2, 4);
			sim_configure(&s, w, h);
			sim_grid(&s);
			say("W\xe4\xb8\xad\r\nx\r\ny");
			CHECK(frame() == FRAME_DRAWN && vt_cols(s.vt) == 1 && vt_rows(s.vt) == 1);
			say("\r\nz");
			CHECK(frame() == FRAME_DRAWN);
			say("\r\nq");
			CHECK(frame() == FRAME_DRAWN);
			end();
		}
}

/* DRAW1, DRAW2. First with a compositor that draws with GL and gives the same
 * picture back, then with one that holds one picture or both. */
static void test_pictures(void)
{
	start(20, 8, 20);
	fill(8);
	CHECK(frame_gl() == FRAME_DRAWN && s.last == 0);
	say("\r\nnine");
	taken();
	CHECK(frame_gl() == FRAME_DRAWN && s.last == 0);
	CHECK(took(WAY_SAME) == 1);
	CHECK(took(WAY_SCROLL) == 1);
	say("\033[2;6r\033[6;1H\nregion\033[r");
	CHECK(frame_gl() == FRAME_DRAWN && s.last == 0);
	CHECK(took(WAY_SAME) == 1);
	/* From this frame on the picture is held, so the frame after it goes into
	 * the other one. That was never drawn in and is drawn whole. */
	say("\033[1;1Hheld");
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 0 && right(__LINE__));
	say("\033[2;1Hother");
	taken();
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 1 && right(__LINE__));
	CHECK(took(WAY_FULL) == 1);
	/* Both are held. */
	say("\033[3;1Hwaits\033[8;1H\nscrolled");
	unsigned frames = s.frames;
	CHECK(sim_frame(&s) == FRAME_NO_BUFFER && s.frames == frames);
	say("\033[1;1Hmore\033[8;1H\nand more");
	CHECK(sim_frame(&s) == FRAME_NO_BUFFER);
	sim_release(&s, 0);
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 0 && right(__LINE__));
	/* DRAW3. A frame that found no buffer drew no cursor. The cursor in the
	 * picture shown goes up with its row, and by the next frame it is elsewhere. */
	say("\n\033M");
	CHECK(sim_frame(&s) == FRAME_NO_BUFFER);
	say("\033[2;1H");
	CHECK(sim_frame(&s) == FRAME_NO_BUFFER);
	sim_release(&s, 1);
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 1 && right(__LINE__));
	say("\033[8;1Hx");
	sim_release(&s, 0);
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 0 && right(__LINE__));
	/* The picture shown is free and is taken again, so the other one misses a
	 * move. When its turn comes, it catches up with all of it. */
	sim_release(&s, 0);
	sim_release(&s, 1);
	say("\nthree");
	taken();
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 0 && right(__LINE__));
	CHECK(took(WAY_SAME) == 1);
	say("\nfour");
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 1 && right(__LINE__));
	CHECK(took(WAY_CATCH_UP) == 1);
	/* FRAME1. Both are held, and a configure brings another size. */
	sim_configure(&s, s.w + 10, s.h + 5);
	taken();
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 0 && damaged_all() && right(__LINE__));
	CHECK(took(WAY_FULL) == 1);
	/* The old size is back, and with it the picture that was shown long ago. */
	sim_release(&s, 1);
	sim_configure(&s, s.w - 10, s.h - 5);
	say("x");
	CHECK(sim_frame(&s) == FRAME_DRAWN && s.last == 1 && damaged_all() && right(__LINE__));
	CHECK(took(WAY_FULL) == 1);
	end();
}

/* DRAW6 */
static void test_grid(void)
{
	start(20, 8, 20);
	fill(8);
	sim_press(&s, 2, 1, 1000);
	sim_drag(&s, 4, 5);
	sim_let_go(&s);
	both();
	/* The window becomes half a cell narrower than eleven columns, and the grid
	 * follows later. Both pictures show the old grid at this size. */
	sim_configure(&s, 2 * PAD + 11 * CW - 3, s.h);
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_FULL) == 1);
	say("x");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_FULL) == 1);
	say("y");
	CHECK(frame() == FRAME_DRAWN && sel_active(s.sel));
	CHECK(!took(WAY_FULL));
	sim_press(&s, 6, 2, 2000);
	sim_let_go(&s);
	CHECK(sim_grid(&s) && vt_cols(s.vt) == 10);
	CHECK(!sel_active(s.sel) && !sel_dragging(s.sel)); /* SEL20 */
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	/* The resize forgot the last press, so the next one on its cell is no double
	 * click. */
	sim_press(&s, 6, 2, 2001);
	sim_let_go(&s);
	CHECK(!sel_active(s.sel));
	/* The other picture catches up with the new grid and is not drawn whole. */
	say("z");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1);
	CHECK(!took(WAY_FULL));
	/* DRAW3. The rows of the new grid are known to be shown. */
	say("\bz");
	CHECK(frame() == FRAME_NOTHING);

	/* Without memory for the grid, the old one stays. */
	sim_configure(&s, s.w + 4 * CW, s.h);
	frame();
	say("a");
	frame();
	say("a");
	frame();
	sim_press(&s, 2, 1, 9000);
	sim_drag(&s, 3, 5);
	sim_let_go(&s);
	CHECK(frame() == FRAME_DRAWN && sel_active(s.sel));
	/* In row 2, the cells behind the text have the selection's color, and later
	 * no longer. */
	uint32_t bg = 0xff000000 | s.col.bg;
	bool on = true, off = true;
	for (int c = 6; c < 10; c++)
		on &= px(PAD + c * CW, PAD + 2 * CH + CH - 1) != bg;
	CHECK(on);
	all_fail = true;
	bool ok = sim_grid(&s);
	all_fail = false;
	CHECK(!ok && vt_cols(s.vt) == 10 && vt_rows(s.vt) == 8 && !sel_active(s.sel));
	CHECK(frame() == FRAME_DRAWN);
	for (int c = 6; c < 10; c++)
		off &= px(PAD + c * CW, PAD + 2 * CH + CH - 1) == bg;
	CHECK(off);

	/* Other cells, but the same grid. */
	say("b");
	frame();
	taken();
	sim_cells(&s, CW, CH, ASCENT - 3);
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	say("c");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(!took(WAY_FULL));
	/* Other cells, and another grid. */
	sim_cells(&s, CW + 2, CH - 3, ASCENT - 3);
	CHECK(sim_grid(&s) && vt_cols(s.vt) == 11 && vt_rows(s.vt) == 11);
	CHECK(frame() == FRAME_DRAWN && damaged_all());
	CHECK(took(WAY_FULL) == 1);
	end();

	/* Only the rows or only the columns become fewer, later than the window's
	 * size. The pictures of that size show the old grid. */
	for (int k = 0; k < 2; k++) {
		start(20, 8, 20);
		fill(8);
		both();
		sim_configure(&s, s.w - (k ? 3 * CW : 0), s.h - (k ? 0 : 2 * CH));
		CHECK(frame() == FRAME_DRAWN);
		say("x");
		CHECK(frame() == FRAME_DRAWN);
		taken();
		CHECK(sim_grid(&s) && vt_cols(s.vt) == (k ? 17 : 20) && vt_rows(s.vt) == (k ? 8 : 6));
		CHECK(frame() == FRAME_DRAWN && damaged_all());
		CHECK(took(WAY_FULL) == 1);
		/* The grid changes and is back before the next frame. The picture
		 * shown has the right grid, and what the resizes lost is drawn
		 * (sim_frame() compares). */
		CHECK(vt_resize(s.vt, 5, 3) && vt_resize(s.vt, k ? 17 : 20, k ? 8 : 6));
		CHECK(frame() == FRAME_DRAWN && right(__LINE__));
		CHECK(!took(WAY_FULL));
		end();
	}
}

/* DRAW1, SEL21 */
static void test_selection(void)
{
	start(20, 12, 0);
	fill(12);
	both();
	sim_press(&s, 4, 2, 1000);
	sim_drag(&s, 6, 3);
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 4, 6));
	sim_drag(&s, 5, 1);
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 5, 6));
	sim_let_go(&s);
	CHECK(frame() == FRAME_NOTHING);
	say("\033[3;10r\033[10;1H\n");
	taken();
	CHECK(frame() == FRAME_DRAWN && sel_active(s.sel));
	CHECK(took(WAY_REGION) == 1);
	say("\n");
	CHECK(frame() == FRAME_DRAWN && sel_active(s.sel));
	/* The selection reaches beyond the region's last row, so it ends. */
	sim_press(&s, 7, 0, 3000);
	sim_drag(&s, 10, 4);
	sim_let_go(&s);
	frame();
	say("\033[1;1Hx\033[10;1H");
	frame();
	taken();
	say("\n");
	CHECK(!sel_active(s.sel) && s.ways[WAY_SEL_ENDS] == 1);
	CHECK(frame() == FRAME_DRAWN);
	CHECK(took(WAY_REGION) == 1);
	CHECK(frame() == FRAME_NOTHING);
	/* A double click, a triple click, everything, and a click with Shift. */
	sim_press(&s, 3, 1, 5000);
	sim_press(&s, 3, 1, 5001);
	sim_let_go(&s);
	CHECK(frame() == FRAME_DRAWN && sel_active(s.sel) && damaged_rows(0, 3, 3));
	sim_press(&s, 3, 1, 5002);
	sim_let_go(&s);
	CHECK(frame() == FRAME_DRAWN);
	sim_all(&s);
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 11));
	/* DRAW8. Whole lines are selected, and nothing is drawn beside the grid. A
	 * full redraw would make the same mistake, so this looks at the pixels. */
	CHECK(padding(20, 12));
	sim_extend(&s, 2, 2);
	sim_let_go(&s);
	CHECK(frame() == FRAME_DRAWN);
	/* SEL18 */
	say("\033[r\033[2;1Hover");
	CHECK(!sel_active(s.sel));
	CHECK(frame() == FRAME_DRAWN);
	end();
}

/* DRAW3. The font lost a glyph of the row, as font.c does without memory. */
static void test_lost(void)
{
	start(20, 4, 0);
	say("ab\r\ncd");
	both();
	s.font.lost = 'y';
	say("\033[1;1Hxy\033[2;3H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	s.font.lost = 0;
	/* top writes its screen again in this way, with the cursor where it was. */
	say("\033[1;1Hxy\033[2;3H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	CHECK(took(WAY_SHOWN) == 0);
	/* The row was drawn whole, so there is nothing left to draw. */
	say("\033[1;1Hxy\033[2;3H");
	CHECK(frame() == FRAME_NOTHING);
	/* A glyph is lost in the row, which then becomes what it was before. The
	 * picture has the row without the glyph, and not the old one. */
	s.font.lost = 'a';
	say("\033[1;1Hay\033[2;3H");
	CHECK(frame() == FRAME_DRAWN);
	s.font.lost = 0;
	say("\033[1;1Hxy\033[2;3H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	/* The lost glyph comes before one that the font has. The row must still
	 * count as incomplete, and is drawn again. */
	s.font.lost = 'a';
	say("\033[1;1Hay\033[2;3H");
	CHECK(frame() == FRAME_DRAWN);
	s.font.lost = 0;
	say("\033[1;1Hay\033[2;3H");
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	end();
}

/* DRAW1. What a cell can look like, also with the view scrolled. */
static void test_cells(void)
{
	start(20, 8, 30);
	for (int i = 0; i < 20; i++) {
		char b[96];
		snprintf(b, sizeof b, "\033[%dm%c%c%c\033[4:%dm\033[58;5;%dmul\033[0m\033[9mst\033[0m "
			 "\xe4\xb8\xad\xe6\x96\x87\033[7m%c\033[2mdim\033[0m\r\n",
			 31 + i % 7, 'a' + i, 'b' + i, 'c' + i, 1 + i % 5, i, 'h' + i);
		say(b);
		if (i % 3 == 0)
			CHECK(frame() == FRAME_DRAWN);
	}
	CHECK(frame() == FRAME_DRAWN);
	for (int i = 0; i < 4; i++) {
		vt_scroll_view(s.vt, 3);
		CHECK(frame() == FRAME_DRAWN);
	}
	sim_press(&s, 1, 1, 1000);
	sim_drag(&s, 3, 9);
	CHECK(frame() == FRAME_DRAWN);
	vt_scroll_view(s.vt, -5);
	CHECK(frame() == FRAME_DRAWN);
	/* VT32. Output comes below the lines that are shown. They stay, so there is
	 * nothing to draw. */
	say("new\r\noutput\r\n");
	CHECK(frame() == FRAME_NOTHING);
	vt_scroll_view(s.vt, -vt_view(s.vt));
	CHECK(frame() == FRAME_DRAWN);
	/* To the alternate screen and back. */
	say("\033[?1049h\033[2J\033[3;3Halt");
	CHECK(frame() == FRAME_DRAWN);
	say("\033[?1049l");
	CHECK(frame() == FRAME_DRAWN);
	end();

	/* DRAW3. The same number comes to stand for another underline color (VT42).
	 * First there are two colors that no cell has, and then red, the third,
	 * which a cell has. 65532 more fill the table. The next one, green, makes it
	 * clean up: red becomes the first, and green gets the third number. So the
	 * cell is the same as before, but not its row. */
	start(20, 4, 0);
	say("\033[?25l\033[58:2::0:0:1m\033[58:2::0:0:2m\033[4;58:2::255:0:0m \033[0m");
	both();
	struct look_rect ur;
	CHECK(look_underline_rect(UL_LINE, 0, 0, CW, ASCENT, CH, &ur));
	CHECK(px(PAD + ur.x, PAD + ur.y) == 0xffff0000);
	unsigned moved = vt_ul_moved(s.vt);
	for (int i = 0; i < 65532; i++) {
		char b[40];
		snprintf(b, sizeof b, "\033[58:2::1:%d:%dm", i >> 8, i & 255);
		say(b);
	}
	say("\033[1;1H\033[4;58:2::0:255:0m \033[0m");
	CHECK(vt_ul_moved(s.vt) != moved);
	CHECK(frame() == FRAME_DRAWN && s.ndamage == 1 && damaged_rows(0, 0, 0));
	CHECK(px(PAD + ur.x, PAD + ur.y) == 0xff00ff00);
	end();
}

/* DRAW8. Returns the color fg on bg, mixed by the coverage of a glyph. */
static uint32_t mix(uint32_t bg, uint32_t fg, unsigned a)
{
	uint32_t out = 0xff000000;
	for (int sh = 0; sh < 24; sh += 8)
		out |= (((fg >> sh & 255) * a + (bg >> sh & 255) * (255 - a)) / 255) << sh;
	return out;
}

/* Returns whether span cells of row r from column c show ink in the n rectangles of
 * rc, which lie in these cells, and bg everywhere else. */
static bool cell_px(int r, int c, int span, uint32_t bg, const struct look_rect *rc, int n,
		    uint32_t ink)
{
	for (int y = 0; y < CH; y++)
		for (int x = 0; x < span * CW; x++) {
			bool in = false;
			for (int i = 0; i < n; i++)
				in |= x >= rc[i].x && x < rc[i].x + rc[i].w && y >= rc[i].y &&
				      y < rc[i].y + rc[i].h;
			if (px(PAD + c * CW + x, PAD + r * CH + y) != (0xff000000 | (in ? ink : bg)))
				return false;
		}
	return true;
}

/* Returns whether row r shows the glyph of cp in fg on bg, looking at the columns
 * from..to. Its cell is at column c and span cells wide. It may cover its own cells
 * and one on either side. */
static bool glyph_px(int r, int c, int span, uint32_t cp, int style, int from, int to,
		     uint32_t fg, uint32_t bg)
{
	const struct glyph *g = font_glyph(&s.font, cp, style, span == 2);
	int ox = PAD + c * CW + g->left, oy = PAD + r * CH + ASCENT - g->top;
	for (int y = PAD + r * CH; y < PAD + (r + 1) * CH; y++)
		for (int x = PAD + from * CW; x < PAD + (to + 1) * CW; x++) {
			int col = (x - PAD) / CW, gx = x - ox, gy = y - oy;
			unsigned a = 0;
			if (col >= c - 1 && col <= c + span && gx >= 0 && gx < g->w && gy >= 0 &&
			    gy < g->h)
				a = g->alpha[gy * g->w + gx];
			if (px(x, y) != mix(bg, fg, a))
				return false;
		}
	return true;
}

/* Returns whether the padding around a grid of cols x rows has the theme's
 * background. */
static bool padding(int cols, int rows)
{
	for (int y = 0; y < s.h; y++)
		for (int x = 0; x < s.w; x++) {
			bool grid = x >= PAD && x < PAD + cols * CW && y >= PAD && y < PAD + rows * CH;
			if (!grid && px(x, y) != (0xff000000 | s.col.bg))
				return false;
		}
	return true;
}

/* DRAW8 */
static void test_row(void)
{
	uint32_t fg, bg, red, green;
	struct look_rect rc[32];
	int n;

	start(20, 4, 0);
	fg = s.col.fg, bg = s.col.bg, red = s.palette[1], green = s.palette[2];
	/* A wide character without a glyph, the cells behind the end of the line,
	 * and a row from edge to edge. */
	say("\033[?25l\033[41m \033[0m \033[42m\xe4\xb8\xad \xe4\xb8\xad\033[0m\033[3;1H\033[41m");
	say("                    \033[0m");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(cell_px(0, 0, 1, red, NULL, 0, 0) && cell_px(0, 1, 1, bg, NULL, 0, 0));
	CHECK(cell_px(0, 2, 5, green, NULL, 0, 0) && cell_px(0, 7, 13, bg, NULL, 0, 0));
	CHECK(cell_px(1, 0, 20, bg, NULL, 0, 0) && cell_px(2, 0, 20, red, NULL, 0, 0));
	CHECK(padding(20, 4));
	end();

	start(20, 4, 0);
	/* One glyph fills its cell, and one lies inside it. Bold and italic come
	 * from the font. */
	say("\033[?25l\033[1;3HH\033[1;6H\033[31;42mA\033[0m\033[1;9H\033[3mH\033[0m\033[1;12H\033[1mA");
	say("\033[0m");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(glyph_px(0, 2, 1, 'H', 0, 0, 4, fg, bg));
	CHECK(glyph_px(0, 5, 1, 'A', 0, 5, 5, red, green));
	CHECK(glyph_px(0, 8, 1, 'H', 2, 7, 10, fg, bg));
	CHECK(glyph_px(0, 11, 1, 'A', 1, 10, 13, fg, bg));
	/* Glyphs that lean into the next cell and into the one before. */
	say("\033[2;3HB\033[2;8HC");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(glyph_px(1, 2, 1, 'B', 0, 0, 5, fg, bg) && glyph_px(1, 7, 1, 'C', 0, 6, 19, fg, bg));
	/* This glyph is far too wide. It gets one cell on either side and no more,
	 * and so does a wide character. */
	say("\033[2K\033[2;6HN\033[2;12H\xe4\xb8\x86");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(glyph_px(1, 5, 1, 'N', 0, 0, 8, fg, bg));
	CHECK(glyph_px(1, 11, 2, 0x4e06, 0, 9, 19, fg, bg));
	/* At the edges of the grid, it does not reach into the padding. */
	say("\033[2K\033[2;1HN\033[2;20HN");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(glyph_px(1, 0, 1, 'N', 0, 0, 3, fg, bg) && glyph_px(1, 19, 1, 'N', 0, 17, 19, fg, bg));
	CHECK(padding(20, 4));
	/* This glyph is taller than its row, above and below. It stays in its row,
	 * also in the first and the last one. */
	say("\033[2J\033[2;4HD\033[1;8HD\033[4;8HD");
	CHECK(frame() == FRAME_DRAWN);
	CHECK(glyph_px(1, 3, 1, 'D', 0, 2, 4, fg, bg));
	CHECK(cell_px(0, 0, 7, bg, NULL, 0, 0) && cell_px(2, 0, 20, bg, NULL, 0, 0));
	CHECK(glyph_px(0, 7, 1, 'D', 0, 6, 8, fg, bg) && glyph_px(3, 7, 1, 'D', 0, 6, 8, fg, bg));
	CHECK(padding(20, 4));
	end();

	/* A line of the history is shorter than the grid. */
	start(20, 4, 8);
	say("\033[?25l\033[41mai\r\n\n\n\n\n"); /* glyphs that stay within their cells */
	CHECK(frame() == FRAME_DRAWN);
	vt_scroll_view(s.vt, 2);
	int len;
	CHECK(vt_view_line(s.vt, 0, &len) && len == 2);
	CHECK(frame() == FRAME_DRAWN && cell_px(0, 2, 18, bg, NULL, 0, 0));
	CHECK(px(PAD, PAD + CH - 1) != (0xff000000 | bg));
	end();

	/* Underlines of each form, also in a color of their own, and crossed-out
	 * text. */
	start(20, 4, 0);
	say("\033[?25l\033[1;3H\033[4m \033[0m\033[1;6H\033[4;58;2;10;200;30m \033[0m");
	say("\033[1;9H\033[9m \033[0m\033[1;12H\033[31;9mH\033[0m");
	say("\033[3;3H\033[4m\xe4\xb8\xad\033[0m\033[3;7H\033[9m\xe4\xb8\xad\033[0m");
	for (int f = UL_LINE; f <= UL_DASHED; f++) {
		char b[40];
		snprintf(b, sizeof b, "\033[2;%dH\033[4:%dm  \033[0m", 1 + 3 * f, 1 + f);
		say(b);
	}
	CHECK(frame() == FRAME_DRAWN);
	for (n = 0; look_underline_rect(UL_LINE, n, 2 * CW, CW, ASCENT, CH, &rc[n]); n++)
		;
	CHECK(n == 1 && cell_px(0, 2, 1, bg, rc, n, fg));
	CHECK(cell_px(0, 5, 1, bg, rc, n, 0x0ac81e));
	rc[0] = (struct look_rect){ 0, look_strike_y(ASCENT), CW, 1 };
	CHECK(cell_px(0, 8, 1, bg, rc, 1, fg));
	CHECK(px(PAD + 11 * CW, PAD + rc[0].y) == (0xff000000 | red));
	/* The lines go through and under both cells of a wide character. */
	rc[0].w = 2 * CW;
	CHECK(cell_px(2, 6, 2, bg, rc, 1, fg));
	for (n = 0; look_underline_rect(UL_LINE, n, 2 * CW, 2 * CW, ASCENT, CH, &rc[n]); n++)
		;
	CHECK(n == 1 && rc[0].w == 2 * CW && cell_px(2, 2, 2, bg, rc, n, fg));
	for (int f = UL_LINE; f <= UL_DASHED; f++)
		for (int c = 3 * f; c <= 3 * f + 1; c++) {
			for (n = 0; n < 32 && look_underline_rect(f, n, c * CW, CW, ASCENT, CH, &rc[n]); n++)
				;
			CHECK(n > 0 && n < 32 && cell_px(1, c, 1, bg, rc, n, fg));
		}
	end();

	/* The cursor is a block with the focus and a box without, or an underline or
	 * a bar. On a wide character it is the same from either half. */
	start(20, 4, 0);
	uint32_t cur = s.col.cursor;
	say("\033[2;5H");
	CHECK(frame() == FRAME_DRAWN && cell_px(1, 4, 1, cur, NULL, 0, 0));
	sim_focus(&s, false);
	n = look_cursor_rects(LOOK_BOX, CW, CH, rc);
	CHECK(frame() == FRAME_DRAWN && cell_px(1, 4, 1, bg, rc, n, cur));
	sim_focus(&s, true);
	say("\033[4 q");
	n = look_cursor_rects(LOOK_UNDERLINE, CW, CH, rc);
	CHECK(frame() == FRAME_DRAWN && cell_px(1, 4, 1, bg, rc, n, cur));
	say("\033[6 q");
	n = look_cursor_rects(LOOK_BAR, CW, CH, rc);
	CHECK(frame() == FRAME_DRAWN && cell_px(1, 4, 1, bg, rc, n, cur));
	CHECK(cell_px(1, 3, 1, bg, NULL, 0, 0) && cell_px(1, 5, 1, bg, NULL, 0, 0));
	say("\033[2 q\033[3;7H\xe4\xb8\xad\033[3;7H");
	CHECK(frame() == FRAME_DRAWN && cell_px(2, 6, 2, cur, NULL, 0, 0));
	say("\033[3;8H");
	CHECK(frame() == FRAME_NOTHING || cell_px(2, 6, 2, cur, NULL, 0, 0));
	sim_focus(&s, false);
	n = look_cursor_rects(LOOK_BOX, 2 * CW, CH, rc);
	CHECK(frame() == FRAME_DRAWN && cell_px(2, 6, 2, bg, rc, n, cur));
	end();

	/* SEL5. If a selection starts or ends within a wide character, the character
	 * is selected whole. */
	start(20, 4, 0);
	uint32_t sel = s.col.sel_bg;
	say("\033[?25l\033[2;3H\xe4\xb8\xad");
	sim_press(&s, 1, 3, 1000);
	sim_drag(&s, 1, 6);
	CHECK(sel != bg && frame() == FRAME_DRAWN && cell_px(1, 2, 5, sel, NULL, 0, 0));
	CHECK(cell_px(1, 0, 2, bg, NULL, 0, 0) && cell_px(1, 7, 13, bg, NULL, 0, 0));
	sim_press(&s, 1, 0, 9000);
	sim_drag(&s, 1, 2);
	CHECK(frame() == FRAME_DRAWN && cell_px(1, 0, 4, sel, NULL, 0, 0));
	CHECK(cell_px(1, 4, 16, bg, NULL, 0, 0));
	end();
}

/* DRAW5. Each allocation of draw.c fails once in turn, and then all of them. */
static void nomem_scene(void)
{
	start(20, 8, 20);
	fill(8);
	frame();
	say("\r\nnine");
	frame();
	say("\033[2;6r\033[6;1H\nregion\033[r\033[1;1Hx");
	frame();
	sim_configure(&s, s.w + 2 * CW, s.h + CH);
	sim_grid(&s);
	say("\033[8;1Hgrid\r\n");
	frame();
	say("y\r\n");
	frame();
	/* The old grid is back, but nothing is left of the rows that were shown with
	 * it. */
	sim_configure(&s, s.w - 2 * CW, s.h - CH);
	sim_grid(&s);
	frame();
	say("back");
	frame();
	sim_cells(&s, CW + 1, CH + 1, ASCENT);
	frame();
	say("z\r\nz");
	frame();
	say("\rz");
	frame();
	/* The grid changes to another and back. If there was no memory to note the
	 * rows shown with the second, those noted for the first must not count as
	 * shown. */
	sim_grid(&s);
	frame();
	sim_configure(&s, s.w + 3 * (CW + 1), s.h);
	sim_grid(&s);
	frame();
	sim_configure(&s, s.w - 3 * (CW + 1), s.h);
	sim_grid(&s);
	frame();
	say("w");
	frame();
}

static void test_nomem(void)
{
	int failed = 0;
	for (long n = 0;; n++) {
		countdown = n;
		injected = false;
		nomem_scene();
		countdown = -1;
		bool had = injected;
		right(__LINE__);
		end();
		if (!had)
			break;
		failed++;
	}
	CHECK(failed >= 5); /* four for the rows shown, and one for those that differ */

	/* DRAW9 */
	struct draw *fresh = draw_new(&(struct draw_callbacks){ 0 });
	uint32_t px[6];
	CHECK(fresh && !draw_picture_is(fresh, 0, 0, 0) && !draw_picture_is(fresh, 1, 0, 0));
	draw_picture_new(fresh, 1, px, 2, 3, 2);
	CHECK(draw_picture_is(fresh, 1, 3, 2) && !draw_picture_is(fresh, 1, 2, 2) &&
	      !draw_picture_is(fresh, 1, 3, 1) && !draw_picture_is(fresh, 0, 3, 2));
	draw_free(fresh);

	/* DRAW9 */
	countdown = 0;
	sim_drawing = true;
	struct draw *none = draw_new(&(struct draw_callbacks){ 0 });
	sim_drawing = false;
	countdown = -1;
	CHECK(!none);
	draw_free(none);

	all_fail = true;
	nomem_scene();
	/* Nothing could be kept, so each frame draws or copies everything. */
	CHECK(!s.d->pic && !s.d->differ && right(__LINE__));
	say("\033[1;1Hw");
	taken();
	CHECK(frame() == FRAME_DRAWN && took(WAY_CATCH_UP) == 0 && s.ndamage >= 1);
	say("\rw"); /* it is not known that the picture has this row, so it is drawn again */
	CHECK(frame() == FRAME_DRAWN && !took(WAY_SHOWN));
	all_fail = false;
	/* With memory again, it is kept from the next full frame on. */
	sim_cells(&s, CW, CH, ASCENT);
	CHECK(frame() == FRAME_DRAWN && s.d->pic && s.d->differ);
	say("\rw");
	frame();
	say("\rw");
	CHECK(frame() == FRAME_NOTHING && took(WAY_SHOWN) >= 1);
	end();
}

/* DRAW1, DRAW2. Random commands at random sizes, most of them output and frames. */
static void test_random(void)
{
	enum { SCENES = 550, LEN = 600 };
	static uint8_t p[LEN + 64];
	static const int ops[] = {
		SIM_SAYS, SIM_SAYS, SIM_SAYS, SIM_SAYS, SIM_SAYS, SIM_SAYS, SIM_TEXT, SIM_FRAME, SIM_FRAME,
		SIM_FRAME, SIM_FRAME, SIM_RELEASE, SIM_CONFIGURE, SIM_GRID, SIM_CELLS, SIM_PRESS,
		SIM_DRAG, SIM_DRAG, SIM_LET_GO, SIM_EXTEND, SIM_ALL, SIM_VIEW, SIM_FOCUS, SIM_NO_SCROLL,
		SIM_EVENT, SIM_EVENT, SIM_EVENT, SIM_EVENT,
	};
	unsigned frames = 0;
	for (int k = 0; k < SCENES; k++) {
		size_t i = 0;
		while (i < SIM_HEAD)
			p[i++] = (uint8_t)rnd(256);
		while (i < LEN) {
			int op = ops[rnd(sizeof ops / sizeof ops[0])];
			/* A compositor mostly holds what it shows and lets go of the
			 * other one. */
			int bits = op == SIM_FRAME ? (rnd(8) ? 1 : (int)rnd(4)) :
				   op == SIM_EVENT && !rnd(3) ? SIM_TURN : (int)rnd(16);
			if (op == SIM_CONFIGURE || op == SIM_CELLS || op == SIM_NO_SCROLL)
				if (rnd(4))
					continue; /* rarer */
			/* After these there is no picture to compare for a long
			 * time. */
			if (op == SIM_EVENT && (bits == SIM_NO_MEMORY || bits == SIM_NO_TIMER ||
						bits == SIM_SYNC_SET || bits == SIM_SYNC_ANEW ||
						bits == SIM_SYNC_PICTURE))
				if (rnd(4))
					continue;
			p[i++] = (uint8_t)(op | bits << 4);
			int nargs = op == SIM_TEXT ? 1 + 8 : op == SIM_CELLS ? 3 :
				    op == SIM_SAYS || op == SIM_VIEW ? 1 :
				    op == SIM_CONFIGURE || op == SIM_PRESS || op == SIM_DRAG ||
				    op == SIM_EXTEND ? 2 : 0;
			for (int a = 0; a < nargs; a++)
				p[i++] = (uint8_t)(op == SIM_TEXT && a == 0 ? 8 : rnd(256));
		}
		if (!sim_scene(&s, p, i))
			continue;
		frames += s.frames;
		if (!right(__LINE__)) {
			fprintf(stderr, "test_draw: scene %d, its bytes:", k);
			for (size_t j = 0; j < i; j++)
				fprintf(stderr, " %02x", p[j]);
			fprintf(stderr, "\n");
			end();
			return;
		}
		end();
	}
	CHECK(frames > 20 * SCENES);
	printf("test_draw: random, %d scenes, %u frames\n", SCENES, frames);
}

/* CHECK11. The scenes above took each way to get a picture. */
static void test_ways(void)
{
	static const char *const name[WAY_COUNT] = {
		"full", "catch-up", "lag", "scroll", "scroll-copy", "region", "whole",
		"anew", "too-tall", "same", "shown", "none", "sel-ends",
	};
	for (int w = 0; w < WAY_COUNT; w++) {
		checks++;
		if (!total[w]) {
			fprintf(stderr, "test_draw.c:%d: FAIL: no scene took the way %s\n", __LINE__, name[w]);
			failures++;
		}
	}
}

int main(void)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	/* Without UTF-8, no wide character would be drawn. */
	start(4, 1, 0);
	say("\xe4\xb8\xad");
	int len;
	CHECK(vt_view_line(s.vt, 0, &len)[0].attr & ATTR_WIDE);
	end();
	test_check();
	test_frames();
	test_cursor();
	test_scroll();
	test_region();
	test_too_tall();
	test_pictures();
	test_grid();
	test_selection();
	test_cells();
	test_lost();
	test_row();
	test_nomem();
	test_ways(); /* before the random scenes, as each way has a scene of its own */
	test_random();
	printf("test_draw: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
