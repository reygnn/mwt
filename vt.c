/* vt.c - a small VT parser after Paul Williams' DEC state machine
 * (https://vt100.net/emu/dec_ansi_parser), fed with decoded UTF-8.
 * Implements the subset of xterm's ctlseqs that current software uses. */
#define _XOPEN_SOURCE 700
#include "vt_priv.h"
#include "compose.h"
#include "version.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum {
	ST_GROUND, ST_ESC, ST_ESC_INTER, ST_CSI_ENTRY, ST_CSI_PARAM,
	ST_CSI_INTER, ST_CSI_IGNORE, ST_OSC, ST_STR_IGNORE,
};

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) MIN(MAX(v, lo), hi)

/* The functions each byte and each line scrolled go through that GCC does
 * not inline: those make bench's loads spend 1 % or more in. Hot, they are
 * optimized for speed whatever GCC guesses (fill_row() goes into scroll_up()
 * and scroll_down()) and kept together in .text.hot, where a change to the
 * code around them does not move them. Without, taking out row.tail and
 * 2026 made sgr 4 % slower by where the rest came to lie (RESIZE.md M1). */
#define HOT __attribute__((hot))

/* the DEC special graphics for 0x5f to 0x7e, as on the VT100 (RULES.md VT11) */
static const uint16_t dec_graphics[32] = {
	0x00a0, 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0,
	0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c,
	0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534,
	0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
};

/* ---- helpers ---------------------------------------------------------- */

/* a reply to the program, none without the callback (VT28) */
__attribute__((format(printf, 2, 3)))
static void reply(struct vt *vt, const char *fmt, ...)
{
	char buf[128];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	if (n > 0 && vt->cb.write)
		vt->cb.write(vt->cb.ud, buf, MIN((size_t)n, sizeof buf - 1));
}

static int charwidth_libc(uint32_t cp)
{
	int w = wcwidth((wchar_t)cp);
	return w < 0 ? 1 : w;
}

/* A character's width: wcwidth()'s, one cell below U+0300 and where it says
 * the character cannot be printed (VT10).
 *
 * The BMP's widths, two bits a code point, a block of 256 filled from wcwidth()
 * when first asked: wcwidth for every code point from U+0300 cost CJK text a
 * fifth. Filled after mwt's setlocale, as wcwidth answers for the locale. */
static uint8_t width_tab[0x10000 / 4];
static uint8_t width_have[0x10000 / 256 / 8];

HOT static int charwidth(uint32_t cp)
{
	if (cp < 0x300)
		return 1;
	if (cp > 0xffff)
		return charwidth_libc(cp);
	unsigned blk = cp >> 8;
	if (!(width_have[blk >> 3] & 1u << (blk & 7))) {
		for (uint32_t c = blk << 8; c < (blk + 1) << 8; c++)
			width_tab[c >> 2] |= (uint8_t)(charwidth_libc(c) << (c & 3) * 2);
		width_have[blk >> 3] |= (uint8_t)(1u << (blk & 7));
	}
	return width_tab[cp >> 2] >> (cp & 3) * 2 & 3;
}

static struct cell blank(const struct vt *vt)
{
	/* background color erase: erased cells take the current bg */
	return (struct cell){ ' ', COL_DEFAULT_FG, vt->c.tmpl.bg, 0, 0 };
}

static void fill(struct cell *l, int from, int to, struct cell b)
{
	/* a cell copied whole: as l[i] = b, GCC stores each field of it on its
	 * own, which made a scrolling region 7 % slower (make bench) */
	for (int i = from; i < to; i++)
		memcpy(&l[i], &b, sizeof b);
}

/* A row counts the cells from its left that may differ from a default blank
 * (row.used); every cell from there on is one. Scrolling and erasing then only
 * touch what was written, so a short line costs the same on a wide screen as on a
 * narrow one. It is an upper bound: writing raises it, erasing to the end of the
 * row with a default blank lowers it. It is never below row.wrap. */
static bool is_default_blank(struct cell c)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && c.bg == COL_DEFAULT_BG && !c.attr;
}

/* A blank an erase left, in any background: not written (RESIZE.md 1.1). The
 * cells behind a join are such blanks (I2). */
static bool is_erased(struct cell c)
{
	return c.cp == ' ' && c.fg == COL_DEFAULT_FG && !c.attr;
}

/* How many of the len cells of a row are its content: up to the last that is
 * written or is no default blank (RESIZE.md 1.1) */
static int content_len(const struct cell *l, int len)
{
	while (len > 0 && is_default_blank(l[len - 1]))
		len--;
	return len;
}

/* the row has been written up to end (exclusive) */
static void touch(struct row *l, int end)
{
	if (l->used < end)
		l->used = end;
}

/* Cells [from, to) of the row are written or erased. With the last one before
 * the wrap among them the line ends in this row, as for a program that fills the
 * last column and then moves the cursor: only put() running into the end of the
 * row makes a line go on, and shift_right() keeps one that did (RESIZE.md
 * J3a). */
static void unwrap(struct row *l, int from, int to)
{
	if (from < l->wrap && l->wrap <= to)
		l->wrap = 0;
}

/* Cells of the row up to to (exclusive) have been written: the last one
 * before the wrap among them ends the line as in unwrap(), and so does one
 * behind it, which is no blank an erase left (RESIZE.md J3a, J3b). One test
 * for both, as cheap as a write. */
static void wrote(struct row *l, int to)
{
	if (l->wrap && l->wrap <= to)
		l->wrap = 0;
	touch(l, to);
}

/* One cell, for wide-glyph repairs and the like (RESIZE.md E4). */
static void set_cell(struct row *l, int x, struct cell c)
{
	l->c[x] = c;
	unwrap(l, x, x + 1);
	if (!is_default_blank(c))
		touch(l, x + 1);
}

/* fill() for a screen row: a default blank is only written where the row was
 * written, the rest is blank already (RESIZE.md E1). */
HOT static void fill_row(struct row *l, int from, int to, struct cell b)
{
	unwrap(l, from, to);
	if (!is_default_blank(b)) {
		fill(l->c, from, to, b);
		touch(l, to);
		return;
	}
	fill(l->c, from, MIN(to, l->used), b);
	if (to >= l->used && from < l->used)
		l->used = from;
}

static void free_screen(struct row **s, int rows)
{
	if (!s)
		return;
	for (int r = 0; r < rows; r++)
		free(s[r]);
	free(s);
}

/* a blank screen, or NULL with nothing left allocated */
static struct row **alloc_screen(int cols, int rows)
{
	struct row **s = calloc(rows, sizeof *s);
	if (!s)
		return NULL;
	struct cell b = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };
	for (int r = 0; r < rows; r++) {
		s[r] = malloc(sizeof **s + (size_t)cols * sizeof *s[r]->c);
		if (!s[r]) {
			free_screen(s, rows);
			return NULL;
		}
		s[r]->used = s[r]->wrap = 0; /* nothing written, and it ends here */
		s[r]->changed = false;
		s[r]->prompt = false;
		fill(s[r]->c, 0, cols, b);
	}
	return s;
}

/* Screen rows a to b changed. dirty is by the rows shown: scrolled back by view,
 * screen row y is shown in row y + view, and the history above did not change. */
static void dirty_range(struct vt *vt, int a, int b)
{
	/* every line feed at the bottom marks the region: a loop was 29% of yes */
	a = MAX(a + vt->view, 0);
	b = MIN(b + vt->view, vt->rows - 1);
	if (a <= b)
		memset(vt->dirty + a, true, (size_t)(b - a + 1));
}

/* dirty_range() for one row, at each run of text: its memset was 5 % of colored
 * text and a fifth of cursor jumps */
static void mark_row(struct vt *vt, int y)
{
	if (y + vt->view < vt->rows)
		vt->dirty[y + vt->view] = true;
}

void vt_changed_start(struct vt *vt)
{
	for (int y = 0; y < vt->rows; y++)
		vt->pri[y]->changed = vt->alt[y]->changed = false;
	vt->chg_from = (int64_t)vt->scrolled;
	vt->erased_lo = vt->erased_hi = 0;
	vt->fell_lo = INT64_MAX;
	vt->fell_hi = INT64_MIN;
	vt->chg_switched = false;
}

/* VT38 */
bool vt_switched(const struct vt *vt)
{
	return vt->chg_switched;
}

bool vt_changed(const struct vt *vt, int64_t lo, int64_t hi)
{
	if (lo > hi)
		return false;
	if (vt->chg_switched) /* every line shows another screen's */
		return true;
	int64_t s = (int64_t)vt->scrolled;
	if (hi >= s && lo < s + vt->rows) { /* compared first: lo - s may not fit */
		int y0 = lo <= s ? 0 : (int)(lo - s);
		int y1 = hi >= s + vt->rows - 1 ? vt->rows - 1 : (int)(hi - s);
		for (int y = y0; y <= y1; y++)
			if (vt->line[y]->changed)
				return true;
	}
	/* the history: ED 3, or a line that went in changed since the start */
	if (vt->erased_lo < vt->erased_hi && lo < vt->erased_hi && hi >= vt->erased_lo)
		return true;
	if (vt->fell_lo <= vt->fell_hi && lo <= vt->fell_hi && hi >= vt->fell_lo) /* changed, then out */
		return true;
	int64_t from = MAX(MAX(lo, vt->chg_from), s - vt->hist_count), to = MIN(hi, s - 1);
	for (int64_t x = from; x <= to; x++)
		if (vt->hist_chg[(vt->hist_head + vt->hist_cap - (s - x)) % vt->hist_cap])
			return true;
	return false;
}

/* every row drawn anew (VT33) */
void vt_mark_all(struct vt *vt)
{
	memset(vt->dirty, true, (size_t)vt->rows);
	vt->shift_n = 0; /* all of it is drawn anew */
}

/* The rows a moved block left to be drawn where it was: the display moves no
 * pixels then. */
static void drop_shift(struct vt *vt)
{
	if (vt->shift_n)
		memset(vt->dirty + vt->shift_top, true, (size_t)(vt->shift_bot - vt->shift_top + 1));
	vt->shift_n = 0;
}

/* Rows top to bot moved up by n, as one block: the marks move with them and
 * only the n new rows at the bottom are drawn, the display moves the pixels of
 * the others (vt.shift_n). One block until the display draws; another region,
 * or as many rows as the region has, and the region is drawn anew. Only with
 * the view at the screen (scroll_up()): scrolled back, those rows do not move
 * where they are shown. Marking every row of the region for each line feed
 * made yes draw the whole screen for every frame. */
static void shift_rows(struct vt *vt, int top, int bot, int n)
{
	if (vt->shift_n && (vt->shift_top != top || vt->shift_bot != bot))
		drop_shift(vt);
	if (vt->shift_n + n > bot - top) {
		drop_shift(vt);
		dirty_range(vt, top, bot);
		return;
	}
	memmove(vt->dirty + top, vt->dirty + top + n, (size_t)(bot - top + 1 - n));
	memset(vt->dirty + bot - n + 1, true, (size_t)n);
	vt->shift_top = top;
	vt->shift_bot = bot;
	vt->shift_n += n;
}

/* break up wide glyphs that are partially overwritten in [x0, x1] */
HOT static void fix_wide(struct vt *vt, struct row *l, int x0, int x1)
{
	if (x0 > 0 && (l->c[x0].attr & ATTR_WDUMMY))
		set_cell(l, x0 - 1, blank(vt));
	if (x1 + 1 < vt->cols && (l->c[x1].attr & ATTR_WIDE))
		set_cell(l, x1 + 1, blank(vt));
}

/* Before cells shift right from x: a glyph with x as its right half is split, so
 * both halves go. One with x as its left half moves as a whole, nothing to do. */
static void split_wide(struct vt *vt, struct row *l, int x)
{
	if (!(l->c[x].attr & ATTR_WDUMMY))
		return;
	if (x > 0)
		set_cell(l, x - 1, blank(vt));
	set_cell(l, x, blank(vt));
}

/* The row's cells from x on move n to the right, and those pushed past its end
 * are lost; the n cells at x are the caller's to write. A line that went on in
 * the next row still does: what is put in is part of it, and its wrap moves
 * along, to the end of the row at most. Not when the cells put in reach the
 * last one before the wrap: the caller writes them, and that ends the line as
 * any write there does (unwrap); nor when x is the right half of a wide glyph
 * that was the last one (RESIZE.md J4). Half a wide glyph left in the last
 * column goes, one cell mended (E2). */
static void shift_right(struct vt *vt, struct row *l, int x, int n)
{
	split_wide(vt, l, x);
	int wrap = l->wrap;
	memmove(&l->c[x + n], &l->c[x], (size_t)(vt->cols - x - n) * sizeof *l->c);
	touch(l, MIN(l->used + n, vt->cols));
	if (l->c[vt->cols - 1].attr & ATTR_WIDE)
		set_cell(l, vt->cols - 1, blank(vt));
	l->wrap = x < wrap ? MIN(wrap + n, vt->cols) : wrap;
}

static void clear_line(struct vt *vt, int y, int x0, int x1)
{
	x0 = CLAMP(x0, 0, vt->cols - 1);
	x1 = CLAMP(x1, 0, vt->cols - 1);
	fix_wide(vt, vt->line[y], x0, x1);
	fill_row(vt->line[y], x0, x1 + 1, blank(vt));
	/* erased to the end, the line ends (J3c): also one whose wrap is left of
	 * x0, where a window grown wider left it. The join of the row before
	 * stays: an erase ends its own row's line, not the one before (J6). */
	if (x1 == vt->cols - 1)
		vt->line[y]->wrap = 0;
	mark_row(vt, y);
	vt->line[y]->changed = true;
}

/* ED erased rows a to b - 1 of the screen shown whole, not the cursor's alone:
 * no prompt begins in them any more (RESIZE.md P2). The alternate screen has
 * no marks to lose. */
static void unmark(struct vt *vt, int a, int b)
{
	for (int r = a; r < b; r++)
		vt->line[r]->prompt = false;
}

/* ---- scrollback ------------------------------------------------------- */

/* The newest history line no longer goes on in the first row of the main
 * screen, which was erased: a selection over the two would join text that is
 * not one line any more. For the screen cleared (ED from its start,
 * RIS), not for a line erased, which readline does to the line it redraws.
 * And for a first row that is a new one, with the rows moved down (J5). That
 * is RESIZE.md J7, with ED 0 from the first cell, ED 1, ED 2 and RIS. */
static void hist_unwrap(struct vt *vt)
{
	if ((vt->mode & MODE_ALTSCREEN) || vt->hist_count == 0)
		return;
	int slot = (vt->hist_head - 1 + vt->hist_cap) % vt->hist_cap;
	if (vt->hist_wrap[slot]) {
		/* its line ends there now: it is copied otherwise, and it is the
		 * newest, the one before chg_from at the oldest (VT38) */
		vt->hist_chg[slot] = 1;
		vt->chg_from = MIN(vt->chg_from, (int64_t)vt->scrolled - 1);
	}
	vt->hist_wrap[slot] = 0;
	/* and it keeps what push_hist() keeps of a row that ends its line: the
	 * cells before the join that were no content go */
	vt->hist_len[slot] = content_len(vt->hist[slot], vt->hist_len[slot]);
}

/* The cells a row keeps in the history: its content (H1), and the cells
 * before a wrap whatever they are. Not the default blanks behind it: they are
 * there again where the row is shown. A screen row is blank from row.used on,
 * so the search starts there. */
