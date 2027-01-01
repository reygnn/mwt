/* sel.c - see sel.h */
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "paste.h"
#include "sel_priv.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

struct sel *sel_new(void) /* SEL24 */
{
	return calloc(1, sizeof(struct sel));
}

void sel_free(struct sel *s)
{
	free(s);
}

bool sel_active(const struct sel *s)
{
	return s->active;
}

bool sel_dragging(const struct sel *s)
{
	return s->dragging;
}

bool sel_range(const struct sel *s, struct sel_range *r)
{
	*r = (struct sel_range){ 0 };
	if (s->active) /* SEL1 */
		*r = (struct sel_range){ .ba = s->ra, .bc = s->ca, .ea = s->rb, .ec = s->cb };
	return s->active;
}

/* SEL4 */
static bool is_word(uint32_t cp)
{
	return cp > 0x7f || (cp > ' ' && !strchr("\"'`()[]{}<>|;,", (int)cp));
}

/* Returns 0 for a blank, 1 for a word character, 2 for any other. A right half
 * counts like its left half (SEL4). */
static int cell_class(const struct vt *vt, int64_t abs, int col)
{
	int len;
	const struct cell *l = vt_abs_line(vt, abs, &len);
	if (l && col > 0 && col < len && (l[col].attr & ATTR_WDUMMY))
		col--;
	if (!l || col >= len || l[col].cp == ' ')
		return 0;
	return is_word(l[col].cp) ? 1 : 2;
}

/* The first row that a line or a word may reach (SEL2). On the alternate screen that
 * is the screen's first: the history above belongs to the main screen. */
static int64_t first_row(const struct vt *vt)
{
	return vt_mode(vt) & MODE_ALTSCREEN ? vt_screen_abs(vt) : vt_abs_first(vt);
}

/* Returns how many cells row abs has before it goes on in the next one, or 0 if its
 * line ends there. */
static int goes_on(const struct vt *vt, int64_t abs)
{
	return abs < first_row(vt) ? 0 : vt_abs_wraps(vt, abs);
}

/* SEL3. Moves the begin of a word back over cells of class k, also into the row
 * before if that one goes on. From a cell behind a join it stops at the join: the
 * cells before it are part of the line, and the word is not. */
static void grow_back(const struct vt *vt, int64_t *row, int *col, int k)
{
	int w = goes_on(vt, *row), least = *col >= w ? w : 0;
	for (;; (*row)--, *col = w - 1, least = 0) {
		while (*col > least && cell_class(vt, *row, *col - 1) == k)
			(*col)--;
		w = goes_on(vt, *row - 1);
		if (*col > 0 || !w || cell_class(vt, *row - 1, w - 1) != k)
			return;
	}
}

/* SEL3. Moves the end of a word on over cells of class k, also into the next row if
 * this one goes on. From a cell behind a join it stays in its row. */
static void grow_on(const struct vt *vt, int64_t *row, int *col, int k)
{
	for (;; (*row)++, *col = 0) {
		int w = goes_on(vt, *row);
		bool joined = *col < w;
		int end = joined ? w : vt_cols(vt);
		while (*col < end - 1 && cell_class(vt, *row, *col + 1) == k)
			(*col)++;
		if (!joined || *col < w - 1 || cell_class(vt, *row + 1, 0) != k)
			return;
	}
}

void sel_fit(const struct vt *vt, struct sel *s)
{
	/* SEL1 */
	bool fwd = s->aa < s->ea || (s->aa == s->ea && s->ac <= s->ec);
	s->ra = fwd ? s->aa : s->ea;
	s->ca = fwd ? s->ac : s->ec;
	s->rb = fwd ? s->ea : s->aa;
	s->cb = fwd ? s->ec : s->ac;
	if (s->mode == SEL_LINE) {
		/* SEL2 */
		while (goes_on(vt, s->ra - 1))
			s->ra--;
		while (goes_on(vt, s->rb))
			s->rb++;
		s->ca = 0;
		s->cb = INT_MAX;
	} else if (s->mode == SEL_WORD) {
		/* SEL3 */
		int k = cell_class(vt, s->ra, s->ca);
		/* A cut end that became the begin may lie past its row (SEL19):
		 * nothing to grow over. */
		if (k != 2 && s->ca < vt_cols(vt))
			grow_back(vt, &s->ra, &s->ca, k);
		k = cell_class(vt, s->rb, s->cb);
		if (k != 2)
			grow_on(vt, &s->rb, &s->cb, k);
	}
}

