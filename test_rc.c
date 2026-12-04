/* test_rc.c - mwtrc parsing, without a window: make check */
#define _XOPEN_SOURCE 700
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "rc.h"

static int fails;

#define CHECK(c) do { if (!(c)) { fails++; \
	fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const struct rc_colors defaults = { 0xdcdccc, 0x1e1e1e, 0xdcdccc, 0x1e1e1e, 0xa0a0a0, {
	0x1e1e1e, 0xcc6666, 0x8fa86a, 0xd8b45e, 0x6c8fb8, 0xa87cb0, 0x6aa8a0, 0xc8c8c8,
	0x5a5a5a, 0xe08080, 0xa8c88a, 0xf0d080, 0x90b0d8, 0xc89ad0, 0x8ac8c0, 0xf4f4f4 }, 3, "" };

/* a control or DEL inside the name, five in the app_id, one in the resource */
static const char controls[] = "Mwt*a\vb*foreground: #ffffff\n"
			       "Mwt*a\fb*foreground: #ffffff\n"
			       "Mwt*a\rb*foreground: #ffffff\n"
			       "Mwt*a\001b*foreground: #ffffff\n"
			       "Mwt*a\177b*foreground: #ffffff\n"
			       "Mwt*fore\fground: #ffffff\n";

static int last_bad, last_first, last_err; /* what rc_read said of the last run() */

/* len bytes of text as an mwtrc, for app_id; what stderr got lands in err */
static struct rc_colors run_n(const char *text, size_t len, const char *app_id, char *err,
			      size_t errsize)
{
	struct rc_colors c = defaults;
	FILE *f = fmemopen((void *)text, len, "r");
	FILE *e = tmpfile();
	fflush(stderr);
	int saved = dup(2);
	dup2(fileno(e), 2);
	int first;
	last_bad = rc_read(f, "mwtrc", app_id, &c, &first, &last_err);
	last_first = first;
	fflush(stderr);
	dup2(saved, 2);
	close(saved);
	rewind(e);
	size_t n = fread(err, 1, errsize - 1, e);
	err[n] = '\0';
	fclose(e);
	fclose(f);
	return c;
}

static struct rc_colors run(const char *text, const char *app_id, char *err, size_t errsize)
{
	return run_n(text, strlen(text), app_id, err, errsize);
}

/* RC1 */
static void test_color(void)
{
	uint32_t v = 1;
	CHECK(rc_color("#000040", &v) && v == 0x000040);
	CHECK(rc_color("#E5e5E5", &v) && v == 0xe5e5e5);
	CHECK(rc_color("#f80", &v) && v == 0xff8800);
	CHECK(rc_color("rgb:dc/dc/dc", &v) && v == 0xdcdcdc);
	CHECK(rc_color("rgb:f/0/8", &v) && v == 0xff0088);
	CHECK(rc_color("rgb:ffff/0000/8080", &v) && v == 0xff0080);
	v = 7;
	CHECK(!rc_color("", &v));
	CHECK(!rc_color("#00004", &v));
	CHECK(!rc_color("#0000400", &v));
	CHECK(!rc_color("#00004g", &v));
	CHECK(!rc_color("000040", &v));
	CHECK(!rc_color("rgb:dc/dc", &v));
	CHECK(!rc_color("rgb:dc/dc/dc/", &v));
	CHECK(!rc_color("rgb:12345/0/0", &v));
	CHECK(!rc_color("rgb:/0/0", &v));
	CHECK(!rc_color("indigo", &v));
	CHECK(!rc_color("#abcd", &v)); /* no alpha */
	CHECK(v == 7);
	/* the prefix ignores case, as XParseColor's does */
	CHECK(rc_color("RGB:ff/00/80", &v) && v == 0xff0080);
	/* 0x800 of 0xfff is 127.56: rounded, not cut */
	CHECK(rc_color("rgb:800/800/800", &v) && v == 0x808080);
}

