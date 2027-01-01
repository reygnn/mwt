/* draw.c - see draw.h */
#include <stdlib.h>
#include <string.h>

#include "draw_priv.h"
#include "util.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

#ifdef MWT_CHECK_REDRAW
#define way(d, w) ((d)->cb.way((d)->cb.ud, w))
#else
#define way(d, w) ((void)0)
#endif

struct draw *draw_new(const struct draw_callbacks *cb)
{
	struct draw *d = calloc(1, sizeof *d);
	if (!d)
		return NULL;
	d->cb = *cb;
	d->shown = -1;
	return d;
}

void draw_picture_new(struct draw *d, int i, uint32_t *pool, int pool_h, int w, int h) /* DRAW9 */
{
	d->bufs[i] = (struct draw_buf){ .pool_data = pool, .pool_h = pool_h, .data = pool, .w = w,
					.h = h, .size = (size_t)w * h * sizeof *pool, .fresh = true };
}

int draw_shown(const struct draw *d) /* DRAW9 */
{
	return d->shown;
}

bool draw_picture_is(const struct draw *d, int i, int w, int h) /* DRAW9 */
{
	return d->bufs[i].data && d->bufs[i].w == w && d->bufs[i].h == h;
}

bool draw_picture_left(const struct draw *d, int i) /* DRAW9 */
{
	const struct draw_buf *shown = &d->bufs[d->shown];
	return d->bufs[i].data && !draw_picture_is(d, i, shown->w, shown->h);
}

void draw_picture_gone(struct draw *d, int i) /* DRAW9 */
{
	d->bufs[i] = (struct draw_buf){ 0 };
}

/* Makes a pixel from red and blue (rb) and green (g), each times 255. A lane holds
 * at most 255 * 255, where (x + 1 + (x >> 8)) >> 8 is exactly x / 255.
 * tests/pixel.py relies on this being exact. */
