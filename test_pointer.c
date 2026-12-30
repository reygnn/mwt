/* test_pointer.c - pointer.c, what the pointer over the window does, over the VT
 * core and the selection, with callbacks that note what they are asked: make check */
#include <linux/input-event-codes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pointer_priv.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* What pointer.c called since the last asked() is told, in order; ^ is ESC */
#define ASKED(want) do { checks++; if (strcmp(w.log, want)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: asked for '%s', not '%s'\n", __FILE__, __LINE__, w.log, want); } \
	w.log[0] = '\0'; } while (0)

enum { PAD = 2, CW = 10, CH = 20, COLS = 10, ROWS = 5, HIST = 50, DOUBLE_MS = 400 };

static struct {
	struct vt *vt;
	struct sel *sel;
	struct pointer *p;
	struct pointer_in in;
	uint32_t time;
	char log[1000];
} w;

/* calloc that fails, when asked */
void *__real_calloc(size_t n, size_t sz);
static bool no_calloc;
void *__wrap_calloc(size_t n, size_t sz) { return no_calloc ? NULL : __real_calloc(n, sz); }

static void asked(const char *fmt, ...)
{
	size_t n = strlen(w.log);
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(w.log + n, sizeof w.log - n, fmt, ap);
	va_end(ap);
}

static void bytes(char what, const char *s, size_t n)
{
	CHECK(n > 0);
	asked("%c", what);
	for (size_t i = 0; i < n; i++)
		asked("%c", s[i] == '\033' ? '^' : s[i]);
	asked(" ");
}

static void report(void *ud, const char *s, size_t n) { CHECK(ud == &w); bytes('r', s, n); }
static void key(void *ud, const char *s, size_t n) { CHECK(ud == &w); bytes('k', s, n); }
static void changed(void *ud) { CHECK(ud == &w); asked("new "); }
static void paste(void *ud) { CHECK(ud == &w); asked("paste "); }
static void timer(void *ud, bool on) { CHECK(ud == &w); asked(on ? "timer " : "stop "); }
static void copy(void *ud)
{
	CHECK(ud == &w);
	char *s = sel_text(w.vt, w.sel);
	asked("copy(%s) ", s ? s : "");
	free(s);
}
static void reply(void *ud, const char *b, size_t n) { (void)ud, (void)b, (void)n; }
static void title(void *ud, const char *s) { (void)ud, (void)s; }

static void say(const char *s)
{
	vt_write(w.vt, s, strlen(s));
}

/* ten numbered rows, the last five on the screen, and the pointer on its first cell */
static void begin(void)
{
	memset(&w, 0, sizeof w);
	const struct vt_callbacks vcb = { .write = reply, .title = title };
	w.vt = vt_new(COLS, ROWS, HIST, &vcb);
	w.sel = sel_new();
	const struct pointer_callbacks cb = { report, key, changed, copy, paste, timer, &w };
	const struct pointer_config cfg = { .wheel_lines = 3, .touchpad_step = 10, .double_ms = DOUBLE_MS };
	w.p = pointer_new(&cb, &cfg);
	if (!w.vt || !w.sel || !w.p)
		abort();
	w.in = (struct pointer_in){ .vt = w.vt, .sel = w.sel, .pad = PAD, .cw = CW, .ch = CH,
				    .height = ROWS * CH + 2 * PAD };
	say("r0 a\r\nr1 b\r\nr2 c\r\nr3 d\r\nr4 e\r\nr5 f\r\nr6 g\r\nr7 h\r\nr8 i\r\nr9 j");
	w.time = 1000;
	pointer_enter(w.p, &w.in, PAD, PAD);
	ASKED("");
}

static void end(void)
{
	ASKED("");
	pointer_free(w.p);
	sel_free(w.sel);
	vt_free(w.vt);
}

static void move(int col, int row)
{
	pointer_motion(w.p, &w.in, PAD + CW * col + CW / 2, PAD + CH * row + CH / 2);
}

/* ms after the event before */
static void button(uint32_t b, bool press, uint32_t ms)
{
	w.time += ms;
	pointer_button(w.p, &w.in, w.time, b, press);
}

