/* test_sel.c - the selection over the lines of the VT core, without a window: make
 * check */
#define _GNU_SOURCE
#include <limits.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paste.h"
#include "sel_priv.h"
#include "tests/selsame.h"
#include "vt_priv.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* Makes one allocation fail, once countdown others have succeeded. -1 is for none. */
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t sz);
void *__real_realloc(void *p, size_t n);
static long countdown = -1;
static bool injected;
static bool inject(void)
{
	if (countdown < 0 || countdown-- > 0)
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

static void nop_write(void *ud, const char *b, size_t n) { (void)ud; (void)b; (void)n; }

static struct vt *mk(int cols, int rows, int hist)
{
	struct vt_callbacks cb = { .write = nop_write };
	struct vt *vt = vt_new(cols, rows, hist, &cb);
	if (!vt) {
		fprintf(stderr, "test_sel: no vt\n");
		exit(1);
	}
	return vt;
}

static void w(struct vt *vt, const char *s)
{
	vt_write(vt, s, strlen(s));
}

/* Returns row r of the screen as an absolute line. */
static int64_t line(const struct vt *vt, int r)
{
	return (int64_t)vt->scrolled + r;
}

/* Returns which of the screen's first eight rows are marked, as bits, and clears the
 * marks. */
static unsigned marks(struct vt *vt)
{
	unsigned m = 0;
	for (int r = 0; r < vt->rows; r++)
		m |= (unsigned)vt->dirty[r] << r;
	memset(vt->dirty, 0, (size_t)vt->rows);
	return m;
}

static struct sel sel_of(int mode, int64_t aa, int ac, int64_t ea, int ec)
{
	return (struct sel){ .active = true, .mode = mode, .aa = aa, .ac = ac, .ea = ea, .ec = ec };
}

/* Returns s with its range, as a press or a drag leaves it. A selection by
 * characters needs no VT core, as it looks at no text. */
static struct sel fit(const struct vt *vt, struct sel s)
{
	sel_fit(vt, &s);
	return s;
}

static void check_text(int ln, const struct vt *vt, struct sel s, const char *want)
{
	sel_fit(vt, &s);
	char *got = sel_text(vt, &s);
	checks++;
	if (got && want && !strcmp(got, want)) {
		free(got);
		return;
	}
	if (!got && !want)
		return;
	failures++;
	fprintf(stderr, "%s:%d: FAIL: selection \"%s\", expected \"%s\"\n", __FILE__, ln,
		got ? got : "(null)", want ? want : "(null)");
	free(got);
}
#define TEXT(vt, s, want) check_text(__LINE__, vt, s, want)

/* Finds the columns of the word that a double click at col in row 0 selects. */
static void word_at(struct vt *vt, int col, int *bc, int *ec)
{
	struct sel s = sel_of(SEL_WORD, line(vt, 0), col, line(vt, 0), col);
	sel_fit(vt, &s);
	*bc = s.ca;
	*ec = s.cb;
}
#define WORD(vt, col, b, e) do { int b_, e_; word_at(vt, col, &b_, &e_); \
	checks++; if (b_ != (b) || e_ != (e)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: word at %d is %d..%d, expected %d..%d\n", \
		__FILE__, __LINE__, col, b_, e_, b, e); } } while (0)

static void test_range(void)
{
	struct vt *vt = mk(20, 4, 10);
	/* SEL1. The end is before the anchor. */
	struct sel s = sel_of(SEL_CHAR, 5, 7, 5, 2);
	sel_fit(vt, &s);
	CHECK(s.ra == 5 && s.ca == 2 && s.rb == 5 && s.cb == 7);
	s = sel_of(SEL_CHAR, 6, 1, 4, 9);
	sel_fit(vt, &s);
	CHECK(s.ra == 4 && s.ca == 9 && s.rb == 6 && s.cb == 1);
	s = sel_of(SEL_CHAR, 4, 3, 6, 1);
	sel_fit(vt, &s);
	CHECK(s.ra == 4 && s.ca == 3 && s.rb == 6 && s.cb == 1);
	/* SEL2 */
	s = sel_of(SEL_LINE, 6, 4, 4, 9);
	sel_fit(vt, &s);
	CHECK(s.ra == 4 && s.ca == 0 && s.rb == 6 && s.cb == INT_MAX);
	vt_free(vt);

	vt = mk(30, 4, 10);
	/*          0         1         2
	 *          012345678901234567890123456789 */
	w(vt, "foo bar(baz)   x \"q\" /usr/b:12"); /* SEL3, SEL4 */
	WORD(vt, 0, 0, 2);
	WORD(vt, 2, 0, 2);
	WORD(vt, 5, 4, 6);
	/* Brackets and quotes stand alone. A word between them is selected without
	 * them. */
	WORD(vt, 7, 7, 7);
	WORD(vt, 9, 8, 10);
	WORD(vt, 11, 11, 11);
	WORD(vt, 17, 17, 17);
	WORD(vt, 18, 18, 18);
	/* Blanks. */
	WORD(vt, 13, 12, 14);
	WORD(vt, 3, 3, 3);
	/* A path. */
	WORD(vt, 23, 21, 29);
	WORD(vt, 29, 21, 29);
	vt_free(vt);

	/* Behind the end of a short line in the history there are blanks up to the
	 * edge. */
	vt = mk(10, 3, 10);
	w(vt, "ab\r\n\r\n\r\n\r\n");
	struct sel h = sel_of(SEL_WORD, line(vt, 0) - 2, 5, line(vt, 0) - 2, 5);
	sel_fit(vt, &h);
	CHECK(h.ca == 2 && h.cb == 9);
	h.ac = h.ec = 0;
	sel_fit(vt, &h);
	CHECK(h.ca == 0 && h.cb == 1);
	vt_free(vt);

	/* SEL4: characters beyond ASCII belong to words. */
	vt = mk(20, 3, 0);
	w(vt, "x gr\xc3\xbc\xc3\x9f" "e y");
	WORD(vt, 3, 2, 6);
	WORD(vt, 7, 7, 7);
	vt_free(vt);

	/* U+0122 ends in the byte of '"', and U+012C in that of ','. Both are
	 * letters. */
	vt = mk(20, 3, 0);
	w(vt, "a\xc4\xa2" "b c\xc4\xac" "d");
	WORD(vt, 0, 0, 2);
	WORD(vt, 4, 4, 6);
	vt_free(vt);

	/* Other characters stand alone, also next to each other. A comma is one. */
	vt = mk(20, 3, 0);
	w(vt, "x((y a,b");
	WORD(vt, 2, 2, 2);
	WORD(vt, 1, 1, 1);
	WORD(vt, 5, 5, 5);
	WORD(vt, 6, 6, 6);
	WORD(vt, 7, 7, 7);
	vt_free(vt);

	/* SEL3, SEL4. Each delimiter stands alone, and so does a letter between two
	 * of them. */
	static const char delims[] = "\"'`()[]{}<>|;,";
	vt = mk(40, 3, 0);
	for (const char *d = delims; *d; d++) {
		char b[3] = { 'a', *d, 0 };
		w(vt, b);
	}
	w(vt, "a");
	for (int col = 0; col <= 2 * (int)strlen(delims); col++)
		WORD(vt, col, col, col);
	vt_free(vt);

	/* SEL3. The end grows in its own line, and not in the anchor's. */
	vt = mk(20, 3, 0);
	w(vt, "foo\r\n  baz qux");
	s = sel_of(SEL_WORD, line(vt, 0), 1, line(vt, 1), 7);
	sel_fit(vt, &s);
	CHECK(s.ra == line(vt, 0) && s.ca == 0 && s.rb == line(vt, 1) && s.cb == 8);
	vt_free(vt);
}

static bool covers(int64_t ba, int bc, int64_t ea, int ec, int64_t abs, int col, int span)
{
	return sel_covers(&(struct sel_range){ .ba = ba, .bc = bc, .ea = ea, .ec = ec }, abs, col, span);
}

/* SEL4, SEL5. The right half of a wide character belongs to the left one. */
static void test_range_wide(void)
{
	struct vt *vt = mk(20, 3, 0);
	/* 日 is in columns 2 and 3, 本 in 4 and 5, 語 in 6 and 7. */
	w(vt, "a \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e b");
	WORD(vt, 2, 2, 7);
	WORD(vt, 4, 2, 7);
	WORD(vt, 7, 2, 7);
	WORD(vt, 3, 2, 7);
	TEXT(vt, sel_of(SEL_WORD, line(vt, 0), 5, line(vt, 0), 5), "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
	TEXT(vt, sel_of(SEL_WORD, line(vt, 0), 3, line(vt, 0), 3), "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
	/* The blank behind a right half is a blank. */
	WORD(vt, 8, 8, 8);
	/* Begins on the right half of 日, which is highlighted and copied whole. */
	int64_t l0 = line(vt, 0);
	CHECK(covers(l0, 3, l0, 4, l0, 2, 2));
	TEXT(vt, sel_of(SEL_CHAR, l0, 3, l0, 4), "\xe6\x97\xa5\xe6\x9c\xac");
	TEXT(vt, sel_of(SEL_CHAR, l0, 5, l0, 3), "\xe6\x97\xa5\xe6\x9c\xac");
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 3), "a \xe6\x97\xa5"); /* ends on a right half */
	TEXT(vt, sel_of(SEL_CHAR, l0, 7, l0, 9), "\xe8\xaa\x9e b");
	vt_free(vt);
}

static void test_covers(void)
{
	/* SEL1. The range includes both of its ends. */
	CHECK(!covers(3, 4, 5, 2, 2, 10, 1));
	CHECK(!covers(3, 4, 5, 2, 3, 3, 1));
	CHECK(covers(3, 4, 5, 2, 3, 4, 1));
	CHECK(covers(3, 4, 5, 2, 3, 79, 1));
	CHECK(covers(3, 4, 5, 2, 4, 0, 1));
	CHECK(covers(3, 4, 5, 2, 5, 2, 1));
	CHECK(!covers(3, 4, 5, 2, 5, 3, 1));
	CHECK(!covers(3, 4, 5, 2, 6, 0, 1));
	/* SEL5. Either half is enough for a wide character. */
	CHECK(covers(3, 4, 5, 2, 3, 3, 2));
	CHECK(!covers(3, 4, 5, 2, 3, 2, 2));
	CHECK(covers(3, 4, 5, 2, 5, 2, 2));
	/* One cell. */
	CHECK(covers(7, 5, 7, 5, 7, 5, 1));
	CHECK(!covers(7, 5, 7, 5, 7, 4, 1));
	CHECK(!covers(7, 5, 7, 5, 7, 6, 1));
	/* SEL2 */
	CHECK(covers(7, 0, 8, INT_MAX, 8, 1000, 1));
}

/* SEL7, SEL17. At another width, the history's lines are laid out anew (RESIZE.md
 * R1), and each is still copied as one. The screens are cut and padded (R3, R4). A
 * wider window keeps their joins, so their lines are copied as one too. A cleared
 * screen no longer goes on from the history. */
static void test_text_wider(void)
{
	struct vt *vt = mk(10, 6, 10);
	w(vt, "0123456789abcdefghijklmno\r\n\r\n\r\n\r\n\r\n\r\n");
	int64_t h = vt_abs_first(vt);
	CHECK(vt->hist_count == 3);
	CHECK(vt_resize(vt, 20, 6) && vt->hist_count == 2 && vt_abs_first(vt) == h);
	TEXT(vt, sel_of(SEL_CHAR, h, 0, h, 19), "0123456789abcdefghij");
	TEXT(vt, sel_of(SEL_CHAR, h, 0, h, 18), "0123456789abcdefghi");
	TEXT(vt, sel_of(SEL_LINE, h, 0, h, 0), "0123456789abcdefghijklmno");
	TEXT(vt, sel_of(SEL_LINE, h, 0, h + 1, 0), "0123456789abcdefghijklmno");
	TEXT(vt, sel_of(SEL_CHAR, h, 5, h + 1, 2), "56789abcdefghijklm");
	CHECK(vt_resize(vt, 7, 6) && vt->hist_count == 4);
	TEXT(vt, sel_of(SEL_LINE, h, 0, h + 3, 0), "0123456789abcdefghijklmno");
	CHECK(vt_resize(vt, 30, 6) && vt->hist_count == 1);
	TEXT(vt, sel_of(SEL_LINE, h, 0, h, 0), "0123456789abcdefghijklmno");
	vt_free(vt);

	for (int alt = 0; alt < 2; alt++) {
		vt = mk(10, 4, 10);
		w(vt, alt ? "\033[?47h" : "");
		w(vt, "0123456789abcdefghijklmno");
		CHECK(vt_resize(vt, 20, 4));
		int64_t l0 = line(vt, 0);
		TEXT(vt, sel_of(SEL_LINE, l0, 0, l0 + 2, 0), "0123456789abcdefghijklmno");
		TEXT(vt, sel_of(SEL_CHAR, l0, 5, l0 + 1, 15), "56789abcdefghij");
		vt_free(vt);
	}

	/* R2. Wide characters that did not fit at the end of a row come out of the
	 * history as they went in, at any width, without the cells that stayed
	 * empty. */
	vt = mk(9, 4, 10);
	w(vt, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"
	      "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\r\n\r\n\r\n\r\n");
	CHECK(vt->hist_count == 3);
	static const int widths[] = { 9, 30, 12, 7, 2 };
	for (size_t i = 0; i < sizeof widths / sizeof *widths; i++) {
		struct sel all = { 0 };
		CHECK(vt_resize(vt, widths[i], 4) && sel_all(vt, &all));
		TEXT(vt, all,
		     "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"
		     "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e");
	}
	vt_free(vt);

	/* What ends a line that went on: DCH that empties the last column, as bash
	 * does for Delete in a full row. In a window that grew wider, also erasing
	 * from behind the wrap to the end, and text written behind it. This uses the
	 * alternate screen, where the wrap then stays in the middle of the row
	 * (RESIZE.md R3). */
	static const char *const ends[] = {
		"\033[1;3H\033[P",                     /* DCH, with 10 columns */
		"\033[1;3H\033[3P",
		"*\033[1;15H\033[K",                   /* EL, in the wider window */
		"*\033[1;12H\033[3X\033[1;18H\033[X\033[1;20H\033[X", /* ECH to the end */
		"*\033[1;13Hx",                        /* text behind the join */
	};
	int64_t l0;
	for (size_t i = 0; i < sizeof ends / sizeof *ends; i++) {
		vt = mk(10, 4, 10);
		w(vt, "\033[?47h0123456789abcdefghij");
		const char *e = ends[i];
		if (*e == '*') {
			CHECK(vt_resize(vt, 20, 4));
			e++;
		}
		w(vt, e);
		w(vt, "\033[2;1H\033[2Kfoo");
		l0 = line(vt, 0);
		struct sel both = fit(vt, sel_of(SEL_LINE, l0, 0, l0 + 1, 0));
		char *got = sel_text(vt, &both);
		checks++;
		if (!got || !strchr(got, '\n')) {
			failures++;
			fprintf(stderr, "%s:%d: FAIL: case %zu joined: \"%s\"\n", __FILE__, __LINE__,
				i, got ? got : "(null)");
		}
		free(got);
		vt_free(vt);
	}
	/* If ECH stops before the end, the line goes on. */
	vt = mk(10, 4, 10);
	w(vt, "\033[?47h0123456789abcdefghij");
	CHECK(vt_resize(vt, 20, 4));
	w(vt, "\033[1;12H\033[2X\033[2;1H\033[2Kfoo");
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_LINE, l0, 0, l0 + 1, 0), "0123456789foo");
	vt_free(vt);
	/* I2. The line also goes on if an erase or a shift put blanks in a color
	 * behind the wrap. */
	vt = mk(10, 4, 10);
	w(vt, "\033[?47h0123456789abcdefghij");
	CHECK(vt_resize(vt, 20, 4));
	w(vt, "\033[41m\033[1;13H\033[3@\033[m\033[2;1H\033[2Kfoo");
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_LINE, l0, 0, l0 + 1, 0), "0123456789foo");
	vt_free(vt);

	vt = mk(10, 3, 10);
	w(vt, "0123456789abcdefghijklmnopqrstuvwxyz");
	w(vt, "\033[2J\033[Hxyz");
	h = vt_abs_first(vt);
	TEXT(vt, sel_of(SEL_LINE, h, 0, line(vt, 0), 0), "0123456789\nxyz");
	vt_free(vt);
}

