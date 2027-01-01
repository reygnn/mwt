/* mwt - minimal Wayland terminal
 *
 * One window, one pty, xdg-shell only. This file has the globals, the pty and the
 * event loop, and joins the modules; CLAUDE.md lists them. */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "mwc-size-grid-v1-client-protocol.h"

#include "config.h"
#include "board.h"
#include "buffers.h"
#include "cells.h"
#include "draw.h"
#include "fail.h"
#include "frame.h"
#include "input.h"
#include "keyboard.h"
#include "look.h"
#include "clip.h"
#include "options.h"
#include "paste.h"
#include "pointer.h"
#include "seat.h"
#include "sel.h"
#include "shell.h"
#include "show.h"
#include "term.h"
#include "util.h"
#include "vt.h"
#include "window.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))

static struct {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_shm *shm;
	struct window_globals g; /* the globals the window needs */
	struct wl_data_device_manager *ddm;
	struct zwp_primary_selection_device_manager_v1 *psm;

	/* the event loop */
	bool running;
	bool shell_ended; /* running ended because the shell did, not the window */
	bool failed;      /* running ended because the display is gone, or poll() failed */

	/* timers (timerfds) */
	int repeat_fd; /* repeats the held key */
	int drag_fd;   /* scrolls while a drag is above or below the grid */
	int resize_fd; /* resizes the grid once the window size or a zoom rests */

	/* window */
	struct window *window;
	struct show show;
	int width, height; /* logical */
	int init_cols, init_rows;

	struct cells cells;
	bool cells_new;     /* a zoom changed them, and the program does not know yet */

	/* terminal and shell */
	struct vt *vt;
	struct term term;    /* takes what the shell writes */
	int pty;
	struct child *child;
	struct out *out;     /* output waiting for the pty */

	/* input */
	struct seat *seat;
	struct keyboard *keys;
	struct pointer *ptr;

	/* selection and clipboard */
	struct sel *sel;
	struct board *board;
	struct clip *clip;
} t = { .pty = -1, .repeat_fd = -1, .drag_fd = -1, .resize_fd = -1 };

/* ---- limits ----------------------------------------------------------- */

#define REPLY_BACKLOG_MAX (1024 * 1024) /* replies waiting for the pty */
#define PASTE_MAX_MIB 64                 /* a larger paste is dropped whole */
#define PASTE_MAX ((size_t)PASTE_MAX_MIB << 20)
#define PASTE_TURN_MAX (1024 * 1024)    /* read in one turn of the event loop */
/* a turn of reading the pty ends at the first of these */
#define READ_TURN_MS 16
#define READ_TURN_MAX (1024 * 1024)
/* The pause after a short read in a flood: yes and seq take half the CPU and run 25
 * to 35 % longer. A shorter pause measures the same, as the timer slack is about 50
 * µs. */
#define READ_PAUSE_US 50
/* How often mwt asks for the child without a pidfd. The pty's end is not enough:
 * jobs can keep it open. */
#define CHILD_POLL_MS 250
/* how long the shell may take to end after SIGHUP (CAVEATS.md) */
#define HANGUP_GRACE_MS 2000

/* ---- to the pty, and vt.h's callbacks --------------------------------- */

static void pty_write(const char *s, size_t n)
{
	if (!out_write(t.out, t.pty, s, n))
		notice("%zu bytes to the program dropped: out of memory", n);
}

/* Input by the user also scrolls back to the live screen. */
static void send_input(const char *s, size_t n)
{
	if (vt_view(t.vt)) {
		vt_scroll_view(t.vt, -vt_view(t.vt));
		frame_changed(t.show.frame);
	}
	pty_write(s, n);
}

/* The rest of a paste must not hold up a key that raises a signal (out_drop()). */
static void drop_paste_for_signal(unsigned char c)
{
	if (!shell_signal_drops(t.out, clip_receiving(t.clip), t.pty, c))
		return;
	clip_drop(t.clip);
	out_drop(t.out, t.pty);
}

