/* test_vt.c - headless tests for the VT core: feed sequences, check the grid */
#define _XOPEN_SOURCE 700
#include "vt.h"
#include "version.h"

#include <limits.h>
#include <stdint.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int failures, checks;

/* Fault injection, linked with --wrap: with countdown = n the n-th allocation
 * from vt.c (and this file) fails, all others succeed. */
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
	/* a reply that does not fit fails a check rather than ASan */
	size_t l = strlen(replybuf), room = sizeof replybuf - 1 - l;
	strncat(replybuf, b, n < room ? n : room);
}

static void on_title(void *ud, const char *t)
{
	(void)ud;
	snprintf(titlebuf, sizeof titlebuf, "%s", t);
}

/* a palette that makes each color easy to tell apart in a reply */
static uint32_t on_color(void *ud, uint32_t c)
{
	(void)ud;
	return c == COL_DEFAULT_FG ? 0xdcdccc : c == COL_DEFAULT_BG ? 0x1e1e1e :
	       c == COL_CURSOR ? 0x00ff7f : c << 16 | 0x0102;
}

/* the renumber callbacks, summed: calls, the from of the last, rows */
static int renum_calls;
static int64_t renum_rows;
static int64_t renum_from;

/* and both callbacks in the order they came: "r from n;" and "m alt lo hi n;" */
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
	return vt_new(cols, rows, hist, &cb);
}

static void w(struct vt *vt, const char *s)
{
	vt_write(vt, s, strlen(s));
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

/* text of a line, trailing blanks trimmed */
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
	/* exactly filling a line defers the wrap */
	w(vt, "\r\n0123456789");
	CHECK(vt->c.x == 9 && vt->c.y == 2 && vt->c.wrapnext);
	w(vt, "\r");
	CHECK(!vt->c.wrapnext && vt->c.x == 0);
	/* no autowrap: last column is overwritten */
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
	/* output while scrolled back keeps the viewed text still */
	w(vt, "\r\nsix");
	CHECK(vt->view == 2);
	CHECK_STR(row(vt, 0), "two");
	vt_scroll_view(vt, -100);
	CHECK_STR(row(vt, 2), "six");
	/* scroll region: lines leaving a region below the top are not kept */
	w(vt, "\033[2;3r\033[3;1H\nX");
	CHECK(vt->hist_count == 3);
	CHECK_STR(row(vt, 0), "four");
	CHECK_STR(row(vt, 1), "six");
	CHECK_STR(row(vt, 2), "X");
	/* ED 3 clears history (RESIZE.md H4) */
	w(vt, "\033[3J");
	CHECK(vt->hist_count == 0);
	vt_free(vt);
}

static const char *hist_line(struct vt *vt, int back) /* 1: the newest */
{
	int len;
	const struct cell *l = vt_abs_line(vt, (int64_t)vt->scrolled - back, &len);
	return l ? text(l, len) : "(null)";
}

/* A history slot keeps its cells: lines no longer than the one before in
 * their slot go in without realloc, a longer one grows it. */
static void test_history_slots(void)
{
	struct vt *vt = mk(10, 1, 3); /* each line feed pushes the row */
	w(vt, "abcdef\r\nabcdef\r\nabcdef\r\nabcdef\r\n");
	CHECK(vt->hist_count == 3);
	long before = reallocs;
	for (int i = 0; i < 30; i++)
		w(vt, i % 2 ? "xyz\r\n" : "uvwxyz\r\n");
	CHECK(reallocs == before);
	CHECK_STR(hist_line(vt, 1), "xyz");
	CHECK_STR(hist_line(vt, 2), "uvwxyz");
	/* longer than its slot: one realloc */
	w(vt, "0123456789");
	w(vt, "\r\n");
	CHECK(reallocs == before + 1);
	CHECK_STR(hist_line(vt, 1), "0123456789");
	/* a slot that cannot grow keeps its cells and the line goes in empty */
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

/* The count of written cells per row (row.used): whatever changes a row must
 * keep it at or above the last cell that is not a default blank, and the history
 * must come out as before it existed. */
static int used(const struct vt *vt, int r) { return vt->line[r]->used; }
static bool used_ok(const struct vt *vt)
{
	struct row **sc[2] = { vt->pri, vt->alt };
	for (int s = 0; s < 2; s++)
		for (int r = 0; r < vt->rows; r++)
			for (int x = sc[s][r]->used; x < vt->cols; x++) {
				struct cell c = sc[s][r]->c[x];
				if (c.cp != ' ' || c.fg != COL_DEFAULT_FG || c.bg != COL_DEFAULT_BG || c.attr)
					return false;
			}
	return true;
}

static void test_row_extent(void)
{
	struct vt *vt = mk(12, 3, 10);
	CHECK(used(vt, 0) == 0);
	w(vt, "abc");
	CHECK(used(vt, 0) == 3);
	/* erasing to the end with default blanks lowers it, in the middle not */
	w(vt, "\033[1;2H\033[K");
	CHECK(used(vt, 0) == 1 && used_ok(vt));
	w(vt, "\033[1;1Habcdef\033[1;2H\033[2X");
	CHECK(used(vt, 0) == 6 && used_ok(vt));
	/* a colored erase is written, all of it (BCE) */
	w(vt, "\033[2;3H\033[41m\033[K\033[m");
	CHECK(used(vt, 1) == 12 && used_ok(vt));
	/* ICH pushes text right, DCH pulls it back, with colored blanks too */
	w(vt, "\033[3;1Hxy\033[1;1H\033[3@");
	CHECK(used(vt, 0) == 9 && used_ok(vt));
	CHECK_STR(row(vt, 0), "   a  def");
	w(vt, "\033[44m\033[2P\033[m");
	CHECK(used(vt, 0) == 12 && used_ok(vt));
	/* insert mode, a wide glyph, a wrap: each raises it */
	w(vt, "\033[3;1H\033[4h\xe6\xbc\xa2\033[4l");
	CHECK(used(vt, 2) == 4 && used_ok(vt));
	w(vt, "\033[3;12Hzq"); /* the wrap scrolls: z's row is full, q's new */
	CHECK(used(vt, 1) == 12 && used(vt, 2) == 1 && vt->line[2]->c[0].cp == 'q');
	/* the history is trimmed the same as before: short lines, colored ones not */
	w(vt, "\033[2J\033[H1\r\n22\r\n\033[42m\033[K\033[m\r\n\n\n\n");
	int len;
	int64_t a = vt_abs_first(vt) + vt->hist_count - 4;
	CHECK(vt_abs_line(vt, a, &len) && len == 1);
	CHECK(vt_abs_line(vt, a + 1, &len) && len == 2);
	CHECK(vt_abs_line(vt, a + 2, &len) && len == 12);
	CHECK(vt_abs_line(vt, a + 3, &len) && len == 0);
	CHECK(used_ok(vt));
	/* the scroll region rotates rows, the count goes with them */
	w(vt, "\033[H\033[2Jtop\r\nmid\033[1;2r\033[1;1H\033M\033[r");
	CHECK(used(vt, 0) == 0 && used(vt, 1) == 3 && used(vt, 2) == 0 && used_ok(vt));
	/* every row written to its end, the alternate screen has its own counts */
	w(vt, "\033[HEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEE");
	CHECK(used(vt, 0) == 12 && used(vt, 2) == 12 && used_ok(vt));
	w(vt, "\033[?1049h");
	CHECK(used(vt, 0) == 0 && used_ok(vt));
	w(vt, "alt\033[?1049l");
	CHECK(used(vt, 0) == 12 && used_ok(vt));
	/* a resize lays the rows out anew, and counts what it puts in each */
	CHECK(vt_resize(vt, 5, 3));
	CHECK(used(vt, 0) == 5 && used(vt, 2) == 1 && used_ok(vt));
	CHECK(vt_resize(vt, 20, 4));
	CHECK(vt->c.y == 3 && used(vt, 2) == 20 && used(vt, 3) == 16 && used_ok(vt));
	w(vt, "\033c");
	CHECK(used(vt, 0) == 0 && used_ok(vt));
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
	/* reverse index at top of region scrolls down */
	w(vt, "\033[2;1H\033M");
	CHECK_STR(row(vt, 2), "3");
	/* SU / SD */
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
	/* background color erase */
	w(vt, "\033[44m\033[2;1H\033[K");
	CHECK(vt->pri[1]->c[10].bg == 4);
	vt_free(vt);
}

static void test_wide(void)
{
	struct vt *vt = mk(6, 2, 0);
	w(vt, "a\xe7\x95\x8c" "b"); /* a 界 b */
	CHECK(vt->pri[0]->c[1].cp == 0x754c && (vt->pri[0]->c[1].attr & ATTR_WIDE));
	CHECK(vt->pri[0]->c[2].attr & ATTR_WDUMMY);
	CHECK(vt->pri[0]->c[3].cp == 'b' && vt->c.x == 4);
	/* overwrite right half: left half becomes blank */
	w(vt, "\033[1;3Hx");
	CHECK(vt->pri[0]->c[1].cp == ' ' && !(vt->pri[0]->c[1].attr & ATTR_WIDE));
	CHECK(vt->pri[0]->c[2].cp == 'x');
	/* wide char at the last column wraps */
	w(vt, "\033[1;6H\xe7\x95\x8c");
	CHECK(vt->pri[1]->c[0].cp == 0x754c && vt->c.y == 1 && vt->c.x == 2);
	vt_free(vt);
}

/* row 0 with W and d for the halves of a wide character */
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
		/* ICH: on the left half the glyph moves, on the right half it is split */
		{ KANJI KANJI "\033[1;1H\033[@", " WdWd     " },
		{ KANJI KANJI "\033[1;1H\033[2@", "  WdWd    " },
		{ KANJI KANJI "\033[1;2H\033[@", "   Wd     " },
		{ KANJI KANJI "\033[1;3H\033[@", "Wd Wd     " },
		/* ICH: a glyph that no longer fits goes as a whole */
		{ "abcdefg" KANJI "\033[1;1H\033[@", " abcdefgWd" },
		{ "abcdefg" KANJI "\033[1;1H\033[2@", "  abcdefg " },
		{ "abcdefg" KANJI "\033[1;1H\033[3@", "   abcdefg" },
		{ KANJI KANJI "\033[1;1H\033[99@", "          " },
		{ KANJI KANJI "\033[1;2H\033[99@", "          " },
		/* IRM: the same for a narrow and a wide character */
		{ "\033[4h" KANJI KANJI "\033[1;1Hx", "xWdWd     " },
		{ "\033[4h" KANJI KANJI "\033[1;2Hx", " x Wd     " },
		{ "\033[4h" KANJI KANJI "\033[1;1H" KANJI, "WdWdWd    " },
		{ "\033[4h" KANJI KANJI "\033[1;2H" KANJI, " Wd Wd    " },
		{ "\033[4habcdefg" KANJI "\033[1;1Hx", "xabcdefgWd" },
		{ "\033[4habcdefgh" KANJI "\033[1;1Hx", "xabcdefgh " },
		{ "\033[4habcdefgh" KANJI "\033[1;1H" KANJI, "Wdabcdefgh" },
		/* DCH still breaks up what it cuts */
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

/* what a terminal said: a hash of its replies and its last title */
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
	/* wide characters often enough for every operation to meet one */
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

/* What is none of a row's content at its end (RESIZE.md 1.1): a blank of its
 * tail, not written. */
static bool end_blank(struct cell c, uint32_t tail)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && c.bg == tail && !c.attr;
}

/* NULL when all is well, otherwise what is not */
static const char *fuzz_broken_grid(struct row **s, int cols, int rows)
{
	for (int r = 0; r < rows; r++) {
		if (s[r]->wrap < 0 || s[r]->wrap > s[r]->used || s[r]->used > cols)
			return "a row's wrap or its count of written cells out of range";
		if (s[r]->tail != COL_DEFAULT_BG && s[r]->used != cols)
			return "a row with a tail in a colour that is not full";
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
			if (!end_blank(s[r]->c[x], s[r]->tail))
				return "a cell behind a row's wrap that is not of its tail (I2)";
	}
	return NULL;
}

/* I3 and I8 (RESIZE.md): the last row of a screen does not go on, and on the
 * main screen a join short of the last column is one the layout would make,
 * into a row without content or, one cell short, into one that begins with
 * a wide glyph; from the history's newest line into the first row too. NULL
 * when that holds. */
static const char *joins_broken(const struct vt *vt)
{
	if (vt->pri[vt->rows - 1]->wrap || vt->alt[vt->rows - 1]->wrap)
		return "the last row of a screen goes on (I3)";
	for (int y = 0; y < vt->rows; y++) {
		const struct row *l = vt->pri[y];
		int join = y ? vt->pri[y - 1]->wrap : vt->hist_count ?
			vt->hist_wrap[(vt->hist_head - 1 + vt->hist_cap) % vt->hist_cap] : 0;
		if (!join || join == vt->cols)
			continue;
		int n = l->used;
		while (n > 0 && end_blank(l->c[n - 1], l->tail))
			n--;
		if (!l->wrap && !n)
			continue;
		if (join == vt->cols - 1 && (l->c[0].attr & ATTR_WIDE))
			continue;
		return "a join the layout would not make at this width (I8)";
	}
	return NULL;
}

