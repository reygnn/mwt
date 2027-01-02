/* tests/font_fallback.c - glyphs of fallback faces are fitted to their cells, and
 * monospaced faces come first (CAVEATS.md, Fonts). Each glyph is drawn inside its
 * one or two cells. One that fits keeps its size, and one that is too large is made
 * smaller and centered. The face itself keeps its size. The font's own faces are not
 * fitted. A monospaced face that has a character draws it, even if a proportional
 * one that has it too was opened before. font.c is included, so that this file can
 * ask which face drew what. Needs the fonts of make fonts: NanumGothic and Droid
 * Sans Fallback are proportional, D2Coding is monospaced, and Symbola has emoji. */
/* font.c's clock. mono_oom() sets it. */
static long long clock_ms;
#define NOW_MS() clock_ms
#include "../font.c"

/* Set by face_for() without memory. Only mono_oom() tests that. */
static bool face_oom;

#include <stdio.h>

FT_Error __real_FT_New_Face(FT_Library, const char *, FT_Long, FT_Face *);

/* Counts faces opened from a file that FreeType cannot draw from. Noto Color Emoji
 * has only bitmaps, but fontconfig calls it monospaced and scalable. */
static int unusable, new_faces;

FT_Error __wrap_FT_New_Face(FT_Library lib, const char *path, FT_Long index, FT_Face *face)
{
	new_faces++;
	FT_Error err = __real_FT_New_Face(lib, path, index, face);
	unusable += !err && !FT_IS_SCALABLE(*face);
	return err;
}

char *__real_strdup(const char *);

/* A strdup of a path that contains this fails, and is counted in refused. */
static const char *refuse;
static int refused;

char *__wrap_strdup(const char *s)
{
	if (refuse && strstr(s, refuse)) {
		refused++;
		return NULL;
	}
	return __real_strdup(s);
}

static int fails;

#define FAIL(...) do { if (fails++ < 20) printf("FAIL: " __VA_ARGS__); } while (0)

static bool is_fallback(struct font *f, struct face *fc)
{
	return fc >= f->fallback && fc < f->fallback + MAX_FALLBACK;
}

static const struct range {
	uint32_t from, to;
	bool wide;
} ranges[] = {
	{ 0x0900, 0x097f, false }, /* Devanagari */
	{ 0x0e00, 0x0e7f, false }, /* Thai */
	{ 0x1200, 0x137f, false }, /* Ethiopic */
	{ 0x2460, 0x24ff, false }, /* ① etc., 14 px in NanumGothic, the cell has 9 */
	{ 0x3040, 0x30ff, true },  /* kana */
	{ 0x4e00, 0x4fff, true },  /* CJK */
	{ 0xac00, 0xadff, true },  /* Hangul */
	{ 0xfdf0, 0xfdfd, false }, /* U+FDFD, about 12 cells wide */
	{ 0x1f300, 0x1f64f, true }, /* emoji */
};

struct raw {
	int w, h, left, top, adv;
};

/* Gets the bitmap that cp has in fc at the font's size, before it is fitted. */
static bool raw(struct face *fc, uint32_t cp, bool emb, struct raw *r)
{
	FT_UInt gi = FT_Get_Char_Index(fc->ft, cp);
	bool oom;
	FT_GlyphSlot s = gi ? load(fc, gi, emb, &oom) : NULL;
	if (!s)
		return false;
	*r = (struct raw){ (int)s->bitmap.width, (int)s->bitmap.rows, s->bitmap_left,
			   s->bitmap_top, (int)lround(s->advance.x / 64.0) };
	return r->w && r->h;
}