static void vt_reply(void *ud, const char *s, size_t n)
{
	(void)ud;
	if (!out_reply(t.out, t.pty, s, n, REPLY_BACKLOG_MAX))
		notice("%zu bytes to the program dropped: out of memory", n);
}

static void vt_bell(void *ud)
{
	(void)ud;
	if (!keyboard_focused(t.keys) && draw_shown(t.show.draw) >= 0)
		window_attention(t.window);
}

static void vt_title(void *ud, const char *s)
{
	(void)ud;
	window_title(t.window, s);
}

/* ---- selection -------------------------------------------------------- */

static char *selection_text(void)
{
	char *s = sel_text(t.vt, t.sel);
	if (!s && sel_active(t.sel))
		notice("no memory for the selection");
	return s;
}

/* ---- copy and paste ---------------------------------------------------- */

/* Uses the serial of the key or button that asked for the copy. */
static void copy(enum board_which which)
{
	board_copy(t.board, which, selection_text(), seat_serial(t.seat));
}

/* Selects the scrollback and the screen down to the last row with text; on the
 * alternate screen only the screen. Like a drag, it sets the primary selection. */
static void select_all(void)
{
	if (!sel_all(t.vt, t.sel))
		return;
	frame_changed(t.show.frame);
	copy(BOARD_PRIMARY);
}

static void paste_text(const char *s, size_t n)
{
	bool br = vt_mode(t.vt) & MODE_BRACKETED;
	/* Count what still waits for the program too: pasting again and again into
	 * one that does not read would grow without end. mwt's own selection does
	 * not pass read_paste(), so check its size here. */
	if (out_waiting(t.out) + n > PASTE_MAX) {
		notice("paste dropped: %d MiB would wait for the program", PASTE_MAX_MIB);
		return;
	}
	char *buf = malloc(n + 12);
	if (!buf) {
		notice("paste dropped: out of memory");
		return;
	}
	send_input(buf, paste_filter(s, n, br, buf));
	free(buf);
}

static void paste(enum board_which which)
{
	const char *text;
	switch (board_paste(t.board, which, &text)) {
	case BOARD_NOTHING: break;
	case BOARD_OWN: paste_text(text, strlen(text)); break;
	case BOARD_ASKED: wl_display_flush(t.display); break;
	case BOARD_NO_PIPE: notice("paste dropped: no pipe: %s", strerror(errno)); break;
	}
}

/* A source may never stop writing. So each turn of the event loop reads only a part,
 * and a paste larger than PASTE_MAX is dropped. */
static void read_paste(void)
{
	char *buf;
	size_t len;
	int r = clip_take(t.clip, PASTE_MAX, PASTE_TURN_MAX, &buf, &len);
	if (r == PASTE_MORE)
		return;
	if (r == PASTE_NOMEM) {
		notice("paste dropped: out of memory");
		return;
	}
	if (r == PASTE_TOO_LARGE) {
		notice("paste dropped: larger than %d MiB", PASTE_MAX_MIB);
		return;
	}
	paste_text(buf ? buf : "", len);
	free(buf);
}

/* ---- rendering -------------------------------------------------------- */

static struct look_colors colors(void)
{
	struct look_colors col = { .fg = color_fg, .bg = color_bg, .cursor = color_cursor,
		.sel_fg = color_sel_fg, .sel_bg = color_sel_bg, .min_contrast = min_contrast };
	memcpy(col.palette, colors16, sizeof col.palette);
	return col;
}

/* LOOK15 */
static uint32_t vt_color(void *ud, uint32_t c)
{
	(void)ud;
	return look_told(c, t.show.palette, &t.show.col);
}

static void draw(void)
{
	const struct cells *c = &t.cells;
	const struct draw_in in = { .vt = t.vt, .sel = t.sel, .font = c->font,
		.cw = c->w, .ch = c->h, .ascent = c->ascent, .pad = c->pad,
		.palette = t.show.palette, .col = &t.show.col,
		.focused = keyboard_focused(t.keys) };
	frame_draw(t.show.frame, &in, t.width, t.height);
}