/* SEL6 to SEL8 */
static void test_text(void)
{
	struct vt *vt = mk(10, 4, 10);
	w(vt, "hello wor\r\nab   \r\n\r\n  x");
	int64_t l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 4), "hello");
	TEXT(vt, sel_of(SEL_CHAR, l0, 4, l0, 0), "hello");
	TEXT(vt, sel_of(SEL_CHAR, l0, 6, l0 + 1, 1), "wor\nab");
	TEXT(vt, sel_of(SEL_CHAR, l0 + 1, 0, l0 + 3, 9), "ab\n\n  x");
	TEXT(vt, sel_of(SEL_LINE, l0 + 3, 5, l0, 2), "hello wor\nab\n\n  x");
	TEXT(vt, sel_of(SEL_CHAR, l0 + 1, 3, l0 + 1, 4), "");
	/* SEL6 */
	struct sel off = sel_of(SEL_CHAR, l0, 0, l0, 4);
	off.active = false;
	CHECK(sel_text(vt, &off) == NULL);
	vt_free(vt);

	/* SEL7 */
	vt = mk(5, 4, 10);
	w(vt, "abcdefgh\r\nab  cd ef");
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_LINE, l0, 0, l0 + 1, 0), "abcdefgh");
	TEXT(vt, sel_of(SEL_LINE, l0 + 2, 0, l0 + 3, 0), "ab  cd ef");
	/* A selection that ends before the wrap. */
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 2), "abc");
	vt_free(vt);

	/* An inserted blank and character push the end off the row, which still
	 * joins the next one. */
	vt = mk(5, 4, 10);
	w(vt, "abcdefgh\033[1;2H\033[@\033[4hX\033[4l");
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_LINE, l0, 0, l0 + 1, 0), "aX bcfgh");
	vt_free(vt);

	/* SEL5. Wide characters come once, and cells that were never written come as
	 * blanks. */
	vt = mk(12, 3, 10);
	w(vt, "\xe6\x97\xa5\xe6\x9c\xac" "a\033[3Cb");
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_LINE, l0, 0, l0, 0), "\xe6\x97\xa5\xe6\x9c\xac" "a   b");
	vt_free(vt);

	/* From before the first line of the history. */
	vt = mk(10, 2, 3);
	for (int i = 0; i < 8; i++) {
		char b[16];
		snprintf(b, sizeof b, "line%d\r\n", i);
		w(vt, b);
	}
	w(vt, "end");
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_LINE, l0 - 3, 0, l0 + 1, 0), "line4\nline5\nline6\nline7\nend");
	TEXT(vt, sel_of(SEL_LINE, l0 - 10, 0, l0 - 3, 0), "line4");
	TEXT(vt, sel_of(SEL_LINE, l0 - 10, 0, l0 - 9, 0), "");
	/* The line is shorter than the screen. */
	TEXT(vt, sel_of(SEL_CHAR, l0 - 1, 2, l0 - 1, 9), "ne6");
	vt_free(vt);
}

/* SEL23. A letter that came as a base and marks is copied like that, and one that
 * came whole stays whole. */
static void test_text_apart(void)
{
	static const char *const in[] = {
		"Mu\xcc\x88ller.txt", "M\xc3\xbcller.txt", "e\xcc\x82\xcc\x81 \xe1\xba\xbf",
		"u\xcc\x88\xe7\x95\x8co\xcc\x88",
	};
	for (size_t i = 0; i < sizeof in / sizeof *in; i++) {
		struct vt *vt = mk(20, 3, 10);
		w(vt, in[i]);
		int64_t l0 = line(vt, 0);
		TEXT(vt, sel_of(SEL_LINE, l0, 0, l0, 0), in[i]);
		w(vt, "\r\n\n\n\n"); /* out of the history too */
		TEXT(vt, sel_of(SEL_LINE, l0, 0, l0, 0), in[i]);
		vt_free(vt);
	}
}

/* SEL8. The letters are the cases of RULES.md MEAS1, with 20 columns. */
static void test_text_blanks(void)
{
	char b20[21];
	memset(b20, ' ', 20);
	b20[20] = 0;
	char buf[64];

	/* A: the blank before a character of the row is kept */
	struct vt *vt = mk(20, 4, 0);
	w(vt, "abc x");
	int64_t l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 3), "abc ");
	vt_free(vt);
	/* C, O: blanks with nothing behind them in the row are dropped */
	vt = mk(20, 4, 0);
	w(vt, "abc   \r\n");
	TEXT(vt, sel_of(SEL_CHAR, line(vt, 0), 0, line(vt, 0), 4), "abc");
	vt_free(vt);

	/* E, M: abc, 20 blanks and x are one line over two rows */
	vt = mk(20, 4, 0);
	snprintf(buf, sizeof buf, "abc%sx", b20);
	w(vt, buf);
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0 + 1, 1), "abc                   ");
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 10), "abc        ");
	vt_free(vt);

	/* N, J, K: abc and 20 blanks. The first row goes on and keeps its blanks,
	 * and the last one ends the line. */
	vt = mk(20, 4, 0);
	snprintf(buf, sizeof buf, "abc%s", b20);
	w(vt, buf);
	l0 = line(vt, 0);
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 10), "abc        ");
	TEXT(vt, sel_of(SEL_CHAR, l0, 0, l0, 19), "abc                 ");
	TEXT(vt, sel_of(SEL_LINE, l0, 0, l0 + 1, 0), "abc                 ");
	vt_free(vt);
}

static void test_text_nomem(void)
{
	struct vt *vt = mk(80, 30, 0);
	for (int i = 0; i < 29; i++)
		w(vt, "the quick brown fox jumps over the lazy dog, \xc3\xa4\xc3\xb6\xc3\xbc\r\n");
	struct sel s = fit(vt, sel_of(SEL_LINE, line(vt, 0), 0, line(vt, 29), 0));
	int failed = 0;
	for (long n = 0;; n++) {
		countdown = n;
		injected = false;
		char *t = sel_text(vt, &s);
		countdown = -1;
		if (!injected) {
			CHECK(t && strlen(t) == 29 * 52); /* 51 bytes and a newline each */
			free(t);
			break;
		}
		failed++;
		if (t) {
			CHECK(!t);
			free(t);
		}
	}
	CHECK(failed >= 3);
	vt_free(vt);

	/* The first row is full, at each width up to 600. At some of them, the
	 * newline behind it is what needs more memory. If there is none, nothing is
	 * copied. */
	char row[604];
	for (int len = 1; len <= 600; len++) {
		vt = mk(len, 3, 0);
		memset(row, 'x', (size_t)len);
		memcpy(row + len, "\r\ny", 4);
		w(vt, row);
		s = fit(vt, sel_of(SEL_LINE, line(vt, 0), 0, line(vt, 1), 0));
		for (long n = 0;; n++) {
			countdown = n;
			injected = false;
			char *t = sel_text(vt, &s);
			countdown = -1;
			if (!injected) {
				CHECK(t && strlen(t) == (size_t)len + 2);
				free(t);
				break;
			}
			if (t) {
				CHECK(!t);
				free(t);
			}
		}
		vt_free(vt);
	}
}

/* SEL9 */
static void test_mark(void)
{
	struct vt *vt = mk(10, 5, 20);
	for (int i = 0; i < 12; i++)
		w(vt, "x\r\n");
	int64_t l0 = line(vt, 0);
	memset(vt->dirty, 0, 5);
	sel_mark_lines(vt, l0 + 3, l0 + 1);
	CHECK(!vt->dirty[0] && vt->dirty[1] && vt->dirty[2] && vt->dirty[3] && !vt->dirty[4]);
	memset(vt->dirty, 0, 5);
	sel_mark_lines(vt, l0 - 5, l0);
	CHECK(vt->dirty[0] && !vt->dirty[1]);
	memset(vt->dirty, 0, 5);
	sel_mark_lines(vt, l0 + 4, l0 + 100);
	CHECK(!vt->dirty[3] && vt->dirty[4]);
	memset(vt->dirty, 0, 5);
	sel_mark_lines(vt, l0 - 9, l0 - 1);
	sel_mark_lines(vt, l0 + 5, l0 + 9);
	CHECK(!memchr(vt->dirty, 1, 5));
	/* Scrolled back by 2, line l0 is shown in row 2. */
	vt_scroll_view(vt, 2);
	memset(vt->dirty, 0, 5);
	sel_mark_lines(vt, l0, l0);
	CHECK(!vt->dirty[1] && vt->dirty[2] && !vt->dirty[3]);
	memset(vt->dirty, 0, 5);
	sel_mark_lines(vt, l0 - 2, l0 - 2);
	CHECK(vt->dirty[0] && !vt->dirty[1]);
	vt_free(vt);
}

/* SEL10 */
static void test_sel_mark(void)
{
	struct vt *vt = mk(10, 6, 0);
	int64_t l0 = line(vt, 0);
	struct sel s = fit(vt, (struct sel){ .mode = SEL_CHAR, .aa = l0 + 4, .ac = 2, .ea = l0 + 2, .ec = 7 });
	memset(vt->dirty, 0, 6);
	sel_mark(vt, &s);
	CHECK(!memchr(vt->dirty, 1, 6));
	s.active = true;
	sel_mark(vt, &s);
	CHECK(!vt->dirty[1] && vt->dirty[2] && vt->dirty[3] && vt->dirty[4] && !vt->dirty[5]);
	memset(vt->dirty, 0, 6);
	s.mode = SEL_LINE;
	s.aa = s.ea = l0;
	sel_fit(vt, &s);
	sel_mark(vt, &s);
	CHECK(vt->dirty[0] && !memchr(vt->dirty + 1, 1, 5));
	vt_free(vt);
}

/* SEL11, SEL12 */
static void test_clicks(void)
{
	struct sel s = { 0 };
	struct vt *vt = mk(10, 4, 0); /* blank, as the text does not matter here */
	enum { D = 400 };
	sel_press(vt, &s, 1000, 7, 3, D);
	CHECK(s.clicks.count == 1 && s.mode == SEL_CHAR && !s.active && s.dragging);
	CHECK(s.aa == 7 && s.ea == 7 && s.ac == 3 && s.ec == 3);
	sel_press(vt, &s, 1399, 7, 3, D);
	CHECK(s.clicks.count == 2 && s.mode == SEL_WORD && s.active);
	sel_press(vt, &s, 1500, 7, 3, D);
	CHECK(s.clicks.count == 3 && s.mode == SEL_LINE && s.active);
	sel_press(vt, &s, 1600, 7, 3, D);
	CHECK(s.clicks.count == 1 && s.mode == SEL_CHAR && !s.active);
	sel_press(vt, &s, 1900, 7, 3, D);
	sel_press(vt, &s, 2250, 7, 3, D);
	CHECK(s.clicks.count == 3);
	/* too late, another cell, another line */
	sel_press(vt, &s, 3000, 7, 3, D);
	sel_press(vt, &s, 3400, 7, 3, D);
	CHECK(s.clicks.count == 1);
	sel_press(vt, &s, 3500, 7, 4, D);
	CHECK(s.clicks.count == 1);
	sel_press(vt, &s, 3600, 8, 4, D);
	CHECK(s.clicks.count == 1);
	/* The millisecond clock has 32 bits and wraps in between. */
	sel_press(vt, &s, 0xffffff00u, 1, 1, D);
	sel_press(vt, &s, 0x10, 1, 1, D);
	CHECK(s.clicks.count == 2);
	/* A press begins a new selection in its place. */
	s = sel_of(SEL_LINE, 1, 2, 9, 9);
	s.clicks = (struct clicks){ 0 };
	sel_press(vt, &s, 50000, 4, 5, D);
	CHECK(s.aa == 4 && s.ea == 4 && s.ac == 5 && s.ec == 5 && !s.active);

	/* SEL13 */
	s = sel_of(SEL_WORD, 3, 4, 3, 6);
	sel_extend(vt, &s, 9, 1);
	CHECK(s.aa == 3 && s.ac == 4 && s.ea == 9 && s.ec == 1 && s.mode == SEL_WORD &&
	      s.active && s.dragging);
	vt_free(vt);
}

