/* test_reflow.c - vt_resize() against a model of docs/RESIZE.md.
 *
 * The model is written from the rules, not from vt.c: slow and plain, one line
 * at a time. A random state is made by random output on a VT core that was
 * never resized, so at the first resize no place of 2.9 holds and every place
 * comes from the state; then up to four resizes, with output between them now
 * and then, and after each the model's main screen, history, line numbers,
 * alternate screen, cursors and view are compared with what vt_resize() gave.
 * Rules: 1.1, L1 to L6, C1 to C5, V1 to V6, I3, H1, H3, H5, X1, X2, K1 to K5,
 * A4. Directed cases after the random ones hold each BUGS.md entry to its
 * example.
 *
 * The model reads the state through the rows, the history's row interface,
 * the cursors, the modes and the places behind the alternate screen; nothing
 * of how vt.c keeps its places. Whether output moved rows (K4) it says from
 * the bytes and the cursor, as 2.10 lists the operations.
 *
 * What it reports goes to BUGS.md or is fixed on its own; it is not changed
 * here to fit the code. MODEL_SEEDS sets the rounds (default 20000),
 * MODEL_SHOW=n prints round n in full. */
#define _GNU_SOURCE
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "vt.h"

static int checks, failures;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* What BUGS.md says vt.c does instead of a rule, one bit each. A step that
 * differs from the rules but is what the model gives with exactly one of these
 * is counted under it and shown; any other difference fails. A fix takes its
 * bit out of here, and its directed case then expects the rules. None stands
 * now; the arrays keep a slot more, for C has none of length 0. */
enum {
	NBUGS = 0,
};
static const char *const bug_name[NBUGS + 1] = { "" };
static unsigned bugs; /* the ones the model does now */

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
	return (struct cell){ ' ', COL_DEFAULT_FG, tail, 0, 0 };
}

static bool is_tail_blank(struct cell c, uint32_t tail)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && c.bg == tail && !c.attr;
}

/* written, or no tail blank: what makes content (1.1) */
static bool is_text(struct cell c, uint32_t tail)
{
	return (c.attr & ATTR_TEXT) || !is_tail_blank(c, tail);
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
		if (is_text(c[x], tail))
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
	int end;             /* the content's end after L6: positions from it on are C3's */
	int nrow0, nrows;    /* its new rows in the document */
	int last_f;          /* content cells placed in its last row, 0 if it ends empty */
};

