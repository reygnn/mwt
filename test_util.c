/* test_util.c - util.c, the small pieces of mwt.c without Wayland: make check */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "util.h"
#include "vt.h"

static int failures, checks;

/* setlocale that cannot set C.UTF-8, when asked: glibc has it built in */
char *__real_setlocale(int cat, const char *name);
static bool no_c_utf8;
char *__wrap_setlocale(int cat, const char *name)
{
	return no_c_utf8 && name && !strcmp(name, "C.UTF-8") ? NULL : __real_setlocale(cat, name);
}

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int geom(const char *s, int *c, int *r)
{
	*c = *r = -7;
	return parse_geometry(s, 1000, 500, c, r);
}

/* UTIL1 */
static void test_geometry(void)
{
	int c, r;
	CHECK(geom("80x24", &c, &r) == GEOM_OK && c == 80 && r == 24);
	CHECK(geom("1x1", &c, &r) == GEOM_OK && c == 1 && r == 1);
	CHECK(geom("1000x500", &c, &r) == GEOM_OK && c == 1000 && r == 500);
	/* as strtol reads it */
	CHECK(geom("+80x+24", &c, &r) == GEOM_OK && c == 80 && r == 24);
	CHECK(geom(" 80x 24", &c, &r) == GEOM_OK && c == 80 && r == 24);
	CHECK(geom("080x024", &c, &r) == GEOM_OK && c == 80 && r == 24);
	/* out of range: nothing set */
	CHECK(geom("0x24", &c, &r) == GEOM_RANGE && c == -7 && r == -7);
	CHECK(geom("80x0", &c, &r) == GEOM_RANGE && c == -7);
	CHECK(geom("-80x24", &c, &r) == GEOM_RANGE);
	CHECK(geom("1001x24", &c, &r) == GEOM_RANGE);
	CHECK(geom("80x501", &c, &r) == GEOM_RANGE);
	CHECK(geom("99999999999999999999x1", &c, &r) == GEOM_SYNTAX); /* ERANGE */
	CHECK(geom("99999999999x1", &c, &r) == GEOM_RANGE);
	CHECK(geom("4294967377x24", &c, &r) == GEOM_RANGE); /* not 81 as an int */
	/* not COLSxROWS */
	static const char *bad[] = {
		"", "x", "80", "80x", "x24", "80X24", "80*24", "80x24 ", "80x24x1", "80 x24",
		"0x80x24", "abc", "80xabc", "80.5x24", "8e1x24", "80x24\n",
	};
	for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		checks++;
		if (geom(bad[i], &c, &r) != GEOM_SYNTAX || c != -7 || r != -7) {
			failures++;
			fprintf(stderr, "FAIL: \"%s\" taken as geometry\n", bad[i]);
		}
	}
}

/* whether fd is open on /dev/null */
static bool devnull(int fd)
{
	struct stat a, b;
	return fstat(fd, &a) == 0 && stat("/dev/null", &b) == 0 && a.st_rdev == b.st_rdev &&
	       S_ISCHR(a.st_mode);
}

/* UTIL9 */
static void test_clip(void)
{
	CHECK(utf8_clip("", 4) == 0);
	CHECK(utf8_clip("abc", 4) == 3);
	CHECK(utf8_clip("abcd", 4) == 4);
	CHECK(utf8_clip("abcde", 4) == 4);
	/* ä is two bytes: not cut in half */
	CHECK(utf8_clip("ab\xc3\xa4", 3) == 2);
	CHECK(utf8_clip("ab\xc3\xa4", 4) == 4);
	/* a four byte emoji at the end, cut anywhere inside */
	CHECK(utf8_clip("a\xf0\x9f\x99\x82", 2) == 1);
	CHECK(utf8_clip("a\xf0\x9f\x99\x82", 4) == 1);
	CHECK(utf8_clip("a\xf0\x9f\x99\x82", 5) == 5);
	CHECK(utf8_clip("a\xf0\x9f\x99\x82" "b", 5) == 5);
	/* invalid bytes are no sequence to keep whole: cut where it falls */
	CHECK(utf8_clip("\xff\xff\xff", 2) == 2);
	/* only continuation bytes: nothing left */
	CHECK(utf8_clip("\x80\x80\x80", 2) == 0);
	/* a long one reads no further than max + 1 */
	static char big[70000];
	memset(big, 'x', sizeof big - 1);
	CHECK(utf8_clip(big, 1023) == 1023);
}

