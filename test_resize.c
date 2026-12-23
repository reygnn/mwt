/* test_resize.c - vt_resize() against a model of docs/RESIZE.md (A11).
 *
 * The model is written from the rules, not from vt.c: slow and plain, a row at
 * a time. A random state is made by random output; then up to four resizes,
 * with output between them now and then, and after each the model's main
 * screen, history, row numbers, alternate screen, cursors and saved cursors are
 * compared with what vt_resize() gave, and the marks of the prompts. Rules:
 * 1.1, R1 to R5, P2 to P4, C1, C2, V1 to V5, I3, H1, H3, H5, X1, X2, A4; and
 * A1 for each state, through other widths and back. After each resize every cell keeps what RULES.md VT1 and VT2 promise
 * the modules, and a run over the controls and the code points without width
 * checks them where they can break. The model reads the state through the rows,
 * the history's row interface, the cursors and the row behind the alternate
 * screen (S6).
 *
 * What it reports is fixed in vt.c or in the rules; it is not changed here to
 * fit the code. MODEL_SEEDS sets the rounds (default 20000). */
#define _GNU_SOURCE
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "vt_priv.h"

static int checks, failures;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void nop_write(void *ud, const char *b, size_t n) { (void)ud; (void)b; (void)n; }

static unsigned long long rnd_state;

static unsigned rnd(void)
{
	rnd_state = rnd_state * 6364136223846793005ULL + 1442695040888963407ULL;
	return (unsigned)(rnd_state >> 33);
}

static void *xmalloc(size_t n)
{
	void *p = calloc(1, n ? n : 1);
	if (!p) {
		fprintf(stderr, "test_resize: out of memory\n");
		exit(2);
	}
	return p;
}

/* ---- the model -------------------------------------------------------- */

static const struct cell default_blank = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };

static bool is_default_blank(struct cell c)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && c.bg == COL_DEFAULT_BG && !c.attr;
}

/* A row as the model holds it: n cells, its join, and on the main screen
 * whether a prompt begins in it (S9) */
struct mrow {
	struct cell *c;
	int n, join;
	bool mark;
};

struct model {
	int cols, rows, cap;
	struct mrow *hist, *pri, *alt; /* hist: nh rows, the oldest first */
	int nh;
	int64_t first;                 /* the number of the oldest row (H5) */
	struct vt_cursor c, saved_pri, saved_alt;
	bool alt_shown, pri_saved;
	int pri_y;                     /* S6 */
};

static struct mrow row_copy(const struct cell *c, int n, int join)
{
	struct mrow r = { xmalloc((size_t)(n ? n : 1) * sizeof *c), n, join, false };
	if (n)
		memcpy(r.c, c, (size_t)n * sizeof *c);
	return r;
}

/* The content of a row (1.1): up to the last cell that is written or no
 * default blank, the join at least */
static int content(const struct mrow *r)
{
	int n = r->n;
	while (n > 0 && is_default_blank(r->c[n - 1]))
		n--;
	return n > r->join ? n : r->join;
}

static void model_read(struct model *m, const struct vt *vt)
{
	memset(m, 0, sizeof *m);
	m->cols = vt->cols;
	m->rows = vt->rows;
	m->cap = vt->hist_cap;
	m->nh = vt->hist_count;
	m->first = vt_abs_first(vt);
	m->hist = xmalloc((size_t)(m->nh ? m->nh : 1) * sizeof *m->hist);
	for (int i = 0; i < m->nh; i++) {
		int len;
		const struct cell *l = vt_abs_line(vt, m->first + i, &len);
		m->hist[i] = row_copy(l, len, vt_abs_wraps(vt, m->first + i));
	}
	m->pri = xmalloc((size_t)m->rows * sizeof *m->pri);
	m->alt = xmalloc((size_t)m->rows * sizeof *m->alt);
	for (int y = 0; y < m->rows; y++) {
		m->pri[y] = row_copy(vt->pri[y]->c, m->cols, vt->pri[y]->wrap);
		m->pri[y].mark = vt->pri[y]->prompt;
		m->alt[y] = row_copy(vt->alt[y]->c, m->cols, vt->alt[y]->wrap);
	}
	m->c = vt->c;
	m->saved_pri = vt->saved_pri;
	m->saved_alt = vt->saved_alt;
	m->alt_shown = vt->mode & MODE_ALTSCREEN;
	m->pri_saved = vt->pri_saved;
	m->pri_y = vt->pri_y;
}

