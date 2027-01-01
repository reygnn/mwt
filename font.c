/* font.c - one monospace font in four styles plus fallback faces, as 8-bit coverage
 * maps */
#define _POSIX_C_SOURCE 200809L
#include "box.h"
#include "font.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

/* At most this many fallback faces stay open; the one used longest ago makes room.
 * Its cached glyphs stay. */
#define MAX_FALLBACK 16

/* The cache is emptied at these limits: random Unicode would grow it without end.
 * tests/font_cache.c sets smaller ones. */
#ifndef GLYPH_CACHE_MAX
#define GLYPH_CACHE_MAX 65536
#endif
#ifndef GLYPH_CACHE_BYTES
#define GLYPH_CACHE_BYTES (64u << 20)
#endif

/* The cell width uses these flags too: FT_LOAD_DEFAULT hints the advance another way
 * (17 pixels for DejaVu's 18 at 22 pt). */
#define LOAD_FLAGS FT_LOAD_TARGET_LIGHT

/* tests/font_cache.c counts slot()'s steps */
#ifndef SLOT_PROBE
#define SLOT_PROBE() ((void)0)
#endif

/* After running out of memory, wait this long before sorting the fonts or loading a
 * fallback face again. Otherwise every missing glyph would try. */
#define RETRY_MS 1000

struct face {
	FT_Face ft;
	bool embolden;
	char *path;
	int index;
	double weight; /* fontconfig's weight: tells whether the face itself is bold */
	unsigned long used; /* for fallback faces: font.tick when last found */
	bool mono; /* for fallback faces: fontconfig says monospaced or dual */
};

struct entry {
	uint32_t key; /* cp << 3 | wide << 2 | style */
	bool used;
	struct glyph g;
};

struct font {
	FT_Library lib;
	FcPattern *base;
	struct face style[4];
	struct face fallback[MAX_FALLBACK];
	int nfallback;
	/* the system's fonts by preference, sorted at the first missing glyph */
	bool sorted_tried;
	long long sort_retry; /* after a failure, do not retry before this time (ms) */
	long long face_retry;
	FcPattern *sort_pat;
	FcFontSet *sorted;
	FcCharSet *cover;
	/* order: sorted's indices, the nmono monospaced fonts first. dead: the fonts
	 * that will not load. */
	int *order, nmono;
	bool *dead;
	unsigned long tick;
	double size_pt, size_px;
	int slant; /* slant of the regular face */
	int cw, ch, ascent;
	int box_thin; /* width of box.c's light stroke */
	struct entry *cache;
	size_t cache_cap, cache_used;
	uint32_t hash_seed; /* random, so that output cannot pick keys that collide */
	size_t cache_bytes;
};

/* Returns 1 when loaded, 0 when out of memory, and -1 for a face that cannot be
 * loaded, as Noto Color Emoji. */
static int load_face(struct font *f, FcPattern *match, struct face *out)
{
	FcChar8 *file;
	int index = 0;
	FcBool emb = FcFalse;
	FcMatrix *fcm;
	if (FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch)
		return -1;
	FcPatternGetInteger(match, FC_INDEX, 0, &index);
	FcPatternGetBool(match, FC_EMBOLDEN, 0, &emb);
	out->weight = FC_WEIGHT_REGULAR;
	FcPatternGetDouble(match, FC_WEIGHT, 0, &out->weight);
	FT_Error err = FT_New_Face(f->lib, (const char *)file, index, &out->ft);
	if (err)
		return err == FT_Err_Out_Of_Memory ? 0 : -1;
	if (!FT_IS_SCALABLE(out->ft)) {
		FT_Done_Face(out->ft);
		out->ft = NULL;
		return -1;
	}
	FT_Set_Char_Size(out->ft, 0, (FT_F26Dot6)lround(f->size_px * 64), 72, 72);
	if (FcPatternGetMatrix(match, FC_MATRIX, 0, &fcm) == FcResultMatch) {
		FT_Matrix m = {
			(FT_Fixed)(fcm->xx * 0x10000), (FT_Fixed)(fcm->xy * 0x10000),
			(FT_Fixed)(fcm->yx * 0x10000), (FT_Fixed)(fcm->yy * 0x10000),
		};
		FT_Set_Transform(out->ft, &m, NULL);
	}
	/* find_fallback() compares the paths to tell faces apart */
	out->path = strdup((const char *)file);
	if (!out->path) {
		FT_Done_Face(out->ft);
		out->ft = NULL;
		return 0;
	}
	out->embolden = emb;
	out->index = index;
	return 1;
}

