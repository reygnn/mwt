/* vtpty.c - runs a program on a pty behind the VT core, for tests/programs.py: what
 * shells and pagers draw after a resize, without a window or a compositor.
 * Usage: vtpty cols rows histsize program [arg...]
 *
 * It reads commands from stdin, one per line. An answer ends with the line "ok", or is
 * the single line "no ...":
 *
 *   send HEX     writes the bytes to the program
 *   resize C R   resizes the grid and then the pty, as update_grid() in mwt.c does; the
 *                kernel sends the program SIGWINCH
 *   settle MS    reads until the program wrote nothing for MS milliseconds, for ten
 *                seconds at most ("no rest"); "ok gone" if the program has ended
 *   dump         prints the history, oldest row first, and the screen shown, a line for
 *                each row: "h", "s", or "p" for a row of the screen where a prompt
 *                begins (RESIZE.md S9), the row's join (vt_abs_wraps), and its text
 *                without the default blanks at its end; then "cursor X Y ALT", with ALT
 *                1 on the alternate screen
 *
 * What the VT core answers (DSR, DA) goes to the program, as in mwt. */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#include "vt_priv.h"

#include <errno.h>
#include <locale.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int pty = -1;
static bool gone;

static void on_write(void *ud, const char *b, size_t n)
{
	(void)ud;
	while (n > 0 && !gone) {
		ssize_t w = write(pty, b, n);
		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			break;
		b += w;
		n -= (size_t)w;
	}
}

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

/* Writes what the program sent within ms into the VT core. Returns false if there
 * was nothing. If the program has ended, reading the pty gives EIO. */
static bool pump(struct vt *vt, int ms)
{
	static char buf[65536];
	struct pollfd p = { .fd = pty, .events = POLLIN };
	if (gone || poll(&p, 1, ms) <= 0)
		return false;
	ssize_t n = read(pty, buf, sizeof buf);
	if (n <= 0) {
		if (n < 0 && errno == EINTR)
			return true;
		gone = true;
		return false;
	}
	vt_write(vt, buf, (size_t)n);
	return true;
}

static void put_utf8(uint32_t cp)
{
	if (cp < 0x20 || cp == 0x7f)
		cp = ' ';
	if (cp < 0x80) {
		putchar((int)cp);
	} else if (cp < 0x800) {
		putchar((int)(0xc0 | cp >> 6));
		putchar((int)(0x80 | (cp & 0x3f)));
	} else if (cp < 0x10000) {
		putchar((int)(0xe0 | cp >> 12));
		putchar((int)(0x80 | (cp >> 6 & 0x3f)));
		putchar((int)(0x80 | (cp & 0x3f)));
	} else {
		putchar((int)(0xf0 | cp >> 18));
		putchar((int)(0x80 | (cp >> 12 & 0x3f)));
		putchar((int)(0x80 | (cp >> 6 & 0x3f)));
		putchar((int)(0x80 | (cp & 0x3f)));
	}
}

static void dump(const struct vt *vt)
{
	int64_t first = vt_abs_first(vt), scr = (int64_t)vt->scrolled;
	for (int64_t a = first; a < scr + vt->rows; a++) {
		int len;
		const struct cell *c = vt_abs_line(vt, a, &len);
		while (len > 0 && c[len - 1].cp == ' ' && c[len - 1].fg == COL_DEFAULT_FG &&
		       c[len - 1].bg == COL_DEFAULT_BG && !c[len - 1].attr)
			len--;
		bool mark = a >= scr && !vt->view && vt->pri[a - scr]->prompt;
		printf("%c %d ", a < scr ? 'h' : mark ? 'p' : 's', vt_abs_wraps(vt, a));
		for (int x = 0; x < len; x++)
			if (!(c[x].attr & ATTR_WDUMMY))
				put_utf8(c[x].cp);
		putchar('\n');
	}
	printf("cursor %d %d %d\n", vt->c.x, vt->c.y, !!(vt->mode & MODE_ALTSCREEN));
}

int main(int argc, char **argv)
{
	if (argc < 5)
		return 2;
	setlocale(LC_CTYPE, "C.UTF-8");
	int cols = atoi(argv[1]), rows = atoi(argv[2]);
	struct vt_callbacks cb = { .write = on_write };
	struct vt *vt = vt_new(cols, rows, atoi(argv[3]), &cb);
	if (!vt)
		return 1;
	struct winsize ws = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };
	signal(SIGPIPE, SIG_IGN);
	pid_t pid = forkpty(&pty, NULL, NULL, &ws);
	if (pid < 0) {
		perror("forkpty");
		return 1;
	}
	if (pid == 0) {
		unsetenv("LINES");
		unsetenv("COLUMNS");
		execvp(argv[4], argv + 4);
		perror(argv[4]);
		_exit(127);
	}
	setvbuf(stdout, NULL, _IOLBF, 0);

	char line[1 << 16];
	while (fgets(line, sizeof line, stdin)) {
		line[strcspn(line, "\n")] = 0;
		int a, b;
		if (!strncmp(line, "send ", 5)) {
			static char bytes[1 << 15];
			size_t n = 0;
			for (const char *p = line + 5; p[0] && p[1] && n < sizeof bytes; p += 2) {
				unsigned v;
				if (sscanf(p, "%2x", &v) != 1)
					break;
				bytes[n++] = (char)v;
			}
			on_write(NULL, bytes, n);
			puts("ok");
		} else if (sscanf(line, "resize %d %d", &a, &b) == 2) {
			if (!vt_resize(vt, a, b)) {
				puts("no memory");
				continue;
			}
			ws = (struct winsize){ .ws_row = (unsigned short)vt->rows,
					       .ws_col = (unsigned short)vt->cols };
			if (!gone)
				ioctl(pty, TIOCSWINSZ, &ws);
			puts("ok");
		} else if (sscanf(line, "settle %d", &a) == 1) {
			double end = now_ms() + 10000, quiet = now_ms() + a;
			while (!gone && now_ms() < quiet && now_ms() < end)
				if (pump(vt, (int)(quiet - now_ms()) + 1))
					quiet = now_ms() + a;
			puts(gone ? "ok gone" : now_ms() < end ? "ok" : "no rest");
		} else if (!strcmp(line, "dump")) {
			dump(vt);
			puts("ok");
		} else {
			puts("no such command");
		}
	}
	if (!gone)
		kill(pid, SIGHUP);
	close(pty);
	waitpid(pid, NULL, 0);
	vt_free(vt);
	return 0;
}