static void model_free(struct model *m)
{
	for (int i = 0; i < m->nh; i++)
		free(m->hist[i].c);
	for (int y = 0; y < m->rows; y++) {
		free(m->pri[y].c);
		free(m->alt[y].c);
	}
	free(m->hist);
	free(m->pri);
	free(m->alt);
}

/* R3: cut at W or padded with default blanks; a wide glyph cut in half
 * erased to a default blank; a join behind the cut cleared. pad: to W cells,
 * as a screen row; otherwise as a history row, its content (H1). */
static void cut(struct mrow *r, int W, bool pad)
{
	struct cell *c = xmalloc((size_t)W * sizeof *c);
	for (int x = 0; x < W; x++)
		c[x] = x < r->n ? r->c[x] : default_blank;
	if (r->n > W && (c[W - 1].attr & ATTR_WIDE))
		c[W - 1] = default_blank;
	free(r->c);
	r->c = c;
	if (r->join > W)
		r->join = 0;
	r->n = W;
	if (!pad)
		r->n = content(r);
}

/* C1: the column clamped; the wrap only at the same width and in a row that
 * was not clamped */
static void cursor_to(struct vt_cursor *c, int y, int W, int R, bool same)
{
	int cy = y < 0 ? 0 : y >= R ? R - 1 : y;
	c->wrapnext = c->wrapnext && same && cy == y;
	c->y = cy;
	if (c->x >= W)
		c->x = W - 1;
}

/* ---- another width: R1, R2 and R5 over the rows laid out --------------- */

/* An old row's cells of its line (1.1): before the join, or its content */
static int row_cells(const struct mrow *r)
{
	return r->join ? r->join : content(r);
}

static bool wide_at(const struct cell *c, int k, int n)
{
	return (c[k].attr & ATTR_WIDE) && k + 1 < n && (c[k + 1].attr & ATTR_WDUMMY);
}

static void put_row(struct mrow **out, int64_t *nout, int64_t *cap, struct mrow r)
{
	if (*nout + 1 > *cap)
		*out = realloc(*out, (size_t)(*cap *= 2) * sizeof **out);
	(*out)[(*nout)++] = r;
}

/* For A1: what a resize lost */
static bool model_lost;

/* Lays the first total old rows (the history's, then the screen's) out at W
 * as lines (R1, R2); the rows of a line that goes on past them are cut as R5
 * has it. Returns the rows, *nrows of them. */
static struct mrow *lay_out(const struct model *m, int W, int total, int64_t *nrows)
{
	const struct mrow **old = xmalloc((size_t)(total ? total : 1) * sizeof *old);
	for (int g = 0; g < total; g++)
		old[g] = g < m->nh ? &m->hist[g] : &m->pri[g - m->nh];
	struct mrow *out = xmalloc(sizeof *out);
	int64_t nout = 0, cap = 1;
	for (int g0 = 0; g0 < total;) {
		/* the line: its rows g0 .. g1, its cells */
		int g1 = g0;
		while (old[g1]->join && g1 + 1 < total)
			g1++;
		bool goes_on = old[g1]->join > 0; /* into the rows kept (R5) */
		if (goes_on) { /* R5: each row cut as R3 has it */
			for (int g = g0; g <= g1; g++) {
				struct mrow r = row_copy(old[g]->c, old[g]->n, old[g]->join);
				model_lost |= content(&r) > W; /* for A1 */
				cut(&r, W, false);
				put_row(&out, &nout, &cap, r);
			}
			break;
		}
		int n = 0;
		for (int g = g0; g <= g1; g++)
			n += row_cells(old[g]);
		struct cell *c = xmalloc((size_t)(n ? n : 1) * sizeof *c);
		int at = 0;
		for (int g = g0; g <= g1; g++) {
			int rn = row_cells(old[g]);
			if (rn)
				memcpy(c + at, old[g]->c, (size_t)rn * sizeof *c);
			at += rn;
		}
		bool empty_end = g1 > g0 && row_cells(old[g1]) == 0;
		/* R1, R2: the cells fill rows of W from the left */
		struct cell *buf = xmalloc((size_t)W * sizeof *buf);
		int x = 0;
		for (int k = 0; k < n;) {
			int wd = wide_at(c, k, n) ? 2 : 1;
			if (wd > W) { /* R2: dropped */
				k += wd;
				continue;
			}
			if (x + wd > W) {
				put_row(&out, &nout, &cap, row_copy(buf, x, x));
				x = 0;
			}
			for (int j = 0; j < wd; j++)
				buf[x + j] = c[k + j];
			x += wd;
			k += wd;
		}
		if (empty_end && x) /* R1: it ends in an empty row still */
			put_row(&out, &nout, &cap, row_copy(buf, x, x)), x = 0;
		put_row(&out, &nout, &cap, row_copy(buf, x, 0));
		free(buf);
		free(c);
		g0 = g1 + 1;
	}
	free(old);
	*nrows = nout;
	return out;
}

