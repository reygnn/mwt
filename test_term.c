/* test_term.c - term.c, what output does to the terminal, the selection and the
 * frames. The four modules it brings together are real; the compositor takes a frame
 * when a test says so: make check */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "term.h"
#include "tests/simfont.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* Checks what was drawn since the last SEEN(), in order: the first row of each
 * picture, with a * if something is selected. */
#define SEEN(want) do { checks++; if (strcmp(w.seen, want)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: drawn '%s', not '%s'\n", __FILE__, __LINE__, w.seen, want); } \
	w.seen[0] = '\0'; } while (0)

enum { CW = 7, CH = 11, ASCENT = 8, PAD = 2, COLS = 10, ROWS = 6 };
enum { W = COLS * CW + 2 * PAD, H = ROWS * CH + 2 * PAD };

static struct {
	struct vt *vt;
	struct sel *sel;
	struct draw *d;
	struct frame *f;
	struct term term;
	struct font font;
	struct draw_in in;
	uint32_t palette[256];
	struct look_colors col;
	uint32_t *mem[2];
	bool out;        /* the compositor still has the last frame */
	unsigned ended;  /* how often WAY_SEL_ENDS was told */
	char seen[200];
	char amid[80];   /* what was selected in the last of these pictures */
} w;

static bool picture(void *ud, int i, int pw, int ph)
{
	(void)ud;
	free(w.mem[i]);
	w.mem[i] = malloc((size_t)pw * ph * sizeof *w.mem[i]);
	if (!w.mem[i])
		abort();
	draw_picture_new(w.d, i, w.mem[i], ph, pw, ph);
	return true;
}

static void gone(void *ud, int i)
{
	(void)ud;
	free(w.mem[i]);
	w.mem[i] = NULL;
	draw_picture_gone(w.d, i);
}

static bool commit(void *ud, const struct draw_in *in, int i)
{
	(void)ud, (void)in, (void)i;
	w.out = true;
	return true;
}

static void commit_shown(void *ud) { (void)ud; }
static bool timer(void *ud, int ms) { (void)ud, (void)ms; return true; }
static void damage(void *ud, int x, int y, int dw, int dh)
{
	(void)ud, (void)x, (void)y, (void)dw, (void)dh;
}
static bool scroll(void *ud, int i, int off) { (void)ud, (void)i, (void)off; return false; }
static void took(void *ud, enum way way)
{
	(void)ud;
	w.ended += way == WAY_SEL_ENDS;
}
static void reply(void *ud, const char *b, size_t n) { (void)ud, (void)b, (void)n; }

static const char *row(int r)
{
	static char s[COLS + 1];
	int len;
	const struct cell *c = vt_abs_line(w.vt, vt_screen_abs(w.vt) + r, &len);
	int n = 0;
	for (int i = 0; i < len && i < COLS; i++) {
		s[i] = c[i].cp ? (char)c[i].cp : ' ';
		if (s[i] != ' ')
			n = i + 1;
	}
	s[n] = '\0';
	return s;
}

/* The compositor is done with its frame, and lets go of the picture before it. */
static void take(void)
{
	if (!w.out)
		return;
	w.out = false;
	frame_done(w.f);
	frame_released(w.f, 1 - draw_shown(w.d));
}

/* term.picture: draws a picture. If quick is set, the compositor is done with it at
 * once. */
static bool quick;
static void amid(void *ud)
{
	CHECK(ud == &w && frame_due(w.f));
	size_t n = strlen(w.seen);
	snprintf(w.seen + n, sizeof w.seen - n, "%s%s ", row(0), sel_active(w.sel) ? "*" : "");
	char *text = sel_text(w.vt, w.sel);
	snprintf(w.amid, sizeof w.amid, "%s", text ? text : "");
	free(text);
	CHECK(frame_draw(w.f, &w.in, W, H) == FRAME_DRAWN);
	if (quick)
		take();
}

/* One read of output, and what the loop does after it. */
static void say(const char *s)
{
	term_write(&w.term, s, strlen(s));
	term_written(&w.term);
}