static FcPattern *match_pattern(FcPattern *p)
{
	FcResult res;
	FcConfigSubstitute(NULL, p, FcMatchPattern);
	FcDefaultSubstitute(p);
	return FcFontMatch(NULL, p, &res);
}

struct font *font_open(const char *spec)
{
	return font_open_at(spec, 0);
}

struct font *font_open_at(const char *spec, double size_pt)
{
	struct font *f = calloc(1, sizeof *f);
	if (!f || !FcInit() || FT_Init_FreeType(&f->lib)) {
		free(f);
		return NULL;
	}
	f->base = FcNameParse((const FcChar8 *)spec);
	if (!f->base)
		goto fail;
	double px = 0, pt = 11;
	FcPatternGetDouble(f->base, FC_SIZE, 0, &pt);
	if (FcPatternGetDouble(f->base, FC_PIXEL_SIZE, 0, &px) != FcResultMatch)
		px = 0;
	if (px > 0)
		pt = px * 72.0 / 96.0;
	if (size_pt > 0) /* set by a zoom */
		pt = size_pt;
	f->size_pt = pt;
	f->size_px = pt * 96.0 / 72.0;
	FcPatternDel(f->base, FC_SIZE);
	FcPatternDel(f->base, FC_PIXEL_SIZE);
	FcPatternAddDouble(f->base, FC_PIXEL_SIZE, f->size_px);
	/* Give the size in points too: from pixels fontconfig assumes 75 dpi and
	 * picks the wrong optical size. */
	FcPatternAddDouble(f->base, FC_SIZE, pt);

	/* Only weight and slant change, so a light regular gets a light italic. The
	 * style name outranks both in fontconfig: style=Book would give the same
	 * face four times. */
	double rweight = FC_WEIGHT_REGULAR, rwidth = 0;
	int rslant = FC_SLANT_ROMAN;
	for (int i = 0; i < 4; i++) {
		FcPattern *p = FcPatternDuplicate(f->base);
		if (!p) /* FcPatternDel and FcPatternAdd* do not take NULL */
			goto fail;
		FcValue v;
		if (i) {
			FcPatternDel(p, FC_STYLE);
			FcPatternDel(p, FC_WEIGHT);
			FcPatternAddDouble(p, FC_WEIGHT, i & STYLE_BOLD && rweight < FC_WEIGHT_BOLD ?
						  FC_WEIGHT_BOLD : rweight);
			FcPatternDel(p, FC_SLANT);
			FcPatternAddInteger(p, FC_SLANT, i & STYLE_ITALIC ? FC_SLANT_ITALIC : rslant);
			if (rwidth > 0) {
				FcPatternDel(p, FC_WIDTH);
				FcPatternAddDouble(p, FC_WIDTH, rwidth);
			}
		} else {
			if (FcPatternGet(p, FC_WEIGHT, 0, &v) != FcResultMatch)
				FcPatternAddInteger(p, FC_WEIGHT, FC_WEIGHT_REGULAR);
			if (FcPatternGet(p, FC_SLANT, 0, &v) != FcResultMatch)
				FcPatternAddInteger(p, FC_SLANT, FC_SLANT_ROMAN);
		}
		FcPatternAddBool(p, FC_SCALABLE, FcTrue);
		FcPattern *m = match_pattern(p);
		FcPatternDestroy(p);
		bool ok = m && load_face(f, m, &f->style[i]) > 0;
		if (ok && i == 0) {
			/* fontconfig answers an unknown family with a proportional
			 * font, which breaks the grid. */
			static bool told;
			int spacing = FC_PROPORTIONAL;
			FcPatternGetInteger(m, FC_SPACING, 0, &spacing);
			/* Ask FreeType too: Noto Sans Mono sets no spacing. */
			if (spacing < FC_DUAL && !FT_IS_FIXED_WIDTH(f->style[0].ft) && !told) {
				told = true;
				FcChar8 *fam = NULL;
				FcPatternGetString(m, FC_FAMILY, 0, &fam);
				fprintf(stderr, "mwt: '%s' gave %s, which is not monospaced\n", spec,
					fam ? (const char *)fam : "a font");
			}
			rweight = f->style[0].weight;
			FcPatternGetDouble(m, FC_WIDTH, 0, &rwidth);
			FcPatternGetInteger(m, FC_SLANT, 0, &rslant);
			f->slant = rslant;
		}
		if (m)
			FcPatternDestroy(m);
		if (!ok) {
			if (i == 0) {
				fprintf(stderr, "mwt: no scalable font for '%s'\n", spec);
				goto fail;
			}
			/* use the regular face and embolden it */
			if (FT_New_Face(f->lib, f->style[0].path, f->style[0].index,
					&f->style[i].ft))
				goto fail;
			FT_Set_Char_Size(f->style[i].ft, 0, (FT_F26Dot6)lround(f->size_px * 64), 72, 72);
			f->style[i].embolden = f->style[0].embolden ||
					       (i & STYLE_BOLD && rweight < FC_WEIGHT_DEMIBOLD);
			f->style[i].weight = rweight;
			f->style[i].index = f->style[0].index; /* find_fallback() compares it */
			f->style[i].path = strdup(f->style[0].path);
			if (!f->style[i].path)
				goto fail; /* font_close() closes the face */
		}
	}

