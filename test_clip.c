/* test_clip.c - clip.c with real pipes: make check */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "clip_priv.h"
#include "paste.h"

static int failures, checks;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
	fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* Make one allocation fail, once countdown others have succeeded. -1 is for none.
 * pipe2 and F_SETFL fail while asked to. */
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t m);
void *__real_realloc(void *p, size_t n);
char *__real_strdup(const char *s);
int __real_pipe2(int fds[2], int flags);
int __real_fcntl(int fd, int cmd, ...);
static long countdown = -1;
static bool no_pipe, no_setfl;
static bool inject(void) { return countdown >= 0 && countdown-- == 0; }
void *__wrap_malloc(size_t n) { return inject() ? NULL : __real_malloc(n); }
void *__wrap_calloc(size_t n, size_t m) { return inject() ? NULL : __real_calloc(n, m); }
void *__wrap_realloc(void *p, size_t n) { return inject() ? NULL : __real_realloc(p, n); }
char *__wrap_strdup(const char *s) { return inject() ? NULL : __real_strdup(s); }
int __wrap_pipe2(int fds[2], int flags)
{
	if (no_pipe) {
		errno = EMFILE;
		return -1;
	}
	return __real_pipe2(fds, flags);
}
int __wrap_fcntl(int fd, int cmd, ...)
{
	va_list ap;
	va_start(ap, cmd);
	int arg = cmd == F_SETFL || cmd == F_SETFD ? va_arg(ap, int) : 0;
	va_end(ap);
	if (cmd == F_SETFL && no_setfl) {
		errno = EPERM;
		return -1;
	}
	return __real_fcntl(fd, cmd, arg);
}

static uint64_t rng = 0x9e3779b97f4a7c15u;
static unsigned rnd(unsigned n)
{
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (unsigned)(rng % n);
}

static int fds_open(void)
{
	int n = 0;
	for (int i = 0; i < 256; i++)
		n += __real_fcntl(i, F_GETFD) >= 0;
	return n;
}

#define BIG 200000 /* more than a pipe holds */

/* Returns n letters that depend on the position and the seed. */
static char *text(size_t n, unsigned seed)
{
	char *s = malloc(n + 1);
	if (!s)
		abort();
	for (size_t i = 0; i < n; i++)
		s[i] = (char)('a' + (i / 7 + i % 13 + seed) % 26);
	s[n] = 0;
	return s;
}

/* a program that asks for the text */
struct reader {
	int fd;
	char *got;
	size_t len;
	bool end; /* the writer closed its end */
};

/* Opens a pipe, keeps the reader's end and returns the writer's. */
static int asks(struct reader *r)
{
	int p[2];
	if (pipe(p) < 0)
		abort();
	*r = (struct reader){ .fd = p[0], .got = malloc(BIG + 1) };
	if (!r->got)
		abort();
	fcntl(p[0], F_SETFL, O_NONBLOCK);
	return p[1];
}

static void reads(struct reader *r, size_t n)
{
	while (n && !r->end) {
		size_t want = n < BIG + 1 - r->len ? n : BIG + 1 - r->len;
		ssize_t k = read(r->fd, r->got + r->len, want);
		if (k < 0)
			return;
		r->end = k == 0;
		r->len += (size_t)k;
		n -= (size_t)k;
	}
}

static void leaves(struct reader *r)
{
	if (r->fd >= 0)
		close(r->fd);
	r->fd = -1;
	free(r->got);
	r->got = NULL;
}

static bool has(const struct reader *r, const char *s)
{
	return r->len == strlen(s) && !memcmp(r->got, s, r->len);
}

/* Runs turns of the event loop until the reader has everything. */
static void serve(struct clip *c, struct reader *r)
{
	for (int i = 0; i < 1000 && !r->end; i++) {
		reads(r, BIG);
		clip_send_more(c);
	}
}

