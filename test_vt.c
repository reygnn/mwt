/* test_vt.c - the VT core without a window: feeds sequences and checks the grid:
 * make check */
#define _XOPEN_SOURCE 700
#include "vt_priv.h"
#include "compose.h"
#include "version.h"

#include <limits.h>
#include <stdint.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures, checks;

/* Makes one allocation fail, once countdown others have succeeded. -1 is for none. */
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t sz);
void *__real_realloc(void *p, size_t n);
static long countdown = -1;
static long reallocs; /* calls of realloc, failed or not */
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
void *__wrap_realloc(void *p, size_t n)
{
	reallocs++;
	return inject() ? NULL : __real_realloc(p, n);
}
static char replybuf[256];
static char titlebuf[VT_OSC_MAX];

static void on_write(void *ud, const char *b, size_t n)
{
	(void)ud;
	/* A reply that does not fit must fail a check, and not stop the test in
	 * ASan. */
	size_t l = strlen(replybuf), room = sizeof replybuf - 1 - l;
	strncat(replybuf, b, n < room ? n : room);
}

static void on_title(void *ud, const char *t)
{
	(void)ud;
	snprintf(titlebuf, sizeof titlebuf, "%s", t);
}

/* colors that are easy to tell apart in a reply */
static uint32_t on_color(void *ud, uint32_t c)
{
	(void)ud;
	return c == COL_DEFAULT_FG ? 0xdcdccc : c == COL_DEFAULT_BG ? 0x1e1e1e :
	       c == COL_CURSOR ? 0x00ff7f : c << 16 | 0x0102;
}

/* What the renumber callback got: the number of calls, the rows in all, and from of
 * the last one. */
static int renum_calls;
static int64_t renum_rows;
static int64_t renum_from;

/* Both callbacks in the order they came: "r from n;" and "m alt lo hi n;". */
static char evlog[512];

static void on_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	renum_calls++;
	renum_from = from;
	renum_rows += n;
	size_t l = strlen(evlog);
	snprintf(evlog + l, sizeof evlog - l, "r %lld %lld;", (long long)from, (long long)n);
}

static void on_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	size_t l = strlen(evlog);
	snprintf(evlog + l, sizeof evlog - l, "m %lld %lld %lld;", (long long)lo,
		 (long long)hi, (long long)n);
}

static struct vt *mk(int cols, int rows, int hist)
{
	struct vt_callbacks cb = { .write = on_write, .title = on_title, .color = on_color,
				   .renumber = on_renumber, .moved = on_moved };
	replybuf[0] = titlebuf[0] = evlog[0] = 0;
	renum_calls = renum_rows = 0;
	renum_from = -1;
	struct vt *vt = vt_new(cols, rows, hist, &cb);
	if (vt)
		vt_hold(vt, INT64_MIN, INT64_MAX); /* told of every line */
	return vt;
}

/* Writes a copy that ends with the text, without its NUL, so that ASan sees any read
 * behind it. */
static void w(struct vt *vt, const char *s)
{
	size_t n = strlen(s);
	char *exact = __real_malloc(n ? n : 1);
	if (!exact)
		abort();
	memcpy(exact, s, n);
	vt_write(vt, exact, n);
	free(exact);
}

static void enc(char **o, uint32_t cp)
{
	unsigned char *p = (unsigned char *)*o;
	if (cp < 0x80) { *p++ = cp; }
	else if (cp < 0x800) { *p++ = 0xc0 | cp >> 6; *p++ = 0x80 | (cp & 0x3f); }
	else if (cp < 0x10000) { *p++ = 0xe0 | cp >> 12; *p++ = 0x80 | (cp >> 6 & 0x3f); *p++ = 0x80 | (cp & 0x3f); }
	else { *p++ = 0xf0 | cp >> 18; *p++ = 0x80 | (cp >> 12 & 0x3f); *p++ = 0x80 | (cp >> 6 & 0x3f); *p++ = 0x80 | (cp & 0x3f); }
	*o = (char *)p;
}

/* Returns the text of a line without its trailing blanks. */
static const char *text(const struct cell *l, int len)
{
	static char buf[1024];
	char *o = buf;
	for (int i = 0; i < len; i++)
		if (!(l[i].attr & ATTR_WDUMMY))
			enc(&o, l[i].cp);
	*o = 0;
	while (o > buf && o[-1] == ' ')
		*--o = 0;
	return buf;
}

static const char *row(struct vt *vt, int r)
{
	int len;
	const struct cell *l = vt_view_line(vt, r, &len);
	return l ? text(l, len) : "(null)";
}

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(a, b) do { checks++; const char *_a = (a), *_b = (b); \
	if (strcmp(_a, _b)) { failures++; fprintf(stderr, \
	"%s:%d: FAIL: %s == \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)

static void test_wrap(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "hello world!");
	CHECK_STR(row(vt, 0), "hello worl");
	CHECK_STR(row(vt, 1), "d!");
	CHECK(vt->pri[0]->wrap == 10 && vt_abs_wraps(vt, 0) == 10);
	CHECK(vt->c.x == 2 && vt->c.y == 1);
	w(vt, "\r\n0123456789");
	CHECK(vt->c.x == 9 && vt->c.y == 2 && vt->c.wrapnext);
	w(vt, "\r");
	CHECK(!vt->c.wrapnext && vt->c.x == 0);
	w(vt, "\033[?7l\033[1;1Habcdefghijkl");
	CHECK_STR(row(vt, 0), "abcdefghil");
	vt_free(vt);
}

static void test_cursor_erase(void)
{
	struct vt *vt = mk(10, 4, 0);
	w(vt, "aaaaaaaaaa\r\nbbbbbbbbbb\r\ncccccccccc\r\ndddddddddd");
	w(vt, "\033[2;5H\033[K");
	CHECK_STR(row(vt, 1), "bbbb");
	w(vt, "\033[3;5H\033[1K");
	CHECK_STR(row(vt, 2), "     ccccc");
	w(vt, "\033[2;1H\033[J");
	CHECK_STR(row(vt, 0), "aaaaaaaaaa");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 3), "");
	w(vt, "\033[5;20H");
	CHECK(vt->c.x == 9 && vt->c.y == 3);
	w(vt, "\033[2A\033[3D");
	CHECK(vt->c.x == 6 && vt->c.y == 1);
	w(vt, "x\033[2Ky");
	CHECK_STR(row(vt, 1), "       y");
	vt_free(vt);
}

static void test_scroll_history(void)
{
	struct vt *vt = mk(10, 3, 100);
	w(vt, "one\r\ntwo\r\nthree\r\nfour\r\nfive");
	CHECK_STR(row(vt, 0), "three");
	CHECK_STR(row(vt, 2), "five");
	CHECK(vt->hist_count == 2);
	int len;
	const struct cell *first = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK_STR(text(first, len), "one");
	vt_scroll_view(vt, 1);
	CHECK_STR(row(vt, 0), "two");
	CHECK_STR(row(vt, 2), "four");
	w(vt, "\r\nsix");
	CHECK(vt->view == 2);
	CHECK_STR(row(vt, 0), "two");
	vt_scroll_view(vt, -100);
	CHECK_STR(row(vt, 2), "six");
	/* A region below the first row keeps nothing. */
	w(vt, "\033[2;3r\033[3;1H\nX");
	CHECK(vt->hist_count == 3);
	CHECK_STR(row(vt, 0), "four");
	CHECK_STR(row(vt, 1), "six");
	CHECK_STR(row(vt, 2), "X");
	/* RESIZE.md H4 */
	w(vt, "\033[3J");
	CHECK(vt->hist_count == 0);
	vt_free(vt);
}

static const char *hist_line(struct vt *vt, int back) /* 1 is the newest */
{
	int len;
	const struct cell *l = vt_abs_line(vt, (int64_t)vt->scrolled - back, &len);
	return l ? text(l, len) : "(null)";
}

/* A slot of the history keeps its cells. A line goes in without realloc unless it is
 * longer than the one before it in that slot. */
static void test_history_slots(void)
{
	struct vt *vt = mk(10, 1, 3); /* each line feed moves the row into the history */
	w(vt, "abcdef\r\nabcdef\r\nabcdef\r\nabcdef\r\n");
	CHECK(vt->hist_count == 3);
	long before = reallocs;
	for (int i = 0; i < 30; i++)
		w(vt, i % 2 ? "xyz\r\n" : "uvwxyz\r\n");
	CHECK(reallocs == before);
	CHECK_STR(hist_line(vt, 1), "xyz");
	CHECK_STR(hist_line(vt, 2), "uvwxyz");
	/* longer than its slot */
	w(vt, "0123456789");
	w(vt, "\r\n");
	CHECK(reallocs == before + 1);
	CHECK_STR(hist_line(vt, 1), "0123456789");
	/* If a slot cannot grow, it keeps its cells, and the line goes in empty. */
	countdown = 0;
	w(vt, "9876543210\r\n");
	countdown = -1;
	CHECK(vt->hist_count == 3);
	CHECK_STR(hist_line(vt, 1), "");
	CHECK_STR(hist_line(vt, 2), "0123456789");
	w(vt, "ab\r\n");
	CHECK_STR(hist_line(vt, 1), "ab");
	CHECK_STR(hist_line(vt, 2), "");
	CHECK_STR(hist_line(vt, 3), "0123456789");
	vt_free(vt);
}

/* Returns whether each row's bound (row.used) covers what a rule needs: every cell
 * that is not a default blank, which H1, R1, R3 and R4 copy by it, and the join
 * (I2). It must also lie within the row. How tight it is only matters for speed. */
static bool used_ok(const struct vt *vt)
{
	struct row **sc[2] = { vt->pri, vt->alt };
	for (int s = 0; s < 2; s++)
		for (int r = 0; r < vt->rows; r++) {
			const struct row *l = sc[s][r];
			if (l->used < 0 || l->used > vt->cols || l->used < l->wrap)
				return false;
			for (int x = l->used; x < vt->cols; x++) {
				struct cell c = l->c[x];
				if (c.cp != ' ' || c.fg != COL_DEFAULT_FG || c.bg != COL_DEFAULT_BG || c.attr)
					return false;
			}
		}
	return true;
}

/* H1. Whatever changes a row, the bound covers its cells, and the history gets its
 * content. */
static void test_row_bound(void)
{
	struct vt *vt = mk(12, 3, 10);
	CHECK(used_ok(vt));
	w(vt, "abc");
	CHECK(used_ok(vt));
	/* Erases to the end and in the middle. */
	w(vt, "\033[1;2H\033[K");
	CHECK_STR(row(vt, 0), "a");
	CHECK(used_ok(vt));
	w(vt, "\033[1;1Habcdef\033[1;2H\033[2X");
	CHECK_STR(row(vt, 0), "a  def");
	CHECK(used_ok(vt));
	{ /* what lies behind the erase goes into the history too (H1) */
		struct vt *h = mk(12, 1, 10);
		w(h, "abcdef\033[1;2H\033[2X\r\n");
		int hl;
		CHECK(vt_abs_line(h, vt_abs_first(h), &hl) && hl == 6);
		CHECK_STR(hist_line(h, 1), "a  def");
		vt_free(h);
	}
	/* all the way to the end, as it has a color */
	w(vt, "\033[2;3H\033[41m\033[K\033[m");
	CHECK(vt->line[1]->c[11].bg == 1 && used_ok(vt));
	/* ICH and DCH, also with colored blanks. */
	w(vt, "\033[3;1Hxy\033[1;1H\033[3@");
	CHECK_STR(row(vt, 0), "   a  def");
	CHECK(used_ok(vt));
	w(vt, "\033[44m\033[2P\033[m");
	CHECK(vt->line[0]->c[11].bg == 4 && used_ok(vt));
	/* Insert mode, a wide character, and a wrap. */
	w(vt, "\033[3;1H\033[4h\xe6\xbc\xa2\033[4l");
	CHECK_STR(row(vt, 2), "\xe6\xbc\xa2xy");
	CHECK(used_ok(vt));
	w(vt, "\033[3;12Hzq"); /* scrolls: the row of z is full, and that of q is new */
	CHECK_STR(row(vt, 2), "q");
	CHECK(vt->line[1]->c[11].cp == 'z' && used_ok(vt));
	/* The history keeps the content of each row: short lines stay short, but not
	 * colored ones. */
	w(vt, "\033[2J\033[H1\r\n22\r\n\033[42m\033[K\033[m\r\n\n\n\n");
	int len;
	int64_t a = vt_abs_first(vt) + vt->hist_count - 4;
	CHECK(vt_abs_line(vt, a, &len) && len == 1);
	CHECK(vt_abs_line(vt, a + 1, &len) && len == 2);
	CHECK(vt_abs_line(vt, a + 2, &len) && len == 12);
	CHECK(vt_abs_line(vt, a + 3, &len) && len == 0);
	CHECK(used_ok(vt));
	/* RI scrolls a region: its rows change places, and the new first one is
	 * blank. */
	w(vt, "\033[H\033[2Jtop\r\nmid\033[1;2r\033[1;1H\033M\033[r");
	CHECK_STR(row(vt, 1), "top");
	CHECK(used_ok(vt));
	/* Every row is full, and the alternate screen has its own. */
	w(vt, "\033[HEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEE");
	CHECK(used_ok(vt));
	w(vt, "\033[?1049h");
	CHECK_STR(row(vt, 0), "");
	CHECK(used_ok(vt));
	w(vt, "alt\033[?1049l");
	CHECK_STR(row(vt, 0), "EEEEEEEEEEEE");
	CHECK(used_ok(vt));
	/* A resize cuts the rows of the screen (R4) and lays out the history anew
	 * (R1), also the rows that come back from it. */
	w(vt, "\033[H\033[2J\033[3J" "EEEEEEEEEEEEEEEEEEEEEEEE\r\nabc");
	CHECK(vt_resize(vt, 5, 3) && vt->hist_count == 0 && vt->c.y == 2);
	CHECK_STR(row(vt, 0), "EEEEE");
	CHECK_STR(row(vt, 2), "abc");
	CHECK(used_ok(vt));
	CHECK(vt_resize(vt, 2, 3) && used_ok(vt));
	CHECK_STR(row(vt, 2), "ab");
	w(vt, "\r\n\r\n");
	CHECK(vt->hist_count == 2 && vt_resize(vt, 20, 4) && vt->hist_count == 1 && vt->c.y == 3);
	CHECK_STR(row(vt, 0), "EE");
	CHECK_STR(row(vt, 1), "ab");
	CHECK(used_ok(vt));
	w(vt, "\033c");
	CHECK_STR(row(vt, 0), "");
	CHECK(used_ok(vt));
	vt_free(vt);
}

static void test_scroll_region_ops(void)
{
	struct vt *vt = mk(5, 5, 0);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5");
	w(vt, "\033[2;4r\033[2;1H\033[L");
	CHECK_STR(row(vt, 0), "1");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "2");
	CHECK_STR(row(vt, 3), "3");
	CHECK_STR(row(vt, 4), "5");
	w(vt, "\033[2M");
	CHECK_STR(row(vt, 1), "3");
	CHECK_STR(row(vt, 2), "");
	CHECK_STR(row(vt, 4), "5");
	w(vt, "\033[2;1H\033M");
	CHECK_STR(row(vt, 2), "3");
	w(vt, "\033[r\033[S");
	CHECK_STR(row(vt, 0), "");
	CHECK_STR(row(vt, 4), "");
	w(vt, "\033[T");
	CHECK_STR(row(vt, 4), "5");
	vt_free(vt);
}

static void test_sgr(void)
{
	struct vt *vt = mk(20, 2, 0);
	w(vt, "\033[1;4;31ma\033[38;2;1;2;3mb\033[38:2::4:5:6mc\033[48;5;100;39md"
	      "\033[38:5:200m\033[22;24me\033[0mf\033[58:2::1:2:3;3mg\033[m\033[94;103mh");
	struct cell *l = vt->pri[0]->c;
	CHECK(l[0].fg == 1 && (l[0].attr & ATTR_BOLD) && (l[0].attr & ATTR_UNDERLINE));
	CHECK(l[1].fg == (COL_RGB | 0x010203));
	CHECK(l[2].fg == (COL_RGB | 0x040506));
	CHECK(l[3].bg == 100 && l[3].fg == COL_DEFAULT_FG);
	CHECK(l[4].fg == 200 && !(l[4].attr & (ATTR_BOLD | ATTR_UNDERLINE)));
	CHECK(l[5].fg == COL_DEFAULT_FG && l[5].bg == COL_DEFAULT_BG && l[5].attr == ATTR_TEXT);
	CHECK((l[6].attr & ATTR_ITALIC) && l[6].fg == COL_DEFAULT_FG);
	CHECK(l[7].fg == 12 && l[7].bg == 11);
	w(vt, "\033[44m\033[2;1H\033[K");
	CHECK(vt->pri[1]->c[10].bg == 4);
	vt_free(vt);
}

static void test_wide(void)
{
	struct vt *vt = mk(6, 2, 0);
	w(vt, "a\xe7\x95\x8c" "b");
	CHECK(vt->pri[0]->c[1].cp == 0x754c && (vt->pri[0]->c[1].attr & ATTR_WIDE));
	CHECK(vt->pri[0]->c[2].attr & ATTR_WDUMMY);
	CHECK(vt->pri[0]->c[3].cp == 'b' && vt->c.x == 4);
	w(vt, "\033[1;3Hx");
	CHECK(vt->pri[0]->c[1].cp == ' ' && !(vt->pri[0]->c[1].attr & ATTR_WIDE));
	CHECK(vt->pri[0]->c[2].cp == 'x');
	w(vt, "\033[1;6H\xe7\x95\x8c");
	CHECK(vt->pri[1]->c[0].cp == 0x754c && vt->c.y == 1 && vt->c.x == 2);
	vt_free(vt);
}

/* Returns row 0 with W and d for the halves of a wide character. */
static const char *shape(struct vt *vt)
{
	static char buf[64];
	int x = 0;
	for (; x < vt->cols && x < (int)sizeof buf - 1; x++) {
		const struct cell *l = &vt->line[0]->c[x];
		buf[x] = l->attr & ATTR_WIDE ? 'W' : l->attr & ATTR_WDUMMY ? 'd' : (char)l->cp;
	}
	buf[x] = 0;
	return buf;
}

static void test_wide_insert(void)
{
#define KANJI "\xe6\xbc\xa2"
	static const struct { const char *seq, *want; } cases[] = {
		/* ICH, from either half */
		{ KANJI KANJI "\033[1;1H\033[@", " WdWd     " },
		{ KANJI KANJI "\033[1;1H\033[2@", "  WdWd    " },
		{ KANJI KANJI "\033[1;2H\033[@", "   Wd     " },
		{ KANJI KANJI "\033[1;3H\033[@", "Wd Wd     " },
		/* ICH: a character that no longer fits is dropped whole */
		{ "abcdefg" KANJI "\033[1;1H\033[@", " abcdefgWd" },
		{ "abcdefg" KANJI "\033[1;1H\033[2@", "  abcdefg " },
		{ "abcdefg" KANJI "\033[1;1H\033[3@", "   abcdefg" },
		{ KANJI KANJI "\033[1;1H\033[99@", "          " },
		{ KANJI KANJI "\033[1;2H\033[99@", "          " },
		/* IRM, the same */
		{ "\033[4h" KANJI KANJI "\033[1;1Hx", "xWdWd     " },
		{ "\033[4h" KANJI KANJI "\033[1;2Hx", " x Wd     " },
		{ "\033[4h" KANJI KANJI "\033[1;1H" KANJI, "WdWdWd    " },
		{ "\033[4h" KANJI KANJI "\033[1;2H" KANJI, " Wd Wd    " },
		{ "\033[4habcdefg" KANJI "\033[1;1Hx", "xabcdefgWd" },
		{ "\033[4habcdefgh" KANJI "\033[1;1Hx", "xabcdefgh " },
		{ "\033[4habcdefgh" KANJI "\033[1;1H" KANJI, "Wdabcdefgh" },
		/* DCH breaks up what it cuts */
		{ KANJI KANJI "\033[1;1H\033[P", " Wd       " },
		{ KANJI KANJI "\033[1;2H\033[P", " Wd       " },
		{ KANJI KANJI "\033[1;1H\033[3P", "          " },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(10, 2, 0);
		w(vt, cases[i].seq);
		CHECK_STR(shape(vt), cases[i].want);
		vt_free(vt);
	}
#undef KANJI
}

/* ---- fuzz: random streams, and what must hold whatever comes in ---------- */

static unsigned long long fuzz_state;
static unsigned fuzz_rand(void)
{
	fuzz_state ^= fuzz_state << 13;
	fuzz_state ^= fuzz_state >> 7;
	fuzz_state ^= fuzz_state << 17;
	return (unsigned)(fuzz_state >> 11);
}

/* what a terminal said: a hash of its replies, and its last title */
struct fuzz_said {
	unsigned long long replies;
	size_t reply_bytes;
	char title[VT_OSC_MAX + 1];
	int titles;
};
static void fuzz_write(void *ud, const char *b, size_t n)
{
	struct fuzz_said *s = ud;
	for (size_t i = 0; i < n; i++)
		s->replies = (s->replies ^ (unsigned char)b[i]) * 0x100000001b3ull;
	s->reply_bytes += n;
}
static void fuzz_title(void *ud, const char *t)
{
	struct fuzz_said *s = ud;
	snprintf(s->title, sizeof s->title, "%s", t);
	s->titles++;
}

static const char *const fuzz_frags[] = {
	"\033", "\033[", "\033]", "\033P", "\a", "\033\\", "\030", "\032", "\r", "\n",
	"\b", "\t", "\v", "\f", "\x7f", "\016", "\017",
	"\033[K", "\033[1K", "\033[2K", "\033[J", "\033[1J", "\033[2J", "\033[3J",
	"\033[99999C", "\033[99999D", "\033[99999A", "\033[99999B", "\033[0G", "\033[40G",
	"\033[;;;K", "\033[H", "\033[2;3H", "\033[1;2H", "\033[3G", "\033[4G", "\033[D", "\033[C",
	"\033[?1049h", "\033[?1049l", "\033[?47h", "\033[?47l", "\033[?1047h", "\033[?1047l",
	"\033[?6h", "\033[?6l", "\033[?7l", "\033[?7h", "\033[4h", "\033[4l", "\033[20h", "\033[20l",
	"\033[3;5r", "\033[r", "\033[1;1r", "\033[999;999r", "\033[5;2r",
	"\033[L", "\033[M", "\033[99L", "\033[99M", "\033[S", "\033[T", "\033[99S", "\033[99T",
	"\033[P", "\033[@", "\033[X", "\033[2P", "\033[2@", "\033[2X", "\033[99P", "\033[99@", "\033[99X",
	"\033[9b", "\033[Z", "\033[9Z", "\033[9I", "\033[I", "\033[g", "\033[3g",
	"\033H", "\033M", "\033D", "\033E", "\0337", "\0338", "\033c", "\033[!p", "\033#8",
	"\033(0", "\033(B", "\033)0", "\033[6n", "\033[c", "\033[18t", "\033[?2004$p",
	"\033[?6n", "\033[5n", "\033[>c", "\033[>q", "\033[4$p", "\033]2;ab\033\\",
	"\033[1;31m", "\033[38;2;1;2;3m", "\033[38:2::1:2:3m", "\033[38;5m", "\033[38;2m",
	"\033[0m", "\033[7m", "\033[2 q", "\033]0;x\a", "\033]2;\xff\a",
	"\033[41m", "\033[44m", "\033[49m", "\033[48;5;9m",
	"\xc3", "\xe2\x82", "\xf0\x9f\x98", "\xff", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80",
	"\xc3\xa4", "\xe2\x82\xac", "\xcc\x80", "\xe2\x80\x8d",
	/* enough wide characters for every operation to meet one */
	"\xe6\xbc\xa2", "\xe6\xbc\xa2", "\xe6\xbc\xa2\xe5\xad\x97", "\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2",
	"\xf0\x9f\x99\x82", "\xf0\x9f\x99\x82",
	"abc", " ", "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
};

static size_t fuzz_gen(char *o, size_t cap)
{
	size_t n = 0, nf = sizeof fuzz_frags / sizeof *fuzz_frags;
	while (n + 64 < cap) {
		if (fuzz_rand() % 20 == 0) {
			for (int k = fuzz_rand() % 32; k > 0; k--)
				o[n++] = (char)fuzz_rand();
		} else {
			const char *f = fuzz_frags[fuzz_rand() % nf];
			size_t l = strlen(f);
			memcpy(o + n, f, l);
			n += l;
		}
	}
	return n;
}

/* I2. Returns whether an erase may have left this cell, in any background: only such
 * cells are behind a join. */
static bool erased_blank(struct cell c)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && !c.attr;
}

/* Returns what is wrong, or NULL. */
static const char *fuzz_broken_grid(struct row **s, int cols, int rows)
{
	for (int r = 0; r < rows; r++) {
		if (s[r]->wrap < 0 || s[r]->wrap > s[r]->used || s[r]->used > cols)
			return "a row's wrap or its count of written cells out of range";
		for (int x = 0; x < cols; x++) {
			unsigned a = s[r]->c[x].attr;
			if ((a & ATTR_WIDE) && (x + 1 >= cols || !(s[r]->c[x + 1].attr & ATTR_WDUMMY)))
				return "left half of a wide character without its right half";
			if ((a & ATTR_WDUMMY) && (x == 0 || !(s[r]->c[x - 1].attr & ATTR_WIDE)))
				return "right half of a wide character without its left half";
			if (!(a & ATTR_TEXT) && (s[r]->c[x].cp != ' ' || s[r]->c[x].fg != COL_DEFAULT_FG || a))
				return "a cell that was not written and is no blank";
		}
		for (int x = s[r]->wrap; s[r]->wrap && x < cols; x++)
			if (!erased_blank(s[r]->c[x]))
				return "a cell behind a row's wrap that no erase left (I2)";
	}
	return NULL;
}

/* I3. Returns what is wrong, or NULL. */
static const char *joins_broken(const struct vt *vt)
{
	if (vt->pri[vt->rows - 1]->wrap || vt->alt[vt->rows - 1]->wrap)
		return "the last row of a screen goes on (I3)";
	return NULL;
}

static const char *fuzz_broken(const struct vt *vt)
{
	if (vt->c.x < 0 || vt->c.x >= vt->cols || vt->c.y < 0 || vt->c.y >= vt->rows)
		return "cursor outside the grid";
	if (vt->top < 0 || vt->bot >= vt->rows || vt->top > vt->bot)
		return "scroll region outside the grid";
	/* I7. No row of the history is longer than the screen is wide. */
	for (int64_t i = vt_abs_first(vt); i < (int64_t)vt->scrolled; i++) {
		int n;
		vt_abs_line(vt, i, &n);
		if (n > vt->cols)
			return "a history line longer than the screen is wide";
		const struct cell *l = vt_abs_line(vt, i, &n);
		for (int x = vt_abs_wraps(vt, i); vt_abs_wraps(vt, i) && x < n; x++)
			if (!erased_blank(l[x]))
				return "a cell behind a history line's wrap that no erase left (I2)";
		for (int x = 0; x < n; x++) {
			if ((l[x].attr & ATTR_WIDE) && (x + 1 >= n || !(l[x + 1].attr & ATTR_WDUMMY)))
				return "a history line with a left half alone (I5)";
			if ((l[x].attr & ATTR_WDUMMY) && (x == 0 || !(l[x - 1].attr & ATTR_WIDE)))
				return "a history line with a right half alone (I5)";
		}
	}
	const char *why = fuzz_broken_grid(vt->pri, vt->cols, vt->rows);
	if (!why)
		why = fuzz_broken_grid(vt->alt, vt->cols, vt->rows);
	return why ? why : joins_broken(vt);
}

static bool fuzz_cells(const struct cell *a, const struct cell *b, int n)
{
	for (int x = 0; x < n; x++)
		if (a[x].cp != b[x].cp || a[x].fg != b[x].fg || a[x].bg != b[x].bg ||
		    a[x].attr != b[x].attr)
			return false;
	return true;
}

/* compares the cells, and where the line goes on */
static bool fuzz_rows(const struct row *a, const struct row *b, int cols)
{
	return a->wrap == b->wrap && fuzz_cells(a->c, b->c, cols);
}

static bool fuzz_cursor(const struct vt_cursor *a, const struct vt_cursor *b)
{
	return a->x == b->x && a->y == b->y && a->wrapnext == b->wrapnext &&
	       fuzz_cells(&a->tmpl, &b->tmpl, 1) && a->charset[0] == b->charset[0] &&
	       a->charset[1] == b->charset[1] && a->gl == b->gl && a->origin == b->origin;
}

/* Compares everything: both screens, the history, and what each terminal said. */
static bool fuzz_same(const struct vt *a, const struct vt *b,
		      const struct fuzz_said *sa, const struct fuzz_said *sb)
{
	if (!fuzz_cursor(&a->c, &b->c) || !fuzz_cursor(&a->saved_pri, &b->saved_pri) ||
	    !fuzz_cursor(&a->saved_alt, &b->saved_alt) || a->mode != b->mode ||
	    a->state != b->state || a->top != b->top || a->bot != b->bot ||
	    a->cursor_style != b->cursor_style || a->hist_count != b->hist_count ||
	    a->scrolled != b->scrolled || memcmp(a->tabs, b->tabs, VT_MAX_COLS * sizeof *a->tabs))
		return false;
	if ((a->mode & MODE_ALTSCREEN) && a->pri_y != b->pri_y)
		return false;
	for (int r = 0; r < a->rows; r++)
		if (!fuzz_rows(a->pri[r], b->pri[r], a->cols) || !fuzz_rows(a->alt[r], b->alt[r], a->cols))
			return false;
	for (int64_t i = vt_abs_first(a); i < vt_abs_first(a) + a->hist_count; i++) {
		int la, lb;
		const struct cell *ca = vt_abs_line(a, i, &la), *cb = vt_abs_line(b, i, &lb);
		if (!ca || !cb || la != lb || !fuzz_cells(ca, cb, la) ||
		    vt_abs_wraps(a, i) != vt_abs_wraps(b, i))
			return false;
	}
	return sa->replies == sb->replies && sa->reply_bytes == sb->reply_bytes &&
	       sa->titles == sb->titles && !strcmp(sa->title, sb->title);
}

/* RESIZE.md, section 3. Returns what differs between two states after a resize, or
 * NULL.
 *
 * Compared are the rows of the main screen with their joins and prompts (S9), those of
 * the history with their numbers, the cursor, the saved cursor, the row behind the
 * alternate screen, and the tab stops, which a resize leaves alone.
 *
 * Not compared are the alternate screen and its cursors, the region and the view,
 * which a resize resets, and what is to be drawn. */

static const char *same_cells(const struct cell *a, const struct cell *b, int n)
{
	static char why[48];
	for (int x = 0; x < n; x++)
		if (a[x].cp != b[x].cp || a[x].fg != b[x].fg || a[x].bg != b[x].bg ||
		    a[x].attr != b[x].attr) {
			snprintf(why, sizeof why, "column %d", x);
			return why;
		}
	return NULL;
}

static const char *same_state(const struct vt *a, const struct vt *b)
{
	static char why[128];
	const char *w;
	if (a->cols != b->cols || a->rows != b->rows)
		return "the size";
	if (memcmp(a->tabs, b->tabs, VT_MAX_COLS * sizeof *a->tabs))
		return "the tab stops";
	if (a->hist_count != b->hist_count || vt_abs_first(a) != vt_abs_first(b) ||
	    a->scrolled != b->scrolled) {
		snprintf(why, sizeof why, "the history: %d rows from %lld, %d rows from %lld",
			 a->hist_count, (long long)vt_abs_first(a), b->hist_count,
			 (long long)vt_abs_first(b));
		return why;
	}
	/* On the alternate screen, the cursor is that screen's. pri_y is the row
	 * where the main screen's was left. */
	bool alt = a->mode & MODE_ALTSCREEN;
	if (alt != !!(b->mode & MODE_ALTSCREEN))
		return "the screen that is shown";
	if (alt ? a->pri_y != b->pri_y :
		  a->c.x != b->c.x || a->c.y != b->c.y || a->c.wrapnext != b->c.wrapnext) {
		snprintf(why, sizeof why, "the cursor: %d,%d%s and %d,%d%s", alt ? 0 : a->c.x,
			 alt ? a->pri_y : a->c.y, !alt && a->c.wrapnext ? "+" : "",
			 alt ? 0 : b->c.x, alt ? b->pri_y : b->c.y,
			 !alt && b->c.wrapnext ? "+" : "");
		return why;
	}
	if (a->saved_pri.x != b->saved_pri.x || a->saved_pri.y != b->saved_pri.y ||
	    a->saved_pri.wrapnext != b->saved_pri.wrapnext || a->pri_saved != b->pri_saved) {
		snprintf(why, sizeof why, "the saved cursor: %d,%d%s and %d,%d%s", a->saved_pri.x,
			 a->saved_pri.y, a->saved_pri.wrapnext ? "+" : "", b->saved_pri.x,
			 b->saved_pri.y, b->saved_pri.wrapnext ? "+" : "");
		return why;
	}
	for (int r = 0; r < a->rows; r++) {
		const struct row *ra = a->pri[r], *rb = b->pri[r];
		if (ra->wrap != rb->wrap) {
			snprintf(why, sizeof why, "row %d: wrap %d and wrap %d", r, ra->wrap, rb->wrap);
			return why;
		}
		if ((w = same_cells(ra->c, rb->c, a->cols))) {
			snprintf(why, sizeof why, "row %d, %s", r, w);
			return why;
		}
		if (ra->prompt != rb->prompt) {
			snprintf(why, sizeof why, "row %d: the prompt's mark", r);
			return why;
		}
	}
	for (int64_t i = vt_abs_first(a); i < (int64_t)a->scrolled; i++) {
		int la, lb;
		const struct cell *ca = vt_abs_line(a, i, &la), *cb = vt_abs_line(b, i, &lb);
		long long r = (long long)(i - (int64_t)a->scrolled);
		if (!ca || !cb || la != lb || vt_abs_wraps(a, i) != vt_abs_wraps(b, i)) {
			snprintf(why, sizeof why, "history row %lld: %d cells wrap %d and %d cells wrap %d",
				 r, la, vt_abs_wraps(a, i), lb, vt_abs_wraps(b, i));
			return why;
		}
		if ((w = same_cells(ca, cb, la))) {
			snprintf(why, sizeof why, "history row %lld, %s", r, w);
			return why;
		}
	}
	return NULL;
}

static void fuzz_report(long seed, const char *what, const char *why)
{
	failures++;
	fprintf(stderr, "fuzz seed %ld: %s: %s\n", seed, what, why);
}

/* VT12, as in xterm 407 */
static void test_rep(void)
{
	static const struct { const char *in, *want; } cases[] = {
		{ "a\033[3b", "aaaa" }, { "a\033[b", "aa" }, { "a\033[0b", "aa" },
		{ "a\r\033[3b", "a" }, { "a\033[1m\033[3b", "a" }, { "a\033[C\033[3b", "a" },
		{ "a\0337\0338\033[3b", "a" }, { "a\033]0;t\007\033[3b", "a" },
		{ "ab\033[2D\033[3b", "ab" }, { "a\033[0m\033[3b", "a" },
		{ "a\033[4h\033[3b", "a" }, { "a\033[2b\033[2b", "aaa" },
		{ "a\033[?2b", "a" }, { "a\033[ b", "a" }, { "\033[3b", "" },
		{ "a\033(0\033[3b", "a" }, { "a\x18\033[3b", "a" },
		{ "a\033P1$r\033\\\033[3b", "a" }, { "a\033[1;2<3b\033[3b", "a" },
		{ "\xc3\xa9\033[2b", "\xc3\xa9\xc3\xa9\xc3\xa9" },
		/* A control within a sequence and a string that ESC cuts off end
		 * nothing. Only what ends in the ground state does. */
		{ "a\033[\r3b", "aaa" }, { "a\033\r[3b", "aaa" }, { "a\033[3\007b", "aaaa" },
		{ "a\033Px\033[3b", "aaaa" }, { "a\033]0;t\033[3b", "aaaa" },
		{ "a\033_x\033[3b", "aaaa" }, { "a\033Xx\033[3b", "aaaa" },
		/* These end it: a C1 control in UTF-8, a format character, and a
		 * sequence that a character beyond ASCII cuts off. A combining mark
		 * does not: the base is repeated. */
		{ "a\xc2\x85\033[3b", "a" }, { "a\xc2\x9c\033[3b", "a" },
		{ "a\xe2\x80\x8b\033[2b", "a" }, { "a\xe2\x80\x8d\033[2b", "a" },
		{ "a\033[\xc3\xa9\033[2b", "a" }, { "e\xcc\x81\033[2b", "\xc3\xa9" "ee" },
		/* Only the format characters that xterm counts as controls end it.
		 * Here is one from each range. Other characters without width are
		 * marks to xterm. */
		{ "a\xe2\x80\xaa\033[2b", "a" }, { "a\xe2\x81\xa0\033[2b", "a" },
		{ "a\xef\xbb\xbf\033[2b", "a" },
		{ "a\xe2\x80\x8f\033[2b", "a" }, { "a\xe2\x80\xae\033[2b", "a" }, /* the last ones */
		{ "a\xe2\x81\xaf\033[2b", "a" },
		{ "a\xd8\x9c\033[2b", "aaa" }, { "a\xe1\xa0\x8e\033[2b", "aaa" },
		{ "a\xf3\xa0\x80\x81\033[2b", "aaa" },
		/* A character that has no width for wcwidth() is printed once and
		 * not repeated. */
		{ "\xe2\x80\xa8\033[2bZ", "\xe2\x80\xa8Z" },
		/* DEL within a sequence is ignored, as in xterm. */
		{ "a\033\x7f[2b", "aaa" },
		/* wide, and at the edge */
		{ "\xe7\x95\x8c\033[2b", "\xe7\x95\x8c\xe7\x95\x8c\xe7\x95\x8c" },
		{ "\033[?7l\033[1;11Hab\033[5b", "          ab" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		struct vt *vt = mk(12, 3, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
	/* DEC graphics: the line is repeated, and not the q. */
	struct vt *vt = mk(12, 3, 0);
	w(vt, "\033(0q\033[3b");
	bool gfx = true;
	for (int x = 0; x < 4; x++)
		gfx &= vt->pri[0]->c[x].cp == 0x2500 && (vt->pri[0]->c[x].attr & ATTR_DECGFX);
	CHECK(gfx && vt->pri[0]->c[4].cp == ' ');
	vt_free(vt);
	/* Across the end of a row. */
	vt = mk(12, 3, 0);
	w(vt, "abcdefghijkl\033[2b");
	CHECK_STR(row(vt, 0), "abcdefghijkl");
	CHECK_STR(row(vt, 1), "ll");
	vt_free(vt);
	/* A resize between the character and REP changes nothing. */
	vt = mk(4, 2, 0);
	w(vt, "x");
	CHECK(vt_resize(vt, 6, 3));
	w(vt, "\033[2b");
	CHECK_STR(row(vt, 0), "xxx");
	vt_free(vt);
	/* The grid is too narrow for the character now, so it is not repeated
	 * (RESIZE.md W3). */
	vt = mk(2, 3, 0);
	w(vt, "\xe7\x95\x8c");
	CHECK(vt_resize(vt, 1, 3));
	w(vt, "\033[5b");
	CHECK(vt->c.y == 0 && vt->c.x == 0);
	w(vt, "\033[2;1Ha\xe7\x95\x8c\033[2b");
	CHECK_STR(row(vt, 1), "a");
	CHECK_STR(row(vt, 2), "");
	vt_free(vt);
	/* The last copy overwrites the left half of a wide character, and its right
	 * half goes too. */
	vt = mk(4, 1, 0);
	w(vt, "\033[1;3H\xe7\x95\x8c\033[Hx\033[2b");
	CHECK(vt->pri[0]->c[2].cp == 'x' && vt->pri[0]->c[3].cp == ' ' && !vt->pri[0]->c[3].attr);
	vt_free(vt);

	/* VT12. c and REP n leave the same screen as c written n + 1 times, in any
	 * state: insert mode, wide characters, no autowrap, DEC graphics, a region,
	 * origin mode, a pending wrap. The text already on the screen was written in
	 * such modes too. */
	static const char *chars[] = { "x", "\xe7\x95\x8c", "q", "\xc3\xa9", "\xf0\x9f\x98\x80" };
	static const int widths[] = { 1, 2, 1, 1, 2 };
	static const char *prep[] = {
		"", "\033[4h", "\033[?7l", "\033(0", "\033[4h\033(0", "\033[4h\033[?7l",
		"\033[2;3r", "\033[4h\033[2;4r", "\033[41m", "\033[4h\033[1;7;44m",
		"\033)0\016", "\033[?1049h\033[4h", "\033[2;3r\033[?6h", "\033[4h\033[1;2r",
	};
	long bad = 0, inserted = 0, cut = 0, pending = 0;
	fuzz_state = 0x2545f4914f6cdd1dULL; /* xorshift must not begin at 0 */
	for (int round = 0; round < 4000; round++) {
		int cols = 1 + (int)(fuzz_rand() % (round % 2 ? 40 : 6));
		int rows = 1 + (int)(fuzz_rand() % (round % 2 ? 6 : 3));
		struct vt *a = mk(cols, rows, 20), *b = mk(cols, rows, 20);
		char s[64];
		/* Fills the screen with text, wide characters, colors, moves, insert
		 * mode and autowrap. */
		for (int i = (int)(fuzz_rand() % (unsigned)(2 * cols * rows + 1)); i > 0; i--) {
			switch (fuzz_rand() % 10) {
			case 0:
				snprintf(s, sizeof s, "\033[%d;%dH", 1 + (int)(fuzz_rand() % (unsigned)rows),
					 1 + (int)(fuzz_rand() % (unsigned)cols));
				break;
			case 1: snprintf(s, sizeof s, "\033[%um", 40 + fuzz_rand() % 3); break;
			case 2: snprintf(s, sizeof s, "\033[4%c", fuzz_rand() % 2 ? 'h' : 'l'); break;
			case 3: snprintf(s, sizeof s, "\033[?7%c", fuzz_rand() % 2 ? 'h' : 'l'); break;
			case 4: case 5: snprintf(s, sizeof s, "\xe7\x95\x8c"); break;
			default: snprintf(s, sizeof s, "%c", 'a' + (int)(fuzz_rand() % 26)); break;
			}
			w(a, s), w(b, s);
		}
		w(a, "\033[0m\033[4l\033[?7h"), w(b, "\033[0m\033[4l\033[?7h");
		const char *p = prep[fuzz_rand() % (sizeof prep / sizeof prep[0])];
		w(a, p), w(b, p);
		snprintf(s, sizeof s, "\033[%d;%dH", 1 + (int)(fuzz_rand() % (unsigned)rows),
			 1 + (int)(fuzz_rand() % (unsigned)cols));
		w(a, s), w(b, s);
		if (fuzz_rand() % 4 == 0) { /* a pending wrap, also with autowrap off after it */
			snprintf(s, sizeof s, "\033[?7h\033[%dCZ\033[?7%c", cols, fuzz_rand() % 2 ? 'h' : 'l');
			w(a, s), w(b, s);
			pending += a->c.wrapnext;
		}
		int k = (int)(fuzz_rand() % (sizeof chars / sizeof chars[0]));
		const char *c = chars[k];
		w(a, c), w(b, c);
		int n = (int)(fuzz_rand() % (unsigned)(3 * cols * rows + 3));
		int limit = cols / widths[k] * (2 * rows + 1); /* REP cuts a count above this */
		memset(a->dirty, 0, (size_t)rows);
		memset(b->dirty, 0, (size_t)rows);
		snprintf(s, sizeof s, "\033[%db", n);
		w(a, s);
		for (int i = 0; i < (n < 1 ? 1 : n); i++)
			w(b, c);
		bool same = fuzz_cursor(&a->c, &b->c) && a->hist_count <= b->hist_count;
		/* W1. A count that is cut scrolls fewer rows, but the screen is the
		 * same. */
		for (int y = 0; y < rows; y++)
			same &= fuzz_cells(a->line[y]->c, b->line[y]->c, cols) &&
				a->line[y]->wrap == b->line[y]->wrap && a->dirty[y] >= b->dirty[y];
		if (n <= limit) { /* then the history is the same too */
			same &= a->hist_count == b->hist_count;
			for (int64_t i = vt_abs_first(a); same && i < vt_abs_first(a) + a->hist_count; i++) {
				int la, lb;
				const struct cell *ca = vt_abs_line(a, i, &la), *cb = vt_abs_line(b, i, &lb);
				same = ca && cb && la == lb && fuzz_cells(ca, cb, la) &&
				       vt_abs_wraps(a, i) == vt_abs_wraps(b, i);
			}
		}
		bad += !same;
		inserted += (a->mode & MODE_INSERT) && n > 1;
		cut += n > limit && cols >= widths[k];
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);
	/* the cases must come often enough */
	CHECK(inserted > 600 && cut > 600 && pending > 300);
}

/* DECSCUSR and DECSTR, as in xterm 407 */
static void test_xterm_resets(void)
{
	struct vt *vt = mk(10, 4, 0);
	/* 7 and up keep the style */
	w(vt, "\033[3 q\033[7 q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	w(vt, "\033[99 q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	w(vt, "\033[6 q");
	CHECK(vt->cursor_style == CURSOR_BAR);
	/* DECSTR resets it, and the cursor's row is drawn anew. */
	memset(vt->dirty, 0, 4);
	w(vt, "\033[!p");
	CHECK(vt->cursor_style == CURSOR_BLOCK && vt->dirty[vt->c.y]);
	vt_free(vt);

	/* DECSTR keeps a pending wrap, and resets only the saved cursor of this
	 * screen. */
	vt = mk(10, 4, 0);
	w(vt, "\033[1;10HZ\033[!pY");
	CHECK(vt->pri[0]->c[9].cp == 'Z' && vt->pri[1]->c[0].cp == 'Y');
	w(vt, "\033[2;5H\0337\033[?1049h\033[!p\033[?1049l\033[4;1H\0338X");
	CHECK(vt->c.y == 1 && vt->c.x == 5 && vt->pri[1]->c[4].cp == 'X');
	vt_free(vt);
	/* The saved cursor is then at home without a pending wrap, even if the
	 * cursor has one (RESIZE.md 2.9). xterm keeps it there. */
	vt = mk(10, 4, 0);
	w(vt, "\033[1;10HZ\033[!p\0338Y");
	CHECK(vt->pri[0]->c[0].cp == 'Y' && vt->pri[1]->c[0].cp == ' ' && !vt->pri[0]->wrap);
	CHECK(!vt->saved_alt.wrapnext);
	w(vt, "\033[?1049h\033[1;10HZ\033[!p");
	CHECK(vt->c.wrapnext && !vt->saved_alt.wrapnext && vt->saved_alt.x == 0);
	vt_free(vt);
}

/* For a long run: VT_FUZZ_SEEDS=100000 ./test_vt */
static void test_fuzz(void)
{
	const char *env = getenv("VT_FUZZ_SEEDS");
	long seeds = env ? atol(env) : 300;
	static char buf[4000];
	for (long seed = 1; seed <= seeds; seed++) {
		fuzz_state = (unsigned long long)seed * 0x9E3779B97F4A7C15ULL + 1;
		for (int i = 0; i < 5; i++)
			fuzz_rand();
		int cols = 1 + fuzz_rand() % 40, rows = 1 + fuzz_rand() % 12;
		size_t n = fuzz_gen(buf, sizeof buf);
		checks++;
		int before = failures;

		/* CHECK7. The same bytes in one piece and in small ones. */
		static struct fuzz_said sw, ss;
		sw = (struct fuzz_said){ .replies = 0xcbf29ce484222325ull };
		ss = sw;
		struct vt_callbacks cbw = { .write = fuzz_write, .title = fuzz_title, .ud = &sw };
		struct vt_callbacks cbs = { .write = fuzz_write, .title = fuzz_title, .ud = &ss };
		struct vt *whole = vt_new(cols, rows, 50, &cbw), *split = vt_new(cols, rows, 50, &cbs);
		vt_write(whole, buf, n);
		for (size_t i = 0; i < n;) {
			size_t k = 1 + fuzz_rand() % 7;
			k = k > n - i ? n - i : k;
			vt_write(split, buf + i, k);
			i += k;
		}
		if (!fuzz_same(whole, split, &sw, &ss))
			fuzz_report(seed, "chunks", "the result depends on how the input is cut");
		vt_free(whole);
		vt_free(split);

		/* The bytes in pieces, with what a window does in between. */
		static struct fuzz_said sv;
		struct vt_callbacks cbv = { .write = fuzz_write, .title = fuzz_title, .ud = &sv };
		struct vt *vt = vt_new(cols, rows, 50, &cbv);
		for (size_t i = 0; i < n && failures == before;) {
			size_t k = 1 + fuzz_rand() % 600;
			k = k > n - i ? n - i : k;
			vt_write(vt, buf + i, k);
			i += k;
			const char *why = fuzz_broken(vt);
			if (why) {
				fuzz_report(seed, "after output", why);
				break;
			}
			vt_resize(vt, 1 + fuzz_rand() % 60, 1 + fuzz_rand() % 16);
			why = fuzz_broken(vt);
			if (why) {
				fuzz_report(seed, "after a resize", why);
				break;
			}
			vt_scroll_view(vt, (int)(fuzz_rand() % 100) - 50);
			for (int r = 0; r < vt->rows; r++) {
				int len;
				vt_view_line(vt, r, &len);
			}
			if (fuzz_rand() % 8 == 0)
				vt_reset(vt);
		}
		vt_free(vt);
	}
}

/* Text beyond ASCII is written in runs if vt_write() has all of it (put_utf8()), and
 * through put() if it comes byte by byte. Both must end the same. The fragments make
 * runs that meet the end of the row, a pending wrap or insert mode, cut wide
 * characters, and mix with characters without width, broken UTF-8, C1 controls and
 * REP. */
static void test_utf8_runs(void)
{
	static const char *const frags[] = {
		"\xe6\xbc\xa2", "\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97", "\xf0\x9f\x99\x82", "\xc3\xa4",
		"\xc3\xb6\xc3\xbc\xc3\x9f", "\xe2\x82\xac", "\xcc\x81", "\xe2\x80\x8d", "\xc2\xa0",
		"\xc2\x85", "\xc2\x9b", "\xc2\x9f", "\xc0\x80", "\xe0\x80\xaf", "\xe0\x82\xa0",
		"\xe0\x9f\xbf", "\xf0\x8f\xbf\xbf", "\xed\xa0\x80",
		"\xf4\x90\x80\x80", "\xf5\x80", "\xe6\xbc", "\xe6\x41", "\xff", "\x80",
		"\033[4h", "\033[4l", "\033[?7l", "\033[?7h", "\033[3b", "\r", "\n", "\b", "\033[2;3r",
		"\033[H", "\033[3G", "\033[@", "\033[P", "\033[K", "\033(0", "\033(B", "\033[?1049h",
		"\033[?1049l", "\033[44m", "\033[0m", "ab",
	};
	static char buf[3000];
	long cut = 0;
	for (long seed = 1; seed <= 600; seed++) {
		fuzz_state = (unsigned long long)seed * 0x9E3779B97F4A7C15ULL + 7;
		int cols = 1 + fuzz_rand() % 30, rows = 1 + fuzz_rand() % 6;
		size_t n = 0;
		while (n + 64 < sizeof buf) {
			const char *f = fuzz_rand() % 4 ? frags[fuzz_rand() % (sizeof frags / sizeof *frags)]
							: fuzz_frags[fuzz_rand() % (sizeof fuzz_frags / sizeof *fuzz_frags)];
			memcpy(buf + n, f, strlen(f));
			n += strlen(f);
		}
		static struct fuzz_said sw, sb;
		sw = (struct fuzz_said){ .replies = 0xcbf29ce484222325ull };
		sb = sw;
		struct vt_callbacks cbw = { .write = fuzz_write, .title = fuzz_title, .ud = &sw };
		struct vt_callbacks cbb = { .write = fuzz_write, .title = fuzz_title, .ud = &sb };
		struct vt *whole = vt_new(cols, rows, 50, &cbw), *bytes = vt_new(cols, rows, 50, &cbb);
		vt_write(whole, buf, n);
		for (size_t i = 0; i < n; i++)
			vt_write(bytes, buf + i, 1);
		checks++;
		if (!fuzz_same(whole, bytes, &sw, &sb))
			fuzz_report(seed, "utf-8 runs", "a run ends otherwise than its characters one by one");
		cut += whole->c.wrapnext;
		vt_free(whole);
		vt_free(bytes);
	}
	CHECK(cut > 20); /* runs that ended at the end of the row */

	/* A run stops at the end of the row, and its characters take one cell or
	 * two. */
	struct vt *vt = mk(5, 2, 0);
	w(vt, "\xe6\xbc\xa2\xc3\xa4\xe5\xad\x97\xe6\xbc\xa2");
	CHECK_STR(row(vt, 0), "\xe6\xbc\xa2\xc3\xa4\xe5\xad\x97");
	CHECK_STR(row(vt, 1), "\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 5 && vt->c.x == 2 && vt->c.y == 1);
	CHECK((vt->pri[0]->c[0].attr & ATTR_WIDE) && (vt->pri[0]->c[1].attr & ATTR_WDUMMY));
	CHECK(vt->pri[0]->c[2].attr & ATTR_TEXT);
	/* A run marks its row. */
	memset(vt->dirty, 0, 2);
	w(vt, "\r\xc3\xb6\xc3\xb6");
	CHECK(!vt->dirty[0] && vt->dirty[1]);
	vt_free(vt);
}

/* Returns what the display shows in row r, padded with default blanks. */
static void shown_row(const struct vt *vt, int r, struct cell *out)
{
	int len;
	const struct cell *l = vt_view_line(vt, r, &len);
	for (int x = 0; x < vt->cols; x++)
		out[x] = l && x < len ? l[x] : (struct cell){ ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };
}

/* VT44. A frame as draw.c draws it: moves the block that moved up within the
 * picture, draws the marked rows, and takes the marks. */
static void shift_frame(struct vt *vt, struct cell *pic)
{
	int c = vt->cols;
	struct vt_shift s = vt_shift(vt);
	if (s.n)
		memmove(pic + (size_t)s.top * c, pic + (size_t)(s.top + s.n) * c,
			(size_t)(s.bot - s.top + 1 - s.n) * c * sizeof *pic);
	vt_shift_taken(vt);
	for (int r = 0; r < vt->rows; r++)
		if (vt_marked(vt, r)) {
			shown_row(vt, r, pic + (size_t)r * c);
			vt_drawn(vt, r);
		}
}

/* VT33. Draws only as the marks say, after any output, view and resize. The picture
 * must be the screen. */
static void test_shift(void)
{
	struct vt *vt = mk(10, 4, 10);
	w(vt, "a\r\nb\r\nc\r\nd");
	memset(vt->dirty, 0, 4);
	vt->shift_n = 0;
	w(vt, "\033[2;1Hx\033[4;1H\r\ne");
	CHECK(vt->shift_n == 1 && vt->shift_top == 0 && vt->shift_bot == 3);
	CHECK(vt->dirty[0] && !vt->dirty[1] && !vt->dirty[2] && vt->dirty[3]); /* x went up */
	w(vt, "\r\nf");
	CHECK(vt->shift_n == 2 && vt->dirty[2] && vt->dirty[3] && !vt->dirty[1]);
	/* As many rows as the region has: nothing moves. */
	w(vt, "\r\n\r\n");
	CHECK(vt->shift_n == 0 && vt->dirty[0] && vt->dirty[1] && vt->dirty[2] && vt->dirty[3]);
	/* Another region: the first one is drawn anew, and the second one moves. */
	memset(vt->dirty, 0, 4);
	w(vt, "\r\n\033[2;3r\033[3;1H\r\n");
	CHECK(vt->shift_n == 1 && vt->shift_top == 1 && vt->shift_bot == 2);
	CHECK(vt->dirty[0] && vt->dirty[3]);
	/* The view is scrolled back, so nothing moves. The rows of the history stay
	 * where they are, and those of the screen below are drawn anew. */
	w(vt, "\033[r");
	vt_mark_all(vt);
	CHECK(vt->shift_n == 0);
	vt_scroll_view(vt, 1);
	memset(vt->dirty, 0, 4);
	w(vt, "\033[4;1H\r\n");
	CHECK(vt->shift_n == 0 && !vt->dirty[0] && vt->dirty[3]);
	vt_free(vt);
	/* Rows also move as a block if none go into the history: without a history,
	 * on the alternate screen, and with DL below the first row. */
	vt = mk(10, 4, 0);
	w(vt, "a\r\nb\r\nc\r\nd");
	vt_mark_all(vt);
	w(vt, "\r\n");
	CHECK(vt->shift_n == 1 && vt->scrolled == 0);
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[?1049ha\r\nb\r\nc\r\nd\r\n");
	CHECK(vt->shift_n == 1);
	w(vt, "\033[?1049l\033[4;1H\r\n\r\n");
	CHECK(vt->shift_n == 2 && vt->scrolled == 2);
	w(vt, "\033[2;1H\033[M");
	CHECK(vt->shift_n == 1 && vt->shift_top == 1);
	vt_free(vt);

	static const char *const frags[] = {
		"\n", "\r\n", "line\r\n", "\xe6\xbc\xa2\r\n", "\033[2;4r", "\033[3;8r", "\033[r", "\033M",
		"\033[S", "\033[3S", "\033[T", "\033[L", "\033[M", "\033D", "\033E", "\033[?1049h",
		"\033[?1049l", "\033[3J", "\033[2J", "\033[44m\n", "\033[0m", "\033[99B", "\033[H",
	};
	long shifted = 0, viewed = 0;
	for (long seed = 1; seed <= 400; seed++) {
		fuzz_state = (unsigned long long)seed * 0x9E3779B97F4A7C15ULL + 3;
		vt = mk(1 + (int)(fuzz_rand() % 30), 1 + (int)(fuzz_rand() % 8), 20);
		struct cell *pic = malloc((size_t)vt->rows * vt->cols * sizeof *pic);
		for (int r = 0; r < vt->rows; r++)
			shown_row(vt, r, pic + (size_t)r * vt->cols);
		memset(vt->dirty, 0, (size_t)vt->rows);
		for (int step = 0; step < 300; step++) {
			unsigned k = fuzz_rand() % 40;
			if (k == 0) {
				vt_scroll_view(vt, (int)(fuzz_rand() % 7) - 3);
				viewed += vt->view > 0;
			} else if (k == 1) {
				int oc = vt->cols, orows = vt->rows;
				vt_resize(vt, 1 + (int)(fuzz_rand() % 30), 1 + (int)(fuzz_rand() % 8));
				if (vt->cols != oc || vt->rows != orows) { /* A4 */
					free(pic);
					pic = calloc((size_t)vt->rows * vt->cols, sizeof *pic);
				}
			} else if (k < 6) {
				shifted += vt->shift_n > 0;
				shift_frame(vt, pic);
				struct cell want[30];
				for (int r = 0; r < vt->rows; r++) {
					shown_row(vt, r, want);
					checks++;
					if (!fuzz_cells(want, pic + (size_t)r * vt->cols, vt->cols)) {
						fuzz_report(seed, "shift", "the picture is not the screen");
						r = vt->rows, step = 300;
					}
				}
			} else {
				const char *f = k % 3 ? frags[fuzz_rand() % (sizeof frags / sizeof *frags)]
						      : fuzz_frags[fuzz_rand() % (sizeof fuzz_frags / sizeof *fuzz_frags)];
				vt_write(vt, f, strlen(f));
			}
		}
		free(pic);
		vt_free(vt);
	}
	CHECK(shifted > 2000 && viewed > 200);
}

/* ---- what RESIZE.md says outright, so that the text and the code stay one ---- */
/* W1. After a REP that was cut short, the screen is as with every copy: cells, joins
 * and cursor, from any place, in a region, in colors, with wide characters and
 * insert mode. Only the history has fewer rows. The cut once stopped at one
 * screenful, and the first row stayed as it was: 2x4, yy CR LF, red, a and REP 15. */
static void test_rep_cut(void)
{
	static const char *const chars[] = { "a", "\xe6\xbc\xa2", "q" };
	unsigned seed = 7;
	int bad = 0;
	for (int round = 0; round < 4000; round++) {
		seed = seed * 1103515245u + 12345u;
		int cols = 1 + (int)(seed >> 8) % 7, rows = 1 + (int)(seed >> 12) % 5;
		int y0 = (int)(seed >> 16) % rows, x0 = (int)(seed >> 19) % cols;
		int ch = (int)(seed >> 22) % 3, n = 1 + (int)(seed >> 24) % 120;
		bool region = (seed >> 30) & 1, irm = (seed >> 31) & 1;
		char pre[256];
		int top = region && rows > 2 ? 2 : 1, bot = region && rows > 2 ? rows - 1 : rows;
		snprintf(pre, sizeof pre, "x\033[41m\033[K\r\nyy\033[44m\033[%d;%dr\033[%d;%dH%s\033[4%dm%s",
			 top, bot, y0 + 1, x0 + 1, irm ? "\033[4h" : "", 1 + round % 6,
			 ch == 2 ? "\033(0" : "");
		struct vt *a = mk(cols, rows, 0), *b = mk(cols, rows, 0);
		w(a, pre);
		w(b, pre);
		char rep[32];
		snprintf(rep, sizeof rep, "%s\033[%db", chars[ch], n);
		w(a, rep);
		for (int i = 0; i <= n; i++)
			w(b, chars[ch]);
		bool same = a->c.x == b->c.x && a->c.y == b->c.y && a->c.wrapnext == b->c.wrapnext;
		for (int r = 0; r < rows; r++) {
			const struct row *ra = a->pri[r], *rb = b->pri[r];
			same = same && ra->wrap == rb->wrap;
			for (int x = 0; x < cols; x++)
				same = same && ra->c[x].cp == rb->c[x].cp && ra->c[x].fg == rb->c[x].fg &&
				       ra->c[x].bg == rb->c[x].bg && ra->c[x].attr == rb->c[x].attr &&
				       ra->c[x].ul == rb->c[x].ul;
		}
		if (!same && bad++ < 5)
			printf("rep cut: %dx%d at %d,%d, %s REP %d%s%s\n", cols, rows, y0, x0,
			       ch == 1 ? "wide" : ch ? "gfx" : "a", n, region ? ", region" : "",
			       irm ? ", insert" : "");
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);
	/* that case */
	struct vt *a = mk(2, 4, 0);
	w(a, "yy\r\n\033[41ma\033[15b");
	CHECK(a->pri[0]->c[0].cp == 'a' && a->pri[0]->c[1].bg == 1);
	vt_free(a);
}

static void test_rules_text(void)
{
	/* A4 */
	struct vt *vt = mk(10, 4, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[2;3r\033[1;4H\033H");
	vt_scroll_view(vt, 2);
	CHECK(vt_resize(vt, 10, 4));
	CHECK(vt->top == 1 && vt->bot == 2 && vt->tabs[3] && vt->view == 2);
	vt_free(vt);

	/* W2 */
	vt = mk(5, 2, 0);
	w(vt, "\033[?7labcd\xe4\xbd\xa0");
	CHECK(vt->pri[0]->c[2].cp == 'c' && vt->pri[0]->c[3].cp == 0x4f60 &&
	      (vt->pri[0]->c[4].attr & ATTR_WDUMMY));
	CHECK(vt->c.x == 4 && vt->c.y == 0 && !vt->c.wrapnext && !vt->pri[0]->wrap);
	vt_free(vt);

	/* 2.9 */
	vt = mk(10, 4, 10);
	w(vt, "\033[2;3r\033[?6h");
	CHECK(vt_resize(vt, 8, 4));
	CHECK(vt->c.origin && vt->top == 0 && vt->bot == 3);
	vt_free(vt);

	/* RIS leaves the alternate screen without DECRC. */
	vt = mk(10, 4, 10);
	w(vt, "ab\033[1;8H\033[?1049hx");
	CHECK(vt_resize(vt, 6, 4));
	w(vt, "\033c");
	CHECK(!(vt->mode & MODE_ALTSCREEN) && vt->c.x == 0 && vt->c.y == 0 && !vt->pri_saved);
	CHECK_STR(row(vt, 0), "");
	CHECK(used_ok(vt));
	vt_free(vt);

	/* 2.9. A resize leaves the tab stops alone, as in xterm. Narrower and back,
	 * none is lost. A wider window gets no new ones. TBC 3 also clears those
	 * beyond the screen. */
	vt = mk(20, 2, 0);
	w(vt, "\033[3g\033[1;4H\033H\033[1;16H\033H");
	CHECK(vt_resize(vt, 10, 2));
	w(vt, "\r\t");
	CHECK(vt->c.x == 3);
	w(vt, "\t");
	CHECK(vt->c.x == 9);
	CHECK(vt_resize(vt, 30, 2));
	w(vt, "\r\t\t");
	CHECK(vt->c.x == 15);
	w(vt, "\t");
	CHECK(vt->c.x == 29);
	CHECK(vt_resize(vt, 10, 2));
	w(vt, "\033[3g");
	CHECK(vt_resize(vt, 20, 2));
	w(vt, "\r\t");
	CHECK(vt->c.x == 19);
	w(vt, "\033c");
	CHECK(vt_resize(vt, 30, 2));
	w(vt, "\r\t\t\t");
	CHECK(vt->c.x == 24);
	vt_free(vt);

	/* H5. The callback gets the old number of the first row below the region. */
	vt = mk(10, 5, 10);
	w(vt, "\033[5;1HZ\033[1;3r\033[3;1Ha");
	uint64_t s0 = vt->scrolled;
	CHECK(vt->pri[4]->c[0].cp == 'Z');
	w(vt, "\n");
	CHECK(vt->pri[4]->c[0].cp == 'Z' && vt->hist_count == 1 && vt->scrolled == s0 + 1);
	CHECK(renum_calls == 1 && renum_rows == 1 && renum_from == (int64_t)s0 + 3);
	vt_free(vt);

	/* E2. On the right half of a wide character, ICH and insert mode first erase
	 * both halves in the cursor's background. On the left half, they move it. */
	for (int irm = 0; irm < 2; irm++) {
		vt = mk(8, 1, 0);
		w(vt, "a\xe6\xbc\xa2" "b\033[41m\033[3G");
		w(vt, irm ? "\033[4hx" : "\033[@");
		const struct cell *r = vt->pri[0]->c;
		CHECK(r[0].cp == 'a' && r[1].cp == ' ' && r[1].bg == 1 && !(r[1].attr & ATTR_WIDE));
		CHECK(r[2].cp == (irm ? 'x' : ' ') && r[2].bg == 1);
		CHECK(r[3].cp == ' ' && r[3].bg == 1 && !(r[3].attr & ATTR_WDUMMY) && r[4].cp == 'b');
		vt_free(vt);
	}
	vt = mk(8, 1, 0);
	w(vt, "a\xe6\xbc\xa2" "b\033[2G\033[@");
	CHECK(vt->pri[0]->c[2].cp == 0x6f22 && (vt->pri[0]->c[3].attr & ATTR_WDUMMY) &&
	      vt->pri[0]->c[4].cp == 'b');
	vt_free(vt);

	/* E3 */
	vt = mk(6, 1, 0);
	w(vt, "abcdef\033[41m\033[1;2H\033[2P");
	CHECK(vt->pri[0]->c[1].cp == 'd' && vt->pri[0]->c[3].cp == 'f');
	CHECK(vt->pri[0]->c[4].bg == 1 && vt->pri[0]->c[5].bg == 1 && vt->pri[0]->c[5].cp == ' ' &&
	      !(vt->pri[0]->c[5].attr & ATTR_TEXT));
	vt_free(vt);

	/* E4 */
	for (int half = 0; half < 2; half++) {
		vt = mk(6, 1, 0);
		w(vt, "a\xe6\xbc\xa2" "b\033[44m");
		w(vt, half ? "\033[1;2Hx" : "\033[1;3Hx");
		const struct cell *r = vt->pri[0]->c;
		CHECK(r[half ? 1 : 2].cp == 'x');
		CHECK(r[half ? 2 : 1].cp == ' ' && r[half ? 2 : 1].bg == 4 &&
		      !(r[half ? 2 : 1].attr & (ATTR_WIDE | ATTR_WDUMMY | ATTR_TEXT)));
		CHECK(r[3].cp == 'b');
		vt_free(vt);
	}

	/* E1 */
	vt = mk(6, 2, 0);
	w(vt, "\033[41m\033[?1049h");
	CHECK(vt->alt[0]->c[0].bg == 1 && vt->alt[1]->c[5].bg == 1);
	vt_free(vt);
	vt = mk(6, 2, 0);
	w(vt, "\033[41m\033[?47h");
	CHECK(vt->alt[0]->c[0].bg == COL_DEFAULT_BG && vt->alt[1]->c[5].bg == COL_DEFAULT_BG);
	vt_free(vt);
	vt = mk(6, 2, 0);
	w(vt, "\033[?1047habc\033[44m\033[?1047l");
	CHECK(vt->alt[0]->c[0].cp == ' ' && vt->alt[0]->c[0].bg == 4 && vt->alt[1]->c[5].bg == 4);
	vt_free(vt);

	/* X1. Behind the main screen, the saved cursor of the alternate screen
	 * decides which rows stay, or the first row if there is none. While it is
	 * shown, its cursor does. */
	static const struct { const char *in; bool shown; char first; } x1[] = {
		{ "\033[1;1H\033[?47l", false, '1' },
		{ "\033[6;1H\033[?47l", false, '1' },
		{ "\033[5;1H\0337\033[1;1H\033[?47l", false, '3' },
		{ "\033[1;1H\0337\033[6;1H", true, '4' },
		{ "\033[1;1H\0337\033[6;1H\033[?47l", false, '1' },
	};
	for (size_t i = 0; i < sizeof x1 / sizeof *x1; i++) {
		vt = mk(10, 6, 10);
		w(vt, "\033[?47hA1\r\nA2\r\nA3\r\nA4\r\nA5\r\nA6");
		w(vt, x1[i].in);
		CHECK(vt_resize(vt, 10, 3));
		CHECK(!!(vt->mode & MODE_ALTSCREEN) == x1[i].shown);
		for (int r = 0; r < 3; r++)
			CHECK(vt->alt[r]->c[0].cp == 'A' && vt->alt[r]->c[1].cp == (uint32_t)(x1[i].first + r));
		vt_free(vt);
	}

	/* W1 */
	vt = mk(4, 2, 5000);
	w(vt, "a\033[12b");
	CHECK(vt->hist_count == 2);
	vt_free(vt);
	vt = mk(4, 2, 5000);
	w(vt, "a\033[1000b");
	/* Written out, 1001 characters would leave a full row, and one in the last
	 * row. REP writes only 21, in 6 rows, and the screen is the same. */
	CHECK(vt->hist_count == 4 && vt->c.x == 1 && vt->c.y == 1 && !vt->c.wrapnext);
	CHECK(vt->pri[0]->c[3].cp == 'a' && vt->pri[1]->c[0].cp == 'a' && vt->pri[1]->c[1].cp == ' ');
	vt_free(vt);

	/* A4 */
	vt = mk(10, 4, 0);
	CHECK(vt_resize(vt, 100000, 3) && vt->cols == VT_MAX_COLS && vt->rows == 3);
	w(vt, "\033[2;3r");
	CHECK(vt_resize(vt, 5000, 3) && vt->top == 1 && vt->bot == 2);
	CHECK(vt_resize(vt, 0, 0) && vt->cols == 1 && vt->rows == 1);
	CHECK(vt_resize(vt, 10, 100000) && vt->rows == VT_MAX_ROWS);
	vt_free(vt);

	/* J3a */
	for (int k = 0; k < 3; k++) {
		vt = mk(4, 3, 0);
		w(vt, "abcde");
		CHECK(vt->pri[0]->wrap == 4);
		w(vt, k == 0 ? "\033[1;4Hx" : k == 1 ? "\033[1;4H\033[X" : "\033[1;3Hx");
		CHECK(vt->pri[0]->wrap == (k == 2 ? 4 : 0));
		vt_free(vt);
	}

	/* J7 */
	static const struct { const char *in; int wraps; } j7[] = {
		{ "abcde\n\033[1J", 0 },
		{ "abcde\n\033[H\033[J", 0 },
		{ "abcde\n\033c", 0 },
		{ "abcde\n\033[1;2H\033[J", 4 },
	};
	for (size_t i = 0; i < sizeof j7 / sizeof *j7; i++) {
		vt = mk(4, 2, 10);
		w(vt, j7[i].in);
		CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == j7[i].wraps);
		vt_free(vt);
	}

	/* 2.9 */
	for (int dl = 0; dl < 2; dl++) {
		vt = mk(4, 3, 10);
		w(vt, dl ? "ab\033[M" : "ab\033[L");
		CHECK(vt->c.x == 0);
		vt_free(vt);
	}

	/* V2. Ctrl+L cleared the screen, and then the window grows. As many rows
	 * come back from the history as it grew by, or all that there are. At the
	 * old height again they stay on the screen, as it was not full (V1). */
	vt = mk(20, 6, 100);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n8\r\n9\r\n10\033[H\033[2J$ ");
	CHECK(vt->hist_count == 4 && vt->pri[0]->c[0].cp == '$');
	CHECK(vt_resize(vt, 20, 9) && vt->hist_count == 1 && vt->pri[3]->c[0].cp == '$');
	CHECK(vt->pri[0]->c[0].cp == '2' && vt->pri[2]->c[0].cp == '4');
	CHECK(vt_resize(vt, 20, 6) && vt->hist_count == 1 && vt->pri[3]->c[0].cp == '$');
	CHECK(vt_resize(vt, 20, 12) && vt->hist_count == 0 && vt->pri[4]->c[0].cp == '$');
	CHECK(vt->pri[0]->c[0].cp == '1');
	vt_free(vt);

	/* J6, R4 */
	for (int mid = 0; mid < 2; mid++) {
		vt = mk(80, 4, 10);
		char row[81];
		memset(row, '0', 80);
		row[80] = 0;
		w(vt, row);
		w(vt, "x\r\033[2K");
		CHECK(vt->pri[0]->wrap == 80);
		if (mid)
			CHECK(vt_resize(vt, 100, 4) && vt->pri[0]->wrap == 80);
		w(vt, "y");
		CHECK(vt->pri[0]->wrap == 80);
		if (mid)
			CHECK(vt_resize(vt, 80, 4) && vt->pri[0]->wrap == 80);
		vt_free(vt);
	}
}

/* H1. If a row of the history loses its join, it is stored as push_hist() stores a
 * row that ends its line: without the cells at the end that are no content. */
static void test_hist_unjoined(void)
{
	/* J7 */
	struct vt *vt = mk(6, 2, 10), *b = mk(6, 2, 10);
	w(vt, "\033[6G\xe6\xbc\xa2\r\n");
	int len;
	vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(vt->hist_count == 1 && len == 5 && vt_abs_wraps(vt, vt_abs_first(vt)) == 5);
	w(vt, "\033[2J");
	vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(len == 0 && vt_abs_wraps(vt, vt_abs_first(vt)) == 0);
	w(b, "\033[6G\xe6\xbc\xa2\r\n\033[2J");
	CHECK(vt_resize(b, 7, 2) && vt_resize(b, 6, 2));
	CHECK(!same_state(vt, b));
	vt_free(vt);
	vt_free(b);
	/* A row that was erased in a color keeps its cells up to the last column. */
	vt = mk(6, 2, 10);
	w(vt, "\033[41m\033[2K\033[m\033[6G\xe6\xbc\xa2\r\n\033[2J");
	vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(len == 6 && vt_abs_line(vt, vt_abs_first(vt), &len)[5].bg == 1);
	vt_free(vt);
}

static void test_altscreen(void)
{
	struct vt *vt = mk(10, 3, 10);
	w(vt, "main\033[2;3H");
	w(vt, "\033[?1049h");
	CHECK(vt->mode & MODE_ALTSCREEN);
	CHECK_STR(row(vt, 0), "");
	w(vt, "\033[Halt\r\n\n\n\n\n");
	CHECK(vt->hist_count == 0);
	w(vt, "\033[?1049l");
	CHECK_STR(row(vt, 0), "main");
	CHECK(vt->c.x == 2 && vt->c.y == 1);
	vt_free(vt);
}

static void test_replies(void)
{
	struct vt *vt = mk(10, 5, 0);
	w(vt, "\033[3;4H\033[6n");
	CHECK_STR(replybuf, "\033[3;4R");
	replybuf[0] = 0;
	w(vt, "\033[c");
	CHECK_STR(replybuf, "\033[?62;22c");
	replybuf[0] = 0;
	w(vt, "\033[>q");
	CHECK_STR(replybuf, "\033P>|mwt(" MWT_VERSION ")\033\\");
	replybuf[0] = 0;
	w(vt, "\033[>0q");
	CHECK_STR(replybuf, "\033P>|mwt(" MWT_VERSION ")\033\\");
	replybuf[0] = 0;
	w(vt, "\033[>c");
	CHECK_STR(replybuf, "\033[>1;10;0c");
	replybuf[0] = 0;
	w(vt, "\033[>0c");
	CHECK_STR(replybuf, "\033[>1;10;0c");
	replybuf[0] = 0;
	/* as in xterm */
	w(vt, "\033[>1c\033[>1q");
	CHECK_STR(replybuf, "");
	w(vt, "\033[18t");
	CHECK_STR(replybuf, "\033[8;5;10t");
	w(vt, "\033]0;hello\a");
	CHECK_STR(titlebuf, "hello");
	w(vt, "\033]2;w\xc3\xa4rld\033\\");
	CHECK_STR(titlebuf, "w\xc3\xa4rld");
	/* VT23. 2027 is unknown until mwt has it. */
	replybuf[0] = 0;
	w(vt, "\033[?2004h\033[?2004$p\033[?1049$p\033[?2027$p\033[?25$p");
	CHECK_STR(replybuf, "\033[?2004;1$y\033[?1049;2$y\033[?2027;0$y\033[?25;1$y");
	replybuf[0] = 0;
	w(vt, "\033[4h\033[4$p\033[20$p\033[99$p\033[4l"); /* LNM (20) is never set */
	CHECK_STR(replybuf, "\033[4;1$y\033[20;4$y\033[99;0$y");
	/* 4 is for modes that mwt knows but does not have: setting them does
	 * nothing. */
	replybuf[0] = 0;
	w(vt, "\033[?3h\033[?3$p\033[?5$p\033[?12$p\033[?45$p\033[?69$p\033[?1005$p");
	CHECK_STR(replybuf, "\033[?3;4$y\033[?5;4$y\033[?12;4$y\033[?45;4$y"
			    "\033[?69;4$y\033[?1005;4$y");
	/* the printer modes of the VT102, DECPFF and DECPEX (COMPAT.md) */
	replybuf[0] = 0;
	w(vt, "\033[?18h\033[?19h\033[?18$p\033[?19$p");
	CHECK_STR(replybuf, "\033[?18;4$y\033[?19;4$y");
	replybuf[0] = 0;
	w(vt, "\033[2$p\033[19$p\033[12l\033[12$p\033[21$p"); /* no local echo */
	CHECK_STR(replybuf, "\033[2;4$y\033[19;4$y\033[12;3$y\033[21;0$y");
	/* 3 is for modes that are always on. 1035 is one, as the keypad sends the
	 * same in any mode. */
	replybuf[0] = 0;
	w(vt, "\033[?1035$p\033[?1035l\033[?1035$p\033=\033[?1035$p\033>");
	CHECK_STR(replybuf, "\033[?1035;3$y\033[?1035;3$y\033[?1035;3$y");
	/* 1007 is another: the wheel always scrolls the alternate screen. */
	replybuf[0] = 0;
	w(vt, "\033[?1007$p\033[?1007l\033[?1007$p");
	CHECK_STR(replybuf, "\033[?1007;3$y\033[?1007;3$y");
	/* DECNKM is the keypad mode of ESC = and ESC >. */
	replybuf[0] = 0;
	w(vt, "\033[?66$p\033=\033[?66$p\033>\033[?66h");
	CHECK(vt->mode & MODE_APPKEYPAD);
	w(vt, "\033[?66l");
	CHECK(!(vt->mode & MODE_APPKEYPAD));
	CHECK_STR(replybuf, "\033[?66;2$y\033[?66;1$y");
	/* With an intermediate, this is no set or reset. */
	w(vt, "\033[?2004$h\033[?2004$l");
	CHECK(vt->mode & MODE_BRACKETED);
	w(vt, "\033[?2004l");
	/* DCS writes nothing. */
	w(vt, "\033P+q544e\033\\ok");
	CHECK_STR(row(vt, 2), "   ok");
	vt_free(vt);
}

/* VT35 to VT37. The same keys as in tests/keys.py, here without sway, and also
 * DECCKM, all F keys and the edge cases. */
static const char *key(struct vt *vt, enum vt_key k, unsigned mods)
{
	static char buf[17];
	size_t n = vt_key(vt, k, mods, buf, 16);
	buf[n] = 0;
	return buf;
}

static void test_keys(void)
{
	struct vt *vt = mk(10, 3, 0);
	enum { S = VT_MOD_SHIFT, A = VT_MOD_ALT, C = VT_MOD_CTRL };
	static const struct { enum vt_key k; unsigned mods; const char *want; } cases[] = {
		{ VT_KEY_UP, 0, "\033[A" }, { VT_KEY_DOWN, 0, "\033[B" },
		{ VT_KEY_RIGHT, 0, "\033[C" }, { VT_KEY_LEFT, 0, "\033[D" },
		{ VT_KEY_HOME, 0, "\033[H" }, { VT_KEY_END, 0, "\033[F" },
		{ VT_KEY_UP, C, "\033[1;5A" }, { VT_KEY_LEFT, A, "\033[1;3D" },
		{ VT_KEY_RIGHT, S | A, "\033[1;4C" }, { VT_KEY_DOWN, C | A, "\033[1;7B" },
		{ VT_KEY_END, S | A | C, "\033[1;8F" },
		{ VT_KEY_BEGIN, 0, "\033[E" }, { VT_KEY_BEGIN, C, "\033[1;5E" },
		{ VT_KEY_MENU, 0, "\033[29~" }, { VT_KEY_MENU, S, "\033[29;2~" },
		{ VT_KEY_INSERT, 0, "\033[2~" }, { VT_KEY_DELETE, C, "\033[3;5~" },
		{ VT_KEY_PAGE_UP, C, "\033[5;5~" }, { VT_KEY_PAGE_DOWN, 0, "\033[6~" },
		{ VT_KEY_F1, 0, "\033OP" }, { VT_KEY_F1, C, "\033[1;5P" },
		{ VT_KEY_F4, S | A, "\033[1;4S" }, { VT_KEY_F5, A, "\033[15;3~" },
		{ VT_KEY_F6, 0, "\033[17~" }, { VT_KEY_F10, 0, "\033[21~" },
		{ VT_KEY_F11, 0, "\033[23~" }, { VT_KEY_F12, S, "\033[24;2~" },
		{ VT_KEY_ENTER, 0, "\r" }, { VT_KEY_ENTER, A, "\033\r" },
		{ VT_KEY_TAB, 0, "\t" }, { VT_KEY_TAB, S, "\033[Z" }, { VT_KEY_TAB, A, "\033\t" },
		{ VT_KEY_BACKTAB, 0, "\033[Z" }, { VT_KEY_BACKTAB, A, "\033[Z" },
		{ VT_KEY_ESCAPE, 0, "\033" }, { VT_KEY_ESCAPE, A, "\033\033" },
		{ VT_KEY_BACKSPACE, 0, "\x7f" }, { VT_KEY_BACKSPACE, C, "\b" },
		{ VT_KEY_BACKSPACE, A, "\033\x7f" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++)
		CHECK_STR(key(vt, cases[i].k, cases[i].mods), cases[i].want);
	/* DECCKM, as in xterm: SS3 without modifiers, and CSI 1 ; m with them. */
	w(vt, "\033[?1h");
	CHECK_STR(key(vt, VT_KEY_UP, 0), "\033OA");
	CHECK_STR(key(vt, VT_KEY_HOME, 0), "\033OH");
	CHECK_STR(key(vt, VT_KEY_BEGIN, 0), "\033OE");
	CHECK_STR(key(vt, VT_KEY_MENU, 0), "\033[29~");
	CHECK_STR(key(vt, VT_KEY_UP, S), "\033[1;2A");
	CHECK_STR(key(vt, VT_KEY_INSERT, 0), "\033[2~");
	/* The keypad mode changes nothing (CAVEATS.md). */
	w(vt, "\033[?1l\033=");
	CHECK_STR(key(vt, VT_KEY_ENTER, 0), "\r");
	CHECK_STR(key(vt, VT_KEY_ENTER, A), "\033\r");
	CHECK_STR(key(vt, VT_KEY_UP, 0), "\033[A");
	/* No room, or no such key. */
	char small[3];
	CHECK(vt_key(vt, VT_KEY_UP, 0, small, sizeof small) == 3);
	CHECK(vt_key(vt, VT_KEY_UP, C, small, sizeof small) == 0);
	CHECK(vt_key(vt, VT_KEY_COUNT, 0, small, sizeof small) == 0);
	CHECK(vt_key(vt, (enum vt_key)-1, 0, small, sizeof small) == 0);
	/* The longest key. */
	char big[16];
	CHECK(vt_key(vt, VT_KEY_F12, S | A | C, big, sizeof big) == 7);
	vt_free(vt);
}

/* VT30 */
static void test_color_queries(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033]11;?\033\\");
	CHECK_STR(replybuf, "\033]11;rgb:1e1e/1e1e/1e1e\033\\");
	replybuf[0] = 0;
	w(vt, "\033]10;?\a");
	CHECK_STR(replybuf, "\033]10;rgb:dcdc/dcdc/cccc\a");
	replybuf[0] = 0;
	w(vt, "\033]10;?;?;?\a");
	CHECK_STR(replybuf, "\033]10;rgb:dcdc/dcdc/cccc\a\033]11;rgb:1e1e/1e1e/1e1e\a"
			    "\033]12;rgb:0000/ffff/7f7f\a");
	/* A color that is to be set is skipped, and the query after it is answered. */
	replybuf[0] = 0;
	w(vt, "\033]10;#ffffff;?\a");
	CHECK_STR(replybuf, "\033]11;rgb:1e1e/1e1e/1e1e\a");
	/* The last number alone. */
	replybuf[0] = 0;
	w(vt, "\033]12;?\a");
	CHECK_STR(replybuf, "\033]12;rgb:0000/ffff/7f7f\a");
	/* Palette entries, in pairs. */
	replybuf[0] = 0;
	w(vt, "\033]4;1;?;255;?\033\\");
	CHECK_STR(replybuf, "\033]4;1;rgb:0101/0101/0202\033\\\033]4;255;rgb:ffff/0101/0202\033\\");
	/* These are no queries, or out of range. */
	replybuf[0] = 0;
	w(vt, "\033]4;1;red\a\033]4;256;?\a\033]4;x;?\a\033]4;1\a\033]11;\a"
	      "\033]13;?\a\033]104\a\033]4x;1;?\a");
	CHECK_STR(replybuf, "");
	/* A query changes neither the screen nor the title. */
	w(vt, "\033]0;t\aok");
	CHECK_STR(row(vt, 0), "ok");
	CHECK_STR(titlebuf, "t");
	vt_free(vt);
	/* Without the callback there is no answer. */
	struct vt_callbacks cb = { .write = on_write };
	vt = vt_new(10, 3, 0, &cb);
	replybuf[0] = 0;
	w(vt, "\033]11;?\a\033]4;1;?\a");
	CHECK_STR(replybuf, "");
	vt_free(vt);
}

/* VT29. Each sum was worked out by hand: the codes of the cells plus their attribute
 * bits, negated, in 16 bits. An erased cell counts as a blank, 0x20. */
static void test_checksum(void)
{
	struct vt *vt = mk(10, 5, 0);
	w(vt, "AB\033[1;1;1;1;1;2*y");
	CHECK_STR(replybuf, ""); /* off unless it is allowed */
	vt_allow_checksum(vt, true);
	w(vt, "\033[2;1;1;1;1;2*y"); /* 'A' + 'B' = 0x83 */
	CHECK_STR(replybuf, "\033P2!~FF7D\033\\");
	replybuf[0] = 0;
	w(vt, "\033[3;1;1;2;1;2*y"); /* only column 2: 'B' = 0x42 */
	CHECK_STR(replybuf, "\033P3!~FFBE\033\\");
	replybuf[0] = 0;
	w(vt, "\033[1;1;3;1;2;10*y"); /* the top is below the bottom */
	CHECK_STR(replybuf, "\033P1!~0000\033\\");
	replybuf[0] = 0;
	w(vt, "\b\033[K\033[1;1;1;1;1;2*y"); /* 'A' + an erased cell */
	CHECK_STR(replybuf, "\033P1!~FF9F\033\\");
	replybuf[0] = 0;
	w(vt, "\033[1;1;1;1;5;10*y"); /* the whole screen: 'A' + 49 blanks = 0x661 */
	CHECK_STR(replybuf, "\033P1!~F99F\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\033[1mA\033[0m\033[1;1;1;1;1;1*y"); /* bold: 0x41 + 0x80 */
	CHECK_STR(replybuf, "\033P1!~FF3F\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\033[4;7mA\033[0m\033[1;1;1;1;1;1*y"); /* + 0x10 + 0x20 */
	CHECK_STR(replybuf, "\033P1!~FF8F\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\033(0q\033(B\033[1;1;1;1;1;1*y"); /* DEC graphics: 'q' */
	CHECK_STR(replybuf, "\033P1!~FF8F\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\xe6\xbc\xa2\033[1;1;1;1;1;2*y"); /* wide: ESC and a blank */
	CHECK_STR(replybuf, "\033P1!~FFC5\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\xe4\xb8\xadq\033[1;1;1;1;1;3*y"); /* xterm 390: FF54 */
	CHECK_STR(replybuf, "\033P1!~FF54\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\xc3\xa4\033[1;1;1;1;1;1*y"); /* Latin-1, cut to 7 bits: 0x64 */
	CHECK_STR(replybuf, "\033P1!~FF9C\033\\");
	replybuf[0] = 0;
	/* In origin mode, rows count from the top margin. */
	w(vt, "\033[2J\033[2;4r\033[?6h\033[HC\033[1;1;1;1;1;1*y");
	CHECK_STR(replybuf, "\033P1!~FFBD\033\\");
	replybuf[0] = 0;
	/* As in xterm, a top that is left out is the region's as a row of the
	 * screen, and then counts from the region's top again. So this is 3 to 4 of
	 * the rows 2 to 4, 'B' + 'C' = 0x85. */
	w(vt, "\033[2J\033[HA\r\nB\r\nC\033[1;1;;1;;1*y");
	CHECK_STR(replybuf, "\033P1!~FF7B\033\\");
	replybuf[0] = 0;
	/* 1 to 2 of 1 to 2: the blank of row 1, and 'A'. */
	w(vt, "\033[1;2r\033[1;1;;1;;1*y");
	CHECK_STR(replybuf, "\033P1!~FF9F\033\\");
	replybuf[0] = 0;
	/* Without origin mode a region changes nothing: 'C' in row 2, and then four
	 * blanks and 'C'. */
	w(vt, "\033[2;4r\033[2J\033[HC\033[?6l\033[1;1;2;1;2;1*y");
	CHECK_STR(replybuf, "\033P1!~FFBD\033\\");
	replybuf[0] = 0;
	w(vt, "\033[1;1;;1;;1*y");
	CHECK_STR(replybuf, "\033P1!~FF3D\033\\");
	replybuf[0] = 0;
	w(vt, "\033[r\033[1;1;1;1;1;1*y"); /* row 1 has a blank */
	CHECK_STR(replybuf, "\033P1!~FFE0\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\033[8mA\033[0m\xc3\xbf\033[1;9;1;1;1;2*y"); /* + 0x08; 0xFF is 0 */
	CHECK_STR(replybuf, "\033P1!~FFB7\033\\");
	replybuf[0] = 0;
	/* The first and the last character of the graphics. As in xterm 390, a
	 * no-break space and anything past Latin-1 count as ESC. U+00A1 is in
	 * Latin-1. */
	static const struct { const char *s, *sum; } one[] = {
		{ "\033(0_\033(B", "FFA1" }, { "\033(0~\033(B", "FF82" }, { "\xc2\xa0", "FFE5" },
		{ "\xc2\xa1", "FFDF" }, { "\xc4\x80", "FFE5" },
	};
	for (size_t i = 0; i < sizeof one / sizeof *one; i++) {
		char seq[64], want[32];
		snprintf(seq, sizeof seq, "\033[2J\033[H%s\033[1;1;1;1;1;1*y", one[i].s);
		snprintf(want, sizeof want, "\033P1!~%s\033\\", one[i].sum);
		replybuf[0] = 0;
		w(vt, seq);
		CHECK_STR(replybuf, want);
	}
	/* Without parameters Pi is 0, and three are Pi, Pg and the top. What is left
	 * out does not come from the sequence before. */
	w(vt, "\033[2J\033[HA\033[2;1HB\033[*y");
	replybuf[0] = 0;
	w(vt, "\033[*y\033[1;1;2*y\033[1;1;1;1;1;1*y\033[1;1;2;1*y\033[1;1;1;;1;1*y");
	CHECK_STR(replybuf, "\033P0!~F97D\033\\\033P1!~FADE\033\\\033P1!~FFBF\033\\\033P1!~FADE\033\\"
			    "\033P1!~FFBF\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\033[8mA\033[0m\xc3\xbf");
	w(vt, "\033[1;2*y"); /* two are the top and the left: 44 blanks and the 0xFF */
	CHECK_STR(replybuf, "\033P1!~FA80\033\\");
	vt_free(vt);
}

/* The sum passes INT_MAX: 4096x1500 cells of 374 each. */
static void test_checksum_large(void)
{
	struct vt *vt = mk(4096, 1500, 0);
	vt_allow_checksum(vt, true);
	size_t n = (size_t)4096 * 1500;
	char *s = malloc(n + 1);
	CHECK(s != NULL);
	if (!s) {
		vt_free(vt);
		return;
	}
	memset(s, '~', n);
	s[n] = 0;
	w(vt, "\033[1;4;5;7;8m"); /* '~' 0x7e plus 0x08 0x10 0x20 0x40 0x80 */
	w(vt, s);
	w(vt, "\033[0m\033[1*y");
	CHECK_STR(replybuf, "\033P1!~8000\033\\");
	free(s);
	vt_free(vt);
}

static void test_osc_controls(void)
{
	/* DEL and C1 controls never get into a title, which goes on to the
	 * compositor. */
	struct vt *vt = mk(10, 2, 0);
	w(vt, "\033]2;a\x7f" "b\xc2\x85" "c\xc2\x9b" "d\xc3\xa4\a");
	CHECK_STR(titlebuf, "abcd\xc3\xa4");
	/* U+001F, the first and the last C1 control, and the character after them. */
	w(vt, "\033]2;a\x1f" "b\xc2\x80" "c\xc2\x9f" "d\xc2\xa0" "e\a");
	CHECK_STR(titlebuf, "abcd\xc2\xa0" "e");
	/* each length of UTF-8, with all of its bits set and not set */
	static const char *const same[] = {
		"\xc4\x80", "\xdf\xbf", "\xe0\xa0\x80", "\xef\xbf\xbd", "\xf0\x9f\x98\x80", "\xf0\x9f\x9f\xbf",
		"\xf0\xa0\x80\x80", "\xf4\x8f\xbf\xbd",
	};
	for (size_t i = 0; i < sizeof same / sizeof *same; i++) {
		char seq[32];
		snprintf(seq, sizeof seq, "\033]2;%sx\a", same[i]);
		w(vt, seq);
		CHECK(!strncmp(titlebuf, same[i], strlen(same[i])) && !strcmp(titlebuf + strlen(same[i]), "x"));
	}
	vt_free(vt);
}

/* An OSC holds VT_OSC_MAX - 1 bytes, including its number and the semicolon. */
static void test_osc_long(void)
{
	struct vt *vt = mk(10, 2, 0);
	char seq[VT_OSC_MAX + 64], *o = seq;
	/* This title just fits. */
	o += sprintf(o, "\033]2;");
	memset(o, 'a', VT_OSC_MAX - 3);
	o += VT_OSC_MAX - 3;
	*o++ = '\a';
	vt_write(vt, seq, (size_t)(o - seq));
	CHECK(strlen(titlebuf) == VT_OSC_MAX - 3);
	/* One that does not fit is cut at a whole character, and nothing comes after
	 * the cut: the Z would hide that a character is missing. */
	o = seq + sprintf(seq, "\033]2;");
	memset(o, 'b', VT_OSC_MAX - 5);
	o += VT_OSC_MAX - 5;
	o += sprintf(o, "\xe2\x82\xacZ\a");
	vt_write(vt, seq, (size_t)(o - seq));
	CHECK(strlen(titlebuf) == VT_OSC_MAX - 5);
	CHECK(titlebuf[VT_OSC_MAX - 6] == 'b');
	/* A query that does not fit is not answered at all, not even its beginning. */
	o = seq + sprintf(seq, "\033]4");
	while (o - seq < VT_OSC_MAX + 16)
		o += sprintf(o, ";1;?");
	*o++ = '\a';
	replybuf[0] = 0;
	vt_write(vt, seq, (size_t)(o - seq));
	CHECK_STR(replybuf, "");
	/* The next OSC begins anew. */
	w(vt, "\033]2;ok\a\033]4;1;?\a");
	CHECK_STR(titlebuf, "ok");
	CHECK_STR(replybuf, "\033]4;1;rgb:0101/0101/0202\a");
	vt_free(vt);
}

static void test_charset_and_misc(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033(0lqk\033(Bq");
	CHECK(vt->pri[0]->c[0].cp == 0x250c && vt->pri[0]->c[1].cp == 0x2500);
	CHECK(vt->pri[0]->c[3].cp == 'q');
	w(vt, "\r\nab\033[3b");
	CHECK_STR(row(vt, 1), "abbbb");
	w(vt, "\033[1;1H\033[2P");
	CHECK(vt->pri[0]->c[0].cp == 0x2510 && vt->pri[0]->c[1].cp == 'q');
	w(vt, "\033[2;2H\033[2@");
	CHECK_STR(row(vt, 1), "a  bbbb");
	w(vt, "\033[4h\033[2;1HZ\033[4l");
	CHECK_STR(row(vt, 1), "Za  bbbb");
	w(vt, "\033[2;1H\033[3X");
	CHECK_STR(row(vt, 1), "    bbbb");
	w(vt, "\033[3;1H\tT\033[Z\033[Z");
	CHECK(vt->pri[2]->c[8].cp == 'T' && vt->c.x == 0);
	vt_write(vt, "\xe2\x82", 2);
	vt_write(vt, "\xac", 1);
	CHECK(vt->pri[2]->c[0].cp == 0x20ac);
	w(vt, "\xff");
	CHECK(vt->pri[2]->c[1].cp == 0xfffd);
	w(vt, "\033[?1234;5h\033[>4;2m\033[=5uX");
	CHECK(vt->pri[2]->c[2].cp == 'X');
	vt_free(vt);

	/* Overlong UTF-8 is refused. E0 80 9B and F0 80 80 9B would be ESC, and make
	 * the [31m after them a color. E0 81 81 would be an A. The shortest valid
	 * forms of three and four bytes still pass. */
	vt = mk(10, 3, 0);
	w(vt, "\xe0\x80\x9b[31mX");
	CHECK(vt->pri[0]->c[0].cp == 0xfffd && vt->pri[0]->c[1].cp == '[');
	CHECK(vt->pri[0]->c[5].cp == 'X' && vt->pri[0]->c[5].fg == COL_DEFAULT_FG);
	w(vt, "\r\n\xf0\x80\x80\x9b[31mX\xe0\x81\x81");
	CHECK(vt->pri[1]->c[0].cp == 0xfffd && vt->pri[1]->c[1].cp == '[');
	CHECK(vt->pri[1]->c[5].fg == COL_DEFAULT_FG && vt->pri[1]->c[6].cp == 0xfffd);
	w(vt, "\r\n\xe0\xa0\x80\xf0\x90\x80\x80");
	CHECK(vt->pri[2]->c[0].cp == 0x800 && vt->pri[2]->c[1].cp == 0x10000);
	vt_free(vt);

	/* VT50, W1. A few bytes must not ask for 65535 cells. REP writes about two
	 * screenfuls, and leaves the last row as all 65536 x would: 6 of them on
	 * 10x3. Five lines go into the history, and not about 6550. */
	vt = mk(10, 3, 100);
	w(vt, "x\033[65535b");
	CHECK(vt->hist_count == 5);
	CHECK_STR(row(vt, 1), "xxxxxxxxxx");
	CHECK_STR(row(vt, 2), "xxxxxx");
	vt_free(vt);
}

/* What mwt does not have of the VT100, as old animations and vttest send it. Text,
 * cursor and modes must stay as if it had not been sent. */
static void test_unsupported_vt100(void)
{
	struct vt *vt = mk(10, 3, 0);
	/* Lines of double height or width and of single width: the text stays
	 * normal. */
	w(vt, "\033#3ab\033#4cd\033#6ef\033#5gh");
	CHECK_STR(row(vt, 0), "abcdefgh");
	CHECK(vt->c.x == 8 && vt->c.y == 0);
	/* These modes change nothing. */
	unsigned mode = vt->mode;
	w(vt, "\033[?3h\033[?5h\033[?4h\033[?9h\033[?3l\033[?5l");
	CHECK(vt->cols == 10 && vt->mode == mode && vt->c.x == 8);
	/* Blink is no attribute: the cell is as without it. */
	w(vt, "\r\n\033[5;6mB\033[25m\033[m");
	CHECK(vt->pri[1]->c[0].cp == 'B' && vt->pri[1]->c[0].attr == ATTR_TEXT);
	/* These get no answer and write nothing. */
	replybuf[0] = 0;
	w(vt, "\033[x\033[1x\033[1;2q\005\033ZC");
	CHECK_STR(replybuf, "");
	CHECK_STR(row(vt, 1), "BC");
	/* A national set (UK) and the shifts to G2 and G3 give plain ASCII. */
	w(vt, "\033(A#\033)A\016#\017\033*0\033nx\033o\033Ny");
	CHECK_STR(row(vt, 1), "BC##xy");
	CHECK(vt->c.charset[0] == 0 && vt->c.charset[1] == 0 && vt->c.gl == 0);
	/* VT52 mode is not entered, so ESC A does not move the cursor up. */
	w(vt, "\033[?2l\033Az");
	CHECK(vt->c.y == 1 && vt->pri[1]->c[6].cp == 'z');
	/* No newline mode either. */
	w(vt, "\033[20h\033[1;3H\nL");
	CHECK(vt->c.y == 1 && vt->c.x == 3 && vt->pri[1]->c[2].cp == 'L');
	/* No DECALN. */
	w(vt, "\033#8");
	CHECK_STR(row(vt, 0), "abcdefgh");
	CHECK_STR(row(vt, 2), "");
	vt_free(vt);
}

static void test_resize(void)
{
	struct vt *vt = mk(10, 5, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5");
	vt_resize(vt, 6, 3);
	CHECK_STR(row(vt, 0), "3");
	CHECK_STR(row(vt, 2), "5");
	CHECK(vt->c.y == 2 && vt->hist_count == 2);
	vt_resize(vt, 12, 6);
	CHECK_STR(row(vt, 0), "1");
	CHECK_STR(row(vt, 4), "5");
	CHECK_STR(row(vt, 5), "");
	CHECK(vt->c.y == 4 && vt->hist_count == 0 && vt->scrolled == 0);
	w(vt, "\033[6;12Hx");
	CHECK(vt->pri[5]->c[11].cp == 'x');
	vt_free(vt);

	/* S6. Behind the alternate screen, the main one keeps the row that its
	 * cursor was in. 47 and 1047 save no cursor. When the resize went by
	 * saved_pri, which was the first row then, the last lines were lost instead. */
	static const char *const enter[] = { "\033[?47h", "\033[?1047h", "\033[?1049h" };
	static const char *const leave[] = { "\033[?47l", "\033[?1047l", "\033[?1049l" };
	for (int i = 0; i < 3; i++) {
		vt = mk(10, 6, 10);
		w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6");
		w(vt, enter[i]);
		w(vt, "\033[H"); /* the cursor of the alternate screen needs no shift */
		vt_resize(vt, 10, 4);
		CHECK(vt->hist_count == 2);
		/* The second resize counts from where the first one left the row. */
		vt_resize(vt, 10, 2);
		CHECK(vt->hist_count == 4);
		CHECK_STR(hist_line(vt, 1), "4");
		CHECK_STR(hist_line(vt, 4), "1");
		w(vt, leave[i]);
		CHECK_STR(row(vt, 0), "5");
		CHECK_STR(row(vt, 1), "6");
		/* 1049 brings the cursor back to its line. 47 and 1047 leave it
		 * where it is. */
		CHECK(vt->c.y == (i == 2 ? 1 : 0));
		vt_free(vt);
	}

	/* DECSC saved a cursor below the one that was left behind. It moves with the
	 * screen and stays on it. */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\0337\033[4;1H\033[?47h\033[H");
	vt_resize(vt, 10, 3);
	CHECK(vt->hist_count == 3 && vt->saved_pri.y == 2);
	w(vt, "\033[?47l");
	CHECK_STR(row(vt, 0), "4");
	CHECK_STR(row(vt, 2), "6");
	vt_free(vt);

	/* This one was saved above it. It moves up with its line, or to the first
	 * row if the line went into the history. */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\0337\r\n4\r\n5\r\n6\033[?47h\033[H");
	vt_resize(vt, 10, 5);
	CHECK(vt->hist_count == 1 && vt->saved_pri.y == 1);
	vt_resize(vt, 10, 2);
	CHECK(vt->hist_count == 4 && vt->saved_pri.y == 0);
	vt_free(vt);

	/* X1. The alternate screen is behind the main one. It keeps the row of its
	 * saved cursor, which moves only once. */
	vt = mk(10, 6, 10);
	w(vt, "\033[?47h\033[6;1Hx\0337\033[?47l");
	vt_resize(vt, 10, 4);
	CHECK(vt->saved_alt.y == 3 && vt->alt[3]->c[0].cp == 'x');
	w(vt, "\033[?47h\0338");
	CHECK(vt->c.y == 3 && vt->c.x == 1);
	vt_free(vt);

	/* Each screen goes by its own cursor: the alternate one's is at the top and
	 * keeps all rows, while the main one's is at the bottom and gives two to the
	 * history. */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[?1049h\033[Ha");
	vt_resize(vt, 10, 4);
	CHECK_STR(row(vt, 0), "a");
	CHECK(vt->c.y == 0 && vt->hist_count == 2);
	w(vt, "\033[?1049l");
	CHECK_STR(row(vt, 0), "3");
	CHECK_STR(row(vt, 3), "6");
	CHECK(vt->c.y == 3);
	vt_free(vt);
	/* Behind the main screen, the alternate one goes by its saved cursor. */
	vt = mk(10, 6, 10);
	w(vt, "\033[?47h\033[2;1Hx\0337\033[?47l\033[6;1H");
	vt_resize(vt, 10, 4);
	CHECK(vt->saved_alt.y == 1 && vt->alt[1]->c[0].cp == 'x' && vt->hist_count == 2);
	vt_free(vt);
	/* While it is shown, its saved cursor moves up with its rows. */
	vt = mk(10, 6, 10);
	w(vt, "\033[?47h\033[4;1Hy\0337\033[6;1H");
	vt_resize(vt, 10, 4);
	CHECK(vt->saved_alt.y == 1 && vt->c.y == 3);
	w(vt, "\0338");
	CHECK(vt->c.y == 1 && vt->c.x == 1);
	vt_free(vt);

	/* Fewer columns alone move nothing up. */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[?47h\033[H");
	vt_resize(vt, 5, 6);
	CHECK(vt->hist_count == 0 && vt->pri_y == 5);
	vt_free(vt);
	/* Without a history, or with one that is too small, the screen is the same. */
	for (int cap = 0; cap < 2; cap++) {
		vt = mk(10, 6, cap);
		w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[?47h\033[H");
		vt_resize(vt, 10, 2);
		CHECK(vt->hist_count == cap && vt->pri_y == 1);
		if (cap)
			CHECK_STR(hist_line(vt, 1), "4");
		w(vt, "\033[?47l");
		CHECK_STR(row(vt, 0), "5");
		CHECK_STR(row(vt, 1), "6");
		vt_free(vt);
	}
}

/* RESIZE.md 2.4 */
static void test_reflow(void)
{
	/* R1, R2. Narrower, a wide character that does not fit goes on in the next
	 * row, and the join is one cell before the end. Wider again, the line is as
	 * it was. Back on the screen (V2), the cell behind the join is a default
	 * blank. */
	struct vt *vt = mk(6, 3, 10);
	w(vt, "abcd\xe6\xbc\xa2xy\r\n\r\n\r\n");
	int64_t first = vt_abs_first(vt);
	CHECK(vt->hist_count == 2 && vt_abs_wraps(vt, first) == 6 && vt->c.y == 2);
	CHECK(vt_resize(vt, 5, 3) && vt->hist_count == 2 && vt_abs_first(vt) == first);
	CHECK_STR(hist_line(vt, 2), "abcd");
	CHECK(vt_abs_wraps(vt, first) == 4 && vt_abs_wraps(vt, first + 1) == 0);
	CHECK_STR(hist_line(vt, 1), "\xe6\xbc\xa2xy");
	CHECK(vt_resize(vt, 6, 3) && vt->hist_count == 2 && vt_abs_wraps(vt, first) == 6);
	CHECK_STR(hist_line(vt, 2), "abcd\xe6\xbc\xa2");
	CHECK_STR(hist_line(vt, 1), "xy");
	CHECK(vt_resize(vt, 5, 5) && vt->hist_count == 0 && vt_abs_first(vt) == first);
	CHECK_STR(row(vt, 0), "abcd");
	CHECK(vt->pri[0]->wrap == 4 && vt->pri[0]->c[4].cp == ' ' && !vt->pri[0]->c[4].attr &&
	      vt->pri[0]->c[4].bg == COL_DEFAULT_BG);
	CHECK_STR(row(vt, 1), "\xe6\xbc\xa2xy");
	CHECK(!vt->pri[1]->wrap && vt->c.x == 0 && vt->c.y == 4);
	vt_free(vt);

	/* R2 */
	vt = mk(4, 3, 10);
	w(vt, "a\xe6\xbc\xa2" "b\r\n\r\n\r\n");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 1 && vt_resize(vt, 1, 3) && vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 2), "a");
	CHECK(vt_abs_wraps(vt, first) == 1);
	CHECK_STR(hist_line(vt, 1), "b");
	CHECK(vt_abs_wraps(vt, first + 1) == 0);
	vt_free(vt);

	/* R1. A line went on into a row that is empty now, as a line editor may
	 * leave it. It still ends in an empty row. */
	vt = mk(4, 4, 10);
	w(vt, "abcde\b\033[K\r\n\r\n\r\n\r\n");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 2 && vt_abs_wraps(vt, first) == 4);
	CHECK(vt_resize(vt, 8, 4) && vt->hist_count == 2 && vt_abs_wraps(vt, first) == 4);
	CHECK_STR(hist_line(vt, 1), "");
	CHECK(vt_resize(vt, 2, 4) && vt->hist_count == 3);
	CHECK_STR(hist_line(vt, 3), "ab");
	CHECK_STR(hist_line(vt, 2), "cd");
	CHECK(vt_abs_wraps(vt, first) == 2 && vt_abs_wraps(vt, first + 1) == 2);
	CHECK_STR(hist_line(vt, 1), "");
	vt_free(vt);

	/* R1, R2. The same with wide characters alone: in one column none is left,
	 * and the line is one row. */
	vt = mk(2, 4, 10);
	w(vt, "\xe6\xbc\xa2\xe6\xbc\xa2\033[2K\r\n\r\n\r\n\r\n");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 2 && vt_abs_wraps(vt, first) == 2);
	CHECK(vt_resize(vt, 1, 4) && vt->hist_count == 1 && vt_abs_first(vt) == first);
	CHECK_STR(hist_line(vt, 1), "");
	CHECK(vt_abs_wraps(vt, first) == 0);
	vt_free(vt);

	/* R5, R3. The newest line of the history goes on in the first row of the
	 * screen, so its rows are only cut. A wide character that is cut in half is
	 * erased, and a join behind the cut is cleared. */
	vt = mk(4, 2, 10);
	w(vt, "a\xe6\xbc\xa2" "bcdefghij");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, first) == 4);
	CHECK(vt->c.x == 3 && vt->c.y == 1 && vt->c.wrapnext);
	CHECK(vt_resize(vt, 2, 2) && vt->hist_count == 1 && vt_abs_first(vt) == first);
	int hl;
	CHECK(vt_abs_line(vt, first, &hl) && hl == 1 && vt_abs_wraps(vt, first) == 0);
	CHECK_STR(hist_line(vt, 1), "a");
	CHECK_STR(row(vt, 0), "cd");
	CHECK(!vt->pri[0]->wrap);
	CHECK_STR(row(vt, 1), "gh");
	CHECK(vt->c.x == 1 && vt->c.y == 1 && !vt->c.wrapnext);
	vt_free(vt);
	vt = mk(2, 2, 10);
	w(vt, "\xe6\xbc\xa2\xe6\xbc\xa2x");
	CHECK(vt->hist_count == 1 && vt->pri[0]->wrap == 2);
	CHECK(vt_resize(vt, 1, 2) && vt->hist_count == 1);
	CHECK_STR(hist_line(vt, 1), "");
	CHECK(!vt_abs_wraps(vt, vt_abs_first(vt)));
	CHECK_STR(row(vt, 0), "");
	CHECK(!vt->pri[0]->wrap);
	CHECK_STR(row(vt, 1), "x");
	vt_free(vt);
	/* R5, V2. The command line of a line editor begins in the history. Narrower
	 * and taller, the rows that come back are those that the editor counted, and
	 * the line above stays in its place. */
	vt = mk(4, 2, 10);
	w(vt, "x\r\nabcdefghijkl");
	CHECK(vt->hist_count == 2 && vt->c.y == 1);
	CHECK(vt_resize(vt, 2, 4) && vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "x");
	CHECK_STR(row(vt, 1), "ab");
	CHECK(!vt->pri[1]->wrap);
	CHECK_STR(row(vt, 2), "ef");
	CHECK_STR(row(vt, 3), "ij");
	CHECK(vt->c.x == 1 && vt->c.y == 3);
	vt_free(vt);

	/* V2, H5. Text that reached the last row still does. Taller and wider, rows
	 * of the history are laid out and come back above it, and the oldest row
	 * keeps its number. V3, R5: shorter and narrower, a row that goes into the
	 * history still goes on in the screen, so it is only cut. */
	vt = mk(4, 2, 10);
	w(vt, "abcdefgh\r\nij");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, first) == 4);
	CHECK(vt_resize(vt, 8, 3) && vt->hist_count == 0 && vt_abs_first(vt) == first);
	CHECK_STR(row(vt, 0), "abcd");
	CHECK(vt->pri[0]->wrap == 4);
	CHECK_STR(row(vt, 1), "efgh");
	CHECK(!vt->pri[1]->wrap);
	CHECK_STR(row(vt, 2), "ij");
	CHECK(vt->c.x == 2 && vt->c.y == 2);
	CHECK(vt_resize(vt, 2, 2) && vt->hist_count == 1 && vt_abs_first(vt) == first);
	CHECK_STR(hist_line(vt, 1), "ab");
	CHECK(!vt_abs_wraps(vt, first));
	CHECK_STR(row(vt, 0), "ef");
	CHECK(!vt->pri[0]->wrap);
	CHECK_STR(row(vt, 1), "ij");
	CHECK(vt->c.x == 1 && vt->c.y == 1 && !vt->c.wrapnext);
	vt_free(vt);

	/* R5, R1. This output has no line feed at its end. fish marks that with a
	 * sign that wraps into the prompt's row, so the output goes on into the
	 * screen. It is cut, and what is cut off does not come back. The line before
	 * it is laid out. */
	vt = mk(10, 3, 100);
	w(vt, "$ cat f\r\n0123456789abcdefghijABCDEFGHIJklm"
	      "\xe2\x8f\x8e         \r\033[K$ ");
	CHECK(vt->hist_count == 3);
	CHECK(vt_resize(vt, 5, 3) && vt->hist_count == 4);
	CHECK_STR(hist_line(vt, 4), "$ cat");
	CHECK_STR(hist_line(vt, 3), " f");
	CHECK_STR(hist_line(vt, 2), "01234");
	CHECK_STR(hist_line(vt, 1), "abcde");
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 3);
	CHECK_STR(hist_line(vt, 3), "$ cat f");
	CHECK_STR(hist_line(vt, 2), "01234");
	CHECK_STR(hist_line(vt, 1), "abcde");
	CHECK_STR(row(vt, 0), "ABCDE");
	CHECK_STR(row(vt, 2), "$");
	vt_free(vt);

	/* H3 */
	vt = mk(4, 1, 2);
	w(vt, "abcdefghijkl\r\n");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 2), "efgh");
	CHECK(vt_resize(vt, 2, 1) && vt->hist_count == 2 && vt_abs_first(vt) == first + 2);
	CHECK_STR(hist_line(vt, 2), "ij");
	CHECK_STR(hist_line(vt, 1), "kl");
	CHECK(vt_abs_wraps(vt, first + 2) == 2 && vt_abs_wraps(vt, first + 3) == 0);
	CHECK_STR(row(vt, 0), "");
	CHECK(vt->c.x == 0);
	vt_free(vt);
	/* H5. Without a history, the numbers do not count on, even if a shorter and
	 * narrower window moves rows out. */
	vt = mk(4, 3, 0);
	w(vt, "abcdefgh\r\nij");
	first = vt_abs_first(vt);
	CHECK(vt_resize(vt, 2, 1) && vt->hist_count == 0 && vt_abs_first(vt) == first);
	CHECK_STR(row(vt, 0), "ij");
	vt_free(vt);

	/* C1, C2. The row of the saved cursor went into the history. The cursor goes
	 * to the first row in its column, and then moves with that row. */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghij\033[1;5H\0337\033[3;1H$ ab\033[3C");
	CHECK(vt->c.x == 7 && vt->c.y == 2 && vt->saved_pri.x == 4 && vt->saved_pri.y == 0);
	CHECK(vt_resize(vt, 6, 2) && vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 2), "abcdef");
	CHECK_STR(hist_line(vt, 1), "ghij");
	CHECK_STR(row(vt, 0), "");
	CHECK_STR(row(vt, 1), "$ ab");
	CHECK(vt->c.x == 5 && vt->c.y == 1 && !vt->c.wrapnext);
	CHECK(vt->saved_pri.x == 4 && vt->saved_pri.y == 0);
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK(!vt->pri[0]->wrap);
	CHECK_STR(row(vt, 2), "$ ab");
	CHECK(vt->c.x == 5 && vt->c.y == 2);
	CHECK(vt->saved_pri.x == 4 && vt->saved_pri.y == 1);
	vt_free(vt);

	/* C1 */
	vt = mk(4, 2, 0);
	w(vt, "abcd\0337");
	CHECK(vt->c.wrapnext && vt->c.x == 3 && vt->saved_pri.wrapnext);
	CHECK(vt_resize(vt, 4, 3) && vt->c.wrapnext && vt->c.x == 3 && vt->saved_pri.wrapnext);
	CHECK(vt_resize(vt, 8, 3) && !vt->c.wrapnext && vt->c.x == 3);
	CHECK(!vt->saved_pri.wrapnext && vt->saved_pri.x == 3);
	vt_free(vt);

	/* C1, X1. The row of the alternate screen's saved cursor is cut off at the
	 * top. The cursor goes to the first row without its pending wrap, so the
	 * next character goes over the last column. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?1049h\033[1;10Hx\0337\033[4;1H");
	CHECK(vt->saved_alt.wrapnext && vt->saved_alt.y == 0);
	CHECK(vt_resize(vt, 10, 2) && vt->saved_alt.y == 0 && !vt->saved_alt.wrapnext);
	w(vt, "\0338y");
	CHECK(vt->c.y == 0 && vt->c.x == 9 && vt->alt[0]->c[9].cp == 'y');
	vt_free(vt);

	/* R3, R4. The main screen is cut behind the alternate one too. */
	vt = mk(6, 4, 10);
	w(vt, "xyzxyzxy\r\nabcdefgh\033[?1049h\033[HABCDEFGH");
	CHECK(vt_resize(vt, 4, 4));
	CHECK_STR(row(vt, 0), "ABCD");
	CHECK(!vt->alt[0]->wrap);
	CHECK_STR(row(vt, 1), "GH");
	w(vt, "\033[?1049l");
	CHECK(vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "xyzx");
	CHECK(!vt->pri[0]->wrap);
	CHECK_STR(row(vt, 1), "xy");
	CHECK_STR(row(vt, 2), "abcd");
	CHECK(!vt->pri[2]->wrap);
	CHECK_STR(row(vt, 3), "gh");
	CHECK(vt->c.x == 2 && vt->c.y == 3 && !vt->c.wrapnext);
	vt_free(vt);

	/* R4. A line editor finds its prompt and its line in the rows that it
	 * counted. Wider, each row stays in its place, and a join is then before the
	 * last column. Narrower, the rows are cut, a join behind the cut is cleared,
	 * and text that was cut off does not come back. */
	vt = mk(10, 4, 10);
	w(vt, "out1\r\nout2out2out2\r\n$ abcdefghijklm");
	CHECK(vt->hist_count == 1 && vt->c.x == 5 && vt->c.y == 3);
	CHECK(vt_resize(vt, 20, 4) && vt->hist_count == 1);
	CHECK_STR(hist_line(vt, 1), "out1");
	CHECK_STR(row(vt, 0), "out2out2ou");
	CHECK_STR(row(vt, 1), "t2");
	CHECK_STR(row(vt, 2), "$ abcdefgh");
	CHECK(vt->pri[2]->wrap == 10 && used_ok(vt));
	CHECK_STR(row(vt, 3), "ijklm");
	CHECK(vt->c.x == 5 && vt->c.y == 3);
	CHECK(vt_resize(vt, 6, 4) && vt->hist_count == 1);
	CHECK_STR(row(vt, 0), "out2ou");
	CHECK_STR(row(vt, 2), "$ abcd");
	CHECK(!vt->pri[2]->wrap);
	CHECK_STR(row(vt, 3), "ijklm");
	CHECK(vt->c.x == 5 && vt->c.y == 3);
	CHECK(vt_resize(vt, 10, 4));
	CHECK_STR(row(vt, 2), "$ abcd");
	vt_free(vt);

	/* R1, J2. Default blanks before a join belong to the line, which goes on
	 * over them. They are laid out with it. */
	vt = mk(8, 3, 10);
	w(vt, "\033[8G\xe6\xbc\xa2\033[2K\r\n\r\n\r\n");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 2 && vt_abs_wraps(vt, first) == 7);
	CHECK(vt_resize(vt, 6, 3) && vt->hist_count == 3);
	CHECK(vt_abs_wraps(vt, first) == 6 && vt_abs_wraps(vt, first + 1) == 1);
	vt_free(vt);
	/* H1, R2. In one column the wide character is dropped. The default blank
	 * that it leaves is no content, so the row does not keep it. */
	vt = mk(2, 2, 10);
	w(vt, "\033[2G\xe6\xbc\xa2\r\n\r\n");
	first = vt_abs_first(vt);
	CHECK(vt->hist_count == 2 && vt_abs_wraps(vt, first) == 1);
	CHECK(vt_resize(vt, 1, 2) && vt->hist_count == 1);
	CHECK(vt_abs_line(vt, first, &hl) && hl == 0 && vt_abs_wraps(vt, first) == 0);
	vt_free(vt);
	/* R2. Nor does a dropped character end a row: the line is one row. */
	vt = mk(4, 3, 10);
	w(vt, "a\xe6\xbc\xa2\r\n\r\n\r\n");
	CHECK(vt->hist_count == 1 && vt_resize(vt, 1, 3) && vt->hist_count == 1);
	CHECK_STR(hist_line(vt, 1), "a");
	CHECK(!vt_abs_wraps(vt, vt_abs_first(vt)));
	vt_free(vt);

	/* V3. A row that goes on counts for e too, even if it has only default
	 * blanks, at the same width and at another. */
	for (int cols = 4; cols < 6; cols++) {
		vt = mk(4, 4, 10);
		w(vt, "top\033[3;4H\xe6\xbc\xa2\033[2K\033[2;1H");
		CHECK(vt->pri[2]->wrap == 3 && vt->c.y == 1);
		CHECK(vt_resize(vt, cols, 2) && vt->hist_count == 1 && vt->c.y == 0);
		vt_free(vt);
	}

	/* X2, S6, at another width. */
	vt = mk(10, 4, 10);
	w(vt, "1\r\n2\r\n3\r\n4\033[?47h");
	CHECK(vt->pri_y == 3 && vt_resize(vt, 8, 2) && vt->hist_count == 2 && vt->pri_y == 1);
	w(vt, "\033[?47l");
	CHECK_STR(row(vt, 0), "3");
	CHECK_STR(row(vt, 1), "4");
	vt_free(vt);
}

#define MARK "\033]133;A\007"

/* RESIZE.md 2.10 */
static void test_prompt(void)
{
	/* P1 */
	struct vt *vt = mk(6, 4, 10);
	w(vt, "a\r\n" MARK "$ ");
	CHECK(!vt->pri[0]->prompt && vt->pri[1]->prompt);
	w(vt, "\r\n\033]133;A;click_events=1\033\\$ ");
	CHECK(vt->pri[2]->prompt);
	/* P1. None of these marks a row: k=s (the row that a command line goes on
	 * in), B, C and D, other words, and anything on the alternate screen. */
	w(vt, "\r\n\033]133;A;k=s\007\033]133;A;x=1;k=s\007\033]133;B\007\033]133;C\007"
	      "\033]133;D;0\007\033]133;AA\007\033]133\007\033]133;\007");
	CHECK(!vt->pri[3]->prompt);
	w(vt, "\033[?1049h\033[4;1H" MARK);
	CHECK(!vt->alt[3]->prompt && !vt->pri[3]->prompt);
	w(vt, "\033[?1049l");
	CHECK(!vt->pri[0]->prompt && vt->pri[1]->prompt && vt->pri[2]->prompt && !vt->pri[3]->prompt);
	vt_free(vt);

	/* P1, VT9. A mark that is too long and gets cut marks nothing. One that just
	 * fits does. */
	{
		static char seq[VT_OSC_MAX + 16];
		for (int cut = 0; cut < 2; cut++) {
			vt = mk(6, 4, 10);
			int n = VT_OSC_MAX - 1 - 6 + cut; /* "133;A;" and n bytes */
			memcpy(seq, "\033]133;A;", 8);
			memset(seq + 8, 'x', (size_t)n);
			memcpy(seq + 8 + n, "\007$ ", 4);
			w(vt, "a\r\n");
			w(vt, seq);
			CHECK(vt->pri[1]->prompt == !cut);
			vt_free(vt);
		}
	}

	/* P2. The mark moves up with its row, but not into the history. When a
	 * taller window takes the row back, it has none. */
	vt = mk(6, 3, 10);
	w(vt, "a\r\n" MARK "$ \r\nb\r\n");
	CHECK(vt->pri[0]->prompt && !vt->pri[1]->prompt && !vt->pri[2]->prompt);
	w(vt, "\r\n");
	CHECK(vt->hist_count == 2);
	CHECK(!vt->pri[0]->prompt && !vt->pri[1]->prompt && !vt->pri[2]->prompt);
	CHECK(vt_resize(vt, 6, 5) && vt->hist_count == 0);
	CHECK_STR(row(vt, 1), "$");
	CHECK(!vt->pri[1]->prompt);
	vt_free(vt);
	/* P2 */
	vt = mk(6, 3, 10);
	w(vt, "a\r\nb\r\n" MARK "$ ");
	CHECK(vt_resize(vt, 6, 2) && vt->hist_count == 1 && vt->pri[1]->prompt && !vt->pri[0]->prompt);
	CHECK(vt_resize(vt, 6, 4) && vt->hist_count == 0 && vt->pri[2]->prompt && !vt->pri[1]->prompt);
	vt_free(vt);
	/* P2. IL and DL. */
	vt = mk(6, 4, 0);
	w(vt, MARK "$ \033[L");
	CHECK(!vt->pri[0]->prompt && vt->pri[1]->prompt);
	w(vt, "\033[2;1H\033[M");
	CHECK(!vt->pri[0]->prompt && !vt->pri[1]->prompt && !vt->pri[2]->prompt && !vt->pri[3]->prompt);
	/* RI: the new first row has no mark. */
	w(vt, "\033[H" MARK "\033M");
	CHECK(!vt->pri[0]->prompt && vt->pri[1]->prompt);
	/* IL pushes out the last row, which comes back above as a new one. */
	w(vt, "\033[2J\033[4;1H" MARK "\033[H\033[L");
	CHECK(!vt->pri[0]->prompt && !vt->pri[1]->prompt && !vt->pri[2]->prompt && !vt->pri[3]->prompt);
	vt_free(vt);
	/* P2. A line editor draws its prompt again with EL, by writing over it, and
	 * with ED 0 in its own row, and the mark stays. ED from another row, ED 2
	 * and RIS remove it. */
	vt = mk(6, 4, 0);
	w(vt, "a\r\n" MARK "$ x\r\033[K$ \033[2K\r\033[J$ ");
	CHECK(vt->pri[1]->prompt);
	w(vt, "\r\n" MARK "> ");
	CHECK(vt->pri[2]->prompt);
	w(vt, "\033[2;1H\033[J");
	CHECK(vt->pri[1]->prompt && !vt->pri[2]->prompt);
	w(vt, "\033[3;1H\033[1J");
	CHECK(!vt->pri[1]->prompt);
	w(vt, MARK);
	CHECK(vt->pri[2]->prompt);
	w(vt, "\033[1J");
	CHECK(vt->pri[2]->prompt);
	w(vt, "\033[2J");
	CHECK(!vt->pri[2]->prompt);
	w(vt, MARK "\033c");
	CHECK(!vt->pri[2]->prompt && !vt->pri[0]->prompt);
	vt_free(vt);

	/* P3, R4, P4. Narrower, the rows above the prompt are laid out with the
	 * history, also a line that began there. The prompt's rows are cut and stay
	 * in their place, with the last rows laid out above them, and the others in
	 * the history. Without the mark, all four rows are cut, and with them the
	 * line in the history (R5). */
	for (int marked = 0; marked < 2; marked++) {
		vt = mk(8, 4, 10);
		w(vt, "abcdefghij\r\nkl\r\n");
		w(vt, marked ? MARK "$ 12345678" : "$ 12345678");
		int64_t first = vt_abs_first(vt);
		CHECK(vt->hist_count == 1 && vt->c.x == 2 && vt->c.y == 3);
		CHECK(vt->pri[2]->prompt == marked);
		CHECK(vt_resize(vt, 4, 4) && vt_abs_first(vt) == first);
		CHECK(vt->hist_count == (marked ? 2 : 1));
		CHECK_STR(hist_line(vt, vt->hist_count), "abcd");
		CHECK(vt_abs_wraps(vt, first) == (marked ? 4 : 0));
		if (marked) {
			CHECK_STR(hist_line(vt, 1), "efgh");
			CHECK(vt_abs_wraps(vt, first + 1) == 4);
		}
		CHECK_STR(row(vt, 0), "ij");
		CHECK_STR(row(vt, 1), "kl");
		CHECK_STR(row(vt, 2), "$ 12");
		CHECK_STR(row(vt, 3), "78");
		CHECK(!vt->pri[2]->wrap && vt->pri[2]->prompt == marked && !vt->pri[0]->prompt);
		CHECK(vt->c.x == 2 && vt->c.y == 3);
		/* Wider again, the line above is whole. The rows of the prompt are
		 * as the narrower window cut them. */
		CHECK(vt_resize(vt, 8, 4) && vt->hist_count == 1 && vt_abs_first(vt) == first);
		CHECK_STR(hist_line(vt, 1), marked ? "abcdefgh" : "abcd");
		CHECK(vt_abs_wraps(vt, first) == (marked ? 8 : 0));
		CHECK_STR(row(vt, 0), "ij");
		CHECK_STR(row(vt, 1), "kl");
		CHECK_STR(row(vt, 2), "$ 12");
		CHECK_STR(row(vt, 3), "78");
		CHECK(vt->pri[2]->prompt == marked && vt->c.y == 3);
		vt_free(vt);
	}

	/* P4. Wider, the lines above take fewer rows, and the history has none to
	 * show. So the prompt's rows move up, and the cursor with them. Narrower
	 * again they stay there, and the row that has no room goes into the history. */
	vt = mk(4, 4, 10);
	w(vt, "abcdef\r\n" MARK "$ x");
	CHECK(vt->c.x == 3 && vt->c.y == 2 && vt->pri[2]->prompt);
	CHECK(vt_resize(vt, 8, 4) && vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "abcdef");
	CHECK_STR(row(vt, 1), "$ x");
	CHECK_STR(row(vt, 2), "");
	CHECK(!vt->pri[0]->wrap && !vt->pri[0]->prompt && vt->pri[1]->prompt && !vt->pri[2]->prompt);
	CHECK(vt->c.x == 3 && vt->c.y == 1);
	CHECK(vt_resize(vt, 4, 4) && vt->hist_count == 1);
	CHECK_STR(hist_line(vt, 1), "abcd");
	CHECK_STR(row(vt, 0), "ef");
	CHECK_STR(row(vt, 1), "$ x");
	CHECK(vt->pri[1]->prompt && vt->c.x == 3 && vt->c.y == 1);
	vt_free(vt);

	/* P4, V2, V3. Taller and wider, the last rows laid out are above the prompt,
	 * as many as there are. Shorter and narrower, a row goes into the history,
	 * and so do the rows laid out that have no room. */
	vt = mk(4, 3, 10);
	w(vt, "abcdef\r\ngh\r\n" MARK "$ ");
	CHECK(vt->hist_count == 1 && vt->c.y == 2);
	CHECK(vt_resize(vt, 6, 5) && vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "abcdef");
	CHECK_STR(row(vt, 1), "gh");
	CHECK_STR(row(vt, 2), "$");
	CHECK(vt->pri[2]->prompt && vt->c.x == 2 && vt->c.y == 2);
	CHECK(vt_resize(vt, 3, 2) && vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 2), "abc");
	CHECK_STR(hist_line(vt, 1), "def");
	CHECK_STR(row(vt, 0), "gh");
	CHECK_STR(row(vt, 1), "$");
	CHECK(vt->pri[1]->prompt && vt->c.x == 2 && vt->c.y == 1);
	vt_free(vt);

	/* P3. Of two marks, the one at the cursor's row or next above it counts. A
	 * row that is laid out has none. A mark below the cursor does not count. If
	 * the one that counts is in the first row, there is nothing above it, and
	 * all rows are cut. */
	vt = mk(4, 4, 10);
	w(vt, MARK "abcdef\r\n" MARK "ghijkl");
	CHECK(vt->pri[0]->prompt && vt->pri[2]->prompt && vt->c.y == 3);
	CHECK(vt_resize(vt, 2, 4) && vt->hist_count == 1);
	CHECK_STR(hist_line(vt, 1), "ab");
	CHECK_STR(row(vt, 0), "cd");
	CHECK_STR(row(vt, 1), "ef");
	CHECK_STR(row(vt, 2), "gh");
	CHECK_STR(row(vt, 3), "kl");
	CHECK(!vt->pri[0]->prompt && !vt->pri[1]->prompt && vt->pri[2]->prompt);
	vt_free(vt);
	vt = mk(4, 4, 10);
	w(vt, MARK "abcdef\r\n" MARK "ghijkl\033[2;1H");
	CHECK(vt_resize(vt, 2, 4) && vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "ab");
	CHECK_STR(row(vt, 1), "ef");
	CHECK_STR(row(vt, 2), "gh");
	CHECK(vt->pri[0]->prompt && vt->pri[2]->prompt && vt->c.y == 1);
	vt_free(vt);

	/* P3, R5. A line that goes on into the prompt's row is cut with it. The line
	 * before it is laid out. */
	vt = mk(4, 3, 10);
	w(vt, "abcdef\r\nghijkl" MARK "mn");
	CHECK(vt->hist_count == 1 && vt->pri[2]->prompt && vt->pri[1]->wrap == 4);
	CHECK(vt_resize(vt, 2, 3) && vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 2), "ab");
	CHECK_STR(hist_line(vt, 1), "cd");
	CHECK_STR(row(vt, 0), "ef");
	CHECK_STR(row(vt, 1), "gh");
	CHECK(!vt->pri[0]->wrap && !vt->pri[1]->wrap);
	CHECK_STR(row(vt, 2), "kl");
	CHECK(vt->pri[2]->prompt && !vt->pri[1]->prompt);
	vt_free(vt);

	/* P3, V3. Shorter and narrower, the screen begins below the prompt's row,
	 * which goes into the history with its mark. The result is as without the
	 * mark. */
	{
		struct vt *a = mk(4, 6, 10), *b = mk(4, 6, 10);
		w(a, "abcdef" MARK "gh\r\n1\r\n2\r\n3\r\n4");
		w(b, "abcdefgh\r\n1\r\n2\r\n3\r\n4");
		CHECK(a->pri[1]->prompt && a->c.y == 5);
		CHECK(vt_resize(a, 2, 3) && vt_resize(b, 2, 3));
		const char *why = same_state(a, b);
		CHECK_STR(why ? why : "", "");
		CHECK_STR(hist_line(a, 5), "ab");
		CHECK_STR(hist_line(a, 2), "gh");
		CHECK(a->hist_count == 5 && vt_abs_wraps(a, vt_abs_first(a) + 2) == 2);
		vt_free(a);
		vt_free(b);
	}

	/* P3, P4, S6. Behind the alternate screen, the row that the cursor left
	 * counts as its row, and moves up with the prompt's rows. */
	vt = mk(4, 3, 10);
	w(vt, "abcdef\r\n" MARK "$ \033[?1049h");
	CHECK(vt->pri_y == 2 && vt_resize(vt, 6, 3) && vt->pri_y == 1);
	w(vt, "\033[?1049l");
	CHECK_STR(row(vt, 0), "abcdef");
	CHECK_STR(row(vt, 1), "$");
	CHECK(vt->pri[1]->prompt && vt->c.x == 2 && vt->c.y == 1 && vt->hist_count == 0);
	vt_free(vt);
}

/* H6 */
static void test_resize_back(void)
{
	/* A taller window takes back no more rows than it grew by, and the history
	 * goes on behind them. Here the history is a ring that has gone round, and
	 * its head moves back past the start. */
	struct vt *vt = mk(10, 3, 4);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n8\r\n9");
	CHECK(vt->hist_count == 4 && vt->scrolled == 6);
	CHECK(vt_resize(vt, 10, 5));
	CHECK_STR(row(vt, 0), "5");
	CHECK_STR(row(vt, 1), "6");
	CHECK_STR(row(vt, 2), "7");
	CHECK_STR(row(vt, 4), "9");
	CHECK(vt->c.y == 4 && vt->c.x == 1);
	CHECK(vt->hist_count == 2 && vt->scrolled == 4 && vt_abs_first(vt) == 2);
	CHECK_STR(hist_line(vt, 1), "4");
	CHECK_STR(hist_line(vt, 2), "3");
	w(vt, "\r\na\r\nb\r\nc");
	CHECK(vt->hist_count == 4 && vt->scrolled == 7);
	CHECK_STR(hist_line(vt, 1), "7");
	CHECK_STR(hist_line(vt, 4), "4");
	CHECK_STR(row(vt, 4), "c");
	vt_free(vt);

	/* If the history has fewer lines, blank rows come in below. */
	vt = mk(10, 2, 10);
	w(vt, "1\r\n2\r\n3");
	CHECK(vt_resize(vt, 10, 6));
	CHECK_STR(row(vt, 0), "1");
	CHECK_STR(row(vt, 2), "3");
	CHECK_STR(row(vt, 3), "");
	CHECK(vt->c.y == 2 && vt->hist_count == 0 && vt->scrolled == 0);
	vt_free(vt);

	/* Without a history there is nothing to take back. */
	vt = mk(10, 2, 0);
	w(vt, "1\r\n2\r\n3");
	CHECK(vt_resize(vt, 10, 4));
	CHECK_STR(row(vt, 0), "2");
	CHECK_STR(row(vt, 1), "3");
	CHECK(vt->c.y == 1 && vt->scrolled == 0);
	vt_free(vt);

	/* A line that goes on in the next row still does on the screen. */
	vt = mk(5, 2, 10);
	w(vt, "abcdefgh\r\nX");
	CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 5);
	CHECK(vt_resize(vt, 5, 3));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK_STR(row(vt, 1), "fgh");
	CHECK(vt->pri[0]->wrap == 5 && used_ok(vt) && vt_abs_wraps(vt, 0) == 5);
	CHECK(vt->pri[1]->wrap == 0);
	vt_free(vt);

	/* Behind the alternate screen, the main one takes lines back too. The
	 * cursor's row and the saved cursor move down with them, so a shorter window
	 * then pushes off the same lines again. The alternate screen gets none. */
	static const char *const enter[] = { "\033[?47h", "\033[?1049h" };
	static const char *const leave[] = { "\033[?47l", "\033[?1049l" };
	for (int i = 0; i < 2; i++) {
		vt = mk(10, 2, 10);
		w(vt, "1\r\n2\r\n3\r\n4");
		w(vt, enter[i]);
		w(vt, "\033[HALT");
		CHECK(vt_resize(vt, 10, 4));
		CHECK_STR(row(vt, 0), "ALT");
		CHECK_STR(row(vt, 1), "");
		CHECK(vt->c.y == 0 && vt->hist_count == 0 && vt->pri_y == 3);
		CHECK(vt_resize(vt, 10, 2));
		CHECK(vt->hist_count == 2 && vt->pri_y == 1);
		CHECK(vt_resize(vt, 10, 4));
		w(vt, leave[i]);
		CHECK_STR(row(vt, 0), "1");
		CHECK_STR(row(vt, 3), "4");
		CHECK(vt->hist_count == 0 && vt->c.y == (i ? 3 : 0));
		vt_free(vt);
	}

	/* Shorter and then taller again, a full screen and its history must be as
	 * they were, cell for cell. A second terminal that was never resized shows
	 * it, with lines that wrap, wide characters and colors. */
	fuzz_state = 0x9e3779b97f4a7c15ULL;
	int bad = 0;
	for (int round = 0; round < 300; round++) {
		int cols = 2 + (int)(fuzz_rand() % 30), rows = 2 + (int)(fuzz_rand() % 8);
		struct vt *a = mk(cols, rows, 256), *b = mk(cols, rows, 256);
		/* at least a screenful, so that the cursor ends in the last row */
		for (int i = rows + (int)(fuzz_rand() % 20); i > 0; i--) {
			char s[2 * 31 * 5 + 3]; /* up to 2 * cols pieces of 5 bytes */
			int n = 0;
			for (int k = (int)(fuzz_rand() % (unsigned)(2 * cols)); k > 0; k--) {
				switch (fuzz_rand() % 12) {
				case 0: n += sprintf(s + n, "\xe6\xbc\xa2"); break;
				case 1: n += sprintf(s + n, "\033[%um", 40 + fuzz_rand() % 8); break;
				case 2: n += sprintf(s + n, "\033[%cm", fuzz_rand() % 2 ? '4' : '0'); break;
				default: s[n++] = (char)('a' + fuzz_rand() % 26);
				}
			}
			memcpy(s + n, "\r\n", 3);
			w(a, s);
			w(b, s);
		}
		int k = 1 + (int)(fuzz_rand() % (unsigned)(rows - 1));
		if (!vt_resize(b, cols, rows - k) || !vt_resize(b, cols, rows)) {
			bad++;
		} else {
			bad += a->c.x != b->c.x || a->c.y != b->c.y || a->hist_count != b->hist_count ||
			       a->scrolled != b->scrolled;
			for (int r = 0; r < rows; r++)
				bad += !fuzz_rows(a->pri[r], b->pri[r], cols);
			for (int64_t i = vt_abs_first(a); i < (int64_t)a->scrolled; i++) {
				int la, lb;
				const struct cell *ca = vt_abs_line(a, i, &la), *cb = vt_abs_line(b, i, &lb);
				bad += !ca || !cb || la != lb || !fuzz_cells(ca, cb, la) ||
				       vt_abs_wraps(a, i) != vt_abs_wraps(b, i);
			}
		}
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);
}

static void test_index_and_charsets(void)
{
	struct vt *vt = mk(5, 3, 10);
	w(vt, "a\033Db");
	CHECK(vt->pri[1]->c[1].cp == 'b' && vt->c.y == 1 && vt->c.x == 2);
	w(vt, "\033[3;2H\033D");
	CHECK(vt->c.y == 2 && vt->c.x == 1 && vt->hist_count == 1);
	CHECK_STR(row(vt, 0), " b");
	w(vt, "\033[1;4H\033E");
	CHECK(vt->c.y == 1 && vt->c.x == 0);
	w(vt, "\033[3;4H\033E");
	CHECK(vt->c.y == 2 && vt->c.x == 0 && vt->hist_count == 2);
	vt_free(vt);

	vt = mk(10, 3, 0);
	/* G1 is ASCII until it is set, so SO alone changes nothing. */
	w(vt, "\016q\017");
	CHECK(vt->pri[0]->c[0].cp == 'q');
	/* Graphics in G1. */
	w(vt, "\033)0q\016q\017q");
	CHECK(vt->pri[0]->c[1].cp == 'q' && vt->pri[0]->c[2].cp == 0x2500 && vt->pri[0]->c[3].cp == 'q');
	/* Graphics in G0. */
	w(vt, "\033)B\033(0q\016q\017q\033(B");
	CHECK(vt->pri[0]->c[4].cp == 0x2500 && vt->pri[0]->c[5].cp == 'q' && vt->pri[0]->c[6].cp == 0x2500);
	/* DECSC and DECRC also save the charsets. */
	w(vt, "\033[2;1H\033)0\016\0337\017\033)Bq");
	CHECK(vt->pri[1]->c[0].cp == 'q' && vt->c.gl == 0);
	w(vt, "\0338q");
	CHECK(vt->pri[1]->c[0].cp == 0x2500 && vt->c.gl == 1 && vt->c.x == 1);
	vt_free(vt);
}

/* VT44. Under ASan, which finds anything past the marks. */
static void test_vt44_marks(void)
{
	struct vt *vt = mk(10, 4, 10);
	CHECK(vt_marked_rows(vt, 0, 3) == 4 && vt_shift(vt).n == 0); /* as new: all rows, no block */
	for (int r = 0; r < 4; r++)
		vt_drawn(vt, r);
	CHECK(!vt_marked_rows(vt, 0, 3));
	vt_mark(vt, 2);
	CHECK(!vt_marked(vt, 0) && !vt_marked(vt, 1) && vt_marked(vt, 2) && !vt_marked(vt, 3));
	CHECK(vt_marked_rows(vt, 0, 3) == 1 && vt_marked_rows(vt, 2, 2) == 1);
	CHECK(!vt_marked_rows(vt, 0, 1) && !vt_marked_rows(vt, 3, 3));
	/* A row that the screen does not have is not marked, asked for or taken. */
	vt_mark(vt, -1);
	vt_mark(vt, 4);
	CHECK(!vt_marked(vt, -1) && !vt_marked(vt, 4) && vt_marked_rows(vt, 0, 3) == 1);
	vt_drawn(vt, -1);
	vt_drawn(vt, 4);
	CHECK(vt_marked(vt, 2));
	vt_drawn(vt, 2);
	CHECK(!vt_marked(vt, 2) && !vt_marked_rows(vt, 0, 3));
	/* Of rows a to b, both included, those that the screen has. */
	vt_mark_rows(vt, 1, 2);
	CHECK(!vt_marked(vt, 0) && vt_marked(vt, 1) && vt_marked(vt, 2) && !vt_marked(vt, 3));
	CHECK(vt_marked_rows(vt, 1, 2) == 2 && vt_marked_rows(vt, 1, 1) == 1);
	vt_mark_rows(vt, 1, 0); /* no rows */
	CHECK(vt_marked_rows(vt, 0, 3) == 2 && !vt_marked_rows(vt, 2, 1));
	vt_mark_rows(vt, -5, 0);
	CHECK(vt_marked(vt, 0) && !vt_marked(vt, 3));
	vt_drawn(vt, 0);
	vt_mark(vt, 0); /* the first one by itself */
	CHECK(vt_marked(vt, 0));
	vt_mark_rows(vt, 3, 99);
	CHECK(vt_marked_rows(vt, 0, 3) == 4 && vt_marked_rows(vt, -5, 99) == 4);
	/* VT33 */
	for (int r = 0; r < 4; r++)
		vt_drawn(vt, r);
	w(vt, "\033[2;1Hx");
	CHECK(vt_marked(vt, 1) && vt_marked_rows(vt, 0, 3) == 1);
	vt_mark_all(vt);
	CHECK(vt_marked_rows(vt, 0, 3) == 4);
	/* A region scrolls: the block has its first and last row, and by how many.
	 * Once it is taken, none is left, the marks stay, and the next one begins
	 * anew. */
	w(vt, "\033[1;1Ha\r\nb\r\nc\r\nd");
	for (int r = 0; r < 4; r++)
		vt_drawn(vt, r);
	CHECK(vt_shift(vt).n == 0);
	w(vt, "\033[2;3r\033[3;1H\r\n");
	struct vt_shift s = vt_shift(vt);
	CHECK(s.n == 1 && s.top == 1 && s.bot == 2);
	CHECK(vt_marked(vt, 2) && vt_marked_rows(vt, 0, 3) == 1);
	vt_shift_taken(vt);
	CHECK(vt_shift(vt).n == 0 && vt_marked(vt, 2) && vt_marked_rows(vt, 0, 3) == 1);
	w(vt, "\r\n");
	CHECK(vt_shift(vt).n == 1);
	vt_free(vt);
}

/* VT48. Each answer is a different number, so that a mix-up shows. */
static void test_vt48_asked(void)
{
	struct vt *vt = mk(10, 4, 20);
	CHECK(vt_cols(vt) == 10 && vt_rows(vt) == 4);
	CHECK(vt_view(vt) == 0 && vt_history(vt) == 0);
	CHECK(vt_cursor_x(vt) == 0 && vt_cursor_y(vt) == 0 && vt_cursor_style(vt) == CURSOR_BLOCK);
	CHECK(vt_mode(vt) == MODE_AUTOWRAP);
	w(vt, "\033[?1000;1006h\033[5 q\033[2;8H");
	CHECK(vt_mode(vt) == (MODE_AUTOWRAP | MODE_MOUSE_BTN | MODE_MOUSE_SGR));
	CHECK(vt_cursor_x(vt) == 7 && vt_cursor_y(vt) == 1 && vt_cursor_style(vt) == CURSOR_BAR);
	/* Five rows go into the history. The cursor is the screen's, also with the
	 * view scrolled back. */
	w(vt, "\033[4;1H\n\n\n\n\nabc");
	CHECK(vt_history(vt) == 5 && vt_view(vt) == 0);
	vt_scroll_view(vt, 2);
	CHECK(vt_history(vt) == 5 && vt_view(vt) == 2);
	CHECK(vt_cursor_x(vt) == 3 && vt_cursor_y(vt) == 3);
	vt_scroll_view(vt, vt_history(vt)); /* as far as it goes (VT32) */
	CHECK(vt_view(vt) == 5);
	/* On the alternate screen the history is still there, but the view does not
	 * go to it. */
	w(vt, "\033[?1049h");
	vt_scroll_view(vt, vt_history(vt));
	CHECK(vt_history(vt) == 5 && vt_view(vt) == 0);
	w(vt, "\033[?1049l");
	CHECK(vt_history(vt) == 5 && vt_view(vt) == 0);
	CHECK(vt_resize(vt, 12, 3) && vt_cols(vt) == 12 && vt_rows(vt) == 3);
	vt_free(vt);

	/* With a wrap pending, the cursor is in the last column. */
	vt = mk(4, 2, 0);
	w(vt, "abcd");
	CHECK(vt_cursor_x(vt) == 3 && vt_cursor_y(vt) == 0);
	vt_free(vt);
}

/* VT33 */
static void test_cursor_style_redraw(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[2;4H");
	vt->dirty[1] = false;
	w(vt, "\033[4 q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE && vt->dirty[1]);
	vt_free(vt);
}

static void test_origin(void)
{
	struct vt *vt = mk(10, 6, 0);
	w(vt, "\033[3;5r\033[?6h\033[1;1Ho\033[10;1Hp");
	CHECK(vt->pri[2]->c[0].cp == 'o');
	CHECK(vt->pri[4]->c[0].cp == 'p');
	w(vt, "\033[6n");
	CHECK_STR(replybuf, "\033[3;2R");
	vt_free(vt);
}

/* Where mwt follows xterm 407 (measured 2026-11-17). */
static void test_xterm_details(void)
{
	struct vt *vt = mk(5, 6, 0);
	/* Parameters after the 24th are dropped with their digits, as on a DEC
	 * terminal. The digits after these 24 zeros were once read as 31, which is
	 * red. xterm keeps 30 parameters, so there it is bold and italic. */
	w(vt, "\033[0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;3;1mX");
	CHECK(vt->pri[0]->c[0].fg == COL_DEFAULT_FG);
	w(vt, "\033[1;3;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;5H");
	CHECK(vt->c.y == 0 && vt->c.x == 2);

	/* In origin mode, DECXCPR counts from the top margin, as CPR does. */
	w(vt, "\033[3;5r\033[?6h\033[2;2H");
	replybuf[0] = 0;
	w(vt, "\033[6n\033[?6n");
	CHECK_STR(replybuf, "\033[2;2R\033[?2;2R");
	w(vt, "\033[?6l\033[r\033[2J\033[H");

	/* EL and ECH drop a pending wrap, so the x goes into the last column. */
	w(vt, "abcde\033[Kx");
	CHECK_STR(row(vt, 0), "abcdx");
	CHECK_STR(row(vt, 1), "");
	w(vt, "\033[2;1Habcde\033[Xx");
	CHECK_STR(row(vt, 1), "abcdx");
	/* So do ED 0 to 2. ED 3 only erases the history. */
	w(vt, "\033[2J\033[Habcde\033[1Jx");
	CHECK_STR(row(vt, 0), "    x");
	w(vt, "\033[2J\033[Habcde\033[3Jx");
	CHECK_STR(row(vt, 1), "x");
	w(vt, "\033[2J\033[H");
	/* ESC = and ESC > (smkx, is2) keep it, and so do DECSC and DECRC. */
	w(vt, "\033[3;1Habcde\033=x");
	CHECK_STR(row(vt, 2), "abcde");
	CHECK_STR(row(vt, 3), "x");
	w(vt, "\033[5;1Habcde\0337\0338x");
	CHECK_STR(row(vt, 4), "abcde");
	CHECK_STR(row(vt, 5), "x");
	vt_free(vt);

	/* 47 never clears the alternate screen. 1047 clears it on leaving. */
	vt = mk(10, 3, 0);
	w(vt, "\033[?47hALT\033[?47l\033[?1047h");
	CHECK_STR(row(vt, 0), "ALT");
	w(vt, "\033[?1047l\033[?47h");
	CHECK_STR(row(vt, 0), "");
	w(vt, "\033[?47l");
	CHECK_STR(row(vt, 0), "");
	vt_free(vt);
}

/* vt_write() writes ASCII in runs. The result must be as with put(). */
static void test_ascii_runs(void)
{
	struct vt *vt = mk(5, 3, 0);
	/* One run begins on the right half of a wide character, and one ends on a
	 * left half. */
	w(vt, "\xe4\xb8\x80xy\033[1;2Hab");
	CHECK_STR(row(vt, 0), " aby");
	CHECK(!(vt->pri[0]->c[0].attr & (ATTR_WIDE | ATTR_WDUMMY)));
	w(vt, "\033[2;4H\xe4\xb8\x80\033[2;1Habcd");
	CHECK_STR(row(vt, 1), "abcd");
	CHECK(!(vt->pri[1]->c[4].attr & (ATTR_WIDE | ATTR_WDUMMY)));
	/* A run to the end of the row leaves the wrap pending, and the next byte
	 * wraps. */
	w(vt, "\033[3;1Habcde");
	CHECK(vt->c.x == 4 && vt->c.wrapnext);
	w(vt, "f"); /* in the last row, so the screen scrolls */
	CHECK_STR(row(vt, 1), "abcde");
	CHECK_STR(row(vt, 2), "f");
	CHECK(vt->lastcp == 'f');
	/* Without autowrap the run stops at the edge, and the last byte ends up in
	 * the last column. */
	w(vt, "\033[?7l\033[1;1Hvwxyz123");
	CHECK_STR(row(vt, 0), "vwxy3");
	w(vt, "\033[?7h");
	/* Insert mode. */
	w(vt, "\033[2J\033[1;1Habc\033[1;1H\033[4hXY\033[4l");
	CHECK_STR(row(vt, 0), "XYabc");
	w(vt, "\033(0q\033(B");
	CHECK(vt->pri[0]->c[2].cp == 0x2500 && (vt->pri[0]->c[2].attr & ATTR_DECGFX));
	/* DEC graphics in a run: bytes from 0x5f on are mapped and marked, and those
	 * below stay as they are, all with the cursor's attributes. REP repeats the
	 * byte, and it is mapped again. */
	w(vt, "\033[2J\033[1;1H\033[1m\033(0Aqx_\033(B\033[0m");
	CHECK(vt->pri[0]->c[0].cp == 'A' && !(vt->pri[0]->c[0].attr & ATTR_DECGFX) &&
	      (vt->pri[0]->c[0].attr & ATTR_BOLD));
	CHECK(vt->pri[0]->c[1].cp == 0x2500 && vt->pri[0]->c[2].cp == 0x2502 && vt->pri[0]->c[3].cp == 0xa0);
	CHECK((vt->pri[0]->c[1].attr & (ATTR_DECGFX | ATTR_BOLD)) == (ATTR_DECGFX | ATTR_BOLD));
	w(vt, "\033[1;1H\033(0q\033[b\033(B");
	CHECK(vt->pri[0]->c[1].cp == 0x2500 && (vt->pri[0]->c[1].attr & ATTR_DECGFX));
	/* Attributes and color, on every cell of the run. */
	w(vt, "\033[2;1H\033[1;31mabc\033[0m");
	CHECK(vt->pri[1]->c[0].fg == 1 && vt->pri[1]->c[2].fg == 1 && (vt->pri[1]->c[2].attr & ATTR_BOLD));
	vt_free(vt);
}

/* CHECK7. vt_write() reads CSI parameters without feed(). Split anywhere, they must
 * give the same. */
static void test_csi_params(void)
{
	struct vt *vt = mk(20, 10, 0);
	const char *seq = "\033[5;12H\033[38:2:1:2:3mx";
	for (size_t cut = 0; cut <= strlen(seq); cut++) {
		w(vt, "\033[0m\033[H");
		vt_write(vt, seq, cut);
		vt_write(vt, seq + cut, strlen(seq) - cut);
		CHECK(vt->c.y == 4 && vt->c.x == 12);
		CHECK(vt->pri[4]->c[11].cp == 'x' && vt->pri[4]->c[11].fg == (COL_RGB | 0x010203));
	}
	/* A private marker after a parameter: the sequence does nothing. */
	w(vt, "\033[?25l\033[H\033[1;?25hA");
	CHECK((vt->mode & MODE_HIDECURSOR) && vt->pri[0]->c[0].cp == 'A');
	w(vt, "\033[?25h");
	/* Parameters are clamped to 65535, also when they are split. */
	w(vt, "\033[H\033[99999999999");
	w(vt, "99C");
	CHECK(vt->c.x == 19);
	vt_free(vt);
}

static void test_malformed_sequences(void)
{
	struct vt *vt = mk(20, 3, 0);
	/* A second intermediate makes it another sequence. ESC ( % 0 is DEC Turkish
	 * and not the graphics, and ESC ) % 0 the same for G1. */
	w(vt, "\033(%0q\033)%0");
	CHECK(vt->c.charset[0] == 0 && vt->c.charset[1] == 0);
	CHECK_STR(row(vt, 0), "q");
	/* The same goes for CSI, also with more intermediates than are kept. */
	replybuf[0] = 0;
	w(vt, "\033[?1h\033[4 !q\033[4 !\"#q\033[!\"p\033[>!c\033[> q\033[4$!p\033[?7$!p");
	CHECK(vt->cursor_style == CURSOR_BLOCK);
	CHECK(vt->mode & MODE_APPCURSOR); /* no DECSTR */
	CHECK_STR(replybuf, "");
	/* With one intermediate, or none, they work. */
	w(vt, "\033[4 q\033[>c");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	CHECK_STR(replybuf, "\033[>1;10;0c");

	/* A character beyond ASCII ends any sequence, also after an intermediate or
	 * in one that is ignored. The rest is text (CAVEATS.md). */
	w(vt, "\033[2J\033[H\033(\xc3\xa4" "0q");
	CHECK(vt->c.charset[0] == 0);
	CHECK_STR(row(vt, 0), "0q");
	w(vt, "\033[2K\r\033[6 \xc3\xa4q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	CHECK_STR(row(vt, 0), "q");
	w(vt, "\033[2K\r\033[1?\xc3\xa4hx");
	CHECK_STR(row(vt, 0), "hx");
	/* DEL does not end it. */
	w(vt, "\033[2K\r\033[6 \x7fq\033(\x7f" "0q\033(B");
	CHECK(vt->cursor_style == CURSOR_BAR);
	CHECK(vt->pri[0]->c[0].cp == 0x2500 && vt->pri[0]->c[1].cp == ' ');

	/* Only SGR has sub-parameters. With a ':', any other sequence is ignored,
	 * even if the ':' comes after the last parameter that is kept. */
	replybuf[0] = 0;
	w(vt, "\033[H\033[2:5H\033[2:1B\033[?25:1l\033[5:1n\033[0:1c\033[?7:1$p");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !(vt->mode & MODE_HIDECURSOR));
	CHECK_STR(replybuf, "");
	w(vt, "\033[2;2;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1:1H");
	CHECK(vt->c.x == 0 && vt->c.y == 0);
	/* This does not affect the next sequence. */
	w(vt, "\033[2;3H\033[4:3mU");
	CHECK(vt->c.y == 1 && vt->c.x == 3);
	CHECK(vt->pri[1]->c[2].cp == 'U' && (vt->pri[1]->c[2].attr & ATTR_UNDERLINE));
	vt_free(vt);
}

/* The table of widths is filled 256 at a time. It must say what wcwidth() says, for
 * every printing code point of the BMP. A combining mark has no cell. */
static void test_width_table(void)
{
	struct vt *vt = mk(4, 2, 0);
	int wrong = 0;
	for (uint32_t cp = 0xa0; cp <= 0xffff; cp++) {
		if (cp >= 0xd800 && cp < 0xe000)
			continue;
		char b[8] = "\033[H";
		size_t n = 3;
		if (cp < 0x800) {
			b[n++] = (char)(0xc0 | cp >> 6);
		} else {
			b[n++] = (char)(0xe0 | cp >> 12);
			b[n++] = (char)(0x80 | (cp >> 6 & 0x3f));
		}
		b[n++] = (char)(0x80 | (cp & 0x3f));
		vt_write(vt, b, n);
		int want = cp < 0x300 ? 1 : wcwidth((wchar_t)cp) < 0 ? 1 : wcwidth((wchar_t)cp);
		wrong += vt->c.x != want;
	}
	CHECK(wrong == 0);
	vt_free(vt);
}

/* VT10. A DEC graphic is as wide as the locale says, also if a run of ASCII begins
 * with it. This needs a locale of its own, in which U+2500 (q) is two cells wide and
 * the box drawing around it one. charwidth() keeps its first answers for the life of
 * the process, so this runs in a child, before every other test. */
static void test_dec_graphic_wide(void)
{
	char dir[] = "/tmp/test_vt.XXXXXX", cmd[512];
	CHECK(mkdtemp(dir));
	snprintf(cmd, sizeof cmd, "cd '%s' && printf 'LC_CTYPE\\ncopy \"i18n\"\\nEND LC_CTYPE\\n' >src && "
		 "zcat /usr/share/i18n/charmaps/UTF-8.gz | sed '/^WIDTH$/a <U2500> 2' >cm && "
		 "localedef -c -f ./cm -i ./src ./wide.UTF-8 >/dev/null 2>&1", dir);
	(void)!system(cmd);
	pid_t pid = fork();
	if (pid == 0) {
		setenv("LOCPATH", dir, 1);
		failures = 0;
		CHECK(setlocale(LC_CTYPE, "wide.UTF-8") && wcwidth(0x2500) == 2 &&
		      wcwidth(0x2502) == 1);
		struct vt *vt = mk(6, 2, 0);
		w(vt, "\033(0qx\033(B");
		const struct cell *c = vt->pri[0]->c;
		CHECK(c[0].cp == 0x2500 && (c[0].attr & ATTR_WIDE) && (c[1].attr & ATTR_WDUMMY));
		CHECK(c[2].cp == 0x2502 && !(c[2].attr & (ATTR_WIDE | ATTR_WDUMMY)));
		CHECK(vt->c.x == 3);
		/* A write begins with it: the empty run before it must read nothing
		 * (ASan). */
		w(vt, "\r\n\033(0");
		w(vt, "q");
		CHECK(vt->line[vt->c.y]->c[0].cp == 0x2500 && vt->c.x == 2);
		vt_free(vt);
		_exit(failures != 0);
	}
	int st = 0;
	CHECK(pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	snprintf(cmd, sizeof cmd, "rm -r '%s'", dir);
	(void)!system(cmd);
}

/* VT33. Scrolled back, the marks count the rows as shown: screen row y is in row y +
 * view. */
static void test_dirty_scrolled_back(void)
{
	struct vt *vt = mk(10, 4, 20);
	for (int i = 0; i < 10; i++) {
		char b[16];
		snprintf(b, sizeof b, "a%d\r\n", i);
		w(vt, b);
	}
	vt_scroll_view(vt, 2);
	memset(vt->dirty, 0, 4);
	w(vt, "\0337\033[1;1HX\0338"); /* screen row 0, shown in row 2 */
	CHECK_STR(row(vt, 2), "X7");
	CHECK(vt->dirty[2] && !vt->dirty[0] && !vt->dirty[1]);
	/* The last two rows of the screen are below the view. Writing to them marks
	 * nothing, and nothing past the marks (ASan). */
	memset(vt->dirty, 0, 4);
	w(vt, "\0337\033[4;1HY\033[3;1HZ\0338");
	CHECK(!vt->dirty[0] && !vt->dirty[1] && !vt->dirty[2] && !vt->dirty[3]);
	/* A line scrolls off: the history shown stays, and the rows below it move. */
	memset(vt->dirty, 0, 4);
	w(vt, "b\r\n");
	CHECK(vt->view == 3);
	CHECK(!vt->dirty[0] && !vt->dirty[1] && !vt->dirty[2] && vt->dirty[3]);
	vt_free(vt);

	/* At the top of a full history, all of the text shown moves. */
	vt = mk(10, 4, 3);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n");
	vt_scroll_view(vt, 100);
	CHECK(vt->view == 3);
	memset(vt->dirty, 0, 4);
	w(vt, "\r\n");
	CHECK(vt->dirty[0] && vt->dirty[3]);
	vt_free(vt);

	/* A region above a footer scrolls. The history grows and the view moves, so
	 * the footer is shown one row lower. */
	vt = mk(10, 6, 20);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n8\r\n");
	w(vt, "\033[4;1HF3\033[5;1HF4\033[6;1HF5\033[1;3r\033[3;1H");
	vt_scroll_view(vt, 1);
	CHECK_STR(row(vt, 4), "F3");
	CHECK_STR(row(vt, 5), "F4");
	memset(vt->dirty, 0, 6);
	w(vt, "\n");
	CHECK(vt->view == 2);
	CHECK_STR(row(vt, 5), "F3");
	CHECK(vt->dirty[5]);
	/* Without the view scrolled back, nothing below the region moves. */
	vt_scroll_view(vt, -100);
	memset(vt->dirty, 0, 6);
	w(vt, "\n");
	CHECK(!vt->dirty[3] && !vt->dirty[4] && !vt->dirty[5]);
	vt_free(vt);
}

/* Each of these catches a change to vt.c that all other tests let pass. */

/* ESC D, E and M move the cursor and drop a pending wrap. ESC H keeps it, and so
 * does ESC Z, which does nothing. */
static void test_wrap_flag_esc(void)
{
	struct vt *vt = mk(10, 4, 0);
	w(vt, "0123456789\033Dy");
	CHECK(vt->pri[1]->c[9].cp == 'y' && vt->pri[2]->c[0].cp == ' ');
	w(vt, "\033c0123456789\033Ey");
	CHECK(vt->pri[1]->c[0].cp == 'y' && vt->pri[2]->c[0].cp == ' ');
	w(vt, "\033c\033[2;1H0123456789\033My");
	CHECK(vt->pri[0]->c[9].cp == 'y' && vt->pri[1]->c[9].cp == '9');
	w(vt, "\033c0123456789\033Hy");
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == 'y');
	w(vt, "\033c0123456789\033Zy");
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == 'y');
	/* A tab keeps the wrap pending, as in xterm 407, since the cursor is in the
	 * last column already. A tab back moves it, and drops the wrap. */
	w(vt, "\033c0123456789\ty");
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == 'y');
	w(vt, "\033c0123456789\033[2Iy");
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == 'y');
	w(vt, "\033c0123456789\033[Zy");
	CHECK(vt->pri[0]->c[8].cp == 'y' && vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == ' ');
	CHECK(vt->c.x == 9 && vt->c.y == 0 && !vt->c.wrapnext);
	/* A tab that reaches the last column leaves no wrap pending. */
	w(vt, "\033c\033[1;9H\ty");
	CHECK(vt->pri[0]->c[9].cp == 'y' && vt->pri[1]->c[0].cp == ' ' && vt->c.wrapnext);
	vt_free(vt);
}

/* RESIZE.md 2.3. The join belongs to the row and not to a cell. What is inserted
 * before the end (ICH, insert mode, REP) pushes cells off, but the line still goes
 * on, in the history too. It ends when its last cell is written or erased, and with
 * DCH, which empties that cell. In a wider window the join is before the end of the
 * row, and moves with what is inserted. */
static void test_wrap_row(void)
{
	struct vt *vt = mk(10, 4, 5);
	w(vt, "abcdefghijKLM\033[1;3H\033[@");
	CHECK_STR(row(vt, 0), "ab cdefghi");
	CHECK(vt_abs_wraps(vt, 0) == 10 && vt_abs_wraps(vt, 1) == 0);
	w(vt, "\033[4hX\033[4l");
	CHECK_STR(row(vt, 0), "abX cdefgh");
	CHECK(vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[4hq\033[3b\033[4l");
	CHECK_STR(row(vt, 0), "abXqqqq cd");
	CHECK(vt_abs_wraps(vt, 0) == 10 && used_ok(vt));
	w(vt, "\033[4;1H\r\n");
	int len;
	const struct cell *l = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(l && len == 10 && l[9].cp == 'd' && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);

	/* Half a wide character is pushed off the end. Its other half goes too, and
	 * the line still goes on. */
	vt = mk(10, 4, 0);
	w(vt, "abcdefgh\xe6\xbc\xa2K\033[1;1H\033[@");
	CHECK_STR(row(vt, 0), " abcdefgh");
	CHECK(vt->pri[0]->c[9].cp == ' ' && !vt->pri[0]->c[9].attr && vt_abs_wraps(vt, 0) == 10);
	vt_free(vt);

	/* J2, J4. A wide character did not fit into the last cell, which then does
	 * not belong to the line: it goes on after the nine before it, in the
	 * history too. What is inserted before it moves it along, and the join too.
	 * This holds if the cell has no text, but a blank from an erase, in any
	 * color. If it has text, even a blank that was written, it belongs to the
	 * line. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghi\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 9 && used_ok(vt) && vt_abs_wraps(vt, 0) == 9);
	w(vt, "\r\n");
	l = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(l && len == 9 && l[8].cp == 'i' && vt_abs_wraps(vt, vt_abs_first(vt)) == 9);
	vt_free(vt);
	vt = mk(10, 2, 5);
	w(vt, "abcdefghi\xe6\xbc\xa2\033[1;1H\033[@");
	CHECK_STR(row(vt, 0), " abcdefghi");
	CHECK(vt_abs_wraps(vt, 0) == 10);
	vt_free(vt);
	vt = mk(10, 2, 5);
	w(vt, "\033[41m\033[K\033[mabcdefghi\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 9 && vt_abs_wraps(vt, 0) == 9 && vt->pri[0]->c[9].bg == 1);
	vt_free(vt);
	vt = mk(10, 2, 5);
	w(vt, "\033[41m\033[K\033[mabcdefghi \033[1;10H\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 10 && vt_abs_wraps(vt, 0) == 10);
	vt_free(vt);
	vt = mk(10, 2, 5);
	w(vt, "abcdefghiJ\033[1;10H\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 10 && vt_abs_wraps(vt, 0) == 10);
	vt_free(vt);
	/* J3a. The cell before the gap is the last one of the line, here the second.
	 * Writing it ends the line, and writing further left does not. */
	vt = mk(3, 3, 5);
	w(vt, "ab\xe4\xb8\xad\033[1;2Hx");
	CHECK_STR(row(vt, 0), "ax");
	CHECK(vt->pri[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);
	vt = mk(3, 3, 5);
	w(vt, "ab\xe4\xb8\xad\033[1;1Hx");
	CHECK_STR(row(vt, 0), "xb");
	CHECK(vt->pri[0]->wrap == 2 && vt_abs_wraps(vt, 0) == 2);
	vt_free(vt);

	static const struct { const char *seq; int wraps; } cases[] = {
		{ "\033[1;3HZ", 10 },                  /* written before the end */
		{ "\033[1;3H\033[2X", 10 },            /* erased there */
		{ "\033[1;5H\033[1K", 10 },
		{ "\033[1;3H\033[2@", 10 },
		{ "\033[1;9H\033[4hX\033[4l", 10 },
		{ "\033[1;3H\033[8@", 0 },             /* ICH up to the end erases that too */
		{ "\033[1;10H\033[@", 0 },
		{ "\033[1;10H\033[4hX\033[4l", 0 },    /* the last cell is written */
		{ "\033[1;10HX", 0 },
		{ "\033[1;10HXY", 10 },                /* runs into the end again */
		{ "\033[1;10H\033[X", 0 },             /* erased */
		{ "\033[1;5H\033[K", 0 },
		{ "\033[1;10H\033[1K", 0 },
		{ "\033[1;3H\033[P", 0 },              /* DCH */
		{ "\033[1;1H\033[M", 0 },              /* KLM is in the first row now */
		{ "\033[1;1H\033[L", 0 },              /* a new row above it */
		{ "\033[2J", 0 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		vt = mk(10, 4, 0);
		w(vt, "abcdefghijKLM");
		w(vt, cases[i].seq);
		checks++;
		if (vt_abs_wraps(vt, 0) != cases[i].wraps) {
			failures++;
			fprintf(stderr, "%s:%d: FAIL: case %zu: wraps %d, expected %d\n", __FILE__,
				__LINE__, i, vt_abs_wraps(vt, 0), cases[i].wraps);
		}
		vt_free(vt);
	}

	/* On the alternate screen, a wider window lays nothing out anew (R3). The
	 * line still ends after 10 cells, or 12 with two inserted before its end
	 * (J4). DCH before its end ends the line (J3d). Blanks inserted behind its
	 * end change nothing, but text there ends it for good, even if it is erased
	 * again (J3b). A window narrower than the line cuts it. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47habcdefghijKLM");
	CHECK(vt_resize(vt, 20, 4) && vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[1;13H\033[P");
	CHECK(vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[1;3H\033[P");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	w(vt, "\033[2J\033[H");
	vt_resize(vt, 10, 4);
	w(vt, "abcdefghijKLM");
	CHECK(vt_resize(vt, 20, 4) && vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[1;3H\033[2@");
	CHECK_STR(row(vt, 0), "ab  cdefghij");
	CHECK(vt_abs_wraps(vt, 0) == 12);
	w(vt, "\033[1;15H\033[2@");
	CHECK(vt_abs_wraps(vt, 0) == 12);
	w(vt, "\033[1;15H\033[4hX\033[4l");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	w(vt, "\033[1;15H\033[X");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	w(vt, "\033[2J\033[H");
	vt_resize(vt, 10, 4);
	w(vt, "abcdefghijKLM");
	CHECK(vt_resize(vt, 20, 4) && vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[1;3H\033[19@");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	w(vt, "\033[2J\033[H0123456789abcdefghijK\033[1;1H\033[@");
	CHECK(vt_abs_wraps(vt, 0) == 20);
	CHECK(vt_resize(vt, 19, 4) && vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);

	/* J3b. Text in the first cell behind the join ends the line. The join must
	 * be gone from the row then, and not only be hidden when it is read: erasing
	 * the cell does not bring it back. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47habcdefghijKLM");
	CHECK(vt_resize(vt, 20, 4) && vt->alt[0]->wrap == 10);
	w(vt, "\033[1;11HZ");
	CHECK(vt->alt[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	w(vt, "\033[1;11H\033[X");
	CHECK(vt->alt[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);

	/* R3. The first join of this row must not be back when a narrower window
	 * cuts off the second one. */
	vt = mk(4, 3, 0);
	w(vt, "\033[?47habcdEF");
	CHECK(vt_resize(vt, 8, 3) && vt_abs_wraps(vt, 0) == 4);
	w(vt, "\033[1;7Hxyz");
	CHECK(vt_abs_wraps(vt, 0) == 8);
	CHECK(vt_resize(vt, 6, 3));
	CHECK_STR(row(vt, 0), "abcd");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);

	/* Blanks erased behind the text are no content. Rows that a taller window
	 * adds are blank and have no join. */
	vt = mk(10, 2, 0);
	w(vt, "ab\033[1;6H\033[K");
	CHECK_STR(row(vt, 0), "ab");
	CHECK(used_ok(vt));
	CHECK(vt_resize(vt, 10, 4) && vt->pri[3]->wrap == 0 && used_ok(vt));
	CHECK_STR(row(vt, 3), "");
	vt_free(vt);

	/* J3a. A wide character is before the join, and its left half is
	 * overwritten. Its right half is the last cell of the line. It goes too,
	 * which ends the line. */
	vt = mk(10, 4, 0);
	w(vt, "abcdefgh\xe6\xbc\xa2KLM");
	CHECK(vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[1;9Hz");
	CHECK_STR(row(vt, 0), "abcdefghz");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);
}

/* RESIZE.md J3b, J6, I2, R1, R3, R4, R5. Joins are kept right where a row changes,
 * and nothing is checked where one is read. So these checks read row.wrap itself:
 * vt_abs_wraps() once gave the right answers by looking at the cells. */
static void test_joins(void)
{
	struct vt *vt;

	/* J3b, I2, R4. In a wider window the join is before the end of the row, with
	 * blanks behind it. Text there ends the line. What an erase or a shift
	 * leaves there does not, in any color. */
	static const struct { const char *seq; int wraps; } gap[] = {
		{ "", 10 },
		{ "\033[1;13H\033[2X", 10 },             /* ECH, default */
		{ "\033[1;13H\033[41m\033[2X", 10 },     /* ECH, red */
		{ "\033[1;13H\033[2@", 10 },             /* ICH */
		{ "\033[1;13H\033[41m\033[2@", 10 },
		{ "\033[1;11H\033[41m\033[10@", 10 },
		{ "\033[1;12H\033[41m\033[9@", 10 },
		{ "\033[1;13H\033[P", 10 },              /* DCH */
		{ "\033[1;13H\033[41m\033[P", 10 },
		{ "\033[1;11H\033[41m\033[10P", 10 },
		{ "\033[1;13Hx", 0 },                    /* print */
		{ "\033[1;13H ", 0 },                    /* a written blank is text (1.1) */
		{ "\033[1;13H\033[41m ", 0 },
		{ "\033[1;13H\033[9b", 10 },             /* REP has nothing to repeat */
		{ "\033[1;13Hx\033[1;13H\033[X", 0 },    /* the join is not back */
		{ "\033[1;15H\033[K", 0 },              /* J3c: erased to its end */
		{ "\033[1;15H\033[6X", 0 },
		{ "\033[1;15H\033[5X", 10 },            /* ends one cell before it */
		{ "\033[1;15H\033[J", 0 },
	};
	for (size_t i = 0; i < sizeof gap / sizeof *gap; i++) {
		vt = mk(10, 3, 10);
		w(vt, "abcdefghijk\r\033[K");
		bool ok = vt_resize(vt, 20, 3) && vt->pri[0]->wrap == 10 && !*row(vt, 1);
		w(vt, gap[i].seq);
		checks++;
		if (!ok || vt->pri[0]->wrap != gap[i].wraps || vt_abs_wraps(vt, 0) != gap[i].wraps) {
			failures++;
			fprintf(stderr, "%s:%d: FAIL: gap case %zu: wrap %d, expected %d\n", __FILE__,
				__LINE__, i, vt->pri[0]->wrap, gap[i].wraps);
		}
		vt_free(vt);
	}
	/* REP writes behind the join. */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 3));
	w(vt, "\033[1;12Hx\033[3b");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);

	/* J6. Whatever is written into the next row, a join stays. This one is
	 * before the last column, as a wide character did not fit. */
	vt = mk(10, 4, 10);
	w(vt, "aaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 9);
	w(vt, "\033[2;1Hx\033[2K\033[2;5Hy");
	CHECK(vt->pri[0]->wrap == 9);
	vt_free(vt);
	/* J6. The same with a join after the last column. A line editor erases the
	 * next row and writes it again. */
	vt = mk(10, 4, 10);
	w(vt, "abcdefghijk\r\033[Kxyz");
	CHECK(vt->pri[0]->wrap == 10);
	vt_free(vt);
	/* R5. The same with a join that a wider window left, in the newest line of
	 * the history. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 1) && vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "xyz");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);
	/* There too, with the join after the last column. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijk");
	CHECK(vt_resize(vt, 10, 1) && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "\r\033[Kxyz");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);
	/* The first row of the alternate screen does not follow the history. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 1));
	w(vt, "\033[?47hxyz");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "\033[?47l");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);

	/* X1, J6, for the alternate screen. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47haaaaaaaaa\xe6\xbc\xa2\033[2;1Hx");
	CHECK(vt->alt[0]->wrap == 9);
	vt_free(vt);
	/* R3, I2. A wider window pads its rows with default blanks. The join stays
	 * with those behind it, also if the cell that a wide character did not fit
	 * into was erased in a color. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47haaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt_resize(vt, 20, 4) && vt->alt[0]->wrap == 9);
	vt_free(vt);
	vt = mk(10, 4, 0);
	w(vt, "\033[?47h\033[41m\033[K\033[maaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt->alt[0]->wrap == 9 && vt->alt[0]->c[9].bg == 1);
	CHECK(vt_resize(vt, 20, 4));
	CHECK(vt->alt[0]->wrap == 9 && vt->alt[0]->c[9].bg == 1 &&
	      vt->alt[0]->c[10].bg == COL_DEFAULT_BG);
	vt_free(vt);

	/* I2, I3. fuzz_broken() checks them after every piece of output and every
	 * resize. */
	static const char *const frags[] = {
		"\r", "\n", "\r\n", "\b", "abc", " ", "x", "xxxxxxxxxxxxxxxxxxxx", "  ",
		"\xe6\xbc\xa2", "\xe6\xbc\xa2\xe5\xad\x97", "\xf0\x9f\x99\x82", "\xe6\xbc\xa2",
		"\033[K", "\033[1K", "\033[2K", "\033[J", "\033[1J", "\033[2J", "\033[3J",
		"\033[H", "\033[2;3H", "\033[1;2H", "\033[2;1H", "\033[3;1H", "\033[3G", "\033[40G",
		"\033[99999C", "\033[D", "\033[C", "\033[A", "\033[B", "\033[G",
		"\033[P", "\033[@", "\033[X", "\033[2P", "\033[2@", "\033[2X", "\033[99P", "\033[99@",
		"\033[99X", "\033[9b", "\033[4h", "\033[4l", "\033[?7l", "\033[?7h",
		"\033[41m", "\033[44m", "\033[49m", "\033[0m", "\033[7m",
		"\033[?1049h", "\033[?1049l", "\033[?47h", "\033[?47l",
		"\0337", "\0338", "\033D", "\033E", "\033c",
		"\033[L", "\033[M", "\033[2L", "\033[2M", "\033[S", "\033[T", "\033[3S", "\033[3T",
		"\033M", "\033M", "\033[2;4r", "\033[1;2r", "\033[3;99r", "\033[r", "\033[99;1H",
	};
	long short_joins = 0, glyph_joins = 0, cleared = 0;
	int broken = 0; /* only failures of these rounds count */
	for (long round = 0; round < 4000 && !broken; round++) {
		fuzz_state = (unsigned long long)(round + 1) * 0x9E3779B97F4A7C15ULL + 1;
		for (int i = 0; i < 5; i++)
			fuzz_rand();
		int cols = 2 + (int)(fuzz_rand() % 24), rows = 1 + (int)(fuzz_rand() % 7);
		vt = mk(cols, rows, (int)(fuzz_rand() % 12));
		const char *why = NULL;
		for (int op = 0; op < 60 && !why; op++) {
			int before = 0, after = 0;
			for (int y = 0; y + 1 < vt->rows; y++)
				before += vt->pri[y]->wrap && vt->pri[y]->wrap < vt->cols;
			if (fuzz_rand() % 6 == 0) {
				cols = 1 + (int)(fuzz_rand() % 30);
				rows = 1 + (int)(fuzz_rand() % 8);
				if (getenv("VT_TEST_ROUND") && atol(getenv("VT_TEST_ROUND")) == round)
					fprintf(stderr, "r %d %d\n", cols, rows);
				if (!vt_resize(vt, cols, rows))
					why = "out of memory";
			} else {
				for (int k = 1 + (int)(fuzz_rand() % 5); k > 0; k--) {
					const char *f = frags[fuzz_rand() % (sizeof frags / sizeof *frags)];
					if (getenv("VT_TEST_ROUND") && atol(getenv("VT_TEST_ROUND")) == round) {
						fprintf(stderr, "w ");
						for (const char *q = f; *q; q++)
							fprintf(stderr, "%02x", (unsigned char)*q);
						fprintf(stderr, "\n");
					}
					w(vt, f);
				}
				for (int y = 0; y + 1 < vt->rows; y++)
					after += vt->pri[y]->wrap && vt->pri[y]->wrap < vt->cols;
				cleared += after < before;
			}
			for (int y = 0; y + 1 < vt->rows; y++) {
				int j = vt->pri[y]->wrap;
				short_joins += j && j < vt->cols - 1;
				glyph_joins += j && j == vt->cols - 1;
			}
			if (!why)
				why = fuzz_broken(vt);
		}
		checks++;
		if (why) {
			failures++;
			broken++;
			fprintf(stderr, "%s:%d: FAIL: joins, round %ld: %s\n", __FILE__, __LINE__, round, why);
		}
		vt_free(vt);
	}
	/* The cases must have come often enough, if all rounds ran. */
	CHECK(broken || (short_joins > 1000 && glyph_joins > 1000 && cleared > 500));
	if (getenv("VT_TEST_STATS"))
		fprintf(stderr, "joins: %ld short, %ld before a glyph, %ld times fewer\n", short_joins,
			glyph_joins, cleared);
}


/* J1, J5. A row only goes on in the row that followed it before. Each case has a
 * line over two rows of ten columns, "abcdefghij" and "KLM", and moves them in some
 * way. Then it gives the row that the first half is in, and whether it still goes
 * on. */
static void test_rows_move(void)
{
	struct vt *vt;
	static const struct { const char *seq; int y, wraps; } move[] = {
		/* in rows 2 and 3 of six, with "xyz" below */
		{ "", 1, 10 },
		{ "\033[3;1H\033[M", 1, 0 },             /* DL removes KLM, and xyz does not follow */
		{ "\033[3;1H\033[L", 1, 0 },             /* IL between the two */
		{ "\033[2;1H\033[L", 2, 10 },            /* above both, so they move together */
		{ "\033[1;1H\033[M", 0, 10 },
		{ "\033[1;1H\033[4L", 5, 0 },            /* KLM falls off the screen */
		{ "\033[T", 2, 10 },                     /* SD */
		{ "\033[4T", 5, 0 },
		{ "\033[S", 0, 10 },                     /* SU */
		{ "\033[H\033M", 2, 10 },                /* RI in the first row */
		{ "\033[6;1H\n", 0, 10 },                /* LF in the last row */
		/* A region with both halves: they move together. */
		{ "\033[1;5r\033[5;1H\n", 0, 10 },
		{ "\033[2;5r\033[2;1H\033M", 2, 10 },
		{ "\033[1;3r\033[S", 0, 10 },
		/* A region that begins with KLM pushes it out. */
		{ "\033[3;5r\033[5;1H\n", 1, 0 },
		{ "\033[3;5r\033[S", 1, 0 },
		{ "\033[3;5r\033[3;1H\033M", 1, 0 },     /* or away from its row */
		{ "\033[3;5r\033[T", 1, 0 },
		/* A region that ends with the first half: KLM stays below it. */
		{ "\033[1;2r\033[2;1H\n", 0, 0 },
		{ "\033[1;2r\033[S", 0, 0 },
		{ "\033[1;2r\033[1;1H\033[M", 0, 0 },
		{ "\033[1;2r\033[2;1H\033D", 0, 0 },    /* IND and NEL are as LF */
		{ "\033[1;2r\033[2;1H\033E", 0, 0 },
		/* A region of just the two: SD pushes out KLM, and xyz follows. */
		{ "\033[2;3r\033[T", 2, 0 },
		{ "\033[2;3r\033[2;1H\033[L", 2, 0 },
	};
	for (size_t i = 0; i < sizeof move / sizeof *move; i++) {
		for (int alt = 0; alt < 2; alt++) {
			vt = mk(10, 6, 10);
			w(vt, alt ? "\033[?47h" : "");
			w(vt, "top\r\nabcdefghijKLM\r\nxyz");
			bool ok = vt->line[1]->wrap == 10;
			w(vt, move[i].seq);
			checks++;
			struct row *l = vt->line[move[i].y];
			bool there = !strcmp(row(vt, move[i].y), "abcdefghij");
			if (!ok || !there || l->wrap != move[i].wraps || fuzz_broken(vt)) {
				failures++;
				fprintf(stderr, "%s:%d: FAIL: rows move, case %zu%s: row \"%s\" wrap %d, expected %d\n",
					__FILE__, __LINE__, i, alt ? " (alternate screen)" : "", row(vt, move[i].y),
					l->wrap, move[i].wraps);
			}
			vt_free(vt);
		}
	}

	/* R1. In the history, at another width, the rows are laid out as what they
	 * were: one line, or two. */
	vt = mk(10, 4, 10);
	w(vt, "abcdefghijKLM\r\nxyz\033[2;1H\033[M");
	CHECK(vt_resize(vt, 20, 1));
	CHECK_STR(hist_line(vt, 1), "abcdefghij");
	CHECK_STR(row(vt, 0), "xyz");
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[2;4rabcdefghijKLM\r\nxyz\033[4;1H\n");
	CHECK(vt_resize(vt, 20, 1));
	CHECK_STR(hist_line(vt, 3), "abcdefghij");
	CHECK_STR(hist_line(vt, 2), "xyz");
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[1;3r\033[2;1HabcdefghijKLM\n");
	CHECK(vt_resize(vt, 20, 1));
	CHECK_STR(hist_line(vt, 1), "abcdefghijKLM");
	CHECK(!vt_abs_wraps(vt, vt->scrolled - 1));
	vt_free(vt);
	/* A region below the first row, with the line in it. */
	vt = mk(10, 6, 10);
	w(vt, "top\033[2;6r\033[3;1HabcdefghijKLM\033[6;1H\n");
	CHECK_STR(row(vt, 1), "abcdefghij");
	CHECK(vt->pri[1]->wrap == 10 && vt->pri[0]->wrap == 0);
	vt_free(vt);

	/* The newest line of the history is the row before the first. Rows that
	 * scroll into the history still follow it, but a new first row does not. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijKLM\r\nx");
	CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "\033[S");
	CHECK(vt->hist_count == 2 && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);
	static const char *const first[] = { "\033[T", "\033[H\033M", "\033[H\033[L" };
	for (size_t i = 0; i < sizeof first / sizeof *first; i++) {
		vt = mk(10, 2, 5);
		w(vt, "abcdefghijKLM\r\nx");
		w(vt, first[i]);
		CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 0);
		CHECK_STR(row(vt, 1), "KLM");
		vt_free(vt);
	}
	/* Behind the alternate screen, the main one does not change. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijKLM\r\nx\033[?47h\033[T");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);

	/* put() has just wrapped, and that scrolls. The line goes on in the new row:
	 * in a region as in the last row of the screen, with a wide character that
	 * did not fit, and if its first row went into the history. */
	vt = mk(10, 2, 5);
	w(vt, "\r\nabcdefghijKLM");
	CHECK(vt->pri[0]->wrap == 10);
	CHECK_STR(row(vt, 1), "KLM");
	vt_free(vt);
	vt = mk(10, 4, 5);
	w(vt, "\033[2;3r\033[3;1Haaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt->pri[1]->wrap == 9 && vt->pri[2]->c[0].cp == 0x6f22);
	vt_free(vt);
	vt = mk(10, 1, 5);
	w(vt, "abcdefghijKLM");
	CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);
	/* A line feed there is no wrap, so the row above the new one ends its line.
	 * It went on in the row below the region before. */
	vt = mk(10, 4, 5);
	w(vt, "\033[2;1HabcdefghijKLM\033[1;2r\033[2;1H\n");
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 2), "KLM");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);

	/* J1. Below a region, the cursor stays in the last row of the screen, and
	 * the text goes on over the same row. So that row goes on nowhere. One row
	 * higher, there is a next row. */
	vt = mk(10, 4, 5);
	w(vt, "\033[1;2r\033[4;1HabcdefghijKLM");
	CHECK_STR(row(vt, 3), "KLMdefghij");
	CHECK(vt->pri[3]->wrap == 0);
	vt_free(vt);
	vt = mk(10, 4, 5);
	w(vt, "\033[1;2r\033[4;1Haaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt->pri[3]->wrap == 0 && vt->pri[3]->c[0].cp == 0x6f22);
	vt_free(vt);
	vt = mk(10, 4, 5);
	w(vt, "\033[1;2r\033[3;1HabcdefghijKLM");
	CHECK(vt->pri[2]->wrap == 10);
	CHECK_STR(row(vt, 3), "KLM");
	vt_free(vt);
}


/* Returns a row of the main screen, shown or not. */
static const char *pri_row(struct vt *vt, int r)
{
	struct row **shown = vt->line;
	vt->line = vt->pri;
	const char *s = row(vt, r);
	vt->line = shown;
	return s;
}

/* RESIZE.md 2.6, V1 to V5. Each case has the rows "r1" to "r5" on six rows, the row
 * of the cursor, and the new height. Then come the first row shown, how many rows
 * went into the history, and the cursor's row. */
static void test_height(void)
{
	struct vt *vt;
	static const struct { int cy, rows; const char *first; int hist, y; } h[] = {
		{ 1, 3, "r2", 1, 0 },    /* the end does not fit */
		{ 4, 3, "r3", 2, 2 },    /* the cursor is in the last row of text */
		{ 2, 3, "r3", 2, 0 },
		{ 3, 3, "r3", 2, 1 },    /* the end fits before the cursor's row comes first */
		{ 0, 3, "r1", 0, 0 },    /* nothing above the cursor can go */
		{ 0, 5, "r1", 0, 0 },    /* the end fits */
		{ 1, 4, "r2", 1, 0 },
		{ 2, 4, "r2", 1, 1 },
		{ 5, 3, "r4", 3, 2 },    /* the cursor is below the text, and is the end */
		{ 5, 1, "", 5, 0 },
		{ 1, 1, "r2", 1, 0 },
		{ 1, 9, "r1", 0, 1 },    /* taller, and nothing to take back */
	};
	for (size_t i = 0; i < sizeof h / sizeof *h; i++) {
		for (int alt = 0; alt < 2; alt++) {
			char s[32];
			vt = mk(10, 6, 10);
			w(vt, "r1\r\nr2\r\nr3\r\nr4\r\nr5");
			snprintf(s, sizeof s, "\033[%d;1H%s", h[i].cy + 1, alt ? "\033[?47h" : "");
			w(vt, s);
			bool ok = vt_resize(vt, 10, h[i].rows) && !fuzz_broken(vt);
			int y = alt ? vt->pri_y : vt->c.y;
			checks++;
			if (!ok || strcmp(pri_row(vt, 0), h[i].first) || vt->hist_count != h[i].hist || y != h[i].y) {
				failures++;
				fprintf(stderr, "%s:%d: FAIL: height, case %zu%s: first row \"%s\", %d in the history, "
					"cursor row %d\n", __FILE__, __LINE__, i, alt ? " (behind the alternate screen)" : "",
					pri_row(vt, 0), vt->hist_count, y);
			}
			vt_free(vt);
		}
	}
	/* One row is lost when the window gets shorter and taller again. Once it was
	 * two. */
	vt = mk(10, 6, 10);
	w(vt, "r1\r\nr2\r\nr3\r\nr4\r\nr5\033[2;1H");
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "r2");
	CHECK_STR(row(vt, 2), "r4");
	CHECK_STR(hist_line(vt, 1), "r1");
	CHECK(vt_resize(vt, 10, 6));
	CHECK_STR(row(vt, 0), "r1");
	CHECK_STR(row(vt, 3), "r4");
	CHECK_STR(row(vt, 4), "");
	CHECK(vt->c.y == 1 && vt->hist_count == 0);
	vt_free(vt);
	/* V2. A taller window takes back as many rows as it grew by, also above a
	 * screen that is not full. This one was cleared, and the rows from before
	 * are above its text again. */
	vt = mk(10, 4, 10);
	w(vt, "l1\r\nl2\r\nl3\r\nl4\r\nl5\r\nl6\033[H\033[2Jx");
	CHECK(vt->hist_count == 2 && vt->c.y == 0);
	CHECK(vt_resize(vt, 10, 6));
	CHECK(vt->hist_count == 0 && vt->c.y == 2);
	CHECK_STR(row(vt, 0), "l1");
	CHECK_STR(row(vt, 1), "l2");
	CHECK_STR(row(vt, 2), "x");
	vt_free(vt);
	/* A row erased in a color counts as text for the end, and so does a row that
	 * a line goes on from. */
	vt = mk(10, 6, 10);
	w(vt, "r1\r\nr2\033[5;1H\033[41m\033[K\033[m\033[3;1H");
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 2 && vt->c.y == 0);
	CHECK(vt->pri[2]->c[0].bg == 1);
	vt_free(vt);
	vt = mk(10, 6, 10);
	w(vt, "r1\r\nr2\033[4;1Habcdefghijk\r\033[K\033[2;1H");
	CHECK(vt->pri[3]->wrap == 10);
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 1 && vt->c.y == 0);
	CHECK_STR(row(vt, 2), "abcdefghij");
	/* The row that it went on in is below the screen now, so the line ends. */
	CHECK(vt->pri[2]->wrap == 0);
	vt_free(vt);
	/* The rows must be as with another width at once, which takes another path
	 * in the code. */
	for (int cy = 0; cy < 6; cy++) {
		for (int rows = 1; rows < 9; rows++) {
			char s[16];
			struct vt *a = mk(10, 6, 10), *b = mk(10, 6, 10);
			snprintf(s, sizeof s, "\033[%d;1H", cy + 1);
			w(a, "r1\r\nr2\r\nr3\r\nr4\r\nr5");
			w(b, "r1\r\nr2\r\nr3\r\nr4\r\nr5");
			w(a, s);
			w(b, s);
			CHECK(vt_resize(a, 10, rows) && vt_resize(b, 11, rows));
			bool same = a->hist_count == b->hist_count && a->c.y == b->c.y;
			for (int r = 0; same && r < rows; r++) {
				char ra[16]; /* row() has only one buffer */
				snprintf(ra, sizeof ra, "%s", row(a, r));
				same = !strcmp(ra, row(b, r));
			}
			CHECK(same);
			vt_free(a);
			vt_free(b);
		}
	}
}

/* The cells of every row begin at a multiple of 16 bytes, also after a resize. At 12
 * bytes, the 8-byte stores of fill_row() and put() crossed a cache line at every
 * fourth cell. */
static void test_row_align(void)
{
	struct vt *vt = mk(7, 3, 10);
	for (int pass = 0; pass < 2; pass++) {
		for (int r = 0; r < vt->rows; r++) {
			CHECK((uintptr_t)vt->pri[r]->c % 16 == 0);
			CHECK((uintptr_t)vt->alt[r]->c % 16 == 0);
		}
		CHECK(vt_resize(vt, 11, 4));
	}
	vt_free(vt);
}

/* S5, C2. A saved cursor that was never set is none. DECRC then goes home at any
 * size, and no resize moves the home position with the text, as if a program had
 * saved it there. */
static void test_saved_none(void)
{
	struct vt *vt;
	static const char *const lines = "1\r\n2\r\n3\r\n4\r\n5\r\n6";

	/* At another width too: the text of the first row moves, and home does not. */
	static const struct { const char *seq; bool saved; } set[] = {
		{ "", false },
		{ "\0337", true },                       /* DECSC */
		{ "\033[s", true },                      /* SCOSC */
		{ "\033[?1048h", true },
		{ "\033[?1049h\033[?1049l", true },
		{ "\033[?47h\033[?47l", false },         /* saves none */
		{ "\0337\033c", false },                 /* RIS */
		{ "\0337\033[!p", false },               /* DECSTR */
		{ "\0337\033[?47h\033[!p\033[?47l", true }, /* DECSTR only resets its own screen */
		{ "\033[?47h\0337\033[?47l", false },    /* DECSC there saves only that one */
	};
	for (size_t i = 0; i < sizeof set / sizeof *set; i++) {
		for (int height = 0; height < 2; height++) {
			vt = mk(10, 3, 10);
			w(vt, "top\r\n");
			w(vt, set[i].seq);                   /* in the second row */
			w(vt, lines);                        /* four rows into the history */
			bool ok = vt->pri_saved == set[i].saved && vt->saved_pri.y == set[i].saved;
			ok = ok && (height ? vt_resize(vt, 10, 8) : vt_resize(vt, 20, 3));
			/* A place that was saved goes with the text of its row: four
			 * rows down when a taller window brings back the history. If
			 * there is none, it is the first row at any size. */
			int y = !set[i].saved ? 0 : height ? 5 : 1;
			checks++;
			if (!ok || vt->pri_saved != set[i].saved || vt->saved_pri.x != 0 || vt->saved_pri.y != y) {
				failures++;
				fprintf(stderr, "%s:%d: FAIL: saved cursor, case %zu%s: %s, at %d,%d\n", __FILE__,
					__LINE__, i, height ? " (height)" : "", vt->pri_saved ? "saved" : "none",
					vt->saved_pri.x, vt->saved_pri.y);
			}
			w(vt, "\0338");
			checks++;
			if (vt->c.y != vt->saved_pri.y || vt->c.x != 0) {
				failures++;
				fprintf(stderr, "%s:%d: FAIL: DECRC, case %zu\n", __FILE__, __LINE__, i);
			}
			vt_free(vt);
		}
	}
	/* DECRC goes where it would on a terminal that always had this size. */
	for (int cols = 4; cols < 30; cols += 5) {
		struct vt *a = mk(10, 3, 10), *b = mk(cols, 5, 10);
		w(a, lines);
		w(b, lines);
		CHECK(vt_resize(a, cols, 5));
		w(a, "\0338x");
		w(b, "\0338x");
		CHECK(a->c.x == b->c.x && a->c.y == b->c.y && a->c.y == 0);
		char ra[32]; /* row() has only one buffer */
		snprintf(ra, sizeof ra, "%s", row(a, 0));
		CHECK_STR(ra, row(b, 0));
		vt_free(a);
		vt_free(b);
	}
	/* C2. After DECSTR none is saved, which means home without a pending wrap,
	 * at any size. So DECRC and a character write the first cell. */
	vt = mk(6, 3, 10);
	w(vt, "abcdef\033[!p");
	CHECK(vt->c.wrapnext && !vt->saved_pri.wrapnext && !vt->pri_saved);
	CHECK(vt_resize(vt, 10, 3) && !vt->saved_pri.wrapnext && vt->saved_pri.x == 0);
	CHECK(vt_resize(vt, 10, 5) && !vt->saved_pri.wrapnext);
	w(vt, "\0338X");
	CHECK_STR(row(vt, 0), "Xbcdef");
	CHECK(!vt->pri[0]->wrap && vt->c.x == 1 && vt->c.y == 0);
	vt_free(vt);
}


/* X1, V4. In a resize, the cursor's row stays on each screen, and the lines above go
 * from the main screen into the history. The view goes back to the screen. */
static void test_resize_alt_and_view(void)
{
	struct vt *vt = mk(10, 5, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\033[?1049ha\r\nb\r\nc\r\nd\r\ne");
	CHECK(vt->c.y == 4);
	vt_resize(vt, 6, 3);
	CHECK_STR(row(vt, 0), "c");
	CHECK_STR(row(vt, 2), "e");
	CHECK(vt->c.y == 2 && vt->hist_count == 2);
	w(vt, "\033[?1049l");
	CHECK_STR(row(vt, 0), "3");
	CHECK_STR(row(vt, 2), "5");
	CHECK(vt->c.y == 2 && vt->c.x == 1);
	/* The view was scrolled back. */
	vt_scroll_view(vt, 2);
	CHECK(vt->view == 2);
	vt_resize(vt, 8, 3);
	CHECK(vt->view == 0);
	CHECK_STR(row(vt, 2), "5");
	vt_free(vt);
}

/* SGR 22 also ends dim. 4:0 ends the underline, and 4:3 begins one. Blink (5 and 25)
 * changes nothing. Sub-parameters that mwt does not know are skipped, and not read
 * as the next parameters. */
static void test_sgr_details(void)
{
	struct vt *vt = mk(20, 2, 0);
	w(vt, "\033[1;2ma\033[22mb\033[4mc\033[4:0md\033[4:3me\033[m"
	      "\033[5mf\033[25mg\033[m\033[1:2:3;31mh\033[m\033[73:2:3mi");
	struct cell *l = vt->pri[0]->c;
	CHECK((l[0].attr & ATTR_DIM) && !(l[1].attr & (ATTR_BOLD | ATTR_DIM)));
	CHECK((l[2].attr & ATTR_UNDERLINE) && !(l[3].attr & ATTR_UNDERLINE));
	CHECK(l[4].attr & ATTR_UNDERLINE);
	CHECK(l[5].cp == 'f' && l[5].attr == ATTR_TEXT && l[6].cp == 'g' && l[6].attr == ATTR_TEXT);
	CHECK((l[7].attr & ATTR_BOLD) && !(l[7].attr & (ATTR_DIM | ATTR_ITALIC)) && l[7].fg == 1);
	CHECK(!(l[8].attr & (ATTR_DIM | ATTR_ITALIC)));
	vt_free(vt);
}

/* CNL and CPL stop at the region's edge from within it. Mode 1048 saves and restores
 * the cursor. DECRQM tells origin mode (6). */
static void test_cnl_cpl_1048_decom(void)
{
	struct vt *vt = mk(10, 8, 0);
	w(vt, "\033[3;6r\033[4;5H\033[9E");
	CHECK(vt->c.y == 5 && vt->c.x == 0);
	w(vt, "\033[4;5H\033[9F");
	CHECK(vt->c.y == 2 && vt->c.x == 0);
	/* From outside the region, they stop at the edge of the screen. */
	w(vt, "\033[8;5H\033[2F");
	CHECK(vt->c.y == 5);
	w(vt, "\033[1;5H\033[1F");
	CHECK(vt->c.y == 0);
	w(vt, "\033[r\033[2;3H\033[?1048h\033[6;7H\033[?1048l");
	CHECK(vt->c.y == 1 && vt->c.x == 2);
	replybuf[0] = 0;
	w(vt, "\033[?6$p\033[?6h\033[?6$p\033[?6l");
	CHECK_STR(replybuf, "\033[?6;2$y\033[?6;1$y");
	vt_free(vt);
}

/* Before the oldest line of the history and after the last of the screen, there is
 * no line, and the length is 0. */
static void test_abs_line_range(void)
{
	struct vt *vt = mk(10, 3, 2);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6"); /* 3 lines gone, 2 kept */
	int len = 99;
	int64_t first = vt_abs_first(vt), last = (int64_t)vt->scrolled + vt->rows - 1;
	CHECK(vt->hist_count == 2);
	CHECK(vt_abs_line(vt, first, &len) && len > 0);
	CHECK(!vt_abs_line(vt, first - 1, &len) && len == 0);
	len = 99;
	CHECK(vt_abs_line(vt, last, &len) && len == 10);
	CHECK(!vt_abs_line(vt, last + 1, &len) && len == 0);
	len = 99;
	CHECK(!vt_abs_line(vt, INT64_MIN / 2, &len) && len == 0);
	vt_free(vt);
}

static void test_alloc_failures(void)
{
	/* VT34. If any allocation fails, vt_new() returns NULL and leaks nothing. */
	for (long n = 0;; n++) {
		injected = false;
		countdown = n;
		struct vt *vt = vt_new(20, 5, 10, NULL);
		countdown = -1;
		if (!injected) {
			CHECK(vt != NULL);
			vt_free(vt);
			break;
		}
		CHECK(vt == NULL);
	}
	/* If vt_resize() fails, the terminal is as before, and works on. */
	int fails = 0;
	for (long n = 0;; n++) {
		struct vt *vt = mk(10, 4, 10);
		w(vt, "1\r\n2\r\n3\r\nabc");
		injected = false;
		countdown = n;
		bool ok = vt_resize(vt, 30, 2);
		countdown = -1;
		if (ok) { /* only if nothing failed (A6) */
			CHECK(!injected && vt->cols == 30 && vt->rows == 2 && vt->c.y == 1);
			CHECK_STR(row(vt, 1), "abc");
		} else {
			fails++;
			CHECK(vt->cols == 10 && vt->rows == 4 && vt->hist_count == 0);
			CHECK(vt->c.x == 3 && vt->c.y == 3);
			CHECK_STR(row(vt, 0), "1");
			CHECK_STR(row(vt, 3), "abc");
			w(vt, "\r\nmore");
			CHECK_STR(row(vt, 3), "more");
			CHECK(vt->hist_count == 1);
		}
		vt_free(vt);
		if (!injected)
			break;
	}
	CHECK(fails > 0);
	/* A6. A shorter window moves rows into the history, and one of them goes on.
	 * After a failure the state is as before, and otherwise as after a resize
	 * that had the memory. The cells of the history count too: they were once
	 * allocated when it was too late to fail. */
	static const char *const shorter[] = { "1\r\n2\r\n3\r\nabc",
					       "0123456789abcdefghijKL\r\nx\r\nyz" };
	for (int k = 0; k < 2; k++) {
		fails = 0;
		for (long n = 0;; n++) {
			struct vt *vt = mk(10, 4, 10), *was = mk(10, 4, 10), *want = mk(10, 4, 10);
			w(vt, shorter[k]);
			w(was, shorter[k]);
			w(want, shorter[k]);
			CHECK(vt_resize(want, 10, 2));
			injected = false;
			countdown = n;
			bool ok = vt_resize(vt, 10, 2);
			countdown = -1;
			const char *why = ok ? same_state(vt, want) : same_state(vt, was);
			CHECK(!why && ok != injected);
			if (why)
				fprintf(stderr, "  shorter %d, allocation %ld failed: %s\n", k, n, why);
			fails += !ok;
			bool done = !injected;
			vt_free(vt);
			vt_free(was);
			vt_free(want);
			if (done)
				break;
		}
		CHECK(fails > 0);
	}
	/* Behind the alternate screen, the main one keeps the cursor's row and its
	 * saved cursor. */
	fails = 0;
	for (long n = 0;; n++) {
		struct vt *vt = mk(10, 6, 10);
		w(vt, "1\r\n2\r\n3\0337\r\n4\r\n5\r\n6\033[?47h\033[2;3H");
		injected = false;
		countdown = n;
		bool ok = vt_resize(vt, 10, 3);
		countdown = -1;
		if (ok) {
			CHECK(vt->rows == 3 && vt->pri_y == 2 && vt->saved_pri.y == 0);
		} else {
			fails++;
			CHECK(vt->rows == 6 && vt->pri_y == 5 && vt->saved_pri.y == 2);
			CHECK(vt->c.y == 1 && vt->c.x == 2 && vt->hist_count == 0);
		}
		vt_free(vt);
		if (!injected)
			break;
	}
	CHECK(fails > 0);
	/* A taller window: if it fails, the history keeps its lines. */
	fails = 0;
	for (long n = 0;; n++) {
		struct vt *vt = mk(10, 2, 10);
		w(vt, "1\r\n2\r\n3\r\nabc");
		injected = false;
		countdown = n;
		bool ok = vt_resize(vt, 10, 4);
		countdown = -1;
		if (ok) {
			CHECK(vt->rows == 4 && vt->c.y == 3 && vt->hist_count == 0);
			CHECK_STR(row(vt, 0), "1");
			CHECK_STR(row(vt, 3), "abc");
		} else {
			fails++;
			CHECK(vt->rows == 2 && vt->hist_count == 2 && vt->scrolled == 2);
			CHECK(vt->c.x == 3 && vt->c.y == 1);
			CHECK_STR(hist_line(vt, 1), "2");
			CHECK_STR(row(vt, 0), "3");
			CHECK_STR(row(vt, 1), "abc");
		}
		vt_free(vt);
		if (!injected)
			break;
	}
	CHECK(fails > 0);
	/* A6. Another width also lays out the history: on the main screen, behind
	 * the alternate one, and without a history. */
	static const struct { const char *out; int hist; } wider[] = {
		{ "0123456789abcdefghijKLM\r\nxy", 10 },
		{ "0123456789abcdefghijKLM\r\nxy\033[?1049h\033[HALT", 10 },
		{ "0123456789abcdefghijKLM\r\nxy", 0 },
		/* with a prompt, above which the row is laid out too (P3) */
		{ "0123456789abcdefghijKLM\r\nxyz\r\n\033]133;A\007$ ", 10 },
	};
	for (size_t k = 0; k < sizeof wider / sizeof *wider; k++) {
		fails = 0;
		for (long n = 0;; n++) {
			int h = wider[k].hist;
			struct vt *vt = mk(10, 2, h), *was = mk(10, 2, h), *want = mk(10, 2, h);
			w(vt, wider[k].out);
			w(was, wider[k].out);
			w(want, wider[k].out);
			CHECK(vt_resize(want, 5, 3));
			injected = false;
			countdown = n;
			bool ok = vt_resize(vt, 5, 3);
			countdown = -1;
			const char *why = ok ? same_state(vt, want) : same_state(vt, was);
			CHECK(!why && ok != injected);
			if (why)
				fprintf(stderr, "  another width %zu, allocation %ld failed: %s\n", k, n,
					why);
			fails += !ok;
			bool done = !injected;
			vt_free(vt);
			vt_free(was);
			vt_free(want);
			if (done)
				break;
		}
		CHECK(fails > 3);
	}
	{ /* what the resize with memory must give (R1, R5, V2) */
		struct vt *vt = mk(10, 2, 10);
		w(vt, "0123456789abcdefghijKLM\r\nxy");
		CHECK(vt_resize(vt, 5, 3) && vt->hist_count == 1 && vt->scrolled == 1);
		CHECK(vt->c.x == 2 && vt->c.y == 2);
		CHECK_STR(hist_line(vt, 1), "01234");
		CHECK(!vt_abs_wraps(vt, 0) && !vt->pri[0]->wrap);
		CHECK_STR(row(vt, 0), "abcde");
		CHECK_STR(row(vt, 1), "KLM");
		CHECK_STR(row(vt, 2), "xy");
		vt_free(vt);
	}
	/* Without memory for it, a line goes into the history empty. It counts all
	 * the same, so the lines after it keep their numbers. */
	{
		struct vt *vt = mk(10, 3, 10);
		w(vt, "a\r\nb\r\nc");
		injected = false;
		countdown = 0;
		w(vt, "\r\nd");
		countdown = -1;
		CHECK(injected);
		CHECK(vt->scrolled == 1 && vt->hist_count == 1);
		int len;
		vt_abs_line(vt, 0, &len);
		CHECK(len == 0);
		const struct cell *l = vt_abs_line(vt, 1, &len);
		CHECK(l && len == 10 && l[0].cp == 'b');
		w(vt, "\r\ne");
		l = vt_abs_line(vt, 1, &len);
		CHECK(l && len == 1 && l[0].cp == 'b');
		vt_free(vt);
	}
	/* If that line wrapped, it does not go on: it has no cells before a wrap. */
	{
		struct vt *vt = mk(10, 3, 10);
		w(vt, "0123456789ab\r\nc");
		injected = false;
		countdown = 0;
		w(vt, "\r\nd");
		countdown = -1;
		CHECK(injected && vt->hist_count == 1);
		int len;
		vt_abs_line(vt, 0, &len);
		CHECK(len == 0 && vt_abs_wraps(vt, 0) == 0);
		vt_free(vt);
	}
	/* Sizes are clamped, and the largest grid works. */
	struct vt *vt = mk(INT_MAX, INT_MAX, 0);
	CHECK(vt && vt->cols == VT_MAX_COLS && vt->rows == VT_MAX_ROWS);
	w(vt, "\033[2048;4096Hz");
	CHECK(vt->pri[VT_MAX_ROWS - 1]->c[VT_MAX_COLS - 1].cp == 'z');
	CHECK(vt_resize(vt, -5, INT_MIN) && vt->cols == 1 && vt->rows == 1);
	vt_free(vt);
}

/* H5. A region that begins in the first row of the main screen scrolls into the
 * history. The lines below it get new numbers, and the callback tells from which
 * line on, and by how many. It does not come for the whole screen, for a region
 * further down, on the alternate screen, or without a history. */
static void test_renumber(void)
{
	struct vt *vt = mk(10, 6, 20);
	w(vt, "a\r\nb\r\nc\r\nd\r\ne\r\nf\033[1;4r\033[4;1H");
	uint64_t s0 = vt->scrolled;
	w(vt, "\n");
	CHECK(vt->scrolled == s0 + 1 && renum_calls == 1 && renum_rows == 1);
	CHECK(renum_from == (int64_t)s0 + 4); /* row 4, below the region, in the old numbers */
	/* e is still in row 4, and the number of its line is one more. */
	int len;
	const struct cell *l = vt_abs_line(vt, (int64_t)s0 + 5, &len);
	CHECK(l && len >= 1 && l[0].cp == 'e');
	w(vt, "\033[3S");
	CHECK(renum_calls == 2 && renum_rows == 4 && renum_from == (int64_t)s0 + 1 + 4);
	/* The whole screen: every line keeps its number. */
	w(vt, "\033[r\033[6;1H\n");
	CHECK(renum_calls == 2);
	/* A region further down. */
	w(vt, "\033[2;4r\033[4;1H\n");
	CHECK(renum_calls == 2);
	/* The alternate screen. */
	w(vt, "\033[r\033[?1049h\033[1;4r\033[4;1H\n\033[?1049l");
	CHECK(renum_calls == 2);
	vt_free(vt);

	/* Each scroll is told by itself, with the line numbers of that moment. */
	vt = mk(10, 6, 200);
	w(vt, "\033[1;4r\033[4;1H");
	s0 = vt->scrolled;
	char lfs[101];
	memset(lfs, '\n', 100);
	lfs[100] = 0;
	w(vt, lfs);
	CHECK(renum_calls == 100 && renum_rows == 100 && renum_from == (int64_t)s0 + 99 + 4);
	w(vt, "\n");
	CHECK(renum_calls == 101 && renum_rows == 101 && renum_from == (int64_t)s0 + 100 + 4);
	w(vt, "\n\n\033[1;3r\033[3;1H\n\n");
	CHECK(renum_calls == 105 && renum_rows == 105 && renum_from == (int64_t)s0 + 104 + 3);
	vt_free(vt);
	vt = mk(10, 6, 0); /* without a history, the numbers do not count on */
	w(vt, "\033[1;4r\033[4;1H\n");
	CHECK(renum_calls == 0);
	vt_free(vt);
}

/* ---- RULES.md 2.9: the VT core's rules, each as it says ------------------- */

static int bells;
static void on_bell(void *ud) { (void)ud; bells++; }

static struct vt *mkb(int cols, int rows, int hist)
{
	struct vt *vt = mk(cols, rows, hist);
	vt->cb.bell = on_bell;
	bells = 0;
	return vt;
}

static const struct cell *at(struct vt *vt, int y, int x)
{
	return &vt->line[y]->c[x];
}

/* VT3, over several calls. A byte that cuts a sequence short is read anew. */
static void test_vt3_utf8(void)
{
	static const struct { const char *in; const char *want; } cases[] = {
		{ "\x80", "\xef\xbf\xbd" },
		{ "\xc0\x80", "\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xc1\xbf", "\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xf5\x80", "\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xff", "\xef\xbf\xbd" },
		/* With its last bits and what follows, this would be U+5F600. */
		{ "\xf9\x9f\x98\x80", "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xe2\x82" "A", "\xef\xbf\xbd" "A" },            /* the A is read anew */
		{ "\xe0\x80\x9b" "[2J", "\xef\xbf\xbd[2J" },        /* an overlong ESC is no ESC */
		{ "\xed\xa0\x80", "\xef\xbf\xbd" },                 /* a surrogate */
		{ "\xf4\x90\x80\x80", "\xef\xbf\xbd" },             /* past U+10FFFF */
		{ "\xf4\x8f\xbf\xbf", "\xf4\x8f\xbf\xbf" },          /* U+10FFFF itself */
		{ "\xed\xbf\xbf", "\xef\xbf\xbd" },                 /* the last surrogate */
		{ "\xee\x80\x80", "\xee\x80\x80" },                 /* the first after them */
		{ "\xe0\x9f\xbf", "\xef\xbf\xbd" },                 /* U+07FF, overlong */
		{ "\xe0\xa0\x80", "\xe0\xa0\x80" },                 /* U+0800, the first of three bytes */
		{ "\xf0\x8f\xbf\xbf", "\xef\xbf\xbd" },             /* U+FFFF, overlong */
		{ "\xf0\x90\x80\x80", "\xf0\x90\x80\x80" },          /* U+10000, the first of four */
		{ "a\xc3\xa4" "b", "a\xc3\xa4" "b" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(20, 2, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
		/* Behind a whole character, which begins a run of them. */
		char in[16], want[24];
		snprintf(in, sizeof in, "\xc3\xa9%s", cases[i].in);
		snprintf(want, sizeof want, "\xc3\xa9%s", cases[i].want);
		vt = mk(20, 2, 0);
		w(vt, in);
		CHECK_STR(row(vt, 0), want);
		vt_free(vt);
		/* One byte at a time, as whole characters are read elsewhere in
		 * vt.c. */
		vt = mk(20, 2, 0);
		for (const char *s = cases[i].in; *s; s++)
			vt_write(vt, s, 1);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
	/* Each character split over two calls, in every place. */
	static const char *const chars[] = { "\xc3\xa4", "\xe4\xb8\xad", "\xf0\x9f\x98\x80" };
	for (size_t c = 0; c < 3; c++) {
		size_t n = strlen(chars[c]);
		for (size_t cut = 1; cut < n; cut++) {
			struct vt *vt = mk(10, 2, 0);
			vt_write(vt, chars[c], cut);
			vt_write(vt, chars[c] + cut, n - cut);
			CHECK_STR(row(vt, 0), chars[c]);
			vt_free(vt);
		}
	}
}

/* VT4. U+009B is no CSI. */
static void test_vt4_ground(void)
{
	struct vt *vt = mk(10, 2, 0);
	w(vt, "a\x7f" "b\xc2\x9b" "2Jc\xc2\x85" "d\xc2\x90" "e");
	CHECK_STR(row(vt, 0), "ab2Jcde");
	CHECK(vt->c.x == 7 && vt->c.y == 0);
	w(vt, "\r\xc2\x80" "x\xc2\x9f" "y\xc2\xa0z"); /* the first and the last C1, and U+00A0 */
	CHECK_STR(row(vt, 0), "xy\xc2\xa0zcde");
	vt_free(vt);
}

/* VT5 */
static void test_vt5_controls(void)
{
	struct vt *vt = mkb(10, 4, 0);
	w(vt, "a\a\a");
	CHECK(bells == 2);
	w(vt, "\r\b\b");
	CHECK(vt->c.x == 0);
	w(vt, "\033[1;5H\b");
	CHECK(vt->c.x == 3);
	w(vt, "\033[1;3H\nx\vy\fz");
	CHECK_STR(row(vt, 1), "  x");
	CHECK_STR(row(vt, 2), "   y");
	CHECK_STR(row(vt, 3), "    z");
	w(vt, "\r");
	CHECK(vt->c.x == 0 && vt->c.y == 3);
	w(vt, "\033)0\x0eq\x0fq");
	CHECK(at(vt, 3, 0)->cp == 0x2500 && at(vt, 3, 1)->cp == 'q');
	/* NUL, ENQ and the others do nothing, and nothing is answered. */
	replybuf[0] = 0;
	w(vt, "\033[1;1H\033[2K");
	for (int c = 0; c < 0x20; c++)
		if (c < 7 || (c > 0x0f && c != 0x18 && c != 0x1a && c != 0x1b)) {
			char s[2] = { (char)c, 0 };
			vt_write(vt, s, 1);
		}
	CHECK(vt->c.x == 0 && vt->c.y == 0);
	CHECK_STR(row(vt, 0), "");
	CHECK_STR(replybuf, "");
	vt_free(vt);
}

/* VT6 */
static void test_vt6_esc_can_sub(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033]2;T\033[1m");
	CHECK_STR(titlebuf, "T");
	CHECK(vt->c.tmpl.attr & ATTR_BOLD);
	w(vt, "\033[m\033[2\033[3Cx");
	CHECK_STR(row(vt, 0), "   x");
	titlebuf[0] = 0;
	w(vt, "\033]2;U\x18\033]2;V\x1a");
	CHECK_STR(titlebuf, "");
	w(vt, "\r\n\033[2\x18J\033[1\x1a" "C");
	CHECK_STR(row(vt, 1), "JC");
	w(vt, "\033P\x18" "d\033X\x1a" "e");
	CHECK_STR(row(vt, 1), "JCde");
	w(vt, "\x18\x1a");
	CHECK(vt->c.x == 4);
	vt_free(vt);
}

/* VT7 */
static void test_vt7_syntax(void)
{
	struct vt *vt = mkb(10, 3, 0);
	w(vt, "\033[5?C");              /* a marker after a parameter */
	CHECK(vt->c.x == 0);
	w(vt, "\033[ 5q");              /* a parameter after an intermediate */
	CHECK(vt->cursor_style == CURSOR_BLOCK);
	w(vt, "\033[5 q");
	CHECK(vt->cursor_style == CURSOR_BAR);
	w(vt, "\033[1\xc3\xa4m");       /* ends it, and is not printed */
	CHECK_STR(row(vt, 0), "m");
	CHECK(!(at(vt, 0, 0)->attr & ATTR_BOLD));
	w(vt, "\033\xc3\xa4x\033(\xc3\xa4y");
	CHECK_STR(row(vt, 0), "mxy");
	/* U+0080 is the first character beyond ASCII. It comes in each part of a
	 * sequence. */
	static const char *const cut[] = {
		"\033\xc2\x80", "\033(\xc2\x80", "\033[\xc2\x80", "\033[1\xc2\x80", "\033[1 \xc2\x80",
		"\033[ 5\xc2\x80",
	};
	for (size_t i = 0; i < sizeof cut / sizeof *cut; i++) {
		struct vt *v = mk(10, 3, 0);
		w(v, cut[i]);
		w(v, "m");
		CHECK_STR(row(v, 0), "m");
		vt_free(v);
	}
	w(vt, "\r\033[1\x7f" "C\033\x7f" "D");  /* DEL is ignored */
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[1;1H\033[2Kab\033[\r3Cx");   /* a control acts, and the sequence goes on */
	CHECK_STR(row(vt, 0), "ab x");
	w(vt, "\033[\a1\aC\033(\a0q");
	CHECK(bells == 3 && vt->c.x == 6 && at(vt, 0, 5)->cp == 0x2500);
	/* Also in a sequence that is to do nothing. */
	w(vt, "\033(B\033[1;1H\033[2Kab\033[ 5\bq\033[5?\bCx");
	CHECK_STR(row(vt, 0), "xb");
	CHECK(vt->c.x == 1 && vt->cursor_style == CURSOR_BAR);
	vt_free(vt);
}

/* VT8 */
static void test_vt8_params(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[?99999999999999999999$p");
	CHECK_STR(replybuf, "\033[?65535;0$y");
	w(vt, "\033[99999999999999999999C");
	CHECK(vt->c.x == 9);
	/* 24 are read, and the rest is dropped. The sequence acts. */
	char s[128] = "\033[";
	for (int i = 0; i < 23; i++)
		strcat(s, "0;");
	strcat(s, "1;4m");
	w(vt, s);
	CHECK(vt->c.tmpl.attr == ATTR_BOLD);
	/* Only SGR has sub-parameters. */
	w(vt, "\033[m\033[1;1H\033[2:3H\033[4:1 m\033[?4:1m");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !vt->c.tmpl.attr);
	w(vt, "\033[4:1m");
	CHECK(vt->c.tmpl.attr == ATTR_UNDERLINE);
	/* VT8. What the rules do not name does nothing. */
	w(vt, "\033[m\033[3;3H");
	replybuf[0] = 0;
	w(vt, "\033[5x\033[>5c\033[=c\033[<1m\033#8\033[2 c\033[?5n\033[1c\033[19t\033%G");
	CHECK(vt->c.x == 2 && vt->c.y == 2 && !vt->c.tmpl.attr);
	CHECK_STR(replybuf, "");
	CHECK_STR(row(vt, 0), "");
	vt_free(vt);
}

/* VT9 */
static void test_vt9_strings(void)
{
	struct vt *vt = mkb(10, 3, 0);
	w(vt, "\033]2;a\tb\x7f" "c\xc2\x85" "d\xc3\xa4\a");
	CHECK_STR(titlebuf, "abcd\xc3\xa4");
	/* Before the ';' there must be a number up to 999, and nothing else. */
	static const char *const none[] = { "\033]2\a", "\033];T\a", "\033]2x;T\a",
					    "\033]1000;T\a", "\033] 2;T\a" };
	for (size_t i = 0; i < sizeof none / sizeof *none; i++) {
		titlebuf[0] = 0;
		w(vt, none[i]);
		CHECK_STR(titlebuf, "");
	}
	w(vt, "\033]002;T\a");
	CHECK_STR(titlebuf, "T");
	w(vt, "\033]00000000000000000002;U\a"); /* the value counts, and not the digits */
	CHECK_STR(titlebuf, "U");
	/* 1023 bytes, and none after the first character that does not fit. */
	static char big[VT_OSC_MAX + 16];
	strcpy(big, "\033]2;");
	memset(big + 4, 'x', VT_OSC_MAX - 4);
	strcpy(big + 4 + VT_OSC_MAX - 4, "\xc3\xa4y\a");
	w(vt, big);
	CHECK(strlen(titlebuf) == VT_OSC_MAX - 4);
	/* DCS, SOS, PM and APC are swallowed, and a BEL in them too. */
	bells = 0;
	w(vt, "\033Pab\acd\033\\1\033Xe\af\033\\2\033^g\033\\3\033_h\a\033\\4");
	CHECK_STR(row(vt, 0), "1234");
	CHECK(bells == 0);
	vt_free(vt);
}

/* VT10 */
static void test_vt10_print(void)
{
	struct vt *vt = mk(4, 3, 0);
	w(vt, "\xe4\xb8\xad" "a");
	CHECK(at(vt, 0, 0)->cp == 0x4e2d && at(vt, 0, 1)->cp == 0 && at(vt, 0, 2)->cp == 'a');
	CHECK(vt->c.x == 3);
	/* A character that wcwidth() calls unprintable takes one cell. */
	if (wcwidth(0x378) < 0) {
		w(vt, "\r\xcd\xb8" "b");
		CHECK(at(vt, 0, 0)->cp == 0x378 && at(vt, 0, 1)->cp == 'b');
	}
	/* Characters of width 0 take no cell. These are dropped: there is no letter
	 * before the mark, and U+1160 is a filler of Hangul, which box_blank() does
	 * not have (BOX13). */
	w(vt, "\r\xcc\x81");
	CHECK(vt->c.x == 0 && at(vt, 0, 0)->cp == 0x378);
	w(vt, "\r\xe1\x85\xa0");
	CHECK(vt->c.x == 0 && at(vt, 0, 0)->cp == 0x378);
	/* A pending wrap. */
	w(vt, "\033[2;1Habcd");
	CHECK(vt->c.x == 3 && vt->c.wrapnext);
	w(vt, "e");
	CHECK_STR(row(vt, 2), "e");
	CHECK(vt->c.x == 1 && vt->c.y == 2);
	/* No room in the rest of the row. */
	w(vt, "\033[3;4H\xe4\xb8\xad");
	CHECK_STR(row(vt, 0), "abcd");  /* it scrolled, as this was the region's last row */
	CHECK_STR(row(vt, 1), "e");
	CHECK(at(vt, 2, 0)->cp == 0x4e2d && vt->c.x == 2 && vt->c.y == 2);
	/* Insert mode. */
	w(vt, "\033[1;1H\033[2Kabc\033[1G\033[4hX\033[4l");
	CHECK_STR(row(vt, 0), "Xabc");
	CHECK(vt->c.x == 1);
	vt_free(vt);
	vt = mk(1, 2, 0);
	w(vt, "\xe4\xb8\xad");
	CHECK(vt->c.x == 0 && !vt->c.wrapnext && at(vt, 0, 0)->cp == ' ');
	vt_free(vt);
}

/* VT11 */
static void test_vt11_charsets(void)
{
	struct vt *vt = mk(40, 3, 0);
	w(vt, "\033(0");
	for (int c = 0x5f; c <= 0x7e; c++) {
		char s[2] = { (char)c, 0 };
		w(vt, s);
	}
	static const uint32_t want[32] = {
		0x00a0, 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0,
		0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c,
		0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534,
		0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
	};
	for (int i = 0; i < 32; i++)
		CHECK(at(vt, 0, i)->cp == want[i]);
	w(vt, "\r\nA^\033(Aq#\033(0q\033(Bq\033(0\033(%0q\033(Bq");
	CHECK_STR(row(vt, 1), "A^q#\xe2\x94\x80q\xe2\x94\x80q");
	w(vt, "\033)0\x0eq\x0fq\033)A\x0eq\x0f");
	CHECK_STR(row(vt, 1), "A^q#\xe2\x94\x80q\xe2\x94\x80q\xe2\x94\x80qq");
	w(vt, "\033(%0q");                     /* a second intermediate: does nothing */
	CHECK_STR(row(vt, 1), "A^q#\xe2\x94\x80q\xe2\x94\x80q\xe2\x94\x80qqq");
	vt_free(vt);
	vt = mk(10, 2, 0);
	w(vt, "q\x0eq"); /* a new terminal has ASCII in both, and G0 in use */
	CHECK_STR(row(vt, 0), "qq");
	vt_free(vt);
}

/* VT12 */
static void test_vt12_rep(void)
{
	static const struct { const char *in; const char *want; } cases[] = {
		{ "a\033[3b", "aaaa" },
		{ "a\033[b", "aa" },
		{ "a\033[0b", "aa" },
		{ "a\a\033[3b", "a" },                    /* a control */
		{ "a\033[m\033[3b", "a" },                /* a sequence that ends */
		{ "a\033[2b\033[2b", "aaa" },             /* REP too */
		{ "a\xc2\x85\033[2b", "a" },              /* not printed */
		{ "a\xcc\x81\033[2b", "\xc3\xa1" "aa" },   /* a mark does not end it */
		{ "a\xe2\x80\x8b\033[2b", "a" },          /* a format character */
		{ "a\xef\xbb\xbf\033[2b", "a" },
		{ "a\033[\a2b", "aaa" },                  /* a control within the sequence */
		{ "\033(0q\033[2b", "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80" },
		{ "\033[2b", "" },
		{ "\xef\xbf\xbf\033[2b", "\xef\xbf\xbf" },             /* unprintable: only once */
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(20, 2, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
}

/* VT47 */
static void test_vt47_marks(void)
{
	static const struct { const char *in; const char *want; } cases[] = {
		{ "Mu\xcc\x88ller", "M\xc3\xbcller" },
		{ "e\xcc\x82\xcc\x81x", "\xe1\xba\xbfx" },           /* two marks, ế */
		{ "\xc3\xaa\xcc\x81x", "\xe1\xba\xbfx" },            /* ê and one mark */
		{ "u\033[1;31m\033[K\xcc\x88x", "\xc3\xbcx" },      /* with colors in between */
		{ "q\xcc\x88x", "qx" },                           /* there is no such letter */
		{ "u\xe2\x80\x8d\xcc\x88x", "\xc3\xbcx" },          /* after a dropped ZWJ */
		{ "\xcc\x88x", "x" },                             /* no character before it */
		{ "u\r\n\xcc\x88x", "u" },
		{ "\xe7\x95\x8c\xcc\x88x", "\xe7\x95\x8cx" },        /* a wide one */
		{ "\033(0y\xcc\xb8", "\xe2\x89\xa4" },            /* a graphic: no U+2270 */
		{ "ab\r\033[4hu\xcc\x88", "\xc3\xbc" "ab" },      /* insert mode */
		/* In the last column, with the wrap pending. */
		{ "\033[1;12Hu\xcc\x88", "           \xc3\xbc" },
		/* Without autowrap, the cursor stays on the character that it wrote
		 * there. */
		{ "\033[?7l\033[1;11Hau\xcc\x88", "          a\xc3\xbc" },
		{ "\033[?7l\033[1;11Hue\xcc\x82\xcc\x81", "          u\xe1\xba\xbf" },
		{ "\033[?7l\033[1;11Hu\xcc\x88", "          \xc3\xbc" },
		/* If nothing tells which of the two it is for, it goes into neither. */
		{ "\033[?7l\033[1;11Hau\033[m\xcc\x88", "          au" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(12, 3, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
	/* The letter keeps the colors and attributes of its base. It is drawn, and
	 * the line counts as changed. */
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[4;31mu\033[m");
	vt_changed_start(vt);
	vt_watch(vt, 0, 0);
	memset(vt->dirty, 0, 3 * sizeof *vt->dirty);
	w(vt, "\xcc\x88");
	struct cell c = vt->line[0]->c[0];
	CHECK(c.cp == 0xfc && c.fg == 1 && (c.attr & ATTR_UNDERLINE) && (c.attr & ATTR_APART));
	CHECK(vt->dirty[0] && vt_changed(vt) && vt->c.x == 1);
	vt_free(vt);
	/* Every letter takes one cell. It is marked as one that came in parts,
	 * unless its base was composed already, as ê is. */
	vt = mk(10, 3, 0);
	int bad = 0;
	for (size_t i = 0; i < sizeof composed / sizeof *composed; i++) {
		wchar_t in[3] = { composed[i][0], composed[i][1], 0 };
		char s[16];
		wcstombs(s, in, sizeof s);
		w(vt, "\r\033[K");
		w(vt, s);
		c = vt->line[0]->c[0];
		uint32_t base[VT_APART_MAX], all[VT_APART_MAX];
		int nb = vt_apart(composed[i][0], base), n = vt_apart(c.cp, all);
		bad += c.cp != composed[i][2] || wcwidth((wchar_t)c.cp) != 1 || vt->c.x != 1 ||
		       !!(c.attr & ATTR_APART) != (nb == 1) || n != nb + 1 ||
		       memcmp(all, base, (size_t)nb * sizeof *all) || all[nb] != composed[i][1];
	}
	CHECK(bad == 0);
	uint32_t out[VT_APART_MAX];
	CHECK(vt_apart('u', out) == 1 && out[0] == 'u');
	vt_free(vt);
}

/* VT13 */
static void test_vt13_moves(void)
{
	struct vt *vt = mk(10, 6, 0);
	w(vt, "\033[2;4r");                       /* rows 1 to 3 */
	static const struct { const char *in; int x, y; } cases[] = {
		{ "\033[4;3H\033[9A", 2, 1 },         /* CUU */
		{ "\033[1;3H\033[9A", 2, 0 },         /* from above the region */
		{ "\033[6;3H\033[2A", 2, 3 },
		{ "\033[2;3H\033[9B", 2, 3 },         /* CUD */
		{ "\033[5;3H\033[9B", 2, 5 },         /* from below the region */
		{ "\033[2;3H\033[9e", 2, 5 },         /* VPR */
		{ "\033[2;3H\033[3e", 2, 4 },         /* and past the margin */
		{ "\033[2;3H\033[9E", 0, 3 },         /* CNL */
		{ "\033[4;3H\033[9F", 0, 1 },         /* CPL */
		{ "\033[1;3H\033[F", 0, 0 },
		{ "\033[2;3H\033[A", 2, 1 },          /* already in the margin, so it stays */
		{ "\033[4;3H\033[B", 2, 3 },
		{ "\033[4;3H\033[E", 0, 3 },
		{ "\033[2;3H\033[F", 0, 1 },
		{ "\033[1;3H\033[9C", 9, 0 },         /* CUF */
		{ "\033[1;3H\033[0C", 3, 0 },
		{ "\033[1;3H\033[2a", 4, 0 },         /* HPR */
		{ "\033[1;3H\033[9D", 0, 0 },         /* CUB */
		{ "\033[1;3H\033[D", 1, 0 },
		{ "\033[1;3H\033[5G", 4, 0 },         /* CHA */
		{ "\033[1;3H\033[50`", 9, 0 },        /* HPA */
		{ "\033[1;3H\033[G", 0, 0 },
		{ "\033[3;7H", 6, 2 },                /* CUP */
		{ "\033[;7H", 6, 0 },
		{ "\033[9;99f", 9, 5 },               /* HVP */
		{ "\033[1;3H\033[5d", 2, 4 },         /* VPA */
		/* Origin mode: counted from the top margin, and within the region. */
		{ "\033[?6h\033[2;7H", 6, 2 },
		{ "\033[?6h\033[9;1H", 0, 3 },
		{ "\033[?6h\033[2d", 0, 2 },
		{ "\033[?6h\033[9B", 0, 3 },
		{ "\033[?6h\033[9e", 0, 3 },
		{ "\033[?6h\033[9A", 0, 1 },
		{ "\033[?6h\033[3;1H\033[9E", 0, 3 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		w(vt, "\033[?6l");
		w(vt, cases[i].in);
		if (vt->c.x != cases[i].x || vt->c.y != cases[i].y) {
			fprintf(stderr, "case %zu: at %d,%d\n", i, vt->c.x, vt->c.y);
			CHECK(!"VT13");
		}
		CHECK(!vt->c.wrapnext);
	}
	vt_free(vt);
}

/* VT14 */
static void test_vt14_index(void)
{
	struct vt *vt = mk(4, 5, 0);
	w(vt, "a\r\nb\r\nc\r\nd\r\ne\033[2;4r");      /* rows 1 to 3 */
	w(vt, "\033[4;2H\n");                          /* at the bottom margin */
	CHECK_STR(row(vt, 0), "a");
	CHECK_STR(row(vt, 1), "c");
	CHECK_STR(row(vt, 3), "");
	CHECK_STR(row(vt, 4), "e");
	CHECK(vt->c.x == 1 && vt->c.y == 3);
	w(vt, "\033[5;2H\n\v\f\033D");                 /* in the last row, below the region */
	CHECK(vt->c.y == 4);
	CHECK_STR(row(vt, 1), "c");
	w(vt, "\033[3;3H\033E");                       /* NEL */
	CHECK(vt->c.x == 0 && vt->c.y == 3);
	w(vt, "\033[2;3H\033M");                       /* RI at the top margin */
	CHECK_STR(row(vt, 0), "a");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "c");
	CHECK(vt->c.x == 2 && vt->c.y == 1);
	w(vt, "\033[1;3H\033M");                       /* in the first row, above the region */
	CHECK(vt->c.y == 0);
	CHECK_STR(row(vt, 0), "a");
	CHECK_STR(row(vt, 2), "c");
	w(vt, "\033[3;3H\033M");
	CHECK(vt->c.y == 1 && vt->c.x == 2);
	w(vt, "\033[44m\033[4;1H\n");
	CHECK(at(vt, 3, 0)->bg == 4 && at(vt, 3, 3)->bg == 4);
	vt_free(vt);
}

/* VT15 */
static void test_vt15_tabs(void)
{
	struct vt *vt = mk(30, 2, 0);
	w(vt, "\t");
	CHECK(vt->c.x == 8);
	w(vt, "\t\t\t");
	CHECK(vt->c.x == 29);
	w(vt, "\033[1;4H\033H\r\t");
	CHECK(vt->c.x == 3);
	w(vt, "\033[g\r\t");
	CHECK(vt->c.x == 8);
	w(vt, "\033[1g\033[2g\r\t");
	CHECK(vt->c.x == 8);
	w(vt, "\r\033[2I");
	CHECK(vt->c.x == 16);
	w(vt, "\033[1;21H\033[2Z");
	CHECK(vt->c.x == 8);
	w(vt, "\033[9Z");
	CHECK(vt->c.x == 0);
	w(vt, "\033[3g\r\t");
	CHECK(vt->c.x == 29);
	w(vt, "\033[1;29H\033[Z");
	CHECK(vt->c.x == 0);
	w(vt, "\033c\t");
	CHECK(vt->c.x == 8);
	/* From the second column, and from the one after a stop: the column before
	 * it is the first one, or the stop. */
	w(vt, "\033[1;2H\033[Z");
	CHECK(vt->c.x == 0);
	w(vt, "\033[1;2H\033[2Z");
	CHECK(vt->c.x == 0);
	w(vt, "\033[1;10H\033[Z");
	CHECK(vt->c.x == 8);
	w(vt, "\033[1;10H\033[2Z");
	CHECK(vt->c.x == 0);
	vt_free(vt);
}

/* VT16 */
static void test_vt16_region(void)
{
	struct vt *vt = mk(10, 6, 0);
	CHECK(vt->top == 0 && vt->bot == 5);
	w(vt, "\033[3;4H\033[2;4r");
	CHECK(vt->top == 1 && vt->bot == 3 && vt->c.x == 0 && vt->c.y == 0);
	w(vt, "\033[3;4H\033[3;3r");
	CHECK(vt->top == 1 && vt->bot == 3 && vt->c.x == 3 && vt->c.y == 2);
	w(vt, "\033[4;2r");
	CHECK(vt->top == 1 && vt->bot == 3);
	w(vt, "\033[3;99r");
	CHECK(vt->top == 2 && vt->bot == 5);
	w(vt, "\033[;3r");
	CHECK(vt->top == 0 && vt->bot == 2);
	w(vt, "\033[?6h\033[3;5r");
	CHECK(vt->c.x == 0 && vt->c.y == 2);
	w(vt, "\033[?6l\033[r");
	CHECK(vt->top == 0 && vt->bot == 5 && vt->c.y == 0);
	vt_free(vt);
}

/* VT17 */
static void test_vt17_edit(void)
{
	static const struct { const char *in; const char *r0, *r1, *r2; } cases[] = {
		{ "\033[1;3H\033[2@", "ab  cdefgh", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[99@", "ab", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[@", "ab cdefghi", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[2P", "abefghij", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[99P", "ab", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[2X", "ab  efghij", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[99X", "ab", "0123456789", "ABCDEFGHIJ" },
		{ "\033[1;3H\033[X", "ab defghij", "0123456789", "ABCDEFGHIJ" },
		{ "\033[2;3H\033[K", "abcdefghij", "01", "ABCDEFGHIJ" },
		{ "\033[2;3H\033[1K", "abcdefghij", "   3456789", "ABCDEFGHIJ" },
		{ "\033[2;3H\033[2K", "abcdefghij", "", "ABCDEFGHIJ" },
		{ "\033[2;3H\033[3K", "abcdefghij", "0123456789", "ABCDEFGHIJ" },
		{ "\033[2;3H\033[J", "abcdefghij", "01", "" },
		{ "\033[2;3H\033[1J", "", "   3456789", "ABCDEFGHIJ" },
		{ "\033[2;3H\033[2J", "", "", "" },
		{ "\033[2;3H\033[4J", "abcdefghij", "0123456789", "ABCDEFGHIJ" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(10, 3, 0);
		w(vt, "abcdefghij0123456789ABCDEFGHIJ");
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].r0);
		CHECK_STR(row(vt, 1), cases[i].r1);
		CHECK_STR(row(vt, 2), cases[i].r2);
		vt_free(vt);
	}
	/* Every EL drops a pending wrap, even with a value that it does not know. ED
	 * with such a value keeps it, so the next character goes to the next row. */
	static const struct { const char *in; const char *r0, *r1; } wraps[] = {
		{ "\033[K", "abcdefghiX", "" },
		{ "\033[1K", "         X", "" },
		{ "\033[2K", "         X", "" },
		{ "\033[3K", "abcdefghiX", "" },
		{ "\033[4J", "abcdefghij", "X" },
	};
	for (size_t i = 0; i < sizeof wraps / sizeof *wraps; i++) {
		struct vt *vt = mk(10, 3, 0);
		w(vt, "abcdefghij");
		w(vt, wraps[i].in);
		w(vt, "X");
		CHECK_STR(row(vt, 0), wraps[i].r0);
		CHECK_STR(row(vt, 1), wraps[i].r1);
		vt_free(vt);
	}
	/* only the cursor's background */
	struct vt *vt = mk(10, 2, 0);
	w(vt, "abcdef\033[1;7;4;33;42m\033[1;3H\033[2X");
	const struct cell *c = at(vt, 0, 2);
	CHECK(c->cp == ' ' && c->bg == 2 && c->fg == COL_DEFAULT_FG && !(c->attr & ~ATTR_TEXT));
	vt_free(vt);
}

/* VT18 */
static void test_vt18_rows(void)
{
	static const struct { const char *in; const char *rows[5]; } cases[] = {
		{ "\033[3;1H\033[L", { "a", "b", "", "c", "e" } },
		{ "\033[3;1H\033[9L", { "a", "b", "", "", "e" } },
		{ "\033[3;1H\033[M", { "a", "b", "d", "", "e" } },
		{ "\033[3;1H\033[9M", { "a", "b", "", "", "e" } },
		{ "\033[2;1H\033[L", { "a", "", "b", "c", "e" } },      /* in the top margin */
		{ "\033[2;1H\033[M", { "a", "c", "d", "", "e" } },
		{ "\033[4;1H\033[L", { "a", "b", "c", "", "e" } },      /* in the bottom margin */
		{ "\033[4;1H\033[M", { "a", "b", "c", "", "e" } },
		{ "\033[1;1H\033[L", { "a", "b", "c", "d", "e" } },     /* outside: nothing */
		{ "\033[5;1H\033[M", { "a", "b", "c", "d", "e" } },
		{ "\033[1;1H\033[S", { "a", "c", "d", "", "e" } },
		{ "\033[5;1H\033[2T", { "a", "", "", "b", "e" } },
		{ "\033[1;1H\033[9S", { "a", "", "", "", "e" } },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(4, 5, 0);
		w(vt, "a\r\nb\r\nc\r\nd\r\ne\033[2;4r");
		w(vt, cases[i].in);
		for (int r = 0; r < 5; r++)
			CHECK_STR(row(vt, r), cases[i].rows[r]);
		vt_free(vt);
	}
}

/* Writes SGR 58 with this color. k has R, G and B as a byte each. */
static void ul_rgb(struct vt *vt, uint32_t k)
{
	char s[48];
	snprintf(s, sizeof s, "\033[58:2::%u:%u:%um", k >> 16 & 255, k >> 8 & 255, k & 255);
	w(vt, s);
}

/* VT40 */
static void test_vt40_underline_colors(void)
{
	/* Each cell of the screen has another color, and all are kept as sent. Only
	 * the cursor has the last one. */
	struct vt *vt = mk(256, 256, 0);
	w(vt, "\033[4m");
	for (uint32_t k = 1; k < VT_UL_MAX; k++) {
		ul_rgb(vt, k);
		w(vt, "x");
	}
	ul_rgb(vt, VT_UL_MAX);
	int bad = 0;
	for (uint32_t k = 1; k < VT_UL_MAX; k++) {
		struct cell c = vt->line[(k - 1) / 256]->c[(k - 1) % 256];
		bad += vt_underline(vt, c) != (COL_RGB | k);
	}
	CHECK(!bad);
	/* The table is full, and every color is in use. A new one is not taken, and
	 * one that is there still is. */
	ul_rgb(vt, 0x10000);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | VT_UL_MAX));
	/* VT42. That made it clean up. No color was let go, so vt_ul_moved() does
	 * not count it. */
	CHECK(vt->ul_new == 0 && vt->ul_moved == 0);
	bad = 0; /* each must still have its number */
	for (uint32_t k = 1; k <= VT_UL_MAX; k++) {
		ul_rgb(vt, k);
		bad += vt->c.tmpl.ul != k;
	}
	CHECK(!bad);
	ul_rgb(vt, 5);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 5));
	/* The cells are erased now. The next clean-up comes with the 4096th new
	 * color since the last one. Until then the color before stays. */
	w(vt, "\033[2J");
	for (uint32_t k = 0x10001; k < 0x10001 + 4095; k++)
		ul_rgb(vt, k);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 5));
	CHECK(vt->ul_moved == 0);
	ul_rgb(vt, 0x20000);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 0x20000));
	CHECK(vt->ul_moved == 1); /* VT42 */
	/* A color that was dropped counts as new, and gets a number that no other
	 * color has. */
	uint32_t gone = vt->ul_col[vt->ul_n];
	vt_write(vt, "\0337", 2);
	ul_rgb(vt, gone & 0xffffff);
	w(vt, "\033[Hg");
	ul_rgb(vt, 0x30000);
	w(vt, "h");
	CHECK(vt_underline(vt, vt->line[0]->c[0]) == gone &&
	      vt_underline(vt, vt->line[0]->c[1]) == (COL_RGB | 0x30000));
	w(vt, "\0338");
	w(vt, "\033[Hy");
	CHECK(vt->line[0]->c[0].cp == 'y' && vt_underline(vt, vt->line[0]->c[0]) == (COL_RGB | 0x20000));
	vt_free(vt);

	/* VT42. Only colors at the end of the table are dropped, and the others keep
	 * their numbers. That must count as a change too: the next new color gets a
	 * number that was free, so a cell with the same number now has another
	 * color. */
	vt = mk(256, 256, 0);
	w(vt, "\033[4m");
	for (uint32_t k = 1; k < VT_UL_MAX; k++) {
		ul_rgb(vt, k);
		w(vt, "x");
	}
	ul_rgb(vt, VT_UL_MAX);
	ul_rgb(vt, 5);
	struct cell was = vt->line[255]->c[0];
	uint32_t was_col = vt_underline(vt, was);
	w(vt, "\033[256;1H\033[2K");
	ul_rgb(vt, 0x10000);
	CHECK(vt->ul_moved == 1);
	CHECK(vt_underline(vt, vt->line[0]->c[4]) == (COL_RGB | 5) && vt->line[0]->c[4].ul == 5);
	w(vt, "x");
	struct cell now = vt->line[255]->c[0];
	CHECK(now.cp == was.cp && now.ul == was.ul && vt_underline(vt, now) != was_col);
	vt_free(vt);

	/* A clean-up keeps the colors of the history, of both screens, of the saved
	 * cursor and of the cursor. */
	vt = mk(10, 3, 5);
	w(vt, "\033[58;5;200m\033[58;5;201m");                  /* no cell has these */
	w(vt, "\033[4;58;5;1ma\r\n\033[58;5;2mb\r\n\r\n\r\n"); /* a goes into the history */
	w(vt, "\033[58;5;4md");                                /* d is on the screen */
	CHECK(vt->hist_count >= 1);
	w(vt, "\033[?47h\033[H\033[58;5;3mc\033[?47l");       /* c is on the alternate screen */
	w(vt, "\033[58:2::1:2:3m\0337\033[0m");                /* for the saved cursor */
	w(vt, "\033[58:2::4:5:6m");
	for (uint32_t k = 0x100; k < 0x100 + VT_UL_MAX + 4096; k++) /* colors that no cell has */
		ul_rgb(vt, k);
	uint32_t last = COL_RGB | (0x100 + VT_UL_MAX + 4095);
	CHECK(vt_underline(vt, vt->c.tmpl) == last);
	int len;
	const struct cell *h = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(h && h[0].cp == 'a' && vt_underline(vt, h[0]) == 1);
	CHECK(vt->hist_count == 2 && vt_abs_line(vt, vt_abs_first(vt) + 1, &len)[0].cp == 'b');
	CHECK(vt_underline(vt, vt_abs_line(vt, vt_abs_first(vt) + 1, &len)[0]) == 2);
	CHECK(vt->alt[0]->c[0].cp == 'c' && vt_underline(vt, vt->alt[0]->c[0]) == 3);
	CHECK(vt->pri[2]->c[0].cp == 'd' && vt_underline(vt, vt->pri[2]->c[0]) == 4);
	w(vt, "\0338z");
	CHECK(vt_underline(vt, vt->line[vt->c.y]->c[vt->c.x - 1]) == (COL_RGB | 0x010203));
	vt_free(vt);

	/* Out of memory, the color before stays, and the next 58 works. This tries
	 * the first color, and the one after 16. */
	for (int before = 0; before <= 16; before += 16) {
		int fails = 0;
		for (long n = 0;; n++) {
			vt = mk(10, 2, 0);
			char s[32];
			for (int i = 0; i < before; i++) {
				snprintf(s, sizeof s, "\033[58;5;%dm", 100 + i);
				w(vt, s);
			}
			if (before)
				w(vt, "\033[58;5;100m"); /* the cursor has the first now, not the last */
			uint32_t kept = vt_underline(vt, vt->c.tmpl);
			injected = false;
			countdown = n;
			w(vt, "\033[58;5;8m");
			countdown = -1;
			if (injected) {
				fails++;
				CHECK(vt_underline(vt, vt->c.tmpl) == kept);
				w(vt, "\033[58;5;8m");
			}
			CHECK(vt_underline(vt, vt->c.tmpl) == 8);
			vt_free(vt);
			if (!injected)
				break;
		}
		CHECK(fails > 0);
	}
}

/* VT40, W1. At random: each color that 58 sets, 38 sets in the same SGR, and 59
 * comes with 39. So the underline of a cell has the color of its text, wherever the
 * cell ends up: on either screen or in the history, after scrolls, erases, resizes
 * and clean-ups. The same goes for the cursors. No cell may have the number of
 * another color, lose its own, or have one beyond the table. */
static long ulr_bad;

static void ulr_cell(const struct vt *vt, struct cell c, const char *where)
{
	if (c.ul <= vt->ul_n && (c.ul ? vt_underline(vt, c) == c.fg : c.fg == COL_DEFAULT_FG))
		return;
	if (ulr_bad++ < 5)
		fprintf(stderr, "VT40 %s: U+%04X has the underline's number %u of %d, its text %x\n", where,
			c.cp, c.ul, vt->ul_n, c.fg);
}

static void ulr_check(const struct vt *vt)
{
	for (int y = 0; y < vt->rows; y++)
		for (int x = 0; x < vt->cols; x++) {
			ulr_cell(vt, vt->pri[y]->c[x], "main screen");
			ulr_cell(vt, vt->alt[y]->c[x], "alternate screen");
		}
	if (!(vt->mode & MODE_ALTSCREEN))
		for (int64_t a = vt_abs_first(vt); a < (int64_t)vt->scrolled; a++) {
			int len;
			const struct cell *l = vt_abs_line(vt, a, &len);
			for (int x = 0; l && x < len; x++)
				ulr_cell(vt, l[x], "history");
		}
	ulr_cell(vt, vt->c.tmpl, "cursor");
	ulr_cell(vt, vt->saved_pri.tmpl, "saved cursor");
	ulr_cell(vt, vt->saved_alt.tmpl, "saved cursor of the alternate screen");
}

/* Writes the SGR for a text in the color col, and with ul also for its underline.
 * Returns its length. */
static int ulr_sgr(char *o, uint32_t col, bool ul)
{
	if (col == COL_DEFAULT_FG)
		return sprintf(o, ul ? "\033[39;59m" : "\033[39m");
	char *s = o;
	if (COL_IS_RGB(col)) {
		unsigned r = col >> 16 & 255, g = col >> 8 & 255, b = col & 255;
		s += sprintf(s, "\033[38;2;%u;%u;%u", r, g, b);
		if (ul)
			s += sprintf(s, fuzz_rand() % 2 ? ";58:2::%u:%u:%u" : ";58;2;%u;%u;%u", r, g, b);
	} else {
		s += sprintf(s, "\033[38;5;%u", col);
		if (ul)
			s += sprintf(s, fuzz_rand() % 2 ? ";58:5:%u" : ";58;5;%u", col);
	}
	*s++ = 'm';
	return (int)(s - o);
}

/* Returns a color that no other call gave. As n grows, n times an odd number gives
 * each of the 2^24 colors once. */
static uint32_t ulr_next;
static uint32_t ulr_new(void)
{
	return COL_RGB | (ulr_next++ * 2654435761u & 0xffffff);
}

/* how often there was a clean-up, a color that was not taken, and one that was found
 * again */
static long ulr_cleaned, ulr_left, ulr_found;

/* Sends n new colors, which no cell gets, and then the cursor's own again. If that
 * fills the table, there is no room for the next new color. */
static void ulr_burst(struct vt *vt, int n)
{
	uint32_t own = vt_underline(vt, vt->c.tmpl);
	bool cleaned = false;
	char buf[8192];
	while (n > 0) {
		int len = 0;
		for (int i = 0; i < 300 && n > 0; i++, n--) {
			uint32_t c = ulr_new();
			len += sprintf(buf + len, "\033[58:2::%u:%u:%um", c >> 16 & 255, c >> 8 & 255, c & 255);
		}
		int was_new = vt->ul_new;
		vt_write(vt, buf, (size_t)len);
		cleaned |= vt->ul_new < was_new; /* ul_new counts from the last clean-up */
	}
	vt_write(vt, buf, (size_t)ulr_sgr(buf, own, true));
	if (vt_underline(vt, vt->c.tmpl) != own)
		ulr_bad++; /* the cursor had it at each clean-up, so it must be kept */
	if (cleaned) {
		ulr_cleaned++;
		ulr_check(vt);
	}
}

/* Sends 58 and 38 with col: a new color, one of the palette, or the one that the
 * cell held has. */
static void ulr_color(struct vt *vt, uint32_t col, struct cell held)
{
	char buf[96];
	int was_n = vt->ul_n, was_new = vt->ul_new;
	uint16_t was = vt->c.tmpl.ul;
	vt_write(vt, buf, (size_t)ulr_sgr(buf, col, true));
	bool cleaned = vt->ul_new < was_new; /* ul_new counts from the last clean-up */
	if (vt_underline(vt, vt->c.tmpl) != col) {
		/* The color was not taken, as there was no room. The one before
		 * stays, and the text gets it back too. */
		ulr_left++;
		if (was_n != VT_UL_MAX || vt->ul_n != VT_UL_MAX || vt->c.tmpl.ul != was)
			ulr_bad++;
		vt_write(vt, buf, (size_t)ulr_sgr(buf, vt_underline(vt, vt->c.tmpl), false));
	} else if (held.ul) {
		/* A cell has this color, so it must be found, and not be kept twice. */
		ulr_found++;
		if (vt->c.tmpl.ul != held.ul || vt->ul_n != was_n)
			ulr_bad++;
	}
	if (cleaned) {
		ulr_cleaned++;
		ulr_check(vt); /* after the clean-up, before anything else moves */
	}
}

static void test_vt40_random(void)
{
	long resized = 0, most_kept = 0;
	ulr_bad = ulr_cleaned = ulr_left = ulr_found = 0;
	ulr_next = 1;
	for (int round = 0; round < 41 && !ulr_bad; round++) {
		bool big = round == 40;
		fuzz_state = (unsigned long long)(round + 1) * 0x9E3779B97F4A7C15ULL + 1;
		for (int i = 0; i < 5; i++)
			fuzz_rand();
		int cols = big ? 250 : 2 + (int)(fuzz_rand() % 60), rows = big ? 90 : 1 + (int)(fuzz_rand() % 20);
		int hist = big ? 120 : (int)(fuzz_rand() % 80);
		struct vt *vt = mk(cols, rows, hist);
		if (big) {
			/* In the last round there are more cells than colors. Each
			 * cell of the history and of both screens is written in its
			 * own color, as long as there is room. */
			for (int i = 0; i < (hist + 2 * rows) * cols && !ulr_bad; i++) {
				if (i == (hist + rows) * cols)
					w(vt, "\033[?47h\033[H");
				ulr_color(vt, ulr_new(), (struct cell){ 0 });
				w(vt, "x");
			}
			w(vt, "\033[?47l");
			ulr_check(vt);
			CHECK(vt->ul_n == VT_UL_MAX && ulr_left > 5000);
		}
		int ops = big ? 4500 : 1500;
		for (int op = 0; op < ops && !ulr_bad; op++) {
			char buf[256], *o = buf;
			unsigned k = fuzz_rand() % 100;
			if (big && k >= 72 && k < 78)
				k = 99; /* nothing that drops a screen or the history at once */
			/* One round of seven fills the table while few colors are in
			 * use, and the next new one makes it clean up. The last
			 * round sends enough new colors for a clean-up with most of
			 * them in use. */
			if (big ? op % 500 == 250 : op == 750 && round % 7 == 3)
				ulr_burst(vt, VT_UL_MAX - vt->ul_n + (big ? 4096 : 0));
			if (k < 50) {
				unsigned which = fuzz_rand() % 8;
				struct cell held = vt->line[fuzz_rand() % (unsigned)vt->rows]->c[fuzz_rand() % (unsigned)vt->cols];
				if (which < 4)
					ulr_color(vt, ulr_new(), (struct cell){ 0 });
				else if (which < 7)
					ulr_color(vt, held.fg, held);
				else
					ulr_color(vt, fuzz_rand() % 256, (struct cell){ 0 });
			} else if (k < 54) {
				o += sprintf(o, fuzz_rand() % 2 ? "\033[39;59m" : "\033[0m");
			} else if (k < 58) {
				o += sprintf(o, fuzz_rand() % 2 ? "\0337" : "\0338");
			} else if (k < 62) {
				o += sprintf(o, "\033[%u;%uH", 1 + fuzz_rand() % (unsigned)vt->rows,
					     1 + fuzz_rand() % (unsigned)vt->cols);
			} else if (k < 70) {
				o += sprintf(o, "\033[%u%c", 1 + fuzz_rand() % 3, "LMPX@STKbJ"[fuzz_rand() % (big ? 9 : 10)]);
			} else if (k < 72) {
				o += sprintf(o, "\033[%u;%ur", 1 + fuzz_rand() % (unsigned)vt->rows,
					     1 + fuzz_rand() % (unsigned)vt->rows);
			} else if (k < 75) {
				o += sprintf(o, fuzz_rand() % 2 ? "\033[?1049h" : "\033[?1049l");
			} else if (k < 77) {
				o += sprintf(o, fuzz_rand() % 2 ? "\033[?47h" : "\033[?47l");
			} else if (k < 78) {
				o += sprintf(o, fuzz_rand() % 8 ? "\033M" : fuzz_rand() % 4 ? "\033[3J" : "\033c");
			} else if (k < 79 && fuzz_rand() % (big ? 30 : 4) == 0) {
				vt_resize(vt, 2 + (int)(fuzz_rand() % (unsigned)(2 * cols)),
					  1 + (int)(fuzz_rand() % (unsigned)(2 * rows)));
				resized++;
			} else if (k < 86) {
				o += sprintf(o, "\r\n");
			}
			/* Text in the cursor's colors, sometimes with a wide
			 * character. */
			for (int i = (int)(fuzz_rand() % 4); i > 0; i--)
				enc(&o, fuzz_rand() % 9 ? 'a' + fuzz_rand() % 26 : 0x4e00 + fuzz_rand() % 64);
			vt_write(vt, buf, (size_t)(o - buf));
			if (vt->ul_n > most_kept)
				most_kept = vt->ul_n;
			if (op % (big ? 1499 : 97) == 0 || op == ops - 1)
				ulr_check(vt);
		}
		vt_free(vt);
	}
	CHECK(!ulr_bad);
	/* The cases must have come often enough. */
	CHECK(ulr_cleaned >= 15 && ulr_left > 5000 && ulr_found > 1000 && resized > 50 && most_kept == VT_UL_MAX);
	if (getenv("VT_TEST_STATS"))
		fprintf(stderr, "underline colors: %ld clean-ups, %ld colors not taken, %ld found again, %ld resizes\n",
			ulr_cleaned, ulr_left, ulr_found, resized);
}

/* VT19 */
static void test_vt19_sgr(void)
{
	struct vt *vt = mk(10, 2, 0);
	static const struct { const char *in; uint16_t attr; } on[] = {
		{ "1", ATTR_BOLD }, { "2", ATTR_DIM }, { "3", ATTR_ITALIC }, { "4", ATTR_UNDERLINE },
		{ "7", ATTR_REVERSE }, { "8", ATTR_INVISIBLE },
		{ "9", ATTR_STRIKE }, { "4:1", ATTR_UNDERLINE },
		{ "5", 0 }, { "6", 0 }, { "25", 0 }, { "99", 0 }, { "1:2:3", ATTR_BOLD },
		/* The forms of underlines. 21 and 4:2 are double, 4:3 to 4:5 are the
		 * others. Any other number is a line, and so is 4 alone. The last
		 * one counts. */
		{ "21", ATTR_UNDERLINE | UL_DOUBLE << ATTR_UL_SHIFT },
		{ "4:2", ATTR_UNDERLINE | UL_DOUBLE << ATTR_UL_SHIFT },
		{ "4:3", ATTR_UNDERLINE | UL_CURLY << ATTR_UL_SHIFT },
		{ "4:4", ATTR_UNDERLINE | UL_DOTTED << ATTR_UL_SHIFT },
		{ "4:5", ATTR_UNDERLINE | UL_DASHED << ATTR_UL_SHIFT },
		{ "4:6", ATTR_UNDERLINE }, { "4:99", ATTR_UNDERLINE }, { "4:", 0 },
		{ "4:3;4", ATTR_UNDERLINE }, { "21;4", ATTR_UNDERLINE }, { "4:5;4:1", ATTR_UNDERLINE },
		{ "4;4:3", ATTR_UNDERLINE | UL_CURLY << ATTR_UL_SHIFT },
		{ "4:3;21", ATTR_UNDERLINE | UL_DOUBLE << ATTR_UL_SHIFT },
		{ "4:4;1", ATTR_BOLD | ATTR_UNDERLINE | UL_DOTTED << ATTR_UL_SHIFT },
		/* Once ended, the form is not there for the next underline. */
		{ "4:3;24", 0 }, { "21;4:0", 0 }, { "4:5;24;4", ATTR_UNDERLINE }, { "21;4:0;4", ATTR_UNDERLINE },
		{ "4:3:7", ATTR_UNDERLINE | UL_CURLY << ATTR_UL_SHIFT }, /* not read by SGR */
	};
	CHECK(ATTR_UL_FORM(ATTR_UNDERLINE | UL_DASHED << ATTR_UL_SHIFT) == UL_DASHED && ATTR_UL_FORM(ATTR_UNDERLINE) == UL_LINE);
	/* The bits of the form are no other attribute's. */
	CHECK(!(ATTR_UL_MASK & (ATTR_TEXT | ATTR_DECGFX | ATTR_WDUMMY | ATTR_WIDE | ATTR_STRIKE | ATTR_UNDERLINE)));
	char s[32];
	for (size_t i = 0; i < sizeof on / sizeof *on; i++) {
		snprintf(s, sizeof s, "\033[0;%sm", on[i].in);
		w(vt, s);
		CHECK(vt->c.tmpl.attr == on[i].attr);
	}
	static const struct { const char *in; uint16_t left; } off[] = {
		{ "22", ATTR_ITALIC | ATTR_UNDERLINE | ATTR_REVERSE | ATTR_INVISIBLE | ATTR_STRIKE },
		{ "23", ATTR_BOLD | ATTR_DIM | ATTR_UNDERLINE | ATTR_REVERSE | ATTR_INVISIBLE | ATTR_STRIKE },
		{ "24", ATTR_BOLD | ATTR_DIM | ATTR_ITALIC | ATTR_REVERSE | ATTR_INVISIBLE | ATTR_STRIKE },
		{ "4:0", ATTR_BOLD | ATTR_DIM | ATTR_ITALIC | ATTR_REVERSE | ATTR_INVISIBLE | ATTR_STRIKE },
		{ "27", ATTR_BOLD | ATTR_DIM | ATTR_ITALIC | ATTR_UNDERLINE | ATTR_INVISIBLE | ATTR_STRIKE },
		{ "28", ATTR_BOLD | ATTR_DIM | ATTR_ITALIC | ATTR_UNDERLINE | ATTR_REVERSE | ATTR_STRIKE },
		{ "29", ATTR_BOLD | ATTR_DIM | ATTR_ITALIC | ATTR_UNDERLINE | ATTR_REVERSE | ATTR_INVISIBLE },
	};
	for (size_t i = 0; i < sizeof off / sizeof *off; i++) {
		snprintf(s, sizeof s, "\033[1;2;3;4;7;8;9;%sm", off[i].in);
		w(vt, s);
		CHECK(vt->c.tmpl.attr == off[i].left);
	}
	for (int c = 0; c < 8; c++) {
		snprintf(s, sizeof s, "\033[%d;%dm", 30 + c, 47 - c);
		w(vt, s);
		CHECK(vt->c.tmpl.fg == (uint32_t)c && vt->c.tmpl.bg == (uint32_t)(7 - c));
		snprintf(s, sizeof s, "\033[%d;%dm", 90 + c, 107 - c);
		w(vt, s);
		CHECK(vt->c.tmpl.fg == (uint32_t)c + 8 && vt->c.tmpl.bg == (uint32_t)(15 - c));
	}
	w(vt, "\033[39m");
	CHECK(vt->c.tmpl.fg == COL_DEFAULT_FG && vt->c.tmpl.bg == 8);
	w(vt, "\033[49;1m");
	CHECK(vt->c.tmpl.bg == COL_DEFAULT_BG);
	w(vt, "\033[31;42m\033[m");
	CHECK(!vt->c.tmpl.attr && vt->c.tmpl.fg == COL_DEFAULT_FG && vt->c.tmpl.bg == COL_DEFAULT_BG);
	w(vt, "\033[1;31;42m\033[0m");
	CHECK(!vt->c.tmpl.attr && vt->c.tmpl.fg == COL_DEFAULT_FG && vt->c.tmpl.bg == COL_DEFAULT_BG);
	vt_free(vt);
}

/* VT20 */
static void test_vt20_colors(void)
{
	struct vt *vt = mk(10, 2, 0);
	static const struct { const char *in; uint32_t fg, bg; uint16_t attr; } cases[] = {
		{ "38;5;123", 123, COL_DEFAULT_BG, 0 },
		{ "48;5;7", COL_DEFAULT_FG, 7, 0 },
		{ "38;2;1;2;3", COL_RGB | 0x010203, COL_DEFAULT_BG, 0 },
		{ "48;2;255;0;16", COL_DEFAULT_FG, COL_RGB | 0xff0010, 0 },
		{ "38:5:200", 200, COL_DEFAULT_BG, 0 },
		{ "38:2:1:2:3", COL_RGB | 0x010203, COL_DEFAULT_BG, 0 },
		{ "38:2:9:1:2:3", COL_RGB | 0x010203, COL_DEFAULT_BG, 0 },
		{ "38:2::1:2:3;1", COL_RGB | 0x010203, COL_DEFAULT_BG, ATTR_BOLD },
		{ "48:5:9;4", COL_DEFAULT_FG, 9, ATTR_UNDERLINE },
		{ "58;5;3;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "58:2::1:2:3;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "1;38;9;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD | ATTR_UNDERLINE }, /* no such kind: no value */
		{ "38;7;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "38;5;255;48;2;255;255;255", 255, COL_RGB | 0xffffff, 0 },
		{ "38;5;256;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },   /* past 255: no color */
		{ "38;5;3;38;5;300", 3, COL_DEFAULT_BG, 0 },                  /* the color before stays */
		{ "48;2;300;0;0;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_UNDERLINE },
		{ "48;2;0;0;256", COL_DEFAULT_FG, COL_DEFAULT_BG, 0 },
		{ "38:5:300;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "48:2:1:2:256;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_UNDERLINE },
		{ "48:2:9:256:2:3", COL_DEFAULT_FG, COL_DEFAULT_BG, 0 },
		{ "48:2:256:1:2:3", COL_DEFAULT_FG, COL_RGB | 0x010203, 0 },  /* the color space */
		{ "38:7:1;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },   /* colons: the next one counts */
		{ "38:5;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_UNDERLINE },
		{ "1;38;5", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "1;48;2;1;2", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "38;5;1;4", 1, COL_DEFAULT_BG, ATTR_UNDERLINE },
		{ "38;5;", 0, COL_DEFAULT_BG, 0 },                             /* empty: 0 */
		{ "38:5:", 0, COL_DEFAULT_BG, 0 },
		{ "48;2;;;", COL_DEFAULT_FG, COL_RGB, 0 },
		{ "48:2:::", COL_DEFAULT_FG, COL_RGB, 0 },
	};
	char s[48];
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		snprintf(s, sizeof s, "\033[0m\033[%sm", cases[i].in);
		w(vt, s);
		if (vt->c.tmpl.fg != cases[i].fg || vt->c.tmpl.bg != cases[i].bg ||
		    vt->c.tmpl.attr != cases[i].attr || (vt->c.tmpl.ul && strncmp(cases[i].in, "58", 2))) {
			fprintf(stderr, "SGR %s: %x %x %x\n", cases[i].in, vt->c.tmpl.fg,
				vt->c.tmpl.bg, vt->c.tmpl.attr);
			CHECK(!"VT20");
		}
	}
	/* VT40. 58 is the color of the underline, as it was sent. It is taken or
	 * ignored as with 38 and 48, and 59 and SGR 0 end it. It changes neither
	 * foreground nor background. */
	static const struct { const char *in; uint32_t ul; } ul[] = {
		{ "58;5;3", 3 }, { "58:5:200", 200 }, { "58;5;0", 0 }, { "58:5:255", 255 },
		{ "58;2;255;128;0", COL_RGB | 0xff8000 },
		{ "58:2::255:128:0", COL_RGB | 0xff8000 },
		{ "58:2:255:128:0", COL_RGB | 0xff8000 },
		{ "58:2::0:0:0", COL_RGB }, { "58:2::7:7:7", COL_RGB | 0x070707 },
		{ "58:2::8:16:249", COL_RGB | 0x0810f9 }, { "58:2::255:255:255", COL_RGB | 0xffffff },
		{ "58;5;256", COL_DEFAULT_FG }, { "58;2;1;2;256", COL_DEFAULT_FG }, { "58:5", COL_DEFAULT_FG },
		{ "58;2;1;2", COL_DEFAULT_FG }, { "58;7", COL_DEFAULT_FG },
		{ "58;5;3;58;5;300", 3 }, /* the color before stays */
		{ "58;5;3;59", COL_DEFAULT_FG }, { "58:2::1:2:3;0", COL_DEFAULT_FG },
		{ "58;5;3;", COL_DEFAULT_FG }, { "58;5;3;39;49;24", 3 },
		{ "59;58;5;9", 9 }, { "58;5;3;4:3;38;5;1", 3 },
	};
	for (size_t i = 0; i < sizeof ul / sizeof *ul; i++) {
		snprintf(s, sizeof s, "\033[0m\033[%sm", ul[i].in);
		w(vt, s);
		if (vt_underline(vt, vt->c.tmpl) != ul[i].ul) {
			fprintf(stderr, "SGR %s: underline %x\n", ul[i].in, vt_underline(vt, vt->c.tmpl));
			CHECK(!"VT20");
		}
	}
	w(vt, "\033[0;58;5;3m");
	CHECK(vt->c.tmpl.fg == COL_DEFAULT_FG && vt->c.tmpl.bg == COL_DEFAULT_BG && !vt->c.tmpl.attr);
	w(vt, "\033[m");
	CHECK(!vt->c.tmpl.ul);
	vt_free(vt);

	/* A cell keeps the form and the color that it was written with: both halves
	 * of a wide character, and each cell of a run of ASCII and of REP. Erased
	 * cells have neither. DECSC and DECRC save both. */
	vt = mk(12, 3, 0);
	w(vt, "\033[4:3;58:2::255:0:0mab\xe4\xb8\x80\033[21;58;5;4mcd\033[2b\033[m"
	      "e\033[4;58;5;9m\0337\033[0mf\0338g");
	const struct cell *l = vt->line[0]->c;
	uint16_t curly = ATTR_UNDERLINE | UL_CURLY << ATTR_UL_SHIFT, dbl = ATTR_UNDERLINE | UL_DOUBLE << ATTR_UL_SHIFT;
	for (int x = 0; x < 4; x++)
		CHECK((l[x].attr & (ATTR_UNDERLINE | ATTR_UL_MASK)) == curly && vt_underline(vt, l[x]) == (COL_RGB | 0xff0000));
	CHECK((l[2].attr & ATTR_WIDE) && (l[3].attr & ATTR_WDUMMY));
	for (int x = 4; x < 8; x++)
		CHECK((l[x].attr & (ATTR_UNDERLINE | ATTR_UL_MASK)) == dbl && vt_underline(vt, l[x]) == 4);
	CHECK(!(l[8].attr & (ATTR_UNDERLINE | ATTR_UL_MASK)) && !l[8].ul);  /* e came after SGR 0 */
	/* f was written without them, and g with them, where DECRC put the cursor. */
	CHECK(l[9].cp == 'g' && (l[9].attr & (ATTR_UNDERLINE | ATTR_UL_MASK)) == ATTR_UNDERLINE && vt_underline(vt, l[9]) == 9);
	CHECK(!l[10].attr && !l[10].ul);
	w(vt, "\033[4:3;58;5;1;41m\033[1;3H\033[K\033[2;1H\033[2X\033[3;1H\033[J\033[1;1H\033[2@");
	for (int y = 0; y < 3; y++)
		for (int x = 0; x < 12; x++)
			if (!(vt->line[y]->c[x].attr & ATTR_TEXT))
				CHECK(!vt->line[y]->c[x].attr && !vt->line[y]->c[x].ul);
	CHECK(vt->line[0]->c[5].bg == 1 && !vt->line[0]->c[5].ul && !vt->line[1]->c[0].ul && !vt->line[0]->c[0].ul);
	vt_free(vt);
}

/* VT21, and what a new terminal has */
static void test_vt21_modes(void)
{
	struct vt *vt = mk(10, 4, 0);
	CHECK(vt->mode == MODE_AUTOWRAP && !vt->c.origin);
	static const struct { const char *on, *off; unsigned bit; } modes[] = {
		{ "\033[4h", "\033[4l", MODE_INSERT },
		{ "\033[?1h", "\033[?1l", MODE_APPCURSOR },
		{ "\033[?66h", "\033[?66l", MODE_APPKEYPAD },
		{ "\033=", "\033>", MODE_APPKEYPAD },
		{ "\033[?1004h", "\033[?1004l", MODE_FOCUS },
		{ "\033[?1006h", "\033[?1006l", MODE_MOUSE_SGR },
		{ "\033[?2004h", "\033[?2004l", MODE_BRACKETED },
		{ "\033[?2026h", "\033[?2026l", MODE_SYNC },
		{ "\033[?1000h", "\033[?1000l", MODE_MOUSE_BTN },
		{ "\033[?1002h", "\033[?1002l", MODE_MOUSE_DRAG },
		{ "\033[?1003h", "\033[?1003l", MODE_MOUSE_ANY },
		{ "\033[?7l", "\033[?7h", 0 },
	};
	for (size_t i = 0; i < sizeof modes / sizeof *modes; i++) {
		unsigned before = vt->mode;
		w(vt, modes[i].on);
		if (modes[i].bit)
			CHECK(vt->mode == (before | modes[i].bit));
		else
			CHECK(vt->mode == (before & ~MODE_AUTOWRAP));
		w(vt, modes[i].off);
		CHECK(vt->mode == before);
	}
	w(vt, "\033[?25l");
	CHECK(vt->mode & MODE_HIDECURSOR);
	w(vt, "\033[?25h");
	CHECK(!(vt->mode & MODE_HIDECURSOR));
	/* SM and RM only know IRM. */
	w(vt, "\033[1;2;3;5;12;20;34h");
	CHECK(vt->mode == MODE_AUTOWRAP);
	/* One mouse mode resets the other two. */
	w(vt, "\033[?1000;1002h");
	CHECK((vt->mode & MODE_MOUSE) == MODE_MOUSE_DRAG);
	w(vt, "\033[?1003;1006h");
	CHECK((vt->mode & MODE_MOUSE) == MODE_MOUSE_ANY && (vt->mode & MODE_MOUSE_SGR));
	w(vt, "\033[?1002l");
	CHECK((vt->mode & MODE_MOUSE) == 0);
	/* Origin mode: the cursor goes home. */
	w(vt, "\033[2;3r\033[4;4H\033[?6h");
	CHECK(vt->c.origin && vt->c.x == 0 && vt->c.y == 1);
	w(vt, "\033[2;2H\033[?6l");
	CHECK(!vt->c.origin && vt->c.x == 0 && vt->c.y == 0);
	vt_free(vt);
}

/* VT22 */
static void test_vt22_altscreen(void)
{
	struct vt *vt = mk(10, 3, 10);
	w(vt, "main\033[?47halt\033[?47l");
	CHECK_STR(row(vt, 0), "main");
	CHECK(vt->c.x == 7);                          /* the cursor goes along as it is */
	w(vt, "\033[?47h");
	CHECK_STR(row(vt, 0), "    alt");             /* as it was */
	w(vt, "\033[?1047l\033[?1047h");
	CHECK_STR(row(vt, 0), "");                    /* 1047 erased it on leaving */
	w(vt, "x\033[?1047l\033[2;2H\033[?1049h");
	CHECK_STR(row(vt, 0), "");                    /* 1049 erases it on entering */
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "y\033[?1049h");                        /* set again, which changes no screen */
	CHECK_STR(row(vt, 1), " y");
	w(vt, "\033[3;3H\033[?1049l");
	CHECK_STR(row(vt, 0), "main");
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[3;3H\033[?1049l");               /* and the cursor still comes back */
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	/* A switch keeps a pending wrap. If it also erases, the wrap is gone, as
	 * with ED 2. */
	static const struct { const char *in; bool wrap; } wrap[] = {
		{ "\033[?47h", true }, { "\033[?47h\033[?47l", true },
		{ "\033[?1047h", true }, { "\033[?1047h\033[?1047l", false },
		{ "\033[?1049h", false }, { "\033[?1049h\033[?1049l", true },
		{ "\033[?1049h\033[1;10Hx\033[?1049h", true }, /* set again */
	};
	for (size_t i = 0; i < sizeof wrap / sizeof *wrap; i++) {
		struct vt *v = mk(10, 3, 0);
		w(v, "0123456789");
		w(v, wrap[i].in);
		CHECK(v->c.wrapnext == wrap[i].wrap && v->c.x == 9);
		vt_free(v);
	}
	/* VT32. A switch ends a view that is scrolled back. */
	w(vt, "\r\n\n\n\n");
	vt_scroll_view(vt, 2);
	CHECK(vt->view == 2);
	w(vt, "\033[?47h");
	CHECK(vt->view == 0);
	vt_free(vt);
}

/* VT23 */
static void test_vt23_decrqm(void)
{
	struct vt *vt = mk(10, 3, 0);
	static const struct { const char *in, *want; } cases[] = {
		{ "\033[?1$p", "\033[?1;2$y" }, { "\033[?7$p", "\033[?7;1$y" },
		{ "\033[?6$p", "\033[?6;2$y" }, { "\033[?25$p", "\033[?25;1$y" },
		{ "\033[?66$p", "\033[?66;2$y" }, { "\033[?1000$p", "\033[?1000;2$y" },
		{ "\033[?1002$p", "\033[?1002;2$y" }, { "\033[?1003$p", "\033[?1003;2$y" },
		{ "\033[?1004$p", "\033[?1004;2$y" }, { "\033[?1006$p", "\033[?1006;2$y" },
		{ "\033[?2004$p", "\033[?2004;2$y" }, { "\033[?2026$p", "\033[?2026;2$y" },
		{ "\033[?47$p", "\033[?47;2$y" },
		{ "\033[?1047$p", "\033[?1047;2$y" }, { "\033[?1049$p", "\033[?1049;2$y" },
		{ "\033[?1048$p", "\033[?1048;0$y" }, { "\033[?1035$p", "\033[?1035;3$y" },
		{ "\033[?2027$p", "\033[?2027;0$y" }, { "\033[?2$p", "\033[?2;0$y" },
		{ "\033[4$p", "\033[4;2$y" }, { "\033[20$p", "\033[20;4$y" },
		{ "\033[12$p", "\033[12;3$y" }, { "\033[21$p", "\033[21;0$y" },
		{ "\033[2$p", "\033[2;4$y" }, { "\033[1$p", "\033[1;4$y" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		replybuf[0] = 0;
		w(vt, cases[i].in);
		CHECK_STR(replybuf, cases[i].want);
	}
	static const int never[] = { 3, 4, 5, 9, 12, 18, 19, 38, 40, 41, 42, 45, 60, 67, 69,
				     95, 1001, 1005, 1015, 1045 };
	char s[32], want[32];
	for (size_t i = 0; i < sizeof never / sizeof *never; i++) {
		replybuf[0] = 0;
		snprintf(s, sizeof s, "\033[?%d$p", never[i]);
		snprintf(want, sizeof want, "\033[?%d;4$y", never[i]);
		w(vt, s);
		CHECK_STR(replybuf, want);
	}
	w(vt, "\033[?1;6;25l\033[?1003;1004;1006;2004;2026;1049h\033[4h\033[2;3r\033[?6h");
	static const struct { int m; const char *want; } set[] = {
		{ 1, "2" }, { 6, "1" }, { 25, "2" }, { 1003, "1" }, { 1000, "2" }, { 1004, "1" },
		{ 1006, "1" }, { 2004, "1" }, { 2026, "1" }, { 47, "1" }, { 1047, "1" },
		{ 1049, "1" },
	};
	for (size_t i = 0; i < sizeof set / sizeof *set; i++) {
		replybuf[0] = 0;
		snprintf(s, sizeof s, "\033[?%d$p", set[i].m);
		snprintf(want, sizeof want, "\033[?%d;%s$y", set[i].m, set[i].want);
		w(vt, s);
		CHECK_STR(replybuf, want);
	}
	replybuf[0] = 0;
	w(vt, "\033[4$p");
	CHECK_STR(replybuf, "\033[4;1$y");
	vt_free(vt);
}

/* VT24 */
static void test_vt24_saved(void)
{
	struct vt *vt = mk(10, 4, 0);
	w(vt, "\033[2;3r\033[?6h\033[1;31;42m\033)0\x0e\033[2;5H\0337");
	w(vt, "\033[m\x0f\033)B\033[?6l\033[4;9H\0338");
	CHECK(vt->c.x == 4 && vt->c.y == 2 && vt->c.origin && vt->c.gl == 1 &&
	      vt->c.charset[1] == 1);
	CHECK(vt->c.tmpl.attr == ATTR_BOLD && vt->c.tmpl.fg == 1 && vt->c.tmpl.bg == 2);
	w(vt, "\033[?6l\033[r\033[m\x0f\033(B\033[1;8Habc\033[s\033[1;1H\033[u");
	CHECK(vt->c.x == 9 && vt->c.wrapnext);
	w(vt, "\033[2;2H\033[?1048h\033[3;3H\033[?1048l");
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[?47h\033[3;4H\0337\033[?47l\0338");
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[?47h\033[1;1H\0338");
	CHECK(vt->c.x == 3 && vt->c.y == 2);
	vt_free(vt);
	/* In origin mode the cursor comes back into the region as it is now, from
	 * above and from below. */
	vt = mk(10, 10, 0);
	w(vt, "\033[2;10r\033[?6h\033[1;3H\0337\033[6;9r\0338");
	CHECK(vt->c.x == 2 && vt->c.y == 5 && vt->c.origin);
	replybuf[0] = 0;
	w(vt, "\033[6n");
	CHECK_STR(replybuf, "\033[1;3R");
	w(vt, "\033[2;10r\033[8;3H\033[?1048h\033[2;4r\033[?1048l");
	CHECK(vt->c.x == 2 && vt->c.y == 3);
	/* A cursor within the region keeps its row, and so does any without origin
	 * mode. */
	w(vt, "\033[2;10r\033[6;3H\0337\033[4;9r\0338");
	CHECK(vt->c.y == 6);
	w(vt, "\033[?6l\033[2;3H\0337\033[4;9r\033[?6h\0338");
	CHECK(vt->c.y == 1 && !vt->c.origin);
	vt_free(vt);
	/* If none was saved, it goes home, as on a new terminal. */
	vt = mk(10, 4, 0);
	w(vt, "\033[1;4m\033[3;3H\0338");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !vt->c.tmpl.attr);
	vt_free(vt);
}

/* VT25 */
static void test_vt25_ris(void)
{
	struct vt *vt = mk(10, 3, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5");
	CHECK(vt->hist_count == 2);
	w(vt, "\033[?2026h\033[?1;1000;2004;25l\033[4h\033=\033(0\033[5 q\033[1;31m\033[2;3r\033[1;4H\033H\0337\033[?1049h");
	w(vt, "\033c");
	CHECK(vt->mode == MODE_AUTOWRAP && vt->cursor_style == CURSOR_BLOCK);
	CHECK(vt->top == 0 && vt->bot == 2 && vt->c.x == 0 && vt->c.y == 0);
	CHECK(!vt->c.tmpl.attr && vt->c.tmpl.fg == COL_DEFAULT_FG && !vt->c.charset[0]);
	CHECK(vt->hist_count == 2);
	CHECK_STR(row(vt, 0), "");
	w(vt, "\t");
	CHECK(vt->c.x == 8);
	w(vt, "\033[3;3H\0338");
	CHECK(vt->c.x == 0 && vt->c.y == 0);
	vt_free(vt);
}

/* VT26 */
static void test_vt26_decstr(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[?1002;1004;1006;2004;2026;1049h\033[!p");
	CHECK((vt->mode & (MODE_MOUSE_DRAG | MODE_FOCUS | MODE_MOUSE_SGR | MODE_BRACKETED |
			   MODE_SYNC | MODE_ALTSCREEN)) ==
	      (MODE_MOUSE_DRAG | MODE_FOCUS | MODE_MOUSE_SGR | MODE_BRACKETED | MODE_SYNC |
	       MODE_ALTSCREEN));
	vt_free(vt);
}

/* VT43 */
static void test_vt43_modkeys(void)
{
	struct vt *vt = mk(10, 3, 0);
	const unsigned mok = MODE_MOK1 | MODE_MOK2;
	CHECK((vt->mode & mok) == 0);
	static const struct { const char *in; unsigned want; } cases[] = {
		{ "\033[>4;1m", MODE_MOK1 }, { "\033[>4;2m", MODE_MOK2 },
		{ "\033[>4;1m", MODE_MOK1 }, { "\033[>4;0m", 0 },
		{ "\033[>4;2m\033[>4m", 0 }, { "\033[>4;2m\033[>4;m", 0 },
		{ "\033[>4;2m\033[>m", 0 }, /* in xterm this resets all of them */
		/* These change nothing. */
		{ "\033[>4;2m\033[>4;3m", MODE_MOK2 }, { "\033[>4;2m\033[>1;1m", MODE_MOK2 },
		{ "\033[>4;2m\033[>0;0m", MODE_MOK2 }, { "\033[>4;2m\033[>;m", MODE_MOK2 },
		{ "\033[>4;2m\033[>4;1;1m", MODE_MOK2 }, { "\033[>4;2m\033[>4;0 m", MODE_MOK2 },
		{ "\033[>4;2m\033[4;0m", MODE_MOK2 }, { "\033[>4;2m\033[?4;0m", MODE_MOK2 },
		/* VT26, for DECSTR, and RIS. */
		{ "\033[>4;1m\033[!p", 0 }, { "\033[>4;2m\033[!p", 0 },
		{ "\033[>4;1m\033c", 0 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		replybuf[0] = 0;
		w(vt, cases[i].in);
		CHECK((vt->mode & mok) == cases[i].want);
		CHECK_STR(replybuf, "");
	}
	vt_free(vt);
}

/* VT27 */
static void test_vt27_cursor_style(void)
{
	struct vt *vt = mk(10, 3, 0);
	CHECK(vt->cursor_style == CURSOR_BLOCK);
	static const enum cursor_style want[] = { CURSOR_BLOCK, CURSOR_BLOCK, CURSOR_BLOCK,
		CURSOR_UNDERLINE, CURSOR_UNDERLINE, CURSOR_BAR, CURSOR_BAR };
	char s[16];
	for (int i = 0; i <= 6; i++) {
		w(vt, "\033[4 q");
		snprintf(s, sizeof s, "\033[%d q", i);
		w(vt, s);
		CHECK(vt->cursor_style == want[i]);
	}
	w(vt, "\033[ q\033[5 q\033[7 q");
	CHECK(vt->cursor_style == CURSOR_BAR);
	w(vt, "\033[99 q");
	CHECK(vt->cursor_style == CURSOR_BAR);
	vt_free(vt);
}

/* VT28 */
static void test_vt28_replies(void)
{
	struct vt *vt = mk(10, 5, 0);
	static const struct { const char *in, *want; } cases[] = {
		{ "\033[c", "\033[?62;22c" }, { "\033[0c", "\033[?62;22c" }, { "\033[1c", "" },
		{ "\033[>c", "\033[>1;10;0c" }, { "\033[>0c", "\033[>1;10;0c" }, { "\033[>1c", "" },
		{ "\033[>q", "\033P>|mwt(" MWT_VERSION ")\033\\" }, { "\033[>1q", "" },
		{ "\033[5n", "\033[0n" }, { "\033[4n", "" },
		{ "\033[3;4H\033[6n", "\033[3;4R" }, { "\033[3;4H\033[?6n", "\033[?3;4R" },
		{ "\033[?5n", "" },
		{ "\033[18t", "\033[8;5;10t" }, { "\033[19t", "" }, { "\033[14t", "" },
		{ "\033[2;4r\033[?6h\033[2;3H\033[6n", "\033[2;3R" },
		{ "\033[?6h\033[?6n", "\033[?1;1R" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		replybuf[0] = 0;
		w(vt, "\033[?6l\033[r");
		w(vt, cases[i].in);
		CHECK_STR(replybuf, cases[i].want);
	}
	/* Without a write callback, there is no answer and nothing else. */
	vt->cb.write = NULL;
	replybuf[0] = 0;
	w(vt, "\033[c\033[6n");
	CHECK_STR(replybuf, "");
	vt_free(vt);
}

/* VT31 */
static void test_vt31_title(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033]0;zero\a");
	CHECK_STR(titlebuf, "zero");
	w(vt, "\033]2;two;and more\033\\");
	CHECK_STR(titlebuf, "two;and more");
	w(vt, "\033]2;\a");
	CHECK_STR(titlebuf, "");
	/* The last and the first character of each length: U+07FF, U+0800, U+FFFF,
	 * U+10000. */
	w(vt, "\033]2;\xdf\xbf" "a\xe0\xa0\x80" "b\xef\xbf\xbf" "c\xf0\x90\x80\x80\a");
	CHECK_STR(titlebuf, "\xdf\xbf" "a\xe0\xa0\x80" "b\xef\xbf\xbf" "c\xf0\x90\x80\x80");
	strcpy(titlebuf, "kept");
	w(vt, "\033]1;icon\a\033]3;x\a\033]7;file:///\a\033]8;;u\a\033]52;c;eA==\a");
	CHECK_STR(titlebuf, "kept");
	vt_free(vt);
}

/* VT32 */
static void test_vt32_view(void)
{
	struct vt *vt = mk(10, 3, 5);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5");
	CHECK(vt->hist_count == 2);
	vt_scroll_view(vt, 1);
	CHECK(vt->view == 1);
	vt_scroll_view(vt, 9);
	CHECK(vt->view == 2);
	CHECK_STR(row(vt, 0), "1");
	/* vt_view_abs() counts from the view, and vt_screen_abs() from the first row
	 * of the screen. */
	CHECK(vt_view_abs(vt, 0) == vt_abs_first(vt));
	CHECK(vt_view_abs(vt, 2) == vt_screen_abs(vt));
	vt_scroll_view(vt, -1);
	CHECK(vt->view == 1);
	vt_scroll_view(vt, -9);
	CHECK(vt->view == 0);
	/* The view stays on its text, until that leaves the history. */
	vt_scroll_view(vt, 2);
	w(vt, "\r\n6\r\n7\r\n8");
	CHECK(vt->view == 5 && vt->hist_count == 5);
	CHECK_STR(row(vt, 0), "1");
	w(vt, "\r\n9");
	CHECK(vt->view == 5);
	CHECK_STR(row(vt, 0), "2");
	/* ED 3 and RIS end it. */
	w(vt, "\033[3J");
	CHECK(vt->view == 0);
	w(vt, "\r\n\n\n");
	vt_scroll_view(vt, 1);
	w(vt, "\033c");
	CHECK(vt->view == 0);
	/* None on the alternate screen. */
	w(vt, "\r\n\n\n\n\033[?47h");
	vt_scroll_view(vt, 1);
	CHECK(vt->view == 0);
	vt_free(vt);
	vt = mk(10, 3, 0);
	vt_scroll_view(vt, 1);
	CHECK(vt->view == 0);
	vt_free(vt);
}

/* VT38. One line that is watched. It moves with its text, as a selection does. */
static struct {
	struct vt *vt;
	int64_t line;
	bool gone; /* it scrolled away in place */
} watch;

static void watch_line(void)
{
	int64_t lo = watch.gone ? INT64_MAX : watch.line, hi = watch.gone ? INT64_MIN : watch.line;
	vt_hold(watch.vt, lo, hi);
	vt_watch(watch.vt, lo, hi);
}

static void watch_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	CHECK(watch.line >= lo && watch.line <= hi); /* it comes for no other line (VT39) */
	watch.line -= n;
	watch.gone = watch.line < lo || watch.line > hi;
	watch_line();
}

static void watch_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	if (watch.line >= from)
		watch.line += n;
	watch_line();
}

/* VT38. Checks which lines out changes, in cols x rows after setup. Each line that
 * there is then, and two above the history, is watched in a terminal of its own.
 *
 * want has one character for each line, where its text is after out: 'x' if it
 * changed. Lines before '|' are above the screen, and the last of them is right
 * above it. After '>' come those that scrolled away in place, from the first one on.
 * What want leaves out did not change. "*" means that the screen was switched. */
static void changed_lines(const char *what, int cols, int rows, int hist, const char *setup,
			  const char *out, const char *want)
{
	static const struct vt_callbacks cb = { .moved = watch_moved, .renumber = watch_renumber };
	const char *bar = strchr(want, '|'), *went = strchr(want, '>');
	bool all = !strcmp(want, "*");
	int len = (int)(went ? went - want : (int64_t)strlen(want)), x = 0, seen = 0, gone = 0;
	for (const char *p = want; *p; p++)
		x += *p == 'x';
	for (int i = 0;; i++) {
		struct vt *vt = watch.vt = vt_new(cols, rows, hist, &cb);
		w(vt, setup);
		vt_changed_start(vt);
		watch.line = vt_abs_first(vt) - 2 + i;
		watch.gone = false;
		if (watch.line >= (int64_t)vt->scrolled + rows) {
			vt_free(vt);
			break;
		}
		watch_line();
		CHECK(!vt_changed(vt) && !vt_switched(vt)); /* nothing yet */
		w(vt, out);
		bool exp = false, got = vt_changed(vt);
		if (!all && !watch.gone) {
			int64_t k = watch.line - (int64_t)vt->scrolled + (bar - want);
			k += k >= bar - want; /* not the bar itself */
			exp = k >= 0 && k < len && want[k] == 'x';
		} else if (watch.gone) {
			gone++;
			exp = went && gone <= (int)strlen(went + 1) && went[gone] == 'x';
		}
		seen += exp;
		if ((!all && got != exp) || vt_switched(vt) != all) {
			fprintf(stderr, "VT38 %s: line %lld%s %s, %s\n", what,
				(long long)(watch.line - (int64_t)vt->scrolled), watch.gone ? " (gone)" : "",
				got ? "changed" : "did not change", vt_switched(vt) ? "switched" : "not switched");
			CHECK(!"VT38");
		}
		checks++;
		vt_changed_start(vt);
		CHECK(!vt_changed(vt) && !vt_switched(vt)); /* nothing until more output */
		vt_free(vt);
	}
	if (!all && seen != x) {
		fprintf(stderr, "VT38 %s: %d of the %d changed lines of the test were there before\n", what, seen, x);
		CHECK(!"VT38");
	}
}

/* The same in 10x5, where the screen rows want_lo to want_hi changed, as they are
 * after out. want_lo > want_hi means none, and ALL a switch of the screen. */
#define ALL -1000, 1000
static void changed_case(const char *what, int hist, const char *setup, const char *out,
			 int want_lo, int want_hi)
{
	char want[16] = "*";
	if (want_lo > -1000) {
		want[0] = want_lo == -1 ? 'x' : '.';
		want[1] = '|';
		for (int y = 0; y < 5; y++)
			want[2 + y] = y >= want_lo && y <= want_hi ? 'x' : '.';
		want[7] = 0;
	}
	changed_lines(what, 10, 5, hist, setup, out, want);
}

static void changed_mask(const char *what, const char *setup, const char *out, const char *want)
{
	changed_lines(what, 10, 5, 100, setup, out, want);
}

static void test_vt38_changed(void)
{
	changed_case("a character", 100, "", "x", 0, 0);
	changed_case("REP", 100, "\033[3;1H", "a\033[3b", 2, 2);
	changed_case("REP alone", 100, "\033[3;1Ha", "\033[3b", 2, 2);
	changed_case("DEC graphics", 100, "\033(0\033[4;1H", "q", 3, 3);
	changed_case("a line that wraps", 100, "\033[2;8H", "abcdef", 1, 2);
	changed_case("a move of the cursor", 100, "x", "\033[3;4H\r\b\t", 1, 0);
	changed_case("DECSCUSR", 100, "x", "\033[4 q", 1, 0);
	changed_case("a soft reset", 100, "x", "\033[!p", 1, 0);
	changed_case("EL", 100, "\033[2;3H", "\033[K", 1, 1);
	changed_case("ECH", 100, "\033[3;1H", "\033[2X", 2, 2);
	changed_case("ICH", 100, "\033[4;1H", "\033[@", 3, 3);
	changed_case("DCH", 100, "\033[4;1H", "\033[P", 3, 3);
	changed_case("ED 0", 100, "\033[3;2H", "\033[J", 2, 4);
	changed_case("ED 1", 100, "\033[2;2H", "\033[1J", 0, 1);
	changed_case("ED 2", 100, "", "\033[2J", 0, 4);
	changed_case("IL", 100, "\033[3;1H", "\033[L", 1, 0);
	changed_case("DL", 100, "\033[2;1H", "\033[M", 1, 0);
	changed_case("SU in a region", 100, "\033[2;4r", "\033[S", 1, 0);
	changed_case("SD in a region", 100, "\033[2;4r", "\033[T", 1, 0);
	/* No line changes, not even the new rows: scrolled twice at once, and again
	 * after the start. */
	changed_case("a region scrolled twice", 100, "\033[2;4r\033[4;1H", "\n\n", 1, 0);
	changed_case("SD twice", 100, "\033[2;4r", "\033[T\033[T", 1, 0);
	changed_case("a region again after the start", 100, "\033[2;4r\033[4;1H\n", "\033[4;1H\n", 1, 0);
	changed_case("a region below the first row", 100, "\033[2;4r\033[4;1H", "\n", 1, 0);
	changed_case("the screen into the history", 100, "\033[5;1H", "\n\n", 1, 0);
	changed_case("SU into the history", 100, "", "\033[2S", 1, 0);
	changed_case("the screen without a history", 0, "\033[5;1H", "\n", 1, 0);
	changed_case("RIS", 100, "\033[3;3H", "\033c", 0, 4);
	changed_case("RIS on the alternate screen", 100, "\033[?1049h", "\033c", ALL);
	changed_case("the alternate screen", 100, "", "\033[?1049hx", ALL);
	changed_case("the alternate screen scrolls", 100, "\033[?1049h\033[5;1H", "\n", 1, 0);
	changed_case("a line changed, then into the history", 100, "", "x\033[5;1H\n", -1, -1);
	changed_case("a region in place, then one into the history", 100, "",
		     "\033[4;5r\033[5;1H\n\033[1;3r\033[3;1H\n", 1, 0);
	changed_case("on the alternate screen and back", 100, "",
		     "a\033[?1049h\033[3;1Hb\033[?1049l", ALL);
	/* There and back at once, from either screen and with each mode. */
	changed_case("1049 there and back", 100, "\033[?1049h", "\033[?1049l\033[?1049h", ALL);
	changed_case("1047 there and back", 100, "", "\033[?1047h\033[?1047l", ALL);
	changed_case("47 there and back", 100, "\033[?47h", "\033[?47l\033[?47h", ALL);
	changed_case("the screen shown asked for again", 100, "\033[?1049h", "\033[?1049h\033[?47h", 1, 0);
	/* The lines between two that changed did not change: on the screen, in a
	 * region, and in the history. */
	changed_mask("above and below", "", "\033[1;1Hx\033[5;1Hy", "|x...x");
	changed_mask("a region and a line below", "\033[2;3r", "\033[3;1H\n\033[5;1Hy",
		     "|....x");
	/* A region scrolls in place, then the screen into the history, and then the
	 * region again. */
	changed_mask("a region, the screen, the region", "",
		     "\033[2;4r\033[4;1H\n\033[r\033[5;1H\n\033[2;4r\033[4;1H\n", ".|.....");
	changed_mask("into the history with a line between", "",
		     "a\033[5;1Hb\n\n\n\n\n", "x...x|.....");
	/* J7. The newest line of the history went on in the screen. ED from the
	 * first cell and RIS end it, so it changed. EL does not. */
	changed_mask("ED 2 behind a line that went on", "abcdefghijkl\033[5;1H\n", "\033[2J", "x|xxxxx");
	changed_mask("ED 0 from the first cell behind it", "abcdefghijkl\033[5;1H\n",
		     "\033[1;1H\033[J", "x|xxxxx");
	changed_mask("ED 1 behind it", "abcdefghijkl\033[5;1H\n", "\033[1;1H\033[1J", "x|x....");
	changed_mask("RIS behind it", "abcdefghijkl\033[5;1H\n", "\033c", "x|xxxxx");
	changed_mask("EL in the first row behind it", "abcdefghijkl\033[5;1H\n", "\033[1;1H\033[K",
		     ".|x....");
	/* ED 3 changes the lines that it erases from the history. Then one more goes
	 * in. */
	changed_mask("ED 3, then a line into the history", "\033[5;1H\n\n",
		     "\033[3J\033[1;1Hc\033[5;1H\n", "xxx|.....");

	/* A scroll in place changes no line. A line that had changed counts as
	 * changed where its text goes, also if it scrolls away. */
	changed_mask("a changed row goes up with its text", "\033[2;4r", "\033[3;1Hx\033[S", "|.x...");
	changed_mask("a changed row goes down with its text", "\033[2;4r", "\033[3;1Hx\033[T", "|...x.");
	changed_mask("a changed row scrolled out, SU", "\033[2;4r", "\033[2;1Hx\033[S", "|.....>x");
	changed_mask("a changed row scrolled out, SD", "\033[2;4r", "\033[4;1Hx\033[T", "|.....>x");
	/* SEL8. A row whose line ends or goes on other than before is copied
	 * differently, so it changed. That is the row above a region that scrolls,
	 * up or down; the last row of a region that scrolls up; the last one that
	 * stays in a region that scrolls down; and the newest line of the history
	 * above a screen that scrolls down, whether it is older than the start or
	 * not. A line that changed before that one must not be lost. */
	changed_mask("the row above a region scrolled up", "abcdefghijkl\033[2;4r", "\033[S", "|x....");
	changed_mask("the row above a region scrolled down", "abcdefghijkl\033[2;4r", "\033[T", "|x....");
	changed_mask("the last row of a region scrolled up", "\033[3;1Habcdefghijkl\033[2;3r", "\033[S",
		     "|.x...");
	changed_mask("the last row that stays, scrolled down", "\033[4;1Habcdefghijkl", "\033[T", "|....x");
	changed_mask("no join, no change: SU, SD", "ab\r\ncd\r\nef\033[2;3r", "\033[S\033[T", "|.....");
	changed_mask("the history's newest, the screen scrolled down", "\033[5;1Habcdefghijkl\n\n\n\n",
		     "\033[T", "....x|.....");
	changed_mask("the newest went in since the start", "\033[5;1Habcdefghijkl\n\n\n",
		     "\033[5;1H\n\033[T", "....x|.....");
	changed_mask("a changed line before it in the history", "\033[5;1Habcdefghijkl\n\n",
		     "\033[1;1Hz\033[5;1H\n\n\033[T", "...xx|.....");
	changed_mask("the history's newest ends its line, the screen scrolled down", "\033[5;1H\n\n",
		     "\033[T", "..|.....");
	/* A character that does not fit makes its row go on: a wide one in the last
	 * column, or any after a full row. If the row went on in the same way
	 * before, it did not change. */
	changed_mask("a wide character that does not fit", "ab", "\033[1;10H\xe4\xb8\x80", "|xx...");
	changed_mask("the character after a full row", "abcdefghij", "k", "|xx...");
	changed_mask("the same join again", "\033[1;10H\xe4\xb8\x80", "\033[1;10H\xe4\xb8\x80", "|.x...");

	/* A region scrolls into the history from the first row. A line below it that
	 * changed goes with its text, and the lines of the region did not change. */
	changed_mask("a region into the history, a line below", "\033[1;3r", "\033[5;1Hy\033[3;1H\n\n",
		     "..|....x");
	/* Two ED 3 with lines in between: all of their lines changed. */
	changed_mask("ED 3 twice", "\033[5;1H\n\n", "\033[3J\033[5;1H\n\n\n\033[3J", "xxxxx|.....");
	/* Of the lines that scroll away in place, each counts by itself: the first
	 * and the last, and none that did not change. Up and down, in one scroll or
	 * in two. */
	changed_mask("the first and the last that go", "", "\033[2;5r\033[2;1Hx\033[4;1Hy\033[3S", "|.....>x.x");
	changed_mask("the last that goes, one behind it", "\033[2;5r", "\033[3;1Hx\033[4;1Hy\033[2S",
		     "|.x...>.x");
	changed_mask("the first that goes down", "\033[2;5r", "\033[3;1Hx\033[4;1Hy\033[2T", "|....x>x.");
	changed_mask("gone in the second scroll", "\033[2;5r", "\033[3;1Hx\033[S\033[S", "|.....>.x");
	changed_mask("changed between two scrolls", "\033[2;5r", "\033[S\033[2;1Hx\033[S", "|.....>.x");

	/* Lines that changed and then fall out of a full history still count, and no
	 * others do. */
	changed_lines("two that fell out", 10, 5, 3, "", "\033[1;1Hx\033[3;1Hy\033[5;1H\n\n\n\n\n\n\n\n",
		      "x.x.....|.....");
	changed_lines("lines that fall out unchanged", 10, 5, 3, "x\033[5;1H\n\n\n", "\n\n\n\n\n", "|.....");
	changed_lines("one, after others before the start", 10, 5, 3, "\033[1;1Hx\033[5;1H\n\n\n\n\n",
		      "\033[1;1Hy\033[5;1H\n\n\n\n\n\n", "x.....|.....");
	changed_lines("ED 3, not those gone before it", 10, 5, 3, "\033[5;1H\n\n\n\n\n\n\n\n", "\033[3J",
		      "xxx|.....");
	changed_lines("changed before the start, then out", 10, 5, 3, "\033[1;1Hx\033[5;1H\n", "\n\n\n", "|.....");
	changed_lines("changed, then ED 3, then its slot taken", 5, 2, 2, "", "a\r\n\n\033[3J\n\n\nb\n\n\n\n",
		      "x.......|..");
	/* ED 2 ends the newest line of the history, so that one changed, and not the
	 * one before it. */
	changed_lines("the newest before ED 2", 10, 5, 10, "\033[4;1Hx\033[5;1Habcdefghijkl\n\n\n\n", "\033[2J",
		      "....x|xxxxx");

	/* Several lines watched: they meet the changed one at either end, or there
	 * are none, or they lie beside it, or too far away for an int. */
	static const struct { int64_t lo, hi; bool changed; } of[] = {
		{ 2, 2, true }, { 0, 2, true }, { 2, 4, true }, { 0, 4, true }, { INT64_MIN, INT64_MAX, true },
		{ INT64_MIN, 2, true }, { 2, INT64_MAX, true }, { 0, 1, false }, { 3, 4, false },
		{ INT64_MIN, 1, false }, { 3, INT64_MAX, false }, { 3, 2, false }, { INT64_MAX, INT64_MIN, false },
		{ ((int64_t)1 << 32) + 2, ((int64_t)1 << 32) + 2, false },
		{ -((int64_t)1 << 32) + 2, -((int64_t)1 << 32) + 2, false },
	};
	for (size_t i = 0; i < sizeof of / sizeof *of; i++) {
		struct vt *vt = mk(10, 5, 3);
		vt_watch(vt, of[i].lo, of[i].hi);
		w(vt, "\033[3;1Hx");
		CHECK(vt_changed(vt) == of[i].changed);
		/* What changed stays so, if other lines are watched then, or none. */
		vt_watch(vt, INT64_MAX, INT64_MIN);
		CHECK(vt_changed(vt) == of[i].changed);
		vt_changed_start(vt);
		w(vt, "\033[3;1Hy");
		CHECK(!vt_changed(vt));
		vt_free(vt);
	}
	/* ED 3 without a line in the history changes none, not even the first row. */
	struct vt *vt = mk(10, 5, 3);
	vt_watch(vt, -1, 0);
	w(vt, "\033[3J");
	CHECK(!vt_changed(vt));
	vt_free(vt);
	/* Without memory for it, a line goes into the history empty. So it changed,
	 * unless it was empty, and the next line did not. */
	static const struct { int line; const char *text; bool changed; } lost[] = {
		{ 0, "ab", true }, { 1, "ab", false }, { 0, "", false },
	};
	for (size_t i = 0; i < sizeof lost / sizeof *lost; i++) {
		vt = mk(10, 5, 3);
		w(vt, lost[i].text);
		w(vt, "\r\ncd\033[5;1H");
		vt_changed_start(vt);
		vt_watch(vt, lost[i].line, lost[i].line);
		countdown = 0;
		injected = false;
		w(vt, "\n");
		countdown = -1;
		int len = -1;
		vt_abs_line(vt, 0, &len);
		CHECK(injected && vt->hist_count == 1 && len == 0);
		CHECK(vt_changed(vt) == lost[i].changed);
		vt_free(vt);
	}
	/* A new terminal watches no line. */
	vt = mk(10, 5, 3);
	w(vt, "x\033[2J\033c");
	CHECK(!vt_changed(vt));
	vt_free(vt);

	/* A resize begins anew, after output and after a switch of the screen. */
	vt = mk(10, 5, 100);
	vt_watch(vt, INT64_MIN, INT64_MAX);
	w(vt, "x");
	CHECK(vt_changed(vt) && vt_resize(vt, 12, 6) && !vt_changed(vt));
	w(vt, "\033[?1049h\033[?1049l");
	CHECK(vt_switched(vt) && vt_resize(vt, 6, 5) && !vt_switched(vt) && !vt_changed(vt));
	vt_free(vt);
}

/* VT39. Checks what a scroll in place tells. The lines count from s, which is
 * vt->scrolled. */
static void moved_case(const char *what, bool alt, int hist, const char *setup, const char *out,
		       const char *want_fmt)
{
	struct vt *vt = mk(10, 6, hist);
	if (alt)
		w(vt, "\033[?1049h");
	w(vt, setup);
	evlog[0] = 0;
	w(vt, out);
	/* want_fmt has one "m lo hi n;" for each move, with rows of the screen for
	 * lo and hi. */
	char want[256] = "";
	int lo, hi, n, used;
	for (const char *p = want_fmt; sscanf(p, " m %d %d %d;%n", &lo, &hi, &n, &used) == 3; p += used) {
		size_t l = strlen(want);
		snprintf(want + l, sizeof want - l, "m %lld %lld %d;",
			 (long long)vt->scrolled + lo, (long long)vt->scrolled + hi, n);
	}
	/* Only the moves: test_renumber() checks the others. */
	char got[sizeof evlog] = "";
	for (const char *p = evlog; *p; p = strchr(p, ';') + 1)
		if (*p == 'm')
			strncat(got, p, (size_t)(strchr(p, ';') + 1 - p));
	if (strcmp(got, want)) {
		fprintf(stderr, "VT39 %s: told \"%s\", expected \"%s\"\n", what, got, want);
		CHECK(!"VT39");
	}
	checks++;
	vt_free(vt);
}

/* VT46 */
static void test_vt46_sync_stop(void)
{
	struct vt *vt = mk(10, 3, 0);
	static const char out[] = "\033[?2026hab\033[?2026lcd\033[?2026hef\033[?2026lgh";
	size_t n = strlen(out);
	CHECK(vt_write(vt, out, n) == n);
	CHECK_STR(row(vt, 0), "abcdefgh");
	w(vt, "\033c");
	vt_set_sync_stop(vt, true);
	/* VT49. A newer whole picture follows in the same call, so it does not stop
	 * at the first one. */
	CHECK(vt_write(vt, out, n) == n - 2 && vt_sync_stopped(vt));
	CHECK_STR(row(vt, 0), "abcdef");
	w(vt, "\033c");
	/* This call ends before the second reset, so it stops at the first. */
	size_t k = vt_write(vt, out, n - 3);
	CHECK(k == strlen("\033[?2026hab\033[?2026l"));
	CHECK(vt_sync_stopped(vt));
	CHECK_STR(row(vt, 0), "ab");
	CHECK(!(vt->mode & MODE_SYNC));
	size_t k2 = vt_write(vt, out + k, n - k);
	CHECK(k2 == strlen("cd\033[?2026hef\033[?2026l"));
	CHECK_STR(row(vt, 0), "abcdef");
	CHECK(vt_write(vt, out + k + k2, n - k - k2) == n - k - k2);
	CHECK(!vt_sync_stopped(vt));
	CHECK_STR(row(vt, 0), "abcdefgh");
	/* A reset while 2026 is reset does not stop, nor does RIS. If a sequence
	 * resets another mode after 2026, the stop comes only after it. */
	w(vt, "\033c");
	static const char none[] = "\033[?2026lx\033[?2026h\033cy";
	CHECK(vt_write(vt, none, strlen(none)) == strlen(none));
	CHECK(!vt->sync_ended);
	static const char two[] = "\033[?2026h\033[?2026;1049lz";
	CHECK(vt_write(vt, two, strlen(two)) == strlen(two) - 1);
	CHECK(vt->sync_ended); /* set and reset in one call stops too */
	CHECK(vt_write(vt, "z", 1) == 1 && !vt->sync_ended);
	CHECK(!(vt->mode & (MODE_SYNC | MODE_ALTSCREEN)));
	vt_free(vt);

	/* VT39. Moves are told before the stop. */
	static const struct { const char *out, *want; } told[] = {
		{ "\033[?2026h\033[2;4r\033[4;1H\n\033[?2026lx", "m 1 3 1;" },
		{ "\033[?2026h\033[1;3r\033[3;1H\n\033[?2026lx", "r 3 1;" },
	};
	for (size_t i = 0; i < sizeof told / sizeof *told; i++) {
		vt = mk(10, 4, 10);
		w(vt, "a\r\nb\r\nc\r\nd");
		vt_set_sync_stop(vt, true);
		n = strlen(told[i].out);
		CHECK(vt_write(vt, told[i].out, n) == n - 1);
		CHECK_STR(evlog, told[i].want);
		vt_free(vt);
	}
}

/* VT50. Called on after each stop, the result is as without stops. */
static void test_vt50_work_stop(void)
{
	/* On 100x40, a REP of 65535 is cut to 81 rows (W1), which is 8100 cells and
	 * the rest of a row: 8135. So the ninth one passes 65536. */
	static const char rep[] = "x\033[65535b";
	enum { REPS = 20, LEN = sizeof rep - 1 };
	char out[REPS * LEN + 3];
	for (int i = 0; i < REPS; i++)
		memcpy(out + i * LEN, rep, LEN);
	memcpy(out + REPS * LEN, "end", 3);
	struct vt *whole = mk(100, 40, 50), *vt = mk(100, 40, 50);
	CHECK(vt_write(whole, out, sizeof out) == sizeof out);
	vt_set_work_stop(vt, true);
	CHECK(vt_write(vt, out, sizeof out) == 9 * LEN && !vt_sync_stopped(vt));
	/* Each call counts from 0. */
	CHECK(vt_write(vt, out + 9 * LEN, sizeof out - 9 * LEN) == 9 * LEN);
	CHECK(vt_write(vt, out + 18 * LEN, sizeof out - 18 * LEN) == 2 * LEN + 3);
	static const struct fuzz_said none;
	CHECK(fuzz_same(whole, vt, &none, &none));
	/* Eight of them do not stop it, however much else there is. */
	CHECK(vt_write(vt, out, 8 * LEN) == 8 * LEN);
	/* Wide characters: 8000 cells each time, and the ninth stops. */
	static const char wide[] = "\xe4\xb8\xad\033[4000b";
	for (int i = 0; i < 12; i++)
		memcpy(out + i * 10, wide, 10);
	CHECK(vt_write(vt, out, 120) == 90);
	for (int i = 0; i < REPS; i++)
		memcpy(out + i * LEN, rep, LEN);
	/* Exactly 65536 cells stop it: 64 times 1024. */
	struct vt *even = mk(64, 40, 50);
	vt_set_work_stop(even, true);
	char exact[64 * 8 + 1];
	for (int i = 0; i < 64; i++)
		memcpy(exact + i * 8, "x\033[1024b", 8);
	exact[sizeof exact - 1] = 'y';
	CHECK(vt_write(even, exact, sizeof exact) == sizeof exact - 1);
	vt_free(even);
	/* VT46. After such a stop, the end of a picture still stops it. */
	vt_set_sync_stop(vt, true);
	CHECK(vt_write(vt, out, 9 * LEN) == 9 * LEN);
	CHECK(vt_write(vt, "\033[?2026h\033[?2026lx", 17) == 16 && vt_sync_stopped(vt));
	/* VT49. Both in one read: a REP within a picture stops it, and the picture
	 * ends later as always. A picture with a newer one behind the REP is
	 * skipped, as without the stop in between. */
	enum { SETS = 8, MUCH = 9 * LEN };
	char two[3 * SETS + MUCH + 3 + 2 * SETS];
	memcpy(two, "\033[?2026h", SETS);
	memcpy(two + SETS, out, MUCH);
	memcpy(two + SETS + MUCH, "\033[?2026lx", SETS + 1);
	size_t n = SETS + MUCH + SETS + 1;
	CHECK(vt_write(vt, two, n) == SETS + MUCH && !vt_sync_stopped(vt));
	CHECK(vt_write(vt, two + SETS + MUCH, SETS + 1) == SETS && vt_sync_stopped(vt));
	memcpy(two, "\033[?2026h\033[?2026l", 2 * SETS);
	memcpy(two + 2 * SETS, out, MUCH);
	memcpy(two + 2 * SETS + MUCH, "\033[?2026h\033[?2026lx", 2 * SETS + 1);
	n = 4 * SETS + MUCH + 1;
	CHECK(vt_write(vt, two, n) == 2 * SETS + MUCH && !vt_sync_stopped(vt));
	CHECK(vt_write(vt, two + 2 * SETS + MUCH, 2 * SETS + 1) == 2 * SETS && vt_sync_stopped(vt));
	vt_free(whole);
	vt_free(vt);
}

/* VT50. Rows that scroll away or are erased count as well, in a region only its own.
 * A stop at a picture does not reset the count. */
static void test_vt50_rows(void)
{
	/* 128x64 are 8192 cells, so eight screens stop it. */
	static const struct { const char *before, *out; int n; } rows[] = {
		{ "", "\033[99S", 8 }, { "", "\033[99T", 8 },
		{ "", "\033[32S", 16 }, { "", "\033[32T", 16 },
		{ "\033[33;64r", "\033[99S", 16 }, { "\033[33;64r", "\033[99T", 16 },
		{ "\033[H", "\033[99L", 8 }, { "\033[H", "\033[99M", 8 },
		{ "\033[33H", "\033[99L", 16 }, { "\033[33H", "\033[99M", 16 },
		{ "\033[H", "\033[16L", 32 }, { "\033[H", "\033[16M", 32 },
		{ "\033[H", "\033[J", 8 }, { "\033[33H", "\033[J", 16 },
		{ "\033[64H", "\033[1J", 8 }, { "\033[32H", "\033[1J", 16 },
		{ "", "\033[2J", 8 },
		{ "\033[33;64r\033[H", "\033[99L", 0 }, /* outside: nothing */
		{ "", "\033[3J", 0 }, { "", "\033[K", 0 }, { "", "\n", 0 },
		{ "", "\033[*y", 8 }, { "", "\033[y", 0 }, { "", "\033[$y", 0 }, /* DECRQCRA */
	};
	static const struct fuzz_said none;
	for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
		struct vt *whole = mk(128, 64, 100), *vt = mk(128, 64, 100);
		char out[40 * 8];
		size_t len = strlen(rows[i].out);
		for (int k = 0; k < 40; k++)
			memcpy(out + (size_t)k * len, rows[i].out, len);
		w(whole, "\033[41m");
		w(vt, "\033[41m");
		vt_allow_checksum(whole, true);
		vt_allow_checksum(vt, true);
		w(whole, rows[i].before);
		w(vt, rows[i].before);
		vt_set_work_stop(vt, true);
		size_t got = vt_write(vt, out, 40 * len);
		CHECK(got == (rows[i].n ? (size_t)rows[i].n : 40) * len);
		for (size_t k; got < 40 * len; got += k)
			k = vt_write(vt, out + got, 40 * len - got);
		vt_write(whole, out, 40 * len);
		CHECK(fuzz_same(whole, vt, &none, &none));
		vt_free(whole);
		vt_free(vt);
	}
	/* VT29. If it is not allowed, DECRQCRA reads nothing. */
	struct vt *mute = mk(640, 180, 0);
	vt_set_work_stop(mute, true);
	CHECK(vt_write(mute, "\033[*y\033[*y", 8) == 8);
	vt_free(mute);
	/* A picture ends after each screenful, in a form that VT49 does not look
	 * for. So it stops at each picture, and at the eighth screenful even before
	 * the picture's end. */
	static const char pic[] = "\033[?2026h\033[2J\033[?2026;25l";
	enum { PIC = sizeof pic - 1 };
	char out[12 * PIC];
	for (int k = 0; k < 12; k++)
		memcpy(out + k * PIC, pic, PIC);
	struct vt *vt = mk(128, 64, 100);
	vt_set_sync_stop(vt, true);
	vt_set_work_stop(vt, true);
	size_t at = 0;
	do
		at += vt_write(vt, out + at, sizeof out - at);
	while (vt_sync_stopped(vt) && at < sizeof out);
	CHECK(at == 7 * PIC + 12);
	vt_free(vt);
}

/* VT46. Called on after each stop, the result is as without stops. This tries random
 * output in random reads, as term_write() writes them. */
static void test_vt46_random(void)
{
	static const char *const sync[] = {
		"\033[?2026h", "\033[?2026l", "\033[?2026h", "\033[?2026l", "\033[?2026h\033[?2026l",
		"\033[?2026;1049h", "\033[?2026;1049l", "\033[?25;2026l", "\033[?20\a26l",
		"\033[?2026\177l", "\033[?2026", "\033c", "\033\030c", "\033\177c", "\033[!p",
	};
	static char buf[4000];
	long stops = 0;
	for (long seed = 1; seed <= 300; seed++) {
		fuzz_state = (unsigned long long)seed * 0x9E3779B97F4A7C15ULL + 46;
		for (int i = 0; i < 5; i++)
			fuzz_rand();
		int cols = 1 + fuzz_rand() % 40, rows = 1 + fuzz_rand() % 12;
		size_t n = 0;
		while (n + 64 < sizeof buf) {
			const char *f = fuzz_rand() % 3 ? fuzz_frags[fuzz_rand() % (sizeof fuzz_frags / sizeof *fuzz_frags)]
							: sync[fuzz_rand() % (sizeof sync / sizeof *sync)];
			memcpy(buf + n, f, strlen(f));
			n += strlen(f);
		}
		static struct fuzz_said sw, ss;
		sw = (struct fuzz_said){ .replies = 0xcbf29ce484222325ull };
		ss = sw;
		struct vt_callbacks cbw = { .write = fuzz_write, .title = fuzz_title, .ud = &sw };
		struct vt_callbacks cbs = { .write = fuzz_write, .title = fuzz_title, .ud = &ss };
		struct vt *whole = vt_new(cols, rows, 50, &cbw), *stop = vt_new(cols, rows, 50, &cbs);
		vt_set_sync_stop(stop, true);
		vt_write(whole, buf, n);
		const char *why = NULL;
		for (size_t i = 0; i < n && !why;) {
			size_t left = 1 + fuzz_rand() % 600;
			left = left > n - i ? n - i : left;
			while (left && !why) {
				size_t k = vt_write(stop, buf + i, left);
				if (!k || k > left)
					why = "bytes taken that were not there, or none";
				else if (stop->sync_ended ? (stop->mode & MODE_SYNC) != 0 : k != left)
					why = "a stop where no reset ended 2026";
				stops += stop->sync_ended;
				i += k;
				left -= k > left ? left : k;
			}
		}
		if (!why && (!fuzz_same(whole, stop, &sw, &ss) || whole->sync_n != stop->sync_n))
			why = "the stops change the result";
		checks++;
		if (why)
			fuzz_report(seed, "VT46 stops", why);
		vt_free(whole);
		vt_free(stop);
	}
	CHECK(stops > 1000); /* there must have been some */
}

/* VT49 */
static void test_sync_newer(void)
{
#define NEWER(lit) sync_newer(lit, sizeof lit - 1)
	CHECK(!NEWER(""));
	CHECK(NEWER("\033[?2026hx\033[?2026l"));
	CHECK(NEWER("y\033[?2026l\033[?2026hx\033[?2026lz"));
	/* A reset without a set before it ends nothing. */
	CHECK(!NEWER("\033[?2026l"));
	CHECK(!NEWER("\033[?2026l\033[?2026h"));
	CHECK(!NEWER("\033[?2026l\033[?2026hx"));
	/* A set at the very end, and a reset there. */
	CHECK(!NEWER("x\033[?2026h"));
	CHECK(NEWER("\033[?2026h\033[?2026l"));
	/* A set or a reset among other parameters, or a split one, is not found.
	 * Then the picture is drawn. */
	CHECK(!NEWER("\033[?2026hx\033[?2026"));
	CHECK(!NEWER("\033[?25;2026hx\033[?2026l"));
	CHECK(!NEWER("\033[?2026hx\033[?2026$p")); /* asks for the mode, and does not reset it */
	/* What is behind the end, from a read before, is not looked at. */
	CHECK(!sync_newer("\033[?2026h\033[?2026l", 15));
	CHECK(!sync_newer("\033[?2026h\033[?2026l", 7));
	/* Nor is anything behind an ESC in the last byte. These are copies with
	 * nothing behind them, for the sanitizers. */
	static const char *const cut[] = { "\033[?2026h\033", "\033[?2026", "\033[?2026h\033[?2026" };
	for (size_t i = 0; i < sizeof cut / sizeof *cut; i++) {
		size_t n = strlen(cut[i]);
		char *last = malloc(n);
		CHECK(last != NULL);
		if (!last)
			break;
		memcpy(last, cut[i], n);
		CHECK(!sync_newer(last, n));
		free(last);
	}
	/* A RIS resets 2026, so a reset after it ends nothing, even if 2026 is set
	 * at the end. After a RIS, a set begins a new picture. */
	CHECK(!NEWER("\033[?2026h\033c\033[?2026l"));
	CHECK(!NEWER("\033[?2026hx\033cy\033[?2026l\033[?2026hz"));
	CHECK(NEWER("\033[?2026h\033c\033[?2026hx\033[?2026l"));
	CHECK(NEWER("\033[?2026hx\033[?2026l\033c"));
	/* C0 controls or DEL between ESC and c: it is still a RIS, as for the VT
	 * core. CAN and SUB end the ESC, so then there is none. */
	CHECK(!NEWER("\033[?2026h\033\0c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\nc\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\177c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\a\177\r\033c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\037c\033[?2026l")); /* U+001F is a control too */
	CHECK(NEWER("\033[?2026h\033\030c\033[?2026l"));
	CHECK(NEWER("\033[?2026h\033\032c\033[?2026l"));
	CHECK(NEWER("\033[?2026h\033 c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\033\033c\033[?2026l"));
#undef NEWER
	/* A run of ESC is read once, and not again from each ESC. That took over a
	 * second for a full read. */
	static char run[65536];
	memset(run, 033, sizeof run);
	memcpy(run, "\033[?2026h", 8);
	memcpy(run + sizeof run - 8, "\033[?2026l", 8);
	clock_t t0 = clock();
	CHECK(sync_newer(run, sizeof run));
	CHECK(clock() - t0 < CLOCKS_PER_SEC / 4);
	/* So are sets with a RIS after each. Searching from each set for its reset
	 * took 0.09 s. This does it thirty times. */
	size_t n = 0;
	for (; n + 18 <= sizeof run; n += 10)
		memcpy(run + n, "\033[?2026h\033c", 10);
	memcpy(run + n, "\033[?2026l", 8);
	t0 = clock();
	for (int i = 0; i < 30; i++)
		CHECK(!sync_newer(run, n + 8));
	CHECK(clock() - t0 < CLOCKS_PER_SEC / 2);
}

/* VT46, VT49. vt_write() must stop at each reset that ends 2026 and has no newer
 * whole picture after it, by sync_newer(), and nowhere else. A second VT core tells
 * which resets end 2026: it gets every byte alone, so nothing follows. After a reset
 * that was skipped there must be a stop at a later one, or its picture would get
 * lost. The output is random, with C0 controls and DEL anywhere in the sequences. */
static void test_vt49_stops(void)
{
#define P(lit) { lit, sizeof lit - 1 }
	static const struct { const char *s; size_t n; } piece[] = {
		/* sets and resets come three times as often as the others */
		P("\033[?2026h"), P("\033[?2026l"), P("\033[?2026h"), P("\033[?2026l"),
		P("\033[?2026h"), P("\033[?2026l"), P("\033c"), P("x"), P("\r\n"), P("\033"),
		P("\033\0c"), P("\033\nc"), P("\033\177c"), P("\033\030c"), P("\033\032c"),
		P("\033 c"), P("\033[?20\00026h"), P("\033[?2026\177l"), P("\033[?20\n26l"),
		P("\033[?25;2026l"), P("\033[?2026;25h"), P("\033["), P("\033[?"), P("\033]0;t"),
		P("\033Px"), P("\a"), P("\030"), P("\032"), P("\0"), P("\177"), P("\033\\"),
		P("\303\244"), P("\303"),
	};
#undef P
	long stops = 0, passed = 0, wrong = 0;
	fuzz_state = 88172645463325252ULL;
	for (int round = 0; round < 40000; round++) {
		char buf[512];
		size_t n = 0;
		for (int k = (int)(fuzz_rand() % 30) + 1; k > 0; k--) {
			size_t i = fuzz_rand() % (sizeof piece / sizeof *piece);
			memcpy(buf + n, piece[i].s, piece[i].n);
			n += piece[i].n;
		}
		struct vt *vt = vt_new(10, 3, 0, NULL), *each = vt_new(10, 3, 0, NULL);
		vt_set_sync_stop(vt, true);
		vt_set_sync_stop(each, true);
		size_t at = 0;
		bool ok = true, due = false; /* one was skipped, and there was no stop since */
		for (size_t i = 0; i < n; i++) {
			vt_write(each, buf + i, 1);
			if (!vt_sync_stopped(each))
				continue;
			if (sync_newer(buf + i + 1, n - i - 1)) {
				passed++;
				due = true;
				continue;
			}
			at += vt_write(vt, buf + at, n - at);
			ok = ok && vt_sync_stopped(vt) && at == i + 1;
			due = false;
			stops++;
		}
		if (at < n)
			ok = ok && vt_write(vt, buf + at, n - at) == n - at && !vt_sync_stopped(vt);
		wrong += !ok || due;
		vt_free(vt);
		vt_free(each);
	}
	if (wrong)
		fprintf(stderr, "VT49: %ld of 40000 stopped elsewhere, or no more\n", wrong);
	CHECK(!wrong);
	/* The cases must have come often enough. */
	CHECK(stops > 1000 && passed > 1000);
}

/* VT45 */
static void test_vt45_sync_n(void)
{
	struct vt *vt = mk(10, 3, 0);
	CHECK(vt_sync_n(vt) == 0);
	w(vt, "\033[?2026h");
	CHECK(vt_sync_n(vt) == 1);
	w(vt, "\033[?2026h\033[?2026;2026h\033[!p");
	CHECK(vt_sync_n(vt) == 1 && (vt->mode & MODE_SYNC));
	vt_resize(vt, 8, 2);
	CHECK(vt_sync_n(vt) == 1 && (vt->mode & MODE_SYNC));
	w(vt, "\033[?2026l\033[?2026l\033[?2026h");
	CHECK(vt_sync_n(vt) == 2);
	w(vt, "\033c");
	CHECK(vt_sync_n(vt) == 2 && !(vt->mode & MODE_SYNC));
	w(vt, "\033[?2026h");
	CHECK(vt_sync_n(vt) == 3);
	/* The display ends it: only that mode is reset, and nothing is counted. */
	unsigned mode = vt->mode;
	CHECK(vt_sync_end(vt) && vt->mode == (mode & ~MODE_SYNC) && vt_sync_n(vt) == 3);
	CHECK(!vt_sync_end(vt));
	w(vt, "\033[?1;2004h"); /* another mode does not count */
	CHECK(vt_sync_n(vt) == 3);
	vt_free(vt);
}

/* VT21, VT23, VT46. With sync_off there is no 2026, even after RIS. */
static void test_vt21_sync_off(void)
{
	struct vt *vt = mk(10, 3, 0);
	vt_set_sync_off(vt, true);
	vt_set_sync_stop(vt, true);
	replybuf[0] = 0;
	w(vt, "\033[?2026h\033[?2026$p");
	CHECK(!(vt->mode & MODE_SYNC) && vt->sync_n == 0);
	CHECK_STR(replybuf, "\033[?2026;4$y");
	static const char reset[] = "\033[?2026lz";
	CHECK(vt_write(vt, reset, strlen(reset)) == strlen(reset) && !vt->sync_ended);
	w(vt, "\033c");
	replybuf[0] = 0;
	w(vt, "\033[?2026;1049h\033[?2026$p");
	CHECK(!(vt->mode & MODE_SYNC) && (vt->mode & MODE_ALTSCREEN));
	CHECK_STR(replybuf, "\033[?2026;4$y");
	w(vt, "\033[?1006;2004h");
	CHECK((vt->mode & MODE_MOUSE_SGR) && (vt->mode & MODE_BRACKETED));
	vt_free(vt);
}

/* VT39. During a callback, the VT core is as the scroll left it: the text of line l
 * is in l - n after a move, and in l + n after a renumber. This logs "m TEXT;" and
 * "r TEXT;" with its first four characters. For a move it is the line that stays at
 * the far end (hi if up, lo if down), and for a renumber the first one. */
static struct vt *told_vt;
static char told_log[128];
static void told_text(char kind, int64_t abs)
{
	int len;
	const struct cell *c = vt_abs_line(told_vt, abs, &len);
	char t[8] = "";
	for (int i = 0; c && i < len && i < 4; i++)
		t[i] = c[i].cp ? (char)c[i].cp : ' ';
	size_t l = strlen(told_log);
	snprintf(told_log + l, sizeof told_log - l, "%c %s;", kind, t);
}
static void told_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	told_text('m', (n > 0 ? hi : lo) - n);
}
static void told_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	told_text('r', from + n);
}

static void told_case(const char *what, const char *out, const char *want)
{
	struct vt_callbacks cb = { .moved = told_moved, .renumber = told_renumber };
	told_vt = vt_new(10, 30, 100, &cb);
	vt_hold(told_vt, INT64_MIN, INT64_MAX);
	char buf[32];
	for (int y = 1; y <= 30; y++) {
		snprintf(buf, sizeof buf, "\033[%d;1Hl%-3d", y, y);
		w(told_vt, buf);
	}
	told_log[0] = 0;
	w(told_vt, out);
	if (strcmp(told_log, want)) {
		fprintf(stderr, "VT39 told %s: \"%s\", expected \"%s\"\n", what, told_log, want);
		CHECK(!"VT39 told");
	}
	checks++;
	vt_free(told_vt);
}

static void test_vt39_told(void)
{
	told_case("a move alone", "\033[1;21r\033[1;1H\033M", "m l1  ;");
	told_case("a move, then a scroll into the history", "\033[1;21r\033[1;1H\033M\033[21;1H\n",
		  "m l1  ;r l22 ;");
	told_case("a renumber, then one of a shorter region",
		  "\033[1;21r\033[21;1H\n\033[1;16r\033[16;1H\n", "r l22 ;r l18 ;");
	told_case("a move below, then a scroll into the history",
		  "\033[10;26r\033[26;1H\n\033[1;21r\033[2S", "m l26 ;r l23 ;");
}

static void test_vt39_moved(void)
{
	/* The alternate screen has no history. Its rows are 0 to 5. */
	moved_case("a line feed in the last row", true, 100, "\033[6;1H", "\n", "m 0 5 1;");
	moved_case("RI in the first row", true, 100, "\033[1;1H", "\033M", "m 0 5 -1;");
	moved_case("IND in the last row", true, 100, "\033[6;1H", "\033D", "m 0 5 1;");
	moved_case("NEL in the last row", true, 100, "\033[6;1H", "\033E", "m 0 5 1;");
	moved_case("VT in the last row", true, 100, "\033[6;1H", "\v", "m 0 5 1;");
	moved_case("FF in the last row", true, 100, "\033[6;1H", "\f", "m 0 5 1;");
	moved_case("a wrap in the last row", true, 100, "\033[6;1H", "abcdefghijk", "m 0 5 1;");
	moved_case("a wrap in a region's last row", true, 100, "\033[2;4r\033[4;1H", "abcdefghijk",
		   "m 1 3 1;");
	moved_case("SU, SD", true, 100, "", "\033[2S", "m 0 5 2;");
	moved_case("SD", true, 100, "", "\033[3T", "m 0 5 -3;");
	moved_case("more than the rows there are", true, 100, "", "\033[99S", "m 0 5 6;");
	moved_case("a region", true, 100, "\033[2;4r", "\033[S", "m 1 3 1;");
	/* IL and DL move the rows from the cursor's to the last of the region. */
	moved_case("IL", true, 100, "\033[3;1H", "\033[L", "m 2 5 -1;");
	moved_case("DL", true, 100, "\033[2;4r\033[3;1H", "\033[2M", "m 2 3 2;");
	moved_case("IL outside the region", true, 100, "\033[2;4r\033[6;1H", "\033[L", "");
	/* Each scroll is told by itself, even if it continues the last one. */
	moved_case("three line feeds", true, 100, "\033[6;1H", "\n\n\n", "m 0 5 1;m 0 5 1;m 0 5 1;");
	moved_case("text between them", true, 100, "\033[6;1H", "a\nb\nc", "m 0 5 1;m 0 5 1;");
	moved_case("up and down", true, 100, "", "\033[S\033[T\033[T", "m 0 5 1;m 0 5 -1;m 0 5 -1;");
	moved_case("two regions", true, 100, "", "\033[1;3r\033[S\033[4;6r\033[S\033[S",
		   "m 0 2 1;m 3 5 1;m 3 5 1;");
	moved_case("IL in two rows", true, 100, "", "\033[2;1H\033[L\033[3;1H\033[L", "m 1 5 -1;m 2 5 -1;");
	moved_case("a region grown at its end", true, 100, "", "\033[2;4r\033[S\033[2;6r\033[S",
		   "m 1 3 1;m 1 5 1;");
	/* On the main screen, nothing moves in place if it goes into the history,
	 * also in a region that begins in the first row. In a region further down it
	 * does, and without a history always. */
	moved_case("the screen into the history", false, 100, "\033[6;1H", "\n\n", "");
	moved_case("a region from the first row", false, 100, "\033[1;3r\033[3;1H", "\n", "");
	moved_case("a region below the first row", false, 100, "\033[2;4r\033[4;1H", "\n", "m 1 3 1;");
	moved_case("SD of the screen", false, 100, "", "\033[T", "m 0 5 -1;");
	moved_case("no history", false, 0, "\033[6;1H", "\n", "m 0 5 1;");
	moved_case("no history, a region from the first row", false, 0, "\033[1;3r\033[3;1H", "\n",
		   "m 0 2 1;");
	moved_case("nothing scrolls", true, 100, "", "x\033[3;3H\033[K\033[2J", "");

	/* In the order in which they happened, with the line numbers of that moment:
	 * rows 3 to 5 scroll in place, and then rows 0 to 2 into the history, which
	 * gives new numbers to the rows below. Then the other way round. */
	char want[128];
	struct vt *vt = mk(10, 6, 100);
	int64_t s = (int64_t)vt->scrolled;
	w(vt, "\033[4;6r\033[S\033[1;3r\033[S");
	snprintf(want, sizeof want, "m %lld %lld 1;r %lld 1;", (long long)s + 3, (long long)s + 5,
		 (long long)s + 3);
	CHECK(!strcmp(evlog, want));
	evlog[0] = 0;
	s = (int64_t)vt->scrolled;
	w(vt, "\033[1;3r\033[S\033[4;6r\033[S");
	snprintf(want, sizeof want, "r %lld 1;m %lld %lld 1;", (long long)s + 3, (long long)s + 1 + 3,
		 (long long)s + 1 + 5);
	CHECK(!strcmp(evlog, want));
	/* A renumber between two moves of the same rows. */
	evlog[0] = 0;
	s = (int64_t)vt->scrolled;
	w(vt, "\033[4;6r\033[S\033[1;3r\033[S\033[4;6r\033[S");
	snprintf(want, sizeof want, "m %lld %lld 1;r %lld 1;m %lld %lld 1;", (long long)s + 3,
		 (long long)s + 5, (long long)s + 3, (long long)s + 1 + 3, (long long)s + 1 + 5);
	CHECK(!strcmp(evlog, want));
	/* A move between two renumbers from the same region. */
	evlog[0] = 0;
	s = (int64_t)vt->scrolled;
	w(vt, "\033[1;3r\033[S\033[4;6r\033[S\033[1;3r\033[S");
	snprintf(want, sizeof want, "r %lld 1;m %lld %lld 1;r %lld 1;", (long long)s + 3,
		 (long long)s + 1 + 3, (long long)s + 1 + 5, (long long)s + 1 + 3);
	CHECK(!strcmp(evlog, want));
	vt_free(vt);

	/* Without the callbacks, none is called. */
	struct vt_callbacks cb = { .write = on_write };
	for (int hist = 0; hist <= 10; hist += 10) {
		vt = vt_new(10, 6, hist, &cb);
		vt_hold(vt, INT64_MIN, INT64_MAX);
		w(vt, "\033[6;1H\n\033[T\033[2;4r\033[S\033[1;3r\033[S\033[?1049h\033[S");
		CHECK(vt->rows == 6);
		vt_free(vt);
	}
}

/* VT39. Checks whether the callback tells of the scroll in out, with lines lo to hi
 * held. */
static void hold_case(const char *out, int lo, int hi, bool want)
{
	struct vt *vt = mk(10, 6, 100);
	w(vt, "\n\n\n\n\n\n\n"); /* the lines now count from 2 */
	int64_t s = (int64_t)vt->scrolled;
	vt_hold(vt, s + lo, s + hi);
	evlog[0] = 0;
	w(vt, out);
	if (!!evlog[0] != want) {
		fprintf(stderr, "VT39 held %d to %d: told \"%s\"\n", lo, hi, evlog);
		CHECK(!"VT39 held");
	}
	checks++;
	vt_free(vt);
}

/* VT39. The callback comes once the rows, their marks and the number of lines are as
 * the scroll leaves them. So a row that it marks is a row of the new picture. */
static struct vt *tell_vt;
static int tell_row; /* the row that it marks */
static uint32_t tell_cp; /* the first cell of that row during the callback */
static uint64_t tell_scrolled;
static void tell_mark(void)
{
	tell_cp = tell_vt->line[tell_row]->c[0].cp;
	tell_scrolled = tell_vt->scrolled;
	vt_mark_rows(tell_vt, tell_row, tell_row);
}
static void tell_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud, (void)lo, (void)hi, (void)n;
	tell_mark();
}
static void tell_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud, (void)from, (void)n;
	tell_mark();
}

/* The rows are "a" to "f", and the callback of out marks row. Checks the character
 * in it at that moment, the block that moved, and the marks afterwards, with x for a
 * marked row. */
static void tell_case(const char *what, int hist, const char *setup, const char *out, int row,
		      char cp, int shift, const char *want)
{
	struct vt_callbacks cb = { .renumber = tell_renumber, .moved = tell_moved };
	struct vt *vt = tell_vt = vt_new(10, 6, hist, &cb);
	vt_hold(vt, INT64_MIN, INT64_MAX);
	w(vt, "a\r\nb\r\nc\r\nd\r\ne\r\nf");
	w(vt, setup);
	for (int r = 0; r < 6; r++)
		vt_drawn(vt, r);
	vt_shift_taken(vt);
	tell_row = row;
	tell_cp = 0;
	w(vt, out);
	char got[7] = "";
	for (int r = 0; r < 6; r++)
		got[r] = vt_marked(vt, r) ? 'x' : '.';
	if (strcmp(got, want) || tell_cp != (uint32_t)cp || vt_shift(vt).n != shift ||
	    tell_scrolled != vt->scrolled) {
		fprintf(stderr, "VT39 %s: rows %s, the cell %c, moved by %d\n", what, got,
			tell_cp ? (int)tell_cp : '-', vt_shift(vt).n);
		CHECK(!"VT39 told after");
	}
	checks++;
	vt_free(vt);
}

static void test_vt39_told_after(void)
{
	tell_case("in place", 0, "", "\033[S", 3, 'e', 1, "...x.x");
	tell_case("in place, by two", 0, "", "\033[2S", 1, 'd', 2, ".x..xx");
	tell_case("the alternate screen", 10, "\033[?1049hA\r\nB\r\nC\r\nD\r\nE\r\nF", "\n", 3, 'E', 1,
		  "...x.x");
	tell_case("down", 0, "", "\033[1;4r\033[T", 2, 'b', 0, "xxxx..");
	tell_case("into the history", 10, "\033[1;4r", "\033[S", 1, 'c', 1, ".x.x..");
	tell_case("below the region", 10, "\033[1;4r", "\033[S", 4, 'e', 1, "...xx.");
}

static void test_vt39_held(void)
{
	/* Rows 2 to 4, counted from 0, scroll in place. */
	static const char *const in_place[] = { "\033[3;5r\033[S", "\033[3;5r\033[T" };
	for (int i = 0; i < 2; i++) {
		hold_case(in_place[i], 0, 1, false); /* above them, up to the row before */
		hold_case(in_place[i], 0, 2, true);
		hold_case(in_place[i], 3, 3, true); /* within them */
		hold_case(in_place[i], 0, 5, true); /* around them */
		hold_case(in_place[i], 4, 5, true);
		hold_case(in_place[i], 5, 5, false); /* the row after them */
	}
	static const char into[] = "\033[1;3r\033[S";
	hold_case(into, 0, 2, false); /* they go into the history, and their numbers stay */
	hold_case(into, 0, 3, true); /* the first one below */
	hold_case(into, 5, 5, true);

	/* At first none is held. vt_hold() may be called again. */
	struct vt_callbacks cb = { .renumber = on_renumber, .moved = on_moved };
	struct vt *vt = vt_new(10, 6, 100, &cb);
	evlog[0] = 0;
	w(vt, "\033[3;5r\033[S\033[1;3r\033[S");
	CHECK_STR(evlog, "");
	vt_hold(vt, INT64_MIN, INT64_MAX);
	w(vt, "\033[3;5r\033[S");
	CHECK_STR(evlog, "m 3 5 1;");
	vt_hold(vt, INT64_MAX, INT64_MIN);
	w(vt, "\033[S");
	CHECK_STR(evlog, "m 3 5 1;");
	vt_free(vt);
}

/* VT34. The size, and everything that a new terminal has. */
static void test_vt34_new(void)
{
	static const struct { int c, r, h, wc, wr, wh; } cases[] = {
		{ 0, 0, -5, 1, 1, 0 }, { -3, 9, 0, 1, 9, 0 }, { 5000, 2, 7, VT_MAX_COLS, 2, 7 },
		{ 2, 3000, 0, 2, VT_MAX_ROWS, 0 },
		{ 80, 24, 100, 80, 24, 100 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(cases[i].c, cases[i].r, cases[i].h);
		CHECK(vt && vt->cols == cases[i].wc && vt->rows == cases[i].wr &&
		      vt->hist_cap == cases[i].wh);
		CHECK(vt->mode == MODE_AUTOWRAP && vt->c.x == 0 && vt->c.y == 0 &&
		      vt->top == 0 && vt->bot == vt->rows - 1 && vt->view == 0);
		vt_free(vt);
	}
}

/* Returns what differs after the outputs a and b: the whole state, prompts too, and
 * what was said. */
static const char *differs(const char *start, const char *a, const char *b)
{
	static struct fuzz_said said[2];
	const char *out[2] = { a, b };
	struct vt *vt[2];
	for (int i = 0; i < 2; i++) {
		said[i] = (struct fuzz_said){ .replies = 0xcbf29ce484222325ull };
		struct vt_callbacks cb = { .write = fuzz_write, .title = fuzz_title,
					   .color = on_color, .ud = &said[i] };
		vt[i] = vt_new(10, 6, 20, &cb);
		vt_allow_checksum(vt[i], true);
		w(vt[i], start);
		w(vt[i], out[i]);
	}
	const char *why = fuzz_same(vt[0], vt[1], &said[0], &said[1]) ? NULL : "the state";
	for (int r = 0; r < 6 && !why; r++)
		if (vt[0]->pri[r]->prompt != vt[1]->pri[r]->prompt)
			why = "a prompt";
	vt_free(vt[0]);
	vt_free(vt[1]);
	return why;
}

/* Control characters are printed in octal. */
static void print_out(const char *s)
{
	for (; *s; s++)
		fprintf(stderr, *s >= ' ' && *s < 0x7f ? "%c" : "\\%03o", (unsigned char)*s);
}

static void check_same(const char *start, const char *a, const char *b)
{
	checks++;
	const char *why = differs(start, a, b);
	if (!why)
		return;
	failures++;
	fprintf(stderr, "test_vt: %s differs, after \"", why);
	print_out(start);
	fprintf(stderr, "\": \"");
	print_out(a);
	fprintf(stderr, "\" and \"");
	print_out(b);
	fprintf(stderr, "\"\n");
}

/* VT8, VT9, VT20. A sequence that the rules do not name does nothing. Nor does one
 * that they name, but with another marker, intermediate, colon or value. */
static void test_vt8_nothing(void)
{
	/* What the sequences could change: a region, a tab stop, colors and text. */
	static const char start[] = "\033[?2004h\033[2;5r\033[2;3H\033H\033[1;4;9;31;42mabc\033[3;5Hde";
	static const char *const none[] = {
		"\033[5 x", "\033[4!q", "\033[!x", "\033[4*q", "\033[1*x", "\033[4$q", "\033[4$r",
		"\033[4$y", "\033[4 p", "\033[4!y", "\033[?7$x", "\033[?7!p", "\033[?7*p", "\033[?6c",
		"\033[?6m", "\033[=6n", "\033[>u", "\033[>0u", "\033[>n", "\033[>0;1p", "\033[4: q",
		"\033[>4:2m", "\033[4:0 m", "\033[?>c", "\033[1  q", "\033([",
		"\033[5m", "\033[6;10;11;20;26;50;52;60;65;89;98;99;108;110m",
		"\033[38:2:1:2m", "\033[38:9:1:2:3m", "\033[38;2;1;2m",
		"\033]5;?\a", "\033]9;?\a", "\033]13;?\a", "\033]17;?\a", "\033]1;A\a", "\033]7;A\a",
		"\033]4;1/;?\a",
		/* Without its value a kind of color does nothing, and is not read as
		 * another parameter: 2 would be dim. */
		"\033[38;2m", "\033[48;2m", "\033[38;5m", "\033[38m", "\033[38;5;256m", "\033[38;2;256;1;1m",
		"\033[38;2;1;256;1m", "\033[38;2;1;1;256m",
		/* '/' is the last intermediate. Two of them are too many, and a '?'
		 * after one is not allowed. */
		"\033/c", "\033(/0", "\033[2/J", "\033[5  q", "\033[ ?5q", "\033[ 5?5q",
		"\0330", "\033~", "\033[~", "\033[5~", "\033[5 ~", "\033[5?~", "\033[5 @", "\033[5?5\0375C",
	};
	for (size_t i = 0; i < sizeof none / sizeof *none; i++)
		check_same(start, none[i], "");
}

/* Two ways to the same state. */
static void test_same_state(void)
{
	static const struct { const char *start, *a, *b; } same[] = {
		/* VT7. DEL within a sequence is ignored, and does not end it. */
		{ "", "\033[2\177C", "\033[2C" },
		/* A control among intermediates acts, and the sequence goes on. */
		{ "abc", "\033[3 \rq", "\r\033[3 q" },
		/* VT7. With a marker in the wrong place, a sequence goes on to its
		 * final byte, which may be @, and does nothing. */
		{ "", "\033[1?2\1773mx", "x" }, { "", "\033[1?2@x", "x" },
		/* VT7. A blank is an intermediate, also after another one, and 0 is
		 * none. */
		{ "ab", "\033 cx", "x" }, { "", "\033( 0q", "q" }, { "", "\0330x", "x" },
		/* The last C0 control is no intermediate. A control acts only once. */
		{ "ab", "\033\037cx", "\033cx" }, { "", "\033(\0370q", "\033(0q" }, { "", "\033[2\037Cx", "\033[2Cx" },
		{ "", "\033[3 \037qx", "\033[3 qx" }, { "abcd", "\033[3 \bq", "\b\033[3 q" },
		{ "", "\033[5?\a5Cx", "\ax" },
		/* VT11. Any final byte but 0 gives ASCII, also ~. */
		{ "", "\033(0\033(~q", "q" },
		/* VT8. A sequence has no parameters of the one before. */
		{ "", "\033[1;2004m\033[?7h", "\033[1m" }, { "", "\033[1;4m\033[20h", "\033[1;4m" },
		{ "", "\033[38:5:1m\033[1;38m", "\033[38;5;1;1m" },
		/* VT15. TBC is no RM, so insert mode stays. */
		{ "\033[4h", "\033[4g", "" },
		/* VT43 */
		{ "", "\033[>4;1m\033[>4;0m", "" },
		/* VT18. After IL and DL, the cursor is in the first column without a
		 * pending wrap. */
		{ "top\r\nab", "\033[Lx", "\033[L\rx" }, { "top\r\nab", "\033[Mx", "\033[M\rx" },
		/* VT13 */
		{ "\033[1;2r\033[4;3H", "\033[9E", "\033[6;1H" },
		/* DECRC is no window report. */
		{ "ab\033[s\r\n", "\033[18u", "\033[u" },
		/* VT26. What DECSTR resets is as in a new terminal, and the cursor
		 * stays. */
		{ "", "\033[?7l\033[2;4r\033[?6h\033[1;31;42m\033(0\033)0\016\033[4h\0337\033[2;3H\033[!p",
		  "\033[3;3H" },
		/* VT25 */
		{ "", "\033[?47hxyz\033c", "" },
		/* VT22 */
		{ "0123456789", "\033[?1047lx", "x" },
		/* VT43 */
		{ "", "\033[?1;2004h\033[4h\033[>4;1m", "\033[>4;1m\033[?1;2004h\033[4h" },
		{ "", "\033[?1;2004h\033[?7l\033[>4;1m\033[>4;0m", "\033[?1;2004h\033[?7l" },
		/* VT19. 21 is a double underline, and does not end bold. */
		{ "", "\033[1;21mx", "\033[1;4:2mx" },
		/* VT18 */
		{ "a\r\nb\r\nc\r\nd\033[3;5r\033[2;1H", "\033[M", "" },
		{ "a\r\nb\r\nc\r\nd\033[2;3r\033[4;1H", "\033[M", "" },
		/* VT11. DEC graphics, from _ to ~, come out the same one by one and
		 * as a run. */
		{ "", "\033(0\033[4h_`}~^\033[4l", "\033(0_`}~^" },
	};
	for (size_t i = 0; i < sizeof same / sizeof *same; i++)
		check_same(same[i].start, same[i].a, same[i].b);

	/* VT5, VT14, VT17, VT18. These drop a pending wrap: the next character goes
	 * where it would from the last column without one. */
	static const char *const drop[] = {
		"\b", "\r", "\n", "\033D", "\033M", "\033[@", "\033[P", "\033[X", "\033[K",
		"\033[1K", "\033[2K", "\033[J", "\033[1J", "\033[2J", "\033[L", "\033[M", "\033[A",
	};
	for (size_t i = 0; i < sizeof drop / sizeof *drop; i++) {
		char a[32], b[32];
		snprintf(a, sizeof a, "%sx", drop[i]);
		snprintf(b, sizeof b, "\033[10G%sx", drop[i]);
		check_same("top\r\n0123456789", a, b);
	}
}

/* What a sequence does not change, and what it answers. It must not do anything that
 * another final byte does. */
static void test_leaves(void)
{
	static const struct { const char *out, *reply; } cases[] = {
		{ "\033[2@", "" }, { "\033[2P", "" }, { "\033[2X", "" }, { "\033[2K", "" },
		{ "\033[2J", "" }, { "\033[3J", "" }, { "\033[4h", "" }, { "\033[4l", "" },
		{ "\033[5n", "\033[0n" }, { "\033[6n", "\033[3;4R" }, { "\033[?6n", "\033[?3;4R" },
		{ "\033[3d", "" }, { "\033[18t", "\033[8;6;10t" }, { "\033[b", "" }, { "\033[?$p", "\033[?0;0$y" },
		{ "\033[s", "" }, { "\033[c", "\033[?62;22c" }, { "\033[>c", "\033[>1;10;0c" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(10, 6, 0);
		w(vt, "\033[2;5r\033[1m\033[3;4H\033H");
		struct vt_cursor was = vt->c;
		static bool tabs[VT_MAX_COLS];
		memcpy(tabs, vt->tabs, sizeof tabs);
		w(vt, cases[i].out);
		CHECK_STR(replybuf, cases[i].reply);
		CHECK(fuzz_cursor(&was, &vt->c) && vt->top == 1 && vt->bot == 4);
		CHECK(!memcmp(tabs, vt->tabs, sizeof tabs));
		vt_free(vt);
	}
	/* J7. ED 0 from the first column, but not in the first row: a line of the
	 * history still goes on there. */
	{
		struct vt *vt = mk(10, 3, 10);
		w(vt, "0123456789abc\r\nd\r\ne");
		CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
		w(vt, "\033[2;1H\033[J");
		CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
		w(vt, "\033[1;1H\033[J");
		CHECK(!vt_abs_wraps(vt, vt_abs_first(vt)));
		vt_free(vt);
	}
	/* VPA to the first row, in the column of a tab stop. */
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[2;9H\033[d");
	CHECK(vt->c.y == 0 && vt->c.x == 8 && vt->tabs[8]);
	vt_free(vt);
}

/* VT35. Each key that has a number has its own. */
static void test_vt35_numbers(void)
{
	static const struct { enum vt_key key; int n; } keys[] = {
		{ VT_KEY_INSERT, 2 }, { VT_KEY_DELETE, 3 }, { VT_KEY_PAGE_UP, 5 },
		{ VT_KEY_PAGE_DOWN, 6 }, { VT_KEY_MENU, 29 }, { VT_KEY_F5, 15 }, { VT_KEY_F6, 17 },
		{ VT_KEY_F7, 18 }, { VT_KEY_F8, 19 }, { VT_KEY_F9, 20 }, { VT_KEY_F10, 21 },
		{ VT_KEY_F11, 23 }, { VT_KEY_F12, 24 },
	};
	struct vt *vt = mk(10, 3, 0);
	for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
		char want[16], got[16];
		size_t n = vt_key(vt, keys[i].key, 0, got, sizeof got - 1);
		got[n] = 0;
		snprintf(want, sizeof want, "\033[%d~", keys[i].n);
		CHECK_STR(got, want);
	}
	/* Shift alone gives 2, the smallest parameter. */
	static const struct { enum vt_key key; const char *want; } shift[] = {
		{ VT_KEY_UP, "\033[1;2A" }, { VT_KEY_END, "\033[1;2F" }, { VT_KEY_F1, "\033[1;2P" },
		{ VT_KEY_F5, "\033[15;2~" },
	};
	for (size_t i = 0; i < sizeof shift / sizeof *shift; i++) {
		char got[16];
		got[vt_key(vt, shift[i].key, VT_MOD_SHIFT, got, sizeof got - 1)] = 0;
		CHECK_STR(got, shift[i].want);
	}
	CHECK(!vt_key(vt, VT_KEY_COUNT, 0, (char[16]){ 0 }, 16));
	vt_free(vt);
}

/* VT3. The first and the last character of each length, and those beside the
 * surrogates, in one read and byte by byte. */
static void test_vt3_limits(void)
{
	static const char *const in[] = {
		"\xc2\xa0", "\xdf\xbf", "\xe0\xa0\x80", "\xed\x9f\xbf", "\xee\x80\x80", "\xef\xbf\xbd",
		"\xf0\x90\x80\x80", "\xf0\xa0\x80\x80", "\xf4\x8f\xbf\xbd",
	};
	static const uint32_t cp[] = {
		0xa0, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xfffd, 0x10000, 0x20000, 0x10fffd,
	};
	for (size_t i = 0; i < sizeof in / sizeof *in; i++) {
		struct vt *vt = mk(10, 3, 0);
		w(vt, in[i]);
		CHECK(vt->line[0]->c[0].cp == cp[i]);
		w(vt, "\033[2;1H");
		for (const char *p = in[i]; *p; p++)
			w(vt, (char[2]){ *p, 0 });
		CHECK(vt->line[1]->c[0].cp == cp[i]);
		vt_free(vt);
	}
	/* One that is cut short gives one U+FFFD, and what follows is whole. */
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\xe4\xb8" "abc\r\n\xc3" "de");
	CHECK_STR(row(vt, 0), "\xef\xbf\xbd" "abc");
	CHECK_STR(row(vt, 1), "\xef\xbf\xbd" "de");
	vt_free(vt);
	/* Here the read ends within a character, after whole ones. */
	vt = mk(10, 3, 0);
	w(vt, "\xc3\xa9\xc3\xa9\xc3\xa9\xe4\xb8");
	w(vt, "\xad");
	CHECK_STR(row(vt, 0), "\xc3\xa9\xc3\xa9\xc3\xa9\xe4\xb8\xad");
	vt_free(vt);
	/* A run that is longer than put_utf8() takes at once. */
	vt = mk(600, 2, 0);
	char run[2 * 600 + 1];
	for (int i = 0; i < 600; i++)
		memcpy(run + 2 * i, "\xc3\xa9", 2);
	run[1200] = 0;
	w(vt, run);
	int bad = 0;
	for (int x = 0; x < 600; x++)
		bad += vt->line[0]->c[x].cp != 0xe9;
	CHECK(!bad && vt->c.wrapnext);
	/* VT38. This changed the line, as a run of ASCII does. */
	vt_changed_start(vt);
	vt_watch(vt, 1, 1);
	w(vt, "\r\xc3\xa9");
	CHECK(!vt_changed(vt));
	vt_watch(vt, 0, 0);
	w(vt, "\r\xc3\xa9");
	CHECK(vt_changed(vt));
	vt_free(vt);
}

/* VT30. A number with a 9, and three colors from 10 on, but no fourth. */
static void test_vt30_limits(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033]4;9;?\a");
	CHECK_STR(replybuf, "\033]4;9;rgb:0909/0101/0202\a");
	replybuf[0] = 0;
	w(vt, "\033]10;?;?;?;?\a");
	CHECK_STR(replybuf, "\033]10;rgb:dcdc/dcdc/cccc\a\033]11;rgb:1e1e/1e1e/1e1e\a\033]12;rgb:0000/ffff/7f7f\a");
	vt_free(vt);
}

/* Limits that the other tests left out. */
static void test_edges(void)
{
	/* J3a. A narrow character goes over the left half of a wide one before the
	 * last cell. The last cell was not written, so the line goes on. */
	struct vt *vt = mk(5, 3, 0);
	w(vt, "ab\xe4\xb8\xad" "cd\033[1;3Hx");
	CHECK_STR(row(vt, 0), "abx c");
	CHECK(vt_abs_wraps(vt, 0) == 5);
	vt_free(vt);
	/* VT47. The cursor was moved to the last column without autowrap. Nothing
	 * tells which character the mark is for, so it is dropped. */
	vt = mk(5, 3, 0);
	w(vt, "\033[?7labcuv\033[1;5H\xcc\x88");
	CHECK_STR(row(vt, 0), "abcuv");
	vt_free(vt);
	/* With autowrap or in another column, it goes into the character before the
	 * cursor, even if a sequence moved the cursor there. */
	vt = mk(5, 3, 0);
	w(vt, "abcu\033[1;5H\xcc\x88\r\nu\033[?7l\033[2;2H\xcc\x88");
	CHECK_STR(row(vt, 0), "abc\xc3\xbc");
	CHECK_STR(row(vt, 1), "\xc3\xbc");
	vt_free(vt);
	/* In the first column there is none before it. In memory, the head of the
	 * row lies there, as long as a cell. With 97 used cells it would read as an
	 * a. */
	vt = mk(120, 3, 0);
	w(vt, "\033[1;97Hx\r");
	struct row *head = vt->line[0];
	memset((char *)&head->prompt + 1, 0, (size_t)((char *)head->c - (char *)&head->prompt) - 1);
	w(vt, "\xcc\x88");
	CHECK(head->used == 97);
	vt_free(vt);
	/* J2. The last cell is erased, and then the cursor comes back with its wrap
	 * pending. The cell had been written, so it belongs to the line, and is not
	 * the gap before a wide character. */
	vt = mk(5, 3, 0);
	w(vt, "abcde\0337\033[2K\0338x");
	CHECK_STR(row(vt, 1), "x");
	CHECK(vt_abs_wraps(vt, 0) == 5);
	vt_free(vt);
	/* H1. A reverse blank is content, also at the end of a line. */
	vt = mk(5, 3, 3);
	w(vt, "a\033[7m \033[m\r\n\n\n");
	CHECK(vt->hist_count == 1 && vt->hist_len[0] == 2);
	vt_free(vt);
	/* VT33. A region with the same top as the last one but another bottom is
	 * another region. The last two rows moved up by one, and the first three by
	 * two. */
	vt = mk(5, 6, 0);
	for (int r = 0; r < 6; r++)
		vt_drawn(vt, r);
	w(vt, "\033[1;5r\033[5;1H\n\033[1;3r\033[3;1H\n");
	CHECK(vt_marked(vt, 3) && vt_marked(vt, 4) && !vt_marked(vt, 5));
	vt_free(vt);
	/* VT17 */
	vt = mk(5, 3, 0);
	w(vt, "abc\r\033[1K\r\ndef\r\033[1J");
	CHECK_STR(row(vt, 1), " ef");
	w(vt, "\033[Habc\r\033[1K");
	CHECK_STR(row(vt, 0), " bc");
	/* VT12. REP answers nothing. */
	replybuf[0] = 0;
	w(vt, "\033[Hx\033[b");
	CHECK_STR(replybuf, "");
	CHECK_STR(row(vt, 0), "xxc");
	vt_free(vt);
	/* A history of one line has the last one that went in. */
	vt = mk(10, 3, 1);
	w(vt, "a\r\nb\r\nc\r\nd\r\ne");
	CHECK(vt->hist_count == 1 && vt_abs_first(vt) == 1);
	int len;
	const struct cell *l = vt_abs_line(vt, 1, &len);
	CHECK_STR(text(l, len), "b");
	vt_free(vt);
	/* P2 */
	vt = mk(10, 3, 0);
	w(vt, "\033]133;A\a\r\n\033[1J");
	CHECK(!vt->pri[0]->prompt);
	w(vt, "\033[H\033]133;A\a\033[2J");
	CHECK(!vt->pri[0]->prompt);
	vt_free(vt);
	/* C1. The alternate screen's cursor moves up with its row, and keeps its
	 * pending wrap. The row of a saved one was cut off, so that is clamped and
	 * loses it. */
	vt = mk(5, 4, 0);
	w(vt, "\033[?1049h\033[4;1Habcde");
	CHECK(vt_resize(vt, 5, 3) && vt->c.y == 2 && vt->c.x == 4 && vt->c.wrapnext);
	vt_free(vt);
	vt = mk(5, 4, 0);
	w(vt, "\033[4;1Habcde\0337\033[2J\033[H");
	CHECK(vt_resize(vt, 5, 3));
	w(vt, "\0338");
	CHECK(vt->c.y == 2 && vt->c.x == 4 && !vt->c.wrapnext);
	vt_free(vt);
	/* R5. The line goes on from the history into the screen. Its row in the
	 * history is just as wide as the new window, and still goes on. */
	vt = mk(5, 3, 10);
	w(vt, "abcdefghijklmnopqrstuvwxyz");
	CHECK(vt->hist_count == 3);
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 3 && vt_abs_wraps(vt, vt_abs_first(vt)) == 5);
	CHECK(vt_resize(vt, 5, 3) && vt->hist_count == 3 && vt_abs_wraps(vt, vt_abs_first(vt)) == 5);
	vt_free(vt);
	/* VT40. Of seventeen colors, each would first go into an even one of the 32
	 * slots that there are for the first sixteen. Each must get a slot, in the
	 * odd ones too. A search that tries only every second slot would never end. */
	vt = mk(20, 3, 0);
	uint32_t even[17];
	int found = 0;
	for (uint32_t c = 1; found < 17; c++) {
		uint32_t x = (COL_RGB | c) * 2654435761u;
		if (!((x ^ x >> 16) & 1))
			even[found++] = c;
	}
	for (int k = 0; k < 17; k++) {
		ul_rgb(vt, even[k]);
		w(vt, "x");
	}
	for (int k = 0; k < 17; k++)
		CHECK(vt_underline(vt, vt->line[0]->c[k]) == (COL_RGB | even[k]));
	vt_free(vt);
	/* vt_reset() alone, without RIS: within a sequence, within a character, and
	 * after one that REP would repeat. */
	static const struct { const char *before, *after, *want; } reset[] = {
		{ "\033[", "mx", "mx" }, { "\xc3", "x", "x" }, { "a", "\033[2b", "" },
	};
	for (size_t i = 0; i < sizeof reset / sizeof *reset; i++) {
		vt = mk(10, 3, 0);
		w(vt, reset[i].before);
		vt_reset(vt);
		w(vt, reset[i].after);
		CHECK_STR(row(vt, 0), reset[i].want);
		vt_free(vt);
	}
	/* The 24th parameter would need more after it. Nothing is read behind it. */
	vt = mk(10, 3, 0);
	w(vt, "\033[1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;38m");
	CHECK(vt->c.tmpl.attr == ATTR_BOLD && vt->c.tmpl.fg == COL_DEFAULT_FG);
	vt_free(vt);
	/* VT40. ED 3 drops the colors that only the history had. */
	vt = mk(256, 1, 257);
	w(vt, "\033[4m");
	for (uint32_t k = 1; k <= VT_UL_MAX; k++) {
		ul_rgb(vt, k);
		w(vt, "x");
	}
	w(vt, "\033[59m\r\n\033[3J\033[2J");
	vt->ul_new = 4095;
	ul_rgb(vt, 0x10000);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 0x10000) && vt->ul_n < 1000);
	vt_free(vt);
}

/* VT40. The number of new colors stays at INT_MAX instead of overflowing. */
static void test_vt40_count(void)
{
	struct vt *vt = mk(10, 3, 0);
	vt->ul_new = INT_MAX - 1;
	w(vt, "\033[58;2;1;2;3m");
	CHECK(vt->ul_new == INT_MAX);
	w(vt, "\033[58;2;1;2;4m");
	CHECK(vt->ul_new == INT_MAX && vt_underline(vt, vt->c.tmpl) == (COL_RGB | 0x010204));
	vt_free(vt);
}

/* VT23. 0, 6, 8 and 9 are not in DEC's table. The three modes of the alternate
 * screen are one. */
static void test_vt23_rest(void)
{
	static const struct { const char *out, *reply; } cases[] = {
		{ "\033[0$p", "\033[0;0$y" }, { "\033[6$p", "\033[6;0$y" },
		{ "\033[8$p", "\033[8;0$y" }, { "\033[9$p", "\033[9;0$y" },
		{ "\033[21$p", "\033[21;0$y" }, { "\033[?47$p", "\033[?47;2$y" },
		{ "\033[?1047h\033[?47$p", "\033[?47;1$y" }, { "\033[?1049$p", "\033[?1049;1$y" },
		{ "\033[?2026$p", "\033[?2026;2$y" }, { "\033[?2026h\033[?2026$p", "\033[?2026;1$y" },
	};
	struct vt *vt = mk(10, 3, 0);
	/* The answers for the ANSI modes 1 to 21: 4 means that it can never be set,
	 * 2 that it is reset (IRM), 3 that it is always set (SRM), and 0 that it is
	 * unknown. */
	for (int m = 1; m <= 21; m++) {
		char out[16], want[16];
		snprintf(out, sizeof out, "\033[%d$p", m);
		snprintf(want, sizeof want, "\033[%d;%c$y", m, "444240400443444444440"[m - 1]);
		replybuf[0] = 0;
		w(vt, out);
		CHECK_STR(replybuf, want);
	}
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		replybuf[0] = 0;
		w(vt, cases[i].out);
		CHECK_STR(replybuf, cases[i].reply);
	}
	vt_free(vt);
}

int main(void)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	test_dec_graphic_wide();
	test_wrap();
	test_renumber();
	test_cursor_erase();
	test_scroll_history();
	test_row_bound();
	test_scroll_region_ops();
	test_sgr();
	test_wide();
	test_wide_insert();
	test_altscreen();
	test_replies();
	test_color_queries();
	test_keys();
	test_checksum();
	test_checksum_large();
	test_osc_controls();
	test_osc_long();
	test_charset_and_misc();
	test_unsupported_vt100();
	test_resize();
	test_resize_back();
	test_reflow();
	test_prompt();
	test_origin();
	test_xterm_details();
	test_ascii_runs();
	test_csi_params();
	test_malformed_sequences();
	test_width_table();
	test_dirty_scrolled_back();
	test_cursor_style_redraw();
	test_index_and_charsets();
	test_wrap_flag_esc();
	test_wrap_row();
	test_rows_move();
	test_height();
	test_row_align();
	test_saved_none();
	test_resize_alt_and_view();
	test_sgr_details();
	test_cnl_cpl_1048_decom();
	test_abs_line_range();
	test_alloc_failures();
	test_history_slots();
	test_rep();
	test_xterm_resets();
	test_utf8_runs();
	test_shift();
	test_hist_unjoined();
	test_rules_text();
	test_rep_cut();
	test_vt3_utf8();
	test_vt4_ground();
	test_vt5_controls();
	test_vt6_esc_can_sub();
	test_vt7_syntax();
	test_vt8_params();
	test_vt9_strings();
	test_vt10_print();
	test_vt11_charsets();
	test_vt12_rep();
	test_vt47_marks();
	test_vt13_moves();
	test_vt14_index();
	test_vt15_tabs();
	test_vt16_region();
	test_vt17_edit();
	test_vt18_rows();
	test_vt19_sgr();
	test_vt20_colors();
	test_vt40_underline_colors();
	test_vt40_random();
	test_vt21_modes();
	test_vt22_altscreen();
	test_vt23_decrqm();
	test_vt24_saved();
	test_vt25_ris();
	test_vt26_decstr();
	test_vt43_modkeys();
	test_vt27_cursor_style();
	test_vt28_replies();
	test_vt31_title();
	test_vt32_view();
	test_vt34_new();
	test_vt38_changed();
	test_vt39_moved();
	test_vt45_sync_n();
	test_vt21_sync_off();
	test_vt46_sync_stop();
	test_vt50_work_stop();
	test_vt50_rows();
	test_sync_newer();
	test_vt49_stops();
	test_vt39_told();
	test_vt39_held();
	test_vt39_told_after();
	test_vt44_marks();
	test_vt48_asked();
	test_vt8_nothing();
	test_same_state();
	test_leaves();
	test_vt23_rest();
	test_vt40_count();
	test_vt3_limits();
	test_vt30_limits();
	test_edges();
	test_vt35_numbers();
	/* The slow ones come last, so that what the others find shows sooner. */
	test_vt46_random();
	test_joins();
	test_fuzz();
	printf("%d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