static int hist_cells(const struct row *row)
{
	return MAX(content_len(row->c, row->used), row->wrap);
}

/* Slot slot of the history holds len cells; false out of memory, and then it
 * is as it was. A slot keeps its cells: once the history is full, a line that
 * fits where the one it replaces was needs no realloc. */
HOT static bool hist_room_for(struct vt *vt, int slot, int len)
{
	if (vt->hist[slot] && len <= vt->hist_room[slot])
		return true;
	struct cell *dst = realloc(vt->hist[slot], MAX(len, 1) * sizeof *dst);
	if (!dst)
		return false;
	vt->hist[slot] = dst;
	vt->hist_room[slot] = MAX(len, 1);
	return true;
}

/* The row goes into the history as it is, its join too (RESIZE.md H1); at the limit
 * the oldest row goes (H3), and the numbers count on (H5). */
HOT static void push_hist(struct vt *vt, const struct row *row)
{
	if (vt->hist_cap <= 0)
		return;
	int len = hist_cells(row), slot = vt->hist_head;
	/* the oldest line falls out at a full history: one changed since the
	 * start stays changed (VT38), as the slot takes another */
	if (vt->hist_count == vt->hist_cap && vt->hist_chg[slot]) {
		int64_t old = (int64_t)vt->scrolled - vt->hist_cap;
		if (old >= vt->chg_from) {
			vt->fell_lo = MIN(vt->fell_lo, old);
			vt->fell_hi = MAX(vt->fell_hi, old);
		}
	}
	struct cell *dst = hist_room_for(vt, slot, len) ? vt->hist[slot] : NULL;
	/* out of memory the line goes in empty: it still scrolled off, and
	 * skipping it would shift every line number a selection holds */
	if (dst)
		memcpy(dst, row->c, len * sizeof *dst);
	vt->hist_len[slot] = dst ? len : 0;
	vt->hist_wrap[slot] = dst ? row->wrap : 0;
	vt->hist_head = (slot + 1) % vt->hist_cap;
	if (vt->hist_count < vt->hist_cap)
		vt->hist_count++;
	vt->hist_chg[slot] = row->changed; /* its line in the history (VT38) */
	vt->scrolled++;
	if (vt->view > 0) { /* keep the viewed text in place (VT32) */
		int v = vt->view;
		vt->view = MIN(v + 1, vt->hist_count);
		if (vt->view == v) /* at the top of a full history: it moves */
			vt_mark_all(vt);
	}
}

/* vt_abs_line, and in *wrap the cells before the line's wrap, as row.wrap */
static const struct cell *abs_line(const struct vt *vt, int64_t abs, int *len, int *wrap)
{
	int64_t rel = abs - (int64_t)vt->scrolled;
	if (rel >= 0) {
		if (rel >= vt->rows)
			goto none;
		*len = vt->cols;
		*wrap = vt->line[rel]->wrap;
		return vt->line[rel]->c;
	}
	int64_t i = -rel - 1;
	if (i >= vt->hist_count)
		goto none;
	int slot = (int)((vt->hist_head - 1 - i + vt->hist_cap) % vt->hist_cap);
	*len = vt->hist_len[slot];
	*wrap = vt->hist_wrap[slot];
	return vt->hist[slot];
none:
	*len = *wrap = 0;
	return NULL;
}

const struct cell *vt_abs_line(const struct vt *vt, int64_t abs, int *len)
{
	int wrap;
	return abs_line(vt, abs, len, &wrap);
}

const struct cell *vt_view_line(const struct vt *vt, int r, int *len)
{
	return vt_abs_line(vt, vt_view_abs(vt, r), len);
}

int vt_abs_wraps(const struct vt *vt, int64_t abs)
{
	int n, wrap;
	abs_line(vt, abs, &n, &wrap);
	return wrap;
}

int64_t vt_abs_first(const struct vt *vt)
{
	return (int64_t)vt->scrolled - vt->hist_count;
}

/* VT32: back by delta, as far as the history goes; nothing on the alternate
 * screen */
void vt_scroll_view(struct vt *vt, int delta)
{
	if (vt->mode & MODE_ALTSCREEN)
		return;
	int v = CLAMP(vt->view + delta, 0, vt->hist_count);
	if (v != vt->view) {
		vt->view = v;
		vt_mark_all(vt);
	}
}

/* ---- scrolling -------------------------------------------------------- */

/* The line of row l ends there: what followed it went or is another now. A
 * row that went on is copied otherwise from now on (SEL8), so it changed
 * (VT38). */
static inline void end_line(struct row *l)
{
	l->changed |= l->wrap != 0; /* without a branch: 2 to 3 % of text, SGR 7 % */
	l->wrap = 0;
}

void vt_hold(struct vt *vt, int64_t lo, int64_t hi)
{
	vt->hold_lo = lo;
	vt->hold_hi = hi;
}

/* Whether rows orig to vt.bot, about to scroll in place by n, up for n > 0,
 * have a line that is held: then the move is told (VT39). Before the rows
 * turn: those that go are still where they were, and the ones output changed
 * are noted for vt_went_changed(). */
static inline bool held(struct vt *vt, int orig, int n)
{
	int64_t s = (int64_t)vt->scrolled;
	if (vt->hold_hi < s + orig || vt->hold_lo > s + vt->bot || !vt->cb.moved)
		return false;
	vt->went_lo = INT64_MAX;
	vt->went_hi = INT64_MIN;
	int g0 = n > 0 ? orig : vt->bot + n + 1, g1 = n > 0 ? orig + n - 1 : vt->bot;
	for (int r = g0; r <= g1; r++) {
		if (!vt->line[r]->changed)
			continue;
		vt->went_lo = MIN(vt->went_lo, s + r);
		vt->went_hi = s + r;
	}
	return true;
}

bool vt_went_changed(const struct vt *vt, int64_t lo, int64_t hi)
{
	return vt->went_lo <= vt->went_hi && lo <= vt->went_hi && hi >= vt->went_lo;
}

/* whether rows that scroll up from orig go into the history (RESIZE.md H1) */
static inline bool into_hist(const struct vt *vt, int orig)
{
	return orig == 0 && !(vt->mode & MODE_ALTSCREEN) && vt->hist_cap > 0;
}

/* The scroll from orig by n, up for n > 0, told to what holds its lines, or
 * those below it where n rows went into the history: they count n more. Once
 * the rows and their marks have turned (VT39). */
static void tell(struct vt *vt, int orig, int n)
{
	int64_t s = (int64_t)vt->scrolled;
	if (n < 0 || !into_hist(vt, orig))
		vt->cb.moved(vt->cb.ud, s + orig, s + vt->bot, n);
	else if (vt->cb.renumber)
		vt->cb.renumber(vt->cb.ud, s - n + vt->bot + 1, n);
}

/* Rows orig to vt.bot move up by n; the first n go, into the history from
 * the top of the main screen, and n new ones come in below. orig is in the
 * region: the top, or the cursor's row there (VT18).
 *
 * A row goes on only in the row that followed it before (RESIZE.md J5). The
 * last that moves is followed by a new row: its line ends there, unless
 * put() has just wrapped it and writes on in that row (goes_on). The row
 * above those that move is followed by another than before; not the
 * history's newest, which the rows that go there follow as they did. */
HOT static void scroll_up(struct vt *vt, int orig, int n, bool goes_on)
{
	n = CLAMP(n, 0, vt->bot - orig + 1);
	if (!goes_on)
		end_line(vt->line[vt->bot]);
	if (orig > 0)
		end_line(vt->line[orig - 1]);
	/* Into the history the lines keep their text, its count moves on, and the
	 * rows below the region, a changed one too (VT38), count n more; in
	 * place, also without a history to take them, the text is n lines up.
	 * What held one of these lines goes with it (VT39). */
	bool told;
	if (into_hist(vt, orig)) {
		for (int i = 0; i < n; i++)
			push_hist(vt, vt->line[i]);
		told = vt->bot < vt->rows - 1 &&
		       vt->hold_hi > (int64_t)vt->scrolled - n + vt->bot;
	} else {
		told = held(vt, orig, n);
	}
	struct row *tmp[n];
	memcpy(tmp, &vt->line[orig], n * sizeof *tmp);
	memmove(&vt->line[orig], &vt->line[orig + n],
		(vt->bot - orig + 1 - n) * sizeof *tmp);
	memcpy(&vt->line[vt->bot - n + 1], tmp, n * sizeof *tmp);
	for (int r = vt->bot - n + 1; r <= vt->bot; r++) {
		fill_row(vt->line[r], 0, vt->cols, blank(vt));
		vt->line[r]->prompt = false;  /* a new line: no prompt begins in it (P2) */
		vt->line[r]->changed = false; /* a new line: nothing held it */
	}
	/* Scrolled back, push_hist moved the view: the rows below the region
	 * did not change, but they are shown n rows lower now. No block is
	 * moving then: the view went back by vt_scroll_view(), which marks all. */
	if (vt->view > 0)
		dirty_range(vt, orig, into_hist(vt, orig) ? vt->rows - 1 : vt->bot);
	else
		shift_rows(vt, orig, vt->bot, n);
	if (told)
		tell(vt, orig, n);
}

/* Rows orig to vt.bot move down by n, orig in the region as for scroll_up(); the
 * last n go, and n new ones come in above. The row above them is followed by a new
 * one then, and so is the history's newest above the first row; the last that stays
 * by what is below the region, or by nothing: their lines end (RESIZE.md J5). */
HOT static void scroll_down(struct vt *vt, int orig, int n)
{
	n = CLAMP(n, 0, vt->bot - orig + 1);
	if (orig > 0)
		end_line(vt->line[orig - 1]);
	else
		hist_unwrap(vt);
	if (n <= vt->bot - orig)
		end_line(vt->line[vt->bot - n]);
	bool told = held(vt, orig, -n);
	struct row *tmp[n];
	memcpy(tmp, &vt->line[vt->bot - n + 1], n * sizeof *tmp);
	memmove(&vt->line[orig + n], &vt->line[orig],
		(vt->bot - orig + 1 - n) * sizeof *tmp);
	memcpy(&vt->line[orig], tmp, n * sizeof *tmp);
	for (int r = orig; r < orig + n; r++) {
		fill_row(vt->line[r], 0, vt->cols, blank(vt));
		vt->line[r]->prompt = false;  /* a new line: no prompt begins in it (P2) */
		vt->line[r]->changed = false; /* a new line: nothing held it */
	}
	dirty_range(vt, orig, vt->bot);
	if (told)
		tell(vt, orig, -n);
}

/* LF, VT, FF, IND: down a row, or the region scrolls at its bottom; nothing in
 * the last row below it (VT14). wrapped: put() has set the wrap of the
 * cursor's row and writes on in the row this gives it */
static void index_down(struct vt *vt, bool wrapped)
{
	if (vt->c.y == vt->bot)
		scroll_up(vt, vt->top, 1, wrapped);
	else if (vt->c.y < vt->rows - 1)
		vt->c.y++;
}

/* RI: as index_down() upwards (VT14) */
static void reverse_index(struct vt *vt)
{
	if (vt->c.y == vt->top)
		scroll_down(vt, vt->top, 1);
	else if (vt->c.y > 0)
		vt->c.y--;
}

/* ---- cursor ----------------------------------------------------------- */

/* in origin mode no move leaves the region (VT13) */
static void moveto(struct vt *vt, int x, int y)
{
	int lo = 0, hi = vt->rows - 1;
	if (vt->c.origin) {
		lo = vt->top;
		hi = vt->bot;
	}
	vt->c.x = CLAMP(x, 0, vt->cols - 1);
	vt->c.y = CLAMP(y, lo, hi);
	vt->c.wrapnext = false;
}

/* the row origin mode counts from */
static int origin_row(const struct vt *vt)
{
	return vt->c.origin ? vt->top : 0;
}

/* absolute position, honoring origin mode */
static void moveto_abs(struct vt *vt, int x, int y)
{
	moveto(vt, x, y + origin_row(vt));
}

/* In lastcp: without autowrap the character went into the last column, where the
 * cursor stays on it; a mark that follows is its, not the one's before (VT47) */
#define LASTCP_EDGE (1u << 31)

/* the cursor to column x of its row after writing: past the last one it stays
 * there, with a wrap pending if autowrap is on */
static void advance(struct vt *vt, int x, bool wrap)
{
	vt->c.x = x;
	if (x >= vt->cols) {
		vt->c.x = vt->cols - 1;
		vt->c.wrapnext = wrap;
		if (!wrap)
			vt->lastcp |= LASTCP_EDGE;
	}
}

/* VT24: place, pending wrap, attributes, character sets and origin mode, one
 * for each screen */
static void save_cursor(struct vt *vt)
{
	if (vt->mode & MODE_ALTSCREEN) {
		vt->saved_alt = vt->c;
	} else {
		vt->saved_pri = vt->c;
		vt->pri_saved = true;
	}
}

/* With origin mode among what comes back, into the region as it is now: it may
 * be another than the cursor was saved in, and CPR counts from its top (VT24) */
static void restore_cursor(struct vt *vt)
{
	vt->c = (vt->mode & MODE_ALTSCREEN) ? vt->saved_alt : vt->saved_pri;
	vt->c.x = MIN(vt->c.x, vt->cols - 1);
	vt->c.y = MIN(vt->c.y, vt->rows - 1);
	if (vt->c.origin)
		vt->c.y = CLAMP(vt->c.y, vt->top, vt->bot);
}

static void default_cursor(struct vt_cursor *c)
{
	memset(c, 0, sizeof *c);
	c->tmpl = (struct cell){ ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };
}

/* The tab stops are kept for the widest screen there can be, as xterm keeps
 * them: a resize leaves them alone, and a narrower window and back loses
 * none (RESIZE.md 2.9). Every eighth column (VT15). */
static void reset_tabs(struct vt *vt)
{
	for (int i = 0; i < VT_MAX_COLS; i++)
		vt->tabs[i] = i && i % 8 == 0;
}

/* HT and CHT forward, CBT back, n stops, the edge at most (VT15) */
static void tab(struct vt *vt, int n)
{
	int x = vt->c.x;
	if (n > 0) {
		while (n-- && x < vt->cols - 1)
			while (++x < vt->cols - 1 && !vt->tabs[x])
				;
	} else {
		while (n++ && x > 0)
			while (--x > 0 && !vt->tabs[x])
				;
		vt->c.wrapnext = false;
	}
	/* forward, a wrap that is pending stays so, as in xterm 407: the cursor
	 * is in the last column and goes nowhere */
	vt->c.x = x;
}

/* ---- screens and reset ------------------------------------------------ */

/* the screen shown asked for again: no change (VT22); a switch ends the view
 * scrolled back (VT32) */
static void set_altscreen(struct vt *vt, bool on, bool clear)
{
	if (!!(vt->mode & MODE_ALTSCREEN) == on)
		return;
	if (on) {
		/* the main screen's cursor row for vt_resize meanwhile: the cursor
		 * goes on to the alternate one, and only 1049 saves it on the way
		 * (RESIZE.md S6) */
		vt->pri_y = vt->c.y;
		vt->mode |= MODE_ALTSCREEN;
		vt->line = vt->alt;
		if (clear) {
			for (int r = 0; r < vt->rows; r++)
				fill_row(vt->alt[r], 0, vt->cols, blank(vt));
			vt->c.wrapnext = false; /* an erase, as ED 2 (VT22) */
		}
	} else {
		vt->mode &= ~MODE_ALTSCREEN;
		vt->line = vt->pri;
	}
	vt->view = 0;
	vt_mark_all(vt);
	vt->chg_switched = true; /* every line shows the other screen (VT38) */
}

