/* test_reflow.c - vt_resize() against a model of docs/RESIZE.md.
 *
 * The model is written from the rules, not from vt.c: slow and plain, one line
 * at a time. A random state is made by random output on a VT core that was
 * never resized, so at the first resize no place of 2.9 holds and every place
 * comes from the state; then up to four resizes, with output between them now and then, and
 * after each the model's screen, history and cursors are compared with what
 * vt_resize() gave. Rules: 1.1 (content, lines), L1 to L6, C1 to C5, V1 to
 * V6, I3, H1, H3, X2, K1 to K5, A4.
 *
 * What it reports goes to BUGS.md or is fixed on its own; it is not changed
 * here to fit the code. MODEL_SEEDS sets the rounds (default 20000),
 * MODEL_SHOW=n prints round n in full, with the places the model and vt.c
 * kept after each resize. */
#define _GNU_SOURCE
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vt.h"

static int checks, failures;

/* The model a second time with what BUGS.md says vt.c does instead: H1 (a row
 * of the history before the last of its line keeps its own tail), L6 (the
 * blanks before a wide glyph that goes at one column stay) and C5 (at the same
 * width a saved cursor moved onto the screen keeps its wrap). A round that
 * differs from the rules only so is counted and shown, not failed; one that
 * differs from both fails. A fix takes its part out of here. */
static bool as_bugs;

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
		fprintf(stderr, "test_reflow: out of memory\n");
		exit(2);
	}
	return p;
}

/* ---- 1.1 ---------------------------------------------------------------- */

static struct cell tail_blank(uint32_t tail)
{
	return (struct cell){ ' ', COL_DEFAULT_FG, tail, 0 };
}

static bool is_tail_blank(struct cell c, uint32_t tail)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && c.bg == tail && !c.attr;
}

/* An old row as the state shows it, its cells to its width with tail blanks
 * behind what the history keeps. */
struct orow {
	struct cell *c;
	int w, join;
	uint32_t tail;
	int content;      /* 1.1 */
	int line, off;    /* its line, and the content cells of the rows before */
};

static int row_content(const struct cell *c, int w, int join, uint32_t tail)
{
	if (join)
		return join;
	int e = 0;
	for (int x = 0; x < w; x++)
		if ((c[x].attr & ATTR_TEXT) || !is_tail_blank(c[x], tail))
			e = x + 1;
	return e;
}

/* A line: its content and tail, whether it ends empty, its old rows. */
struct line {
	struct cell *c;
	int len;
	uint32_t tail;
	bool ends_empty;
	int first, rows;     /* old rows */
	/* laid out (2.4): where each content cell went, -1 for not placed */
	int *at_row, *at_col;
	int nrow0, nrows;    /* its new rows in the document */
	int last_f;          /* content cells placed in its last row, 0 if it ends empty */
};

/* The new document's rows */
struct nrow {
	struct cell *c;
	int join;
	uint32_t tail;
};

struct model {
	int ocols, orows, H;  /* old width, height, history rows */
	struct orow *o;       /* H + orows */
	struct line *l;
	int nl;
	int W;
	struct nrow *n;
	int nn, ncap;
};

static void read_state(struct model *m, const struct vt *vt)
{
	m->ocols = vt->cols;
	m->orows = vt->rows;
	m->H = vt->hist_count;
	m->o = xmalloc((size_t)(m->H + m->orows) * sizeof *m->o);
	int64_t first = vt_abs_first(vt);
	for (int g = 0; g < m->H + m->orows; g++) {
		struct orow *r = &m->o[g];
		r->w = m->ocols;
		r->c = xmalloc((size_t)r->w * sizeof *r->c);
		if (g < m->H) {
			int len;
			const struct cell *src = vt_abs_line(vt, first + g, &len);
			r->tail = vt_abs_tail(vt, first + g);
			r->join = vt_abs_wraps(vt, first + g);
			for (int x = 0; x < r->w; x++)
				r->c[x] = src && x < len ? src[x] : tail_blank(r->tail);
		} else {
			const struct row *row = vt->pri[g - m->H];
			r->tail = row->tail;
			r->join = row->wrap;
			memcpy(r->c, row->c, (size_t)r->w * sizeof *r->c);
		}
		r->content = row_content(r->c, r->w, r->join, r->tail);
	}
	/* lines: a longest run of rows in which each but the last has a join */
	m->l = xmalloc((size_t)(m->H + m->orows) * sizeof *m->l);
	m->nl = 0;
	for (int g = 0; g < m->H + m->orows;) {
		struct line *l = &m->l[m->nl];
		l->first = g;
		int len = 0, k = g;
		for (;;) {
			m->o[k].line = m->nl;
			m->o[k].off = len;
			len += m->o[k].content;
			if (!m->o[k].join || k + 1 == m->H + m->orows)
				break;
			k++;
		}
		l->rows = k - g + 1;
		l->len = len;
		l->c = xmalloc((size_t)(len ? len : 1) * sizeof *l->c);
		for (int j = g, p = 0; j <= k; j++)
			for (int x = 0; x < m->o[j].content; x++)
				l->c[p++] = m->o[j].c[x];
		l->tail = m->o[k].tail;
		l->ends_empty = l->rows > 1 && m->o[k].content == 0;
		m->nl++;
		g = k + 1;
	}
}

