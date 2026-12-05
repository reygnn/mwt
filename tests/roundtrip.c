/* roundtrip.c - docs/RESIZE.md M3: how often a way through other sizes leaves
 * a trace (A1). A report, not a test: K6 allows some, and the count says how
 * many there are and of what kind.
 *
 * A case is a random stream written to a VT core, and sizes s1 .. sn (n 1 to
 * 4). The stream is written twice: one VT core resizes through s1 .. sn, the
 * other to sn alone; where sn is the size at the start, the first is also held
 * against the state at the start. A case on whose way something was cut, as K6
 * lets the history's limit, rows below the screen and wide glyphs at one column
 * do, is not counted: the text of every line, in order, whether it ends empty
 * and the colour of its tail have to be the same (A1: "a way on which nothing
 * was cut and nothing written"). A counted case is filed by the first thing
 * that differs.
 *
 * usage: roundtrip [cases [seed [history]]], 100000 cases, seed 1, a history of
 * 0 to 23 rows by the case unless history is given. */
#define _GNU_SOURCE
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vt.h"

static void nop_write(void *ud, const char *b, size_t n) { (void)ud; (void)b; (void)n; }

static unsigned long long rnd_state;

static unsigned rnd(void)
{
	rnd_state = rnd_state * 6364136223846793005ULL + 1442695040888963407ULL;
	return (unsigned)(rnd_state >> 33);
}

#define X20 "xxxxxxxxxxxxxxxxxxxx"

/* as test_reflow.c's, but for a reset: a case starts from a fresh VT core */
static const char *const frags[] = {
	"\r", "\n", "\r\n", "\b", "abc", " ", "x", X20, "  ",
	"\xe6\xbc\xa2", "\xe6\xbc\xa2\xe5\xad\x97", "\xf0\x9f\x99\x82", "\xc3\xa4",
	"\xe6\xbc\xa2\xe6\xbc\xa2\xe6\xbc\xa2\xe6\xbc\xa2\xe6\xbc\xa2\xe6\xbc\xa2\xe6\xbc\xa2",
	"\xe6\xbc\xa2\xe6\xbc\xa2\033[2D",
	"\033[K", "\033[1K", "\033[2K", "\033[J", "\033[1J", "\033[2J",
	"\033[H", "\033[2;3H", "\033[1;2H", "\033[2;1H", "\033[3;1H", "\033[3G", "\033[40G",
	"\033[99999C", "\033[D", "\033[C", "\033[A", "\033[B", "\033[G",
	"\033[P", "\033[@", "\033[X", "\033[2P", "\033[2@", "\033[2X", "\033[99X", "\033[9b",
	"\033[4h", "\033[4l", "\033[?7l", "\033[?7h", "\033[?7h", "\033[?7h",
	"\033[41m", "\033[44m", "\033[49m", "\033[0m", "\033[7m", "\033[1m",
	"\0337", "\0338", "\033[s", "\033[u", "\033[?1048h", "\033[?1048l", "\033[99999Cx\0337",
	"\033D", "\033E", "\033M", "\033[!p",
	"\033[L", "\033[M", "\033[S", "\033[T", "\033[2S",
	"\033[2;4r", "\033[1;2r", "\033[r", "\033[3J",
	"\033[?1049h", "\033[?1049l", "\033[?47h", "\033[?47l", "\033[?1047h", "\033[?1047l",
	X20 "\033[2K\033[A", X20 "\033[A\033[2K\033[H", X20 "\r\n", "xxxxxxxxx\r\n",
};

static bool same_cell(struct cell a, struct cell b)
{
	return a.cp == b.cp && a.fg == b.fg && a.bg == b.bg && a.attr == b.attr && a.ul == b.ul;
}

static bool is_tail_blank(struct cell c, uint32_t tail)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && c.bg == tail && !c.attr;
}

/* What a way may not cut for a case to count: each line's content cells in
 * order (1.1, through the row interface, the wide glyphs' right halves left
 * out), whether it ends empty, its tail where that is not the default, and its
 * end, a cell each. A way that cuts any of it, text or the empty row a line
 * ended in or the colour rows were erased in, is one on which something was cut
 * (A1, K6). */
static size_t text(const struct vt *vt, struct cell *out, size_t cap)
{
	size_t n = 0;
	int rows_of_line = 0, last_content = 0;
	int64_t first = vt_abs_first(vt);
	for (int64_t i = first; i < first + vt->hist_count + vt->rows; i++) {
		int len, wrap;
		uint32_t tail;
		const struct cell *c;
		if (i < (int64_t)vt->scrolled) {
			c = vt_abs_line(vt, i, &len);
			wrap = vt_abs_wraps(vt, i);
			tail = vt_abs_tail(vt, i);
		} else {
			const struct row *r = vt->pri[i - (int64_t)vt->scrolled];
			c = r->c;
			len = vt->cols;
			wrap = r->wrap;
			tail = r->tail;
		}
		int e = wrap;
		if (!wrap)
			for (int x = 0; c && x < len; x++)
				if ((c[x].attr & ATTR_TEXT) || !is_tail_blank(c[x], tail))
					e = x + 1;
		for (int x = 0; x < e && n < cap; x++)
			if (!(c[x].attr & ATTR_WDUMMY))
				out[n++] = c[x];
		rows_of_line++;
		last_content = e;
		if (wrap)
			continue;
		if (rows_of_line > 1 && !last_content && n < cap)
			out[n++] = (struct cell){ '\v', 0, 0, 0, 0 }; /* it ends empty */
		if (tail != COL_DEFAULT_BG && n < cap)
			out[n++] = (struct cell){ '\t', 0, tail, 0, 0 };
		if (n < cap)
			out[n++] = (struct cell){ '\n', 0, 0, 0, 0 };
		rows_of_line = 0;
	}
	return n;
}