/* UTIL3 */
static void test_snap(void)
{
	int w, h;
	/* 80x24 cells of 9x18, padding 2: 724x436 */
	snap_size(80, 24, 9, 18, 2, &w, &h);
	CHECK(w == 724 && h == 436);
	snap_size(1, 1, 17, 35, 4, &w, &h);
	CHECK(w == 25 && h == 43);
	/* the largest grid at a large cell: no overflow on the way */
	snap_size(4096, 2048, 100000, 100000, 4, &w, &h);
	CHECK(w == 409600008 && h == 204800008);
}

/* UTIL7 */
static void test_pool(void)
{
	CHECK(pool_rows(1920, 1080, 1) == 1080);
	CHECK(pool_rows(1920, 1080, 2) == 2160);
	/* 2 GiB, a byte less: the last picture that fits, and no room beside it */
	CHECK(pool_rows(1, INT32_MAX / 4, 1) == INT32_MAX / 4);
	CHECK(pool_rows(1, INT32_MAX / 4, 2) == INT32_MAX / 4);
	CHECK(pool_rows(INT32_MAX / 4, 1, 2) == 1);
	CHECK(pool_rows(1, INT32_MAX / 4 + 1, 1) == 0);
	CHECK(pool_rows(INT32_MAX / 4 + 1, 1, 1) == 0);
	/* one picture of 1.3 GiB: the rows 2 GiB hold, not two of it */
	CHECK(pool_rows(16384, 20000, 2) == 32767);
	CHECK(pool_rows(16384, 20000, 1) == 20000);
	CHECK(pool_rows(INT_MAX, INT_MAX, 2) == 0); /* no overflow on the way */
	CHECK(pool_rows(0, 100, 2) == 0 && pool_rows(100, 0, 2) == 0);
	CHECK(pool_rows(-1, 100, 2) == 0 && pool_rows(100, -1, 2) == 0);
}

/* A picture kept as mwt.c keeps it, in a pool whose rows each say which row of
 * all that scrolled by they show: after any scrolls the picture lies in the
 * pool and shows the last h, and nothing was copied while there was room
 * (UTIL8). */
static void test_scroll(void)
{
	bool copy;
	CHECK(scroll_start(0, 19, 100, 200, &copy) == 19 && !copy);
	CHECK(scroll_start(81, 19, 100, 200, &copy) == 100 && !copy); /* to the last row */
	CHECK(scroll_start(82, 19, 100, 200, &copy) == 0 && copy);
	CHECK(scroll_start(0, 1, 100, 100, &copy) == 0 && copy); /* no room: each time */

	unsigned seed = 1;
	int bad = 0, copies = 0;
	for (int run = 0; run < 300; run++) {
		seed = seed * 1103515245 + 12345;
		int h = 2 + (int)(seed >> 16) % 40;
		seed = seed * 1103515245 + 12345;
		int pool_h = h + (int)(seed >> 16) % (3 * h), off = 0, top = 0;
		int pool[4 * 42];
		memset(pool, -1, sizeof pool);
		for (int y = 0; y < h; y++)
			pool[y] = y;
		for (int i = 0; i < 100; i++) {
			seed = seed * 1103515245 + 12345;
			int px = 1 + (int)(seed >> 16) % (h - 1);
			int to = scroll_start(off, px, h, pool_h, &copy);
			if (to < 0 || to + h > pool_h || copy != (off + px + h > pool_h)) {
				bad++;
				break;
			}
			if (copy)
				memmove(pool + to, pool + off + px, (size_t)(h - px) * sizeof *pool);
			copies += copy;
			off = to;
			top += px;
			for (int y = h - px; y < h; y++)
				pool[off + y] = top + y;
			for (int y = 0; y < h; y++)
				bad += pool[off + y] != top + y;
		}
	}
	CHECK(bad == 0);
	CHECK(copies > 0);
}

/* UTIL4 */
static void test_bounds(void)
{
	int c = 400, r = 200;
	/* 1000x700, padding 2, cells 9x18: 110 by 38 */
	fit_bounds(&c, &r, 1000, 700, 2, 9, 18);
	CHECK(c == 110 && r == 38);
	/* what fits stays */
	c = 80, r = 24;
	fit_bounds(&c, &r, 1000, 700, 2, 9, 18);
	CHECK(c == 80 && r == 24);
	/* no bounds */
	c = 400, r = 200;
	fit_bounds(&c, &r, 0, 0, 2, 9, 18);
	CHECK(c == 400 && r == 200);
	/* the padding counts: 720 - 4 holds 39 rows of 18, not 40 */
	c = 400, r = 200;
	fit_bounds(&c, &r, 0, 720, 2, 9, 18);
	CHECK(c == 400 && r == 39);
	/* only one side bounded */
	c = 400, r = 200;
	fit_bounds(&c, &r, 1000, 0, 2, 9, 18);
	CHECK(c == 110 && r == 200);
	/* bounds a compositor should not send: no overflow */
	c = 80, r = 24;
	fit_bounds(&c, &r, 2147483647, 2147483647, 2, 1, 1);
	CHECK(c == 80 && r == 24);
	/* smaller than a cell: one */
	c = 80, r = 24;
	fit_bounds(&c, &r, 3, 3, 2, 9, 18);
	CHECK(c == 1 && r == 1);
}

