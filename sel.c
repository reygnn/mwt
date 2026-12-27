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

/* SEL4: a word character */
static bool is_word(uint32_t cp)
{
	return cp > 0x7f || (cp > ' ' && !strchr("\"'`()[]{}<>|;,", (int)cp));
}

/* 0 blank, 1 word, 2 any other character. The right half of a wide character
 * has no character of its own, it is of the left half's class (SEL4). */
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

/* The first row a line or a word may reach: on the alternate screen the
 * screen's, as the history above it is the main screen's (SEL2) */
static int64_t first_row(const struct vt *vt)
{
	return vt_mode(vt) & MODE_ALTSCREEN ? vt_screen_abs(vt) : vt_abs_first(vt);
}

/* How many cells row abs has before it goes on in the next; 0 where its line
 * ends in it, and above the first row */
static int goes_on(const struct vt *vt, int64_t abs)
{
	return abs < first_row(vt) ? 0 : vt_abs_wraps(vt, abs);
}

/* SEL3: the begin row, col of a word back over the cells of class k before it,
 * also those before the join of a row that goes on into this one. Behind a join
 * it ends there, as those before it are the line's and it is not. */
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

/* SEL3: the end on over those behind it, and into the next row where this one
 * goes on. The cells behind a join are not the line's: from there the row
 * alone. */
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
	/* SEL1: begun at whichever comes first */
	bool fwd = s->aa < s->ea || (s->aa == s->ea && s->ac <= s->ec);
	s->ra = fwd ? s->aa : s->ea;
	s->ca = fwd ? s->ac : s->ec;
	s->rb = fwd ? s->ea : s->aa;
	s->cb = fwd ? s->ec : s->ac;
	if (s->mode == SEL_LINE) {
		/* SEL2: from the line's first row to its last, whatever their length */
		while (goes_on(vt, s->ra - 1))
			s->ra--;
		while (goes_on(vt, s->rb))
			s->rb++;
		s->ca = 0;
		s->cb = INT_MAX;
	} else if (s->mode == SEL_WORD) {
		/* blanks and words grow, a lone other character stays alone (SEL3) */
		int k = cell_class(vt, s->ra, s->ca);
		/* a begin past its row, as a cut end that became the begin
		 * (SEL19), has none to grow over */
		if (k != 2 && s->ca < vt_cols(vt))
			grow_back(vt, &s->ra, &s->ca, k);
		k = cell_class(vt, s->rb, s->cb);
		if (k != 2)
			grow_on(vt, &s->rb, &s->cb, k);
	}
}

/* both ends included (SEL1), a wide character with either half (SEL5) */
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
		/* a line that goes on in the next ends at its wrap: without the cell
		 * a wide glyph did not fit in, or the blanks of a window grown wider
		 * (SEL7) */
		int w = vt_abs_wraps(vt, a);
		bool wrapped = w > 0 && c1 >= w - 1;
		if (wrapped)
			c1 = w - 1;
		/* begun on a right half: the character is highlighted, so copied
		 * (SEL5) */
		if (c0 > 0 && c0 < n && (l[c0].attr & ATTR_WDUMMY))
			c0--;
		size_t start = len;
		for (int c = c0; c <= c1; c++) {
			if (l[c].attr & ATTR_WDUMMY)
				continue;
			/* as it came: a file's name with u and U+0308 is another
			 * than the one with ü (SEL23) */
			uint32_t cps[VT_APART_MAX] = { l[c].cp };
			int k = l[c].attr & ATTR_APART ? vt_apart(l[c].cp, cps) : 1;
			for (int i = 0; i < k; i++)
				if (!put_utf8(&buf, &len, &cap, cps[i]))
					goto nomem;
		}
		if (!wrapped) {
			/* SEL8: by the row. One that goes on is copied with its
			 * blanks; of one that ends its line the blanks after its last
			 * character go, those before one are kept */
			bool more = w > 0;
			for (int c = c1 + 1; !more && c < n; c++)
				more = l[c].cp != ' ';
			while (!more && len > start && buf[len - 1] == ' ')
				len--;
			/* a newline between two lines, none at the end (SEL6) */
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
	/* SEL9: by where the view is. Cut to the screen's rows for the cast:
	 * that no row past them is marked is vt_mark_rows()'s (VT44). */
	int64_t top = vt_view_abs(vt, 0);
	int64_t lo = MAX(MIN(a, b) - top, 0), hi = MIN(MAX(a, b) - top, vt_rows(vt) - 1);
	if (lo <= hi)
		vt_mark_rows(vt, (int)lo, (int)hi);
}

void sel_mark(struct vt *vt, const struct sel *s)
{
	if (s->active) /* with the rows a word or a line grew over (SEL10) */
		sel_mark_lines(vt, s->ra, s->rb);
}

void sel_press(const struct vt *vt, struct sel *s, uint32_t time, int64_t abs, int col,
	       uint32_t double_ms)
{
	struct clicks *c = &s->clicks;
	/* unsigned: the millisecond clock may wrap between two clicks (SEL11) */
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
	/* SEL12: a drag by the count's mode; one click selects nothing */
	s->dragging = true;
	s->active = c->count > 1;
	sel_fit(vt, s);
}