/* SEL14, SEL15 */
static void test_drag(void)
{
	struct vt *vt = mk(10, 8, 0);
	int64_t l0 = line(vt, 0);
	struct sel s = { 0 };
	sel_press(vt, &s, 1000, l0 + 2, 3, 400);
	memset(vt->dirty, 0, 8);
	CHECK(sel_drag(vt, &s, l0 + 4, 1));
	CHECK(s.active && s.ea == l0 + 4 && s.ec == 1);
	CHECK(!vt->dirty[1] && vt->dirty[2] && vt->dirty[3] && vt->dirty[4] && !vt->dirty[5]);
	memset(vt->dirty, 0, 8);
	CHECK(!sel_drag(vt, &s, l0 + 4, 1));
	CHECK(!memchr(vt->dirty, 1, 8));
	/* Marked are the rows from the old end to the new one, and the anchor's. */
	CHECK(sel_drag(vt, &s, l0 + 6, 0));
	CHECK(vt->dirty[2] && !vt->dirty[3] && vt->dirty[4] && vt->dirty[5] && vt->dirty[6] &&
	      !vt->dirty[7]);
	/* Within a row. */
	memset(vt->dirty, 0, 8);
	CHECK(sel_drag(vt, &s, l0 + 6, 5));
	CHECK(vt->dirty[2] && vt->dirty[6] && !vt->dirty[5]);
	vt_free(vt);
}

/* SEL14, SEL15. Over random text, views and drags, each row whose highlight changed
 * with the drag is marked. This compares the cells that sel_covers() has before and
 * after. */
static void test_drag_marks(void)
{
	static const char *words[] = {
		"foo", "x", "(", ")", "\"", "  ", " ", "\xe6\x97\xa5", "\xc3\xbc" "ber", "a-b",
		"\xe6\x9c\xac\xe8\xaa\x9e",
	};
	enum { COLS = 12, ROWS = 6 };
	long missed = 0, drags = 0;
	for (int round = 0; round < 300; round++) {
		struct vt *vt = mk(COLS, ROWS, 20);
		int lines = 4 + (int)rnd(20);
		for (int i = 0; i < lines; i++) {
			int n = (int)rnd(6);
			for (int k = 0; k < n; k++)
				w(vt, words[rnd(sizeof words / sizeof words[0])]);
			if (i + 1 < lines)
				w(vt, "\r\n");
		}
		vt_scroll_view(vt, (int)rnd(vt->hist_count + 1));
		int64_t top = (int64_t)vt->scrolled - vt->view;
		struct sel s = { 0 };
		uint32_t time = 1000;
		for (int step = 0; step < 40; step++) {
			int64_t abs = top + rnd(ROWS);
			int col = (int)rnd(COLS);
			if (rnd(8) == 0 || !s.dragging) {
				int n = 1 + (int)rnd(3);
				for (int k = 0; k < n; k++)
					sel_press(vt, &s, time += 10, abs, col, 400);
				time += 1000;
				continue;
			}
			bool before[ROWS][COLS], changed = false;
			for (int r = 0; r < ROWS; r++)
				for (int x = 0; x < COLS; x++)
					before[r][x] = s.active && covers(s.ra, s.ca, s.rb, s.cb, top + r, x, 1);
			memset(vt->dirty, 0, ROWS);
			bool moved = sel_drag(vt, &s, abs, col);
			drags++;
			for (int r = 0; r < ROWS; r++) {
				bool differs = false;
				for (int x = 0; x < COLS; x++)
					differs |= before[r][x] != covers(s.ra, s.ca, s.rb, s.cb, top + r, x, 1);
				changed |= differs;
				if (differs && !vt->dirty[r])
					missed++;
			}
			if (changed && !moved)
				missed++;
		}
		vt_free(vt);
	}
	CHECK(drags > 1000);
	CHECK(missed == 0);
}

/* SEL18. Returns whether this output ends the selection s. */
static bool overwritten_by(struct sel s, const char *out)
{
	struct vt *vt = vt_new(20, 5, 100, NULL);
	vt_write(vt, "one\r\ntwo\r\nthree\r\nfour\r\nfive", 26);
	int64_t base = (int64_t)vt->scrolled;
	s.aa += base, s.ea += base;
	sel_fit(vt, &s);
	vt_changed_start(vt);
	sel_hold(vt, &s);
	vt_write(vt, out, strlen(out));
	bool r = sel_overwritten(&s, vt);
	vt_free(vt);
	return r;
}

/* SEL18. A selected line scrolls into the history, and there is no memory for it.
 * That ends the selection, which would copy nothing. */
static void test_lost(void)
{
	for (int fails = 0; fails < 2; fails++) {
		struct vt *vt = mk(12, 5, 10);
		vt_write(vt, "text\033[5;1H", 10);
		struct sel s = fit(vt, sel_of(SEL_LINE, 0, 0, 0, 0));
		vt_changed_start(vt);
		sel_hold(vt, &s);
		countdown = fails ? 0 : -1;
		injected = false;
		vt_write(vt, "\n", 1);
		countdown = -1;
		CHECK(injected == (fails == 1) && sel_overwritten(&s, vt) == (fails == 1));
		char *t = sel_text(vt, &s);
		CHECK(t && !strcmp(t, fails ? "" : "text"));
		free(t);
		vt_free(vt);
	}
}

/* Selects the first row, of 12 columns, after setup, and then writes out. The text
 * of the selection must be the string before, and then the string after. Returns
 * whether out ends the selection. */
static bool join_ends(const char *setup, const char *out, const char *before, const char *after)
{
	struct vt *vt = vt_new(12, 5, 100, NULL);
	vt_write(vt, setup, strlen(setup));
	struct sel s = { .active = true, .mode = SEL_LINE, .aa = (int64_t)vt->scrolled,
			 .ea = (int64_t)vt->scrolled, .ra = (int64_t)vt->scrolled,
			 .rb = (int64_t)vt->scrolled, .cb = INT_MAX }; /* the first row alone */
	char *t = sel_text(vt, &s);
	CHECK(t && !strcmp(t, before));
	free(t);
	vt_changed_start(vt);
	sel_hold(vt, &s);
	vt_write(vt, out, strlen(out));
	bool r = sel_overwritten(&s, vt);
	t = sel_text(vt, &s);
	CHECK(t && !strcmp(t, after));
	free(t);
	vt_free(vt);
	return r;
}

/* SEL18. A selection that is done ends once all its lines have fallen out of the
 * history, and not before. */
static void test_fell_out(void)
{
	struct vt *vt = vt_new(20, 5, 3, NULL);
	const char *text = "one\r\ntwo\r\nthree\r\nfour\r\nfive";
	vt_write(vt, text, strlen(text));
	int64_t s0 = (int64_t)vt->scrolled;
	struct sel all = fit(vt, sel_of(SEL_LINE, s0, 0, s0 + 1, 0));
	struct sel some = fit(vt, sel_of(SEL_LINE, s0, 0, s0 + 4, 0));
	struct sel drag = all;
	drag.dragging = true;
	vt_changed_start(vt);
	sel_hold(vt, &some);
	vt_write(vt, "\n\n\n\n\n", 5); /* lines s0 and s0 + 1 fall out, and the others stay */
	CHECK(vt_abs_first(vt) == s0 + 2);
	CHECK(sel_overwritten(&all, vt) && !sel_overwritten(&some, vt) && !sel_overwritten(&drag, vt));
	char *t = sel_text(vt, &some);
	CHECK(t && !strcmp(t, "three\nfour\nfive"));
	free(t);
	vt_free(vt);
}

static void test_overwritten(void)
{
	/* rows 1 to 3, selected downwards and upwards */
	struct sel s = { .active = true, .mode = SEL_CHAR, .aa = 3, .ac = 3, .ea = 1, .ec = 1 };
	for (int turn = 0; turn < 2; turn++) {
		CHECK(overwritten_by(s, "\033[2;1Hx") && overwritten_by(s, "\033[4;1Hx"));
		CHECK(overwritten_by(s, "\033[3;20Hx")); /* beside the selected columns */
		CHECK(overwritten_by(s, "\033[2;1H\033[K") && overwritten_by(s, "\033[2J"));
		CHECK(!overwritten_by(s, "\033[1;1Hx") && !overwritten_by(s, "\033[5;1Hx"));
		/* Above it and below it at once. */
		CHECK(!overwritten_by(s, "\033[1;1Hx\033[5;1Hy"));
		CHECK(!overwritten_by(s, "\033[1;10H\033[3;8H")); /* only moves the cursor */
		/* The screen switches, and back at once. */
		CHECK(overwritten_by(s, "\033[?1049h\033[?1049l"));
		s.aa = 1, s.ea = 3;
	}
	/* Output does not end one being dragged. */
	s.dragging = true;
	CHECK(!overwritten_by(s, "\033[2;1Hx") && !overwritten_by(s, "\033[2J"));
	/* Switching the screen also ends one being dragged, even if nothing is
	 * selected yet, and if it is switched back at once. Setting a mode that is
	 * set already ends none. */
	CHECK(overwritten_by(s, "\033[?1049h") && overwritten_by(s, "\033[?1049h\033[?1049l"));
	CHECK(overwritten_by(s, "\033[?47h\033[?47l") && !overwritten_by(s, "\033[?1049l"));
	s.active = false;
	CHECK(overwritten_by(s, "\033[?1049h") && !overwritten_by(s, "\033[2;1Hx"));
	s.dragging = false;
	CHECK(!overwritten_by(s, "\033[2;1Hx"));
	/* If nothing is selected or dragged, a switch ends nothing. */
	CHECK(!overwritten_by(s, "\033[?1049h") && !overwritten_by(s, "\033[?1049h\033[?1049l"));
	/* SEL8, VT38. The cells of this row stay, but its line ends or goes on now,
	 * so it would be copied differently. It counts as changed, and the selection
	 * ends. */
	CHECK(join_ends("abc         x\r\nnext", "\033[2;5r\033[S", "abc         ", "abc"));
	CHECK(join_ends("abc", "\033[1;12H\xe4\xb8\x80", "abc", "abc        "));
	/* The row has no join that could end, so scrolling below it changes nothing. */
	CHECK(!join_ends("abc\r\nx\r\nnext", "\033[2;5r\033[S", "abc", "abc"));
}

/* SEL17 */
static void test_all(void)
{
	/* Text only in the first row, and only in the last one. */
	struct vt *vt = mk(10, 4, 10);
	struct sel s = { 0 };
	w(vt, "top");
	CHECK(sel_all(vt, &s) && s.aa == line(vt, 0) && s.ea == line(vt, 0));
	TEXT(vt, s, "top");
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[4;1Hbottom");
	CHECK(sel_all(vt, &s) && s.aa == line(vt, 0) && s.ea == line(vt, 3));
	TEXT(vt, s, "\n\n\nbottom");
	/* With the button held: no drag follows, so the pointer changes nothing. */
	sel_press(vt, &s, 1000, line(vt, 3), 2, 400);
	CHECK(sel_dragging(&s) && sel_all(vt, &s) && !sel_dragging(&s));
	vt_free(vt);

	vt = mk(10, 4, 10);
	s = (struct sel){ 0 };
	CHECK(!sel_all(vt, &s) && !s.active);
	w(vt, "   \r\n");
	CHECK(!sel_all(vt, &s));
	for (int i = 0; i < 6; i++) {
		char b[16];
		snprintf(b, sizeof b, "l%d\r\n", i);
		w(vt, b);
	}
	/* The history and the screen, down to the last row with text. */
	CHECK(sel_all(vt, &s));
	CHECK(s.active && !s.dragging && s.mode == SEL_LINE);
	CHECK(s.aa == vt_abs_first(vt) && s.ea == line(vt, 2));
	TEXT(vt, s, "\nl0\nl1\nl2\nl3\nl4\nl5");
	/* Only the alternate screen. */
	w(vt, "\033[?1049h\033[Hzwei\r\n\r\ndrei");
	CHECK(sel_all(vt, &s));
	CHECK(s.aa == line(vt, 0) && s.ea == line(vt, 2));
	TEXT(vt, s, "zwei\n\ndrei");
	w(vt, "\033[2J");
	s.active = false;
	memset(vt->dirty, 0, 4);
	CHECK(!sel_all(vt, &s) && !s.active && !marks(vt));
	vt_free(vt);

	/* The rows that were selected and those that are now are marked. */
	vt = mk(10, 8, 0);
	w(vt, "eins\r\nzwei");
	s = fit(vt, sel_of(SEL_CHAR, line(vt, 5), 0, line(vt, 6), 3));
	memset(vt->dirty, 0, 8);
	CHECK(sel_all(vt, &s) && marks(vt) == 0x63);
	vt_free(vt);
}

/* SEL16, with the callbacks of the VT core. The selection is below a region that
 * begins at the first row. Whatever moves the region, the same text is copied. */
static struct sel *chain_sel;

static void chain_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	sel_renumber_ends(chain_sel, from, n);
}

static void test_renumber_chain(void)
{
	static const char *const moves[] = {
		"\033[5;1H\n", "\033[5;1H\033D", "\033[5;1H\033E", "\033[3S", "\033[99S",
		"\033[1;1H\033[2M", "\033[5;1Hxxxxxxxxxxxxxxxxxxxxyyyy", "\033[5;1Hx\033[70b",
		"\033[5;1Hx\033[65535b", "\033M", "\033[2T", "\033[1;1H\033[L", "\033[3J",
		"\033[5;1H\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n",
	};
	for (int hist = 0; hist <= 10; hist += 10)
		for (size_t m = 0; m < sizeof moves / sizeof *moves; m++) {
			struct sel s = { 0 };
			chain_sel = &s;
			struct vt_callbacks cb = { .write = nop_write, .renumber = chain_renumber };
			struct vt *vt = vt_new(20, 8, hist, &cb);
			vt_hold(vt, INT64_MIN, INT64_MAX);
			for (int r = 0; r < 8; r++) {
				char line[32];
				snprintf(line, sizeof line, "\033[%d;1Hrow %d text", r + 1, r);
				vt_write(vt, line, strlen(line));
			}
			vt_write(vt, "\033[1;5r", 7);
			s = (struct sel){ .active = true, .aa = (int64_t)vt->scrolled + 5, .ac = 0,
					  .ea = (int64_t)vt->scrolled + 6, .ec = 9 };
			sel_fit(vt, &s);
			char *before = sel_text(vt, &s);
			vt_write(vt, moves[m], strlen(moves[m]));
			char *after = sel_text(vt, &s);
			CHECK(before && after && !strcmp(before, after));
			if (before && after && strcmp(before, after))
				fprintf(stderr, "  move %zu, history %d: '%s', then '%s'\n", m, hist,
					before, after);
			free(before);
			free(after);
			vt_free(vt);
		}
}