	FT_Face r = f->style[0].ft;
	f->ascent = (int)ceil(r->size->metrics.ascender / 64.0);
	int descent = (int)ceil(-r->size->metrics.descender / 64.0);
	f->ch = f->ascent + descent;
	if (r->size->metrics.height / 64 > f->ch)
		f->ch = (int)(r->size->metrics.height / 64);
	f->cw = (int)ceil(r->size->metrics.max_advance / 64.0);
	FT_UInt gi = FT_Get_Char_Index(r, 'M');
	if (gi && !FT_Load_Glyph(r, gi, LOAD_FLAGS))
		f->cw = (int)lround(r->glyph->advance.x / 64.0);
	if (f->cw < 1)
		f->cw = 1;
	/* Box lines are as thick as the font's underline, to match its strokes. */
	f->box_thin = box_thin(FT_MulFix(r->underline_thickness, r->size->metrics.y_scale) / 64.0,
			       f->cw);
	if (f->ch < 1 || f->ascent < 1) { /* FreeType refused the size */
		fprintf(stderr, "mwt: font size %g is out of range\n", pt);
		goto fail;
	}

	if (getrandom(&f->hash_seed, sizeof f->hash_seed, GRND_NONBLOCK) != sizeof f->hash_seed)
		f->hash_seed = (uint32_t)time(NULL) * 2654435761u ^ (uint32_t)getpid() ^
			       (uint32_t)(uintptr_t)f;
	f->cache = calloc(1024, sizeof *f->cache);
	if (!f->cache)
		goto fail;
	f->cache_cap = 1024; /* set only now: font_close() walks cache_cap entries */
	return f;
fail:
	font_close(f);
	return NULL;
}

static void free_face(struct face *fc)
{
	if (fc->ft)
		FT_Done_Face(fc->ft);
	free(fc->path);
}

void font_close(struct font *f)
{
	if (!f)
		return;
	for (size_t i = 0; i < f->cache_cap; i++)
		if (f->cache[i].used)
			free(f->cache[i].g.alpha);
	free(f->cache);
	for (int i = 0; i < 4; i++)
		free_face(&f->style[i]);
	for (int i = 0; i < f->nfallback; i++)
		free_face(&f->fallback[i]);
	if (f->sorted)
		FcFontSetDestroy(f->sorted);
	if (f->cover)
		FcCharSetDestroy(f->cover);
	if (f->sort_pat)
		FcPatternDestroy(f->sort_pat);
	free(f->order);
	free(f->dead);
	if (f->base)
		FcPatternDestroy(f->base);
	if (f->lib)
		FT_Done_FreeType(f->lib);
	free(f);
}

void font_metrics(const struct font *f, int *cw, int *ch, int *ascent)
{
	*cw = f->cw;
	*ch = f->ch;
	*ascent = f->ascent;
}

double font_size_pt(const struct font *f)
{
	return f->size_pt;
}