static inline uint32_t pixel(uint32_t rb, uint32_t g)
{
	rb = (rb + 0x10001 + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
	g = (g + 0x100 + (g >> 8 & 0xffff00)) >> 8 & 0xff00;
	return 0xff000000 | rb | g;
}

static inline uint32_t blend(uint32_t bg, uint32_t fg, unsigned a)
{
	return pixel((fg & 0xff00ff) * a + (bg & 0xff00ff) * (255 - a),
		     (fg & 0xff00) * a + (bg & 0xff00) * (255 - a));
}

/* clipped to the picture, as the grid may be larger (DRAW7) */
static void fill_rect(struct draw_buf *b, int x, int y, int w, int h, uint32_t c)
{
	int x1 = MIN(x + w, b->w), y1 = MIN(y + h, b->h);
	x = MAX(x, 0);
	y = MAX(y, 0);
	if (x >= x1 || y >= y1)
		return;
	/* Copy the first row to the others: memcpy() has the wide stores. */
	uint32_t *first = b->data + (size_t)y * b->w;
	c |= 0xff000000;
	for (int xx = x; xx < x1; xx++)
		first[xx] = c;
	for (int yy = y + 1; yy < y1; yy++)
		memcpy(b->data + (size_t)yy * b->w + x, first + x, (x1 - x) * sizeof *first);
}

static void blit(struct draw_buf *b, const struct glyph *g, int x, int y,
		 int cx0, int cx1, int cy0, int cy1, uint32_t fg)
{
	/* Clip once, in glyph coordinates, rather than at every pixel. */
	int ox = x + g->left, oy = y - g->top;
	int gx0 = MAX(0, MAX(cx0, 0) - ox), gx1 = MIN(g->w, MIN(cx1, b->w) - ox);
	int gy0 = MAX(0, MAX(cy0, 0) - oy), gy1 = MIN(g->h, MIN(cy1, b->h) - oy);
	fg |= 0xff000000;
	for (int gy = gy0; gy < gy1; gy++) {
		uint32_t *row = b->data + (size_t)(oy + gy) * b->w;
		const uint8_t *a = g->alpha + gy * g->w;
		for (int gx = gx0; gx < gx1; gx++) {
			unsigned v = a[gx];
			if (v == 255)
				row[ox + gx] = fg;
			else if (v)
				row[ox + gx] = blend(row[ox + gx], fg, v);
		}
	}
}

/* draw_check() draws with blit() alone, to compare the table with the mixing. */
static bool mix_only;

/* Draws a glyph where the cell still shows its plain background: each alpha is mixed
 * once and then looked up. Mixing every pixel in blit() took three quarters of the
 * drawing. */
static void blit_flat(struct draw_buf *b, const struct glyph *g, int ox, int oy, uint32_t fg,
		      uint32_t bg)
{
	static uint32_t lut[256], lut_fg, lut_bg;
	static bool have;
	if (!have || lut_fg != fg || lut_bg != bg) {
		/* The table is built by adding, as both words grow by a fixed step.
		 * Text in a new color at each cell needs a table each, and
		 * multiplying took half of its frame. */
		uint32_t rb = (bg & 0xff00ff) * 255, green = (bg & 0xff00) * 255;
		uint32_t rb_step = (fg & 0xff00ff) - (bg & 0xff00ff);
		uint32_t green_step = (fg & 0xff00) - (bg & 0xff00);
		for (int a = 0; a < 256; a++, rb += rb_step, green += green_step)
			lut[a] = pixel(rb, green);
		lut_fg = fg;
		lut_bg = bg;
		have = true;
	}
	for (int gy = 0; gy < g->h; gy++) {
		uint32_t *row = b->data + (size_t)(oy + gy) * b->w + ox;
		const uint8_t *a = g->alpha + gy * g->w;
		for (int gx = 0; gx < g->w; gx++)
			row[gx] = lut[a[gx]];
	}
}

/* Returns what is drawn over a cell: the cursor, in column cur_x or -1, and the
 * selection, which may be NULL. */
/* inlined: as a call for each cell it cost 2 % of a frame */
__attribute__((always_inline))
static inline unsigned cell_marks(const struct draw_in *in, int col, int span, int cur_x, int64_t abs,
				  const struct sel_range *sel)
{
	bool cur = cur_x == col || (span == 2 && cur_x == col + 1);
	unsigned flags = cur ? LOOK_CURSOR | (in->focused ? LOOK_FOCUSED : 0) : 0;
	if (sel && sel_covers(sel, abs, col, span))
		flags |= LOOK_SELECTED;
	return flags;
}

/* What draw_row() needs for a row besides its cells: the cursor, the selected
 * columns, and what the numbers of underline colors stand for (VT42). */
struct row_marks {
	int64_t sel_lo, sel_hi;
	unsigned ul_moved;
	int len;      /* number of cells in vt_view_line() */
	int cur_x;    /* -1 without the cursor */
	unsigned cur; /* the cursor's shape and focus */
};

/* A row of the shown picture, with its cells and marks as they were drawn. */
struct pic_row {
	struct cell *c;
	struct row_marks m;
	bool ok; /* false until drawn, or if a move left the row behind */
};

static void span_on(const struct sel_range *sel, int64_t abs, int64_t *lo, int64_t *hi)
{
	if (abs < sel->ba || abs > sel->ea) {
		*lo = INT64_MAX;
		*hi = INT64_MIN;
		return;
	}
	*lo = abs == sel->ba ? sel->bc : 0;
	*hi = abs == sel->ea ? sel->ec : INT64_MAX;
}

static const struct cell *row_marks(const struct draw_in *in, struct row_marks *m, int r,
				    const struct sel_range *sel)
{
	const struct vt *vt = in->vt;
	memset(m, 0, sizeof *m); /* clears the padding, which is compared too */
	int64_t abs = vt_view_abs(vt, r);
	const struct cell *l = vt_view_line(vt, r, &m->len);
	if (!l)
		m->len = 0;
	m->sel_lo = INT64_MAX; /* no selection */
	m->sel_hi = INT64_MIN;
	if (sel)
		span_on(sel, abs, &m->sel_lo, &m->sel_hi);
	m->ul_moved = vt_ul_moved(vt);
	bool cur_row = look_cursor_shown(vt) && r == vt_cursor_y(vt);
	m->cur_x = cur_row ? vt_cursor_x(vt) : -1;
	m->cur = cur_row ? (unsigned)vt_cursor_style(vt) << 1 | in->focused : 0;
	return l;
}

/* DRAW3. Returns whether the shown picture already has row r, after moving its rows
 * as draw_shift() will. The same cells and marks give the same pixels, also in a row
 * that the buffer cuts off: it is cut the same way as long as the size stays. Keeps
 * the marks in next_marks for shown_drawn(). */
static bool row_shown(struct draw *d, const struct draw_in *in, int r, const struct sel_range *sel)
{
	const struct vt *vt = in->vt;
	if (!d->pic || d->pic_cols != vt_cols(vt) || d->pic_rows != vt_rows(vt))
		return false;
	struct row_marks *m = &d->next_marks[r];
	const struct cell *l = row_marks(in, m, r, sel);
	d->next_ok[r] = true;
	int e = r;
	struct vt_shift s = vt_shift(vt);
	if (s.n && r >= s.top && r <= s.bot) {
		e = r + s.n;
		if (e > s.bot)
			return false;
	}
	const struct pic_row *p = &d->pic[e];
	return p->ok && !memcmp(&p->m, m, sizeof *m) &&
	       !memcmp(p->c, l, (size_t)m->len * sizeof *l);
}

/* Remembers the cells and marks of row r, which was just drawn. If the font lost one
 * of its glyphs, the row does not count as shown (DRAW3). */
static void shown_drawn(struct draw *d, const struct draw_in *in, int r, bool kept,
			const struct sel_range *sel)
{
	struct pic_row *p = &d->pic[r];
	if (!kept) {
		p->ok = false;
		return;
	}
	const struct cell *l;
	if (d->next_ok[r]) {
		p->m = d->next_marks[r];
		int len;
		l = vt_view_line(in->vt, r, &len);
	} else {
		l = row_marks(in, &p->m, r, sel);
	}
	if (p->m.len)
		memcpy(p->c, l, (size_t)p->m.len * sizeof *l);
	p->ok = true;
}

static void shown_free(struct draw *d)
{
	free(d->pic_mem);
	free(d->pic);
	free(d->next_marks);
	free(d->next_ok);
	d->pic_mem = NULL;
	d->pic = NULL;
	d->next_marks = NULL;
	d->next_ok = NULL;
	d->pic_cols = d->pic_rows = 0;
}

void draw_free(struct draw *d)
{
	if (!d)
		return;
	shown_free(d);
	free(d->differ);
	free(d);
}

/* Without the memory every row is drawn each time (DRAW5). */
static void shown_reset(struct draw *d, const struct vt *vt)
{
	if (d->pic_cols != vt_cols(vt) || d->pic_rows != vt_rows(vt)) {
		shown_free(d);
		size_t rows = (size_t)vt_rows(vt);
		d->pic_mem = malloc(rows * vt_cols(vt) * sizeof *d->pic_mem);
		d->pic = calloc(rows, sizeof *d->pic);
		d->next_marks = calloc(rows, sizeof *d->next_marks);
		d->next_ok = calloc(rows, sizeof *d->next_ok);
		if (!d->pic_mem || !d->pic || !d->next_marks || !d->next_ok) {
			shown_free(d);
			return;
		}
		for (size_t r = 0; r < rows; r++)
			d->pic[r].c = d->pic_mem + r * vt_cols(vt);
		d->pic_cols = vt_cols(vt);
		d->pic_rows = vt_rows(vt);
	}
	for (int r = 0; r < vt_rows(vt); r++)
		d->pic[r].ok = false;
	memset(d->next_ok, 0, (size_t)vt_rows(vt));
}

void draw_cells_new(struct draw *d, struct vt *vt)
{
	d->cells_new = true;
	vt_mark_all(vt);
	shown_reset(d, vt);
}

/* New rows count as not drawn. */
static void shown_shift(struct draw *d, const struct vt *vt, int top, int bot, int n)
{
	if (!d->pic || d->pic_rows != vt_rows(vt))
		return;
	int len = bot - top + 1;
	n = MIN(n, len);
	struct pic_row gone[VT_MAX_ROWS];
	memcpy(gone, d->pic + top, (size_t)n * sizeof *gone);
	memmove(d->pic + top, d->pic + top + n, (size_t)(len - n) * sizeof *d->pic);
	memcpy(d->pic + bot + 1 - n, gone, (size_t)n * sizeof *gone);
	for (int r = bot + 1 - n; r <= bot; r++)
		d->pic[r].ok = false;
}

/* DRAW8. Returns false if the font lost one of its glyphs (DRAW3). */
static bool draw_row(const struct draw_in *in, struct draw_buf *b, int r,
		     const struct sel_range *sel)
{
	struct vt *vt = in->vt;
	int len;
	const struct cell *l = vt_view_line(vt, r, &len);
	int64_t abs = vt_view_abs(vt, r);
	int y0 = in->pad + r * in->ch;
	int cols = vt_cols(vt);
	int cur_x = look_cursor_shown(vt) && r == vt_cursor_y(vt) ? vt_cursor_x(vt) : -1;
	enum cursor_style style = vt_cursor_style(vt);
	static const struct cell blankc = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };

	/* Draw the backgrounds first, in runs of one color, as glyphs may lean over
	 * them. */
	int run_x = 0, run_w = 0, glyph_x1 = 0; /* glyph_x1: where the glyphs so far end */
	uint32_t run_bg = 0;
	bool lost = false;
	for (int pass = 0; pass < 2; pass++) {
		for (int col = 0; col < cols; col++) {
			struct cell c = l && col < len ? l[col] : blankc;
			/* The loop never stops on a right half: it follows its left
			 * half, which takes it along (RESIZE.md I5). */
			int span = c.attr & ATTR_WIDE ? 2 : 1;
			int x0 = in->pad + col * in->cw;
			unsigned flags = cell_marks(in, col, span, cur_x, abs, sel);
			bool cur = flags & LOOK_CURSOR;
			if (pass == 0) /* the selection keeps its own */
				flags |= LOOK_BG_ONLY;
			struct look lk;
			look_cell(&lk, c, vt_underline(vt, c), flags, style, in->palette, in->col);
			if (pass == 1 && !lk.ink && !cur) {
				col += span - 1;
				continue;
			}
			uint32_t fg = lk.fg, bg = lk.bg;
			if (pass == 0) {
				if (run_w && run_bg == bg && run_x + run_w == x0) {
					run_w += span * in->cw;
				} else {
					if (run_w)
						fill_rect(b, run_x, y0, run_w, in->ch, run_bg);
					run_x = x0;
					run_w = span * in->cw;
					run_bg = bg;
				}
				col += span - 1;
				continue;
			}
			if (lk.glyph) {
				const struct glyph *g = font_glyph(in->font, c.cp, lk.style, span == 2);
				lost |= g->lost;
				/* An italic or bold glyph may lean one cell into its
				 * neighbors. Rows are drawn whole, so what it covers
				 * there is drawn again with it. A wider glyph would
				 * cover the text after it. */
				/* blit_flat() needs a glyph that lies within its
				 * cell and the buffer, and a background that no
				 * earlier glyph leans into. */
				int ox = x0 + g->left, oy = y0 + in->ascent - g->top;
				if (g->w && !mix_only && ox >= MAX(x0, glyph_x1) &&
				    ox + g->w <= MIN(x0 + span * in->cw, b->w) && oy >= y0 &&
				    oy + g->h <= MIN(y0 + in->ch, b->h))
					blit_flat(b, g, ox, oy, fg, bg);
				else if (g->w)
					blit(b, g, x0, y0 + in->ascent, MAX(in->pad, x0 - in->cw),
					     MIN(in->pad + cols * in->cw, x0 + (span + 1) * in->cw),
					     y0, y0 + in->ch, fg);
				glyph_x1 = MAX(glyph_x1, ox + g->w);
			}
			if (lk.underline) { /* LOOK11 */
				struct look_rect ur;
				for (int i = 0; look_underline_rect(lk.ul_form, i, x0 - in->pad, span * in->cw,
								    in->ascent, in->ch, &ur); i++)
					fill_rect(b, x0 + ur.x, y0 + ur.y, ur.w, ur.h, lk.ul);
			}
			if (lk.strike)
				fill_rect(b, x0, y0 + look_strike_y(in->ascent), span * in->cw, 1, fg);
			struct look_rect rc[4];
			int nr = look_cursor_rects(lk.cursor, span * in->cw, in->ch, rc);
			for (int i = 0; i < nr; i++)
				fill_rect(b, x0 + rc[i].x, y0 + rc[i].y, rc[i].w, rc[i].h, lk.cursor_color);
			col += span - 1;
		}
		if (pass == 0 && run_w)
			fill_rect(b, run_x, y0, run_w, in->ch, run_bg);
	}
	return !lost;
}