/* ---- 2.4 ---------------------------------------------------------------- */

static struct nrow *new_row(struct model *m, uint32_t tail)
{
	if (m->nn == m->ncap) {
		m->ncap = m->ncap ? 2 * m->ncap : 64;
		m->n = realloc(m->n, (size_t)m->ncap * sizeof *m->n);
		if (!m->n)
			exit(2);
	}
	struct nrow *r = &m->n[m->nn++];
	r->c = xmalloc((size_t)m->W * sizeof *r->c);
	for (int x = 0; x < m->W; x++)
		r->c[x] = tail_blank(tail);
	r->join = 0;
	r->tail = tail;
	return r;
}

static void lay_out(struct model *m, struct line *l)
{
	int W = m->W, len = l->len;
	bool ends_empty = l->ends_empty;
	l->at_row = xmalloc((size_t)(len ? len : 1) * sizeof *l->at_row);
	l->at_col = xmalloc((size_t)(len ? len : 1) * sizeof *l->at_col);
	bool *placed = xmalloc((size_t)(len ? len : 1));
	for (int i = 0; i < len; i++)
		placed[i] = true;
	/* L6: at one column wide glyphs are not placed; one that ended the line
	 * takes the tail blanks before it out of the content too, and where they
	 * began a row the line ends empty */
	if (W == 1) {
		for (int i = 0; i < len; i++)
			if (l->c[i].attr & (ATTR_WIDE | ATTR_WDUMMY))
				placed[i] = false;
		if (len && (l->c[len - 1].attr & ATTR_WDUMMY) && !as_bugs) {
			int e = len;
			while (e > 0 && !placed[e - 1])
				e--;
			int b = e;
			while (b > 0 && !(l->c[b - 1].attr & ATTR_TEXT) &&
			       is_tail_blank(l->c[b - 1], l->tail))
				b--;
			for (int i = b; i < e; i++)
				placed[i] = false;
			if (b < e)
				ends_empty = true; /* each blank began a row at W = 1 */
		}
	}
	int nplaced = 0;
	for (int i = 0; i < len; i++)
		nplaced += placed[i];
	l->nrow0 = m->nn;
	/* L4: no content placed, one row */
	if (!nplaced) {
		new_row(m, l->tail);
		for (int i = 0; i < len; i++)
			l->at_row[i] = l->at_col[i] = -1;
		l->nrows = 1;
		l->last_f = 0;
		free(placed);
		return;
	}
	struct nrow *r = new_row(m, l->tail);
	int col = 0;
	for (int i = 0; i < len; i++) {
		if (!placed[i]) {
			l->at_row[i] = l->at_col[i] = -1;
			continue;
		}
		int w = (l->c[i].attr & ATTR_WIDE) ? 2 : 1;
		if (l->c[i].attr & ATTR_WDUMMY) { /* with its left half */
			l->at_row[i] = l->at_row[i - 1];
			l->at_col[i] = l->at_col[i - 1] + 1;
			continue;
		}
		if (col + w > W) { /* L2 */
			r->join = col;
			r = new_row(m, l->tail);
			col = 0;
		}
		r->c[col] = l->c[i];
		if (w == 2)
			r->c[col + 1] = l->c[i + 1];
		l->at_row[i] = m->nn - 1;
		l->at_col[i] = col;
		col += w;
	}
	/* L3 */
	if (ends_empty) {
		r->join = col;
		new_row(m, l->tail);
		l->last_f = 0;
	} else {
		l->last_f = col;
	}
	l->nrows = m->nn - l->nrow0;
	free(placed);
}

/* The same width: nothing is laid out (2.4), the rows are the old rows, each
 * with its own tail but for H1: a row of the history before the last of its
 * line shows the line's tail. */
