/* fail.c - see fail.h */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fail.h"

void notice(const char *fmt, ...)
{
	char s[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s, sizeof s, fmt, ap);
	va_end(ap);
	fprintf(stderr, "mwt: %s\n", s); /* in one write, as others may use the same stderr */
}

void die(const char *msg)
{
	notice("%s", msg);
	exit(EXIT_MWT);
}

void die_errno(const char *msg)
{
	notice("%s: %s", msg, strerror(errno));
	exit(EXIT_MWT);
}

void *made(void *proxy)
{
	if (!proxy)
		die("out of memory");
	return proxy;
}

void *lacking(void *proxy, const char *what)
{
	if (!proxy)
		notice("no %s: out of memory", what);
	return proxy;
}