/* RC2 to RC6 */
static void test_read(void)
{
	char err[1024];
	struct rc_colors c;

	c = run("", "mwt", err, sizeof(err));
	CHECK(!memcmp(&c, &defaults, sizeof(c)) && !*err);

	/* the IRIS Indigo colors; the cursor follows the text (RC2, RC6) */
	c = run("! winterm\n"
		"Mwt*foreground:   #e5e5e5\n"
		"  Mwt*background :#000040  \n", "mwt", err, sizeof(err));
	CHECK(c.fg == 0xe5e5e5 && c.bg == 0x000040 && c.cursor == 0xe5e5e5);
	CHECK(c.sel_fg == defaults.sel_fg && c.sel_bg == defaults.sel_bg && !*err);

	/* a cursorColor stays, wherever it is (RC6) */
	c = run("Mwt*cursorColor: #ff0000\nMwt*foreground: #000040\n", "mwt", err, sizeof(err));
	CHECK(c.fg == 0x000040 && c.cursor == 0xff0000);
	/* no foreground: the cursor of config.h */
	c = run("Mwt*background: #e5e5e5\n", "mwt", err, sizeof(err));
	CHECK(c.cursor == defaults.cursor);
	/* even where config.h's cursor is not its foreground */
	struct rc_colors own = defaults;
	own.cursor = 0x00ff00;
	const char *bg_only = "Mwt*background: #e5e5e5\n";
	FILE *f = fmemopen((void *)bg_only, strlen(bg_only), "r");
	int first, e;
	rc_read(f, "mwtrc", "mwt", &own, &first, &e);
	fclose(f);
	CHECK(own.cursor == 0x00ff00);
	/* a cursorColor for the app_id stays too */
	c = run("Mwt*indigo*cursorColor: #ff0000\nMwt*foreground: #000040\n", "indigo",
		err, sizeof(err));
	CHECK(c.fg == 0x000040 && c.cursor == 0xff0000);

	/* the app_id wins over the global line, before or after it, ignoring case
	 * (RC2, RC4) */
	const char *two = "Mwt*indigo*background: #dcdcdc\n"
			  "Mwt*background: #e5e5e5\n"
			  "mwt.Indigo.selectionBackground: #8080c0\n"
			  "MWT*selectionforeground: #ffffff\n";
	c = run(two, "INDIGO", err, sizeof(err));
	CHECK(c.bg == 0xdcdcdc && c.sel_bg == 0x8080c0 && c.sel_fg == 0xffffff && !*err);
	c = run(two, "mwt", err, sizeof(err));
	CHECK(c.bg == 0xe5e5e5 && c.sel_bg == defaults.sel_bg && c.sel_fg == 0xffffff);
	c = run(two, NULL, err, sizeof(err));
	CHECK(c.bg == 0xe5e5e5);

	/* later lines win; an app_id with dots (RC4) */
	c = run("Mwt*background: #111111\nMwt*background: #222222\n"
		"Mwt*org.x.Term*background: #333333\n", "org.x.term", err, sizeof(err));
	CHECK(c.bg == 0x333333);
	c = run("Mwt*background: #111111\nMwt*background: #222222\n", "mwt", err, sizeof(err));
	CHECK(c.bg == 0x222222);

	/* bad lines are named and skipped, the good ones still count (RC5) */
	c = run("Mwt*foreground #000040\n"
		"Xterm*background: #000000\n"
		"Mwt*: #000000\n"
		"Mwt*fontList: Sans\n"
		"Mwtx*background: #000000\n"
		"Mwt*background: indigo\n"
		"Mwt*background: #e5e5e5\n", "mwt", err, sizeof(err));
	CHECK(c.bg == 0xe5e5e5 && c.fg == defaults.fg);
	CHECK(strstr(err, "mwtrc:1: expected resource: value"));
	CHECK(strstr(err, "mwtrc:2: expected Mwt*resource"));
	CHECK(strstr(err, "mwtrc:3: expected Mwt*resource"));
	CHECK(strstr(err, "mwtrc:4: unknown resource fontList"));
	CHECK(strstr(err, "mwtrc:5: expected Mwt*resource"));
	CHECK(strstr(err, "mwtrc:6: background: not a color: \"indigo\""));
	CHECK(!strstr(err, "mwtrc:7"));
	/* and counted, the first named, for the toast */
	CHECK(last_bad == 6 && last_first == 1);
	c = run("Mwt*foreground: #ffffff\nMwt*x\n\nMwt*y: 1\n", "mwt", err, sizeof(err));
	CHECK(last_bad == 2 && last_first == 2);
	c = run("Mwt*y: 1\nMwt*x\n", "mwt", err, sizeof(err));
	CHECK(last_bad == 2 && last_first == 1); /* the first, whatever the next is */
	/* a blank inside the name, in the app_id or the resource: bad lines too,
	 * even for the window's own app_id (RC2, RC5) */
	c = run("Mwt*my app*foreground: #ffffff\n"
		"Mwt*fore ground: #ffffff\n"
		"Mwt*my\tapp*background: #ffffff\n", "my app", err, sizeof(err));
	CHECK(!memcmp(&c, &defaults, sizeof(c)));
	CHECK(strstr(err, "mwtrc:1: a blank or control character in the name: 0x20") &&
	      strstr(err, "mwtrc:2: a blank or control character in the name: 0x20") &&
	      strstr(err, "mwtrc:3: a blank or control character in the name: 0x09"));
	/* a control or DEL inside the name as well, as no app-id holds one: the
	 * line names no window, yet it is bad for every one (RC2, UTIL17) */
	c = run(controls, "mwt", err, sizeof(err));
	CHECK(!memcmp(&c, &defaults, sizeof(c)) && last_bad == 6 && last_first == 1);
	/* named with the byte, as an editor may not show it (RC5) */
	static const unsigned char bytes[] = { 0x0b, 0x0c, 0x0d, 0x01, 0x7f, 0x0c };
	for (int i = 0; i < 6; i++) {
		char want[80];
		snprintf(want, sizeof want, "mwtrc:%d: a blank or control character in the name: 0x%02x\n",
			 i + 1, bytes[i]);
		CHECK(strstr(err, want));
	}
	/* the first of several */
	run("Mwt*a\vb\fc*foreground: #ffffff\n", "mwt", err, sizeof(err));
	CHECK(strstr(err, "mwtrc:1: a blank or control character in the name: 0x0b\n"));
	/* bytes from 0x80 on are no controls: an app-id in UTF-8 has its lines */
	c = run("Mwt*\xc3\xa4pp*foreground: #ffffff\n", "\xc3\xa4pp", err, sizeof(err));
	CHECK(c.fg == 0xffffff && !*err && last_bad == 0);
	/* another window's lines are not checked */
	c = run("Mwt*other*fontList: Sans\n", "mwt", err, sizeof(err));
	CHECK(!*err && last_bad == 0 && last_first == 0);
	/* what lies between Mwt and the resource is the app_id, dots and '*'
	 * in it too, as -a takes them (UTIL17) */
	c = run("Mwt*a*b.c*foreground: #ffffff\n", "a*b.c", err, sizeof(err));
	CHECK(c.fg == 0xffffff && !*err);

	/* the palette, by the names xterm has; the rest stays (RC3) */
	c = run("Mwt*color0: #2e3750\n"
		"Mwt*Color4: #88bbe0\n"
		"Mwt*color15: rgb:e6/e8/ec\n"
		"Mwt*indigo*color4: #000080\n", "mwt", err, sizeof(err));
	CHECK(c.palette[0] == 0x2e3750 && c.palette[4] == 0x88bbe0 && c.palette[15] == 0xe6e8ec);
	CHECK(c.palette[1] == defaults.palette[1] && c.palette[14] == defaults.palette[14]);
	CHECK(c.fg == defaults.fg && c.cursor == defaults.cursor && !*err);
	c = run("Mwt*indigo*color4: #000080\nMwt*color4: #88bbe0\n", "indigo", err, sizeof(err));
	CHECK(c.palette[4] == 0x000080);
	/* only 0 to 15, written as xterm writes them */
	c = run("Mwt*color16: #000000\n"
		"Mwt*color04: #000000\n"
		"Mwt*color: #000000\n"
		"Mwt*color-1: #000000\n"
		"Mwt*color9: red\n", "mwt", err, sizeof(err));
	CHECK(!memcmp(&c, &defaults, sizeof(c)));
	CHECK(strstr(err, "mwtrc:1: unknown resource color16"));
	CHECK(strstr(err, "mwtrc:2: unknown resource color04"));
	CHECK(strstr(err, "mwtrc:3: unknown resource color\n"));
	CHECK(strstr(err, "mwtrc:4: unknown resource color-1"));
	CHECK(strstr(err, "mwtrc:5: color9: not a color: \"red\""));

	/* minimumContrast, a number and not a color; the app_id wins here too */
	c = run("Mwt*minimumContrast: 4.5\n", "mwt", err, sizeof(err));
	CHECK(c.min_contrast == 4.5f && c.fg == defaults.fg && !*err);
	c = run("Mwt*paper*minimumcontrast: 0\nMwt*minimumContrast: 7\n", "paper", err, sizeof(err));
	CHECK(c.min_contrast == 0 && !*err);
	c = run("Mwt*minimumContrast: #000000\n"
		"Mwt*minimumContrast: 22\n"
		"Mwt*minimumContrast: -1\n"
		"Mwt*minimumContrast: 3x\n"
		"Mwt*minimumContrast:\n"
		"Mwt*minimumContrast: nan\n", "mwt", err, sizeof(err));
	CHECK(c.min_contrast == defaults.min_contrast);
	for (int i = 1; i <= 6; i++) {
		char want[64];
		snprintf(want, sizeof(want), "mwtrc:%d: minimumContrast: not a number", i);
		CHECK(strstr(err, want));
	}

	/* a line longer than any buffer, and no newline at the end */
	char *big = malloc(70000);
	memset(big, ' ', 70000);
	memcpy(big, "Mwt*background:", 15);
	strcpy(big + 70000 - 9, "#abcdef");
	c = run(big, "mwt", err, sizeof(err));
	CHECK(c.bg == 0xabcdef && !*err);
	free(big);
}

