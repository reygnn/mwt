/* rc.c - ~/.config/mwt/mwtrc, in the syntax of mwc's mwmrc:
 *
 *   Mwt*foreground:            #e5e5e5
 *   Mwt*background:            #000040
 *   Mwt*cursorColor:           #e5e5e5     default: the foreground
 *   Mwt*selectionForeground:   #000040
 *   Mwt*selectionBackground:   #a0a0a0
 *   Mwt*color4:                #6c8fb8     the 16 palette colors, as in xterm
 *   Mwt*indigo*foreground:     #dcdcdc     only for mwt -a indigo
 *   Mwt*minimumContrast:       3           text below that contrast to its
 *                                          background is drawn in the
 *                                          foreground or background; 0: off
 *   Mwt*urlLauncher:           firefox --new-tab   what opens a URL (Ctrl+click,
 *                                          Open link), the URL after its
 *                                          words; default xdg-open
 *
 * Names and the app_id are compared ignoring case. Lines starting with ! are
 * comments; there are no comments after a value. */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "rc.h"

enum { FG, BG, CURSOR, SEL_FG, SEL_BG, COLOR0, MIN_CONTRAST = COLOR0 + 16, URL_LAUNCHER,
	N_RES };

/* the resources (RC3) */
static const char *const names[N_RES] = {
	"foreground", "background", "cursorColor", "selectionForeground",
	"selectionBackground",
	"color0", "color1", "color2", "color3", "color4", "color5", "color6",
	"color7", "color8", "color9", "color10", "color11", "color12", "color13",
	"color14", "color15", "minimumContrast", "urlLauncher",
};

static char *trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	char *e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = '\0';
	return s;
}

static bool hex_digits(const char *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (!isxdigit((unsigned char)s[i]))
			return false;
	return true;
}

/* n hex digits as one 8-bit channel, scaled as XParseColor does for rgb:,
 * rounded (RC1). */
static uint32_t channel(const char *s, size_t n)
{
	char tmp[5] = { 0 };
	memcpy(tmp, s, n);
	unsigned long v = strtoul(tmp, NULL, 16), max = (1ul << (4 * n)) - 1;
	return (uint32_t)((v * 255 + max / 2) / max);
}

bool rc_color(const char *s, uint32_t *out)
{
	size_t len = strlen(s);
	if (s[0] == '#' && (len == 4 || len == 7) && hex_digits(s + 1, len - 1)) {
		size_t n = (len - 1) / 3;
		*out = channel(s + 1, n) << 16 | channel(s + 1 + n, n) << 8 |
		       channel(s + 1 + 2 * n, n);
		return true;
	}
	if (strncasecmp(s, "rgb:", 4)) /* in any case (RC1) */
		return false;
	s += 4;
	uint32_t v = 0;
	for (int i = 0; i < 3; i++) {
		size_t n = strspn(s, "0123456789abcdefABCDEF");
		if (n < 1 || n > 4 || s[n] != (i < 2 ? '/' : '\0'))
			return false;
		v = v << 8 | channel(s, n);
		s += n + 1;
	}
	*out = v;
	return true;
}

/* strtod() in the C locale: a point whatever LC_NUMERIC says (RC5). */
static double number(const char *s, char **end)
{
	static locale_t c_locale;
	if (!c_locale)
		c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
	locale_t old = c_locale ? uselocale(c_locale) : (locale_t)0;
	double v = strtod(s, end);
	if (old)
		uselocale(old);
	return v;
}

/* rc_read() and, with all, rc_check(): lines for another app-id are checked
 * too then, into a level of their own that changes nothing (RC11). The errno
 * of a read that failed in err, else 0. */
