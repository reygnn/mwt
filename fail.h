/* fail.h - what mwt says of itself on stderr, and how it ends where it cannot go
 * on. Only mwt.c, options.c and the modules that speak Wayland use it: any other
 * says a failure in what it returns. */
#ifndef FAIL_H
#define FAIL_H

/* mwt's own failure, as with env and timeout: 126 and 127 say the command did
 * not start, any other code is the command's */
#define EXIT_MWT 125

/* What mwt refuses or drops of what the user did, cut at 511 bytes */
__attribute__((format(printf, 1, 2)))
void notice(const char *fmt, ...);

_Noreturn void die(const char *msg);
_Noreturn void die_errno(const char *msg); /* with what errno says */

/* An object libwayland makes for a request, NULL when it has no memory for
 * it: at the start, where there is nothing to go on with. */
void *made(void *proxy);

/* The same for one mwt runs without: what hangs on it is not there, and
 * stderr says what. tests/failproxy.c makes them fail. */
void *lacking(void *proxy, const char *what);

#endif