/* ---- sizing ----------------------------------------------------------- */

static void tell_size(void)
{
	const struct winsize ws = cells_winsize(&t.cells, vt_cols(t.vt), vt_rows(t.vt));
	if (t.pty >= 0)
		ioctl(t.pty, TIOCSWINSZ, &ws);
}

static struct pointer_in pointer_in(void *ud)
{
	(void)ud;
	return (struct pointer_in){ .vt = t.vt, .sel = t.sel, .pad = t.cells.pad,
				    .cw = t.cells.w, .ch = t.cells.h,
				    .height = t.height, .mods = keyboard_mods(t.keys) };
}

static void update_grid(void)
{
	int cols, rows;
	cells_grid(&t.cells, t.width, t.height, VT_MAX_COLS, VT_MAX_ROWS, &cols, &rows);
	if (cols != vt_cols(t.vt) || rows != vt_rows(t.vt)) {
		if (!vt_resize(t.vt, cols, rows))
			notice("no memory for %dx%d, staying at %dx%d",
				cols, rows, vt_cols(t.vt), vt_rows(t.vt));
		sel_resized(t.vt, t.sel); /* even if the old grid stays (SEL20) */
		tell_size();
	} else if (t.cells_new) {
		tell_size(); /* the grid is the same, but the cells' pixels are new */
	}
	t.cells_new = false;
	/* Ask for one cell at least, or the compositor could make the window smaller
	 * than the padding. */
	int w, h;
	cells_window(&t.cells, 1, 1, &w, &h);
	window_min_size(t.window, w, h);
	const struct pointer_in in = pointer_in(NULL);
	pointer_resized(t.ptr, &in);
	/* vt_mark_all() is not needed: vt_resize() marks the rows of a new grid, and
	 * a new window size gets a new buffer. So a configure that changes nothing,
	 * as sway sends at each focus change, draws nothing. */
	frame_changed(t.show.frame);
}

/* Zooms by delta steps, or back to the start for 0. The window keeps its size, so the
 * grid changes like in a resize. It has a size by now, as keys come only with the
 * focus.
 *
 * later is for a key's repeat: the grid then changes only once the steps rest for
 * resize_delay_ms, so that the program does not get a size for each step. The first
 * press changes it at once, or the window would show the old grid in the new cells. */
static void zoom(int delta, bool later)
{
	const struct zoom_steps steps = { zoom_step_pt, zoom_min_pt, zoom_max_pt };
	if (!cells_zoom(&t.cells, delta, &steps))
		return;
	window_cells(t.window, t.cells.pad, t.cells.w, t.cells.h);
	draw_cells_new(t.show.draw, t.vt);
	t.cells_new = true; /* the program is told even if the grid stays */
	frame_changed(t.show.frame);
	if (later && resize_delay_ms > 0 && t.resize_fd >= 0) {
		timer_set(t.resize_fd, resize_delay_ms * TIMER_MS, 0);
		return;
	}
	update_grid();
}

/* ---- keyboard --------------------------------------------------------- */

static void view(int delta)
{
	vt_scroll_view(t.vt, delta);
	frame_changed(t.show.frame);
}

static void keyboard_report(void *ud, const char *s, size_t n) { (void)ud; pty_write(s, n); }
static void keyboard_focus(void *ud, bool on)
{
	(void)ud;
	if (on)
		window_attention_given(t.window);
	frame_changed(t.show.frame);
}
static void keyboard_timer(void *ud, int delay_ms, int rate)
{
	(void)ud;
	timer_set(t.repeat_fd, delay_ms * TIMER_MS, rate ? 1000000000 / rate : 0);
}

