/* tests/drawsim.h - a window without a compositor, for test_draw.c and
 * tests/fuzz_draw.c: draw.c over the VT core and the selection, with a font of
 * its own. A frame goes as in mwt.c's draw(): begun, its picture picked by
 * frame_buffer(), drawn, committed. What a compositor shows is kept beside
 * the pictures: at a commit the rectangles told as damage are copied from the
 * picture, read where the scroll callback last put its start in the pool.
 *
 * After each frame the picture and that screen are compared with a full
 * redraw (draw_check()), and so they are where draw.c says there is nothing
 * new to draw. The comparison of the picture sees only the memory:
 * a right picture with too little damage, or one the compositor reads at the
 * wrong place of its pool, shows in the screen alone. Before the first frame
 * and after each new size the screen holds a colour no picture has, or
 * damage that lacks would not show where the old pixels happen to fit.
 *
 * Only what a compositor can do: a picture is held from its commit until it
 * is let go of (sim_release()), none is drawn in while held, and a new size
 * comes with a configure. The grid and the cells change through draw.c's own
 * draw_resize() and draw_cells_new(), as in mwt.c.
 *
 * Built with -DMWT_CHECK_REDRAW, for draw_check() and the ways. */
#ifndef DRAWSIM_H
#define DRAWSIM_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw.h"
#include "util.h"

/* no picture has it: each pixel drawn has its top byte set */
#define SIM_POISON 0x00c0ffeeu
#define SIM_DAMAGE_MAX (VT_MAX_ROWS + 2)
#define SIM_CELL_MAX 24 /* a cell's width and height at most, for the glyphs */

/* font.h's, which only font.c knows: the cells the glyphs are made for, and
 * a character whose glyph is lost, as font.c's for one it has not kept yet
 * and lacks the memory for; 0 for none. test_draw sets it, the scenes never
 * do: a row drawn then may differ from a full redraw until it is drawn again
 * (DRAW3). */
struct font {
	int cw, ch, ascent;
	uint32_t lost;
};

struct sim {
	struct vt *vt;
	struct sel sel;
	struct clicks clicks;
	struct draw d;
	struct draw_in in;
	struct font font;
	uint32_t palette[256];
	struct look_colors col;
	int w, h;          /* the window's size, as the last configure gave it */
	bool acked;        /* a configure not yet committed */
	int last;          /* the picture shown, -1 before any */
	bool busy[2];      /* held by the compositor */
	int start[2];      /* the pixel row of its pool the compositor reads each from */
	int pictures;      /* the pictures a pool has room for */
	bool no_scroll;    /* the scroll callback says no */
	uint32_t *screen;  /* what the compositor shows, sw x sh */
	int sw, sh;
	struct { int x, y, w, h; } damage[SIM_DAMAGE_MAX];
	int ndamage;
	unsigned ways[WAY_COUNT];
	unsigned frames;   /* committed */
	char failed[160];  /* the first check that failed, "" for none */
};

/* Glyphs made from the code point and the style, the same on every machine:
 * inside the cell, which goes by blit_flat(), leaning out of it to either
 * side, above and below, which goes by blit() and its clip, none, and far too
 * wide. Valid until the next call, as font.c's. */
const struct glyph *font_glyph(struct font *f, uint32_t cp, int style, bool wide)
{
	static struct glyph g;
	static uint8_t alpha[(4 * 2 * SIM_CELL_MAX + 1) * (3 * SIM_CELL_MAX + 1)];
	static const struct glyph lost = { .lost = true }; /* as font.c's */
	if (cp == f->lost)
		return &lost;
	int cw = f->cw * (wide ? 2 : 1), ch = f->ch;
	g = (struct glyph){ .w = cw, .h = ch, .left = 0, .top = f->ascent, .alpha = alpha };
	switch (cp % 8) {
	case 0: /* the whole cell */
		break;
	case 1: /* inside it */
		g.left = cw > 2;
		g.top = f->ascent - (ch > 2);
		g.w = cw > 2 ? cw - 2 : cw;
		g.h = ch > 2 ? ch - 2 : ch;
		break;
	case 2: /* into the next cell */
		g.left = cw / 2 + 1;
		break;
	case 3: /* into the one before */
		g.left = -(cw / 2 + 1);
		break;
	case 4: /* above and below the row */
		g.top = f->ascent + ch / 2 + 1;
		g.h = 2 * ch + 1;
		break;
	case 5: /* none */
		g.w = g.h = 0;
		break;
	case 6: /* far too wide */
		g.left = -cw - 1;
		g.w = 3 * cw + 1;
		break;
	case 7: /* below the row */
		g.top = f->ascent - ch / 2 - 1;
		break;
	}
	g.left += (style & 2) ? 1 : 0; /* italic leans */
	for (int i = 0; i < g.w * g.h; i++) {
		unsigned v = (unsigned)i * 37 + cp * 11 + (unsigned)style * 5;
		alpha[i] = v % 5 == 0 ? 0 : v % 5 == 1 ? 255 : (uint8_t)(v * 53 >> 2);
	}
	return &g;
}

