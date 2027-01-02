/* tests/font_oom.c - font.c when strdup or FcPatternDuplicate fails. Each call fails
 * once, in font_open() and for the fallback faces that font_glyph() loads. Linked
 * with --wrap for both and with sanitizers (make font_oom). Once, a face without its
 * path got into find_fallback(), where strcmp read NULL, and a NULL pattern went to
 * FcPatternDel. The first of these needs a fallback face that has the character, so
 * this runs in the image of make fonts. A glyph that font.c could not make says that
 * it is lost, and is empty. One that it made never says so (font.h, RULES.md DRAW3). */
#include "font.h"

#include <fontconfig/fontconfig.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *__real_strdup(const char *s);
FcPattern *__real_FcPatternDuplicate(const FcPattern *p);

/* One count for both, so that each call of either fails once. */
static int calls, fail_at = -1, strdups, duplicates;
/* Glyphs that said they were lost, and those among them that were not empty. */
static int lost, lost_drawn;

char *__wrap_strdup(const char *s)
{
	strdups++;
	if (calls++ == fail_at)
		return NULL;
	return __real_strdup(s);
}

FcPattern *__wrap_FcPatternDuplicate(const FcPattern *p)
{
	duplicates++;
	if (calls++ == fail_at)
		return NULL;
	return __real_FcPatternDuplicate(p);
}

/* Latin, CJK, Hangul, an emoji, Devanagari and Thai, in all four styles. Most come
 * from fallback faces, if the system has fonts for them. */
static const uint32_t cps[] = { 'A', 0x6f22, 0xd55c, 0x1f642, 0x0905, 0x0e01 };

/* Returns false if font_open() gave up, which is right if something failed in it. */
static bool run(const char *spec)
{
	struct font *f = font_open(spec);
	if (!f)
		return false;
	for (size_t i = 0; i < sizeof cps / sizeof *cps; i++)
		for (int s = 0; s < 4; s++) {
			const struct glyph *g = font_glyph(f, cps[i], s, false);
			lost += g->lost;
			lost_drawn += g->lost && (g->w || g->h);
		}
	font_close(f);
	return true;
}

int main(int argc, char **argv)
{
	const char *spec = argc > 1 ? argv[1] : "monospace:size=11";
	calls = strdups = duplicates = 0;
	fail_at = -1;
	if (!run(spec)) {
		fprintf(stderr, "font_oom: no font for '%s'\n", spec);
		return 1;
	}
	if (lost) {
		fprintf(stderr, "font_oom: %d glyphs said they were lost with nothing failed\n", lost);
		return 1;
	}
	int total = calls, refused = 0, nstrdup = strdups, ndup = duplicates;
	/* Four faces, and then at least one fallback face. */
	if (strdups < 5) {
		fprintf(stderr, "font_oom: only %d strdups, no fallback face was loaded\n", strdups);
		return 1;
	}
	for (int k = 0; k < total; k++) {
		calls = 0;
		fail_at = k;
		refused += !run(spec);
	}
	/* If FcPatternDuplicate fails, the fallback fonts are not sorted, and glyphs
	 * are lost. */
	if (!lost || lost_drawn) {
		fprintf(stderr, "font_oom: %d glyphs said they were lost, %d of them not empty\n", lost,
			lost_drawn);
		return 1;
	}
	printf("font_oom: each of %d strdups and %d FcPatternDuplicates failed once, "
	       "font_open gave up %d times, %d glyphs lost, nothing broke\n", nstrdup, ndup, refused, lost);
	return 0;
}