static void keep_layout(struct model *m)
{
	for (int g = 0; g < m->H + m->orows; g++) {
		const struct orow *o = &m->o[g];
		const struct line *l = &m->l[o->line];
		bool inner_hist = g < m->H && g < l->first + l->rows - 1 && !as_bugs;
		struct nrow *r = new_row(m, inner_hist ? l->tail : o->tail);
		memcpy(r->c, o->c, (size_t)m->W * sizeof *r->c);
		r->join = o->join;
		if (inner_hist) /* its gap cell too */
			for (int x = o->join; x < m->W; x++)
				r->c[x] = tail_blank(l->tail);
	}
	for (int i = 0; i < m->nl; i++) {
		struct line *l = &m->l[i];
		l->at_row = xmalloc((size_t)(l->len ? l->len : 1) * sizeof *l->at_row);
		l->at_col = xmalloc((size_t)(l->len ? l->len : 1) * sizeof *l->at_col);
		for (int g = l->first; g < l->first + l->rows; g++)
			for (int x = 0; x < m->o[g].content; x++) {
				l->at_row[m->o[g].off + x] = g;
				l->at_col[m->o[g].off + x] = x;
			}
		l->nrow0 = l->first;
		l->nrows = l->rows;
		l->last_f = l->ends_empty ? 0 : m->o[l->first + l->rows - 1].content;
	}
}

/* ---- 2.5 ---------------------------------------------------------------- */

/* C1: an old place to its line and line position */
static void c1(const struct model *m, int g, int x, bool pending, int *line, int *pos)
{
	const struct orow *r = &m->o[g];
	if (pending)
		x = m->ocols;
	*line = r->line;
	*pos = r->join ? r->off + (x < r->join ? x : r->join) : r->off + x;
}

/* C2, C3: a line position to a new row and column, whether a wrap waits, and
 * the column before the last one stopped it (K1: past the last one as far as
 * it goes) */
static void c23(const struct model *m, int line, int pos, bool autowrap, int *row, int *col,
		bool *pending, int *far)
{
	const struct line *l = &m->l[line];
	*pending = false;
	if (pos < l->len) {
		for (int i = pos; i < l->len; i++)
			if (l->at_row[i] >= 0) {
				*row = l->at_row[i];
				*col = *far = l->at_col[i];
				return;
			}
		pos = l->len; /* none placed after it: C3 */
	}
	int d = pos - l->len, f = l->last_f, W = m->W;
	*row = l->nrow0 + l->nrows - 1;
	*far = f + d;
	if (f + d < W) {
		*col = f + d;
	} else {
		*col = W - 1;
		*pending = f == W && autowrap;
	}
}

/* A place at old row g, column x (cols for a wrap pending), to the new
 * document: by C1 to C3 for another width; at the same width it keeps its
 * column and its wrap, and only its row moves (2.5, V) */
static void map_far(const struct model *m, int g, int x, bool wrap, bool autowrap, int *row,
		    int *col, bool *pending, int *far)
{
	if (m->W == m->ocols) {
		*row = g;
		*col = x < m->W ? x : m->W - 1;
		*pending = wrap;
		*far = wrap ? m->W : x;
		return;
	}
	int line, pos;
	c1(m, g, x, wrap, &line, &pos);
	c23(m, line, pos, autowrap, row, col, pending, far);
}

static void map(const struct model *m, int g, int x, bool wrap, bool autowrap, int *row,
		int *col, bool *pending)
{
	int far;
	map_far(m, g, x, wrap, autowrap, row, col, pending, &far);
}

static void free_model(struct model *m)
{
	for (int g = 0; g < m->H + m->orows; g++)
		free(m->o[g].c);
	for (int i = 0; i < m->nl; i++) {
		free(m->l[i].c);
		free(m->l[i].at_row);
		free(m->l[i].at_col);
	}
	for (int i = 0; i < m->nn; i++)
		free(m->n[i].c);
	free(m->o);
	free(m->l);
	free(m->n);
}

/* ---- the comparison ------------------------------------------------------ */

static const char *same_row(const struct cell *a, int join_a, uint32_t tail_a,
			    const struct cell *b, int join_b, uint32_t tail_b, int w)
{
	static char why[96];
	if (join_a != join_b || tail_a != tail_b) {
		snprintf(why, sizeof why, "join %d tail %u, model join %d tail %u", join_a,
			 (unsigned)tail_a, join_b, (unsigned)tail_b);
		return why;
	}
	for (int x = 0; x < w; x++)
		if (a[x].cp != b[x].cp || a[x].fg != b[x].fg || a[x].bg != b[x].bg ||
		    a[x].attr != b[x].attr) {
			snprintf(why, sizeof why, "column %d: U+%04X bg %u attr %#x, model U+%04X bg %u attr %#x",
				 x, (unsigned)a[x].cp, (unsigned)a[x].bg, a[x].attr,
				 (unsigned)b[x].cp, (unsigned)b[x].bg, b[x].attr);
			return why;
		}
	return NULL;
}

/* What the model says a resize gives: the history's rows, the screen's, the
 * cursor and the saved cursor. */
