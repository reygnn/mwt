/* test_frame.c - frame.c, when a frame goes out and in which buffer. The drawing and
 * the VT core are real; the compositor and the timer do what a test says: make check */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frame_priv.h"
#include "tests/simfont.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* Checks what frame.c has called since the last ASKED(), in order. */
#define ASKED(want) do { checks++; if (strcmp(w.log, want)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: asked for '%s', not '%s'\n", __FILE__, __LINE__, w.log, want); } \
	w.log[0] = '\0'; } while (0)

enum { CW = 7, CH = 11, ASCENT = 8, PAD = 2, COLS = 8, ROWS = 3 };
enum { W = COLS * CW + 2 * PAD, H = ROWS * CH + 2 * PAD };

/* a window: its frames, the memory of its pictures, and what the callbacks answer */
static struct {
	struct vt *vt;
	struct sel *sel;
	struct draw *d;
	struct frame *f;
	struct font font;
	struct draw_in in;
	uint32_t palette[256];
	struct look_colors col;
	uint32_t *mem[2];
	bool no_memory, no_callback, no_timer;
	char log[200];
} w;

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

static bool picture(void *ud, int i, int pw, int ph)
{
	CHECK(ud == &w);
	asked("new%d ", i);
	if (w.no_memory)
		return false;
	free(w.mem[i]);
	w.mem[i] = malloc((size_t)pw * ph * sizeof *w.mem[i]);
	if (!w.mem[i])
		abort();
	draw_picture_new(w.d, i, w.mem[i], ph, pw, ph);
	return true;
}

static void gone(void *ud, int i)
{
	CHECK(ud == &w && draw_shown(w.d) == 1 - i);
	asked("gone%d ", i);
	free(w.mem[i]);
	w.mem[i] = NULL;
	draw_picture_gone(w.d, i);
}

static bool commit(void *ud, const struct draw_in *in, int i)
{
	CHECK(ud == &w && in == &w.in && draw_shown(w.d) == i);
	asked("out%d ", i);
	return !w.no_callback;
}

static void commit_shown(void *ud)
{
	CHECK(ud == &w);
	asked("commit ");
}

static bool timer(void *ud, int ms)
{
	CHECK(ud == &w);
	asked(ms ? "timer%d " : "stop ", ms);
	return !(ms && w.no_timer);
}

static void damage(void *ud, int x, int y, int dw, int dh)
{
	(void)ud, (void)x, (void)y, (void)dw, (void)dh;
}

static bool scroll(void *ud, int i, int off)
{
	(void)ud, (void)i, (void)off;
	return false;
}

static void took(void *ud, enum way way)
{
	(void)ud, (void)way;
}

static void reply(void *ud, const char *b, size_t n)
{
	(void)ud, (void)b, (void)n;
}