/* DECSTR, as RESIZE.md 2.9 says; mouse, focus, bracketed paste and the
 * screen shown stay, modifyOtherKeys goes with the other key modes, as xterm
 * (VT26) */
static void soft_reset(struct vt *vt)
{
	vt->mode &= ~(MODE_INSERT | MODE_HIDECURSOR | MODE_APPCURSOR |
		      MODE_APPKEYPAD | MODE_MOK1 | MODE_MOK2);
	vt->cursor_style = CURSOR_BLOCK; /* as xterm, so is2 undoes a bar vim left */
	mark_row(vt, vt->c.y);
	vt->mode |= MODE_AUTOWRAP;
	vt->top = 0;
	vt->bot = vt->rows - 1;
	int x = vt->c.x, y = vt->c.y;
	bool wrapnext = vt->c.wrapnext; /* kept, as xterm */
	default_cursor(&vt->c);
	vt->c.x = x;
	vt->c.y = y;
	vt->c.wrapnext = wrapnext;
	/* only the saved cursor of the screen it is on, as xterm */
	struct vt_cursor *saved = vt->mode & MODE_ALTSCREEN ? &vt->saved_alt : &vt->saved_pri;
	*saved = vt->c;
	/* home, and no wrap pending: none saved is the same in a window of any
	 * size (RESIZE.md C2). xterm keeps the cursor's pending wrap there. */
	saved->x = saved->y = 0;
	saved->wrapnext = false;
	if (saved == &vt->saved_pri)
		vt->pri_saved = false;
}

/* RIS: as new, but for the history (VT25) */
void vt_reset(struct vt *vt)
{
	set_altscreen(vt, false, false);
	hist_unwrap(vt);
	vt->mode = MODE_AUTOWRAP;
	vt->cursor_style = CURSOR_BLOCK;
	default_cursor(&vt->c);
	vt->saved_pri = vt->saved_alt = vt->c;
	vt->pri_saved = false;
	vt->top = 0;
	vt->bot = vt->rows - 1;
	vt->state = ST_GROUND;
	vt->utf8_need = 0;
	vt->lastcp = 0;
	reset_tabs(vt);
	for (int r = 0; r < vt->rows; r++) {
		fill_row(vt->pri[r], 0, vt->cols, blank(vt));
		fill_row(vt->alt[r], 0, vt->cols, blank(vt));
		vt->pri[r]->prompt = false; /* no prompt begins there (P2) */
	}
	vt->view = 0;
	vt_mark_all(vt);
	for (int r = 0; r < vt->rows; r++) /* both screens erased (VT38) */
		vt->pri[r]->changed = vt->alt[r]->changed = true;
}

/* the size clamped; NULL with nothing allocated; as after RIS (VT34) */
struct vt *vt_new(int cols, int rows, int histsize, const struct vt_callbacks *cb)
{
	struct vt *vt = calloc(1, sizeof *vt);
	if (!vt)
		return NULL;
	vt->cols = CLAMP(cols, 1, VT_MAX_COLS);
	vt->rows = CLAMP(rows, 1, VT_MAX_ROWS);
	vt->pri = alloc_screen(vt->cols, vt->rows);
	vt->alt = alloc_screen(vt->cols, vt->rows);
	vt->line = vt->pri;
	vt->dirty = calloc(vt->rows, sizeof *vt->dirty);
	vt->tabs = calloc(VT_MAX_COLS, sizeof *vt->tabs);
	vt->went_lo = INT64_MAX;
	vt->went_hi = INT64_MIN;
	vt_hold(vt, INT64_MAX, INT64_MIN); /* none (VT39) */
	vt->hist_cap = MAX(histsize, 0);
	if (vt->hist_cap) {
		vt->hist = calloc(vt->hist_cap, sizeof *vt->hist);
		vt->hist_len = calloc(vt->hist_cap, sizeof *vt->hist_len);
		vt->hist_room = calloc(vt->hist_cap, sizeof *vt->hist_room);
		vt->hist_wrap = calloc(vt->hist_cap, sizeof *vt->hist_wrap);
		vt->hist_chg = calloc(vt->hist_cap, sizeof *vt->hist_chg);
	}
	if (!vt->pri || !vt->alt || !vt->dirty || !vt->tabs ||
	    (vt->hist_cap && (!vt->hist || !vt->hist_len || !vt->hist_room || !vt->hist_wrap ||
			      !vt->hist_chg))) {
		vt_free(vt);
		return NULL;
	}
	if (cb)
		vt->cb = *cb;
	vt_reset(vt);
	vt_changed_start(vt); /* nothing written yet */
	return vt;
}

void vt_free(struct vt *vt)
{
	free_screen(vt->pri, vt->rows);
	free_screen(vt->alt, vt->rows);
	for (int i = 0; vt->hist && i < vt->hist_cap; i++)
		free(vt->hist[i]);
	free(vt->hist);
	free(vt->hist_len);
	free(vt->hist_room);
	free(vt->hist_wrap);
	free(vt->hist_chg);
	free(vt->dirty);
	free(vt->tabs);
	free(vt->ul_col);
	free(vt->ul_hash);
	free(vt);
}

/* A new screen holding what fits of old, which is left as it is: its row
 * shift as the first one, or with -shift rows left blank above it for the
 * caller. Each row is cut to cols or padded with default blanks, as the
 * rows of both screens are at another width (RESIZE.md R3, R4): a wide glyph
 * cut in half is erased, a join behind the cut ends its line, and a wider
 * row keeps its join where it was. The cells padded are blanks an erase
 * left, so I2 holds behind the join. At the same width: as it is. A row
 * keeps its prompt's mark (P2). The first skip rows are left blank too: the
 * caller's, for rows laid out anew (P4). */
static struct row **copy_screen(const struct vt *vt, struct row **old, int shift,
				int cols, int rows, int skip)
{
	struct row **s = alloc_screen(cols, rows);
	if (!s)
		return NULL;
	struct cell b = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };
	for (int r = MAX(skip, -shift); r < rows && r + shift < vt->rows; r++) {
		const struct row *o = old[r + shift];
		s[r]->prompt = o->prompt;
		s[r]->used = MIN(o->used, cols);
		memcpy(s[r]->c, o->c, s[r]->used * sizeof *o->c);
		s[r]->wrap = o->wrap <= cols ? o->wrap : 0;
		if (cols < vt->cols && (s[r]->c[cols - 1].attr & ATTR_WIDE))
			s[r]->c[cols - 1] = b;
	}
	/* the row a last row went on into was cut off: the line ends there, or
	 * what is written below it later would be joined to it (I3) */
	if (rows + shift < vt->rows)
		s[rows - 1]->wrap = 0;
	return s;
}

/* The slot of the history line back lines up, 0 for the newest. */
static int hist_slot(const struct vt *vt, int back)
{
	return (vt->hist_head - 1 - back + vt->hist_cap) % vt->hist_cap;
}

/* The last row of the main screen that has content or goes on, the cursor's
 * row cy if none comes after it (RESIZE.md 2.6, e) */
static int screen_end(const struct vt *vt, int cy)
{
	int e = vt->rows - 1;
	while (e > cy && !vt->pri[e]->wrap && !content_len(vt->pri[e]->c, vt->pri[e]->used))
		e--;
	return e;
}

/* The cursor's column clamped, its pending wrap kept only at the same width
 * (RESIZE.md C1), its row clamped too, which drops the wrap */
static void clamp_cursor(struct vt_cursor *c, int cols, int rows, bool same)
{
	int y = CLAMP(c->y, 0, rows - 1);
	c->wrapnext = c->wrapnext && same && y == c->y;
	c->x = CLAMP(c->x, 0, cols - 1);
	c->y = y;
}

/* The row the main screen starts with now, counted from its first
 * (RESIZE.md 2.6): where it started (V1), a taller window taking as many
 * rows back from the history as it grew (V2); then the end of the text on
 * the screen, a shorter window moving rows into the history from the top,
 * and no row taken back the history's h rows do not have (V3); the cursor's
 * row py too, which wins (V4). What is below the screen then is lost (V5). */
static int64_t screen_start(const struct vt *vt, int rows, int py, int64_t h)
{
	int64_t t = -MAX(0, rows - vt->rows);
	t = MAX(MAX(t, screen_end(vt, py) - (rows - 1)), -h);
	return MIN(t, py);
}

/* The cursors after the main screen moved t rows up and the alternate one
 * ashift: the main screen's cursor py and its saved one with their rows,
 * none saved since a reset staying home (C2); ac, the alternate screen's
 * cursor or behind the main screen its saved one, and while it is shown the
 * saved one too (X1). vt_resize() clamps them (C1). */
static void move_cursors(struct vt *vt, int *py, int64_t t, struct vt_cursor *ac, int ashift)
{
	*py -= (int)t;
	if (vt->pri_saved)
		vt->saved_pri.y -= (int)t;
	ac->y -= ashift;
	if (vt->mode & MODE_ALTSCREEN)
		vt->saved_alt.y -= ashift;
}

/* ---- reflow ----------------------------------------------------------- */

/* p of RESIZE.md P3: the row of the main screen in which the prompt begins
 * that a shell has out, the lowest one marked at or above the cursor's row
 * py; 0 without one, as with the mark in the first row: no row is above it. */
static int prompt_row(const struct vt *vt, int py)
{
	for (int r = MIN(py, vt->rows - 1); r > 0; r--)
		if (vt->pri[r]->prompt)
			return r;
	return 0;
}

/* The lines of the history, of the rows of the main screen a shorter window
 * moves into it and of those above a marked prompt (P3), laid out for another
 * width (RESIZE.md R1, R2), but the line that goes on into the rows the screen
 * keeps, cut (R5): walked once to count the rows, and again to fill them in
 * from lo on, those before top into the history's new slots, the rest into
 * the screen's first rows: those a taller window takes back (V2), and those
 * that stay above the prompt (P4). */
struct reflow {
	const struct vt *vt;
	int cols;
	int n;       /* the old rows walked, counted from the oldest */
	int64_t row; /* the row being filled */
	int x;       /* its cells */
	bool out;    /* the second walk */
	int64_t lo, top;
	struct cell *buf;
	struct row **scr;
	struct cell **hist;
	int *hist_len, *hist_room, *hist_wrap;
	bool nomem;
};

/* Old row g, counted from the oldest row of the history: its cells, len of
 * them kept, and its join */
static const struct cell *old_cells(const struct vt *vt, int g, int *len, int *wrap)
{
	if (g < vt->hist_count) {
		int slot = hist_slot(vt, vt->hist_count - 1 - g);
		*len = vt->hist_len[slot];
		*wrap = vt->hist_wrap[slot];
		return vt->hist[slot];
	}
	const struct row *r = vt->pri[g - vt->hist_count];
	*len = r->used;
	*wrap = r->wrap;
	return r->c;
}

/* Old row g: its cells, in *n those of its line (RESIZE.md 1.1), in *more
 * whether the line goes on in the next row */
static const struct cell *old_row(const struct vt *vt, int g, int *n, bool *more)
{
	int len, wrap;
	const struct cell *l = old_cells(vt, g, &len, &wrap);
	*more = wrap > 0; /* the last row of the screen has none (I3) */
	*n = wrap ? wrap : content_len(l, len);
	return l;
}

/* The row being filled is done: its line goes on after wrap cells, or ends
 * with 0. Out of memory it sets rf->nomem, which ends the walk. */
static void row_done(struct reflow *rf, int wrap)
{
	if (rf->out && rf->row >= rf->lo && !rf->nomem) {
		size_t size = (size_t)rf->x * sizeof *rf->buf;
		if (rf->row < rf->top) {
			/* the history keeps a row's content, as push_hist() (H1) */
			int k = (int)(rf->row - rf->lo), len = MAX(content_len(rf->buf, rf->x), wrap);
			size = (size_t)len * sizeof *rf->buf;
			rf->hist[k] = malloc(size ? size : sizeof *rf->buf);
			if (rf->hist[k]) {
				memcpy(rf->hist[k], rf->buf, size);
				rf->hist_len[k] = len;
				rf->hist_room[k] = MAX(len, 1);
				rf->hist_wrap[k] = wrap;
			} else {
				rf->nomem = true;
			}
		} else {
			struct row *l = rf->scr[rf->row - rf->top];
			memcpy(l->c, rf->buf, size);
			l->used = rf->x;
			l->wrap = wrap;
		}
	}
	rf->row++;
	rf->x = 0;
}

/* The first rf->n old rows laid out at rf->cols (RESIZE.md R1, R2), but the
 * line that goes on past them into a row of the screen, whose rows are cut
 * (R5) */
static void reflow_walk(struct reflow *rf)
{
	const struct vt *vt = rf->vt;
	int cols = rf->cols;
	bool joined = false; /* the row before goes on in this one */
	int n;
	bool more;
	/* R5: a line editor counts the rows of a command line taller than the
	 * window in the history too */
	int cut0 = rf->n;
	if (cut0 && (old_row(vt, cut0 - 1, &n, &more), more)) {
		cut0--;
		while (cut0 > 0 && (old_row(vt, cut0 - 1, &n, &more), more))
			cut0--;
	}
	rf->row = 0;
	rf->x = 0;
	for (int g = 0; g < cut0 && !rf->nomem; g++) {
		const struct cell *l = old_row(vt, g, &n, &more);
		/* R1: the line went on into a row that is empty now: it ends in
		 * an empty row still, the row before joined where its cells end;
		 * with none of them left (R2) it is one row. A row without cells
		 * has no join (old_row()): it ends the line. */
		if (joined && !n && rf->x)
			row_done(rf, rf->x);
		joined = more;
		for (int i = 0; i < n; i++) {
			/* its right half next to it (I5), before the join (J2, J4) */
			int w = l[i].attr & ATTR_WIDE ? 2 : 1;
			if (w > cols) { /* R2: no room in one column */
				i += w - 1;
				continue;
			}
			/* R2: a wide glyph that does not fit goes on in the next row,
			 * the last cell a default blank */
			if (rf->x + w > cols)
				row_done(rf, rf->x);
			if (rf->out) {
				rf->buf[rf->x] = l[i];
				if (w == 2)
					rf->buf[rf->x + 1] = l[i + 1];
			}
			rf->x += w;
			i += w - 1;
		}
		if (!more)
			row_done(rf, 0);
	}
	/* R5: cut as copy_screen() cuts a row (R3); the line before has ended,
	 * and the row filled is empty */
	struct cell b = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };
	for (int g = cut0; g < rf->n && !rf->nomem; g++) {
		int len, wrap;
		const struct cell *l = old_cells(vt, g, &len, &wrap);
		rf->x = MIN(len, cols);
		if (rf->out) {
			memcpy(rf->buf, l, (size_t)rf->x * sizeof *l);
			if (len > cols && (rf->buf[cols - 1].attr & ATTR_WIDE))
				rf->buf[cols - 1] = b;
		}
		row_done(rf, wrap <= cols ? wrap : 0);
	}
}

