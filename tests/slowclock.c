/* tests/slowclock.c - LD_PRELOAD for tests/seat.py: a look at the clock takes mwt
 * 20 ms, longer than a turn of reading (mwt.c READ_TURN_MS). So each piece of a read
 * is a turn of its own, however fast the machine is. Built with -DSTANDS the clock
 * stands still besides: no turn ends by its time. LOOK_NS is how long a look takes.
 * The program does without. */
#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef LOOK_NS
#define LOOK_NS 20000000
#endif

__attribute__((constructor)) static void alone(void)
{
	unsetenv("LD_PRELOAD");
}

int clock_gettime(clockid_t id, struct timespec *ts)
{
	nanosleep(&(struct timespec){ 0, LOOK_NS }, NULL);
#ifdef STANDS
	if (id == CLOCK_MONOTONIC) {
		*ts = (struct timespec){ .tv_sec = 1000 };
		return 0;
	}
#endif
	return (int)syscall(SYS_clock_gettime, id, ts);
}
