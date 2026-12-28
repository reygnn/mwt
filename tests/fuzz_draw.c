/* fuzz_draw.c - coverage-guided fuzzing of the drawing with libFuzzer: frame.c and
 * draw.c over the VT core and the selection, in the window of tests/drawsim.h.
 *
 * The bytes are a scene (sim_scene()): seven for the cells, the padding, the
 * history, the window and the room of a picture's pool, then commands, a
 * byte each with its arguments: output, as bytes or one of the pieces kept
 * there; a frame, and which pictures the compositor lets go of after it; a
 * picture let go of later; a configure, with the grid following at once or
 * at a command of its own; other cells; the selection pressed, dragged, let
 * go, extended, all of it; the view scrolled; the focus; a scroll callback
 * that says no; and what else comes to a window: a turn of the loop, the frame
 * callback, 2026 set, reset and timed out, no memory for a picture or a
 * callback, a timer that cannot be set. Only what a compositor can do: a size
 * comes with a configure, and the grid and the cells change as in mwt.c's
 * update_grid() and zoom(). Windows, cells and pools are small, so that a
 * pool's end and a grid larger than its picture come often.
 *
 * After each frame the picture, and what a compositor shows that took only
 * the damage told from where the picture starts in its pool, are compared
 * with a full redraw (RULES.md DRAW1, DRAW2). A difference is a finding, said
 * with its frame and its pixel, and so is a frame that goes out when it may not,
 * or none where one is due (FRAME1 to FRAME7, MWT4). Sanitizers catch the rest
 * (DRAW7).
 *
 *   make fuzz FUZZ=draw           ten minutes, corpus in tests/fuzz/draw
 *   ./fuzz_draw tests/fuzz/draw/crash-…   replay one finding (needs clang)
 *
 * Built with -DFUZZ_STANDALONE it needs no clang: `make check` runs it over
 * tests/fuzz-draw-regress, and says which ways a frame comes to its picture
 * (enum way) those scenes take. With -v before the files it says each command
 * of a scene as it plays it. How to keep a finding is in tests/fuzz_vt.c.
 *
 * The first scenes there play what test_draw.c and tests/redraw.py do, at
 * this harness's sizes, and take every way between them. They depend on how
 * sim_scene() reads its bytes: change the header or a command, and they may
 * no longer mean what they meant.
 *
 * The scenes named planted-… are what this harness found, from no corpus and
 * each in under a minute, with one bug put into draw.c: buffers_differ_rows()
 * not called, shown_shift() not called, the move of the frame before
 * (lag_px) not caught up, the condition in drawn_anew() turned around, a
 * damage rectangle a pixel row too small. The planted-frame-… are the same for
 * frame_draw() and frame_output(): the commit alone for a configure ends the wait
 * for the callback, or is not made; other cells do not end 2026; a configure is
 * forgotten where there is no buffer; a callback there was no memory for is
 * waited for; 2026 stays without a timer. A harness that does not find
 * these lacks a command or has its sizes wrong. */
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
	setlocale(LC_CTYPE, "C.UTF-8"); /* as mwt (UTIL16) */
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
/* Each file once through LLVMFuzzerTestOneInput: a failed check aborts, and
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
