/* tests/drawsim.h - a window without a compositor, for test_draw.c and
 * tests/fuzz_draw.c. frame.c and draw.c draw the VT core and the selection with the
 * font of tests/simfont.h, and output comes through term.c. What show.c does with the
 * compositor is done here in memory: pictures are made, committed and let go of.
 *
 * The screen has what a compositor would show. At a commit, the rectangles told as
 * damage are copied to it from the picture, which is read from where the scroll
 * callback last put its start in the pool. After each frame, also one with nothing new,
 * the picture and the screen are compared with a full redraw (draw_check()). Too little
 * damage, or a picture read from the wrong place, shows only on the screen. At first
 * and after each new size the screen has a color that no picture has. Otherwise,
 * missing damage could go unnoticed because the old pixels happen to be right.
 *
 * The window also keeps what a compositor knows: the pictures it holds, the configure
 * that waits for a commit, the frame callback to come and the timer. What frame.c does
 * is checked against that (MWT4, FRAME5 to FRAME7), and nothing may be drawn in a
 * picture that is held.
 *
 * A scene can do only what a compositor can. A picture is held from its commit until
 * sim_release(), and a new size comes with a configure. Whether mwt.c calls
 * frame_changed() for everything new is not tested here, as sim_frame() always does.
 *
 * Needs -DMWT_CHECK_REDRAW, for draw_check() and the ways. */
#ifndef DRAWSIM_H
#define DRAWSIM_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw_priv.h"
#include "frame.h"
#include "simfont.h"
#include "term.h"
#include "util.h"

/* No picture has this color: each pixel drawn has its top byte set. */
#define SIM_POISON 0x00c0ffeeu
#define SIM_DAMAGE_MAX (VT_MAX_ROWS + 2)

struct sim {
	struct vt *vt;
	struct sel *sel;
	struct draw *d;
	struct draw_in in;
	struct font font;
	uint32_t palette[256];
	struct look_colors col;
	struct frame *f;
	struct term term;
	int w, h;          /* from the last configure */
	bool acked;        /* a configure waits for its commit */
	int last;          /* the picture shown, as draw_shown() says; -1 before the first */
	int last_cw, last_ch; /* its cells */
	uint32_t *pool[2];
	bool busy[2];      /* held by the compositor */
	bool out;          /* the frame callback of the last commit is still to come */
	bool timer;        /* runs, and ends 2026 */
	bool output;       /* output came after the last frame */
	bool no_callback, no_memory, no_timer; /* callbacks of show.c that fail */
	bool no_sync;      /* a timer could not be set, so 2026 is off for good */
	int start[2];      /* where in its pool the compositor reads each, in rows */
	int pictures;      /* how many pictures a pool has room for */
	bool no_scroll;    /* the scroll callback fails */
	uint32_t *screen;  /* what the compositor shows, sw x sh */
	int sw, sh;
	struct { int x, y, w, h; } damage[SIM_DAMAGE_MAX];
	int ndamage;
	unsigned ways[WAY_COUNT];
	unsigned frames;   /* committed */
	char failed[160];  /* the first check that failed, or "" */
};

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

static bool sim_scroll(void *ud, int i, int off)
{
	struct sim *s = ud;
	if (s->no_scroll)
		return false;
	s->start[i] = off;
	return true;
}

static void sim_way(void *ud, enum way w)
{
	((struct sim *)ud)->ways[w]++;
}

static void sim_reply(void *ud, const char *b, size_t n)
{
	(void)ud, (void)b, (void)n;
}

/* Set while frame.c and draw.c run and while the grid changes. test_draw.c lets
 * allocations fail only then, and not those of the window or of the check. */
static bool sim_drawing;

static bool sim_picture(void *ud, int i, int w, int h);
static void sim_gone(void *ud, int i);
static bool sim_commit(void *ud, const struct draw_in *in, int i);
static void sim_commit_shown(void *ud);
static bool sim_timer(void *ud, int ms);
static void sim_term_picture(void *ud);
static void sim_configure(struct sim *s, int w, int h);