static void test_send(void)
{
	struct clip *c = clip_new();
	struct reader r, s;
	if (!c)
		abort();
	/* the text fits the pipe (CLIP1) */
	clip_send(c, "kurz", asks(&r));
	reads(&r, BIG);
	CHECK(has(&r, "kurz") && r.end);
	CHECK(c->nsends == 0);
	leaves(&r);
	clip_send(c, "k", asks(&r));
	reads(&r, BIG);
	CHECK(has(&r, "k") && r.end);
	leaves(&r);
	clip_send(c, "", asks(&r));
	reads(&r, BIG);
	CHECK(r.len == 0 && r.end);
	leaves(&r);

	/* The text does not fit, and the original is overwritten and freed meanwhile
	 * (CLIP1). */
	char *t = text(BIG, 1), *was = text(BIG, 1);
	clip_send(c, t, asks(&r));
	CHECK(c->nsends == 1);
	memset(t, 'X', BIG);
	free(t);
	reads(&r, 10);
	CHECK(!r.end && r.len == 10);
	/* CLIP2: r does not read meanwhile */
	t = text(BIG, 2);
	clip_send(c, t, asks(&s));
	serve(c, &s);
	CHECK(has(&s, t) && s.end);
	CHECK(c->nsends == 1 && !r.end);
	serve(c, &r);
	CHECK(has(&r, was) && r.end);
	CHECK(c->nsends == 0);
	leaves(&r);
	leaves(&s);

	/* CLIP4: a reader leaves before anything was sent, and another in the middle */
	int fd = asks(&r);
	leaves(&r);
	clip_send(c, "niemand", fd);
	CHECK(c->nsends == 0);
	clip_send(c, t, asks(&r));
	clip_send(c, t, asks(&s));
	leaves(&r);
	clip_send_more(c);
	CHECK(c->nsends == 1);
	serve(c, &s);
	CHECK(has(&s, t) && s.end);
	leaves(&s);

	/* CLIP5 */
	fd = asks(&r);
	countdown = 0;
	clip_send(c, "nichts", fd);
	CHECK(countdown == -1 && c->nsends == 0);
	reads(&r, BIG);
	CHECK(r.len == 0 && r.end);
	leaves(&r);
	fd = asks(&r);
	no_setfl = true;
	clip_send(c, "nichts", fd);
	no_setfl = false;
	CHECK(c->nsends == 0);
	reads(&r, BIG);
	CHECK(r.len == 0 && r.end);
	leaves(&r);

	clip_send(c, t, asks(&r));
	clip_free(c);
	reads(&r, BIG);
	CHECK(r.end && r.len > 0 && r.len < BIG);
	leaves(&r);
	free(t);
	free(was);
}

/* CLIP3 */
static void test_sends_max(void)
{
	struct clip *c = clip_new();
	struct reader r[CLIP_SENDS_MAX + 2];
	if (!c)
		abort();
	char *t = text(BIG, 3);
	for (int i = 0; i < CLIP_SENDS_MAX; i++)
		clip_send(c, t, asks(&r[i]));
	CHECK(c->nsends == CLIP_SENDS_MAX);
	/* Neither a text that fits the pipe nor a reader that left cuts anyone off. */
	struct reader s;
	clip_send(c, "kurz", asks(&s));
	reads(&s, BIG);
	CHECK(has(&s, "kurz") && s.end);
	leaves(&s);
	int fd = asks(&s);
	leaves(&s);
	clip_send(c, t, fd);
	CHECK(c->nsends == CLIP_SENDS_MAX);
	/* Serving one makes room. The first reader is still the oldest. */
	serve(c, &r[3]);
	CHECK(has(&r[3], t) && c->nsends == CLIP_SENDS_MAX - 1);
	clip_send(c, t, asks(&r[CLIP_SENDS_MAX]));
	CHECK(c->nsends == CLIP_SENDS_MAX);
	clip_send(c, t, asks(&r[CLIP_SENDS_MAX + 1]));
	CHECK(c->nsends == CLIP_SENDS_MAX);
	for (int i = 0; i < CLIP_SENDS_MAX + 2; i++) {
		serve(c, &r[i]);
		CHECK(r[i].end);
		CHECK(i == 0 ? r[i].len < BIG && !memcmp(r[i].got, t, r[i].len) : has(&r[i], t));
		leaves(&r[i]);
	}
	CHECK(c->nsends == 0);
	free(t);
	clip_free(c);
}

/* Readers come, read and leave at random. Each gets its own text, or the start of
 * it. */
