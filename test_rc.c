/* test_rc.c - mwtrc parsing, without a window: make check */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "rc.h"

static int fails;

#define CHECK(c) do { if (!(c)) { fails++; \
	fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const struct rc_colors defaults = { 0xdcdccc, 0x1e1e1e, 0xdcdccc, 0x1e1e1e, 0xa0a0a0, {
	0x1e1e1e, 0xcc6666, 0x8fa86a, 0xd8b45e, 0x6c8fb8, 0xa87cb0, 0x6aa8a0, 0xc8c8c8,
	0x5a5a5a, 0xe08080, 0xa8c88a, 0xf0d080, 0x90b0d8, 0xc89ad0, 0x8ac8c0, 0xf4f4f4 }, 3, "" };

static int last_bad, last_first; /* what rc_read said of the last run() */

/* text as an mwtrc, for app_id; what stderr got lands in err */
static struct rc_colors run(const char *text, const char *app_id, char *err, size_t errsize)
{
	struct rc_colors c = defaults;
	FILE *f = fmemopen((void *)text, strlen(text), "r");
	FILE *e = tmpfile();
	fflush(stderr);
	int saved = dup(2);
	dup2(fileno(e), 2);
	int first;
	last_bad = rc_read(f, "mwtrc", app_id, &c, &first);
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
	int first;
	rc_read(f, "mwtrc", "mwt", &own, &first);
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
	CHECK(strstr(err, "mwtrc:1: ") && strstr(err, "mwtrc:2: ") && strstr(err, "mwtrc:3: "));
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
	CHECK(rc_path(buf, sizeof(buf)) && !strcmp(buf, "/x/mwt/mwtrc"));
	setenv("XDG_CONFIG_HOME", "", 1);
	CHECK(rc_path(buf, sizeof(buf)) && !strcmp(buf, "/h/.config/mwt/mwtrc"));
	unsetenv("XDG_CONFIG_HOME");
	CHECK(rc_path(buf, sizeof(buf)) && !strcmp(buf, "/h/.config/mwt/mwtrc"));
	CHECK(!rc_path(buf, 10));
	/* exactly the path's length: no room for its NUL */
	CHECK(!rc_path(buf, strlen("/h/.config/mwt/mwtrc")));
	CHECK(rc_path(buf, strlen("/h/.config/mwt/mwtrc") + 1));
	/* an empty HOME is none: no path at the root */
	setenv("HOME", "", 1);
	CHECK(!rc_path(buf, sizeof(buf)));
	unsetenv("HOME");
	CHECK(!rc_path(buf, sizeof(buf)));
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

int main(void)
{
	test_color();
	test_read();
	test_contrast();
	test_cursor();
	test_path();
	test_launcher();
	if (fails) {
		fprintf(stderr, "test_rc: %d failed\n", fails);
		return 1;
	}
	puts("test_rc: all passed");
	return 0;
}
