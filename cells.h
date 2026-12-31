/* cells.h - the window's cells: the font at its size, one of its cells in pixels, and
 * the sizes made of whole cells. A zoom changes all of it at once or none of it.
 * Without Wayland and the terminal: mwt.c has the window and the grid, and does what
 * new cells ask for. test_cells checks it with a font of its own.
 *
 * The rules of cells.c are here, CELLS1 to CELLS3 (RULES.md 1.2). */
#ifndef CELLS_H
#define CELLS_H

#include <stdbool.h>
#include <sys/ioctl.h>

#include "font.h"

/* Whoever draws or counts in cells reads it; only cells.c sets it. In buffer
 * pixels. */
struct cells {
	struct font *font;
	int w, h, ascent; /* a cell, and its baseline from its top */
	int pad;          /* from the window's edge to the cells, on each side */

	const char *spec; /* the font's pattern, for a zoom */
	double pt, pt0;   /* its size, and the one it was opened at */
};

/* How far a zoom goes, of config.h, in points (UTIL24) */
struct zoom_steps {
	double step, min, max;
};

/* The font of a pattern, which outlives c. False where there is none. */
bool cells_open(struct cells *c, const char *spec, int pad);

/* delta steps larger or smaller, or the size of the start for 0. Whether the cells
 * are new.
 *
 * CELLS1. A zoom takes the font of the new size, and the cells are that one's. At the
 * limit (UTIL24), where the size is the one there is, and where there is no memory
 * for the font, all stays as it was. The padding stays in any case. */
bool cells_zoom(struct cells *c, int delta, const struct zoom_steps *z);

/* The window's size for a grid (UTIL3) */
void cells_window(const struct cells *c, int cols, int rows, int *w, int *h);
/* The grid of a window of w x h pixels, max_cols x max_rows at most (UTIL22) */
void cells_grid(const struct cells *c, int w, int h, int max_cols, int max_rows,
		int *cols, int *rows);

/* What the program is told of a grid.
 *
 * CELLS2. The pixels are the grid's, as VTE: a program that divides them by the
 * columns and rows gets the cell's size, also where the window leaves a strip beside
 * the cells.
 *
 * CELLS3. The kernel has 16 bits for each: more pixels than 65535 are told as that. */
struct winsize cells_winsize(const struct cells *c, int cols, int rows);

#endif