static bool same_text(const struct vt *a, const struct vt *b)
{
	static struct cell ta[1 << 16], tb[1 << 16];
	size_t na = text(a, ta, sizeof ta / sizeof *ta), nb = text(b, tb, sizeof tb / sizeof *tb);
	/* the lines that end the document empty are the screen's rows, not text */
	while (na && ta[na - 1].cp == '\n')
		na--;
	while (nb && tb[nb - 1].cp == '\n')
		nb--;
	if (na != nb)
		return false;
	for (size_t i = 0; i < na; i++)
		if (!same_cell(ta[i], tb[i]))
			return false;
	return true;
}

enum {
	K_WRAP, K_CURSOR, K_SAVED_WRAP, K_SAVED, K_PLACE, K_START, K_JOIN, K_INNER, K_TAIL, K_CELL,
	NK
};
static const char *const kind_name[NK] = {
	"the cursor's wrap", "the cursor", "the saved cursor's wrap", "the saved cursor",
	"the place behind the alternate screen", "where the screen starts", "a join",
	"the tail of a row that goes on, or its gap cell (K6, L5, H1)",
	"a tail", "a cell",
};

/* A place in one form: a wrap pending in a row that goes on is the first cell
 * of the next (C1), where the next character goes either way. */
struct place {
	int x, y;
	bool wrap;
};

static struct place place(const struct vt *vt, int x, int y, bool wrap)
{
	if (wrap && y + 1 < vt->rows && vt->pri[y]->wrap)
		return (struct place){ 0, y + 1, false };
	return (struct place){ x, y, wrap };
}

/* the first thing that differs, NK for none: as RESIZE.md's same_state() */
static int differs(const struct vt *a, const struct vt *b)
{
	if (a->hist_count != b->hist_count || vt_abs_first(a) != vt_abs_first(b))
		return K_START;
	bool alt = a->mode & MODE_ALTSCREEN;
	struct place ca = alt ? place(a, a->pri_x >= a->cols ? a->cols - 1 : a->pri_x, a->pri_y,
				      a->pri_x >= a->cols)
			      : place(a, a->c.x, a->c.y, a->c.wrapnext);
	struct place cb = alt ? place(b, b->pri_x >= b->cols ? b->cols - 1 : b->pri_x, b->pri_y,
				      b->pri_x >= b->cols)
			      : place(b, b->c.x, b->c.y, b->c.wrapnext);
	if (ca.x != cb.x || ca.y != cb.y || ca.wrap != cb.wrap)
		return alt ? K_PLACE : ca.x == cb.x && ca.y == cb.y ? K_WRAP : K_CURSOR;
	struct place sa = place(a, a->saved_pri.x, a->saved_pri.y, a->saved_pri.wrapnext);
	struct place sb = place(b, b->saved_pri.x, b->saved_pri.y, b->saved_pri.wrapnext);
	if (a->pri_saved != b->pri_saved || sa.x != sb.x || sa.y != sb.y)
		return K_SAVED;
	if (sa.wrap != sb.wrap)
		return K_SAVED_WRAP;
	for (int r = 0; r < a->rows; r++) {
		const struct row *ra = a->pri[r], *rb = b->pri[r];
		if (ra->wrap != rb->wrap)
			return K_JOIN;
		if (ra->tail != rb->tail)
			return ra->wrap ? K_INNER : K_TAIL;
		for (int x = 0; x < a->cols; x++)
			if (!same_cell(ra->c[x], rb->c[x]))
				return ra->wrap && x >= ra->wrap ? K_INNER : K_CELL;
	}
	int64_t first = vt_abs_first(a);
	for (int64_t i = first; i < (int64_t)a->scrolled; i++) {
		int la, lb;
		const struct cell *ca = vt_abs_line(a, i, &la), *cb = vt_abs_line(b, i, &lb);
		int wa = vt_abs_wraps(a, i);
		if (wa != vt_abs_wraps(b, i))
			return K_JOIN;
		if (vt_abs_tail(a, i) != vt_abs_tail(b, i))
			return wa ? K_INNER : K_TAIL;
		uint32_t t = vt_abs_tail(a, i);
		for (int x = 0; x < a->cols; x++) {
			struct cell xa = ca && x < la ? ca[x] : (struct cell){ ' ', COL_DEFAULT_FG, t, 0, 0 };
			struct cell xb = cb && x < lb ? cb[x] : (struct cell){ ' ', COL_DEFAULT_FG, t, 0, 0 };
			if (!same_cell(xa, xb))
				return wa && x >= wa ? K_INNER : K_CELL;
		}
	}
	return NK;
}

