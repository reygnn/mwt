/* tests/sighandler.c - LD_PRELOAD for tests/wayland.py: a handler for SIGUSR1,
 * as make profile's tests/profsampler.c has one for SIGPROF. SA_RESTART does
 * not restart poll(): mwt's wait for events ends with EINTR. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdlib.h>

static void on_usr1(int sig)
{
	(void)sig;
}

__attribute__((constructor)) static void install(void)
{
	struct sigaction sa = { .sa_handler = on_usr1, .sa_flags = SA_RESTART };
	sigemptyset(&sa.sa_mask);
	sigaction(SIGUSR1, &sa, NULL);
	unsetenv("LD_PRELOAD"); /* mwt's shell does without */
}
