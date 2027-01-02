/* tests/slowtimer.c - LD_PRELOAD for the tests of synchronized output in pixel.py
 * and wayland.py: with MWT_SLOW_TIMER="1000:10000", a timerfd that is set to 1000 ms
 * runs for 10000 instead. So what must wait while 2026 is set has more time than the
 * second of FRAME6 in frame.h. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/timerfd.h>

int timerfd_settime(int fd, int flags, const struct itimerspec *n, struct itimerspec *o)
{
	int (*real)(int, int, const struct itimerspec *, struct itimerspec *) =
		(int (*)(int, int, const struct itimerspec *, struct itimerspec *))
			dlsym(RTLD_NEXT, "timerfd_settime");
	long from, to;
	const char *e = getenv("MWT_SLOW_TIMER");
	if (n && e && sscanf(e, "%ld:%ld", &from, &to) == 2 &&
	    n->it_value.tv_sec * 1000 + n->it_value.tv_nsec / 1000000 == from) {
		struct itimerspec s = *n;
		s.it_value.tv_sec = to / 1000;
		s.it_value.tv_nsec = to % 1000 * 1000000;
		return real(fd, flags, &s, o);
	}
	return real(fd, flags, n, o);
}
