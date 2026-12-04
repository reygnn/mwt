/* fuzz_sel.c - coverage-guided fuzzing of the selection over the VT core,
 * with libFuzzer: what read_pty() does with a read, done by sel.c against the
 * VT core's callbacks.
 *
 * The first six bytes pick the screen (main or alternate), the selection (done
 * or dragged, by characters, words or lines, its anchor and end among the
 * history's last rows and the screen) and the press before a double click.
 * The rest is the program's output. It goes into three terminals: one read,
 * reads whose lengths come from the input itself, a byte a read. Each read as
 * read_pty() takes it: the callbacks move or end the selection, SEL18 ends it,
 * then counting starts anew. Then:
 *
 *   - the three end the same: a selection that ended ended in each, one that
 *     did not is the same in each, and so is the press before (CHECK7);
 *   - a selection by lines that is done and stayed copies lines it held, a
 *     run of them in their order: every row starts out with a text of its own
 *     (SEL18, SEL19);
 *   - sel_range() and sel_text() come back: libFuzzer's -timeout catches one
 *     that does not, as the cut word that counted down from INT_MAX did.
 *
 * Sanitizers catch the rest.
 *
 *   make fuzz FUZZ=sel            ten minutes, corpus in tests/fuzz/sel
 *   ./fuzz_sel tests/fuzz/sel/crash-…   replay one finding (needs clang)
 *
 * Built with -DFUZZ_STANDALONE it needs no clang: `make check` runs it over
 * tests/fuzz-sel-regress, the findings kept for good. How to keep one is in
 * tests/fuzz_vt.c. */
#define _XOPEN_SOURCE 700
#include "sel.h"
#include "vt.h"

#include <limits.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COLS 12
#define ROWS 8
#define HIST 40
#define PRE 30 /* rows written before: some go into the history */

struct run {
	struct vt *vt;
	struct sel sel;
	struct clicks clicks;
};

static struct run *cur; /* the run the callbacks are for */

static void on_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	sel_clicks_moved(&cur->clicks, lo, hi, n);
	if (sel_moved(&cur->sel, cur->vt, lo, hi, n) == SEL_ENDS)
		cur->sel.active = cur->sel.dragging = false;
}

static void on_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	sel_renumber_line(&cur->clicks.abs, from, n);
	if (sel_renumber(&cur->sel, from, n))
		cur->sel.active = cur->sel.dragging = false;
}

static void on_write(void *ud, const char *b, size_t n)
{
	(void)ud, (void)b, (void)n;
}

/* a terminal with rows "r000" to "r029" written, the alternate screen with
 * "a00" to "a07" too, as one read; then counted anew */
static void start(struct run *r, bool alt)
{
	static const struct vt_callbacks cb = { .write = on_write, .moved = on_moved,
						.renumber = on_renumber };
	r->vt = vt_new(COLS, ROWS, HIST, &cb);
	if (!r->vt)
		abort();
	char b[32];
	for (int i = 0; i < PRE; i++) {
		int n = snprintf(b, sizeof b, "%sr%03d", i ? "\r\n" : "", i);
		vt_write(r->vt, b, (size_t)n);
	}
	if (alt) {
		vt_write(r->vt, "\033[?1049h", 8);
		for (int i = 0; i < ROWS; i++) {
			int n = snprintf(b, sizeof b, "\033[%d;1Ha%02d", i + 1, i);
			vt_write(r->vt, b, (size_t)n);
		}
	}
	vt_changed_start(r->vt);
}

/* one read, as read_pty() takes it */
static void read_one(struct run *r, const uint8_t *d, size_t n)
{
	cur = r;
	vt_write(r->vt, (const char *)d, n);
	if (sel_overwritten(&r->sel, r->vt))
		r->sel.active = r->sel.dragging = false;
	vt_changed_start(r->vt);
}

static bool on(const struct sel *s)
{
	return s->active || s->dragging;
}

/* CHECK7: a selection that ended keeps the lines it had last; only that it
 * ended counts then */
static void same(const struct run *a, const struct run *b, const char *how)
{
	bool on_a = on(&a->sel), on_b = on(&b->sel);
	if (on_a != on_b || (on_a && memcmp(&a->sel, &b->sel, sizeof a->sel)) ||
	    memcmp(&a->clicks, &b->clicks, sizeof a->clicks)) {
		fprintf(stderr, "fuzz_sel: one read and %s differ: selection %s/%s, "
			"%lld.%d..%lld.%d / %lld.%d..%lld.%d, press %lld / %lld\n", how,
			on_a ? "on" : "ended", on_b ? "on" : "ended", (long long)a->sel.aa,
			a->sel.ac, (long long)a->sel.ea, a->sel.ec, (long long)b->sel.aa, b->sel.ac,
			(long long)b->sel.ea, b->sel.ec, (long long)a->clicks.abs,
			(long long)b->clicks.abs);
		abort();
	}
}

/* SEL18, SEL19: a selection by lines that is done and stayed copies a run of
 * the lines it held, in their order, each as it was */
