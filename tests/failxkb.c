/* tests/failxkb.c - LD_PRELOAD for tests/args.sh: xkb_context_new() fails,
 * as it does short of memory, and mwt has no context to hand on. */
#include <stddef.h>

struct xkb_context;
struct xkb_context *xkb_context_new(int flags);

struct xkb_context *xkb_context_new(int flags)
{
	(void)flags;
	return NULL;
}
