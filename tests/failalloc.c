/* tests/failalloc.c - linked into mwt-oom with --wrap, for args.sh: of the allocations
 * mwt itself makes the one MWT_FAIL_ALLOC counts to fails, the first being 1; those of
 * the libraries do not, nor strdup, whose failures mwt does without (font_oom.c). Where
 * it ends before it made as many, it says so. */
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
