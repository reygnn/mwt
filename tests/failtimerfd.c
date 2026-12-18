/* tests/failtimerfd.c - LD_PRELOAD for wayland.py test_sync_no_timer:
 * timerfd_create fails, as without descriptors or under a seccomp filter, so
 * that mwt goes without its timers. */
#include <errno.h>
#include <sys/timerfd.h>

int timerfd_create(int clock, int flags)
{
	(void)clock;
	(void)flags;
	errno = EMFILE;
	return -1;
}