/* the tests set the clock */
#ifndef NOW_MS
static long long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}
#define NOW_MS() now_ms()
#endif

static bool is_mono(FcPattern *p)
{
	int spacing = FC_PROPORTIONAL;
	FcPatternGetInteger(p, FC_SPACING, 0, &spacing);
	return spacing >= FC_DUAL;
}

/* Sorts the fonts once for all glyphs: an FcFontMatch for each took 0.2 ms, and a
 * screen of missing glyphs took seconds. */
static bool sorted_fonts(struct font *f)
{
	if (f->sorted_tried && (f->sorted && f->cover && f->order && f->dead))
		return true;
	if (f->sorted_tried && NOW_MS() < f->sort_retry)
		return false;
	/* free what a failed attempt left */
	if (f->sorted)
		FcFontSetDestroy(f->sorted);
	if (f->cover)
		FcCharSetDestroy(f->cover);
	if (f->sort_pat)
		FcPatternDestroy(f->sort_pat);
	free(f->order);
	free(f->dead);
	f->sorted = NULL;
	f->cover = NULL;
	f->sort_pat = NULL;
	f->order = NULL;
	f->dead = NULL;
	f->sorted_tried = true;
	f->sort_retry = NOW_MS() + RETRY_MS;
	f->sort_pat = FcPatternDuplicate(f->base);
	if (!f->sort_pat) /* FcPatternAdd* and FcConfigSubstitute do not take NULL */
		return false;
	/* Ask for regular's weight and slant, so that a bold font gets bold
	 * fallbacks, but not for its style name, which means nothing in another
	 * family. */
	FcPatternDel(f->sort_pat, FC_STYLE);
	FcPatternDel(f->sort_pat, FC_WEIGHT);
	FcPatternAddDouble(f->sort_pat, FC_WEIGHT, f->style[STYLE_REGULAR].weight);
	FcPatternDel(f->sort_pat, FC_SLANT);
	FcPatternAddInteger(f->sort_pat, FC_SLANT, f->slant);
	FcPatternAddBool(f->sort_pat, FC_SCALABLE, FcTrue);
	FcConfigSubstitute(NULL, f->sort_pat, FcMatchPattern);
	FcDefaultSubstitute(f->sort_pat);
	FcResult res;
	/* Do not trim: that drops the monospaced D2Coding when the proportional
	 * NanumGothic comes before it. */
	f->sorted = FcFontSort(NULL, f->sort_pat, FcFalse, &f->cover, &res);
	if (!f->sorted || !f->cover)
		return false;
	int n = f->sorted->nfont;
	f->order = malloc((n ? n : 1) * sizeof *f->order);
	f->dead = calloc(n ? n : 1, sizeof *f->dead);
	if (!f->order || !f->dead)
		return false;
	/* Order the list once: walking it for each glyph cost 5 µs with 300 fonts. */
	f->nmono = 0;
	for (int k = 0; k < n; k++)
		if (is_mono(f->sorted->fonts[k]))
			f->order[f->nmono++] = k;
	for (int k = 0, j = f->nmono; k < n; k++)
		if (!is_mono(f->sorted->fonts[k]))
			f->order[j++] = k;
	return true;
}

/* Rates how close style face i is to style: shared attributes count first, then
 * having fewer extra ones. */
static int style_near(int i, int style)
{
	return 4 * __builtin_popcount((unsigned)(i & style)) - __builtin_popcount((unsigned)(i & ~style));
}

static struct face *found(struct font *f, struct face *fc)
{
	fc->used = ++f->tick;
	return fc;
}

/* Finds or loads a face that has cp. Monospaced faces come first, since their glyphs
 * fit the grid. The font's own faces that fit the style were tried before; one of
 * another style comes last, or U+27BF, which DejaVu has only in bold, would be bold
 * in regular text. Returns NULL if there is none. Sets *oom if memory ran out now or
 * within the last RETRY_MS: a later call may find a better face. */