/* Draws the frame at the end of a turn of the loop, and the compositor takes it. */
static void show(void)
{
	take();
	if (frame_due(w.f))
		frame_draw(w.f, &w.in, W, H);
	take();
}

static void begin(void)
{
	memset(&w, 0, sizeof w);
	w.font = (struct font){ .cw = CW, .ch = CH, .ascent = ASCENT };
	w.col = (struct look_colors){ .fg = 0xd8d8d8, .bg = 0x1c1c2c, .cursor = 0xffaa00, .min_contrast = 1 };
	look_palette(w.palette, w.col.palette);
	w.vt = vt_new(COLS, ROWS, 10, &(struct vt_callbacks){ .write = reply, .moved = term_moved,
		.renumber = term_renumber, .ud = &w.term });
	w.sel = sel_new();
	w.d = draw_new(&(struct draw_callbacks){ .damage = damage, .scroll = scroll, .way = took });
	if (!w.vt || !w.sel || !w.d)
		abort();
	vt_set_sync_stop(w.vt, true);
	w.f = frame_new(&(struct frame_callbacks){ .picture = picture, .gone = gone, .commit = commit,
		.commit_shown = commit_shown, .timer = timer }, w.d, w.vt);
	if (!w.f)
		abort();
	w.in = (struct draw_in){ .vt = w.vt, .sel = w.sel, .font = &w.font, .cw = CW, .ch = CH,
		.ascent = ASCENT, .pad = PAD, .palette = w.palette, .col = &w.col, .focused = true };
	w.term = (struct term){ .vt = w.vt, .sel = w.sel, .draw = w.d, .frame = w.f,
				.picture = amid, .ud = &w };
	quick = true;
}

static void end(void)
{
	frame_free(w.f);
	draw_free(w.d);
	sel_free(w.sel);
	vt_free(w.vt);
	free(w.mem[0]);
	free(w.mem[1]);
}

/* A window that shows six rows, "r0 ab" to "r5 ab", with nothing new. */
static void begin_shown(void)
{
	begin();
	say("r0 ab\r\nr1 ab\r\nr2 ab\r\nr3 ab\r\nr4 ab\r\nr5 ab");
	frame_configure(w.f);
	show();
	CHECK(draw_shown(w.d) >= 0 && !frame_due(w.f));
	SEEN("");
}

/* Selects from column ca of row ra to cb of rb, with so many clicks. With drag, the
 * button stays held. */
static void pick(int clicks, int ra, int ca, int rb, int cb, bool drag)
{
	int64_t top = vt_screen_abs(w.vt);
	for (int i = 0; i < clicks; i++)
		sel_press(w.vt, w.sel, 1000, top + ra, ca, 400);
	sel_drag(w.vt, w.sel, top + rb, cb);
	if (!drag)
		sel_let_go(w.sel);
	CHECK(sel_active(w.sel) || drag);
	frame_changed(w.f);
	show();
}

static bool selected(const char *want)
{
	char *s = sel_text(w.vt, w.sel);
	bool same = want ? s && !strcmp(s, want) : !s;
	if (!same)
		fprintf(stderr, "selected '%s', not '%s'\n", s ? s : "(none)", want ? want : "(none)");
	free(s);
	return same;
}

#define SET "\033[?2026h"
#define RESET "\033[?2026l"