static void sim_fail(struct sim *s, const char *what, int x, int y)
{
	if (!s->failed[0])
		snprintf(s->failed, sizeof s->failed, "frame %u: %s at %d,%d", s->frames, what, x, y);
}

static void sim_damage(void *ud, int x, int y, int w, int h)
{
	struct sim *s = ud;
	if (s->ndamage == SIM_DAMAGE_MAX) {
		sim_fail(s, "more damage than rows", x, y);
		return;
	}
	s->damage[s->ndamage].x = x;
	s->damage[s->ndamage].y = y;
	s->damage[s->ndamage].w = w;
	s->damage[s->ndamage].h = h;
	s->ndamage++;
}

static bool sim_scroll(void *ud, const struct draw_buf *b, int off)
{
	struct sim *s = ud;
	if (s->no_scroll)
		return false;
	s->start[b - s->d.bufs] = off;
	return true;
}

static void sim_way(void *ud, enum way w)
{
	((struct sim *)ud)->ways[w]++;
}

/* as mwt.c's sel_clear() */
static void sim_sel_clear(struct sim *s)
{
	if (s->sel.active || s->sel.dragging) {
		sel_mark(s->vt, &s->sel);
		s->sel.active = s->sel.dragging = false;
	}
}

/* as mwt.c's vt_moved() and vt_renumber() */
static void sim_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	struct sim *s = ud;
	bool went;
	if (sel_rows_moved(s->vt, &s->sel, &s->clicks, lo, hi, n, &went) == SEL_ENDS) {
		if (went)
			s->ways[WAY_SEL_ENDS]++;
		sim_sel_clear(s);
	}
}

static void sim_renumber(void *ud, int64_t from, int64_t n)
{
	struct sim *s = ud;
	if (sel_renumber(&s->sel, from, n))
		sim_sel_clear(s);
	sel_renumber_line(&s->clicks.abs, from, n);
}

static void sim_reply(void *ud, const char *b, size_t n)
{
	(void)ud, (void)b, (void)n;
}

/* While draw.c runs: test_draw.c fails allocations only then, not the
 * window's own or the check's. */
static bool sim_drawing;

/* the grid that fits the window, as mwt.c's update_grid() has it */
static void sim_fit(const struct sim *s, int *cols, int *rows)
{
	*cols = (s->w - 2 * s->in.pad) / s->in.cw;
	*rows = (s->h - 2 * s->in.pad) / s->in.ch;
	*cols = *cols < 1 ? 1 : *cols > VT_MAX_COLS ? VT_MAX_COLS : *cols;
	*rows = *rows < 1 ? 1 : *rows > VT_MAX_ROWS ? VT_MAX_ROWS : *rows;
}

/* A window of w x h pixels with cells of cw x ch and pad around them, its grid
 * what fits, and a history of hist lines: configured, nothing drawn yet. */