static void model_reflow(struct model *m, int W, int R)
{
	/* 2.6 as at the same width: e, c, V1 to V4 */
	int c = m->alt_shown ? m->pri_y : m->c.y, e = c;
	for (int y = m->rows - 1; y > c; y--)
		if (content(&m->pri[y])) {
			e = y;
			break;
		}
	/* P3: p, the lowest marked row at or above the cursor's; 0 without one */
	int p = 0;
	for (int y = c; y > 0 && !p; y--)
		if (m->pri[y].mark)
			p = y;
	int64_t t = 0;                                 /* V1 */
	t -= R > m->rows ? R - m->rows : 0;            /* V2 */
	if (t < e - (R - 1))                           /* V3 */
		t = e - (R - 1);
	if (t > c)                                     /* V4 */
		t = c;
	/* the rows before k are laid out: those above the prompt (P3), and those
	 * V3 moves into the history (R1); h counts the rows that gives */
	int k = t > p ? (int)t : p;
	int64_t h;
	struct mrow *rows = lay_out(m, W, m->nh + k, &h);
	if (t < k - h)                                 /* V3's p - h; t <= p there */
		t = k - h;
	int pull = (int)(k - t);                       /* P4: of them above row k */
	int64_t top = h - pull, nh = top < m->cap ? top : m->cap;

	/* the history: the rows before the screen, the oldest beyond the limit
	 * gone (H3); the oldest kept its number, and they count on (H5) */
	for (int i = 0; i < m->nh; i++)
		free(m->hist[i].c);
	free(m->hist);
	m->hist = xmalloc((size_t)(nh ? nh : 1) * sizeof *m->hist);
	for (int64_t i = 0; i < nh; i++) {
		m->hist[i] = rows[top - nh + i];
		m->hist[i].n = content(&m->hist[i]); /* H1 */
	}
	model_lost |= top - nh > 0; /* for A1 */
	if (m->cap)
		m->first += top - nh;
	m->nh = (int)nh;
	/* the screen: the last rows laid out (V2, P4), without a mark (P2); then
	 * its own rows from k on cut (R4), each with its mark; new ones blank
	 * (V5); I3 */
	struct mrow *np = xmalloc((size_t)R * sizeof *np);
	for (int y = 0; y < R; y++) {
		int g = y - pull + k;
		if (y < pull) {
			np[y] = rows[top + y];
		} else if (g < m->rows) {
			np[y] = row_copy(m->pri[g].c, m->pri[g].n, m->pri[g].join);
			np[y].mark = m->pri[g].mark;
			model_lost |= content(&np[y]) > W;
		} else {
			np[y] = row_copy(NULL, 0, 0);
		}
		cut(&np[y], W, true);
	}
	np[R - 1].join = 0;
	for (int64_t i = 0; i < h; i++)
		if (i < top - nh)
			free(rows[i].c);
	free(rows);
	for (int y = 0; y < m->rows; y++)
		free(m->pri[y].c);
	free(m->pri);
	m->pri = np;

	/* the alternate screen: R3, X1 */
	struct vt_cursor *ac = m->alt_shown ? &m->c : &m->saved_alt;
	int ashift = ac->y > R - 1 ? ac->y - (R - 1) : 0;
	struct mrow *na = xmalloc((size_t)R * sizeof *na);
	for (int y = 0; y < R; y++) {
		if (y + ashift < m->rows)
			na[y] = row_copy(m->alt[y + ashift].c, m->cols, m->alt[y + ashift].join);
		else
			na[y] = row_copy(NULL, 0, 0);
		cut(&na[y], W, true);
	}
	na[R - 1].join = 0;
	for (int y = 0; y < m->rows; y++)
		free(m->alt[y].c);
	free(m->alt);
	m->alt = na;

	/* the cursors with their rows: C1, C2, X1, X2 */
	if (m->alt_shown) {
		cursor_to(&m->c, m->c.y - ashift, W, R, false);
		m->pri_y = (int)(m->pri_y - t);
	} else {
		cursor_to(&m->c, (int)(m->c.y - t), W, R, false);
	}
	cursor_to(&m->saved_alt, m->saved_alt.y - ashift, W, R, false);
	cursor_to(&m->saved_pri, m->pri_saved ? (int)(m->saved_pri.y - t) : m->saved_pri.y, W, R,
		  false);
	m->cols = W;
	m->rows = R;
}