static const char *fuzz_broken(const struct vt *vt)
{
	if (vt->c.x < 0 || vt->c.x >= vt->cols || vt->c.y < 0 || vt->c.y >= vt->rows)
		return "cursor outside the grid";
	if (vt->top < 0 || vt->bot >= vt->rows || vt->top > vt->bot)
		return "scroll region outside the grid";
	/* the history is laid out for the screen's width, as the main screen is */
	for (int64_t i = vt_abs_first(vt); i < (int64_t)vt->scrolled; i++) {
		int n;
		vt_abs_line(vt, i, &n);
		if (n > vt->cols)
			return "a history line longer than the screen is wide";
		int slot = (int)((vt->hist_head - ((int64_t)vt->scrolled - i) + vt->hist_cap) % vt->hist_cap);
		if (vt->hist_tail[slot] != COL_DEFAULT_BG && n != vt->cols)
			return "a history line with a tail in a colour that is not full";
		const struct cell *l = vt_abs_line(vt, i, &n);
		for (int x = vt_abs_wraps(vt, i); vt_abs_wraps(vt, i) && x < n; x++)
			if (!end_blank(l[x], vt->hist_tail[slot]))
				return "a cell behind a history line's wrap that is not of its tail (I2)";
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

/* a row's cells, where its line goes on and what was erased behind it */
static bool fuzz_rows(const struct row *a, const struct row *b, int cols)
{
	return a->wrap == b->wrap && a->tail == b->tail && fuzz_cells(a->c, b->c, cols);
}

static bool fuzz_cursor(const struct vt_cursor *a, const struct vt_cursor *b)
{
	return a->x == b->x && a->y == b->y && a->wrapnext == b->wrapnext &&
	       fuzz_cells(&a->tmpl, &b->tmpl, 1) && a->charset[0] == b->charset[0] &&
	       a->charset[1] == b->charset[1] && a->gl == b->gl && a->origin == b->origin;
}

/* the whole state, both screens, the history and what each said */
static bool fuzz_same(const struct vt *a, const struct vt *b,
		      const struct fuzz_said *sa, const struct fuzz_said *sb)
{
	if (!fuzz_cursor(&a->c, &b->c) || !fuzz_cursor(&a->saved_pri, &b->saved_pri) ||
	    !fuzz_cursor(&a->saved_alt, &b->saved_alt) || a->mode != b->mode ||
	    a->state != b->state || a->top != b->top || a->bot != b->bot ||
	    a->cursor_style != b->cursor_style || a->hist_count != b->hist_count ||
	    a->scrolled != b->scrolled || memcmp(a->tabs, b->tabs, VT_MAX_COLS * sizeof *a->tabs))
		return false;
	if ((a->mode & MODE_ALTSCREEN) && (a->pri_x != b->pri_x || a->pri_y != b->pri_y))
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

/* What "the same state" compares after a resize (RESIZE.md, section 3): every
 * row of the main screen with its cells, where its line goes on and what was
 * erased behind it; every row of the history as the row interface gives it;
 * the cursor, the saved cursor and the place behind the alternate screen; the
 * rows in the history and the number of the first one. Not the alternate
 * screen and its cursors, nor the scroll region and the view, which a resize
 * resets, nor what is to be redrawn; the tab stops, which it leaves alone,
 * are compared. NULL, or what differs.
 *
 * What it can leave out:
 *   SAME_BUT_INNER  the tail of a row that goes on, and with it the cell a
 *                   wide glyph did not fit in. Another width lays the line
 *                   out anew and has only the line's tail, its last row's
 *                   (L2, L5); no round trip brings the others back, as
 *                   no content is kept (2.9). */
enum { SAME_BUT_INNER = 2 };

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

static const char *same_state(const struct vt *a, const struct vt *b, int but)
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
	/* behind the alternate screen the cursor is that screen's, and the main
	 * one has the place it left */
	bool alt = a->mode & MODE_ALTSCREEN;
	if (alt != !!(b->mode & MODE_ALTSCREEN))
		return "the screen that is shown";
	if (alt ? a->pri_x != b->pri_x || a->pri_y != b->pri_y :
		  a->c.x != b->c.x || a->c.y != b->c.y || a->c.wrapnext != b->c.wrapnext) {
		snprintf(why, sizeof why, "the cursor: %d,%d%s and %d,%d%s", alt ? a->pri_x : a->c.x,
			 alt ? a->pri_y : a->c.y, !alt && a->c.wrapnext ? "+" : "",
			 alt ? b->pri_x : b->c.x, alt ? b->pri_y : b->c.y,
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
		bool inner = ra->wrap && (but & SAME_BUT_INNER);
		if (ra->wrap != rb->wrap || (ra->tail != rb->tail && !inner)) {
			snprintf(why, sizeof why, "row %d: wrap %d tail %u and wrap %d tail %u", r,
				 ra->wrap, (unsigned)ra->tail, rb->wrap, (unsigned)rb->tail);
			return why;
		}
		if ((w = same_cells(ra->c, rb->c, inner ? ra->wrap : a->cols))) {
			snprintf(why, sizeof why, "row %d, %s", r, w);
			return why;
		}
	}
	for (int64_t i = vt_abs_first(a); i < (int64_t)a->scrolled; i++) {
		int la, lb;
		const struct cell *ca = vt_abs_line(a, i, &la), *cb = vt_abs_line(b, i, &lb);
		long long r = (long long)(i - (int64_t)a->scrolled);
		bool inner = vt_abs_wraps(a, i) && (but & SAME_BUT_INNER);
		if (inner && cb && vt_abs_wraps(a, i) == vt_abs_wraps(b, i))
			la = lb = vt_abs_wraps(a, i);
		if (!ca || !cb || la != lb || vt_abs_wraps(a, i) != vt_abs_wraps(b, i) ||
		    (vt_abs_tail(a, i) != vt_abs_tail(b, i) && !inner)) {
			snprintf(why, sizeof why,
				 "history row %lld: %d cells wrap %d tail %u and %d cells wrap %d tail %u",
				 r, la, vt_abs_wraps(a, i), (unsigned)vt_abs_tail(a, i), lb,
				 vt_abs_wraps(b, i), (unsigned)vt_abs_tail(b, i));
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

/* REP as xterm 407 has it: only what was printed just before, through DEC
 * graphics again, and its own output not again */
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
		/* a control within a sequence, or a string cut off by ESC, ends
		 * nothing: only what ends in the ground state does */
		{ "a\033[\r3b", "aaa" }, { "a\033\r[3b", "aaa" }, { "a\033[3\007b", "aaaa" },
		{ "a\033Px\033[3b", "aaaa" }, { "a\033]0;t\033[3b", "aaaa" },
		{ "a\033_x\033[3b", "aaaa" }, { "a\033Xx\033[3b", "aaaa" },
		/* a C1 in UTF-8, a format character, a sequence cut off by a
		 * character that is not ASCII end it; a combining mark keeps the base */
		{ "a\xc2\x85\033[3b", "a" }, { "a\xc2\x9c\033[3b", "a" },
		{ "a\xe2\x80\x8b\033[2b", "a" }, { "a\xe2\x80\x8d\033[2b", "a" },
		{ "a\033[\xc3\xa9\033[2b", "a" }, { "e\xcc\x81\033[2b", "eee" },
		/* only the format characters xterm counts as controls end it: of
		 * each range one; other ones of width 0 are marks to xterm */
		{ "a\xe2\x80\xaa\033[2b", "a" }, { "a\xe2\x81\xa0\033[2b", "a" },
		{ "a\xef\xbb\xbf\033[2b", "a" },
		{ "a\xd8\x9c\033[2b", "aaa" }, { "a\xe1\xa0\x8e\033[2b", "aaa" },
		{ "a\xf3\xa0\x80\x81\033[2b", "aaa" },
		/* what has no width to wcwidth() is printed once, not repeated */
		{ "\xe2\x80\xa8\033[2bZ", "\xe2\x80\xa8Z" },
		/* DEL within ESC is ignored, as xterm */
		{ "a\033\x7f[2b", "aaa" },
		/* wide, and at the edge without autowrap */
		{ "\xe7\x95\x8c\033[2b", "\xe7\x95\x8c\xe7\x95\x8c\xe7\x95\x8c" },
		{ "\033[?7l\033[1;11Hab\033[5b", "          ab" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		struct vt *vt = mk(12, 3, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
	/* DEC graphics: the line drawing character again, not a plain one */
	struct vt *vt = mk(12, 3, 0);
	w(vt, "\033(0q\033[3b");
	bool gfx = true;
	for (int x = 0; x < 4; x++)
		gfx &= vt->pri[0]->c[x].cp == 0x2500 && (vt->pri[0]->c[x].attr & ATTR_DECGFX);
	CHECK(gfx && vt->pri[0]->c[4].cp == ' ');
	vt_free(vt);
	/* across the end of a row */
	vt = mk(12, 3, 0);
	w(vt, "abcdefghijkl\033[2b");
	CHECK_STR(row(vt, 0), "abcdefghijkl");
	CHECK_STR(row(vt, 1), "ll");
	vt_free(vt);
	/* a resize between the character and REP changes nothing */
	vt = mk(4, 2, 0);
	w(vt, "x");
	CHECK(vt_resize(vt, 6, 3));
	w(vt, "\033[2b");
	CHECK_STR(row(vt, 0), "xxx");
	vt_free(vt);
	/* a wide one on a grid now too narrow for it: not printed, nor repeated
	 * (RESIZE.md W4) */
	vt = mk(2, 3, 0);
	w(vt, "\xe7\x95\x8c");
	CHECK(vt_resize(vt, 1, 3));
	w(vt, "\033[5b");
	CHECK(vt->c.y == 0 && vt->c.x == 0);
	w(vt, "\033[2;1Ha\xe7\x95\x8c\033[2b");
	CHECK_STR(row(vt, 1), "a");
	CHECK_STR(row(vt, 2), "");
	vt_free(vt);
	/* the last copy takes the left half of a wide one: its right half goes */
	vt = mk(4, 1, 0);
	w(vt, "\033[1;3H\xe7\x95\x8c\033[Hx\033[2b");
	CHECK(vt->pri[0]->c[2].cp == 'x' && vt->pri[0]->c[3].cp == ' ' && !vt->pri[0]->c[3].attr);
	vt_free(vt);

	/* c ESC [ n b leaves the screen as c n + 1 times does, in any state: insert
	 * mode, wide characters, autowrap off, DEC graphics, a scroll region, origin
	 * mode, a pending wrap; over rows written in these modes */
	static const char *chars[] = { "x", "\xe7\x95\x8c", "q", "\xc3\xa9", "\xf0\x9f\x98\x80" };
	static const int widths[] = { 1, 2, 1, 1, 2 };
	static const char *prep[] = {
		"", "\033[4h", "\033[?7l", "\033(0", "\033[4h\033(0", "\033[4h\033[?7l",
		"\033[2;3r", "\033[4h\033[2;4r", "\033[41m", "\033[4h\033[1;7;44m",
		"\033)0\016", "\033[?1049h\033[4h", "\033[2;3r\033[?6h", "\033[4h\033[1;2r",
	};
	long bad = 0, inserted = 0, cut = 0, pending = 0;
	fuzz_state = 0x2545f4914f6cdd1dULL; /* xorshift stays at 0 from 0 */
	for (int round = 0; round < 4000; round++) {
		int cols = 1 + (int)(fuzz_rand() % (round % 2 ? 40 : 6));
		int rows = 1 + (int)(fuzz_rand() % (round % 2 ? 6 : 3));
		struct vt *a = mk(cols, rows, 20), *b = mk(cols, rows, 20);
		char s[64];
		/* the fill: text, wide ones, colours, moves, insert mode and autowrap */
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
		if (fuzz_rand() % 4 == 0) { /* a pending wrap, kept or not by autowrap after */
			snprintf(s, sizeof s, "\033[?7h\033[%dCZ\033[?7%c", cols, fuzz_rand() % 2 ? 'h' : 'l');
			w(a, s), w(b, s);
			pending += a->c.wrapnext;
		}
		int k = (int)(fuzz_rand() % (sizeof chars / sizeof chars[0]));
		const char *c = chars[k];
		w(a, c), w(b, c);
		int n = (int)(fuzz_rand() % (unsigned)(3 * cols * rows + 3));
		int limit = cols / widths[k] * (2 * rows + 1); /* past it REP cuts the count */
		memset(a->dirty, 0, (size_t)rows);
		memset(b->dirty, 0, (size_t)rows);
		snprintf(s, sizeof s, "\033[%db", n);
		w(a, s);
		for (int i = 0; i < (n < 1 ? 1 : n); i++)
			w(b, c);
		bool same = fuzz_cursor(&a->c, &b->c) && a->hist_count <= b->hist_count;
		/* a count that is cut scrolls fewer rows in, but enough that the
		 * screen is the same, tails too (RESIZE.md W1) */
		for (int y = 0; y < rows; y++)
			same &= fuzz_cells(a->line[y]->c, b->line[y]->c, cols) &&
				a->line[y]->wrap == b->line[y]->wrap &&
				a->line[y]->tail == b->line[y]->tail &&
				a->line[y]->used == b->line[y]->used && a->dirty[y] >= b->dirty[y];
		if (n <= limit) { /* the history too, line by line */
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
	/* the rounds did reach insert mode, the cut count and a pending wrap */
	CHECK(inserted > 600 && cut > 600 && pending > 300);
}

/* DECSCUSR and DECSTR as xterm 407 */
static void test_xterm_resets(void)
{
	struct vt *vt = mk(10, 4, 0);
	/* DECSCUSR 7 and up keep the style */
	w(vt, "\033[3 q\033[7 q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	w(vt, "\033[99 q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	w(vt, "\033[6 q");
	CHECK(vt->cursor_style == CURSOR_BAR);
	/* DECSTR resets it, and redraws the cursor's row */
	memset(vt->dirty, 0, 4);
	w(vt, "\033[!p");
	CHECK(vt->cursor_style == CURSOR_BLOCK && vt->dirty[vt->c.y]);
	vt_free(vt);

	/* DECSTR keeps a pending wrap, and resets only this screen's saved cursor */
	vt = mk(10, 4, 0);
	w(vt, "\033[1;10HZ\033[!pY");
	CHECK(vt->pri[0]->c[9].cp == 'Z' && vt->pri[1]->c[0].cp == 'Y');
	w(vt, "\033[2;5H\0337\033[?1049h\033[!p\033[?1049l\033[4;1H\0338X");
	CHECK(vt->c.y == 1 && vt->c.x == 5 && vt->pri[1]->c[4].cp == 'X');
	vt_free(vt);
	/* the saved cursor it resets is home with no wrap pending, also where
	 * the cursor has one (RESIZE.md 2.10; xterm keeps it there) */
	vt = mk(10, 4, 0);
	w(vt, "\033[1;10HZ\033[!p\0338Y");
	CHECK(vt->pri[0]->c[0].cp == 'Y' && vt->pri[1]->c[0].cp == ' ' && !vt->pri[0]->wrap);
	CHECK(!vt->saved_alt.wrapnext);
	w(vt, "\033[?1049h\033[1;10HZ\033[!p");
	CHECK(vt->c.wrapnext && !vt->saved_alt.wrapnext && vt->saved_alt.x == 0);
	vt_free(vt);
}

/* VT_FUZZ_SEEDS=100000 ./test_vt for a long run */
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

		/* the same bytes in one piece and in small ones */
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

		/* in pieces, with what a window does in between */
		static struct fuzz_said sv;
		struct vt_callbacks cbv = { .write = fuzz_write, .title = fuzz_title, .ud = &sv };
		struct vt *vt = vt_new(cols, rows, 50, &cbv);
		for (size_t i = 0; i < n && failures == before;) {
			size_t k = 1 + fuzz_rand() % 600;
			k = k > n - i ? n - i : k;
			vt_write(vt, buf + i, k);
			i += k;
			const char *why = fuzz_broken(vt);
			/* K3: no place of the cursor outlives output to the main screen */
			if (!why && vt->keep_cur && !(vt->mode & MODE_ALTSCREEN))
				why = "the cursor's place kept past output to the main screen";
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

/* Text that is not ASCII goes in runs (put_utf8()) where vt_write() has the
 * whole sequence, and through put() byte by byte, which never has it: the two
 * must end the same, for runs that meet the end of the row, wide glyphs they
 * cut, a pending wrap, insert mode, characters of no width, sequences that are
 * cut off or no character, C1 controls, REP and all of fuzz_frags. */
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
	CHECK(cut > 20); /* runs did end at the end of the row */

	/* a run is one cell or two a character, and stops at the row's end */
	struct vt *vt = mk(5, 2, 0);
	w(vt, "\xe6\xbc\xa2\xc3\xa4\xe5\xad\x97\xe6\xbc\xa2");
	CHECK_STR(row(vt, 0), "\xe6\xbc\xa2\xc3\xa4\xe5\xad\x97");
	CHECK_STR(row(vt, 1), "\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 5 && vt->c.x == 2 && vt->c.y == 1);
	CHECK((vt->pri[0]->c[0].attr & ATTR_WIDE) && (vt->pri[0]->c[1].attr & ATTR_WDUMMY));
	CHECK(vt->pri[0]->c[2].attr & ATTR_TEXT);
	/* and the row is drawn again */
	memset(vt->dirty, 0, 2);
	w(vt, "\r\xc3\xb6\xc3\xb6");
	CHECK(!vt->dirty[0] && vt->dirty[1]);
	vt_free(vt);
}

/* What the display shows of row r: its cells, padded with its tail */
static void shown_row(const struct vt *vt, int r, struct cell *out)
{
	int len;
	const struct cell *l = vt_view_line(vt, r, &len);
	uint32_t tail = vt_abs_tail(vt, (int64_t)vt->scrolled - vt->view + r);
	for (int x = 0; x < vt->cols; x++)
		out[x] = l && x < len ? l[x] : (struct cell){ ' ', COL_DEFAULT_FG, tail, 0, 0 };
}

/* A frame as mwt.c draws one: the block that moved up moved in the picture,
 * then the rows marked drawn anew */
static void shift_frame(struct vt *vt, struct cell *pic)
{
	int c = vt->cols;
	if (vt->shift_n)
		memmove(pic + (size_t)vt->shift_top * c, pic + (size_t)(vt->shift_top + vt->shift_n) * c,
			(size_t)(vt->shift_bot - vt->shift_top + 1 - vt->shift_n) * c * sizeof *pic);
	for (int r = 0; r < vt->rows; r++)
		if (vt->dirty[r]) {
			shown_row(vt, r, pic + (size_t)r * c);
			vt->dirty[r] = false;
		}
	vt->shift_n = 0;
}

/* VT33: rows that only move up are no rows to draw: the display moves their
 * pixels (vt.shift_n) and draws what is marked. A picture kept that way is the screen,
 * after any output, view and resize. */
static void test_shift(void)
{
	/* a line feed at the bottom: one block moved, one row to draw */
	struct vt *vt = mk(10, 4, 10);
	w(vt, "a\r\nb\r\nc\r\nd");
	memset(vt->dirty, 0, 4);
	vt->shift_n = 0;
	w(vt, "\033[2;1Hx\033[4;1H\r\ne");
	CHECK(vt->shift_n == 1 && vt->shift_top == 0 && vt->shift_bot == 3 && vt->shift_hist);
	CHECK(vt->dirty[0] && !vt->dirty[1] && !vt->dirty[2] && vt->dirty[3]); /* x went up */
	w(vt, "\r\nf");
	CHECK(vt->shift_n == 2 && vt->dirty[2] && vt->dirty[3] && !vt->dirty[1]);
	/* as many rows as the region has: the region drawn anew */
	w(vt, "\r\n\r\n");
	CHECK(vt->shift_n == 0 && vt->dirty[0] && vt->dirty[1] && vt->dirty[2] && vt->dirty[3]);
	/* another region: the first drawn anew, the second moved */
	memset(vt->dirty, 0, 4);
	w(vt, "\r\n\033[2;3r\033[3;1H\r\n");
	CHECK(vt->shift_n == 1 && vt->shift_top == 1 && vt->shift_bot == 2 && !vt->shift_hist);
	CHECK(vt->dirty[0] && vt->dirty[3]);
	/* the view scrolled back: nothing moves, what is shown of the history
	 * stays where it is, and the rows of the screen below it are drawn anew */
	w(vt, "\033[r");
	vt_mark_all(vt);
	CHECK(vt->shift_n == 0);
	vt_scroll_view(vt, 1);
	memset(vt->dirty, 0, 4);
	w(vt, "\033[4;1H\r\n");
	CHECK(vt->shift_n == 0 && !vt->dirty[0] && vt->dirty[3]);
	vt_free(vt);
	/* Whether the rows went into the history, where the lines count on with
	 * them (vt.scrolled): not without one, not from the alternate screen, not
	 * by DL below the first row. A selection is by line. */
	vt = mk(10, 4, 0);
	w(vt, "a\r\nb\r\nc\r\nd");
	vt_mark_all(vt);
	w(vt, "\r\n");
	CHECK(vt->shift_n == 1 && !vt->shift_hist && vt->scrolled == 0);
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[?1049ha\r\nb\r\nc\r\nd\r\n");
	CHECK(vt->shift_n == 1 && !vt->shift_hist);
	w(vt, "\033[?1049l\033[4;1H\r\n\r\n");
	CHECK(vt->shift_n == 2 && vt->shift_hist && vt->scrolled == 2);
	w(vt, "\033[2;1H\033[M");
	CHECK(vt->shift_n == 1 && vt->shift_top == 1 && !vt->shift_hist);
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
				if (vt->cols != oc || vt->rows != orows) { /* the same size does nothing */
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

/* What the review of RESIZE.md's text on 2026-11-29 made explicit: each as the
 * code did it already, held here so the text and the code stay one. */
/* REP cut short leaves the screen as every copy would: cells, joins, tails
 * and the cursor, from any row and column, in a region, in colours, with wide
 * glyphs and insert mode; only the history has fewer rows (RESIZE.md W1). The
 * cut once stopped at one screenful: 2x4, yy CR LF, red, a and REP 15 left
 * the first row with its old tail. */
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
			same = same && ra->wrap == rb->wrap && ra->tail == rb->tail;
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
	/* the review's case */
	struct vt *a = mk(2, 4, 0);
	w(a, "yy\r\n\033[41ma\033[15b");
	CHECK(a->pri[0]->tail == 1);
	vt_free(a);
}

static void test_rules_text(void)
{
	/* A4: a resize to the size it has resets nothing, and keeps e0 */
	struct vt *vt = mk(10, 4, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[2;3r\033[1;4H\033H");
	vt_scroll_view(vt, 2);
	int end = vt->kept_end;
	CHECK(vt_resize(vt, 10, 4));
	CHECK(vt->top == 1 && vt->bot == 2 && vt->tabs[3] && vt->view == 2);
	CHECK(vt->kept_end == end && !vt->keep_view);
	vt_free(vt);

	/* W3: without autowrap a wide glyph that does not fit goes into the last
	 * two cells, and the cursor stays in the last column */
	vt = mk(5, 2, 0);
	w(vt, "\033[?7labcd\xe4\xbd\xa0");
	CHECK(vt->pri[0]->c[2].cp == 'c' && vt->pri[0]->c[3].cp == 0x4f60 &&
	      (vt->pri[0]->c[4].attr & ATTR_WDUMMY));
	CHECK(vt->c.x == 4 && vt->c.y == 0 && !vt->c.wrapnext && !vt->pri[0]->wrap);
	vt_free(vt);

	/* L6 and L4: at one column, what is taken back leaves no content here;
	 * the line is one row then, not one that ends empty */
	vt = mk(3, 3, 10);
	w(vt, "\033[1;3H\xe4\xbd\xa0");
	CHECK(vt->pri[0]->wrap == 2);
	CHECK(vt_resize(vt, 1, 3));
	CHECK(!vt->pri[0]->wrap && !vt->pri[1]->wrap && vt->hist_count == 0);
	vt_free(vt);

	/* the DECSTBM row: a resize resets the region and keeps DECOM */
	vt = mk(10, 4, 10);
	w(vt, "\033[2;3r\033[?6h");
	CHECK(vt_resize(vt, 8, 4));
	CHECK(vt->c.origin && vt->top == 0 && vt->bot == 3);
	vt_free(vt);

	/* RIS leaves the alternate screen without DECRC, and ends K3 and K4 */
	vt = mk(10, 4, 10);
	w(vt, "ab\033[1;8H\033[?1049hx");
	CHECK(vt_resize(vt, 6, 4));
	CHECK(vt->keep_cur && vt->keep_view);
	w(vt, "\033c");
	CHECK(!(vt->mode & MODE_ALTSCREEN) && vt->c.x == 0 && vt->c.y == 0 && !vt->pri_saved);
	CHECK(!vt->keep_cur && !vt->keep_view && vt->pri[0]->used == 0);
	vt_free(vt);

	/* K4: IL in the last row moves no row that stays, and ends the start all
	 * the same; ED 0 and a prompt written again do not */
	vt = mk(10, 4, 10);
	w(vt, "a\r\nb\r\n$ ");
	CHECK(vt_resize(vt, 8, 4));
	w(vt, "\r\033[J$ ");
	CHECK(vt->keep_view);
	w(vt, "\033[4H\033[L\033[3H");
	CHECK(!vt->keep_view);
	vt_free(vt);

	/* 2.10: a resize leaves the tab stops alone, as xterm. Narrower and back
	 * loses none, a wider window gets no new ones, and TBC 3 clears those
	 * beyond the screen too. */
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

	/* K6 and A1: a row before the last of its line keeps its own tail and gap
	 * cell at its width; another width and back gives it the line's (L5,
	 * H1), with nothing cut and nothing written */
	vt = mk(6, 3, 0);
	w(vt, "\033[41m\033[K\033[mabcde\xe6\xbc\xa2x");
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[0]->tail == 1 && vt->pri[0]->c[5].bg == 1);
	CHECK(vt->pri[1]->tail == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 7, 3) && vt->pri[0]->wrap == 7);
	CHECK(vt_resize(vt, 6, 3) && vt->pri[0]->wrap == 5);
	CHECK(vt->pri[0]->tail == COL_DEFAULT_BG && vt->pri[0]->c[5].bg == COL_DEFAULT_BG);
	vt_free(vt);

	/* H5: a row below a region that starts in the first row stays on the
	 * screen and counts one more for each row H1 takes from the region; the
	 * callback counts from the first row below it, row 3 as counted before */
	vt = mk(10, 5, 10);
	w(vt, "\033[5;1HZ\033[1;3r\033[3;1Ha");
	uint64_t s0 = vt->scrolled;
	CHECK(vt->pri[4]->c[0].cp == 'Z');
	w(vt, "\n");
	CHECK(vt->pri[4]->c[0].cp == 'Z' && vt->hist_count == 1 && vt->scrolled == s0 + 1);
	CHECK(renum_calls == 1 && renum_rows == 1 && renum_from == (int64_t)s0 + 3);
	vt_free(vt);

	/* H2: at one column L6 takes the wide glyphs out of the history's lines
	 * too, and they do not come back */
	vt = mk(6, 2, 10);
	w(vt, "a\xe6\xbc\xa2" "b\r\n\r\n\r\n");
	CHECK(vt->hist_count == 2);
	int len;
	const struct cell *h = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(len == 4 && h[0].cp == 'a' && h[1].cp == 0x6f22 && h[3].cp == 'b');
	CHECK(vt_resize(vt, 1, 2) && vt_resize(vt, 6, 2));
	h = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(len == 2 && h[0].cp == 'a' && h[1].cp == 'b' && !vt_abs_wraps(vt, vt_abs_first(vt)));
	vt_free(vt);

	/* E3 and the print row of 2.10: a print in insert mode never sets the
	 * tail, also where the shift reaches the last column; ICH does there */
	vt = mk(3, 1, 0);
	w(vt, "ab\033[41m\033[4h\033[1;1Hx");
	CHECK(vt->pri[0]->c[0].cp == 'x' && vt->pri[0]->c[2].cp == 'b');
	CHECK(vt->pri[0]->tail == COL_DEFAULT_BG);
	w(vt, "\033[4l\033[1;3H\033[@");
	CHECK(vt->pri[0]->tail == 1 && vt->pri[0]->c[2].bg == 1);
	vt_free(vt);

	/* E3: ICH and insert mode on the right half of a wide glyph erase both
	 * halves in the cursor's background first; on the left half it moves */
	for (int irm = 0; irm < 2; irm++) {
		vt = mk(8, 1, 0);
		w(vt, "a\xe6\xbc\xa2" "b\033[41m\033[3G");
		w(vt, irm ? "\033[4hx" : "\033[@");
		const struct cell *r = vt->pri[0]->c;
		CHECK(r[0].cp == 'a' && r[1].cp == ' ' && r[1].bg == 1 && !(r[1].attr & ATTR_WIDE));
		CHECK(r[2].cp == (irm ? 'x' : ' ') && r[2].bg == 1);
		CHECK(r[3].cp == ' ' && r[3].bg == 1 && !(r[3].attr & ATTR_WDUMMY) && r[4].cp == 'b');
		CHECK(vt->pri[0]->tail == COL_DEFAULT_BG);
		vt_free(vt);
	}
	vt = mk(8, 1, 0);
	w(vt, "a\xe6\xbc\xa2" "b\033[2G\033[@");
	CHECK(vt->pri[0]->c[2].cp == 0x6f22 && (vt->pri[0]->c[3].attr & ATTR_WDUMMY) &&
	      vt->pri[0]->c[4].cp == 'b');
	vt_free(vt);

	/* E1: 1049 erases the alternate screen on entering, 1047 on leaving, in
	 * the cursor's background, and that sets the tails; 47 erases nothing */
	vt = mk(6, 2, 0);
	w(vt, "\033[41m\033[?1049h");
	CHECK(vt->alt[0]->tail == 1 && vt->alt[1]->tail == 1 && vt->alt[1]->c[5].bg == 1);
	vt_free(vt);
	vt = mk(6, 2, 0);
	w(vt, "\033[41m\033[?47h");
	CHECK(vt->alt[0]->tail == COL_DEFAULT_BG && vt->alt[0]->c[0].bg == COL_DEFAULT_BG);
	vt_free(vt);
	vt = mk(6, 2, 0);
	w(vt, "\033[?1047habc\033[44m\033[?1047l");
	CHECK(vt->alt[0]->tail == 4 && vt->alt[1]->tail == 4 && vt->alt[0]->c[0].cp == ' ' &&
	      vt->alt[0]->c[0].bg == 4);
	vt_free(vt);

	/* X1: behind the main screen the alternate screen's saved cursor keeps
	 * its rows, the first row without one; while it is shown its cursor */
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

	/* W1: REP past two screenfuls and a row is cut to that; the screen is
	 * the same as with every copy, the history has fewer rows */
	vt = mk(4, 2, 5000);
	w(vt, "a\033[12b");
	CHECK(vt->hist_count == 2);
	vt_free(vt);
	vt = mk(4, 2, 5000);
	w(vt, "a\033[1000b");
	/* 1001 characters: a full row and one in the last, as written one by
	 * one; 21 written, in 6 rows */
	CHECK(vt->hist_count == 4 && vt->c.x == 1 && vt->c.y == 1 && !vt->c.wrapnext);
	CHECK(vt->pri[0]->c[3].cp == 'a' && vt->pri[1]->c[0].cp == 'a' && vt->pri[1]->c[1].cp == ' ');
	vt_free(vt);

	/* A4: the size is clamped first; at the most columns a resize to more is
	 * one to the size it has, and keeps the region */
	vt = mk(10, 4, 0);
	CHECK(vt_resize(vt, 100000, 3) && vt->cols == VT_MAX_COLS && vt->rows == 3);
	w(vt, "\033[2;3r");
	CHECK(vt_resize(vt, 5000, 3) && vt->top == 1 && vt->bot == 2);
	CHECK(vt_resize(vt, 0, 0) && vt->cols == 1 && vt->rows == 1);
	CHECK(vt_resize(vt, 10, 100000) && vt->rows == VT_MAX_ROWS);
	vt_free(vt);

	/* J3a: the last cell before the join, written or erased, ends the line
	 * in this row; a cell before it does not */
	for (int k = 0; k < 3; k++) {
		vt = mk(4, 3, 0);
		w(vt, "abcde");
		CHECK(vt->pri[0]->wrap == 4);
		w(vt, k == 0 ? "\033[1;4Hx" : k == 1 ? "\033[1;4H\033[X" : "\033[1;3Hx");
		CHECK(vt->pri[0]->wrap == (k == 2 ? 4 : 0));
		vt_free(vt);
	}

	/* J8: a resize sets joins by L2 and L3 without autowrap too */
	vt = mk(4, 3, 0);
	w(vt, "abcdef\033[?7l");
	CHECK(vt_resize(vt, 3, 3) && vt->pri[0]->wrap == 3 && vt->pri[1]->wrap == 0);
	CHECK(vt_resize(vt, 6, 3) && vt->pri[0]->wrap == 0 && vt->pri[0]->c[5].cp == 'f');
	vt_free(vt);

	/* J7: ED 1, ED 0 from the first cell and RIS end the history's newest
	 * line; ED 0 from another cell of the first row does not */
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

	/* 2.10: IL and DL take the cursor to column 0 */
	for (int dl = 0; dl < 2; dl++) {
		vt = mk(4, 3, 10);
		w(vt, dl ? "ab\033[M" : "ab\033[L");
		CHECK(vt->c.x == 0);
		vt_free(vt);
	}

	/* K5: a window taller than the screen Ctrl-L cleared shows as many rows
	 * of the history above it as it is taller, all it has at most; at that
	 * height again, also by way of a shorter one, the cleared screen alone */
	vt = mk(20, 6, 100);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n8\r\n9\r\n10\033[H\033[2J$ ");
	CHECK(vt->hist_count == 4 && vt->pri[0]->c[0].cp == '$');
	CHECK(vt_resize(vt, 20, 9) && vt->hist_count == 1 && vt->pri[3]->c[0].cp == '$');
	CHECK(vt->pri[0]->c[0].cp == '2' && vt->pri[2]->c[0].cp == '4');
	CHECK(vt_resize(vt, 20, 6) && vt->hist_count == 4 && vt->pri[0]->c[0].cp == '$');
	CHECK(vt_resize(vt, 20, 4) && vt_resize(vt, 20, 6));
	CHECK(vt->hist_count == 4 && vt->pri[0]->c[0].cp == '$');
	CHECK(vt_resize(vt, 20, 12) && vt->hist_count == 0 && vt->pri[4]->c[0].cp == '$');
	CHECK(vt->pri[0]->c[0].cp == '1');
	vt_free(vt);

	/* erasing the row a full row went on into keeps that join (J6); laid
	 * out at 100 columns it is a join of 80 that writing clears (L3, J9) */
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
		CHECK(vt->pri[0]->wrap == (mid ? 0 : 80));
		if (mid)
			CHECK(vt_resize(vt, 80, 4) && !vt->pri[0]->wrap);
		vt_free(vt);
	}
}

/* A row of the history whose join goes is stored as push_hist() stores a row
 * that ends its line: the cells before the join that were none of its content
 * go with it (H1). Kept, the row was longer than after any change of width and
 * back, and nothing else differed. */
static void test_hist_unjoined(void)
{
	/* by J7: ED 2 ends the history's newest line */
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
	CHECK(!same_state(vt, b, 0));
	vt_free(vt);
	vt_free(b);
	/* by J9: the first row of the screen begins with something else */
	vt = mk(6, 2, 10);
	w(vt, "ab\033[6G\xe6\xbc\xa2\r\n\033[1;1Hx");
	vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(len == 2 && vt_abs_wraps(vt, vt_abs_first(vt)) == 0);
	vt_free(vt);
	/* a row erased in a colour keeps its cells to the last column */
	vt = mk(6, 2, 10);
	w(vt, "\033[41m\033[2K\033[m\033[6G\xe6\xbc\xa2\r\n\033[2J");
	vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(len == 6 && vt_abs_tail(vt, vt_abs_first(vt)) == 1);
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
	CHECK(vt->hist_count == 0); /* alt screen never feeds history */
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
	/* other parameters ask nothing, as in xterm */
	w(vt, "\033[>1c\033[>1q");
	CHECK_STR(replybuf, "");
	w(vt, "\033[18t");
	CHECK_STR(replybuf, "\033[8;5;10t");
	w(vt, "\033]0;hello\a");
	CHECK_STR(titlebuf, "hello");
	w(vt, "\033]2;w\xc3\xa4rld\033\\");
	CHECK_STR(titlebuf, "w\xc3\xa4rld");
	/* DECRQM: set, reset, unknown; 2027 stays unknown until it is in */
	replybuf[0] = 0;
	w(vt, "\033[?2004h\033[?2004$p\033[?1049$p\033[?2027$p\033[?25$p");
	CHECK_STR(replybuf, "\033[?2004;1$y\033[?1049;2$y\033[?2027;0$y\033[?25;1$y");
	replybuf[0] = 0;
	w(vt, "\033[4h\033[4$p\033[20$p\033[99$p\033[4l"); /* 20, LNM: never set */
	CHECK_STR(replybuf, "\033[4;1$y\033[20;4$y\033[99;0$y");
	/* 4: modes mwt knows of but does not have, so setting them never takes */
	replybuf[0] = 0;
	w(vt, "\033[?3h\033[?3$p\033[?5$p\033[?12$p\033[?45$p\033[?69$p\033[?1005$p");
	CHECK_STR(replybuf, "\033[?3;4$y\033[?5;4$y\033[?12;4$y\033[?45;4$y"
			    "\033[?69;4$y\033[?1005;4$y");
	/* the VT102's printer modes, DECPFF and DECPEX (COMPAT.md) */
	replybuf[0] = 0;
	w(vt, "\033[?18h\033[?19h\033[?18$p\033[?19$p");
	CHECK_STR(replybuf, "\033[?18;4$y\033[?19;4$y");
	replybuf[0] = 0;
	w(vt, "\033[2$p\033[19$p\033[12l\033[12$p\033[21$p"); /* SRM: no local echo */
	CHECK_STR(replybuf, "\033[2;4$y\033[19;4$y\033[12;3$y\033[21;0$y");
	/* 3: 1035 is always on, the keypad sends the same in any mode; turning it
	 * off does not take */
	replybuf[0] = 0;
	w(vt, "\033[?1035$p\033[?1035l\033[?1035$p\033=\033[?1035$p\033>");
	CHECK_STR(replybuf, "\033[?1035;3$y\033[?1035;3$y\033[?1035;3$y");
	/* DECNKM is the keypad mode of ESC = and ESC > */
	replybuf[0] = 0;
	w(vt, "\033[?66$p\033=\033[?66$p\033>\033[?66h");
	CHECK(vt->mode & MODE_APPKEYPAD);
	w(vt, "\033[?66l");
	CHECK(!(vt->mode & MODE_APPKEYPAD));
	CHECK_STR(replybuf, "\033[?66;2$y\033[?66;1$y");
	/* a private mode with an intermediate is not a set or reset */
	w(vt, "\033[?2004$h\033[?2004$l");
	CHECK(vt->mode & MODE_BRACKETED);
	w(vt, "\033[?2004l");
	/* DCS strings are swallowed without output */
	w(vt, "\033P+q544e\033\\ok");
	CHECK_STR(row(vt, 2), "   ok");
	vt_free(vt);
}

/* vt_key: the bytes of the keys tests/keys.py checks under sway, here without a
 * display; plus DECCKM, all F keys and the edge cases (VT35 to VT37). */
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
	/* DECCKM: SS3 without modifiers, CSI 1 ; m with them, as xterm */
	w(vt, "\033[?1h");
	CHECK_STR(key(vt, VT_KEY_UP, 0), "\033OA");
	CHECK_STR(key(vt, VT_KEY_HOME, 0), "\033OH");
	CHECK_STR(key(vt, VT_KEY_BEGIN, 0), "\033OE");
	CHECK_STR(key(vt, VT_KEY_MENU, 0), "\033[29~");
	CHECK_STR(key(vt, VT_KEY_UP, S), "\033[1;2A");
	CHECK_STR(key(vt, VT_KEY_INSERT, 0), "\033[2~");
	/* the keypad mode changes nothing, see CAVEATS.md */
	w(vt, "\033[?1l\033=");
	CHECK_STR(key(vt, VT_KEY_ENTER, 0), "\r");
	CHECK_STR(key(vt, VT_KEY_ENTER, A), "\033\r");
	CHECK_STR(key(vt, VT_KEY_UP, 0), "\033[A");
	/* no room, no key: nothing */
	char small[3];
	CHECK(vt_key(vt, VT_KEY_UP, 0, small, sizeof small) == 3);
	CHECK(vt_key(vt, VT_KEY_UP, C, small, sizeof small) == 0);
	CHECK(vt_key(vt, VT_KEY_COUNT, 0, small, sizeof small) == 0);
	CHECK(vt_key(vt, (enum vt_key)-1, 0, small, sizeof small) == 0);
	/* the longest there is, ESC [ 2 4 ; 8 ~, fits in 16 */
	char big[16];
	CHECK(vt_key(vt, VT_KEY_F12, S | A | C, big, sizeof big) == 7);
	vt_free(vt);
}

/* VT30: OSC 4, 10, 11 and 12 queries: answered with the colors as drawn, in
 * xterm's form, ended as the question was; setting a color is ignored. */
static void test_color_queries(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033]11;?\033\\");
	CHECK_STR(replybuf, "\033]11;rgb:1e1e/1e1e/1e1e\033\\");
	replybuf[0] = 0;
	w(vt, "\033]10;?\a");
	CHECK_STR(replybuf, "\033]10;rgb:dcdc/dcdc/cccc\a");
	/* each further entry is the next number: 10, 11, 12 */
	replybuf[0] = 0;
	w(vt, "\033]10;?;?;?\a");
	CHECK_STR(replybuf, "\033]10;rgb:dcdc/dcdc/cccc\a\033]11;rgb:1e1e/1e1e/1e1e\a"
			    "\033]12;rgb:0000/ffff/7f7f\a");
	/* a set in the list is skipped, a query after it still answered */
	replybuf[0] = 0;
	w(vt, "\033]10;#ffffff;?\a");
	CHECK_STR(replybuf, "\033]11;rgb:1e1e/1e1e/1e1e\a");
	/* palette entries, pairs of index and spec */
	replybuf[0] = 0;
	w(vt, "\033]4;1;?;255;?\033\\");
	CHECK_STR(replybuf, "\033]4;1;rgb:0101/0101/0202\033\\\033]4;255;rgb:ffff/0101/0202\033\\");
	/* nothing for what is not a query or out of range */
	replybuf[0] = 0;
	w(vt, "\033]4;1;red\a\033]4;256;?\a\033]4;x;?\a\033]4;1\a\033]11;\a"
	      "\033]13;?\a\033]104\a\033]4x;1;?\a");
	CHECK_STR(replybuf, "");
	/* a query does not touch the screen or the title */
	w(vt, "\033]0;t\aok");
	CHECK_STR(row(vt, 0), "ok");
	CHECK_STR(titlebuf, "t");
	vt_free(vt);
	/* without the callback no answer */
	struct vt_callbacks cb = { .write = on_write };
	vt = vt_new(10, 3, 0, &cb);
	replybuf[0] = 0;
	w(vt, "\033]11;?\a\033]4;1;?\a");
	CHECK_STR(replybuf, "");
	vt_free(vt);
}

/* VT29: DECRQCRA. Each sum worked out by hand: the codes of the cells plus
 * their attribute bits, negated, in 16 bits; an erased cell is a blank, 0x20. */
static void test_checksum(void)
{
	struct vt *vt = mk(10, 5, 0);
	w(vt, "AB\033[1;1;1;1;1;2*y");
	CHECK_STR(replybuf, ""); /* off unless allowed */
	vt->allow_checksum = true;
	w(vt, "\033[2;1;1;1;1;2*y"); /* 'A' + 'B' = 0x83 */
	CHECK_STR(replybuf, "\033P2!~FF7D\033\\");
	replybuf[0] = 0;
	w(vt, "\033[3;1;1;2;1;2*y"); /* only column 2: 'B' = 0x42 */
	CHECK_STR(replybuf, "\033P3!~FFBE\033\\");
	replybuf[0] = 0;
	w(vt, "\033[1;1;3;1;2;10*y"); /* top below bottom: nothing */
	CHECK_STR(replybuf, "\033P1!~0000\033\\");
	replybuf[0] = 0;
	w(vt, "\b\033[K\033[1;1;1;1;1;2*y"); /* erased is a blank: 'A' + 0x20 */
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
	w(vt, "\033[2J\033[H\xe6\xbc\xa2\033[1;1;1;1;1;2*y"); /* wide: ESC, a blank */
	CHECK_STR(replybuf, "\033P1!~FFC5\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\xe4\xb8\xadq\033[1;1;1;1;1;3*y"); /* xterm 390: FF54 */
	CHECK_STR(replybuf, "\033P1!~FF54\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\xc3\xa4\033[1;1;1;1;1;1*y"); /* Latin-1 cut to 7 bits: 0x64 */
	CHECK_STR(replybuf, "\033P1!~FF9C\033\\");
	replybuf[0] = 0;
	/* origin mode: rows count from the top margin */
	w(vt, "\033[2J\033[2;4r\033[?6h\033[HC\033[1;1;1;1;1;1*y");
	CHECK_STR(replybuf, "\033P1!~FFBD\033\\");
	replybuf[0] = 0;
	w(vt, "\033[?6l\033[r\033[1;1;1;1;1;1*y"); /* row 1 holds a blank */
	CHECK_STR(replybuf, "\033P1!~FFE0\033\\");
	replybuf[0] = 0;
	w(vt, "\033[2J\033[H\033[8mA\033[0m\xc3\xbf\033[1;9;1;1;1;2*y"); /* + 0x08; 0xFF is 0 */
	CHECK_STR(replybuf, "\033P1!~FFB7\033\\");
	replybuf[0] = 0;
	w(vt, "\033[1;2*y"); /* two: the rectangle's top and left, 44 blanks and the 0xFF */
	CHECK_STR(replybuf, "\033P1!~FA80\033\\");
	vt_free(vt);
}

/* The sum over a large screen passes INT_MAX: 4096x1500 cells of 374 each */
static void test_checksum_large(void)
{
	struct vt *vt = mk(4096, 1500, 0);
	vt->allow_checksum = true;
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
	/* DEL and C1 never get into a title, which goes on to the compositor */
	struct vt *vt = mk(10, 2, 0);
	w(vt, "\033]2;a\x7f" "b\xc2\x85" "c\xc2\x9b" "d\xc3\xa4\a");
	CHECK_STR(titlebuf, "abcd\xc3\xa4");
	vt_free(vt);
}

/* An OSC holds VT_OSC_MAX - 1 bytes, its number and the ';' among them. */
static void test_osc_long(void)
{
	struct vt *vt = mk(10, 2, 0);
	char seq[VT_OSC_MAX + 64], *o = seq;
	/* a title that fills it to the last byte is whole */
	o += sprintf(o, "\033]2;");
	memset(o, 'a', VT_OSC_MAX - 3);
	o += VT_OSC_MAX - 3;
	*o++ = '\a';
	vt_write(vt, seq, (size_t)(o - seq));
	CHECK(strlen(titlebuf) == VT_OSC_MAX - 3);
	/* one that does not fit is cut at a whole character, and for good: the Z
	 * after the character that did not fit would leave a hole */
	o = seq + sprintf(seq, "\033]2;");
	memset(o, 'b', VT_OSC_MAX - 5);
	o += VT_OSC_MAX - 5;
	o += sprintf(o, "\xe2\x82\xacZ\a");
	vt_write(vt, seq, (size_t)(o - seq));
	CHECK(strlen(titlebuf) == VT_OSC_MAX - 5);
	CHECK(titlebuf[VT_OSC_MAX - 6] == 'b');
	/* a query that does not fit is not answered in part */
	o = seq + sprintf(seq, "\033]4");
	while (o - seq < VT_OSC_MAX + 16)
		o += sprintf(o, ";1;?");
	*o++ = '\a';
	replybuf[0] = 0;
	vt_write(vt, seq, (size_t)(o - seq));
	CHECK_STR(replybuf, "");
	/* and the next OSC starts anew */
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
	/* tabs */
	w(vt, "\033[3;1H\tT\033[Z\033[Z");
	CHECK(vt->pri[2]->c[8].cp == 'T' && vt->c.x == 0);
	/* split UTF-8 across writes */
	vt_write(vt, "\xe2\x82", 2);
	vt_write(vt, "\xac", 1);
	CHECK(vt->pri[2]->c[0].cp == 0x20ac);
	/* invalid UTF-8 shows a replacement char */
	w(vt, "\xff");
	CHECK(vt->pri[2]->c[1].cp == 0xfffd);
	/* unknown sequences are ignored cleanly */
	w(vt, "\033[?1234;5h\033[>4;2m\033[=5uX");
	CHECK(vt->pri[2]->c[2].cp == 'X');
	vt_free(vt);

	/* Overlong UTF-8 is refused: E0 80 9B and F0 80 80 9B would be ESC, and the
	 * [31m after them a color; so would E0 81 81 be an A. The shortest valid
	 * three- and four-byte forms still pass. */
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

	/* REP writes about two screenfuls, so a few bytes cannot ask for 65535
	 * cells, but leaves the last row as all 65536 x would: 6 on 10x3; five
	 * lines go into the history instead of about 6550 */
	vt = mk(10, 3, 100);
	w(vt, "x\033[65535b");
	CHECK(vt->hist_count == 5);
	CHECK_STR(row(vt, 1), "xxxxxxxxxx");
	CHECK_STR(row(vt, 2), "xxxxxx");
	vt_free(vt);
}

/* VT100 features mwt does not have, as old animations and vttest send them:
 * they must leave text, cursor and modes as if they had not been sent. */
static void test_unsupported_vt100(void)
{
	struct vt *vt = mk(10, 3, 0);
	/* double height/width lines, single width: text stays normal */
	w(vt, "\033#3ab\033#4cd\033#6ef\033#5gh");
	CHECK_STR(row(vt, 0), "abcdefgh");
	CHECK(vt->c.x == 8 && vt->c.y == 0);
	/* 132 columns, reverse screen, smooth scroll, interlace: no change */
	unsigned mode = vt->mode;
	w(vt, "\033[?3h\033[?5h\033[?4h\033[?9h\033[?3l\033[?5l");
	CHECK(vt->cols == 10 && vt->mode == mode && vt->c.x == 8);
	/* blink is no attribute: the cell is as one written without it */
	w(vt, "\r\n\033[5;6mB\033[25m\033[m");
	CHECK(vt->pri[1]->c[0].cp == 'B' && vt->pri[1]->c[0].attr == ATTR_TEXT);
	/* DECREQTPARM, LEDs, ENQ, DECID: no answer, nothing written */
	replybuf[0] = 0;
	w(vt, "\033[x\033[1x\033[1;2q\005\033ZC");
	CHECK_STR(replybuf, "");
	CHECK_STR(row(vt, 1), "BC");
	/* a national set (UK) and G2/G3 shifts are plain ASCII */
	w(vt, "\033(A#\033)A\016#\017\033*0\033nx\033o\033Ny");
	CHECK_STR(row(vt, 1), "BC##xy");
	CHECK(vt->c.charset[0] == 0 && vt->c.charset[1] == 0 && vt->c.gl == 0);
	/* VT52 mode is not entered: ESC A afterwards is not "cursor up" */
	w(vt, "\033[?2l\033Az");
	CHECK(vt->c.y == 1 && vt->pri[1]->c[6].cp == 'z');
	/* nor newline mode: a line feed stays in its column */
	w(vt, "\033[20h\033[1;3H\nL");
	CHECK(vt->c.y == 1 && vt->c.x == 3 && vt->pri[1]->c[2].cp == 'L');
	/* the alignment pattern (DECALN) is not drawn */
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
	/* taller again, the lines pushed off come back, and the cursor with them */
	vt_resize(vt, 12, 6);
	CHECK_STR(row(vt, 0), "1");
	CHECK_STR(row(vt, 4), "5");
	CHECK_STR(row(vt, 5), "");
	CHECK(vt->c.y == 4 && vt->hist_count == 0 && vt->scrolled == 0);
	w(vt, "\033[6;12Hx");
	CHECK(vt->pri[5]->c[11].cp == 'x');
	vt_free(vt);

	/* Behind the alternate screen the main one keeps the row its cursor was in
	 * when that one took over, also with 47 and 1047, which save no cursor:
	 * going by saved_pri, the top row then, it lost its last lines instead. */
	static const char *const enter[] = { "\033[?47h", "\033[?1047h", "\033[?1049h" };
	static const char *const leave[] = { "\033[?47l", "\033[?1047l", "\033[?1049l" };
	for (int i = 0; i < 3; i++) {
		vt = mk(10, 6, 10);
		w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6");
		w(vt, enter[i]);
		w(vt, "\033[H"); /* the alternate screen's own cursor asks for no shift */
		vt_resize(vt, 10, 4);
		CHECK(vt->hist_count == 2);
		/* again: the row counts from where the first resize left it */
		vt_resize(vt, 10, 2);
		CHECK(vt->hist_count == 4);
		CHECK_STR(hist_line(vt, 1), "4");
		CHECK_STR(hist_line(vt, 4), "1");
		w(vt, leave[i]);
		CHECK_STR(row(vt, 0), "5");
		CHECK_STR(row(vt, 1), "6");
		/* 1049 brings the cursor back to its line, 47 and 1047 leave it be */
		CHECK(vt->c.y == (i == 2 ? 1 : 0));
		vt_free(vt);
	}

	/* a cursor DECSC saved further down than the one left behind moves with
	 * the screen and stays on it */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\0337\033[4;1H\033[?47h\033[H");
	vt_resize(vt, 10, 3);
	CHECK(vt->hist_count == 3 && vt->saved_pri.y == 2);
	w(vt, "\033[?47l");
	CHECK_STR(row(vt, 0), "4");
	CHECK_STR(row(vt, 2), "6");
	vt_free(vt);

	/* and one saved above it moves up with its line, into the top row when
	 * that line went into the history */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\0337\r\n4\r\n5\r\n6\033[?47h\033[H");
	vt_resize(vt, 10, 5);
	CHECK(vt->hist_count == 1 && vt->saved_pri.y == 1);
	vt_resize(vt, 10, 2);
	CHECK(vt->hist_count == 4 && vt->saved_pri.y == 0);
	vt_free(vt);

	/* the other way round: the alternate screen behind the main one keeps
	 * the row of the cursor it saved, which moves with it once */
	vt = mk(10, 6, 10);
	w(vt, "\033[?47h\033[6;1Hx\0337\033[?47l");
	vt_resize(vt, 10, 4);
	CHECK(vt->saved_alt.y == 3 && vt->alt[3]->c[0].cp == 'x');
	w(vt, "\033[?47h\0338");
	CHECK(vt->c.y == 3 && vt->c.x == 1);
	vt_free(vt);

	/* each screen by its own cursor: the alternate one's at the top keeps its
	 * rows while the main one's at the bottom gives two to the history */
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
	/* and the alternate one behind, by the cursor it saved */
	vt = mk(10, 6, 10);
	w(vt, "\033[?47h\033[2;1Hx\0337\033[?47l\033[6;1H");
	vt_resize(vt, 10, 4);
	CHECK(vt->saved_alt.y == 1 && vt->alt[1]->c[0].cp == 'x' && vt->hist_count == 2);
	vt_free(vt);
	/* shown, its saved cursor moves up with its rows */
	vt = mk(10, 6, 10);
	w(vt, "\033[?47h\033[4;1Hy\0337\033[6;1H");
	vt_resize(vt, 10, 4);
	CHECK(vt->saved_alt.y == 1 && vt->c.y == 3);
	w(vt, "\0338");
	CHECK(vt->c.y == 1 && vt->c.x == 1);
	vt_free(vt);

	/* fewer columns alone move nothing up; a history too small, or none,
	 * takes what it can and the rows are the same */
	vt = mk(10, 6, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[?47h\033[H");
	vt_resize(vt, 5, 6);
	CHECK(vt->hist_count == 0 && vt->pri_y == 5);
	vt_free(vt);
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

/* A taller window takes the newest history lines back onto the main screen, as
 * xterm does, so what a shorter one pushed off returns with it (RESIZE.md
 * H6). */
static void test_resize_back(void)
{
	/* no more than the rows it grew by, and the history goes on after them: a
	 * ring that has gone round, its head taken back past the start */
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

	/* more rows than the history has lines: blank ones below, as before */
	vt = mk(10, 2, 10);
	w(vt, "1\r\n2\r\n3");
	CHECK(vt_resize(vt, 10, 6));
	CHECK_STR(row(vt, 0), "1");
	CHECK_STR(row(vt, 2), "3");
	CHECK_STR(row(vt, 3), "");
	CHECK(vt->c.y == 2 && vt->hist_count == 0 && vt->scrolled == 0);
	vt_free(vt);

	/* without a history there is nothing to take */
	vt = mk(10, 2, 0);
	w(vt, "1\r\n2\r\n3");
	CHECK(vt_resize(vt, 10, 4));
	CHECK_STR(row(vt, 0), "2");
	CHECK_STR(row(vt, 1), "3");
	CHECK(vt->c.y == 1 && vt->scrolled == 0);
	vt_free(vt);

	/* a line that goes on in the next row still does on the screen */
	vt = mk(5, 2, 10);
	w(vt, "abcdefgh\r\nX");
	CHECK(vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 5);
	CHECK(vt_resize(vt, 5, 3));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK_STR(row(vt, 1), "fgh");
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[0]->used == 5 && vt_abs_wraps(vt, 0) == 5);
	CHECK(vt->pri[1]->wrap == 0);
	vt_free(vt);

	/* Behind the alternate screen too, which gets none itself: the main
	 * screen's cursor row and its saved cursor move down with the lines, so a
	 * shorter window afterwards pushes the same ones off again. */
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

	/* Shorter and taller again leaves a full screen and its history as they
	 * were, cell for cell: lines that wrap, wide glyphs and colours, against a
	 * second terminal that was never resized. */
	fuzz_state = 0x9e3779b97f4a7c15ULL;
	int bad = 0;
	for (int round = 0; round < 300; round++) {
		int cols = 2 + (int)(fuzz_rand() % 30), rows = 2 + (int)(fuzz_rand() % 8);
		struct vt *a = mk(cols, rows, 256), *b = mk(cols, rows, 256);
		/* at least a screenful, so the cursor ends in the last row */
		for (int i = rows + (int)(fuzz_rand() % 20); i > 0; i--) {
			char s[2 * 31 * 5 + 3]; /* 2 * cols pieces of 5 bytes at most */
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

/* The text of the history and the main screen, line by line as a selection
 * would join the rows, with each cell's colours and attributes, and behind each
 * line its tail, the colour its end was erased in: what a reflow must leave as
 * it was.
 * Blank lines at the end do not count. */
static size_t reflow_text(const struct vt *vt, uint32_t *out, size_t cap)
{
	size_t n = 0, text = 0;
	bool any = false;
	for (int64_t a = vt_abs_first(vt); a < (int64_t)vt->scrolled + vt->rows; a++) {
		int len, wraps = vt_abs_wraps(vt, a);
		const struct cell *l = vt_abs_line(vt, a, &len);
		uint32_t fill;
		if (a >= (int64_t)vt->scrolled) {
			/* the main screen's rows, also behind the alternate screen */
			const struct row *r = vt->pri[a - (int64_t)vt->scrolled];
			l = r->c;
			len = vt->cols;
			wraps = r->wrap;
			fill = r->tail;
		} else {
			fill = vt_abs_tail(vt, a);
		}
		/* blanks at the end are no text: those of the erase the row's tail
		 * is from, in its colour and not written, which are put there
		 * again */
		if (wraps) {
			len = wraps;
			fill = COL_DEFAULT_BG;
		} else {
			while (len > 0 && end_blank(l[len - 1], fill))
				len--;
		}
		for (int x = 0; x < len && n + 6 < cap; x++) {
			if (l[x].attr & ATTR_WDUMMY)
				continue;
			out[n++] = l[x].cp;
			out[n++] = l[x].bg;
			out[n++] = l[x].attr;
			any = true;
		}
		if (!wraps && n + 2 < cap) {
			out[n++] = '\n';
			out[n++] = fill;
			if (any)
				text = n;
			any = false;
		}
	}
	return text;
}

/* A line of random text for the reflow tests, ended by CR LF: letters, blanks
 * within it, wide glyphs, colours and underlines. No blank at its end: one
 * there is no text to the terminal, which a reflow would not keep. With bg the
 * colours are backgrounds, and rows scrolled in are erased with them up to
 * their last column; without, foregrounds, which erase nothing. */
static void reflow_line(char *s, int cols, bool bg)
{
	int n = 0;
	for (int k = (int)(fuzz_rand() % (unsigned)(2 * cols)); k > 0; k--) {
		switch (fuzz_rand() % 12) {
		case 0: n += sprintf(s + n, "\xe6\xbc\xa2"); break;
		case 1: n += sprintf(s + n, "\033[%um", (bg ? 40 : 30) + fuzz_rand() % 8); break;
		case 2: n += sprintf(s + n, "\033[%cm", fuzz_rand() % 2 ? '4' : '0'); break;
		case 3: s[n++] = ' '; break;
		default: s[n++] = (char)('a' + fuzz_rand() % 26);
		}
	}
	strcpy(s + n, n ? "z\r\n" : "\r\n");
}
#define REFLOW_LINE (2 * 31 * 5 + 4) /* 2 * cols pieces of 5 bytes at most */

/* A window of another width lays the lines of the main screen and the history
 * out anew: rows that went on in the next are one line, wrapped where the new
 * width ends. */
static void test_reflow(void)
{
	int len;
	/* wider and narrower, the cursor behind its text */
	struct vt *vt = mk(10, 4, 10);
	w(vt, "0123456789abcdefghijklmno");
	CHECK(vt_resize(vt, 20, 4));
	CHECK_STR(row(vt, 0), "0123456789abcdefghij");
	CHECK_STR(row(vt, 1), "klmno");
	CHECK_STR(row(vt, 2), "");
	CHECK(vt_abs_wraps(vt, 0) == 20 && vt_abs_wraps(vt, 1) == 0);
	CHECK(vt->c.x == 5 && vt->c.y == 1 && vt->hist_count == 0);
	CHECK(vt_resize(vt, 7, 4));
	CHECK_STR(row(vt, 0), "0123456");
	CHECK_STR(row(vt, 3), "lmno");
	CHECK(vt_abs_wraps(vt, 2) == 7 && vt->pri[3]->used == 4);
	CHECK(vt->c.x == 4 && vt->c.y == 3);
	CHECK(vt_resize(vt, 10, 4));
	CHECK_STR(row(vt, 0), "0123456789");
	CHECK_STR(row(vt, 2), "klmno");
	CHECK(vt->c.x == 5 && vt->c.y == 2 && vt->hist_count == 0);
	vt_free(vt);

	/* A cursor in the last row stays there: narrower, what no longer fits above
	 * it goes into the history, row by row of the new width, and wider it
	 * comes back, a line that began in the history as one. */
	vt = mk(8, 3, 10);
	w(vt, "abcdefgh12\r\nxy\r\nz");
	CHECK(vt->hist_count == 1);
	CHECK(vt_resize(vt, 4, 3));
	CHECK(vt->hist_count == 2 && vt->scrolled == 2 && vt->c.x == 1 && vt->c.y == 2);
	CHECK_STR(hist_line(vt, 2), "abcd");
	CHECK_STR(hist_line(vt, 1), "efgh");
	CHECK(vt_abs_wraps(vt, 0) == 4 && vt_abs_wraps(vt, 1) == 4);
	CHECK_STR(row(vt, 0), "12");
	CHECK_STR(row(vt, 2), "z");
	CHECK(vt_resize(vt, 8, 3));
	CHECK(vt->hist_count == 1 && vt->scrolled == 1 && vt->c.x == 1 && vt->c.y == 2);
	CHECK_STR(hist_line(vt, 1), "abcdefgh");
	CHECK_STR(row(vt, 0), "12");
	CHECK(vt_resize(vt, 16, 3));
	CHECK(vt->hist_count == 0 && vt->c.x == 1 && vt->c.y == 2);
	CHECK_STR(row(vt, 0), "abcdefgh12");
	CHECK_STR(row(vt, 1), "xy");
	vt_free(vt);

	/* One further up moves with its text, and nothing comes back from the
	 * history: what was cleared stays so. A taller window takes lines back as
	 * it does without another width. */
	vt = mk(10, 4, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\033[2J\033[HabcdefghijKL");
	CHECK(vt->hist_count == 2 && vt->c.y == 1);
	CHECK(vt_resize(vt, 20, 4));
	CHECK_STR(row(vt, 0), "abcdefghijKL");
	CHECK_STR(row(vt, 1), "");
	CHECK(vt->hist_count == 2 && vt->c.x == 12 && vt->c.y == 0);
	CHECK(vt_resize(vt, 5, 4));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK_STR(row(vt, 2), "KL");
	CHECK(vt->hist_count == 2 && vt->c.x == 2 && vt->c.y == 2);
	CHECK(vt_resize(vt, 7, 5));
	CHECK_STR(row(vt, 0), "2");
	CHECK_STR(row(vt, 1), "abcdefg");
	CHECK_STR(row(vt, 2), "hijKL");
	CHECK(vt->hist_count == 1 && vt->c.x == 5 && vt->c.y == 2);
	vt_free(vt);

	/* what no longer fits below the cursor is lost, as in a shorter window */
	vt = mk(10, 3, 10);
	w(vt, "0123456789abcde\033[1;4H");
	CHECK(vt_resize(vt, 4, 3));
	CHECK_STR(row(vt, 0), "0123");
	CHECK_STR(row(vt, 2), "89ab");
	CHECK(vt->c.x == 3 && vt->c.y == 0 && vt->hist_count == 0);
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "0123456789");
	CHECK_STR(row(vt, 1), "ab");
	vt_free(vt);

	/* A wrap that was pending is the place behind the text: in a wider row the
	 * cursor is there, and the next character goes beside the last. */
	vt = mk(10, 3, 10);
	w(vt, "0123456789");
	CHECK(vt->c.x == 9 && vt->c.wrapnext);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->c.x == 10 && vt->c.y == 0 && !vt->c.wrapnext);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "0123456789X");
	vt_free(vt);
	/* and a cursor behind text that now fills its row waits there to wrap,
	 * rather than write over the last character; not without autowrap */
	vt = mk(20, 3, 10);
	w(vt, "0123456789");
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->c.x == 9 && vt->c.y == 0 && vt->c.wrapnext);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "0123456789");
	CHECK_STR(row(vt, 1), "X");
	CHECK(vt_abs_wraps(vt, 0) == 10);
	vt_free(vt);
	vt = mk(20, 3, 10);
	w(vt, "\033[?7l0123456789");
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->c.x == 9 && !vt->c.wrapnext);
	vt_free(vt);
	/* a cursor beyond the text keeps its distance from it, up to the last
	 * column, and with no wrap pending there */
	vt = mk(20, 2, 10);
	w(vt, "$ ");
	CHECK(vt_resize(vt, 10, 2));
	CHECK(vt->c.x == 2 && vt->c.y == 0);
	vt_free(vt);
	/* No row is laid out for it (RESIZE.md C3, C4): further
	 * behind the text than the row goes, it is in the last column of the
	 * row its line ends in. Its column is back in a wider window as long
	 * as the program wrote nothing (K2, K3; test_places()). */
	vt = mk(20, 2, 10);
	w(vt, "ab\033[1;18H");
	CHECK(vt_resize(vt, 12, 2));
	CHECK(vt->c.x == 11 && vt->c.y == 0 && !vt->c.wrapnext && vt->pri[0]->wrap == 0);
	CHECK(vt->pri[0]->used == 2 && vt->pri[1]->used == 0);
	w(vt, "\a");
	CHECK(vt_resize(vt, 30, 2));
	CHECK(vt->c.x == 11 && vt->c.y == 0 && vt->pri[0]->wrap == 0);
	vt_free(vt);
	vt = mk(20, 2, 10);
	w(vt, "ab\033[1;8H");
	CHECK(vt_resize(vt, 12, 2));
	CHECK(vt->c.x == 7 && vt->c.y == 0);
	CHECK(vt_resize(vt, 30, 2));
	CHECK(vt->c.x == 7 && vt->c.y == 0);
	vt_free(vt);
	/* on a cell of the text, it stays on that cell */
	vt = mk(10, 4, 10);
	w(vt, "0123456789abcde\033[2;3H");
	CHECK(vt->pri[1]->c[2].cp == 'c');
	CHECK(vt_resize(vt, 4, 4));
	CHECK(vt->c.y == 3 && vt->c.x == 0 && vt->pri[3]->c[0].cp == 'c');
	CHECK(vt_resize(vt, 30, 4));
	CHECK(vt->c.y == 0 && vt->c.x == 12 && vt->pri[0]->c[12].cp == 'c');
	vt_free(vt);

	/* on the cell a wide glyph did not fit in, which is none of the line's
	 * and gone in another width, it is on the glyph: the first cell of the
	 * next row, where the next character goes (C1) */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghi\xe6\xbc\xa2X\033[1;10H");
	CHECK(vt->c.x == 9 && vt->c.y == 0 && vt->pri[0]->wrap == 9);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->c.x == 9 && vt->c.y == 0 && vt->pri[0]->c[9].cp == 0x6f22 && !vt->c.wrapnext);
	CHECK(vt_resize(vt, 6, 3));
	CHECK(vt->c.x == 3 && vt->c.y == 1 && vt->pri[1]->c[3].cp == 0x6f22);
	vt_free(vt);
	/* On a wide glyph that one column has no room for, it is on the next
	 * cell that is laid out (C2; before, it waited to wrap in the row
	 * before): in the same row, in the next where the row goes on, and
	 * behind the line's end where nothing follows. */
	vt = mk(10, 6, 10);
	w(vt, "ab\xe6\xbc\xa2" "cd\033[1;3H");
	CHECK(vt_resize(vt, 1, 6));
	CHECK(vt->c.x == 0 && vt->c.y == 2 && !vt->c.wrapnext && vt->pri[2]->c[0].cp == 'c');
	vt_free(vt);
	vt = mk(10, 12, 10);
	w(vt, "abcdefgh\xe6\xbc\xa2XY\033[1;9H");
	CHECK(vt->pri[0]->wrap == 10 && vt->pri[0]->c[8].cp == 0x6f22);
	CHECK(vt_resize(vt, 1, 12));
	CHECK(vt->c.x == 0 && vt->c.y == 8 && !vt->c.wrapnext && vt->pri[8]->c[0].cp == 'X');
	vt_free(vt);
	vt = mk(10, 6, 10);
	w(vt, "ab\xe6\xbc\xa2\033[1;3H");
	CHECK(vt_resize(vt, 1, 6));
	CHECK(vt->c.x == 0 && vt->c.y == 1 && vt->c.wrapnext && vt->pri[1]->c[0].cp == 'b');
	vt_free(vt);
	/* the row it is in then is the one the screen keeps (V5), in a window
	 * too short for the line */
	vt = mk(10, 3, 10);
	w(vt, "abcdefgh\xe6\xbc\xa2XY\033[1;9H");
	CHECK(vt_resize(vt, 1, 3));
	CHECK(vt->hist_count == 7 && vt->c.x == 0 && vt->c.y == 1 && vt->pri[1]->c[0].cp == 'X');
	vt_free(vt);
	/* A wrap pending is the place behind the row, wherever the cursor is
	 * (C1): saved behind a full row that is erased since, DECRC brings it
	 * back to a row its text no longer fills. The cursor goes behind the
	 * line in another width; a cursor saved there as well. */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghij\0337\033[2K\0338");
	CHECK(vt->c.x == 9 && vt->c.y == 0 && vt->c.wrapnext && !vt->pri[0]->used);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->c.x == 10 && vt->c.y == 0 && !vt->c.wrapnext);
	vt_free(vt);
	vt = mk(10, 3, 10);
	w(vt, "abcdefghij\0337\033[2K\033[2;1H");
	CHECK(vt->pri_saved && vt->saved_pri.x == 9 && vt->saved_pri.wrapnext);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->saved_pri.x == 10 && vt->saved_pri.y == 0 && !vt->saved_pri.wrapnext);
	vt_free(vt);
	/* so behind the short join of a line that ends empty: the first cell
	 * of the empty row */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 3) && vt->pri[0]->wrap == 10);
	w(vt, "\033[1;15H");
	CHECK(vt_resize(vt, 12, 3));
	CHECK(vt->c.x == 0 && vt->c.y == 1 && vt->pri[0]->wrap == 10);
	vt_free(vt);

	/* Wide glyphs stay whole: one that does not fit goes to the next row, and
	 * the cell left over is not the line's. A window one column wide has no
	 * room for them, as it has none when they are written. */
	vt = mk(9, 4, 10);
	w(vt, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"
	      "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9eX");
	CHECK(vt->pri[0]->wrap == 8 && vt->pri[1]->wrap == 8 && vt->pri[2]->used == 3);
	CHECK(vt_resize(vt, 8, 4));
	CHECK(vt->pri[0]->wrap == 8 && vt->pri[0]->used == 8 && vt->pri[2]->used == 3);
	CHECK(vt_resize(vt, 7, 4));
	CHECK(vt->pri[0]->wrap == 6 && vt->pri[0]->used == 6 && vt->pri[0]->c[6].cp == ' ');
	CHECK((vt->pri[0]->c[4].attr & ATTR_WIDE) && (vt->pri[0]->c[5].attr & ATTR_WDUMMY));
	CHECK(vt->pri[2]->wrap == 0 && vt->pri[2]->c[6].cp == 'X');
	CHECK(vt->c.y == 2 && vt->c.x == 6 && vt->c.wrapnext);
	CHECK(vt_resize(vt, 19, 4));
	CHECK(vt->pri[0]->used == 19 && vt->pri[0]->wrap == 0 && vt->pri[0]->c[18].cp == 'X');
	CHECK(vt_resize(vt, 1, 4));
	CHECK_STR(row(vt, 0), "X");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && vt->c.wrapnext);
	vt_free(vt);

	/* colours and attributes go with their cells, an empty line stays one */
	vt = mk(6, 4, 10);
	w(vt, "ab\033[41;4mcdefgh\033[m\r\n\r\nx");
	CHECK(vt_resize(vt, 3, 6));
	CHECK_STR(row(vt, 0), "abc");
	CHECK_STR(row(vt, 2), "gh");
	CHECK_STR(row(vt, 3), "");
	CHECK_STR(row(vt, 4), "x");
	CHECK(vt->pri[0]->c[1].bg == COL_DEFAULT_BG && vt->pri[0]->c[2].bg == 1 &&
	      (vt->pri[2]->c[1].attr & ATTR_UNDERLINE) && vt->pri[2]->c[1].bg == 1);
	vt_free(vt);

	/* a screen that was cleared does not go on from the history line above it,
	 * and one that was not does */
	vt = mk(10, 2, 10);
	w(vt, "0123456789abcdefghijKLM");
	CHECK(vt_resize(vt, 30, 2));
	CHECK_STR(row(vt, 0), "0123456789abcdefghijKLM");
	CHECK(vt->hist_count == 0 && vt->c.x == 23 && vt->c.y == 0);
	vt_free(vt);
	vt = mk(10, 2, 10);
	w(vt, "0123456789abcdefghijKLM\033[2J\033[Hxyz");
	CHECK(vt_resize(vt, 30, 2));
	CHECK_STR(hist_line(vt, 1), "0123456789");
	CHECK_STR(row(vt, 0), "xyz");
	CHECK(vt->hist_count == 1 && vt->c.x == 3 && vt->c.y == 0);
	vt_free(vt);

	/* The alternate screen is cut, not laid out anew: its program draws it
	 * again. The main screen behind it is, by the row its cursor left, and
	 * 1049 brings the cursor back to its text. */
	vt = mk(10, 3, 10);
	w(vt, "0123456789abcde\033[?1049h\033[HALTSCREEN!\r\nrow two");
	CHECK(vt_resize(vt, 5, 3));
	CHECK_STR(row(vt, 0), "ALTSC");
	CHECK_STR(row(vt, 1), "row t");
	CHECK(vt->alt[0]->wrap == 0 && vt->pri_y == 2 && vt->hist_count == 0);
	w(vt, "\033[?1049l");
	CHECK_STR(row(vt, 0), "01234");
	CHECK_STR(row(vt, 2), "abcde");
	CHECK(vt->c.x == 4 && vt->c.y == 2 && vt->c.wrapnext);
	vt_free(vt);
	vt = mk(10, 3, 10);
	w(vt, "0123456789abcdefghijklmnopqrstuvwxyz\033[?47h");
	CHECK(vt->hist_count == 1 && vt->pri_x == 6 && vt->pri_y == 2);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->hist_count == 0 && vt->pri_x == 16 && vt->pri_y == 1);
	CHECK(vt_resize(vt, 4, 3));
	CHECK(vt->hist_count == 6 && vt->pri_x == 4 && vt->pri_y == 2);
	w(vt, "\033[?47l");
	CHECK_STR(hist_line(vt, 6), "0123");
	CHECK_STR(row(vt, 2), "wxyz");
	vt_free(vt);

	/* a history too short for the rows keeps the newest, and the lines count
	 * on past those that fell off; none at all keeps none */
	vt = mk(10, 2, 3);
	w(vt, "0123456789abcdefghijKLMNOPQRST");
	CHECK(vt->hist_count == 1 && vt_abs_first(vt) == 0);
	CHECK(vt_resize(vt, 5, 2));
	CHECK(vt->hist_count == 3 && vt->scrolled == 4 && vt_abs_first(vt) == 1);
	CHECK_STR(hist_line(vt, 3), "56789");
	CHECK_STR(hist_line(vt, 1), "fghij");
	CHECK_STR(row(vt, 0), "KLMNO");
	CHECK(!vt_abs_line(vt, 0, &len));
	w(vt, "\r\nu");
	CHECK(vt->hist_count == 3 && vt->scrolled == 5);
	CHECK_STR(hist_line(vt, 1), "KLMNO");
	CHECK_STR(hist_line(vt, 3), "abcde");
	vt_free(vt);
	vt = mk(10, 2, 0);
	w(vt, "0123456789abcdefghijKL");
	CHECK(vt_resize(vt, 5, 2));
	CHECK_STR(row(vt, 0), "fghij");
	CHECK_STR(row(vt, 1), "KL");
	CHECK(vt->hist_count == 0 && vt->scrolled == 0 && vt->c.x == 2 && vt->c.y == 1);
	vt_free(vt);

	/* Narrower or wider and back leaves a full screen and its history as they
	 * were, cell for cell, against a second terminal that was never resized.
	 * With rows erased in a colour as well: where the text filled a row of the
	 * other width to its end, the row kept the colour. What is text and what
	 * was erased behind it is the same too (reflow_text). */
	enum { TEXT_MAX = 1 << 16 };
	static uint32_t ta[TEXT_MAX], tb[TEXT_MAX];
	fuzz_state = 0x243f6a8885a308d3ULL;
	int bad = 0, filled = 0;
	for (int round = 0; round < 600; round++) {
		bool bg = round % 3 == 2;
		int cols = 2 + (int)(fuzz_rand() % 30), rows = 2 + (int)(fuzz_rand() % 8);
		struct vt *a = mk(cols, rows, 4096), *b = mk(cols, rows, 4096);
		for (int i = rows + (int)(fuzz_rand() % 20); i > 0; i--) {
			char s[REFLOW_LINE];
			reflow_line(s, cols, bg);
			w(a, s);
			w(b, s);
		}
		int other = 2 + (int)(fuzz_rand() % 60);
		if (!vt_resize(b, other, rows) || !vt_resize(b, cols, rows) || fuzz_broken(b)) {
			bad++;
		} else {
			size_t na = reflow_text(a, ta, TEXT_MAX), nb = reflow_text(b, tb, TEXT_MAX);
			bad += same_state(a, b, SAME_BUT_INNER) || na != nb ||
			       memcmp(ta, tb, na * sizeof *ta);
			for (int r = 0; r < rows; r++)
				filled += !(a->pri[r]->c[cols - 1].attr & ATTR_TEXT) &&
					  a->pri[r]->c[cols - 1].bg != COL_DEFAULT_BG;
		}
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);
	CHECK(filled > 100); /* and rows were erased in a colour up to their end */

	/* Through any run of sizes the text stays what it was: every cell, its
	 * colours and where its line ends, with the cursor behind it all, on the
	 * main screen and behind the alternate one. */
	bad = 0;
	for (int round = 0; round < 300; round++) {
		int cols = 2 + (int)(fuzz_rand() % 30), rows = 1 + (int)(fuzz_rand() % 8);
		struct vt *a = mk(cols, rows, 4096), *b = mk(cols, rows, 4096);
		for (int i = (int)(fuzz_rand() % 30); i > 0; i--) {
			char s[REFLOW_LINE];
			reflow_line(s, cols, round % 2);
			w(a, s);
			w(b, s);
		}
		size_t na = reflow_text(a, ta, TEXT_MAX);
		if (round % 3 == 0)
			w(b, "\033[?1049h");
		for (int i = 1 + (int)(fuzz_rand() % 6); i > 0; i--) {
			bool ok = vt_resize(b, 2 + (int)(fuzz_rand() % 70), 1 + (int)(fuzz_rand() % 12));
			size_t nb = reflow_text(b, tb, TEXT_MAX);
			bad += !ok || fuzz_broken(b) || na != nb || memcmp(ta, tb, na * sizeof *ta);
			if (!(b->mode & MODE_ALTSCREEN))
				bad += b->c.x != 0 || b->c.wrapnext;
		}
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);

	/* A row has what was erased behind it only while it is full and ends its
	 * line, whatever is written after the reflow that left it: random streams
	 * between random sizes, over rows erased in a colour. */
	int fills = 0, kept = 0;
	bad = 0;
	for (int round = 0; round < 1000; round++) {
		struct vt *v = mk(2 + (int)(fuzz_rand() % 20), 1 + (int)(fuzz_rand() % 6), 30);
		for (int step = 0; step < 6; step++) {
			for (int i = (int)(fuzz_rand() % (unsigned)(2 * v->rows)); i > 0; i--) {
				char s[REFLOW_LINE];
				reflow_line(s, v->cols, true);
				w(v, s);
			}
			w(v, "\033[m");
			/* narrow often: a line's text fills its last row more easily */
			bad += !vt_resize(v, 1 + (int)(fuzz_rand() % (step % 2 ? 24 : 8)),
					  1 + (int)(fuzz_rand() % 8)) || fuzz_broken(v);
			int had = 0;
			for (int r = 0; r < v->rows; r++)
				had += v->pri[r]->tail != COL_DEFAULT_BG;
			fills += had;
			char buf[160];
			vt_write(v, buf, fuzz_gen(buf, sizeof buf));
			bad += fuzz_broken(v) != NULL;
			for (int r = 0; had && r < v->rows; r++)
				kept += v->pri[r]->tail != COL_DEFAULT_BG;
		}
		vt_free(v);
	}
	CHECK(bad == 0);
	CHECK(fills > 200 && kept > 50); /* and rows had one, also after the stream */

	/* Blanks written at the end of a line are content as any written cell
	 * (RESIZE.md 1.1): narrower, they take the rows a terminal
	 * of that width gives them for the same bytes. Erased ones take none. */
	vt = mk(10, 4, 10);
	w(vt, "ab        \r\ncd");
	CHECK(vt_resize(vt, 4, 4));
	CHECK_STR(row(vt, 0), "ab");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "");
	CHECK_STR(row(vt, 3), "cd");
	CHECK(vt->pri[0]->wrap == 4 && vt->pri[1]->wrap == 4 && vt->pri[2]->used == 2 && !vt->pri[2]->wrap);
	{
		struct vt *b = mk(4, 4, 10);
		w(b, "ab        \r\ncd");
		const char *why = same_state(vt, b, 0);
		CHECK(!why);
		vt_free(b);
	}
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "ab        \033[1;3H\033[K\r\ncd");
	CHECK(vt_resize(vt, 4, 4));
	CHECK_STR(row(vt, 0), "ab");
	CHECK_STR(row(vt, 1), "cd");
	vt_free(vt);
	/* in the history as on the screen: a row that scrolls off keeps them */
	vt = mk(10, 2, 10);
	w(vt, "ab        \r\ncd\r\nef");
	CHECK(vt->hist_count == 1 && vt->hist_len[(vt->hist_head - 1 + vt->hist_cap) % vt->hist_cap] == 10);
	CHECK(vt_resize(vt, 4, 5) && vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "ab");
	CHECK_STR(row(vt, 3), "cd");
	CHECK_STR(row(vt, 4), "ef");
	vt_free(vt);
	/* and an erased row that scrolls off is as short as its text, also
	 * where it was erased piece by piece from its end */
	vt = mk(10, 2, 10);
	w(vt, "ab        \033[1;3H\033[K\r\ncd\r\nef");
	CHECK(vt->hist_count == 1 && vt->hist_len[(vt->hist_head - 1 + vt->hist_cap) % vt->hist_cap] == 2);
	vt_free(vt);
	vt = mk(10, 2, 10);
	w(vt, "abcdefgh\033[1;5H\033[2X\033[1;7H\033[2X\r\ncd\r\nef");
	CHECK(vt->hist_count == 1 && vt->hist_len[(vt->hist_head - 1 + vt->hist_cap) % vt->hist_cap] == 4);
	vt_free(vt);

	/* the cell a wide glyph did not fit in, written since: text, and the line
	 * ends in its row, the glyph a line of its own (RESIZE.md J3b) */
	vt = mk(10, 4, 10);
	w(vt, "abcdefghi\xe6\xbc\xa2\033[1;10HZ");
	CHECK(vt->pri[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	CHECK(vt_resize(vt, 20, 4));
	CHECK_STR(row(vt, 0), "abcdefghiZ");
	CHECK_STR(row(vt, 1), "\xe6\xbc\xa2");
	vt_free(vt);

	/* The cells between the text and a cursor behind it are none of the
	 * line's (C4): further behind the text than the new width goes, the
	 * cursor is in the last column, with no wrap pending, as the saved
	 * cursor is. A terminal of that width has it there for the same bytes. */
	vt = mk(10, 3, 10);
	w(vt, "abc\033[2C");
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->c.x == 4 && vt->c.y == 0 && !vt->c.wrapnext);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "abc X");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	{
		struct vt *b = mk(5, 3, 10);
		w(b, "abc\033[2CX");
		const char *why = same_state(vt, b, 0);
		CHECK(!why);
		vt_free(b);
	}
	vt_free(vt);
	vt = mk(10, 3, 10);
	w(vt, "abc\033[2C\0337\r\nxy");
	CHECK(vt_resize(vt, 5, 3));
	w(vt, "\0338");
	CHECK(vt->c.x == 4 && vt->c.y == 0 && !vt->c.wrapnext);
	vt_free(vt);

	/* the saved cursor as the cursor: a wrap pending is the place behind its
	 * cell, and right behind a row its text now fills it is pending */
	vt = mk(5, 3, 10);
	w(vt, "abcde\0337\r\nxy");
	CHECK(vt_resize(vt, 8, 3));
	w(vt, "\0338");
	CHECK(vt->c.x == 5 && vt->c.y == 0 && !vt->c.wrapnext);
	vt_free(vt);
	vt = mk(8, 3, 10);
	w(vt, "abcde\0337\r\nxy");
	CHECK(vt_resize(vt, 5, 3));
	w(vt, "\0338");
	CHECK(vt->c.x == 4 && vt->c.y == 0 && vt->c.wrapnext);
	vt_free(vt);
	/* not when its text is no longer on the screen: the nearest row, and
	 * nothing pending there */
	vt = mk(8, 4, 10);
	w(vt, "abcd\0337\r\nb\r\nc\r\nd");
	CHECK(vt_resize(vt, 4, 2));
	CHECK_STR(row(vt, 0), "c");
	w(vt, "\0338");
	CHECK(vt->c.x == 3 && vt->c.y == 0 && !vt->c.wrapnext);
	vt_free(vt);

	/* a history that has lost lines at its far end: the lines count on from
	 * where they did */
	vt = mk(10, 2, 2);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6");
	CHECK(vt->scrolled == 4 && vt_abs_first(vt) == 2);
	CHECK(vt_resize(vt, 5, 2));
	CHECK(vt->scrolled == 4 && vt_abs_first(vt) == 2 && vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 1), "4");
	CHECK_STR(row(vt, 1), "6");
	vt_free(vt);
}

/* Where a line ends, for a reflow: the blanks before the cursor, the blanks a
 * row was erased with, an empty row the line went on into, and a row whose next
 * fell off the screen. */
/* Plain output, written at one size and resized to another, is what it is
 * written at the other size (RESIZE.md, A2): printable characters of one and
 * two cells, attributes and foreground colours, CR LF. Every row of the screen
 * and the history, where each goes on, the cursor and its pending wrap. Lines
 * end in blanks too: a written blank is content (1.1). */
/* Plain output (RESIZE.md A2): lines of letters, blanks, a wide glyph, SGR
 * without a background, ended by CR LF; the last one maybe not. A round is its
 * number alone: one that fails can be run again. */
static size_t plain_stream(char *s, int round)
{
	size_t n = 0;
	fuzz_state = (unsigned long long)(round + 1) * 0x9E3779B97F4A7C15ULL + 1;
	int lines = (int)(fuzz_rand() % 12);
	for (int l = 0; l < lines; l++) {
		int len = fuzz_rand() % 5 ? (int)(fuzz_rand() % 60) : 0;
		for (int i = 0; i < len; i++) {
			unsigned k = fuzz_rand() % 20;
			if (k == 0)
				n += (size_t)sprintf(s + n, "\xe6\xbc\xa2");
			else if (k == 1)
				n += (size_t)sprintf(s + n, "\033[%um", 1 + fuzz_rand() % 7);
			else if (k == 2)
				n += (size_t)sprintf(s + n, "\033[3%um", fuzz_rand() % 8);
			else
				s[n++] = k == 3 ? ' ' : (char)('a' + fuzz_rand() % 26);
		}
		if (l + 1 < lines || fuzz_rand() % 2)
			n += (size_t)sprintf(s + n, "\r\n");
	}
	return n;
}

static void test_plain_output(void)
{
	int bad = 0, shown = 0, wide = 0, hist = 0, wrapped = 0, pending = 0;
	for (int round = 0; round < 3000; round++) {
		char s[4096];
		size_t n = plain_stream(s, round);
		int w0 = 2 + (int)(fuzz_rand() % 40), r0 = 1 + (int)(fuzz_rand() % 12);
		int w1 = 2 + (int)(fuzz_rand() % 40), r1 = 1 + (int)(fuzz_rand() % 12);
		if (round % 8 == 0)
			w1 = w0; /* another height alone */
		struct vt *a = mk(w0, r0, 4096), *b = mk(w1, r1, 4096);
		vt_write(a, s, n);
		vt_write(b, s, n);
		const char *why = vt_resize(a, w1, r1) ? same_state(a, b, 0) : "no memory";
		if (why) {
			bad++;
			if (shown++ < 5)
				fprintf(stderr, "plain output %d: %dx%d to %dx%d: %s\n", round, w0, r0, w1,
					r1, why);
		}
		hist += b->hist_count > 0;
		pending += b->c.wrapnext;
		for (int r = 0; r < r1; r++) {
			wrapped += b->pri[r]->wrap == w1;
			wide += b->pri[r]->wrap == w1 - 1;
		}
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);
	/* and it had a history, rows that go on, with a cell left over by a wide
	 * glyph too, and a cursor that waits to wrap */
	CHECK(hist > 500 && wrapped > 1000 && wide > 100 && pending > 20);
}

static void test_reflow_ends(void)
{
	/* A prompt ends in a blank with the cursor behind it. Narrower by so much
	 * that the prompt fills the row, the cursor waits behind the blank and not
	 * on it; wider again it is where it was, and what is typed comes after the
	 * blank, not over it. */
	struct vt *vt = mk(20, 2, 10);
	w(vt, "user@host:~$ ");
	CHECK(vt_resize(vt, 13, 2));
	CHECK(vt->c.x == 12 && vt->c.y == 0 && vt->c.wrapnext);
	CHECK(vt_resize(vt, 20, 2));
	CHECK(vt->c.x == 13 && vt->c.y == 0 && !vt->c.wrapnext);
	w(vt, "ls");
	CHECK_STR(row(vt, 0), "user@host:~$ ls");
	vt_free(vt);
	/* narrower still, the blank goes to the next row and the cursor with it */
	vt = mk(20, 2, 10);
	w(vt, "user@host:~$ ");
	CHECK(vt_resize(vt, 12, 2));
	CHECK(vt->c.x == 1 && vt->c.y == 1 && vt->pri[0]->wrap == 12);
	w(vt, "ls");
	CHECK(vt_resize(vt, 20, 2));
	CHECK_STR(row(vt, 0), "user@host:~$ ls");
	CHECK(vt->c.x == 15 && vt->c.y == 0);
	vt_free(vt);
	/* a cursor moved one behind the text, which fills the row now: it
	 * waits there to wrap, and the next character does not land on the last
	 * one (C3) */
	vt = mk(20, 4, 10);
	w(vt, "abcdefghij\033[C");
	CHECK(vt_resize(vt, 10, 4));
	CHECK(vt->c.x == 9 && vt->c.y == 0 && vt->c.wrapnext && vt->pri[0]->wrap == 0);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 1), "X");
	CHECK(vt->pri[0]->wrap == 10);
	vt_free(vt);
	/* not without autowrap: on the last character, as the same bytes leave
	 * it at that width */
	vt = mk(20, 4, 10);
	w(vt, "\033[?7labcdefghij\033[C");
	CHECK(vt_resize(vt, 10, 4));
	CHECK(vt->c.x == 9 && vt->c.y == 0 && !vt->c.wrapnext);
	vt_free(vt);
	/* a blank written into the last column, a wrap pending behind it: the
	 * blank is text too, and in a narrower row the cursor waits behind it */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghi ");
	CHECK(vt->c.x == 9 && vt->c.wrapnext);
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->c.x == 4 && vt->c.y == 1 && vt->c.wrapnext && vt->pri[1]->used == 5);
	w(vt, "X");
	CHECK_STR(row(vt, 1), "fghi");
	CHECK_STR(row(vt, 2), "X");
	vt_free(vt);
	/* behind the alternate screen the same, by the place the cursor left; a
	 * wrap that was pending there is the place behind its cell */
	vt = mk(20, 2, 10);
	w(vt, "user@host:~$ \033[?47h");
	CHECK(vt->pri_x == 13);
	CHECK(vt_resize(vt, 13, 2));
	CHECK(vt->pri_x == 13 && vt->pri_y == 0);
	CHECK(vt_resize(vt, 20, 2));
	CHECK(vt->pri_x == 13 && vt->pri_y == 0);
	vt_free(vt);
	vt = mk(10, 3, 10);
	w(vt, "0123456789\033[?47h");
	CHECK(vt->pri_x == 10 && vt->pri_y == 0);
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->pri_x == 5 && vt->pri_y == 1);
	vt_free(vt);

	/* Rows erased with a background colour up to the last column: the blanks
	 * are no text and take no row of their own in a narrower window. They are
	 * put behind the text again, up to the new last column, wider too. */
	vt = mk(10, 4, 10);
	w(vt, "\033[44m\033[2J\033[Hab\033[0m\r\ncd\033[44m\033[K\033[0m\r\n$ ");
	CHECK(vt_resize(vt, 9, 4));
	CHECK(vt->hist_count == 0 && vt->c.x == 2 && vt->c.y == 2);
	CHECK_STR(row(vt, 0), "ab");
	CHECK_STR(row(vt, 1), "cd");
	CHECK_STR(row(vt, 2), "$");
	CHECK(vt->pri[0]->c[1].bg == 4 && vt->pri[0]->c[8].bg == 4 && vt->pri[0]->used == 9);
	CHECK(vt->pri[1]->c[1].bg == COL_DEFAULT_BG && vt->pri[1]->c[2].bg == 4 && vt->pri[1]->c[8].bg == 4);
	CHECK(vt->pri[2]->c[1].bg == COL_DEFAULT_BG && vt->pri[2]->c[2].bg == 4 && vt->pri[2]->c[8].bg == 4);
	CHECK(vt->pri[3]->c[0].bg == 4 && vt->pri[3]->c[8].bg == 4 && vt->pri[3]->c[8].cp == ' ');
	CHECK(vt_resize(vt, 12, 4));
	CHECK(vt->hist_count == 0 && vt->c.x == 2 && vt->c.y == 2);
	CHECK(vt->pri[1]->c[2].bg == 4 && vt->pri[1]->c[11].bg == 4 && vt->pri[3]->c[11].bg == 4);
	vt_free(vt);
	/* behind text that takes more rows now they are behind its last row, and
	 * back behind the one row it was; in the history as on the screen */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdefgh\033[K\033[m\r\nx\r\ny\r\nz");
	CHECK(vt->hist_count == 1);
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->hist_count == 2);
	CHECK_STR(hist_line(vt, 2), "abcde");
	CHECK_STR(hist_line(vt, 1), "fgh");
	int len;
	const struct cell *l = vt_abs_line(vt, vt_abs_first(vt) + 1, &len);
	CHECK(l && len == 5 && l[2].bg == 1 && l[3].cp == ' ' && l[3].bg == 1 && l[4].bg == 1);
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 5 && vt_abs_wraps(vt, vt_abs_first(vt) + 1) == 0);
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->hist_count == 1);
	l = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(l && len == 10 && l[7].cp == 'h' && l[8].cp == ' ' && l[8].bg == 1 && l[9].bg == 1);
	vt_free(vt);
	/* What a row's end was erased in is the row's (row.tail, RESIZE.md S3),
	 * from the erase on, not found when the window gets another width. Where
	 * the text fills a row of the new width to its end and no cell is left for
	 * the colour, the row still has it, and a wider window shows it again. */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdef\033[K\033[m\r\nx");
	CHECK(vt->pri[0]->tail == 1 && vt->pri[1]->tail == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 6, 3));
	CHECK_STR(row(vt, 0), "abcdef");
	CHECK_STR(row(vt, 1), "x");
	CHECK(vt->pri[0]->tail == 1 && vt->pri[0]->used == 6 && vt->pri[1]->tail == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->pri[0]->c[5].bg == 1 && vt->pri[0]->c[6].bg == 1 && vt->pri[0]->c[9].bg == 1);
	CHECK(vt->pri[0]->c[6].cp == ' ' && !vt->pri[0]->c[6].attr && vt->pri[0]->tail == 1);
	CHECK(vt->pri[1]->c[1].bg == COL_DEFAULT_BG);
	vt_free(vt);
	/* through more widths that the text fills, on the last row of its line;
	 * into the history with it and back, by another height and another width */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdef\033[K\033[m\r\nx");
	CHECK(vt_resize(vt, 6, 3) && vt_resize(vt, 3, 3));
	CHECK(vt->pri[0]->wrap == 3 && vt->pri[0]->tail == 1 && vt->pri[1]->tail == 1); /* L5 */
	CHECK(vt_resize(vt, 2, 3));
	CHECK(vt->hist_count == 1 && vt->pri[1]->tail == 1 && vt->pri[1]->wrap == 0);
	CHECK(vt_resize(vt, 2, 1));
	CHECK(vt->hist_count == 3);
	l = vt_abs_line(vt, vt_abs_first(vt) + 2, &len);
	CHECK(l && len == 2 && l[1].cp == 'f' && vt_abs_wraps(vt, vt_abs_first(vt) + 2) == 0);
	CHECK(vt_abs_tail(vt, vt_abs_first(vt) + 2) == 1 && vt_abs_tail(vt, vt_abs_first(vt)) == 1);
	CHECK(vt_resize(vt, 2, 4));
	CHECK(vt->hist_count == 0 && vt->pri[2]->tail == 1 && vt->pri[1]->tail == 1 &&
	      vt->pri[3]->tail == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 2, 1) && vt_resize(vt, 4, 1));
	CHECK(vt->hist_count == 2);
	l = vt_abs_line(vt, vt_abs_first(vt) + 1, &len);
	CHECK(l && len == 4 && l[1].cp == 'f' && l[2].cp == ' ' && l[2].bg == 1 && l[3].bg == 1);
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "abcdef");
	CHECK(vt->pri[0]->c[6].bg == 1 && vt->pri[0]->c[9].bg == 1 && vt->pri[0]->used == 10);
	vt_free(vt);
	/* The blanks between the text and what was erased behind them are text
	 * then, in the history too, which keeps no other blanks at a line's end. */
	vt = mk(10, 2, 10);
	w(vt, "ab\033[1;6H\033[41m\033[K\033[m\r\nx");
	CHECK(vt_resize(vt, 5, 2));
	CHECK(vt->pri[0]->tail == 1 && vt->pri[0]->used == 5);
	w(vt, "\r\ny");
	l = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(vt->hist_count == 1 && l && len == 5);
	CHECK(vt_resize(vt, 10, 2));
	l = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(l && len == 10 && l[2].bg == COL_DEFAULT_BG && l[4].bg == COL_DEFAULT_BG &&
	      l[5].bg == 1 && l[9].bg == 1);
	vt_free(vt);

	/* E1: every erase that takes in the last column sets the tail, whatever
	 * erases: at ten columns, and what sixteen then show in the last one. E2:
	 * one that ends before it leaves the tail alone, and its blanks are cells. */
	static const struct {
		const char *s;
		uint32_t tail, last; /* at 10 columns; the background of column 16 at 16 */
	} erase[] = {
		{ "ab\033[1;6H\033[44m\033[K\033[m", 4, 4 },                /* EL 0 */
		{ "ab\033[44m\033[2K\033[m", 4, 4 },                          /* EL 2 */
		{ "ab\033[1;10H\033[44m\033[1K\033[m", 4, 4 },               /* EL 1 from the last column */
		{ "ab\033[1;6H\033[44m\033[1K\033[m", COL_DEFAULT_BG, COL_DEFAULT_BG },            /* EL 1 before it */
		{ "ab\033[1;6H\033[44m\033[5X\033[m", 4, 4 },                /* ECH up to the last column */
		{ "ab\033[1;6H\033[44m\033[4X\033[m", COL_DEFAULT_BG, COL_DEFAULT_BG },            /* ECH before it */
		{ "abcdefgh\033[1;6H\033[44m\033[5@\033[m", 4, 4 },          /* ICH up to the last column */
		{ "abcdefgh\033[1;6H\033[44m\033[2@\033[m", COL_DEFAULT_BG, COL_DEFAULT_BG },      /* ICH before it */
		{ "abcdefghij\033[1;1H\033[44m\033[2P\033[m", 4, 4 },        /* DCH: its blanks are at the end */
		{ "ab\033[44m\033[J\033[m", 4, 4 },                           /* ED 0 */
		{ "ab\033[44m\033[2J\033[m", 4, 4 },                          /* ED 2 */
		{ "\033[41m\033[K\033[m\033[1;6H\033[5X", COL_DEFAULT_BG, COL_DEFAULT_BG },        /* a red row, ECH without a colour */
	};
	for (size_t i = 0; i < sizeof erase / sizeof *erase; i++) {
		vt = mk(10, 3, 10);
		w(vt, erase[i].s);
		CHECK(vt->pri[0]->tail == erase[i].tail);
		CHECK(vt_resize(vt, 16, 3));
		CHECK(vt->pri[0]->tail == erase[i].tail && vt->pri[0]->c[15].bg == erase[i].last);
		CHECK(vt->pri[0]->c[15].cp == ' ' && !vt->pri[0]->c[15].attr);
		vt_free(vt);
	}
	/* the red row with its end erased without a colour: the red cells before
	 * are text now, five of them, in two rows at three columns */
	vt = mk(10, 3, 10);
	w(vt, "\033[41m\033[K\033[m\033[1;6H\033[5X\r\nx");
	CHECK(vt_resize(vt, 3, 3));
	CHECK(vt->pri[0]->wrap == 3 && vt->pri[1]->used == 2 && vt->pri[1]->c[1].bg == 1 &&
	      vt->pri[1]->c[2].bg == COL_DEFAULT_BG && vt->pri[1]->tail == COL_DEFAULT_BG);
	CHECK_STR(row(vt, 2), "x");
	vt_free(vt);
	/* ED 1 erases the rows above the cursor whole, and the cursor's up to it */
	vt = mk(10, 3, 10);
	w(vt, "\033[2;3H\033[45m\033[1J\033[m");
	CHECK(vt->pri[0]->tail == 5 && vt->pri[1]->tail == COL_DEFAULT_BG && vt->pri[1]->c[2].bg == 5);
	vt_free(vt);
	/* a row made new has the colour it was made in: scrolled in, IL, RIS */
	vt = mk(10, 2, 10);
	w(vt, "a\r\n\033[42mb\r\nc\033[m");
	CHECK(vt->pri[0]->tail == COL_DEFAULT_BG && vt->pri[1]->tail == 2 && vt->pri[1]->c[9].bg == 2);
	w(vt, "\033[1;1H\033[43m\033[L\033[m");
	CHECK(vt->pri[0]->tail == 3 && vt->pri[1]->tail == COL_DEFAULT_BG);
	w(vt, "\033c");
	CHECK(vt->pri[0]->tail == COL_DEFAULT_BG && vt->pri[1]->tail == COL_DEFAULT_BG);
	vt_free(vt);

	/* W2: writing leaves the tail alone, in the last column too. A wider
	 * terminal showed the colour right of what was written, and a wider window
	 * does. */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdef\033[K\033[m\r\nx");
	CHECK(vt_resize(vt, 6, 3));
	w(vt, "\033[1;1HA\033[1;5HEF");
	CHECK(vt->pri[0]->tail == 1);
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "AbcdEF");
	CHECK(vt->pri[0]->c[6].bg == 1 && vt->pri[0]->c[9].bg == 1 && vt->pri[0]->used == 10);
	vt_free(vt);
	/* at the width it was erased in as well: the whole row written over */
	vt = mk(10, 3, 10);
	w(vt, "\033[41m\033[K\033[m0123456789\r\nx");
	CHECK(vt->pri[0]->tail == 1 && vt->pri[0]->c[9].bg == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 12, 3));
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[0]->c[10].bg == 1 && vt->pri[0]->c[11].bg == 1);
	vt_free(vt);
	/* blanks written over it in no colour are text: they hide it */
	vt = mk(10, 3, 10);
	w(vt, "\033[41m\033[K\033[mab        \r\nx");
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[1]->used == 5 && vt->pri[1]->c[4].bg == COL_DEFAULT_BG &&
	      vt->pri[1]->tail == 1);
	CHECK_STR(row(vt, 2), "x");
	vt_free(vt);
	/* E3: cells put in shift the rest and leave the tail: ICH, insert mode */
	static const char *const shifted[] = { "\033[1;2H\033[@", "\033[1;2H\033[4hX\033[4l" };
	for (int i = 0; i < 2; i++) {
		vt = mk(10, 3, 10);
		w(vt, "\033[41mabcdef\033[K\033[m\r\nx");
		CHECK(vt_resize(vt, 6, 3));
		w(vt, shifted[i]);
		CHECK(vt->pri[0]->tail == 1 && vt->pri[0]->c[5].cp == 'e');
		CHECK(vt_resize(vt, 10, 3));
		CHECK(vt->pri[0]->c[6].bg == 1 && vt->pri[0]->c[9].bg == 1 && vt->pri[1]->c[0].cp == 'x');
		vt_free(vt);
	}
	/* E4: DCH brings blanks in at the end, and they are an erase there (E1):
	 * in no colour, the red is gone behind them */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdef\033[K\033[m\r\nx");
	CHECK(vt_resize(vt, 6, 3));
	w(vt, "\033[1;2H\033[P");
	CHECK(vt->pri[0]->tail == COL_DEFAULT_BG && vt->pri[0]->c[4].cp == 'f');
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "acdef");
	CHECK(vt->pri[0]->c[5].bg == COL_DEFAULT_BG && vt->pri[0]->c[9].bg == COL_DEFAULT_BG);
	vt_free(vt);
	/* E5: half a wide glyph written over takes the other half with it. That
	 * is one cell, not an erase to the row's end: in the last column too the
	 * tail stays, and the cell is one of the line's. */
	vt = mk(6, 3, 10);
	w(vt, "\033[41m\033[K\033[m\033[1;5H\xe6\xbc\xa2\033[1;5H\033[44my\033[m");
	CHECK(vt->pri[0]->c[4].cp == 'y' && vt->pri[0]->c[5].cp == ' ' && vt->pri[0]->c[5].bg == 4);
	CHECK(vt->pri[0]->tail == 1);
	CHECK(vt_resize(vt, 8, 3));
	CHECK(vt->pri[0]->c[5].bg == 4 && vt->pri[0]->c[6].bg == 1 && vt->pri[0]->c[7].bg == 1);
	vt_free(vt);
	/* A line that goes on keeps its rows' tails; another width shows the one
	 * of its last row behind it. */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdef\033[K\033[m\033[1;7H");
	CHECK(vt_resize(vt, 6, 3));
	CHECK(vt->pri[0]->tail == 1 && vt->c.x == 5 && vt->c.wrapnext);
	w(vt, "g");
	CHECK(vt->pri[0]->wrap == 6 && vt->pri[0]->tail == 1);
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "abcdefg");
	CHECK(vt->pri[0]->c[7].bg == COL_DEFAULT_BG && vt->pri[0]->tail == COL_DEFAULT_BG);
	vt_free(vt);
	/* so with a wide glyph that does not fit: the cell it leaves is a
	 * written blank here, which shows before the red and is the line's (J2) */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mab\033[m   \033[41m\033[K\033[m\033[1;6H");
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->pri[0]->tail == 1 && vt->c.x == 4 && vt->c.wrapnext);
	w(vt, "\033[1;5H\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[0]->tail == 1);
	vt_free(vt);
	/* L2, L5: every row of a line laid out anew has the line's tail, and the
	 * cell a wide glyph did not fit in is of it: a red line at five columns,
	 * with the glyph in its fifth and sixth cell */
	vt = mk(10, 4, 10);
	w(vt, "\033[41mabcd\xe6\xbc\xa2" "ef\033[K\033[m\r\nx");
	CHECK(vt_resize(vt, 5, 4));
	CHECK(vt->pri[0]->wrap == 4 && vt_abs_wraps(vt, 0) == 4 && vt->pri[0]->used == 5);
	CHECK(vt->pri[0]->tail == 1 && vt->pri[0]->c[4].cp == ' ' && vt->pri[0]->c[4].bg == 1 &&
	      !vt->pri[0]->c[4].attr);
	CHECK(vt->pri[1]->c[0].cp == 0x6f22 && vt->pri[1]->c[3].cp == 'f' && vt->pri[1]->c[4].bg == 1 &&
	      vt->pri[1]->tail == 1);
	CHECK_STR(row(vt, 2), "x");
	CHECK(vt_resize(vt, 10, 4));
	CHECK(vt->pri[0]->wrap == 0 && vt->pri[0]->c[4].cp == 0x6f22 && vt->pri[0]->c[7].cp == 'f' &&
	      vt->pri[0]->c[8].bg == 1);
	vt_free(vt);
	/* a window of the same width keeps it, one of another height as well; the
	 * alternate screen, which is not laid out anew, has none */
	vt = mk(10, 3, 10);
	w(vt, "\033[41mabcdef\033[K\033[m\r\nx");
	CHECK(vt_resize(vt, 6, 3) && vt_resize(vt, 6, 5));
	CHECK(vt->pri[0]->tail == 1);
	w(vt, "\033[?1049h");
	CHECK(vt_resize(vt, 6, 2) && vt_resize(vt, 10, 2));
	CHECK(vt->alt[0]->tail == COL_DEFAULT_BG && vt->alt[1]->tail == COL_DEFAULT_BG);
	w(vt, "\033[?1049l");
	CHECK(vt->pri[0]->c[5].cp == 'f' && vt->pri[0]->c[6].bg == 1 && vt->pri[0]->c[9].bg == 1);
	vt_free(vt);

	/* Blanks written in a background colour are text, those of an erase are
	 * not (ATTR_TEXT): a bar of written blanks takes the rows its width needs,
	 * up to the last column too, and is as wide as it was in a wider window. */
	vt = mk(10, 4, 10);
	w(vt, "\033[44m          \033[m\r\nX");
	CHECK(vt->pri[0]->used == 10 && (vt->pri[0]->c[9].attr & ATTR_TEXT));
	CHECK(vt_resize(vt, 5, 4));
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[1]->used == 5 && vt->pri[1]->c[4].bg == 4);
	CHECK(vt->pri[1]->tail == COL_DEFAULT_BG);
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt_resize(vt, 12, 4));
	CHECK(vt->pri[0]->c[9].bg == 4 && vt->pri[0]->c[10].bg == COL_DEFAULT_BG && vt->pri[0]->used == 10);
	CHECK_STR(row(vt, 1), "X");
	vt_free(vt);
	/* the row erased in the colour is one row, and reaches the new last column */
	vt = mk(10, 4, 10);
	w(vt, "\033[44m\033[K\033[m\r\nX");
	CHECK(vt->pri[0]->used == 10 && !vt->pri[0]->c[9].attr);
	CHECK(vt_resize(vt, 5, 4));
	CHECK(vt->pri[0]->wrap == 0 && vt->pri[0]->c[4].bg == 4);
	CHECK_STR(row(vt, 1), "X");
	CHECK(vt_resize(vt, 12, 4));
	CHECK(vt->pri[0]->c[11].bg == 4);
	vt_free(vt);
	/* written ones before the erased: text, and what follows them is put
	 * behind them again; erased ones before written ones are in the line */
	vt = mk(10, 4, 10);
	w(vt, "\033[44mab  \033[K\033[m\r\nX");
	CHECK(vt_resize(vt, 4, 4));
	CHECK(vt->pri[0]->used == 4 && vt->pri[0]->wrap == 0 && vt->pri[0]->tail == 4);
	CHECK_STR(row(vt, 1), "X");
	CHECK(vt_resize(vt, 3, 4));
	CHECK(vt->pri[0]->wrap == 3 && vt->pri[1]->used == 3 && vt->pri[1]->c[0].attr == ATTR_TEXT &&
	      !vt->pri[1]->c[1].attr && vt->pri[1]->c[2].bg == 4);
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[44m\033[K\033[1;9H  \033[m\r\nX");
	CHECK(vt_resize(vt, 5, 4));
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[1]->used == 5 && vt->pri[1]->wrap == 0);
	CHECK(vt->pri[1]->c[2].bg == 4 && vt->pri[1]->c[3].attr == ATTR_TEXT);
	CHECK_STR(row(vt, 2), "X");
	vt_free(vt);
	/* E2: blanks of an erase that ends before the last column are text, and
	 * stay so where another width puts them in a last column: the row's tail
	 * says what its end was erased in, not the place of a cell. Found by their
	 * place, they passed for it there and reached the last column of any
	 * width after. */
	vt = mk(10, 4, 10);
	w(vt, "\033[44mabcd\033[4X\033[m\r\nX");
	CHECK(!vt->pri[0]->c[4].attr && vt->pri[0]->c[7].bg == 4 && vt->pri[0]->used == 8);
	CHECK(vt_resize(vt, 4, 4));
	CHECK(vt->pri[0]->wrap == 4 && vt->pri[1]->used == 4 && vt->pri[1]->wrap == 0);
	CHECK(!vt->pri[1]->c[0].attr && !vt->pri[1]->c[3].attr && vt->pri[1]->c[3].bg == 4 &&
	      vt->pri[1]->tail == COL_DEFAULT_BG);
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt_resize(vt, 10, 4));
	CHECK(vt->pri[0]->used == 8 && vt->pri[0]->c[7].bg == 4 && vt->pri[0]->c[8].bg == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 3, 4));
	CHECK(vt->pri[0]->wrap == 3 && vt->pri[1]->wrap == 3 && vt->pri[2]->used == 2 && vt->pri[2]->c[1].bg == 4);
	CHECK_STR(row(vt, 3), "X");
	vt_free(vt);
	/* Not those that are text only for the cursor behind them: with the
	 * cursor gone they are what the row was erased in again, and take no rows. */
	vt = mk(10, 3, 10);
	w(vt, "ab\033[44m\033[K\033[m\033[1;7H");
	CHECK(vt_resize(vt, 8, 3));
	CHECK(vt->c.x == 6 && vt->pri[0]->used == 8 && !vt->pri[0]->c[3].attr && vt->pri[0]->c[7].bg == 4);
	w(vt, "\033[2;1H");
	CHECK(vt_resize(vt, 4, 3));
	CHECK(vt->pri[0]->used == 4 && vt->pri[0]->wrap == 0 && vt->pri[0]->c[3].bg == 4 && !vt->pri[0]->c[3].attr);
	CHECK(vt->pri[1]->used == 0 && vt->c.y == 1);
	vt_free(vt);
	/* A row with such a colour is not empty, as it was not with the cells that
	 * held it: the text ends there, and the screen shows it rather than the
	 * rows above the cursor's. */
	vt = mk(6, 3, 10);
	w(vt, "abcd\033[2;4H\033[44m\033[K\033[m\033[1;5H");
	CHECK(vt_resize(vt, 3, 3));
	CHECK(vt->hist_count == 0 && vt->c.x == 1 && vt->c.y == 1);
	CHECK(vt->pri[2]->tail == 4 && vt->pri[2]->used == 3 && vt->pri[2]->c[2].bg == COL_DEFAULT_BG);
	CHECK(vt_resize(vt, 2, 3));
	CHECK(vt->hist_count == 1 && vt->c.x == 1 && vt->c.y == 0 && vt->c.wrapnext);
	CHECK_STR(row(vt, 0), "cd");
	CHECK(vt->pri[1]->wrap == 2 && vt->pri[2]->used == 2 && vt->pri[2]->c[1].bg == 4);
	vt_free(vt);
	/* nor where they fill the row to its end: they are what the row's end was
	 * erased in, and no text once the cursor is gone */
	vt = mk(10, 3, 10);
	w(vt, "ab\033[44m\033[K\033[m\033[1;7H");
	CHECK(vt_resize(vt, 6, 3));
	CHECK(vt->c.x == 5 && !vt->c.wrapnext && vt->pri[0]->used == 6);
	CHECK(vt->pri[0]->tail == 4 && !vt->pri[0]->c[5].attr && vt->pri[0]->c[5].bg == 4);
	w(vt, "\033[2;1H");
	CHECK(vt_resize(vt, 3, 3));
	CHECK(vt->pri[0]->used == 3 && vt->pri[0]->wrap == 0 && vt->pri[0]->c[2].bg == 4 && vt->pri[1]->used == 0);
	vt_free(vt);
	/* What a program writes is text by every way: a run of ASCII, one
	 * character, DEC graphics, a wide glyph and its other half, REP. */
	vt = mk(12, 2, 0);
	w(vt, "ab\xc3\xa4\033(0q\033(B\xe6\xbc\xa2 \033[3b");
	for (int x = 0; x < 10; x++)
		CHECK(vt->pri[0]->c[x].attr & ATTR_TEXT);
	CHECK(!vt->pri[0]->c[10].attr && vt->pri[0]->used == 10);
	/* not what an erase leaves, nor half a wide glyph mended */
	w(vt, "\033[1;1H\033[2X\033[1;6H\033[X");
	CHECK(!vt->pri[0]->c[0].attr && !vt->pri[0]->c[1].attr && (vt->pri[0]->c[2].attr & ATTR_TEXT));
	CHECK(vt->pri[0]->c[4].cp == ' ' && !vt->pri[0]->c[4].attr && !vt->pri[0]->c[5].attr);
	vt_free(vt);
	/* A blank that was written is content, though nothing shows of it: with
	 * one in the cell a wide glyph did not fit in, that cell is the line's
	 * (J2, 1.1). An erased one there is not. */
	vt = mk(5, 3, 10);
	w(vt, "abcd \033[1;5H\xe6\xbc\xa2");
	CHECK(vt->pri[0]->c[4].attr == ATTR_TEXT && vt->pri[0]->wrap == 5 && vt_abs_wraps(vt, 0) == 5);
	CHECK(vt_resize(vt, 8, 3));
	CHECK(vt->pri[0]->c[4].cp == ' ' && vt->pri[0]->c[5].cp == 0x6f22);
	vt_free(vt);
	vt = mk(5, 3, 10);
	w(vt, "abcd \033[1;5H\033[X\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 4);
	CHECK(vt_resize(vt, 8, 3));
	CHECK(vt->pri[0]->c[4].cp == 0x6f22);
	vt_free(vt);
	/* Blanks with a colour or an attribute that do not reach the last column
	 * are text, a default blank after them or not. */
	vt = mk(10, 4, 10);
	w(vt, "ab\033[7m   \033[m\r\nX");
	CHECK(vt_resize(vt, 3, 4));
	CHECK(vt->pri[0]->wrap == 3 && (vt->pri[0]->c[2].attr & ATTR_REVERSE));
	CHECK(vt->pri[1]->used == 2 && (vt->pri[1]->c[1].attr & ATTR_REVERSE) && vt->pri[1]->wrap == 0);
	CHECK_STR(row(vt, 2), "X");
	vt_free(vt);
	/* only blanks like the last one are what the row was erased with: others
	 * before them, here underlined, are text and stay as they are */
	vt = mk(10, 3, 10);
	w(vt, "ab\033[41;4m  \033[24m\033[K\033[m\r\nX");
	CHECK(vt_resize(vt, 9, 3));
	CHECK((vt->pri[0]->c[2].attr & ATTR_UNDERLINE) && (vt->pri[0]->c[3].attr & ATTR_UNDERLINE));
	CHECK(!(vt->pri[0]->c[4].attr & ATTR_UNDERLINE) && vt->pri[0]->c[8].bg == 1);
	CHECK(vt_resize(vt, 3, 3));
	CHECK(vt->pri[1]->c[0].attr & ATTR_UNDERLINE);
	CHECK(vt->pri[1]->c[1].bg == 1 && !(vt->pri[1]->c[1].attr & ATTR_UNDERLINE) && vt->pri[1]->used == 3);
	vt_free(vt);
	/* blanks written with an attribute are text, up to the last column too: a
	 * status line in reverse takes the rows its width needs */
	vt = mk(10, 3, 10);
	w(vt, "\033[7mfile.c    \033[m\r\nX");
	CHECK(vt->pri[0]->used == 10);
	CHECK(vt_resize(vt, 8, 3));
	CHECK(vt->pri[0]->wrap == 8 && vt->pri[1]->used == 2 && (vt->pri[1]->c[1].attr & ATTR_REVERSE));
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->pri[0]->used == 10 && vt->pri[0]->wrap == 0 && (vt->pri[0]->c[9].attr & ATTR_REVERSE));
	CHECK_STR(row(vt, 1), "X");
	vt_free(vt);
	/* with a background as well, which an erase does not leave with one */
	vt = mk(10, 3, 10);
	w(vt, "ab\033[41;4m        \033[m\r\nX");
	CHECK(vt_resize(vt, 9, 3));
	CHECK(vt->pri[0]->wrap == 9 && vt->pri[1]->used == 1 && (vt->pri[1]->c[0].attr & ATTR_UNDERLINE));
	vt_free(vt);
	/* and so are those with a foreground, as a label's padding */
	vt = mk(10, 3, 10);
	w(vt, "\033[37;41m  error   \033[m\r\nX");
	CHECK(vt_resize(vt, 9, 3));
	CHECK(vt->pri[0]->wrap == 9 && vt->pri[1]->used == 1 && vt->pri[1]->c[0].bg == 1);
	vt_free(vt);

	/* A wrap that is pending stays so in a window of another height: the next
	 * character goes to the next row and does not write over the last. The
	 * saved cursor's too, and on the alternate screen. */
	vt = mk(4, 3, 10);
	w(vt, "abcd");
	CHECK(vt_resize(vt, 4, 5));
	CHECK(vt->c.x == 3 && vt->c.wrapnext);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "abcd");
	CHECK_STR(row(vt, 1), "X");
	CHECK(vt_abs_wraps(vt, 0) == 4);
	vt_free(vt);
	vt = mk(4, 5, 10);
	w(vt, "abcd\0337\r\nx");
	CHECK(vt_resize(vt, 4, 3));
	w(vt, "\0338");
	CHECK(vt->c.x == 3 && vt->c.y == 0 && vt->c.wrapnext);
	w(vt, "\033[?47h\033[Hwxyz");
	CHECK(vt_resize(vt, 4, 2));
	w(vt, "Q");
	CHECK_STR(row(vt, 0), "wxyz");
	CHECK_STR(row(vt, 1), "Q");
	vt_free(vt);

	vt = mk(4, 3, 10);
	w(vt, "\033[?47h\033[Habcd\0337\r\nx");
	CHECK(vt_resize(vt, 4, 4));
	w(vt, "\0338");
	CHECK(vt->c.x == 3 && vt->c.y == 0 && vt->c.wrapnext);
	vt_free(vt);

	/* The saved cursor behind text that fills the new row waits there too,
	 * however far behind it was, and is not on the last character. */
	vt = mk(10, 3, 10);
	w(vt, "abc\033[2C\0337\r\nxy");
	CHECK(vt_resize(vt, 3, 3));
	w(vt, "\0338");
	CHECK(vt->c.x == 2 && vt->c.wrapnext);
	w(vt, "Z");
	CHECK_STR(row(vt, 0), "abc");
	vt_free(vt);

	/* In a row that holds nothing, the cursor is in its column or the last:
	 * no cells are laid out for it, and the row stays one row (C4). By way
	 * of a narrow window it ends where it does without (K2, A1). */
	vt = mk(20, 3, 10);
	w(vt, "\033[1;18H");
	CHECK(vt_resize(vt, 12, 3));
	CHECK(vt->c.x == 11 && vt->c.y == 0 && vt->pri[0]->wrap == 0 && vt->pri[0]->used == 0);
	CHECK(vt_resize(vt, 3, 3));
	CHECK(vt->c.x == 2 && vt->c.y == 0 && vt->hist_count == 0);
	CHECK(vt_resize(vt, 30, 3));
	CHECK(vt->c.x == 17 && vt->c.y == 0 && vt->hist_count == 0);
	vt_free(vt);

	/* A wrap pending on a row that goes on, where the cursor came back to
	 * after the wrap: the next character goes to the first cell of the next
	 * row, and there the cursor is in another width. */
	vt = mk(2, 3, 10);
	w(vt, "ab\0337c\0338");
	CHECK(vt->c.x == 1 && vt->c.y == 0 && vt->c.wrapnext && vt->pri[0]->wrap == 2);
	CHECK(vt_resize(vt, 3, 3));
	CHECK_STR(row(vt, 0), "abc");
	CHECK(vt->c.x == 2 && vt->c.y == 0 && !vt->c.wrapnext);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "abX");
	vt_free(vt);

	/* An empty row a line went on into, erased since, stays a row: the line
	 * goes on into it from where its text ends now, and nothing below it moves
	 * up. Back at the first width all is as it was. */
	vt = mk(5, 3, 10);
	w(vt, "abcdefg\033[2K\r\nX");
	CHECK(vt->pri[0]->wrap == 5 && vt->c.x == 1 && vt->c.y == 2);
	CHECK(vt_resize(vt, 6, 3));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt_abs_wraps(vt, 0) == 5 && vt->c.x == 1 && vt->c.y == 2 && vt->hist_count == 0);
	CHECK(vt_resize(vt, 3, 3));
	CHECK_STR(hist_line(vt, 1), "abc");
	CHECK_STR(row(vt, 0), "de");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt->pri[0]->wrap == 2 && vt->hist_count == 1 && vt->c.y == 2);
	CHECK(vt_resize(vt, 5, 3));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt->pri[0]->wrap == 5 && vt->hist_count == 0 && vt->c.x == 1 && vt->c.y == 2);
	vt_free(vt);
	/* Not so a row that holds the blanks a program wrote behind a full row:
	 * they are content, and are laid out with the line (1.1) */
	vt = mk(5, 3, 10);
	w(vt, "abcde  \r\nX");
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[1]->used == 2);
	CHECK(vt_resize(vt, 4, 3));
	CHECK(vt->hist_count == 0);
	CHECK_STR(row(vt, 0), "abcd");
	CHECK_STR(row(vt, 1), "e");
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt->pri[0]->wrap == 4 && vt->pri[1]->used == 3 && !vt->pri[1]->wrap);
	CHECK(vt_resize(vt, 5, 3));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "X");
	CHECK(vt->pri[0]->wrap == 5 && vt->pri[1]->used == 2 && vt->hist_count == 0);
	vt_free(vt);

	/* A last row whose next fell off the screen ends its line: what is
	 * written below it later is not joined to it by the next width. */
	vt = mk(10, 3, 10);
	w(vt, "0123456789abcde\033[1;4H");
	CHECK(vt_resize(vt, 4, 3));
	CHECK_STR(row(vt, 2), "89ab");
	CHECK(vt->pri[1]->wrap == 4 && vt->pri[2]->wrap == 0);
	w(vt, "\033[3;1H\r\nXY");
	CHECK(vt_resize(vt, 20, 3));
	CHECK_STR(row(vt, 0), "0123456789ab");
	CHECK_STR(row(vt, 1), "XY");
	vt_free(vt);
	/* in a shorter window too, on either screen */
	vt = mk(5, 3, 10);
	w(vt, "abcdefgh\033[H");
	CHECK(vt->pri[0]->wrap == 5);
	CHECK(vt_resize(vt, 5, 1));
	CHECK_STR(row(vt, 0), "abcde");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);
	vt = mk(5, 3, 10);
	w(vt, "\033[?47h\033[Habcdefgh\033[H");
	CHECK(vt->alt[0]->wrap == 5);
	CHECK(vt_resize(vt, 5, 1));
	CHECK(vt->alt[0]->wrap == 0);
	vt_free(vt);
	/* not a row that is still followed by its next */
	vt = mk(5, 3, 10);
	w(vt, "abcdefgh\033[H");
	CHECK(vt_resize(vt, 5, 2));
	CHECK(vt->pri[0]->wrap == 5);
	vt_free(vt);

	/* A row of blanks that goes on in the next is text, and the end of the
	 * screen's text when nothing comes after it: narrower, it takes the rows
	 * it needs, and what is above the cursor goes into the history for them. */
	vt = mk(5, 4, 10);
	w(vt, "ab\r\n\r\n       \033[2;1H");
	CHECK(vt->pri[2]->wrap == 5 && vt->c.y == 1);
	CHECK(vt_resize(vt, 2, 4));
	CHECK(vt->hist_count == 1 && vt->c.x == 0 && vt->c.y == 0);
	CHECK_STR(hist_line(vt, 1), "ab");
	vt_free(vt);

	/* One column has no room for a wide glyph. A cursor on it is behind what
	 * came before, and the next character does not write over that. */
	vt = mk(10, 3, 10);
	w(vt, "a\xe6\xbc\xa2\033[1;2H");
	CHECK(vt_resize(vt, 1, 3));
	CHECK_STR(row(vt, 0), "a");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && vt->c.wrapnext);
	w(vt, "X");
	CHECK_STR(row(vt, 0), "a");
	CHECK_STR(row(vt, 1), "X");
	vt_free(vt);
	vt = mk(10, 3, 10);
	w(vt, "a\xe6\xbc\xa2\033[1;3H"); /* on its right half */
	CHECK(vt_resize(vt, 1, 3));
	CHECK(vt->c.x == 0 && vt->c.y == 0 && vt->c.wrapnext);
	vt_free(vt);
	vt = mk(10, 3, 10);
	w(vt, "\xe6\xbc\xa2\033[1;2H");
	CHECK(vt_resize(vt, 1, 3));
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !vt->c.wrapnext);
	vt_free(vt);
}

static void test_index_and_charsets(void)
{
	struct vt *vt = mk(5, 3, 10);
	/* IND keeps the column, and scrolls at the bottom */
	w(vt, "a\033Db");
	CHECK(vt->pri[1]->c[1].cp == 'b' && vt->c.y == 1 && vt->c.x == 2);
	w(vt, "\033[3;2H\033D");
	CHECK(vt->c.y == 2 && vt->c.x == 1 && vt->hist_count == 1);
	CHECK_STR(row(vt, 0), " b");
	/* NEL goes to the start of the next row, and scrolls too */
	w(vt, "\033[1;4H\033E");
	CHECK(vt->c.y == 1 && vt->c.x == 0);
	w(vt, "\033[3;4H\033E");
	CHECK(vt->c.y == 2 && vt->c.x == 0 && vt->hist_count == 2);
	vt_free(vt);

	vt = mk(10, 3, 0);
	/* G1 is ASCII until it is set: SO alone changes nothing */
	w(vt, "\016q\017");
	CHECK(vt->pri[0]->c[0].cp == 'q');
	/* with G1 as line drawing SO and SI switch, and G0 stays */
	w(vt, "\033)0q\016q\017q");
	CHECK(vt->pri[0]->c[1].cp == 'q' && vt->pri[0]->c[2].cp == 0x2500 && vt->pri[0]->c[3].cp == 'q');
	/* G0 as line drawing does not touch G1 */
	w(vt, "\033)B\033(0q\016q\017q\033(B");
	CHECK(vt->pri[0]->c[4].cp == 0x2500 && vt->pri[0]->c[5].cp == 'q' && vt->pri[0]->c[6].cp == 0x2500);
	/* DECSC and DECRC take the charsets along, and the position */
	w(vt, "\033[2;1H\033)0\016\0337\017\033)Bq");
	CHECK(vt->pri[1]->c[0].cp == 'q' && vt->c.gl == 0);
	w(vt, "\0338q");
	CHECK(vt->pri[1]->c[0].cp == 0x2500 && vt->c.gl == 1 && vt->c.x == 1);
	vt_free(vt);
}

/* VT33: the display draws dirty rows, and a new cursor shape must reach the
 * screen */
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

/* Where mwt follows xterm, from the 2026-11-17 review */
static void test_xterm_details(void)
{
	struct vt *vt = mk(5, 6, 0);
	/* parameters past the 24th are dropped, digits included: 0;x24 3;1 was red.
	 * xterm keeps 30, so there it is bold italic; dropping is DEC's rule */
	w(vt, "\033[0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;3;1mX");
	CHECK(vt->pri[0]->c[0].fg == COL_DEFAULT_FG);
	w(vt, "\033[1;3;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;5H");
	CHECK(vt->c.y == 0 && vt->c.x == 2);

	/* DECXCPR is relative to the scroll region in origin mode, as CPR */
	w(vt, "\033[3;5r\033[?6h\033[2;2H");
	replybuf[0] = 0;
	w(vt, "\033[6n\033[?6n");
	CHECK_STR(replybuf, "\033[2;2R\033[?2;2R");
	w(vt, "\033[?6l\033[r\033[2J\033[H");

	/* EL and ECH drop a pending wrap, as in xterm 407: x lands in the last column */
	w(vt, "abcde\033[Kx");
	CHECK_STR(row(vt, 0), "abcdx");
	CHECK_STR(row(vt, 1), "");
	w(vt, "\033[2;1Habcde\033[Xx");
	CHECK_STR(row(vt, 1), "abcdx");
	/* so do ED 0 to 2, checked against xterm 407; ED 3 erases only history */
	w(vt, "\033[2J\033[Habcde\033[1Jx");
	CHECK_STR(row(vt, 0), "    x");
	w(vt, "\033[2J\033[Habcde\033[3Jx");
	CHECK_STR(row(vt, 1), "x");
	w(vt, "\033[2J\033[H");
	/* ESC = and ESC > (smkx, is2) keep it, and so does DECSC/DECRC */
	w(vt, "\033[3;1Habcde\033=x");
	CHECK_STR(row(vt, 2), "abcde");
	CHECK_STR(row(vt, 3), "x");
	w(vt, "\033[5;1Habcde\0337\0338x");
	CHECK_STR(row(vt, 4), "abcde");
	CHECK_STR(row(vt, 5), "x");
	vt_free(vt);

	/* 47 never clears; 1047 clears the alternate screen when leaving it */
	vt = mk(10, 3, 0);
	w(vt, "\033[?47hALT\033[?47l\033[?1047h");
	CHECK_STR(row(vt, 0), "ALT");
	w(vt, "\033[?1047l\033[?47h");
	CHECK_STR(row(vt, 0), "");
	w(vt, "\033[?47l");
	CHECK_STR(row(vt, 0), "");
	vt_free(vt);
}

/* The ASCII fast path in vt_write writes runs; it must leave what put() would */
static void test_ascii_runs(void)
{
	struct vt *vt = mk(5, 3, 0);
	/* a run starting on a wide glyph's right half, one ending on a left half */
	w(vt, "\xe4\xb8\x80xy\033[1;2Hab");
	CHECK_STR(row(vt, 0), " aby");
	CHECK(!(vt->pri[0]->c[0].attr & (ATTR_WIDE | ATTR_WDUMMY)));
	w(vt, "\033[2;4H\xe4\xb8\x80\033[2;1Habcd");
	CHECK_STR(row(vt, 1), "abcd");
	CHECK(!(vt->pri[1]->c[4].attr & (ATTR_WIDE | ATTR_WDUMMY)));
	/* a run to the end of the row defers the wrap, the next byte takes it */
	w(vt, "\033[3;1Habcde");
	CHECK(vt->c.x == 4 && vt->c.wrapnext);
	w(vt, "f"); /* the bottom row: the screen scrolls */
	CHECK_STR(row(vt, 1), "abcde");
	CHECK_STR(row(vt, 2), "f");
	CHECK(vt->lastcp == 'f');
	/* no autowrap: the run stops at the edge, the rest lands in the last column */
	w(vt, "\033[?7l\033[1;1Hvwxyz123");
	CHECK_STR(row(vt, 0), "vwxy3");
	w(vt, "\033[?7h");
	/* insert mode goes through put() */
	w(vt, "\033[2J\033[1;1Habc\033[1;1H\033[4hXY\033[4l");
	CHECK_STR(row(vt, 0), "XYabc");
	w(vt, "\033(0q\033(B");
	CHECK(vt->pri[0]->c[2].cp == 0x2500 && (vt->pri[0]->c[2].attr & ATTR_DECGFX));
	/* DEC graphics in a run: from 0x5f mapped and marked, below as they are,
	 * with the template's attributes; REP repeats the byte, mapped again */
	w(vt, "\033[2J\033[1;1H\033[1m\033(0Aqx_\033(B\033[0m");
	CHECK(vt->pri[0]->c[0].cp == 'A' && !(vt->pri[0]->c[0].attr & ATTR_DECGFX) &&
	      (vt->pri[0]->c[0].attr & ATTR_BOLD));
	CHECK(vt->pri[0]->c[1].cp == 0x2500 && vt->pri[0]->c[2].cp == 0x2502 && vt->pri[0]->c[3].cp == 0xa0);
	CHECK((vt->pri[0]->c[1].attr & (ATTR_DECGFX | ATTR_BOLD)) == (ATTR_DECGFX | ATTR_BOLD));
	w(vt, "\033[1;1H\033(0q\033[b\033(B");
	CHECK(vt->pri[0]->c[1].cp == 0x2500 && (vt->pri[0]->c[1].attr & ATTR_DECGFX));
	/* attributes and colour from the template, on every cell of the run */
	w(vt, "\033[2;1H\033[1;31mabc\033[0m");
	CHECK(vt->pri[1]->c[0].fg == 1 && vt->pri[1]->c[2].fg == 1 && (vt->pri[1]->c[2].attr & ATTR_BOLD));
	vt_free(vt);
}

/* CSI parameters skip feed() in vt_write; split anywhere they must add up the same */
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
	/* a private marker after the parameters makes the sequence ignored */
	w(vt, "\033[?25l\033[H\033[1;?25hA");
	CHECK((vt->mode & MODE_HIDECURSOR) && vt->pri[0]->c[0].cp == 'A');
	w(vt, "\033[?25h");
	/* parameters clamp at 65535 however they come */
	w(vt, "\033[H\033[99999999999");
	w(vt, "99C");
	CHECK(vt->c.x == 19);
	vt_free(vt);
}

/* Sequences that are not quite the ones they look like. */
static void test_malformed_sequences(void)
{
	struct vt *vt = mk(20, 3, 0);
	/* a second intermediate makes another sequence: ESC ( % 0 is DEC Turkish,
	 * not the graphics, nor is ESC ) % 0 for G1 */
	w(vt, "\033(%0q\033)%0");
	CHECK(vt->c.charset[0] == 0 && vt->c.charset[1] == 0);
	CHECK_STR(row(vt, 0), "q");
	/* so with CSI, and with more of them than are kept */
	replybuf[0] = 0;
	w(vt, "\033[?1h\033[4 !q\033[4 !\"#q\033[!\"p\033[>!c\033[> q\033[4$!p\033[?7$!p");
	CHECK(vt->cursor_style == CURSOR_BLOCK);
	CHECK(vt->mode & MODE_APPCURSOR); /* no DECSTR */
	CHECK_STR(replybuf, "");
	/* with one, or none, they are what they were */
	w(vt, "\033[4 q\033[>c");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	CHECK_STR(replybuf, "\033[>1;10;0c");

	/* a character that is not ASCII ends a sequence wherever it comes, also
	 * after an intermediate and in a sequence that is ignored: the rest is
	 * text (CAVEATS.md) */
	w(vt, "\033[2J\033[H\033(\xc3\xa4" "0q");
	CHECK(vt->c.charset[0] == 0);
	CHECK_STR(row(vt, 0), "0q");
	w(vt, "\033[2K\r\033[6 \xc3\xa4q");
	CHECK(vt->cursor_style == CURSOR_UNDERLINE);
	CHECK_STR(row(vt, 0), "q");
	w(vt, "\033[2K\r\033[1?\xc3\xa4hx");
	CHECK_STR(row(vt, 0), "hx");
	/* DEL does not */
	w(vt, "\033[2K\r\033[6 \x7fq\033(\x7f" "0q\033(B");
	CHECK(vt->cursor_style == CURSOR_BAR);
	CHECK(vt->pri[0]->c[0].cp == 0x2500 && vt->pri[0]->c[1].cp == ' ');

	/* sub-parameters are SGR's alone: with a ':' anything else is ignored, also
	 * when it comes after the last parameter that is kept */
	replybuf[0] = 0;
	w(vt, "\033[H\033[2:5H\033[2:1B\033[?25:1l\033[5:1n\033[0:1c\033[?7:1$p");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !(vt->mode & MODE_HIDECURSOR));
	CHECK_STR(replybuf, "");
	w(vt, "\033[2;2;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1:1H");
	CHECK(vt->c.x == 0 && vt->c.y == 0);
	/* the next sequence is not held to it, and SGR keeps them */
	w(vt, "\033[2;3H\033[4:3mU");
	CHECK(vt->c.y == 1 && vt->c.x == 3);
	CHECK(vt->pri[1]->c[2].cp == 'U' && (vt->pri[1]->c[2].attr & ATTR_UNDERLINE));
	vt_free(vt);
}

/* widths from the table, filled a block of 256 at a time: as wcwidth() says, for
 * every code point of the BMP that prints (a combining mark goes nowhere) */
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

/* VT33: scrolled back, dirty marks the rows shown: screen row y is in row y +
 * view */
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
	/* the screen's last two rows are below the view: written to, they mark
	 * nothing, and nothing past the marks (under ASan) */
	memset(vt->dirty, 0, 4);
	w(vt, "\0337\033[4;1HY\033[3;1HZ\0338");
	CHECK(!vt->dirty[0] && !vt->dirty[1] && !vt->dirty[2] && !vt->dirty[3]);
	/* a line scrolled off: the history shown stays, the rows below move */
	memset(vt->dirty, 0, 4);
	w(vt, "b\r\n");
	CHECK(vt->view == 3);
	CHECK(!vt->dirty[0] && !vt->dirty[1] && !vt->dirty[2] && vt->dirty[3]);
	vt_free(vt);

	/* at the top of a full history the text shown moves: all of it */
	vt = mk(10, 4, 3);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n");
	vt_scroll_view(vt, 100);
	CHECK(vt->view == 3);
	memset(vt->dirty, 0, 4);
	w(vt, "\r\n");
	CHECK(vt->dirty[0] && vt->dirty[3]);
	vt_free(vt);

	/* a region above a footer (DECSTBM): the history grows, the view moves,
	 * and the footer below the region is shown a row lower */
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
	/* with the view at the bottom nothing below the region moves */
	vt_scroll_view(vt, -100);
	memset(vt->dirty, 0, 6);
	w(vt, "\n");
	CHECK(!vt->dirty[3] && !vt->dirty[4] && !vt->dirty[5]);
	vt_free(vt);
}

/* Section 8 of the review of 2026-11-18: mutants of vt.c these caught none of. */

/* ESC D, E and M drop a pending wrap, as they move the cursor; ESC H keeps it,
 * and so does ESC Z, which is nothing here. */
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
	/* a tab forward leaves the wrap pending, as xterm 407: the cursor is in
	 * the last column and stays there; a tab back takes it, moving */
	w(vt, "\033c0123456789\ty");
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == 'y');
	w(vt, "\033c0123456789\033[2Iy");
	CHECK(vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == 'y');
	w(vt, "\033c0123456789\033[Zy");
	CHECK(vt->pri[0]->c[8].cp == 'y' && vt->pri[0]->c[9].cp == '9' && vt->pri[1]->c[0].cp == ' ');
	CHECK(vt->c.x == 9 && vt->c.y == 0 && !vt->c.wrapnext);
	/* one that reaches the last column leaves none pending */
	w(vt, "\033c\033[1;9H\ty");
	CHECK(vt->pri[0]->c[9].cp == 'y' && vt->pri[1]->c[0].cp == ' ' && vt->c.wrapnext);
	vt_free(vt);
}

