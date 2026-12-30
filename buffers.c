/* buffers.c - see buffers.h */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "buffers.h"
#include "fail.h"
#include "util.h"

/* The pictures a pool has room for, and its memory once a screen of text has
 * scrolled by: a scroll moves the picture on in it and copies only at its end. With
 * 2 that is one copy a screen; 3 to 8 measured the same. */
#define POOL_PICTURES 2

struct buffer {
	struct buffers *of;
	void *mem;
	size_t size;              /* of mem, the pool's */
	int w, h;                 /* the picture's */
	struct wl_buffer *wb;     /* NULL: there is none */
	struct wl_shm_pool *pool; /* wb is from it, and the one after each scroll */
};

struct buffers {
	void (*released)(void *ud, int i);
	void *ud;
	struct wl_shm *shm;
	struct buffer buf[2];
	bool told;           /* that one failed: a failing one fails each frame */
	bool told_too_large; /* the same */
};

struct buffers *buffers_new(void (*released)(void *ud, int i), void *ud)
{
	struct buffers *b = calloc(1, sizeof *b);
	if (!b)
		return NULL;
	b->released = released;
	b->ud = ud;
	b->buf[0].of = b->buf[1].of = b;
	return b;
}

void buffers_shm(struct buffers *b, struct wl_shm *shm)
{
	b->shm = shm;
}

bool buffers_fit(int w, int h)
{
	return pool_rows(w, h, 1) > 0;
}

static void release(void *d, struct wl_buffer *wb)
{
	(void)wb;
	struct buffer *b = d;
	b->of->released(b->of->ud, (int)(b - b->of->buf));
}
static const struct wl_buffer_listener listener = { release };

void buffers_drop(struct buffers *bufs, int i)
{
	struct buffer *b = &bufs->buf[i];
	if (!b->wb)
		return;
	wl_buffer_destroy(b->wb);
	wl_shm_pool_destroy(b->pool);
	munmap(b->mem, b->size);
	*b = (struct buffer){ .of = bufs };
}

static void failed(struct buffers *b, int w, int h, const char *what)
{
	if (!b->told)
		notice("no %dx%d buffer: %s: %s", w, h, what, strerror(errno));
	b->told = true;
}

void *buffers_make(struct buffers *b, int i, int w, int h, int *rows)
{
	int pool_h = pool_rows(w, h, POOL_PICTURES); /* less where 2 GiB do not hold them */
	if (!pool_h) {
		if (!b->told_too_large)
			notice("a %dx%d window needs a buffer over 2 GiB, not drawing", w, h);
		b->told_too_large = true;
		return NULL;
	}
	/* The new one whole first, and the old one goes only then: a failure leaves
	 * it as it was. Freed early, it kept its old size over freed memory, and a
	 * window back at that size drew into it. */
	size_t size = (size_t)pool_h * w * 4;
	int fd = memfd_create("mwt", MFD_CLOEXEC);
	if (fd < 0) {
		failed(b, w, h, "memfd_create");
		return NULL;
	}
	void *mem = MAP_FAILED;
	struct wl_shm_pool *pool = NULL;
	struct wl_buffer *wb = NULL;
	const char *what = "ftruncate";
	if (ftruncate(fd, (off_t)size) == 0) {
		what = "mmap";
		mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	}
	if (mem != MAP_FAILED) {
		what = "wl_shm";
		pool = wl_shm_create_pool(b->shm, fd, (int32_t)size);
		if (pool)
			wb = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4, WL_SHM_FORMAT_XRGB8888);
	}
	if (!wb)
		failed(b, w, h, what);
	close(fd);
	if (!wb) {
		if (pool)
			wl_shm_pool_destroy(pool);
		if (mem != MAP_FAILED)
			munmap(mem, size);
		return NULL;
	}
	b->told = false;
	buffers_drop(b, i);
	wl_buffer_add_listener(wb, &listener, &b->buf[i]);
	b->buf[i] = (struct buffer){ .of = b, .mem = mem, .size = size, .w = w, .h = h, .wb = wb,
				     .pool = pool };
	*rows = pool_h;
	return mem;
}

bool buffers_scroll(struct buffers *bufs, int i, int off)
{
	struct buffer *b = &bufs->buf[i];
	struct wl_buffer *wb = wl_shm_pool_create_buffer(b->pool, off * b->w * 4, b->w, b->h,
							 b->w * 4, WL_SHM_FORMAT_XRGB8888);
	if (!wb)
		return false;
	wl_buffer_destroy(b->wb);
	wl_buffer_add_listener(wb, &listener, b);
	b->wb = wb;
	return true;
}

struct wl_buffer *buffers_wl(const struct buffers *b, int i)
{
	return b->buf[i].wb;
}
