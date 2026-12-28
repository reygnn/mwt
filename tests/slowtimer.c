/* tests/slowtimer.c - LD_PRELOAD for pixel.py's tests of synchronized output:
 * a timerfd set to MWT_SLOW_TIMER's first number of milliseconds runs for its
 * second instead ("1000:10000"), so that what must wait within the hold of
 * frame.h FRAME6 is checked with room to spare, not against its second. */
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