/* That a line goes on in the next row is the row's, not a cell's. Cells put in
 * before its end (ICH, insert mode, REP in it) push that end off the row and
 * leave the line going on, in the history too; it ends when its last cell is
 * written or erased, and with DCH before it, which empties that cell. After a
 * wider window the wrap is left of the end, and moves with what is inserted. */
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
	CHECK(vt_abs_wraps(vt, 0) == 10 && vt->pri[0]->used == 10);
	w(vt, "\033[4;1H\r\n");
	int len;
	const struct cell *l = vt_abs_line(vt, vt_abs_first(vt), &len);
	CHECK(l && len == 10 && l[9].cp == 'd' && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);

	/* half a wide glyph pushed off the end: what is left of it goes, the line
	 * goes on */
	vt = mk(10, 4, 0);
	w(vt, "abcdefgh\xe6\xbc\xa2K\033[1;1H\033[@");
	CHECK_STR(row(vt, 0), " abcdefgh");
	CHECK(vt->pri[0]->c[9].cp == ' ' && !vt->pri[0]->c[9].attr && vt_abs_wraps(vt, 0) == 10);
	vt_free(vt);

	/* The cell a wide glyph did not fit in is not the line's, which goes on
	 * after the nine before it, in the history too; put in before it, it moves
	 * along as the wrap does (J4). That is so for a cell that is no text: a blank of
	 * what the row's end was erased in, in a colour too (RESIZE.md J2). With
	 * text there, a blank that shows before that colour as well, the cell is
	 * the line's as before. */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghi\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 9 && vt->pri[0]->used == 9 && vt_abs_wraps(vt, 0) == 9);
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
	/* The last cell before the wrap is the ninth then, and writing it ends the
	 * line as writing the last cell of a full row does (unwrap); before, with
	 * the cell left over counted, it took writing that one. Writing further
	 * left leaves the line going on. */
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
		{ "\033[1;3H\033[8@", 0 },             /* ICH to the end erases to it */
		{ "\033[1;10H\033[@", 0 },
		{ "\033[1;10H\033[4hX\033[4l", 0 },    /* the last cell written */
		{ "\033[1;10HX", 0 },
		{ "\033[1;10HXY", 10 },                /* and running into the end again */
		{ "\033[1;10H\033[X", 0 },             /* erased */
		{ "\033[1;5H\033[K", 0 },
		{ "\033[1;10H\033[1K", 0 },
		{ "\033[1;3H\033[P", 0 },              /* DCH */
		{ "\033[1;1H\033[M", 0 },              /* the row gone: KLM is the first */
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

	/* A wider window on the alternate screen, which is not laid out anew: the
	 * line still ends after 10 cells, 12 with two put in before them (J4);
	 * DCH before them ends it (J3d); blanks put in after them change
	 * nothing, text there ends it, for good (J3b: erased again, the line does
	 * not go on again), and a window narrower than the line cuts it */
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

	/* the first cell after the wrap is not the line's: written, the line ends
	 * in its row. The wrap is gone from the row then, not held back where
	 * it is read: the cell erased again does not bring it back. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47habcdefghijKLM");
	CHECK(vt_resize(vt, 20, 4) && vt->alt[0]->wrap == 10);
	w(vt, "\033[1;11HZ");
	CHECK(vt->alt[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	w(vt, "\033[1;11H\033[X");
	CHECK(vt->alt[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);

	/* a row has one wrap: wrapped, made wider and wrapped again at the new
	 * end, a narrower window cuts that off, and the first is not back */
	vt = mk(4, 3, 0);
	w(vt, "\033[?47habcdEF");
	CHECK(vt_resize(vt, 8, 3) && vt_abs_wraps(vt, 0) == 4);
	w(vt, "\033[1;7Hxyz");
	CHECK(vt_abs_wraps(vt, 0) == 8);
	CHECK(vt_resize(vt, 6, 3));
	CHECK_STR(row(vt, 0), "abcd");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);

	/* blanks erased past what was written leave the count, and rows a taller
	 * window adds have none written */
	vt = mk(10, 2, 0);
	w(vt, "ab\033[1;6H\033[K");
	CHECK(vt->pri[0]->used == 2);
	CHECK(vt_resize(vt, 10, 4) && vt->pri[3]->used == 0 && vt->pri[3]->wrap == 0);
	vt_free(vt);

	/* a wide glyph before the wrap with its left half overwritten: the right
	 * half, the last cell of the line, goes, and the line ends there */
	vt = mk(10, 4, 0);
	w(vt, "abcdefgh\xe6\xbc\xa2KLM");
	CHECK(vt_abs_wraps(vt, 0) == 10);
	w(vt, "\033[1;9Hz");
	CHECK_STR(row(vt, 0), "abcdefghz");
	CHECK(vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);
}

