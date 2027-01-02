/* test_cells.c - cells.c with a font of its own, whose cells follow from its size:
 * make check */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cells.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define SPEC "some font"

/* Stands in for font.h's font: a cell is as wide as the points, and twice as high. */
struct font {
	double pt;
};
static int fonts;    /* how many are open */
static bool no_font; /* when set, no font opens */

struct font *font_open_at(const char *spec, double pt)
{
	CHECK(!strcmp(spec, SPEC));
	if (no_font)
		return NULL;
	struct font *f = malloc(sizeof *f);
	if (!f)
		abort();
	f->pt = pt;
	fonts++;
	return f;
}

struct font *font_open(const char *spec) { return font_open_at(spec, 11); }
double font_size_pt(const struct font *f) { return f->pt; }

void font_close(struct font *f)
{
	fonts--;
	free(f);
}

void font_metrics(const struct font *f, int *cw, int *ch, int *ascent)
{
	*cw = (int)f->pt;
	*ch = 2 * (int)f->pt;
	*ascent = 2 * (int)f->pt - 3;
}

static const struct zoom_steps steps = { 2, 6, 15 };

/* Returns whether c has the cells of pt points, and only its own font is open. */
static bool has(const struct cells *c, int pt)
{
	return c->font->pt == pt && c->w == pt && c->h == 2 * pt && c->ascent == 2 * pt - 3 &&
	       c->pad == 4 && fonts == 1;
}

/* CELLS1 */
static void test_zoom(void)
{
	struct cells c;
	no_font = true;
	CHECK(!cells_open(&c, SPEC, 4) && fonts == 0);
	no_font = false;
	CHECK(cells_open(&c, SPEC, 4) && has(&c, 11));

	CHECK(!cells_zoom(&c, 0, &steps) && has(&c, 11));
	CHECK(cells_zoom(&c, 1, &steps) && has(&c, 13));
	CHECK(cells_zoom(&c, 1, &steps) && has(&c, 15));
	CHECK(!cells_zoom(&c, 1, &steps) && has(&c, 15));
	CHECK(cells_zoom(&c, -1, &steps) && has(&c, 13)); /* from the size it has, not the first */
	CHECK(cells_zoom(&c, 0, &steps) && has(&c, 11));
	CHECK(cells_zoom(&c, -2, &steps) && has(&c, 7));
	CHECK(!cells_zoom(&c, -1, &steps) && has(&c, 7));

	/* Without memory everything stays, and the next step starts from there. */
	no_font = true;
	CHECK(!cells_zoom(&c, 1, &steps) && has(&c, 7));
	CHECK(!cells_zoom(&c, 0, &steps) && has(&c, 7));
	no_font = false;
	CHECK(cells_zoom(&c, 1, &steps) && has(&c, 9));
	CHECK(cells_zoom(&c, 0, &steps) && has(&c, 11));
	font_close(c.font);
}

/* The sizes are those of the current cells, with the padding. What is computed from
 * them, test_util checks (UTIL3, UTIL22). */
static void test_sizes(void)
{
	struct cells c;
	int w, h, cols, rows;
	CHECK(cells_open(&c, SPEC, 4));
	cells_window(&c, 80, 24, &w, &h);
	CHECK(w == 80 * 11 + 8 && h == 24 * 22 + 8);
	cells_grid(&c, w, h, 1000, 500, &cols, &rows);
	CHECK(cols == 80 && rows == 24);
	cells_grid(&c, w - 1, h - 1, 1000, 500, &cols, &rows);
	CHECK(cols == 79 && rows == 23);
	cells_grid(&c, w, h, 70, 20, &cols, &rows);
	CHECK(cols == 70 && rows == 20);
	CHECK(cells_zoom(&c, 1, &steps));
	cells_window(&c, 80, 24, &w, &h);
	CHECK(w == 80 * 13 + 8 && h == 24 * 26 + 8);
	font_close(c.font);
}

static bool told(const struct cells *c, int cols, int rows, int x, int y)
{
	const struct winsize ws = cells_winsize(c, cols, rows);
	return ws.ws_col == cols && ws.ws_row == rows && ws.ws_xpixel == x && ws.ws_ypixel == y;
}

/* CELLS2, CELLS3 */
static void test_winsize(void)
{
	struct cells c = { .w = 9, .h = 18, .pad = 4 };
	CHECK(told(&c, 80, 24, 720, 432)); /* without the padding */
	CHECK(told(&c, 1, 1, 9, 18));
	c = (struct cells){ .w = 65, .h = 257 };
	CHECK(told(&c, 1000, 254, 65000, 65278));
	CHECK(told(&c, 1008, 255, 65520, 65535));
	CHECK(told(&c, 1009, 256, 65535, 65535)); /* each is capped by itself and does not wrap */
	CHECK(told(&c, 1, 500, 65, 65535));
}

int main(void)
{
	test_zoom();
	test_sizes();
	test_winsize();
	printf("test_cells: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
