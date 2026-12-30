/* shell_priv.h - what waits for the pty, and the child. For shell.c and the tests
 * that look inside; every other module has the functions of shell.h (RULES.md
 * CHECK8) */
#ifndef SHELL_PRIV_H
#define SHELL_PRIV_H

#include <sys/types.h>

#include "paste.h"
#include "shell.h"

/* what waits: len bytes from off */
struct out {
	char *buf;
	size_t off, len, cap;
	size_t reply_len;         /* of those, at most this many are replies */
	struct brackets brackets; /* the paste brackets in what went out */
};

/* The shell: its pid, 0 once it is gone, and a pidfd or -1; its wait status
 * once reaped here, else -1; whether child_hangup() found it still running. */
struct child {
	pid_t pid;
	int fd;
	int status;
	bool hung;
};

#endif