static void begin(void)
{
	memset(&w, 0, sizeof w);
	w.font = (struct font){ .cw = CW, .ch = CH, .ascent = ASCENT };
	w.col = (struct look_colors){ .fg = 0xd8d8d8, .bg = 0x1c1c2c, .cursor = 0xffaa00, .min_contrast = 1 };
	look_palette(w.palette, w.col.palette);
	w.vt = vt_new(COLS, ROWS, 10, &(struct vt_callbacks){ .write = reply });
	w.sel = sel_new();
	w.d = draw_new(&(struct draw_callbacks){ .damage = damage, .scroll = scroll, .way = took });
	if (!w.vt || !w.sel || !w.d)
		abort();
	w.f = frame_new(&(struct frame_callbacks){ .picture = picture, .gone = gone, .commit = commit,
		.commit_shown = commit_shown, .timer = timer, .ud = &w }, w.d, w.vt);
	if (!w.f)
		abort();
	w.in = (struct draw_in){ .vt = w.vt, .sel = w.sel, .font = &w.font, .cw = CW, .ch = CH,
		.ascent = ASCENT, .pad = PAD, .palette = w.palette, .col = &w.col, .focused = true };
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

/* A read of output, as far as it concerns the frames (term_written()). */
static void say(const char *s)
{
	vt_write(w.vt, s, strlen(s));
	frame_output(w.f);
}

static bool held(void)
{
	return vt_mode(w.vt) & MODE_SYNC;
}

static enum frame_result draw(void)
{
	return frame_draw(w.f, &w.in, W, H);
}

/* A window that shows its first picture, whose frame callback has come. */
static void begin_shown(void)
{
	begin();
	frame_configure(w.f);
	CHECK(draw() == FRAME_DRAWN);
	ASKED("new0 out0 ");
	frame_done(w.f);
	CHECK(!frame_due(w.f));
}

/* FRAME1 */
static void test_frame_buffer(void)
{
	static const struct {
		int last; bool busy0, busy1, sized0, sized1, acked; int want;
	} cases[] = {
		/* Both free: the one shown last, unless only the other one has the
		 * size. */
		{ 0, false, false, true, true, false, 0 },
		{ 1, false, false, true, true, false, 1 },
		{ 1, false, false, false, false, true, 1 },
		{ 0, false, false, true, false, false, 0 },
		/* Both free, and only the other one has the size. */
		{ 0, false, false, false, true, true, 1 },
		{ 1, false, false, true, false, false, 0 },
		/* One held: the free one. */
		{ 0, true, false, true, true, false, 1 },
		{ 1, false, true, true, true, true, 0 },
		/* One held: the free one, even if only the one held has the size. */
		{ 0, false, true, false, true, true, 0 },
		{ 0, true, false, true, false, false, 1 },
		/* None shown yet: the first free one. */
		{ -1, false, false, false, false, false, 0 },
		{ -1, true, false, false, false, false, 1 },
		{ -1, true, true, false, false, true, -1 },
		/* Both held after a configure: the one not shown, if it has another
		 * size. */
		{ 0, true, true, true, false, true, 1 },
		{ 1, true, true, false, true, true, 0 },
		/* But not if it has the new size already, nor without a configure. */
		{ 0, true, true, false, true, true, -1 },
		{ 0, true, true, true, false, false, -1 },
		{ 1, true, true, false, false, false, -1 },
	};
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		bool busy[2] = { cases[i].busy0, cases[i].busy1 };
		bool sized[2] = { cases[i].sized0, cases[i].sized1 };
		CHECK(frame_buffer(cases[i].last, busy, sized, cases[i].acked) == cases[i].want);
	}
}

/* FRAME2 */
static void test_sync_timer(void)
{
	unsigned armed = 0;
	CHECK(sync_timer(false, 0, &armed) == SYNC_OFF);
	CHECK(sync_timer(true, 1, &armed) == SYNC_ARM && armed == 1);
	CHECK(sync_timer(true, 1, &armed) == SYNC_KEEP && armed == 1);
	CHECK(sync_timer(false, 1, &armed) == SYNC_OFF);
	/* Reset and set again within one read: its time starts anew. */
	CHECK(sync_timer(true, 2, &armed) == SYNC_ARM && armed == 2);
	/* The timer or a resize resets it, and then output comes without a set. */
	CHECK(sync_timer(false, 2, &armed) == SYNC_OFF && armed == 2);
	CHECK(sync_timer(true, 3, &armed) == SYNC_ARM && armed == 3);
}

/* FRAME3, FRAME4, MWT4 */
static void test_due(void)
{
	begin();
	CHECK(!frame_configured(w.f) && !frame_due(w.f));
	say("a");
	frame_changed(w.f);
	CHECK(!frame_due(w.f) && !frame_due_done(w.f));
	frame_configure(w.f);
	CHECK(frame_configured(w.f) && frame_due(w.f) && frame_due_done(w.f));
	w.log[0] = '\0';
	CHECK(draw() == FRAME_DRAWN);
	ASKED("new0 out0 ");
	CHECK(!frame_due(w.f));
	say("b");
	CHECK(!frame_due(w.f) && !frame_due_done(w.f));
	frame_done(w.f);
	CHECK(frame_due(w.f) && frame_due_done(w.f));
	CHECK(draw() == FRAME_DRAWN);
	frame_done(w.f);
	CHECK(!frame_due(w.f) && !frame_due_done(w.f));
	frame_changed(w.f);
	CHECK(frame_due(w.f));
	CHECK(draw() == FRAME_NOTHING);

	/* A configure does not wait for the callback, but the output is read first. */
	frame_released(w.f, 0);
	say("c");
	CHECK(draw() == FRAME_DRAWN);
	CHECK(!frame_due(w.f));
	frame_configure(w.f);
	CHECK(frame_due(w.f) && !frame_due_done(w.f));
	frame_released(w.f, 1);
	CHECK(draw() == FRAME_DRAWN);
	/* The frame after it waits for the callback again. */
	say("d");
	CHECK(!frame_due(w.f));
	frame_done(w.f);
	CHECK(frame_due(w.f));

	/* If a frame gets no callback, the next one does not wait for it. */
	frame_released(w.f, 0);
	frame_released(w.f, 1);
	w.no_callback = true;
	CHECK(draw() == FRAME_DRAWN);
	say("e");
	CHECK(frame_due(w.f) && frame_due_done(w.f));
	end();
}

