/* tests/slowclock.c - LD_PRELOAD for seat.py: each look at the clock takes LOOK_NS.
 * The default of 20 ms is longer than a turn of reading (READ_TURN_MS in mwt.c), so
 * each piece of a read is a turn of its own, however fast the machine is. With
 * -DSTANDS the clock also stands still, and no turn ends by its time. Not for mwt's
 * shell. */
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
