/* tests/font_ftmem.c - a glyph that had no memory is drawn the next time. Each
 * allocation that font_glyph() makes for it fails once: FreeType's, through an
 * FT_Memory (FT_Init_FreeType is taken with --wrap), and font.c's, through malloc. The
 * glyph must then be as with memory, or be empty and lost. Asked for again it must be
 * as with memory, and so must another glyph of its face. An empty glyph was once kept
 * for good if FT_Load_Glyph or FT_Render_Glyph had no memory.
 *
 * The face, and what the autohinter measures of it once, are loaded before, with the
 * glyph at the other width. FreeType does not say if memory failed there, and the
 * glyphs may then look different until the font is opened anew.
 *
 * Then the same for the fallback face that has the glyph: each allocation in its
 * FT_New_Face fails, and its FcFontRenderPrepare. Once, the glyph then came from the
 * next font that has it, and was kept. It is asked for again a second later by font.c's
 * clock, as no face is loaded within a second of a failure.
 *
 * Needs fallback faces, one of them too large for its cells. make fonts runs it. */
static long long clock_ms;
#define NOW_MS() clock_ms
#include "../font.c"

#include FT_MODULE_H
#include <stdio.h>

void *__real_malloc(size_t n);
FT_Error __real_FT_New_Face(FT_Library lib, const char *path, FT_Long index, FT_Face *face);
FcPattern *__real_FcFontRenderPrepare(FcConfig *c, FcPattern *pat, FcPattern *font);

/* Allocations are counted while armed is set, and with faces only those that load a
 * face. Number fail_at fails. */
static bool armed, faces, in_face;
static int calls, fail_at = -1;

static bool fail(void)
{
	return armed && (!faces || in_face) && calls++ == fail_at;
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

/* Gives FreeType our FT_Memory. FT_Done_FreeType() frees the record with free(), so
 * it comes from malloc. */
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

FT_Error __wrap_FT_New_Face(FT_Library lib, const char *path, FT_Long index, FT_Face *face)
{
	in_face = true;
	FT_Error e = __real_FT_New_Face(lib, path, index, face);
	in_face = false;
	return e;
}

/* fontconfig's own allocations cannot be failed here, so the whole call fails. */
FcPattern *__wrap_FcFontRenderPrepare(FcConfig *c, FcPattern *pat, FcPattern *font)
{
	in_face = true;
	bool no = fail();
	in_face = false;
	return no ? NULL : __real_FcFontRenderPrepare(c, pat, font);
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

/* A glyph, and another of its face that is asked for after it. */
static const struct {
	uint32_t cp, next;
	int style;
	bool wide, fallback;
	const char *what;
} cases[] = {
	{ 'A', 'B', STYLE_REGULAR, false, false, "regular" },
	{ 'A', 'B', STYLE_BOLD, false, false, "bold" },
	{ 'A', 'B', STYLE_ITALIC, false, false, "italic" },
	{ 'A', 'B', STYLE_BOLD_ITALIC, false, false, "bold italic" },
	{ 0x2500, 0x2502, STYLE_REGULAR, false, false, "box drawing" },
	{ 0x6f22, 0x5b57, STYLE_REGULAR, true, true, "CJK, a fallback face" },
	{ 0x2460, 0x2461, STYLE_REGULAR, false, true, "circled digits, made smaller" },
};

/* Draws what a window draws first: a blank in the style of the case, and with
 * with_face also a glyph that loads the face of the case and what the autohinter
 * measures of it. */
static void before(struct font *f, size_t i, bool with_face)
{
	font_glyph(f, ' ', cases[i].style, false);
	if (with_face)
		font_glyph(f, cases[i].cp, cases[i].style, !cases[i].wide);
}

/* Returns how many failures went wrong. Adds to *total and *lost. */
static int check(const char *spec, size_t i, bool face_too, int *total, int *lost)
{
	struct font *f = font_open(spec);
	if (!f) {
		fprintf(stderr, "font_ftmem: no font for '%s'\n", spec);
		return 1;
	}
	before(f, i, !face_too);
	struct copy ref = keep(font_glyph(f, cases[i].cp, cases[i].style, cases[i].wide));
	struct copy ref2 = keep(font_glyph(f, cases[i].next, cases[i].style, cases[i].wide));
	font_close(f);
	int bad = 0, n = 0;
	if (!ref.w || !ref2.w) {
		fprintf(stderr, "font_ftmem: %s: U+%04X or U+%04X has no glyph here\n",
			cases[i].what, cases[i].cp, cases[i].next);
		bad++;
		goto out;
	}
	const char *what = face_too ? ", its face" : "";
	for (int k = 0;; k++) {
		f = font_open(spec);
		if (!f) {
			fprintf(stderr, "font_ftmem: font_open failed with memory\n");
			bad++;
			break;
		}
		before(f, i, !face_too);
		calls = 0;
		fail_at = k;
		faces = face_too;
		armed = true;
		const struct glyph *g = font_glyph(f, cases[i].cp, cases[i].style, cases[i].wide);
		armed = false;
		n = calls;
		if (k >= n) { /* nothing failed, so all of them were tried */
			font_close(f);
			break;
		}
		bool ok = same(g, &ref) || (g->lost && !g->w && !g->h);
		*lost += g->lost;
		clock_ms += RETRY_MS;
		if (!ok)
			fprintf(stderr, "FAIL: %s%s: allocation %d of %d failed: U+%04X %dx%d, "
				"not lost\n", cases[i].what, what, k + 1, n, cases[i].cp, g->w, g->h);
		g = font_glyph(f, cases[i].cp, cases[i].style, cases[i].wide);
		if (!same(g, &ref)) {
			fprintf(stderr, "FAIL: %s%s: allocation %d of %d failed: U+%04X asked "
				"again is %dx%d, not %dx%d\n", cases[i].what, what, k + 1, n,
				cases[i].cp, g->w, g->h, ref.w, ref.h);
			ok = false;
		}
		g = font_glyph(f, cases[i].next, cases[i].style, cases[i].wide);
		if (!same(g, &ref2)) {
			fprintf(stderr, "FAIL: %s%s: allocation %d of %d failed: U+%04X after "
				"it is %dx%d, not %dx%d\n", cases[i].what, what, k + 1, n,
				cases[i].next, g->w, g->h, ref2.w, ref2.h);
			ok = false;
		}
		bad += !ok;
		font_close(f);
	}
	*total += n;
	if (!n) {
		fprintf(stderr, "font_ftmem: %s%s: no allocation counted\n", cases[i].what, what);
		bad++;
	}
out:
	free(ref.alpha);
	free(ref2.alpha);
	return bad;
}

int main(int argc, char **argv)
{
	const char *spec = argc > 1 ? argv[1] : "monospace:size=11";
	int bad = 0, total = 0, lost = 0, ftotal = 0, flost = 0;
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		bad += check(spec, i, false, &total, &lost);
		if (cases[i].fallback)
			bad += check(spec, i, true, &ftotal, &flost);
	}
	if (bad)
		return 1;
	printf("font_ftmem: each of %d allocations for a glyph failed once, %d glyphs lost; "
	       "each of %d for its fallback face, %d lost; each drawn when asked again a "
	       "second later\n", total, lost, ftotal, flost);
	return 0;
}