/* DRAW4. Moves the picture up by px without a copy: it starts px rows further on in
 * its pool. At the end of the pool the remaining rows are copied to its start. Then
 * fills the new rows at the bottom and the padding at the top. Returns false if the
 * callback cannot follow, with b unchanged. */
static bool buffer_scroll(struct draw *d, const struct draw_in *in, struct draw_buf *b, int px)
{
	bool copy;
	int off = scroll_start((int)((b->data - b->pool_data) / b->w), px, b->h, b->pool_h, &copy);
	if (!d->cb.scroll(d->cb.ud, (int)(b - d->bufs), off))
		return false;
	uint32_t *to = b->pool_data + (size_t)off * b->w;
	if (copy)
		memmove(to, b->data + (size_t)px * b->w, (size_t)(b->h - px) * b->w * sizeof *to);
	b->data = to;
	fill_rect(b, 0, 0, b->w, in->pad, in->col->bg);
	fill_rect(b, 0, b->h - px, b->w, px, in->col->bg);
	way(d, copy ? WAY_SCROLL_COPY : WAY_SCROLL);
	return true;
}

/* Moves pixel rows y0 + px to y1 up to y0. A whole grid moves with its picture, a
 * scroll region is copied. */
static void shift_pixels(struct draw *d, const struct draw_in *in, struct draw_buf *b, int y0, int y1, int px)
{
	if (y0 == in->pad && y1 == in->pad + vt_rows(in->vt) * in->ch && buffer_scroll(d, in, b, px))
		return;
	memmove(b->data + (size_t)y0 * b->w, b->data + (size_t)(y0 + px) * b->w,
		(size_t)(y1 - y0 - px) * b->w * sizeof *b->data);
	way(d, WAY_REGION);
}