/* ---- a selection copies the same text while nobody overwrites its cells ----
 * SEL6, SEL16. Random output goes to the VT core and sel.c, with the callbacks that
 * term.c has.
 *
 * Each selected line has a token of its own: Q, three letters and Z. The output writes
 * no capitals, so a token is only found where its line went. This checks the line
 * numbers against the text, and not against what vt.c says of them.
 *
 * Before each piece of output, a plain model names the lines that it may change. It
 * goes by the cursor, the region and the screen in use, as vt.c reads, and takes more
 * where it is not sure, also the rows beside them for their joins.
 *
 * The selection ends if the output may change its lines, and with a resize (SEL20) or
 * the other screen (SEL18). Otherwise every token must be found again, one row below
 * the other, with the lines as they were, and the selection on them must copy the same
 * text. Only its first lines may be gone, if they fell off the far end of the history.
 *
 * SEL_ROUNDS sets the number of rounds (600). Each has a new VT core and 300 steps. */

#define P_LINES 4
#define P_LOG 12

static struct {
	struct vt *vt;
	int hist;
	struct sel s;
	int n;                   /* 0 for none */
	int64_t at;              /* where the first one is, by the tokens */
	int64_t aa, ea;          /* the anchor and the end, counted from there */
	int up, down;            /* rows that it grew over above and below (SEL2, SEL3) */
	char tok[P_LINES][8];
	char *line[P_LINES];     /* the text and the join of each line, as it was selected */
	char *text;
	unsigned tokens;
	bool touched[VT_MAX_ROWS + 1]; /* screen row + 1; 0 is the newest of the history */
	bool all_hist;
	char log[P_LOG][48];
	int logn;
	/* How often each case was checked, so that the test cannot pass with
	 * nothing. */
	long checked, below, inhist, dropped, viewed, grown;
} P;

static void p_log(const char *what, const char *b, size_t n)
{
	char *d = P.log[P.logn++ % P_LOG];
	size_t k = (size_t)snprintf(d, 48, "%s ", what);
	for (size_t i = 0; i < n && k < 44; i++)
		k += (size_t)(b[i] >= ' ' && b[i] < 0x7f ? snprintf(d + k, 48 - k, "%c", b[i])
					  : snprintf(d + k, 48 - k, "\\x%02x", (unsigned char)b[i]));
}

/* Returns a line as text without its trailing blanks, and its join. */
static char *p_line(const struct vt *vt, int64_t abs)
{
	int n;
	const struct cell *l = vt_abs_line(vt, abs, &n);
	char *buf = NULL;
	size_t len = 0, cap = 0;
	for (int c = 0; l && c < n; c++)
		if (!(l[c].attr & ATTR_WDUMMY))
			put_utf8(&buf, &len, &cap, l[c].cp ? l[c].cp : ' ');
	while (len && buf[len - 1] == ' ')
		len--;
	char tail[16];
	snprintf(tail, sizeof tail, "|%d", vt_abs_wraps(vt, abs));
	for (char *t = tail; *t; t++)
		put_utf8(&buf, &len, &cap, (uint8_t)*t);
	put_utf8(&buf, &len, &cap, 0);
	return buf;
}

static void p_end(void)
{
	for (int k = 0; k < P.n; k++)
		free(P.line[k]);
	free(P.text);
	P.text = NULL;
	P.n = 0;
	P.s.active = false;
}

static void p_fail(int seed, int step, const char *why)
{
	failures++;
	fprintf(stderr, "test_sel: property, seed %d, step %d, %dx%d, history %d: %s\n", seed,
		step, P.vt->cols, P.vt->rows, P.hist, why);
	for (int i = P.logn > P_LOG ? P.logn - P_LOG : 0; i < P.logn; i++)
		fprintf(stderr, "    %s\n", P.log[i % P_LOG]);
}

static int64_t p_first(const struct vt *vt)
{
	return vt->mode & MODE_ALTSCREEN ? (int64_t)vt->scrolled : vt_abs_first(vt);
}

/* Selects 1 to 4 rows of the screen, and writes a token into each. */
static void p_select(void)
{
	struct vt *vt = P.vt;
	int n = 1 + (int)rnd(MIN(P_LINES, vt->rows));
	/* Half of them are as low as they can be: below a region, if there is one. */
	int r0 = rnd(2) ? vt->rows - n : (int)rnd((unsigned)(vt->rows - n + 1));
	for (int k = 0; k < n; k++) {
		unsigned t = P.tokens++;
		snprintf(P.tok[k], sizeof P.tok[k], "Q%c%c%cZ", 'A' + t / 576 % 24, 'A' + t / 24 % 24,
			 'A' + t % 24);
		for (char *c = P.tok[k] + 1; c < P.tok[k] + 4; c++)
			if (*c >= 'Q')
				(*c)++; /* no Q or Z inside */
		char b[32];
		int len = snprintf(b, sizeof b, "\033[%d;%dH%s", r0 + k + 1,
				   1 + (int)rnd((unsigned)(vt->cols - 5)), P.tok[k]);
		vt_write(vt, b, (size_t)len);
		p_log("token", b, (size_t)len);
	}
	int64_t a = (int64_t)vt->scrolled + r0;
	P.n = n;
	P.at = a;
	P.s = (struct sel){ .active = true, .mode = 1 + (int)rnd(3) };
	int ac = (int)rnd((unsigned)vt->cols), ec = (int)rnd((unsigned)vt->cols);
	bool up = rnd(2);
	P.s.aa = up ? a + n - 1 : a;
	P.s.ea = up ? a : a + n - 1;
	P.s.ac = ac;
	P.s.ec = ec;
	P.aa = P.s.aa - a;
	P.ea = P.s.ea - a;
	for (int k = 0; k < n; k++)
		P.line[k] = p_line(vt, a + k);
	sel_fit(vt, &P.s);
	P.up = (int)(a - P.s.ra);
	P.down = (int)(P.s.rb - (a + n - 1));
	P.grown += P.up || P.down;
	P.text = sel_text(vt, &P.s);
}

/* Screen rows a to b may change. Row -1 and above stand for the newest of the
 * history. */
static void p_touch(int a, int b)
{
	a = MAX(a, -1);
	b = MIN(b, P.vt->rows - 1);
	for (int r = a; r <= b; r++)
		P.touched[r + 1] = true;
}

/* What scroll_up() at row orig may change. If the rows go into the history, the
 * lines keep their text, the rows below the region count on, and only the last row
 * may lose its join. Otherwise the rows of the region change, and the join of the
 * row above. Without a history the numbers do not count on (RESIZE.md H5), so the
 * rows change. */
static void p_up(int orig)
{
	struct vt *vt = P.vt;
	if (orig < vt->top || orig > vt->bot)
		return;
	if (orig == 0 && !(vt->mode & MODE_ALTSCREEN) && vt->hist_cap > 0)
		p_touch(vt->bot, vt->bot);
	else
		p_touch(orig - 1, vt->bot);
}

static void p_down(int orig)
{
	struct vt *vt = P.vt;
	if (orig >= vt->top && orig <= vt->bot)
		p_touch(orig - 1, vt->bot);
}

/* Makes one random piece of output in b and returns its length. Notes in P.touched
 * what it may change. */
static size_t p_output(char *b, size_t size)
{
	struct vt *vt = P.vt;
	int x = vt->c.x, y = vt->c.y, cols = vt->cols, rows = vt->rows;
	int top = vt->top, bot = vt->bot;
	unsigned n = 1 + rnd(rnd(4) ? 3 : 2 * (unsigned)rows);
	int len = 0;
	switch (rnd(22)) {
	case 0: case 1: case 2: case 3: { /* at most half a row, so it wraps once at most */
		int wd = 0;
		while (wd < cols / 2 && len < (int)size - 8 && rnd(8)) {
			if (!rnd(10) && wd + 2 <= cols / 2) {
				len += snprintf(b + len, size - (size_t)len, "\xe6\x97\xa5"); /* wide */
				wd += 2;
			} else {
				b[len++] = "abc xyz0123-.:"[rnd(14)];
				wd++;
			}
		}
		p_touch(y - 1, y + 1);
		if ((vt->c.wrapnext || x + wd > cols) && (vt->mode & MODE_AUTOWRAP) && y == bot)
			p_up(top);
		break;
	}
	case 4: { /* REP of the last character, which may wrap down to the region's end */
		static const unsigned reps[] = { 1, 3, 9, 30, 70, 65535 };
		len = snprintf(b, size, "\033[%ub", reps[rnd(6)]);
		p_touch(y - 1, y > bot ? rows - 1 : bot + 1);
		p_up(top);
		break;
	}
	case 5: case 6: /* LF, IND, NEL */
		len = snprintf(b, size, "%s", (const char *[]){ "\n", "\033D", "\033E" }[rnd(3)]);
		if (y == bot)
			p_up(top);
		break;
	case 7: /* RI */
		len = snprintf(b, size, "\033M");
		if (y == top)
			p_down(top);
		break;
	case 8: /* SU */
		len = snprintf(b, size, "\033[%uS", n);
		p_up(top);
		break;
	case 9: /* SD */
		len = snprintf(b, size, "\033[%uT", n);
		p_down(top);
		break;
	case 10: /* IL */
		len = snprintf(b, size, "\033[%uL", n);
		if (y >= top && y <= bot)
			p_down(y);
		break;
	case 11: /* DL: at the first row, it scrolls into the history */
		len = snprintf(b, size, "\033[%uM", n);
		if (y >= top && y <= bot)
			p_up(y);
		break;
	case 12: /* ICH, DCH, ECH, EL */
		len = snprintf(b, size, "\033[%u%c", n, "@PXK"[rnd(4)]);
		p_touch(y - 1, y + 1);
		break;
	case 13: { /* ED */
		unsigned k = rnd(4);
		len = snprintf(b, size, "\033[%uJ", k);
		if (k == 0)
			p_touch(y - 1, rows - 1);
		else if (k == 1)
			p_touch(-1, y + 1);
		else if (k == 2)
			p_touch(-1, rows - 1);
		else
			P.all_hist = true;
		p_touch(-1, -1);
		break;
	}
	case 14: case 15: case 16: /* CUP */
		len = snprintf(b, size, "\033[%u;%uH", 1 + rnd((unsigned)rows), 1 + rnd((unsigned)cols));
		break;
	case 17: { /* a region, or none */
		/* Most regions begin at the top and end above the last row. Then
		 * there are rows below that get new numbers. */
		unsigned t = rnd(3) ? 1 : 1 + rnd((unsigned)rows);
		unsigned span = (unsigned)rows - t + (rnd(3) ? 0 : 1);
		unsigned e = t + rnd(MAX(1u, span));
		if (e <= t || !rnd(5))
			len = snprintf(b, size, "\033[r");
		else
			len = snprintf(b, size, "\033[%u;%ur", t, e);
		break;
	}
	case 18: /* CR, BS, TAB */
		len = snprintf(b, size, "%s", (const char *[]){ "\r", "\b", "\t" }[rnd(3)]);
		break;
	case 19: /* autowrap, on most of the time */
		len = snprintf(b, size, "\033[?7%c", rnd(4) ? 'h' : 'l');
		break;
	default: /* to the bottom row, where a line feed scrolls */
		len = snprintf(b, size, "\033[%d;1H", bot + 1);
		break;
	}
	return (size_t)len;
}

/* Checks that the selection is where its tokens are, and that its lines and its text
 * are as before. */
static void p_verify(int seed, int step)
{
	struct vt *vt = P.vt;
	int64_t first = p_first(vt), last = (int64_t)vt->scrolled + vt->rows - 1;
	int64_t found[P_LINES];
	for (int k = 0; k < P.n; k++)
		found[k] = INT64_MIN;
	for (int64_t a = first; a <= last; a++) {
		char *l = p_line(vt, a);
		for (int k = 0; k < P.n; k++)
			if (l && strstr(l, P.tok[k])) {
				if (found[k] != INT64_MIN) {
					p_fail(seed, step, "a token twice");
					free(l);
					p_end();
					return;
				}
				found[k] = a;
			}
		free(l);
	}
	int gone = 0;
	while (gone < P.n && found[gone] == INT64_MIN)
		gone++;
	char why[160];
	if (gone) {
		/* Lines may only be gone at the far end of a full history, and the
		 * others begin at its first. */
		bool ok = vt->hist_count == vt->hist_cap && (gone == P.n || found[gone] == first);
		if (!ok) {
			snprintf(why, sizeof why, "line %d of %d gone, history %d of %d", gone, P.n,
				 vt->hist_count, vt->hist_cap);
			p_fail(seed, step, why);
		} else
			P.dropped++;
		p_end();
		return;
	}
	for (int k = 0; k < P.n; k++) {
		char *l = found[k] == INT64_MIN ? NULL : p_line(vt, found[k]);
		bool same = found[k] == found[0] + k && l && !strcmp(l, P.line[k]);
		if (!same) {
			snprintf(why, sizeof why, "line %d: at %lld, '%s', was '%s'", k,
				 (long long)(found[k] - found[0]), l ? l : "-", P.line[k]);
			p_fail(seed, step, why);
			free(l);
			p_end();
			return;
		}
		free(l);
	}
	if (P.s.aa != found[0] + P.aa || P.s.ea != found[0] + P.ea) {
		snprintf(why, sizeof why, "the selection at %lld to %lld, its lines at %lld",
			 (long long)P.s.aa, (long long)P.s.ea, (long long)found[0]);
		p_fail(seed, step, why);
		p_end();
		return;
	}
	if (P.s.ra != found[0] - P.up || P.s.rb != found[0] + P.n - 1 + P.down) {
		snprintf(why, sizeof why, "the range %lld to %lld, its lines at %lld",
			 (long long)P.s.ra, (long long)P.s.rb, (long long)found[0]);
		p_fail(seed, step, why);
		p_end();
		return;
	}
	if (P.s.ra < first) { /* this row is gone, so it is not copied (SEL6) */
		P.dropped++;
		p_end();
		return;
	}
	char *t = sel_text(vt, &P.s);
	if (!t || strcmp(t, P.text)) {
		snprintf(why, sizeof why, "copies '%s', copied '%s'", t ? t : "-", P.text);
		p_fail(seed, step, why);
		free(t);
		p_end();
		return;
	}
	free(t);
	checks++;
	P.checked++;
	if (found[0] < (int64_t)vt->scrolled)
		P.inhist++;
	if (vt->view)
		P.viewed++;
	P.at = found[0];
}