static bool near(double a, double b)
{
	return a > b - 0.005 && a < b + 0.005;
}

/* paper from docs/mwtrc, where htop writes color0 on color2, color4 and color6
 * (RC7, RC8) */
static void test_contrast(void)
{
	CHECK(near(rc_contrast(0x000000, 0xffffff), 21));
	CHECK(near(rc_contrast(0xffffff, 0x000000), 21));
	CHECK(near(rc_contrast(0x777777, 0x777777), 1));
	CHECK(near(rc_contrast(0x38322b, 0xf6efe3), 11.07));
	CHECK(near(rc_contrast(0x38322b, 0x2a5e1e), 1.64));
	CHECK(near(rc_contrast(0x38322b, 0x0a7575), 2.30));
	CHECK(near(rc_contrast(0xf6efe3, 0x175d9b), 5.97));

	struct rc_colors paper = { .fg = 0x38322b, .bg = 0xf6efe3, .min_contrast = 3 };
	/* black on green, cyan, blue: the cream of the background */
	CHECK(rc_readable(0x38322b, 0x2a5e1e, &paper) == 0xf6efe3);
	CHECK(rc_readable(0x38322b, 0x0a7575, &paper) == 0xf6efe3);
	CHECK(rc_readable(0x38322b, 0x175d9b, &paper) == 0xf6efe3);
	/* text colors on the cream stay, color8 with 4.62 too */
	CHECK(rc_readable(0x706b64, 0xf6efe3, &paper) == 0x706b64);
	CHECK(rc_readable(0x38322b, 0xf6efe3, &paper) == 0x38322b);
	/* a light yellow of the 256 colors on the cream: the dark foreground */
	CHECK(rc_readable(0xffff5f, 0xf6efe3, &paper) == 0x38322b);
	/* the same color on itself hides text on purpose */
	CHECK(rc_readable(0x2a5e1e, 0x2a5e1e, &paper) == 0x2a5e1e);
	/* neither theme color does better: fg stays */
	struct rc_colors grey = { .fg = 0x787878, .bg = 0x767676, .min_contrast = 3 };
	CHECK(rc_readable(0x5f5f5f, 0x777777, &grey) == 0x5f5f5f);
	/* off at 1 and below */
	paper.min_contrast = 1;
	CHECK(rc_readable(0x38322b, 0x2a5e1e, &paper) == 0x38322b);
	paper.min_contrast = 0;
	CHECK(rc_readable(0x38322b, 0x2a5e1e, &paper) == 0x38322b);
	/* indigo3: white on its pastel blue, as mc draws its panels */
	struct rc_colors indigo3 = { .fg = 0xd8dbe0, .bg = 0x111c40, .min_contrast = 3 };
	CHECK(rc_readable(0xbec1c8, 0x88bbe0, &indigo3) == 0x111c40);
}