/* Returns whether draw_shift() will move the whole picture and draw the few rows
 * outside the block anew (move_whole()). The grid must fit the buffer, which is h
 * pixels tall. */
static bool shift_whole(const struct draw_in *in, int h)
{
	const struct vt *vt = in->vt;
	struct vt_shift s = vt_shift(vt);
	int y0, y1, px;
	return s.n && vt_marked_rows(vt, s.top, s.bot) < s.bot - s.top + 1 &&
	       move_whole(vt_rows(vt), s.top, s.bot, s.n) &&
	       shift_span(in->pad, in->ch, 0, vt_rows(vt) - 1, s.n, h, &y0, &y1, &px);
}

/* Returns whether this frame draws anew what row r of the last picture shows. A row
 * of the block counts where the move brings it: it is drawn if it is marked there,
 * or if it leaves the block at the top. A row outside the block is drawn if it is
 * marked, or if the whole picture moves. If draw_shift() does not move after all, it
 * draws the whole block. */
static bool drawn_anew(const struct vt *vt, int r, bool whole)
{
	struct vt_shift s = vt_shift(vt);
	if (s.n && r >= s.top && r <= s.bot) {
		r -= s.n;
		return r < s.top || vt_marked(vt, r);
	}
	return whole || vt_marked(vt, r);
}

