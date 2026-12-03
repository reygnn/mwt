/* test_util.c - the -g argument, the context menu's keys and the standard
 * fds: make check */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <libintl.h>
#include <limits.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "util.h"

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

/* UTIL2 */
static void test_menu(void)
{
	enum { ALL = 7 };
	/* Down from none is the first, Up from none the last */
	CHECK(menu_next(-1, 3, 1, ALL) == 0);
	CHECK(menu_next(-1, 3, -1, ALL) == 2);
	/* on and round the end */
	CHECK(menu_next(0, 3, 1, ALL) == 1);
	CHECK(menu_next(2, 3, 1, ALL) == 0);
	CHECK(menu_next(0, 3, -1, ALL) == 2);
	CHECK(menu_next(1, 3, -1, ALL) == 0);
	/* past what cannot be chosen: Copy without a selection */
	CHECK(menu_next(-1, 3, 1, 6) == 1);
	CHECK(menu_next(2, 3, 1, 6) == 1);
	CHECK(menu_next(1, 3, -1, 6) == 2);
	CHECK(menu_next(-1, 3, -1, 2) == 1);
	CHECK(menu_next(1, 3, 1, 2) == 1);
	/* none can be chosen: where it was */
	CHECK(menu_next(-1, 3, 1, 0) == -1);
	CHECK(menu_next(2, 3, -1, 0) == 2);
	/* two items: Up from none is the last as well */
	CHECK(menu_next(-1, 2, -1, 3) == 1);
	CHECK(menu_next(-1, 2, 1, 3) == 0);
	/* one item */
	CHECK(menu_next(-1, 1, 1, 1) == 0);
	CHECK(menu_next(-1, 1, -1, 1) == 0);
	CHECK(menu_next(0, 1, -1, 1) == 0);
	/* every start, both ways, any items: the next enabled one round the end */
	long bad = 0;
	for (int n = 1; n <= 8; n++)
		for (unsigned on = 0; on < 1u << n; on++)
			for (int h = -1; h < n; h++)
				for (int dir = -1; dir <= 1; dir += 2) {
					int want = h, from = h < 0 ? (dir > 0 ? -1 : n) : h;
					for (int k = 1; k <= n; k++) {
						int i = ((from + dir * k) % n + n) % n;
						if (on & 1u << i) {
							want = i;
							break;
						}
					}
					bad += menu_next(h, n, dir, on) != want;
				}
	CHECK(bad == 0);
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
	snap_size(80, 24, 9, 18, 2, 1, &w, &h);
	CHECK(w == 724 && h == 436);
	/* scale 2, cells of 18x35, padding 4: 1448x848 buffer pixels, half of them
	 * logical, rounded up so the buffer holds the grid */
	snap_size(80, 24, 18, 35, 4, 2, &w, &h);
	CHECK(w == 724 && h == 424);
	snap_size(1, 1, 17, 35, 4, 2, &w, &h);
	CHECK(w == 13 && h == 22 && w * 2 >= 17 + 8 && h * 2 >= 35 + 8);
	/* the largest grid at a large cell: no overflow on the way */
	snap_size(4096, 2048, 100000, 100000, 4, 4, &w, &h);
	CHECK(w == (int)((4096LL * 100000 + 8 + 3) / 4));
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
	/* 1000x700 at scale 1, padding 2, cells 9x18: 110 by 38 */
	fit_bounds(&c, &r, 1000, 700, 1, 2, 9, 18);
	CHECK(c == 110 && r == 38);
	/* what fits stays */
	c = 80, r = 24;
	fit_bounds(&c, &r, 1000, 700, 1, 2, 9, 18);
	CHECK(c == 80 && r == 24);
	/* no bounds */
	c = 400, r = 200;
	fit_bounds(&c, &r, 0, 0, 1, 2, 9, 18);
	CHECK(c == 400 && r == 200);
	/* scale 2: buffer pixels, padding 4, cells 18x36 */
	fit_bounds(&c, &r, 1000, 700, 2, 4, 18, 36);
	CHECK(c == 110 && r == 38);
	/* the padding counts: 720 - 4 holds 39 rows of 18, not 40 */
	c = 400, r = 200;
	fit_bounds(&c, &r, 0, 720, 1, 2, 9, 18);
	CHECK(c == 400 && r == 39);
	/* only one side bounded */
	c = 400, r = 200;
	fit_bounds(&c, &r, 1000, 0, 1, 2, 9, 18);
	CHECK(c == 110 && r == 200);
	/* bounds a compositor should not send: no overflow */
	c = 80, r = 24;
	fit_bounds(&c, &r, 2147483647, 2147483647, 4, 2, 1, 1);
	CHECK(c == 80 && r == 24);
	/* smaller than a cell: one */
	c = 80, r = 24;
	fit_bounds(&c, &r, 3, 3, 1, 2, 9, 18);
	CHECK(c == 1 && r == 1);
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
			int keep = dup(2), p[2]; /* stderr kept, for what fails */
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
			bad += pipe(p) != 0 || p[0] < 3 || p[1] < 3;
			if (bad)
				dprintf(keep, "test_util: stdio with mask %d: %d wrong\n", closed[k], bad);
			_exit(bad != 0);
		}
		int st = 0;
		CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
	}
	CHECK(stdio_fill()); /* nothing closed: nothing to do */
}