/* Another width (RESIZE.md 2.4, 2.6, 2.10): the history laid out anew, and
 * with it the rows of the main screen above a marked prompt (P3); the other
 * rows of both screens cut (R3, R4); py the main screen's cursor row, ac the
 * alternate screen's cursor and ashift the rows it loses at the top. false out
 * of memory, with nothing changed. */
static bool reflow(struct vt *vt, int cols, int rows, int *py, struct vt_cursor *ac,
		   int ashift)
{
	bool alt = vt->mode & MODE_ALTSCREEN;
	/* V1 to V4 as at the same width, for the rows the screen keeps as rows
	 * (R4), first without V3's h: more rows than a taller window takes back
	 * (V2), so it does not bind. The rows before m are laid out: those V3
	 * moves into the history (R1), and those above the prompt (P3); a
	 * prompt's row V3 moves into the history counts as no mark (P3). */
	int64_t t0 = screen_start(vt, rows, *py, VT_MAX_ROWS);
	int m = MAX((int)MAX(t0, 0), prompt_row(vt, *py));
	struct reflow rf = { .vt = vt, .cols = cols, .n = vt->hist_count + m };
	reflow_walk(&rf);
	/* V3's h, the rows laid out: the screen shows the last pull of them above
	 * row m, as many as were above it and as a taller window adds (P4, V2),
	 * and no more than there are */
	int64_t h = rf.row;
	int pull = (int)MIN(m - t0, h);
	int64_t t = m - pull, top = h - pull;
	int nh = (int)MIN(top, vt->hist_cap); /* the oldest beyond the limit go (H3) */

	/* everything new first, so a failure leaves the terminal as it was (A6) */
	rf.out = true;
	rf.lo = top - nh;
	rf.top = top;
	rf.scr = copy_screen(vt, vt->pri, m - pull, cols, rows, pull);
	rf.buf = malloc((size_t)cols * sizeof *rf.buf);
	struct row **nalt = copy_screen(vt, vt->alt, ashift, cols, rows, 0);
	bool *ndirty = calloc(rows, sizeof *ndirty);
	uint8_t *nchg = NULL;
	if (vt->hist_cap) {
		rf.hist = calloc(vt->hist_cap, sizeof *rf.hist);
		rf.hist_len = calloc(vt->hist_cap, sizeof *rf.hist_len);
		rf.hist_room = calloc(vt->hist_cap, sizeof *rf.hist_room);
		rf.hist_wrap = calloc(vt->hist_cap, sizeof *rf.hist_wrap);
		nchg = calloc(vt->hist_cap, sizeof *nchg);
	}
	rf.nomem = !rf.scr || !rf.buf || !nalt || !ndirty ||
		   (vt->hist_cap && (!rf.hist || !rf.hist_len || !rf.hist_room || !rf.hist_wrap ||
				     !nchg));
	if (!rf.nomem)
		reflow_walk(&rf);
	free(rf.buf);
	if (rf.nomem) {
		free_screen(rf.scr, rows);
		free_screen(nalt, rows);
		free(ndirty);
		for (int i = 0; rf.hist && i < vt->hist_cap; i++)
			free(rf.hist[i]);
		free(rf.hist);
		free(rf.hist_len);
		free(rf.hist_room);
		free(rf.hist_wrap);
		free(nchg);
		return false;
	}

	/* the new history in the old one's place, changed by R1, R5 and H3
	 * alone (H2): its oldest row keeps its number, the rest count on from
	 * it (H5) */
	if (vt->hist_cap) {
		int64_t first = vt_abs_first(vt);
		for (int i = 0; i < vt->hist_cap; i++)
			free(vt->hist[i]);
		free(vt->hist);
		free(vt->hist_len);
		free(vt->hist_room);
		free(vt->hist_wrap);
		free(vt->hist_chg);
		vt->hist = rf.hist;
		vt->hist_len = rf.hist_len;
		vt->hist_room = rf.hist_room;
		vt->hist_wrap = rf.hist_wrap;
		vt->hist_chg = nchg;
		vt->hist_count = nh;
		vt->hist_head = nh % vt->hist_cap;
		vt->scrolled = (uint64_t)(first + top);
	}
	free_screen(vt->pri, vt->rows);
	free_screen(vt->alt, vt->rows);
	vt->pri = rf.scr;
	vt->alt = nalt;
	vt->line = alt ? vt->alt : vt->pri;
	free(vt->dirty);
	vt->dirty = ndirty;

	move_cursors(vt, py, t, ac, ashift);
	return true;
}

/* Another height alone (RESIZE.md 2.6): the rows stay as they are; false out
 * of memory, with nothing changed */
static bool new_height(struct vt *vt, int rows, int *py, struct vt_cursor *ac, int ashift)
{
	bool alt = vt->mode & MODE_ALTSCREEN;
	/* The history is as wide as the screen: the rows fit. */
	int64_t t = screen_start(vt, rows, *py, vt->hist_count);
	int pshift = (int)MAX(t, 0), pull = (int)MAX(-t, 0);

	/* everything new first, so a failure leaves the terminal as it was (A6):
	 * the rows that go into the history get their cells now, and push_hist()
	 * below cannot fail. A slot taken twice, by a history shorter than the
	 * rows that go, holds the larger. */
	int cols = vt->cols;
	struct row **npri = copy_screen(vt, vt->pri, pshift - pull, cols, rows, 0);
	struct row **nalt = copy_screen(vt, vt->alt, ashift, cols, rows, 0);
	bool *ndirty = calloc(rows, sizeof *ndirty);
	bool room = true;
	for (int i = 0; i < pshift && vt->hist_cap && room; i++)
		room = hist_room_for(vt, (vt->hist_head + i) % vt->hist_cap,
				     hist_cells(vt->pri[i]));
	if (!npri || !nalt || !ndirty || !room) {
		free_screen(npri, rows);
		free_screen(nalt, rows);
		free(ndirty);
		return false;
	}
	for (int i = 0; i < pshift; i++)
		push_hist(vt, vt->pri[i]);
	/* the rows taken back, the oldest in the top row: wrap and all, and with
	 * no memory needed; then out of the history, onto the screen again (H6) */
	for (int i = 0; i < pull; i++) {
		int slot = hist_slot(vt, pull - 1 - i);
		struct row *l = npri[i];
		l->used = vt->hist_len[slot];
		if (l->used)
			memcpy(l->c, vt->hist[slot], l->used * sizeof *l->c);
		l->wrap = vt->hist_wrap[slot];
	}
	if (pull) {
		vt->hist_head = hist_slot(vt, pull - 1);
		vt->hist_count -= pull;
		vt->scrolled -= pull; /* the rows count from the same place still (H5) */
	}
	free_screen(vt->pri, vt->rows);
	free_screen(vt->alt, vt->rows);
	vt->pri = npri;
	vt->alt = nalt;
	vt->line = alt ? vt->alt : vt->pri;
	move_cursors(vt, py, t, ac, ashift);

	free(vt->dirty);
	vt->dirty = ndirty;
	return true;
}

bool vt_resize(struct vt *vt, int cols, int rows)
{
	cols = CLAMP(cols, 1, VT_MAX_COLS);
	rows = CLAMP(rows, 1, VT_MAX_ROWS);
	if (cols == vt->cols && rows == vt->rows)
		return true;
	bool alt = vt->mode & MODE_ALTSCREEN;
	/* The main screen's cursor row: behind the alternate screen, where it was
	 * when that one took over (S6, X2). Not saved_pri: 47 and 1047 save no
	 * cursor, and it holds what DECSC last left, the top row if nothing. */
	int *py = alt ? &vt->pri_y : &vt->c.y;
	/* The alternate screen loses rows at the top only as far as its cursor
	 * needs, the saved one while the main screen is shown (X1) */
	struct vt_cursor *ac = alt ? &vt->c : &vt->saved_alt;
	int ashift = MAX(0, ac->y - (rows - 1));
	bool same = cols == vt->cols;
	if (!same) {
		if (!reflow(vt, cols, rows, py, ac, ashift))
			return false;
	} else if (!new_height(vt, rows, py, ac, ashift)) {
		return false;
	}
	vt->cols = cols;
	vt->rows = rows;
	vt->top = 0;
	vt->bot = rows - 1;
	clamp_cursor(&vt->c, cols, rows, same);
	clamp_cursor(&vt->saved_pri, cols, rows, same);
	clamp_cursor(&vt->saved_alt, cols, rows, same);
	vt->view = 0;
	vt_mark_all(vt);
	vt_changed_start(vt); /* the rows new: counted from here (VT38) */
	return true;
}

/* ---- printing --------------------------------------------------------- */

/* The letter base and mark make, 0 for none (VT47) */
static uint32_t compose(uint32_t base, uint32_t mark)
{
	size_t lo = 0, hi = sizeof composed / sizeof *composed;
	if (mark < 0x300 || mark > 0x36f)
		return 0;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		const uint16_t *p = composed[mid];
		if (p[0] == base && p[1] == mark)
			return p[2];
		if (p[0] < base || (p[0] == base && p[1] < mark))
			lo = mid + 1;
		else
			hi = mid;
	}
	return 0;
}

_Static_assert(COMPOSE_PARTS <= VT_APART_MAX, "vt_apart() has no room for a letter's parts");