/* The joins are kept right where a row changes, and nothing is checked where
 * one is read (RESIZE.md J3b, J9, I2, I8, X1). The
 * checks read the row's own wrap for that: vt_abs_wraps() gave these answers
 * before, by looking at the cells. */
static void test_joins(void)
{
	struct vt *vt;

	/* J3b. A line that ends empty has a join short of its row after a wider
	 * window (L3), and cells behind it. What comes there in another colour
	 * than the row's tail, or is written and shows, is content: the line
	 * ends in its row. Blanks of the tail are what was there. An erase or a
	 * shift whose blanks reach the last column sets the tail (E1), and the
	 * join holds if all behind it is of that then. */
	static const struct { const char *seq; int wraps; } gap[] = {
		{ "", 10 },
		{ "\033[1;13H\033[2X", 10 },             /* ECH, default */
		{ "\033[1;13H\033[41m\033[2X", 0 },      /* ECH, red */
		{ "\033[1;13H\033[2@", 10 },             /* ICH */
		{ "\033[1;13H\033[41m\033[2@", 0 },
		{ "\033[1;11H\033[41m\033[10@", 10 },    /* ICH over all of it: the tail is red */
		{ "\033[1;12H\033[41m\033[9@", 0 },      /* but for one cell */
		{ "\033[1;13H\033[P", 10 },              /* DCH */
		{ "\033[1;13H\033[41m\033[P", 0 },       /* a red tail, the rest is not */
		{ "\033[1;11H\033[41m\033[10P", 10 },
		{ "\033[1;13Hx", 0 },                    /* print */
		{ "\033[1;13H ", 0 },                    /* a written blank is content too (1.1) */
		{ "\033[1;13H\033[41m ", 0 },
		{ "\033[1;13H\033[9b", 10 },             /* REP has nothing to repeat here */
		{ "\033[1;13Hx\033[1;13H\033[X", 0 },    /* erased again, the join is not back */
		{ "\033[1;15H\033[K", 0 },              /* J3c: erased to its end, the row ends its line */
		{ "\033[1;15H\033[6X", 0 },
		{ "\033[1;15H\033[5X", 10 },            /* not short of it */
		{ "\033[1;15H\033[J", 0 },
	};
	for (size_t i = 0; i < sizeof gap / sizeof *gap; i++) {
		vt = mk(10, 3, 10);
		w(vt, "abcdefghijk\r\033[K");
		bool ok = vt_resize(vt, 20, 3) && vt->pri[0]->wrap == 10 && !vt->pri[1]->used;
		w(vt, gap[i].seq);
		checks++;
		if (!ok || vt->pri[0]->wrap != gap[i].wraps || vt_abs_wraps(vt, 0) != gap[i].wraps) {
			failures++;
			fprintf(stderr, "%s:%d: FAIL: gap case %zu: wrap %d, expected %d\n", __FILE__,
				__LINE__, i, vt->pri[0]->wrap, gap[i].wraps);
		}
		vt_free(vt);
	}
	/* REP that writes behind the join */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 3));
	w(vt, "\033[1;12Hx\033[3b");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);

	/* J9. A join short of the last column is the layout's for what the next
	 * row was. The row a wide glyph went to: written further right it still
	 * begins with the glyph, and with another wide one over it; with a
	 * letter there it is a row of its own. */
	vt = mk(10, 4, 10);
	w(vt, "aaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt->pri[0]->wrap == 9);
	w(vt, "\033[2;5Hx");
	CHECK(vt->pri[0]->wrap == 9);
	w(vt, "\033[2;1H\xe5\xad\x97");
	CHECK(vt->pri[0]->wrap == 9);
	w(vt, "\033[2;1Hx");
	CHECK(vt->pri[0]->wrap == 0 && vt_abs_wraps(vt, 0) == 0);
	vt_free(vt);
	/* erased, that row has no content and the line ends empty (J6); what is
	 * written there then is the row's first content, a wide glyph at its
	 * start as the layout has it, anything else not */
	static const struct { const char *seq; int wraps; } first[] = {
		{ "", 9 },
		{ "\033[2;1H\xe5\xad\x97", 9 },
		{ "\033[2;5Hx", 0 },
		{ "\033[2;2H\xe5\xad\x97", 0 },
		{ "\033[2;3H\033[2X", 9 },               /* blanks of the tail are none */
		{ "\033[2;3H\033[41m\033[2X", 0 },       /* an erase in a colour is */
		{ "\033[2;1H\033[41m\033[K", 9 },        /* all of the row: its tail */
		{ "\033[2;3H\033[41m\033[K", 0 },        /* the default blanks before it are content */
		{ "\033[2;3H\033[41m\033[@", 0 },
		{ "\033[2;3H\033[41m\033[P", 0 },        /* a red tail behind default blanks */
		{ "\033[2;1H ", 0 },                     /* a written blank too (1.1) */
		{ "\033[2;1H\033[4hx\033[4l", 0 },
		{ "\033[2;3H\033[9b", 9 },
		{ "\033[2;2Hx\033[2;1H\033[2K", 0 },     /* erased again, the join is not back */
	};
	for (size_t i = 0; i < sizeof first / sizeof *first; i++) {
		vt = mk(10, 4, 10);
		w(vt, "aaaaaaaaa\xe6\xbc\xa2\033[2K");
		bool ok = vt->pri[0]->wrap == 9;
		w(vt, first[i].seq);
		checks++;
		if (!ok || vt->pri[0]->wrap != first[i].wraps) {
			failures++;
			fprintf(stderr, "%s:%d: FAIL: first content, case %zu: wrap %d, expected %d\n",
				__FILE__, __LINE__, i, vt->pri[0]->wrap, first[i].wraps);
		}
		vt_free(vt);
	}
	/* A wrap gives a row content as well: the cells before a join are the
	 * line's, blanks too. A wide glyph that does not fit at the end of the
	 * empty row leaves it with nine of them, and it begins with a blank. */
	vt = mk(10, 4, 10);
	w(vt, "aaaaaaaaa\xe6\xbc\xa2\033[2K");
	CHECK(vt->pri[0]->wrap == 9 && vt->pri[1]->wrap == 0);
	w(vt, "\033[2;10H\xe5\xad\x97");
	CHECK(vt->pri[1]->wrap == 9 && vt->pri[2]->c[0].cp == 0x5b57);
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);
	/* a join after the last column stays, whatever is written: a full row
	 * goes on into the row a line editor erased and wrote again (J6) */
	vt = mk(10, 4, 10);
	w(vt, "abcdefghijk\r\033[Kxyz");
	CHECK(vt->pri[0]->wrap == 10);
	vt_free(vt);
	/* the row a resize left empty behind a short join (L3), written into */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 3) && vt->pri[0]->wrap == 10 && vt->c.y == 1);
	w(vt, "xyz");
	CHECK(vt->pri[0]->wrap == 0);
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 1), "xyz");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);
	/* so from the history's newest line into the first row of the screen */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 1) && vt->hist_count == 1 && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "xyz");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 0);
	w(vt, "\r\n");
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 1), "xyz");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);
	/* where the join there is after the last column, it stays */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijk");
	CHECK(vt_resize(vt, 10, 1) && vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "\r\033[Kxyz");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);
	/* the first row of the alternate screen is not the history's next */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijk\r\033[K");
	CHECK(vt_resize(vt, 20, 1));
	w(vt, "\033[?47hxyz");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	w(vt, "\033[?47l");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);

	/* X1. I8 and J9 are not for the alternate screen: its rows keep their
	 * joins whatever the next begins with. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47haaaaaaaaa\xe6\xbc\xa2\033[2;1Hx");
	CHECK(vt->alt[0]->wrap == 9);
	vt_free(vt);
	/* A wider window pads its rows with default blanks, an erase of the new
	 * cells: the tail is the default then, and a join holds with nothing
	 * but that behind it. */
	vt = mk(10, 4, 0);
	w(vt, "\033[?47haaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt_resize(vt, 20, 4) && vt->alt[0]->wrap == 9);
	vt_free(vt);
	vt = mk(10, 4, 0);
	w(vt, "\033[?47h\033[41m\033[K\033[maaaaaaaaa\xe6\xbc\xa2");
	CHECK(vt->alt[0]->wrap == 9 && vt->alt[0]->tail == 1);
	CHECK(vt_resize(vt, 20, 4));
	CHECK(vt->alt[0]->wrap == 0 && vt->alt[0]->tail == COL_DEFAULT_BG);
	vt_free(vt);

	/* I2, I3 and I8 (fuzz_broken()) after every piece of output and every
	 * resize, for streams of text, wide glyphs, colours, erases, shifts,
	 * cursor addresses, rows that move, scroll regions, both screens and a
	 * reset. */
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
	for (long round = 0; round < 4000 && !failures; round++) {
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
				if (vt->keep_cur && !(vt->mode & MODE_ALTSCREEN))
					why = "the cursor's place kept past output (K3)";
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
			fprintf(stderr, "%s:%d: FAIL: joins, round %ld: %s\n", __FILE__, __LINE__, round, why);
		}
		vt_free(vt);
	}
	/* and the streams had what the rules are about */
	CHECK(short_joins > 1000 && glyph_joins > 1000 && cleared > 500);
	if (getenv("VT_TEST_STATS"))
		fprintf(stderr, "joins: %ld short, %ld before a glyph, %ld times fewer\n", short_joins,
			glyph_joins, cleared);
}