static void sim_fit(const struct sim *s, int *cols, int *rows)
{
	grid_size(s->w, s->h, s->in.pad, s->in.cw, s->in.ch, VT_MAX_COLS, VT_MAX_ROWS, cols, rows);
}

/* Makes a window of w x h pixels, with cells of cw x ch, pad around them, the grid
 * that fits and hist lines of history. It is configured, and nothing is drawn yet. */
static bool sim_new(struct sim *s, int w, int h, int cw, int ch, int ascent, int pad, int hist)
{
	static const uint32_t sixteen[16] = {
		0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
		0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff,
	};
	*s = (struct sim){ .w = w, .h = h, .last = -1, .pictures = 2,
			   .font = { .cw = cw, .ch = ch, .ascent = ascent } };
	s->col = (struct look_colors){ .fg = 0xd8d8d8, .bg = 0x1c1c2c, .cursor = 0xffaa00,
				       .sel_fg = 0x101010, .sel_bg = 0x99bbee, .min_contrast = 1 };
	memcpy(s->col.palette, sixteen, sizeof sixteen);
	look_palette(s->palette, s->col.palette);
	s->sel = sel_new();
	if (!s->sel)
		abort();
	s->in = (struct draw_in){ .sel = s->sel, .font = &s->font, .cw = cw, .ch = ch,
				  .ascent = ascent, .pad = pad, .palette = s->palette,
				  .col = &s->col, .focused = true };
	s->d = draw_new(&(struct draw_callbacks){ .damage = sim_damage, .scroll = sim_scroll,
						  .way = sim_way, .ud = s });
	if (!s->d)
		abort();
	struct vt_callbacks cb = { .write = sim_reply, .moved = term_moved,
				   .renumber = term_renumber, .ud = &s->term };
	int cols, rows;
	sim_fit(s, &cols, &rows);
	s->in.vt = s->vt = vt_new(cols, rows, hist, &cb);
	if (!s->vt)
		return false;
	vt_set_sync_stop(s->vt, true); /* as start_terminal() does */
	vt_set_work_stop(s->vt, true);
	s->f = frame_new(&(struct frame_callbacks){ .picture = sim_picture, .gone = sim_gone, .commit = sim_commit,
			 .commit_shown = sim_commit_shown, .timer = sim_timer, .ud = s }, s->d, s->vt);
	if (!s->f)
		abort();
	s->term = (struct term){ .vt = s->vt, .sel = s->sel, .draw = s->d, .frame = s->f,
				 .picture = sim_term_picture, .ud = s };
	sim_configure(s, w, h);
	return true;
}

static void sim_free(struct sim *s)
{
	for (int i = 0; i < 2; i++)
		free(s->pool[i]);
	frame_free(s->f);
	draw_free(s->d);
	sel_free(s->sel);
	free(s->screen);
	vt_free(s->vt);
}

/* Fits the grid to the window, as update_grid() in mwt.c does: at once after a
 * configure, or later, as while the pointer resizes the window or a zoom key is
 * held. Returns false if the VT core had no memory for it. */
static bool sim_grid(struct sim *s)
{
	int cols, rows;
	sim_fit(s, &cols, &rows);
	if (cols == vt_cols(s->vt) && rows == vt_rows(s->vt))
		return true;
	sim_drawing = true;
	bool ok = vt_resize(s->vt, cols, rows);
	sim_drawing = false;
	sel_resized(s->vt, s->sel);
	return ok;
}

static void sim_configure(struct sim *s, int w, int h)
{
	s->w = w;
	s->h = h;
	s->acked = true;
	frame_configure(s->f);
}