/* A compositor may keep the buffer it shows, so frames alternate between two, and
 * each must start as the last one ended. To avoid copying megabytes, only rows that
 * differ are copied. Of a row that this frame draws anyway, only the part beside the
 * grid is: in a flood, copying it whole cost a tenth of the drawing. Rows that
 * scrolled in the shown buffer move here first (lag_px). Without the memory to keep
 * track, everything is copied (DRAW5). */
static void buffer_catch_up(struct draw *d, const struct draw_in *in, struct draw_buf *to, const struct draw_buf *from)
{
	if (d->differ_h != to->h) {
		memcpy(to->data, from->data, to->size);
		d->lag_px = 0;
		return;
	}
	way(d, WAY_CATCH_UP);
	if (d->lag_px) {
		shift_pixels(d, in, to, d->lag_y0, d->lag_y1, d->lag_px);
		d->lag_px = 0;
		way(d, WAY_LAG);
	}
	const struct vt *vt = in->vt;
	/* Rows outside the block are not marked yet: draw_shift() does that later. */
	bool whole = shift_whole(in, to->h);
	int gx0 = MIN(in->pad, to->w), gx1 = MIN(in->pad + vt_cols(vt) * in->cw, to->w);
	for (int y = 0; y < to->h; y++) {
		if (!d->differ[y])
			continue;
		uint32_t *dp = to->data + (size_t)y * to->w;
		const uint32_t *sp = from->data + (size_t)y * to->w;
		int r = y >= in->pad ? (y - in->pad) / in->ch : -1;
		if (r >= 0 && r < vt_rows(vt) && drawn_anew(vt, r, whole)) {
			memcpy(dp, sp, gx0 * sizeof *dp);
			memcpy(dp + gx1, sp + gx1, (to->w - gx1) * sizeof *dp);
		} else {
			memcpy(dp, sp, to->w * sizeof *dp);
		}
	}
	memset(d->differ, 0, to->h);
}