static struct face *find_fallback(struct font *f, uint32_t cp, int style, bool *oom)
{
	struct face *other = NULL, *prop = NULL;
	for (int i = 0; i < f->nfallback; i++)
		if (FT_Get_Char_Index(f->fallback[i].ft, cp)) {
			if (f->fallback[i].mono)
				return found(f, &f->fallback[i]);
			if (!prop)
				prop = &f->fallback[i];
		}
	if (!sorted_fonts(f) || !FcCharSetHasChar(f->cover, cp))
		return prop ? found(f, prop) : NULL;
	/* An open proportional face is used before another one is loaded. */
	for (int j = 0; j < (prop ? f->nmono : f->sorted->nfont); j++) {
		int k = f->order[j];
		bool mono = j < f->nmono;
		FcCharSet *cs;
		if (f->dead[k] ||
		    FcPatternGetCharSet(f->sorted->fonts[k], FC_CHARSET, 0, &cs) != FcResultMatch ||
		    !FcCharSetHasChar(cs, cp))
			continue;
		FcPattern *m = FcFontRenderPrepare(NULL, f->sort_pat, f->sorted->fonts[k]);
		if (!m) { /* fontconfig fails it only for memory */
			*oom = true;
			return NULL;
		}
		FcChar8 *file;
		int index = 0;
		if (FcPatternGetString(m, FC_FILE, 0, &file) != FcResultMatch) {
			FcPatternDestroy(m);
			continue;
		}
		FcPatternGetInteger(m, FC_INDEX, 0, &index);
		/* An open fallback face was tried above, but bold or italic may have
		 * cp. */
		bool open = false;
		for (int i = 0; i < 4; i++)
			if (!strcmp(f->style[i].path, (const char *)file) && f->style[i].index == index) {
				open = true;
				if (FT_Get_Char_Index(f->style[i].ft, cp) &&
				    (!other || style_near(i, style) > style_near((int)(other - f->style), style)))
					other = &f->style[i];
			}
		for (int i = 0; i < f->nfallback; i++)
			open |= !strcmp(f->fallback[i].path, (const char *)file) &&
				f->fallback[i].index == index;
		if (open) {
			FcPatternDestroy(m);
			continue;
		}
		if (NOW_MS() < f->face_retry) {
			FcPatternDestroy(m);
			*oom = true;
			return NULL;
		}
		struct face nf = { 0 };
		int ok = load_face(f, m, &nf);
		FcPatternDestroy(m);
		if (!ok) {
			f->face_retry = NOW_MS() + RETRY_MS;
			*oom = true;
			return NULL;
		}
		if (ok < 0) {
			f->dead[k] = true;
			continue;
		}
		if (!FT_Get_Char_Index(nf.ft, cp)) {
			free_face(&nf);
			continue;
		}
		int slot = f->nfallback;
		if (slot == MAX_FALLBACK) {
			slot = 0;
			for (int i = 1; i < MAX_FALLBACK; i++)
				if (f->fallback[i].used < f->fallback[slot].used)
					slot = i;
			free_face(&f->fallback[slot]);
		} else {
			f->nfallback++;
		}
		nf.mono = mono;
		f->fallback[slot] = nf;
		return found(f, &f->fallback[slot]);
	}
	return prop ? found(f, prop) : other;
}

/* Returns the face to draw cp from, or NULL. Sets *embolden if the glyph must be
 * made bold, and *oom like find_fallback(). */
static struct face *face_for(struct font *f, uint32_t cp, int style, bool *embolden, bool *oom)
{
	/* The font's own faces before the system's: DejaVu's Oblique lacks hundreds
	 * of glyphs its regular has. Bold italic tries bold first, for real bold
	 * outlines. */
	static const int order[4][4] = {
		{ STYLE_REGULAR, -1 },
		{ STYLE_BOLD, STYLE_REGULAR, -1 },
		{ STYLE_ITALIC, STYLE_REGULAR, -1 },
		{ STYLE_BOLD_ITALIC, STYLE_BOLD, STYLE_ITALIC, STYLE_REGULAR },
	};
	struct face *fc = NULL;
	for (int k = 0; k < 4 && order[style][k] >= 0 && !fc; k++)
		if (FT_Get_Char_Index(f->style[order[style][k]].ft, cp))
			fc = &f->style[order[style][k]];
	if (!fc)
		fc = find_fallback(f, cp, style, oom);
	if (!fc)
		return NULL;
	bool bold = style & STYLE_BOLD;
	*embolden = fc->embolden || (bold && fc->weight < FC_WEIGHT_DEMIBOLD);
	return fc;
}