/* Gives the window other cells, as zoom() in mwt.c does. */
static void sim_cells(struct sim *s, int cw, int ch, int ascent)
{
	s->font = (struct font){ .cw = cw, .ch = ch, .ascent = ascent };
	s->in.cw = cw;
	s->in.ch = ch;
	s->in.ascent = ascent;
	sim_drawing = true;
	draw_cells_new(s->d, s->vt);
	sim_drawing = false;
}

static void sim_focus(struct sim *s, bool focused)
{
	s->in.focused = focused;
}

/* The left button is pressed on a cell of the rows shown, the pointer is moved with
 * it held, and it is let go, as in ptr_button() and ptr_motion(). */
static void sim_press(struct sim *s, int row, int col, uint32_t time)
{
	int64_t abs = vt_view_abs(s->vt, row);
	sel_mark(s->vt, s->sel);
	sel_press(s->vt, s->sel, time, abs, col, 400);
	sel_mark(s->vt, s->sel);
}

static void sim_drag(struct sim *s, int row, int col)
{
	if (sel_dragging(s->sel))
		sel_drag(s->vt, s->sel, vt_view_abs(s->vt, row), col);
}

static void sim_let_go(struct sim *s)
{
	sel_let_go(s->sel);
}

/* Shift with the left button, and select all, as in ptr_button() and select_all(). */
static void sim_extend(struct sim *s, int row, int col)
{
	if (!sel_active(s->sel))
		return;
	sel_mark(s->vt, s->sel);
	sel_extend(s->vt, s->sel, vt_view_abs(s->vt, row), col);
	sel_mark(s->vt, s->sel);
}

static void sim_all(struct sim *s)
{
	sel_all(s->vt, s->sel);
}

static void sim_release(struct sim *s, int i)
{
	if (!s->busy[i])
		return;
	s->busy[i] = false;
	frame_released(s->f, i);
}

static void sim_done(struct sim *s)
{
	if (s->out)
		frame_done(s->f);
	s->out = false;
}

/* frame_callbacks.picture. mwt ends if there is no memory for the first one. */
static bool sim_picture(void *ud, int i, int w, int h)
{
	struct sim *s = ud;
	for (int k = 0; k < 2; k++) /* FRAME1 */
		if (!s->busy[k] && draw_picture_is(s->d, k, w, h))
			sim_fail(s, "a picture made anew, and a free one has the size", i, k);
	if (s->last >= 0 && i != s->last && !s->busy[s->last])
		sim_fail(s, "the other one made anew, and the one shown last is free", i, s->last);
	int pool_h = pool_rows(w, h, s->pictures);
	if (!pool_h || (s->no_memory && s->last >= 0))
		return false;
	bool drawing = sim_drawing;
	sim_drawing = false;
	size_t n = (size_t)pool_h * w;
	uint32_t *p = malloc(n * sizeof *p);
	if (!p)
		abort();
	for (size_t k = 0; k < n; k++)
		p[k] = SIM_POISON;
	free(s->pool[i]);
	s->pool[i] = p;
	draw_picture_new(s->d, i, p, pool_h, w, h);
	s->start[i] = 0;
	s->busy[i] = false; /* the compositor keeps the old memory and does not hold the new */
	sim_drawing = drawing;
	return true;
}

/* Copies what the compositor takes of picture i to the screen, and compares both
 * with a full redraw. */