static void test_send_random(void)
{
	struct clip *c = clip_new();
	enum { N = CLIP_SENDS_MAX + 12 };
	struct reader r[N];
	unsigned seed[N];
	size_t n[N];
	bool cut[N];
	int order[N], live = 0, whole = 0, cuts = 0; /* order: who is served, oldest first */
	if (!c)
		abort();
	for (int i = 0; i < N; i++)
		r[i].fd = -1;
	for (int step = 0; step < 8000; step++) {
		int i = (int)rnd(N);
		if (r[i].fd < 0) {
			seed[i] = rnd(26);
			n[i] = rnd(3) ? 70000 + rnd(BIG - 70000) : rnd(5000);
			cut[i] = false;
			char *t = text(n[i], seed[i]);
			int fd = asks(&r[i]);
			if (live == CLIP_SENDS_MAX && n[i] > 65536) {
				cut[order[0]] = true;
				memmove(order, order + 1, (size_t)--live * sizeof *order);
			}
			clip_send(c, t, fd);
			free(t);
			if (n[i] > 65536)
				order[live++] = i;
		} else if (!rnd(40)) {
			leaves(&r[i]);
		} else {
			reads(&r[i], 1 + rnd(20000));
		}
		clip_send_more(c);
		/* A reader counts as served once its whole text is in the pipe, read
		 * or not, or once it left. */
		int k = 0;
		for (int j = 0; j < live; j++) {
			int o = order[j];
			bool on = false;
			for (int m = 0; m < c->nsends; m++)
				on |= r[o].fd >= 0 && c->sends[m].len == n[o] && c->sends[m].data[0] == 'a' + (int)seed[o];
			if (on)
				order[k++] = o;
		}
		live = k;
		if (live != c->nsends) {
			CHECK(live == c->nsends);
			break;
		}
		if (r[i].fd >= 0 && r[i].end) {
			char *t = text(n[i], seed[i]);
			bool right = !memcmp(r[i].got, t, r[i].len) &&
				(cut[i] ? r[i].len < n[i] : r[i].len == n[i]);
			if (!right)
				CHECK(right);
			whole += !cut[i];
			cuts += cut[i];
			free(t);
			leaves(&r[i]);
		}
	}
	CHECK(whole > 100 && cuts > 10);
	for (int i = 0; i < N; i++)
		leaves(&r[i]);
	clip_free(c);
}

static int take(struct clip *c, size_t max, size_t turn, char **out, size_t *len)
{
	*out = (char *)"unset";
	*len = 99;
	return clip_take(c, max, turn, out, len);
}

static bool nothing_kept(const struct clip *c)
{
	return !clip_receiving(c) && !c->buf && !c->len && !c->cap;
}

static void puts_to(int fd, const char *s)
{
	if (write(fd, s, strlen(s)) != (ssize_t)strlen(s))
		abort();
}