/* Does what input_key() asks for. A key that raises a signal is a single byte. */
static void keyboard_act(void *ud, const struct key_out *k, bool repeat)
{
	(void)ud;
	switch (k->act) {
	case DO_NONE: break;
	case DO_TOO_LONG: notice("a key's text of 64 bytes or more is not sent"); break;
	case DO_SEND:
		if (k->n == 1)
			drop_paste_for_signal((unsigned char)k->buf[0]);
		send_input(k->buf, k->n);
		break;
	case DO_SELECT_ALL: select_all(); break;
	case DO_COPY: copy(BOARD_CLIPBOARD); break;
	case DO_PASTE: paste(BOARD_CLIPBOARD); break;
	case DO_PASTE_PRIMARY: paste(BOARD_PRIMARY); break;
	case DO_VIEW_PAGE_UP: view(vt_rows(t.vt) - 1); break;
	case DO_VIEW_PAGE_DOWN: view(-(vt_rows(t.vt) - 1)); break;
	case DO_VIEW_TOP: view(vt_history(t.vt)); break;
	case DO_VIEW_BOTTOM: view(-vt_view(t.vt)); break;
	case DO_ZOOM_IN: zoom(1, repeat); break;
	case DO_ZOOM_OUT: zoom(-1, repeat); break;
	case DO_ZOOM_RESET: zoom(0, repeat); break;
	}
}

/* ---- pointer ---------------------------------------------------------- */

static void pointer_report(void *ud, const char *s, size_t n) { (void)ud; pty_write(s, n); }
static void pointer_key(void *ud, const char *s, size_t n) { (void)ud; send_input(s, n); }
static void pointer_changed(void *ud) { (void)ud; frame_changed(t.show.frame); }
static void pointer_copy(void *ud) { (void)ud; copy(BOARD_PRIMARY); }
static void pointer_paste(void *ud) { (void)ud; paste(BOARD_PRIMARY); }
static void pointer_timer(void *ud, bool on)
{
	(void)ud;
	long long every = on ? drag_scroll_ms * TIMER_MS : 0;
	timer_set(t.drag_fd, every, every);
}

/* ---- window.h's callbacks, the registry ------------------------------- */