static void buffers_differ_all(struct draw *d, int h)
{
	if (d->differ_h != h) {
		free(d->differ);
		d->differ = malloc(h);
		d->differ_h = d->differ ? h : 0;
	}
	if (d->differ)
		memset(d->differ, 1, h);
}

static void buffers_differ_rows(struct draw *d, int y, int n)
{
	int end = MIN(y + n, d->differ_h);
	if (y < end)
		memset(d->differ + y, 1, end - y);
}

static const struct sel_range *selected(const struct draw *d)
{
	return d->sel ? &d->sp : NULL;
}

#ifdef MWT_CHECK_REDRAW
void draw_took(struct draw *d, enum way w)
{
	way(d, w);
}

bool draw_check_buf(const struct draw *d, const struct draw_in *in, const struct draw_buf *b,
		    int *x, int *y)
{
	static struct draw_buf ref;
	if (ref.size != b->size) {
		free(ref.data);
		ref.data = malloc(b->size);
		ref.size = ref.data ? b->size : 0;
	}
	if (!ref.data)
		return true;
	ref.w = b->w;
	ref.h = b->h;
	fill_rect(&ref, 0, 0, b->w, b->h, in->col->bg);
	mix_only = true;
	for (int r = 0; r < vt_rows(in->vt); r++)
		draw_row(in, &ref, r, selected(d));
	mix_only = false;
	for (size_t i = 0; i < b->size / sizeof *b->data; i++)
		if (ref.data[i] != b->data[i]) {
			*x = (int)(i % b->w);
			*y = (int)(i / b->w);
			return false;
		}
	return true;
}