static void sim_show(struct sim *s, int i)
{
	const struct draw_buf *b = &s->d->bufs[i];
	int x = 0, y = 0;
	if (!draw_check(s->d, &s->in, &x, &y))
		sim_fail(s, "the picture differs from a full redraw", x, y);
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
	if (s->start[i] < 0 || s->start[i] > b->pool_h - b->h) {
		sim_fail(s, "the picture starts outside its pool", 0, s->start[i]);
		return;
	}
	const uint32_t *shown = b->pool_data + (size_t)s->start[i] * b->w;
	for (int k = 0; k < s->ndamage; k++) {
		int x0 = s->damage[k].x, y0 = s->damage[k].y;
		int x1 = x0 + s->damage[k].w, y1 = y0 + s->damage[k].h;
		x0 = x0 < 0 ? 0 : x0;
		y0 = y0 < 0 ? 0 : y0;
		x1 = x1 > b->w ? b->w : x1;
		y1 = y1 > b->h ? b->h : y1;
		for (int yy = y0; yy < y1 && x0 < x1; yy++)
			memcpy(s->screen + (size_t)yy * b->w + x0, shown + (size_t)yy * b->w + x0,
			       (size_t)(x1 - x0) * 4);
	}
	struct draw_buf scr = { .data = s->screen, .w = b->w, .h = b->h, .size = b->size };
	if (!draw_check_buf(s->d, &s->in, &scr, &x, &y))
		sim_fail(s, "what the compositor shows differs from a full redraw", x, y);
}

static bool sim_held(const struct sim *s)
{
	return vt_mode(s->vt) & MODE_SYNC;
}

/* frame_callbacks.gone (FRAME8) */
static void sim_gone(void *ud, int i)
{
	struct sim *s = ud;
	int shown = draw_shown(s->d);
	if (i == shown || s->busy[i])
		sim_fail(s, "a picture given back that is shown or held", i, shown);
	if (!s->pool[i] || draw_picture_is(s->d, i, s->d->bufs[shown].w, s->d->bufs[shown].h))
		sim_fail(s, "a picture given back that is of use, or was before", i, shown);
	free(s->pool[i]);
	s->pool[i] = NULL;
	draw_picture_gone(s->d, i);
}

/* frame_callbacks.commit */
static bool sim_commit(void *ud, const struct draw_in *in, int i)
{
	struct sim *s = ud;
	bool drawing = sim_drawing;
	sim_drawing = false;
	if (in != &s->in || draw_shown(s->d) != i)
		sim_fail(s, "the picture drawn is not the one shown", i, draw_shown(s->d));
	if (s->busy[i])
		sim_fail(s, "a picture the compositor holds was drawn in", i, 0);
	if (s->last >= 0 && i != s->last && !s->busy[s->last] && draw_picture_is(s->d, s->last, s->w, s->h))
		sim_fail(s, "drawn in the other one, and the one shown last is free", i, s->last); /* FRAME1 */
	if (s->out && !s->acked)
		sim_fail(s, "a picture went out before the last one's frame callback", i, 0);
	if (sim_held(s) && s->last >= 0)
		sim_fail(s, "a picture went out while 2026 is set", i, 0);
	if (!draw_picture_is(s->d, i, s->w, s->h))
		sim_fail(s, "a picture of another size went out", s->w, s->h);
	sim_show(s, i);
	s->busy[i] = true;
	s->last = i;
	s->last_cw = s->in.cw;
	s->last_ch = s->in.ch;
	s->acked = false;
	s->out = !s->no_callback;
	s->frames++;
	sim_drawing = drawing;
	return s->out;
}

/* frame_callbacks.commit_shown */
static void sim_commit_shown(void *ud)
{
	struct sim *s = ud;
	if (!s->acked)
		sim_fail(s, "a commit alone, and no configure waits for one", 0, 0);
	s->acked = false;
}

/* frame_callbacks.timer */
static bool sim_timer(void *ud, int ms)
{
	struct sim *s = ud;
	if (ms && s->no_timer) {
		s->no_sync = true;
		return false;
	}
	s->timer = ms;
	return true;
}

/* Draws a frame that is due, as draw() in mwt.c does, and checks what frame_draw()
 * returns against the window. s->failed has the first check that failed. */
