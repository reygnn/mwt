/* tests/failtimerfd.c - LD_PRELOAD for wayland.py test_sync_no_timer and seat.py
 * no_timer: timerfd_create fails, as without descriptors or under a seccomp
 * filter, so that mwt goes without its timers; with FAILTIMERFD=settime it works
 * and timerfd_settime fails instead, a timer that cannot be set. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timerfd.h>

static int settime(void)
{
	const char *m = getenv("FAILTIMERFD");
	return m && !strcmp(m, "settime");
}

int timerfd_create(int clock, int flags)
{
	if (settime()) {
		int (*real)(int, int) = (int (*)(int, int))dlsym(RTLD_NEXT, "timerfd_create");
		return real(clock, flags);
	}
	errno = EMFILE;
	return -1;
}

int timerfd_settime(int fd, int flags, const struct itimerspec *n, struct itimerspec *o)
{
	if (!settime()) {
		int (*real)(int, int, const struct itimerspec *, struct itimerspec *) =
			(int (*)(int, int, const struct itimerspec *, struct itimerspec *))
				dlsym(RTLD_NEXT, "timerfd_settime");
		return real(fd, flags, n, o);
	}
	errno = EINVAL;
	return -1;
}
