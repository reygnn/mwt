/* tests/failpaste.c - LD_PRELOAD for wayland.py: a paste lacks something while the
 * file that FAIL_PASTE names exists. The file says what: with "pipe", pipe2 fails as
 * without descriptors, and with "malloc", a malloc of FAIL_PASTE_SIZE bytes or more
 * fails. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails(const char *what)
{
	const char *file = getenv("FAIL_PASTE");
	char is[16] = "";
	int fd = file ? open(file, O_RDONLY | O_CLOEXEC) : -1;
	if (fd < 0)
		return 0;
	ssize_t n = read(fd, is, sizeof is - 1);
	close(fd);
	return n > 0 && !strcmp(is, what);
}

int pipe2(int fds[2], int flags)
{
	static int (*real)(int *, int);
	if (fails("pipe")) {
		errno = EMFILE;
		return -1;
	}
	if (!real)
		real = (int (*)(int *, int))dlsym(RTLD_NEXT, "pipe2");
	return real(fds, flags);
}

void *malloc(size_t n)
{
	static void *(*real)(size_t);
	const char *size = n > 1000 ? getenv("FAIL_PASTE_SIZE") : NULL;
	if (size && n >= strtoul(size, NULL, 10) && fails("malloc")) {
		errno = ENOMEM;
		return NULL;
	}
	if (!real)
		real = (void *(*)(size_t))dlsym(RTLD_NEXT, "malloc");
	return real(n);
}

__attribute__((constructor)) static void install(void)
{
	unsetenv("LD_PRELOAD"); /* not for mwt's shell */
}