/* SEL1, SEL5 */
bool sel_covers(const struct sel_range *r, int64_t abs, int col, int span)
{
	return abs >= r->ba && abs <= r->ea && !(abs == r->ba && col + span - 1 < r->bc) &&
	       !(abs == r->ea && col > r->ec);
}

char *sel_text(const struct vt *vt, const struct sel *s)
{
	if (!s->active) /* SEL6 */
		return NULL;
	int64_t ba = s->ra, ea = s->rb;
	int bc = s->ca, ec = s->cb;
	char *buf = NULL;
	size_t len = 0, cap = 0;
	for (int64_t a = ba; a <= ea; a++) {
		int n;
		const struct cell *l = vt_abs_line(vt, a, &n);
		if (!l)
			continue;
		int c0 = a == ba ? bc : 0;
		int c1 = a == ea ? MIN(ec, n - 1) : n - 1;
		/* SEL7. The cells behind the wrap are not text: one that a wide
		 * glyph did not fit in, or blanks of a window that grew wider. */
		int w = vt_abs_wraps(vt, a);
		bool wrapped = w > 0 && c1 >= w - 1;
		if (wrapped)
			c1 = w - 1;
		/* SEL5 */
		if (c0 > 0 && c0 < n && (l[c0].attr & ATTR_WDUMMY))
			c0--;
		size_t start = len;
		for (int c = c0; c <= c1; c++) {
			if (l[c].attr & ATTR_WDUMMY)
				continue;
			/* SEL23: a file name with u and U+0308 is not the same as
			 * one with ü */
			uint32_t cps[VT_APART_MAX] = { l[c].cp };
			int k = l[c].attr & ATTR_APART ? vt_apart(l[c].cp, cps) : 1;
			for (int i = 0; i < k; i++)
				if (!put_utf8(&buf, &len, &cap, cps[i]))
					goto nomem;
		}
		if (!wrapped) {
			/* SEL8 */
			bool more = w > 0;
			for (int c = c1 + 1; !more && c < n; c++)
				more = l[c].cp != ' ';
			while (!more && len > start && buf[len - 1] == ' ')
				len--;
			/* SEL6 */
			if (a != ea && !put_utf8(&buf, &len, &cap, '\n'))
				goto nomem;
		}
	}
	if (put_utf8(&buf, &len, &cap, 0))
		return buf;
nomem:
	free(buf);
	return NULL;
}

void sel_mark_lines(struct vt *vt, int64_t a, int64_t b)
{
	/* SEL9. Clamp to the rows of the screen for the cast; vt_mark_rows() ignores
	 * rows past them (VT44). */
	int64_t top = vt_view_abs(vt, 0);
	int64_t lo = MAX(MIN(a, b) - top, 0), hi = MIN(MAX(a, b) - top, vt_rows(vt) - 1);
	if (lo <= hi)
		vt_mark_rows(vt, (int)lo, (int)hi);
}

void sel_mark(struct vt *vt, const struct sel *s)
{
	if (s->active) /* SEL10 */
		sel_mark_lines(vt, s->ra, s->rb);
}

void sel_press(const struct vt *vt, struct sel *s, uint32_t time, int64_t abs, int col,
	       uint32_t double_ms)
{
	struct clicks *c = &s->clicks;
	/* SEL11. Unsigned, as the millisecond clock may wrap between two clicks. */
	if (time - c->time < double_ms && abs == c->abs && col == c->col)
		c->count = c->count % 3 + 1;
	else
		c->count = 1;
	c->time = time;
	c->abs = abs;
	c->col = col;
	s->mode = c->count;
	s->aa = s->ea = abs;
	s->ac = s->ec = col;
	/* SEL12 */
	s->dragging = true;
	s->active = c->count > 1;
	sel_fit(vt, s);
}