/* RC9 */
static void test_cursor(void)
{
	struct rc_colors def = { .fg = 0xdcdccc, .bg = 0x1e1e1e, .cursor = 0xdcdccc };
	struct rc_colors paper = { .fg = 0x38322b, .bg = 0xf6efe3, .cursor = 0x38322b };
	struct rc_colors indigo3 = { .fg = 0xd8dbe0, .bg = 0x111c40, .cursor = 0xd8dbe0 };
	/* the defaults: the cursor in the foreground color on the background */
	CHECK(rc_cursor(0xdcdccc, 0xdcdccc, 0x1e1e1e, &def) == 0xdcdccc);
	/* a reverse cell: on the foreground color, the cell's text color */
	CHECK(rc_cursor(0xdcdccc, 0x1e1e1e, 0xdcdccc, &def) == 0x1e1e1e);
	/* indigo3 on a status line in its foreground */
	CHECK(rc_cursor(0xd8dbe0, 0x111c40, 0xd8dbe0, &indigo3) == 0x111c40);
	/* close is as bad: a light grey bar, 1.27 */
	CHECK(rc_cursor(0xffffff, 0x000000, 0xe5e5e5, &def) == 0x000000);
	/* paper's dark cursor on green, 1.64, stands out enough */
	CHECK(rc_cursor(0x38322b, 0xf6efe3, 0x2a5e1e, &paper) == 0x38322b);
	/* both poor, the text color a little better (1.47): the theme's cream */
	CHECK(rc_cursor(0x38322b, 0x444444, 0x2a2a2a, &paper) == 0xf6efe3);
	/* white text on light grey (1.26) under the default cursor: its background */
	CHECK(rc_cursor(0xdcdccc, 0xffffff, 0xe5e5e5, &def) == 0x1e1e1e);
	/* text hidden in its own grey: the theme's dark background does most, 3.77
	 * against 3.15 for its foreground */
	CHECK(rc_cursor(0x777777, 0x787878, 0x787878, &def) == 0x1e1e1e);
	/* nothing does better than the cursor: it stays */
	struct rc_colors grey = { .fg = 0x787878, .bg = 0x787878, .cursor = 0x777777 };
	CHECK(rc_cursor(0x777777, 0x787878, 0x787878, &grey) == 0x777777);
	/* the reversed cell stands out (1.64) though the theme's cream would do
	 * more: as xterm, the cell's text color */
	CHECK(rc_cursor(0x2a5e1e, 0x38322b, 0x2a5e1e, &paper) == 0x38322b);
}

/* RC10 */
static void test_path(void)
{
	char buf[64];
	setenv("XDG_CONFIG_HOME", "/x", 1);
	setenv("HOME", "/h", 1);
	CHECK(rc_path(buf, sizeof(buf)) == RC_PATH_OK && !strcmp(buf, "/x/mwt/mwtrc"));
	setenv("XDG_CONFIG_HOME", "", 1);
	CHECK(rc_path(buf, sizeof(buf)) == RC_PATH_OK && !strcmp(buf, "/h/.config/mwt/mwtrc"));
	unsetenv("XDG_CONFIG_HOME");
	CHECK(rc_path(buf, sizeof(buf)) == RC_PATH_OK && !strcmp(buf, "/h/.config/mwt/mwtrc"));
	CHECK(rc_path(buf, 10) == RC_PATH_LONG);
	/* exactly the path's length: no room for its NUL */
	CHECK(rc_path(buf, strlen("/h/.config/mwt/mwtrc")) == RC_PATH_LONG);
	CHECK(rc_path(buf, strlen("/h/.config/mwt/mwtrc") + 1) == RC_PATH_OK);
	/* an empty HOME is none: no path at the root */
	setenv("HOME", "", 1);
	CHECK(rc_path(buf, sizeof(buf)) == RC_PATH_NONE);
	unsetenv("HOME");
	CHECK(rc_path(buf, sizeof(buf)) == RC_PATH_NONE);
}

/* urlLauncher (RC3 to RC5) */
static void test_launcher(void)
{
	char err[1024], longer[400];
	struct rc_colors c;

	/* not set: as it was */
	c = run("Mwt*foreground: #e5e5e5\n", "mwt", err, sizeof(err));
	CHECK(!*c.launcher && !*err);
	/* words and blanks inside stay, the blanks around go */
	c = run("Mwt*urlLauncher:   firefox  --new-tab  \n", "mwt", err, sizeof(err));
	CHECK(!strcmp(c.launcher, "firefox  --new-tab") && !*err);
	/* the app_id's wins, before or after; later lines win */
	const char *two = "Mwt*web*urlLauncher: chromium\nMwt*URLLAUNCHER: a\nMwt*urlLauncher: b\n";
	c = run(two, "web", err, sizeof(err));
	CHECK(!strcmp(c.launcher, "chromium") && !*err);
	c = run(two, "mwt", err, sizeof(err));
	CHECK(!strcmp(c.launcher, "b"));
	/* empty or too long: skipped with a message, the one before stays */
	c = run("Mwt*urlLauncher: a\nMwt*urlLauncher:\n", "mwt", err, sizeof(err));
	CHECK(!strcmp(c.launcher, "a") && strstr(err, "mwtrc:2: urlLauncher: empty"));
	memset(longer, 'x', sizeof longer - 1);
	longer[sizeof longer - 1] = '\0';
	char text[512];
	snprintf(text, sizeof text, "Mwt*urlLauncher: a\nMwt*urlLauncher: %.*s\n",
		 (int)sizeof c.launcher, longer);
	c = run(text, "mwt", err, sizeof(err));
	CHECK(!strcmp(c.launcher, "a") && strstr(err, "mwtrc:2: urlLauncher: too long"));
	snprintf(text, sizeof text, "Mwt*urlLauncher: %.*s\n", (int)sizeof c.launcher - 1, longer);
	c = run(text, "mwt", err, sizeof(err));
	CHECK(strlen(c.launcher) == sizeof c.launcher - 1 && !*err);
	/* a launcher is no color, and colors are not touched by it */
	CHECK(c.fg == defaults.fg && c.cursor == defaults.cursor);
}