static int scan(FILE *f, const char *path, const char *app_id, struct rc_colors *c, int *first,
		bool all, int *err)
{
	int bad = 0;
	*first = 0;
	/* [0] from global lines, [1] from lines for app_id, [2] for another */
	uint32_t val[3][N_RES];
	float num[3]; /* minimumContrast */
	char str[3][sizeof c->launcher]; /* urlLauncher */
	bool set[3][N_RES] = { { false } };
	char *line = NULL;
	size_t cap = 0;
	int no = 0;
	ssize_t len;
	while ((len = getline(&line, &cap, f)) != -1) {
		no++;
		if (strlen(line) != (size_t)len) { /* RC5 */
			bad++, *first = *first ? *first : no;
			fprintf(stderr, "mwt: %s:%d: a NUL byte\n", path, no);
			continue;
		}
		char *s = trim(line);
		if (!*s || *s == '!') /* RC2 */
			continue;
		char *colon = strchr(s, ':');
		if (!colon) {
			/* a bad line changes nothing (RC5) */
			bad++, *first = *first ? *first : no; /* RC5 */
			fprintf(stderr, "mwt: %s:%d: expected resource: value\n", path, no);
			continue;
		}
		*colon = '\0';
		char *key = trim(s), *value = trim(colon + 1);
		/* "Mwt*name*resource": '.' and '*' both separate, and the app_id
		 * between them may have dots of its own (RC2). */
		size_t prefix = strcspn(key, "*.");
		char *res = key + strlen(key);
		while (res > key && res[-1] != '*' && res[-1] != '.')
			res--;
		/* a blank inside the name, also in the app_id, is a bad line (RC2) */
		if (prefix != 3 || strncasecmp(key, "mwt", 3) || !key[prefix] || !*res ||
		    strpbrk(key, " \t")) {
			bad++, *first = *first ? *first : no; /* RC5 */
			fprintf(stderr, "mwt: %s:%d: expected Mwt*resource or "
				"Mwt*app-id*resource\n", path, no);
			continue;
		}
		int lvl = 0;
		if (res - key > (ptrdiff_t)prefix + 1) {
			char *name = key + prefix + 1;
			res[-1] = '\0';
			if (!app_id || strcasecmp(name, app_id)) {
				if (!all)
					continue; /* for another window (RC4) */
				lvl = 2;
			} else {
				lvl = 1;
			}
		}
		int r = 0;
		while (r < N_RES && strcasecmp(res, names[r]))
			r++;
		if (r == N_RES) {
			bad++, *first = *first ? *first : no; /* RC5 */
			fprintf(stderr, "mwt: %s:%d: unknown resource %s\n", path, no, res);
			continue;
		}
		if (r == URL_LAUNCHER) {
			size_t n = strlen(value);
			if (!n || n >= sizeof str[lvl]) {
				bad++, *first = *first ? *first : no; /* RC5 */
				fprintf(stderr, "mwt: %s:%d: urlLauncher: %s\n", path, no,
					n ? "too long" : "empty");
				continue;
			}
			memcpy(str[lvl], value, n + 1);
		} else if (r == MIN_CONTRAST) {
			char *end;
			double v = number(value, &end);
			if (end == value || *end || !(v >= 0 && v <= 21)) {
				bad++, *first = *first ? *first : no; /* RC5 */
				fprintf(stderr, "mwt: %s:%d: minimumContrast: not a number "
					"from 0 to 21: \"%s\"\n", path, no, value);
				continue;
			}
			num[lvl] = (float)v;
		} else if (!rc_color(value, &val[lvl][r])) {
			bad++, *first = *first ? *first : no; /* RC5 */
			fprintf(stderr, "mwt: %s:%d: %s: not a color: \"%s\" "
				"(#rrggbb, #rgb or rgb:rr/gg/bb)\n", path, no, names[r], value);
			continue;
		}
		set[lvl][r] = true;
	}
	*err = ferror(f) ? errno : 0;
	free(line);

	/* the app_id's lines over the global ones, as read in order (RC4) */
	bool cursor_set = false;
	uint32_t *out[N_RES] = { &c->fg, &c->bg, &c->cursor, &c->sel_fg, &c->sel_bg };
	for (int i = 0; i < 16; i++)
		out[COLOR0 + i] = &c->palette[i];
	for (int lvl = 0; lvl < 2; lvl++)
		if (set[lvl][MIN_CONTRAST])
			c->min_contrast = num[lvl];
	for (int lvl = 0; lvl < 2; lvl++)
		if (set[lvl][URL_LAUNCHER])
			memcpy(c->launcher, str[lvl], sizeof c->launcher);
	for (int r = 0; r < MIN_CONTRAST; r++) {
		for (int lvl = 0; lvl < 2; lvl++)
			if (set[lvl][r])
				*out[r] = val[lvl][r];
		if (r == CURSOR)
			cursor_set = set[0][r] || set[1][r];
	}
	/* RC6 */
	if (!cursor_set && (set[0][FG] || set[1][FG]))
		c->cursor = c->fg;
	return bad;
}

int rc_read(FILE *f, const char *path, const char *app_id, struct rc_colors *c, int *first,
	    int *err)
{
	return scan(f, path, app_id, c, first, false, err);
}

int rc_check(FILE *f, const char *path, int *first, int *err)
{
	struct rc_colors scratch = { 0 };
	return scan(f, path, NULL, &scratch, first, true, err);
}

