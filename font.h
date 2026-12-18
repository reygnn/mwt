/* font.h - fontconfig/FreeType glyph loading with a small cache */
#ifndef FONT_H
#define FONT_H

#include <stdbool.h>
#include <stdint.h>

enum { STYLE_REGULAR, STYLE_BOLD, STYLE_ITALIC, STYLE_BOLD_ITALIC };

struct glyph {
	int w, h;        /* bitmap size, 0 for an empty one */
	int left, top;   /* bearing relative to pen position and baseline */
	uint8_t *alpha;  /* w*h coverage values */
	bool lost;       /* empty for want of memory or of the fallback fonts'
	                  * order, and not kept: the next call may give it */
};

struct font;

/* spec is a fontconfig pattern like "monospace:size=11" */
struct font *font_open(const char *spec);
/* the same at size_pt points, whatever size or pixelsize spec has; at spec's
 * for 0 or less */
struct font *font_open_at(const char *spec, double size_pt);
/* the size it was opened at, in points */
double font_size_pt(const struct font *f);
void font_close(struct font *f);
/* valid until the next font_glyph: the cache may move or empty it. A glyph from
 * a fallback face is fitted into one cell, or two if wide. A character no font
 * has is an empty box there, but for one that is blank by itself. One it could not
 * make, for want of memory or while the fallback fonts could not be sorted,
 * is empty and says it is lost; a glyph kept never does. */
const struct glyph *font_glyph(struct font *f, uint32_t cp, int style, bool wide);
void font_metrics(const struct font *f, int *cw, int *ch, int *ascent);

#endif