/* UTIL22: cells of 9x18, padding 2 */
static void test_grid(void)
{
	static const struct { int w, h, cols, rows; } cases[] = {
		{ 724, 436, 80, 24 }, /* 80x24 cells and the padding */
		{ 723, 435, 79, 23 }, /* a pixel less */
		{ 725, 437, 80, 24 }, /* a pixel more, up to a cell */
		{ 732, 453, 80, 24 },
		{ 733, 454, 81, 25 },
		{ 22, 40, 2, 2 },
		{ 21, 39, 1, 1 },     /* one cell */
		{ 12, 21, 1, 1 },     /* less than one, and less than the padding */
		{ 3, 3, 1, 1 },
		{ 0, 0, 1, 1 },
		{ 4 + 999 * 9, 4 + 499 * 18, 999, 499 }, /* up to the most, 1000x500 here */
		{ 4 + 1000 * 9, 4 + 500 * 18, 1000, 500 },
		{ 4 + 1001 * 9, 4 + 501 * 18, 1000, 500 },
		{ INT_MAX, INT_MAX, 1000, 500 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		int c = -7, r = -7;
		grid_size(cases[i].w, cases[i].h, 2, 9, 18, 1000, 500, &c, &r);
		checks++;
		if (c != cases[i].cols || r != cases[i].rows) {
			failures++;
			fprintf(stderr, "test_util.c:%d: FAIL: %dx%d gives %dx%d\n", __LINE__,
				cases[i].w, cases[i].h, c, r);
		}
	}
}

/* UTIL23: cells of 9x18, padding 2 */
static void test_window_size(void)
{
	static const struct { const char *what; struct size_asked a; int had_w, had_h, w, h; } cases[] = {
		{ "given", { .w = 800, .h = 600 }, 810, 610, 800, 600 },
		{ "given, on a grid", { .w = 800, .h = 600, .on_grid = true }, 810, 610, 800, 600 },
		{ "given, the first", { .w = 800, .h = 600, .first = true, .cols = 80, .rows = 24,
			.bounds_w = 500, .bounds_h = 300 }, 0, 0, 800, 600 },
		{ "a pixel given", { .w = 1, .h = 1 }, 810, 610, 1, 1 },
		{ "the first", { .first = true, .cols = 80, .rows = 24 }, 0, 0, 724, 436 },
		{ "the first, no height", { .w = 800, .first = true, .cols = 80, .rows = 24 }, 0, 0, 724, 436 },
		{ "the first, no width", { .h = 600, .first = true, .cols = 80, .rows = 24 }, 0, 0, 724, 436 },
		{ "the first, bounds", { .first = true, .cols = 80, .rows = 24, .bounds_w = 500,
			.bounds_h = 300 }, 0, 0, 499, 292 },
		{ "the first, one bound", { .first = true, .cols = 80, .rows = 24, .bounds_w = 500 },
			0, 0, 499, 436 },
		{ "the first, on a grid", { .first = true, .cols = 80, .rows = 24, .on_grid = true },
			0, 0, 724, 436 },
		{ "none", { .cols = 80, .rows = 24 }, 810, 610, 810, 610 },
		{ "none, no height", { .w = 800, .cols = 80, .rows = 24 }, 810, 610, 810, 610 },
		{ "none, no width", { .h = 600, .cols = 80, .rows = 24 }, 810, 610, 810, 610 },
		{ "less than none", { .w = -1, .h = -1, .cols = 80, .rows = 24 }, 810, 610, 810, 610 },
		/* the bounds are for the first alone */
		{ "none, bounds", { .bounds_w = 500, .bounds_h = 300 }, 810, 610, 810, 610 },
		{ "none, on a grid", { .cols = 80, .rows = 24, .on_grid = true }, 810, 610, 805, 598 },
		{ "none, on its cells", { .on_grid = true }, 805, 598, 805, 598 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		int w = cases[i].had_w, h = cases[i].had_h;
		window_size(&cases[i].a, 2, 9, 18, &w, &h);
		checks++;
		if (w != cases[i].w || h != cases[i].h) {
			failures++;
			fprintf(stderr, "test_util.c:%d: FAIL: %s: %dx%d\n", __LINE__,
				cases[i].what, w, h);
		}
	}
}

/* UTIL24: steps of 2 from 4 to 96, started at 11; sizes a double holds */
static void test_zoom(void)
{
	static const struct { double pt; int delta; double to; } cases[] = {
		{ 11, 1, 13 }, { 11, -1, 9 }, { 11, 2, 15 },
		{ 93, 1, 95 }, { 94, 1, 96 }, { 94.5, 1, 94.5 }, { 96, 1, 96 }, /* the most */
		{ 7, -1, 5 }, { 6, -1, 4 }, { 5.5, -1, 5.5 }, { 4, -1, 4 },     /* the least */
		{ 120, -1, 118 }, { 120, 1, 120 }, /* beyond them: toward them alone */
		{ 1, 1, 3 }, { 1, -1, 1 },
		{ 95, 0, 11 }, { 11, 0, 11 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		double to = zoom_size(cases[i].pt, 11, cases[i].delta, 2, 4, 96);
		checks++;
		if (to != cases[i].to) {
			failures++;
			fprintf(stderr, "test_util.c:%d: FAIL: %g by %d is %g\n", __LINE__,
				cases[i].pt, cases[i].delta, to);
		}
	}
	/* back to a start that lies beyond them */
	CHECK(zoom_size(50, 120, 0, 2, 4, 96) == 120 && zoom_size(50, 1, 0, 2, 4, 96) == 1);
}

/* an empty file and the directories it lies in, below the one we are in */
static void put_file(const char *path)
{
	char p[256];
	snprintf(p, sizeof p, "%s", path);
	for (char *s = p; (s = strchr(s, '/')); *s++ = '/') {
		*s = 0;
		mkdir(p, 0700);
	}
	int fd = open(p, O_WRONLY | O_CREAT, 0600);
	CHECK(fd >= 0);
	close(fd);
}

static void set(const char *name, const char *value)
{
	if (value)
		setenv(name, value, 1);
	else
		unsetenv(name);
}

/* UTIL25, in a child, in a directory of its own: "letter" and "hex" have the
 * entry, "home" in its .terminfo, "none" does not */
static void test_terminfo(void)
{
	static const char *const none[] = { NULL };
	static const char *const sys[] = { "none", "letter", NULL };
	static const struct { const char *ti, *home, *dirs; const char *const *sys; bool has; } cases[] = {
		{ NULL, NULL, NULL, none, false },
		{ "none", "none", "none", none, false },
		{ "letter", NULL, NULL, none, true },
		{ "hex", NULL, NULL, none, true },
		{ NULL, "home", NULL, none, true },
		{ NULL, "letter", NULL, none, false }, /* not in HOME itself */
		{ NULL, NULL, "letter", none, true },
		{ NULL, NULL, "none:letter", none, true },
		{ NULL, NULL, "letter:none", none, true },
		{ NULL, NULL, "none:none:hex:none", none, true },
		{ NULL, NULL, "none:letternone", none, false },
		{ NULL, NULL, "", none, false },
		{ NULL, NULL, "::", none, false },
		{ NULL, NULL, ":letter", none, true }, /* behind an empty one */
		{ NULL, NULL, NULL, sys, true },
		{ "none", "none", "none:", sys, true },
	};
	fflush(stdout);
	fflush(stderr);
	pid_t pid = fork();
	if (pid == 0) {
		const char *t = getenv("TMPDIR");
		char dir[256];
		failures = 0;
		snprintf(dir, sizeof dir, "%s/test_util.XXXXXX", t && *t ? t : "/tmp");
		if (!mkdtemp(dir) || chdir(dir) < 0)
			_exit(2);
		put_file("letter/m/mwt-here");
		put_file("hex/6d/mwt-here");
		put_file("home/.terminfo/m/mwt-here");
		for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
			set("TERMINFO", cases[i].ti);
			set("HOME", cases[i].home);
			set("TERMINFO_DIRS", cases[i].dirs);
			if (has_terminfo("mwt-here", cases[i].sys) != cases[i].has) {
				failures++;
				fprintf(stderr, "test_util.c:%d: FAIL: case %zu\n", __LINE__, i);
			}
			CHECK(!has_terminfo("mwt-gone", cases[i].sys));
		}
		/* a directory as long as a path can be, and longer: passed over */
		set("TERMINFO", NULL);
		set("HOME", NULL);
		for (int n = 4095; n <= 4097; n++) {
			static char dirs[5000];
			memset(dirs, 'x', (size_t)n);
			strcpy(dirs + n, ":letter");
			set("TERMINFO_DIRS", dirs);
			CHECK(has_terminfo("mwt-here", none));
		}
		static const char *const made[] = {
			"letter/m/mwt-here", "letter/m", "letter", "hex/6d/mwt-here", "hex/6d", "hex",
			"home/.terminfo/m/mwt-here", "home/.terminfo/m", "home/.terminfo", "home",
		};
		for (size_t i = 0; i < sizeof made / sizeof *made; i++)
			remove(made[i]);
		CHECK(rmdir(dir) == 0);
		_exit(failures != 0);
	}
	int st = 0;
	CHECK(pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

/* in a child, with some of 0 to 2 closed: those come back on /dev/null, the
 * rest stays, and what is opened next is 3 (UTIL10) */
static void test_stdio(void)
{
	static const int closed[] = { 1, 2, 4, 5, 7 }; /* bit i: fd i is closed */
	for (size_t k = 0; k < sizeof closed / sizeof closed[0]; k++) {
		fflush(stdout);
		fflush(stderr);
		pid_t pid = fork();
		if (pid == 0) {
			/* stderr kept, for what fails, out of the way: 3 is free */
			int keep = fcntl(2, F_DUPFD, 10), p[2];
			close(3);
			struct stat was[3];
			for (int fd = 0; fd < 3; fd++)
				fstat(fd, &was[fd]);
			for (int fd = 0; fd < 3; fd++)
				if (closed[k] >> fd & 1)
					close(fd);
			int bad = !stdio_fill();
			for (int fd = 0; fd < 3; fd++) {
				struct stat now;
				char c;
				if (closed[k] >> fd & 1)
					bad += !devnull(fd) || write(fd, "x", 1) != 1 || read(fd, &c, 1) != 0;
				else
					bad += fstat(fd, &now) != 0 || now.st_ino != was[fd].st_ino ||
					       now.st_dev != was[fd].st_dev;
			}
			bad += pipe(p) != 0 || p[0] != 3 || p[1] < 3;
			if (bad)
				dprintf(keep, "test_util: stdio with mask %d: %d wrong\n", closed[k], bad);
			_exit(bad != 0);
		}
		int st = 0;
		CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	}
	CHECK(stdio_fill()); /* nothing closed: nothing to do */
}

/* UTIL11: both names leave the environment, each alone too */
static void test_token(void)
{
	setenv("XDG_ACTIVATION_TOKEN", "abc", 1);
	setenv("DESKTOP_STARTUP_ID", "def", 1);
	start_token_drop();
	CHECK(!getenv("XDG_ACTIVATION_TOKEN") && !getenv("DESKTOP_STARTUP_ID"));
	setenv("DESKTOP_STARTUP_ID", "def", 1);
	start_token_drop();
	CHECK(!getenv("DESKTOP_STARTUP_ID"));
	start_token_drop(); /* neither set: nothing to do */
	CHECK(!getenv("XDG_ACTIVATION_TOKEN") && !getenv("DESKTOP_STARTUP_ID"));
}

/* The pixel rows a scroll moves, and only where the grid lies in the buffer
 * (UTIL5) */
static void test_shift_span(void)
{
	int y0, y1, px;
	CHECK(shift_span(4, 20, 0, 23, 1, 488, &y0, &y1, &px) && y0 == 4 && y1 == 484 && px == 20);
	CHECK(shift_span(4, 20, 5, 9, 3, 488, &y0, &y1, &px) && y0 == 104 && y1 == 204 && px == 60);
	CHECK(shift_span(4, 20, 0, 23, 1, 484, &y0, &y1, &px));
	/* the old grid of a window that shrank, the resize out of memory */
	CHECK(!shift_span(4, 20, 0, 23, 1, 483, &y0, &y1, &px));
	CHECK(!shift_span(4, 20, 0, 23, 1, 150, &y0, &y1, &px));
}

/* Which scrolls move the whole picture: the grid, a region above a status line
 * or two that keeps five times as many rows as are outside it; not a page down,
 * which keeps two (UTIL6) */
static void test_move_whole(void)
{
	CHECK(move_whole(55, 0, 54, 1));
	CHECK(move_whole(55, 0, 54, 54)); /* the grid: nothing outside to draw */
	CHECK(move_whole(55, 0, 52, 1)); /* emacs: mode line and echo area below */
	CHECK(move_whole(55, 0, 52, 43)); /* keeps 10, five times the 2 */
	CHECK(!move_whole(55, 0, 52, 44));
	CHECK(!move_whole(55, 0, 52, 51)); /* a page down */
	CHECK(move_whole(24, 1, 22, 1));
	/* rows above count as outside, and not as kept: at the edge of the rule */
	CHECK(move_whole(30, 2, 29, 13));  /* 2 outside, 15 kept */
	CHECK(!move_whole(30, 2, 29, 19)); /* 2 outside, 9 kept */
	CHECK(!move_whole(30, 5, 29, 1));  /* 5 outside, 24 kept */
	CHECK(move_whole(30, 4, 29, 6));   /* 4 outside, 20 kept */
	CHECK(move_whole(48, 0, 41, 1));  /* 6 of 48 outside, 41 kept */
	CHECK(!move_whole(24, 0, 17, 1)); /* 6 outside, 17 kept: fewer than 30 */
	CHECK(!move_whole(56, 0, 41, 1)); /* 14 of 56 outside, and 41 kept */
	CHECK(!move_whole(24, 4, 17, 1));
}

/* UTIL16: C.UTF-8 where the environment's locale is not UTF-8, and false
 * where that cannot be set; LC_CTYPE alone, the other categories stay C */
static void test_locale(void)
{
	const char *keep = getenv("LC_ALL");
	char *was = keep ? strdup(keep) : NULL;
	setenv("LC_ALL", "C", 1);
	CHECK(utf8_locale());
	CHECK(!strcmp(nl_langinfo(CODESET), "UTF-8"));
	no_c_utf8 = true;
	CHECK(!utf8_locale());
	setenv("LC_ALL", "C.UTF-8", 1);
	CHECK(utf8_locale()); /* the environment's own is UTF-8 */
	CHECK(!strcmp(setlocale(LC_CTYPE, NULL), "C.UTF-8"));
	CHECK(!strcmp(setlocale(LC_NUMERIC, NULL), "C"));
	CHECK(!strcmp(setlocale(LC_MESSAGES, NULL), "C"));
	no_c_utf8 = false;
	if (was)
		setenv("LC_ALL", was, 1);
	else
		unsetenv("LC_ALL");
	free(was);
	__real_setlocale(LC_ALL, "C");
}

/* UTIL16: in a locale with a decimal comma the point stays what strtod()
 * reads, and so fontconfig in "size=14.5". The locale is made here, as
 * test_dec_graphic_wide() makes its own, from the source i18n alone: its
 * LC_CTYPE and an LC_NUMERIC with the comma, and the environment names it
 * for those two. In a child, for LOCPATH. */
static void test_locale_comma(void)
{
	char dir[] = "/tmp/test_util.XXXXXX", cmd[512];
	CHECK(mkdtemp(dir));
	snprintf(cmd, sizeof cmd, "cd '%s' && printf 'LC_CTYPE\\ncopy \"i18n\"\\nEND LC_CTYPE\\n"
		 "LC_NUMERIC\\ndecimal_point \",\"\\nthousands_sep \".\"\\ngrouping 3;3\\nEND LC_NUMERIC\\n' "
		 ">src && localedef -c -f UTF-8 -i ./src ./comma.UTF-8 >/dev/null 2>&1", dir);
	(void)!system(cmd);
	pid_t pid = fork();
	if (pid == 0) {
		extern char **environ;
		static char *none[] = { NULL };
		char *end;
		environ = none; /* no LANG or LC_ of the caller's: the rest is C */
		setenv("LOCPATH", dir, 1);
		setenv("LC_CTYPE", "comma.UTF-8", 1);
		setenv("LC_NUMERIC", "comma.UTF-8", 1);
		failures = 0;
		/* the locale is what the test takes it for: all of it reads 14 */
		CHECK(__real_setlocale(LC_ALL, "") && strtod("14.5", &end) == 14 && *end == '.');
		__real_setlocale(LC_ALL, "C");
		CHECK(utf8_locale());
		CHECK(!strcmp(setlocale(LC_CTYPE, NULL), "comma.UTF-8"));
		CHECK(strtod("14.5", &end) == 14.5 && !*end);
		_exit(failures != 0);
	}
	int st = 0;
	CHECK(pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	snprintf(cmd, sizeof cmd, "rm -r '%s'", dir);
	(void)!system(cmd);
}

/* UTIL17 */
static void test_app_id(void)
{
	CHECK(app_id_ok("mwt"));
	CHECK(app_id_ok("org.example.Term-2"));
	CHECK(!app_id_ok("my app"));
	CHECK(!app_id_ok("my\tapp"));
	CHECK(!app_id_ok(" "));
	CHECK(!app_id_ok("a:b"));
	CHECK(!app_id_ok("a\nb"));
	CHECK(!app_id_ok("a\x7f"));
	CHECK(app_id_ok("a*b.c")); /* no blank, colon or control */
	CHECK(app_id_ok("\xc3\xa4"));
}

/* UTIL18 */
static void test_pointer_size(void)
{
	static const struct { const char *in; int want; } cases[] = {
		{ NULL, 24 }, { "", 24 }, { "32", 32 }, { "1", 1 }, { "256", 256 },
		{ "257", 256 }, { "99999999999999999999999", 256 }, { "0", 24 }, { "-5", 24 },
		{ "32px", 24 }, { "x", 24 }, { " 48", 48 }, { "+48", 48 }, { "48 ", 24 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++)
		CHECK(pointer_size(cases[i].in) == cases[i].want);
}

/* UTIL19 */
static void test_frame_buffer(void)
{
	static const struct {
		int last; bool busy0, busy1, sized0, sized1, acked; int want;
	} cases[] = {
		/* the one shown last, let go of */
		{ 0, false, false, true, true, false, 0 },
		{ 1, false, false, true, true, false, 1 },
		{ 1, false, false, false, false, true, 1 },
		/* held: the free one */
		{ 0, true, false, true, true, false, 1 },
		{ 1, false, true, true, true, true, 0 },
		/* none shown yet: the first free one */
		{ -1, false, false, false, false, false, 0 },
		{ -1, true, false, false, false, false, 1 },
		{ -1, true, true, false, false, true, -1 },
		/* both held, a configure answered: the one not shown, of another size */
		{ 0, true, true, true, false, true, 1 },
		{ 1, true, true, false, true, true, 0 },
		/* not where it has the new size already, nor without a configure */
		{ 0, true, true, false, true, true, -1 },
		{ 0, true, true, true, false, false, -1 },
		{ 1, true, true, false, false, false, -1 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		bool busy[2] = { cases[i].busy0, cases[i].busy1 };
		bool sized[2] = { cases[i].sized0, cases[i].sized1 };
		CHECK(frame_buffer(cases[i].last, busy, sized, cases[i].acked) == cases[i].want);
	}
}

/* UTIL20: a set, output while it holds, a set again, a reset, a set anew */
static void test_sync_timer(void)
{
	unsigned armed = 0;
	CHECK(sync_timer(false, 0, &armed) == SYNC_OFF);
	CHECK(sync_timer(true, 1, &armed) == SYNC_ARM && armed == 1);
	CHECK(sync_timer(true, 1, &armed) == SYNC_KEEP && armed == 1);
	CHECK(sync_timer(false, 1, &armed) == SYNC_OFF);
	/* reset and set again within one read: its time starts anew */
	CHECK(sync_timer(true, 2, &armed) == SYNC_ARM && armed == 2);
	/* reset by the timer or a resize, then output without a set */
	CHECK(sync_timer(false, 2, &armed) == SYNC_OFF && armed == 2);
	CHECK(sync_timer(true, 3, &armed) == SYNC_ARM && armed == 3);
}

/* UTIL21: a newer whole picture is a set and a reset after it */
static void test_sync_newer(void)
{
#define NEWER(lit) sync_newer(lit, sizeof lit - 1)
	CHECK(!NEWER(""));
	CHECK(NEWER("\033[?2026hx\033[?2026l"));
	CHECK(NEWER("y\033[?2026l\033[?2026hx\033[?2026lz"));
	/* a reset with no set before it ends nothing: twice, or before a set */
	CHECK(!NEWER("\033[?2026l"));
	CHECK(!NEWER("\033[?2026l\033[?2026h"));
	CHECK(!NEWER("\033[?2026l\033[?2026hx"));
	/* a set at the very end, a reset at the very end */
	CHECK(!NEWER("x\033[?2026h"));
	CHECK(NEWER("\033[?2026h\033[?2026l"));
	/* split, or among other parameters: not seen, so drawn */
	CHECK(!NEWER("\033[?2026hx\033[?2026"));
	CHECK(!NEWER("\033[?25;2026hx\033[?2026l"));
	/* a RIS between resets 2026: the reset after it ends nothing, also
	 * where the rest ends held; a set after the RIS starts one anew */
	CHECK(!NEWER("\033[?2026h\033c\033[?2026l"));
	CHECK(!NEWER("\033[?2026hx\033cy\033[?2026l\033[?2026hz"));
	CHECK(NEWER("\033[?2026h\033c\033[?2026hx\033[?2026l"));
	CHECK(NEWER("\033[?2026hx\033[?2026l\033c"));
	/* a RIS with C0 controls or DEL between ESC and c, as the VT core
	 * takes one; CAN and SUB end the ESC, and there is no RIS */
	CHECK(!NEWER("\033[?2026h\033\0c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\nc\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\177c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\a\177\r\033c\033[?2026l"));
	CHECK(NEWER("\033[?2026h\033\030c\033[?2026l"));
	CHECK(NEWER("\033[?2026h\033\032c\033[?2026l"));
	CHECK(NEWER("\033[?2026h\033 c\033[?2026l"));
	CHECK(!NEWER("\033[?2026h\033\033\033c\033[?2026l"));
#undef NEWER
	/* a run of ESC is gone through once, not once from each: over a second
	 * for a full read else */
	static char run[65536];
	memset(run, 033, sizeof run);
	memcpy(run, "\033[?2026h", 8);
	memcpy(run + sizeof run - 8, "\033[?2026l", 8);
	clock_t t0 = clock();
	CHECK(sync_newer(run, sizeof run));
	CHECK(clock() - t0 < CLOCKS_PER_SEC / 4);
}

/* UTIL21 against the VT core: where sync_newer() sees a newer whole picture,
 * the core stops at a reset in what follows, so none is drawn less; in random
 * rests of pieces with C0 controls and DEL all through the sequences */
static void test_sync_newer_core(void)
{
#define P(lit) { lit, sizeof lit - 1 }
	static const struct { const char *s; size_t n; } piece[] = {
		/* a set and a reset thrice as often as the rest */
		P("\033[?2026h"), P("\033[?2026l"), P("\033[?2026h"), P("\033[?2026l"),
		P("\033[?2026h"), P("\033[?2026l"), P("\033c"), P("x"), P("\r\n"), P("\033"),
		P("\033\0c"), P("\033\nc"), P("\033\177c"), P("\033\030c"), P("\033\032c"),
		P("\033 c"), P("\033[?20\00026h"), P("\033[?2026\177l"), P("\033[?20\n26l"),
		P("\033[?25;2026l"), P("\033[?2026;25h"), P("\033["), P("\033[?"), P("\033]0;t"),
		P("\033Px"), P("\a"), P("\030"), P("\032"), P("\0"), P("\177"), P("\033\\"),
		P("\303\244"), P("\303"),
	};
#undef P
	unsigned long long r = 88172645463325252ULL;
	long newer = 0, more = 0, less = 0;
	for (int round = 0; round < 40000; round++) {
		char buf[512];
		size_t n = 0;
		r ^= r << 13, r ^= r >> 7, r ^= r << 17;
		for (int k = (int)(r % 12) + 1; k > 0; k--) {
			r ^= r << 13, r ^= r >> 7, r ^= r << 17;
			size_t i = r % (sizeof piece / sizeof *piece);
			memcpy(buf + n, piece[i].s, piece[i].n);
			n += piece[i].n;
		}
		struct vt *vt = vt_new(10, 3, 0, NULL);
		vt_set_sync_stop(vt, true);
		bool stopped = false;
		for (size_t at = 0; at < n && !stopped;) {
			at += vt_write(vt, buf + at, n - at);
			stopped = vt_sync_stopped(vt);
		}
		vt_free(vt);
		bool seen = sync_newer(buf, n);
		newer += seen;
		less += seen && !stopped;
		more += stopped && !seen;
	}
	if (less)
		fprintf(stderr, "sync_newer: %ld of %ld newer pictures the core does not end\n", less, newer);
	CHECK(!less);
	/* and the rests had what the rule is about */
	CHECK(newer > 1000 && more > 1000);
}

int main(void)
{
	test_geometry();
	test_clip();
	test_bounds();
	test_grid();
	test_snap();
	test_window_size();
	test_zoom();
	test_terminfo();
	test_pool();
	test_scroll();
	test_stdio();
	test_token();
	test_shift_span();
	test_locale();
	test_locale_comma();
	test_app_id();
	test_pointer_size();
	test_move_whole();
	test_frame_buffer();
	test_sync_timer();
	test_sync_newer();
	test_sync_newer_core();
	printf("test_util: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