/* FRAME5 */
static void test_results(void)
{
	begin_shown();
	frame_changed(w.f);
	CHECK(draw() == FRAME_NOTHING);
	ASKED("");
	CHECK(!frame_due(w.f));
	/* A configure of the same size gets its commit, though nothing is new. */
	frame_configure(w.f);
	CHECK(draw() == FRAME_DRAWN);
	ASKED("new1 out1 ");
	frame_done(w.f);

	/* Both buffers are held: the frame stays due until one is free. */
	say("a");
	ASKED("stop ");
	CHECK(draw() == FRAME_NO_BUFFER && draw() == FRAME_NO_BUFFER);
	ASKED("");
	CHECK(frame_due(w.f) && draw_shown(w.d) == 1);
	frame_released(w.f, 0);
	CHECK(frame_due(w.f));
	CHECK(draw() == FRAME_DRAWN);
	ASKED("out0 ");
	CHECK(!frame_due(w.f));
	frame_done(w.f);
	/* The next picture goes into the buffer that is free. */
	say("b");
	frame_released(w.f, 1);
	CHECK(draw() == FRAME_DRAWN);
	ASKED("stop out1 ");
	frame_done(w.f);

	/* No memory for the new size: the picture shown stays, and the frame stays
	 * due. It does not wait for the callback, because of the configure. Both
	 * buffers are held, so the one not shown is made anew (FRAME1). */
	frame_configure(w.f);
	w.no_memory = true;
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_NO_BUFFER);
	ASKED("stop new0 ");
	CHECK(frame_due(w.f) && draw_shown(w.d) == 1);
	w.no_memory = false;
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_DRAWN);
	ASKED("stop new0 out0 ");
	/* The new buffer is held too. */
	frame_done(w.f);
	say("c");
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_NO_BUFFER);
	ASKED("stop ");
	/* A buffer that got no memory is not held. */
	frame_released(w.f, 1);
	ASKED("gone1 ");
	w.no_memory = true;
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_NO_BUFFER);
	ASKED("new1 ");
	w.no_memory = false;
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_DRAWN);
	ASKED("new1 out1 ");
	end();
}

static bool both_of(int pw, int ph)
{
	return draw_picture_is(w.d, 0, pw, ph) && draw_picture_is(w.d, 1, pw, ph);
}

/* FRAME8 */
static void test_gone(void)
{
	begin_shown();
	say("a");
	CHECK(draw() == FRAME_DRAWN);
	ASKED("stop new1 out1 ");
	frame_released(w.f, 0);
	frame_released(w.f, 1);
	ASKED("");
	CHECK(both_of(W, H));
	/* Both are free, and a frame of another size goes into the one shown. Then
	 * the other one is given back. */
	frame_configure(w.f);
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_DRAWN);
	ASKED("stop new1 out1 gone0 ");
	/* The one shown is kept when it is let go of, and there is no other to give
	 * back. */
	frame_released(w.f, 1);
	ASKED("");
	CHECK(draw_picture_is(w.d, 1, W + 1, H));
	end();

	/* The buffer of the old size is still held when the frame goes out. It is
	 * given back once it is let go of, without another frame. */
	begin_shown();
	frame_configure(w.f);
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_DRAWN);
	ASKED("stop new1 out1 ");
	frame_released(w.f, 0);
	ASKED("gone0 ");
	/* The other buffer is made anew while the one shown is held. */
	frame_done(w.f);
	say("b");
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_DRAWN);
	ASKED("stop new0 out0 ");
	CHECK(both_of(W + 1, H));
	end();

	/* A new size is acked but not drawn yet: the size of the picture shown
	 * counts. */
	begin_shown();
	say("c");
	CHECK(draw() == FRAME_DRAWN);
	ASKED("stop new1 out1 ");
	frame_configure(w.f);
	w.no_memory = true;
	frame_released(w.f, 0);
	CHECK(frame_draw(w.f, &w.in, W + 1, H) == FRAME_NO_BUFFER);
	ASKED("stop new0 ");
	CHECK(both_of(W, H));
	end();
}