/* What goes to fd between begin and end, into buf. */
struct grab { FILE *tmp; int saved, fd; };

static struct grab grab_begin(int fd)
{
	fflush(fd == 1 ? stdout : stderr);
	struct grab g = { tmpfile(), dup(fd), fd };
	dup2(fileno(g.tmp), fd);
	return g;
}

static void grab_end(struct grab g, char *buf, size_t size)
{
	fflush(g.fd == 1 ? stdout : stderr);
	dup2(g.saved, g.fd);
	close(g.saved);
	rewind(g.tmp);
	size_t n = fread(buf, 1, size - 1, g.tmp);
	buf[n] = '\0';
	fclose(g.tmp);
}

/* rc_check() of text, its stderr in err */
static int check_text(const char *text, int *first, char *err, size_t errsize)
{
	FILE *f = fmemopen((void *)text, strlen(text), "r");
	struct grab g = grab_begin(2);
	int e, bad = rc_check(f, "mwtrc", first, &e);
	grab_end(g, err, errsize);
	fclose(f);
	CHECK(!e);
	return bad;
}

/* A stream whose reads give text and then EIO: a pty whose other side went */
static FILE *pty_with(const char *text)
{
	int m = posix_openpt(O_RDWR | O_NOCTTY);
	CHECK(m >= 0 && grantpt(m) == 0 && unlockpt(m) == 0);
	int sl = m >= 0 ? open(ptsname(m), O_RDWR | O_NOCTTY) : -1;
	CHECK(sl >= 0);
	if (sl < 0) {
		if (m >= 0)
			close(m);
		return NULL;
	}
	CHECK(write(sl, text, strlen(text)) == (ssize_t)strlen(text));
	close(sl);
	return fdopen(m, "r");
}

/* RC11 */
static void test_check(void)
{
	char err[2048];
	int first, e;
	/* lines for other app-ids are checked too; rc_read() passes them over */
	const char *text = "Mwt*foreground: #e5e5e5\n"
			   "Mwt*other*background: nocolor\n"
			   "Mwt*x*bogus: #000000\n"
			   "! comment\n"
			   "Mwt*other*minimumContrast: 30\n"
			   "Mwt*web*urlLauncher:\n"
			   "nocolon\n";
	CHECK(check_text(text, &first, err, sizeof err) == 5 && first == 2);
	CHECK(strstr(err, "mwtrc:2: background: not a color") &&
	      strstr(err, "mwtrc:3: unknown resource bogus") &&
	      strstr(err, "mwtrc:5: minimumContrast") && strstr(err, "mwtrc:6: urlLauncher: empty") &&
	      strstr(err, "mwtrc:7: expected resource: value"));
	run(text, "mwt", err, sizeof err);
	CHECK(last_bad == 1 && last_first == 7 && !last_err);
	/* good lines for any app-id: none bad */
	CHECK(check_text("Mwt*a*foreground: #fff\nMwt*b.c*color4: rgb:1/2/3\n", &first, err,
			 sizeof err) == 0 && first == 0 && !*err);
	CHECK(check_text("", &first, err, sizeof err) == 0 && first == 0);
	/* a control in the name makes a bad line under -t too, as for any window (RC2) */
	CHECK(check_text(controls, &first, err, sizeof err) == 6 && first == 1);

	/* a read that fails: what came before it stands, a line it cut is none */
	FILE *f = pty_with("nocolon\nMwt*foreground: #e5e5e5\nMwt*background: #123");
	if (f) {
		struct grab g = grab_begin(2);
		int bad = rc_check(f, "pty", &first, &e);
		grab_end(g, err, sizeof err);
		CHECK(bad == 1 && first == 1 && e == EIO && strstr(err, "mwt: pty:1: expected"));
		fclose(f);
	}
	f = pty_with("Mwt*foreground: #e5e5e5\nMwt*background: #123");
	if (f) {
		struct rc_colors c = defaults;
		CHECK(rc_read(f, "pty", "mwt", &c, &first, &e) == 0 && e == EIO &&
		      c.fg == 0xe5e5e5 && c.bg == defaults.bg);
		fclose(f);
	}
	/* the read's own error: a directory read as a file */
	int fd = open(".", O_RDONLY);
	f = fd >= 0 ? fdopen(fd, "r") : NULL;
	CHECK(f);
	if (f) {
		CHECK(rc_check(f, ".", &first, &e) == 0 && e == EISDIR);
		fclose(f);
	}
}

/* RC13: the startup's toast */
static void test_toast(void)
{
	char buf[256];
	CHECK(!rc_toast(buf, sizeof buf, "/rc", 0, 0, 0));
	CHECK(rc_toast(buf, sizeof buf, "/rc", 1, 4, 0) &&
	      !strcmp(buf, "mwtrc: line 4 is bad and skipped"));
	CHECK(rc_toast(buf, sizeof buf, "/rc", 3, 2, 0) &&
	      !strcmp(buf, "mwtrc: 3 bad lines skipped, the first is line 2"));
	char want[160];
	snprintf(want, sizeof want, "/rc: %s", strerror(EIO));
	CHECK(rc_toast(buf, sizeof buf, "/rc", 0, 0, EIO) && !strcmp(buf, want));
	snprintf(want, sizeof want, "mwtrc: 2 bad lines skipped, the first is line 1; then /rc: %s",
		 strerror(EIO));
	CHECK(rc_toast(buf, sizeof buf, "/rc", 2, 1, EIO) && !strcmp(buf, want));
	CHECK(rc_toast(buf, sizeof buf, "/rc", 0, 0, RC_NOT_REGULAR) &&
	      !strcmp(buf, "/rc: not a regular file"));
}

