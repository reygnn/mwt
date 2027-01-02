/* vtdump.c - feeds stdin to the VT core and prints its state as JSON, for
 * tests/terminfo.py and tests/xterm.py. Usage: vtdump cols rows < bytes */
#define _XOPEN_SOURCE 700
#include "vt_priv.h"

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>

static char reply[4096];
static size_t nreply;
static int bells;
static char title[1024];
static int titles; /* how often the title was set */

static void on_write(void *ud, const char *b, size_t n)
{
	(void)ud;
	for (size_t i = 0; i < n && nreply < sizeof reply; i++)
		reply[nreply++] = b[i];
}

static void on_bell(void *ud)
{
	(void)ud;
	bells++;
}

static void on_title(void *ud, const char *t)
{
	(void)ud;
	snprintf(title, sizeof title, "%s", t);
	titles++;
}

int main(int argc, char **argv)
{
	if (argc != 3)
		return 2;
	setlocale(LC_CTYPE, "C.UTF-8");
	struct vt_callbacks cb = { .write = on_write, .bell = on_bell, .title = on_title };
	struct vt *vt = vt_new(atoi(argv[1]), atoi(argv[2]), 100, &cb);
	if (!vt)
		return 1;
	static char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, stdin)) > 0)
		vt_write(vt, buf, n);

	static const struct { unsigned bit; const char *name; } modes[] = {
		{ MODE_APPCURSOR, "appcursor" }, { MODE_APPKEYPAD, "appkeypad" },
		{ MODE_AUTOWRAP, "autowrap" },
		{ MODE_INSERT, "insert" }, { MODE_HIDECURSOR, "hidecursor" },
		{ MODE_ALTSCREEN, "altscreen" }, { MODE_BRACKETED, "bracketed" },
		{ MODE_MOUSE_BTN, "mousebtn" }, { MODE_MOUSE_DRAG, "mousedrag" },
		{ MODE_MOUSE_ANY, "mouseany" }, { MODE_MOUSE_SGR, "mousesgr" },
		{ MODE_FOCUS, "focus" }, { MODE_SYNC, "sync" },
	};
	static const char *const styles[] = { "block", "underline", "bar" };

	printf("{\"cx\":%d,\"cy\":%d,\"wrapnext\":%s,\"top\":%d,\"bot\":%d,\"hist\":%d,\"bells\":%d,",
	       vt->c.x, vt->c.y, vt->c.wrapnext ? "true" : "false", vt->top, vt->bot,
	       vt->hist_count, bells);
	printf("\"style\":\"%s\",\"modes\":[", styles[vt->cursor_style]);
	const char *sep = "";
	for (size_t i = 0; i < sizeof modes / sizeof *modes; i++)
		if (vt->mode & modes[i].bit) {
			printf("%s\"%s\"", sep, modes[i].name);
			sep = ",";
		}
	/* Origin mode belongs to the cursor and is no mode bit. */
	if (vt->c.origin)
		printf("%s\"origin\"", sep);
	printf("],\"titles\":%d,\"title\":\"", titles);
	for (const char *p = title; *p; p++)
		printf("%02x", (unsigned char)*p);
	printf("\",\"reply\":\"");
	for (size_t i = 0; i < nreply; i++)
		printf("%02x", (unsigned char)reply[i]);
	printf("\",\"attrbits\":{\"bold\":%d,\"dim\":%d,\"italic\":%d,\"underline\":%d,"
	       "\"reverse\":%d,\"invisible\":%d,\"strike\":%d,\"wide\":%d,\"wdummy\":%d},",
	       ATTR_BOLD, ATTR_DIM, ATTR_ITALIC, ATTR_UNDERLINE,
	       ATTR_REVERSE, ATTR_INVISIBLE, ATTR_STRIKE, ATTR_WIDE, ATTR_WDUMMY);
	printf("\"defaultfg\":%u,\"defaultbg\":%u,\"rgbflag\":%u,", COL_DEFAULT_FG, COL_DEFAULT_BG, COL_RGB);
	/* Where the form of the underline is in attr. Its color is what
	 * vt_underline() returns. */
	printf("\"ulshift\":%d,\"cells\":[", ATTR_UL_SHIFT);
	for (int r = 0; r < vt->rows; r++) {
		printf("%s[", r ? "," : "");
		for (int x = 0; x < vt->cols; x++) {
			const struct cell *c = &vt->line[r]->c[x];
			printf("%s[%u,%u,%u,%u,%u]", x ? "," : "", c->cp, c->fg, c->bg, c->attr,
			       vt_underline(vt, *c));
		}
		printf("]");
	}
	printf("],\"wrap\":[");
	for (int r = 0; r < vt->rows; r++)
		printf("%s%d", r ? "," : "", vt->line[r]->wrap);
	/* G0 and G1, with 1 for the graphics, which of them is in use, and the tab
	 * stops. */
	printf("],\"charsets\":[%d,%d],\"gl\":%d,\"tabs\":[", vt->c.charset[0], vt->c.charset[1],
	       vt->c.gl);
	sep = "";
	for (int x = 0; x < vt->cols; x++)
		if (vt->tabs[x]) {
			printf("%s%d", sep, x);
			sep = ",";
		}
	printf("]}\n");
	vt_free(vt);
	return 0;
}
