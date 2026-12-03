/* rc.h - ~/.config/mwt/mwtrc: colors at startup, over those of config.h, the
 * minimum contrast between text and its background, and what opens a URL */
#ifndef MWT_RC_H
#define MWT_RC_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

struct rc_colors {
	uint32_t fg, bg, cursor, sel_fg, sel_bg; /* 0xrrggbb */
	uint32_t palette[16];                    /* color0 to color15 */
	float min_contrast;                      /* minimumContrast, <= 1: off */
	char launcher[256];                      /* urlLauncher */
};

/* #rgb, #rrggbb or rgb:r/g/b with 1 to 4 hex digits per channel (RC1). */
bool rc_color(const char *s, uint32_t *out);

/* Reads Motif-style resource lines from f and changes what they name in c,
 * which holds the defaults. A line for app_id ("Mwt*name*foreground") wins
 * over a global one ("Mwt*foreground"), later lines over earlier ones. The
 * cursor takes the color of a foreground line unless a cursorColor line is
 * there; without either it keeps config.h's color_cursor. Bad lines
 * are skipped with a message on stderr naming path and line (RC2 to RC6);
 * their count, the first one's number in first, 0 without (RC5). */
int rc_read(FILE *f, const char *path, const char *app_id, struct rc_colors *c, int *first);

/* Checks every line of f as rc_read() does, also those for any app-id, and
 * changes nothing: the count of bad lines, named on stderr, and the first
 * one's number in first; -1 with errno when f cannot be read to its end
 * (RC11). */
int rc_check(FILE *f, const char *path, int *first);

/* mwt -t: checks the mwtrc of rc_path() with rc_check(). On stdout
 * "PATH: ok", "PATH: N bad lines" or that there is none; 0, 1 with bad
 * lines, 125 when it cannot be read (RC12). */
int rc_test(void);

/* WCAG contrast ratio of two 0xrrggbb colors, 1 to 21 (RC7). */
double rc_contrast(uint32_t a, uint32_t b);

/* The color to draw text of color fg in on bg: fg itself, or, if its contrast
 * is below c->min_contrast, the theme's foreground or background, whichever
 * stands out more, and only if that is better than fg. fg == bg is left
 * alone: that hides text on purpose (RC8). */
uint32_t rc_readable(uint32_t fg, uint32_t bg, const struct rc_colors *c);

/* The cursor's color on a cell drawn fg on bg: cursor, or where it hardly
 * stands out from bg, as on a reverse cell with the cursor in the foreground
 * color, fg: the cell reversed, as xterm draws it. "Hardly" is a contrast
 * below 1.5. If fg does not stand out either, whichever of cursor, fg and the
 * theme's foreground and background stands out most (RC9). */
uint32_t rc_cursor(uint32_t cursor, uint32_t fg, uint32_t bg, const struct rc_colors *c);

/* $XDG_CONFIG_HOME/mwt/mwtrc or ~/.config/mwt/mwtrc, into buf; false if
 * neither variable is set or the path does not fit (RC10). */
bool rc_path(char *buf, size_t size);

#endif