/* SEL13: the anchor stays, it is a drag */
void sel_extend(const struct vt *vt, struct sel *s, int64_t abs, int col)
{
	s->ea = abs;
	s->ec = col;
	s->dragging = true;
	sel_fit(vt, s);
}

/* The range made anew, and the rows marked that it changed: from its old begin
 * to the new and from its old end to the new, as what lies between stays
 * selected. Where the end passes the anchor, whose word or line then extends
 * the other way, both move. Marking all redrew the screen at pointer rate.
 * SEL15. */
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
	/* SEL16: at or behind from, and no other */
	if (*abs >= from)
		*abs += n;
}

/* SEL19: whether a renumber from line from puts new lines into s */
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
	if (s->active || s->dragging) { /* the anchor and the end are in the range (SEL1) */
		lo = s->ra;
		hi = s->rb;
	}
	if (s->clicks.count && s->clicks.abs != INT64_MIN) {
		lo = MIN(lo, s->clicks.abs);
		hi = MAX(hi, s->clicks.abs);
	}
	vt_hold(vt, lo, hi);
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

/* SEL19: of lines lo to hi scrolled by n, those whose text stayed, as they
 * were counted before */
static void stayed(int64_t lo, int64_t hi, int64_t n, int64_t *first, int64_t *last)
{
	*first = n > 0 ? lo + n : lo;
	*last = n > 0 ? hi : hi + n;
}

/* SEL19: an end at line *abs, column *col: where its text went, or the nearest
 * line that stayed where its own went, column 0 of the first or the end of the
 * last. So it lands the same for up 6 and up 6 again as for up 12, however the
 * output falls into reads. */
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

/* SEL11: the press before goes with its text; where it went, no cell holds it */
void sel_clicks_moved(struct clicks *c, int64_t lo, int64_t hi, int64_t n)
{
	if (c->abs < lo || c->abs > hi)
		return;
	int64_t first, last;
	stayed(lo, hi, n, &first, &last);
	c->abs = c->abs >= first && c->abs <= last ? c->abs - n : INT64_MIN;
}

/* SEL20: a resize lays the history out anew, cuts the screens' rows and
 * moves rows, so neither keeps its text. The rows marked are the old grid's,
 * should there have been no memory for another: a new one has all marked. */
void sel_resized(struct vt *vt, struct sel *s)
{
	sel_end(vt, s);
	s->clicks.abs = INT64_MIN;
}

/* SEL19 */
enum sel_moved sel_moved(struct sel *s, const struct vt *vt, int64_t lo, int64_t hi, int64_t n)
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
			return SEL_ENDS; /* across lo or hi, or all of it went */
		/* output into a line of it that then went in the same write: as if
		 * each byte were a read of its own, where SEL18 ended it (VT39) */
		if (vt && vt_went_changed(vt, s->ra, s->rb))
			return SEL_ENDS;
		if (s->ra < first || s->rb > last) /* from the first that stayed, or to the last */
			r = SEL_CUT;
	}
	/* its range as its ends: in order still, as they were */
	end_moved(&s->aa, &s->ac, lo, hi, n);
	end_moved(&s->ea, &s->ec, lo, hi, n);
	end_moved(&s->ra, &s->ca, lo, hi, n);
	end_moved(&s->rb, &s->cb, lo, hi, n);
	return r;
}

/* SEL21. The VT core tells the move once the rows have turned and their marks
 * with them, so one that ends marks its lines where they were, and where
 * those that stayed went: what draws moves their pixels there. sel_moved()
 * says SEL_ENDS only of one that is active. */
enum sel_moved sel_rows_moved(struct vt *vt, struct sel *s, int64_t lo, int64_t hi, int64_t n,
			      bool *went)
{
	sel_clicks_moved(&s->clicks, lo, hi, n); /* a double click is on the same text (SEL11) */
	sel_mark(vt, s);
	int64_t a = s->ra, b = s->rb;
	enum sel_moved m = sel_moved(s, vt, lo, hi, n);
	*went = false;
	if (m == SEL_ENDS) {
		int64_t from, to;
		stayed(lo, hi, n, &from, &to);
		if (MAX(a, from) <= MIN(b, to)) {
			sel_mark_lines(vt, MAX(a, from) - n, MIN(b, to) - n);
			*went = true;
		}
	} else if (s->ra != a || s->rb != b) { /* else the rows marked above */
		sel_mark(vt, s);
	}
	sel_hold(vt, s);
	return m;
}

/* SEL18 */
bool sel_overwritten(const struct sel *s, const struct vt *vt)
{
	if (vt_switched(vt)) /* also one being dragged: its anchor is the other screen's */
		return s->active || s->dragging;
	if (!s->active || s->dragging)
		return false;
	/* all of its lines fell out of the history: none of it is left (SEL18) */
	if (s->rb < vt_abs_first(vt))
		return true;
	return vt_changed(vt, s->ra, s->rb);
}

/* SEL17: on the alternate screen from the screen's first row */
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
