/* box.h - what goes into a cell and is not the font's: box drawing and block
 * elements, the DEC scan lines, the box for a character no font has; and where a
 * glyph of another font goes. No FreeType, no Wayland: font.c asks it first,
 * test_box checks the shapes headless.
 *
 * The rules, BOX1 to BOX13, are in docs/RULES.md 2.1. */
#ifndef BOX_H
#define BOX_H

#include <stdbool.h>
#include <stdint.h>

/* The light stroke for a font whose underline is underline pixels thick, 0 or
 * less for none, in a cell cw wide (BOX1). */
int box_thin(double underline, int cw);

/* Whether cp is drawn here, and whether it is a block (BOX2). */
bool box_covers(uint32_t cp);
bool box_block(uint32_t cp);

/* cp's coverage into alpha, w * h bytes row by row (BOX3 to BOX10); thin is the
 * light stroke in pixels. */
void box_draw(uint32_t cp, int w, int h, int thin, bool bold, uint8_t *alpha);

/* ---- a character no font has --------------------------------------------- */

/* The box for a character no font has (BOX11). box_missing_size() gives its size in
 * cells cw wide and how far it is off their edges, box_missing() its coverage,
 * w * h bytes row by row. */
void box_missing_size(int cw, int ascent, bool wide, int *w, int *h, int *off);
void box_missing(int w, int h, int thin, uint8_t *alpha);

/* Whether cp is blank by itself, and has no box (BOX13). */
bool box_blank(uint32_t cp);

/* ---- a glyph of another font --------------------------------------------- */

/* Whether ink of w x h pixels fits in cells cw wide in all and ch high. */
enum box_fit { BOX_FITS, BOX_TOO_WIDE, BOX_TOO_TALL }; /* too tall: maybe too wide as well */
enum box_fit box_fit(int w, int h, int cw, int ch);

/* A glyph's ink: its size, its left edge from the cells' and its top above the
 * baseline, and how far the font moves on after it */
struct box_ink {
	int w, h;
	int left, top;
	int advance;
};

/* Where g goes in cells cw wide in all and ch high, the baseline ascent below
 * their top: left and top are changed. It fits by now; was says how it did at the
 * font's size (BOX12). */
void box_place(struct box_ink *g, enum box_fit was, int cw, int ch, int ascent);

#endif