bool draw_check(const struct draw *d, const struct draw_in *in, int *x, int *y)
{
	return draw_check_buf(d, in, &d->bufs[d->shown], x, y);
}
#endif

/* Moves the pixels of the rows that the VT core moved up as a block (vt_shift()), so
 * that only marked rows are drawn. If few rows lie outside the block, the whole picture
 * moves, which needs no copy, and those rows are drawn anew. If the block does not fit
 * in the buffer, nothing moves and the block is drawn anew.
 *
 * The buffer has just caught up, and the other one makes the same move later
 * (lag_px). If the compositor gave this buffer back at once, as with GL, the other
 * one is further behind and copies the whole picture. */
static void draw_shift(struct draw *d, const struct draw_in *in, struct draw_buf *b,
		       const struct draw_buf *last)
{
	struct vt *vt = in->vt;
	struct vt_shift s = vt_shift(vt);
	int top = s.top, bot = s.bot, n = s.n, y0, y1, px;
	bool whole = shift_whole(in, b->h); /* the same answer that buffer_catch_up() got */
	vt_shift_taken(vt);
	/* Nothing is left to move if the whole block is drawn anew, as in a flood
	 * that scrolls more than a screen per frame. */
	if (vt_marked_rows(vt, top, bot) == bot - top + 1) {
		way(d, WAY_ANEW);
		return;
	}
	if (whole) {
		if (top > 0 || bot < vt_rows(vt) - 1)
			way(d, WAY_WHOLE);
		shift_span(in->pad, in->ch, 0, vt_rows(vt) - 1, n, b->h, &y0, &y1, &px);
		vt_mark_rows(vt, 0, top - 1);
		vt_mark_rows(vt, bot + 1, vt_rows(vt) - 1);
		top = 0;
		bot = vt_rows(vt) - 1;
	} else if (!shift_span(in->pad, in->ch, top, bot, n, b->h, &y0, &y1, &px)) {
		vt_mark_rows(vt, top, bot);
		way(d, WAY_TOO_TALL);
		return;
	}
	shift_pixels(d, in, b, y0, y1, px);
	shown_shift(d, vt, top, bot, n);
	d->cb.damage(d->cb.ud, 0, y0, b->w, y1 - y0);
	if (b == last) {
		buffers_differ_all(d, b->h);
		way(d, WAY_SAME);
	}
	d->lag_y0 = y0;
	d->lag_y1 = y1;
	d->lag_px = px;
}

static const struct draw_buf *buf_shown(const struct draw *d)
{
	return d->shown >= 0 ? &d->bufs[d->shown] : NULL;
}

/* Remembers the cursor as this frame drew it. A frame that was begun and not drawn
 * keeps the one before (DRAW3). */
static void cursor_drawn(struct draw *d, const struct draw_in *in)
{
	const struct vt *vt = in->vt;
	d->last_shown = look_cursor_shown(vt);
	d->last_cx = vt_cursor_x(vt);
	d->last_cy = vt_cursor_y(vt);
	d->last_style = vt_cursor_style(vt);
	d->last_focused = in->focused;
}