static void model_resize(struct model *m, int W, int R)
{
	if (W != m->cols) {
		model_reflow(m, W, R);
		return;
	}
	bool same = true;
	/* 2.6: e, the last row with content or the cursor's, before the resize */
	int c = m->alt_shown ? m->pri_y : m->c.y, e = c;
	for (int y = m->rows - 1; y > c; y--)
		if (content(&m->pri[y])) {
			e = y;
			break;
		}
	/* H2: at the same width the rows stay as they are */
	for (int i = 0; i < m->nh; i++)
		cut(&m->hist[i], W, false);
	for (int y = 0; y < m->rows; y++) {
		cut(&m->pri[y], W, true);
		cut(&m->alt[y], W, true);
	}
	int64_t t = 0;                                 /* V1 */
	t -= R > m->rows ? R - m->rows : 0;            /* V2 */
	if (t < e - (R - 1))                           /* V3 */
		t = e - (R - 1);
	if (t < -m->nh)
		t = -m->nh;
	if (t > c)                                     /* V4 */
		t = c;

	/* the rows from t on: those of the history from its end, the screen's,
	 * new ones (V5) */
	struct mrow *np = xmalloc((size_t)R * sizeof *np);
	for (int y = 0; y < R; y++) {
		int64_t g = t + y;
		if (g < 0) {
			struct mrow *h = &m->hist[m->nh + g];
			np[y] = row_copy(h->c, h->n, h->join);
			cut(&np[y], W, true);
		} else if (g < m->rows) {
			np[y] = row_copy(m->pri[g].c, W, m->pri[g].join);
			np[y].mark = m->pri[g].mark; /* P2: its row's */
		} else {
			np[y] = row_copy(NULL, 0, 0);
			cut(&np[y], W, true);
		}
	}
	np[R - 1].join = 0; /* I3 */
	/* the history: what the screen took back goes, what it left comes in
	 * (H1), the oldest beyond the limit go (H3) */
	int keep = t < 0 ? m->nh + (int)t : m->nh, push = t > 0 ? (int)t : 0;
	if (m->cap == 0)
		push = 0;
	int nn = keep + push, drop = nn > m->cap ? nn - m->cap : 0;
	struct mrow *nh = xmalloc((size_t)(nn ? nn : 1) * sizeof *nh);
	for (int i = 0; i < keep; i++)
		nh[i] = m->hist[i];
	for (int i = keep; i < m->nh; i++)
		free(m->hist[i].c);
	for (int i = 0; i < push; i++) {
		nh[keep + i] = m->pri[i];
		nh[keep + i].n = content(&nh[keep + i]);
		m->pri[i].c = NULL;
	}
	for (int i = 0; i < drop; i++)
		free(nh[i].c);
	memmove(nh, nh + drop, (size_t)(nn - drop) * sizeof *nh);
	free(m->hist);
	m->hist = nh;
	/* H5: the rows count on as they move, the oldest kept its number */
	if (m->cap)
		m->first += t < 0 ? 0 : drop;
	m->nh = nn - drop;
	for (int y = 0; y < m->rows; y++)
		free(m->pri[y].c);
	free(m->pri);
	m->pri = np;

	/* X1: the alternate screen keeps its top rows, but for its cursor's */
	struct vt_cursor *ac = m->alt_shown ? &m->c : &m->saved_alt;
	int ashift = ac->y > R - 1 ? ac->y - (R - 1) : 0;
	struct mrow *na = xmalloc((size_t)R * sizeof *na);
	for (int y = 0; y < R; y++) {
		if (y + ashift < m->rows) {
			na[y] = row_copy(m->alt[y + ashift].c, W, m->alt[y + ashift].join);
		} else {
			na[y] = row_copy(NULL, 0, 0);
			cut(&na[y], W, true);
		}
	}
	na[R - 1].join = 0;
	for (int y = 0; y < m->rows; y++)
		free(m->alt[y].c);
	free(m->alt);
	m->alt = na;

	/* the cursors: C1, C2, X1, X2 */
	if (m->alt_shown) {
		cursor_to(&m->c, m->c.y - ashift, W, R, same);
		cursor_to(&m->saved_alt, m->saved_alt.y - ashift, W, R, same);
		m->pri_y = (int)(m->pri_y - t);
	} else {
		cursor_to(&m->c, (int)(m->c.y - t), W, R, same);
		cursor_to(&m->saved_alt, m->saved_alt.y - ashift, W, R, same);
	}
	cursor_to(&m->saved_pri, m->pri_saved ? (int)(m->saved_pri.y - t) : m->saved_pri.y, W, R,
		  same);
	m->cols = W;
	m->rows = R;
}