/* The base and the mark of a letter, as in apart; NULL for one that is none */
static const uint16_t *parted(uint32_t cp)
{
	size_t lo = 0, hi = sizeof apart / sizeof *apart;
	if (cp < apart[0][0])
		return NULL; /* ASCII, as most bases are */
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		if (apart[mid][0] == cp)
			return apart[mid];
		if (apart[mid][0] < cp)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

int vt_apart(uint32_t cp, uint32_t out[VT_APART_MAX])
{
	const uint16_t *p;
	int n = 1;
	/* from the last mark back: ế is ê and U+0301, ê is e and U+0302 */
	while (n < VT_APART_MAX && (p = parted(cp))) {
		out[VT_APART_MAX - n] = p[2];
		cp = p[1];
		n++;
	}
	out[VT_APART_MAX - n] = cp;
	memmove(out, &out[VT_APART_MAX - n], (size_t)n * sizeof *out);
	return n;
}

/* A combining mark goes into the character before the cursor, where the two make
 * one letter: u and U+0308 are ü, as a Mac writes file names. Dropped otherwise
 * (VT47). By the cursor's place and not by what was printed last, so a color
 * begun between the two does not part them, as grep does. */
static void put_mark(struct vt *vt, uint32_t mark)
{
	const struct vt_cursor *c = &vt->c;
	int x = c->x;
	/* with a wrap pending the character is in the cursor's cell, and without
	 * autowrap in the last column where it was printed there */
	if (!c->wrapnext && !(vt->lastcp & LASTCP_EDGE)) {
		if (!(vt->mode & MODE_AUTOWRAP) && x == vt->cols - 1 && !vt->lastcp)
			return; /* in which of the two nothing tells any more */
		if (--x < 0)
			return;
	}
	struct row *row = vt->line[c->y];
	struct cell *l = &row->c[x];
	uint32_t cp = l->attr & ATTR_DECGFX ? 0 : compose(l->cp, mark);
	if (!cp)
		return;
	/* ê as it is and a mark: copied as the letter, not as three */
	if (!parted(l->cp))
		l->attr |= ATTR_APART;
	l->cp = cp;
	mark_row(vt, c->y);
	row->changed = true;
}

/* Format characters of width 0 that are not marks on the one before: those
 * xterm 407 counts as controls (charclass.c), but FFF9 to FFFB, of width 1 to
 * glibc; other ones of width 0 are marks to it. */
static bool format_char(uint32_t cp)
{
	return (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x202a && cp <= 0x202e) ||
	       (cp >= 0x2060 && cp <= 0x206f) || cp == 0xfeff;
}

/* true when REP may still repeat what it had: a character was printed, or a
 * combining mark went on it; false for what ends it, as xterm 407 has it */
static bool put(struct vt *vt, uint32_t cp)
{
	struct vt_cursor *c = &vt->c;
	if (cp >= 0x80 && cp < 0xa0)
		return false; /* a C1 control is none, and is not printed (VT4) */
	uint32_t orig = cp; /* for REP, which goes through DEC graphics again */
	uint16_t gfx = 0;
	if (c->charset[c->gl] && cp >= 0x5f && cp <= 0x7e) {
		cp = dec_graphics[cp - 0x5f];
		gfx = ATTR_DECGFX;
	}
	int w = charwidth(cp);
	/* a mark goes into the character before, or nowhere (VT47); dropped is a
	 * format character, which ends what REP repeats (VT12), and one wider than
	 * the screen (RESIZE.md W3) */
	if (w == 0) {
		if (format_char(cp))
			return false;
		put_mark(vt, cp);
		return true;
	}
	if (w > vt->cols)
		return false;

	bool wrap = vt->mode & MODE_AUTOWRAP;
	if (wrap && (c->wrapnext || c->x + w > vt->cols)) {
		/* A wide glyph that did not fit leaves the last cell out of the line
		 * where an erase left it blank: no text, so a copy passes over it.
		 * With anything else there the cell is the line's (RESIZE.md J2). */
		struct row *l = vt->line[c->y];
		bool gap = !c->wrapnext && is_erased(l->c[vt->cols - 1]);
		/* Not where the cursor stays in its row, the last of the screen
		 * below a scroll region: the character goes over the row's first
		 * cell, and the row goes on nowhere (J1). */
		if (c->y == vt->bot || c->y < vt->rows - 1) {
			/* a row that ended its line goes on now: it is copied with
			 * its blanks from here on (SEL8), so it changed (VT38) */
			int join = gap ? vt->cols - 1 : vt->cols;
			l->changed |= l->wrap != join; /* without a branch, as end_line() */
			l->wrap = join;
			touch(l, l->wrap);
		}
		c->x = 0;
		index_down(vt, true);
	} else if (c->x + w > vt->cols) {
		c->x = vt->cols - w; /* no autowrap: over the last cells (W2) */
	}
	c->wrapnext = false;

	struct row *row = vt->line[c->y];
	if (vt->mode & MODE_INSERT)
		shift_right(vt, row, c->x, w);
	else
		fix_wide(vt, row, c->x, c->x + w - 1);
	/* written, with the cursor's colors and attributes (RESIZE.md W1) */
	struct cell *l = row->c;
	uint16_t base = (c->tmpl.attr & ~(ATTR_WIDE | ATTR_WDUMMY)) | gfx | ATTR_TEXT;
	l[c->x] = c->tmpl;
	l[c->x].cp = cp;
	l[c->x].attr = base | (w == 2 ? ATTR_WIDE : 0);
	if (w == 2) {
		l[c->x + 1] = l[c->x];
		l[c->x + 1].cp = 0;
		l[c->x + 1].attr = base | ATTR_WDUMMY;
	}
	wrote(row, c->x + w);
	mark_row(vt, c->y);
	row->changed = true;
	vt->lastcp = orig;
	advance(vt, c->x + w, wrap); /* behind it, or a wrap pending (VT10) */
	return true;
}

/* REP: n copies of cp, a character w cells wide, a row at a time, as n calls of
 * put() would leave them, each written (RESIZE.md W1); in insert mode each row
 * moves once rather than n times. Without autowrap the cursor stops at the edge,
 * and what comes after writes the same cell again: nothing more to do. */
static void rep_row(struct vt *vt, uint32_t cp, int w, int n)
{
	struct vt_cursor *c = &vt->c;
	while (n > 0) {
		int x0 = c->x, y0 = c->y;
		put(vt, cp); /* wraps, DEC graphics, the cells to copy */
		n--;
		if (!(vt->mode & MODE_AUTOWRAP) && c->x == x0 && c->y == y0)
			return;
		/* only once put() went w cells on in the row: then the copy is at
		 * x - w; not after a wrap */
		if (!n || c->wrapnext || c->y != y0 || c->x != x0 + w)
			continue;
		struct row *l = vt->line[c->y];
		int x = c->x, k = MIN(n, (vt->cols - x) / w);
		if (!k)
			continue;
		struct cell cell[2] = { l->c[x - w], l->c[x - 1] }; /* put() mended the edges */
		if (vt->mode & MODE_INSERT)
			shift_right(vt, l, x, k * w); /* put() left no half glyph at x */
		else
			fix_wide(vt, l, x, x + k * w - 1); /* as put_ascii */
		for (int i = 0; i < k * w; i++)
			l->c[x + i] = cell[i % w == 0 ? 0 : 1];
		wrote(l, x + k * w);
		n -= k;
		advance(vt, c->x + k * w, vt->mode & MODE_AUTOWRAP);
	}
}

/* the C0 controls (VT5); the others do nothing */
HOT static void control(struct vt *vt, uint32_t cp)
{
	switch (cp) {
	case 0x07:
		if (vt->cb.bell)
			vt->cb.bell(vt->cb.ud);
		break;
	case 0x08:
		if (vt->c.x > 0)
			vt->c.x--;
		vt->c.wrapnext = false;
		break;
	case 0x09:
		tab(vt, 1);
		break;
	case 0x0a: case 0x0b: case 0x0c:
		index_down(vt, false);
		vt->c.wrapnext = false;
		break;
	case 0x0d:
		vt->c.x = 0;
		vt->c.wrapnext = false;
		break;
	case 0x0e:
		vt->c.gl = 1;
		break;
	case 0x0f:
		vt->c.gl = 0;
		break;
	}
}

/* ---- escape sequences ------------------------------------------------- */

/* DA: a VT220 with ANSI color */
#define DA1 "\033[?62;22c"

static void esc_dispatch(struct vt *vt, uint32_t f)
{
	if (vt->ninter == 0) {
		switch (f) {
		/* only what moves the cursor drops a pending wrap: ESC = and ESC >
		 * come with smkx and is2, and DECRC brings back the saved one */
		case '7': save_cursor(vt); break;
		case '8': restore_cursor(vt); break;
		case 'D': index_down(vt, false); vt->c.wrapnext = false; break;
		case 'E': vt->c.x = 0; index_down(vt, false); vt->c.wrapnext = false; break;
		case 'H': vt->tabs[vt->c.x] = true; break;
		case 'M': reverse_index(vt); vt->c.wrapnext = false; break;
		case 'c': vt_reset(vt); break;
		case '=': vt->mode |= MODE_APPKEYPAD; break;
		case '>': vt->mode &= ~MODE_APPKEYPAD; break;
		}
		return;
	}
	/* G0 and G1 (VT11). One intermediate and no more: ESC ( % 0 is DEC
	 * Turkish, not the graphics */
	if (vt->ninter != 1)
		return;
	switch (vt->inter[0]) {
	case '(':
		vt->c.charset[0] = f == '0';
		break;
	case ')':
		vt->c.charset[1] = f == '0';
		break;
	}
}

static int arg(const struct vt *vt, int i, int def)
{
	return i < vt->nparams && vt->params[i] ? vt->params[i] : def;
}

/* The color of 5;N or 2;R;G;B from v, the values after the kind; none past
 * 255 (VT20) */
static bool sgr_value(int kind, const int *v, uint32_t *col)
{
	if (kind == 5 && v[0] <= 255) {
		*col = (uint32_t)v[0];
		return true;
	}
	if (kind == 2 && v[0] <= 255 && v[1] <= 255 && v[2] <= 255) {
		*col = COL_RGB | (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | (uint32_t)v[2];
		return true;
	}
	return false;
}

/* 38, 48 and 58: the kind and the values it takes, with semicolons or colons
 * (VT20) */
static uint32_t sgr_color(const struct vt *vt, int *ip, bool *ok)
{
	int i = *ip, n = vt->nparams;
	const int *p = vt->params;
	uint32_t col = 0;
	*ok = false;
	if (i + 1 < n && vt->subparam[i + 1]) {
		/* colon form: 38:5:idx, 38:2:r:g:b or 38:2:cs:r:g:b */
		int j = i + 1, end = j;
		while (end < n && vt->subparam[end])
			end++;
		int cnt = end - j;
		if (p[j] == 5 && cnt >= 2)
			*ok = sgr_value(5, p + j + 1, &col);
		else if (p[j] == 2 && cnt >= 4)
			*ok = sgr_value(2, p + (cnt >= 5 ? j + 2 : j + 1), &col);
		*ip = end - 1;
	} else if (i + 1 < n) {
		/* the kind, then one value for 5, three for 2, none for another;
		 * past the parameters there are no more to read */
		int need = p[i + 1] == 5 ? 1 : p[i + 1] == 2 ? 3 : 0;
		if (need && i + 1 + need < n)
			*ok = sgr_value(p[i + 1], p + i + 2, &col);
		*ip = i + 1 + need;
	}
	return col;
}

/* VT19: an underline of this form, or none for a form below 0 */
static void sgr_underline(struct cell *t, int form)
{
	t->attr &= ~(ATTR_UNDERLINE | ATTR_UL_MASK);
	if (form >= 0)
		t->attr |= ATTR_UNDERLINE | form << ATTR_UL_SHIFT;
}

/* VT40: a clean-up at most once in this many colors not kept, so that a
 * program that sends new ones without end costs a look at every cell only
 * that often */
#define UL_CLEAN 4096

/* VT40: the slot of ul_hash that holds a color, or the empty one where it
 * would go */
static unsigned ul_slot(const struct vt *vt, uint32_t col)
{
	unsigned m = (unsigned)vt->ul_hcap - 1, x = col * 2654435761u, h = (x ^ x >> 16) & m;
	while (vt->ul_hash[h] && vt->ul_col[vt->ul_hash[h] - 1] != col)
		h = (h + 1) & m;
	return h;
}

static void ul_rehash(struct vt *vt)
{
	memset(vt->ul_hash, 0, (size_t)vt->ul_hcap * sizeof *vt->ul_hash);
	for (int i = 0; i < vt->ul_n; i++)
		vt->ul_hash[ul_slot(vt, vt->ul_col[i])] = (uint16_t)(i + 1);
}

/* VT40: room for twice as many colors; false out of memory, and the
 * colors are as they were */
static bool ul_grow(struct vt *vt)
{
	int cap = vt->ul_cap ? vt->ul_cap * 2 : 16;
	uint32_t *c = realloc(vt->ul_col, (size_t)cap * sizeof *c);
	if (!c)
		return false;
	vt->ul_col = c;
	uint16_t *h = malloc((size_t)cap * 2 * sizeof *h);
	if (!h)
		return false;
	free(vt->ul_hash);
	vt->ul_hash = h;
	vt->ul_cap = cap;
	vt->ul_hcap = cap * 2;
	ul_rehash(vt);
	return true;
}

/* VT40: each cell that holds a color, of both screens, the history's lines
 * and the cursor's templates: with mark, the colors they hold are marked;
 * with to, each takes the color's new number. Not a history slot's cells
 * past its line: nothing reads them, a line put there is copied over them,
 * and an empty line's one cell was never set. */
static void ul_walk(struct vt *vt, uint8_t *mark, const uint16_t *to)
{
	struct cell *tm[3] = { &vt->c.tmpl, &vt->saved_pri.tmpl, &vt->saved_alt.tmpl };
	struct row **s[2] = { vt->pri, vt->alt };
	int n = 0;
	for (int i = 0; i < 2 * vt->rows + vt->hist_cap + 3; i++) {
		struct cell *c;
		if (i < 2 * vt->rows) {
			c = s[i / vt->rows][i % vt->rows]->c;
			n = vt->cols;
		} else if (i < 2 * vt->rows + vt->hist_cap) {
			int slot = i - 2 * vt->rows;
			c = vt->hist ? vt->hist[slot] : NULL;
			/* the lines kept: count of them before head */
			bool kept = (slot - vt->hist_head + 2 * vt->hist_cap) % vt->hist_cap >=
				    vt->hist_cap - vt->hist_count;
			n = c && kept ? vt->hist_len[slot] : 0;
		} else {
			c = tm[i - 2 * vt->rows - vt->hist_cap];
			n = 1;
		}
		for (int x = 0; x < n; x++) {
			if (to)
				c[x].ul = to[c[x].ul];
			else
				mark[c[x].ul >> 3] |= (uint8_t)(1 << (c[x].ul & 7));
		}
	}
}

/* VT40: the colors no cell holds go, the others keep their order; true
 * when one went */
static bool ul_clean(struct vt *vt)
{
	uint8_t mark[VT_UL_MAX / 8 + 1] = { 0 };
	ul_walk(vt, mark, NULL);
	vt->ul_new = 0;
	uint16_t *to = vt->ul_hash; /* ul_hcap is 2 * 65536 when it is full */
	int n = 0;
	to[0] = 0;
	for (int k = 1; k <= vt->ul_n; k++) {
		bool held = mark[k >> 3] & 1 << (k & 7);
		if (held)
			vt->ul_col[n] = vt->ul_col[k - 1];
		to[k] = held ? (uint16_t)++n : 0;
	}
	if (n == vt->ul_n) {
		ul_rehash(vt);
		return false;
	}
	vt->ul_n = n;
	ul_walk(vt, NULL, to);
	vt->ul_moved++; /* a number stands for another color now (VT42) */
	ul_rehash(vt);
	return true;
}

/* VT40: the number of a color not kept, or 0 when it is not taken */
static int ul_add(struct vt *vt, uint32_t col);

/* VT40: the number a cell keeps for the color of 58, or 0 when it is not
 * taken */
static int ul_number(struct vt *vt, uint32_t col)
{
	if (vt->ul_hcap) {
		unsigned h = ul_slot(vt, col);
		if (vt->ul_hash[h])
			return vt->ul_hash[h];
	}
	return ul_add(vt, col);
}

static int ul_add(struct vt *vt, uint32_t col)
{
	if (vt->ul_new < INT_MAX)
		vt->ul_new++;
	if (vt->ul_n == VT_UL_MAX && (vt->ul_new < UL_CLEAN || !ul_clean(vt)))
		return 0;
	if (vt->ul_n == vt->ul_cap && !ul_grow(vt))
		return 0;
	vt->ul_col[vt->ul_n++] = col;
	vt->ul_hash[ul_slot(vt, col)] = (uint16_t)vt->ul_n;
	return vt->ul_n;
}

static void sgr(struct vt *vt)
{
	struct cell *t = &vt->c.tmpl;
	if (vt->nparams == 0) {
		t->attr = 0;
		t->fg = COL_DEFAULT_FG;
		t->bg = COL_DEFAULT_BG;
		t->ul = 0;
		return;
	}
	for (int i = 0; i < vt->nparams; i++) {
		int p = vt->params[i];
		bool ok;
		uint32_t col;
		switch (p) {
		case 0:
			t->attr = 0;
			t->fg = COL_DEFAULT_FG;
			t->bg = COL_DEFAULT_BG;
			t->ul = 0;
			break;
		case 1: t->attr |= ATTR_BOLD; break;
		case 2: t->attr |= ATTR_DIM; break;
		case 3: t->attr |= ATTR_ITALIC; break;
		case 4:
			if (i + 1 < vt->nparams && vt->subparam[i + 1]) {
				/* 4:0 none, 4:2 to 4:5 the forms, any other a line */
				int f = vt->params[++i];
				sgr_underline(t, f == 0 ? -1 : f >= 2 && f <= 5 ? f - 1 : UL_LINE);
			} else {
				sgr_underline(t, UL_LINE);
			}
			break;
		case 7: t->attr |= ATTR_REVERSE; break;
		case 8: t->attr |= ATTR_INVISIBLE; break;
		case 9: t->attr |= ATTR_STRIKE; break;
		case 21: sgr_underline(t, UL_DOUBLE); break;
		case 22: t->attr &= ~(ATTR_BOLD | ATTR_DIM); break;
		case 23: t->attr &= ~ATTR_ITALIC; break;
		case 24: sgr_underline(t, -1); break;
		case 27: t->attr &= ~ATTR_REVERSE; break;
		case 28: t->attr &= ~ATTR_INVISIBLE; break;
		case 29: t->attr &= ~ATTR_STRIKE; break;
		case 38:
			col = sgr_color(vt, &i, &ok);
			if (ok)
				t->fg = col;
			continue;
		case 48:
			col = sgr_color(vt, &i, &ok);
			if (ok)
				t->bg = col;
			continue;
		case 58: {
			col = sgr_color(vt, &i, &ok);
			int k = ok ? ul_number(vt, col) : 0;
			if (k) /* the one before stays (VT40) */
				t->ul = (uint16_t)k;
			continue;
		}
		case 39: t->fg = COL_DEFAULT_FG; break;
		case 49: t->bg = COL_DEFAULT_BG; break;
		case 59: t->ul = 0; break;
		default:
			if (p >= 30 && p <= 37)
				t->fg = p - 30;
			else if (p >= 40 && p <= 47)
				t->bg = p - 40;
			else if (p >= 90 && p <= 97)
				t->fg = p - 90 + 8;
			else if (p >= 100 && p <= 107)
				t->bg = p - 100 + 8;
			break;
		}
		while (i + 1 < vt->nparams && vt->subparam[i + 1])
			i++; /* skip unknown sub-parameters */
	}
}

/* The modes that are one bit of vt->mode, for setting and for DECRQM alike */
static const struct { int mode; unsigned bit; } private_bits[] = {
	{ 1, MODE_APPCURSOR }, { 7, MODE_AUTOWRAP }, { 66, MODE_APPKEYPAD },
	{ 1000, MODE_MOUSE_BTN }, { 1002, MODE_MOUSE_DRAG }, { 1003, MODE_MOUSE_ANY },
	{ 1004, MODE_FOCUS }, { 1006, MODE_MOUSE_SGR }, { 2004, MODE_BRACKETED },
	{ 2026, MODE_SYNC },
};

static unsigned private_bit(int m)
{
	for (size_t i = 0; i < sizeof private_bits / sizeof *private_bits; i++)
		if (private_bits[i].mode == m)
			return private_bits[i].bit;
	return 0;
}

/* ANSI modes: IRM (4) alone; there is no newline mode (LNM, 20), COMPAT.md */
static unsigned ansi_bit(int m)
{
	return m == 4 ? MODE_INSERT : 0;
}

/* DECSET and DECRST (VT21); 47, 1047 and 1049 (VT22), 1048 (VT24) */
static void set_private_mode(struct vt *vt, int m, bool on)
{
	unsigned bit = 0;
	switch (m) {
	case 6:
		vt->c.origin = on;
		moveto_abs(vt, 0, 0);
		return;
	case 25:
		if (on)
			vt->mode &= ~MODE_HIDECURSOR;
		else
			vt->mode |= MODE_HIDECURSOR;
		return;
	case 47:
		set_altscreen(vt, on, false);
		return;
	case 1047: /* as xterm: the alternate screen is cleared on leaving it */
		if (!on && (vt->mode & MODE_ALTSCREEN)) {
			for (int r = 0; r < vt->rows; r++)
				fill_row(vt->alt[r], 0, vt->cols, blank(vt));
			vt->c.wrapnext = false; /* an erase, as ED 2 */
		}
		set_altscreen(vt, on, false);
		return;
	case 1048:
		if (on)
			save_cursor(vt);
		else
			restore_cursor(vt);
		return;
	case 1049:
		if (on) {
			save_cursor(vt);
			set_altscreen(vt, true, true);
		} else {
			set_altscreen(vt, false, false);
			restore_cursor(vt);
		}
		return;
	default:
		/* 66 is DECNKM, the same as ESC = and ESC > */
		bit = private_bit(m);
		if (bit & MODE_MOUSE) /* one mouse mode at a time, set or reset */
			vt->mode &= ~MODE_MOUSE;
		if (bit == MODE_SYNC && vt->sync_off)
			return; /* nothing would end it (VT21) */
		/* a set while it is set is no new one: its time runs on (VT45) */
		if (on && bit == MODE_SYNC && !(vt->mode & MODE_SYNC))
			vt->sync_n++;
		if (!on && bit == MODE_SYNC && (vt->mode & MODE_SYNC) && vt->sync_stop)
			vt->sync_ended = true;
		break;
	}
	if (on)
		vt->mode |= bit;
	else
		vt->mode &= ~bit;
}

/* DECRQM answer for a private mode: 1 set, 2 reset, 3 permanently set, 4
 * permanently reset, 0 unknown. 4 is for the DEC and xterm modes mwt knows of but
 * does not have, so setting them never takes (blink, 132 columns, reverse screen,
 * margins, other mouse encodings...). 3 is for 1007, xterm's alternate scroll,
 * which mwt always has, and for 1035, xterm's "ignore the keypad mode with
 * NumLock": mwt's keypad always sends what it sends without that mode, see
 * CAVEATS.md. 2027 stays unknown until grapheme clusters are in: see TODO. */
static int private_mode_state(const struct vt *vt, int m) /* VT23 */
{
	unsigned bit;
	switch (m) {
	case 3: case 4: case 5: case 9: case 12: case 18: case 19: case 38: case 40:
	case 41: case 42: case 45: case 60: case 67: case 69: case 95: case 1001:
	case 1005: case 1015: case 1045:
		return 4;
	case 1007:
	case 1035:
		return 3;
	case 2026:
		if (vt->sync_off)
			return 4; /* VT21, VT23 */
		bit = MODE_SYNC;
		break;
	case 6: return vt->c.origin ? 1 : 2;
	case 25: return vt->mode & MODE_HIDECURSOR ? 2 : 1;
	case 47: case 1047: case 1049: bit = MODE_ALTSCREEN; break;
	default:
		bit = private_bit(m);
		if (!bit)
			return 0;
	}
	return vt->mode & bit ? 1 : 2;
}

/* What a cell adds to the DECRQCRA checksum: the character as a DEC 8-bit code
 * (Latin-1 cut to 7 bits; anything beyond it, a wide glyph's left half too, as
 * ESC; its right half as a blank, which xterm 390 answers) plus a bit per video
 * attribute, but for blink, which mwt does not keep. DEC graphics count as the
 * code they came in as; xterm has others. Every cell counts, an erased one as a
 * blank: that is what esctest expects of xterm by default. Current xterm skips
 * cells not written since ED or EL erased them unless checksumExtension says
 * otherwise, and mwt does not tell them apart. */
static int checksum_cell(const struct cell *c) /* VT29 */
{
	uint32_t cp = c->cp;
	int ch = 0x1b;
	if (c->attr & ATTR_DECGFX) {
		for (int i = 0; i < 32; i++)
			if (dec_graphics[i] == cp)
				ch = 0x5f + i;
	} else if (cp == 0xff) { /* no cell holds DEL (VT2) */
		ch = 0;
	} else if (cp == 0) { /* a right half (VT1) */
		ch = 0x20;
	} else if (cp >= 0x20 && cp <= 0xff && cp != 0xa0) {
		ch = (int)(cp & 0x7f);
	}
	if (c->attr & ATTR_INVISIBLE)
		ch += 0x08;
	if (c->attr & ATTR_UNDERLINE)
		ch += 0x10;
	if (c->attr & ATTR_REVERSE)
		ch += 0x20;
	if (c->attr & ATTR_BOLD)
		ch += 0x80;
	return ch;
}

/* A rectangle edge as xterm limits it: in origin mode relative to the scroll
 * region and kept inside it, otherwise inside the screen. 1-based. */
static int rect_edge(const struct vt *vt, int v, bool row)
{
	bool org = vt->c.origin && row;
	int lo = org ? vt->top + 1 : 1;
	int hi = row ? (org ? vt->bot + 1 : vt->rows) : vt->cols;
	if (org)
		v += vt->top;
	return CLAMP(v, lo, hi);
}

/* DECRQCRA: CSI Pi ; Pg ; Pt ; Pl ; Pb ; Pr * y, answered with DCS Pi ! ~ xxxx ST.
 * Off unless the terminal allows it, like xterm, where GetChecksum is among the
 * disallowed window operations: it lets any program read the screen. The page is
 * ignored, and with fewer than three parameters xterm takes the rectangle from
 * the first ones, defaults included in origin mode; this follows it. */
static void decrqcra(struct vt *vt)
{
	if (!vt->allow_checksum)
		return;
	int off = vt->nparams > 2 ? 2 : 0, n = vt->nparams - off;
	bool org = vt->c.origin;
	int dflt[4] = { org ? vt->top + 1 : 1, 1, org ? vt->bot + 1 : vt->rows, vt->cols };
	int e[4];
	for (int i = 0; i < 4; i++) {
		int v = i < n && vt->params[off + i] > 0 ? vt->params[off + i] : dflt[i];
		e[i] = rect_edge(vt, v, i % 2 == 0);
	}
	unsigned sum = 0; /* 4096x2048 cells of up to 374 each pass INT_MAX */
	if (e[0] <= e[2] && e[1] <= e[3])
		for (int r = e[0] - 1; r < e[2]; r++)
			for (int x = e[1] - 1; x < e[3]; x++)
				sum += checksum_cell(&vt->line[r]->c[x]);
	reply(vt, "\033P%d!~%04X\033\\", arg(vt, 0, 0), -sum & 0xffff);
}

/* CSI > ...: rare */
static void csi_gt(struct vt *vt, uint32_t f)
{
	if (vt->ninter)
		return;
	/* XTMODKEYS for modifyOtherKeys alone: 0 to 2, none for 0; another
	 * level or resource changes nothing (VT43) */
	if (f == 'm') {
		int lv = arg(vt, 1, 0);
		/* none at all: xterm resets each of its resources */
		if (vt->nparams && (arg(vt, 0, 0) != 4 || vt->nparams > 2 || lv > 2))
			return;
		vt->mode &= ~(MODE_MOK1 | MODE_MOK2);
		vt->mode |= lv == 1 ? MODE_MOK1 : lv == 2 ? MODE_MOK2 : 0;
		return;
	}
	/* as xterm, only for 0 or none: CSI > 1 c and CSI > 1 q are no
	 * requests of these */
	if (arg(vt, 0, 0) != 0)
		return;
	/* a VT220, as DA says, with a version below xterm's: esctest wants 41 and
	 * 314 or more, and programs like vim would take mwt for xterm */
	if (f == 'c')
		reply(vt, "\033[>1;10;0c");
	else if (f == 'q')
		reply(vt, "\033P>|mwt(" MWT_VERSION ")\033\\");
}

/* VT50: a sequence wrote that many cells */
static void much(struct vt *vt, int64_t cells)
{
	vt->worked += cells;
	vt->work_stopped = vt->work_stop && vt->worked >= VT_WORK_STOP;
}

static void much_rows(struct vt *vt, int rows)
{
	much(vt, (int64_t)rows * vt->cols);
}

HOT static void csi_dispatch(struct vt *vt, uint32_t f)
{
	struct vt_cursor *c = &vt->c;
	int n = arg(vt, 0, 1);
	uint32_t rep_cp = vt->lastcp & ~LASTCP_EDGE; /* for REP; feed() forgets it after this */

	/* sub-parameters are SGR's alone: CSI 1:5 H is no CUP to row 1, column 5
	 * (VT8); what this does not name does nothing */
	if (vt->colon && (f != 'm' || vt->priv || vt->ninter))
		return;
	if (vt->priv == '?') {
		if (vt->ninter == 1 && vt->inter[0] == '$' && f == 'p') { /* DECRQM, VT23 */
			int m = arg(vt, 0, 0);
			reply(vt, "\033[?%d;%d$y", m, private_mode_state(vt, m));
		} else if (vt->ninter) {
			/* nothing else with intermediates */
		} else if (f == 'h' || f == 'l')
			for (int i = 0; i < vt->nparams; i++)
				set_private_mode(vt, vt->params[i], f == 'h');
		else if (f == 'n' && arg(vt, 0, 0) == 6) /* DECXCPR, VT28 */
			reply(vt, "\033[?%d;%dR", c->y + 1 - origin_row(vt), c->x + 1);
		return;
	}
	if (vt->priv == '>') {
		csi_gt(vt, f);
		return;
	}
	if (vt->priv)
		return;
	if (vt->ninter) {
		if (vt->ninter != 1) /* none here has two; see collect() */
			return;
		if (vt->inter[0] == ' ' && f == 'q') { /* DECSCUSR */
			int s = arg(vt, 0, 0);
			if (s > 6) /* xterm keeps the style (VT27) */
				return;
			vt->cursor_style = s <= 2 ? CURSOR_BLOCK :
					   s <= 4 ? CURSOR_UNDERLINE : CURSOR_BAR;
			mark_row(vt, c->y);
		} else if (vt->inter[0] == '!' && f == 'p') {
			soft_reset(vt);
		} else if (vt->inter[0] == '*' && f == 'y') {
			decrqcra(vt);
			if (vt->allow_checksum)
				much_rows(vt, vt->rows); /* its rectangle is not asked */
		} else if (vt->inter[0] == '$' && f == 'p') { /* DECRQM, ANSI modes */
			int m = arg(vt, 0, 0);
			unsigned bit = ansi_bit(m);
			/* the ANSI modes of DEC's table (VT23) that belong to a
			 * terminal mwt is not (guarded areas, a locked keyboard,
			 * editing extents...) are permanently reset, and so is LNM
			 * (20), which mwt does not have; 6, 8 and 9 are not in the
			 * table. SRM (12) is permanently set: set means no local
			 * echo, which mwt never does; 4 would claim the opposite, the
			 * polarity its name "local echo" invites to get wrong */
			bool never = (m >= 1 && m <= 20 && m != 4 && m != 6 && m != 8 &&
				      m != 9 && m != 12);
			reply(vt, "\033[%d;%d$y", m, bit ? (vt->mode & bit ? 1 : 2) :
			      m == 12 ? 3 : never ? 4 : 0);
		}
		return;
	}

	/* the cursor (VT13), editing (VT17), rows (VT18), the region (VT16),
	 * tabs (VT15), REP (VT12), replies (VT28) */
	struct row *l = vt->line[c->y];
	switch (f) {
	case '@': /* ICH */
		n = MIN(n, vt->cols - c->x);
		shift_right(vt, l, c->x, n);
		fill_row(l, c->x, c->x + n, blank(vt));
		mark_row(vt, c->y);
		l->changed = true;
		c->wrapnext = false;
		break;
	case 'A': moveto(vt, c->x, MAX(c->y - n, c->y >= vt->top ? vt->top : 0)); break;
	case 'B':
		moveto(vt, c->x, MIN(c->y + n, c->y <= vt->bot ? vt->bot : vt->rows - 1));
		break;
	case 'e': moveto(vt, c->x, c->y + n); break; /* VPR: no margin stops it */
	case 'C': case 'a': moveto(vt, c->x + n, c->y); break;
	case 'D': moveto(vt, c->x - n, c->y); break;
	case 'E': moveto(vt, 0, MIN(c->y + n, c->y <= vt->bot ? vt->bot : vt->rows - 1)); break;
	case 'F': moveto(vt, 0, MAX(c->y - n, c->y >= vt->top ? vt->top : 0)); break;
	case 'G': case '`': moveto(vt, n - 1, c->y); break;
	case 'H': case 'f': moveto_abs(vt, arg(vt, 1, 1) - 1, n - 1); break;
	case 'I': tab(vt, n); break;
	case 'J': /* ED */
		switch (arg(vt, 0, 0)) {
		/* as xterm: erasing the screen drops a pending wrap, ED 3 does not */
		case 0: /* from the first cell the history's line ends (RESIZE.md J7) */
			if (c->y == 0 && c->x == 0)
				hist_unwrap(vt);
			clear_line(vt, c->y, c->x, vt->cols - 1);
			for (int r = c->y + 1; r < vt->rows; r++)
				clear_line(vt, r, 0, vt->cols - 1);
			unmark(vt, c->y + 1, vt->rows);
			much_rows(vt, vt->rows - c->y);
			c->wrapnext = false;
			break;
		case 1:
			hist_unwrap(vt);
			for (int r = 0; r < c->y; r++)
				clear_line(vt, r, 0, vt->cols - 1);
			clear_line(vt, c->y, 0, c->x);
			unmark(vt, 0, c->y);
			much_rows(vt, c->y + 1);
			c->wrapnext = false;
			break;
		case 2:
			hist_unwrap(vt);
			for (int r = 0; r < vt->rows; r++)
				clear_line(vt, r, 0, vt->cols - 1);
			unmark(vt, 0, vt->rows);
			much_rows(vt, vt->rows);
			c->wrapnext = false;
			break;
		case 3: /* from either screen (RESIZE.md H4) */
			if (vt->hist_count) { /* the history's lines are the main screen's (VT38) */
				int64_t first = (int64_t)vt->scrolled - vt->hist_count;
				/* after another ED 3 the lines in the history follow on */
				vt->erased_lo = vt->erased_hi > vt->erased_lo ? vt->erased_lo : first;
				vt->erased_hi = (int64_t)vt->scrolled;
			}
			vt->hist_count = 0;
			vt->view = 0;
			vt_mark_all(vt);
			break;
		}
		break;
	case 'K': /* EL */
		switch (arg(vt, 0, 0)) {
		case 0: clear_line(vt, c->y, c->x, vt->cols - 1); break;
		case 1: clear_line(vt, c->y, 0, c->x); break;
		case 2: clear_line(vt, c->y, 0, vt->cols - 1); break;
		}
		c->wrapnext = false; /* any value, as xterm: nothing left to wrap onto (VT17) */
		break;
	case 'L': /* IL and DL only in the region (VT18) */
		if (c->y >= vt->top && c->y <= vt->bot) {
			scroll_down(vt, c->y, n);
			much_rows(vt, MIN(n, vt->bot - c->y + 1));
			c->x = 0;
			c->wrapnext = false;
		}
		break;
	case 'M':
		if (c->y >= vt->top && c->y <= vt->bot) {
			scroll_up(vt, c->y, n, false);
			much_rows(vt, MIN(n, vt->bot - c->y + 1));
			c->x = 0;
			c->wrapnext = false;
		}
		break;
	case 'P': /* DCH */
		n = MIN(n, vt->cols - c->x);
		fix_wide(vt, l, c->x, c->x + n - 1);
		/* cells before the wrap go and blanks come in at the end: the line no
		 * longer goes on, also where a window grown wider left the wrap in
		 * the middle of the row; moved left it would look like one of those
		 * (RESIZE.md J3d) */
		if (c->x < l->wrap)
			l->wrap = 0;
		memmove(&l->c[c->x], &l->c[c->x + n], (size_t)(vt->cols - c->x - n) * sizeof *l->c);
		fill_row(l, vt->cols - n, vt->cols, blank(vt)); /* E3, E1 */
		mark_row(vt, c->y);
		l->changed = true;
		c->wrapnext = false;
		break;
	case 'S':
		scroll_up(vt, vt->top, n, false);
		much_rows(vt, MIN(n, vt->bot - vt->top + 1));
		break;
	case 'T':
		scroll_down(vt, vt->top, n);
		much_rows(vt, MIN(n, vt->bot - vt->top + 1));
		break;
	case 'X':
		clear_line(vt, c->y, c->x, c->x + n - 1);
		c->wrapnext = false;
		break;
	case 'Z': tab(vt, -n); break;
	case 'b': /* REP */
	{
		/* Once every row of the region is one the run made new, more only
		 * adds the same lines to the history: the count is cut to two
		 * screenfuls and a row of copies, which makes them so from any row
		 * the cursor starts in, keeping what it leaves in the last row. So
		 * 8 bytes cannot ask for 65535 rows of work. One screenful was too
		 * few: from a lower row an old row stayed (RESIZE.md
		 * W1). */
		/* what has no width to wcwidth() is printed once but not repeated, as
		 * xterm, whose CASE_REP asks the width too; DEC graphics are all one
		 * cell, as what they stand for (VT12) */
		int w = !rep_cp ? 0 : rep_cp < 0x300 ? 1 : wcwidth((wchar_t)rep_cp);
		if (w < 1 || w > vt->cols)
			break;
		int per_row = vt->cols / w, limit = per_row * (2 * vt->rows + 1);
		if (n > limit)
			n = limit + (n - limit) % per_row;
		rep_row(vt, rep_cp, w, n);
		much(vt, (int64_t)n * w);
		break;
	}
	case 'c':
		if (arg(vt, 0, 0) == 0)
			reply(vt, DA1);
		break;
	case 'd': moveto_abs(vt, c->x, n - 1); break;
	case 'g':
		if (arg(vt, 0, 0) == 0)
			vt->tabs[c->x] = false;
		else if (arg(vt, 0, 0) == 3)
			memset(vt->tabs, 0, VT_MAX_COLS * sizeof *vt->tabs); /* those beyond the screen too */
		break;
	case 'h': case 'l':
		for (int i = 0; i < vt->nparams; i++) {
			unsigned bit = ansi_bit(vt->params[i]);
			if (f == 'h')
				vt->mode |= bit;
			else
				vt->mode &= ~bit;
		}
		break;
	case 'm': sgr(vt); break;
	case 'n':
		if (arg(vt, 0, 0) == 5)
			reply(vt, "\033[0n");
		else if (arg(vt, 0, 0) == 6)
			reply(vt, "\033[%d;%dR", c->y + 1 - origin_row(vt), c->x + 1);
		break;
	case 'r': { /* DECSTBM, VT16 */
		int t = arg(vt, 0, 1) - 1, b = arg(vt, 1, vt->rows) - 1;
		b = MIN(b, vt->rows - 1);
		if (t < b) {
			vt->top = t;
			vt->bot = b;
			moveto_abs(vt, 0, 0);
		}
		break;
	}
	case 's': save_cursor(vt); break;
	case 'u': restore_cursor(vt); break;
	case 't':
		if (arg(vt, 0, 0) == 18)
			reply(vt, "\033[8;%d;%dt", vt->rows, vt->cols);
		break;
	}
}

/* One color for an OSC query, in the form xterm answers with: 16 bits per
 * channel, the byte doubled. which is "4;N" for the palette, or "10".."12". */
static void color_reply(struct vt *vt, const char *which, uint32_t c)
{
	uint32_t v = vt->cb.color(vt->cb.ud, c);
	unsigned r = v >> 16 & 0xff, g = v >> 8 & 0xff, b = v & 0xff;
	reply(vt, "\033]%s;rgb:%02x%02x/%02x%02x/%02x%02x%s", which, r, r, g, g, b, b,
	      vt->osc_bel ? "\a" : "\033\\");
}

/* Strict decimal, for OSC numbers: atoi takes "4x" as 4. */
static bool osc_number(const char *s, int max, int *out)
{
	int v = 0;
	if (!*s)
		return false;
	for (; *s; s++) {
		if (*s < '0' || *s > '9' || (v = v * 10 + (*s - '0')) > max)
			return false;
	}
	*out = v;
	return true;
}

/* The next ';'-separated field of *s, empty ones included; NULL at the end. */
static char *osc_field(char **s)
{
	char *f = *s;
	if (!f)
		return NULL;
	char *semi = strchr(f, ';');
	*s = semi ? semi + 1 : NULL;
	if (semi)
		*semi = 0;
	return f;
}

/* Colors are only answered, not changed: they are config.h's, the user's choice.
 * OSC 4 takes pairs "N;spec"; OSC 10 to 12 take a list in which each further entry
 * is the next number, as in xterm, so "10;?;?" asks for the foreground and the
 * background. */
static void osc_colors(struct vt *vt, int num, char *args) /* VT30 */
{
	if (!vt->cb.color)
		return;
	if (num == 4) {
		for (;;) {
			char *n = osc_field(&args);
			char *spec = osc_field(&args);
			int idx;
			if (!n || !spec)
				return;
			if (strcmp(spec, "?") || !osc_number(n, 255, &idx))
				continue;
			char which[16];
			snprintf(which, sizeof which, "4;%d", idx);
			color_reply(vt, which, (uint32_t)idx);
		}
	}
	static const uint32_t dyn[3] = { COL_DEFAULT_FG, COL_DEFAULT_BG, COL_CURSOR };
	for (int i = num; i <= 12; i++) {
		char *spec = osc_field(&args);
		if (!spec)
			return;
		if (!strcmp(spec, "?")) {
			char which[16];
			snprintf(which, sizeof which, "%d", i);
			color_reply(vt, which, dyn[i - 10]);
		}
	}
}

/* OSC 133 ; A: a shell's prompt begins in the cursor's row of the main screen
 * (RESIZE.md P1, S9), whatever options follow, but k=s, and not cut by VT9
 * (osc_dispatch()), where the k=s may be what was cut: kitty's scripts mark
 * the rows a command line goes on in with it, which begin no prompt. The
 * other marks of OSC 133 (B, C, D) say nothing a resize needs. */
static void osc_prompt(struct vt *vt, char *args)
{
	char *f = osc_field(&args);
	if (strcmp(f, "A") || (vt->mode & MODE_ALTSCREEN))
		return;
	while ((f = osc_field(&args)))
		if (!strcmp(f, "k=s"))
			return;
	vt->pri[vt->c.y]->prompt = true;
}

static void osc_dispatch(struct vt *vt)
{
	vt->osc[vt->osc_len] = 0;
	char *semi = strchr(vt->osc, ';');
	if (!semi)
		return;
	*semi = 0;
	int num;
	if (!osc_number(vt->osc, 999, &num))
		return;
	/* a title that did not fit is cut (VT31); a query is not answered in part
	 * (VT30), and a prompt's mark not taken (P1). A number of at most 999
	 * before the ';' (VT9) */
	if ((num == 0 || num == 2) && vt->cb.title)
		vt->cb.title(vt->cb.ud, semi + 1);
	else if (vt->osc_full)
		return;
	else if (num == 4 || (num >= 10 && num <= 12))
		osc_colors(vt, num, semi + 1);
	else if (num == 133)
		osc_prompt(vt, semi + 1);
}

/* ---- the state machine ------------------------------------------------ */

static void clear_seq(struct vt *vt)
{
	vt->nparams = 0;
	vt->params_full = false;
	vt->colon = false;
	vt->priv = 0;
	vt->ninter = 0;
}

/* A third intermediate is not kept, and need not be: no sequence here has more
 * than one, so the dispatchers drop what comes with two. */
static void collect(struct vt *vt, uint32_t cp)
{
	if (vt->ninter < 2)
		vt->inter[vt->ninter++] = (char)cp;
}

/* to 65535, the first 24 (VT8) */
static void param(struct vt *vt, uint32_t cp)
{
	if (vt->nparams == 0) {
		vt->nparams = 1;
		vt->params[0] = 0;
		vt->subparam[0] = false;
	}
	if (cp == ':') /* also past the last slot */
		vt->colon = true;
	if (vt->params_full)
		return;
	if (cp == ';' || cp == ':') {
		if (vt->nparams < VT_MAX_PARAMS) {
			vt->params[vt->nparams] = 0;
			vt->subparam[vt->nparams] = cp == ':';
			vt->nparams++;
		} else {
			vt->params_full = true;
		}
	} else {
		int *p = &vt->params[vt->nparams - 1];
		*p = MIN(*p * 10 + (int)(cp - '0'), 65535);
	}
}

static void osc_put(struct vt *vt, uint32_t cp)
{
	char buf[4];
	int n;
	if (cp < 0x80) {
		buf[0] = cp; n = 1;
	} else if (cp < 0x800) {
		buf[0] = 0xc0 | cp >> 6; buf[1] = 0x80 | (cp & 0x3f); n = 2;
	} else if (cp < 0x10000) {
		buf[0] = 0xe0 | cp >> 12; buf[1] = 0x80 | (cp >> 6 & 0x3f);
		buf[2] = 0x80 | (cp & 0x3f); n = 3;
	} else {
		buf[0] = 0xf0 | cp >> 18; buf[1] = 0x80 | (cp >> 12 & 0x3f);
		buf[2] = 0x80 | (cp >> 6 & 0x3f); buf[3] = 0x80 | (cp & 0x3f); n = 4;
	}
	/* cut for good at the first one that does not fit: a shorter one after it
	 * would leave a title with a hole (VT9) */
	if (vt->osc_full || vt->osc_len + n >= VT_OSC_MAX) {
		vt->osc_full = true;
		return;
	}
	memcpy(vt->osc + vt->osc_len, buf, n);
	vt->osc_len += n;
}

HOT static void feed(struct vt *vt, uint32_t cp)
{
	/* "anywhere" transitions: CAN, SUB and ESC end what was begun, an OSC as
	 * complete (VT6) */
	if (cp == 0x18 || cp == 0x1a) {
		vt->state = ST_GROUND;
		vt->lastcp = 0;
		return;
	}
	if (cp == 0x1b) {
		if (vt->state == ST_OSC) {
			vt->osc_bel = false;
			osc_dispatch(vt);
		}
		vt->state = ST_ESC;
		clear_seq(vt);
		return;
	}

	/* REP repeats what was printed just before: a code point that ends in
	 * the ground state without being printed ends that, as in xterm 407; a
	 * control within a sequence, or one cut off by ESC, does not */
	bool keep = false;
	/* a C0 control acts in a sequence, DEL is ignored, and what is not ASCII
	 * ends one (VT7) */
	switch (vt->state) {
	case ST_GROUND: /* VT4 */
		if (cp < 0x20 || cp == 0x7f)
			control(vt, cp);
		else
			keep = put(vt, cp);
		break;
	case ST_ESC:
		if (cp < 0x20)
			control(vt, cp);
		else if (cp < 0x30) {
			collect(vt, cp);
			vt->state = ST_ESC_INTER;
		} else if (cp == '[') {
			vt->state = ST_CSI_ENTRY;
		} else if (cp == ']') {
			vt->osc_len = 0;
			vt->osc_full = false;
			vt->state = ST_OSC;
		} else if (cp == 'P' || cp == 'X' || cp == '^' || cp == '_') {
			vt->state = ST_STR_IGNORE; /* DCS, SOS, PM, APC */
		} else if (cp < 0x7f) {
			esc_dispatch(vt, cp);
			vt->state = ST_GROUND;
		} else if (cp != 0x7f) { /* DEL is ignored, as xterm */
			vt->state = ST_GROUND;
		}
		break;
	case ST_ESC_INTER:
		if (cp < 0x20)
			control(vt, cp);
		else if (cp < 0x30)
			collect(vt, cp);
		else if (cp < 0x7f) {
			esc_dispatch(vt, cp);
			vt->state = ST_GROUND;
		} else if (cp != 0x7f) { /* not ASCII: ends it, as in ST_ESC */
			vt->state = ST_GROUND;
		}
		break;
	case ST_CSI_ENTRY:
	case ST_CSI_PARAM:
		/* no digit, ; or : comes here: vt_write() gives them to param()
		 * itself, and after a cut UTF-8 sequence U+FFFD has ended this */
		if (cp < 0x20)
			control(vt, cp);
		else if (cp >= 0x3c && cp <= 0x3f) {
			if (vt->state == ST_CSI_ENTRY) {
				vt->priv = (char)cp;
				vt->state = ST_CSI_PARAM;
			} else {
				vt->state = ST_CSI_IGNORE;
			}
		} else if (cp >= 0x20 && cp < 0x30) {
			collect(vt, cp);
			vt->state = ST_CSI_INTER;
		} else if (cp >= 0x40 && cp < 0x7f) {
			csi_dispatch(vt, cp);
			vt->state = ST_GROUND;
		} else if (cp >= 0x80) {
			vt->state = ST_GROUND;
		}
		break;
	case ST_CSI_INTER:
		if (cp < 0x20)
			control(vt, cp);
		else if (cp < 0x30)
			collect(vt, cp);
		else if (cp < 0x40)
			vt->state = ST_CSI_IGNORE;
		else if (cp < 0x7f) {
			csi_dispatch(vt, cp);
			vt->state = ST_GROUND;
		} else if (cp != 0x7f) {
			vt->state = ST_GROUND;
		}
		break;
	case ST_CSI_IGNORE:
		if (cp < 0x20)
			control(vt, cp);
		else if ((cp >= 0x40 && cp < 0x7f) || cp >= 0x80)
			vt->state = ST_GROUND;
		break;
	case ST_OSC:
		if (cp == 0x07) {
			vt->osc_bel = true;
			osc_dispatch(vt);
			vt->state = ST_GROUND;
		} else if (cp >= 0x20 && cp != 0x7f && (cp < 0x80 || cp >= 0xa0)) {
			/* titles go on to the compositor and its bars: no controls
			 * (VT9) */
			osc_put(vt, cp);
		}
		break;
	case ST_STR_IGNORE: /* up to ESC, CAN or SUB, a BEL too (VT9) */
		break;
	}
	if (vt->state == ST_GROUND && !keep)
		vt->lastcp = 0;
}

/* A run of printable ASCII in the ground state, as put() writes it one by one, up
 * to the end of the row; 0 where put() has more to do: a pending wrap, insert
 * mode. Wide glyphs need mending only at the run's edges, what lies between is
 * overwritten. About three times faster on plain text. DEC graphics too, which
 * ncurses draws its borders with: they took put() at six times the cost. */
static size_t put_ascii(struct vt *vt, const unsigned char *s, size_t n)
{
	struct vt_cursor *c = &vt->c;
	if (c->wrapnext || (vt->mode & MODE_INSERT))
		return 0;
	bool gfx = c->charset[c->gl];
	size_t room = (size_t)(vt->cols - c->x), k = 0;
	/* a graphic a locale counts wide stops the run: put() knows what to do */
	while (k < n && k < room && s[k] >= 0x20 && s[k] < 0x7f &&
	       !(gfx && s[k] >= 0x5f && charwidth(dec_graphics[s[k] - 0x5f]) != 1))
		k++;
	if (!k)
		return 0;
	struct row *row = vt->line[c->y];
	int x0 = c->x, x1 = c->x + (int)k - 1;
	fix_wide(vt, row, x0, x1);
	struct cell *l = row->c;
	struct cell tm = c->tmpl; /* written, as by put() (RESIZE.md W1) */
	tm.attr = (tm.attr & ~(ATTR_WIDE | ATTR_WDUMMY)) | ATTR_TEXT;
	if (gfx) {
		uint16_t attr = tm.attr;
		for (size_t i = 0; i < k; i++) {
			bool g = s[i] >= 0x5f;
			tm.cp = g ? dec_graphics[s[i] - 0x5f] : s[i];
			tm.attr = g ? attr | ATTR_DECGFX : attr;
			l[x0 + i] = tm;
		}
	} else {
		for (size_t i = 0; i < k; i++) {
			tm.cp = s[i];
			l[x0 + i] = tm;
		}
	}
	wrote(row, x1 + 1);
	mark_row(vt, c->y);
	row->changed = true;
	vt->lastcp = s[k - 1];
	advance(vt, x1 + 1, vt->mode & MODE_AUTOWRAP);
	return k;
}

/* A run of characters that are not ASCII, as put_ascii() takes a run of ASCII:
 * decoded here, written in one go. Each through feed() and put(), CJK text
 * went at half the speed. It stops where put() has more to do (a wrap, insert
 * mode, a character of no width), at the end of the row, and at bytes
 * vt_write() decodes itself: a sequence that is cut off, overlong or no
 * character, C1 controls. Returns the bytes taken. */
HOT static size_t put_utf8(struct vt *vt, const unsigned char *s, size_t n)
{
	static const uint32_t least[] = { 0, 0x80, 0x800, 0x10000 };
	struct vt_cursor *c = &vt->c;
	if (c->wrapnext || (vt->mode & MODE_INSERT))
		return 0;
	uint32_t cps[256];
	unsigned char ws[256];
	size_t i = 0;
	int k = 0, x = c->x;
	while (k < 256 && i < n && s[i] >= 0xc2 && s[i] <= 0xf4) {
		int need = s[i] < 0xe0 ? 1 : s[i] < 0xf0 ? 2 : 3, j = 1;
		if (i + need >= n)
			break;
		/* a sequence cut short is below its least value too */
		uint32_t cp = s[i] & (0x3f >> need);
		for (; j <= need && (s[i + j] & 0xc0) == 0x80; j++)
			cp = cp << 6 | (s[i + j] & 0x3f);
		if (cp < least[need] || cp < 0xa0 || cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000))
			break;
		int w = charwidth(cp);
		if (w <= 0 || x + w > vt->cols)
			break;
		cps[k] = cp;
		ws[k++] = (unsigned char)w;
		x += w;
		i += need + 1;
	}
	if (!k)
		return 0;
	struct row *row = vt->line[c->y];
	int x0 = c->x, x1 = x - 1;
	fix_wide(vt, row, x0, x1);
	struct cell *l = row->c;
	struct cell tm = c->tmpl; /* written, as by put() (RESIZE.md W1) */
	uint16_t base = (tm.attr & ~(ATTR_WIDE | ATTR_WDUMMY)) | ATTR_TEXT;
	x = x0;
	for (int j = 0; j < k; j++) {
		tm.cp = cps[j];
		tm.attr = base | (ws[j] == 2 ? ATTR_WIDE : 0);
		l[x++] = tm;
		if (ws[j] == 2) {
			tm.cp = 0;
			tm.attr = base | ATTR_WDUMMY;
			l[x++] = tm;
		}
	}
	wrote(row, x1 + 1);
	mark_row(vt, c->y);
	row->changed = true;
	vt->lastcp = cps[k - 1];
	advance(vt, x1 + 1, vt->mode & MODE_AUTOWRAP);
	return i;
}

/* whether an ESC at p begins a RIS, as esc_dispatch() takes one (VT7) */
static bool ris_at(const char *p, const char *end)
{
	for (p++; p < end; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == 'c')
			return true;
		if (c == 0x7f)
			continue; /* ignored */
		/* CAN and SUB end it, what else is no C0 control makes another
		 * sequence; the others act and it goes on. An ESC begins anew:
		 * sync_newer() comes to it, and a run of them is gone through once */
		if (c >= 0x20 || c == 0x18 || c == 0x1a || c == 0x1b)
			return false;
	}
	return false;
}