/* localedef of source into dir/name, LOCPATH set to dir; false if it failed */
static bool make_locale(const char *dir, const char *name, const char *source)
{
	char src[600], out[600], cmd[1600];
	snprintf(src, sizeof src, "%s/%s.src", dir, name);
	snprintf(out, sizeof out, "%s/%s", dir, name);
	FILE *f = fopen(src, "w");
	if (!f)
		return false;
	fputs(source, f);
	fclose(f);
	/* -c: it warns of the categories left out */
	snprintf(cmd, sizeof cmd, "localedef -c -f UTF-8 -i '%s' '%s' >/dev/null 2>&1", src, out);
	(void)!system(cmd);
	unlink(src);
	setenv("LOCPATH", dir, 1);
	return true;
}

static void drop_locale(const char *dir, const char *name)
{
	char cmd[1200];
	snprintf(cmd, sizeof cmd, "rm -r '%s/%s'", dir, name); /* localedef writes a directory */
	(void)!system(cmd);
	unsetenv("LOCPATH");
}

/* A catalog for gettext at path: its header and one message id as str */
static bool write_mo(const char *path, const char *id, const char *str)
{
	const char *ids[2] = { "", id }, *strs[2] = { "Content-Type: text/plain; charset=UTF-8\n", str };
	uint32_t head[7] = { 0x950412de, 0, 2, 28, 28 + 16, 0, 28 + 32 }, at = head[6];
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	fwrite(head, 4, 7, f);
	for (int k = 0; k < 4; k++) {
		const char *s = k < 2 ? ids[k] : strs[k - 2];
		uint32_t e[2] = { (uint32_t)strlen(s), at };
		fwrite(e, 4, 2, f);
		at += e[0] + 1;
	}
	for (int k = 0; k < 4; k++) {
		const char *s = k < 2 ? ids[k] : strs[k - 2];
		fwrite(s, 1, strlen(s) + 1, f);
	}
	return fclose(f) == 0;
}

/* RC12, RC13: the errors in the C locale's words, also where libc's messages
 * are translated: a locale of our own and a libc.mo for EIO */
static void test_words(char *dir)
{
	CHECK(make_locale(dir, "msgs.UTF-8", "LC_CTYPE\ncopy \"POSIX\"\nEND LC_CTYPE\n"
			  "LC_MESSAGES\ncopy \"POSIX\"\nEND LC_MESSAGES\n"));
	char mo[700];
	snprintf(mo, sizeof mo, "%s/msgs.UTF-8/LC_MESSAGES/libc.mo", dir);
	CHECK(write_mo(mo, "Input/output error", "Lesen ging schief"));
	bindtextdomain("libc", dir);
	bool in = setlocale(LC_MESSAGES, "msgs.UTF-8") != NULL;
	CHECK(in && !strcmp(strerror(EIO), "Lesen ging schief"));
	if (in) {
		locale_t c = newlocale(LC_ALL_MASK, "C", (locale_t)0);
		CHECK(c);
		if (c) {
			char want[256], buf[256];
			CHECK(!strcmp(rc_error(EIO), strerror_l(EIO, c)));
			snprintf(want, sizeof want, "/rc: %s", strerror_l(EIO, c));
			CHECK(rc_toast(buf, sizeof buf, "/rc", 0, 0, EIO) && !strcmp(buf, want));
			freelocale(c);
		}
	}
	setlocale(LC_MESSAGES, "C");
	drop_locale(dir, "msgs.UTF-8");
}