struct expect {
	struct nrow *hist, *screen;
	int nhist, R, W;
	int cx, cy, sx, sy;
	bool cpend, spend, saved, alt;
};

static struct nrow copy_row(const struct nrow *n, int W, bool no_join)
{
	struct nrow r = { xmalloc((size_t)W * sizeof *r.c), no_join ? 0 : n->join, n->tail };
	memcpy(r.c, n->c, (size_t)W * sizeof *r.c);
	return r;
}

static void free_expect(struct expect *e)
{
	for (int i = 0; i < e->nhist; i++)
		free(e->hist[i].c);
	for (int i = 0; i < e->R; i++)
		free(e->screen[i].c);
	free(e->hist);
	free(e->screen);
}

/* The places a resize keeps for the next (K1), as the model has them: whether
 * the cursors' hold (K3) and the screen's start (K4); the cursor's column, or
 * S7's, and the saved cursor's before the last column stopped them, the saved
 * cursor's row from the screen's first, off it too; the row and the cell the
 * screen started with, from its first row now, that screen's height and
 * whether it was full; the row the text ended in after the resize. */
struct kept {
	bool cur, view;
	int cx, sx, sy;
	int top, tx, rows, end;
	bool full;
};

/* e0 of 2.6 on a screen: its last row with content or with a tail that is not
 * the default, or the cursor's row if that is lower */
static int text_end(const struct nrow *screen, int R, int W, int cy)
{
	int e0 = -1;
	for (int r = 0; r < R; r++)
		if (row_content(screen[r].c, W, screen[r].join, screen[r].tail) ||
		    screen[r].tail != COL_DEFAULT_BG)
			e0 = r;
	return cy > e0 ? cy : e0;
}

static void expect(const struct vt *vt, int W, int R, const struct kept *in, struct kept *out,
		   struct expect *e)
{
	struct model m = { 0 };
	read_state(&m, vt);
	m.W = W;
	if (W == m.ocols)
		keep_layout(&m);
	else
		for (int i = 0; i < m.nl; i++)
			lay_out(&m, &m.l[i]);
	bool autowrap = vt->mode & MODE_AUTOWRAP;
	int H = m.H, R0 = m.orows;
	/* Behind the alternate screen S7 stands for the cursor (2.6), pri_x one
	 * further with a wrap pending; it and the saved cursor are places then,
	 * and keep that wrap whatever autowrap is (X2). */
	bool alt = vt->mode & MODE_ALTSCREEN;
	int cy = alt ? vt->pri_y : vt->c.y, cx = alt ? vt->pri_x : vt->c.x;
	bool cw = alt ? vt->pri_x >= m.ocols : vt->c.wrapnext;
	bool place_wrap = alt || autowrap;
	bool same = W == m.ocols;
	e->alt = alt;

	/* A4: a resize to the current size does nothing, and the places stay as
	 * they were */
	if (same && R == R0) {
		e->W = W;
		e->R = R;
		e->cx = alt ? (cw ? cx - 1 : cx) : cx;
		e->cpend = cw;
		e->cy = cy;
		e->saved = vt->pri_saved;
		e->sx = vt->saved_pri.x;
		e->sy = vt->saved_pri.y;
		e->spend = vt->saved_pri.wrapnext;
		e->nhist = H;
		e->hist = xmalloc((size_t)(H ? H : 1) * sizeof *e->hist);
		for (int i = 0; i < H; i++)
			e->hist[i] = copy_row(&m.n[i], W, false);
		e->screen = xmalloc((size_t)R * sizeof *e->screen);
		for (int r = 0; r < R; r++)
			e->screen[r] = copy_row(&m.n[H + r], W, false);
		if (in)
			*out = *in;
		else
			*out = (struct kept){ 0 };
		free_model(&m);
		return;
	}

