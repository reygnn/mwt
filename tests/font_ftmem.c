/* tests/font_ftmem.c - a glyph whose memory failed is drawn the next time: each
 * allocation font_glyph makes for it fails once in turn, FreeType's own
 * (through an FT_Memory, FT_Init_FreeType taken by --wrap) and font.c's
 * (malloc through --wrap). The glyph then is the one made with memory or empty
 * and lost, never empty and kept; asked again it is the one made with memory,
 * and so is another glyph of its face. FreeType out of memory in FT_Load_Glyph
 * or FT_Render_Glyph once cached the glyph empty for good. The face and what
 * the autohinter measures of it once are loaded first, with the glyph at the
 * other width: what fails there is not the glyph's. Needs fallback faces, one
 * too large for its cells among them; make fonts runs it. */
#include "font.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *__real_malloc(size_t n);
FT_Error __real_FT_Init_FreeType(FT_Library *lib);

/* allocations counted while armed; the one numbered fail_at fails */
static bool armed;
static int calls, fail_at = -1;

static bool fail(void)
{
	return armed && calls++ == fail_at;
}

void *__wrap_malloc(size_t n)
{
	return fail() ? NULL : __real_malloc(n);
}

static void *ft_alloc(FT_Memory m, long n)
{
	(void)m;
	return fail() ? NULL : __real_malloc((size_t)n);
}

static void *ft_realloc(FT_Memory m, long cur, long n, void *p)
{
	(void)m, (void)cur;
	return fail() ? NULL : realloc(p, (size_t)n);
}

static void ft_free(FT_Memory m, void *p)
{
	(void)m;
	free(p);
}

/* FT_Init_FreeType's library with our FT_Memory; FT_Done_FreeType frees the
 * record with free(), so it comes from malloc */
FT_Error __wrap_FT_Init_FreeType(FT_Library *lib)
{
	FT_Memory m = __real_malloc(sizeof *m);
	if (!m)
		return FT_Err_Out_Of_Memory;
	*m = (struct FT_MemoryRec_){ .alloc = ft_alloc, .free = ft_free, .realloc = ft_realloc };
	FT_Error e = FT_New_Library(m, lib);
	if (e) {
		free(m);
		return e;
	}
	FT_Add_Default_Modules(*lib);
	FT_Set_Default_Properties(*lib);
	return 0;
}

struct copy {
	int w, h, left, top;
	uint8_t *alpha;
};

static struct copy keep(const struct glyph *g)
{
	struct copy c = { g->w, g->h, g->left, g->top, NULL };
	size_t n = (size_t)g->w * g->h;
	c.alpha = __real_malloc(n ? n : 1);
	if (n)
		memcpy(c.alpha, g->alpha, n);
	return c;
}

static bool same(const struct glyph *g, const struct copy *c)
{
	return g->w == c->w && g->h == c->h && g->left == c->left && g->top == c->top &&
	       !memcmp(g->alpha, c->alpha, (size_t)c->w * c->h) && !g->lost;
}

/* a glyph and another of its face, asked for after it */
static const struct {
	uint32_t cp, next;
	int style;
	bool wide;
	const char *what;
} cases[] = {
	{ 'A', 'B', STYLE_REGULAR, false, "regular" },
	{ 'A', 'B', STYLE_BOLD, false, "bold" },
	{ 'A', 'B', STYLE_ITALIC, false, "italic" },
	{ 'A', 'B', STYLE_BOLD_ITALIC, false, "bold italic" },
	{ 0x2500, 0x2502, STYLE_REGULAR, false, "box drawing" },
	{ 0x6f22, 0x5b57, STYLE_REGULAR, true, "CJK, a fallback face" },
	{ 0x2460, 0x2461, STYLE_REGULAR, false, "circled digits, made smaller" },
};

int main(int argc, char **argv)
{
	const char *spec = argc > 1 ? argv[1] : "monospace:size=11";
	int bad = 0, total = 0, lost = 0;
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		struct font *f = font_open(spec);
		if (!f) {
			fprintf(stderr, "font_ftmem: no font for '%s'\n", spec);
			return 1;
		}
		/* the face and the autohinter's measures, as in a window that
		 * already drew the others */
		font_glyph(f, ' ', cases[i].style, false);
		font_glyph(f, cases[i].cp, cases[i].style, !cases[i].wide);
		struct copy ref = keep(font_glyph(f, cases[i].cp, cases[i].style, cases[i].wide));
		struct copy ref2 = keep(font_glyph(f, cases[i].next, cases[i].style, cases[i].wide));
		font_close(f);
		if (!ref.w || !ref2.w) {
			fprintf(stderr, "font_ftmem: %s: U+%04X or U+%04X has no glyph here\n",
				cases[i].what, cases[i].cp, cases[i].next);
			return 1;
		}
		int n = 0;
		for (int k = 0;; k++) {
			f = font_open(spec);
			if (!f) {
				fprintf(stderr, "font_ftmem: font_open failed with memory\n");
				return 1;
			}
			font_glyph(f, ' ', cases[i].style, false);
			font_glyph(f, cases[i].cp, cases[i].style, !cases[i].wide);
			calls = 0;
			fail_at = k;
			armed = true;
			const struct glyph *g = font_glyph(f, cases[i].cp, cases[i].style, cases[i].wide);
			armed = false;
			n = calls;
			if (k >= n) { /* nothing failed: all of them were tried */
				font_close(f);
				break;
			}
			bool ok = same(g, &ref) || (g->lost && !g->w && !g->h);
			lost += g->lost;
			if (!ok)
				fprintf(stderr, "FAIL: %s: allocation %d of %d failed: U+%04X %dx%d, "
					"not lost\n", cases[i].what, k + 1, n, cases[i].cp, g->w, g->h);
			g = font_glyph(f, cases[i].cp, cases[i].style, cases[i].wide);
			if (!same(g, &ref)) {
				fprintf(stderr, "FAIL: %s: allocation %d of %d failed: U+%04X asked "
					"again is %dx%d, not %dx%d\n", cases[i].what, k + 1, n,
					cases[i].cp, g->w, g->h, ref.w, ref.h);
				ok = false;
			}
			g = font_glyph(f, cases[i].next, cases[i].style, cases[i].wide);
			if (!same(g, &ref2)) {
				fprintf(stderr, "FAIL: %s: allocation %d of %d failed: U+%04X after "
					"it is %dx%d, not %dx%d\n", cases[i].what, k + 1, n,
					cases[i].next, g->w, g->h, ref2.w, ref2.h);
				ok = false;
			}
			bad += !ok;
			font_close(f);
		}
		total += n;
		if (!n) {
			fprintf(stderr, "font_ftmem: %s: no allocation counted\n", cases[i].what);
			bad++;
		}
		free(ref.alpha);
		free(ref2.alpha);
	}
	if (bad)
		return 1;
	printf("font_ftmem: each of %d allocations for a glyph failed once, %d glyphs lost, "
	       "each drawn the next time\n", total, lost);
	return 0;
}