static int clamp(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* Glyphs made smaller for their height, over all sizes. At some sizes there are
 * none. */
static int all_tall;

static void fit_at(double pt)
{
	char spec[32];
	snprintf(spec, sizeof spec, "monospace:size=%g", pt);
	struct font *f = font_open(spec);
	if (!f) {
		FAIL("no font at %g pt\n", pt);
		return;
	}
	int checked = 0, shrunk = 0, moved = 0, tall = 0;
	unusable = 0;
	for (size_t r = 0; r < sizeof ranges / sizeof *ranges; r++)
		for (uint32_t cp = ranges[r].from; cp <= ranges[r].to; cp++)
			for (int st = 0; st < 4; st++) {
				bool emb;
				struct face *fc = face_for(f, cp, st, &emb, &face_oom);
				struct raw rr;
				if (!fc || !is_fallback(f, fc) || !raw(fc, cp, emb, &rr))
					continue;
				int rw = rr.w, rh = rr.h;
				bool wide = ranges[r].wide;
				int W = (wide ? 2 : 1) * f->cw;
				const struct glyph *g = font_glyph(f, cp, st, wide);
				/* A glyph may be missing only if it would be less
				 * than a pixel high or wide in its cells, like
				 * U+FDFD at 6 pt. */
				if (!g->w) {
					if ((double)rh * W / rw >= 1.5 && (double)rw * f->ch / rh >= 1.5)
						FAIL("%g pt: U+%04X not drawn\n", pt,
						     (unsigned)cp);
					continue;
				}
				checked++;
				int y = f->ascent - g->top; /* from the top of the row */
				if (g->left < 0 || g->left + g->w > W || y < 0 || y + g->h > f->ch)
					FAIL("%g pt: U+%04X at %d,%d, %dx%d, outside %dx%d\n", pt,
					     (unsigned)cp, g->left, y, g->w, g->h, W, f->ch);
				if (rw > W || rh > f->ch) {
					shrunk++;
					/* It moves down only if it is too tall.
					 * Otherwise it stays on the baseline. */
					bool down = rh > f->ch;
					tall += down;
					/* It reaches below the baseline as far as at
					 * its own size, scaled. Hinting may move
					 * that by a pixel or two, and by a little
					 * more far from the baseline. A glyph
					 * clamped into the row may be anywhere. */
					double below = (double)(rh - rr.top) * g->h / rh;
					bool clamped = g->top == f->ascent || g->top - g->h == f->ascent - f->ch;
					if (!down && !clamped && fabs((g->h - g->top) - below) > 2 + fabs(below) / 8)
						FAIL("%g pt: U+%04X drawn smaller %d px below the "
						     "baseline, not about %.1f\n", pt, (unsigned)cp,
						     g->h - g->top, below);
					if (abs(2 * g->left - (W - g->w)) > 1 ||
					    (down && abs(2 * y - (f->ch - g->h)) > 1))
						FAIL("%g pt: U+%04X drawn smaller at %d,%d, %dx%d, "
						     "not centered in %dx%d\n", pt, (unsigned)cp, g->left,
						     y, g->w, g->h, W, f->ch);
				} else if (g->w != rw || g->h != rh) {
					FAIL("%g pt: U+%04X fits at %dx%d, drawn %dx%d\n", pt,
					     (unsigned)cp, rw, rh, g->w, g->h);
				} else {
					/* It is where a monospaced font would put
					 * it: its advance is centered, and the ink
					 * stays in the cells. */
					int left = clamp(rr.left + (rr.adv > 0 ? (W - rr.adv) / 2 : 0), 0, W - rw);
					int top = clamp(rr.top, rh + f->ascent - f->ch, f->ascent);
					if (g->left != left || g->top != top)
						FAIL("%g pt: U+%04X at %d,%d, not %d,%d\n", pt,
						     (unsigned)cp, g->left, g->top, left, top);
					moved += rr.adv != W;
				}
			}
	if (checked < 1000 || shrunk < 100 || moved < 100 || shrunk - tall < 100)
		FAIL("%g pt: only %d glyphs from fallback faces, %d too large (%d too "
		     "tall), %d with another advance\n", pt, checked, shrunk, tall, moved);
	/* Such a face is tried once, and not for each emoji. */
	if (unusable > 1)
		FAIL("%g pt: a face that cannot be drawn from opened %d times\n", pt,
		     unusable);
	/* All faces have their own size again. */
	for (int i = 0; i < f->nfallback; i++)
		if (f->fallback[i].ft->size->metrics.y_ppem != f->style[0].ft->size->metrics.y_ppem)
			FAIL("%g pt: %s left at %d ppem, not %d\n", pt,
			     f->fallback[i].path, f->fallback[i].ft->size->metrics.y_ppem,
			     f->style[0].ft->size->metrics.y_ppem);
	/* The font's own glyphs are not moved in a wide cell. */
	for (uint32_t cp = 0x21; cp < 0x7f; cp++) {
		struct glyph a = *font_glyph(f, cp, STYLE_REGULAR, false);
		const struct glyph *b = font_glyph(f, cp, STYLE_REGULAR, true);
		if (a.w != b->w || a.h != b->h || a.left != b->left || a.top != b->top)
			FAIL("%g pt: '%c' moved in a wide cell\n", pt, (int)cp);
	}
	font_close(f);
	all_tall += tall;
	printf("%g pt: %d glyphs, %d drawn smaller (%d too tall), %d centered by their "
	       "advance\n", pt, checked, shrunk, tall, moved);
}

/* The reference: the fonts that fontconfig calls monospaced and that mwt can load. */
static FcFontSet *monos;

static void find_monos(struct font *f)
{
	FcPattern *p = FcPatternCreate();
	FcObjectSet *os = FcObjectSetBuild(FC_FILE, FC_INDEX, FC_SPACING, FC_CHARSET, (char *)NULL);
	FcFontSet *all = FcFontList(NULL, p, os);
	monos = FcFontSetCreate();
	for (int k = 0; all && k < all->nfont; k++) {
		FcChar8 *file;
		int index = 0;
		FcPattern *q = all->fonts[k];
		if (!is_mono(q) || FcPatternGetString(q, FC_FILE, 0, &file) != FcResultMatch)
			continue;
		FcPatternGetInteger(q, FC_INDEX, 0, &index);
		bool style = false;
		for (int i = 0; i < 4; i++)
			style |= !strcmp(f->style[i].path, (const char *)file) && f->style[i].index == index;
		FT_Face ft;
		if (style || FT_New_Face(f->lib, (const char *)file, index, &ft))
			continue;
		bool scalable = FT_IS_SCALABLE(ft);
		FT_Done_Face(ft);
		if (scalable) {
			printf("monospaced: %s\n", (const char *)file);
			FcFontSetAdd(monos, FcPatternDuplicate(q));
		}
	}
	if (all)
		FcFontSetDestroy(all);
	FcObjectSetDestroy(os);
	FcPatternDestroy(p);
}

static bool mono_has(uint32_t cp)
{
	for (int k = 0; k < monos->nfont; k++) {
		FcCharSet *cs;
		if (FcPatternGetCharSet(monos->fonts[k], FC_CHARSET, 0, &cs) == FcResultMatch &&
		    FcCharSetHasChar(cs, cp))
			return true;
	}
	return false;
}

static void mono_order(const char *name, const uint32_t (*walk)[2], int n)
{
	struct font *f = font_open("monospace:size=11");
	if (!f) {
		FAIL("no font\n");
		return;
	}
	if (!monos)
		find_monos(f);
	int expect = 0, contest = 0;
	for (int w = 0; w < n; w++) {
		uint32_t from = walk[w][0], to = walk[w][1];
		int step = from <= to ? 3 : -3;
		for (int64_t cp = from; step > 0 ? cp <= to : cp >= to; cp += step) {
			bool emb;
			if (FT_Get_Char_Index(f->style[0].ft, (uint32_t)cp))
				continue;
			bool want = mono_has((uint32_t)cp);
			/* Whether a proportional face that is already open has it. */
			bool prop = false;
			for (int i = 0; i < f->nfallback; i++)
				prop |= !f->fallback[i].mono && FT_Get_Char_Index(f->fallback[i].ft, (uint32_t)cp);
			struct face *fc = face_for(f, (uint32_t)cp, STYLE_REGULAR, &emb, &face_oom);
			if (!fc || !want)
				continue;
			expect++;
			contest += prop;
			if (!is_fallback(f, fc) || !fc->mono)
				FAIL("%s: U+%04X from %s, a monospaced font has it\n", name,
				     (unsigned)cp, fc->path);
		}
	}
	printf("%s: %d from monospaced fonts, %d with a proportional face open that has them\n",
	       name, expect, contest);
	/* Without enough of these, the order would not matter. */
	if (expect < 1000 || contest < 100)
		FAIL("%s: only %d characters a monospaced font has, %d contested\n", name,
		     expect, contest);
	font_close(f);
}

/* If a face does not load for lack of memory, face_for() gives no face and says so.
 * It does not take the next font, or 한 would keep that. For a second by font.c's
 * clock no face is loaded, and then it is tried again, unlike a face that cannot be
 * loaded. So D2Coding, which was refused for 한, draws 핝 a second later. */
static void mono_oom(void)
{
	struct font *f = font_open("monospace:size=11");
	if (!f) {
		FAIL("no font\n");
		return;
	}
	bool emb;
	refuse = "/D2Coding";
	face_oom = false;
	struct face *a = face_for(f, 0xd55c, STYLE_REGULAR, &emb, &face_oom);
	if (!refused)
		FAIL("oom: D2Coding not loaded for U+D55C\n");
	if (a || !face_oom)
		FAIL("oom: U+D55C from %s with D2Coding refused, %s\n", a ? a->path : "nothing",
		     face_oom ? "out of memory" : "not out of memory");
	refuse = NULL;
	face_oom = false;
	clock_ms += RETRY_MS - 1;
	int loads = new_faces;
	struct face *held = face_for(f, 0xd55d, STYLE_REGULAR, &emb, &face_oom);
	if (held || !face_oom || new_faces != loads)
		FAIL("oom: U+D55D %d ms after D2Coding was refused: from %s, %s, %d faces "
		     "loaded\n", RETRY_MS - 1, held ? held->path : "nothing",
		     face_oom ? "out of memory" : "not out of memory", new_faces - loads);
	clock_ms++;
	face_oom = false;
	struct face *b = face_for(f, 0xd55d, STYLE_REGULAR, &emb, &face_oom);
	if (face_oom)
		FAIL("oom: U+D55D out of memory with memory\n");
	if (!b || !strstr(b->path, "/D2Coding"))
		FAIL("oom: U+D55D from %s after D2Coding was refused\n", b ? b->path : "nothing");
	font_close(f);
}

static char *family_file(const char *family)
{
	FcPattern *p = FcNameParse((const FcChar8 *)family);
	FcPattern *m = p ? match_pattern(p) : NULL;
	FcChar8 *file;
	char *path = m && FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch ?
			     strdup((const char *)file) : NULL;
	if (m)
		FcPatternDestroy(m);
	if (p)
		FcPatternDestroy(p);
	return path;
}

/* A proportional font may have every character of a monospaced one that is ranked
 * behind it, as Noto Sans CJK has those of Noto Sans Mono CJK. A trimmed FcFontSort
 * then leaves the monospaced one out, but its characters must still come from it.
 * Here sub is that font: D2Coding Bold, cut to the hanja of Droid Sans Fallback. It
 * is ranked behind that, as it is bold. The system's fonts are left out, so there
 * are only these three. This must run last, as the configuration stays. */
static void mono_covered(const char *sub)
{
	char *own = family_file("DejaVu Sans Mono"), *prop = family_file("Droid Sans Fallback");
	FcConfig *c = FcConfigCreate();
	if (!own || !prop || !c || !FcConfigAppFontAddFile(c, (const FcChar8 *)own) ||
	    !FcConfigAppFontAddFile(c, (const FcChar8 *)prop) ||
	    !FcConfigAppFontAddFile(c, (const FcChar8 *)sub) || !FcConfigSetCurrent(c)) {
		FAIL("no configuration of %s, %s and %s\n", own, prop, sub);
		goto out;
	}
	struct font *f = font_open("DejaVu Sans Mono:size=11");
	if (!f || !strstr(f->style[0].path, "DejaVuSansMono")) {
		FAIL("no DejaVu Sans Mono in the cut down configuration\n");
		goto close;
	}
	if (!sorted_fonts(f)) {
		FAIL("no sorted list\n");
		goto close;
	}
	/* Otherwise a trimmed list would do as well. */
	FcResult res;
	FcFontSet *trimmed = FcFontSort(NULL, f->sort_pat, FcTrue, NULL, &res);
	for (int k = 0; trimmed && k < trimmed->nfont; k++) {
		FcChar8 *file;
		if (FcPatternGetString(trimmed->fonts[k], FC_FILE, 0, &file) == FcResultMatch &&
		    !strcmp((const char *)file, sub))
			FAIL("%s is in the trimmed list: the test shows nothing\n", sub);
	}
	if (trimmed)
		FcFontSetDestroy(trimmed);
	int n = 0;
	FcCharSet *cs = NULL;
	for (int k = 0; k < f->sorted->nfont; k++) {
		FcChar8 *file;
		if (FcPatternGetString(f->sorted->fonts[k], FC_FILE, 0, &file) == FcResultMatch &&
		    !strcmp((const char *)file, sub))
			FcPatternGetCharSet(f->sorted->fonts[k], FC_CHARSET, 0, &cs);
	}
	for (uint32_t cp = 0x4e00; cs && cp <= 0x9fff; cp++) {
		if (!FcCharSetHasChar(cs, cp))
			continue;
		bool emb;
		struct face *fc = face_for(f, cp, STYLE_REGULAR, &emb, &face_oom);
		n++;
		if (!fc || strcmp(fc->path, sub))
			FAIL("covered: U+%04X from %s, not %s\n", (unsigned)cp,
			     fc ? fc->path : "nothing", sub);
	}
	printf("covered: %d hanja from %s\n", n, sub);
	if (n < 1000)
		FAIL("covered: only %d hanja in %s\n", n, sub);
close:
	font_close(f);
out:
	if (c)
		FcConfigDestroy(c);
	free(own);
	free(prop);
}

int main(int argc, char **argv)
{
	static const double pts[] = { 6, 11, 20, 22, 40 };
	for (int i = 0; i < 5; i++)
		fit_at(pts[i]);
	if (all_tall < 5)
		FAIL("only %d glyphs too tall for their row\n", all_tall);
	/* With CJK first, hanzi that D2Coding lacks open Droid Sans Fallback or
	 * NanumGothic, which have Hangul too. */
	static const uint32_t cjk_first[][2] = { { 0x9fff, 0x4e00 }, { 0xac00, 0xd7a3 } };
	static const uint32_t hangul_first[][2] = { { 0xac00, 0xd7a3 }, { 0x4e00, 0x9fff } };
	mono_order("CJK first", cjk_first, 2);
	mono_order("Hangul first", hangul_first, 2);
	mono_oom();
	if (monos)
		FcFontSetDestroy(monos);
	monos = NULL;
	/* made by tests/fonts-run.sh */
	if (argc > 1)
		mono_covered(argv[1]);
	else
		FAIL("usage: font_fallback MONO_COVERED.ttf\n");
	if (fails)
		printf("%d failures\n", fails);
	else
		printf("PASS\n");
	return fails != 0;
}