	/* 2.6, from the state */
	int e0 = -1;
	for (int r = 0; r < R0; r++)
		if (m.o[H + r].content || m.o[H + r].tail != COL_DEFAULT_BG)
			e0 = r;
	if (cy > e0)
		e0 = cy;
	bool full = e0 == R0 - 1, p;
	/* K2: where the places hold, from them. The screen's start holds only
	 * while the text ends where the last resize left it (K4). */
	bool cur = in && in->cur, view = in && in->view && e0 == in->end;
	/* A start below the screen went with the rows a size on the way cut
	 * there: the state's start stands for it, with its height and whether it
	 * was full (K2, K6). BUGS.md: vt.c takes the oldest row for it at another
	 * width, and goes on from it as kept at the same width. */
	bool below = view && in->top > m.orows - 1;
	if (below && !as_bugs)
		view = false;
	int S, Scol, E, c, col, far;
	if (view) {
		int g = H + in->top;
		if (g < 0) /* beyond the history's far end: the oldest row there is */
			g = 0;
		R0 = in->rows;
		full = in->full;
		if (below && !same) {
			S = 0;
			Scol = 0;
		} else {
			map_far(&m, g, in->tx, false, autowrap, &S, &Scol, &p, &far);
		}
	} else {
		map_far(&m, H, 0, false, autowrap, &S, &Scol, &p, &far);
	}
	/* E: the place behind the last cell of row e0; in a row whose line goes
	 * on that is the first cell of the next row (C1), at the same width too */
	map(&m, H + e0, m.ocols, false, autowrap, &E, &col, &p);
	if (same && m.o[H + e0].join)
		E++;
	/* the cursor: in its row as the state has it, from the column kept */
	int cfar;
	if (cur && !same)
		map_far(&m, H + cy, in->cx, false, place_wrap, &c, &e->cx, &e->cpend, &cfar);
	else
		map_far(&m, H + cy, cx, cw, place_wrap, &c, &e->cx, &e->cpend, &cfar);
	if (cur && same)
		cfar = in->cx;
	int t = S;                                       /* V1 */
	if (full && E - (R0 - 1) < t)                    /* V2 */
		t = E - (R0 - 1);
	t -= R > R0 ? R - R0 : 0;                        /* V3 */
	if (E - (R - 1) > t)                             /* V4 */
		t = E - (R - 1);
	if (t < 0)
		t = 0;
	if (c < t)                                       /* V5 */
		t = c;
	e->cy = c - t;

	/* the saved cursor: C1 to C3 from the row and the column kept, then C5.
	 * A row kept that went beyond the history's limit or below the screen is
	 * none: the place the state shows stands for it, row and column (K2). */
	e->saved = vt->pri_saved;
	int srow = 0, sfar = 0;
	if (e->saved) {
		int g = H + vt->saved_pri.y, x = vt->saved_pri.x;
		bool wr = vt->saved_pri.wrapnext;
		bool row_kept = cur && H + in->sy >= 0 && in->sy < m.orows;
		/* BUGS.md: another height alone takes the row kept back also when it
		 * went below the screen or beyond the history's limit */
		if (as_bugs && cur && same)
			row_kept = true;
		if (row_kept) {
			g = H + in->sy;
			if (!same) {
				x = in->sx;
				wr = false;
			}
		}
		map_far(&m, g, x, wr, place_wrap, &srow, &e->sx, &e->spend, &sfar);
		if (cur && same)
			sfar = in->sx;
		int clamped = srow < t ? t : srow > t + R - 1 ? t + R - 1 : srow;
		/* BUGS.md: at the same width the wrap stays */
		if (clamped != srow && !(as_bugs && same))
			e->spend = false;
		e->sy = clamped - t;
	}

	/* H3: the history keeps the newest hist_cap rows before t */
	int h0 = t - vt->hist_cap > 0 ? t - vt->hist_cap : 0;
	e->W = W;
	e->R = R;
	e->nhist = t - h0;
	e->hist = xmalloc((size_t)(e->nhist ? e->nhist : 1) * sizeof *e->hist);
	for (int i = 0; i < e->nhist; i++)
		e->hist[i] = copy_row(&m.n[h0 + i], W, false);
	e->screen = xmalloc((size_t)R * sizeof *e->screen);
	for (int r = 0; r < R; r++) {
		if (t + r < m.nn) {
			/* I3: the last row of the screen has no join; V6 cut what
			 * went on */
			e->screen[r] = copy_row(&m.n[t + r], W, r == R - 1);
		} else {
			struct nrow *n = &e->screen[r];
			n->c = xmalloc((size_t)W * sizeof *n->c);
			for (int x = 0; x < W; x++)
				n->c[x] = tail_blank(COL_DEFAULT_BG);
			n->join = 0;
			n->tail = COL_DEFAULT_BG;
		}
	}

	/* K1, for the next resize */
	out->cur = out->view = true;
	out->cx = cur && same ? in->cx : cfar;
	out->sx = sfar;
	out->sy = srow - t;
	out->top = S - t;
	out->tx = Scol;
	out->rows = R0;
	out->full = full;
	out->end = text_end(e->screen, R, W, e->cy);
	free_model(&m);
}

