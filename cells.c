/* cells.c - see cells.h */
#include "cells.h"
#include "util.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))

/* The cells are those of font f from here on */
static void take(struct cells *c, struct font *f, double pt)
{
	c->font = f;
	c->pt = pt;
	font_metrics(f, &c->w, &c->h, &c->ascent);
}

bool cells_open(struct cells *c, const char *spec, int pad)
{
	struct font *f = font_open(spec);
	if (!f)
		return false;
	c->spec = spec;
	c->pad = pad;
	c->pt0 = font_size_pt(f);
	take(c, f, c->pt0);
	return true;
}

/* CELLS1 */
bool cells_zoom(struct cells *c, int delta, const struct zoom_steps *z)
{
	double pt = zoom_size(c->pt, c->pt0, delta, z->step, z->min, z->max);
	if (pt == c->pt)
		return false;
	struct font *f = font_open_at(c->spec, pt);
	if (!f)
		return false;
	font_close(c->font);
	take(c, f, pt);
	return true;
}

void cells_window(const struct cells *c, int cols, int rows, int *w, int *h)
{
	snap_size(cols, rows, c->w, c->h, c->pad, w, h);
}

void cells_grid(const struct cells *c, int w, int h, int max_cols, int max_rows,
		int *cols, int *rows)
{
	grid_size(w, h, c->pad, c->w, c->h, max_cols, max_rows, cols, rows);
}

struct winsize cells_winsize(const struct cells *c, int cols, int rows)
{
	return (struct winsize){ .ws_row = rows, .ws_col = cols, /* CELLS2, CELLS3 */
				 .ws_xpixel = MIN((long long)cols * c->w, 65535),
				 .ws_ypixel = MIN((long long)rows * c->h, 65535) };
}