/* Returns NULL on failure, with *oom set if memory ran out: a later call may
 * succeed. */
static FT_GlyphSlot load(struct face *fc, FT_UInt gi, bool embolden, bool *oom)
{
	FT_GlyphSlot s = fc->ft->glyph;
	FT_Error err = FT_Load_Glyph(fc->ft, gi, LOAD_FLAGS);
	if (!err && embolden)
		FT_GlyphSlot_Embolden(s);
	if (!err)
		err = FT_Render_Glyph(s, FT_RENDER_MODE_NORMAL);
	*oom = err == FT_Err_Out_Of_Memory;
	return err ? NULL : s;
}

/* Errors are ignored: FreeType 2.14 allocates nothing here (measured by
 * tests/font_ftmem.c). A failure in fit() would leave the face at the smaller size. */
static void set_size(struct face *fc, double px)
{
	FT_Set_Char_Size(fc->ft, 0, (FT_F26Dot6)fmax(1, lround(px * 64)), 72, 72);
}

static struct box_ink ink(FT_GlyphSlot s)
{
	return (struct box_ink){ .w = (int)s->bitmap.width, .h = (int)s->bitmap.rows,
				 .left = s->bitmap_left, .top = s->bitmap_top,
				 .advance = (int)lround(s->advance.x / 64.0) };
}

/* BOX12. Returns NULL and sets *oom like load(). */
static FT_GlyphSlot fit(struct font *f, struct face *fc, FT_UInt gi, bool embolden, int w,
			FT_GlyphSlot s, int *left, int *top, bool *oom)
{
	*oom = false;
	struct box_ink g = ink(s);
	enum box_fit was = box_fit(g.w, g.h, w, f->ch), now = was;
	if (was != BOX_FITS) {
		/* Hinting may round the smaller size up again, so try a few times. */
		double px = f->size_px;
		for (int i = 0; i < 4 && s && now != BOX_FITS; i++) {
			px *= fmin((double)w / g.w, (double)f->ch / g.h) * (i ? 0.97 : 1);
			set_size(fc, px);
			s = load(fc, gi, embolden, oom);
			if (s) {
				g = ink(s);
				now = box_fit(g.w, g.h, w, f->ch);
			}
		}
		/* Other glyphs need this face at its full size. The bitmap stays in
		 * the slot. */
		set_size(fc, f->size_px);
		/* U+FDFD is twelve cells wide: draw nothing rather than cover the
		 * next cells. */
		if (!s || now != BOX_FITS)
			return NULL;
	}
	box_place(&g, was, w, f->ch, f->ascent);
	*left = g.left;
	*top = g.top;
	return s;
}

/* BOX11 */
static bool missing(const struct font *f, bool wide, struct glyph *g)
{
	int w, h, off;
	box_missing_size(f->cw, f->ascent, wide, &w, &h, &off);
	g->alpha = malloc((size_t)w * h);
	if (!g->alpha)
		return false;
	box_missing(w, h, f->box_thin, g->alpha);
	g->w = w;
	g->h = h;
	g->left = off;
	g->top = h;
	return true;
}