/* a row of the new document, or of the alternate screen */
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
	l->end = len;
	/* L6: at one column wide glyphs are not placed, and the content is taken
	 * back from its end to the last placed cell that is written or no tail
	 * blank; if that took out a blank, the line ends empty */
	if (W == 1) {
		for (int i = 0; i < len; i++)
			if (l->c[i].attr & (ATTR_WIDE | ATTR_WDUMMY))
				placed[i] = false;
		int e = len;
		while (e > 0 && !(placed[e - 1] && is_text(l->c[e - 1], l->tail)))
			e--;
		for (int i = e; i < len; i++) {
			if (placed[i])
				ends_empty = true; /* a blank went */
			placed[i] = false;
		}
		l->end = e;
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
 * with its own tail and gap cell, in the history too (H1). */
static void keep_layout(struct model *m)
{
	for (int g = 0; g < m->H + m->orows; g++) {
		const struct orow *o = &m->o[g];
		struct nrow *r = new_row(m, o->tail);
		memcpy(r->c, o->c, (size_t)m->W * sizeof *r->c);
		r->join = o->join;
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
		l->end = l->len;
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
 * it goes). A position in what L6 took back is behind the new end by its
 * distance from it. */
static void c23(const struct model *m, int line, int pos, bool autowrap, int *row, int *col,
		bool *pending, int *far)
{
	const struct line *l = &m->l[line];
	*pending = false;
	if (pos < l->end) {
		for (int i = pos; i < l->end; i++)
			if (l->at_row[i] >= 0) {
				*row = l->at_row[i];
				*col = *far = l->at_col[i];
				return;
			}
	}
	/* behind the end by the cells that are still there between: the wide
	 * glyphs L6 dropped are gone, and a place does not keep them (K6) */
	int d = 0;
	for (int i = l->end; i < pos; i++)
		d += i >= l->len || !(l->c[i].attr & (ATTR_WIDE | ATTR_WDUMMY));
	int f = l->last_f, W = m->W;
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
 * document. A place the state shows keeps its column and its wrap at the same
 * width, and only its row moves (2.5, V); a place kept goes by C1 to C3 at
 * any width, also from a column past the last one (K5). */
static void map_far(const struct model *m, int g, int x, bool wrap, bool autowrap, bool kept,
		    int *row, int *col, bool *pending, int *far)
{
	if (m->W == m->ocols && !kept) {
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

/* ---- what a resize gives -------------------------------------------------- */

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

struct vcur {
	int x, y;
	bool wrap;
};

/* What the model says a resize gives */
struct expect {
	struct nrow *hist, *screen, *alt;
	int nhist, R, W;
	int64_t first;         /* H5: the oldest row's number */
	struct vcur c;         /* the cursor, or S7 behind the alternate screen */
	struct vcur s;         /* the saved cursor; with none, home as DECRC goes */
	bool saved, shown_alt;
	int view;              /* 0: a resize resets it, but A4 leaves it */
	struct vcur ac, sac;   /* the alternate screen's cursor while it is shown, its saved one */
};

static struct nrow copy_row(const struct nrow *n, int W, bool no_join)
{
	struct nrow r = { xmalloc((size_t)W * sizeof *r.c), no_join ? 0 : n->join, n->tail };
	memcpy(r.c, n->c, (size_t)W * sizeof *r.c);
	return r;
}

static void free_rows(struct nrow *r, int n)
{
	for (int i = 0; i < n; i++)
		free(r[i].c);
	free(r);
}

static void free_expect(struct expect *e)
{
	free_rows(e->hist, e->nhist);
	free_rows(e->screen, e->R);
	free_rows(e->alt, e->R);
}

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

/* X1: the alternate screen is not laid out. Cut on the right or padded there
 * with default blanks, which erases the new cells (E1, J3b); a wide glyph cut
 * in half is erased, a join behind the cut is cleared. Rows are taken from
 * the top or the bottom so that its cursor stays, and the last row's join is
 * cleared. Its cursors move with the rows, onto the screen, and keep a wrap
 * pending only at the same width. */
static void alt_screen(const struct vt *vt, int W, int R, struct expect *e)
{
	bool alt = vt->mode & MODE_ALTSCREEN;
	const struct vt_cursor *ac = alt ? &vt->c : &vt->saved_alt;
	int shift = ac->y - (R - 1) > 0 ? ac->y - (R - 1) : 0;
	e->alt = xmalloc((size_t)R * sizeof *e->alt);
	for (int r = 0; r < R; r++) {
		struct nrow *n = &e->alt[r];
		n->c = xmalloc((size_t)W * sizeof *n->c);
		for (int x = 0; x < W; x++)
			n->c[x] = tail_blank(COL_DEFAULT_BG);
		n->join = 0;
		n->tail = COL_DEFAULT_BG;
		if (r + shift >= vt->rows)
			continue;
		const struct row *o = vt->alt[r + shift];
		for (int x = 0; x < W && x < vt->cols; x++)
			n->c[x] = o->c[x];
		n->tail = W > vt->cols ? COL_DEFAULT_BG : o->tail;
		n->join = o->wrap <= W ? o->wrap : 0;
		if (W < vt->cols && (n->c[W - 1].attr & ATTR_WIDE))
			n->c[W - 1] = tail_blank(COL_DEFAULT_BG);
		for (int x = n->join; n->join && x < W; x++)
			if (!is_tail_blank(n->c[x], n->tail))
				n->join = 0;
	}
	e->alt[R - 1].join = 0;
	bool same = W == vt->cols;
	const struct vt_cursor *cs[2] = { &vt->c, &vt->saved_alt };
	struct vcur *out[2] = { &e->ac, &e->sac };
	for (int i = 0; i < 2; i++) {
		int y = cs[i]->y - shift;
		out[i]->y = y < 0 ? 0 : y > R - 1 ? R - 1 : y;
		out[i]->x = cs[i]->x < W ? cs[i]->x : W - 1;
		out[i]->wrap = same && cs[i]->wrapnext;
	}
}

static void expect(const struct vt *vt, int W, int R, const struct kept *in, struct kept *out,
		   struct expect *e)
{
	*e = (struct expect){ 0 };
	struct model m = { 0 };
	read_state(&m, vt);
	m.W = W;
	bool same = W == m.ocols;
	if (same)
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
	if (cw && cx >= m.ocols)
		cx = m.ocols - 1;
	bool place_wrap = alt || autowrap;
	e->shown_alt = alt;
	e->W = W;
	e->R = R;
	e->saved = vt->pri_saved;

	/* A4: a resize to the current size does nothing, and the places stay as
	 * they were */
	if (same && R == R0) {
		e->c = (struct vcur){ cx, cy, cw };
		e->s = (struct vcur){ vt->saved_pri.x, vt->saved_pri.y, vt->saved_pri.wrapnext };
		e->first = vt_abs_first(vt);
		e->nhist = H;
		e->hist = xmalloc((size_t)(H ? H : 1) * sizeof *e->hist);
		for (int i = 0; i < H; i++)
			e->hist[i] = copy_row(&m.n[i], W, false);
		e->screen = xmalloc((size_t)R * sizeof *e->screen);
		for (int r = 0; r < R; r++)
			e->screen[r] = copy_row(&m.n[H + r], W, false);
		alt_screen(vt, W, R, e);
		e->view = vt->view;
		*out = in ? *in : (struct kept){ 0 };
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
	 * while the text ends where the last resize left it (K4). A start below
	 * the screen went with the rows cut there: the state's start stands for
	 * it, with its height and whether it was full (K2, K6). */
	bool cur = in && in->cur, view = in && in->view && e0 == in->end;
	if (view && in->top > m.orows - 1)
		view = false;
	int S, Scol, E, c, col, far;
	if (view) {
		R0 = in->rows;
		full = in->full;
		if (H + in->top < 0) { /* beyond the history's far end: its first cell */
			map_far(&m, 0, 0, false, autowrap, false, &S, &Scol, &p, &far);
		} else {
			map_far(&m, H + in->top, in->tx, false, autowrap, false, &S, &Scol, &p, &far);
		}
	} else {
		map_far(&m, H, 0, false, autowrap, false, &S, &Scol, &p, &far);
	}
	/* E: the place behind the last cell of row e0; in a row whose line goes
	 * on that is the first cell of the next row (C1), at the same width too */
	map_far(&m, H + e0, m.ocols, false, autowrap, false, &E, &col, &p, &far);
	if (same && m.o[H + e0].join)
		E++;
	/* the cursor: in its row as the state has it, from the column kept */
	int cfar;
	if (cur)
		map_far(&m, H + cy, in->cx, false, place_wrap, true, &c, &e->c.x, &e->c.wrap, &cfar);
	else
		map_far(&m, H + cy, cx, cw, place_wrap, false, &c, &e->c.x, &e->c.wrap, &cfar);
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
	e->c.y = c - t;

	/* The saved cursor: C1 to C3 from the row and the column kept, then C5. A
	 * row kept that went beyond the history's limit or below the screen is
	 * none: the place the state shows stands for it, row and column (K2). None
	 * saved stays none: DECRC goes home, in a window of any size (C5), with no
	 * wrap pending (2.10, DECSTR). */
	int srow = 0, sfar = 0;
	e->s = (struct vcur){ 0, 0, false };
	if (e->saved) {
		bool row_kept = cur && H + in->sy >= 0 && in->sy < m.orows;
		if (row_kept) {
			map_far(&m, H + in->sy, in->sx, false, place_wrap, true, &srow, &e->s.x, &e->s.wrap,
				&sfar);
		}
		else
			map_far(&m, H + vt->saved_pri.y, vt->saved_pri.x, vt->saved_pri.wrapnext,
				place_wrap, false, &srow, &e->s.x, &e->s.wrap, &sfar);
		int clamped = srow < t ? t : srow > t + R - 1 ? t + R - 1 : srow;
		if (clamped != srow)
			e->s.wrap = false;
		e->s.y = clamped - t;
	}

	/* H3: the history keeps the newest hist_cap rows before t; H5: the oldest
	 * row's number is kept, and the rows H3 removes take theirs */
	int h0 = t - vt->hist_cap > 0 ? t - vt->hist_cap : 0;
	e->first = vt_abs_first(vt) + (vt->hist_cap ? h0 : 0);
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
	alt_screen(vt, W, R, e);

	/* K1, for the next resize */
	out->cur = out->view = true;
	out->cx = cfar;
	out->sx = sfar;
	out->sy = srow - t;
	out->top = S - t;
	out->tx = Scol;
	out->rows = R0;
	out->full = full;
	out->end = text_end(e->screen, R, W, e->c.y);
	free_model(&m);
}

/* ---- the comparison ------------------------------------------------------ */

static const char *same_row(const struct cell *a, int join_a, uint32_t tail_a,
			    const struct cell *b, int join_b, uint32_t tail_b, int w)
{
	static char why[128];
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

static bool same_cur(int x, int y, bool wrap, struct vcur c)
{
	return x == c.x && y == c.y && wrap == c.wrap;
}

/* vt after its resize against what the model said: NULL, or what differs */
static const char *differs(const struct vt *vt, const struct expect *e, char *why, size_t cap)
{
	int W = e->W;
	if (vt->hist_count != e->nhist) {
		snprintf(why, cap, "history: %d rows, model %d", vt->hist_count, e->nhist);
		return why;
	}
	if (vt_abs_first(vt) != e->first) {
		snprintf(why, cap, "the oldest row's number %lld, model %lld",
			 (long long)vt_abs_first(vt), (long long)e->first);
		return why;
	}
	if (vt->view != e->view) {
		snprintf(why, cap, "the view %d after the resize, model %d", vt->view, e->view);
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
	for (int r = 0; !w && r < e->R; r++) {
		const struct row *vr = vt->alt[r];
		const char *d = same_row(vr->c, vr->wrap, vr->tail, e->alt[r].c, e->alt[r].join,
					 e->alt[r].tail, W);
		if (d) {
			snprintf(why, cap, "alternate screen row %d: %s", r, d);
			w = why;
		}
	}
	if (w)
		return w;
	if (e->shown_alt) {
		if (vt->pri_x != e->c.x + e->c.wrap || vt->pri_y != e->c.y) {
			snprintf(why, cap, "the place behind the alternate screen %d,%d, model %d,%d%s",
				 vt->pri_x, vt->pri_y, e->c.x, e->c.y, e->c.wrap ? "+" : "");
			return why;
		}
		if (!same_cur(vt->c.x, vt->c.y, vt->c.wrapnext, e->ac)) {
			snprintf(why, cap, "the alternate screen's cursor %d,%d%s, model %d,%d%s", vt->c.x,
				 vt->c.y, vt->c.wrapnext ? "+" : "", e->ac.x, e->ac.y, e->ac.wrap ? "+" : "");
			return why;
		}
	} else if (!same_cur(vt->c.x, vt->c.y, vt->c.wrapnext, e->c)) {
		snprintf(why, cap, "cursor %d,%d%s, model %d,%d%s", vt->c.x, vt->c.y,
			 vt->c.wrapnext ? "+" : "", e->c.x, e->c.y, e->c.wrap ? "+" : "");
		return why;
	}
	if (vt->pri_saved != e->saved ||
	    !same_cur(vt->saved_pri.x, vt->saved_pri.y, vt->saved_pri.wrapnext, e->s)) {
		snprintf(why, cap, "saved cursor %s%d,%d%s, model %s%d,%d%s", vt->pri_saved ? "" : "none ",
			 vt->saved_pri.x, vt->saved_pri.y, vt->saved_pri.wrapnext ? "+" : "",
			 e->saved ? "" : "none ", e->s.x, e->s.y, e->s.wrap ? "+" : "");
		return why;
	}
	if (!same_cur(vt->saved_alt.x, vt->saved_alt.y, vt->saved_alt.wrapnext, e->sac)) {
		snprintf(why, cap, "the alternate screen's saved cursor %d,%d%s, model %d,%d%s",
			 vt->saved_alt.x, vt->saved_alt.y, vt->saved_alt.wrapnext ? "+" : "", e->sac.x,
			 e->sac.y, e->sac.wrap ? "+" : "");
		return why;
	}
	return NULL;
}

/* The model by the rules, and with each entry of BUGS.md alone, as chains:
 * each keeps its own places (K1) for the next resize, and lives on while vt.c
 * looks as it says. A step can look the same by two of them and keep other
 * places in each, as the L6 bug keeps another column at one column. */
struct chains {
	bool alive[NBUGS + 1], has[NBUGS + 1];
	struct kept k[NBUGS + 1];
};

static void chains_start(struct chains *ch)
{
	for (int b = 0; b <= NBUGS; b++)
		ch->alive[b] = true, ch->has[b] = false;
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

/* One resize: -1 while the rules' chain lives, else the first entry whose
 * chain does, NBUGS for none; why holds the difference to the rules. */
static int against_model(struct vt *vt, int W, int R, struct chains *ch, char *why, size_t cap)
{
	struct expect ex[NBUGS + 1];
	struct kept ko[NBUGS + 1];
	for (int b = 0; b <= NBUGS; b++) {
		if (!ch->alive[b])
			continue;
		bugs = b ? 1u << (b - 1) : 0;
		expect(vt, W, R, ch->has[b] ? &ch->k[b] : NULL, &ko[b], &ex[b]);
	}
	bugs = 0;
	if (!vt_resize(vt, W, R)) {
		snprintf(why, cap, "vt_resize failed");
		for (int b = 0; b <= NBUGS; b++)
			if (ch->alive[b])
				free_expect(&ex[b]);
		return NBUGS;
	}
	if (cells_promise(vt, why, cap)) {
		for (int b = 0; b <= NBUGS; b++)
			if (ch->alive[b])
				free_expect(&ex[b]);
		return NBUGS;
	}
	char other[256];
	for (int b = 0; b <= NBUGS; b++) {
		if (!ch->alive[b])
			continue;
		ch->alive[b] = !differs(vt, &ex[b], b ? other : why, b ? sizeof other : cap);
		ch->k[b] = ko[b];
		ch->has[b] = true;
		free_expect(&ex[b]);
	}
	if (ch->alive[0])
		return -1;
	for (int b = 1; b <= NBUGS; b++)
		if (ch->alive[b])
			return b - 1;
	return NBUGS;
}

static void write_between(struct vt *vt, const char *s, struct kept *k);

static void chains_write(struct vt *vt, const char *s, struct chains *ch)
{
	/* the same bytes end the same places in every chain: run it once */
	struct kept k = { .cur = true, .view = true };
	write_between(vt, s, &k);
	for (int b = 0; b <= NBUGS; b++) {
		ch->k[b].cur &= k.cur;
		ch->k[b].view &= k.view;
	}
}

/* ---- random states -------------------------------------------------------- */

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
	"\033D", "\033E", "\033M", "\033[!p",
	"\033[L", "\033[M", "\033[S", "\033[T", "\033[2S",
	"\033[2;4r", "\033[1;2r", "\033[r", "\033[3J",
	"\033[?1049h", "\033[?1049l", "\033[?47h", "\033[?47l", "\033[?1047h", "\033[?1047l",
	X20 "\033[2K\033[A", X20 "\033[A\033[2K\033[H", X20 "\r\n", "xxxxxxxxx\r\n",
};

static void w(struct vt *vt, const char *s)
{
	vt_write(vt, s, strlen(s));
}

static struct vt *random_state(int *W, int *R)
{
	static const struct vt_callbacks cb = { .write = nop_write };
	int cols = 1 + (int)(rnd() % 14), rows = 1 + (int)(rnd() % 6);
	int hist = rnd() % 2 ? (int)(rnd() % 4) : (int)(rnd() % 24);
	struct vt *vt = vt_new(cols, rows, hist, &cb);
	if (!vt)
		exit(2);
	if (rnd() % 16 == 0)
		w(vt, "\033c");
	int ops = (int)(rnd() % 90);
	for (int i = 0; i < ops; i++)
		w(vt, frags[rnd() % (sizeof frags / sizeof *frags)]);
	/* now and then lines that wrap, more of them than the screen has rows:
	 * a full screen for V2 */
	if (rnd() % 4 == 0)
		for (int i = 0; i < rows + 2; i++)
			w(vt, "\r\n" X20);
	w(vt, "\033[r"); /* a resize resets the region; not under test here */
	*W = 1 + (int)(rnd() % 16);
	*R = 1 + (int)(rnd() % 8);
	return vt;
}

/* Whether the byte at s, written now, moves rows of the main screen (2.10: IL,
 * DL, SU, SD, RI at the top, LF, IND, NEL at the bottom, and a character that
 * wraps there), by the bytes and the cursor; after a reset none holds (K4). */
static bool moves_rows(const struct vt *vt, const char *s)
{
	if (s[0] == 033 && s[1] == 'c') /* vt_reset(), from either screen */
		return true;
	if (vt->mode & MODE_ALTSCREEN)
		return false;
	bool bottom = vt->c.y == vt->bot, top = vt->c.y == vt->top;
	if (*s == '\n' || *s == '\v' || *s == '\f')
		return bottom;
	if (s[0] == 033 && (s[1] == 'D' || s[1] == 'E'))
		return bottom;
	if (s[0] == 033 && s[1] == 'M')
		return top;
	if (s[0] == 033 && s[1] == '[') {
		const char *p = s + 2;
		while (*p >= '0' && *p <= '9')
			p++;
		return *p == 'L' || *p == 'M' || *p == 'S' || *p == 'T';
	}
	/* a character with a wrap pending, or a wide one that does not fit in
	 * the last cell (J1, J2) */
	unsigned char b = (unsigned char)*s;
	if (!bottom || !(vt->mode & MODE_AUTOWRAP) || !((b >= 0x20 && b < 0x7f) || b >= 0xc2))
		return false;
	wchar_t wc = b;
	if (b >= 0xc2 && mbtowc(&wc, s, 4) <= 0)
		return false;
	return vt->c.wrapnext || (wcwidth(wc) == 2 && vt->c.x == vt->cols - 1 && vt->cols > 1);
}

/* Output between two resizes, a byte at a time, and what it ends of the
 * places (K3, K4): the cursors' with any byte while the main screen is shown
 * and with leaving the alternate screen; the screen's start once rows of the
 * main screen move, or with a reset. */
static void write_between(struct vt *vt, const char *s, struct kept *k)
{
	while (*s) {
		/* an escape sequence as one: its bytes print nothing */
		size_t n = 1;
		if (s[0] == 033 && s[1] == '[') {
			n = 2;
			while (s[n] && !(s[n] >= 0x40 && s[n] <= 0x7e))
				n++;
			n += !!s[n];
		} else if (s[0] == 033 && s[1]) {
			n = 2;
		}
		if (moves_rows(vt, s))
			k->view = false;
		for (size_t i = 0; i < n; i++) {
			bool alt = vt->mode & MODE_ALTSCREEN;
			vt_write(vt, s + i, 1);
			if (!(alt && (vt->mode & MODE_ALTSCREEN)))
				k->cur = false;
		}
		s += n;
	}
}

/* what may come between two resizes: none, what a full-screen program draws on
 * the alternate screen, or anything but a region */
static const char *const between[] = {
	"", "", "", "\033[H\033[2Jtext\033[2;1H-- x --", "\033[?1049h\033[Hdraw", "\033[?1049l",
	"\033[?1049h\033[9;1H\0337draw",
	"x", "\r\n", "\n", "\033[A", "\033[2J", "\033[H", "\033[K", "\0337", "\0338",
	"\033[?7l", "\033[?7h", "\033[S", "\033[L", "\033[M", "\033[T", "\033M", "abc\r",
	"\033[41m\033[K\033[m", "\xe6\xbc\xa2", "\033[3J", "\033[!p", "\033c",
};

/* the rows of the main screen and the history, for MODEL_SHOW */
static void show(const struct vt *vt, const char *when)
{
	fprintf(stderr, "  %s, %dx%d, %s, cursor %d,%d%s, S7 %d,%d, saved %s%d,%d%s, autowrap %d, "
		"history %d from %lld:\n", when, vt->cols, vt->rows,
		vt->mode & MODE_ALTSCREEN ? "alternate" : "main", vt->c.x, vt->c.y,
		vt->c.wrapnext ? "+" : "", vt->pri_x, vt->pri_y, vt->pri_saved ? "" : "none ",
		vt->saved_pri.x, vt->saved_pri.y, vt->saved_pri.wrapnext ? "+" : "",
		!!(vt->mode & MODE_AUTOWRAP), vt->hist_count, (long long)vt_abs_first(vt));
	int64_t first = vt_abs_first(vt);
	for (int64_t i = first; i < first + vt->hist_count + vt->rows; i++) {
		bool scr = i >= first + vt->hist_count;
		int len = vt->cols;
		const struct row *row = scr ? vt->pri[i - first - vt->hist_count] : NULL;
		const struct cell *c = scr ? row->c : vt_abs_line(vt, i, &len);
		fprintf(stderr, "    %s|", scr ? "s" : "h");
		for (int x = 0; c && x < len; x++)
			fprintf(stderr, "%s", c[x].attr & ATTR_WDUMMY ? "" :
				c[x].cp == ' ' ? (c[x].bg != COL_DEFAULT_BG ? "_" : ".") :
				c[x].cp < 0x80 ? (char[]){ (char)c[x].cp, 0 } : "W");
		fprintf(stderr, "| wrap %d tail %u\n", scr ? row->wrap : vt_abs_wraps(vt, i),
			scr ? (unsigned)row->tail : (unsigned)vt_abs_tail(vt, i));
	}
}

/* ---- directed cases -------------------------------------------------------- */

/* Each BUGS.md entry's example, and the bit that explains it while the entry
 * stands; once fixed, the case expects the rules (-1). */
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
		fprintf(stderr, "test_reflow: %s\n", bad);
	vt_free(vt);
}

static void directed(void)
{
	static const struct vt_callbacks cb = { .write = nop_write };
	static const struct {
		const char *name;
		int cols, rows, hist;
		const char *bytes;
		struct { int W, R; const char *between; } step[4];
		int nstep, want;
	} cases[] = {
		{ "L6: a\\e[2C漢 at 5x3 to 1x3", 5, 3, 10, "a\033[2C\xe6\xbc\xa2",
		  { { 1, 3, NULL } }, 1, -1 },
		{ "C5: saved below a shorter window", 4, 5, 10, "\033[4;1Habcd\0337\033[H",
		  { { 4, 2, NULL } }, 1, -1 },
		{ "C5: saved into the history", 4, 3, 10, "abcd\0337\r\n\nx",
		  { { 4, 1, NULL } }, 1, -1 },
		{ "K5: a column kept, another height alone twice", 5, 1, 0,
		  "abcde\0337\r\033[41m\033[2K\033[m\033[?7l\033[?47h",
		  { { 5, 5, "" }, { 5, 2, NULL } }, 2, -1 },
		{ "K5: a saved wrap the next character went on from, another height twice", 6, 3, 10,
		  "abcdef\0337g\033[H", { { 6, 5, "" }, { 6, 4, "" }, { 3, 4, NULL } }, 3, -1 },
		{ "K5: the cursor's, behind the alternate screen", 6, 3, 10,
		  "abcdef\0337g\0338\033[?47h", { { 6, 5, "" }, { 6, 4, "" }, { 3, 4, NULL } }, 3, -1 },
		{ "K2: saved row below, another height alone", 3, 4, 10, "\033[3;1H\0337\033[H",
		  { { 13, 1, "" }, { 13, 6, NULL } }, 2, -1 },
		{ "K2: a start kept below the screen", 4, 3, 10,
		  "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\033[3;1H\033[K\033[2;1H",
		  { { 4, 6, "\033[2;1H" }, { 4, 2, "" }, { 4, 4, NULL } }, 3, -1 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct vt *vt = vt_new(cases[i].cols, cases[i].rows, cases[i].hist, &cb);
		w(vt, cases[i].bytes);
		struct chains ch;
		chains_start(&ch);
		int res = -1;
		char why[256] = "";
		for (int s = 0; s < cases[i].nstep && res == -1; s++) {
			res = against_model(vt, cases[i].step[s].W, cases[i].step[s].R, &ch, why,
					    sizeof why);
			if (cases[i].step[s].between)
				chains_write(vt, cases[i].step[s].between, &ch);
		}
		checks++;
		if (res != cases[i].want) {
			failures++;
			fprintf(stderr, "test_reflow: directed \"%s\": %s, expected %s%s%s\n", cases[i].name,
				res == -1 ? "as the rules" : res == NBUGS ? "new" : bug_name[res],
				cases[i].want == -1 ? "the rules" : bug_name[cases[i].want],
				res == -1 ? "" : ": ", res == -1 ? "" : why);
		}
		vt_free(vt);
	}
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
	const char *env = getenv("MODEL_SEEDS"), *sh = getenv("MODEL_SHOW");
	long rounds = env ? atol(env) : 20000, showr = sh ? atol(sh) : -1, bad = 0;
	long known[NBUGS + 1] = { 0 }, first_known[NBUGS + 1], first_bad = -1;
	char why[256], ex_known[NBUGS + 1][256], ex_bad[256] = "";
	for (long round = 0; round < rounds; round++) {
		rnd_state = (unsigned long long)(round + 1) * 0x9E3779B97F4A7C15ULL;
		int W, R;
		struct vt *vt = random_state(&W, &R);
		struct chains ch;
		chains_start(&ch);
		int steps = 1 + (int)(rnd() % 4), res = -1;
		for (int step = 0; step < steps && res == -1; step++) {
			if (step) {
				/* the same width or height now and then: K5, A4 */
				if (rnd() % 3)
					W = 1 + (int)(rnd() % 16);
				if (rnd() % 3)
					R = 1 + (int)(rnd() % 8);
			}
			if (rnd() % 4 == 0) /* scrolled back: a resize resets the view */
				vt_scroll_view(vt, 1 + (int)(rnd() % 4));
			if (round == showr)
				show(vt, "before");
			res = against_model(vt, W, R, &ch, why, sizeof why);
			if (round == showr) {
				show(vt, "after");
				/* vt.c's own places only to see where model and code part */
				fprintf(stderr, "  kept, model: cur %d view %d cx %d sx %d sy %d top %d tx %d rows %d full %d end %d\n"
					"  kept, vt.c:  cur %d view %d cx %d sx %d sy %lld top %lld tx %d rows %d full %d end %d\n",
					ch.k[0].cur, ch.k[0].view, ch.k[0].cx, ch.k[0].sx, ch.k[0].sy, ch.k[0].top,
					ch.k[0].tx, ch.k[0].rows, ch.k[0].full, ch.k[0].end, vt->keep_cur,
					vt->keep_view, vt->kept_cx, vt->kept_sx, (long long)vt->kept_sy,
					(long long)vt->kept_top, vt->kept_tx, vt->kept_rows, vt->kept_full,
					vt->kept_end);
				if (res != -1)
					fprintf(stderr, "  step %d: %s\n", step, why);
			}
			if (res == -1 && step + 1 < steps) {
				const char *b = between[rnd() % (sizeof between / sizeof *between)];
				chains_write(vt, b, &ch);
				if (round == showr)
					fprintf(stderr, "  written %zu bytes%s: the cursors' places %s, the start %s\n",
						strlen(b), b[0] == 033 && b[1] == 'c' ? " (RIS)" : "",
						ch.k[0].cur ? "hold" : "end", ch.k[0].view ? "holds" : "ends");
			}
		}
		checks++;
		if (res == NBUGS) {
			if (first_bad < 0) {
				first_bad = round;
				snprintf(ex_bad, sizeof ex_bad, "%s", why);
			}
			bad++;
		} else if (res >= 0) {
			if (!known[res]++) {
				first_known[res] = round;
				snprintf(ex_known[res], sizeof ex_known[res], "%s", why);
			}
		}
		vt_free(vt);
	}
	long nknown = 0;
	for (int b = 0; b < NBUGS; b++)
		nknown += known[b];
	if (bad) {
		failures++;
		fprintf(stderr, "test_reflow: %ld of %ld rounds differ from the model, first round %ld: %s\n",
			bad, rounds, first_bad, ex_bad);
	}
	if (nknown) {
		fprintf(stderr, "test_reflow: %ld rounds differ as BUGS.md says:\n", nknown);
		for (int b = 0; b < NBUGS; b++)
			if (known[b])
				fprintf(stderr, "  %ld: %s, first round %ld: %s\n", known[b], bug_name[b],
					first_known[b], ex_known[b]);
	}
	directed();
	cells_kinds();
	printf("test_reflow: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
