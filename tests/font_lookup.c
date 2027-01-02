/* tests/font_lookup.c - glyphs that no open face has cost one FcFontSort in all, and
 * not an FcFontMatch each. With many fonts installed, a screen of new ones once held
 * up the event loop for seconds. font.c is included, and FcFontMatch and FcFontSort
 * are counted with --wrap. What the system's fonts have must still be drawn. If
 * FcFontSort fails once, the glyph is blank for a second by font.c's clock. If a
 * glyph's bitmap has no memory (malloc), it is blank only that time. A character
 * that no font has is a box in its cells, and a blank one is blank. Needs a font
 * with Latin glyphs, and others for the rest. make fonts runs it. */
static long long clock_ms;
#define NOW_MS() clock_ms
#include "../font.c"

#include <stdio.h>
#include <time.h>

static int matches, sorts;
static bool fail_sort, fail_malloc; /* the next call fails */

void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n)
{
	if (fail_malloc) {
		fail_malloc = false;
		return NULL;
	}
	return __real_malloc(n);
}

FcPattern *__real_FcFontMatch(FcConfig *c, FcPattern *p, FcResult *r);
FcPattern *__wrap_FcFontMatch(FcConfig *c, FcPattern *p, FcResult *r)
{
	matches++;
	return __real_FcFontMatch(c, p, r);
}

FcFontSet *__real_FcFontSort(FcConfig *c, FcPattern *p, FcBool trim, FcCharSet **cs, FcResult *r);
FcFontSet *__wrap_FcFontSort(FcConfig *c, FcPattern *p, FcBool trim, FcCharSet **cs, FcResult *r)
{
	sorts++;
	if (fail_sort) {
		fail_sort = false;
		*r = FcResultOutOfMemory;
		return NULL;
	}
	return __real_FcFontSort(c, p, trim, cs, r);
}

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

#define NO_FONT 0x10fffd /* the last character of the private use planes */

/* Checks the box of a character that no font has. It is inside its cells at every
 * size and the same in each style. Its edge is drawn, and its middle is not if there
 * is room for one. Without memory it is lost, and it is there the next time. With
 * only the style faces, a character that is blank by itself stays blank, and any
 * other is a box. */
static int boxes(const char *spec)
{
	int fails = 0;
	for (double pt = 1; pt <= 40; pt += pt < 8 ? 0.5 : 4) {
		struct font *f = font_open_at(spec, pt);
		if (!f)
			continue; /* FreeType refuses the smallest sizes */
		for (int wide = 0; wide < 2; wide++) {
			struct glyph g = *font_glyph(f, NO_FONT, STYLE_REGULAR, wide);
			int cells = (wide + 1) * f->cw;
			bool in = g.w > 0 && g.h > 0 && g.left >= 0 && 2 * g.left + g.w == cells &&
				  g.top <= f->ascent && g.top - g.h >= f->ascent - f->ch && !g.lost;
			bool edge = in;
			for (int x = 0; x < g.w && in; x++)
				edge &= g.alpha[x] == 255 && g.alpha[(g.h - 1) * g.w + x] == 255;
			for (int y = 0; y < g.h && in; y++)
				edge &= g.alpha[y * g.w] == 255 && g.alpha[y * g.w + g.w - 1] == 255;
			bool open = !in || pt < 11 || (g.left > 0 && !g.alpha[g.h / 2 * g.w + g.w / 2]);
			if (!in || !edge || !open) {
				printf("FAIL: the box at %g pt, cells %dx%d: %dx%d at %d, %d up\n", pt, cells,
				       f->ch, g.w, g.h, g.left, g.top);
				fails++;
			}
			for (int s = 1; s < 4; s++) {
				const struct glyph *o = font_glyph(f, NO_FONT, s, wide);
				if (o->w != g.w || o->h != g.h || o->left != g.left || o->top != g.top) {
					printf("FAIL: the box at %g pt is another in style %d\n", pt, s);
					fails++;
				}
			}
		}
		font_close(f);
	}
	struct font *f = font_open(spec);
	if (!f)
		return fails + 1;
	font_glyph(f, NO_FONT - 1, STYLE_REGULAR, false); /* sorts the fonts */
	fail_malloc = true;
	const struct glyph *g = font_glyph(f, NO_FONT, STYLE_REGULAR, false);
	bool lost = g->lost && !g->w;
	if (!lost || !font_glyph(f, NO_FONT, STYLE_REGULAR, false)->w) {
		printf("FAIL: the box with its bitmap failing once\n");
		fails++;
	}
	for (int k = 0; f->sorted && k < f->sorted->nfont; k++)
		f->dead[k] = true;
	static const struct { uint32_t cp; bool blank; } only[] = {
		{ 0x3000, true }, { 0x2003, true }, { 0x1680, true }, { 0x2800, true }, { 0x3164, true },
		{ 0x3001, false }, { 0x2801, false }, { 0x1681, false }, { 0x6f22, false },
	};
	for (size_t k = 0; k < sizeof only / sizeof *only; k++) {
		if (FT_Get_Char_Index(f->style[STYLE_REGULAR].ft, only[k].cp))
			continue;
		g = font_glyph(f, only[k].cp, STYLE_REGULAR, true);
		if (g->lost || !g->w != only[k].blank) {
			printf("FAIL: U+%04X with no font for it is %s\n", (unsigned)only[k].cp,
			       g->w ? "drawn" : "blank");
			fails++;
		}
	}
	font_close(f);
	return fails;
}