/* Returns false when out of memory: a later call may succeed. */
static bool render(struct font *f, uint32_t cp, int style, bool wide, struct glyph *g)
{
	memset(g, 0, sizeof *g);
	if (box_covers(cp)) {
		int w = (wide ? 2 : 1) * f->cw;
		g->alpha = malloc((size_t)w * f->ch);
		if (!g->alpha)
			return false;
		box_draw(cp, w, f->ch, f->box_thin, style & STYLE_BOLD, g->alpha);
		g->w = w;
		g->h = f->ch;
		g->top = f->ascent;
		return true;
	}
	bool embolden, oom = false;
	struct face *fc = face_for(f, cp, style, &embolden, &oom);
	if (oom)
		return false;
	FT_UInt gi = fc ? FT_Get_Char_Index(fc->ft, cp) : 0;
	if (!gi) {
		if (f->sorted_tried && !(f->sorted && f->cover && f->order && f->dead))
			return false; /* not known yet whether a font has it */
		return box_blank(cp) || missing(f, wide, g); /* BOX13, BOX11 */
	}
	FT_GlyphSlot s = load(fc, gi, embolden, &oom);
	if (!s || !s->bitmap.width || !s->bitmap.rows)
		return !oom;
	int left = s->bitmap_left, top = s->bitmap_top;
	if (fc >= f->fallback && fc < f->fallback + MAX_FALLBACK) {
		s = fit(f, fc, gi, embolden, (wide ? 2 : 1) * f->cw, s, &left, &top, &oom);
		if (!s || !s->bitmap.width || !s->bitmap.rows)
			return !oom;
	}
	FT_Bitmap *b = &s->bitmap;
	g->w = b->width;
	g->h = b->rows;
	g->left = left;
	g->top = top;
	g->alpha = malloc((size_t)g->w * g->h);
	if (!g->alpha) {
		g->w = g->h = 0;
		return false;
	}
	for (int y = 0; y < g->h; y++) {
		const uint8_t *src = b->buffer + y * b->pitch;
		uint8_t *dst = g->alpha + y * g->w;
		if (b->pixel_mode == FT_PIXEL_MODE_MONO)
			for (int x = 0; x < g->w; x++)
				dst[x] = (src[x >> 3] >> (7 - (x & 7)) & 1) ? 255 : 0;
		else if (b->pixel_mode == FT_PIXEL_MODE_GRAY)
			memcpy(dst, src, g->w);
		else
			memset(dst, 0, g->w);
	}
	return true;
}

/* murmur3's finalizer */
static uint32_t mix(uint32_t h)
{
	h ^= h >> 16;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0xc2b2ae35u;
	return h ^ (h >> 16);
}

/* The key is mixed with a random seed. With a fixed multiplier, chosen code points
 * piled 64k glyphs into one run (631 ms a frame); with a random multiplier, some
 * consecutive ones still piled up. cap must be a power of two. */
static struct entry *slot(struct entry *tab, size_t cap, uint32_t key, uint32_t seed)
{
	size_t i = mix(key ^ seed) >> (32 - __builtin_ctzll(cap));
	while (tab[i].used && tab[i].key != key) {
		SLOT_PROBE();
		i = (i + 1) & (cap - 1);
	}
	return &tab[i];
}

static void cache_empty(struct font *f)
{
	for (size_t i = 0; i < f->cache_cap; i++)
		if (f->cache[i].used)
			free(f->cache[i].g.alpha);
	memset(f->cache, 0, f->cache_cap * sizeof *f->cache);
	f->cache_used = f->cache_bytes = 0;
}

/* returned for a glyph that could not be made; never cached */
static const struct glyph lost_glyph = { .lost = true };

const struct glyph *font_glyph(struct font *f, uint32_t cp, int style, bool wide)
{
	if (box_covers(cp)) /* italic looks the same */
		style &= STYLE_BOLD;
	uint32_t key = (cp & 0x1fffff) << 3 | (uint32_t)wide << 2 | (style & 3);
	struct entry *e = slot(f->cache, f->cache_cap, key, f->hash_seed);
	if (e->used)
		return &e->g;
	if (f->cache_used >= GLYPH_CACHE_MAX || f->cache_bytes >= GLYPH_CACHE_BYTES) {
		cache_empty(f);
		e = slot(f->cache, f->cache_cap, key, f->hash_seed);
	}
	if ((f->cache_used + 1) * 10 > f->cache_cap * 7) {
		size_t ncap = f->cache_cap * 2;
		struct entry *n = calloc(ncap, sizeof *n);
		if (n) {
			for (size_t i = 0; i < f->cache_cap; i++)
				if (f->cache[i].used)
					*slot(n, ncap, f->cache[i].key, f->hash_seed) = f->cache[i];
			free(f->cache);
			f->cache = n;
			f->cache_cap = ncap;
			e = slot(f->cache, f->cache_cap, key, f->hash_seed);
		} else if (f->cache_used + 1 >= f->cache_cap) {
			/* A full table would leave no free place for slot() to find. */
			return &lost_glyph;
		}
	}
	if (!render(f, cp, style & 3, wide, &e->g)) {
		/* Do not keep it: a later call may have the memory. Its place was
		 * free and ends its run, so no other glyph is lost. */
		return &lost_glyph;
	}
	e->used = true;
	e->key = key;
	f->cache_used++;
	f->cache_bytes += (size_t)e->g.w * e->g.h;
	return &e->g;
}