static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial)
{
	(void)d;
	xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = { wm_ping };

static void window_configured(void *ud, struct size_asked asked, bool resizing)
{
	(void)ud;
	bool first = !frame_configured(t.show.frame);
	frame_configure(t.show.frame);
	/* Take the size as given and leave the strip beside the cells. If mwt chose
	 * another size, sway would send it back as a configure, perhaps with a newer
	 * one in between. */
	asked.first = first;
	asked.cols = t.init_cols;
	asked.rows = t.init_rows;
	window_size(&asked, t.cells.pad, t.cells.w, t.cells.h, &t.width, &t.height); /* UTIL23 */
	/* While the pointer resizes the window, the grid waits until the size rests,
	 * and with it the shell's redraws and the reflow of RESIZE.md 2.4. Until
	 * then the window shows the old grid, cut off or with a strip beside it. */
	if (resizing && !first && resize_delay_ms > 0 && t.resize_fd >= 0) {
		timer_set(t.resize_fd, resize_delay_ms * TIMER_MS, 0);
		return;
	}
	/* If the timer still runs, it will find the grid at this size. */
	update_grid();
}

static void window_closed(void *ud)
{
	(void)ud;
	t.running = false;
}

static void window_frame_done(void *ud)
{
	(void)ud;
	frame_done(t.show.frame);
}

/* mwt needs the versions of libwayland 1.10 (2016), which every compositor since
 * offers: wl_compositor 4, wl_seat 5 for frames and for releasing its devices, and
 * wl_data_device_manager 3 for releasing its device. It binds exactly these, so no
 * code checks a version. Without a data device manager at version 3 there is no
 * clipboard. */
static void reg_global(void *d, struct wl_registry *r, uint32_t name,
		       const char *iface, uint32_t ver)
{
	(void)d;
	if (!strcmp(iface, wl_compositor_interface.name)) {
		if (ver < 4)
			die("wl_compositor version 4 required");
		t.g.compositor = made(wl_registry_bind(r, name, &wl_compositor_interface, 4));
	} else if (!strcmp(iface, wl_shm_interface.name)) {
		t.shm = made(wl_registry_bind(r, name, &wl_shm_interface, 1));
	} else if (!strcmp(iface, xdg_wm_base_interface.name)) {
		t.g.wm_base = made(wl_registry_bind(r, name, &xdg_wm_base_interface, MIN(ver, 5)));
		xdg_wm_base_add_listener(t.g.wm_base, &wm_listener, NULL);
	} else if (!strcmp(iface, wl_seat_interface.name)) {
		seat_global(t.seat, r, name, ver);
	} else if (!strcmp(iface, zxdg_decoration_manager_v1_interface.name)) {
		t.g.decoration = lacking(wl_registry_bind(r, name, &zxdg_decoration_manager_v1_interface, 1),
				     "decoration");
	} else if (!strcmp(iface, wl_data_device_manager_interface.name) && ver >= 3) {
		t.ddm = lacking(wl_registry_bind(r, name, &wl_data_device_manager_interface, 3),
				"clipboard");
		board_managers(t.board, t.ddm, t.psm);
	} else if (!strcmp(iface, zwp_primary_selection_device_manager_v1_interface.name)) {
		t.psm = lacking(wl_registry_bind(r, name,
			&zwp_primary_selection_device_manager_v1_interface, 1), "primary selection");
		board_managers(t.board, t.ddm, t.psm);
	} else if (!strcmp(iface, xdg_activation_v1_interface.name)) {
		t.g.activation = lacking(wl_registry_bind(r, name, &xdg_activation_v1_interface, 1),
				       "activation");
	} else if (!strcmp(iface, mwc_size_grid_manager_v1_interface.name)) {
		t.g.size_grid = lacking(wl_registry_bind(r, name, &mwc_size_grid_manager_v1_interface, 1),
				     "size grid");
	}
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t name)
{
	(void)d; (void)r;
	seat_global_gone(t.seat, name);
}
static const struct wl_registry_listener reg_listener = { reg_global, reg_remove };

/* ---- pty and child ---------------------------------------------------- */

static void spawn(char **argv)
{
	static const char *const dirs[] = { "/etc/terminfo", "/lib/terminfo",
		"/usr/share/terminfo", "/usr/lib/terminfo", NULL };
	const char *term = has_terminfo(term_name, dirs) ? term_name : "xterm-256color";
	if (term != term_name)
		notice("no terminfo for '%s', using %s (run 'tic -x mwt.info')", term_name, term);
	const struct winsize ws = cells_winsize(&t.cells, vt_cols(t.vt), vt_rows(t.vt));
	if (!child_spawn(t.child, &t.pty, argv, term, ws.ws_col, ws.ws_row, ws.ws_xpixel, ws.ws_ypixel))
		die_errno("cannot start the shell");
}

static void term_picture(void *ud)
{
	(void)ud;
	draw();
	wl_display_flush(t.display);
}

static char read_buf[65536];
/* It may hold the rest of a read (SHELL24). That rest is lost if the shell ends,
 * like what is still in the pty. */
static struct shell_turn turn = {
	.buf = read_buf, .cap = sizeof read_buf, .max = READ_TURN_MAX,
	.ms = READ_TURN_MS, .pause_us = READ_PAUSE_US,
	.stop_fd = -1, /* no display yet; 0 would be stdin */
	.got = term_write, .ud = &t.term
};

/* Short lines scroll at each one, and a megabyte of them takes long. Without the
 * time limit a flood would leave a few frames a second, and Ctrl+C would wait. */
static void read_pty(void)
{
	turn.stop_fd = wl_display_get_fd(t.display);
	bool gone = false;
	size_t total = shell_read(t.pty, &turn, &gone);
	if (gone) {
		t.running = false;
		t.shell_ended = true;
	}
	if (total)
		term_written(&t.term);
}

/* ---- main ------------------------------------------------------------- */

/* Sets the locale, and resets the signals that mwt inherited, for mwt and the shell. */
static void start_process(void)
{
	if (!utf8_locale())
		die("no UTF-8 locale, and C.UTF-8 cannot be set");
	signal(SIGPIPE, SIG_IGN);
	/* If SIGCHLD stayed ignored, the kernel would reap the shell, and without a
	 * pidfd mwt would see its end only once jobs close the pty. */
	signal(SIGCHLD, SIG_DFL);
	/* With SIGTERM blocked, a logout's SIGTERM would never arrive. Ignored
	 * signals stay ignored (nohup). */
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
}

static void start_terminal(const char *font)
{
	if (!cells_open(&t.cells, font, padding))
		die("cannot load font");
	int init_w, init_h;
	cells_window(&t.cells, t.init_cols, t.init_rows, &init_w, &init_h);
	if (!buffers_fit(init_w, init_h)) {
		notice("-g %dx%d with this font needs a buffer over 2 GiB",
			t.init_cols, t.init_rows);
		exit(EXIT_MWT);
	}

	struct vt_callbacks cb = { .write = vt_reply, .title = vt_title, .color = vt_color,
				   .bell = vt_bell, .renumber = term_renumber,
				   .moved = term_moved, .ud = &t.term };
	t.vt = vt_new(t.init_cols, t.init_rows, histsize, &cb);
	if (!t.vt)
		die("out of memory");
	vt_allow_checksum(t.vt, allow_checksum);
	vt_set_sync_stop(t.vt, true); /* VT46 */
	vt_set_work_stop(t.vt, true); /* VT50 */
	const struct window_callbacks wcb = { .configure = window_configured, .close = window_closed,
					      .frame_done = window_frame_done };
	t.window = window_new(&wcb, &t.g);
	const struct look_colors col = colors();
	bool shown = t.window && show_open(&t.show, t.window, t.vt, &col);
	t.clip = clip_new();
	t.board = t.clip ? board_new(t.clip) : NULL;
	const struct pointer_callbacks pcb = { .report = pointer_report, .key = pointer_key,
		.changed = pointer_changed, .copy = pointer_copy, .paste = pointer_paste,
		.timer = pointer_timer };
	const struct pointer_config pcfg = { .wheel_lines = wheel_lines, .touchpad_step = touchpad_step,
		.double_ms = (uint32_t)double_click_ms };
	t.ptr = pointer_new(&pcb, &pcfg);
	t.sel = sel_new();
	t.out = out_new();
	t.child = child_new();
	if (!shown || !t.clip || !t.board || !t.ptr || !t.sel || !t.out || !t.child)
		die("out of memory");
	t.term = (struct term){ .vt = t.vt, .sel = t.sel, .draw = t.show.draw, .frame = t.show.frame,
				.picture = term_picture };
}

static void start_input(void)
{
	struct xkb_context *xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!xkb) /* the compose table and every keymap need it */
		die("cannot create an xkb context");
	const struct keyboard_callbacks cb = { .key = keyboard_act, .focus = keyboard_focus,
		.report = keyboard_report, .timer = keyboard_timer };
	t.keys = keyboard_new(&cb, t.vt, xkb);
	t.seat = t.keys ? seat_new(t.keys, t.ptr, t.board, pointer_in, NULL) : NULL;
	if (!t.seat)
		die("out of memory");
	t.repeat_fd = timer_new();
	t.drag_fd = timer_new();
	t.resize_fd = timer_new();
}