bool draw_begin(struct draw *d, const struct draw_in *in, int w, int h, bool acked)
{
	struct vt *vt = in->vt;
	const struct draw_buf *last = buf_shown(d);

	/* buffer_catch_up() needs these marks. */
	bool shown = look_cursor_shown(in->vt);
	struct vt_shift s = vt_shift(vt);
	/* A new shape or focus counts too: the cursor may have been in another row
	 * in between and be back (DRAW3). */
	if (shown != d->last_shown || vt_cursor_x(vt) != d->last_cx || vt_cursor_y(vt) != d->last_cy || s.n ||
	    vt_cursor_style(vt) != d->last_style || in->focused != d->last_focused) {
		/* a move took the last drawn cursor along */
		int y = d->last_cy;
		bool moved = s.n && y >= s.top && y <= s.bot;
		y -= moved ? s.n : 0;
		if (d->last_shown && y < vt_rows(vt) && (!moved || y >= s.top))
			vt_mark(vt, y);
		if (shown)
			vt_mark(vt, vt_cursor_y(vt));
	}

	d->sel = sel_range(in->sel, &d->sp);
	/* Skip marked rows that the picture already has, unless the whole picture is
	 * drawn. */
	if (d->next_ok && d->pic_rows == vt_rows(vt))
		memset(d->next_ok, 0, (size_t)vt_rows(vt));
	if (last && last->w == w && last->h == h)
		for (int r = 0; r < vt_rows(vt); r++)
			if (vt_marked(vt, r) && row_shown(d, in, r, selected(d))) {
				vt_drawn(vt, r);
				way(d, WAY_SHOWN);
			}
	/* Without anything new there is no commit, unless a configure waits for one. */
	if (last && last->w == w && last->h == h && !acked &&
	    !vt_marked_rows(vt, 0, vt_rows(vt) - 1)) {
		way(d, WAY_NONE);
		return false;
	}
	return true;
}

void draw_frame(struct draw *d, const struct draw_in *in, int i)
{
	struct vt *vt = in->vt;
	struct draw_buf *b = &d->bufs[i];
	const struct draw_buf *last = buf_shown(d);
	const struct sel_range *sel = selected(d);
	int W = b->w, H = b->h;

	/* A grid that changes after its window size leaves the old grid's cells
	 * beside it, so draw everything (DRAW6). If it is back at the size shown,
	 * vt_resize() has marked its rows. */
	bool full = d->cells_new || b->fresh || d->last_cols != vt_cols(vt) ||
		    d->last_rows != vt_rows(vt);
	if (b != last) {
		if (last && last->w == W && last->h == H && !full)
			buffer_catch_up(d, in, b, last);
		else
			full = true;
	}
	if (full) {
		fill_rect(b, 0, 0, W, H, in->col->bg);
		vt_mark_all(vt);
		shown_reset(d, vt);
		buffers_differ_all(d, H);
		d->lag_px = 0;
		way(d, WAY_FULL);
	}
	if (vt_shift(vt).n) /* asks again: a full redraw has taken the shift */
		draw_shift(d, in, b, last);

	bool keep = d->pic_cols == vt_cols(vt) && d->pic_rows == vt_rows(vt);
	for (int r = 0; r < vt_rows(vt); r++) {
		if (!vt_marked(vt, r))
			continue;
		int r1 = r;
		while (vt_marked(vt, r1 + 1))
			r1++;
		for (int k = r; k <= r1; k++) {
			bool kept = draw_row(in, b, k, sel);
			vt_drawn(vt, k);
			if (keep)
				shown_drawn(d, in, k, kept, sel);
		}
		buffers_differ_rows(d, in->pad + r * in->ch, (r1 - r + 1) * in->ch);
		if (!full)
			d->cb.damage(d->cb.ud, 0, in->pad + r * in->ch, W, (r1 - r + 1) * in->ch);
		r = r1;
	}
	if (full)
		d->cb.damage(d->cb.ud, 0, 0, W, H);
	cursor_drawn(d, in);
	d->cells_new = false;
	d->last_cols = vt_cols(vt);
	d->last_rows = vt_rows(vt);
	b->fresh = false;
	d->shown = i;
}
