/* options.c - see options.h */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "fail.h"
#include "options.h"
#include "util.h"
#include "version.h"
#include "vt.h"

/* Asked for with -h, the usage goes to stdout and mwt does not fail. */
_Noreturn static void usage(bool asked)
{
	fprintf(asked ? stdout : stderr, "usage: mwt [-v] [-h] [-f font] [-a app-id] [-T title] "
		"[-g COLSxROWS] [-m] [-e] [command [args...]]\n");
	exit(asked ? 0 : EXIT_MWT);
}

void options_parse(struct options *o, int argc, char **argv)
{
	int opt;
	/* at is optind before the option: getopt moves optind on once a word ends. */
	for (int at = optind; (opt = getopt(argc, argv, MWT_OPTS)) != -1; at = optind) {
		switch (opt) {
		case 'v':
			puts("mwt " MWT_VERSION);
			exit(0);
		case 'f': o->font = optarg; break;
		case 'a':
			if (!app_id_ok(optarg)) {
				notice("-a takes an app-id without blanks, colons or controls");
				usage(false);
			}
			o->app_id = optarg;
			break;
		case 'T': o->title = optarg; break;
		case 'm': o->maximized = true; break;
		case 'g':
			switch (parse_geometry(optarg, VT_MAX_COLS, VT_MAX_ROWS,
					       &o->cols, &o->rows)) {
			case GEOM_RANGE:
				notice("-g takes 1x1 up to %dx%d", VT_MAX_COLS, VT_MAX_ROWS);
				usage(false);
				break;
			case GEOM_SYNTAX:
				usage(false);
				break;
			}
			break;
		case 'e': /* the rest of the line is the command */
			if (optind == at) { /* in -evim the word goes on after -e */
				notice("-e is a word of its own, the command the words after it");
				usage(false);
			}
			goto done;
		case 'h': usage(true);
		default: usage(false);
		}
	}
done:
	if (optind < argc)
		o->cmd = argv + optind;
}