int main(int argc, char **argv)
{
	const char *spec = argc > 1 ? argv[1] : "monospace:size=11";
	struct font *f = font_open(spec);
	if (!f) {
		fprintf(stderr, "font_lookup: no font for '%s'\n", spec);
		return 1;
	}
	/* What the system has, asked for here so as not to use font.c's own answer. */
	FcPattern *p = FcNameParse((const FcChar8 *)spec);
	FcConfigSubstitute(NULL, p, FcMatchPattern);
	FcDefaultSubstitute(p);
	FcCharSet *cover = NULL;
	FcResult res;
	FcFontSet *all = __real_FcFontSort(NULL, p, FcTrue, &cover, &res);
	matches = sorts = 0;
	int fails = 0, covered = 0, drawn = 0;
	double t0 = now();
	/* A private use plane that no font has, and then scripts that some font may
	 * have. */
	static const uint32_t ranges[][2] = {
		{ 0xf0000, 0xf0800 }, { 0x370, 0x400 }, { 0x4e00, 0x4f00 },
		{ 0x1f600, 0x1f650 }, { 0x0e00, 0x0e60 }, { 0x2800, 0x2900 },
	};
	for (size_t k = 0; k < sizeof ranges / sizeof ranges[0]; k++)
		for (uint32_t cp = ranges[k][0]; cp < ranges[k][1]; cp++)
			for (int s = 0; s < 4; s++) {
				const struct glyph *g = font_glyph(f, cp, s, false);
				if (s || cp >= 0xf0000)
					continue;
				FcChar32 c = cp;
				if (cover && FcCharSetHasChar(cover, c)) {
					covered++;
					drawn += g->w > 0;
				}
			}
	double dt = now() - t0;
	if (matches || sorts > 1) {
		printf("FAIL: %d FcFontMatch and %d FcFontSort for the missing glyphs, "
		       "expected none and one\n", matches, sorts);
		fails++;
	}
	/* A font may claim a character and draw nothing for it, like a space. */
	if (drawn < covered * 9 / 10) {
		printf("FAIL: of %d characters the system covers %d are drawn\n", covered, drawn);
		fails++;
	}
	font_close(f);
	int lookup_sorts = sorts;
	if (cover && FcCharSetHasChar(cover, NO_FONT)) {
		printf("FAIL: a font has U+%04X, nothing was tested\n", (unsigned)NO_FONT);
		fails++;
	}
	fails += boxes(spec);

	/* A character that no style face has, and a fallback face does. */
	uint32_t other = 0;
	f = font_open(spec);
	for (size_t k = 1; f && !other && k < sizeof ranges / sizeof ranges[0]; k++)
		for (uint32_t cp = ranges[k][0]; !other && cp < ranges[k][1]; cp++)
			if (cover && FcCharSetHasChar(cover, cp) &&
			    !FT_Get_Char_Index(f->style[STYLE_REGULAR].ft, cp))
				other = cp;
	if (!other) {
		printf("FAIL: no character from a fallback face to fail the lookup with\n");
		fails++;
	} else {
		fail_sort = true;
		bool blank = !font_glyph(f, other, STYLE_REGULAR, false)->w;
		int failed = sorts;
		clock_ms += RETRY_MS - 1;
		bool held = !font_glyph(f, other, STYLE_REGULAR, false)->w && sorts == failed;
		clock_ms++;
		bool again = font_glyph(f, other, STYLE_REGULAR, false)->w > 0;
		if (!blank || !held || !again) {
			printf("FAIL: U+%04X with FcFontSort failing once: %s the first time, %s "
			       "%d ms later with %d more FcFontSort, %s a second later\n",
			       (unsigned)other, blank ? "blank" : "drawn", held ? "blank" : "drawn",
			       RETRY_MS - 1, sorts - failed, again ? "drawn" : "blank");
			fails++;
		}
	}
	if (f) {
		fail_malloc = true;
		bool blank = !font_glyph(f, 'A', STYLE_BOLD, false)->w;
		bool again = font_glyph(f, 'A', STYLE_BOLD, false)->w > 0;
		if (!blank || !again) {
			printf("FAIL: A with its bitmap failing once: %s the first time, %s the second\n",
			       blank ? "blank" : "drawn", again ? "drawn" : "blank");
			fails++;
		}
		font_close(f);
	}
	if (all)
		FcFontSetDestroy(all);
	if (cover)
		FcCharSetDestroy(cover);
	FcPatternDestroy(p);
	if (fails)
		return 1;
	printf("font_lookup: %d FcFontSort, %d of %d covered characters drawn, all in %.2f s; "
	       "after a failed FcFontSort drawn a second later, after a failed bitmap the next time\n",
	       lookup_sorts, drawn, covered, dt);
	return 0;
}