/* ---- comparison --------------------------------------------------------- */

static bool same_cells(const struct cell *a, const struct cell *b, int n)
{
	for (int x = 0; x < n; x++)
		if (a[x].cp != b[x].cp || a[x].fg != b[x].fg || a[x].bg != b[x].bg ||
		    a[x].attr != b[x].attr || a[x].ul != b[x].ul)
			return false;
	return true;
}

static bool same_cursor(const struct vt_cursor *a, const struct vt_cursor *b)
{
	return a->x == b->x && a->y == b->y && a->wrapnext == b->wrapnext;
}

/* NULL, or what differs between the model and the VT core */
static const char *differs(const struct model *m, const struct vt *vt)
{
	static char why[128];
	if (m->cols != vt->cols || m->rows != vt->rows)
		return "the size";
	if (m->nh != vt->hist_count || m->first != vt_abs_first(vt)) {
		snprintf(why, sizeof why, "the history: %d rows from %lld, vt.c %d from %lld", m->nh,
			 (long long)m->first, vt->hist_count, (long long)vt_abs_first(vt));
		return why;
	}
	for (int i = 0; i < m->nh; i++) {
		int len;
		int64_t abs = vt_abs_first(vt) + i;
		const struct cell *l = vt_abs_line(vt, abs, &len);
		if (len != m->hist[i].n || vt_abs_wraps(vt, abs) != m->hist[i].join ||
		    !same_cells(l, m->hist[i].c, len)) {
			snprintf(why, sizeof why, "history row %d: %d cells join %d, vt.c %d join %d", i,
				 m->hist[i].n, m->hist[i].join, len, vt_abs_wraps(vt, abs));
			return why;
		}
	}
	for (int y = 0; y < m->rows; y++) {
		if (m->pri[y].join != vt->pri[y]->wrap || !same_cells(m->pri[y].c, vt->pri[y]->c, m->cols)) {
			snprintf(why, sizeof why, "main row %d", y);
			return why;
		}
		if (m->pri[y].mark != vt->pri[y]->prompt) {
			snprintf(why, sizeof why, "the mark of main row %d: %d, vt.c %d", y,
				 m->pri[y].mark, vt->pri[y]->prompt);
			return why;
		}
		if (m->alt[y].join != vt->alt[y]->wrap || !same_cells(m->alt[y].c, vt->alt[y]->c, m->cols)) {
			snprintf(why, sizeof why, "alternate row %d", y);
			return why;
		}
	}
	if (!same_cursor(&m->c, &vt->c))
		return "the cursor";
	if (!same_cursor(&m->saved_pri, &vt->saved_pri) || m->pri_saved != vt->pri_saved)
		return "the saved cursor";
	if (!same_cursor(&m->saved_alt, &vt->saved_alt))
		return "the alternate screen's saved cursor";
	if (m->alt_shown && m->pri_y != vt->pri_y)
		return "the row behind the alternate screen (S6)";
	return NULL;
}