static bool sim_new(struct sim *s, int w, int h, int cw, int ch, int ascent, int pad, int hist)
{
	static const uint32_t sixteen[16] = {
		0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
		0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff,
	};
	*s = (struct sim){ .w = w, .h = h, .acked = true, .last = -1, .pictures = 2,
			   .font = { .cw = cw, .ch = ch, .ascent = ascent } };
	s->col = (struct look_colors){ .fg = 0xd8d8d8, .bg = 0x1c1c2c, .cursor = 0xffaa00,
				       .sel_fg = 0x101010, .sel_bg = 0x99bbee, .min_contrast = 1 };
	memcpy(s->col.palette, sixteen, sizeof sixteen);
	look_palette(s->palette, s->col.palette);
	s->in = (struct draw_in){ .sel = &s->sel, .font = &s->font, .cw = cw, .ch = ch,
				  .ascent = ascent, .pad = pad, .palette = s->palette,
				  .col = &s->col, .focused = true };
	s->d.cb = (struct draw_callbacks){ .damage = sim_damage, .scroll = sim_scroll,
					   .way = sim_way, .ud = s };
	struct vt_callbacks cb = { .write = sim_reply, .moved = sim_moved,
				   .renumber = sim_renumber, .ud = s };
	int cols, rows;
	sim_fit(s, &cols, &rows);
	s->in.vt = s->vt = vt_new(cols, rows, hist, &cb);
	return s->vt != NULL;
}

static void sim_free(struct sim *s)
{
	for (int i = 0; i < 2; i++)
		free(s->d.bufs[i].pool_data);
	free(s->d.differ);
	free(s->d.pic);
	free(s->d.pic_mem);
	free(s->d.next_marks);
	free(s->d.next_ok);
	free(s->screen);
	vt_free(s->vt);
}

/* The grid takes the window's size, as mwt.c's update_grid(): at once after a
 * configure, or later, as while the pointer resizes the window and after a
 * zoom key held. False where the VT core had no memory for it. */
static bool sim_grid(struct sim *s)
{
	int cols, rows;
	sim_fit(s, &cols, &rows);
	if (cols == s->vt->cols && rows == s->vt->rows)
		return true;
	sim_drawing = true;
	bool ok = draw_resize(&s->d, s->vt, &s->sel, &s->clicks, cols, rows);
	sim_drawing = false;
	return ok;
}

/* a configure: the window is w x h from now on */
static void sim_configure(struct sim *s, int w, int h)
{
	s->w = w;
	s->h = h;
	s->acked = true;
}

/* a zoom: other cells, as mwt.c's zoom() */
static void sim_cells(struct sim *s, int cw, int ch, int ascent)
{
	s->font = (struct font){ .cw = cw, .ch = ch, .ascent = ascent };
	s->in.cw = cw;
	s->in.ch = ch;
	s->in.ascent = ascent;
	sim_drawing = true;
	draw_cells_new(&s->d, s->vt);
	sim_drawing = false;
}

/* a read of output, as mwt.c's read_pty() and output_done() */
static void sim_write(struct sim *s, const char *buf, size_t n)
{
	vt_write(s->vt, buf, n);
	if (sel_overwritten(&s->sel, s->vt))
		sim_sel_clear(s);
	sel_refit(s->vt, &s->sel);
	vt_changed_start(s->vt);
}

static void sim_puts(struct sim *s, const char *text)
{
	sim_write(s, text, strlen(text));
}

/* the keyboard's focus came or went, as kb_enter() and kb_leave() */
static void sim_focus(struct sim *s, bool focused)
{
	s->in.focused = focused;
}

/* the left button pressed on a cell of the rows shown, the pointer moved
 * there with it held, and let go: as ptr_button() and ptr_motion() */
static void sim_press(struct sim *s, int row, int col, uint32_t time)
{
	int64_t abs = (int64_t)s->vt->scrolled - s->vt->view + row;
	sel_mark(s->vt, &s->sel);
	sel_press(s->vt, &s->sel, &s->clicks, time, abs, col, 400);
	sel_mark(s->vt, &s->sel);
}

static void sim_drag(struct sim *s, int row, int col)
{
	if (s->sel.dragging)
		sel_drag(s->vt, &s->sel, (int64_t)s->vt->scrolled - s->vt->view + row, col);
}

static void sim_let_go(struct sim *s)
{
	s->sel.dragging = false;
}

/* Shift and the left button, and select all: as ptr_button() and select_all() */
static void sim_extend(struct sim *s, int row, int col)
{
	if (!s->sel.active)
		return;
	sel_mark(s->vt, &s->sel);
	sel_extend(s->vt, &s->sel, (int64_t)s->vt->scrolled - s->vt->view + row, col);
	sel_mark(s->vt, &s->sel);
}

