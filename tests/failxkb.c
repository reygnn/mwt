/* tests/failxkb.c - LD_PRELOAD for args.sh: xkb_context_new() fails, as without
 * memory. */
#include <stddef.h>

struct xkb_context;
struct xkb_context *xkb_context_new(int flags);

struct xkb_context *xkb_context_new(int flags)
{
	(void)flags;
	return NULL;
}
