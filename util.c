/* util.c - see util.h */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

int parse_geometry(const char *s, int max_cols, int max_rows, int *cols, int *rows)
{
	char *end;
	errno = 0;
	long c = strtol(s, &end, 10);
	if (errno || end == s || *end != 'x')
		return GEOM_SYNTAX;
	const char *r0 = end + 1;
	long r = strtol(r0, &end, 10);
	if (errno || end == r0 || *end)
		return GEOM_SYNTAX;
	if (c < 1 || r < 1 || c > max_cols || r > max_rows) /* UTIL1 */
		return GEOM_RANGE;
	*cols = (int)c;
	*rows = (int)r;
	return GEOM_OK;
}

int pool_rows(int w, int h, int pictures)
{
	if (w < 1 || h < 1)
		return 0;
	int64_t most = INT32_MAX / ((int64_t)w * 4); /* UTIL7 */
	if (most < h)
		return 0;
	return (int)(most < (int64_t)h * pictures ? most : (int64_t)h * pictures);
}

int scroll_start(int off, int px, int h, int pool_h, bool *copy)
{
	*copy = off + px > pool_h - h; /* at the pool's end (UTIL8) */
	return *copy ? 0 : off + px;
}

bool stdio_fill(void)
{
	for (int fd = 0; fd < 3; fd++) {
		if (fcntl(fd, F_GETFD) >= 0 || errno != EBADF)
			continue;
		/* fd itself: those below are open, so nothing else stays open (UTIL10) */
		int n = open("/dev/null", O_RDWR);
		if (n < 0)
			return false;
		if (n != fd) {
			dup2(n, fd);
			close(n);
		}
	}
	return true;
}

void start_token_drop(void) /* UTIL11 */
{
	unsetenv("XDG_ACTIVATION_TOKEN");
	unsetenv("DESKTOP_STARTUP_ID");
}

size_t utf8_clip(const char *s, size_t max)
{
	size_t n = strnlen(s, max + 1);
	if (n <= max)
		return n;
	n = max;
	/* back over continuation bytes to the start of the cut sequence (UTIL9) */
	while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80)
		n--;
	return n;
}

/* never larger, one cell at least, 0 no bound (UTIL4) */
void fit_bounds(int *cols, int *rows, int bw, int bh, int pad, int cw, int ch)
{
	if (bw > 0) {
		long long n = ((long long)bw - 2 * pad) / cw;
		*cols = *cols < n ? *cols : n < 1 ? 1 : (int)n;
	}
	if (bh > 0) {
		long long n = ((long long)bh - 2 * pad) / ch;
		*rows = *rows < n ? *rows : n < 1 ? 1 : (int)n;
	}
}

/* UTIL22 */
void grid_size(int w, int h, int pad, int cw, int ch, int max_cols, int max_rows,
	       int *cols, int *rows)
{
	*cols = MIN(MAX(1, (w - 2 * pad) / cw), max_cols);
	*rows = MIN(MAX(1, (h - 2 * pad) / ch), max_rows);
}

/* UTIL23 */
void window_size(const struct size_asked *a, int pad, int cw, int ch, int *w, int *h)
{
	if (a->w > 0 && a->h > 0) {
		*w = a->w;
		*h = a->h;
	} else if (a->first) {
		int cols = a->cols, rows = a->rows;
		fit_bounds(&cols, &rows, a->bounds_w, a->bounds_h, pad, cw, ch);
		snap_size(cols, rows, cw, ch, pad, w, h);
	} else if (a->on_grid) {
		int cols = INT_MAX, rows = INT_MAX;
		fit_bounds(&cols, &rows, *w, *h, pad, cw, ch);
		snap_size(cols, rows, cw, ch, pad, w, h);
	}
}

double zoom_size(double pt, double start, int delta, double step, double min, double max)
{
	if (!delta)
		return start;
	double to = pt + delta * step;
	return (delta > 0 ? to > max : to < min) ? pt : to; /* UTIL24 */
}

/* UTIL3 */
void snap_size(int cols, int rows, int cw, int ch, int pad, int *w, int *h)
{
	*w = (int)((long long)cols * cw + 2 * pad);
	*h = (int)((long long)rows * ch + 2 * pad);
}

bool shift_span(int pad, int ch, int top, int bot, int n, int h, int *y0, int *y1, int *px)
{
	*y0 = pad + top * ch;
	*y1 = pad + (bot + 1) * ch;
	*px = n * ch;
	return *y1 <= h; /* UTIL5 */
}

bool move_whole(int rows, int top, int bot, int n)
{
	return bot - top + 1 - n >= 5 * (top + rows - 1 - bot); /* UTIL6 */
}