/* a notch, as wlroots sends it */
static void wheel(unsigned axis, int n)
{
	pointer_axis_discrete(w.p, axis, n);
	pointer_axis(w.p, axis, 15 * n);
	pointer_frame(w.p, &w.in);
}

static void test_select(void) /* POINTER3, POINTER4 */
{
	begin();
	move(1, 1);
	ASKED(""); /* no button: nothing */
	button(BTN_LEFT, true, 0);
	ASKED("new ");
	move(3, 1);
	ASKED("new ");
	move(3, 1);
	ASKED(""); /* the end stays (SEL14) */
	button(BTN_LEFT, false, 10);
	ASKED("copy(6 g) ");
	move(0, 0);
	ASKED(""); /* let go: no drag */

	/* a click alone selects nothing, and nothing is copied */
	button(BTN_LEFT, true, 1000);
	button(BTN_LEFT, false, 10);
	ASKED("new ");
	/* a second, and a third: the word, the line */
	button(BTN_LEFT, true, 10);
	button(BTN_LEFT, false, 10);
	ASKED("new copy(r5) ");
	button(BTN_LEFT, true, 10);
	button(BTN_LEFT, false, 10);
	ASKED("new copy(r5 f) ");
	/* as late as double_ms is a click of its own */
	button(BTN_LEFT, true, 2 * DOUBLE_MS);
	button(BTN_LEFT, false, 0);
	button(BTN_LEFT, true, DOUBLE_MS);
	button(BTN_LEFT, false, 0);
	ASKED("new new ");

	/* Shift: with nothing selected it begins one, then it extends it */
	w.in.mods = VT_MOD_SHIFT;
	move(1, 2);
	button(BTN_LEFT, true, 1000);
	move(0, 2);
	button(BTN_LEFT, false, 10);
	ASKED("new new copy(r7) ");
	move(3, 3);
	button(BTN_LEFT, true, 1000);
	button(BTN_LEFT, false, 10);
	ASKED("new copy(7 h\nr8 i) ");
	w.in.mods = VT_MOD_CTRL; /* another modifier is none */
	button(BTN_LEFT, true, 1000);
	button(BTN_LEFT, false, 10);
	ASKED("new ");

	w.in.mods = 0;
	button(BTN_MIDDLE, true, 10);
	ASKED("paste ");
	button(BTN_MIDDLE, false, 10);
	ASKED("");
	button(BTN_RIGHT, true, 10);
	button(BTN_RIGHT, false, 10);
	button(BTN_SIDE, true, 10);
	button(BTN_SIDE, false, 10);
	button(BTN_TASK, true, 10);
	end();
}

static void test_program(void) /* POINTER3, INPUT21 to INPUT25 */
{
	begin();
	say("\033[?1002;1006h");
	move(1, 1);
	button(BTN_LEFT, true, 0);
	move(2, 1);
	pointer_motion(w.p, &w.in, PAD + CW * 2 + 1, PAD + CH + 1);
	button(BTN_LEFT, false, 10);
	ASKED("r^[<0;2;2M r^[<32;3;2M r^[<0;3;2m ");
	w.in.mods = VT_MOD_CTRL;
	button(BTN_SIDE, true, 10);
	w.in.mods = 0;
	button(BTN_SIDE, false, 10);
	ASKED("r^[<144;3;2M r^[<128;3;2m ");
	button(BTN_MIDDLE, true, 10);
	button(BTN_MIDDLE, false, 10);
	ASKED("r^[<1;3;2M r^[<1;3;2m "); /* and no paste */

	/* Shift takes the mouse back, for a press and all that follows it */
	w.in.mods = VT_MOD_SHIFT;
	move(0, 0);
	button(BTN_LEFT, true, 1000);
	w.in.mods = 0;
	move(1, 0);
	button(BTN_LEFT, false, 10);
	ASKED("new new copy(r5) ");

	/* the mode gone while it is held: no report, no selection */
	button(BTN_LEFT, true, 1000);
	ASKED("r^[<0;2;1M ");
	say("\033[?1002l");
	move(4, 4);
	button(BTN_LEFT, false, 10);
	ASKED("");
	end();
}

/* A button the program holds beside one it does not: the moves are its own, with
 * the code of its button, and the drag stands still (INPUT23, INPUT25) */