/* Rows that move (RESIZE.md J5, J1): a row goes on only in the row
 * that followed it before. Each case is a line of two rows at ten columns,
 * "abcdefghij" and "KLM", some rows around it, and what moves them: whether
 * the first still goes on, and the row it is in then. */
static void test_rows_move(void)
{
	struct vt *vt;
	static const struct { const char *seq; int y, wraps; } move[] = {
		/* written at rows 2 and 3 of six, "xyz" below */
		{ "", 1, 10 },
		{ "\033[3;1H\033[M", 1, 0 },             /* DL takes KLM: xyz is no part of it */
		{ "\033[3;1H\033[L", 1, 0 },             /* IL between the two */
		{ "\033[2;1H\033[L", 2, 10 },            /* above both: they move as one */
		{ "\033[1;1H\033[M", 0, 10 },
		{ "\033[1;1H\033[4L", 5, 0 },            /* KLM falls off the screen */
		{ "\033[T", 2, 10 },                     /* SD */
		{ "\033[4T", 5, 0 },
		{ "\033[S", 0, 10 },                     /* SU */
		{ "\033[H\033M", 2, 10 },                /* RI at the top */
		{ "\033[6;1H\n", 0, 10 },                /* LF at the bottom */
		/* a region that takes in both: they roll as one */
		{ "\033[1;5r\033[5;1H\n", 0, 10 },
		{ "\033[2;5r\033[2;1H\033M", 2, 10 },
		{ "\033[1;3r\033[S", 0, 10 },
		/* one that begins with KLM pushes it out */
		{ "\033[3;5r\033[5;1H\n", 1, 0 },
		{ "\033[3;5r\033[S", 1, 0 },
		{ "\033[3;5r\033[3;1H\033M", 1, 0 },     /* or away from its row */
		{ "\033[3;5r\033[T", 1, 0 },
		/* one that ends with the first row: KLM stays below it */
		{ "\033[1;2r\033[2;1H\n", 0, 0 },
		{ "\033[1;2r\033[S", 0, 0 },
		{ "\033[1;2r\033[1;1H\033[M", 0, 0 },
		{ "\033[1;2r\033[2;1H\033D", 0, 0 },    /* IND and NEL as LF */
		{ "\033[1;2r\033[2;1H\033E", 0, 0 },
		/* one of just the two: SD takes KLM, and xyz is what follows */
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

	/* and in another width they are what they were: one line, or two */
	vt = mk(10, 4, 10);
	w(vt, "abcdefghijKLM\r\nxyz\033[2;1H\033[M");
	CHECK(vt_resize(vt, 20, 4));
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 1), "xyz");
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[2;4rabcdefghijKLM\r\nxyz\033[4;1H\n");
	CHECK(vt_resize(vt, 20, 4));
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 1), "xyz");
	vt_free(vt);
	vt = mk(10, 4, 10);
	w(vt, "\033[1;3r\033[2;1HabcdefghijKLM\n");
	CHECK(vt_resize(vt, 20, 4));
	CHECK_STR(row(vt, 0), "abcdefghijKLM");
	vt_free(vt);
	/* a region below the first row, with the line in it */
	vt = mk(10, 6, 10);
	w(vt, "top\033[2;6r\033[3;1HabcdefghijKLM\033[6;1H\n");
	CHECK_STR(row(vt, 1), "abcdefghij");
	CHECK(vt->pri[1]->wrap == 10 && vt->pri[0]->wrap == 0);
	vt_free(vt);

	/* The history's newest line is the row before the first: rows that roll
	 * into it follow it as before, a new first row does not. */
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
	/* not from behind the alternate screen */
	vt = mk(10, 2, 5);
	w(vt, "abcdefghijKLM\r\nx\033[?47h\033[T");
	CHECK(vt_abs_wraps(vt, vt_abs_first(vt)) == 10);
	vt_free(vt);

	/* The row put() has just wrapped keeps its join where that scrolls: the
	 * line goes on in the new row, in a region as at the bottom of the
	 * screen, with a wide glyph that did not fit as well, and from the row
	 * that rolls into the history. */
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
	/* LF there is not put(): the row above the new one ends its line. It had
	 * its join from when the row below the region was the next. */
	vt = mk(10, 4, 5);
	w(vt, "\033[2;1HabcdefghijKLM\033[1;2r\033[2;1H\n");
	CHECK_STR(row(vt, 0), "abcdefghij");
	CHECK_STR(row(vt, 2), "KLM");
	CHECK(vt->pri[0]->wrap == 0);
	vt_free(vt);

	/* J1. Below a scroll region the cursor stays in the last row of the
	 * screen, and the character goes over the row's first cell: the row
	 * goes on nowhere. One row higher there is a next row. */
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