/* RC13 */
int rc_open(const char *path, FILE **f)
{
	/* not blocking: a FIFO without a writer would hold the open */
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0)
		return errno;
	struct stat st;
	int e = fstat(fd, &st) ? errno : !S_ISREG(st.st_mode) ? RC_NOT_REGULAR : 0;
	if (!e && !(*f = fdopen(fd, "r")))
		e = errno;
	if (e)
		close(fd);
	return e;
}

const char *rc_error(int e)
{
	return e == RC_NOT_REGULAR ? "not a regular file" : strerror(e);
}

/* RC12 */
int rc_test(void)
{
	char path[RC_PATH_MAX];
	int rc = 0;
	FILE *f;
	int e;
	switch (rc_path(path, sizeof path)) {
	case RC_PATH_NONE:
		puts("no mwtrc: XDG_CONFIG_HOME and HOME are not set");
		break;
	case RC_PATH_LONG:
		puts("no mwtrc: its path is too long");
		break;
	case RC_PATH_OK:
		if ((e = rc_open(path, &f)) == ENOENT) {
			printf("no mwtrc at %s\n", path);
			break;
		}
		if (e) {
			fprintf(stderr, "mwt: %s: %s\n", path, rc_error(e));
			return 125;
		}
		int first, bad = rc_check(f, path, &first, &e);
		fclose(f);
		if (e) {
			fprintf(stderr, "mwt: %s: %s\n", path, rc_error(e));
			return 125;
		}
		if (!bad)
			printf("%s: ok\n", path);
		else
			printf("%s: %d bad line%s\n", path, bad, bad == 1 ? "" : "s");
		rc = bad ? 1 : 0;
		break;
	}
	/* what was said must have reached stdout */
	if (fflush(stdout) || ferror(stdout)) {
		fprintf(stderr, "mwt: stdout: %s\n", strerror(errno));
		return 125;
	}
	return rc;
}

/* One 8-bit sRGB channel, linearized; a table, as truecolor text can change
 * colors at every cell. */
static double lin(uint32_t v)
{
	static double table[256];
	static bool built;
	if (!built) {
		for (int i = 0; i < 256; i++) {
			double x = i / 255.0;
			table[i] = x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
		}
		built = true;
	}
	return table[v & 0xff];
}

static double luminance(uint32_t c)
{
	return 0.2126 * lin(c >> 16 & 0xff) + 0.7152 * lin(c >> 8 & 0xff) +
	       0.0722 * lin(c & 0xff);
}

/* either way round (RC7) */
double rc_contrast(uint32_t a, uint32_t b)
{
	double la = luminance(a), lb = luminance(b);
	return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

/* RC8 */
uint32_t rc_readable(uint32_t fg, uint32_t bg, const struct rc_colors *c)
{
	if (c->min_contrast <= 1 || fg == bg)
		return fg;
	double have = rc_contrast(fg, bg);
	if (have >= c->min_contrast)
		return fg;
	double with_fg = rc_contrast(c->fg, bg), with_bg = rc_contrast(c->bg, bg);
	uint32_t best = with_fg >= with_bg ? c->fg : c->bg;
	return fmax(with_fg, with_bg) > have ? best : fg;
}

/* Below this two colors read as one: white on #e5e5e5 is 1.27 (RC9). */
#define CURSOR_MIN_CONTRAST 1.5

uint32_t rc_cursor(uint32_t cursor, uint32_t fg, uint32_t bg, const struct rc_colors *c)
{
	if (rc_contrast(cursor, bg) >= CURSOR_MIN_CONTRAST)
		return cursor;
	if (rc_contrast(fg, bg) >= CURSOR_MIN_CONTRAST)
		return fg;
	uint32_t best = cursor;
	double have = rc_contrast(cursor, bg);
	uint32_t cand[3] = { fg, c->fg, c->bg };
	for (int i = 0; i < 3; i++)
		if (rc_contrast(cand[i], bg) > have) {
			best = cand[i];
			have = rc_contrast(cand[i], bg);
		}
	return best;
}

/* RC10 */
enum rc_path rc_path(char *buf, size_t size)
{
	const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	int n;
	if (xdg && *xdg)
		n = snprintf(buf, size, "%s/mwt/mwtrc", xdg);
	else if (home && *home)
		n = snprintf(buf, size, "%s/.config/mwt/mwtrc", home);
	else
		return RC_PATH_NONE;
	return n > 0 && (size_t)n < size ? RC_PATH_OK : RC_PATH_LONG;
}