static void held(const struct run *r, const char *first, const char *last)
{
	if (!r->sel.active || r->sel.dragging || r->sel.mode != SEL_LINE)
		return;
	char *t = sel_text(r->vt, &r->sel);
	if (!t)
		return;
	char prev[16] = "";
	for (char *p = t, *nl; p; p = nl ? nl + 1 : NULL) {
		nl = strchr(p, '\n');
		if (nl)
			*nl = 0;
		/* a row the history let go is not copied (SEL6): nothing there */
		bool ok = strlen(p) >= 3 && strlen(p) <= 4 && strcmp(p, first) >= 0 &&
			  strcmp(p, last) <= 0 && (p[0] == first[0]);
		if (ok && *prev) { /* the next of the one before */
			int x = atoi(prev + 1), y = atoi(p + 1);
			ok = y == x + 1;
		}
		if (!ok) {
			fprintf(stderr, "fuzz_sel: a selection of %s to %s copies \"%s\"\n", first,
				last, p);
			abort();
		}
		snprintf(prev, sizeof prev, "%s", p);
	}
	free(t);
}

int LLVMFuzzerInitialize(int *argc, char ***argv);
int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void)argc, (void)argv;
	setlocale(LC_CTYPE, "C.UTF-8"); /* as mwt (UTIL16) */
	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (size < 6)
		return 0;
	bool alt = data[0] & 1;
	struct sel init = { .active = true, .dragging = data[0] & 2,
			    .mode = 1 + (data[0] >> 2) % 3 };
	/* lines from five of the history's last to the screen's last */
	int top = alt ? 0 : -5, span = ROWS - top;
	struct run r[3];
	start(&r[0], alt);
	int64_t s0 = (int64_t)r[0].vt->scrolled;
	init.aa = s0 + top + data[1] % span;
	init.ac = data[2] % (COLS + 1);
	init.ea = s0 + top + data[3] % span;
	init.ec = data[4] % (COLS + 1);
	struct clicks clk = { .time = 1, .count = 1, .col = data[5] % COLS,
			      .abs = s0 + top + data[5] % span };
	data += 6;
	size -= 6;

	/* the texts of the lines selected, for held(): by lines, whole */
	char first[16] = "", last[16] = "";
	if (init.mode == SEL_LINE && !init.dragging) {
		int len;
		int64_t a = init.aa < init.ea ? init.aa : init.ea, b = init.aa < init.ea ? init.ea : init.aa;
		const struct cell *l = vt_abs_line(r[0].vt, a, &len);
		for (int i = 0; l && i < len && i < 15 && l[i].cp > ' '; i++)
			first[i] = (char)l[i].cp;
		l = vt_abs_line(r[0].vt, b, &len);
		for (int i = 0; l && i < len && i < 15 && l[i].cp > ' '; i++)
			last[i] = (char)l[i].cp;
	}

	for (int i = 0; i < 3; i++) {
		if (i)
			start(&r[i], alt);
		r[i].sel = init;
		r[i].clicks = clk;
	}
	read_one(&r[0], data, size);
	/* lengths from the bytes themselves, as fuzz_vt.c */
	for (size_t off = 0; off < size;) {
		size_t n = 1 + (data[off] * 7 + off) % 23;
		if (n > size - off)
			n = size - off;
		read_one(&r[1], data + off, n);
		off += n;
	}
	for (size_t off = 0; off < size; off++)
		read_one(&r[2], data + off, 1);
	same(&r[0], &r[1], "reads of their lengths");
	same(&r[0], &r[2], "a byte a read");

	if (*first && *last)
		held(&r[0], first, last);
	/* what draw() and a copy ask of it come back; a drag extended past its
	 * anchor too, which made a cut end its begin */
	for (int i = 0; i < 3; i++) {
		struct sel s = r[i].sel;
		for (int k = 0; k < 2 && on(&s); k++) {
			int64_t ba, ea;
			int bc, ec;
			sel_range(r[i].vt, &s, &ba, &bc, &ea, &ec);
			free(sel_text(r[i].vt, &s));
			sel_extend(&s, s0 + top + (k ? 0 : span - 1), k ? 0 : COLS - 1);
		}
		vt_free(r[i].vt);
	}
	return 0;
}

#ifdef FUZZ_STANDALONE
/* Each file once through LLVMFuzzerTestOneInput: a failed check aborts, and
 * the name printed before it says which file it was. */
int main(int argc, char **argv)
{
	int n = 0;
	LLVMFuzzerInitialize(&argc, &argv);
	for (int i = 1; i < argc; i++) {
		FILE *f = fopen(argv[i], "rb");
		if (!f) {
			perror(argv[i]);
			return 2;
		}
		static uint8_t buf[1 << 20];
		size_t len = fread(buf, 1, sizeof buf, f);
		bool err = ferror(f) || !feof(f);
		fclose(f);
		if (err) {
			fprintf(stderr, "%s: unreadable or over 1 MiB\n", argv[i]);
			return 2;
		}
		fprintf(stderr, "fuzz_sel_regress: %s\n", argv[i]);
		LLVMFuzzerTestOneInput(buf, len);
		n++;
	}
	printf("fuzz_sel_regress: %d inputs passed\n", n);
	return 0;
}
#endif