static void test_both(void)
{
	begin();
	say("\033[?1002;1006h");
	w.in.mods = VT_MOD_SHIFT;
	button(BTN_LEFT, true, 1000);
	move(1, 0);
	w.in.mods = 0;
	button(BTN_RIGHT, true, 10);
	ASKED("new new r^[<2;2;1M ");
	move(3, 0);
	ASKED("r^[<34;4;1M ");
	button(BTN_RIGHT, false, 10);
	ASKED("r^[<2;4;1m ");
	button(BTN_LEFT, false, 10);
	ASKED("copy(r5) ");
	end();
}

/* The rows marked since the last call, one bit a row */
static unsigned marked(void)
{
	unsigned rows = 0;
	for (int r = 0; r < ROWS; r++) {
		rows |= (unsigned)vt_marked(w.vt, r) << r;
		vt_drawn(w.vt, r);
	}
	return rows;
}

/* The rows a selection had and those it has are drawn anew (SEL10) */
static void test_marks(void)
{
	begin();
	button(BTN_LEFT, true, 1000);
	move(1, 3);
	button(BTN_LEFT, false, 10);
	marked();
	move(1, 1);
	w.in.mods = VT_MOD_SHIFT;
	button(BTN_LEFT, true, 1000); /* shorter: those it had */
	CHECK(marked() == 0x0f);
	button(BTN_LEFT, false, 10);
	move(1, 2);
	button(BTN_LEFT, true, 1000); /* longer: those it has */
	CHECK(marked() == 0x07);
	button(BTN_LEFT, false, 10);
	w.in.mods = 0;
	button(BTN_LEFT, true, 1000); /* another in its place */
	CHECK(marked() == 0x07);
	button(BTN_LEFT, false, 10);
	w.log[0] = '\0';
	end();
}

static void test_leave(void) /* POINTER1 */
{
	begin();
	say("\033[?1000;1006h");
	move(4, 1);
	button(BTN_BACK, true, 0);
	button(BTN_RIGHT, true, 0);
	button(BTN_LEFT, true, 0);
	w.log[0] = '\0';
	pointer_leave(w.p, &w.in);
	ASKED("r^[<0;5;2m r^[<2;5;2m r^[<131;5;2m ");
	pointer_leave(w.p, &w.in);
	ASKED(""); /* nothing is held any more */
	pointer_enter(w.p, &w.in, PAD, PAD);
	button(BTN_LEFT, false, 10);
	ASKED("");

	/* a drag ends, and is copied */
	say("\033[?1000l");
	button(BTN_LEFT, true, 1000);
	move(1, 0);
	ASKED("new new ");
	pointer_leave(w.p, &w.in);
	ASKED("copy(r5) ");
	pointer_enter(w.p, &w.in, PAD, PAD + 3 * CH);
	move(3, 3);
	ASKED("");
	end();

	/* one past the text: the next tick scrolls no more */
	begin();
	button(BTN_LEFT, true, 0);
	pointer_motion(w.p, &w.in, PAD, -5);
	pointer_tick(w.p, &w.in);
	w.log[0] = '\0';
	pointer_leave(w.p, &w.in);
	int view = vt_view(w.vt);
	pointer_tick(w.p, &w.in);
	CHECK(view == 1 && vt_view(w.vt) == view);
	ASKED("copy(r4 e\nr) stop ");
	end();
}

static void test_resized(void) /* POINTER2 */
{
	begin();
	say("\033[?1000;1006h");
	move(9, 4);
	if (!vt_resize(w.vt, 4, 2))
		abort();
	pointer_resized(w.p, &w.in);
	button(BTN_LEFT, true, 0);
	button(BTN_LEFT, false, 0);
	ASKED("r^[<0;4;2M r^[<0;4;2m ");
	w.in.cw = 2 * CW; /* larger cells under it */
	move(1, 0);
	w.in.cw = CW;
	pointer_resized(w.p, &w.in);
	CHECK(w.p->col == 1);
	/* one that is not over the window has no cell */
	pointer_leave(w.p, &w.in);
	w.in.cw = 1;
	pointer_resized(w.p, &w.in);
	CHECK(w.p->col == 1);
	end();
}

