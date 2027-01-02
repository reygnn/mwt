/* profbench.c - the layers below the window, for make profile:
 *
 *   mem        the VT core, fed from memory
 *   mem+drag   the same with a selection being dragged in the last row, which is held
 *              (RULES.md SEL26): what a scroll that reaches it costs, for make irefs
 *   pty        what the pty passes on its own
 *   pty+vt     the pty with the VT core reading it
 *
 * usage: profbench mem|mem+drag|pty|pty+vt file [COLSxROWS], 200x55 if not given */
#define _GNU_SOURCE
#include "sel_priv.h"
#include "vt.h"

#include <fcntl.h>
#include <locale.h>
#include <pty.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void no_reply(void *ud, const char *buf, size_t len)
{
	(void)ud;
	(void)buf;
	(void)len;
}

/* These call sel.c as term_renumber() and term_moved() do. They need not end the
 * selection, as one being dragged does not end there (SEL19). */
static struct sel sel;

static void renumber(void *vt, int64_t from, int64_t n)
{
	sel_renumber(*(struct vt **)vt, &sel, from, n);
}

static void moved(void *vt, int64_t lo, int64_t hi, int64_t n)
{
	bool went;
	sel_rows_moved(*(struct vt **)vt, &sel, lo, hi, n, &went);
}

/* Sets the selection as at the start of a read: dragged in the last row, wherever
 * output took it. */
static void drag(struct vt *vt, int rows)
{
	int64_t last = vt_screen_abs(vt) + rows - 1;
	sel = (struct sel){ .active = true, .dragging = true, .mode = SEL_CHAR,
			    .aa = last, .ea = last, .ec = 9 };
	sel_fit(vt, &sel);
	sel_hold(vt, &sel);
}

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	if (argc < 3 || argc > 4)
		return 2;
	const char *mode = argv[1], *file = argv[2];
	int cols = 200, rows = 55;
	if (argc == 4 && sscanf(argv[3], "%dx%d", &cols, &rows) != 2)
		return 2;
	setlocale(LC_ALL, "");
	bool held = !strcmp(mode, "mem+drag");
	static struct vt *vt;
	const struct vt_callbacks cb = { .write = no_reply, .renumber = renumber,
					 .moved = moved, .ud = &vt };
	vt = vt_new(cols, rows, 5000, &cb);
	if (!vt)
		return 1;
	size_t total = 0;
	double t0;
	if (held || !strcmp(mode, "mem")) {
		int fd = open(file, O_RDONLY);
		off_t size = lseek(fd, 0, SEEK_END);
		char *raw = malloc(size), *data = malloc(2 * size);
		if (fd < 0 || !raw || !data || pread(fd, raw, size, 0) != size)
			return 1;
		for (off_t i = 0; i < size; i++) { /* \n becomes \r\n, as with ONLCR on the tty */
			if (raw[i] == '\n')
				data[total++] = '\r';
			data[total++] = raw[i];
		}
		t0 = now();
		/* With a selection held, two screens of lines at a time. During the
		 * first the selection goes with them, and during the second it stays
		 * at the edge. */
		size_t step = held ? 8192 : 65536;
		for (size_t off = 0; off < total; off += step) {
			if (held)
				drag(vt, rows);
			vt_write(vt, data + off, total - off < step ? total - off : step);
		}
	} else {
		static char buf[65536];
		struct winsize ws = { .ws_row = rows, .ws_col = cols };
		int master;
		t0 = now();
		pid_t pid = forkpty(&master, NULL, NULL, &ws);
		if (pid == 0) {
			execlp("cat", "cat", file, (char *)NULL);
			_exit(127);
		}
		for (;;) {
			ssize_t n = read(master, buf, sizeof buf);
			if (n <= 0)
				break;
			total += n;
			if (!strcmp(mode, "pty+vt"))
				vt_write(vt, buf, n);
		}
		waitpid(pid, NULL, 0);
	}
	printf("%.1f", total / 1e6 / (now() - t0));
	vt_free(vt);
	return 0;
}
