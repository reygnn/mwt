/* fuzz_sel.c - coverage-guided fuzzing of the selection over the VT core,
 * with libFuzzer: what read_pty() does with a read, and update_grid() with a
 * resize, done by sel.c against the VT core's callbacks.
 *
 * The first six bytes pick the screen (main or alternate), the selection (done
 * or dragged, by characters, words or lines, its anchor and end among the
 * history's last rows and the screen) and the press before a double click; the
 * next three the size and the history. The rest is the program's output, in
 * rounds split by the bytes FF FE: each round after the first begins with two
 * bytes of a new size and six of a new selection, as the first six but the
 * screen. The output goes into three terminals: one read, reads whose lengths
 * come from the input itself, a byte a read. Each read as read_pty() takes it:
 * the callbacks move or end the selection, SEL18 ends it, one being dragged is
 * made anew over the text (SEL22), then counting starts anew. A resize ends it
 * and the press before (SEL20). After each round:
 *
 *   - the three end the same: a selection that ended ended in each, one that
 *     did not is the same in each, and so is the press before (CHECK7);
 *   - a selection that is done and stayed copies what it held: the same text
 *     where none of its lines went, a piece of it where some did (SEL6,
 *     SEL18, SEL19); the three copy the same;
 *   - sel_fit() and sel_text() come back: libFuzzer's -timeout catches one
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

#define PRE 30 /* rows written before: some go into the history */
#define HEAD 9 /* the bytes before the first round's output */
#define NEXT 8 /* the bytes before a later round's output */

struct run {
	struct vt *vt;
	struct sel sel;
	struct clicks clicks;
	bool cut; /* lines of the selection went (SEL19) */
};

static struct run *cur; /* the run the callbacks are for */

static void on_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	bool went; /* as mwt's vt_moved() */
	enum sel_moved m = sel_rows_moved(cur->vt, &cur->sel, &cur->clicks, lo, hi, n, &went);
	if (m == SEL_ENDS)
		cur->sel.active = cur->sel.dragging = false;
	cur->cut |= m == SEL_CUT;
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
 * "a00" on too, as one read; then counted anew. No row wraps: cols >= 5. */
static void start(struct run *r, int cols, int rows, int hist, bool alt)
{
	static const struct vt_callbacks cb = { .write = on_write, .moved = on_moved,
						.renumber = on_renumber };
	*r = (struct run){ .vt = vt_new(cols, rows, hist, &cb) };
	if (!r->vt)
		abort();
	cur = r; /* without a history the rows scroll in place (VT39) */
	char b[32];
	for (int i = 0; i < PRE; i++) {
		int n = snprintf(b, sizeof b, "%sr%03d", i ? "\r\n" : "", i);
		vt_write(r->vt, b, (size_t)n);
	}
	if (alt) {
		vt_write(r->vt, "\033[?1049h", 8);
		for (int i = 0; i < rows; i++) {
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
	sel_refit(r->vt, &r->sel);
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
			on_a ? "on" : "ended", on_b ? "on" : "ended", (long long)a->sel.ra,
			a->sel.ca, (long long)a->sel.rb, a->sel.cb, (long long)b->sel.ra, b->sel.ca,
			(long long)b->sel.rb, b->sel.cb, (long long)a->clicks.abs,
			(long long)b->clicks.abs);
		abort();
	}
	char *ta = sel_text(a->vt, &a->sel), *tb = sel_text(b->vt, &b->sel);
	if ((ta || tb) && (!ta || !tb || strcmp(ta, tb))) {
		fprintf(stderr, "fuzz_sel: one read and %s copy \"%s\" / \"%s\"\n", how,
			ta ? ta : "(nothing)", tb ? tb : "(nothing)");
		abort();
	}
	free(ta);
	free(tb);
}

/* whether all lines from a to b are still there */
static bool there(const struct vt *vt, int64_t a, int64_t b)
{
	int len;
	return vt_abs_line(vt, a < b ? a : b, &len) && vt_abs_line(vt, a < b ? b : a, &len);
}

/* SEL6, SEL18, SEL19: a selection that is done and stayed copies what it
 * held when it was made: all of it where it kept its lines, a piece of it
 * where some went */