static void sim_all(struct sim *s)
{
	struct sel old = s->sel;
	if (!sel_all(s->vt, &s->sel))
		return;
	sel_mark(s->vt, &old);
	sel_mark(s->vt, &s->sel);
}

/* the compositor lets go of a picture it held */
static void sim_release(struct sim *s, int i)
{
	s->busy[i] = false;
}

static bool sim_picture(struct sim *s, int i, int w, int h)
{
	int pool_h = pool_rows(w, h, s->pictures);
	if (!pool_h)
		return false;
	size_t n = (size_t)pool_h * w;
	uint32_t *p = malloc(n * sizeof *p);
	if (!p)
		abort();
	for (size_t k = 0; k < n; k++)
		p[k] = SIM_POISON;
	free(s->d.bufs[i].pool_data);
	s->d.bufs[i] = (struct draw_buf){ .pool_data = p, .pool_h = pool_h, .data = p, .w = w, .h = h,
					  .size = (size_t)w * h * 4 };
	s->start[i] = 0;
	return true;
}

enum { SIM_NOTHING, SIM_NO_PICTURE, SIM_DRAWN };

/* A frame, as mwt.c's draw(): SIM_NOTHING where draw_begin() found nothing
 * new, SIM_NO_PICTURE with both held, SIM_DRAWN once committed and checked;
 * s->failed says what a check found. */
static int sim_frame(struct sim *s)
{
	struct draw *d = &s->d;
	const struct draw_buf *last = s->last >= 0 ? &d->bufs[s->last] : NULL;
	struct draw_span sp;
	sim_drawing = true;
	bool begun = draw_begin(d, &s->in, last, s->w, s->h, s->acked, &sp);
	sim_drawing = false;
	int x = 0, y = 0;
	if (!begun) {
		/* no frame: the picture shown and the screen are right as they are */
		struct draw_buf scr = { .data = s->screen, .w = s->sw, .h = s->sh,
					.size = last ? last->size : 0 };
		if (!last)
			sim_fail(s, "no frame, and no picture is shown", 0, 0);
		else if (!draw_check(&s->in, last, &sp, &x, &y))
			sim_fail(s, "no frame, and the picture shown differs from a full redraw", x, y);
		else if (!draw_check(&s->in, &scr, &sp, &x, &y))
			sim_fail(s, "no frame, and what the compositor shows differs from a full redraw", x, y);
		return SIM_NOTHING;
	}
	bool sized[2] = { d->bufs[0].w == s->w && d->bufs[0].h == s->h,
			  d->bufs[1].w == s->w && d->bufs[1].h == s->h };
	int bi = frame_buffer(s->last, s->busy, sized, s->acked);
	if (bi < 0)
		return SIM_NO_PICTURE;
	struct draw_buf *b = &d->bufs[bi];
	bool fresh = b->w != s->w || b->h != s->h;
	if (fresh && !sim_picture(s, bi, s->w, s->h))
		return SIM_NO_PICTURE;
	s->ndamage = 0;
	sim_drawing = true;
	draw_frame(d, &s->in, b, last, fresh, &sp);
	sim_drawing = false;

	if (!draw_check(&s->in, b, &sp, &x, &y))
		sim_fail(s, "the picture differs from a full redraw", x, y);
	/* the commit: what the compositor takes of the picture */
	if (s->sw != b->w || s->sh != b->h) {
		free(s->screen);
		s->screen = malloc(b->size);
		if (!s->screen)
			abort();
		s->sw = b->w;
		s->sh = b->h;
		for (size_t k = 0; k < b->size / 4; k++)
			s->screen[k] = SIM_POISON;
	}
	if (s->start[bi] < 0 || s->start[bi] > b->pool_h - b->h) {
		sim_fail(s, "the picture starts outside its pool", 0, s->start[bi]);
		return SIM_DRAWN;
	}
	const uint32_t *shown = b->pool_data + (size_t)s->start[bi] * b->w;
	for (int i = 0; i < s->ndamage; i++) {
		int x0 = s->damage[i].x, y0 = s->damage[i].y;
		int x1 = x0 + s->damage[i].w, y1 = y0 + s->damage[i].h;
		x0 = x0 < 0 ? 0 : x0;
		y0 = y0 < 0 ? 0 : y0;
		x1 = x1 > b->w ? b->w : x1;
		y1 = y1 > b->h ? b->h : y1;
		for (int yy = y0; yy < y1 && x0 < x1; yy++)
			memcpy(s->screen + (size_t)yy * b->w + x0, shown + (size_t)yy * b->w + x0,
			       (size_t)(x1 - x0) * 4);
	}
	struct draw_buf scr = { .data = s->screen, .w = b->w, .h = b->h, .size = b->size };
	if (!draw_check(&s->in, &scr, &sp, &x, &y))
		sim_fail(s, "what the compositor shows differs from a full redraw", x, y);
	s->busy[bi] = true;
	s->last = bi;
	s->acked = false;
	s->frames++;
	return SIM_DRAWN;
}