/* vt after its resize against what the model said: NULL, or what differs */
static const char *differs(const struct vt *vt, const struct expect *e, char *why, size_t cap)
{
	int W = e->W;
	if (vt->hist_count != e->nhist) {
		snprintf(why, cap, "history: %d rows, model %d", vt->hist_count, e->nhist);
		return why;
	}
	int64_t first = vt_abs_first(vt);
	struct cell *row = xmalloc((size_t)W * sizeof *row);
	const char *w = NULL;
	for (int i = 0; !w && i < e->nhist; i++) {
		int len;
		const struct cell *src = vt_abs_line(vt, first + i, &len);
		uint32_t tail = vt_abs_tail(vt, first + i);
		for (int x = 0; x < W; x++)
			row[x] = src && x < len ? src[x] : tail_blank(tail);
		const char *d = same_row(row, vt_abs_wraps(vt, first + i), tail, e->hist[i].c,
					 e->hist[i].join, e->hist[i].tail, W);
		if (d) {
			snprintf(why, cap, "history row %d of %d: %s", i, e->nhist, d);
			w = why;
		}
	}
	free(row);
	for (int r = 0; !w && r < e->R; r++) {
		const struct row *vr = vt->pri[r];
		const char *d = same_row(vr->c, vr->wrap, vr->tail, e->screen[r].c, e->screen[r].join,
					 e->screen[r].tail, W);
		if (d) {
			snprintf(why, cap, "screen row %d: %s", r, d);
			w = why;
		}
	}
	if (!w && e->alt && (vt->pri_x != e->cx + e->cpend || vt->pri_y != e->cy)) {
		snprintf(why, cap, "the place behind the alternate screen %d,%d, model %d,%d%s",
			 vt->pri_x, vt->pri_y, e->cx, e->cy, e->cpend ? "+" : "");
		w = why;
	}
	if (!w && !e->alt && (vt->c.x != e->cx || vt->c.y != e->cy || vt->c.wrapnext != e->cpend)) {
		snprintf(why, cap, "cursor %d,%d%s, model %d,%d%s", vt->c.x, vt->c.y,
			 vt->c.wrapnext ? "+" : "", e->cx, e->cy, e->cpend ? "+" : "");
		w = why;
	}
	if (!w && e->saved &&
	    (vt->saved_pri.x != e->sx || vt->saved_pri.y != e->sy || vt->saved_pri.wrapnext != e->spend)) {
		snprintf(why, cap, "saved cursor %d,%d%s, model %d,%d%s", vt->saved_pri.x,
			 vt->saved_pri.y, vt->saved_pri.wrapnext ? "+" : "", e->sx, e->sy,
			 e->spend ? "+" : "");
		w = why;
	}
	return w;
}

/* One resize against the model by the rules, and against it with what
 * BUGS.md says vt.c does instead: 0 the same as the rules, 1 the same as
 * BUGS.md says, 2 neither; why holds the difference to the rules. */
static int against_model(struct vt *vt, int W, int R, const struct kept *in_strict,
			 const struct kept *in_known, struct kept *out_strict, struct kept *out_known,
			 char *why, size_t cap)
{
	struct expect strict, known;
	as_bugs = false;
	expect(vt, W, R, in_strict, out_strict, &strict);
	as_bugs = true;
	expect(vt, W, R, in_known, out_known, &known);
	as_bugs = false;
	int res = 2;
	if (!vt_resize(vt, W, R)) {
		snprintf(why, cap, "vt_resize failed");
	} else {
		char other[256];
		if (!differs(vt, &strict, why, cap))
			res = 0;
		else if (!differs(vt, &known, other, sizeof other))
			res = 1;
	}
	free_expect(&strict);
	free_expect(&known);
	return res;
}

/* ---- random states -------------------------------------------------------- */

static const char *const frags[] = {
	"\r", "\n", "\r\n", "\b", "abc", " ", "x", "xxxxxxxxxxxxxxxxxxxx", "  ",
	"\xe6\xbc\xa2", "\xe6\xbc\xa2\xe5\xad\x97", "\xf0\x9f\x99\x82", "\xc3\xa4",
	"\033[K", "\033[1K", "\033[2K", "\033[J", "\033[1J", "\033[2J",
	"\033[H", "\033[2;3H", "\033[1;2H", "\033[2;1H", "\033[3;1H", "\033[3G", "\033[40G",
	"\033[99999C", "\033[D", "\033[C", "\033[A", "\033[B", "\033[G",
	"\033[P", "\033[@", "\033[X", "\033[2P", "\033[2@", "\033[2X", "\033[99X", "\033[9b",
	"\033[4h", "\033[4l", "\033[?7l", "\033[?7h", "\033[?7h", "\033[?7h",
	"\033[41m", "\033[44m", "\033[49m", "\033[0m", "\033[7m", "\033[1m",
	"\0337", "\0338", "\033D", "\033E", "\033M",
	"\033[L", "\033[M", "\033[S", "\033[T", "\033[2S",
	"\033[2;4r", "\033[1;2r", "\033[r", "\033[3J",
	"\033[?1049h", "\033[?1049l", "\033[?47h", "\033[?47l", "\033[?1047h", "\033[?1047l",
};

static void w(struct vt *vt, const char *s)
{
	vt_write(vt, s, strlen(s));
}

