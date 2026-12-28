/* tests/failfork.c - LD_PRELOAD for display.py: fork fails, as at a limit of
 * processes. mwt forks for the command alone, and ends with 125 and a message
 * where it cannot: so a command started is seen, one hung up at once too. */
#define _GNU_SOURCE
#include <errno.h>
#include <sys/types.h>

pid_t fork(void);
pid_t fork(void)
{
	errno = EAGAIN;
	return -1;
}