/* What the modules take from the VT core (RULES.md VT1, VT2), over every cell
 * of the history and both screens: code point 0 in a right half and nowhere
 * else, no control, DEL or C1 control, and in a UTF-8 locale no character
 * without width. NULL, or where it breaks. */
static const char *cells_promise(const struct vt *vt, char *why, size_t cap)
{
	int64_t first = vt_abs_first(vt);
	for (int64_t a = first; a < first + vt->hist_count + 2 * vt->rows; a++) {
		int n;
		const struct cell *l;
		const char *where;
		if (a < first + vt->hist_count + vt->rows)
			l = vt_abs_line(vt, a, &n), where = "row";
		else
			l = vt->alt[a - first - vt->hist_count - vt->rows]->c, n = vt->cols,
			where = "alternate screen row";
		for (int x = 0; l && x < n; x++) {
			struct cell c = l[x];
			bool bad1 = (c.cp == 0) != !!(c.attr & ATTR_WDUMMY);
			bool bad2 = c.cp && (c.cp < 0x20 || (c.cp >= 0x7f && c.cp < 0xa0) ||
					     wcwidth((wchar_t)c.cp) == 0);
			if (bad1 || bad2) {
				snprintf(why, cap, "%s %lld column %d: U+%04X attr %#x breaks %s", where,
					 (long long)(a - first), x, (unsigned)c.cp, c.attr,
					 bad1 ? "VT1" : "VT2");
				return why;
			}
		}
	}
	return NULL;
}

/* ---- random states ------------------------------------------------------ */

#define X20 "xxxxxxxxxxxxxxxxxxxx"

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
	"\033D", "\033E", "\033M", "\033[!p", "\033c",
	"\033[L", "\033[M", "\033[S", "\033[T", "\033[2S",
	"\033[2;4r", "\033[1;2r", "\033[r", "\033[3J",
	"\033[?1049h", "\033[?1049l", "\033[?47h", "\033[?47l", "\033[?1047h", "\033[?1047l",
	X20 "\033[2K\033[A", X20 "\033[A\033[2K\033[H", X20 "\r\n", "xxxxxxxxx\r\n",
	"\r\033[2K\033[99G\xe6\xbc\xa2\033[2K\033[A", /* a row that goes on over blanks (J2) */
	/* a prompt marked (P1): alone, in a new row, behind text, with options */
	"\033]133;A\007", "\033]133;A\033\\", "\r\n\033]133;A\007> ", "\r\n\033]133;A\007> ",
	X20 "\r\n\033]133;A;click_events=1\033\\> abc", "\033]133;A;k=s\007",
};

static void w(struct vt *vt, const char *s)
{
	vt_write(vt, s, strlen(s));
}

static void output(struct vt *vt, int ops)
{
	for (int i = 0; i < ops; i++)
		w(vt, frags[rnd() % (sizeof frags / sizeof *frags)]);
}

static struct vt *random_state(void)
{
	static const struct vt_callbacks cb = { .write = nop_write };
	int cols = 1 + (int)(rnd() % 14), rows = 1 + (int)(rnd() % 6);
	int hist = rnd() % 2 ? (int)(rnd() % 4) : (int)(rnd() % 24);
	struct vt *vt = vt_new(cols, rows, hist, &cb);
	if (!vt)
		exit(2);
	output(vt, (int)(rnd() % 90));
	/* now and then lines that wrap, more of them than the screen has rows:
	 * a full screen */
	if (rnd() % 4 == 0)
		for (int i = 0; i < rows + 2; i++)
			w(vt, "\r\n" X20);
	return vt;
}