static void test_drag_scroll(void) /* POINTER5 */
{
	begin();
	move(1, 0);
	button(BTN_LEFT, true, 0);
	pointer_motion(w.p, &w.in, PAD + CW, -5);
	ASKED("new timer new ");
	pointer_motion(w.p, &w.in, PAD + CW, -6);
	pointer_motion(w.p, &w.in, PAD + CW, -7);
	CHECK(vt_view(w.vt) == 0); /* moves do not scroll, and the timer is not set anew */
	ASKED("");
	pointer_tick(w.p, &w.in);
	pointer_tick(w.p, &w.in);
	CHECK(vt_view(w.vt) == 2);
	ASKED("new new ");
	/* back over the text: the next tick is the last */
	move(1, 1);
	ASKED("new ");
	pointer_tick(w.p, &w.in);
	CHECK(vt_view(w.vt) == 2);
	ASKED("stop ");
	/* and it begins again, to the end of the history */
	pointer_motion(w.p, &w.in, PAD + CW, -5);
	ASKED("timer new ");
	for (int i = 0; i < 3; i++)
		pointer_tick(w.p, &w.in);
	CHECK(vt_view(w.vt) == 5);
	ASKED("new new new ");
	pointer_tick(w.p, &w.in);
	ASKED("stop ");
	/* below it, forward */
	pointer_motion(w.p, &w.in, PAD + CW, w.in.height + 5);
	pointer_tick(w.p, &w.in);
	CHECK(vt_view(w.vt) == 4);
	ASKED("timer new new ");
	/* the grid is another: the selection ends, and the drag with it (SEL20) */
	if (!vt_resize(w.vt, COLS - 1, ROWS))
		abort();
	sel_resized(w.vt, w.sel);
	pointer_tick(w.p, &w.in);
	ASKED("stop ");
	button(BTN_LEFT, false, 0);
	end();
}

static void test_wheel(void) /* POINTER6, POINTER7 */
{
	begin();
	wheel(0, -1);
	CHECK(vt_view(w.vt) == 3);
	wheel(0, 1);
	CHECK(vt_view(w.vt) == 0);
	w.in.mods = VT_MOD_SHIFT;
	wheel(0, -1);
	CHECK(vt_view(w.vt) == ROWS - 1);
	wheel(0, 1);
	CHECK(vt_view(w.vt) == 0);
	w.in.mods = 0;
	ASKED("new new new new ");
	wheel(1, 1);
	ASKED("");

	/* pixels, a step in two frames; the finger off ends what is left (INPUT31) */
	pointer_axis(w.p, 0, -6);
	pointer_frame(w.p, &w.in);
	ASKED("");
	pointer_axis(w.p, 0, -6);
	pointer_frame(w.p, &w.in);
	ASKED("new ");
	pointer_axis(w.p, 0, -7);
	pointer_axis_stop(w.p, 0);
	pointer_frame(w.p, &w.in);
	pointer_axis(w.p, 0, -7);
	pointer_frame(w.p, &w.in);
	CHECK(vt_view(w.vt) == 3);
	ASKED("");

	say("\033[?1049h");
	wheel(0, 1);
	ASKED("k^[B k^[B k^[B ");
	wheel(0, -1);
	ASKED("k^[A k^[A k^[A ");
	say("\033[?1000;1006h");
	move(2, 1);
	wheel(0, -2);
	ASKED("r^[<64;3;2M r^[<64;3;2M ");
	wheel(1, 1);
	ASKED("r^[<67;3;2M r^[<67;3;2m ");
	wheel(1, -1);
	ASKED("r^[<66;3;2M r^[<66;3;2m ");
	w.in.mods = VT_MOD_SHIFT;
	wheel(0, 1);
	end();
}

static void test_no_memory(void)
{
	no_calloc = true;
	struct pointer *p = pointer_new(&(struct pointer_callbacks){ 0 }, &(struct pointer_config){ 0 });
	no_calloc = false;
	CHECK(!p);
	pointer_free(p); /* as free() */
}

int main(void)
{
	test_select();
	test_program();
	test_both();
	test_marks();
	test_leave();
	test_resized();
	test_drag_scroll();
	test_wheel();
	test_no_memory();
	printf("test_pointer: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