/* What a program writes, for SIM_SAYS: scrolls of the screen and of regions,
 * lines put in and taken out, the screens, the cursor's looks, what a cell
 * looks like, wide characters */
static const char *const sim_says[] = {
	"\n", "\r\n", "\r", "\033M", "\033[H", "\033[2;4r", "\033[1;3r", "\033[2;99r", "\033[3;7r",
	"\033[r", "\033[L", "\033[M", "\033[2L", "\033[3M", "\033[S", "\033[T", "\033[2S", "\033[9S",
	"\033[?1049h", "\033[?1049l", "\033[2J", "\033[K", "\033[?25l", "\033[?25h", "\033[1 q",
	"\033[3 q", "\033[5 q", "\033[0 q", "\033[4m", "\033[4:3m", "\033[4:2m", "\033[58;5;1m",
	"\033[9m", "\033[7m", "\033[1m", "\033[3m", "\033[2m", "\033[0m", "\033[31;44m",
	"\033[38;2;200;20;90m", "\xe4\xb8\xad", "\xe6\x96\x87\xe5\xad\x97", "abc", "x", "W",
	"0123456789", "\t", " ", "\033[A", "\033[B", "\033[C", "\033[D", "\033[5;1H", "\033[99;99H",
	"\033[2;3H", "defghijklmnopqrstuvw",
};
#define SIM_SAYS_N (sizeof sim_says / sizeof sim_says[0])

/* The commands of a scene, a byte each with its arguments after it; the high
 * four bits are an argument too. */
enum {
	SIM_TEXT,      /* a length and that many bytes of output */
	SIM_SAYS,      /* an index into sim_says */
	SIM_FRAME,     /* bit 4: the compositor then lets go of the other picture,
	                * bit 5: of this one */
	SIM_RELEASE,   /* bit 4: which picture */
	SIM_CONFIGURE, /* a width and a height; bit 4: the grid follows at once */
	SIM_GRID,      /* the grid takes the window's size */
	SIM_CELLS,     /* a width, a height and an ascent; bit 4: the grid at once */
	SIM_PRESS,     /* a row and a column; bit 4: right after the press before */
	SIM_DRAG,      /* a row and a column */
	SIM_LET_GO,
	SIM_EXTEND,    /* a row and a column */
	SIM_ALL,
	SIM_VIEW,      /* how far, signed */
	SIM_FOCUS,     /* bit 4: with it */
	SIM_NO_SCROLL, /* bit 4: the scroll callback says no */
	SIM_OPS
};
#define SIM_HEAD 7 /* the bytes a scene begins with, see sim_scene() */

/* Where sim_scene() says each command as it plays it, to read a finding by;
 * NULL for nowhere. */
static FILE *sim_told;