/* a row of the main screen, shown or not */
static const char *pri_row(struct vt *vt, int r)
{
	struct row **shown = vt->line;
	vt->line = vt->pri;
	const char *s = row(vt, r);
	vt->line = shown;
	return s;
}

/* Another height alone shows the rows another width would (RESIZE.md 2.6,
 * K5): the end of the text stays on the screen in a shorter
 * window, rows go into the history from the top as far as the cursor's row
 * stays, and what is below the screen then is lost. Each case is rows "r1"
 * to "r5" of six, the cursor's row, the new height: the first row shown, how
 * many went into the history, and the cursor's row then. */
static void test_height(void)
{
	struct vt *vt, *b2;
	static const struct { int cy, rows; const char *first; int hist, y; } h[] = {
		{ 1, 3, "r2", 1, 0 },    /* the end does not fit: the cursor's row is the first */
		{ 4, 3, "r3", 2, 2 },    /* the cursor in the last row of text: as it was */
		{ 2, 3, "r3", 2, 0 },
		{ 3, 3, "r3", 2, 1 },    /* the end fits before the cursor is the first */
		{ 0, 3, "r1", 0, 0 },    /* nothing above the cursor to give */
		{ 0, 5, "r1", 0, 0 },    /* the end fits */
		{ 1, 4, "r2", 1, 0 },
		{ 2, 4, "r2", 1, 1 },
		{ 5, 3, "r4", 3, 2 },    /* the cursor below the text is the end */
		{ 5, 1, "", 5, 0 },
		{ 1, 1, "r2", 1, 0 },
		{ 1, 9, "r1", 0, 1 },    /* taller: nothing to take back */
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
	/* shorter and taller again: one row is lost where two were */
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
	/* A taller window takes as many rows back from the history as it grew
	 * (V3, K5), above a screen that is not full too: here one that was
	 * cleared, and the rows from before are over its text again. */
	vt = mk(10, 4, 10);
	w(vt, "l1\r\nl2\r\nl3\r\nl4\r\nl5\r\nl6\033[H\033[2Jx");
	CHECK(vt->hist_count == 2 && vt->c.y == 0);
	CHECK(vt_resize(vt, 10, 6));
	CHECK(vt->hist_count == 0 && vt->c.y == 2);
	CHECK_STR(row(vt, 0), "l1");
	CHECK_STR(row(vt, 1), "l2");
	CHECK_STR(row(vt, 2), "x");
	vt_free(vt);
	/* a row erased in a colour is an end as text is, and so is a row a
	 * line goes on from */
	vt = mk(10, 6, 10);
	w(vt, "r1\r\nr2\033[5;1H\033[41m\033[K\033[m\033[3;1H");
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 2 && vt->c.y == 0);
	CHECK(vt->pri[2]->tail == 1);
	vt_free(vt);
	vt = mk(10, 6, 10);
	w(vt, "r1\r\nr2\033[4;1Habcdefghijk\r\033[K\033[2;1H");
	CHECK(vt->pri[3]->wrap == 10);
	CHECK(vt_resize(vt, 10, 3) && vt->hist_count == 1 && vt->c.y == 0);
	CHECK_STR(row(vt, 2), "abcdefghij");
	/* and the row it went on into is below the screen: the line ends */
	CHECK(vt->pri[2]->wrap == 0);
	vt_free(vt);
	/* the same rows as with another width at once, which went this way before */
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
				char ra[16]; /* row() has one buffer */
				snprintf(ra, sizeof ra, "%s", row(a, r));
				same = !strcmp(ra, row(b, r));
			}
			CHECK(same);
			vt_free(a);
			vt_free(b);
		}
	}
	/* The end of the text is the row a line ends in, an empty one too (L3,
	 * C1): a row above whose line goes on into an emptied row keeps it in a
	 * shorter window, as another width does, and taller again it is the
	 * screen it was. Taken as the row with text, the empty row went below
	 * the screen and the line ended there. */
	vt = mk(10, 5, 100);
	b2 = mk(10, 5, 100);
	w(vt, "1\r\n2\r\n3\r\nabcdefghijk\r\033[K\033[3H");
	w(b2, "1\r\n2\r\n3\r\nabcdefghijk\r\033[K\033[3H");
	CHECK(vt->pri[3]->wrap == 10);
	CHECK(vt_resize(vt, 10, 3));
	CHECK_STR(row(vt, 0), "3");
	CHECK_STR(row(vt, 1), "abcdefghij");
	CHECK(vt->pri[1]->wrap == 10 && vt->c.y == 0);
	CHECK(vt_resize(vt, 10, 5));
	CHECK(!same_state(vt, b2, 0));
	vt_free(vt);
	vt_free(b2);
}

/* A saved cursor that was never set is none (RESIZE.md S6,
 * C5): DECRC goes home at any size, and no resize carries the home
 * position along with the text as if a program had saved it there. */
/* A screen after Ctrl-L: old rows in the history, the screen cleared, a
 * command, lines of output that take two rows each at half the width, and a
 * prompt. Not full: the text ends above the last row. */
static struct vt *ctrl_l_screen(const char *prompt)
{
	struct vt *vt = mk(20, 8, 100);
	for (int i = 1; i <= 12; i++) {
		char b[32];
		snprintf(b, sizeof b, "old %d\r\n", i);
		w(vt, b);
	}
	w(vt, "$ \033[H\033[2J");
	w(vt, prompt);
	w(vt, "ls\r\nfile one two three\r\nfile four five six\r\n"
	      "file seven and eight\r\nfile nine and ten\r\n");
	w(vt, prompt);
	return vt;
}

/* A row's cells start on 16 bytes, in every row of both screens and after a
 * resize: 12 bytes in, the 8-byte stores of fill_row() and put() went across
 * a cache line for every fourth cell. */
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

/* The places a resize keeps for the next one (RESIZE.md 2.9, K1 to K6) */
static void test_places(void)
{
	struct vt *vt, *b;

	/* K2: a cursor behind the end of its line, which a narrower window has
	 * in its last column (C3), is back in its column in a wider one: from
	 * one width or from two, and in any window wide enough */
	vt = mk(20, 2, 10);
	w(vt, "ab\033[1;18H");
	CHECK(vt_resize(vt, 12, 2));
	CHECK(vt->c.x == 11 && vt->c.y == 0);
	CHECK(vt_resize(vt, 5, 2));
	CHECK(vt->c.x == 4 && vt->c.y == 0);
	CHECK(vt_resize(vt, 30, 2));
	CHECK(vt->c.x == 17 && vt->c.y == 0 && !vt->c.wrapnext);
	CHECK(vt_resize(vt, 15, 2));
	CHECK(vt->c.x == 14);
	/* a resize to the size it has is none (A4), and takes no place away */
	CHECK(vt_resize(vt, 15, 2));
	CHECK(vt_resize(vt, 20, 2));
	CHECK(vt->c.x == 17 && vt->c.y == 0);
	CHECK(vt->pri[0]->used == 2 && vt->pri[1]->used == 0 && vt->hist_count == 0);
	vt_free(vt);

	/* K3: until the program writes. It has seen the narrow window and goes
	 * on from the column it found the cursor in; a bell is enough. */
	vt = mk(20, 2, 10);
	w(vt, "ab\033[1;18H");
	CHECK(vt_resize(vt, 12, 2));
	CHECK(vt->keep_cur);
	w(vt, "\a");
	CHECK(!vt->keep_cur);
	CHECK(vt_resize(vt, 20, 2));
	CHECK(vt->c.x == 11);
	vt_write(vt, "", 0); /* nothing written is no write */
	CHECK(vt->keep_cur);
	vt_free(vt);

	/* K3: what a full-screen program draws is not on the main screen. It
	 * draws after every change of size, and the place it left behind is
	 * back all the same; so is the cursor 1049 saved and brings back. */
	vt = mk(20, 2, 10);
	w(vt, "ab\033[1;18H\033[?1049h\033[H\033[2Jtext");
	CHECK(vt_resize(vt, 12, 2));
	CHECK(vt->pri_x == 11 && vt->saved_pri.x == 11);
	w(vt, "\033[H\033[2Jtext\033[2;1H-- 12 --\033[H");
	CHECK(vt_resize(vt, 20, 2));
	CHECK(vt->pri_x == 17 && vt->pri_y == 0);
	CHECK(vt->saved_pri.x == 17 && vt->saved_pri.y == 0);
	w(vt, "\033[H\033[2Jtext\033[?1049l");
	CHECK(vt->c.x == 17 && vt->c.y == 0);
	vt_free(vt);
	/* The cursor 1049 saved keeps its wrap behind the alternate screen also
	 * while the program there has autowrap off, as S7 does (X2): back on
	 * the main screen, the next character goes to a new row. */
	vt = mk(18, 8, 10);
	w(vt, "\033[40G\033Mq\033[?1049h\033[?7l");
	CHECK(vt_resize(vt, 16, 8) && vt_resize(vt, 27, 8) && vt_resize(vt, 18, 8));
	CHECK(vt->saved_pri.x == 17 && vt->saved_pri.y == 0 && vt->saved_pri.wrapnext);
	w(vt, "\033[?7h\033[?1049lr");
	CHECK_STR(row(vt, 0), "                 q");
	CHECK_STR(row(vt, 1), "r");
	vt_free(vt);
	/* Only there: on the main screen without autowrap a cursor DECSC saved
	 * right behind a full row waits for no wrap, as C3 has it. */
	vt = mk(10, 3, 10);
	w(vt, "abcdefghij\0337\033[?7l\033[3;1H");
	CHECK(vt->saved_pri.wrapnext);
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->saved_pri.x == 4 && !vt->saved_pri.wrapnext);
	vt_free(vt);
	/* Leaving it ends them: after 47 the cursor is the alternate screen's
	 * (X2), in the column that one had it in, and stays there. */
	vt = mk(20, 2, 10);
	w(vt, "ab\033[1;18H\033[?47h");
	CHECK(vt_resize(vt, 12, 2));
	w(vt, "\033[?47l");
	CHECK(vt->c.x == 11 && !vt->keep_cur);
	CHECK(vt_resize(vt, 20, 2));
	CHECK(vt->c.x == 11);
	vt_free(vt);

	/* K2: the saved cursor, behind the end of its line */
	vt = mk(20, 3, 10);
	w(vt, "ab\033[1;18H\0337\r");
	CHECK(vt_resize(vt, 12, 3));
	CHECK(vt->saved_pri.x == 11 && vt->saved_pri.y == 0);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->saved_pri.x == 17 && vt->saved_pri.y == 0);
	vt_free(vt);
	/* and with its row above the screen: in the first row meanwhile, and
	 * back in its own. From the first row it came back as the place of the
	 * text that row then had. */
	vt = mk(10, 3, 10);
	w(vt, "\0337abcdefghi\r\nxxxxxxxxx\r\nyyyyyyyyy");
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->hist_count == 3 && vt->saved_pri.x == 0 && vt->saved_pri.y == 0);
	CHECK_STR(row(vt, 0), "xxxx");
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->hist_count == 0 && vt->saved_pri.x == 0 && vt->saved_pri.y == 0);
	CHECK_STR(row(vt, 0), "abcdefghi");
	vt_free(vt);
	/* Its row gone off the far end of the history: the row is no more, and
	 * the nearest row stands for it, as the state shows it. */
	vt = mk(10, 3, 1);
	w(vt, "\0337abcdefghi\r\nxxxxxxxxx\r\nyyyyyyyyy");
	CHECK(vt_resize(vt, 5, 3));
	CHECK(vt->hist_count == 1 && vt->saved_pri.x == 0 && vt->saved_pri.y == 0);
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt->hist_count == 0 && vt->saved_pri.x == 5 && vt->saved_pri.y == 0);
	CHECK_STR(row(vt, 0), "xxxxxxxxx");
	vt_free(vt);

	/* K2: where the screen started. After Ctrl-L the text ends above the
	 * last row; a narrower window fills the screen, and from there a wider
	 * one took rows back from the history to keep the end in the last row
	 * (V2): rows from before the Ctrl-L, above the prompt. Now the screen
	 * is the one a terminal has that was not resized. */
	vt = ctrl_l_screen("$ ");
	b = ctrl_l_screen("$ ");
	CHECK(vt->hist_count == 5 && vt->c.y == 5);
	CHECK(vt_resize(vt, 10, 8));
	CHECK(vt->hist_count == 7 && vt->c.y == 7);
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->hist_count == 5 && vt->c.y == 5);
	CHECK(!same_state(vt, b, 0));
	vt_free(vt);
	vt_free(b);

	/* The screen started in the middle of a line whose first rows are in the
	 * history. A wider window has the line in one row and shows all of it
	 * (V1 takes the row that holds the cell); from there the screen began
	 * with the line. The cell is kept with the row, through another height
	 * too, and one step is as two. */
	static const char midline[] = "abcdefghijklmnopqrstuvwxy\r\nx\r\ny\r\n\033[2A\033[J$ ";
	vt = mk(10, 4, 10);
	b = mk(10, 4, 10);
	w(vt, midline);
	w(b, midline);
	CHECK(vt->hist_count == 2 && vt->c.y == 1);
	CHECK_STR(row(vt, 0), "uvwxy");
	CHECK(vt_resize(vt, 30, 4));
	CHECK(vt->hist_count == 0 && vt->c.y == 1 && vt->kept_tx == 20);
	CHECK_STR(row(vt, 0), "abcdefghijklmnopqrstuvwxy");
	CHECK(vt_resize(vt, 10, 4));
	CHECK(!same_state(vt, b, 0));
	CHECK(vt_resize(vt, 30, 4));
	CHECK(vt_resize(vt, 30, 2));
	CHECK(vt->kept_tx == 20);
	CHECK(vt_resize(vt, 10, 4));
	CHECK(!same_state(vt, b, 0));
	CHECK(vt_resize(b, 30, 2));
	CHECK(vt_resize(vt, 30, 4));
	CHECK(vt_resize(vt, 30, 2));
	CHECK(!same_state(vt, b, 0));
	vt_free(vt);
	vt_free(b);

	/* The same with a shell at the prompt, which writes after every change
	 * of size: that ends the cursor's place (K3) and not the screen's start,
	 * as nothing scrolled and the text ends where it did (K4).
	 * bash 5.2.21, as recorded at a pty: CR, EL, CR and the last line of
	 * its prompt. zsh 5.9, as the reviewer recorded it: two CR, three SGR,
	 * ED 0 and the prompt, CUU before them where the prompt has two lines;
	 * which SGR they are is made up here, they move nothing. */
	static const struct { const char *prompt, *redraw; } shell[] = {
		{ "$ ", "\r\033[K\r$ " },
		{ "~/mwt (m)\r\n$ ", "\r\033[K\r$ " },
		{ "$ ", "\r\r\033[0m\033[27m\033[24m\033[J$ " },
		{ "~/mwt (m)\r\n$ ", "\033[A\r\r\033[0m\033[27m\033[24m\033[J~/mwt (m)\r\n$ " },
	};
	for (size_t i = 0; i < sizeof shell / sizeof *shell; i++) {
		vt = ctrl_l_screen(shell[i].prompt);
		b = ctrl_l_screen(shell[i].prompt);
		int hist = vt->hist_count;
		CHECK(vt_resize(vt, 10, 8));
		CHECK(vt->hist_count > hist && vt->c.y == 7);
		w(vt, shell[i].redraw);
		CHECK(!vt->keep_cur && vt->keep_view);
		CHECK(vt_resize(vt, 20, 8));
		w(vt, shell[i].redraw);
		const char *why = same_state(vt, b, 0);
		checks++;
		if (why) {
			failures++;
			fprintf(stderr, "%s:%d: FAIL: shell %zu: %s\n", __FILE__, __LINE__, i, why);
		}
		vt_free(vt);
		vt_free(b);
	}
	/* Where it does not hold (CAVEATS): a command line typed and not yet
	 * entered that takes two rows in the narrower window. bash writes it
	 * again from the cursor's row, in the last row of the screen, and the
	 * screen scrolls: its start is no row of it any more (K4), and the
	 * wider window takes rows back as it did before there were places. */
	vt = ctrl_l_screen("$ ");
	w(vt, "echo some words");
	CHECK(vt->hist_count == 5 && vt->c.y == 5);
	CHECK(vt_resize(vt, 10, 8));
	w(vt, "\r\033[K\r$ echo some words");
	CHECK(!vt->keep_view);
	CHECK(vt_resize(vt, 20, 8));
	w(vt, "\r\033[K\r\033[A\033[K\r$ echo some words");
	CHECK(vt->hist_count == 4 && vt->c.y == 6 && vt->c.x == 17);
	CHECK_STR(row(vt, 0), "old 5");
	CHECK_STR(row(vt, 6), "$ echo some words");
	vt_free(vt);

	/* K4: rows that scroll end it. A line more at the bottom of the narrow
	 * screen, and the wider one keeps its end in the last row (V2). */
	vt = ctrl_l_screen("$ ");
	CHECK(vt_resize(vt, 10, 8));
	w(vt, "\r\n");
	CHECK(!vt->keep_view);
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->hist_count == 4 && vt->c.y == 7);
	CHECK_STR(row(vt, 0), "old 5");
	vt_free(vt);
	/* rows that scroll down, too: the text still ends in the last row */
	vt = ctrl_l_screen("$ ");
	CHECK(vt_resize(vt, 10, 8));
	w(vt, "\033[T");
	CHECK(!vt->keep_view && vt->c.y == 7);
	CHECK_STR(row(vt, 7), "and ten");
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->hist_count == 4 && vt->c.y == 7 && vt->c.x == 12);
	CHECK_STR(row(vt, 0), "old 5");
	CHECK_STR(row(vt, 7), "file nine and ten");
	vt_free(vt);
	/* Not those of the alternate screen: the main screen behind a program
	 * that scrolls its own comes back as it was. */
	vt = ctrl_l_screen("$ ");
	b = ctrl_l_screen("$ ");
	w(vt, "\033[?1049h");
	w(b, "\033[?1049h");
	CHECK(vt_resize(vt, 10, 8));
	w(vt, "\033[8;1H\r\n\r\n\033[T\033M\033[H\033M\033[2S");
	CHECK(vt->keep_view && vt->keep_cur);
	CHECK(vt_resize(vt, 20, 8));
	w(vt, "\033[?1049l");
	w(b, "\033[?1049l");
	CHECK(!same_state(vt, b, 0));
	vt_free(vt);
	vt_free(b);

	/* K4: a screen whose text ends in another row is another screen. A full
	 * one, wider, cleared there by Ctrl-L: back in the narrower window it
	 * stays cleared. With "it was full" kept from before, the rows of the
	 * history came back above the prompt. */
	vt = mk(20, 8, 100);
	for (int i = 1; i <= 12; i++)
		w(vt, "a line of old text here\r\n");
	w(vt, "$ ");
	CHECK(vt_resize(vt, 30, 8));
	w(vt, "\r\033[K\r$ ");
	w(vt, "\033[H\033[2J$ ");
	CHECK(vt->keep_view); /* until the next resize looks */
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->c.y == 0 && vt->c.x == 2);
	CHECK_STR(row(vt, 0), "$");
	for (int r = 1; r < 8; r++)
		CHECK_STR(row(vt, r), "");
	vt_free(vt);
	/* and vt_reset() ends both */
	vt = mk(20, 8, 100);
	for (int i = 1; i <= 12; i++)
		w(vt, "a line of old text here\r\n");
	w(vt, "$ \033[1;18H");
	CHECK(vt_resize(vt, 30, 8));
	CHECK(vt->keep_view && vt->keep_cur && vt->kept_cx > 0);
	vt_reset(vt);
	CHECK(!vt->keep_view && !vt->keep_cur && vt->c.x == 0 && vt->c.y == 0);
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->c.x == 0 && vt->c.y == 0);
	vt_free(vt);

	/* The start of the screen was in the history, and the history is
	 * cleared (ED 3): the oldest row there is stands for it. */
	vt = ctrl_l_screen("$ ");
	CHECK(vt_resize(vt, 10, 8));
	CHECK(vt->hist_count == 7 && vt->kept_top == -2);
	w(vt, "\033[3J");
	CHECK(vt->hist_count == 0);
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->hist_count == 0 && vt->c.y == 4);
	CHECK_STR(row(vt, 0), "wo three");
	vt_free(vt);

	/* Another height alone keeps the places and reads them (K5). The
	 * screen after Ctrl-L in a window half as high and back: a taller
	 * window took as many rows from the history as it grew (V3), and they
	 * were the rows from before the Ctrl-L. */
	vt = ctrl_l_screen("$ ");
	b = ctrl_l_screen("$ ");
	CHECK(vt_resize(vt, 20, 4));
	CHECK(vt->hist_count == 7 && vt->c.y == 3);
	CHECK(vt_resize(vt, 20, 8));
	CHECK(vt->hist_count == 5 && vt->c.y == 5);
	CHECK(!same_state(vt, b, 0));
	/* width, height, height, width, as a tiling window manager does it */
	CHECK(vt_resize(vt, 10, 8));
	CHECK(vt_resize(vt, 10, 3));
	CHECK(vt_resize(vt, 10, 12));
	CHECK(vt_resize(vt, 20, 12));
	CHECK(vt_resize(vt, 20, 8));
	CHECK(!same_state(vt, b, 0));
	vt_free(vt);
	vt_free(b);
	/* One step is as two (A1), where the first is a shorter window: the
	 * narrower one after it is as tall as the screen was, and takes no row
	 * back for the rows it has more than the shorter one (V3 is by the
	 * height of the screen the resizes came from). */
	vt = ctrl_l_screen("$ ");
	b = ctrl_l_screen("$ ");
	CHECK(vt_resize(vt, 20, 4));
	CHECK(vt_resize(vt, 10, 8));
	CHECK(vt_resize(b, 10, 8));
	CHECK(!same_state(vt, b, 0));
	CHECK(vt->hist_count == 7 && vt->c.y == 7);
	vt_free(vt);
	vt_free(b);
	/* A full screen, wider: rows came back from the history, and the row
	 * the screen started in is no longer its first. Taller from there, the
	 * end of the text is in the last row still (V2), as in one step. */
	vt = mk(20, 6, 100);
	b = mk(20, 6, 100);
	for (int i = 0; i < 9; i++) {
		w(vt, "a line of thirty characters...\r\n");
		w(b, "a line of thirty characters...\r\n");
	}
	CHECK(vt_resize(vt, 40, 6));
	CHECK(vt->kept_top == 2 && vt->kept_full && vt->c.y == 5);
	CHECK(vt_resize(vt, 40, 9));
	CHECK(vt_resize(b, 40, 9));
	CHECK(vt->c.y == 8 && vt->hist_count == 1);
	CHECK(!same_state(vt, b, 0));
	vt_free(vt);
	vt_free(b);
	/* the cursors' columns through a change of the height */
	vt = mk(20, 6, 10);
	w(vt, "ab\033[1;16H\0337\033[1;18H");
	CHECK(vt_resize(vt, 12, 6));
	CHECK(vt_resize(vt, 12, 3));
	CHECK(vt->c.x == 11 && vt->saved_pri.x == 11 && vt->keep_cur);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->c.x == 17 && vt->c.y == 0);
	CHECK(vt->saved_pri.x == 15 && vt->saved_pri.y == 0);
	vt_free(vt);
	/* The saved cursor below a shorter window: in its last row, and there it
	 * stays in a taller one, as with another width: the rows below the
	 * screen are gone, and the last row stands for its own (RESIZE.md K2,
	 * K6), where this once came back to row 5. */
	vt = mk(20, 6, 10);
	w(vt, "ab\033[6;18H\0337\033[H");
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt->saved_pri.x == 17 && vt->saved_pri.y == 2);
	CHECK(vt_resize(vt, 20, 6));
	CHECK(vt->saved_pri.x == 17 && vt->saved_pri.y == 2);
	CHECK(vt_resize(vt, 20, 3));
	CHECK(vt_resize(vt, 12, 3));
	CHECK(vt->saved_pri.x == 11 && vt->saved_pri.y == 2);
	CHECK(vt_resize(vt, 20, 6));
	CHECK(vt->saved_pri.x == 17 && vt->saved_pri.y == 2);
	vt_free(vt);

	/* A resize that runs out of memory keeps the places as they were, and
	 * the next one starts from them (A6). */
	int fails = 0;
	for (long n = 0;; n++) {
		vt = mk(20, 3, 10);
		w(vt, "ab\033[1;18H");
		CHECK(vt_resize(vt, 12, 3));
		injected = false;
		countdown = n;
		bool ok = vt_resize(vt, 9, 2);
		countdown = -1;
		fails += !ok;
		CHECK(vt->keep_cur && vt->kept_cx == 17 && vt->c.x == (ok ? 8 : 11));
		CHECK(vt_resize(vt, 20, 3));
		CHECK(vt->c.x == 17 && vt->c.y == 0);
		vt_free(vt);
		if (!injected)
			break;
	}
	CHECK(fails > 3);

	/* A1 for plain output: through one to four other sizes and back, with
	 * nothing written on the way, the state is the one of a terminal that
	 * was not resized. Nothing is cut there: the cursor is in the last row
	 * of the text, the history holds every row, and no window has one
	 * column, where a wide glyph is not placed. In half of the rounds the
	 * cursor is behind the end of its line, by a tab, a line feed alone or
	 * a move to the right. */
	int bad = 0, shown = 0, clamped = 0, pushed = 0, heights = 0;
	for (int round = 0; round < 3000; round++) {
		char s[4096];
		static const char *const behind[] = { "\t", "\n", "\033[7C", "\033[30C" };
		size_t n = plain_stream(s, round);
		if (fuzz_rand() % 2)
			n += (size_t)sprintf(s + n, "%s", behind[fuzz_rand() % 4]);
		int w0 = 2 + (int)(fuzz_rand() % 40), r0 = 1 + (int)(fuzz_rand() % 12);
		struct vt *a = mk(w0, r0, 4096);
		b = mk(w0, r0, 4096);
		vt_write(a, s, n);
		vt_write(b, s, n);
		char way[80] = "";
		int cols = w0, hist = a->hist_count;
		for (int k = 1 + (int)(fuzz_rand() % 4); k > 0; k--) {
			int w1 = fuzz_rand() % 3 ? 2 + (int)(fuzz_rand() % 40) : cols;
			int r1 = 1 + (int)(fuzz_rand() % 12);
			heights += w1 == cols && r1 != a->rows;
			cols = w1;
			snprintf(way + strlen(way), sizeof way - strlen(way), " %dx%d", w1, r1);
			if (!vt_resize(a, w1, r1))
				bad++;
			clamped += a->kept_cx > a->c.x + a->c.wrapnext;
			pushed += a->hist_count > hist;
		}
		const char *why = vt_resize(a, w0, r0) ? same_state(a, b, 0) : "no memory";
		if (why) {
			bad++;
			if (shown++ < 5)
				fprintf(stderr, "plain round trip %d: %dx%d by%s: %s\n", round, w0, r0,
					way, why);
		}
		vt_free(a);
		vt_free(b);
	}
	CHECK(bad == 0);
	/* and on the way the cursor was stopped by a last column, rows went into
	 * the history, and the height changed alone */
	CHECK(clamped > 300 && pushed > 1000 && heights > 1000);
}