static void p_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	if (P.s.active)
		sel_renumber_ends(&P.s, from, n); /* every line is held */
}

static void test_property(void)
{
	static const int hists[] = { 0, 3, 10, 60 };
	int rounds = getenv("SEL_ROUNDS") ? atoi(getenv("SEL_ROUNDS")) : 600;
	memset(&P, 0, sizeof P);
	for (int seed = 1; seed <= rounds; seed++) {
		rng = 0x9e3779b97f4a7c15u * (uint64_t)seed;
		struct vt_callbacks cb = { .write = nop_write, .renumber = p_renumber };
		P.hist = hists[rnd(4)];
		P.vt = vt_new(8 + (int)rnd(24), 2 + (int)rnd(10), P.hist, &cb);
		if (!P.vt) {
			fprintf(stderr, "test_sel: no vt\n");
			exit(1);
		}
		vt_hold(P.vt, INT64_MIN, INT64_MAX);
		P.tokens = 0;
		P.logn = 0;
		for (int step = 0; step < 300; step++) {
			struct vt *vt = P.vt;
			if (!P.n && !rnd(3))
				p_select();
			unsigned what = rnd(40);
			bool ends = false, below = false;
			uint64_t scrolled = vt->scrolled;
			memset(P.touched, 0, sizeof P.touched);
			P.all_hist = false;
			if (what == 0) { /* a resize ends it (SEL20) */
				int c = 8 + (int)rnd(24), r = 2 + (int)rnd(10);
				char d[16];
				vt_resize(vt, c, r);
				p_log("resize", d, (size_t)snprintf(d, sizeof d, "%dx%d", c, r));
				ends = true;
			} else if (what == 1) { /* and so does the other screen (SEL18) */
				const char *s = vt->mode & MODE_ALTSCREEN ? "\033[?1049l" : "\033[?1049h";
				vt_write(vt, s, strlen(s));
				p_log("output", s, strlen(s));
				ends = true;
			} else if (what <= 3) { /* scrolls the view back or forth */
				int d = (int)rnd(9) - 3;
				char s[8];
				vt_scroll_view(vt, d);
				p_log("view", s, (size_t)snprintf(s, sizeof s, "%+d", d));
			} else {
				char b[64];
				size_t len = p_output(b, sizeof b);
				/* The selection is below a region that begins at the
				 * first row. */
				below = P.n && P.at - (int64_t)vt->scrolled > vt->bot && vt->top == 0;
				for (int k = -P.up; k < P.n + P.down && !ends; k++) {
					int64_t r = P.at + k - (int64_t)vt->scrolled;
					/* Row -1 is the newest of the history, in
					 * P.touched[0]. */
					if ((r < 0 && P.all_hist) || (r >= -1 && r < vt->rows && P.touched[r + 1]))
						ends = true;
				}
				vt_write(vt, b, len);
				p_log("output", b, len);
			}
			if (ends)
				p_end();
			else if (P.n) {
				long ok = P.checked;
				p_verify(seed, step);
				if (P.checked > ok && below && vt->scrolled > scrolled)
					P.below++; /* the region scrolled into the history */
			}
		}
		p_end();
		vt_free(P.vt);
	}
	/* Each case must come often, or the model ends too many selections. The
	 * limits are about half of what the seeds give now. */
	CHECK(P.checked > 30000 && P.below > 200 && P.inhist > 1500 && P.dropped > 30 &&
	      P.viewed > 3000 && P.grown > 500);
	printf("test_sel: property, %ld steps checked: %ld below a region, %ld in the history, "
	       "%ld with the view back, %ld selections off the history's end, %ld over a wrap\n",
	       P.checked, P.below, P.inhist, P.viewed, P.dropped, P.grown);
}

/* SEL16, SEL19. The lines from 100 on count 3 more. A selection that begins above
 * them then also has the lines between. */
static void test_renumber(void)
{
	struct sel s = fit(NULL, sel_of(SEL_CHAR, 99, 2, 100, 5));
	CHECK(sel_renumber_ends(&s, 100, 3));
	CHECK(s.aa == 99 && s.ac == 2 && s.ea == 103 && s.ec == 5);
	s = fit(NULL, sel_of(SEL_CHAR, 104, 0, 101, 0)); /* dragged upwards */
	CHECK(!sel_renumber_ends(&s, 100, 1));
	CHECK(s.aa == 105 && s.ea == 102);
	/* SEL11 */
	s.clicks.abs = 100;
	sel_renumber_ends(&s, 100, 2);
	CHECK(s.clicks.abs == 102);
	s.clicks.abs = 99;
	sel_renumber_ends(&s, 100, 2);
	CHECK(s.clicks.abs == 99);
	int64_t a = 100, b = 99;
	sel_renumber_line(&a, 100, 2);
	sel_renumber_line(&b, 100, 2);
	CHECK(a == 102 && b == 99);
}

/* SEL19. Lines 10 to 20 scroll in place by n. Checks what becomes of a selection
 * from line aa, column ac to line ea, column ec. */
static void moved_case(int n, int64_t aa, int ac, int64_t ea, int ec, enum sel_moved want,
		       int64_t waa, int wac, int64_t wea, int wec)
{
	struct sel s = fit(NULL, sel_of(SEL_CHAR, aa, ac, ea, ec));
	enum sel_moved got = sel_moved(&s, 10, 20, n);
	if (got != want || s.aa != waa || s.ac != wac || s.ea != wea || s.ec != wec || !s.active) {
		fprintf(stderr, "SEL19 by %d, %lld.%d to %lld.%d: %d, %lld.%d to %lld.%d\n", n,
			(long long)aa, ac, (long long)ea, ec, got, (long long)s.aa, s.ac, (long long)s.ea, s.ec);
		CHECK(!"SEL19");
	}
	checks++;
}

/* SEL19. Gives the lines from number "from" on new numbers. Returns whether that
 * ends s. The ends of s must move in either case. */
static bool splits(struct sel s, int64_t from)
{
	sel_fit(NULL, &s);
	struct sel was = s;
	bool r = sel_renumber_ends(&s, from, 3);
	CHECK(s.aa == was.aa + (was.aa >= from ? 3 : 0) && s.ea == was.ea + (was.ea >= from ? 3 : 0));
	return r;
}

/* Selects rows a to b of ten rows, "row0" to "row9", and writes out, with the
 * callbacks as in mwt. Returns the text of the selection then, or NULL if it ended. */
static struct sel moved_sel;
static bool moved_ended, moved_drag;
static void moved_cb(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	if (sel_moved(&moved_sel, lo, hi, n) == SEL_ENDS)
		moved_ended = true;
}
static void renumber_cb(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	if (sel_renumber_ends(&moved_sel, from, n))
		moved_ended = true;
}
static char *moved_text(bool alt, const char *setup, int a, int b, const char *out)
{
	struct vt_callbacks cb = { .write = nop_write, .renumber = renumber_cb, .moved = moved_cb };
	struct vt *vt = vt_new(12, 10, 100, &cb);
	vt_hold(vt, INT64_MIN, INT64_MAX);
	w(vt, alt ? "\033[?1049h" : "");
	w(vt, "row0\r\nrow1\r\nrow2\r\nrow3\r\nrow4\r\nrow5\r\nrow6\r\nrow7\r\nrow8\r\nrow9");
	w(vt, setup);
	moved_sel = (struct sel){ .active = true, .dragging = moved_drag, .mode = SEL_LINE,
				  .aa = (int64_t)vt->scrolled + a,
				  .ea = (int64_t)vt->scrolled + b };
	sel_fit(vt, &moved_sel);
	moved_ended = false;
	vt_changed_start(vt); /* as mwt does after it has read the setup */
	sel_hold(vt, &moved_sel);
	w(vt, out);
	moved_ended |= sel_overwritten(&moved_sel, vt); /* as in term_written() */
	char *t = moved_ended ? NULL : sel_text(vt, &moved_sel);
	vt_free(vt);
	return t;
}
static bool moved_is(bool alt, const char *setup, int a, int b, const char *out, const char *want)
{
	char *t = moved_text(alt, setup, a, b, out);
	bool ok = want ? t && !strcmp(t, want) : !t;
	if (!ok)
		fprintf(stderr, "SEL19 rows %d to %d: \"%s\"\n", a, b, t ? t : "(ended)");
	free(t);
	return ok;
}

static void test_moved(void)
{
	/* Up by 2: lines 12 to 20 stay, and become 10 to 18. */
	moved_case(2, 13, 3, 15, 4, SEL_STAYS, 11, 3, 13, 4);
	moved_case(2, 15, 4, 13, 3, SEL_STAYS, 13, 4, 11, 3);   /* dragged upwards */
	moved_case(2, 12, 7, 20, 0, SEL_STAYS, 10, 7, 18, 0);   /* the first and the last that stay */
	moved_case(2, 12, 7, 12, 3, SEL_STAYS, 10, 7, 10, 3);   /* in one line */
	/* Outside the lines that scroll. */
	moved_case(2, 5, 1, 9, 2, SEL_STAYS, 5, 1, 9, 2);
	moved_case(2, 21, 1, 25, 2, SEL_STAYS, 21, 1, 25, 2);
	moved_case(2, 25, 2, 21, 1, SEL_STAYS, 25, 2, 21, 1);
	/* A selection that reaches beyond them ends, and its lines are not changed. */
	moved_case(2, 9, 1, 12, 2, SEL_ENDS, 9, 1, 12, 2);
	moved_case(2, 9, 1, 10, 2, SEL_ENDS, 9, 1, 10, 2);
	moved_case(2, 20, 1, 21, 2, SEL_ENDS, 20, 1, 21, 2);
	moved_case(2, 21, 2, 20, 1, SEL_ENDS, 21, 2, 20, 1);
	moved_case(2, 5, 0, 25, 0, SEL_ENDS, 5, 0, 25, 0);
	/* All of it is gone. */
	moved_case(2, 10, 1, 11, 2, SEL_ENDS, 10, 1, 11, 2);
	moved_case(2, 11, 4, 11, 6, SEL_ENDS, 11, 4, 11, 6);
	/* Its first lines are gone: it begins at column 0 of the first that stays. */
	moved_case(2, 11, 5, 14, 2, SEL_CUT, 10, 0, 12, 2);
	moved_case(2, 14, 2, 11, 5, SEL_CUT, 12, 2, 10, 0);
	moved_case(2, 10, 5, 12, 2, SEL_CUT, 10, 0, 10, 2);
	/* Down by 2: lines 10 to 18 stay, and become 12 to 20. */
	moved_case(-2, 12, 3, 15, 4, SEL_STAYS, 14, 3, 17, 4);
	moved_case(-2, 10, 3, 18, 4, SEL_STAYS, 12, 3, 20, 4);
	moved_case(-2, 5, 1, 9, 2, SEL_STAYS, 5, 1, 9, 2);
	moved_case(-2, 8, 1, 12, 2, SEL_ENDS, 8, 1, 12, 2);
	moved_case(-2, 19, 1, 20, 2, SEL_ENDS, 19, 1, 20, 2);
	/* Its last lines are gone: it ends at the end of the last that stays. */
	moved_case(-2, 17, 1, 19, 6, SEL_CUT, 19, 1, 20, INT_MAX);
	moved_case(-2, 19, 6, 17, 1, SEL_CUT, 20, INT_MAX, 19, 1);
	moved_case(-2, 18, 1, 20, 6, SEL_CUT, 20, 1, 20, INT_MAX);
	/* By more lines than there are, nothing stays. */
	moved_case(20, 12, 1, 14, 2, SEL_ENDS, 12, 1, 14, 2);
	moved_case(-20, 12, 1, 14, 2, SEL_ENDS, 12, 1, 14, 2);
	moved_case(11, 20, 1, 20, 2, SEL_ENDS, 20, 1, 20, 2);
	moved_case(10, 20, 1, 20, 2, SEL_STAYS, 10, 1, 10, 2);
	moved_case(20, 5, 1, 9, 2, SEL_STAYS, 5, 1, 9, 2);

	/* A selection being dragged never ends, nor does a press that selected
	 * nothing. Each of its ends goes along if its line stays, and otherwise goes
	 * to the nearest line that does. */
	struct sel s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 11, .ac = 5, .ea = 14, .ec = 2 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 10 && s.ac == 0 && s.ea == 12 && s.ec == 2);
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 14, .ac = 5, .ea = 11, .ec = 2 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 12 && s.ac == 5 && s.ea == 10 && s.ec == 0);
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 19, .ac = 5, .ea = 12, .ec = 2 });
	CHECK(sel_moved(&s, 10, 20, -2) == SEL_STAYS && s.aa == 20 && s.ac == INT_MAX && s.ea == 14 &&
	      s.ec == 2);
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 12, .ac = 5, .ea = 20, .ec = 2 });
	CHECK(sel_moved(&s, 10, 20, -2) == SEL_STAYS && s.aa == 14 && s.ac == 5 && s.ea == 20 &&
	      s.ec == INT_MAX);
	/* All of its lines are gone. It makes no difference whether the move comes
	 * at once or in two parts. */
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 14, .ac = 5, .ea = 18, .ec = 2 });
	CHECK(sel_moved(&s, 10, 20, 20) == SEL_STAYS && s.aa == 10 && s.ac == 0 && s.ea == 10 && s.ec == 0);
	for (int split = 1; split <= 11; split++) {
		struct sel one = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 20, .ac = 3, .ea = 13, .ec = 4 });
		struct sel two = one;
		sel_moved(&one, 10, 20, 12);
		sel_moved(&two, 10, 20, split);
		sel_moved(&two, 10, 20, 12 - split);
		CHECK(sel_same(&one, &two));
		one = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 11, .ac = 3, .ea = 17, .ec = 4 });
		two = one;
		sel_moved(&one, 10, 20, -12 + split);
		sel_moved(&two, 10, 20, -1);
		sel_moved(&two, 10, 20, -11 + split);
		CHECK(sel_same(&one, &two));
	}
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 14, .ac = 5, .ea = 30, .ec = 2 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 12 && s.ea == 30 && s.active && s.dragging);
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 12, .ea = 20 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 10 && s.ea == 18);
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 10, .ea = 18 });
	CHECK(sel_moved(&s, 10, 20, -2) == SEL_STAYS && s.aa == 12 && s.ea == 20);
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 9, .ea = 21 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 9 && s.ea == 21);
	s = fit(NULL, (struct sel){ .dragging = true, .aa = 15, .ea = 15 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 13 && s.ea == 13);
	/* Nothing is selected or dragged. */
	s = fit(NULL, (struct sel){ .aa = 15, .ea = 11 });
	CHECK(sel_moved(&s, 10, 20, 2) == SEL_STAYS && s.aa == 15 && s.ea == 11);

	/* New numbers that begin in the middle of a selection that is done put new
	 * lines into it, so it ends. They may begin at its first line. */
	s = fit(NULL, (struct sel){ .active = true, .aa = 10, .ea = 20 });
	CHECK(!splits(s, 10) && splits(s, 11) && splits(s, 20) && !splits(s, 21) &&
	      !splits(s, 5));
	s = fit(NULL, (struct sel){ .active = true, .aa = 20, .ea = 10 });
	CHECK(!splits(s, 10) && splits(s, 11) && splits(s, 20) && !splits(s, 21));
	s = fit(NULL, (struct sel){ .active = true, .aa = 10, .ea = 10 });
	CHECK(!splits(s, 10) && !splits(s, 11));
	s = fit(NULL, (struct sel){ .active = true, .dragging = true, .aa = 10, .ea = 20 });
	CHECK(!splits(s, 15));
	s = fit(NULL, (struct sel){ .aa = 10, .ea = 20 });
	CHECK(!splits(s, 15));

	/* The same with the VT core: on the alternate screen, in a region, and with
	 * IL and DL, the text selected stays the same. */
	CHECK(moved_is(true, "", 4, 5, "\033[10;1H\n", "row4\nrow5"));
	CHECK(moved_is(true, "", 4, 5, "\033[10;1H\n\n\n\n", "row4\nrow5"));
	CHECK(moved_is(true, "", 4, 5, "\033[1;1H\033M\033M", "row4\nrow5"));
	CHECK(moved_is(false, "\033[3;8r", 4, 5, "\033[S", "row4\nrow5"));
	CHECK(moved_is(false, "\033[3;8r", 4, 5, "\033[2T", "row4\nrow5"));
	CHECK(moved_is(true, "", 6, 7, "\033[3;1H\033[M", "row6\nrow7"));
	CHECK(moved_is(true, "", 6, 7, "\033[3;1H\033[2L", "row6\nrow7"));
	CHECK(moved_is(false, "\033[3;8r", 0, 1, "\033[S", "row0\nrow1"));
	CHECK(moved_is(false, "\033[3;8r", 8, 9, "\033[S", "row8\nrow9"));
	/* A selection that loses lines keeps the rest. */
	CHECK(moved_is(true, "", 4, 5, "\033[10;1H\n\n\n\n\n", "row5"));
	CHECK(moved_is(true, "", 7, 8, "\033[1;1H\033M\033M", "row7"));
	CHECK(moved_is(false, "\033[3;8r", 2, 4, "\033[S", "row3\nrow4"));
	CHECK(moved_is(true, "", 6, 7, "\033[7;1H\033[M", "row7"));
	/* These selections end: all of it is gone, or it reaches beyond the region. */
	CHECK(moved_is(true, "", 4, 5, "\033[10;1H\n\n\n\n\n\n", NULL));
	CHECK(moved_is(false, "\033[3;8r", 6, 8, "\033[S", NULL));
	CHECK(moved_is(false, "\033[3;8r", 1, 3, "\033[T", NULL));
	CHECK(moved_is(true, "", 2, 7, "\033[5;1H\033[L", NULL));
	/* In lines that go into the history, a selection stays. If it reaches beyond
	 * the last row of a region that goes there, new lines come in between, and
	 * it ends. */
	CHECK(moved_is(false, "", 4, 5, "\033[10;1H\n\n\n", "row4\nrow5"));
	CHECK(moved_is(false, "\033[1;5r", 6, 7, "\033[5;1H\n", "row6\nrow7"));
	CHECK(moved_is(false, "\033[1;5r", 1, 3, "\033[5;1H\n", "row1\nrow2\nrow3"));
	CHECK(moved_is(false, "\033[1;5r", 3, 6, "\033[5;1H\n", NULL));
	/* SEL18. Output changes a line of the selection, which then scrolls away in
	 * the same write. The selection must end, as if the two came in separate
	 * reads. A changed line beside it does not end it. */
	CHECK(moved_is(true, "", 2, 7, "\033[8;1Hx\033[3T", NULL));
	CHECK(moved_is(true, "", 2, 7, "\033[10;1Hx\033[3T", "row2\nrow3\nrow4\nrow5\nrow6"));
	/* A selection being dragged does not end there. It is whatever lies between
	 * its anchor and its end, so the new rows that came in between belong to it:
	 * that of a region that went into the history, and that of one that scrolled
	 * in place. */
	moved_drag = true;
	CHECK(moved_is(false, "\033[1;5r", 3, 6, "\033[5;1H\n", "row3\nrow4\n\nrow5\nrow6"));
	CHECK(moved_is(true, "\033[3;8r", 6, 8, "\033[S", "row6\nrow7\n\nrow8"));
	CHECK(moved_is(true, "", 4, 5, "\033[10;1H\n", "row4\nrow5"));
	moved_drag = false;
}

