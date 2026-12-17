/* config.h - compile-time configuration, edit and rebuild */

static const char *font_spec = "monospace:size=11";
static const char *default_app_id = "mwt";
static const char *default_title = "mwt";
static const char *term_name = "mwt";      /* falls back to xterm-256color
                                             * if no terminfo entry exists */
static const int default_cols = 80;
static const int default_rows = 24;
static const int padding = 2;               /* pixels, logical */
static const int histsize = 1000;           /* scrollback lines */
static const int wheel_lines = 3;
static const double touchpad_step = 10;     /* touchpad travel, in surface pixels, for
                                             * one step of wheel_lines */
static const int drag_scroll_ms = 25;       /* a selection dragged past the top or
                                             * bottom scrolls a row this often; 1
                                             * or more */
static const int resize_delay_ms = 100;     /* while the window is resized with the
                                             * pointer, the grid follows once the
                                             * size rests this long; 0: at once */
static const int double_click_ms = 400;     /* a second click on the cell sooner is a
                                             * double click; a third, a triple */
static const double zoom_step_pt = 1;       /* Ctrl+Shift+PgUp and PgDn: the font this
                                             * many points larger or smaller, */
static const double zoom_min_pt = 4, zoom_max_pt = 96; /* no further than these;
                                             * Ctrl+Shift+Home: the font as started */

/* DECRQCRA lets programs read the screen, as xterm's GetChecksum, so it is off.
 * esctest checks with it: make esctest builds mwt-esctest with it on. */
#ifdef MWT_ALLOW_CHECKSUM
static const bool allow_checksum = true;
#else
static const bool allow_checksum = false;
#endif

static const uint32_t color_fg = 0xd8dbe0;
static const uint32_t color_bg = 0x111c40;
static const uint32_t color_cursor = 0xd8dbe0;
static const uint32_t color_sel_fg = 0xd8dbe0;
static const uint32_t color_sel_bg = 0x354573;

/* Text whose contrast to its background is below this (WCAG ratio, 1 to 21)
 * is drawn in color_fg or color_bg, whichever stands out more: black on a
 * dark green bar of a light theme, white on a pastel blue of a dark one.
 * 1 or less: off. */
static const float min_contrast = 3.0f;

static const uint32_t colors16[16] = {
	0x2e3750, 0xd97e77, 0x97c98c, 0xdbb970, 0x88bbe0, 0xc78fc1, 0x84c9c8, 0xbec1c8,
	0x878fa2, 0xef9a93, 0xb4e1aa, 0xf2d494, 0xa9d4f3, 0xddabd7, 0xa8e1e0, 0xe6e8ec,
};
