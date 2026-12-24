/* tests/selsame.h - whether two selections are the same, for test_sel.c and
 * tests/fuzz_sel.c. Field by field: struct sel and struct clicks have padding,
 * which memcmp() would compare too, and nothing sets it. A field new in
 * sel_priv.h goes in here as well, or no test sees it differ. */
#ifndef SELSAME_H
#define SELSAME_H

#include <stdbool.h>

#include "sel_priv.h"

static inline bool clicks_same(const struct clicks *a, const struct clicks *b)
{
	return a->time == b->time && a->count == b->count && a->col == b->col && a->abs == b->abs;
}

static inline bool sel_same(const struct sel *a, const struct sel *b)
{
	return a->active == b->active && a->dragging == b->dragging && a->mode == b->mode &&
	       a->aa == b->aa && a->ea == b->ea && a->ac == b->ac && a->ec == b->ec &&
	       a->ra == b->ra && a->rb == b->rb && a->ca == b->ca && a->cb == b->cb &&
	       clicks_same(&a->clicks, &b->clicks);
}

#endif