static enum frame_result sim_draw(struct sim *s)
{
	int last = s->last;
	bool fits = last >= 0 && draw_picture_is(s->d, last, s->w, s->h) && s->last_cw == s->in.cw &&
		    s->last_ch == s->in.ch;
	bool hold = sim_held(s) && fits;
	s->ndamage = 0;
	sim_drawing = true;
	enum frame_result r = frame_draw(s->f, &s->in, s->w, s->h);
	sim_drawing = false;
	if ((r == FRAME_HELD) != hold)
		sim_fail(s, hold ? "2026 is set, and the picture shown not kept" :
			 "a picture kept that 2026 does not hold, or that does not fit", r, last);
	/* FRAME5. A frame that was not drawn is still due once nothing is waited
	 * for. */
	bool left = r == FRAME_HELD || r == FRAME_NO_BUFFER;
	if (frame_due(s->f) != (left && (!s->out || s->acked)))
		sim_fail(s, left ? "a frame not drawn is not due still" : "a frame done is due still", r, s->out);
	if ((r == FRAME_DRAWN || r == FRAME_NOTHING) && s->acked)
		sim_fail(s, "a configure got no commit", r, 0);
	if (r == FRAME_DRAWN) {
		s->output = false;
		return r;
	}
	if (draw_shown(s->d) != last || s->last != last)
		sim_fail(s, "a frame not drawn changed the picture shown", draw_shown(s->d), last);
	int x = 0, y = 0;
	if (r == FRAME_NOTHING) {
		/* The picture shown and the screen must already be right. */
		struct draw_buf scr = { .data = s->screen, .w = s->sw, .h = s->sh,
					.size = last >= 0 ? s->d->bufs[last].size : 0 };
		if (last < 0)
			sim_fail(s, "no frame, and no picture is shown", 0, 0);
		else if (!draw_check(s->d, &s->in, &x, &y))
			sim_fail(s, "no frame, and the picture shown differs from a full redraw", x, y);
		else if (!draw_check_buf(s->d, &s->in, &scr, &x, &y))
			sim_fail(s, "no frame, and what the compositor shows differs from a full redraw", x, y);
		s->output = false;
	} else if (r == FRAME_HELD) {
		if (s->acked)
			sim_fail(s, "a configure got no commit while 2026 is set", 0, 0);
	} else {
		for (int i = 0; i < 2; i++)
			if (!s->busy[i] && (draw_picture_is(s->d, i, s->w, s->h) || !s->no_memory))
				sim_fail(s, "no picture to draw in, and one is free", i, 0);
		if (s->busy[0] && s->busy[1] && s->acked && !s->no_memory &&
		    !draw_picture_is(s->d, 1 - last, s->w, s->h))
			sim_fail(s, "both are held for a configure, and none made anew", last, 0);
	}
	return r;
}

/* A turn of the loop in mwt.c draws a frame if one is due. Before the pty is read,
 * only a frame whose callback came may be drawn (FRAME4), and read is false. What
 * came must be due if nothing is waited for, and nothing may be due if something is. */
static int sim_turn(struct sim *s, bool read)
{
	bool due = frame_due(s->f), waits = s->out && !s->acked;
	if (due && waits)
		sim_fail(s, "a frame is due before the last one's callback", 0, 0);
	if (!due && !waits && (s->output || s->acked))
		sim_fail(s, "something came, and no frame is due", s->output, s->acked);
	if (!read && frame_due_done(s->f) != (due && !s->out))
		sim_fail(s, "a frame before the pty is read, and not for a callback that came", due, s->out);
	return (read ? due : frame_due_done(s->f)) ? (int)sim_draw(s) : -1;
}

/* Draws a frame after the callback of the last one, whatever is new. So the window
 * is compared even if frame.c finds nothing new. */
static enum frame_result sim_frame(struct sim *s)
{
	sim_done(s);
	frame_changed(s->f);
	if (!frame_due(s->f))
		sim_fail(s, "something is new, and no frame is due", 0, 0);
	return sim_draw(s);
}

