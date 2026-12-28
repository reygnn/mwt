/* tests/simfont.h - a font for what draws without font.c: tests/drawsim.h and
 * test_frame.c. */
#ifndef SIMFONT_H
#define SIMFONT_H

#include <stdbool.h>
#include <stdint.h>

#include "font.h"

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

#endif