static void test_saved_none(void)
{
	struct vt *vt;
	static const char *const lines = "1\r\n2\r\n3\r\n4\r\n5\r\n6";

	/* another width: the text of the first row moves, the place does not */
	static const struct { const char *seq; bool saved; } set[] = {
		{ "", false },
		{ "\0337", true },                       /* DECSC */
		{ "\033[s", true },                      /* SCOSC */
		{ "\033[?1048h", true },
		{ "\033[?1049h\033[?1049l", true },
		{ "\033[?47h\033[?47l", false },         /* saves none */
		{ "\0337\033c", false },                 /* RIS */
		{ "\0337\033[!p", false },               /* DECSTR */
		{ "\0337\033[?47h\033[!p\033[?47l", true }, /* DECSTR on the other screen: its own */
		{ "\033[?47h\0337\033[?47l", false },    /* DECSC there: that screen's */
	};
	for (size_t i = 0; i < sizeof set / sizeof *set; i++) {
		for (int height = 0; height < 2; height++) {
			vt = mk(10, 3, 10);
			w(vt, "top\r\n");
			w(vt, set[i].seq);                   /* in the second row, if it saves */
			w(vt, lines);                        /* scrolls: four rows in the history */
			bool ok = vt->pri_saved == set[i].saved && vt->saved_pri.y == set[i].saved;
			ok = ok && (height ? vt_resize(vt, 10, 8) : vt_resize(vt, 20, 3));
			/* A place that was saved goes with the text in its row: four
			 * rows down with the history back in a taller window. None
			 * is the first row at any size. */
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
	/* as a terminal of that size given the same bytes has it */
	for (int cols = 4; cols < 30; cols += 5) {
		struct vt *a = mk(10, 3, 10), *b = mk(cols, 5, 10);
		w(a, lines);
		w(b, lines);
		CHECK(vt_resize(a, cols, 5));
		w(a, "\0338x");
		w(b, "\0338x");
		CHECK(a->c.x == b->c.x && a->c.y == b->c.y && a->c.y == 0);
		char ra[32]; /* row() has one buffer */
		snprintf(ra, sizeof ra, "%s", row(a, 0));
		CHECK_STR(ra, row(b, 0));
		vt_free(a);
		vt_free(b);
	}
	/* None saved after DECSTR is home with no wrap pending, at any size:
	 * DECRC and a character write the first cell, as at the new size (C5) */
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


/* A resize in the alternate screen keeps each screen's cursor line, and the
 * primary's lines above go to the history; a view scrolled back comes down. */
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
	/* scrolled back: the view is the live screen again after a resize */
	vt_scroll_view(vt, 2);
	CHECK(vt->view == 2);
	vt_resize(vt, 8, 3);
	CHECK(vt->view == 0);
	CHECK_STR(row(vt, 2), "5");
	vt_free(vt);
}

/* SGR 22 ends dim too, 4:0 ends the underline and 4:3 starts one, blinking (5
 * and 25) changes nothing, and sub-parameters of what mwt does not know are
 * skipped, not read as the next parameters. */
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

/* CNL and CPL stop at the scroll region from inside it; mode 1048 saves and
 * restores the cursor; DECRQM tells origin mode (6). */
static void test_cnl_cpl_1048_decom(void)
{
	struct vt *vt = mk(10, 8, 0);
	w(vt, "\033[3;6r\033[4;5H\033[9E");
	CHECK(vt->c.y == 5 && vt->c.x == 0);
	w(vt, "\033[4;5H\033[9F");
	CHECK(vt->c.y == 2 && vt->c.x == 0);
	/* outside the region: the screen's edge */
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

/* Lines out of range: none, and no length, below the oldest in the history and
 * past the last of the screen. */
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
	/* vt_new: any one allocation failing gives NULL and leaks nothing (VT34) */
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
	/* vt_resize: a failure leaves the terminal as it was, and it goes on */
	int fails = 0;
	for (long n = 0;; n++) {
		struct vt *vt = mk(10, 4, 10);
		w(vt, "1\r\n2\r\n3\r\nabc");
		injected = false;
		countdown = n;
		bool ok = vt_resize(vt, 30, 2);
		countdown = -1;
		if (ok) { /* only with nothing failed (A6) */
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
	/* A shorter window alone, rows into the history, one a line that goes
	 * on: a failure leaves the state as it was, success is the state of a
	 * resize that had the memory (A6). The history's cells too: they were
	 * allocated after the point from which nothing could fail. */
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
			const char *why = ok ? same_state(vt, want, 0) : same_state(vt, was, 0);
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
	/* the same behind the alternate screen: the main screen's row and its
	 * saved cursor are as they were */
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
	/* the same for a taller one: the history keeps its lines when it fails */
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
	/* and for another width, where the history is made anew as well: every
	 * row of it and of the screen, and the terminal is as it was */
	fails = 0;
	for (long n = 0;; n++) {
		struct vt *vt = mk(10, 2, 10);
		w(vt, "0123456789abcdefghijKLM\r\nxy");
		injected = false;
		countdown = n;
		bool ok = vt_resize(vt, 5, 3);
		countdown = -1;
		if (ok) {
			CHECK(!injected && vt->cols == 5 && vt->rows == 3 && vt->hist_count == 3);
			CHECK(vt->c.x == 2 && vt->c.y == 2 && vt->scrolled == 3);
			CHECK_STR(hist_line(vt, 3), "01234");
			CHECK_STR(row(vt, 0), "fghij");
			CHECK_STR(row(vt, 2), "xy");
		} else {
			fails++;
			CHECK(vt->cols == 10 && vt->rows == 2 && vt->hist_count == 2 && vt->scrolled == 2);
			CHECK(vt->c.x == 2 && vt->c.y == 1);
			CHECK_STR(hist_line(vt, 2), "0123456789");
			CHECK(vt_abs_wraps(vt, 0) == 10 && vt_abs_wraps(vt, 1) == 10);
			CHECK_STR(row(vt, 0), "KLM");
			CHECK_STR(row(vt, 1), "xy");
			w(vt, "\r\nmore");
			CHECK_STR(row(vt, 1), "more");
			CHECK(vt->hist_count == 3);
		}
		vt_free(vt);
		if (!injected)
			break;
	}
	CHECK(fails > 5);
	/* a history line that cannot be kept goes in empty: it scrolled off all the
	 * same, so the numbers of the lines after it stay */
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
	/* and one that wrapped does not go on: it has no cells before a wrap */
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
	/* sizes are clamped, the largest grid still works */
	struct vt *vt = mk(INT_MAX, INT_MAX, 0);
	CHECK(vt && vt->cols == VT_MAX_COLS && vt->rows == VT_MAX_ROWS);
	w(vt, "\033[2048;4096Hz");
	CHECK(vt->pri[VT_MAX_ROWS - 1]->c[VT_MAX_COLS - 1].cp == 'z');
	CHECK(vt_resize(vt, -5, INT_MIN) && vt->cols == 1 && vt->rows == 1);
	vt_free(vt);
}

/* A region from the first row of the main screen that scrolls into the
 * history: the lines below it count on, and the callback says from which line
 * and by how many. Only then: not for the whole screen, a region further down,
 * the alternate screen or no history. */
static void test_renumber(void)
{
	struct vt *vt = mk(10, 6, 20);
	w(vt, "a\r\nb\r\nc\r\nd\r\ne\r\nf\033[1;4r\033[4;1H");
	uint64_t s0 = vt->scrolled;
	w(vt, "\n");
	CHECK(vt->scrolled == s0 + 1 && renum_calls == 1 && renum_rows == 1);
	CHECK(renum_from == (int64_t)s0 + 4); /* row 4 below the region, as counted before */
	/* the text below kept its line: e is row 4 still, its line one more */
	int len;
	const struct cell *l = vt_abs_line(vt, (int64_t)s0 + 5, &len);
	CHECK(l && len >= 1 && l[0].cp == 'e');
	w(vt, "\033[3S");
	CHECK(renum_calls == 2 && renum_rows == 4 && renum_from == (int64_t)s0 + 1 + 4);
	/* the whole screen: everything moves with the text, nothing to say */
	w(vt, "\033[r\033[6;1H\n");
	CHECK(renum_calls == 2);
	/* a region further down keeps its lines in place: no history */
	w(vt, "\033[2;4r\033[4;1H\n");
	CHECK(renum_calls == 2);
	/* the alternate screen has no history */
	w(vt, "\033[r\033[?1049h\033[1;4r\033[4;1H\n\033[?1049l");
	CHECK(renum_calls == 2);
	vt_free(vt);

	/* The moves of one region in one write are told once, at its end: 100
	 * line feeds are one renumber of 100. Another region, or another write,
	 * is another. */
	vt = mk(10, 6, 200);
	w(vt, "\033[1;4r\033[4;1H");
	s0 = vt->scrolled;
	char lfs[101];
	memset(lfs, '\n', 100);
	lfs[100] = 0;
	w(vt, lfs);
	CHECK(renum_calls == 1 && renum_rows == 100 && renum_from == (int64_t)s0 + 4);
	w(vt, "\n");
	CHECK(renum_calls == 2 && renum_rows == 101 && renum_from == (int64_t)s0 + 100 + 4);
	w(vt, "\n\n\033[1;3r\033[3;1H\n\n");
	CHECK(renum_calls == 4 && renum_rows == 105 && renum_from == (int64_t)s0 + 103 + 3);
	vt_free(vt);
	vt = mk(10, 6, 0); /* no history: the lines do not count on */
	w(vt, "\033[1;4r\033[4;1H\n");
	CHECK(renum_calls == 0);
	vt_free(vt);
}

/* ---- RULES.md 2.9: the VT core's rules, each as it says ------------------- */

static int bells;
static void on_bell(void *ud) { (void)ud; bells++; }

/* mk() with a bell */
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

/* VT3: UTF-8, split over calls; what is none is U+FFFD, and a byte that cut a
 * sequence short is read anew */
static void test_vt3_utf8(void)
{
	static const struct { const char *in; const char *want; } cases[] = {
		{ "\x80", "\xef\xbf\xbd" },
		{ "\xc0\x80", "\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xc1\xbf", "\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xf5\x80", "\xef\xbf\xbd\xef\xbf\xbd" },
		{ "\xff", "\xef\xbf\xbd" },
		{ "\xe2\x82" "A", "\xef\xbf\xbd" "A" },            /* cut short, A read anew */
		{ "\xe0\x80\x9b" "[2J", "\xef\xbf\xbd[2J" },        /* overlong ESC: no ESC */
		{ "\xed\xa0\x80", "\xef\xbf\xbd" },                 /* a surrogate */
		{ "\xf4\x90\x80\x80", "\xef\xbf\xbd" },             /* past U+10FFFF */
		{ "\xf4\x8f\xbf\xbf", "\xf4\x8f\xbf\xbf" },          /* U+10FFFF itself */
		{ "a\xc3\xa4" "b", "a\xc3\xa4" "b" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(20, 2, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
	/* a character split over two calls, in every place */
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

/* VT4: outside a sequence DEL and the C1 controls do nothing; U+009B is no CSI */
static void test_vt4_ground(void)
{
	struct vt *vt = mk(10, 2, 0);
	w(vt, "a\x7f" "b\xc2\x9b" "2Jc\xc2\x85" "d\xc2\x90" "e");
	CHECK_STR(row(vt, 0), "ab2Jcde");
	CHECK(vt->c.x == 7 && vt->c.y == 0);
	vt_free(vt);
}

/* VT5: the C0 controls */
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
	/* NUL, ENQ and the others: nothing, no answerback */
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

/* VT6: ESC ends what was begun, an OSC as complete; CAN and SUB end anything */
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

/* VT7: the form of a sequence */
static void test_vt7_syntax(void)
{
	struct vt *vt = mkb(10, 3, 0);
	w(vt, "\033[5?C");              /* a marker after a parameter */
	CHECK(vt->c.x == 0);
	w(vt, "\033[ 5q");              /* a parameter after an intermediate */
	CHECK(vt->cursor_style == CURSOR_BLOCK);
	w(vt, "\033[5 q");
	CHECK(vt->cursor_style == CURSOR_BAR);
	w(vt, "\033[1\xc3\xa4m");       /* not ASCII: ended, not printed */
	CHECK_STR(row(vt, 0), "m");
	CHECK(!(at(vt, 0, 0)->attr & ATTR_BOLD));
	w(vt, "\033\xc3\xa4x\033(\xc3\xa4y");
	CHECK_STR(row(vt, 0), "mxy");
	w(vt, "\r\033[1\x7f" "C\033\x7f" "D");  /* DEL ignored */
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[1;1H\033[2Kab\033[\r3Cx");   /* a control acts, the sequence goes on */
	CHECK_STR(row(vt, 0), "ab x");
	w(vt, "\033[\a1\aC\033(\a0q");
	CHECK(bells == 3 && vt->c.x == 6 && at(vt, 0, 5)->cp == 0x2500);
	vt_free(vt);
}

/* VT8: parameters */
static void test_vt8_params(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[?99999999999999999999$p");
	CHECK_STR(replybuf, "\033[?65535;0$y");
	w(vt, "\033[99999999999999999999C");
	CHECK(vt->c.x == 9);
	/* 24 read, the rest dropped, and the sequence acts */
	char s[128] = "\033[";
	for (int i = 0; i < 23; i++)
		strcat(s, "0;");
	strcat(s, "1;4m");
	w(vt, s);
	CHECK(vt->c.tmpl.attr == ATTR_BOLD);
	/* sub-parameters only for SGR */
	w(vt, "\033[m\033[1;1H\033[2:3H\033[4:1 m\033[?4:1m");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !vt->c.tmpl.attr);
	w(vt, "\033[4:1m");
	CHECK(vt->c.tmpl.attr == ATTR_UNDERLINE);
	/* what this section does not name does nothing */
	w(vt, "\033[m\033[3;3H");
	replybuf[0] = 0;
	w(vt, "\033[5x\033[>5c\033[=c\033[<1m\033#8\033[2 c\033[?5n\033[1c\033[19t\033%G");
	CHECK(vt->c.x == 2 && vt->c.y == 2 && !vt->c.tmpl.attr);
	CHECK_STR(replybuf, "");
	CHECK_STR(row(vt, 0), "");
	vt_free(vt);
}

/* VT9: OSC strings, and the strings that are swallowed */
static void test_vt9_strings(void)
{
	struct vt *vt = mkb(10, 3, 0);
	w(vt, "\033]2;a\tb\x7f" "c\xc2\x85" "d\xc3\xa4\a");
	CHECK_STR(titlebuf, "abcd\xc3\xa4");
	/* a number of at most 999, nothing else before the ';' */
	static const char *const none[] = { "\033]2\a", "\033];T\a", "\033]2x;T\a",
					    "\033]1000;T\a", "\033] 2;T\a" };
	for (size_t i = 0; i < sizeof none / sizeof *none; i++) {
		titlebuf[0] = 0;
		w(vt, none[i]);
		CHECK_STR(titlebuf, "");
	}
	w(vt, "\033]002;T\a");
	CHECK_STR(titlebuf, "T");
	w(vt, "\033]00000000000000000002;U\a"); /* the value, not the digits */
	CHECK_STR(titlebuf, "U");
	/* 1023 bytes, and none after the first that does not fit */
	static char big[VT_OSC_MAX + 16];
	strcpy(big, "\033]2;");
	memset(big + 4, 'x', VT_OSC_MAX - 4);
	strcpy(big + 4 + VT_OSC_MAX - 4, "\xc3\xa4y\a");
	w(vt, big);
	CHECK(strlen(titlebuf) == VT_OSC_MAX - 4);
	/* DCS, SOS, PM and APC: swallowed, a BEL in them too */
	bells = 0;
	w(vt, "\033Pab\acd\033\\1\033Xe\af\033\\2\033^g\033\\3\033_h\a\033\\4");
	CHECK_STR(row(vt, 0), "1234");
	CHECK(bells == 0);
	vt_free(vt);
}

/* VT10: what is printed, how wide, and where the cursor goes */
static void test_vt10_print(void)
{
	struct vt *vt = mk(4, 3, 0);
	w(vt, "\xe4\xb8\xad" "a");
	CHECK(at(vt, 0, 0)->cp == 0x4e2d && at(vt, 0, 1)->cp == 0 && at(vt, 0, 2)->cp == 'a');
	CHECK(vt->c.x == 3);
	/* one wcwidth() calls unprintable: one cell */
	if (wcwidth(0x378) < 0) {
		w(vt, "\r\xcd\xb8" "b");
		CHECK(at(vt, 0, 0)->cp == 0x378 && at(vt, 0, 1)->cp == 'b');
	}
	/* width 0 dropped, the cursor stays */
	w(vt, "\r\xcc\x81");
	CHECK(vt->c.x == 0 && at(vt, 0, 0)->cp == 0x378);
	/* past the last column a wrap is pending; the next goes to the next row */
	w(vt, "\033[2;1Habcd");
	CHECK(vt->c.x == 3 && vt->c.wrapnext);
	w(vt, "e");
	CHECK_STR(row(vt, 2), "e");
	CHECK(vt->c.x == 1 && vt->c.y == 2);
	/* one that does not fit in the rest of the row */
	w(vt, "\033[3;4H\xe4\xb8\xad");
	CHECK_STR(row(vt, 0), "abcd");  /* scrolled: the region's bottom */
	CHECK_STR(row(vt, 1), "e");
	CHECK(at(vt, 2, 0)->cp == 0x4e2d && vt->c.x == 2 && vt->c.y == 2);
	/* insert mode */
	w(vt, "\033[1;1H\033[2Kabc\033[1G\033[4hX\033[4l");
	CHECK_STR(row(vt, 0), "Xabc");
	CHECK(vt->c.x == 1);
	vt_free(vt);
	vt = mk(1, 2, 0);
	w(vt, "\xe4\xb8\xad");
	CHECK(vt->c.x == 0 && !vt->c.wrapnext && at(vt, 0, 0)->cp == ' ');
	vt_free(vt);
}

/* VT11: G0 and G1, and the DEC special graphics */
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
	w(vt, "\033(%0q");                     /* a second intermediate: nothing */
	CHECK_STR(row(vt, 1), "A^q#\xe2\x94\x80q\xe2\x94\x80q\xe2\x94\x80qqq");
	vt_free(vt);
	vt = mk(10, 2, 0);
	w(vt, "q\x0eq"); /* new: ASCII in both, G0 in use */
	CHECK_STR(row(vt, 0), "qq");
	vt_free(vt);
}

/* VT12: REP, and what ends what it repeats */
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
		{ "a\xcc\x81\033[2b", "aaa" },            /* a mark: not an end */
		{ "a\xe2\x80\x8b\033[2b", "a" },          /* a format character */
		{ "a\xef\xbb\xbf\033[2b", "a" },
		{ "a\033[\a2b", "aaa" },                  /* a control within it */
		{ "\033(0q\033[2b", "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80" },
		{ "\033[2b", "" },
		{ "\xef\xbf\xbf\033[2b", "\xef\xbf\xbf" },             /* unprintable: once */
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = mk(20, 2, 0);
		w(vt, cases[i].in);
		CHECK_STR(row(vt, 0), cases[i].want);
		vt_free(vt);
	}
}

/* VT13: cursor movement, its margins and origin mode */
static void test_vt13_moves(void)
{
	struct vt *vt = mk(10, 6, 0);
	w(vt, "\033[2;4r");                       /* rows 1 to 3 */
	static const struct { const char *in; int x, y; } cases[] = {
		{ "\033[4;3H\033[9A", 2, 1 },         /* CUU: the top margin */
		{ "\033[1;3H\033[9A", 2, 0 },         /* from above it: the first row */
		{ "\033[6;3H\033[2A", 2, 3 },
		{ "\033[2;3H\033[9B", 2, 3 },         /* CUD: the bottom margin */
		{ "\033[5;3H\033[9B", 2, 5 },         /* from below it: the last row */
		{ "\033[2;3H\033[9e", 2, 3 },         /* VPR */
		{ "\033[2;3H\033[9E", 0, 3 },         /* CNL */
		{ "\033[4;3H\033[9F", 0, 1 },         /* CPL */
		{ "\033[1;3H\033[F", 0, 0 },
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
		/* origin mode: from the top margin, and in the region */
		{ "\033[?6h\033[2;7H", 6, 2 },
		{ "\033[?6h\033[9;1H", 0, 3 },
		{ "\033[?6h\033[2d", 0, 2 },
		{ "\033[?6h\033[9B", 0, 3 },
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

/* VT14: index, next line and reverse index */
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
	w(vt, "\033[5;2H\n\v\f\033D");                 /* the last row, below the region */
	CHECK(vt->c.y == 4);
	CHECK_STR(row(vt, 1), "c");
	w(vt, "\033[3;3H\033E");                       /* NEL */
	CHECK(vt->c.x == 0 && vt->c.y == 3);
	w(vt, "\033[2;3H\033M");                       /* RI at the top margin */
	CHECK_STR(row(vt, 0), "a");
	CHECK_STR(row(vt, 1), "");
	CHECK_STR(row(vt, 2), "c");
	CHECK(vt->c.x == 2 && vt->c.y == 1);
	w(vt, "\033[1;3H\033M");                       /* the first row, above it */
	CHECK(vt->c.y == 0);
	CHECK_STR(row(vt, 0), "a");
	CHECK_STR(row(vt, 2), "c");
	w(vt, "\033[3;3H\033M");
	CHECK(vt->c.y == 1 && vt->c.x == 2);
	/* the rows brought in are erased, in the background */
	w(vt, "\033[44m\033[4;1H\n");
	CHECK(at(vt, 3, 0)->bg == 4 && at(vt, 3, 3)->bg == 4);
	vt_free(vt);
}

/* VT15: tab stops */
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
	vt_free(vt);
}

/* VT16: DECSTBM */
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

/* VT17: ICH, DCH, ECH, EL and ED */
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
	/* in the cursor's background, and nothing of its other attributes */
	struct vt *vt = mk(10, 2, 0);
	w(vt, "abcdef\033[1;7;4;33;42m\033[1;3H\033[2X");
	const struct cell *c = at(vt, 0, 2);
	CHECK(c->cp == ' ' && c->bg == 2 && c->fg == COL_DEFAULT_FG && !(c->attr & ~ATTR_TEXT));
	vt_free(vt);
}

/* VT18: IL and DL in the region, SU and SD wherever the cursor is */
static void test_vt18_rows(void)
{
	static const struct { const char *in; const char *rows[5]; } cases[] = {
		{ "\033[3;1H\033[L", { "a", "b", "", "c", "e" } },
		{ "\033[3;1H\033[9L", { "a", "b", "", "", "e" } },
		{ "\033[3;1H\033[M", { "a", "b", "d", "", "e" } },
		{ "\033[3;1H\033[9M", { "a", "b", "", "", "e" } },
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

/* 58 with the colour R G B, k packed as a byte each */
static void ul_rgb(struct vt *vt, uint32_t k)
{
	char s[48];
	snprintf(s, sizeof s, "\033[58:2::%u:%u:%um", k >> 16 & 255, k >> 8 & 255, k & 255);
	w(vt, s);
}

/* VT40: a terminal keeps 65535 colours of underlines as they were sent; full,
 * the colours no cell holds go at most once in 4096 new ones, and without
 * room or memory the one before stays */
static void test_vt40_underline_colors(void)
{
	/* each cell of a screen in another colour: all of them as sent; the
	 * last colour only the cursor's */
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
	/* full, and each colour held, by a cell or the cursor: a new one is not
	 * taken, a kept one is */
	ul_rgb(vt, 0x10000);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | VT_UL_MAX));
	ul_rgb(vt, 5);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 5));
	/* the cells erased, the next clean-up comes with the 4096th new colour
	 * since the last; until then the one before stays */
	w(vt, "\033[2J");
	for (uint32_t k = 0x10001; k < 0x10001 + 4095; k++)
		ul_rgb(vt, k);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 5));
	ul_rgb(vt, 0x20000);
	CHECK(vt_underline(vt, vt->c.tmpl) == (COL_RGB | 0x20000));
	w(vt, "\033[Hy");
	CHECK(vt->line[0]->c[0].cp == 'y' && vt_underline(vt, vt->line[0]->c[0]) == (COL_RGB | 0x20000));
	vt_free(vt);

	/* A clean-up keeps what the history, the alternate screen, the saved
	 * cursor and the screen hold, and the cursor's own */
	vt = mk(10, 3, 5);
	w(vt, "\033[58;5;200m\033[58;5;201m");                  /* no cell holds these */
	w(vt, "\033[4;58;5;1ma\r\n\033[58;5;2mb\r\n\r\n\r\n"); /* a into the history */
	w(vt, "\033[58;5;4md");                                /* d on the screen */
	CHECK(vt->hist_count >= 1);
	w(vt, "\033[?47h\033[H\033[58;5;3mc\033[?47l");       /* c on the alternate screen */
	w(vt, "\033[58:2::1:2:3m\0337\033[0m");                /* the saved cursor's */
	w(vt, "\033[58:2::4:5:6m");
	for (uint32_t k = 0x100; k < 0x100 + VT_UL_MAX + 4096; k++) /* colours no cell holds */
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

	/* out of memory: the one before stays, and the next 58 takes it; the
	 * first colour and one past 16 */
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
				w(vt, "\033[58;5;100m"); /* the first kept, not the last */
			uint32_t was = vt_underline(vt, vt->c.tmpl);
			injected = false;
			countdown = n;
			w(vt, "\033[58;5;8m");
			countdown = -1;
			if (injected) {
				fails++;
				CHECK(vt_underline(vt, vt->c.tmpl) == was);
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

/* VT40 at random, and what W1 and L1 say of a cell's colours. Each colour
 * 58 gets here, 38 gets in the same SGR, and 59 comes with 39. So a cell's
 * underline has its text's colour wherever the cell ends up, on either
 * screen or in the history, after scrolls, erases, resizes and clean-ups,
 * and so have the cursor's templates: no cell may keep another colour's
 * number, lose its own, or keep one past the colours kept. */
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

/* the SGR that gives the text the colour col, and the underline with ul */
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

/* a colour no other call gave: odd times n is each of 2^24 once */
static uint32_t ulr_next;
static uint32_t ulr_new(void)
{
	return COL_RGB | (ulr_next++ * 2654435761u & 0xffffff);
}

/* what the streams had: clean-ups, colours not taken, colours found again */
static long ulr_cleaned, ulr_left, ulr_found;

/* n colours never sent and held by no cell, one 58 after the other; the
 * cursor's own is back after them. As many as there is room for fill the
 * table, so that the next colour not kept finds none. */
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
		cleaned |= vt->ul_new < was_new; /* counted from the last clean-up */
	}
	vt_write(vt, buf, (size_t)ulr_sgr(buf, own, true));
	if (vt_underline(vt, vt->c.tmpl) != own)
		ulr_bad++; /* it was the cursor's at each clean-up, so it is kept */
	if (cleaned) {
		ulr_cleaned++;
		ulr_check(vt);
	}
}

/* 58 and 38 with col, a colour never sent, the palette's, or the one the
 * cell held has */
static void ulr_color(struct vt *vt, uint32_t col, struct cell held)
{
	char buf[96];
	int was_n = vt->ul_n, was_new = vt->ul_new;
	uint16_t was = vt->c.tmpl.ul;
	vt_write(vt, buf, (size_t)ulr_sgr(buf, col, true));
	bool cleaned = vt->ul_new < was_new; /* counted from the last clean-up */
	if (vt_underline(vt, vt->c.tmpl) != col) {
		/* not taken: there was no room, and the one before stays; the
		 * text's colour back to it */
		ulr_left++;
		if (was_n != VT_UL_MAX || vt->ul_n != VT_UL_MAX || vt->c.tmpl.ul != was)
			ulr_bad++;
		vt_write(vt, buf, (size_t)ulr_sgr(buf, vt_underline(vt, vt->c.tmpl), false));
	} else if (held.ul) {
		/* one a cell has is found, not kept a second time */
		ulr_found++;
		if (vt->c.tmpl.ul != held.ul || vt->ul_n != was_n)
			ulr_bad++;
	}
	if (cleaned) {
		ulr_cleaned++;
		ulr_check(vt); /* the clean-up alone, before anything moves */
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
			/* The last round: more cells than colours. Each cell of the
			 * history and of both screens is written in a colour of its
			 * own, as long as there is room for one. */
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
				k = 99; /* nothing that lets go of a screen or the history at once */
			/* In one round of seven a full table, so that the next new
			 * colour brings a clean-up with few colours held. In the last
			 * round as many new ones more as bring one with most held. */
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
			/* text in the cursor's colours, at times a wide character */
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
	/* and the streams had what the rule is about */
	CHECK(ulr_cleaned >= 15 && ulr_left > 5000 && ulr_found > 1000 && resized > 50 && most_kept == VT_UL_MAX);
	if (getenv("VT_TEST_STATS"))
		fprintf(stderr, "underline colours: %ld clean-ups, %ld colours not taken, %ld found again, %ld resizes\n",
			ulr_cleaned, ulr_left, ulr_found, resized);
}

/* VT19: SGR's attributes and the colours 0 to 15 */
static void test_vt19_sgr(void)
{
	struct vt *vt = mk(10, 2, 0);
	static const struct { const char *in; uint16_t attr; } on[] = {
		{ "1", ATTR_BOLD }, { "2", ATTR_DIM }, { "3", ATTR_ITALIC }, { "4", ATTR_UNDERLINE },
		{ "7", ATTR_REVERSE }, { "8", ATTR_INVISIBLE },
		{ "9", ATTR_STRIKE }, { "4:1", ATTR_UNDERLINE },
		{ "5", 0 }, { "6", 0 }, { "25", 0 }, { "99", 0 }, { "1:2:3", ATTR_BOLD },
		/* the underline's forms: 21 a double one, 4:2 to 4:5, any other
		 * number a line; the last one said holds, and 4 alone is a line */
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
		/* ended, no form is left for the next one */
		{ "4:3;24", 0 }, { "21;4:0", 0 }, { "4:5;24;4", ATTR_UNDERLINE }, { "21;4:0;4", ATTR_UNDERLINE },
		{ "4:3:7", ATTR_UNDERLINE | UL_CURLY << ATTR_UL_SHIFT }, /* a sub-parameter SGR does not read */
	};
	CHECK(ATTR_UL_FORM(ATTR_UNDERLINE | UL_DASHED << ATTR_UL_SHIFT) == UL_DASHED && ATTR_UL_FORM(ATTR_UNDERLINE) == UL_LINE);
	/* its bits are no other attribute's */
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

/* VT20: the colours of 38, 48 and 58 */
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
		{ "1;38;9;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD | ATTR_UNDERLINE }, /* another kind: no value */
		{ "38;7;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "38;5;255;48;2;255;255;255", 255, COL_RGB | 0xffffff, 0 },
		{ "38;5;256;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },   /* past 255: no colour */
		{ "38;5;3;38;5;300", 3, COL_DEFAULT_BG, 0 },                  /* the one before stays */
		{ "48;2;300;0;0;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_UNDERLINE },
		{ "48;2;0;0;256", COL_DEFAULT_FG, COL_DEFAULT_BG, 0 },
		{ "38:5:300;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },
		{ "48:2:1:2:256;4", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_UNDERLINE },
		{ "48:2:9:256:2:3", COL_DEFAULT_FG, COL_DEFAULT_BG, 0 },
		{ "48:2:256:1:2:3", COL_DEFAULT_FG, COL_RGB | 0x010203, 0 },  /* the colour space */
		{ "38:7:1;1", COL_DEFAULT_FG, COL_DEFAULT_BG, ATTR_BOLD },   /* with colons: goes on */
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
	/* 58 is the underline's colour, kept as it was sent (VT40); taken or
	 * left as 38 and 48 are, ended by 59 and by SGR 0, and no part of the
	 * foreground or the background */
	static const struct { const char *in; uint32_t ul; } ul[] = {
		{ "58;5;3", 3 }, { "58:5:200", 200 }, { "58;5;0", 0 }, { "58:5:255", 255 },
		{ "58;2;255;128;0", COL_RGB | 0xff8000 },
		{ "58:2::255:128:0", COL_RGB | 0xff8000 },
		{ "58:2:255:128:0", COL_RGB | 0xff8000 },
		{ "58:2::0:0:0", COL_RGB }, { "58:2::7:7:7", COL_RGB | 0x070707 },
		{ "58:2::8:16:249", COL_RGB | 0x0810f9 }, { "58:2::255:255:255", COL_RGB | 0xffffff },
		{ "58;5;256", COL_DEFAULT_FG }, { "58;2;1;2;256", COL_DEFAULT_FG }, { "58:5", COL_DEFAULT_FG },
		{ "58;2;1;2", COL_DEFAULT_FG }, { "58;7", COL_DEFAULT_FG },
		{ "58;5;3;58;5;300", 3 }, /* the one before stays */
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

	/* A cell keeps the form and the colour it was written with, both halves
	 * of a wide character, each of a run of ASCII and of REP; what an erase
	 * leaves has neither; DECSC and DECRC take both along. */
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
	CHECK(!(l[8].attr & (ATTR_UNDERLINE | ATTR_UL_MASK)) && !l[8].ul);  /* e, after SGR 0 */
	/* f was written without them; g, where DECRC put the cursor back, with them */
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

/* VT21: the modes, and those of a new terminal */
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
	/* SM and RM: IRM alone */
	w(vt, "\033[1;2;3;5;12;20;34h");
	CHECK(vt->mode == MODE_AUTOWRAP);
	/* one mouse mode resets the other two; each parameter in turn */
	w(vt, "\033[?1000;1002h");
	CHECK((vt->mode & MODE_MOUSE) == MODE_MOUSE_DRAG);
	w(vt, "\033[?1003;1006h");
	CHECK((vt->mode & MODE_MOUSE) == MODE_MOUSE_ANY && (vt->mode & MODE_MOUSE_SGR));
	w(vt, "\033[?1002l");
	CHECK((vt->mode & MODE_MOUSE) == 0);
	/* origin, set or reset: home */
	w(vt, "\033[2;3r\033[4;4H\033[?6h");
	CHECK(vt->c.origin && vt->c.x == 0 && vt->c.y == 1);
	w(vt, "\033[2;2H\033[?6l");
	CHECK(!vt->c.origin && vt->c.x == 0 && vt->c.y == 0);
	vt_free(vt);
}

/* VT22: the alternate screen */
static void test_vt22_altscreen(void)
{
	struct vt *vt = mk(10, 3, 10);
	w(vt, "main\033[?47halt\033[?47l");
	CHECK_STR(row(vt, 0), "main");
	CHECK(vt->c.x == 7);                          /* the cursor goes as it is */
	w(vt, "\033[?47h");
	CHECK_STR(row(vt, 0), "    alt");             /* as it was */
	w(vt, "\033[?1047l\033[?1047h");
	CHECK_STR(row(vt, 0), "");                    /* 1047 erased it on leaving */
	w(vt, "x\033[?1047l\033[2;2H\033[?1049h");
	CHECK_STR(row(vt, 0), "");                    /* 1049 erases on entering */
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "y\033[?1049h");                        /* asked again: no screen changes */
	CHECK_STR(row(vt, 1), " y");
	w(vt, "\033[3;3H\033[?1049l");
	CHECK_STR(row(vt, 0), "main");
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[3;3H\033[?1049l");               /* still brings it back */
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	/* a switch ends a view scrolled back */
	w(vt, "\r\n\n\n\n");
	vt_scroll_view(vt, 2);
	CHECK(vt->view == 2);
	w(vt, "\033[?47h");
	CHECK(vt->view == 0);
	vt_free(vt);
}

/* VT23: DECRQM */
static void test_vt23_decrqm(void)
{
	struct vt *vt = mk(10, 3, 0);
	static const struct { const char *in, *want; } cases[] = {
		{ "\033[?1$p", "\033[?1;2$y" }, { "\033[?7$p", "\033[?7;1$y" },
		{ "\033[?6$p", "\033[?6;2$y" }, { "\033[?25$p", "\033[?25;1$y" },
		{ "\033[?66$p", "\033[?66;2$y" }, { "\033[?1000$p", "\033[?1000;2$y" },
		{ "\033[?1002$p", "\033[?1002;2$y" }, { "\033[?1003$p", "\033[?1003;2$y" },
		{ "\033[?1004$p", "\033[?1004;2$y" }, { "\033[?1006$p", "\033[?1006;2$y" },
		{ "\033[?2004$p", "\033[?2004;2$y" }, { "\033[?47$p", "\033[?47;2$y" },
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
	w(vt, "\033[?1;6;25l\033[?1003;1004;1006;2004;1049h\033[4h\033[2;3r\033[?6h");
	static const struct { int m; const char *want; } set[] = {
		{ 1, "2" }, { 6, "1" }, { 25, "2" }, { 1003, "1" }, { 1000, "2" }, { 1004, "1" },
		{ 1006, "1" }, { 2004, "1" }, { 47, "1" }, { 1047, "1" }, { 1049, "1" },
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

/* VT24: the saved cursor */
static void test_vt24_saved(void)
{
	struct vt *vt = mk(10, 4, 0);
	w(vt, "\033[2;3r\033[?6h\033[1;31;42m\033)0\x0e\033[2;5H\0337");
	w(vt, "\033[m\x0f\033)B\033[?6l\033[4;9H\0338");
	CHECK(vt->c.x == 4 && vt->c.y == 2 && vt->c.origin && vt->c.gl == 1 &&
	      vt->c.charset[1] == 1);
	CHECK(vt->c.tmpl.attr == ATTR_BOLD && vt->c.tmpl.fg == 1 && vt->c.tmpl.bg == 2);
	/* a pending wrap too */
	w(vt, "\033[?6l\033[r\033[m\x0f\033(B\033[1;8Habc\033[s\033[1;1H\033[u");
	CHECK(vt->c.x == 9 && vt->c.wrapnext);
	w(vt, "\033[2;2H\033[?1048h\033[3;3H\033[?1048l");
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	/* each screen its own */
	w(vt, "\033[?47h\033[3;4H\0337\033[?47l\0338");
	CHECK(vt->c.x == 1 && vt->c.y == 1);
	w(vt, "\033[?47h\033[1;1H\0338");
	CHECK(vt->c.x == 3 && vt->c.y == 2);
	vt_free(vt);
	/* none saved: home, as new */
	vt = mk(10, 4, 0);
	w(vt, "\033[1;4m\033[3;3H\0338");
	CHECK(vt->c.x == 0 && vt->c.y == 0 && !vt->c.tmpl.attr);
	vt_free(vt);
}

/* VT25: RIS makes it new, but for the history */
static void test_vt25_ris(void)
{
	struct vt *vt = mk(10, 3, 10);
	w(vt, "1\r\n2\r\n3\r\n4\r\n5");
	CHECK(vt->hist_count == 2);
	w(vt, "\033[?1;1000;2004;25l\033[4h\033=\033(0\033[5 q\033[1;31m\033[2;3r\033[1;4H\033H\0337\033[?1049h");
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

/* VT26: what DECSTR leaves */
static void test_vt26_decstr(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033[?1002;1004;1006;2004;1049h\033[!p");
	CHECK((vt->mode & (MODE_MOUSE_DRAG | MODE_FOCUS | MODE_MOUSE_SGR | MODE_BRACKETED |
			   MODE_ALTSCREEN)) ==
	      (MODE_MOUSE_DRAG | MODE_FOCUS | MODE_MOUSE_SGR | MODE_BRACKETED | MODE_ALTSCREEN));
	vt_free(vt);
}

/* VT27: DECSCUSR */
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

/* VT28: the replies, and none for another parameter */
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
	/* without a write callback: none, and nothing else either */
	vt->cb.write = NULL;
	replybuf[0] = 0;
	w(vt, "\033[c\033[6n");
	CHECK_STR(replybuf, "");
	vt_free(vt);
}

/* VT31: the title, OSC 0 and 2 alone */
static void test_vt31_title(void)
{
	struct vt *vt = mk(10, 3, 0);
	w(vt, "\033]0;zero\a");
	CHECK_STR(titlebuf, "zero");
	w(vt, "\033]2;two;and more\033\\");
	CHECK_STR(titlebuf, "two;and more");
	w(vt, "\033]2;\a");
	CHECK_STR(titlebuf, "");
	strcpy(titlebuf, "kept");
	w(vt, "\033]1;icon\a\033]3;x\a\033]7;file:///\a\033]8;;u\a\033]52;c;eA==\a");
	CHECK_STR(titlebuf, "kept");
	vt_free(vt);
}

/* VT32: the view */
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
	vt_scroll_view(vt, -1);
	CHECK(vt->view == 1);
	vt_scroll_view(vt, -9);
	CHECK(vt->view == 0);
	/* it stays on its text, until the history's oldest row */
	vt_scroll_view(vt, 2);
	w(vt, "\r\n6\r\n7\r\n8");
	CHECK(vt->view == 5 && vt->hist_count == 5);
	CHECK_STR(row(vt, 0), "1");
	w(vt, "\r\n9");
	CHECK(vt->view == 5);
	CHECK_STR(row(vt, 0), "2");
	/* ED 3 and RIS bring it to the screen */
	w(vt, "\033[3J");
	CHECK(vt->view == 0);
	w(vt, "\r\n\n\n");
	vt_scroll_view(vt, 1);
	w(vt, "\033c");
	CHECK(vt->view == 0);
	/* the alternate screen: nothing */
	w(vt, "\r\n\n\n\n\033[?47h");
	vt_scroll_view(vt, 1);
	CHECK(vt->view == 0);
	vt_free(vt);
	vt = mk(10, 3, 0);
	vt_scroll_view(vt, 1);
	CHECK(vt->view == 0);
	vt_free(vt);
}

/* VT34: vt_new()'s size, and a terminal as new */
/* VT38: whether each line of the history and the screen changed, counted
 * from vt->scrolled, against want: one char a line from line -nhist on, 'x'
 * for changed; lines beyond it are not. "*" for every line, beyond too, as
 * after a switch of screens. Also asked as one range, and after
 * vt_changed_start() none is. */
static void changed_lines(struct vt *vt, const char *what, int nhist, const char *want)
{
	int64_t s = (int64_t)vt->scrolled, first = s - (vt->hist_count > nhist ? (int64_t)vt->hist_count : nhist);
	bool any = false;
	for (int64_t l = first - 2; l < s + vt->rows + 2; l++) {
		int64_t k = l - s + nhist;
		bool exp = !strcmp(want, "*") || (k >= 0 && k < (int64_t)strlen(want) && want[k] == 'x');
		bool got = vt_changed(vt, l, l);
		any |= got;
		if (got != exp) {
			fprintf(stderr, "VT38 %s: line %lld %s\n", what, (long long)(l - s),
				got ? "changed" : "did not change");
			CHECK(!"VT38");
		}
	}
	CHECK(vt_changed(vt, first - 2, s + vt->rows + 2) == any);
	CHECK(!vt_changed(vt, s + 1, s)); /* no lines */
	/* every line, and beyond: the screens were switched, and so said */
	if (vt_switched(vt) != !strcmp(want, "*")) {
		fprintf(stderr, "VT38 %s: %s\n", what, vt_switched(vt) ? "switched" : "not switched");
		CHECK(!"VT38");
	}
	vt_changed_start(vt);
	CHECK(!vt_changed(vt, INT64_MIN, INT64_MAX)); /* none until more output */
	CHECK(!vt_switched(vt));
}

/* after setup, what output changed: screen rows want_lo to want_hi, counted
 * from vt->scrolled as it is afterwards; want_lo > want_hi for none, ALL for
 * every line */
#define ALL -1000, 1000
static void changed_case(const char *what, int hist, const char *setup, const char *out,
			 int want_lo, int want_hi)
{
	struct vt *vt = mk(10, 5, hist);
	w(vt, setup);
	vt_changed_start(vt);
	w(vt, out);
	int nhist = (int)vt->hist_count;
	char want[VT_MAX_ROWS + 64] = "*";
	if (want_lo > -1000) {
		for (int k = 0; k < nhist + vt->rows; k++)
			want[k] = k - nhist >= want_lo && k - nhist <= want_hi ? 'x' : '.';
		want[nhist + vt->rows] = 0;
	}
	changed_lines(vt, what, nhist, want);
	vt_free(vt);
}

/* the same, with each line given: those before '|' above the screen */
static void changed_mask(const char *what, const char *setup, const char *out, const char *mask)
{
	struct vt *vt = mk(10, 5, 100);
	w(vt, setup);
	vt_changed_start(vt);
	w(vt, out);
	char want[64];
	const char *bar = strchr(mask, '|');
	int nhist = (int)(bar - mask);
	snprintf(want, sizeof want, "%.*s%s", nhist, mask, bar + 1);
	changed_lines(vt, what, nhist, want);
	vt_free(vt);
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
	/* twice in one go, and again after the start: each new row too */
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
	/* a switch there and back in one go, either way and by each mode */
	changed_case("1049 there and back", 100, "\033[?1049h", "\033[?1049l\033[?1049h", ALL);
	changed_case("1047 there and back", 100, "", "\033[?1047h\033[?1047l", ALL);
	changed_case("47 there and back", 100, "\033[?47h", "\033[?47l\033[?47h", ALL);
	changed_case("the screen shown asked for again", 100, "\033[?1049h", "\033[?1049h\033[?47h", 1, 0);
	/* lines between those changed keep theirs: on the screen, in a region,
	 * and in the history */
	changed_mask("above and below", "", "\033[1;1Hx\033[5;1Hy", "|x...x");
	changed_mask("a region and a line below", "\033[2;3r", "\033[3;1H\n\033[5;1Hy",
		     "|....x");
	/* a region in place, the screen into the history, the region again */
	changed_mask("a region, the screen, the region", "",
		     "\033[2;4r\033[4;1H\n\033[r\033[5;1H\n\033[2;4r\033[4;1H\n", ".|.....");
	changed_mask("into the history with a line between", "",
		     "a\033[5;1Hb\n\n\n\n\n", "x...x|.....");
	/* the history's newest that went on into the screen: an erase from the
	 * first cell or RIS ends its line, so it changed (J7); EL does not */
	changed_mask("ED 2 behind a line that went on", "abcdefghijkl\033[5;1H\n", "\033[2J", "x|xxxxx");
	changed_mask("ED 0 from the first cell behind it", "abcdefghijkl\033[5;1H\n",
		     "\033[1;1H\033[J", "x|xxxxx");
	changed_mask("ED 1 behind it", "abcdefghijkl\033[5;1H\n", "\033[1;1H\033[1J", "x|x....");
	changed_mask("RIS behind it", "abcdefghijkl\033[5;1H\n", "\033c", "x|xxxxx");
	changed_mask("EL in the first row behind it", "abcdefghijkl\033[5;1H\n", "\033[1;1H\033[K",
		     ".|x....");
	/* ED 3: the lines it erased, gone from the history, then one that went in */
	changed_mask("ED 3, then a line into the history", "\033[5;1H\n\n",
		     "\033[3J\033[1;1Hc\033[5;1H\n", "xxx|.....");

	/* A scroll in place changes no line: a changed row keeps its byte where
	 * its text goes, and a row that comes in new has none, also where it
	 * was a changed row that went */
	changed_mask("a changed row goes up with its text", "\033[2;4r", "\033[3;1Hx\033[S", "|.x...");
	changed_mask("a changed row goes down with its text", "\033[2;4r", "\033[3;1Hx\033[T", "|...x.");
	changed_mask("a changed row scrolled out, SU", "\033[2;4r", "\033[2;1Hx\033[S", "|.....");
	changed_mask("a changed row scrolled out, SD", "\033[2;4r", "\033[4;1Hx\033[T", "|.....");
	/* A row whose line ends where it went on, or goes on where it ended, is
	 * copied otherwise (SEL8): it changed. The row above a region that
	 * scrolls, up or down; the last row of a region that scrolls up; the
	 * last that stays of one that scrolls down; the history's newest above
	 * a screen that scrolls down, an older line than the start and one that
	 * went in since, a changed line before it kept; the row before one that
	 * gets content behind a short join. */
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
	changed_mask("content behind a short join", "\033[1;10H\xe4\xb8\x80", "\033[2;1Hq", "|xx...");
	/* a character that does not fit makes the row it leaves go on: a wide
	 * one in the last column, or the next after a full row; not where the
	 * row went on that way already */
	changed_mask("a wide character that does not fit", "ab", "\033[1;10H\xe4\xb8\x80", "|xx...");
	changed_mask("the character after a full row", "abcdefghij", "k", "|xx...");
	changed_mask("the same join again", "\033[1;10H\xe4\xb8\x80", "\033[1;10H\xe4\xb8\x80", "|.x...");

	/* a region from the first row into the history: a line changed below it
	 * goes with its text, the region's lines keep theirs */
	struct vt *vt = mk(10, 5, 100);
	w(vt, "\033[1;3r\033[5;1Hy");
	w(vt, "\033[3;1H\n\n");
	CHECK(vt->hist_count == 2 && renum_rows == 2);
	changed_lines(vt, "a region into the history, a line below", 2, "......x");
	vt_free(vt);
	/* two ED 3 with lines between: all their lines */
	changed_mask("ED 3 twice", "\033[5;1H\n\n", "\033[3J\033[5;1H\n\n\n\033[3J", "xxxxx|.....");

	/* lines that fall out of a full history after output changed them stay
	 * changed: from the first to the last such one; unchanged ones do not */
	vt = mk(10, 5, 3);
	int64_t l0 = (int64_t)vt->scrolled;
	w(vt, "\033[1;1Hx\033[3;1Hy\033[5;1H\n\n\n\n\n\n\n\n");
	CHECK(vt_abs_first(vt) == l0 + 5);
	CHECK(vt_changed(vt, l0, l0) && vt_changed(vt, l0 + 1, l0 + 1) && vt_changed(vt, l0 + 2, l0 + 2));
	CHECK(!vt_changed(vt, l0 + 3, l0 + 4) && !vt_changed(vt, INT64_MIN, l0 - 1));
	vt_changed_start(vt);
	w(vt, "\n\n\n\n\n");
	CHECK(!vt_changed(vt, INT64_MIN, INT64_MAX)); /* unchanged, they fall out unmarked */
	vt_free(vt);
	/* one changed before the start that falls out after it: counted then */
	vt = mk(10, 5, 3);
	w(vt, "\033[1;1Hx\033[5;1H\n");
	l0 = (int64_t)vt->scrolled - 1;
	vt_changed_start(vt);
	w(vt, "\n\n\n");
	CHECK(vt_abs_first(vt) > l0 && !vt_changed(vt, INT64_MIN, INT64_MAX));
	vt_free(vt);

	/* a resize starts anew, a row written as a region scrolled */
	vt = mk(10, 5, 100);
	w(vt, "x");
	CHECK(vt_resize(vt, 12, 6) && !vt_changed(vt, INT64_MIN, INT64_MAX));
	w(vt, "\033[2;4r\033[4;1H\n");
	CHECK(vt_resize(vt, 10, 5) && !vt_changed(vt, INT64_MIN, INT64_MAX));
	/* and lines that went into the history meanwhile are none, nor changed */
	w(vt, "\033[r\033[5;1Habcdefghijkl\033[1;1Hx");
	CHECK(vt_resize(vt, 4, 5) && vt->hist_count > 0 && !vt_changed(vt, INT64_MIN, INT64_MAX));
	/* nor a switch of screens or an ED 3 before it */
	w(vt, "\033[?1049h\033[?1049l");
	CHECK(vt_resize(vt, 6, 5) && !vt_changed(vt, INT64_MIN, INT64_MAX));
	w(vt, "\033[3J");
	CHECK(vt_resize(vt, 5, 5) && !vt_changed(vt, INT64_MIN, INT64_MAX));
	vt_free(vt);
}

/* VT39: what a scroll in place tells; lines counted from s, vt->scrolled */
static void moved_case(const char *what, bool alt, int hist, const char *setup, const char *out,
		       const char *want_fmt)
{
	struct vt *vt = mk(10, 6, hist);
	if (alt)
		w(vt, "\033[?1049h");
	w(vt, setup);
	evlog[0] = 0;
	w(vt, out);
	/* want_fmt: "m lo hi n;" with lo and hi rows of the screen, one a move */
	char want[256] = "";
	int lo, hi, n, used;
	for (const char *p = want_fmt; sscanf(p, " m %d %d %d;%n", &lo, &hi, &n, &used) == 3; p += used) {
		size_t l = strlen(want);
		snprintf(want + l, sizeof want - l, "m %lld %lld %d;",
			 (long long)vt->scrolled + lo, (long long)vt->scrolled + hi, n);
	}
	/* the moves alone: a renumber is test_renumber()'s */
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

/* VT39: while a move is told, the lines of it, as it counts them, that went
 * after output changed them: from vt_went_changed() line by line, counted
 * from the move's first, "-" for none */
static struct vt *went_vt;
static char went_log[64];
static void went_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud, (void)n;
	size_t l = strlen(went_log);
	snprintf(went_log + l, sizeof went_log - l, "[");
	for (int64_t x = lo; x <= hi; x++) {
		l = strlen(went_log);
		snprintf(went_log + l, sizeof went_log - l, "%s", vt_went_changed(went_vt, x, x) ? "x" : ".");
	}
	l = strlen(went_log);
	snprintf(went_log + l, sizeof went_log - l, "]");
}

static void went_case(const char *what, const char *setup, const char *out, const char *want)
{
	struct vt_callbacks cb = { .moved = went_moved };
	went_vt = vt_new(10, 6, 100, &cb);
	w(went_vt, "\033[?1049h");
	w(went_vt, setup);
	vt_changed_start(went_vt);
	went_log[0] = 0;
	w(went_vt, out);
	CHECK(!vt_went_changed(went_vt, INT64_MIN, INT64_MAX)); /* told: none waits, for any lines */
	if (strcmp(went_log, want)) {
		fprintf(stderr, "VT39 %s: \"%s\", expected \"%s\"\n", what, went_log, want);
		CHECK(!"VT39 went");
	}
	checks++;
	vt_free(went_vt);
}

static void test_vt39_went(void)
{
	went_case("a changed row goes up", "", "\033[1;1Hx\033[6;1H\n", "[x.....]");
	went_case("one that did not change", "", "\033[2;1Hx\033[6;1H\n", "[......]");
	went_case("as the move counts it, two scrolls", "", "\033[2;1Hx\033[6;1H\n\n", "[.x....]");
	went_case("the first and the last of them", "", "\033[1;1Hx\033[3;1Hy\033[6;1H\n\n\n",
		  "[xxx...]");
	went_case("a changed row goes down", "", "\033[6;1Hx\033[1;1H\033M", "[.....x]");
	went_case("two going down, one after the other", "", "\033[5;1Hy\033[6;1Hx\033[1;1H\033M\033M",
		  "[....xx]");
	went_case("a region's", "\033[2;4r", "\033[2;1Hx\033[S", "[x..]");
	went_case("one that came in during the move", "", "\033[6;1H\nx\n\n\n\n\n\n", "[......]");
	went_case("each move by itself", "", "\033[1;1Hx\033[6;1H\n\033[1;1H\033M", "[x.....][......]");
}

static void test_vt39_moved(void)
{
	/* the alternate screen, which has no history: its rows 0 to 5 */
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
	/* IL and DL: from the cursor's row to the region's last */
	moved_case("IL", true, 100, "\033[3;1H", "\033[L", "m 2 5 -1;");
	moved_case("DL", true, 100, "\033[2;4r\033[3;1H", "\033[2M", "m 2 3 2;");
	moved_case("IL outside the region", true, 100, "\033[2;4r\033[6;1H", "\033[L", "");
	/* one way in the same rows, one after the other: told once; another
	 * way, other rows, another write: told again */
	moved_case("three line feeds", true, 100, "\033[6;1H", "\n\n\n", "m 0 5 3;");
	moved_case("text between them", true, 100, "\033[6;1H", "a\nb\nc", "m 0 5 2;");
	moved_case("up and down", true, 100, "", "\033[S\033[T\033[T", "m 0 5 1;m 0 5 -2;");
	moved_case("two regions", true, 100, "", "\033[1;3r\033[S\033[4;6r\033[S\033[S",
		   "m 0 2 1;m 3 5 2;");
	moved_case("IL in two rows", true, 100, "", "\033[2;1H\033[L\033[3;1H\033[L", "m 1 5 -1;m 2 5 -1;");
	moved_case("a region grown at its end", true, 100, "", "\033[2;4r\033[S\033[2;6r\033[S",
		   "m 1 3 1;m 1 5 1;");
	/* the main screen: into the history nothing moves in place, also from
	 * the first row of a region; below the first row it does, and without
	 * a history from the first row too */
	moved_case("the screen into the history", false, 100, "\033[6;1H", "\n\n", "");
	moved_case("a region from the first row", false, 100, "\033[1;3r\033[3;1H", "\n", "");
	moved_case("a region below the first row", false, 100, "\033[2;4r\033[4;1H", "\n", "m 1 3 1;");
	moved_case("SD of the screen", false, 100, "", "\033[T", "m 0 5 -1;");
	moved_case("no history", false, 0, "\033[6;1H", "\n", "m 0 5 1;");
	moved_case("no history, a region from the first row", false, 0, "\033[1;3r\033[3;1H", "\n",
		   "m 0 2 1;");
	moved_case("nothing scrolls", true, 100, "", "x\033[3;3H\033[K\033[2J", "");

	/* another write is told again */
	struct vt *vt = mk(10, 6, 100);
	w(vt, "\033[?1049h\033[6;1H\n");
	evlog[0] = 0;
	w(vt, "\n");
	char want[128];
	snprintf(want, sizeof want, "m %lld %lld 1;", (long long)vt->scrolled, (long long)vt->scrolled + 5);
	CHECK(!strcmp(evlog, want));
	/* the same rows of the other screen, the same way: its own */
	w(vt, "\033[?1049l\033[2;4r");
	evlog[0] = 0;
	w(vt, "\033[S\033[?1049h\033[2;4r\033[S");
	int64_t s = (int64_t)vt->scrolled;
	snprintf(want, sizeof want, "m %lld %lld 1;m %lld %lld 1;", (long long)s + 1, (long long)s + 3,
		 (long long)s + 1, (long long)s + 3);
	CHECK(!strcmp(evlog, want));
	vt_free(vt);

	/* In the order they happened, with the lines as they were counted then:
	 * rows 3 to 5 scroll in place, then rows 0 to 2 into the history, which
	 * renumbers the rows below; and the other way round. */
	vt = mk(10, 6, 100);
	s = (int64_t)vt->scrolled;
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
	/* a renumber between two moves of the same rows: three, in their order */
	evlog[0] = 0;
	s = (int64_t)vt->scrolled;
	w(vt, "\033[4;6r\033[S\033[1;3r\033[S\033[4;6r\033[S");
	snprintf(want, sizeof want, "m %lld %lld 1;r %lld 1;m %lld %lld 1;", (long long)s + 3,
		 (long long)s + 5, (long long)s + 3, (long long)s + 1 + 3, (long long)s + 1 + 5);
	CHECK(!strcmp(evlog, want));
	/* and a move between two renumbers that would go on as one: three */
	evlog[0] = 0;
	s = (int64_t)vt->scrolled;
	w(vt, "\033[1;3r\033[S\033[4;6r\033[S\033[1;3r\033[S");
	snprintf(want, sizeof want, "r %lld 1;m %lld %lld 1;r %lld 1;", (long long)s + 3,
		 (long long)s + 1 + 3, (long long)s + 1 + 5, (long long)s + 1 + 3);
	CHECK(!strcmp(evlog, want));
	vt_free(vt);

	/* without the callback: nothing told, nothing asked of it */
	struct vt_callbacks cb = { .write = on_write };
	vt = vt_new(10, 6, 0, &cb);
	w(vt, "\033[6;1H\n\033[T\033[2;4r\033[S\033[?1049h\033[S");
	CHECK(vt->rows == 6);
	vt_free(vt);
}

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

int main(void)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	test_wrap();
	test_renumber();
	test_cursor_erase();
	test_scroll_history();
	test_row_extent();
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
	test_reflow_ends();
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
	test_vt27_cursor_style();
	test_vt28_replies();
	test_vt31_title();
	test_vt32_view();
	test_vt34_new();
	test_vt38_changed();
	test_vt39_moved();
	test_vt39_went();
	/* the slow ones last: a change they and others catch is caught sooner
	 * (tests/mutants.py ends a test at its first FAIL line) */
	test_places();
	test_joins();
	test_plain_output();
	test_reflow();
	test_fuzz();
	printf("%d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
