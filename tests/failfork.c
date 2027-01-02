/* tests/failfork.c - LD_PRELOAD for display.py: fork fails, as at a limit of
 * processes. mwt forks only for the command, and ends with 125 and a message if it
 * cannot. So a command that is started shows, even one that is hung up at once. */
#define _GNU_SOURCE
#include <errno.h>
#include <sys/types.h>

pid_t fork(void);
pid_t fork(void)
{
	errno = EAGAIN;
	return -1;
}
