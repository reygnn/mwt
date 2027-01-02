/* fuzz_draw.c - coverage-guided fuzzing of the drawing with libFuzzer: frame.c and
 * draw.c over the VT core and the selection, in the window of tests/drawsim.h.
 *
 * The bytes are a scene, see sim_scene() and the commands above it. A scene can do only
 * what a compositor and mwt.c can. Windows, cells and pools are small, so that the end
 * of a pool and a grid larger than its picture come often.
 *
 * After each frame the picture, and what a compositor would show, are compared with a
 * full redraw (RULES.md DRAW1, DRAW2). A difference is a finding, and is printed with
 * its frame and its pixel. So is a frame that may not go out, or a missing one that is
 * due (FRAME1 to FRAME8, MWT4). Sanitizers catch the rest (DRAW7).
 *
 *   make fuzz FUZZ=draw           ten minutes, corpus in tests/fuzz/draw
 *   ./fuzz_draw tests/fuzz/draw/crash-…   replay one finding (needs clang)
 *
 * With -DFUZZ_STANDALONE it needs no clang. make check runs it over
 * tests/fuzz-draw-regress and prints which ways to a picture (enum way) those scenes
 * take. With -v before the files it prints each command as it plays it. How to keep a
 * finding is in tests/fuzz_vt.c.
 *
 * The scenes there depend on how sim_scene() reads its bytes. If the first bytes or a
 * command change, they may no longer mean what they meant. Some play what test_draw.c
 * and tests/redraw.py do, and together they take every way. Those named planted-… were
 * found by this harness, without a corpus and in under a minute each, after the bug in
 * their name was put into draw.c or frame.c. If a changed harness does not find them,
 * it lacks a command or its sizes are wrong. */
#define _XOPEN_SOURCE 700
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tests/drawsim.h"

static unsigned taken[WAY_COUNT];

int LLVMFuzzerInitialize(int *argc, char ***argv);
int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void)argc, (void)argv;
	setlocale(LC_CTYPE, "C.UTF-8"); /* as in mwt (UTIL16) */
	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static struct sim s;
	if (!sim_scene(&s, data, size))
		return 0;
	for (int w = 0; w < WAY_COUNT; w++)
		taken[w] += s.ways[w];
	if (s.failed[0]) {
		fprintf(stderr, "fuzz_draw: %s (window %dx%d, cells %dx%d, padding %d, grid %dx%d)\n",
			s.failed, s.w, s.h, s.in.cw, s.in.ch, s.in.pad, vt_cols(s.vt), vt_rows(s.vt));
		abort();
	}
	sim_free(&s);
	return 0;
}

#ifdef FUZZ_STANDALONE
/* Passes each file once through LLVMFuzzerTestOneInput. A failed check aborts, so
 * the name printed before it says which file it was. */
int main(int argc, char **argv)
{
	static const char *const name[WAY_COUNT] = {
		"full", "catch-up", "lag", "scroll", "scroll-copy", "region", "whole",
		"anew", "too-tall", "same", "shown", "none", "sel-ends",
	};
	int n = 0, first = 1;
	LLVMFuzzerInitialize(&argc, &argv);
	if (argc > 1 && !strcmp(argv[1], "-v")) {
		sim_told = stderr;
		first = 2;
	}
	for (int i = first; i < argc; i++) {
		FILE *f = fopen(argv[i], "rb");
		if (!f) {
			perror(argv[i]);
			return 2;
		}
		static uint8_t buf[1 << 20];
		size_t len = fread(buf, 1, sizeof buf, f);
		bool err = ferror(f) || !feof(f);
		fclose(f);
		if (err) {
			fprintf(stderr, "%s: unreadable or over 1 MiB\n", argv[i]);
			return 2;
		}
		fprintf(stderr, "fuzz_draw_regress: %s\n", argv[i]);
		LLVMFuzzerTestOneInput(buf, len);
		n++;
	}
	printf("fuzz_draw_regress: %d inputs passed; the ways they take:", n);
	for (int w = 0; w < WAY_COUNT; w++)
		if (taken[w])
			printf(" %s", name[w]);
	printf("; not taken:");
	bool all = true;
	for (int w = 0; w < WAY_COUNT; w++)
		if (!taken[w]) {
			printf(" %s", name[w]);
			all = false;
		}
	printf(all ? " none\n" : "\n");
	return 0;
}
#endif