static void test_receive(void)
{
	struct clip *c = clip_new();
	char *out;
	size_t len;
	if (!c)
		abort();
	CHECK(nothing_kept(c));
	CHECK(take(c, 100, 100, &out, &len) == PASTE_MORE && !out && !len);
	clip_drop(c);

	/* CLIP6 */
	int fd = clip_receive(c);
	CHECK(fd >= 0 && clip_receiving(c));
	CHECK(!(fcntl(fd, F_GETFL) & O_NONBLOCK));
	CHECK(fcntl(c->fd, F_GETFL) & O_NONBLOCK);
	CHECK((fcntl(fd, F_GETFD) & FD_CLOEXEC) && (fcntl(c->fd, F_GETFD) & FD_CLOEXEC));
	/* CLIP8 */
	CHECK(take(c, 100, 100, &out, &len) == PASTE_MORE && !out && !len);
	puts_to(fd, "caf");
	CHECK(take(c, 100, 100, &out, &len) == PASTE_MORE && !out && !len && clip_receiving(c));
	puts_to(fd, "\xe9");
	close(fd);
	CHECK(take(c, 100, 100, &out, &len) == PASTE_OK);
	CHECK(len == 5 && out && !memcmp(out, "caf\xc3\xa9", 5));
	free(out);
	CHECK(nothing_kept(c));

	/* a source that sends nothing */
	close(clip_receive(c));
	CHECK(take(c, 100, 100, &out, &len) == PASTE_OK && !out && !len);
	CHECK(nothing_kept(c));

	/* It is read in turns, as by paste_read(). */
	char *t = text(20000, 4);
	fd = clip_receive(c);
	puts_to(fd, t);
	close(fd);
	CHECK(take(c, 20000, 1, &out, &len) == PASTE_MORE && c->len > 0 && c->len < 20000);
	int r = PASTE_MORE;
	for (int i = 0; i < 100 && r == PASTE_MORE; i++)
		r = take(c, 20000, 1, &out, &len);
	CHECK(r == PASTE_OK && len == 20000 && !memcmp(out, t, len));
	free(out);

	/* First it is too large as it is read, then only once it becomes UTF-8. */
	fd = clip_receive(c);
	puts_to(fd, t);
	CHECK(take(c, 19999, 1 << 20, &out, &len) == PASTE_TOO_LARGE && !out);
	CHECK(nothing_kept(c));
	CHECK(write(fd, "x", 1) < 0 && errno == EPIPE);
	close(fd);
	fd = clip_receive(c);
	puts_to(fd, "\xe9\xe9");
	close(fd);
	CHECK(take(c, 3, 100, &out, &len) == PASTE_TOO_LARGE && !out);
	CHECK(nothing_kept(c));

	/* Out of memory while reading, then while decoding. */
	for (int k = 0; k < 2; k++) {
		fd = clip_receive(c);
		puts_to(fd, "text");
		close(fd);
		countdown = k;
		CHECK(take(c, 100, 100, &out, &len) == PASTE_NOMEM && !out);
		CHECK(countdown == -1 && nothing_kept(c));
	}

	/* CLIP7 */
	int old = clip_receive(c);
	puts_to(old, "alt");
	CHECK(take(c, 100, 100, &out, &len) == PASTE_MORE && c->len == 3);
	fd = clip_receive(c);
	CHECK(write(old, "x", 1) < 0 && errno == EPIPE);
	close(old);
	puts_to(fd, "neu");
	/* CLIP6: no pipe can be opened */
	no_pipe = true;
	CHECK(clip_receive(c) == -1 && clip_receiving(c));
	no_pipe = false;
	close(fd);
	CHECK(take(c, 100, 100, &out, &len) == PASTE_OK && len == 3 && !memcmp(out, "neu", 3));
	free(out);

	fd = clip_receive(c);
	puts_to(fd, "weg");
	CHECK(take(c, 100, 100, &out, &len) == PASTE_MORE);
	clip_drop(c);
	CHECK(nothing_kept(c));
	CHECK(write(fd, "x", 1) < 0 && errno == EPIPE);
	close(fd);

	fd = clip_receive(c);
	puts_to(fd, "weg");
	CHECK(take(c, 100, 100, &out, &len) == PASTE_MORE);
	clip_free(c);
	CHECK(write(fd, "x", 1) < 0 && errno == EPIPE);
	close(fd);
	free(t);
}

/* CLIP9 */
static void test_fds(void)
{
	struct clip *c = clip_new();
	struct pollfd p[CLIP_FDS_MAX];
	struct reader r[CLIP_SENDS_MAX];
	if (!c)
		abort();
	CHECK(clip_fds(c, p) == 1 && p[0].fd == -1);
	int fd = clip_receive(c);
	CHECK(clip_fds(c, p) == 1 && p[0].fd == c->fd && p[0].events == POLLIN);
	CHECK(poll(p, 1, 0) == 0);
	puts_to(fd, "da");
	CHECK(poll(p, 1, 0) == 1);
	char *t = text(BIG, 5);
	for (int i = 0; i < CLIP_SENDS_MAX; i++) {
		clip_send(c, t, asks(&r[i]));
		CHECK(clip_fds(c, p) == 2 + i);
	}
	CHECK(p[0].fd == c->fd);
	for (int i = 1; i < CLIP_FDS_MAX; i++)
		CHECK(p[i].events == POLLOUT);
	/* Each descriptor is ready only once its own reader reads. */
	CHECK(poll(p + 1, CLIP_SENDS_MAX, 0) == 0);
	reads(&r[2], BIG);
	CHECK(poll(p + 1, CLIP_SENDS_MAX, 0) == 1 && p[3].revents);
	close(fd);
	clip_free(c);
	for (int i = 0; i < CLIP_SENDS_MAX; i++)
		leaves(&r[i]);
	free(t);
}

int main(void)
{
	signal(SIGPIPE, SIG_IGN); /* as in mwt */
	alarm(20);                /* a write that blocks would hang */
	int before = fds_open();
	test_send();
	test_sends_max();
	test_send_random();
	test_receive();
	test_fds();
	countdown = 0;
	CHECK(!clip_new());
	clip_free(NULL);
	CHECK(fds_open() == before);
	printf("test_clip: %d/%d checks passed\n", checks - failures, checks);
	return failures != 0;
}
