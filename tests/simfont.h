/* tests/simfont.h - a font for tests without font.c: tests/drawsim.h, test_frame.c
 * and test_term.c. */
#ifndef SIMFONT_H
#define SIMFONT_H

#include <stdbool.h>
#include <stdint.h>

#include "font.h"

#define SIM_CELL_MAX 24 /* a cell's largest width and height */

/* font.h only declares struct font, and font.c has one of its own. This one has the
 * size of the cells, and a character whose glyph is lost, as if font.c had no memory
 * for it. 0 is for none. Only test_draw.c sets lost, and the scenes do not: a row
 * with a lost glyph may differ from a full redraw until it is drawn again (DRAW3). */
struct font {
	int cw, ch, ascent;
	uint32_t lost;
};

/* Returns a glyph made from the code point and the style, which is the same on every
 * machine. Some are inside the cell and go through blit_flat(). Others lean out of
 * it on either side, above or below, and go through blit() and its clip. Some are
 * empty, and some far too wide. As in font.c, it is valid until the next call. */
const struct glyph *font_glyph(struct font *f, uint32_t cp, int style, bool wide)
{
	static struct glyph g;
	static uint8_t alpha[(4 * 2 * SIM_CELL_MAX + 1) * (3 * SIM_CELL_MAX + 1)];
	static const struct glyph lost = { .lost = true }; /* as in font.c */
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
	case 2: /* reaches into the next cell */
		g.left = cw / 2 + 1;
		break;
	case 3: /* reaches into the one before */
		g.left = -(cw / 2 + 1);
		break;
	case 4: /* above and below the row */
		g.top = f->ascent + ch / 2 + 1;
		g.h = 2 * ch + 1;
		break;
	case 5: /* empty */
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