static struct vt *random_state(int *W, int *R)
{
	static const struct vt_callbacks cb = { .write = nop_write };
	int cols = 1 + (int)(rnd() % 14), rows = 1 + (int)(rnd() % 6);
	struct vt *vt = vt_new(cols, rows, (int)(rnd() % 24), &cb);
	if (!vt)
		exit(2);
	int ops = (int)(rnd() % 60);
	for (int i = 0; i < ops; i++)
		w(vt, frags[rnd() % (sizeof frags / sizeof *frags)]);
	w(vt, "\033[r"); /* a resize resets the region; not under test here */
	*W = 1 + (int)(rnd() % 16);
	*R = 1 + (int)(rnd() % 8);
	return vt;
}

/* Output between two resizes, a byte at a time, and what it ends of the
 * places (K3, K4): the cursors' with any byte while the main screen is shown
 * and with leaving the alternate screen; the screen's start once rows of the
 * main screen move, seen as the rows' order changing. One row has no order to
 * change: a main screen of one row that is written to ends the round, false.
 * Nor has IL or SU in a region of one row, which move rows by 2.10 all the
 * same: of the output below these two say so themselves. */
static bool write_between(struct vt *vt, const char *s, struct kept *k1, struct kept *k2)
{
	if (!(vt->mode & MODE_ALTSCREEN) && (strstr(s, "\033[L") || strstr(s, "\033[S"))) {
		k1->view = false;
		k2->view = false;
	}
	for (; *s; s++) {
		bool alt = vt->mode & MODE_ALTSCREEN;
		if (!alt && vt->rows == 1)
			return false;
		struct row *before[8];
		int n = vt->rows < 8 ? vt->rows : 8;
		memcpy(before, vt->pri, (size_t)n * sizeof *before);
		vt_write(vt, s, 1);
		bool cur = alt && (vt->mode & MODE_ALTSCREEN);
		bool view = !memcmp(before, vt->pri, (size_t)n * sizeof *before);
		k1->cur &= cur;
		k2->cur &= cur;
		k1->view &= view;
		k2->view &= view;
	}
	return true;
}

/* what may come between two resizes: none, what a full-screen program draws on
 * the alternate screen, or anything but a region */
static const char *const between[] = {
	"", "", "", "\033[H\033[2Jtext\033[2;1H-- x --", "\033[?1049h\033[Hdraw", "\033[?1049l",
	"x", "\r\n", "\033[A", "\033[2J", "\033[H", "\033[K", "\0337", "\0338",
	"\033[?7l", "\033[?7h", "\033[S", "\033[L", "abc\r", "\033[41m\033[K\033[m",
};

/* the rows of the main screen and the history, for MODEL_SHOW */
static void show(const struct vt *vt, const char *when)
{
	fprintf(stderr, "  %s, %dx%d, %s, cursor %d,%d%s, S7 %d,%d, saved %s%d,%d%s, autowrap %d, history %d:\n",
		when, vt->cols, vt->rows, vt->mode & MODE_ALTSCREEN ? "alternate" : "main",
		vt->c.x, vt->c.y, vt->c.wrapnext ? "+" : "", vt->pri_x, vt->pri_y,
		vt->pri_saved ? "" : "none ", vt->saved_pri.x, vt->saved_pri.y,
		vt->saved_pri.wrapnext ? "+" : "", !!(vt->mode & MODE_AUTOWRAP), vt->hist_count);
	int64_t first = vt_abs_first(vt);
	for (int64_t i = first; i < first + vt->hist_count + vt->rows; i++) {
		int len = vt->cols;
		const struct cell *c = i < (int64_t)vt->scrolled ? vt_abs_line(vt, i, &len)
			: vt->pri[i - (int64_t)vt->scrolled]->c; /* the main screen, also behind the alternate */
		fprintf(stderr, "    %s|", i < (int64_t)vt->scrolled ? "h" : "s");
		for (int x = 0; c && x < len; x++)
			fprintf(stderr, "%s", c[x].attr & ATTR_WDUMMY ? "" :
				c[x].cp == ' ' ? (c[x].bg != COL_DEFAULT_BG ? "_" : ".") :
				c[x].cp < 0x80 ? (char[]){ (char)c[x].cp, 0 } : "W");
		bool scr = i >= (int64_t)vt->scrolled;
		fprintf(stderr, "| wrap %d tail %u\n",
			scr ? vt->pri[i - (int64_t)vt->scrolled]->wrap : vt_abs_wraps(vt, i),
			scr ? (unsigned)vt->pri[i - (int64_t)vt->scrolled]->tail : (unsigned)vt_abs_tail(vt, i));
	}
}