/* CHECK7. Written whole or byte by byte, the same output must end the same
 * selections and drags, and leave the same press. The callbacks come as in term.c. */
static struct sel split_sel;
static struct vt *split_vt_now; /* the VT core whose callbacks these are */
static void split_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	bool went;
	if (sel_rows_moved(split_vt_now, &split_sel, lo, hi, n, &went) == SEL_ENDS)
		split_sel.active = split_sel.dragging = false;
}

static void split_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	if (sel_renumber(split_vt_now, &split_sel, from, n))
		split_sel.active = split_sel.dragging = false;
}

static void split_read(struct vt *vt, const char *buf, size_t len)
{
	sel_hold(vt, &split_sel);
	vt_write(vt, buf, len);
	if (sel_overwritten(&split_sel, vt))
		split_sel.active = split_sel.dragging = false;
	sel_refit(vt, &split_sel);
	vt_changed_start(vt);
}

static struct vt *split_vt(bool alt)
{
	static const struct vt_callbacks cb = { .moved = split_moved, .renumber = split_renumber };
	struct vt *vt = vt_new(10, 8, 50, &cb);
	split_vt_now = vt;
	char b[32];
	for (int i = 0; i < 20; i++) {
		int n = snprintf(b, sizeof b, "line%d\r\n", i);
		vt_write(vt, b, (size_t)n);
	}
	if (alt) {
		vt_write(vt, "\033[?1049h", 8);
		for (int i = 0; i < 8; i++) {
			int n = snprintf(b, sizeof b, "\033[%d;1Halt%d", i + 1, i);
			vt_write(vt, b, (size_t)n);
		}
	}
	vt_changed_start(vt);
	return vt;
}

static void test_split(void)
{
	static const char *const frag[] = {
		"\033[2;6r", "\033[1;5r", "\033[3;8r", "\033[r", "\033[1;1H", "\033[4;1H", "\033[8;1H",
		"\n", "\n\n\n", "\033M", "\033[L", "\033[2M", "\033[S", "\033[3T", "\033D", "\033E",
		"\v", "abcdefghijkl", "x", "\033[K", "\033[2J", "\033[?1049h", "\033[?1049l",
	};
	long diffs = 0, ends = 0, drags = 0;
	for (unsigned round = 0; round < 4000; round++) {
		rng = 0x9e3779b97f4a7c15u * (uint64_t)(round + 1);
		char buf[512];
		size_t len = 0;
		for (int k = 1 + (int)rnd(10); k > 0; k--) {
			const char *f = frag[rnd(sizeof frag / sizeof *frag)];
			if (rnd(8) && (!strcmp(f, "\033[?1049h") || !strcmp(f, "\033[?1049l")))
				continue;
			memcpy(buf + len, f, strlen(f));
			len += strlen(f);
		}
		bool alt = rnd(2);
		struct vt *vt = split_vt(alt);
		int64_t s0 = (int64_t)vt->scrolled, top = alt ? 0 : -5;
		struct sel init = { .active = true, .dragging = rnd(3) == 0,
				    .mode = 1 + (int)rnd(3),
				    .aa = s0 + top + (int64_t)rnd((unsigned)(8 - top)),
				    .ac = (int)rnd(10),
				    .ea = s0 + top + (int64_t)rnd((unsigned)(8 - top)),
				    .ec = (int)rnd(10) };
		sel_fit(vt, &init);
		init.clicks = (struct clicks){ .time = 1, .count = 1, .col = init.ac, .abs = init.aa };
		split_sel = init;
		split_read(vt, buf, len);
		struct sel whole = split_sel;
		vt_free(vt);
		vt = split_vt(alt);
		split_sel = init;
		for (size_t i = 0; i < len; i++)
			split_read(vt, buf + i, 1);
		vt_free(vt);
		ends += !whole.active && !whole.dragging;
		drags += init.dragging;
		/* Of a selection that ended, the lines may differ: each keeps those
		 * that it had last. */
		bool on = whole.active || whole.dragging;
		if (on != (split_sel.active || split_sel.dragging) ||
		    (on && !sel_same(&whole, &split_sel)) ||
		    !clicks_same(&whole.clicks, &split_sel.clicks)) {
			if (diffs++ < 3) {
				fprintf(stderr, "CHECK7 round %u: whole and by bytes differ\n", round);
				if (getenv("SEL_TEST_STATS")) {
					fprintf(stderr, "  alt %d init %d/%d %lld.%d..%lld.%d bytes:", alt, init.active,
						init.dragging, (long long)(init.aa - s0), init.ac,
						(long long)(init.ea - s0), init.ec);
					for (size_t i = 0; i < len; i++)
						fprintf(stderr, buf[i] == 033 ? " ESC" : buf[i] == '\n' ? " LF" :
							buf[i] == '\v' ? " VT" : "%c", buf[i]);
					fprintf(stderr, "\n  whole %d/%d %lld.%d..%lld.%d click %lld; bytes %d/%d %lld.%d..%lld.%d click %lld\n",
						whole.active, whole.dragging, (long long)(whole.aa - s0), whole.ac,
						(long long)(whole.ea - s0), whole.ec, (long long)(whole.clicks.abs == INT64_MIN ? -999 : whole.clicks.abs - s0),
						split_sel.active, split_sel.dragging, (long long)(split_sel.aa - s0),
						split_sel.ac, (long long)(split_sel.ea - s0), split_sel.ec,
						(long long)(split_sel.clicks.abs == INT64_MIN ? -999 : split_sel.clicks.abs - s0));
				}
			}
		}
	}
	CHECK(diffs == 0);
	CHECK(ends > 500 && ends < 3500 && drags > 1000); /* the rounds had both outcomes */
	if (getenv("SEL_TEST_STATS"))
		fprintf(stderr, "CHECK7: %ld ended, %ld dragged of 4000\n", ends, drags);
}

/* SEL26. Checks that lines lo to hi are held for s, and that only output into its
 * range ends it, if it is done. */
static void hold_is(struct sel s, int64_t lo, int64_t hi)
{
	struct vt *vt = mk(10, 5, 0);
	vt_watch(vt, 1, 3); /* this replaces what was watched before */
	sel_hold(vt, &s);
	CHECK(vt->hold_lo == lo && vt->hold_hi == hi);
	CHECK(vt->watched == (s.active && !s.dragging));
	CHECK(!vt->watched || (vt->watch_lo == s.ra && vt->watch_hi == s.rb));
	vt_free(vt);
}

static void test_hold(void)
{
	struct clicks none = { 0 }, gone = { .count = 1, .abs = INT64_MIN };
	/* First without a press, and with one whose line is gone. Then the press is
	 * above the range, in it and below it. */
	struct sel s = { .active = true, .aa = 5, .ea = 6, .ra = 4, .rb = 8, .clicks = none };
	hold_is(s, 4, 8);
	s.clicks = gone;
	hold_is(s, 4, 8);
	s.clicks = (struct clicks){ .count = 1, .abs = 2 };
	hold_is(s, 2, 8);
	s.clicks.abs = 6;
	hold_is(s, 4, 8);
	s.clicks.abs = 9;
	hold_is(s, 4, 9);
	s.dragging = true; /* output ends none being dragged (SEL18) */
	hold_is(s, 4, 9);
	s.active = false; /* pressed and not moved yet: its anchor is held */
	hold_is(s, 4, 9);
	s.dragging = false; /* the selection ended, and the press stays (SEL25) */
	hold_is(s, 9, 9);
	s.clicks = gone;
	hold_is(s, INT64_MAX, INT64_MIN);
	s.clicks = none; /* without a press, line 0 is not held (SEL24) */
	hold_is(s, INT64_MAX, INT64_MIN);

	/* Lines get new numbers, with a selection and a press below line 5. */
	struct vt *vt = mk(10, 5, 0);
	s = (struct sel){ .active = true, .aa = 6, .ea = 7, .ra = 6, .rb = 7,
			  .clicks = { .count = 1, .abs = 9 } };
	CHECK(!sel_renumber(vt, &s, 5, 3));
	CHECK(s.ra == 9 && s.rb == 10 && s.clicks.abs == 12);
	CHECK(vt->hold_lo == 9 && vt->hold_hi == 12 && vt->watch_lo == 9 && vt->watch_hi == 10);
	vt_free(vt);
}

/* SEL21. Lines 10 to 20 of thirty rows move by n, with a selection from aa to ea.
 * Checks exactly which rows are marked, what sel_rows_moved() returns, and whether
 * lines of one that ended went along. */
static void rows_moved_case(bool active, bool dragging, int64_t aa, int64_t ea, int64_t n,
			    enum sel_moved want, bool want_went, int m0, int m1, int line_no)
{
	struct vt *vt = mk(10, 30, 0);
	int64_t l0 = line(vt, 0);
	struct sel s = { .active = active, .dragging = dragging, .mode = SEL_LINE,
			 .aa = l0 + aa, .ea = l0 + ea };
	sel_fit(vt, &s);
	s.clicks = (struct clicks){ .count = 1, .abs = l0 + 15, .col = 3 };
	memset(vt->dirty, 0, 30);
	bool went = !want_went;
	enum sel_moved got = sel_rows_moved(vt, &s, l0 + 10, l0 + 20, n, &went);
	bool ok = got == want && went == want_went;
	for (int r = 0; r < 30; r++)
		ok = ok && vt->dirty[r] == (r >= m0 && r <= m1);
	/* SEL26. What it holds is told anew. If it ended, mwt tells that next. */
	int64_t press = s.clicks.abs, h0 = press, h1 = press;
	if (s.active || s.dragging) {
		h0 = MIN(press, s.ra);
		h1 = MAX(press, s.rb);
	}
	ok = ok && vt->hold_lo == h0 && vt->hold_hi == h1;
	/* SEL11 */
	ok = ok && s.clicks.abs == l0 + 15 - n && s.clicks.count == 1;
	if (!ok) {
		fprintf(stderr, "FAIL test_sel.c:%d: SEL21: %d, went %d, rows", line_no, got, went);
		for (int r = 0; r < 30; r++)
			if (vt->dirty[r])
				fprintf(stderr, " %d", r);
		fprintf(stderr, ", press %lld\n", (long long)(s.clicks.abs - l0));
		failures++;
	}
	checks++;
	vt_free(vt);
}