/* the token: XDG_ACTIVATION_TOKEN first, then DESKTOP_STARTUP_ID; both gone after
 * (UTIL11) */
static char *token_with(const char *xdg, const char *startup)
{
	if (xdg)
		setenv("XDG_ACTIVATION_TOKEN", xdg, 1);
	if (startup)
		setenv("DESKTOP_STARTUP_ID", startup, 1);
	char *tok = startup_token();
	CHECK(!getenv("XDG_ACTIVATION_TOKEN") && !getenv("DESKTOP_STARTUP_ID"));
	return tok;
}

static void test_token(void)
{
	char *tok = token_with("abc", "def");
	CHECK(tok && !strcmp(tok, "abc"));
	free(tok);
	tok = token_with(NULL, "def"); /* GTK 3 and older launchers */
	CHECK(tok && !strcmp(tok, "def"));
	free(tok);
	tok = token_with("", "def"); /* an empty one is none */
	CHECK(tok && !strcmp(tok, "def"));
	free(tok);
	CHECK(!token_with(NULL, NULL));
	CHECK(!token_with("", ""));
	/* as long as it may be, and one byte longer */
	char big[TOKEN_MAX + 2];
	memset(big, 'x', sizeof big - 1);
	big[sizeof big - 1] = 0;
	CHECK(!token_with(big, NULL));
	CHECK(!token_with(NULL, big));
	tok = token_with(big, "def"); /* too long counts as none, as empty does */
	CHECK(tok && !strcmp(tok, "def"));
	free(tok);
	big[TOKEN_MAX] = 0;
	tok = token_with(big, "def");
	CHECK(tok && strlen(tok) == TOKEN_MAX);
	free(tok);
}

/* A locale of our own whose libc messages say EACCES in German: localedef of a
 * small source, a libc.mo written here, bindtextdomain() to it. Few systems,
 * and none of the test images, have translated messages installed. */
static char msgs_dir[512];

static bool write_mo(const char *path, const char *id, const char *str)
{
	const char *s[4] = { "", id, "Content-Type: text/plain; charset=UTF-8\n", str };
	uint32_t head[7] = { 0x950412de, 0, 2, 28, 28 + 16, 0, 28 + 32 }, at = head[6];
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	fwrite(head, 4, 7, f);
	for (int k = 0; k < 4; k++) {
		uint32_t e[2] = { (uint32_t)strlen(s[k]), at };
		fwrite(e, 4, 2, f);
		at += e[0] + 1;
	}
	for (int k = 0; k < 4; k++)
		fwrite(s[k], 1, strlen(s[k]) + 1, f);
	return fclose(f) == 0;
}

static bool translated_begin(void)
{
	char src[600], cmd[1400], mo[700];
	const char *tmp = getenv("TMPDIR"); /* tests/mutants.py's, which it removes */
	snprintf(msgs_dir, sizeof msgs_dir, "%s/test_util.XXXXXX", tmp && *tmp ? tmp : "/tmp");
	CHECK(mkdtemp(msgs_dir));
	snprintf(src, sizeof src, "%s/msgs.src", msgs_dir);
	FILE *f = fopen(src, "w");
	CHECK(f);
	if (!f)
		return false;
	fputs("LC_CTYPE\ncopy \"POSIX\"\nEND LC_CTYPE\nLC_MESSAGES\ncopy \"POSIX\"\nEND LC_MESSAGES\n", f);
	fclose(f);
	/* -c: it warns of the categories left out */
	snprintf(cmd, sizeof cmd, "localedef -c -f UTF-8 -i '%s' '%s/msgs.UTF-8' >/dev/null 2>&1",
		 src, msgs_dir);
	(void)!system(cmd);
	unlink(src);
	snprintf(mo, sizeof mo, "%s/msgs.UTF-8/LC_MESSAGES/libc.mo", msgs_dir);
	CHECK(write_mo(mo, "Permission denied", "Keine Berechtigung"));
	setenv("LOCPATH", msgs_dir, 1);
	bindtextdomain("libc", msgs_dir);
	bool in = setlocale(LC_MESSAGES, "msgs.UTF-8") != NULL;
	CHECK(in && !strcmp(strerror(EACCES), "Keine Berechtigung"));
	return in;
}