/* RC5: a NUL byte, the number; RC2 and RC5 in locales that read otherwise */
static void test_nul_locale(char *dir)
{
	char err[1024];
	static const char nul[] = "Mwt*foreground: #fff\0junk\n\0Mwt*bogus: x\n! c\0x\n"
				  "Mwt*other*foreground: #fff\0\nMwt*background: #000\nMwt*cursorColor: #fff\0";
	struct rc_colors c = run_n(nul, sizeof nul - 1, "mwt", err, sizeof err);
	CHECK(last_bad == 5 && last_first == 1 && c.fg == defaults.fg && c.bg == 0 &&
	      c.cursor == defaults.cursor && strstr(err, "mwtrc:1: a NUL byte") &&
	      strstr(err, "mwtrc:2: a NUL byte") && strstr(err, "mwtrc:3: a NUL byte") &&
	      strstr(err, "mwtrc:4: a NUL byte") && strstr(err, "mwtrc:6: a NUL byte"));

	/* digits with at most one point and at most two after it */
	static const struct { const char *v; float want; } nums[] = {
		{ "4.5", 4.5f }, { "21", 21 }, { ".5", 0.5f }, { "4.", 4 }, { "0", 0 }, { "007", 7 },
		{ "0.25", 0.25f }, { "4.50", 4.5f }, { ".05", 0.05f }, { "21.00", 21 },
		{ "4.555", -1 }, { "0.001", -1 }, { "1.000", -1 }, { "0.00.", -1 }, { "1.00.5", -1 },
		{ "+4.5", -1 }, { "-0", -1 }, { "0x1p2", -1 }, { "4.5e0", -1 }, { "4.5.1", -1 },
		{ ".", -1 }, { "21.01", -1 }, { "4,5", -1 }, { "inf", -1 }, { "1 2", -1 },
	};
	char line[64];
	for (size_t i = 0; i < sizeof nums / sizeof *nums; i++) {
		snprintf(line, sizeof line, "Mwt*minimumContrast: %s\n", nums[i].v);
		c = run(line, "mwt", err, sizeof err);
		bool good = nums[i].want >= 0;
		if (last_bad != !good || c.min_contrast != (good ? nums[i].want : defaults.min_contrast)) {
			fprintf(stderr, "minimumContrast %s: %d bad, %g\n", nums[i].v, last_bad,
				c.min_contrast);
			CHECK(!"RC5 number");
		}
	}

	/* LC_NUMERIC with a comma, the rest POSIX's */
	CHECK(make_locale(dir, "comma.UTF-8", "LC_CTYPE\ncopy \"POSIX\"\nEND LC_CTYPE\n"
			  "LC_NUMERIC\ndecimal_point \"<U002C>\"\nthousands_sep \"\"\n"
			  "grouping -1\nEND LC_NUMERIC\n"));
	bool in = setlocale(LC_NUMERIC, "comma.UTF-8") != NULL;
	CHECK(in && strtod("4,5", NULL) == 4.5);
	if (in) {
		c = run("Mwt*minimumContrast: 4.5\n", "mwt", err, sizeof err);
		CHECK(last_bad == 0 && c.min_contrast == 4.5f);
		c = run("Mwt*minimumContrast: 4,5\n", "mwt", err, sizeof err);
		CHECK(last_bad == 1 && c.min_contrast == defaults.min_contrast);
	}
	setlocale(LC_NUMERIC, "C");
	drop_locale(dir, "comma.UTF-8");

	/* LC_CTYPE where I is no capital i, as in Turkish */
	char src[4096] = "LC_CTYPE\nupper <U0041>..<U005A>\nlower <U0061>..<U007A>;<U0131>\n"
			 "alpha <U0041>..<U005A>;<U0061>..<U007A>;<U0131>\ndigit <U0030>..<U0039>\n"
			 "space <U0020>;<U0009>;<U000A>;<U000B>;<U000C>;<U000D>\ntolower ";
	for (char u = 'A'; u <= 'Z'; u++) {
		size_t n = strlen(src);
		snprintf(src + n, sizeof src - n, "(<U%04X>,<U%04X>)%s", (unsigned)u,
			 u == 'I' ? 0x131u : (unsigned)(u - 'A' + 'a'), u < 'Z' ? ";" : "\nEND LC_CTYPE\n");
	}
	CHECK(make_locale(dir, "dotless.UTF-8", src));
	in = setlocale(LC_CTYPE, "dotless.UTF-8") != NULL;
	/* tolower(): ASan reads strcasecmp() as ASCII itself */
	CHECK(in && tolower('I') != 'i');
	if (in) {
		c = run("MWT*MINIMUMCONTRAST: 7\nMwt*INDIGO*foreground: #010203\n", "indigo", err,
			sizeof err);
		CHECK(last_bad == 0 && c.min_contrast == 7 && c.fg == 0x010203);
	}
	setlocale(LC_CTYPE, "C");
	drop_locale(dir, "dotless.UTF-8");
}

/* rc_test(), its exit code; stdout and stderr in out and err */
static int test_run(char *out, char *err, size_t size)
{
	struct grab go = grab_begin(1), ge = grab_begin(2);
	int rc = rc_test();
	grab_end(ge, err, size);
	grab_end(go, out, size);
	return rc;
}