/* SEL13 */
void sel_extend(const struct vt *vt, struct sel *s, int64_t abs, int col)
{
	s->ea = abs;
	s->ec = col;
	s->dragging = true;
	sel_fit(vt, s);
}

/* SEL15. Makes the range anew and marks only the rows that changed, from the old
 * begin to the new and from the old end to the new. Marking all rows redrew the
 * screen at pointer rate. */
static void fit_marked(struct vt *vt, struct sel *s)
{
	int64_t a = s->ra, b = s->rb;
	sel_fit(vt, s);
	sel_mark_lines(vt, a, s->ra);
	sel_mark_lines(vt, b, s->rb);
}

/* SEL14, SEL15 */
bool sel_drag(struct vt *vt, struct sel *s, int64_t abs, int col)
{
	if (abs == s->ea && col == s->ec && s->active)
		return false;
	s->ea = abs;
	s->ec = col;
	if (s->active) {
		fit_marked(vt, s);
	} else {
		s->active = true;
		sel_fit(vt, s);
		sel_mark(vt, s);
	}
	return true;
}

/* SEL25 */
bool sel_let_go(struct sel *s)
{
	s->dragging = false;
	return s->active;
}

/* SEL25 */
bool sel_end(struct vt *vt, struct sel *s)
{
	bool was = s->active || s->dragging;
	sel_mark(vt, s);
	s->active = s->dragging = false;
	return was;
}

/* SEL22 */
void sel_refit(struct vt *vt, struct sel *s)
{
	if (s->active && s->dragging)
		fit_marked(vt, s);
}

void sel_renumber_line(int64_t *abs, int64_t from, int64_t n)
{
	/* SEL16 */
	if (*abs >= from)
		*abs += n;
}

/* SEL19 */
static bool sel_split(const struct sel *s, int64_t from)
{
	if (!s->active || s->dragging)
		return false;
	return s->ra < from && from <= s->rb;
}

/* SEL26 */
void sel_hold(struct vt *vt, const struct sel *s)
{
	int64_t lo = INT64_MAX, hi = INT64_MIN;
	if (s->active || s->dragging) { /* the range includes the anchor and the end (SEL1) */
		lo = s->ra;
		hi = s->rb;
	}
	if (s->clicks.count && s->clicks.abs != INT64_MIN) {
		lo = MIN(lo, s->clicks.abs);
		hi = MAX(hi, s->clicks.abs);
	}
	vt_hold(vt, lo, hi);
	if (s->active && !s->dragging) /* SEL18: a changed line does not end one being dragged */
		vt_watch(vt, s->ra, s->rb);
	else
		vt_watch(vt, INT64_MAX, INT64_MIN);
}

bool sel_renumber_ends(struct sel *s, int64_t from, int64_t n)
{
	bool split = sel_split(s, from);
	sel_renumber_line(&s->aa, from, n);
	sel_renumber_line(&s->ea, from, n);
	sel_renumber_line(&s->ra, from, n);
	sel_renumber_line(&s->rb, from, n);
	sel_renumber_line(&s->clicks.abs, from, n); /* SEL11 */
	return split;
}

bool sel_renumber(struct vt *vt, struct sel *s, int64_t from, int64_t n)
{
	bool split = sel_renumber_ends(s, from, n);
	sel_hold(vt, s);
	return split;
}

/* SEL19. Lines lo to hi scroll by n: sets first and last to those that stay, by
 * their old numbers. */
static void stayed(int64_t lo, int64_t hi, int64_t n, int64_t *first, int64_t *last)
{
	*first = n > 0 ? lo + n : lo;
	*last = n > 0 ? hi : hi + n;
}

/* SEL19. Moves an end to where its text went, or to the nearest line that stayed.
 * Scrolling up 6 and 6 again gives the same as up 12, however the output falls into
 * reads. */
