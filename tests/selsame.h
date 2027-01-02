/* tests/selsame.h - whether two selections are the same, for test_sel.c and
 * tests/fuzz_sel.c. They are compared field by field, as memcmp() would also compare
 * the padding, which nothing sets. A new field in sel_priv.h must go in here too.
 * Until then the lists of values below are one short, and this does not build. */
#ifndef SELSAME_H
#define SELSAME_H

#include <stdbool.h>

#include "sel_priv.h"

/* A value for each field, in order and without names, so that the compiler counts
 * them. */
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wmissing-field-initializers"
static inline void selsame_fields(void)
{
	struct clicks c = { 0, 0, 0, 0 };
	struct sel s = { false, false, 0, 0, 0, 0, 0, 0, 0, 0, 0, { 0, 0, 0, 0 } };
	(void)c;
	(void)s;
}
#pragma GCC diagnostic pop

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