/* From ESC to ESC, once: with a search from each set for its reset, 64 KiB of
 * sets and RIS took 0.09 s, and that again at each stop before them (VT49) */
bool sync_newer(const char *s, size_t n)
{
	const char *end = s + n;
	bool set = false;
	for (; (s = memchr(s, 033, (size_t)(end - s))); s++) {
		if (end - s >= 8 && !memcmp(s, "\033[?2026h", 8))
			set = true;
		else if (set && end - s >= 8 && !memcmp(s, "\033[?2026l", 8))
			return true;
		else if (set && ris_at(s, end))
			set = false; /* it resets 2026, and a reset after it ends nothing */
	}
	return false;
}

HOT size_t vt_write(struct vt *vt, const char *buf, size_t len) /* VT46, VT50 */
{
	if (!vt->sync_ended) /* a picture's end is no pause: the caller goes on (VT50) */
		vt->worked = 0;
	vt->sync_ended = vt->work_stopped = false;
	const unsigned char *s = (const unsigned char *)buf;
	for (size_t i = 0; i < len; i++) {
		unsigned char b = s[i];
		if (!vt->utf8_need && vt->state == ST_GROUND && b >= 0x20 && b < 0x7f) {
			size_t k = put_ascii(vt, s + i, len - i);
			if (k) {
				i += k - 1;
				continue;
			}
		}
		if (!vt->utf8_need && vt->state == ST_GROUND && b >= 0xc2 && b <= 0xf4) {
			size_t k = put_utf8(vt, s + i, len - i);
			if (k) {
				i += k - 1;
				continue;
			}
		}
		/* CSI parameters straight to param(), the only way they go: byte
		 * by byte through feed() cost cup and sgr a third */
		if (!vt->utf8_need && (vt->state == ST_CSI_ENTRY || vt->state == ST_CSI_PARAM) &&
		    ((b >= '0' && b <= '9') || b == ';' || b == ':')) {
			do
				param(vt, s[i]);
			while (++i < len && ((s[i] >= '0' && s[i] <= '9') || s[i] == ';' || s[i] == ':'));
			vt->state = ST_CSI_PARAM;
			i--;
			continue;
		}
		if (vt->utf8_need) {
			if ((b & 0xc0) == 0x80) {
				vt->utf8_cp = vt->utf8_cp << 6 | (b & 0x3f);
				if (--vt->utf8_need == 0) {
					uint32_t cp = vt->utf8_cp;
					/* an overlong form is refused too: E0 80 9B would
					 * be ESC, past a filter that drops the byte 0x1B
					 * (VT3) */
					if (cp < vt->utf8_min || cp > 0x10ffff ||
					    (cp >= 0xd800 && cp < 0xe000))
						cp = 0xfffd;
					feed(vt, cp);
				}
				continue;
			}
			vt->utf8_need = 0;
			feed(vt, 0xfffd); /* truncated sequence; reprocess b (VT3) */
		}
		if (b < 0x80) {
			feed(vt, b);
			/* the program's picture is whole, and no later one in
			 * what follows (VT46, VT49) */
			if (vt->sync_ended) {
				if (!sync_newer(buf + i + 1, len - i - 1)) {
					len = i + 1;
					break;
				}
				vt->sync_ended = false;
			}
			if (vt->work_stopped) { /* VT50 */
				len = i + 1;
				break;
			}
		} else if ((b & 0xe0) == 0xc0 && b >= 0xc2) {
			vt->utf8_cp = b & 0x1f;
			vt->utf8_min = 0x80;
			vt->utf8_need = 1;
		} else if ((b & 0xf0) == 0xe0) {
			vt->utf8_cp = b & 0x0f;
			vt->utf8_min = 0x800;
			vt->utf8_need = 2;
		} else if ((b & 0xf8) == 0xf0 && b <= 0xf4) {
			vt->utf8_cp = b & 0x07;
			vt->utf8_min = 0x10000;
			vt->utf8_need = 3;
		} else {
			feed(vt, 0xfffd);
		}
	}
	return len;
}