static void end_moved(int64_t *abs, int *col, int64_t lo, int64_t hi, int64_t n)
{
	if (*abs < lo || *abs > hi)
		return;
	int64_t first, last;
	stayed(lo, hi, n, &first, &last);
	if (*abs >= first && *abs <= last) {
		*abs -= n;
	} else if (n > 0) {
		*abs = lo;
		*col = 0;
	} else {
		*abs = hi;
		*col = INT_MAX;
	}
}

/* SEL11. The press before moves with its text. If that is gone, no cell holds it. */
void sel_clicks_moved(struct clicks *c, int64_t lo, int64_t hi, int64_t n)
{
	if (c->abs < lo || c->abs > hi)
		return;
	int64_t first, last;
	stayed(lo, hi, n, &first, &last);
	c->abs = c->abs >= first && c->abs <= last ? c->abs - n : INT64_MIN;
}

/* SEL20. Also marks the rows if the old grid stays for lack of memory. */
void sel_resized(struct vt *vt, struct sel *s)
{
	sel_end(vt, s);
	s->clicks.abs = INT64_MIN;
}

/* SEL19 */
enum sel_moved sel_moved(struct sel *s, int64_t lo, int64_t hi, int64_t n)
{
	if (!s->active && !s->dragging)
		return SEL_STAYS;
	int64_t first, last;
	stayed(lo, hi, n, &first, &last);
	enum sel_moved r = SEL_STAYS;
	if (!s->dragging) {
		if (s->rb < lo || s->ra > hi)
			return SEL_STAYS;
		if (s->ra < lo || s->rb > hi || s->rb < first || s->ra > last)
			return SEL_ENDS; /* lines came in between, or all of it went */
		if (s->ra < first || s->rb > last) /* it reaches a line that went */
			r = SEL_CUT;
	}
	/* The range moves like its ends, which keep their order. */
	end_moved(&s->aa, &s->ac, lo, hi, n);
	end_moved(&s->ea, &s->ec, lo, hi, n);
	end_moved(&s->ra, &s->ca, lo, hi, n);
	end_moved(&s->rb, &s->cb, lo, hi, n);
	return r;
}

/* SEL21. The rows and their marks have moved already. So a selection that ends here
 * marks its lines both where they were and where they went: drawing moves the pixels
 * there. */
enum sel_moved sel_rows_moved(struct vt *vt, struct sel *s, int64_t lo, int64_t hi, int64_t n,
			      bool *went)
{
	sel_clicks_moved(&s->clicks, lo, hi, n); /* SEL11 */
	sel_mark(vt, s);
	int64_t a = s->ra, b = s->rb;
	enum sel_moved m = sel_moved(s, lo, hi, n);
	*went = false;
	if (m == SEL_ENDS) {
		int64_t from, to;
		stayed(lo, hi, n, &from, &to);
		if (MAX(a, from) <= MIN(b, to)) {
			sel_mark_lines(vt, MAX(a, from) - n, MIN(b, to) - n);
			*went = true;
		}
	} else if (s->ra != a || s->rb != b) { /* otherwise the rows are marked above */
		sel_mark(vt, s);
	}
	sel_hold(vt, s);
	return m;
}

/* SEL18 */
bool sel_overwritten(const struct sel *s, const struct vt *vt)
{
	if (vt_switched(vt)) /* even while dragging: the anchor is on the other screen */
		return s->active || s->dragging;
	if (!s->active || s->dragging)
		return false;
	/* SEL18: all of its lines fell out of the history */
	if (s->rb < vt_abs_first(vt))
		return true;
	return vt_changed(vt);
}

/* SEL17 */
bool sel_all(struct vt *vt, struct sel *s)
{
	int64_t first = first_row(vt);
	for (int64_t a = vt_screen_abs(vt) + vt_rows(vt) - 1; a >= first; a--) {
		int n;
		const struct cell *l = vt_abs_line(vt, a, &n);
		for (int c = 0; l && c < n; c++) {
			if (l[c].cp == ' ')
				continue;
			sel_mark(vt, s);
			s->mode = SEL_LINE;
			s->aa = first;
			s->ea = a;
			s->ac = s->ec = 0;
			s->dragging = false;
			s->active = true;
			sel_fit(vt, s);
			sel_mark(vt, s);
			return true;
		}
	}
	return false;
}
