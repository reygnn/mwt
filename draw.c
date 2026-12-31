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

/* Red and blue in one word, 16 bits each, and green on its own, all of them times
 * 255: the pixel they make. A lane holds at most 255 * 255, and for those
 * (x + 1 + (x >> 8)) >> 8 is exactly x / 255, so this gives the same pixels as
 * dividing each channel, which tests/pixel.py relies on. */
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

/* cut to the picture: a grid may be larger than it (DRAW7) */
static void fill_rect(struct draw_buf *b, int x, int y, int w, int h, uint32_t c)
{
	int x1 = MIN(x + w, b->w), y1 = MIN(y + h, b->h);
	x = MAX(x, 0);
	y = MAX(y, 0);
	if (x >= x1 || y >= y1)
		return;
	/* one row by hand, the others copied: memcpy has the wide stores */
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
	/* the clip once, in glyph coordinates, and not at every pixel; and to
	 * the picture (DRAW7) */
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

/* draw_check() draws its picture with blit() alone: the table against the mixing */
static bool mix_only;

/* A glyph on its cell's background where nothing was drawn over that yet: a
 * pixel is what its alpha makes of the two colors, mixed once for the pair
 * and looked up. Pixel by pixel in blit() it was three quarters of the drawing. */
static void blit_flat(struct draw_buf *b, const struct glyph *g, int ox, int oy, uint32_t fg,
		      uint32_t bg)
{
	static uint32_t lut[256], lut_fg, lut_bg;
	static bool have;
	if (!have || lut_fg != fg || lut_bg != bg) {
		/* blend() of each a, by adding: from one a to the next both words
		 * grow by the same. Text in another color at each cell makes a table
		 * for each, and with blend()'s products that took half of its frame:
		 * SSE2 has none of four words at once. */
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

/* What is drawn over a cell of row r beside the cell itself: the cursor, in
 * column cur_x of the row or -1 for none, and the selection, NULL for none */
/* inlined: called for each cell drawn, out of line it cost 2 % of a frame */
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

/* What draw_row() draws a row from beside its cells: the cursor, the columns of the
 * selection on it, as sel_covers() takes them, and what the numbers of underline
 * colors stand for (VT42). The size changes only with a full redraw. */
struct row_marks {
	int64_t sel_lo, sel_hi;
	unsigned ul_moved;
	int len;      /* of the cells of vt_view_line() */
	int cur_x;    /* -1 without the cursor */
	unsigned cur; /* its shape and the focus */
};

/* A row of the picture shown: its cells and marks as drawn */
struct pic_row {
	struct cell *c;
	struct row_marks m;
	bool ok; /* drawn; not after a move left the row behind */
};

/* The columns of sel on line abs, as sel_covers() takes them: none, or from lo
 * (with a wide cell's right half) to hi */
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
	memset(m, 0, sizeof *m); /* no padding to compare */
	int64_t abs = vt_view_abs(vt, r);
	const struct cell *l = vt_view_line(vt, r, &m->len);
	if (!l)
		m->len = 0;
	m->sel_lo = INT64_MAX; /* none */
	m->sel_hi = INT64_MIN;
	if (sel)
		span_on(sel, abs, &m->sel_lo, &m->sel_hi);
	m->ul_moved = vt_ul_moved(vt);
	bool cur_row = look_cursor_shown(vt) && r == vt_cursor_y(vt);
	m->cur_x = cur_row ? vt_cursor_x(vt) : -1;
	m->cur = cur_row ? (unsigned)vt_cursor_style(vt) << 1 | in->focused : 0;
	return l;
}

/* Whether row r is drawn in the picture shown already: its rows moved up by
 * vt_shift() first, as draw_shift() moves them. A row drawn from the same
 * cells and marks is the same in each pixel. A row the buffer cuts is cut
 * the same way while its size stays, and a move takes none (UTIL5). The
 * marks found stay in next_marks for the row once drawn (shown_drawn()).
 * DRAW3. */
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

/* Row r was drawn: its cells and marks, as row_shown() found them if it looked.
 * One drawn with a glyph the font lost is not taken as shown (DRAW3). */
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

/* Room for the rows of a grid, all of them not drawn; without the memory
 * every row is drawn (DRAW5) */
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

/* Rows top to bot of the picture moved up by n: so do the rows shown. The
 * room of those that went takes the rows that came, not drawn. */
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

/* A row's pixels: DRAW8. False where the font lost a glyph it drew: the row
 * may look otherwise when drawn again from the same cells (DRAW3). */
static bool draw_row(const struct draw_in *in, struct draw_buf *b, int r,
		     const struct sel_range *sel)
{
	struct vt *vt = in->vt;
	int len;
	const struct cell *l = vt_view_line(vt, r, &len);
	int64_t abs = vt_view_abs(vt, r);
	int y0 = in->pad + r * in->ch;
	/* asked once, not for each cell */
	int cols = vt_cols(vt);
	int cur_x = look_cursor_shown(vt) && r == vt_cursor_y(vt) ? vt_cursor_x(vt) : -1;
	enum cursor_style style = vt_cursor_style(vt);
	static const struct cell blankc = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };

	/* Backgrounds first, a run of cells of one color at a time, then what goes on
	 * top. Each of those stays inside its own cell, so the order does not show. */
	int run_x = 0, run_w = 0, glyph_x1 = 0; /* glyph_x1: the glyphs so far end there */
	uint32_t run_bg = 0;
	bool lost = false;
	for (int pass = 0; pass < 2; pass++) {
		for (int col = 0; col < cols; col++) {
			struct cell c = l && col < len ? l[col] : blankc;
			/* a right half follows its left half within len (RESIZE.md
			 * I5), which takes it along: the loop never stops on one */
			int span = c.attr & ATTR_WIDE ? 2 : 1;
			int x0 = in->pad + col * in->cw;
			unsigned flags = cell_marks(in, col, span, cur_x, abs, sel);
			bool cur = flags & LOOK_CURSOR;
			if (pass == 0) /* the selection's are kept */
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
				/* A cell beyond its own either way, in the grid: an
				 * italic or a bold leans into the next, and as rows
				 * are drawn whole, what it covers there is drawn again
				 * with it. No more: a glyph far too wide would cover
				 * the text after it; font.c fits the fallback ones. */
				/* inside its cell, which no glyph before it leans into,
				 * and inside the buffer, which a tiny window has less of */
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
			if (lk.underline) { /* its form and color (LOOK11) */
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

/* The picture moves up by px without a copy: it starts px rows further on in its
 * pool, where what shows it starts then too (draw_callbacks.scroll). At the
 * pool's end the rows that stay are copied to its start, once. What moved in
 * at the bottom was no picture, and the padding at the top was grid: both
 * filled. False where the callback cannot follow, b as it was (DRAW4). */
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

/* Pixel rows y0 + px to y1 (not included) of the picture move up to y0: the
 * whole grid with the picture, the rows of a scroll region copied. */
static void shift_pixels(struct draw *d, const struct draw_in *in, struct draw_buf *b, int y0, int y1, int px)
{
	if (y0 == in->pad && y1 == in->pad + vt_rows(in->vt) * in->ch && buffer_scroll(d, in, b, px))
		return;
	memmove(b->data + (size_t)y0 * b->w, b->data + (size_t)(y0 + px) * b->w,
		(size_t)(y1 - y0 - px) * b->w * sizeof *b->data);
	way(d, WAY_REGION);
}

/* Whether draw_shift() moves the whole picture for the block the VT core moved
 * (vt_shift()) in a buffer h pixels tall, and draws the rows outside it anew:
 * some of the block stays, few rows lie outside it (move_whole()), and the
 * grid fits the buffer. */
static bool shift_whole(const struct draw_in *in, int h)
{
	const struct vt *vt = in->vt;
	struct vt_shift s = vt_shift(vt);
	int y0, y1, px;
	return s.n && vt_marked_rows(vt, s.top, s.bot) < s.bot - s.top + 1 &&
	       move_whole(vt_rows(vt), s.top, s.bot, s.n) &&
	       shift_span(in->pad, in->ch, 0, vt_rows(vt) - 1, s.n, h, &y0, &y1, &px);
}

/* Whether this frame draws the grid of row r of the picture as the last frame
 * left it: the row it is after the move (vt_shift()) is marked, or it leaves
 * the block at the top, or it lies outside a block that moves the whole
 * picture (whole). Should draw_shift() not move after all, it draws the whole
 * block. */
static bool drawn_anew(const struct vt *vt, int r, bool whole)
{
	struct vt_shift s = vt_shift(vt);
	if (s.n && r >= s.top && r <= s.bot) {
		r -= s.n;
		return r < s.top || vt_marked(vt, r);
	}
	return whole || vt_marked(vt, r);
}

/* A compositor may hold on to the buffer it shows, so frames alternate between two,
 * and each must start as the last one ended. Most frames change little, and the
 * whole picture is megabytes: only the rows that differ get copied. Of a cell row
 * this frame draws anew, only what lies beside the grid (drawn_anew()): copied whole
 * while a block is to move, a flood copied the picture and then drew most of it
 * over, a tenth of what drawing cost there. Rows a scroll moved in the one shown move
 * here first, as they did there (lag_px). Without the memory to keep track, all
 * of it (DRAW5). */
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
	/* the rows outside the block draw_shift() draws anew, which it marks
	 * only after this */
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

/* The selection as the frame begun draws it, NULL for none */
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

/* The rows the VT core moved up as a block since the last frame (vt_shift()):
 * their pixels move, and only the rows it marked are drawn. A block with few rows
 * outside it that keeps many (move_whole()) moves the whole picture, which a pool
 * does without a copy, and those rows are drawn anew where they belong. In
 * a buffer that has just caught up, which no row differs from the other in: the
 * other moves the same rows when it catches up in turn (lag_px). The same
 * buffer again, which a compositor that draws with GL lets go of at once, as it
 * has a copy: the other is more than this move behind then, and takes all of
 * the picture. The block is drawn anew instead in a grid taller than the buffer.
 * A selection moves with its text (SEL19), and the rows it marked move with
 * theirs; one that ends with the move marks where its rows went (term_moved()). */
static void draw_shift(struct draw *d, const struct draw_in *in, struct draw_buf *b,
		       const struct draw_buf *last)
{
	struct vt *vt = in->vt;
	struct vt_shift s = vt_shift(vt);
	int top = s.top, bot = s.bot, n = s.n, y0, y1, px;
	bool whole = shift_whole(in, b->h); /* as buffer_catch_up() took it */
	vt_shift_taken(vt);
	/* All of the block is drawn anew: nothing to move. In a flood more than a
	 * screen scrolls by in a frame, and the VT core's count starts again. */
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

/* NULL before the first frame */
static const struct draw_buf *buf_shown(const struct draw *d)
{
	return d->shown >= 0 ? &d->bufs[d->shown] : NULL;
}

/* The cursor as a frame drew it. A frame begun and not drawn leaves the one
 * of the frame before: its row goes by the picture's rows, which a move
 * that still waits has not changed (DRAW3). */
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

	/* first, so that buffer_catch_up knows the rows of the cursor are drawn anew */
	bool shown = look_cursor_shown(in->vt);
	struct vt_shift s = vt_shift(vt);
	/* or has another shape, or the focus came or went: the cursor may have
	 * been in another row then, and be back where it was drawn (DRAW3) */
	if (shown != d->last_shown || vt_cursor_x(vt) != d->last_cx || vt_cursor_y(vt) != d->last_cy || s.n ||
	    vt_cursor_style(vt) != d->last_style || in->focused != d->last_focused) {
		/* the cursor drawn last moved with its row, if that moved */
		int y = d->last_cy;
		bool moved = s.n && y >= s.top && y <= s.bot;
		y -= moved ? s.n : 0;
		if (d->last_shown && y < vt_rows(vt) && (!moved || y >= s.top))
			vt_mark(vt, y);
		if (shown)
			vt_mark(vt, vt_cursor_y(vt));
	}

	d->sel = sel_range(in->sel, &d->sp);
	/* A row written again as it was, or marked for a mark that is where it
	 * was, is in the picture already. A frame that draws it all anew draws
	 * every row. */
	if (d->next_ok && d->pic_rows == vt_rows(vt))
		memset(d->next_ok, 0, (size_t)vt_rows(vt));
	if (last && last->w == w && last->h == h)
		for (int r = 0; r < vt_rows(vt); r++)
			if (vt_marked(vt, r) && row_shown(d, in, r, selected(d))) {
				vt_drawn(vt, r);
				way(d, WAY_SHOWN);
			}
	/* Nothing new, as for a title alone: no commit. One a configure waits
	 * for still goes out. */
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

	/* A grid that changed after its window size, as a resize with the
	 * pointer has it, leaves the old one's cells beside it in a buffer of
	 * that size (DRAW6). One that changed and is back is in the picture shown,
	 * its rows marked by vt_resize(). */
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
	if (vt_shift(vt).n) /* asked anew: a full redraw has taken it */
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
