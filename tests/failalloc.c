/* tests/failalloc.c - linked into mwt-oom with --wrap, for args.sh. One of mwt's own
 * allocations fails, the one that MWT_FAIL_ALLOC counts to from 1. Those of the
 * libraries do not, and strdup does not either, as mwt goes on without it
 * (font_oom.c). If mwt ends before it made that many, this says so. */
#include <stdio.h>
#include <stdlib.h>

void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *p, size_t n);
void *__wrap_malloc(size_t n);
void *__wrap_calloc(size_t n, size_t size);
void *__wrap_realloc(void *p, size_t n);

static long left;

__attribute__((constructor)) static void begin(void)
{
	const char *e = getenv("MWT_FAIL_ALLOC");
	left = e ? atol(e) : 0;
}

__attribute__((destructor)) static void end(void)
{
	if (left > 0)
		fprintf(stderr, "failalloc: none failed\n");
}

static int fails(void)
{
	return left > 0 && --left == 0;
}

void *__wrap_malloc(size_t n) { return fails() ? NULL : __real_malloc(n); }
void *__wrap_calloc(size_t n, size_t size) { return fails() ? NULL : __real_calloc(n, size); }
void *__wrap_realloc(void *p, size_t n) { return fails() ? NULL : __real_realloc(p, n); }
