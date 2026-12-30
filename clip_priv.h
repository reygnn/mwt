/* clip_priv.h - what is under way of copies and pastes. For clip.c and the tests
 * that look inside; every other module has the functions of clip.h (RULES.md
 * CHECK8) */
#ifndef CLIP_PRIV_H
#define CLIP_PRIV_H

#include "clip.h"

/* a text on its way to one reader, off of its len bytes gone */
struct clip_send {
	int fd;
	char *data;
	size_t len, off;
};

struct clip {
	struct clip_send sends[CLIP_SENDS_MAX]; /* in the order they were asked, oldest first */
	int nsends;
	int fd;           /* our end of the paste's pipe, -1 for none */
	char *buf;        /* what came of it, len of cap bytes */
	size_t len, cap;
};

#endif