static void put_file(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");
	CHECK(f);
	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

/* rc_test() with path as the mwtrc: its code, on stderr "mwt: PATH: what", nothing on stdout */
static void test_fails(const char *rc, const char *what, const char *label)
{
	char want[1200], out[1024], err[1200];
	snprintf(want, sizeof want, "mwt: %s: %s\n", rc, what);
	int code = test_run(out, err, sizeof out);
	if (code != 125 || *out || strcmp(err, want)) {
		fprintf(stderr, "%s: %d '%s' '%s'\n", label, code, out, err);
		CHECK(!"RC12 125");
	}
}

/* RC12, RC13 */
static void test_test(char *dir)
{
	char sub[560], rc[600], want[1200], out[8192], err[8192];
	snprintf(sub, sizeof sub, "%s/mwt", dir);
	snprintf(rc, sizeof rc, "%s/mwtrc", sub);
	setenv("XDG_CONFIG_HOME", dir, 1);
	setenv("HOME", "/nonexistent", 1);

	snprintf(want, sizeof want, "no mwtrc at %s\n", rc);
	CHECK(test_run(out, err, sizeof out) == 0 && !strcmp(out, want) && !*err);
	CHECK(mkdir(sub, 0700) == 0);
	/* a symlink to nothing is none too */
	CHECK(symlink("nothing-here", rc) == 0);
	CHECK(test_run(out, err, sizeof out) == 0 && !strcmp(out, want) && !*err);
	unlink(rc);
	put_file(rc, "! all good\nMwt*foreground: #e5e5e5\nMwt*other*background: #000\n");
	snprintf(want, sizeof want, "%s: ok\n", rc);
	CHECK(test_run(out, err, sizeof out) == 0 && !strcmp(out, want) && !*err);
	put_file(rc, "Mwt*foreground: #e5e5e5\nMwt*other*background: nocolor\n");
	snprintf(want, sizeof want, "%s: 1 bad line\n", rc);
	CHECK(test_run(out, err, sizeof out) == 1 && !strcmp(out, want));
	snprintf(want, sizeof want, "mwt: %s:2: background: not a color", rc);
	CHECK(strstr(err, want) == err);
	put_file(rc, "nocolon\nMwt*x*bogus: 1\n");
	snprintf(want, sizeof want, "%s: 2 bad lines\n", rc);
	CHECK(test_run(out, err, sizeof out) == 1 && !strcmp(out, want));
	/* through a symlink to a regular file */
	char real[600];
	snprintf(real, sizeof real, "%s/real", dir);
	CHECK(rename(rc, real) == 0 && symlink(real, rc) == 0);
	CHECK(test_run(out, err, sizeof out) == 1 && !strcmp(out, want));
	unlink(rc);
	unlink(real);

	/* stdout that cannot be written */
	put_file(rc, "Mwt*foreground: #e5e5e5\n");
	int full = open("/dev/full", O_WRONLY);
	CHECK(full >= 0);
	if (full >= 0) {
		struct grab ge = grab_begin(2);
		fflush(stdout);
		int saved = dup(1);
		dup2(full, 1);
		int code = rc_test();
		dup2(saved, 1);
		close(saved);
		close(full);
		clearerr(stdout);
		grab_end(ge, err, sizeof err);
		snprintf(want, sizeof want, "mwt: stdout: %s\n", strerror(ENOSPC));
		CHECK(code == 125 && !strcmp(err, want));
	}
	/* a pipe nobody reads: 125, not SIGPIPE; in a child, which that would end */
	int p[2];
	CHECK(pipe(p) == 0);
	close(p[0]);
	struct grab ge = grab_begin(2);
	fflush(stdout);
	pid_t kid = fork();
	if (!kid) {
		signal(SIGPIPE, SIG_DFL);
		dup2(p[1], 1);
		_exit(rc_test());
	}
	close(p[1]);
	int st = 0;
	CHECK(kid > 0 && waitpid(kid, &st, 0) == kid);
	grab_end(ge, err, sizeof err);
	snprintf(want, sizeof want, "mwt: stdout: %s\n", strerror(EPIPE));
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 125 && !strcmp(err, want));
	unlink(rc);

	/* a terminal as mwtrc: refused, and not made the session's terminal */
	int m = posix_openpt(O_RDWR | O_NOCTTY);
	CHECK(m >= 0 && grantpt(m) == 0 && unlockpt(m) == 0);
	if (m >= 0) {
		CHECK(symlink(ptsname(m), rc) == 0);
		pid_t pid = fork();
		if (!pid) {
			FILE *f;
			setsid(); /* a session without a terminal, as mwt started so */
			int e = rc_open(rc, &f);
			_exit(e == RC_NOT_REGULAR && open("/dev/tty", O_RDWR) < 0 ? 0 : 1);
		}
		int st;
		CHECK(pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && !WEXITSTATUS(st));
		close(m);
		unlink(rc);
	}

	/* not regular: a directory, a FIFO (without a writer), a device */
	CHECK(mkdir(rc, 0700) == 0);
	test_fails(rc, "not a regular file", "directory");
	rmdir(rc);
	CHECK(mkfifo(rc, 0600) == 0);
	test_fails(rc, "not a regular file", "FIFO");
	unlink(rc);
	CHECK(symlink("/dev/null", rc) == 0);
	test_fails(rc, "not a regular file", "device");
	unlink(rc);
	/* a read that fails: a regular file whose reads give EIO */
	CHECK(symlink("/proc/self/mem", rc) == 0);
	test_fails(rc, strerror(EIO), "/proc/self/mem");
	unlink(rc);
	/* cannot be opened: a symlink to itself, a file where a directory should be */
	CHECK(symlink("mwtrc", rc) == 0);
	test_fails(rc, strerror(ELOOP), "ELOOP");
	unlink(rc);
	put_file(rc, "");
	setenv("XDG_CONFIG_HOME", rc, 1);
	char under[700];
	snprintf(under, sizeof under, "%s/mwt/mwtrc", rc);
	test_fails(under, strerror(ENOTDIR), "ENOTDIR");
	unlink(rc);
	rmdir(sub);

	/* RC10: a path of 4095 bytes is one, of 4096 none; components that open() takes */
	char longer[RC_PATH_MAX + 8];
	size_t n = strlen("/mwt/mwtrc"), want_len = RC_PATH_MAX - 1 - n;
	strcpy(longer, "/nonexistent");
	while (strlen(longer) < want_len) {
		size_t at = strlen(longer), part = want_len - at - 1 > 200 ? 200 : want_len - at - 1;
		longer[at] = '/';
		memset(longer + at + 1, 'x', part);
		longer[at + 1 + part] = '\0';
	}
	CHECK(strlen(longer) + n == RC_PATH_MAX - 1);
	setenv("XDG_CONFIG_HOME", longer, 1);
	snprintf(want, sizeof want, "no mwtrc at %.20s", longer);
	CHECK(test_run(out, err, sizeof out) == 0 && !strncmp(out, want, strlen(want)) &&
	      strlen(out) == strlen("no mwtrc at \n") + RC_PATH_MAX - 1 && !*err);
	strcat(longer, "x");
	setenv("XDG_CONFIG_HOME", longer, 1);
	CHECK(test_run(out, err, sizeof out) == 0 && !strcmp(out, "no mwtrc: its path is too long\n") &&
	      !*err);
	unsetenv("XDG_CONFIG_HOME");
	unsetenv("HOME");
	CHECK(test_run(out, err, sizeof out) == 0 &&
	      !strcmp(out, "no mwtrc: XDG_CONFIG_HOME and HOME are not set\n") && !*err);
}

int main(void)
{
	/* a FIFO that held an open would hang the test: it fails instead (RC13) */
	alarm(120);
	test_color();
	test_read();
	test_contrast();
	test_cursor();
	test_path();
	test_launcher();
	test_check();
	test_toast();
	/* last, as they change the environment: in a directory of their own */
	char dir[512];
	const char *tmp = getenv("TMPDIR"); /* tests/mutants.py's, which it removes */
	snprintf(dir, sizeof dir, "%s/test_rc.XXXXXX", tmp && *tmp ? tmp : "/tmp");
	CHECK(mkdtemp(dir));
	test_nul_locale(dir);
	test_words(dir);
	test_test(dir);
	CHECK(rmdir(dir) == 0);
	if (fails) {
		fprintf(stderr, "test_rc: %d failed\n", fails);
		return 1;
	}
	puts("test_rc: all passed");
	return 0;
}
