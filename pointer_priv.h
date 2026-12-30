/* pointer_priv.h - where the pointer is and what it holds. For pointer.c and the
 * tests that look inside; every other module has the functions of pointer.h (RULES.md
 * CHECK8) */
#ifndef POINTER_PRIV_H
#define POINTER_PRIV_H

#include "input.h"
#include "pointer.h"

struct pointer {
	struct pointer_callbacks cb;
	struct pointer_config cfg;
	bool over;       /* the window */
	double x, y;     /* the window's pixels */
	int col, row;    /* the cell there */
	bool scrolls;    /* the timer runs */
	struct buttons buttons;
	struct input_axis axis; /* a wl_pointer.frame at a time */
};

#endif