/* VT1, VT2 where they can break: every control and C1 control, and code points
 * without width (combining, format, variation selectors, tags), alone and
 * after text, with resizes and the alternate screen between. */
static void cells_kinds(void)
{
	static const struct vt_callbacks cb = { .write = nop_write };
	struct vt *vt = vt_new(40, 12, 200, &cb);
	static const uint32_t ranges[][2] = {
		{ 1, 0x1f }, { 0x7f, 0x9f }, { 0xad, 0xad }, { 0x300, 0x36f }, { 0x600, 0x605 },
		{ 0x1160, 0x11ff }, { 0x2000, 0x206f }, { 0xfe00, 0xfe0f }, { 0xfeff, 0xfeff },
		{ 0xfff9, 0xfffb }, { 0x1f3fb, 0x1f3ff }, { 0xe0001, 0xe007f }, { 0xe0100, 0xe01ef },
		{ 0x4e00, 0x4e10 },
	};
	char why[256];
	const char *bad = NULL;
	unsigned seed = 7;
	for (int pass = 0; pass < 4 && !bad; pass++)
		for (size_t i = 0; i < sizeof ranges / sizeof *ranges && !bad; i++)
			for (uint32_t c = ranges[i][0]; c <= ranges[i][1] && !bad; c++) {
				/* those that begin a sequence would swallow what follows */
				if (c == 0x18 || c == 0x1a || c == 0x1b || c == 0x90 || c == 0x98 ||
				    (c >= 0x9b && c <= 0x9f))
					continue;
				seed = seed * 1103515245u + 12345u;
				unsigned k = seed >> 16;
				char b[16];
				size_t n = 0;
				if (k % 3 == 0)
					b[n++] = (char)('a' + k % 26);
				if (c < 0x80)
					b[n++] = (char)c;
				else if (c < 0x800)
					b[n++] = (char)(0xc0 | c >> 6), b[n++] = (char)(0x80 | (c & 63));
				else if (c < 0x10000)
					b[n++] = (char)(0xe0 | c >> 12), b[n++] = (char)(0x80 | (c >> 6 & 63)),
					b[n++] = (char)(0x80 | (c & 63));
				else
					b[n++] = (char)(0xf0 | c >> 18), b[n++] = (char)(0x80 | (c >> 12 & 63)),
					b[n++] = (char)(0x80 | (c >> 6 & 63)), b[n++] = (char)(0x80 | (c & 63));
				vt_write(vt, b, n);
				if (k % 97 == 0)
					vt_resize(vt, 2 + (int)(k / 97 % 60), 2 + (int)(k / 31 % 20));
				if (k % 211 == 0)
					w(vt, "\033[?1049h");
				if (k % 223 == 0)
					w(vt, "\033[?1049l");
				if (k % 13 == 0)
					bad = cells_promise(vt, why, sizeof why);
			}
	if (!bad)
		bad = cells_promise(vt, why, sizeof why);
	CHECK(!bad);
	if (bad)
		fprintf(stderr, "test_resize: %s\n", bad);
	vt_free(vt);
}

/* The lines of the history and the main screen with their cells (1.1), up to
 * the last that has any: n of them, each its cells in a row of its own */
static struct mrow *lines_of(const struct vt *vt, int *n)
{
	int64_t first = vt_abs_first(vt), end = first + vt->hist_count + vt->rows;
	struct mrow *ls = xmalloc((size_t)(end - first) * sizeof *ls);
	int nl = 0, last = 0;
	for (int64_t a = first; a < end;) {
		struct cell *c = xmalloc((size_t)(end - a) * (size_t)vt->cols * sizeof *c);
		int k = 0;
		for (bool more = true; more && a < end; a++) {
			/* the main screen's rows, also behind the alternate one */
			int len, y = (int)(a - first - vt->hist_count);
			const struct cell *l = y >= 0 ? vt->pri[y]->c : vt_abs_line(vt, a, &len);
			if (y >= 0)
				len = vt->cols;
			struct mrow r = { (struct cell *)l, len, y >= 0 ? vt->pri[y]->wrap :
								     vt_abs_wraps(vt, a), false };
			int rn = row_cells(&r);
			memcpy(c + k, l, (size_t)rn * sizeof *c);
			k += rn;
			more = r.join > 0;
		}
		ls[nl++] = (struct mrow){ c, k, 0, false };
		if (k)
			last = nl;
	}
	for (int i = last; i < nl; i++)
		free(ls[i].c);
	*n = last;
	return ls;
}