/* After term_written(): some output came, and if 2026 is set it must have a timer. */
static void sim_written(struct sim *s)
{
	s->output = true;
	if (sim_held(s) != s->timer)
		sim_fail(s, s->timer ? "a timer runs, and 2026 is not set" : "2026 is set, and no timer ends it", 0, 0);
	if (sim_held(s) && s->no_sync)
		sim_fail(s, "2026 is set after a timer that could not be", 0, 0);
}

/* term.picture */
static void sim_term_picture(void *ud)
{
	struct sim *s = ud;
	if (!frame_due(s->f))
		sim_fail(s, "a picture is to be drawn amid output, and no frame is due", 0, 0);
	sim_written(s);
	sim_turn(s, true);
}

/* Reads output, as read_pty() in mwt.c does. */
static void sim_write(struct sim *s, const char *buf, size_t n)
{
	for (size_t k; n; buf += k, n -= k) /* go on from each stop (SHELL24) */
		k = term_write(&s->term, buf, n);
	term_written(&s->term);
	sim_written(s);
}

static void sim_puts(struct sim *s, const char *text)
{
	sim_write(s, text, strlen(text));
}

/* The timer runs out, if it runs. */
static void sim_time_up(struct sim *s)
{
	if (!s->timer)
		return;
	s->timer = false;
	frame_time_up(s->f);
	if (sim_held(s))
		sim_fail(s, "2026 is set after its time", 0, 0);
}

/* What a program writes, for SIM_SAYS: scrolls of the screen and of regions, IL and
 * DL, both screens, cursor styles, and how cells look. */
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

/* The commands of a scene. Each is one byte, followed by its arguments. The high
 * four bits are an argument too. */
enum {
	SIM_TEXT,      /* a length and that many bytes of output */
	SIM_SAYS,      /* an index into sim_says */
	SIM_FRAME,     /* bit 4: lets go of the other picture, bit 5: of this one */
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
	SIM_FOCUS,     /* bit 4: whether the window has it */
	SIM_NO_SCROLL, /* bit 4: whether the scroll callback fails */
	SIM_EVENT,     /* the high four bits: one of those below */
	SIM_OPS
};
/* What else comes to a window. A turn draws only if a frame is due. SIM_FRAME first
 * lets the last callback come. 15 is free. */
enum {
	SIM_TURN,        /* of the loop */
	SIM_TURN_DONE,   /* the same, before the pty is read */
	SIM_DONE,        /* the frame callback of the last commit */
	SIM_TIME_UP,     /* of 2026, if it is set */
	SIM_SYNC_SET,    /* a program sets 2026 */
	SIM_SYNC_RESET,
	SIM_SYNC_ANEW,   /* reset and set in one write */
	SIM_SYNC_PICTURE, /* a picture, and the set of the next one, in one write */
	SIM_CALLBACK,    /* there is memory for a frame callback */
	SIM_NO_CALLBACK, /* there is none */
	SIM_MEMORY,      /* the same for a picture */
	SIM_NO_MEMORY,
	SIM_TIMER,       /* a timer can be set */
	SIM_NO_TIMER,
	SIM_SAME,        /* a configure with the same size, as for the focus */
};
#define SIM_HEAD 7 /* the bytes before the commands, see sim_scene() */

/* sim_scene() writes each command here as it plays it, to read a finding by. NULL is
 * for nowhere. */
static FILE *sim_told;