static void test_rows_moved(void)
{
	/* In the rows that stay: marked where it was and where it is. */
	rows_moved_case(true, false, 14, 16, 2, SEL_STAYS, false, 12, 16, __LINE__);
	rows_moved_case(true, false, 16, 14, -2, SEL_STAYS, false, 14, 18, __LINE__);
	/* The selection loses its first line, and the same rows are marked. */
	rows_moved_case(true, false, 10, 13, 2, SEL_CUT, false, 10, 13, __LINE__);
	/* Being dragged, the selection goes on and is marked in the same way. */
	rows_moved_case(true, true, 14, 16, 2, SEL_STAYS, false, 12, 16, __LINE__);
	rows_moved_case(false, true, 14, 16, 2, SEL_STAYS, false, -1, -1, __LINE__);
	/* Only one end goes along, up or down, and the range grows with it. */
	rows_moved_case(true, true, 15, 25, 2, SEL_STAYS, false, 13, 25, __LINE__);
	rows_moved_case(true, true, 5, 15, -2, SEL_STAYS, false, 5, 17, __LINE__);
	/* Outside the rows. */
	rows_moved_case(true, false, 3, 5, 2, SEL_STAYS, false, 3, 5, __LINE__);
	/* Up, and across the last row: it ends. Lines 15 to 20 stay, and are now in
	 * rows 13 to 18. */
	rows_moved_case(true, false, 15, 25, 2, SEL_ENDS, true, 13, 25, __LINE__);
	/* Down, and across the first row: lines 10 to 15 stay, and are now in rows
	 * 12 to 17. */
	rows_moved_case(true, false, 5, 15, -2, SEL_ENDS, true, 5, 17, __LINE__);
	rows_moved_case(true, false, 15, 5, -2, SEL_ENDS, true, 5, 17, __LINE__);
	/* Up, and across the first row: its lines went to rows that it had anyway. */
	rows_moved_case(true, false, 8, 14, 2, SEL_ENDS, true, 8, 14, __LINE__);
	/* All of it is gone, so no line of it goes along. */
	rows_moved_case(true, false, 10, 11, 2, SEL_ENDS, false, 10, 11, __LINE__);
	rows_moved_case(true, false, 19, 20, -2, SEL_ENDS, false, 19, 20, __LINE__);
	/* Across an edge: one of its lines stays and goes along, or none does. */
	rows_moved_case(true, false, 5, 12, 2, SEL_ENDS, true, 5, 12, __LINE__);
	rows_moved_case(true, false, 5, 11, 2, SEL_ENDS, false, 5, 11, __LINE__);
	rows_moved_case(true, false, 18, 25, -2, SEL_ENDS, true, 18, 25, __LINE__);
	rows_moved_case(true, false, 19, 25, -2, SEL_ENDS, false, 19, 25, __LINE__);
	/* Nothing is selected. */
	rows_moved_case(false, false, 14, 16, 2, SEL_STAYS, false, -1, -1, __LINE__);
}

/* SEL11 */
static void test_clicks_moved(void)
{
	struct vt *vt = mk(10, 4, 0); /* blank, as the text does not matter here */
	struct sel s = { 0 };
	sel_press(vt, &s, 100, 15, 3, 500);
	sel_clicks_moved(&s.clicks, 10, 20, 2);
	sel_press(vt, &s, 200, 13, 3, 500);
	CHECK(s.clicks.count == 2); /* the same text, two rows up */
	s.clicks = (struct clicks){ 0 };
	sel_press(vt, &s, 100, 15, 3, 500);
	sel_clicks_moved(&s.clicks, 10, 20, -1);
	sel_press(vt, &s, 200, 15, 3, 500);
	CHECK(s.clicks.count == 1); /* the same cell, but other text */
	s.clicks = (struct clicks){ 0 };
	sel_press(vt, &s, 100, 11, 3, 500);
	sel_clicks_moved(&s.clicks, 10, 20, 2);
	sel_press(vt, &s, 200, 11, 3, 500);
	CHECK(s.clicks.count == 1); /* its text is gone */
	sel_press(vt, &s, 300, 11, 3, 500);
	CHECK(s.clicks.count == 2);
	sel_clicks_moved(&s.clicks, 12, 20, 2);
	sel_press(vt, &s, 400, 11, 3, 500);
	CHECK(s.clicks.count == 3); /* outside the lines that moved */
	/* The first line that stays, moved up, and the last one, moved down. */
	s.clicks = (struct clicks){ 0 };
	sel_press(vt, &s, 100, 12, 3, 500);
	sel_clicks_moved(&s.clicks, 10, 20, 2);
	sel_press(vt, &s, 200, 10, 3, 500);
	CHECK(s.clicks.count == 2);
	s.clicks = (struct clicks){ 0 };
	sel_press(vt, &s, 100, 18, 3, 500);
	sel_clicks_moved(&s.clicks, 10, 20, -2);
	sel_press(vt, &s, 200, 20, 3, 500);
	CHECK(s.clicks.count == 2);
	vt_free(vt);
}

/* SEL20 */
static void test_resized(void)
{
	struct vt *vt = mk(10, 4, 0);
	struct sel s = sel_of(SEL_WORD, 3, 1, 5, 2);
	sel_resized(vt, &s);
	CHECK(!s.active && !s.dragging);
	sel_press(vt, &s, 100, 5, 2, 500);
	CHECK(s.dragging && s.clicks.count == 1);
	sel_resized(vt, &s);
	CHECK(!s.active && !s.dragging);
	sel_press(vt, &s, 200, 5, 2, 500);
	sel_press(vt, &s, 300, 5, 2, 500);
	CHECK(s.active && s.dragging && s.clicks.count == 2);
	sel_resized(vt, &s);
	CHECK(!s.active && !s.dragging);
	sel_press(vt, &s, 400, 5, 2, 500);
	CHECK(s.clicks.count == 1); /* the same cell, but its text may have moved */
	/* Without memory for a new grid, the old one stays. Only the rows that the
	 * selection was on are drawn anew. */
	s = sel_of(SEL_CHAR, line(vt, 1), 1, line(vt, 2), 2);
	sel_fit(vt, &s);
	memset(vt->dirty, 0, 4);
	sel_resized(vt, &s);
	CHECK(marks(vt) == 0x6);
	vt_free(vt);
}

/* SEL24, SEL1. Even a press at line 0, column 0 and time 0 is a first click. Before
 * something is selected, there is no range. */
static void test_new(void)
{
	countdown = 0;
	CHECK(!sel_new());
	struct vt *vt = mk(10, 4, 0);
	struct sel *s = sel_new();
	struct sel_range r = { 1, 1, 1, 1 };
	CHECK(s && !sel_active(s) && !sel_dragging(s) && !sel_range(s, &r));
	CHECK(!r.ba && !r.bc && !r.ea && !r.ec);
	sel_press(vt, s, 0, 0, 0, 400);
	CHECK(!sel_active(s) && sel_dragging(s));
	sel_press(vt, s, 1000, 1, 4, 400);
	r = (struct sel_range){ 1, 1, 1, 1 };
	CHECK(!sel_range(s, &r) && !r.ba && !r.bc && !r.ea && !r.ec);
	CHECK(sel_drag(vt, s, 2, 3) && sel_active(s) && sel_range(s, &r));
	CHECK(r.ba == 1 && r.bc == 4 && r.ea == 2 && r.ec == 3);
	sel_free(s);
	sel_free(NULL);
	vt_free(vt);
}

/* SEL25 */
static void test_end(void)
{
	struct vt *vt = mk(10, 8, 0);
	int64_t l0 = line(vt, 0);
	struct sel s = { 0 };
	memset(vt->dirty, 0, 8);
	CHECK(!sel_end(vt, &s) && !marks(vt));
	/* A click that selected nothing leaves nothing to mark, but it was a drag. */
	sel_press(vt, &s, 1000, l0 + 1, 2, 400);
	CHECK(!sel_let_go(&s) && !s.dragging);
	sel_press(vt, &s, 5000, l0 + 1, 2, 400);
	CHECK(sel_end(vt, &s) && !s.dragging && !s.active && !marks(vt));
	/* After a drag and letting go, the selection stays. Ending it marks its
	 * rows. */
	sel_press(vt, &s, 9000, l0 + 5, 2, 400);
	sel_drag(vt, &s, l0 + 3, 1);
	CHECK(sel_let_go(&s) && s.active && !s.dragging);
	memset(vt->dirty, 0, 8);
	CHECK(sel_end(vt, &s) && !s.active && marks(vt) == 0x38);
	/* The press stays, and the next one on its cell counts on. */
	sel_press(vt, &s, 9100, l0 + 5, 2, 400);
	CHECK(s.clicks.count == 2 && s.active);
	/* A selection being dragged ends too. */
	CHECK(sel_end(vt, &s) && !s.active && !s.dragging);
	vt_free(vt);
}

/* Returns the selection of a press at row r of the screen and column col, for a word
 * or a line. */
static struct sel at(const struct vt *vt, int mode, int r, int col)
{
	return fit(vt, sel_of(mode, line(vt, r), col, line(vt, r), col));
}
static bool is(const struct vt *vt, struct sel s, int r0, int c0, int r1, int c1)
{
	bool ok = s.ra == line(vt, r0) && s.ca == c0 && s.rb == line(vt, r1) && s.cb == c1;
	if (!ok)
		fprintf(stderr, "range %lld.%d to %lld.%d\n", (long long)(s.ra - line(vt, 0)), s.ca,
			(long long)(s.rb - line(vt, 0)), s.cb);
	return ok;
}