static void sim_tell(const struct sim *s, size_t at, int op, int bits, const uint8_t *a, size_t n,
		     int frame)
{
	static const char *const name[SIM_OPS + 1] = {
		"text", "says", "frame", "release", "configure", "grid", "cells", "press", "drag",
		"let-go", "extend", "all", "view", "focus", "no-scroll", "none",
	};
	static const char *const way[WAY_COUNT] = {
		"full", "catch-up", "lag", "scroll", "scroll-copy", "region", "whole", "anew",
		"too-tall", "same", "shown", "none", "sel-ends",
	};
	if (!sim_told)
		return;
	fprintf(sim_told, "%5zu %s %d", at, name[op], bits);
	for (size_t i = 0; i < n; i++)
		fprintf(sim_told, op == SIM_TEXT && i ? "%02x" : " %d", a[i]);
	if (op == SIM_FRAME) {
		fprintf(sim_told, "  -> %s, picture %d, %dx%d, grid %dx%d, damage %d, ways so far:",
			frame == SIM_DRAWN ? "drawn" : frame == SIM_NOTHING ? "nothing new" : "no picture",
			s->last, s->w, s->h, s->vt->cols, s->vt->rows, s->ndamage);
		for (int w = 0; w < WAY_COUNT; w++)
			if (s->ways[w])
				fprintf(sim_told, " %s %u", way[w], s->ways[w]);
	}
	fputc('\n', sim_told);
}

/* A scene from bytes: the cells, the padding, the history, the window and the
 * pool's room first, then commands until the bytes end or a check fails.
 * False where the bytes are too few or there is no memory for the VT core. */
static bool sim_scene(struct sim *s, const uint8_t *p, size_t n)
{
	if (n < SIM_HEAD)
		return false;
	int cw = 1 + p[0] % 8, ch = 1 + p[1] % 8;
	static const int hist[] = { 0, 4, 40 };
	if (!sim_new(s, 1 + p[4] % 96, 1 + p[5] % 64, cw, ch, p[2] % (ch + 1), p[3] % 4,
		     hist[p[3] / 4 % 3]))
		return false;
	s->pictures = 1 + p[6] % 3;
	uint32_t time = 0;
	size_t i = SIM_HEAD;
#define SIM_ARGS(k) if (n - i < (k)) break; const uint8_t *a = p + i; i += (k)
	while (i < n && !s->failed[0]) {
		int op = p[i] % 16, bits = p[i] >> 4, frame = 0;
		size_t at = i++;
		if (op == SIM_TEXT) {
			SIM_ARGS(1);
			size_t len = a[0] < n - i ? a[0] : n - i;
			sim_write(s, (const char *)p + i, len);
			i += len;
		} else if (op == SIM_SAYS) {
			SIM_ARGS(1);
			sim_puts(s, sim_says[a[0] % SIM_SAYS_N]);
		} else if (op == SIM_FRAME) {
			frame = sim_frame(s);
			if (frame == SIM_DRAWN) {
				if (bits & 1)
					sim_release(s, 1 - s->last);
				if (bits & 2)
					sim_release(s, s->last);
			}
		} else if (op == SIM_RELEASE) {
			sim_release(s, bits & 1);
		} else if (op == SIM_CONFIGURE) {
			SIM_ARGS(2);
			sim_configure(s, 1 + a[0] % 96, 1 + a[1] % 64);
			if (bits & 1)
				sim_grid(s);
		} else if (op == SIM_GRID) {
			sim_grid(s);
		} else if (op == SIM_CELLS) {
			SIM_ARGS(3);
			sim_cells(s, 1 + a[0] % 8, 1 + a[1] % 8, a[2] % (2 + a[1] % 8));
			if (bits & 1)
				sim_grid(s);
		} else if (op == SIM_PRESS) {
			SIM_ARGS(2);
			time += bits & 1 ? 1 : 1000;
			sim_press(s, a[0] % s->vt->rows, a[1] % s->vt->cols, time);
		} else if (op == SIM_DRAG) {
			SIM_ARGS(2);
			sim_drag(s, a[0] % s->vt->rows, a[1] % s->vt->cols);
		} else if (op == SIM_LET_GO) {
			sim_let_go(s);
		} else if (op == SIM_EXTEND) {
			SIM_ARGS(2);
			sim_extend(s, a[0] % s->vt->rows, a[1] % s->vt->cols);
		} else if (op == SIM_ALL) {
			sim_all(s);
		} else if (op == SIM_VIEW) {
			SIM_ARGS(1);
			vt_scroll_view(s->vt, (int8_t)a[0] % 8);
		} else if (op == SIM_FOCUS) {
			sim_focus(s, bits & 1);
		} else if (op == SIM_NO_SCROLL) {
			s->no_scroll = bits & 1;
		}
		sim_tell(s, at, op, bits, p + at + 1, i - at - 1, frame);
	}
#undef SIM_ARGS
	return true;
}

#endif
