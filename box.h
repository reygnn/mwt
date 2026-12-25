/* box.h - what goes into a cell and is not the font's: box drawing and block
 * elements, U+2500 to U+259F, and the DEC scan lines U+23BA to U+23BD; the box
 * for a character no font has; and where a glyph of another font goes.
 *
 * The first are drawn to fill the cell rather than taken from the font: Noto Sans
 * Mono's │ and █ stop 1 to 3 px short, and tmux borders and htop meters came out
 * dashed. No FreeType, no Wayland: font.c asks it first, test_box checks the
 * shapes headless.
 *
 * The rules of box.c are here, BOX1 to BOX13 (RULES.md 1.2). */
#ifndef BOX_H
#define BOX_H

#include <stdbool.h>
#include <stdint.h>

/* The light stroke for a font whose underline is underline pixels thick, 0 or
 * less for none, in a cell cw wide.
 *
 * BOX1. The light stroke is the font's underline thickness, rounded; for a font
 * that has none, a tenth of the cell's width. It is a pixel at least. */
int box_thin(double underline, int cw);

/* Whether cp is drawn here, and whether it is a block.
 *
 * BOX2. Drawn here are U+2500 to U+259F and U+23BA to U+23BD, and nothing else.
 * Of those U+2580 to U+259F are blocks: drawn in their colors as they are.
 *
 * Pixel art from ▀ and ▄ means its colors: one made readable would be wrong. */
bool box_covers(uint32_t cp);
bool box_block(uint32_t cp);

/* cp's coverage into alpha, w * h bytes row by row; thin is the light stroke in
 * pixels.
 *
 * BOX3. A drawing fills its w * h bytes: what it does not cover is 0.
 *
 * BOX4. A heavy stroke is twice the light one, and bold makes light strokes
 * heavy. A light stroke is at most half the cell's smaller side, a heavy one at
 * most all of it.
 *
 * BOX5. A line's arms run from the middle of the cell to its edges, each in its
 * own weight, so that neighbors join. A stroke of any weight sits in the middle
 * by one rule, so a heavy one covers a light one.
 *
 * BOX6. A double line is two strokes a stroke apart, each as thick as the light
 * stroke, or thinner where the three would not fit the cell; bold does not
 * change it, and its strokes do not touch. A line that crosses a straight double
 * line goes through it; an arm that ends at one ends at its near stroke; at a
 * corner of double lines each stroke turns into the one it faces, and the middle
 * of a cross of them is open.
 *
 * BOX7. Dashed lines have two, three or four dashes across the cell, in the
 * weight of their name, with the gap split over both ends, the odd pixel behind
 * the dash, so that a row of them keeps its rhythm. A dash keeps a pixel.
 *
 * Where a cell has less than two pixels for each dash, some of the dashes of ┄
 * and ┈ run together.
 *
 * BOX8. A rounded corner is the center lines of its two arms joined by a quarter
 * circle as large as the cell allows, of one radius for all four corners; each
 * leaves the cell where the straight lines do, so on a cell of even size they
 * are not mirror images. A diagonal runs from corner to corner, and the cross is
 * both. They are as thick as the light stroke.
 *
 * They look thinner than straight lines, being smoothed.
 *
 * BOX9. Halves, eighths and quadrants: an eighth of the cell is rounded the same
 * way for every block, so that a block and its complement tile the cell. A shade
 * is an even cover of a quarter, a half and three quarters.
 *
 * BOX10. The scan lines U+23BA to U+23BD are lines 1, 3, 7 and 9 of nine across
 * the cell, in the weight of the light stroke, and lie in it. */
void box_draw(uint32_t cp, int w, int h, int thin, bool bold, uint8_t *alpha);

/* ---- a character no font has --------------------------------------------- */

/* BOX11. A character no font has is an empty box, but one that is blank by
 * itself (BOX13). The box stands on the baseline, three quarters of the ascent
 * high and a pixel at least, in one cell or two and an eighth of a cell, rounded,
 * off their edges, so that two side by side are two. Its line is the light
 * stroke; in the smallest cells it is filled.
 *
 * It is drawn here and is not a font's own .notdef, which may be blank.
 *
 * box_missing_size() gives its size in cells cw wide and how far it is off their
 * edges, box_missing() its coverage, w * h bytes row by row. */
void box_missing_size(int cw, int ascent, bool wide, int *w, int *h, int *off);
void box_missing(int w, int h, int thin, uint8_t *alpha);

/* BOX13. Blank by themselves are the spaces of Unicode above U+0020 (Zs, U+2028
 * and U+2029), Braille without a dot (U+2800) and Hangul's fillers that take a
 * cell (U+115F, U+3164 and U+FFA0): without a font for one there is nothing to
 * show. The fourth, U+1160, has width 0 and is in no cell (RULES.md VT10). */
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
 * font's size.
 *
 * BOX12. A glyph of another font lies in its cells. One that fits is centered by
 * its advance, as a monospaced font would place it. One drawn smaller is centered
 * across by its ink, and down only where it was too tall: a letter a little too
 * wide keeps its baseline, in line with the others of its word. Either is moved
 * into the cells where it sticks out.
 *
 * A proportional font draws ① or a hanja wider than the grid, and taller than its
 * row. */
void box_place(struct box_ink *g, enum box_fit was, int cw, int ch, int ascent);

#endif