static void connect_display(void)
{
	t.display = wl_display_connect(NULL);
	if (!t.display)
		die_errno("cannot connect to Wayland display");
	t.registry = made(wl_display_get_registry(t.display));
	wl_registry_add_listener(t.registry, &reg_listener, NULL);
	if (wl_display_roundtrip(t.display) < 0)
		die_errno("the Wayland display is gone");
	if (!t.g.compositor || !t.shm || !t.g.wm_base)
		die("compositor lacks wl_compositor, wl_shm or xdg_wm_base");
	buffers_shm(t.show.bufs, t.shm);
	seat_cursor(t.seat, t.g.compositor, t.shm);
}

static void open_window(const struct options *o)
{
	struct window_ask ask = { .app_id = o->app_id, .title = o->title, .maximized = o->maximized,
				  .pad = t.cells.pad, .cw = t.cells.w, .ch = t.cells.h };
	cells_window(&t.cells, 1, 1, &ask.min_w, &ask.min_h);
	/* set before the roundtrip, which may bring a close */
	t.running = true;
	window_open(t.window, &ask);
	/* Without a display the command must not start: it would be hung up at once
	 * (MWT6). */
	if (wl_display_roundtrip(t.display) < 0)
		die_errno("the Wayland display is gone");
}

/* places in the poll() array */
enum {
	FD_DISPLAY,
	FD_PTY,
	FD_REPEAT,
	FD_CHILD,
	FD_DRAG,
	FD_RESIZE,
	FD_SYNC,
	FD_CLIP, /* the first of up to CLIP_FDS_MAX for the clipboard */
	FDS_MAX = FD_CLIP + CLIP_FDS_MAX
};