/* MWT2, VT49. Which pictures are drawn in the middle of the output. */
static void test_pictures(void)
{
	begin_shown();
	say("\033[Hplain");
	SEEN(""); /* no picture ended here, so the loop draws */
	CHECK(frame_due(w.f));
	show();

	say(SET "\033[Hone  " RESET SET "\033[Htwo  ");
	SEEN("one ");
	CHECK(!strcmp(row(0), "two"));

	say("\033[Hthree" RESET "\033[Hfour " SET "\033[Hfive " RESET "\033[Hsix  ");
	SEEN("five ");
	CHECK(!strcmp(row(0), "six"));
	/* Two pictures in reads of their own are both drawn. */
	say(SET "\033[Hone  " RESET);
	say(SET "\033[Htwo  " RESET);
	SEEN("one two ");
	end();

	/* FRAME3. None is drawn while the compositor still has the last frame. The
	 * output is written all the same, and is drawn once the frame is done. */
	begin_shown();
	quick = false;
	say("\033[2J" SET "\033[H1" RESET SET "\033[H2");
	SEEN("1 ");
	say("\033[H3" RESET SET "\033[H4");
	SEEN("");
	CHECK(!strcmp(row(0), "4") && !frame_due(w.f));
	take();
	CHECK(frame_due(w.f));
	end();

	/* FRAME3. After a configure, a picture does not wait until the last frame is
	 * done, but only for a free buffer. */
	begin_shown();
	quick = false;
	say("\033[2J" SET "\033[H1" RESET SET "\033[H2");
	SEEN("1 ");
	frame_released(w.f, 1 - draw_shown(w.d));
	frame_configure(w.f);
	say("\033[H3" RESET SET "\033[H4");
	SEEN("3 ");
	end();

	/* Before the first configure there is no window to draw in. */
	begin();
	say(SET "1" RESET SET);
	SEEN("");
	end();
}

/* SEL18 */
static void test_overwritten(void)
{
	begin_shown();
	pick(1, 1, 0, 2, 4, false);
	say("\033[4;1Hx");
	CHECK(selected("r1 ab\nr2 ab"));
	say("\033[2;1Hx");
	CHECK(selected(NULL) && frame_due(w.f));
	end();

	begin_shown();
	pick(1, 1, 0, 2, 4, false);
	say(SET "\033[2;1Hx" RESET SET);
	SEEN("r0 ab ");
	end();

	begin_shown();
	pick(1, 1, 0, 2, 4, true); /* one being dragged stays, until the screen switches */
	say("\033[2;1Hx");
	CHECK(selected("x1 ab\nr2 ab"));
	say("\033[?1049h");
	CHECK(selected(NULL));
	end();

	/* What was written before the selection was made does not end it. */
	begin_shown();
	say("\033[2;1Hy" SET "\033[3;1Hy" RESET);
	pick(1, 1, 0, 2, 4, false);
	say("\033[5;1H");
	CHECK(selected("y1 ab\ny2 ab"));
	end();
}

/* SEL22 */
static void test_refit(void)
{
	begin_shown();
	pick(2, 2, 3, 2, 3, true);
	CHECK(selected("ab"));
	say("\033[3;6Hcd");
	CHECK(selected("abcd"));
	end();

	/* The picture in the middle of the output already shows it grown. */
	begin_shown();
	pick(2, 2, 3, 2, 3, true);
	say(SET "\033[3;6Hcd" RESET SET);
	CHECK(!strcmp(w.amid, "abcd"));
	int x, y;
	CHECK(draw_check(w.d, &w.in, &x, &y));
	CHECK(selected("abcd"));
	end();
}

/* SEL16, SEL19, SEL21, SEL26 */
static void test_moved(void)
{
	/* The screen scrolls into the history. */
	begin_shown();
	pick(1, 3, 0, 4, 4, false);
	say("\033[6;1H\r\n\n\n\n");
	CHECK(selected("r3 ab\nr4 ab") && w.ended == 0);
	end();

	/* Rows scroll within the screen. */
	begin_shown();
	pick(1, 3, 0, 3, 4, false);
	say("\033[2;5r\033[5;1H\n");
	CHECK(selected("r3 ab") && !strcmp(row(2), "r3 ab"));
	CHECK(w.ended == 0);
	/* And again in the same read, after a picture. */
	say("\033[1;1H" SET RESET "\033[5;1H\n");
	CHECK(!strcmp(row(1), "r3 ab") && selected("r3 ab"));
	end();

	/* The last row of the region scrolls up too. */
	begin_shown();
	pick(1, 4, 0, 4, 4, false);
	say("\033[2;5r\033[5;1H\n");
	CHECK(selected("r4 ab"));
	end();

	/* The first row of the selection scrolls away, and the others stay selected. */
	begin_shown();
	pick(1, 1, 0, 3, 4, false);
	say("\033[2;6r\033[6;1H\n");
	CHECK(selected("r2 ab\nr3 ab") && w.ended == 0);
	end();

	/* The selection reaches across the region's top, so it ends and its rows are
	 * drawn anew. */
	begin_shown();
	pick(1, 0, 0, 3, 4, false);
	say("\033[2;5r\033[5;1H\n");
	CHECK(selected(NULL) && w.ended == 1 && frame_due(w.f));
	show();
	int x, y;
	CHECK(draw_check(w.d, &w.in, &x, &y));
	end();

	/* All of the selection scrolled away, so there are no rows left to draw
	 * anew. */
	begin_shown();
	pick(1, 1, 0, 1, 4, false);
	say("\033[2;5r\033[5;1H\n");
	CHECK(selected(NULL) && w.ended == 0);
	end();

	/* The region scrolls into the history. What is below it keeps its place. */
	begin_shown();
	pick(1, 4, 0, 5, 4, false);
	say("\033[1;3r\033[3;1H\n\n");
	CHECK(selected("r4 ab\nr5 ab"));
	end();
	begin_shown(); /* new lines come in between its own */
	pick(1, 2, 0, 4, 4, false);
	say("\033[1;3r\033[3;1H\n");
	CHECK(selected(NULL) && frame_due(w.f));
	end();
}