/* What kind of difference: a tail of a row that goes on (H1), anything at
 * one column (L6), or by what differs first. */
static const char *kind(const char *d, int W)
{
	if (W == 1)
		return "one column (L6)";
	if (strstr(d, "tail") && !strstr(d, "column")) {
		int ja, jb;
		const char *j = strstr(d, "join ");
		if (j && sscanf(j, "join %d", &ja) == 1 && (j = strstr(d, "model join ")) &&
		    sscanf(j, "model join %d", &jb) == 1 && ja == jb && ja)
			return "the tail of a row that goes on (H1)";
	}
	if (!strncmp(d, "history:", 8))
		return "the rows in the history";
	if (!strncmp(d, "history row", 11))
		return "a row of the history";
	if (!strncmp(d, "screen row", 10))
		return "a row of the screen";
	if (!strncmp(d, "cursor", 6))
		return "the cursor";
	if (!strncmp(d, "saved", 5))
		return "the saved cursor";
	if (!strncmp(d, "the place", 9))
		return "the place behind the alternate screen";
	return "other";
}

int main(void)
{
	if (!setlocale(LC_CTYPE, "C.UTF-8"))
		setlocale(LC_CTYPE, "");
	const char *env = getenv("MODEL_SEEDS"), *sh = getenv("MODEL_SHOW");
	long rounds = env ? atol(env) : 20000, showr = sh ? atol(sh) : -1, bad = 0, known = 0;
	char why[256];
	struct { const char *kind; long n, first; char example[256]; int W, R; } kinds[8];
	int nk = 0;
	for (long round = 0; round < rounds; round++) {
		rnd_state = (unsigned long long)(round + 1) * 0x9E3779B97F4A7C15ULL;
		int W, R;
		struct vt *vt = random_state(&W, &R);
		struct kept ks, kk, os, ok;
		const struct kept *in_s = NULL, *in_k = NULL;
		int steps = 1 + (int)(rnd() % 4), res = 0;
		for (int step = 0; step < steps && !res; step++) {
			if (step) {
				W = 1 + (int)(rnd() % 16);
				R = 1 + (int)(rnd() % 8);
			}
			if (round == showr)
				show(vt, "before");
			res = against_model(vt, W, R, in_s, in_k, &os, &ok, why, sizeof why);
			if (round == showr) {
				show(vt, "after");
				fprintf(stderr, "  kept, model: cur %d view %d cx %d sx %d sy %d top %d tx %d rows %d full %d end %d\n"
					"  kept, vt.c:  cur %d view %d cx %d sx %d sy %lld top %lld tx %d rows %d full %d end %d\n",
					os.cur, os.view, os.cx, os.sx, os.sy, os.top, os.tx, os.rows, os.full, os.end,
					vt->keep_cur, vt->keep_view, vt->kept_cx, vt->kept_sx, (long long)vt->kept_sy,
					(long long)vt->kept_top, vt->kept_tx, vt->kept_rows, vt->kept_full, vt->kept_end);
				if (res)
					fprintf(stderr, "  step %d: %s\n", step, why);
			}
			ks = os;
			kk = ok;
			in_s = &ks;
			in_k = &kk;
			if (!res && step + 1 < steps) {
				const char *b = between[rnd() % (sizeof between / sizeof *between)];
				if (round == showr)
					fprintf(stderr, "  written: \"%s\"\n", b[0] == 033 ? "ESC..." : b);
				if (!write_between(vt, b, &ks, &kk))
					break;
			}
		}
		checks++;
		if (res) {
			const char *k = res == 1 ? kind(why, W) : "new";
			int i = 0;
			while (i < nk && strcmp(kinds[i].kind, k))
				i++;
			if (i == nk && nk < 8) {
				kinds[nk].kind = k;
				kinds[nk].n = 0;
				kinds[nk].first = round;
				kinds[nk].W = W;
				kinds[nk].R = R;
				snprintf(kinds[nk].example, sizeof kinds[nk].example, "%s", why);
				nk++;
			}
			if (i < nk)
				kinds[i].n++;
			if (res == 2)
				bad++;
			else
				known++;
		}
		vt_free(vt);
	}
	if (bad) {
		failures++;
		fprintf(stderr, "test_reflow: %ld of %ld rounds differ from the model\n", bad, rounds);
	}
	if (bad || known) {
		fprintf(stderr, "test_reflow: %ld rounds differ as BUGS.md says%s\n", known,
			bad ? ", and these are new:" : ":");
		for (int i = 0; i < nk; i++)
			fprintf(stderr, "  %ld: %s, first round %ld (to %dx%d): %s\n", kinds[i].n,
				kinds[i].kind, kinds[i].first, kinds[i].W, kinds[i].R, kinds[i].example);
	}
	printf("test_reflow: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