/* SEL2, SEL3 */
static void test_wraps(void)
{
	/* The rows: 0 "see https:", 1 "//example.", 2 "org/a end", 3 "0123456789", 4
	 * "next". */
	struct vt *vt = mk(10, 8, 20);
	w(vt, "see https://example.org/a end\r\n0123456789\r\nnext");
	for (int r = 0; r < 3; r++)
		CHECK(is(vt, at(vt, SEL_LINE, r, 5), 0, 0, 2, INT_MAX));
	CHECK(is(vt, at(vt, SEL_WORD, 0, 6), 0, 4, 2, 4));
	CHECK(is(vt, at(vt, SEL_WORD, 1, 3), 0, 4, 2, 4));
	CHECK(is(vt, at(vt, SEL_WORD, 2, 0), 0, 4, 2, 4));
	TEXT(vt, at(vt, SEL_WORD, 1, 3), "https://example.org/a");
	TEXT(vt, at(vt, SEL_LINE, 1, 3), "see https://example.org/a end");
	/* Words within a row, and a full row whose line ends there. */
	CHECK(is(vt, at(vt, SEL_WORD, 0, 1), 0, 0, 0, 2));
	CHECK(is(vt, at(vt, SEL_WORD, 2, 7), 2, 6, 2, 8));
	CHECK(is(vt, at(vt, SEL_WORD, 3, 4), 3, 0, 3, 9));
	CHECK(is(vt, at(vt, SEL_LINE, 3, 4), 3, 0, 3, INT_MAX));
	CHECK(is(vt, at(vt, SEL_WORD, 4, 0), 4, 0, 4, 3));
	/* From one word to another, each grows at its own end. */
	CHECK(is(vt, fit(vt, sel_of(SEL_WORD, line(vt, 4), 1, line(vt, 1), 2)), 0, 4, 4, 3));
	CHECK(is(vt, fit(vt, sel_of(SEL_LINE, line(vt, 1), 1, line(vt, 4), 2)), 0, 0, 4, INT_MAX));
	/* By characters nothing grows. */
	CHECK(is(vt, at(vt, SEL_CHAR, 1, 3), 1, 3, 1, 3));
	/* The first rows are in the history. */
	w(vt, "\033[8;1H\n\n");
	CHECK(is(vt, at(vt, SEL_WORD, 0, 1), -2, 4, 0, 4) && is(vt, at(vt, SEL_LINE, 0, 1), -2, 0, 0, INT_MAX));
	vt_free(vt);

	/* A blank or a delimiter beside the join ends the word there. Blanks go on
	 * across it as a word does. */
	vt = mk(5, 6, 0);
	w(vt, "abcde fghi\r\nabcd(efg\r\nab      c");
	CHECK(is(vt, at(vt, SEL_WORD, 0, 2), 0, 0, 0, 4) && is(vt, at(vt, SEL_WORD, 1, 2), 1, 1, 1, 4));
	CHECK(is(vt, at(vt, SEL_WORD, 2, 2), 2, 0, 2, 3) && is(vt, at(vt, SEL_WORD, 2, 4), 2, 4, 2, 4));
	CHECK(is(vt, at(vt, SEL_WORD, 3, 0), 3, 0, 3, 2));
	CHECK(is(vt, at(vt, SEL_WORD, 4, 4), 4, 2, 5, 2) && is(vt, at(vt, SEL_WORD, 5, 1), 4, 2, 5, 2));
	vt_free(vt);

	/* A wide character did not fit, so the last cell does not belong to the
	 * line. */
	vt = mk(5, 4, 0);
	w(vt, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e!");
	CHECK(vt_abs_wraps(vt, line(vt, 0)) == 4);
	CHECK(is(vt, at(vt, SEL_WORD, 0, 0), 0, 0, 1, 2) && is(vt, at(vt, SEL_WORD, 1, 2), 0, 0, 1, 2));
	/* That cell is no text, but a blank of its row. */
	CHECK(is(vt, at(vt, SEL_WORD, 0, 4), 0, 4, 0, 4));
	vt_free(vt);
	/* Nor does it belong to the blanks before it, which end at the join. */
	vt = mk(5, 4, 0);
	w(vt, "ab  \xe6\x97\xa5");
	CHECK(vt_abs_wraps(vt, line(vt, 0)) == 4);
	CHECK(is(vt, at(vt, SEL_WORD, 0, 2), 0, 2, 0, 3) && is(vt, at(vt, SEL_WORD, 0, 4), 0, 4, 0, 4));
	vt_free(vt);
	/* From that cell, the selection does not grow back over a row of blanks into
	 * the row above. */
	vt = mk(5, 4, 0);
	w(vt, "ab       \xe6\x97\xa5");
	CHECK(vt_abs_wraps(vt, line(vt, 1)) == 4);
	CHECK(is(vt, at(vt, SEL_WORD, 1, 4), 1, 4, 1, 4) && is(vt, at(vt, SEL_WORD, 1, 3), 0, 2, 1, 3));
	vt_free(vt);

	/* A window that grew wider keeps the join in its place (RESIZE.md R4). */
	vt = mk(5, 4, 0);
	w(vt, "abcdefg");
	CHECK(vt_resize(vt, 9, 4) && vt_abs_wraps(vt, line(vt, 0)) == 5);
	CHECK(is(vt, at(vt, SEL_WORD, 0, 1), 0, 0, 1, 1) && is(vt, at(vt, SEL_WORD, 1, 0), 0, 0, 1, 1));
	CHECK(is(vt, at(vt, SEL_WORD, 0, 7), 0, 5, 0, 8)); /* the blanks behind the join */
	vt_free(vt);
	/* Blanks written before the join do not go with those behind it. */
	vt = mk(5, 4, 0);
	w(vt, "abc  de");
	CHECK(vt_resize(vt, 9, 4) && vt_abs_wraps(vt, line(vt, 0)) == 5);
	CHECK(is(vt, at(vt, SEL_WORD, 0, 7), 0, 5, 0, 8) && is(vt, at(vt, SEL_WORD, 0, 3), 0, 3, 0, 4));
	vt_free(vt);

	/* The alternate screen does not go on from the history of the main screen. */
	vt = mk(5, 3, 10);
	w(vt, "abcdefgh\r\n\r\n");
	CHECK(vt_abs_wraps(vt, line(vt, -1)) == 5);
	CHECK(is(vt, at(vt, SEL_WORD, 0, 0), -1, 0, 0, 2));
	w(vt, "\033[?1049h\033[Hxy");
	CHECK(is(vt, at(vt, SEL_WORD, 0, 0), 0, 0, 0, 1) && is(vt, at(vt, SEL_LINE, 0, 0), 0, 0, 0, INT_MAX));
	vt_free(vt);
}

/* SEL3. Whichever cell of a word is clicked, the word is the same. This tries random
 * text that wraps, some of it in the history, and windows that grew wider or
 * narrower. The cells behind a join belong to the word only if the click was there. */
static void test_word_same(void)
{
	static const char *const words[] = {
		"foo", "x", "(", "  ", " ", "      ", "\xe6\x97\xa5", "\xc3\xbc" "ber", "a-b/c", "\r\n",
	};
	long cells = 0, joined = 0, behind = 0, other = 0;
	for (int round = 0; round < 400; round++) {
		struct vt *vt = mk(4 + (int)rnd(8), 5, 8);
		for (int i = 0; i < 25; i++)
			w(vt, words[rnd(sizeof words / sizeof *words)]);
		if (rnd(2))
			CHECK(vt_resize(vt, 4 + (int)rnd(12), 5));
		for (int r = -vt->hist_count; r < vt->rows; r++)
			for (int c = 0; c < vt->cols; c++) {
				struct sel s = at(vt, SEL_WORD, r, c);
				int w0 = vt_abs_wraps(vt, line(vt, r));
				bool out = w0 && c >= w0;
				behind += out;
				joined += s.ra != s.rb;
				for (int64_t a = s.ra; a <= s.rb; a++) {
					int wr = vt_abs_wraps(vt, a);
					int x0 = a == s.ra ? s.ca : 0;
					int x1 = a == s.rb ? s.cb : wr - 1;
					for (int x = x0; x <= x1; x++) {
						struct sel o = at(vt, SEL_WORD, (int)(a - line(vt, 0)), x);
						cells++;
						other += o.ra != s.ra || o.ca != s.ca || o.rb != s.rb ||
							 o.cb != s.cb || (wr && x >= wr) != out;
					}
				}
			}
		vt_free(vt);
	}
	CHECK(other == 0);
	CHECK(cells > 100000 && joined > 5000 && behind > 1000);
	if (getenv("SEL_TEST_STATS"))
		fprintf(stderr, "SEL3: %ld cells, %ld words over a join, %ld behind one, %ld other\n", cells,
			joined, behind, other);
}


/* SEL2, SEL3. What holds for the rows clicked also holds for those that the
 * selection grew over: marks (SEL10, SEL15), output (SEL18), moves (SEL16, SEL19),
 * and drags (SEL22). */
static void test_wraps_held(void)
{
	/* Rows 2 to 4 are one word, and rows 0 and 6 have one each. */
	const char *text = "one\r\n\r\nabcdeABCDEfgh\r\n\r\nsix";
	struct vt *vt = mk(5, 8, 5);
	struct sel s = { 0 };
	w(vt, text);
	marks(vt);
	s = at(vt, SEL_WORD, 3, 2);
	sel_mark(vt, &s);
	CHECK(marks(vt) == 0x1c);
	/* A press, and then Shift. */
	s = (struct sel){ 0 };
	sel_press(vt, &s, 1000, line(vt, 3), 2, 400);
	sel_press(vt, &s, 1100, line(vt, 3), 2, 400);
	CHECK(is(vt, s, 2, 0, 4, 2) && s.aa == line(vt, 3) && s.ac == 2);
	sel_press(vt, &s, 1200, line(vt, 3), 2, 400);
	CHECK(is(vt, s, 2, 0, 4, INT_MAX));
	s = at(vt, SEL_WORD, 0, 1);
	sel_extend(vt, &s, line(vt, 3), 0);
	CHECK(is(vt, s, 0, 0, 4, 2));
	/* A drag from row 0 into the word, past it, and back. */
	s = at(vt, SEL_WORD, 0, 1);
	s.dragging = true;
	CHECK(sel_drag(vt, &s, line(vt, 2), 0) && is(vt, s, 0, 0, 4, 2) && marks(vt) == 0x1f);
	CHECK(sel_drag(vt, &s, line(vt, 6), 0) && is(vt, s, 0, 0, 6, 2) && marks(vt) == 0x71);
	CHECK(sel_drag(vt, &s, line(vt, 0), 0) && is(vt, s, 0, 0, 0, 2) && marks(vt) == 0x7f);
	/* A drag from the word down, and then up past it. */
	s = at(vt, SEL_WORD, 3, 1);
	s.dragging = true;
	CHECK(sel_drag(vt, &s, line(vt, 6), 0) && is(vt, s, 2, 0, 6, 2) && marks(vt) == 0x74);
	CHECK(sel_drag(vt, &s, line(vt, 0), 0) && is(vt, s, 0, 0, 4, 2) && marks(vt) == 0x77);

	/* SEL18. Output ends it in the rows that it grew over, and not beside them. */
	s = at(vt, SEL_WORD, 3, 2);
	static const struct { const char *out; bool ends; } outs[] = {
		{ "\033[3;1Hx", true }, { "\033[5;5Hx", true }, { "\033[2;1Hx", false }, { "\033[6;1Hx", false },
	};
	sel_hold(vt, &s);
	for (size_t i = 0; i < sizeof outs / sizeof *outs; i++) {
		vt_changed_start(vt);
		w(vt, outs[i].out);
		CHECK(sel_overwritten(&s, vt) == outs[i].ends);
	}
	vt_free(vt);

	/* SEL6, SEL18. The row clicked falls out of the history. The rows after it
	 * stay selected and are copied, until the last one is gone. */
	vt = vt_new(5, 8, 2, NULL);
	w(vt, text);
	s = at(vt, SEL_LINE, 2, 2);
	w(vt, "\033[8;1H\n\n\n\n\n");
	vt_changed_start(vt);
	sel_hold(vt, &s);
	CHECK(s.aa < vt_abs_first(vt) && !sel_overwritten(&s, vt));
	char *t = sel_text(vt, &s);
	CHECK(t && !strcmp(t, "ABCDEfgh"));
	free(t);
	w(vt, "\n\n");
	CHECK(sel_overwritten(&s, vt));
	vt_free(vt);

	/* SEL19. Rows 0 to 7 move in place. The word is in rows 2 to 4, and was
	 * clicked in row 3. */
	struct sel word = fit(NULL, sel_of(SEL_CHAR, 2, 0, 4, 2));
	word.aa = word.ea = 3, word.ac = word.ec = 2, word.mode = SEL_WORD;
	s = word;
	CHECK(sel_moved(&s, 0, 7, 1) == SEL_STAYS && s.ra == 1 && s.rb == 3 && s.aa == 2 && s.ea == 2);
	s = word; /* first it loses its first row, and then also the one clicked */
	CHECK(sel_moved(&s, 0, 7, 3) == SEL_CUT && s.ra == 0 && s.ca == 0 && s.rb == 1 && s.cb == 2 &&
	      s.aa == 0 && s.ac == 2);
	s = word;
	CHECK(sel_moved(&s, 0, 7, 4) == SEL_CUT && s.ra == 0 && s.ca == 0 && s.rb == 0 && s.cb == 2 &&
	      s.aa == 0 && s.ac == 0);
	s = word;
	CHECK(sel_moved(&s, 0, 7, 5) == SEL_ENDS);
	s = word; /* downwards: first its last row, and then the one clicked */
	CHECK(sel_moved(&s, 0, 4, -2) == SEL_CUT && s.ra == 4 && s.ca == 0 && s.rb == 4 && s.cb == INT_MAX &&
	      s.aa == 4 && s.ac == INT_MAX);
	/* Only a row that it grew over lies beyond the rows that moved. */
	s = word;
	CHECK(sel_moved(&s, 3, 7, 1) == SEL_ENDS);
	s = word;
	CHECK(sel_moved(&s, 0, 3, 1) == SEL_ENDS);
	/* Rows come in between those of the word. The selection ends, and its ends
	 * have the new numbers. */
	s = word;
	CHECK(sel_renumber_ends(&s, 3, 2) && s.ra == 2 && s.aa == 5 && s.rb == 6);
	s = word;
	CHECK(sel_renumber_ends(&s, 4, 2) && s.ra == 2 && s.aa == 3 && s.rb == 6);
	s = word;
	CHECK(!sel_renumber_ends(&s, 2, 2) && s.ra == 4 && s.aa == 5 && s.rb == 6);
	s = word;
	CHECK(!sel_renumber_ends(&s, 5, 2) && s.ra == 2 && s.rb == 4);

	/* SEL22. A selection being dragged grows over the text as output leaves it.
	 * Rows that it no longer reaches are drawn anew, though nothing was written
	 * there. */
	vt = mk(5, 8, 5);
	w(vt, text);
	s = at(vt, SEL_LINE, 2, 1);
	s.dragging = true;
	w(vt, "\033[3;3H\033[K");
	marks(vt);
	sel_refit(vt, &s);
	CHECK(is(vt, s, 2, 0, 2, INT_MAX) && marks(vt) == 0x1c);
	w(vt, "\033[3;3Hxyz+");
	marks(vt);
	sel_refit(vt, &s);
	CHECK(is(vt, s, 2, 0, 4, INT_MAX) && marks(vt) == 0x1c);
	/* A change in the columns of a word marks only its row. */
	s = at(vt, SEL_WORD, 0, 0);
	s.dragging = true;
	w(vt, "\033[1;4H(");
	marks(vt);
	sel_refit(vt, &s);
	CHECK(is(vt, s, 0, 0, 0, 2) && marks(vt) == 1);
	/* A selection that is done keeps its range. One that is not active yet marks
	 * nothing. */
	s = at(vt, SEL_LINE, 2, 1);
	struct sel done = s;
	w(vt, "\033[3;3H\033[K");
	marks(vt);
	sel_refit(vt, &s);
	CHECK(sel_same(&s, &done) && !marks(vt));
	s.active = false;
	s.dragging = true;
	sel_refit(vt, &s);
	CHECK(!marks(vt));
	vt_free(vt);

	/* SEL17. The last line goes on into an empty row. */
	vt = mk(5, 4, 5);
	w(vt, "abcdef\b \r\n");
	CHECK(sel_all(vt, &s) && is(vt, s, 0, 0, 1, INT_MAX));
	vt_free(vt);
}

/* SEL3, SEL19. A scroll cut off the last rows of a word selection, so its anchor is
 * now at the end of a row (INT_MAX). Extended below that row, it begins there. It
 * must not grow from there: counting down from INT_MAX took seconds a frame. */
static void test_cut_word_begin(void)
{
	struct vt *vt = vt_new(20, 10, 100, NULL);
	vt_write(vt, "\033[?1049h", 8);
	for (int i = 0; i < 10; i++) {
		char b[32];
		int n = snprintf(b, sizeof b, "\033[%d;1Hword%d foo", i + 1, i);
		vt_write(vt, b, (size_t)n);
	}
	int64_t s0 = (int64_t)vt->scrolled;
	struct sel s = { .active = true, .mode = SEL_WORD, .aa = s0 + 7, .ac = 1, .ea = s0 + 4, .ec = 1 };
	sel_fit(vt, &s);
	CHECK(sel_moved(&s, s0, s0 + 7, -2) == SEL_CUT && s.aa == s0 + 7 && s.ac == INT_MAX);
	sel_extend(vt, &s, s0 + 9, 2);
	CHECK(s.ra == s0 + 7 && s.ca >= vt->cols && s.rb == s0 + 9 && s.cb == 4);
	vt_free(vt);
}

int main(void)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	test_range();
	test_range_wide();
	test_overwritten();
	test_lost();
	test_fell_out();
	test_covers();
	test_text();
	test_text_apart();
	test_text_blanks();
	test_text_wider();
	test_text_nomem();
	test_mark();
	test_sel_mark();
	test_clicks();
	test_drag();
	test_drag_marks();
	test_all();
	test_renumber();
	test_moved();
	test_cut_word_begin();
	test_wraps();
	test_word_same();
	test_wraps_held();
	test_clicks_moved();
	test_rows_moved();
	test_resized();
	test_new();
	test_end();
	test_split();
	test_renumber_chain();
	test_hold();
	test_property();
	printf("test_sel: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