static void held(const struct run *r, const char *was, bool whole)
{
	if (!r->sel.active || r->sel.dragging || !was)
		return;
	char *t = sel_text(r->vt, &r->sel);
	if (!t)
		return;
	whole = whole && !r->cut && there(r->vt, r->sel.ra, r->sel.rb);
	if (whole ? strcmp(t, was) != 0 : !strstr(was, t)) {
		fprintf(stderr, "fuzz_sel: a selection of \"%s\" copies \"%s\"\n", was, t);
		abort();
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

/* the selection and the press before from six bytes, d[0] & 1 aside: lines
 * from five of the history's last, as far as it has them, to the screen's
 * last; mwt has no other */
static void pick(const struct vt *vt, const uint8_t *d, struct sel *s, struct clicks *c,
		 int64_t *lo, int *span)
{
	int top = (vt_mode(vt) & MODE_ALTSCREEN) ? 0 : -(vt_history(vt) < 5 ? vt_history(vt) : 5);
	int64_t s0 = vt_screen_abs(vt);
	*lo = s0 + top;
	*span = vt_rows(vt) - top;
	*s = (struct sel){ .active = true, .dragging = d[0] & 2, .mode = 1 + (d[0] >> 2) % 3 };
	s->aa = *lo + d[1] % *span;
	s->ac = d[2] % (vt_cols(vt) + 1);
	s->ea = *lo + d[3] % *span;
	s->ec = d[4] % (vt_cols(vt) + 1);
	sel_fit(vt, s);
	*c = (struct clicks){ .time = 1, .count = 1, .col = d[5] % vt_cols(vt),
			      .abs = *lo + d[5] % *span };
}

/* the next round's output: up to FF FE or the end */
static size_t round_len(const uint8_t *d, size_t n)
{
	for (size_t i = 0; i + 1 < n; i++)
		if (d[i] == 0xff && d[i + 1] == 0xfe)
			return i;
	return n;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (size < HEAD)
		return 0;
	const uint8_t *head = data;
	int cols = 5 + data[6] % 76, rows = 1 + data[7] % 30, hist = data[8] % 64;
	struct run r[3];
	for (int i = 0; i < 3; i++) {
		start(&r[i], cols, rows, hist, data[0] & 1);
		pick(r[i].vt, data, &r[i].sel, &r[i].clicks, &(int64_t){ 0 }, &(int){ 0 });
	}
	data += HEAD;
	size -= HEAD;

	for (bool first = true;; first = false) {
		if (!first) { /* a resize, then a selection made anew (SEL20) */
			if (size < NEXT)
				break;
			bool ok[3];
			for (int i = 0; i < 3; i++) {
				cur = &r[i];
				ok[i] = vt_resize(r[i].vt, 5 + data[0] % 76, 1 + data[1] % 30);
				sel_resized(&r[i].sel, &r[i].clicks);
				if (on(&r[i].sel) || r[i].clicks.abs != INT64_MIN)
					abort();
			}
			if (!ok[0] || !ok[1] || !ok[2])
				break; /* out of memory */
			same(&r[0], &r[1], "reads of their lengths");
			same(&r[0], &r[2], "a byte a read");
			/* and a press after it, which counts from there */
			for (int i = 0; i < 3; i++) {
				pick(r[i].vt, data + 2, &r[i].sel, &r[i].clicks, &(int64_t){ 0 }, &(int){ 0 });
				r[i].cut = false;
			}
			data += NEXT;
			size -= NEXT;
		}
		/* what it holds before the output, with all its lines there */
		char *was = sel_text(r[0].vt, &r[0].sel);
		bool whole = there(r[0].vt, r[0].sel.ra, r[0].sel.rb);

		size_t n = round_len(data, size);
		if (n) /* read_pty() never has an empty read */
			read_one(&r[0], data, n);
		/* lengths from the bytes themselves, as fuzz_vt.c */
		for (size_t off = 0; off < n;) {
			size_t k = 1 + (data[off] * 7 + off) % 23;
			if (k > n - off)
				k = n - off;
			read_one(&r[1], data + off, k);
			off += k;
		}
		for (size_t off = 0; off < n; off++)
			read_one(&r[2], data + off, 1);
		same(&r[0], &r[1], "reads of their lengths");
		same(&r[0], &r[2], "a byte a read");
		held(&r[0], was, whole);
		free(was);

		/* what draw() and a copy ask of it come back; a drag extended past its
		 * anchor too, which made a cut end its begin */
		for (int i = 0; i < 3; i++) {
			int64_t lo;
			int span;
			struct sel s = r[i].sel, ignore;
			struct clicks c;
			pick(r[i].vt, head, &ignore, &c, &lo, &span);
			for (int k = 0; k < 2 && on(&s); k++) {
				free(sel_text(r[i].vt, &s));
				sel_extend(r[i].vt, &s, lo + (k ? 0 : span - 1), k ? 0 : vt_cols(r[i].vt) - 1);
			}
		}
		if (n == size)
			break;
		data += n + 2;
		size -= n + 2;
	}
	for (int i = 0; i < 3; i++)
		vt_free(r[i].vt);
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