/* What was true of a case that left a trace, a bit each */
enum {
	C_NOWRAP = 1, C_FULL = 2, C_HEIGHT = 4, C_WIDTH = 8, C_ONE = 16, C_ALT = 32, NC = 6
};
static const char *const cond_name[NC] = {
	"autowrap off", "the history at its limit", "a change of the height alone on the way",
	"a change of the width alone on the way", "one column on the way",
	"the alternate screen shown",
};

static struct vt *state(int cols, int rows, int hist, unsigned long long seed)
{
	static const struct vt_callbacks cb = { .write = nop_write };
	struct vt *vt = vt_new(cols, rows, hist, &cb);
	if (!vt)
		exit(2);
	rnd_state = seed;
	int ops = (int)(rnd() % 90);
	for (int i = 0; i < ops; i++) {
		const char *f = frags[rnd() % (sizeof frags / sizeof *frags)];
		vt_write(vt, f, strlen(f));
	}
	vt_write(vt, "\033[r", 3);
	return vt;
}

int main(int argc, char **argv)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	long cases = argc > 1 ? atol(argv[1]) : 100000;
	long seed = argc > 2 ? atol(argv[2]) : 1;
	int fixed_hist = argc > 3 ? atoi(argv[3]) : -1;
	long counted = 0, lost = 0, traced = 0, by_kind[NK] = { 0 }, by_cond[NC] = { 0 };
	for (long k = 0; k < cases; k++) {
		rnd_state = (unsigned long long)(seed * 1000003 + k + 1) * 0x9E3779B97F4A7C15ULL;
		int cols = 1 + (int)(rnd() % 14), rows = 1 + (int)(rnd() % 6);
		int hist = fixed_hist >= 0 ? fixed_hist : rnd() % 2 ? (int)(rnd() % 4) : (int)(rnd() % 24);
		int n = 1 + (int)(rnd() % 4), W[4], R[4];
		unsigned cond = 0;
		for (int i = 0; i < n; i++) {
			W[i] = rnd() % 3 ? 1 + (int)(rnd() % 16) : i ? W[i - 1] : cols;
			R[i] = rnd() % 3 ? 1 + (int)(rnd() % 8) : i ? R[i - 1] : rows;
		}
		bool back = rnd() % 2;
		if (back) { /* sn the size at the start */
			W[n - 1] = cols;
			R[n - 1] = rows;
		}
		unsigned long long s = rnd_state;
		struct vt *a = state(cols, rows, hist, s), *b = state(cols, rows, hist, s);
		struct vt *o = back ? state(cols, rows, hist, s) : NULL;
		if (!(a->mode & MODE_AUTOWRAP))
			cond |= C_NOWRAP;
		if (a->mode & MODE_ALTSCREEN)
			cond |= C_ALT;
		for (int i = 0; i < n; i++) {
			int pw = i ? W[i - 1] : cols, ph = i ? R[i - 1] : rows;
			if (W[i] == pw && R[i] != ph)
				cond |= C_HEIGHT;
			if (W[i] != pw && R[i] == ph)
				cond |= C_WIDTH;
			if (W[i] == 1)
				cond |= C_ONE;
			vt_resize(a, W[i], R[i]);
			if (a->hist_count == a->hist_cap && a->hist_cap)
				cond |= C_FULL;
		}
		vt_resize(b, W[n - 1], R[n - 1]);
		/* the way against the size alone, and back at the start against the start */
		int d = NK;
		bool loses = !same_text(a, b) || (o && !same_text(a, o));
		if (!loses) {
			d = differs(a, b);
			if (d == NK && o)
				d = differs(a, o);
		}
		if (loses) {
			lost++;
		} else {
			counted++;
			if (d != NK) {
				traced++;
				by_kind[d]++;
				for (int c = 0; c < NC; c++)
					by_cond[c] += !!(cond & (1u << c));
			}
		}
		vt_free(a);
		vt_free(b);
		if (o)
			vt_free(o);
	}
	printf("roundtrip: seed %ld, history %s: %ld cases, on %ld something was cut, not counted;"
	       " of %ld, %ld leave a trace\n", seed, fixed_hist >= 0 ? argv[3] : "0 to 23", cases,
	       lost, counted, traced);
	for (int k = 0; k < NK; k++)
		if (by_kind[k])
			printf("  %6ld %s\n", by_kind[k], kind_name[k]);
	if (traced) {
		printf("  of those:\n");
		for (int c = 0; c < NC; c++)
			if (by_cond[c])
				printf("  %6ld with %s\n", by_cond[c], cond_name[c]);
	}
	return 0;
}