/* A1: through other widths of two columns at least, at the same height and
 * nothing written, back at the start: the same lines with the same cells,
 * where the model says no row went off the history or below the screen on
 * the way, and no row of the main screen lost cells to a cut (R4). NULL, or what
 * differs; *tried whether it was checked. */
static const char *width_and_back(struct vt *vt, bool *tried)
{
	int n0, n1;
	struct mrow *before = lines_of(vt, &n0);
	int W = vt->cols, R = vt->rows;
	bool lost = false;
	for (int k = 1 + (int)(rnd() % 3); k >= 0; k--) {
		int w = k ? 2 + (int)(rnd() % 16) : W;
		struct model m;
		model_read(&m, vt);
		model_lost = false;
		model_resize(&m, w, R);
		lost |= model_lost;
		model_free(&m);
		vt_resize(vt, w, R);
	}
	struct mrow *after = lines_of(vt, &n1);
	const char *why = NULL;
	*tried = !lost;
	if (*tried && n0 != n1)
		why = "the number of lines";
	for (int i = 0; *tried && !why && i < n0; i++)
		if (before[i].n != after[i].n || !same_cells(before[i].c, after[i].c, before[i].n))
			why = "the cells of a line";
	for (int i = 0; i < n0; i++)
		free(before[i].c);
	for (int i = 0; i < n1; i++)
		free(after[i].c);
	free(before);
	free(after);
	return why;
}

int main(void)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	{ /* without UTF-8 every rule for wide glyphs passed untested */
		static const struct vt_callbacks cb = { .write = nop_write };
		struct vt *vt = vt_new(4, 1, 0, &cb);
		w(vt, "\xe6\xbc\xa2");
		CHECK(vt->pri[0]->c[0].attr & ATTR_WIDE);
		vt_free(vt);
	}
	const char *env = getenv("MODEL_SEEDS");
	long rounds = env ? atol(env) : 20000, bad = 0, bad_a1 = 0, a1_tried = 0;
	for (long round = 0; round < rounds; round++) {
		rnd_state = (unsigned long long)(round + 1) * 0x9E3779B97F4A7C15ULL;
		struct vt *vt = random_state();
		int steps = 1 + (int)(rnd() % 4);
		for (int step = 0; step < steps; step++) {
			if (step && rnd() % 2)
				output(vt, (int)(rnd() % 20));
			int W = vt->cols, R = vt->rows;
			/* the same width or height now and then, and the same size (A4) */
			if (rnd() % 3)
				W = 1 + (int)(rnd() % 16);
			if (rnd() % 3)
				R = 1 + (int)(rnd() % 8);
			if (rnd() % 4 == 0) /* scrolled back: a resize resets the view */
				vt_scroll_view(vt, 1 + (int)(rnd() % 4));
			struct model m;
			model_read(&m, vt);
			model_resize(&m, W, R);
			bool ok = vt_resize(vt, W, R);
			char pwhy[256];
			const char *why = !ok ? "out of memory" : differs(&m, vt);
			if (!why)
				why = cells_promise(vt, pwhy, sizeof pwhy);
			model_free(&m);
			if (why) {
				if (bad++ < 5)
					fprintf(stderr, "test_resize: round %ld, step %d to %dx%d: %s\n",
						round, step, W, R, why);
				break;
			}
		}
		bool tried;
		const char *why = width_and_back(vt, &tried);
		a1_tried += tried;
		if (why && bad_a1++ < 5)
			fprintf(stderr, "test_resize: round %ld, A1: %s\n", round, why);
		vt_free(vt);
	}
	CHECK(bad == 0);
	CHECK(bad_a1 == 0);
	CHECK(a1_tried > rounds / 4); /* A1 held for more than a few */
	cells_kinds();
	printf("test_resize: %ld rounds, A1 on %ld; %d/%d checks passed\n", rounds, a1_tried,
	       checks - failures, checks);
	return failures ? 1 : 0;
}
