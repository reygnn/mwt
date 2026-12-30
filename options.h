/* options.h - mwt's command line. What is an option is UTIL's MWT_OPTS, what a
 * geometry and an app-id are UTIL1 and UTIL17. tests/args.sh checks it. */
#ifndef OPTIONS_H
#define OPTIONS_H

#include <stdbool.h>

/* What the command line and config.h ask for of the window and the command */
struct options {
	const char *app_id, *title, *font;
	int cols, rows;
	bool maximized;
	char **cmd; /* NULL: the shell */
};

/* What argv says, over what o has already. It does not return for -v and -h, nor
 * for a line it does not take, of which it says why, with the usage. */
void options_parse(struct options *o, int argc, char **argv);

#endif