/* Sets the title last and sends all requests. Returns whether some still wait for
 * the compositor to read. Prepares a read of the display, for read_display() or
 * wl_display_cancel_read(). */
static bool flush_display(void)
{
	while (wl_display_prepare_read(t.display) != 0)
		wl_display_dispatch_pending(t.display);
	bool wl_out = wl_display_flush(t.display) < 0 && errno == EAGAIN;
	if (!wl_out && window_send_title(t.window))
		wl_out = wl_display_flush(t.display) < 0 && errno == EAGAIN;
	return wl_out;
}

static int poll_fds(struct pollfd fds[FDS_MAX], bool wl_out)
{
	fds[FD_DISPLAY] = (struct pollfd){ wl_display_get_fd(t.display),
					   POLLIN | (wl_out ? POLLOUT : 0), 0 };
	fds[FD_PTY] = (struct pollfd){ t.pty, POLLIN | (out_waiting(t.out) ? POLLOUT : 0), 0 };
	fds[FD_REPEAT] = (struct pollfd){ t.repeat_fd, POLLIN, 0 };
	fds[FD_CHILD] = (struct pollfd){ child_fd(t.child), POLLIN, 0 };
	fds[FD_DRAG] = (struct pollfd){ t.drag_fd, POLLIN, 0 };
	fds[FD_RESIZE] = (struct pollfd){ t.resize_fd, POLLIN, 0 };
	fds[FD_SYNC] = (struct pollfd){ t.show.sync_fd, POLLIN, 0 };
	return FD_CLIP + clip_fds(t.clip, fds + FD_CLIP);
}

static bool read_display(short revents)
{
	if (revents & POLLIN)
		wl_display_read_events(t.display);
	else
		wl_display_cancel_read(t.display);
	/* Dispatch first: a compositor sends wl_display.error and hangs up, and only
	 * a dispatch reads and reports that error. */
	if (wl_display_dispatch_pending(t.display) < 0 ||
	    (revents & (POLLERR | POLLHUP))) {
		/* This is a failure, not a closed window (MWT5). libwayland before
		 * 1.23 reads 4 KiB at a time, so read the rest to find the error.
		 * That cannot block once the other end is gone. */
		if (!wl_display_get_error(t.display) &&
		    (revents & (POLLERR | POLLHUP)))
			for (int i = 0; i < 1000 && wl_display_dispatch(t.display) >= 0; i++)
				;
		int e = wl_display_get_error(t.display);
		notice("the Wayland display is gone%s%s", e ? ": " : "",
			e ? strerror(e) : "");
		t.failed = true;
		return false;
	}
	return true;
}

