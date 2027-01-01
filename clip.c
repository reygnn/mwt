/* clip.c - see clip.h */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "clip_priv.h"
#include "paste.h"

struct clip *clip_new(void)
{
	struct clip *c = calloc(1, sizeof *c);
	if (c)
		c->fd = -1;
	return c;
}

static void send_drop(struct clip *c, int i)
{
	close(c->sends[i].fd);
	free(c->sends[i].data);
	c->nsends--;
	memmove(&c->sends[i], &c->sends[i + 1], (size_t)(c->nsends - i) * sizeof c->sends[0]);
}

void clip_free(struct clip *c)
{
	if (!c)
		return;
	while (c->nsends)
		send_drop(c, 0);
	clip_drop(c);
	free(c);
}

/* Returns false once the transfer is over. */
static bool send_step(struct clip_send *x)
{
	while (x->off < x->len) {
		ssize_t n = write(x->fd, x->data + x->off, x->len - x->off);
		/* On a pipe with O_NONBLOCK no signal interrupts a write, but mwt
		 * cannot know that the descriptor is a pipe. */
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			return errno == EAGAIN; /* EPIPE: the reader left (CLIP4) */
		x->off += (size_t)n;
	}
	return false;
}

void clip_send_more(struct clip *c)
{
	for (int i = c->nsends - 1; i >= 0; i--)
		if (!send_step(&c->sends[i]))
			send_drop(c, i);
}

void clip_send(struct clip *c, const char *text, int fd)
{
	char *data = strdup(text); /* the reader's own copy (CLIP1) */
	if (!data || fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK) < 0) { /* CLIP5 */
		free(data);
		close(fd);
		return;
	}
	struct clip_send x = { .fd = fd, .data = data, .len = strlen(data) };
	if (!send_step(&x)) {
		free(data);
		close(fd);
		return;
	}
	if (c->nsends == CLIP_SENDS_MAX) /* CLIP3 */
		send_drop(c, 0);
	struct clip_send *place = &c->sends[c->nsends++];
	*place = (struct clip_send){ .fd = fd, .data = data, .len = x.len, .off = x.off };
}

int clip_receive(struct clip *c)
{
	int fds[2];
	if (pipe2(fds, O_CLOEXEC) < 0)
		return -1;
	fcntl(fds[0], F_SETFL, O_NONBLOCK); /* only mwt's end (CLIP6) */
	clip_drop(c); /* CLIP7 */
	c->fd = fds[0];
	return fds[1];
}

bool clip_receiving(const struct clip *c)
{
	return c->fd >= 0;
}

void clip_drop(struct clip *c)
{
	if (c->fd >= 0)
		close(c->fd);
	c->fd = -1;
	free(c->buf);
	c->buf = NULL;
	c->len = c->cap = 0;
}

int clip_take(struct clip *c, size_t max, size_t turn, char **out, size_t *len)
{
	*out = NULL;
	*len = 0;
	if (c->fd < 0)
		return PASTE_MORE;
	int r = paste_read(c->fd, &c->buf, &c->len, &c->cap, max, turn);
	if (r == PASTE_MORE)
		return r;
	if (r == PASTE_OK)
		r = paste_decode(c->buf, c->len, max, out, len);
	clip_drop(c);
	return r;
}

int clip_fds(const struct clip *c, struct pollfd fds[CLIP_FDS_MAX])
{
	fds[0] = (struct pollfd){ c->fd, POLLIN, 0 };
	for (int i = 0; i < c->nsends; i++)
		fds[1 + i] = (struct pollfd){ c->sends[i].fd, POLLOUT, 0 };
	return 1 + c->nsends;
}