/* SEL26. A line being dragged grew by the row above, which scrolls in the same read,
 * here after a picture. When the VT core knew only the old range, that row kept its
 * colors. */
static void test_hold_anew(void)
{
	begin_shown();
	pick(3, 4, 3, 4, 3, true);
	say(SET "\033[4;6Hcdefgh" RESET "\033[2;4r\033[4;1H\n");
	SEEN("r0 ab* ");
	show();
	int x, y;
	CHECK(draw_check(w.d, &w.in, &x, &y));
	end();
}

/* VT50. The VT core stops in the middle of much REP and leaves the rest to the
 * caller. A picture that ends before that is drawn as always. */
static void test_rep(void)
{
	/* The window is 10x6, and a REP writes 130 cells and the rest of a row. So
	 * 600 of them are enough to stop it. */
	static const char rep[] = "x\033[65535b";
	enum { REPS = 600, LEN = sizeof rep - 1, HEAD = sizeof SET - 1 + sizeof RESET - 1 + 10 };
	static char out[HEAD + REPS * LEN + 2];
	memcpy(out, SET "\033[Hpicture" RESET, HEAD);
	for (int i = 0; i < REPS; i++)
		memcpy(out + HEAD + i * LEN, rep, LEN);
	memcpy(out + HEAD + REPS * LEN, "\rz", 2);
	begin_shown();
	vt_set_work_stop(w.vt, true);
	size_t k = term_write(&w.term, out, sizeof out);
	SEEN("picture ");
	CHECK(k > HEAD && k < sizeof out && (k - HEAD) % LEN == 0);
	CHECK(term_write(&w.term, out + k, sizeof out - k) == sizeof out - k);
	term_written(&w.term);
	CHECK(row(ROWS - 1)[0] == 'z' && row(ROWS - 1)[1] == 'x');
	end();
}

/* CHECK7. It makes no difference where a read is split. */
static void test_split(void)
{
	static const char out[] = "\033[3;6Hcd" SET "\033[2;5r\033[5;1H\n" RESET "\033[1;3r\033[3;1H\nx" SET
				  "\033[r\033[6;1H\r\nnew" RESET SET "\033[2;1H\033[L";
	for (int drag = 0; drag < 2; drag++)
		for (int r = 0; r < ROWS; r++) {
			char *want = NULL;
			for (size_t at = 0; at < sizeof out; at++) {
				begin_shown();
				pick(1 + drag, r, 3, r, 4, drag);
				term_write(&w.term, out, at);
				if (at)
					term_written(&w.term);
				term_write(&w.term, out + at, sizeof out - 1 - at);
				term_written(&w.term);
				char *got = sel_text(w.vt, w.sel);
				if (!at) {
					want = got;
				} else {
					CHECK(got && want ? !strcmp(got, want) : got == want);
					free(got);
				}
				end();
			}
			free(want);
		}
}

int main(void)
{
	test_pictures();
	test_overwritten();
	test_refit();
	test_moved();
	test_hold_anew();
	test_rep();
	test_split();
	printf("test_term: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