static void sim_tell(const struct sim *s, size_t at, int op, int bits, const uint8_t *a, size_t n,
		     int frame)
{
	static const char *const name[SIM_OPS] = {
		"text", "says", "frame", "release", "configure", "grid", "cells", "press", "drag",
		"let-go", "extend", "all", "view", "focus", "no-scroll", "event",
	};
	static const char *const event[16] = {
		"turn", "turn-done", "done", "time-up", "sync-set", "sync-reset", "sync-anew",
		"sync-picture", "callback", "no-callback", "memory", "no-memory", "timer", "no-timer",
		"same", "none",
	};
	static const char *const result[] = {
		[FRAME_DRAWN] = "drawn", [FRAME_NOTHING] = "nothing new", [FRAME_HELD] = "held",
		[FRAME_NO_BUFFER] = "no picture",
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
	if (op == SIM_EVENT)
		fprintf(sim_told, " %s", event[bits]);
	if (frame >= 0) {
		fprintf(sim_told, "  -> %s, picture %d, %dx%d, grid %dx%d, damage %d, ways so far:",
			result[frame],
			s->last, s->w, s->h, vt_cols(s->vt), vt_rows(s->vt), s->ndamage);
		for (int w = 0; w < WAY_COUNT; w++)
			if (s->ways[w])
				fprintf(sim_told, " %s %u", way[w], s->ways[w]);
	}
	fputc('\n', sim_told);
}

/* Plays one of SIM_EVENT's. Returns what frame_draw() returned if a frame was drawn,
 * or -1. */
static int sim_event(struct sim *s, int event)
{
	switch (event) {
	case SIM_TURN: return sim_turn(s, true);
	case SIM_TURN_DONE: return sim_turn(s, false);
	case SIM_DONE: sim_done(s); break;
	case SIM_TIME_UP: sim_time_up(s); break;
	case SIM_SYNC_SET: sim_puts(s, "\033[?2026h"); break;
	case SIM_SYNC_RESET: sim_puts(s, "\033[?2026l"); break;
	case SIM_SYNC_ANEW: sim_puts(s, "\033[?2026l\033[?2026h"); break;
	case SIM_SYNC_PICTURE: sim_puts(s, "\033[?2026hp\033[?2026l\033[?2026hn"); break;
	case SIM_CALLBACK: s->no_callback = false; break;
	case SIM_NO_CALLBACK: s->no_callback = true; break;
	case SIM_MEMORY: s->no_memory = false; break;
	case SIM_NO_MEMORY: s->no_memory = true; break;
	case SIM_TIMER: s->no_timer = false; break;
	case SIM_NO_TIMER: s->no_timer = true; break;
	case SIM_SAME: sim_configure(s, s->w, s->h); break;
	}
	return -1;
}

/* Plays a scene. Its first bytes are the cells, the padding, the history, the window
 * and the room of a pool. Then come commands, until the bytes end or a check fails.
 * Returns false if there are too few bytes, or no memory for the VT core. */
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
		int op = p[i] % 16, bits = p[i] >> 4, frame = -1;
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
			if (frame == FRAME_DRAWN) {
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
			sim_press(s, a[0] % vt_rows(s->vt), a[1] % vt_cols(s->vt), time);
		} else if (op == SIM_DRAG) {
			SIM_ARGS(2);
			sim_drag(s, a[0] % vt_rows(s->vt), a[1] % vt_cols(s->vt));
		} else if (op == SIM_LET_GO) {
			sim_let_go(s);
		} else if (op == SIM_EXTEND) {
			SIM_ARGS(2);
			sim_extend(s, a[0] % vt_rows(s->vt), a[1] % vt_cols(s->vt));
		} else if (op == SIM_ALL) {
			sim_all(s);
		} else if (op == SIM_VIEW) {
			SIM_ARGS(1);
			vt_scroll_view(s->vt, (int8_t)a[0] % 8);
		} else if (op == SIM_FOCUS) {
			sim_focus(s, bits & 1);
		} else if (op == SIM_NO_SCROLL) {
			s->no_scroll = bits & 1;
		} else {
			frame = sim_event(s, bits);
		}
		int other = 1 - s->last; /* FRAME8 */
		if (s->last >= 0 && s->pool[other] && !s->busy[other] &&
		    !draw_picture_is(s->d, other, s->d->bufs[s->last].w, s->d->bufs[s->last].h))
			sim_fail(s, "a picture of another size than the one shown is left", other, op);
		sim_tell(s, at, op, bits, p + at + 1, i - at - 1, frame);
	}
#undef SIM_ARGS
	return true;
}

#endif