/* FRAME7 */
static void test_hold(void)
{
	begin();
	say("\033[?2026ha");
	ASKED("timer1000 ");
	frame_configure(w.f);
	CHECK(draw() == FRAME_DRAWN && held());
	ASKED("new0 out0 ");
	frame_done(w.f);

	say("b");
	ASKED("");
	CHECK(frame_due(w.f));
	CHECK(draw() == FRAME_HELD && draw() == FRAME_HELD && held());
	ASKED("");
	CHECK(frame_due(w.f));
	say("\033[?2026l");
	ASKED("stop ");
	CHECK(draw() == FRAME_DRAWN);
	ASKED("new1 out1 ");

	/* MWT4. A configure gets one commit. That does not end the wait for the last
	 * frame's callback, which is still to come. */
	say("\033[?2026hc");
	frame_configure(w.f);
	CHECK(frame_due(w.f));
	CHECK(draw() == FRAME_HELD && held());
	ASKED("timer1000 commit ");
	CHECK(!frame_due(w.f));
	say("\033[?2026l");
	ASKED("stop ");
	CHECK(!frame_due(w.f));
	frame_released(w.f, 0);
	frame_done(w.f);
	CHECK(frame_due(w.f));
	CHECK(draw() == FRAME_DRAWN);
	ASKED("out0 ");
	end();
}

/* FRAME6 */
static void test_hold_ends(void)
{
	/* The timer starts once for a set, not again while 2026 is set, and anew
	 * after a reset. */
	begin_shown();
	say("\033[?2026ha");
	ASKED("timer1000 ");
	say("\033[?2026hb");
	ASKED("");
	say("\033[?2026l\033[?2026hc");
	ASKED("timer1000 ");
	CHECK(draw() == FRAME_HELD);
	frame_time_up(w.f);
	ASKED("stop ");
	CHECK(!held() && frame_due(w.f));
	CHECK(draw() == FRAME_DRAWN);
	ASKED("new1 out1 ");
	/* If nothing is held, the end of the time does nothing. */
	frame_done(w.f);
	frame_time_up(w.f);
	CHECK(!frame_due(w.f));
	end();

	/* The time also ends the hold if all that came is drawn already, as with the
	 * first picture. */
	begin();
	say("\033[?2026ha");
	frame_configure(w.f);
	CHECK(draw() == FRAME_DRAWN);
	frame_done(w.f);
	CHECK(held() && !frame_due(w.f));
	frame_time_up(w.f);
	CHECK(!held() && frame_due(w.f));
	end();

	/* A new size ends the hold, in width or height, and whether 2026 was set
	 * before it or after. */
	for (int i = 0; i < 4; i++) {
		int nw = W + (i & 1), nh = H + !(i & 1);
		begin_shown();
		if (i & 2)
			say("\033[?2026ha");
		frame_configure(w.f);
		if (!(i & 2))
			say("\033[?2026ha");
		ASKED("timer1000 ");
		CHECK(frame_draw(w.f, &w.in, nw, nh) == FRAME_DRAWN && !held());
		ASKED("stop new1 out1 ");
		/* A set that comes after that picture holds again. */
		frame_done(w.f);
		say("\033[?2026hb");
		CHECK(frame_draw(w.f, &w.in, nw, nh) == FRAME_HELD && held());
		end();
	}

	/* New cells end the hold too. */
	for (int i = 0; i < 2; i++) {
		begin_shown();
		say("\033[?2026ha");
		ASKED("timer1000 ");
		w.in.cw = w.font.cw = CW - (i == 0);
		w.in.ch = w.font.ch = CH - (i == 1);
		draw_cells_new(w.d, w.vt);
		frame_changed(w.f);
		CHECK(draw() == FRAME_DRAWN && !held());
		ASKED("stop new1 out1 ");
		frame_done(w.f);
		say("\033[?2026hb");
		CHECK(draw() == FRAME_HELD && held());
		end();
	}

	/* If the timer cannot be set, nothing is held, and 2026 is ignored from then
	 * on. */
	begin_shown();
	w.no_timer = true;
	say("\033[?2026ha");
	ASKED("timer1000 stop ");
	CHECK(!held() && draw() == FRAME_DRAWN);
	ASKED("new1 out1 ");
	say("\033[?2026hb");
	ASKED("stop ");
	CHECK(!held());
	end();
}

static void test_no_memory(void)
{
	no_calloc = true;
	struct frame *f = frame_new(&(struct frame_callbacks){ 0 }, NULL, NULL);
	no_calloc = false;
	CHECK(!f);
	frame_free(f);
}

int main(void)
{
	test_frame_buffer();
	test_sync_timer();
	test_due();
	test_results();
	test_gone();
	test_hold();
	test_hold_ends();
	test_no_memory();
	printf("test_frame: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