/* ---- keys ------------------------------------------------------------- */

/* The xterm way: with modifiers, the parameter 1 + Shift + 2 Alt + 4 Ctrl goes
 * into the sequence (CSI 1 ; m A, CSI n ; m ~); without, cursor keys follow
 * DECCKM and F1 to F4 are SS3 P to S. Keys that send a byte get Alt as an ESC in
 * front instead. The keypad mode changes nothing, see CAVEATS.md.
 * VT35 to VT37. */
size_t vt_key(const struct vt *vt, enum vt_key key, unsigned mods, char *buf, size_t cap)
{
	static const char cursor[] = "BCDHFE"; /* after A for VT_KEY_UP */
	static const int tilde[] = {
		[VT_KEY_INSERT] = 2, [VT_KEY_DELETE] = 3, [VT_KEY_PAGE_UP] = 5,
		[VT_KEY_PAGE_DOWN] = 6, [VT_KEY_MENU] = 29, [VT_KEY_F5] = 15, [VT_KEY_F6] = 17,
		[VT_KEY_F7] = 18, [VT_KEY_F8] = 19, [VT_KEY_F9] = 20, [VT_KEY_F10] = 21,
		[VT_KEY_F11] = 23, [VT_KEY_F12] = 24,
	};
	bool shift = mods & VT_MOD_SHIFT, alt = mods & VT_MOD_ALT, ctrl = mods & VT_MOD_CTRL;
	int m = 1 + shift + 2 * alt + 4 * ctrl;
	const char *s = NULL;
	int n;
	char tmp[16];

	if ((unsigned)key >= VT_KEY_COUNT)
		return 0;
	if (key <= VT_KEY_BEGIN) {
		char c = key == VT_KEY_UP ? 'A' : cursor[key - VT_KEY_DOWN];
		n = m > 1 ? snprintf(tmp, sizeof tmp, "\033[1;%d%c", m, c) :
		    snprintf(tmp, sizeof tmp, (vt->mode & MODE_APPCURSOR) ? "\033O%c" : "\033[%c", c);
	} else if (key >= VT_KEY_F1 && key <= VT_KEY_F4) {
		char c = (char)('P' + (key - VT_KEY_F1)); /* SS3 P to S */
		n = m > 1 ? snprintf(tmp, sizeof tmp, "\033[1;%d%c", m, c) :
		    snprintf(tmp, sizeof tmp, "\033O%c", c);
	} else if (key < VT_KEY_BACKSPACE) {
		n = m > 1 ? snprintf(tmp, sizeof tmp, "\033[%d;%d~", tilde[key], m) :
		    snprintf(tmp, sizeof tmp, "\033[%d~", tilde[key]);
	} else {
		switch (key) {
		case VT_KEY_BACKSPACE: s = ctrl ? "\b" : "\x7f"; break;
		case VT_KEY_ENTER: s = "\r"; break;
		case VT_KEY_TAB: s = shift ? "\033[Z" : "\t"; break;
		case VT_KEY_BACKTAB: s = "\033[Z"; alt = false; break;
		case VT_KEY_ESCAPE: s = "\033"; break;
		default: return 0; /* VT37: none today; a key added to enum vt_key
				    * and not here sends nothing, not Escape */
		}
		n = snprintf(tmp + 1, sizeof tmp - 1, "%s", s);
		if (alt)
			tmp[0] = '\033';
		else
			memmove(tmp, tmp + 1, (size_t)n);
		n += alt;
	}
	if (n <= 0 || (size_t)n > cap)
		return 0;
	memcpy(buf, tmp, (size_t)n);
	return (size_t)n;
}