static bool terminfo_in(const char *dir, const char *name)
{
	char path[4096];
	snprintf(path, sizeof path, "%s/%c/%s", dir, name[0], name);
	if (access(path, R_OK) == 0)
		return true;
	snprintf(path, sizeof path, "%s/%02x/%s", dir, (unsigned char)name[0], name);
	return access(path, R_OK) == 0;
}

/* UTIL25 */
bool has_terminfo(const char *name, const char *const sysdirs[])
{
	const char *ti = getenv("TERMINFO"), *home = getenv("HOME");
	if (ti && terminfo_in(ti, name))
		return true;
	char dir[4096];
	if (home) {
		snprintf(dir, sizeof dir, "%s/.terminfo", home);
		if (terminfo_in(dir, name))
			return true;
	}
	const char *p = getenv("TERMINFO_DIRS");
	while (p) {
		size_t len = strcspn(p, ":");
		if (len && len < sizeof dir) {
			memcpy(dir, p, len);
			dir[len] = 0;
			if (terminfo_in(dir, name))
				return true;
		}
		p = p[len] ? p + len + 1 : NULL;
	}
	for (; *sysdirs; sysdirs++)
		if (terminfo_in(*sysdirs, name))
			return true;
	return false;
}

/* UTIL16 */
bool utf8_locale(void)
{
	setlocale(LC_CTYPE, "");
	if (strcmp(nl_langinfo(CODESET), "UTF-8"))
		setlocale(LC_CTYPE, "C.UTF-8");
	return !strcmp(nl_langinfo(CODESET), "UTF-8");
}

bool app_id_ok(const char *s)
{
	for (; *s; s++) /* UTIL17 */
		if ((unsigned char)*s <= ' ' || *s == ':' || *s == 0x7f)
			return false;
	return true;
}

int pointer_size(const char *s) /* UTIL18 */
{
	char *end;
	errno = 0;
	long n = s ? strtol(s, &end, 10) : 0;
	if (!s || end == s || *end || n <= 0)
		return POINTER_SIZE_DEFAULT;
	return errno == ERANGE || n > POINTER_SIZE_MAX ? POINTER_SIZE_MAX : (int)n;
}

/* UTIL19 */
int frame_buffer(int last, const bool busy[2], const bool sized[2], bool acked)
{
	if (last >= 0 && !busy[last])
		return last;
	for (int i = 0; i < 2; i++)
		if (!busy[i])
			return i;
	/* the other one made anew: the compositor keeps what it holds */
	if (acked && last >= 0 && !sized[1 - last])
		return 1 - last;
	return -1;
}

enum sync_timer sync_timer(bool set, unsigned n, unsigned *armed) /* UTIL20 */
{
	if (!set)
		return SYNC_OFF;
	if (n == *armed)
		return SYNC_KEEP;
	*armed = n;
	return SYNC_ARM;
}

/* where the len bytes at w first are in the n at s, or NULL */
static const char *find(const char *s, size_t n, const char *w, size_t len)
{
	for (size_t i = 0; i + len <= n; i++)
		if (!memcmp(s + i, w, len))
			return s + i;
	return NULL;
}

/* a RIS from the ESC at p, as the VT core takes one (VT7): right after it,
 * or NULL */
static const char *ris_at(const char *p, const char *end)
{
	for (p++; p < end; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == 'c')
			return p + 1;
		if (c == 0x7f)
			continue; /* ignored */
		/* CAN and SUB end it, what else is no C0 control makes another
		 * sequence; the others act and it goes on. An ESC begins anew:
		 * find_ris() comes to it, and a run of them is gone through once */
		if (c >= 0x20 || c == 0x18 || c == 0x1a || c == 0x1b)
			return NULL;
	}
	return NULL;
}

/* the first RIS between s and end: right after it, or NULL */
static const char *find_ris(const char *s, const char *end)
{
	for (; s < end; s++) {
		const char *r = *s == 0x1b ? ris_at(s, end) : NULL;
		if (r)
			return r;
	}
	return NULL;
}

bool sync_newer(const char *s, size_t n) /* UTIL21 */
{
	const char *end = s + n;
	for (;;) {
		const char *set = find(s, (size_t)(end - s), "\033[?2026h", 8);
		if (!set)
			return false; /* a reset without a set before it ends nothing */
		set += 8;
		const char *reset = find(set, (size_t)(end - set), "\033[?2026l", 8);
		if (!reset)
			return false;
		/* a RIS between resets 2026 itself, and that reset ends nothing */
		const char *ris = find_ris(set, reset);
		if (!ris)
			return true;
		s = ris;
	}
}