static void handle_fds(const struct pollfd *fds, int nfds)
{
	if ((fds[FD_PTY].revents & (POLLIN | POLLHUP | POLLERR)) || shell_left(&turn))
		read_pty();
	if (fds[FD_PTY].revents & POLLOUT)
		out_flush(t.out, t.pty);
	if (fds[FD_REPEAT].revents & POLLIN)
		keyboard_tick(t.keys, timer_ticks(t.repeat_fd));
	if (fds[FD_CLIP].revents & (POLLIN | POLLHUP | POLLERR))
		read_paste();
	if (fds[FD_CHILD].revents & POLLIN) {
		t.running = false; /* jobs may keep the pty open */
		t.shell_ended = true;
	}
	if ((fds[FD_DRAG].revents & POLLIN) && timer_ticks(t.drag_fd)) {
		const struct pointer_in in = pointer_in(NULL);
		pointer_tick(t.ptr, &in); /* one row, also after missed ticks */
	}
	if ((fds[FD_RESIZE].revents & POLLIN) && timer_ticks(t.resize_fd))
		update_grid();
	if (fds[FD_SYNC].revents & POLLIN)
		show_time_up(&t.show);
	/* Try all: the transfers may have changed since the poll. */
	for (int i = FD_CLIP + 1; i < nfds; i++)
		if (fds[i].revents) {
			clip_send_more(t.clip);
			break;
		}
}

static void loop(void)
{
	while (t.running) {
		/* SHELL24 */
		if (!shell_left(&turn) && frame_due(t.show.frame))
			draw();
		struct pollfd fds[FDS_MAX] = { 0 };
		int nfds = poll_fds(fds, flush_display());
		/* Without a pidfd only the pty's end shows that the shell ended, and
		 * jobs can keep the pty open, so ask for the child regularly. */
		int wait = shell_left(&turn) ? 0 : child_fd(t.child) >= 0 ? -1 : CHILD_POLL_MS;
		if (poll(fds, nfds, wait) < 0) {
			wl_display_cancel_read(t.display);
			/* A signal handler interrupts poll() even with SA_RESTART;
			 * make profile's sampler has one. */
			if (errno == EINTR)
				continue;
			notice("poll: %s", strerror(errno));
			t.failed = true;
			break;
		}
		if (child_fd(t.child) < 0 && child_gone(t.child)) {
			t.running = false;
			t.shell_ended = true;
		}
		if (!read_display(fds[FD_DISPLAY].revents))
			break;
		/* Draw before reading the pty: a turn of reading takes up to
		 * READ_TURN_MS, and in a flood each frame would come that much later
		 * (FRAME4). */
		if (!shell_left(&turn) && frame_due_done(t.show.frame)) {
			draw();
			wl_display_flush(t.display); /* or the frame waits for the turn too */
		}
		handle_fds(fds, nfds);
	}
}

int main(int argc, char **argv)
{
	if (!stdio_fill()) /* before anything is opened or printed (UTIL10) */
		die_errno("cannot open /dev/null");
	start_token_drop(); /* before the shell starts */
	struct options o = { .app_id = default_app_id, .title = default_title, .font = font_spec,
			     .cols = default_cols, .rows = default_rows };
	options_parse(&o, argc, argv);
	t.init_cols = o.cols;
	t.init_rows = o.rows;

	start_process();
	start_terminal(o.font);
	start_input();
	connect_display();
	open_window(&o);
	if (t.running) /* MWT6 */
		spawn(o.cmd);
	loop();

	clip_free(t.clip);
	wl_registry_destroy(t.registry);
	wl_display_disconnect(t.display); /* the window disappears first */
	/* The pty's end can come before the pidfd's. Reap a shell that is about to
	 * end, or it would count as hung up. */
	if (t.shell_ended)
		child_wait(t.child, HANGUP_GRACE_MS);
	child_hangup(t.child, &t.pty, HANGUP_GRACE_MS);
	return t.failed ? EXIT_MWT : child_exit_code(t.child);
}