/* ---- what the other modules ask, and the marks they take ----------------
 * Out of line, as struct vt is not theirs to see (CHECK8): a frame asks for each
 * row, not for each cell. */

int vt_cols(const struct vt *vt) /* VT48 */
{
	return vt->cols;
}

int vt_rows(const struct vt *vt)
{
	return vt->rows;
}

unsigned vt_mode(const struct vt *vt)
{
	return vt->mode;
}

int vt_cursor_x(const struct vt *vt)
{
	return vt->c.x;
}

int vt_cursor_y(const struct vt *vt)
{
	return vt->c.y;
}

enum cursor_style vt_cursor_style(const struct vt *vt)
{
	return vt->cursor_style;
}

int vt_view(const struct vt *vt)
{
	return vt->view;
}

int vt_history(const struct vt *vt)
{
	return vt->hist_count;
}

int64_t vt_view_abs(const struct vt *vt, int r) /* VT32 */
{
	return (int64_t)vt->scrolled - vt->view + r;
}

int64_t vt_screen_abs(const struct vt *vt)
{
	return (int64_t)vt->scrolled;
}

uint32_t vt_ul_color(const struct vt *vt, unsigned k) /* VT40 */
{
	return vt->ul_col[k - 1];
}

unsigned vt_ul_moved(const struct vt *vt) /* VT42 */
{
	return vt->ul_moved;
}

void vt_allow_checksum(struct vt *vt, bool on) /* VT29 */
{
	vt->allow_checksum = on;
}

void vt_set_sync_stop(struct vt *vt, bool on) /* VT46 */
{
	vt->sync_stop = on;
}

void vt_set_work_stop(struct vt *vt, bool on) /* VT50 */
{
	vt->work_stop = on;
}

void vt_set_sync_off(struct vt *vt, bool on) /* VT21, VT23 */
{
	vt->sync_off = on;
}

unsigned vt_sync_n(const struct vt *vt) /* VT45 */
{
	return vt->sync_n;
}

bool vt_sync_stopped(const struct vt *vt) /* VT46 */
{
	return vt->sync_ended;
}

bool vt_sync_end(struct vt *vt) /* VT45 */
{
	bool was = vt->mode & MODE_SYNC;
	vt->mode &= ~MODE_SYNC;
	return was;
}

void vt_mark(struct vt *vt, int r) /* VT44, and those after it */
{
	if (r >= 0 && r < vt->rows)
		vt->dirty[r] = true;
}

void vt_mark_rows(struct vt *vt, int a, int b)
{
	for (int r = a < 0 ? 0 : a; r <= b && r < vt->rows; r++)
		vt->dirty[r] = true;
}

bool vt_marked(const struct vt *vt, int r)
{
	return r >= 0 && r < vt->rows && vt->dirty[r];
}

int vt_marked_rows(const struct vt *vt, int a, int b)
{
	int n = 0;
	for (int r = a < 0 ? 0 : a; r <= b && r < vt->rows; r++)
		n += vt->dirty[r];
	return n;
}

void vt_drawn(struct vt *vt, int r)
{
	if (r >= 0 && r < vt->rows)
		vt->dirty[r] = false;
}

struct vt_shift vt_shift(const struct vt *vt)
{
	return (struct vt_shift){ vt->shift_top, vt->shift_bot, vt->shift_n };
}

void vt_shift_taken(struct vt *vt)
{
	vt->shift_n = 0;
}