static void translated_end(void)
{
	char cmd[600];
	setlocale(LC_MESSAGES, "C");
	unsetenv("LOCPATH");
	snprintf(cmd, sizeof cmd, "rm -r '%s'", msgs_dir); /* localedef writes a directory */
	(void)!system(cmd);
}

/* UTIL12 to UTIL15 */
static void test_toast(void)
{
	char buf[64];
	toast_text(buf, sizeof buf, "xdg-open", ENOENT);
	CHECK(!strcmp(buf, "xdg-open: not found"));
	toast_text(buf, sizeof buf, "/tmp", EACCES);
	CHECK(!strcmp(buf, "/tmp: Permission denied"));
	toast_text(buf, 8, "xdg-open", ENOENT); /* cut, not past the end */
	CHECK(!strcmp(buf, "xdg-ope"));
	/* English whatever the locale: in one whose libc messages are translated */
	if (translated_begin()) {
		toast_text(buf, sizeof buf, "/tmp", EACCES);
		CHECK(!strcmp(buf, "/tmp: Permission denied"));
	}
	translated_end();

	/* cut from the left, the end kept (UTIL14) */
	uint32_t f[6] = { 'a', 'b', 'c', 'd', 'e', 'f' };
	CHECK(toast_fit(f, 6, 6) == 6 && f[0] == 'a');
	CHECK(toast_fit(f, 6, 4) == 4 && f[0] == 0x2026 && f[1] == 'd' && f[2] == 'e' &&
	      f[3] == 'f');
	uint32_t g[3] = { 'a', 'b', 'c' };
	CHECK(toast_fit(g, 3, 1) == 1 && g[0] == 0x2026);
	CHECK(toast_fit(g, 3, 0) == 0);

	uint32_t cp[16];
	CHECK(toast_cps("", cp, 8) == 0);
	CHECK(toast_cps("a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80", cp, 8) == 4 &&
	      cp[0] == 'a' && cp[1] == 0xe9 && cp[2] == 0x20ac && cp[3] == 0x1f600);
	/* not UTF-8: a U+FFFD a byte, the next byte read anew (UTIL13) */
	CHECK(toast_cps("\xff\xc3x\xc0\xaf\xed\xa0\x80\xf4\x90\x80\x80", cp, 16) == 12 &&
	      cp[0] == 0xfffd && cp[1] == 0xfffd && cp[2] == 'x' && cp[3] == 0xfffd &&
	      cp[4] == 0xfffd && cp[5] == 0xfffd);
	/* a lead byte ends the sequence before it and starts its own */
	CHECK(toast_cps("\xc3\xc3\xa9", cp, 8) == 2 && cp[0] == 0xfffd && cp[1] == 0xe9);
	CHECK(toast_cps("\xe0\xa0\x80\xf0\x90\x80\x80\xf4\x8f\xbf\xbf", cp, 8) == 3 &&
	      cp[0] == 0x800 && cp[1] == 0x10000 && cp[2] == 0x10ffff);
	CHECK(toast_cps("\xe0\x9f\xbf", cp, 8) == 3 && cp[0] == 0xfffd); /* overlong */
	/* past U+10FFFF, and an overlong four: each byte one */
	CHECK(toast_cps("\xf4\x90\x80\x80\xf0\x8f\xbf\xbf", cp, 16) == 8 &&
	      cp[0] == 0xfffd && cp[4] == 0xfffd && cp[7] == 0xfffd);
	CHECK(toast_cps("abcdefghij", cp, 8) == 8 && cp[0] == 'c' && cp[7] == 'j'); /* the last max */
	/* a name longer than all that is kept: its reason stays */
	char longname[301], longmsg[400];
	memset(longname, 'a', 300);
	longname[300] = 0;
	toast_text(longmsg, sizeof longmsg, longname, ENOENT);
	uint32_t many[TOAST_TEXT];
	int got = toast_cps(longmsg, many, TOAST_TEXT);
	CHECK(got == TOAST_TEXT && many[got - 1] == 'd' && many[got - 9] == 'n');
	CHECK(toast_cps("\xe2\x82", cp, 8) == 2); /* cut short at the end */

	/* top, centered: 20 cells of 10x20 at scale 1 in 400x300 (UTIL15) */
	struct toast_box b = { 0 };
	CHECK(toast_place(20, 400, 300, 10, 20, 1, &b));
	CHECK(b.n == 20 && b.w == 200 + 2 * TOAST_PAD && b.h == 20 + 2 * TOAST_PAD);
	CHECK(b.x == (400 - b.w) / 2 && b.y == TOAST_MARGIN);
	/* cut to what fits between the margins: 400 - 56 = 344 px, 34 cells */
	CHECK(toast_place(50, 400, 300, 10, 20, 1, &b) && b.n == 34);
	CHECK(b.x >= TOAST_MARGIN && b.x + b.w <= 400 - TOAST_MARGIN);
	/* at scale 2 the cells are buffer pixels: 20 of them take 100 logical */
	CHECK(toast_place(20, 400, 300, 10, 20, 2, &b) && b.w == 100 + 2 * TOAST_PAD &&
	      b.h == 10 + 2 * TOAST_PAD);
	/* and the room too: 344 logical hold 68 of them */
	CHECK(toast_place(70, 400, 300, 10, 20, 2, &b) && b.n == 68);
	CHECK(toast_place(3, 400, 300, 9, 19, 2, &b) && b.w == 14 + 2 * TOAST_PAD &&
	      b.h == 10 + 2 * TOAST_PAD); /* rounded up */
	/* not one cell, or no height: none */
	CHECK(!toast_place(5, 2 * TOAST_MARGIN + 2 * TOAST_PAD + 9, 300, 10, 20, 1, &b));
	CHECK(toast_place(5, 2 * TOAST_MARGIN + 2 * TOAST_PAD + 10, 300, 10, 20, 1, &b) &&
	      b.n == 1);
	CHECK(!toast_place(5, 400, TOAST_MARGIN + 20 + 2 * TOAST_PAD - 1, 10, 20, 1, &b));
	CHECK(toast_place(5, 400, TOAST_MARGIN + 20 + 2 * TOAST_PAD, 10, 20, 1, &b));
	CHECK(!toast_place(0, 400, 300, 10, 20, 1, &b));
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
 * where that cannot be set */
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
	no_c_utf8 = false;
	if (was)
		setenv("LC_ALL", was, 1);
	else
		unsetenv("LC_ALL");
	free(was);
	__real_setlocale(LC_ALL, "C");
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
	CHECK(app_id_ok("a*b.c")); /* rc_read compares all between Mwt and the resource */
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

/* UTIL19: each case is mwt's words after its name, split at blanks */
static void test_option_t(void)
{
	static const struct { const char *args; int want; } cases[] = {
		{ "", 0 }, { "-t", 1 }, { "-v", 0 }, { "-a x -g 1x1", 0 },
		{ "-v -t", -1 }, { "-h -t", -1 }, { "-t -v", -1 }, { "-vt", -1 }, { "-tv", -1 },
		{ "-tt", -1 }, { "-t -t", -1 }, { "-t true", -1 }, { "-t --", -1 }, { "-x -t", -1 },
		{ "-g 1x1 -t", -1 }, { "-Tt", 0 }, { "-gt", 0 }, { "-a -t", 0 }, { "-f -t -v", 0 },
		{ "-e -t", 0 }, { "-ve -t", 0 }, { "-- -t", 0 }, { "true -t", 0 }, { "- -t", 0 },
		{ "-a", 0 }, { "-g", 0 }, { "-a x -t", -1 }, { "-et", 0 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		char buf[64], *argv[16] = { "mwt" };
		int argc = 1;
		snprintf(buf, sizeof buf, "%s", cases[i].args);
		for (char *w = strtok(buf, " "); w && argc < 15; w = strtok(NULL, " "))
			argv[argc++] = w;
		argv[argc] = NULL;
		int got = option_t(argc, argv);
		if (got != cases[i].want)
			fprintf(stderr, "option_t \"%s\": %d, not %d\n", cases[i].args, got, cases[i].want);
		CHECK(got == cases[i].want);
	}
}

int main(void)
{
	test_geometry();
	test_option_t();
	test_menu();
	test_clip();
	test_bounds();
	test_snap();
	test_pool();
	test_scroll();
	test_stdio();
	test_token();
	test_toast();
	test_shift_span();
	test_locale();
	test_app_id();
	test_pointer_size();
	test_move_whole();
	printf("test_util: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
