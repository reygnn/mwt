/* mwt - minimal Wayland terminal
 *
 * One window, one pty, xdg-shell only. Server-side decorations via
 * xdg-decoration, clipboard via wl_data_device, primary selection via
 * primary-selection-unstable-v1. Rendering into wl_shm buffers, only the
 * rows that changed are redrawn. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <locale.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include "xdg-shell-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "mwc-size-grid-v1-client-protocol.h"

#include "config.h"
#include "version.h"
#include "box.h"
#include "look.h"
#include "font.h"
#include "input.h"
#include "paste.h"
#include "sel.h"
#include "shell.h"
#include "util.h"
#include "vt.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define LEN(a) (sizeof(a) / sizeof((a)[0]))

/* a mouse pointer image on a surface of its own */
struct pcursor {
	struct wl_cursor_image *image;
	struct wl_surface *surface;
	int hx, hy; /* hotspot */
};

/* A picture's memory: w x h pixels in a pool, which a scroll moves it on in */
struct draw_buf {
	uint32_t *pool_data;
	int pool_h;               /* pixel rows */
	uint32_t *data;           /* the picture, w x h, in the pool */
	int w, h;
	size_t size;
};

/* What the compositor has of a picture, draw.bufs[] at the same index */
struct buffer {
	struct wl_buffer *wb;
	struct wl_shm_pool *pool; /* wb is from it, and the one after each scroll */
	bool busy;
};
/* The pictures the window's pool has room for, and its memory once a screen of
 * text has scrolled by: a scroll moves the picture on in it and copies only at
 * its end. With 2 that is one copy a screen; 3 to 8 measured the same. */
#define POOL_PICTURES 2

/* What a picture is drawn from */
struct draw_in {
	struct vt *vt;
	const struct sel *sel;
	struct font *font;
	int cw, ch, ascent, pad;
	const uint32_t *palette; /* 256 */
	const struct look_colors *col;
	bool focused;
};

/* Each way a frame comes to its picture: a build with -DMWT_CHECK_REDRAW says
 * each as it takes it (draw_callbacks.way). The check of each frame against a
 * full redraw (draw_check()) says nothing of a way no scene took; with these
 * a test asks for every one. */
enum way {
	WAY_FULL,        /* all of it drawn anew */
	WAY_CATCH_UP,    /* the rows that differ copied from the buffer shown */
	WAY_LAG,         /* what a scroll moved in the buffer shown moved here too */
	WAY_SCROLL,      /* the picture started further on in its pool */
	WAY_SCROLL_COPY, /* and at the pool's end copied to its start */
	WAY_REGION,      /* the rows of a region copied */
	WAY_WHOLE,       /* the whole picture moved for a block with rows outside it */
	WAY_ANEW,        /* a block that moved, each of its rows marked: drawn anew */
	WAY_TOO_TALL,    /* a block in a grid taller than the buffer: drawn anew */
	WAY_SAME,        /* a block moved in the buffer shown last */
	WAY_SHOWN,       /* a row marked that the picture has as it is */
	WAY_NONE,        /* nothing new: no commit */
	WAY_SEL_ENDS,    /* a move ended the selection: the rows it went to marked */
	WAY_COUNT
};

struct draw_callbacks {
	/* w x h pixels of the picture at x,y are new; as a frame is drawn */
	void (*damage)(void *ud, int x, int y, int w, int h);
	/* Before a scroll moves b on in its pool: what shows it is to start at
	 * pixel row off of the pool. False where it cannot: b stays where it is,
	 * and its rows are copied. */
	bool (*scroll)(void *ud, const struct draw_buf *b, int off);
	/* a way taken; called only in a build with -DMWT_CHECK_REDRAW */
	void (*way)(void *ud, enum way w);
	void *ud;
};

#ifdef MWT_CHECK_REDRAW
#define way(d, w) ((d)->cb.way((d)->cb.ud, w))
#else
#define way(d, w) ((void)0)
#endif

/* The selection's lines as a frame draws it, from draw_begin() */
struct draw_span {
	int64_t ba, ea;
	int bc, ec;
};

/* What the drawing keeps from frame to frame */
struct draw {
	struct draw_callbacks cb;
	struct draw_buf bufs[2];
	uint8_t *differ;   /* per pixel row: may differ between the two buffers */
	int differ_h;
	/* the other buffer's pixel rows lag_y0 to lag_y1 (not included) are to move
	 * up by lag_px before differ holds for them: what a scroll moved in the last */
	int lag_y0, lag_y1, lag_px;
	bool grid_new;     /* a new grid not yet drawn whole */
	int last_cx, last_cy; /* the cursor as drawn last */
	bool last_shown;
	/* the rows of the picture shown (row_shown()); next_marks and next_ok
	 * the marks of rows as they are now, while a frame is drawn */
	struct pic_row *pic;
	struct cell *pic_mem;
	struct row_marks *next_marks;
	bool *next_ok;
	int pic_cols, pic_rows;
};

/* a clipboard transfer to one reader, fed from the event loop */
struct xfer {
	int fd;
	char *data;
	size_t len, off;
};
#define MAX_XFERS 16


static struct {
	/* globals */
	struct wl_display *display;
	struct wl_compositor *compositor;
	struct wl_shm *shm;
	struct xdg_wm_base *wm_base;
	struct wl_seat *seat;
	uint32_t seat_name;        /* its registry name, for global_remove */
	struct wl_keyboard *keyboard;
	struct wl_pointer *pointer;
	struct zxdg_decoration_manager_v1 *deco_mgr;
	struct mwc_size_grid_manager_v1 *grid_mgr; /* mwc's own, NULL elsewhere */
	struct mwc_size_grid_v1 *grid;             /* the window's cells, told to it */
	struct wl_data_device_manager *ddm;
	struct wl_data_device *ddev;
	struct zwp_primary_selection_device_manager_v1 *psm;
	struct zwp_primary_selection_device_v1 *pdev;
	bool ddev_asked, pdev_asked; /* of this seat (MWT1) */
	struct xdg_activation_v1 *activation;
	bool bell_asked; /* BEL since the focus went: once is enough */

	/* window */
	struct wl_surface *surface;
	struct xdg_surface *xsurface;
	struct xdg_toplevel *toplevel;
	struct zxdg_toplevel_decoration_v1 *deco;
	struct wl_callback *frame_cb;
	struct draw draw;
	struct buffer bufs[2];
	struct draw_buf *last; /* of draw.bufs: the one shown */
	int width, height; /* logical */
	int cfg_w, cfg_h;
	bool cfg_resizing; /* the configure's: resized with the pointer */
	bool cells_new;    /* a zoom's cells, not yet told to the program */
	bool configured, focused, running, need_redraw;
	bool shell_ended; /* the loop ended for the shell, not for the window */
	bool failed;      /* it ended for mwt: the display lost, poll failing */
	bool acked;        /* a configure acked and not yet committed */
	int bounds_w, bounds_h; /* configure_bounds: the most the first size may be */
	int min_w, min_h;  /* the last min size sent */
	char title[VT_OSC_MAX]; /* the last one the program set, to send once a turn */
	bool title_new;
	int init_cols, init_rows;

	/* font and grid, in buffer pixels */
	struct font *font;
	const char *font_spec;   /* its pattern, for a zoom */
	double font_pt, font_pt0; /* its size, and the one mwt started with */
	int cw, ch, ascent, pad;
	uint32_t palette[256]; /* 0 to 15 from col, the rest fixed */
	struct look_colors col; /* config.h */

	/* terminal */
	struct vt *vt;
	int pty;
	struct child child; /* a pidfd: the shell can end while jobs keep the pty open */
	struct out out;     /* what waits for the pty */

	/* keyboard */
	struct xkb_context *xkb;
	struct xkb_keymap *keymap;
	struct xkb_state *xkb_state;
	struct xkb_compose_state *compose;
	struct wl_registry *registry;
	int repeat_fd, repeat_rate, repeat_delay;
	xkb_keycode_t repeat_key;
	uint32_t serial;

	/* pointer */
	int drag_fd;  /* timerfd: a drag past the top or bottom scrolls on */
	int resize_fd; /* timerfd: the grid follows a window resized with the pointer, or a zoom key held */
	bool drag_on; /* it is set */
	struct wl_cursor_theme *cursor_theme; /* kept: the cursor's buffer is its */
	struct pcursor text;
	bool cursor_retry;        /* the last load failed: try again on the next enter */
	double px, py;
	int mcol, mrow;
	struct buttons buttons;
	struct input_axis axis; /* the wheel and touchpad, a wl_pointer.frame at a time */
	struct clicks clicks;

	struct sel sel;
	char *clip_text, *prim_text;
	struct wl_data_source *clip_src;
	struct zwp_primary_selection_source_v1 *prim_src;
	struct wl_data_offer *clip_offer, *dnd_offer;
	struct zwp_primary_selection_offer_v1 *prim_offer;
	int paste_fd;
	char *paste_buf;
	size_t paste_len, paste_cap;
	struct xfer xfers[MAX_XFERS];
	int nxfers;

	struct wl_surface *ptr_surface; /* the surface the pointer is on */

} t = { .pty = -1, .repeat_fd = -1, .drag_fd = -1, .resize_fd = -1, .paste_fd = -1, .child = { .fd = -1, .status = -1 } };

static void ptr_let_go(struct wl_pointer *p, uint32_t serial);
static void pointer_cell(int *col, int *row);

/* What mwt refuses or drops of what the user did, on stderr */
static void notice(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	fputs("mwt: ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

/* mwt's own failure, as with env and timeout: 126 and 127 say the command did
 * not start, any other code is the command's */
#define EXIT_MWT 125

static void die(const char *msg)
{
	fprintf(stderr, "mwt: %s\n", msg);
	exit(EXIT_MWT);
}

/* die, with what errno says */
static void die_errno(const char *msg)
{
	fprintf(stderr, "mwt: %s: %s\n", msg, strerror(errno));
	exit(EXIT_MWT);
}

/* An object libwayland makes for a request, NULL when it has no memory for
 * it: at the start, where there is nothing to go on with. */
static void *made(void *proxy)
{
	if (!proxy)
		die("out of memory");
	return proxy;
}

/* The same for one mwt runs without: what hangs on it is not there, and
 * stderr says what. tests/failproxy.c makes them fail. */
static void *lacking(void *proxy, const char *what)
{
	if (!proxy)
		fprintf(stderr, "mwt: no %s: out of memory\n", what);
	return proxy;
}

/* ---- pty output ------------------------------------------------------- */

#define REPLY_BACKLOG_MAX (1024 * 1024) /* replies waiting for the pty */
/* Repeats a stalled event loop owes are sent at once, at most this many: a
 * held key after a long stall should not flood the program. */
#define REPEAT_BURST_MAX 32u
#define PASTE_MAX_MIB 64                 /* a larger paste is dropped whole */
#define PASTE_MAX ((size_t)PASTE_MAX_MIB << 20)
#define PASTE_TURN_MAX (1024 * 1024)    /* read in one turn of the event loop */
/* pty output in one turn: this long or this much, whichever first (read_pty) */
#define READ_TURN_MS 16
#define READ_TURN_MAX (1024 * 1024)
/* The pause after a short read in a flood (shell_read): yes and seq take half
 * the CPU and end 25 to 35 % later. Shorter measures the same, as the timer
 * slack sleeps about 50 µs anyway. */
#define READ_PAUSE_US 50
/* Without a pidfd the child is asked for this often; the shell's end is seen
 * through the pty's too, but jobs can keep that open. */
#define CHILD_POLL_MS 250
/* the shell's time to end after SIGHUP when the window closes (CAVEATS.md) */
#define HANGUP_GRACE_MS 2000
/* key repeat until the compositor says (wl_keyboard.repeat_info) */
#define REPEAT_RATE_DEFAULT 25  /* per second */
#define REPEAT_DELAY_DEFAULT 600 /* ms */

/* The raw paste is done with: up to PASTE_MAX, it is not kept for the next. */
static void paste_free(void)
{
	free(t.paste_buf);
	t.paste_buf = NULL;
	t.paste_len = t.paste_cap = 0;
}

static void pty_write(const char *s, size_t n)
{
	if (!out_write(&t.out, t.pty, s, n))
		fprintf(stderr, "mwt: %zu bytes to the program dropped: out of memory\n", n);
}

static void pty_puts(const char *s)
{
	pty_write(s, strlen(s));
}

/* user input: snap the view back to the live screen */
static void send_input(const char *s, size_t n)
{
	if (t.vt->view) {
		vt_scroll_view(t.vt, -t.vt->view);
		t.need_redraw = true;
	}
	pty_write(s, n);
}

/* A key that raises a signal must not wait behind a paste the program does not
 * read: the rest of the paste goes first (out_drop). */
static void drop_paste_for_signal(unsigned char c)
{
	if (!shell_signal_drops(&t.out, t.paste_fd >= 0, t.pty, c))
		return;
	if (t.paste_fd >= 0) {
		close(t.paste_fd);
		t.paste_fd = -1;
		paste_free();
	}
	out_drop(&t.out, t.pty);
}

static void vt_reply(void *ud, const char *s, size_t n)
{
	(void)ud;
	if (!out_reply(&t.out, t.pty, s, n, REPLY_BACKLOG_MAX))
		fprintf(stderr, "mwt: %zu bytes to the program dropped: out of memory\n", n);
}

/* A token without a serial: sway marks the window urgent rather than focus
 * it; mwc marks its desktop if that is not the one shown (CAVEATS.md). */
static void bell_token_done(void *d, struct xdg_activation_token_v1 *tok, const char *token)
{
	(void)d;
	xdg_activation_v1_activate(t.activation, token, t.surface);
	xdg_activation_token_v1_destroy(tok);
}
static const struct xdg_activation_token_v1_listener bell_token_listener = { bell_token_done };

/* BEL asks for attention while the window has no focus, once until it gets it
 * back: a program ringing in a loop sends no more. Not before the window shows:
 * compositors take a token then as where to start it (sway: the workspace
 * focused now). tests/bell.py does not cover this: a BEL that early is a
 * race. */
static void vt_bell(void *ud)
{
	(void)ud;
	if (t.focused || t.bell_asked || !t.activation || !t.last)
		return;
	struct xdg_activation_token_v1 *tok = xdg_activation_v1_get_activation_token(t.activation);
	if (!tok) /* out of memory: the next BEL asks */
		return;
	t.bell_asked = true;
	xdg_activation_token_v1_add_listener(tok, &bell_token_listener, NULL);
	xdg_activation_token_v1_set_surface(tok, t.surface);
	xdg_activation_token_v1_commit(tok);
}

static void sel_clear(void);

/* A region from the first row scrolled into the history: what is below it
 * keeps its place on the screen, and so must the selection and the click
 * that may become a double click on it. Without, the
 * selection slipped onto the line above while its pixels stayed. */
static void vt_renumber(void *ud, int64_t from, int64_t n)
{
	(void)ud;
	/* new lines came in between its lines: not what was selected (SEL19) */
	if (sel_renumber(&t.sel, from, n))
		sel_clear();
	sel_renumber_line(&t.clicks.abs, from, n);
}

/* Rows scrolled in place: a selection there goes with its text and loses the
 * lines that went; it ends where it lies across the rows' first or last
 * (SEL19). The VT core tells the move once the rows have turned and their
 * marks with them (shift_rows()), so one that ends marks its lines where they
 * were, and where those that stayed went: draw_shift() moves their pixels
 * there. */
static void vt_moved(void *ud, int64_t lo, int64_t hi, int64_t n)
{
	(void)ud;
	sel_clicks_moved(&t.clicks, lo, hi, n); /* a double click is on the same text (SEL11) */
	sel_mark(t.vt, &t.sel);
	int64_t a = MIN(t.sel.aa, t.sel.ea), b = MAX(t.sel.aa, t.sel.ea);
	bool was = t.sel.active;
	if (sel_moved(&t.sel, t.vt, lo, hi, n) == SEL_ENDS) {
		int64_t from = n > 0 ? lo + n : lo, to = n > 0 ? hi : hi + n;
		if (was && MAX(a, from) <= MIN(b, to)) {
			sel_mark_lines(t.vt, MAX(a, from) - n, MIN(b, to) - n);
			way(&t.draw, WAY_SEL_ENDS);
		}
		sel_clear();
	} else {
		sel_mark(t.vt, &t.sel);
	}
}

/* Only noted: a program may set thousands in one read, and each would be a
 * request; the event loop sends the last one once a turn (send_title). */
static void vt_title(void *ud, const char *s)
{
	(void)ud;
	snprintf(t.title, sizeof t.title, "%s", s);
	t.title_new = true;
}

/* true when it sent one. Called only once the compositor has read all mwt sent
 * before: a compositor that falls behind would otherwise get one more each turn,
 * and libwayland before 1.23 ends the connection when its buffer is full. */
static bool send_title(void)
{
	bool sent = t.title_new && t.toplevel;
	if (sent)
		xdg_toplevel_set_title(t.toplevel, t.title);
	t.title_new = false;
	return sent;
}

/* ---- selection -------------------------------------------------------- */

static char *selection_text(void)
{
	char *s = sel_text(t.vt, &t.sel);
	if (!s && t.sel.active)
		fputs("mwt: no memory for the selection\n", stderr);
	return s;
}

static void sel_clear(void)
{
	if (t.sel.active || t.sel.dragging) {
		sel_mark(t.vt, &t.sel);
		t.sel.active = t.sel.dragging = false;
		t.need_redraw = true;
	}
}

/* ---- clipboard and primary selection ---------------------------------- */

/* slots stay in age order, oldest first */
static void xfer_drop(int i)
{
	close(t.xfers[i].fd);
	free(t.xfers[i].data);
	t.nxfers--;
	memmove(&t.xfers[i], &t.xfers[i + 1], (t.nxfers - i) * sizeof t.xfers[0]);
}

/* write what the pipe takes now; false once the transfer is over */
static bool xfer_step(struct xfer *x)
{
	while (x->off < x->len) {
		ssize_t n = write(x->fd, x->data + x->off, x->len - x->off);
		/* The descriptor is the reader's, made O_NONBLOCK here: a pipe
		 * then never waits, and no signal interrupts it. That it is a
		 * pipe, mwt cannot know. */
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			return errno == EAGAIN; /* EPIPE: the reader went away */
		x->off += n;
	}
	return false;
}

static void xfers_run(void)
{
	for (int i = t.nxfers - 1; i >= 0; i--)
		if (!xfer_step(&t.xfers[i]))
			xfer_drop(i);
}

/*
 * Never write to a reader's pipe blocking: a reader that stops reading would
 * stop mwt with it. Each reader gets its own copy, so a new selection does not
 * change a transfer under way, and the rest goes out from the event loop. When
 * all slots hang on readers that do not read, the oldest is cut off.
 */
static void send_text(const char *text, int fd)
{
	char *data = strdup(text ? text : ""); /* every type mwt offers is UTF-8 */
	if (!data || fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK) < 0) {
		free(data);
		close(fd);
		return;
	}
	if (t.nxfers == MAX_XFERS)
		xfer_drop(0);
	struct xfer *x = &t.xfers[t.nxfers++];
	*x = (struct xfer){ fd, data, strlen(data), 0 };
	if (!xfer_step(x))
		xfer_drop(t.nxfers - 1);
}

/* an offer's rank before any of its types is known, and of a type not in mimes */
#define MIME_NONE MIME_COUNT

static void ds_target(void *d, struct wl_data_source *s, const char *m) { (void)d; (void)s; (void)m; }
static void ds_send(void *d, struct wl_data_source *s, const char *m, int fd)
{
	(void)d; (void)s; (void)m;
	send_text(t.clip_text, fd);
}
static void ds_cancelled(void *d, struct wl_data_source *s)
{
	(void)d;
	if (s == t.clip_src)
		t.clip_src = NULL;
	wl_data_source_destroy(s);
}
static void ds_noop(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void ds_action(void *d, struct wl_data_source *s, uint32_t a) { (void)d; (void)s; (void)a; }
static const struct wl_data_source_listener ds_listener = {
	ds_target, ds_send, ds_cancelled, ds_noop, ds_noop, ds_action,
};

static void ps_send(void *d, struct zwp_primary_selection_source_v1 *s, const char *m, int fd)
{
	(void)d; (void)s; (void)m;
	send_text(t.prim_text, fd);
}
static void ps_cancelled(void *d, struct zwp_primary_selection_source_v1 *s)
{
	(void)d;
	if (s == t.prim_src)
		t.prim_src = NULL;
	zwp_primary_selection_source_v1_destroy(s);
}
static const struct zwp_primary_selection_source_v1_listener ps_listener = {
	ps_send, ps_cancelled,
};

static void copy_clipboard(void)
{
	char *s = selection_text();
	if (!s || !*s || !t.ddev) {
		free(s);
		return;
	}
	free(t.clip_text);
	t.clip_text = s;
	/* The new source first: out of memory the old one stays, and as it sends
	 * clip_text, the clipboard has the new text all the same. */
	struct wl_data_source *src = wl_data_device_manager_create_data_source(t.ddm);
	if (!src)
		return;
	if (t.clip_src)
		wl_data_source_destroy(t.clip_src);
	t.clip_src = src;
	for (size_t i = 0; i < LEN(mimes); i++)
		wl_data_source_offer(t.clip_src, mimes[i]);
	wl_data_source_add_listener(t.clip_src, &ds_listener, NULL);
	wl_data_device_set_selection(t.ddev, t.clip_src, t.serial);
}

static void copy_primary(void)
{
	char *s = selection_text();
	if (!s || !*s || !t.pdev) {
		free(s);
		return;
	}
	free(t.prim_text);
	t.prim_text = s;
	/* as copy_clipboard: the old source stays when there is no new one */
	struct zwp_primary_selection_source_v1 *src =
		zwp_primary_selection_device_manager_v1_create_source(t.psm);
	if (!src)
		return;
	if (t.prim_src)
		zwp_primary_selection_source_v1_destroy(t.prim_src);
	t.prim_src = src;
	for (size_t i = 0; i < LEN(mimes); i++)
		zwp_primary_selection_source_v1_offer(t.prim_src, mimes[i]);
	zwp_primary_selection_source_v1_add_listener(t.prim_src, &ps_listener, NULL);
	zwp_primary_selection_device_v1_set_selection(t.pdev, t.prim_src, t.serial);
}

/* Everything down to the last row with text: the scrollback and the screen, on
 * the alternate screen only that. Goes to the primary selection like a drag. */
static void select_all(void)
{
	struct sel old = t.sel;
	if (!sel_all(t.vt, &t.sel))
		return;
	sel_mark(t.vt, &old);
	sel_mark(t.vt, &t.sel);
	t.need_redraw = true;
	copy_primary();
}

static void paste_text(const char *s, size_t n)
{
	bool br = t.vt->mode & MODE_BRACKETED;
	/* Counted as UTF-8, where a byte that was none takes two, and with what
	 * still waits for the program: pasting again into one that does not read
	 * would grow without end. mwt's own selection comes here without passing
	 * read_paste; a paste larger by itself is caught here as well. */
	if (t.out.len + n > PASTE_MAX) {
		notice("paste dropped: %d MiB would wait for the program", PASTE_MAX_MIB);
		return;
	}
	char *buf = malloc(n + 12);
	if (!buf)
		return;
	send_input(buf, paste_filter(s, n, br, buf));
	free(buf);
}

/* offers carry their best mime rank as user data */
static void offer_offer(void *d, struct wl_data_offer *o, const char *mime)
{
	(void)o;
	int *rank = d;
	*rank = MIN(*rank, mime_rank(mime));
}
static void offer_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static const struct wl_data_offer_listener offer_listener = {
	offer_offer, offer_actions, offer_actions,
};

static void destroy_offer(struct wl_data_offer *o)
{
	if (!o)
		return;
	free(wl_data_offer_get_user_data(o));
	wl_data_offer_destroy(o);
}

static void dd_data_offer(void *d, struct wl_data_device *dd, struct wl_data_offer *o)
{
	(void)d; (void)dd;
	/* out of memory the offer gets no rank and no listener: its events go
	 * unheard, and a paste from it does nothing (paste) */
	int *rank = malloc(sizeof *rank);
	if (!rank)
		return;
	*rank = MIME_NONE;
	wl_data_offer_add_listener(o, &offer_listener, rank);
}
static void dd_enter(void *d, struct wl_data_device *dd, uint32_t serial,
		     struct wl_surface *s, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{
	(void)d; (void)dd; (void)serial; (void)s; (void)x; (void)y;
	destroy_offer(t.dnd_offer);
	t.dnd_offer = o; /* drag and drop is not supported */
}
static void dd_leave(void *d, struct wl_data_device *dd)
{
	(void)d; (void)dd;
	destroy_offer(t.dnd_offer);
	t.dnd_offer = NULL;
}
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t tm, wl_fixed_t x, wl_fixed_t y)
{
	(void)d; (void)dd; (void)tm; (void)x; (void)y;
}
static void dd_drop(void *d, struct wl_data_device *dd) { (void)d; (void)dd; }
static void dd_selection(void *d, struct wl_data_device *dd, struct wl_data_offer *o)
{
	(void)d; (void)dd;
	destroy_offer(t.clip_offer);
	t.clip_offer = o;
}
static const struct wl_data_device_listener dd_listener = {
	dd_data_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_selection,
};

static void poffer_offer(void *d, struct zwp_primary_selection_offer_v1 *o, const char *mime)
{
	(void)o;
	int *rank = d;
	*rank = MIN(*rank, mime_rank(mime));
}
static const struct zwp_primary_selection_offer_v1_listener poffer_listener = {
	poffer_offer,
};

static void pd_data_offer(void *d, struct zwp_primary_selection_device_v1 *pd,
			  struct zwp_primary_selection_offer_v1 *o)
{
	(void)d; (void)pd;
	int *rank = malloc(sizeof *rank); /* out of memory as in dd_data_offer */
	if (!rank)
		return;
	*rank = MIME_NONE;
	zwp_primary_selection_offer_v1_add_listener(o, &poffer_listener, rank);
}
static void pd_selection(void *d, struct zwp_primary_selection_device_v1 *pd,
			 struct zwp_primary_selection_offer_v1 *o)
{
	(void)d; (void)pd;
	if (t.prim_offer) {
		free(zwp_primary_selection_offer_v1_get_user_data(t.prim_offer));
		zwp_primary_selection_offer_v1_destroy(t.prim_offer);
	}
	t.prim_offer = o;
}
static const struct zwp_primary_selection_device_v1_listener pd_listener = {
	pd_data_offer, pd_selection,
};

static void paste(bool primary)
{
	if (primary && t.prim_src && t.prim_text) {
		paste_text(t.prim_text, strlen(t.prim_text));
		return;
	}
	if (!primary && t.clip_src && t.clip_text) {
		paste_text(t.clip_text, strlen(t.clip_text));
		return;
	}
	int *rank = primary ?
		(t.prim_offer ? zwp_primary_selection_offer_v1_get_user_data(t.prim_offer) : NULL) :
		(t.clip_offer ? wl_data_offer_get_user_data(t.clip_offer) : NULL);
	if (!rank || *rank >= (int)LEN(mimes))
		return;
	/* Only our end: a source that writes in a plain loop would stop at a full pipe,
	 * and the paste would end there without a word. */
	int fds[2];
	if (pipe2(fds, O_CLOEXEC) < 0)
		return;
	fcntl(fds[0], F_SETFL, O_NONBLOCK);
	if (primary)
		zwp_primary_selection_offer_v1_receive(t.prim_offer, mimes[*rank], fds[1]);
	else
		wl_data_offer_receive(t.clip_offer, mimes[*rank], fds[1]);
	close(fds[1]);
	if (t.paste_fd >= 0)
		close(t.paste_fd);
	t.paste_fd = fds[0];
	t.paste_len = 0;
	wl_display_flush(t.display);
}

/* A source may never stop writing: the rest waits for the next turn of the event
 * loop, so keys still get through, and past PASTE_MAX the paste goes whole. */
static void read_paste(void)
{
	int r = paste_read(t.paste_fd, &t.paste_buf, &t.paste_len, &t.paste_cap, PASTE_MAX,
			   PASTE_TURN_MAX);
	if (r == PASTE_MORE)
		return;
	close(t.paste_fd);
	t.paste_fd = -1;
	char *buf = NULL;
	size_t len = 0;
	if (r == PASTE_OK)
		r = paste_decode(t.paste_buf, t.paste_len, PASTE_MAX, &buf, &len);
	paste_free();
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

/* The colours of config.h */
static void load_colors(void)
{
	t.col = (struct look_colors){ .fg = color_fg, .bg = color_bg,
		.cursor = color_cursor, .sel_fg = color_sel_fg, .sel_bg = color_sel_bg,
		.min_contrast = min_contrast };
	memcpy(t.col.palette, colors16, sizeof(t.col.palette));
}

/* What OSC 4, 10, 11 and 12 queries answer: the colors as drawn. */
static uint32_t vt_color(void *ud, uint32_t c)
{
	(void)ud;
	return c == COL_CURSOR ? t.col.cursor : look_rgb(c, t.palette, &t.col);
}

/* Red and blue in one word, 16 bits each, and green on its own. A lane holds at
 * most 255 * 255, and for those (x + 1 + (x >> 8)) >> 8 is exactly x / 255, so this
 * gives the same pixels as dividing each channel, which tests/pixel.py relies on. */
static inline uint32_t blend(uint32_t bg, uint32_t fg, unsigned a)
{
	uint32_t rb = (fg & 0xff00ff) * a + (bg & 0xff00ff) * (255 - a);
	uint32_t g = (fg & 0xff00) * a + (bg & 0xff00) * (255 - a);
	rb = (rb + 0x10001 + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
	g = (g + 0x100 + (g >> 8 & 0xffff00)) >> 8 & 0xff00;
	return 0xff000000 | rb | g;
}

static void fill_rect(struct draw_buf *b, int x, int y, int w, int h, uint32_t c)
{
	int x1 = MIN(x + w, b->w), y1 = MIN(y + h, b->h);
	x = MAX(x, 0);
	y = MAX(y, 0);
	if (x >= x1 || y >= y1)
		return;
	/* one row by hand, the others copied: memcpy has the wide stores */
	uint32_t *first = b->data + (size_t)y * b->w;
	c |= 0xff000000;
	for (int xx = x; xx < x1; xx++)
		first[xx] = c;
	for (int yy = y + 1; yy < y1; yy++)
		memcpy(b->data + (size_t)yy * b->w + x, first + x, (x1 - x) * sizeof *first);
}

static void blit(struct draw_buf *b, const struct glyph *g, int x, int y,
		 int cx0, int cx1, int cy0, int cy1, uint32_t fg)
{
	/* the clip once, in glyph coordinates, and not at every pixel */
	int ox = x + g->left, oy = y - g->top;
	int gx0 = MAX(0, MAX(cx0, 0) - ox), gx1 = MIN(g->w, MIN(cx1, b->w) - ox);
	int gy0 = MAX(0, MAX(cy0, 0) - oy), gy1 = MIN(g->h, MIN(cy1, b->h) - oy);
	fg |= 0xff000000;
	for (int gy = gy0; gy < gy1; gy++) {
		uint32_t *row = b->data + (size_t)(oy + gy) * b->w;
		const uint8_t *a = g->alpha + gy * g->w;
		for (int gx = gx0; gx < gx1; gx++) {
			unsigned v = a[gx];
			if (v == 255)
				row[ox + gx] = fg;
			else if (v)
				row[ox + gx] = blend(row[ox + gx], fg, v);
		}
	}
}

/* draw_check() draws its picture with blit() alone: the table against the mixing */
static bool mix_only;

/* A glyph on its cell's background where nothing was drawn over that yet: a
 * pixel is what its alpha makes of the two colors, mixed once for the pair
 * and looked up. Pixel by pixel in blit() it was three quarters of the drawing. */
static void blit_flat(struct draw_buf *b, const struct glyph *g, int ox, int oy, uint32_t fg,
		      uint32_t bg)
{
	static uint32_t lut[256], lut_fg, lut_bg;
	static bool have;
	if (!have || lut_fg != fg || lut_bg != bg) {
		for (unsigned a = 0; a < 256; a++)
			lut[a] = blend(bg, fg, a);
		lut_fg = fg;
		lut_bg = bg;
		have = true;
	}
	for (int gy = 0; gy < g->h; gy++) {
		uint32_t *row = b->data + (size_t)(oy + gy) * b->w + ox;
		const uint8_t *a = g->alpha + gy * g->w;
		for (int gx = 0; gx < g->w; gx++)
			row[gx] = lut[a[gx]];
	}
}

/* What is drawn over a cell of row r beside the cell itself: the cursor, the
 * selection */
/* inlined: called for each cell drawn, out of line it cost 2 % of a frame */
__attribute__((always_inline))
static inline unsigned cell_marks(const struct draw_in *in, int col, int span, bool cur_row, int64_t abs, bool sel,
				  int64_t ba, int bc, int64_t ea, int ec)
{
	const struct vt *vt = in->vt;
	bool cur = cur_row && (vt->c.x == col || (span == 2 && vt->c.x == col + 1));
	unsigned flags = cur ? LOOK_CURSOR | (in->focused ? LOOK_FOCUSED : 0) : 0;
	if (sel && sel_covers(ba, bc, ea, ec, abs, col, span))
		flags |= LOOK_SELECTED;
	return flags;
}

/* What draw_row() draws a row from beside its cells: the cursor, the
 * columns of the selection on it, as sel_covers() takes them,
 * and what the numbers of underline colours stand for (VT42). The size
 * changes only with a full redraw. */
struct row_marks {
	int64_t sel_lo, sel_hi;
	unsigned ul_moved;
	int len;      /* of the cells of vt_view_line() */
	int cur_x;    /* -1 without the cursor */
	unsigned cur; /* its shape and the focus */
};

/* A row of the picture shown: its cells and marks as drawn */
struct pic_row {
	struct cell *c;
	struct row_marks m;
	bool ok; /* drawn; not after a move left the row behind */
};

/* The columns of lines ba,bc to ea,ec on line abs, as sel_covers() takes
 * them: none, or from lo (with a wide cell's right half) to hi */
static void span_on(int64_t ba, int bc, int64_t ea, int ec, int64_t abs, int64_t *lo, int64_t *hi)
{
	if (abs < ba || abs > ea) {
		*lo = INT64_MAX;
		*hi = INT64_MIN;
		return;
	}
	*lo = abs == ba ? bc : 0;
	*hi = abs == ea ? ec : INT64_MAX;
}

static const struct cell *row_marks(const struct draw_in *in, struct row_marks *m, int r, bool sel, int64_t ba, int bc,
				    int64_t ea, int ec)
{
	const struct vt *vt = in->vt;
	memset(m, 0, sizeof *m); /* no padding to compare */
	int64_t abs = (int64_t)vt->scrolled - vt->view + r;
	const struct cell *l = vt_view_line(vt, r, &m->len);
	if (!l)
		m->len = 0;
	m->sel_lo = INT64_MAX; /* none */
	m->sel_hi = INT64_MIN;
	if (sel)
		span_on(ba, bc, ea, ec, abs, &m->sel_lo, &m->sel_hi);
	m->ul_moved = vt->ul_moved;
	bool cur_row = look_cursor_shown(vt) && r == vt->c.y;
	m->cur_x = cur_row ? vt->c.x : -1;
	m->cur = cur_row ? (unsigned)vt->cursor_style << 1 | in->focused : 0;
	return l;
}

/* Whether row r is drawn in the picture shown already: its rows moved up by
 * vt.shift_n first, as draw_shift() moves them. A row drawn from the same
 * cells and marks is the same in each pixel. A row the buffer cuts is cut
 * the same way while its size stays, and a move takes none (UTIL5). The
 * marks found stay in next_marks for the row once drawn (shown_drawn()). */
static bool row_shown(struct draw *d, const struct draw_in *in, int r, bool sel, int64_t ba, int bc, int64_t ea, int ec)
{
	const struct vt *vt = in->vt;
	if (!d->pic || d->pic_cols != vt->cols || d->pic_rows != vt->rows)
		return false;
	struct row_marks *m = &d->next_marks[r];
	const struct cell *l = row_marks(in, m, r, sel, ba, bc, ea, ec);
	d->next_ok[r] = true;
	int e = r;
	struct vt_shift s = vt_shift(vt);
	if (s.n && r >= s.top && r <= s.bot) {
		e = r + s.n;
		if (e > s.bot)
			return false;
	}
	const struct pic_row *p = &d->pic[e];
	return p->ok && !memcmp(&p->m, m, sizeof *m) &&
	       !memcmp(p->c, l, (size_t)m->len * sizeof *l);
}

/* Row r was drawn: its cells and marks, as row_shown() found them if it looked */
static void shown_drawn(struct draw *d, const struct draw_in *in, int r, bool sel, int64_t ba, int bc, int64_t ea, int ec)
{
	struct pic_row *p = &d->pic[r];
	const struct cell *l;
	if (d->next_ok[r]) {
		p->m = d->next_marks[r];
		int len;
		l = vt_view_line(in->vt, r, &len);
	} else {
		l = row_marks(in, &p->m, r, sel, ba, bc, ea, ec);
	}
	if (p->m.len)
		memcpy(p->c, l, (size_t)p->m.len * sizeof *l);
	p->ok = true;
}

/* Room for the rows of a grid, all of them not drawn; without the memory
 * every row is drawn */
static void shown_reset(struct draw *d, const struct vt *vt)
{
	if (d->pic_cols != vt->cols || d->pic_rows != vt->rows) {
		free(d->pic_mem);
		free(d->pic);
		free(d->next_marks);
		free(d->next_ok);
		size_t rows = (size_t)vt->rows;
		d->pic_mem = malloc(rows * vt->cols * sizeof *d->pic_mem);
		d->pic = calloc(rows, sizeof *d->pic);
		d->next_marks = calloc(rows, sizeof *d->next_marks);
		d->next_ok = calloc(rows, sizeof *d->next_ok);
		if (!d->pic_mem || !d->pic || !d->next_marks || !d->next_ok) {
			free(d->pic_mem);
			free(d->pic);
			free(d->next_marks);
			free(d->next_ok);
			d->pic_mem = NULL;
			d->pic = NULL;
			d->next_marks = NULL;
			d->next_ok = NULL;
			d->pic_cols = d->pic_rows = 0;
			return;
		}
		for (size_t r = 0; r < rows; r++)
			d->pic[r].c = d->pic_mem + r * vt->cols;
		d->pic_cols = vt->cols;
		d->pic_rows = vt->rows;
	}
	for (int r = 0; r < vt->rows; r++)
		d->pic[r].ok = false;
	memset(d->next_ok, 0, (size_t)vt->rows);
}

/* The grid is new: the next frame draws it whole. No vt_mark_all(): a new
 * grid is marked by vt_resize(). */
static void draw_grid_new(struct draw *d)
{
	d->grid_new = true;
}

/* The cells are new, as a zoom makes them: the old cells' picture is in both
 * buffers, and the rows as shown (row_shown()) are that picture's: all drawn
 * anew, a grid that stays too. */
static void draw_cells_new(struct draw *d, struct vt *vt)
{
	d->grid_new = true;
	vt_mark_all(vt);
	shown_reset(d, vt);
}

/* The grid at cols x rows, with what hangs on it: drawn whole, the selection
 * and the clicks. False without the memory: the old grid stays, the rest of
 * the window empty. */
static bool draw_resize(struct draw *d, struct vt *vt, struct sel *sel, struct clicks *clicks,
			int cols, int rows)
{
	bool ok = vt_resize(vt, cols, rows);
	draw_grid_new(d);
	/* marks the old grid's rows should the resize have failed */
	sel_mark(vt, sel);
	sel_resized(sel, clicks);
	return ok;
}

/* Rows top to bot of the picture moved up by n: so do the rows shown. The
 * room of those that went takes the rows that came, not drawn. */
static void shown_shift(struct draw *d, const struct vt *vt, int top, int bot, int n)
{
	if (!d->pic || d->pic_rows != vt->rows)
		return;
	int len = bot - top + 1;
	n = MIN(n, len);
	struct pic_row gone[VT_MAX_ROWS];
	memcpy(gone, d->pic + top, (size_t)n * sizeof *gone);
	memmove(d->pic + top, d->pic + top + n, (size_t)(len - n) * sizeof *d->pic);
	memcpy(d->pic + bot + 1 - n, gone, (size_t)n * sizeof *gone);
	for (int r = bot + 1 - n; r <= bot; r++)
		d->pic[r].ok = false;
}

static void draw_row(const struct draw_in *in, struct draw_buf *b, int r, bool sel, int64_t ba, int bc,
		     int64_t ea, int ec)
{
	struct vt *vt = in->vt;
	int len;
	const struct cell *l = vt_view_line(vt, r, &len);
	int64_t abs = (int64_t)vt->scrolled - vt->view + r;
	int y0 = in->pad + r * in->ch;
	bool cur_row = look_cursor_shown(vt) && r == vt->c.y;
	static const struct cell blankc = { ' ', COL_DEFAULT_FG, COL_DEFAULT_BG, 0, 0 };

	/* Backgrounds first, a run of cells of one color at a time, then what goes on
	 * top. Each of those stays inside its own cell, so the order does not show. */
	int run_x = 0, run_w = 0, glyph_x1 = 0; /* glyph_x1: the glyphs so far end there */
	uint32_t run_bg = 0;
	for (int pass = 0; pass < 2; pass++) {
		for (int col = 0; col < vt->cols; col++) {
			struct cell c = l && col < len ? l[col] : blankc;
			/* a right half follows its left half within len (RESIZE.md
			 * I5), which takes it along: the loop never stops on one */
			int span = c.attr & ATTR_WIDE ? 2 : 1;
			int x0 = in->pad + col * in->cw;
			unsigned flags = cell_marks(in, col, span, cur_row, abs, sel, ba, bc, ea, ec);
			bool cur = flags & LOOK_CURSOR;
			if (pass == 0) /* the selection's are kept */
				flags |= LOOK_BG_ONLY;
			struct look lk;
			look_cell(&lk, c, vt_underline(vt, c), flags, vt->cursor_style, in->palette, in->col);
			if (pass == 1 && !lk.ink && !cur) {
				col += span - 1;
				continue;
			}
			uint32_t fg = lk.fg, bg = lk.bg;
			if (pass == 0) {
				if (run_w && run_bg == bg && run_x + run_w == x0) {
					run_w += span * in->cw;
				} else {
					if (run_w)
						fill_rect(b, run_x, y0, run_w, in->ch, run_bg);
					run_x = x0;
					run_w = span * in->cw;
					run_bg = bg;
				}
				col += span - 1;
				continue;
			}
			if (lk.glyph) {
				const struct glyph *g = font_glyph(in->font, c.cp, lk.style, span == 2);
				/* A cell beyond its own either way, in the grid: an
				 * italic or a bold leans into the next, and as rows
				 * are drawn whole, what it covers there is drawn again
				 * with it. No more: a glyph far too wide would cover
				 * the text after it; font.c fits the fallback ones. */
				/* inside its cell, which no glyph before it leans into,
				 * and inside the buffer, which a tiny window has less of */
				int ox = x0 + g->left, oy = y0 + in->ascent - g->top;
				if (g->w && !mix_only && ox >= MAX(x0, glyph_x1) &&
				    ox + g->w <= MIN(x0 + span * in->cw, b->w) && oy >= y0 &&
				    oy + g->h <= MIN(y0 + in->ch, b->h))
					blit_flat(b, g, ox, oy, fg, bg);
				else if (g->w)
					blit(b, g, x0, y0 + in->ascent, MAX(in->pad, x0 - in->cw),
					     MIN(in->pad + vt->cols * in->cw, x0 + (span + 1) * in->cw),
					     y0, y0 + in->ch, fg);
				glyph_x1 = MAX(glyph_x1, ox + g->w);
			}
			if (lk.underline) { /* its form and colour (LOOK11) */
				struct look_rect ur;
				for (int i = 0; look_underline_rect(lk.ul_form, i, x0 - in->pad, span * in->cw,
								    in->ascent, in->ch, &ur); i++)
					fill_rect(b, x0 + ur.x, y0 + ur.y, ur.w, ur.h, lk.ul);
			}
			if (lk.strike)
				fill_rect(b, x0, y0 + look_strike_y(in->ascent), span * in->cw, 1, fg);
			struct look_rect rc[4];
			int nr = look_cursor_rects(lk.cursor, span * in->cw, in->ch, rc);
			for (int i = 0; i < nr; i++)
				fill_rect(b, x0 + rc[i].x, y0 + rc[i].y, rc[i].w, rc[i].h, lk.cursor_color);
			col += span - 1;
		}
		if (pass == 0 && run_w)
			fill_rect(b, run_x, y0, run_w, in->ch, run_bg);
	}
}

static void buffer_release(void *d, struct wl_buffer *wb)
{
	(void)wb;
	((struct buffer *)d)->busy = false;
}
static const struct wl_buffer_listener buffer_listener = { buffer_release };

/* wl_shm pool sizes are int32 */
static bool buffer_fits(int w, int h)
{
	return pool_rows(w, h, 1) > 0;
}

static void buffer_free(struct buffer *b, const struct draw_buf *p)
{
	if (!b->wb)
		return;
	wl_buffer_destroy(b->wb);
	wl_shm_pool_destroy(b->pool);
	munmap(p->pool_data, (size_t)p->pool_h * p->w * 4);
}

/* Once until a buffer is made again: a failing one fails each frame. */
static bool buffer_told;
static void buffer_failed(int w, int h, const char *what)
{
	if (!buffer_told)
		fprintf(stderr, "mwt: no %dx%d buffer: %s: %s\n", w, h, what, strerror(errno));
	buffer_told = true;
}

/* A pool of `pictures` times w x h, less where 2 GiB do not hold them, and
 * buffer i the first picture in it. */
static bool buffer_init(int i, int w, int h, int pictures)
{
	struct buffer *b = &t.bufs[i];
	struct draw_buf *p = &t.draw.bufs[i];
	int pool_h = pool_rows(w, h, pictures);
	if (!pool_h) {
		static bool told;
		if (!told)
			fprintf(stderr, "mwt: a %dx%d window needs a buffer over 2 GiB, not drawing\n", w, h);
		told = true;
		return false;
	}
	/* The new one whole first, and the old one goes only then: a failure leaves
	 * it as it was. Freed early, it kept its old size over freed memory, and a
	 * window back at that size drew into it. */
	size_t size = (size_t)pool_h * w * 4;
	int fd = memfd_create("mwt", MFD_CLOEXEC);
	if (fd < 0) {
		buffer_failed(w, h, "memfd_create");
		return false;
	}
	void *data = MAP_FAILED;
	struct wl_shm_pool *pool = NULL;
	struct wl_buffer *wb = NULL;
	const char *what = "ftruncate";
	if (ftruncate(fd, (off_t)size) == 0) {
		what = "mmap";
		data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	}
	if (data != MAP_FAILED) {
		what = "wl_shm";
		pool = wl_shm_create_pool(t.shm, fd, (int32_t)size);
		if (pool)
			wb = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4, WL_SHM_FORMAT_XRGB8888);
	}
	if (!wb)
		buffer_failed(w, h, what);
	close(fd);
	if (!wb) {
		if (pool)
			wl_shm_pool_destroy(pool);
		if (data != MAP_FAILED)
			munmap(data, size);
		return false;
	}
	buffer_told = false;
	buffer_free(b, p);
	wl_buffer_add_listener(wb, &buffer_listener, b);
	*b = (struct buffer){ .wb = wb, .pool = pool };
	*p = (struct draw_buf){ .pool_data = data, .pool_h = pool_h, .data = data, .w = w, .h = h,
				.size = (size_t)w * h * 4 };
	return true;
}

static void frame_done(void *d, struct wl_callback *cb, uint32_t time)
{
	(void)d; (void)time;
	wl_callback_destroy(cb);
	t.frame_cb = NULL;
}
static const struct wl_callback_listener frame_listener = { frame_done };

/* The picture moves up by px without a copy: it starts px rows further on in its
 * pool, where what shows it starts then too (draw_callbacks.scroll). At the
 * pool's end the rows that stay are copied to its start, once. What moved in
 * at the bottom was no picture, and the padding at the top was grid: both
 * filled. False where the callback cannot follow, b as it was. */
static bool buffer_scroll(struct draw *d, const struct draw_in *in, struct draw_buf *b, int px)
{
	bool copy;
	int off = scroll_start((int)((b->data - b->pool_data) / b->w), px, b->h, b->pool_h, &copy);
	if (!d->cb.scroll(d->cb.ud, b, off))
		return false;
	uint32_t *to = b->pool_data + (size_t)off * b->w;
	if (copy)
		memmove(to, b->data + (size_t)px * b->w, (size_t)(b->h - px) * b->w * sizeof *to);
	b->data = to;
	fill_rect(b, 0, 0, b->w, in->pad, in->col->bg);
	fill_rect(b, 0, b->h - px, b->w, px, in->col->bg);
	way(d, copy ? WAY_SCROLL_COPY : WAY_SCROLL);
	return true;
}

/* Pixel rows y0 + px to y1 (not included) of the picture move up to y0: the
 * whole grid with the picture, the rows of a scroll region copied. */
static void shift_pixels(struct draw *d, const struct draw_in *in, struct draw_buf *b, int y0, int y1, int px)
{
	if (y0 == in->pad && y1 == in->pad + in->vt->rows * in->ch && buffer_scroll(d, in, b, px))
		return;
	memmove(b->data + (size_t)y0 * b->w, b->data + (size_t)(y0 + px) * b->w,
		(size_t)(y1 - y0 - px) * b->w * sizeof *b->data);
	way(d, WAY_REGION);
}

/* Whether draw_shift() moves the whole picture for the block the VT core moved
 * (vt.shift_n) in a buffer h pixels tall, and draws the rows outside it anew:
 * some of the block stays, few rows lie outside it (move_whole()), and the
 * grid fits the buffer. */
static bool shift_whole(const struct draw_in *in, int h)
{
	const struct vt *vt = in->vt;
	struct vt_shift s = vt_shift(vt);
	int y0, y1, px;
	return s.n && vt_marked_rows(vt, s.top, s.bot) < s.bot - s.top + 1 &&
	       move_whole(vt->rows, s.top, s.bot, s.n) &&
	       shift_span(in->pad, in->ch, 0, vt->rows - 1, s.n, h, &y0, &y1, &px);
}

/* Whether this frame draws the grid of row r of the picture as the last frame
 * left it: the row it is after the move (vt.shift_n) is marked, or it leaves
 * the block at the top, or it lies outside a block that moves the whole
 * picture (whole). Should draw_shift() not move after all, it draws the whole
 * block. */
static bool drawn_anew(const struct vt *vt, int r, bool whole)
{
	struct vt_shift s = vt_shift(vt);
	if (s.n && r >= s.top && r <= s.bot) {
		r -= s.n;
		return r < s.top || vt_marked(vt, r);
	}
	return whole || vt_marked(vt, r);
}

/* A compositor may hold on to the buffer it shows, so frames alternate between two,
 * and each must start as the last one ended. Most frames change little, and the
 * whole picture is megabytes: only the rows that differ get copied. Of a cell row
 * this frame draws anew, only what lies beside the grid (drawn_anew()): copied whole
 * while a block is to move, a flood copied the picture and then drew most of it
 * over, a tenth of what drawing cost there. Rows a scroll moved in the one shown move
 * here first, as they did there (lag_px). Without the memory to keep track, all
 * of it. */
static void buffer_catch_up(struct draw *d, const struct draw_in *in, struct draw_buf *to, const struct draw_buf *from)
{
	if (d->differ_h != to->h) {
		memcpy(to->data, from->data, to->size);
		d->lag_px = 0;
		return;
	}
	way(d, WAY_CATCH_UP);
	if (d->lag_px) {
		shift_pixels(d, in, to, d->lag_y0, d->lag_y1, d->lag_px);
		d->lag_px = 0;
		way(d, WAY_LAG);
	}
	const struct vt *vt = in->vt;
	/* the rows outside the block draw_shift() draws anew, which it marks
	 * only after this */
	bool whole = shift_whole(in, to->h);
	int gx0 = MIN(in->pad, to->w), gx1 = MIN(in->pad + vt->cols * in->cw, to->w);
	for (int y = 0; y < to->h; y++) {
		if (!d->differ[y])
			continue;
		uint32_t *dp = to->data + (size_t)y * to->w;
		const uint32_t *sp = from->data + (size_t)y * to->w;
		int r = y >= in->pad ? (y - in->pad) / in->ch : -1;
		if (r >= 0 && r < vt->rows && drawn_anew(vt, r, whole)) {
			memcpy(dp, sp, gx0 * sizeof *dp);
			memcpy(dp + gx1, sp + gx1, (to->w - gx1) * sizeof *dp);
		} else {
			memcpy(dp, sp, to->w * sizeof *dp);
		}
	}
	memset(d->differ, 0, to->h);
}

static void buffers_differ_all(struct draw *d, int h)
{
	if (d->differ_h != h) {
		free(d->differ);
		d->differ = malloc(h);
		d->differ_h = d->differ ? h : 0;
	}
	if (d->differ)
		memset(d->differ, 1, h);
}

static void buffers_differ_rows(struct draw *d, int y, int n)
{
	int end = MIN(y + n, d->differ_h);
	if (y < end)
		memset(d->differ + y, 1, end - y);
}

#ifdef MWT_CHECK_REDRAW
/* For the tests: the picture b of a frame against the whole grid drawn from
 * scratch. The incremental path keeps what an earlier frame drew, copies rows
 * between the buffers and skips rows it is about to draw, and relies on
 * draw_row() covering each pixel of its row. False for a difference, x,y the
 * first pixel that has one. Without the memory for the other picture, true. */
static bool draw_check(const struct draw_in *in, const struct draw_buf *b,
		       const struct draw_span *sp, int *x, int *y)
{
	static struct draw_buf ref;
	if (ref.size != b->size) {
		free(ref.data);
		ref.data = malloc(b->size);
		ref.size = ref.data ? b->size : 0;
	}
	if (!ref.data)
		return true;
	ref.w = b->w;
	ref.h = b->h;
	fill_rect(&ref, 0, 0, b->w, b->h, in->col->bg);
	mix_only = true;
	for (int r = 0; r < in->vt->rows; r++)
		draw_row(in, &ref, r, in->sel->active, sp->ba, sp->bc, sp->ea, sp->ec);
	mix_only = false;
	for (size_t i = 0; i < b->size / sizeof *b->data; i++)
		if (ref.data[i] != b->data[i]) {
			*x = (int)(i % b->w);
			*y = (int)(i / b->w);
			return false;
		}
	return true;
}
#endif

/* The rows the VT core moved up as a block since the last frame (vt.shift_n):
 * their pixels move, and only the rows it marked are drawn. A block with few rows
 * outside it that keeps many (move_whole()) moves the whole picture, which a pool
 * does without a copy, and those rows are drawn anew where they belong. In
 * a buffer that has just caught up, which no row differs from the other in: the
 * other moves the same rows when it catches up in turn (lag_px). The same
 * buffer again, which a compositor that draws with GL lets go of at once, as it
 * has a copy: the other is more than this move behind then, and takes all of
 * the picture. The block is drawn anew instead in a grid taller than the buffer.
 * A selection moves with its text (SEL19), and the rows it marked move with
 * theirs; one that ends with the move marks where its rows went (vt_moved()). */
static void draw_shift(struct draw *d, const struct draw_in *in, struct draw_buf *b,
		       const struct draw_buf *last)
{
	struct vt *vt = in->vt;
	struct vt_shift s = vt_shift(vt);
	int top = s.top, bot = s.bot, n = s.n, y0, y1, px;
	bool whole = shift_whole(in, b->h); /* as buffer_catch_up() took it */
	vt_shift_taken(vt);
	/* All of the block is drawn anew: nothing to move. In a flood more than a
	 * screen scrolls by in a frame, and the VT core's count starts again. */
	if (vt_marked_rows(vt, top, bot) == bot - top + 1) {
		way(d, WAY_ANEW);
		return;
	}
	if (whole) {
		if (top > 0 || bot < vt->rows - 1)
			way(d, WAY_WHOLE);
		shift_span(in->pad, in->ch, 0, vt->rows - 1, n, b->h, &y0, &y1, &px);
		vt_mark_rows(vt, 0, top - 1);
		vt_mark_rows(vt, bot + 1, vt->rows - 1);
		top = 0;
		bot = vt->rows - 1;
	} else if (!shift_span(in->pad, in->ch, top, bot, n, b->h, &y0, &y1, &px)) {
		vt_mark_rows(vt, top, bot);
		way(d, WAY_TOO_TALL);
		return;
	}
	shift_pixels(d, in, b, y0, y1, px);
	shown_shift(d, vt, top, bot, n);
	d->cb.damage(d->cb.ud, 0, y0, b->w, y1 - y0);
	if (b == last) {
		buffers_differ_all(d, b->h);
		way(d, WAY_SAME);
	}
	d->lag_y0 = y0;
	d->lag_y1 = y1;
	d->lag_px = px;
}

/* A frame is drawn in three steps. draw_begin() is the first, before the
 * frame's buffer is picked: it marks the rows of the cursor, which
 * buffer_catch_up() must find marked, takes the selection's lines (sp) and
 * ticks off the rows the picture shown has as they are: last, where it is
 * w x h pixels, NULL for none. False where that leaves nothing new and no
 * configure waits for a commit (acked): no frame. Then the caller picks the
 * buffer; with none to be had, the next try begins anew. Then draw_frame(). */
static bool draw_begin(struct draw *d, const struct draw_in *in, const struct draw_buf *last,
		       int w, int h, bool acked, struct draw_span *sp)
{
	struct vt *vt = in->vt;

	/* first, so that buffer_catch_up knows the rows of the cursor are drawn anew */
	bool shown = look_cursor_shown(in->vt);
	struct vt_shift s = vt_shift(vt);
	if (shown != d->last_shown || vt->c.x != d->last_cx || vt->c.y != d->last_cy || s.n) {
		/* the cursor drawn last moved with its row, if that moved */
		int y = d->last_cy;
		bool moved = s.n && y >= s.top && y <= s.bot;
		y -= moved ? s.n : 0;
		if (d->last_shown && y < vt->rows && (!moved || y >= s.top))
			vt_mark(vt, y);
		if (shown)
			vt_mark(vt, vt->c.y);
	}
	d->last_shown = shown;
	d->last_cx = vt->c.x;
	d->last_cy = vt->c.y;

	*sp = (struct draw_span){ 0 };
	if (in->sel->active)
		sel_range(vt, in->sel, &sp->ba, &sp->bc, &sp->ea, &sp->ec);
	/* A row written again as it was, or marked for a mark that is where it
	 * was, is in the picture already. A frame that draws it all anew draws
	 * every row. */
	if (d->next_ok && d->pic_rows == vt->rows)
		memset(d->next_ok, 0, (size_t)vt->rows);
	if (last && last->w == w && last->h == h)
		for (int r = 0; r < vt->rows; r++)
			if (vt_marked(vt, r) &&
			    row_shown(d, in, r, in->sel->active, sp->ba, sp->bc, sp->ea, sp->ec)) {
				vt_drawn(vt, r);
				way(d, WAY_SHOWN);
			}
	/* Nothing new, as for a title alone: no commit. One a configure waits
	 * for still goes out. */
	if (last && last->w == w && last->h == h && !acked &&
	    !vt_marked_rows(vt, 0, vt->rows - 1)) {
		way(d, WAY_NONE);
		return false;
	}
	return true;
}

/* The last step: the picture b of the frame draw_begin() began, with sp from
 * there. It catches up with last, the one shown (b itself where the
 * compositor let go of it, NULL for none), or is drawn anew whole: for a new
 * grid, in a b made for this frame (fresh), and where last is none of its
 * size. Then the block the VT core moved and the rows marked. What is new in
 * it goes to draw_callbacks.damage as it is drawn. */
static void draw_frame(struct draw *d, const struct draw_in *in, struct draw_buf *b,
		       const struct draw_buf *last, bool fresh, const struct draw_span *sp)
{
	struct vt *vt = in->vt;
	int W = b->w, H = b->h;
	int64_t ba = sp->ba, ea = sp->ea;
	int bc = sp->bc, ec = sp->ec;

	/* A grid that changed after its window size, as a resize with the
	 * pointer has it, leaves the old one's cells beside it in a buffer of
	 * that size. */
	bool full = d->grid_new || fresh;
	if (b != last) {
		if (last && last->w == W && last->h == H && !full)
			buffer_catch_up(d, in, b, last);
		else
			full = true;
	}
	if (full) {
		fill_rect(b, 0, 0, W, H, in->col->bg);
		vt_mark_all(vt);
		shown_reset(d, vt);
		buffers_differ_all(d, H);
		d->lag_px = 0;
		way(d, WAY_FULL);
	}
	if (vt_shift(vt).n) /* asked anew: a full redraw has taken it */
		draw_shift(d, in, b, last);

	bool keep = d->pic_cols == vt->cols && d->pic_rows == vt->rows;
	for (int r = 0; r < vt->rows; r++) {
		if (!vt_marked(vt, r))
			continue;
		int r1 = r;
		while (vt_marked(vt, r1 + 1))
			r1++;
		for (int i = r; i <= r1; i++) {
			draw_row(in, b, i, in->sel->active, ba, bc, ea, ec);
			vt_drawn(vt, i);
			if (keep)
				shown_drawn(d, in, i, in->sel->active, ba, bc, ea, ec);
		}
		buffers_differ_rows(d, in->pad + r * in->ch, (r1 - r + 1) * in->ch);
		if (!full)
			d->cb.damage(d->cb.ud, 0, in->pad + r * in->ch, W, (r1 - r + 1) * in->ch);
		r = r1;
	}
	if (full)
		d->cb.damage(d->cb.ud, 0, 0, W, H);
	d->grid_new = false;
}

/* draw_callbacks.scroll: p's wl_buffer from pixel row off of its pool on. The
 * old one was released, or p would not be drawn in. False without the memory
 * for a wl_buffer, the old one kept. */
static bool draw_scroll(void *ud, const struct draw_buf *p, int off)
{
	(void)ud;
	struct buffer *b = &t.bufs[p - t.draw.bufs];
	struct wl_buffer *wb = wl_shm_pool_create_buffer(b->pool, off * p->w * 4, p->w, p->h,
							 p->w * 4, WL_SHM_FORMAT_XRGB8888);
	if (!wb)
		return false;
	wl_buffer_destroy(b->wb);
	wl_buffer_add_listener(wb, &buffer_listener, b);
	b->wb = wb;
	return true;
}

/* draw_callbacks.damage */
static void draw_damage(void *ud, int x, int y, int w, int h)
{
	(void)ud;
	wl_surface_damage_buffer(t.surface, x, y, w, h);
}

#ifdef MWT_CHECK_REDRAW
/* draw_callbacks.way, for tests/redraw.py: each way on stderr the first time
 * this window takes it */
static void draw_way(void *ud, enum way w)
{
	(void)ud;
	static const char *const name[WAY_COUNT] = {
		"full", "catch-up", "lag", "scroll", "scroll-copy", "region", "whole",
		"anew", "too-tall", "same", "shown", "none", "sel-ends",
	};
	static bool said[WAY_COUNT];
	if (!said[w])
		fprintf(stderr, "mwt: redraw way: %s\n", name[w]);
	said[w] = true;
}
#endif

/* A frame: begun, its buffer picked, drawn (draw_begin(), draw_frame()) and
 * committed */
static void draw(void)
{
	struct draw *d = &t.draw;
	const struct draw_in *in = &(struct draw_in){ .vt = t.vt, .sel = &t.sel, .font = t.font,
		.cw = t.cw, .ch = t.ch, .ascent = t.ascent, .pad = t.pad, .palette = t.palette,
		.col = &t.col, .focused = t.focused };
	int W = t.width, H = t.height;
	struct draw_span sp;
	if (!draw_begin(d, in, t.last, W, H, t.acked, &sp)) {
		t.need_redraw = false;
		return;
	}

	/* UTIL19: with both held for a configure, one made anew */
	bool busy[2] = { t.bufs[0].busy, t.bufs[1].busy };
	bool sized[2] = { d->bufs[0].w == W && d->bufs[0].h == H,
			  d->bufs[1].w == W && d->bufs[1].h == H };
	int bi = frame_buffer(t.last ? (int)(t.last - d->bufs) : -1, busy, sized, t.acked);
	if (bi < 0)
		return; /* both held by the compositor; retry on release */
	struct draw_buf *b = &d->bufs[bi];
	bool fresh = b->w != W || b->h != H;
	if (fresh && !buffer_init(bi, W, H, POOL_PICTURES)) {
		/* nothing shown yet: the window would never appear, the
		 * shell would run unseen */
		if (!t.last)
			die("no buffer for the first frame");
		return;
	}
	draw_frame(d, in, b, t.last, fresh, &sp);

#ifdef MWT_CHECK_REDRAW
	int x, y;
	if (!draw_check(in, b, &sp, &x, &y))
		fprintf(stderr, "mwt: redraw check failed at %d,%d\n", x, y);
#endif
	wl_surface_attach(t.surface, t.bufs[bi].wb, 0, 0);
	if (t.frame_cb) /* drawn for a configure before the last frame was done */
		wl_callback_destroy(t.frame_cb);
	t.frame_cb = wl_surface_frame(t.surface);
	if (t.frame_cb) /* out of memory: no pacing, the next change draws */
		wl_callback_add_listener(t.frame_cb, &frame_listener, NULL);
	wl_surface_commit(t.surface);
	t.bufs[bi].busy = true;
	t.last = b;
	t.need_redraw = false;
	t.acked = false;
}

static void stop_repeat(void)
{
	struct itimerspec its = { 0 };
	timerfd_settime(t.repeat_fd, 0, &its, NULL);
	t.repeat_key = 0;
}

/* ---- sizing ----------------------------------------------------------- */

static void snap(int cols, int rows, int *w, int *h)
{
	snap_size(cols, rows, t.cw, t.ch, t.pad, w, h);
}

/* One cell at least: a compositor's resize may otherwise make the window smaller
 * than the padding, a grid of 1x1 in no space. Sent when it changes. */
static void send_min_size(void)
{
	int w, h;
	snap(1, 1, &w, &h);
	if (t.toplevel && (w != t.min_w || h != t.min_h)) {
		xdg_toplevel_set_min_size(t.toplevel, w, h);
		t.min_w = w;
		t.min_h = h;
	}
}

/* The pty's size: the grid, and in pixels the grid's, as VTE: a program that
 * divides them by the columns and rows gets the cell's size, also where the
 * window leaves a strip beside the cells. */
static void tell_size(void)
{
	struct winsize ws = { t.vt->rows, t.vt->cols,
			      MIN(t.vt->cols * t.cw, 65535), MIN(t.vt->rows * t.ch, 65535) };
	if (t.pty >= 0)
		ioctl(t.pty, TIOCSWINSZ, &ws);
}

/* The cells, where the compositor asks for them (mwc): for the sizes it picks
 * from now on, the one the window has stays (mwc_size_grid_v1.set_grid). */
static void send_cells(void)
{
	if (t.grid)
		mwc_size_grid_v1_set_grid(t.grid, 2 * t.pad, 2 * t.pad, t.cw, t.ch);
}

static void update_grid(void)
{
	int cols = MIN(MAX(1, (t.width - 2 * t.pad) / t.cw), VT_MAX_COLS);
	int rows = MIN(MAX(1, (t.height - 2 * t.pad) / t.ch), VT_MAX_ROWS);
	if (cols != t.vt->cols || rows != t.vt->rows) {
		if (!draw_resize(&t.draw, t.vt, &t.sel, &t.clicks, cols, rows))
			fprintf(stderr, "mwt: no memory for %dx%d, staying at %dx%d\n",
				cols, rows, t.vt->cols, t.vt->rows);
		tell_size();
	} else if (t.cells_new) {
		tell_size(); /* a zoom that keeps the grid: the cells' pixels */
	}
	t.cells_new = false;
	send_min_size();
	/* a smaller grid clamps the cell under a pointer that did not move */
	if (t.ptr_surface && t.ptr_surface == t.surface)
		pointer_cell(&t.mcol, &t.mrow);
	/* No vt_mark_all: a new grid is marked by vt_resize and drawn whole
	 * (grid_new), a new window size draws whole (a new buffer). sway
	 * configures at each focus change, and that redrew every row. */
	t.need_redraw = true;
}

/* The font delta steps larger or smaller, or as mwt started with for 0, within
 * zoom_min_pt and zoom_max_pt; a font started beyond them steps towards them.
 * The window keeps its size, as every size is the compositor's: the cells are
 * new, so the grid is, with all a window of another size brings (update_grid,
 * RESIZE.md), and each step is such a size. Where the grid stays, as in a
 * window of few large cells, the picture is drawn anew all the same and the
 * program hears of the cells' pixels. A key's repeat (later) changes the font
 * at once and the grid as a resize with the pointer does, once the steps rest
 * resize_delay_ms: a key held does not send the program a size for each. The
 * first press takes its grid at once, or it showed the old grid in the new
 * cells for that long. Without the memory for the font: as it was. */
static void zoom(int delta, bool later)
{
	double pt = delta ? t.font_pt + delta * zoom_step_pt : t.font_pt0;
	if ((delta > 0 && pt > zoom_max_pt) || (delta < 0 && pt < zoom_min_pt) || pt == t.font_pt)
		return;
	struct font *f = font_open_at(t.font_spec, pt);
	if (!f)
		return;
	font_close(t.font);
	t.font = f;
	t.font_pt = pt;
	font_metrics(f, &t.cw, &t.ch, &t.ascent);
	send_cells();
	draw_cells_new(&t.draw, t.vt);
	t.cells_new = true;
	t.need_redraw = true;
	if (!t.configured)
		return; /* the first configure takes the grid */
	if (later && resize_delay_ms > 0 && t.resize_fd >= 0) {
		struct itimerspec its = { 0 };
		its.it_value = (struct timespec){ resize_delay_ms / 1000,
						  resize_delay_ms % 1000 * 1000000L };
		timerfd_settime(t.resize_fd, 0, &its, NULL);
		return;
	}
	update_grid();
}

/* The first image of the first of names the theme has, or NULL. */
static struct wl_cursor_image *cursor_find(struct wl_cursor_theme *theme,
					   const char *const *names, size_t n)
{
	for (size_t i = 0; theme && i < n; i++) {
		struct wl_cursor *c = wl_cursor_theme_get_cursor(theme, names[i]);
		if (c && c->image_count)
			return c->images[0];
	}
	return NULL;
}

/* img on pc's surface, made if need be; false when there is none or no buffer. */
static bool cursor_put(struct pcursor *pc, struct wl_cursor_image *img)
{
	struct wl_buffer *wb = img ? wl_cursor_image_get_buffer(img) : NULL;
	if (!wb)
		return false;
	if (!pc->surface)
		pc->surface = wl_compositor_create_surface(t.compositor);
	if (!pc->surface) /* out of memory: the compositor's pointer, tried again */
		return false;
	pc->hx = (int)img->hotspot_x;
	pc->hy = (int)img->hotspot_y;
	wl_surface_attach(pc->surface, wb, 0, 0);
	wl_surface_damage_buffer(pc->surface, 0, 0, INT32_MAX, INT32_MAX);
	wl_surface_commit(pc->surface);
	pc->image = img;
	return true;
}

/* The theme, loaded once: at the start and, should that fail, at each enter
 * until it works. */
static void load_cursor_theme(void)
{
	int px = pointer_size(getenv("XCURSOR_SIZE"));
	struct wl_cursor_theme *theme = wl_cursor_theme_load(getenv("XCURSOR_THEME"), px, t.shm);
	static const char *const text[] = { "text", "xterm", "left_ptr", "default" };
	t.cursor_retry = !cursor_put(&t.text, cursor_find(theme, text, LEN(text)));
	if (t.cursor_retry) {
		if (theme)
			wl_cursor_theme_destroy(theme);
		return;
	}
	t.cursor_theme = theme;
}

/* ---- keyboard --------------------------------------------------------- */


static void view(int delta)
{
	vt_scroll_view(t.vt, delta);
	t.need_redraw = true;
}

/* Does what input_key asks. A key that raises a signal is one byte. */
static void handle_key(xkb_keycode_t code, bool repeat)
{
	if (!t.xkb_state) {
		if (t.compose)
			xkb_compose_state_reset(t.compose);
		return;
	}
	struct key_out k;
	input_key(t.xkb_state, t.compose, t.vt, code, &k);
	switch (k.act) {
	case DO_NONE: break;
	case DO_TOO_LONG: notice("a key's text of 64 bytes or more is not sent"); break;
	case DO_SEND:
		if (k.n == 1)
			drop_paste_for_signal((unsigned char)k.buf[0]);
		send_input(k.buf, k.n);
		break;
	case DO_SELECT_ALL: select_all(); break;
	case DO_COPY: copy_clipboard(); break;
	case DO_PASTE: paste(false); break;
	case DO_PASTE_PRIMARY: paste(true); break;
	case DO_VIEW_PAGE_UP: view(t.vt->rows - 1); break;
	case DO_VIEW_PAGE_DOWN: view(-(t.vt->rows - 1)); break;
	case DO_VIEW_TOP: view(t.vt->hist_count); break;
	case DO_VIEW_BOTTOM: view(-t.vt->view); break;
	case DO_ZOOM_IN: zoom(1, repeat); break;
	case DO_ZOOM_OUT: zoom(-1, repeat); break;
	case DO_ZOOM_RESET: zoom(0, repeat); break;
	}
}

static void kb_keymap(void *d, struct wl_keyboard *kb, uint32_t fmt, int fd, uint32_t size)
{
	(void)d; (void)kb;
	if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
		close(fd);
		return;
	}
	char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (map == MAP_FAILED)
		return;
	/* not past the mapping, should the compositor's NUL be missing */
	struct xkb_keymap *km = xkb_keymap_new_from_buffer(t.xkb, map, strnlen(map, size),
		XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
	munmap(map, size);
	if (!km)
		return;
	/* the old pair stays unless the new one is whole: keys keep working */
	struct xkb_state *st = xkb_state_new(km);
	if (!st) {
		xkb_keymap_unref(km);
		return;
	}
	xkb_state_unref(t.xkb_state);
	xkb_keymap_unref(t.keymap);
	t.keymap = km;
	t.xkb_state = st;
}

static void kb_enter(void *d, struct wl_keyboard *kb, uint32_t serial,
		     struct wl_surface *s, struct wl_array *keys)
{
	(void)d; (void)kb; (void)keys; (void)s;
	t.serial = serial;
	t.focused = true;
	t.bell_asked = false;
	vt_mark(t.vt, t.vt->c.y);
	t.need_redraw = true;
	if (t.vt->mode & MODE_FOCUS)
		pty_puts("\033[I");
}

static void kb_leave(void *d, struct wl_keyboard *kb, uint32_t serial, struct wl_surface *s)
{
	(void)d; (void)kb; (void)serial; (void)s;
	stop_repeat();
	if (t.compose)
		xkb_compose_state_reset(t.compose);
	/* Shift let go elsewhere would still count, for Shift+wheel or a click */
	input_leave(t.xkb_state);
	if (!t.focused)
		return;
	t.focused = false;
	vt_mark(t.vt, t.vt->c.y);
	t.need_redraw = true;
	if (t.vt->mode & MODE_FOCUS)
		pty_puts("\033[O");
}

static void kb_key(void *d, struct wl_keyboard *kb, uint32_t serial, uint32_t time,
		   uint32_t key, uint32_t state)
{
	(void)d; (void)kb; (void)time;
	t.serial = serial;
	xkb_keycode_t code = key + 8;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED && code == t.repeat_key)
		stop_repeat();
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		handle_key(code, false);
		if (t.repeat_rate > 0 && t.keymap && xkb_keymap_key_repeats(t.keymap, code)) {
			t.repeat_key = code;
			long iv = 1000000000L / t.repeat_rate;
			/* a zero it_value disarms the timer: delay 0 would mean no repeat */
			int delay = MAX(t.repeat_delay, 1);
			struct itimerspec its = {
				.it_interval = { iv / 1000000000L, iv % 1000000000L },
				.it_value = { delay / 1000, (delay % 1000) * 1000000L },
			};
			timerfd_settime(t.repeat_fd, 0, &its, NULL);
		}
	}
}

static void kb_modifiers(void *d, struct wl_keyboard *kb, uint32_t serial, uint32_t dep,
			 uint32_t lat, uint32_t lock, uint32_t group)
{
	(void)d; (void)kb; (void)serial;
	if (t.xkb_state)
		xkb_state_update_mask(t.xkb_state, dep, lat, lock, 0, 0, group);
}

static void kb_repeat_info(void *d, struct wl_keyboard *kb, int32_t rate, int32_t delay)
{
	(void)d; (void)kb;
	t.repeat_rate = rate;
	t.repeat_delay = delay;
}

static const struct wl_keyboard_listener kb_listener = {
	kb_keymap, kb_enter, kb_leave, kb_key, kb_modifiers, kb_repeat_info,
};

/* ---- pointer ---------------------------------------------------------- */

static bool mouse_mode(void)
{
	return input_mouse_mode(t.vt->mode, input_mods(t.xkb_state));
}

static void mouse_report(int code, bool press)
{
	char buf[40];
	pty_write(buf, input_mouse(t.vt->mode, code, input_mods(t.xkb_state), press,
				   t.mcol, t.mrow, buf, sizeof buf));
}

static void pointer_cell(int *col, int *row)
{
	input_cell(t.px, t.py, t.pad, t.cw, t.ch, t.vt->cols, t.vt->rows, col, row);
}

static void drag_timer(bool on)
{
	if (on == t.drag_on)
		return; /* set: its ticks go on as they were */
	struct timespec ts = { drag_scroll_ms / 1000, drag_scroll_ms % 1000 * 1000000L };
	struct itimerspec its = { on ? ts : (struct timespec){ 0 }, on ? ts : (struct timespec){ 0 } };
	t.drag_on = on;
	timerfd_settime(t.drag_fd, 0, &its, NULL);
}

/* Which way a drag scrolls now (INPUT33): none once it ended. A leave ends it
 * too (ptr_leave). */
static int drag_dir(void)
{
	if (!t.sel.dragging)
		return 0;
	return input_drag_scroll(t.py, t.pad, t.ch, t.vt->rows, t.height);
}

/* A tick: a row further and the selection's end with it, while the drag is
 * past the edge; the pointer resting there gets no motion. The tick looks
 * itself whether there is still a way to go, and the timer stops when not:
 * the drag ended, the pointer is back over the text or gone, a resize ended
 * the selection (SEL20), the view is at the end of the history. */
static void drag_tick(void)
{
	int dir = drag_dir(), view = t.vt->view;
	if (dir)
		vt_scroll_view(t.vt, dir);
	if (t.vt->view == view) {
		drag_timer(false);
		return;
	}
	sel_drag(t.vt, &t.sel, (int64_t)t.vt->scrolled - t.vt->view + t.mrow, t.mcol);
	t.need_redraw = true;
}

static void ptr_enter(void *d, struct wl_pointer *p, uint32_t serial,
		      struct wl_surface *s, wl_fixed_t x, wl_fixed_t y)
{
	(void)d;
	t.ptr_surface = s;
	t.px = wl_fixed_to_double(x);
	t.py = wl_fixed_to_double(y);
	pointer_cell(&t.mcol, &t.mrow);
	if (t.cursor_retry)
		load_cursor_theme();
	if (t.text.image) /* else the compositor's pointer stays */
		wl_pointer_set_cursor(p, serial, t.text.surface, t.text.hx, t.text.hy);
}

static void ptr_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s)
{
	(void)d; (void)serial;
	/* A leave from the window with a button down, as sway's hide_cursor
	 * when-typing gives at any key: its release goes to no one, and the enter
	 * comes after it. */
	if (s && s == t.surface)
		ptr_let_go(p, t.serial);
	t.ptr_surface = NULL;
}

static void ptr_motion(void *d, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y)
{
	(void)d; (void)p; (void)time;
	t.px = wl_fixed_to_double(x);
	t.py = wl_fixed_to_double(y);
	int col, row;
	pointer_cell(&col, &row);
	bool moved = input_moved(t.vt->mode, col, row, t.mcol, t.mrow);
	t.mcol = col;
	t.mrow = row;

	if (input_move(&t.buttons, mouse_mode())) {
		int code = input_motion(t.vt->mode, t.buttons.held & t.buttons.program, moved);
		if (code >= 0)
			mouse_report(code, true);
		return;
	}
	if (!t.sel.dragging)
		return;
	if (drag_dir()) /* the timer scrolls, at its rate, however the pointer moves */
		drag_timer(true);
	int64_t abs = (int64_t)t.vt->scrolled - t.vt->view + row;
	if (sel_drag(t.vt, &t.sel, abs, col))
		t.need_redraw = true;
}

static void ptr_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t time,
		       uint32_t button, uint32_t state)
{
	(void)d; (void)p;
	int code, b = input_button_bit(button, &code);
	if (b < 0)
		return;
	t.serial = serial;
	bool press = state == WL_POINTER_BUTTON_STATE_PRESSED;
	bool to_program = input_button(&t.buttons, b, press, mouse_mode());
	if (to_program) {
		char buf[40];
		pty_write(buf, input_button_report(t.vt->mode, code, input_mods(t.xkb_state),
						   press, t.mcol, t.mrow, buf, sizeof buf));
		return;
	}
	int64_t abs = (int64_t)t.vt->scrolled - t.vt->view + t.mrow;
	if (b == 0 && press && t.sel.active && (input_mods(t.xkb_state) & VT_MOD_SHIFT)) {
		sel_mark(t.vt, &t.sel);
		sel_extend(&t.sel, abs, t.mcol); /* Shift extends the selection */
		sel_mark(t.vt, &t.sel);
		t.need_redraw = true;
	} else if (b == 0 && press) {
		sel_mark(t.vt, &t.sel);
		sel_press(&t.sel, &t.clicks, time, abs, t.mcol, (uint32_t)double_click_ms);
		sel_mark(t.vt, &t.sel);
		t.need_redraw = true;
	} else if (b == 0) {
		t.sel.dragging = false;
		if (t.sel.active)
			copy_primary();
	} else if (b == 1 && press) {
		paste(true);
	}
}

/* The buttons held count as let go, where their release will not come: a
 * program in mouse mode would wait for it, and a drag would go on with the
 * pointer's return, its view scrolling at an edge with no button down. */
static void ptr_let_go(struct wl_pointer *p, uint32_t serial)
{
	static const uint32_t evdev[] = {
		BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, BTN_SIDE, BTN_EXTRA, BTN_FORWARD, BTN_BACK,
	};
	for (size_t b = 0; b < LEN(evdev); b++)
		if (t.buttons.held & 1u << b)
			ptr_button(NULL, p, serial, 0, evdev[b], WL_POINTER_BUTTON_STATE_RELEASED);
}

/* one step of the wheel on axis a, positive down or right */
static void wheel_step(uint32_t a, bool positive)
{
	bool sideways = a == WL_POINTER_AXIS_HORIZONTAL_SCROLL;
	unsigned mods = input_mods(t.xkb_state);
	switch (input_wheel(t.vt->mode, mods, sideways)) {
	case WHEEL_REPORT:
		mouse_report(input_wheel_code(sideways, positive), true);
		if (sideways) /* buttons 6 and 7 come up again, as in xterm; 4 and 5 not */
			mouse_report(input_wheel_code(sideways, positive), false);
		break;
	case WHEEL_KEYS:
		for (int i = 0; i < wheel_lines; i++) {
			char seq[16];
			size_t n = vt_key(t.vt, positive ? VT_KEY_DOWN : VT_KEY_UP, 0, seq, sizeof seq);
			send_input(seq, n);
		}
		break;
	case WHEEL_SCROLL: {
		/* Shift: a page at a time */
		int n = mods & VT_MOD_SHIFT ? t.vt->rows - 1 : wheel_lines;
		vt_scroll_view(t.vt, positive ? -n : n);
		t.need_redraw = true;
		break;
	}
	case WHEEL_NONE:
		break;
	}
}

static void axis_frame(void)
{
	int steps[2];
	input_axis_frame(&t.axis, touchpad_step, steps);
	for (uint32_t a = 0; a < 2; a++)
		for (int i = steps[a] < 0 ? -steps[a] : steps[a]; i > 0; i--)
			wheel_step(a, steps[a] > 0);
}

static void ptr_axis(void *d, struct wl_pointer *p, uint32_t time, uint32_t axis, wl_fixed_t v)
{
	(void)d; (void)time;
	(void)p;
	input_axis_value(&t.axis, axis, wl_fixed_to_double(v));
}

static void ptr_frame(void *d, struct wl_pointer *p)
{
	(void)d; (void)p;
	axis_frame();
}
static void ptr_axis_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void ptr_axis_stop(void *d, struct wl_pointer *p, uint32_t tm, uint32_t a)
{
	(void)d; (void)p; (void)tm;
	input_axis_stop(&t.axis, a);
}
/* A wheel's notches, 10 or 15 pixels each in the axis event of the same frame
 * (mutter, wlroots and KWin), which touchpad_step's 10 would make one or 1.5
 * steps: where a frame has notches, they count and the pixels do not
 * (input_axis_frame). */
static void ptr_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t n)
{
	(void)d; (void)p;
	input_axis_discrete(&t.axis, a, n);
}

/* bound at version 5, so the newer events are never sent */
static const struct wl_pointer_listener ptr_listener = {
	.enter = ptr_enter, .leave = ptr_leave, .motion = ptr_motion,
	.button = ptr_button, .axis = ptr_axis, .frame = ptr_frame,
	.axis_source = ptr_axis_source, .axis_stop = ptr_axis_stop,
	.axis_discrete = ptr_axis_discrete,
};

/* ---- seat, shell, registry -------------------------------------------- */

/* Out of memory for a keyboard or a pointer there is none, until the seat
 * tells its capabilities again: as good as never, so stderr says it. */
static void seat_caps(void *d, struct wl_seat *s, uint32_t caps)
{
	(void)d;
	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !t.keyboard) {
		t.keyboard = lacking(wl_seat_get_keyboard(s), "keyboard");
		if (t.keyboard)
			wl_keyboard_add_listener(t.keyboard, &kb_listener, NULL);
	} else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && t.keyboard) {
		/* no leave comes for a keyboard that is gone: the focus goes with it */
		kb_leave(NULL, t.keyboard, t.serial, NULL);
		wl_keyboard_release(t.keyboard);
		t.keyboard = NULL;
	}
	if ((caps & WL_SEAT_CAPABILITY_POINTER) && !t.pointer) {
		t.pointer = lacking(wl_seat_get_pointer(s), "pointer");
		if (t.pointer)
			wl_pointer_add_listener(t.pointer, &ptr_listener, NULL);
	} else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && t.pointer) {
		/* no release comes for buttons it held */
		ptr_let_go(t.pointer, t.serial);
		wl_pointer_release(t.pointer);
		t.pointer = NULL;
		t.ptr_surface = NULL;
	}
}

/* The clipboard and primary selection devices, once there are a seat and
 * managers: asked for once a seat, as the keyboard and the pointer once its
 * capabilities (MWT1). */
static void seat_devices(void)
{
	if (t.seat && t.ddm && !t.ddev_asked) {
		t.ddev_asked = true;
		t.ddev = lacking(wl_data_device_manager_get_data_device(t.ddm, t.seat), "clipboard");
		if (t.ddev)
			wl_data_device_add_listener(t.ddev, &dd_listener, NULL);
	}
	if (t.seat && t.psm && !t.pdev_asked) {
		t.pdev_asked = true;
		t.pdev = lacking(zwp_primary_selection_device_manager_v1_get_device(t.psm, t.seat),
				 "primary selection");
		if (t.pdev)
			zwp_primary_selection_device_v1_add_listener(t.pdev, &pd_listener, NULL);
	}
}

/* The seat went away: let go of it and all that hangs on it, so a later one binds. */
static void seat_gone(void)
{
	seat_caps(NULL, t.seat, 0);
	dd_leave(NULL, NULL);
	dd_selection(NULL, NULL, NULL);
	pd_selection(NULL, NULL, NULL);
	if (t.ddev) {
		wl_data_device_release(t.ddev);
		t.ddev = NULL;
	}
	if (t.pdev) {
		zwp_primary_selection_device_v1_destroy(t.pdev);
		t.pdev = NULL;
	}
	t.ddev_asked = t.pdev_asked = false; /* a new seat asks anew (MWT1) */
	wl_seat_release(t.seat);
	t.seat = NULL;
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_listener = { seat_caps, seat_name };

static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial)
{
	(void)d;
	xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = { wm_ping };

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial)
{
	(void)d;
	xdg_surface_ack_configure(xs, serial);
	t.acked = true;
	int w = t.cfg_w, h = t.cfg_h;
	if (w <= 0 || h <= 0) {
		if (t.configured) {
			w = t.width;
			h = t.height;
			/* Under a grid (mwc_size_grid_v1) a size of mwt's own is one
			 * on it. mwc repeats 0 until it picks a size, and then this
			 * is mwt's first, on the grid already; but it also sends 0
			 * where a window leaves a state it came up in, with -m, and
			 * has no size saved: the maximized one, down to whole
			 * cells. */
			if (t.grid) { /* not the manager: one without a grid has none */
				int cols = INT_MAX, rows = INT_MAX;
				fit_bounds(&cols, &rows, w, h, t.pad, t.cw, t.ch);
				snap(cols, rows, &w, &h);
			}
		} else {
			/* -g, but no larger than the compositor says fits */
			int cols = t.init_cols, rows = t.init_rows;
			fit_bounds(&cols, &rows, t.bounds_w, t.bounds_h, t.pad, t.cw, t.ch);
			snap(cols, rows, &w, &h);
		}
	}
	/* A size given is taken as it is, floating too, and what the cells
	 * leave stays background: a size of mwt's own would come back from
	 * sway as a configure, read later with another one in between. */
	t.width = w;
	t.height = h;
	/* While the pointer resizes the window, the grid, the shell's redraws
	 * and the reflow and cuts of RESIZE.md 2.4 wait until the size rests or
	 * the resize ends: the window shows the grid it has meanwhile, cut or
	 * with a strip beside it, as update_grid() keeps one without the memory
	 * for another. */
	if (t.cfg_resizing && t.configured && resize_delay_ms > 0 && t.resize_fd >= 0) {
		struct itimerspec its = { 0 };
		its.it_value = (struct timespec){ resize_delay_ms / 1000,
						  resize_delay_ms % 1000 * 1000000L };
		timerfd_settime(t.resize_fd, 0, &its, NULL);
		t.need_redraw = true;
		return;
	}
	/* a timer still running finds the grid at the size already */
	t.configured = true;
	update_grid();
}
static const struct xdg_surface_listener xs_listener = { xs_configure };

static void tl_configure(void *d, struct xdg_toplevel *tl, int32_t w, int32_t h,
			 struct wl_array *states)
{
	(void)d; (void)tl;
	t.cfg_w = w;
	t.cfg_h = h;
	t.cfg_resizing = false;
	const uint32_t *s;
	wl_array_for_each(s, states)
		if (*s == XDG_TOPLEVEL_STATE_RESIZING)
			t.cfg_resizing = true;
}
static void tl_close(void *d, struct xdg_toplevel *tl)
{
	(void)d; (void)tl;
	t.running = false;
}
static void tl_bounds(void *d, struct xdg_toplevel *tl, int32_t w, int32_t h)
{
	(void)d; (void)tl;
	t.bounds_w = w;
	t.bounds_h = h;
}
static void tl_caps(void *d, struct xdg_toplevel *tl, struct wl_array *c)
{
	(void)d; (void)tl; (void)c;
}
static const struct xdg_toplevel_listener tl_listener = {
	tl_configure, tl_close, tl_bounds, tl_caps,
};

/* The versions mwt needs are those of libwayland 1.10 (2016), which every
 * compositor since offers: wl_compositor 4, wl_seat 5 for its frames and the
 * releases of its devices, wl_data_device_manager 3 for its device's release
 * (2). The compositor, the seat and the data device manager are bound at
 * exactly those, so no code asks for a version. Without a data device manager at 3 mwt has no
 * clipboard and does without, as without one at all. */
static void reg_global(void *d, struct wl_registry *r, uint32_t name,
		       const char *iface, uint32_t ver)
{
	(void)d;
	if (!strcmp(iface, wl_compositor_interface.name)) {
		if (ver < 4)
			die("wl_compositor version 4 required");
		t.compositor = made(wl_registry_bind(r, name, &wl_compositor_interface, 4));
	} else if (!strcmp(iface, wl_shm_interface.name)) {
		t.shm = made(wl_registry_bind(r, name, &wl_shm_interface, 1));
	} else if (!strcmp(iface, xdg_wm_base_interface.name)) {
		t.wm_base = made(wl_registry_bind(r, name, &xdg_wm_base_interface, MIN(ver, 5)));
		xdg_wm_base_add_listener(t.wm_base, &wm_listener, NULL);
	} else if (!strcmp(iface, wl_seat_interface.name) && !t.seat) {
		if (ver < 5)
			die("wl_seat version 5 required");
		t.seat = lacking(wl_registry_bind(r, name, &wl_seat_interface, 5), "seat");
		if (t.seat) { /* out of memory: as before one came */
			t.seat_name = name;
			wl_seat_add_listener(t.seat, &seat_listener, NULL);
		}
	} else if (!strcmp(iface, zxdg_decoration_manager_v1_interface.name)) {
		t.deco_mgr = lacking(wl_registry_bind(r, name, &zxdg_decoration_manager_v1_interface, 1),
				     "decoration");
	} else if (!strcmp(iface, wl_data_device_manager_interface.name) && ver >= 3) {
		t.ddm = lacking(wl_registry_bind(r, name, &wl_data_device_manager_interface, 3),
				"clipboard");
	} else if (!strcmp(iface, zwp_primary_selection_device_manager_v1_interface.name)) {
		t.psm = lacking(wl_registry_bind(r, name,
			&zwp_primary_selection_device_manager_v1_interface, 1), "primary selection");
	} else if (!strcmp(iface, xdg_activation_v1_interface.name)) {
		t.activation = lacking(wl_registry_bind(r, name, &xdg_activation_v1_interface, 1),
				       "activation");
	} else if (!strcmp(iface, mwc_size_grid_manager_v1_interface.name)) {
		t.grid_mgr = lacking(wl_registry_bind(r, name, &mwc_size_grid_manager_v1_interface, 1),
				     "size grid");
	}
	seat_devices();
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t name)
{
	(void)d; (void)r;
	if (t.seat && name == t.seat_name)
		seat_gone();
}
static const struct wl_registry_listener reg_listener = { reg_global, reg_remove };

/* ---- pty and child ---------------------------------------------------- */

static bool terminfo_in(const char *dir, const char *name)
{
	char path[4096];
	snprintf(path, sizeof path, "%s/%c/%s", dir, name[0], name);
	if (access(path, R_OK) == 0)
		return true;
	snprintf(path, sizeof path, "%s/%02x/%s", dir, (unsigned char)name[0], name);
	return access(path, R_OK) == 0;
}

static bool terminfo_system(const char *name)
{
	static const char *std[] = { "/etc/terminfo", "/lib/terminfo", "/usr/share/terminfo",
		"/usr/lib/terminfo" };
	for (size_t i = 0; i < LEN(std); i++)
		if (terminfo_in(std[i], name))
			return true;
	return false;
}

/* Where ncurses looks, in its order: TERMINFO, ~/.terminfo, each of TERMINFO_DIRS,
 * where an empty entry stands for the system's directories, then those. */
static bool have_terminfo(const char *name)
{
	const char *ti = getenv("TERMINFO"), *home = getenv("HOME");
	if (ti && terminfo_in(ti, name))
		return true;
	if (home) {
		char dir[4096];
		snprintf(dir, sizeof dir, "%s/.terminfo", home);
		if (terminfo_in(dir, name))
			return true;
	}
	const char *p = getenv("TERMINFO_DIRS");
	while (p && *p) {
		const char *end = strchr(p, ':');
		size_t len = end ? (size_t)(end - p) : strlen(p);
		char dir[4096];
		if (!len) {
			if (terminfo_system(name))
				return true;
		} else if (len < sizeof dir) {
			memcpy(dir, p, len);
			dir[len] = 0;
			if (terminfo_in(dir, name))
				return true;
		}
		p = end ? end + 1 : NULL;
	}
	return terminfo_system(name);
}

static void spawn(char **argv)
{
	const char *term = have_terminfo(term_name) ? term_name : "xterm-256color";
	if (term != term_name)
		fprintf(stderr, "mwt: no terminfo for '%s', using %s "
			"(run 'tic -x mwt.info')\n", term_name, term);
	if (!child_spawn(&t.child, &t.pty, argv, term, t.vt->cols, t.vt->rows,
			 MIN(t.vt->cols * t.cw, 65535), MIN(t.vt->rows * t.ch, 65535)))
		die_errno("cannot start the shell");
}

/* What output read so far changed: the selection, what is drawn */
static void output_done(void)
{
	/* the program wrote into a selected line or switched screens: the
	 * selection goes, the primary selection keeps what was selected (SEL18) */
	if (sel_overwritten(&t.sel, t.vt))
		sel_clear();
	vt_changed_start(t.vt);
	t.need_redraw = true;
}

static void got_output(void *ud, const char *s, size_t n)
{
	(void)ud;
	vt_write(t.vt, s, n);
}

/* Stops after a megabyte or a while, whichever is first, so that a flood leaves room
 * for frames and keys. Short lines scroll at each one, and a megabyte of them takes
 * long: the bytes alone would allow a few frames a second, and Ctrl+C would wait. */
static void read_pty(void)
{
	static char buf[65536];
	struct shell_turn turn = {
		buf, sizeof buf, READ_TURN_MAX, READ_TURN_MS, READ_PAUSE_US,
		wl_display_get_fd(t.display), got_output, NULL
	};
	bool gone = false;
	size_t total = shell_read(t.pty, &turn, &gone);
	if (gone) {
		t.running = false; /* the child is gone */
		t.shell_ended = true;
	}
	if (!total)
		return;
	output_done();
}

/* ---- main ------------------------------------------------------------- */

/* asked for with -h: on stdout, and no failure */
_Noreturn static void usage(bool asked)
{
	fprintf(asked ? stdout : stderr, "usage: mwt [-v] [-h] [-f font] [-a app-id] [-T title] "
		"[-g COLSxROWS] [-m] [-e] [command [args...]]\n");
	exit(asked ? 0 : EXIT_MWT);
}

int main(int argc, char **argv)
{
	stdio_fill(); /* before anything is opened or printed */
	start_token_drop(); /* before the shell starts */
	const char *app_id = default_app_id, *title = default_title, *font = font_spec;
	t.init_cols = default_cols;
	t.init_rows = default_rows;
	bool maximized = false;
	int opt;
	/* at: optind before the option, which getopt moves on once a word ends */
	for (int at = optind; (opt = getopt(argc, argv, MWT_OPTS)) != -1; at = optind) {
		switch (opt) {
		case 'v':
			puts("mwt " MWT_VERSION);
			return 0;
		case 'f': font = optarg; break;
		case 'a':
			if (!app_id_ok(optarg)) {
				fprintf(stderr, "mwt: -a takes an app-id without blanks, colons or controls\n");
				usage(false);
			}
			app_id = optarg;
			break;
		case 'T': title = optarg; break;
		case 'm': maximized = true; break;
		case 'g':
			switch (parse_geometry(optarg, VT_MAX_COLS, VT_MAX_ROWS,
					       &t.init_cols, &t.init_rows)) {
			case GEOM_RANGE:
				fprintf(stderr, "mwt: -g takes 1x1 up to %dx%d\n",
					VT_MAX_COLS, VT_MAX_ROWS);
				usage(false);
				break;
			case GEOM_SYNTAX:
				usage(false);
				break;
			}
			break;
		case 'e': /* the rest is the command */
			if (optind == at) { /* -evim: the word goes on after -e */
				fprintf(stderr, "mwt: -e is a word of its own, the command the words after it\n");
				usage(false);
			}
			goto done;
		case 'h': usage(true);
		default: usage(false);
		}
	}
done:;
	char **cmd = optind < argc ? argv + optind : NULL;

	if (!utf8_locale())
		die("no UTF-8 locale, and C.UTF-8 cannot be set");
	signal(SIGPIPE, SIG_IGN);
	/* SIGCHLD left ignored by what started mwt has the kernel reap the shell:
	 * without a pidfd its end would be seen only once jobs close the pty */
	signal(SIGCHLD, SIG_DFL);
	/* A mask inherited from what started mwt: with SIGTERM blocked, a logout's
	 * SIGTERM would wait for good. What it ignores stays so (nohup). */
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);

	/* One message each: a long one would overflow its size field. */
	static char app_buf[VT_OSC_MAX], title_buf[VT_OSC_MAX];
	snprintf(app_buf, sizeof app_buf, "%.*s", (int)utf8_clip(app_id, sizeof app_buf - 1), app_id);
	snprintf(title_buf, sizeof title_buf, "%.*s", (int)utf8_clip(title, sizeof title_buf - 1), title);
	app_id = app_buf;
	title = title_buf;
	load_colors();
	look_palette(t.palette, t.col.palette);
	t.font = font_open(font);
	if (!t.font)
		die("cannot load font");
	t.font_spec = font;
	t.font_pt = t.font_pt0 = font_size_pt(t.font);
	font_metrics(t.font, &t.cw, &t.ch, &t.ascent);
	t.pad = padding;
	int init_w, init_h;
	snap(t.init_cols, t.init_rows, &init_w, &init_h);
	if (!buffer_fits(init_w, init_h)) {
		fprintf(stderr, "mwt: -g %dx%d with this font needs a buffer over 2 GiB\n",
			t.init_cols, t.init_rows);
		exit(EXIT_MWT);
	}

	struct vt_callbacks cb = { .write = vt_reply, .title = vt_title, .color = vt_color,
				   .bell = vt_bell, .renumber = vt_renumber,
				   .moved = vt_moved };
	t.vt = vt_new(t.init_cols, t.init_rows, histsize, &cb);
	if (!t.vt)
		die("out of memory");
	t.vt->allow_checksum = allow_checksum;
	t.draw.cb = (struct draw_callbacks){ .damage = draw_damage, .scroll = draw_scroll };
#ifdef MWT_CHECK_REDRAW
	t.draw.cb.way = draw_way;
#endif

	t.xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!t.xkb) /* the compose table and every keymap need it */
		die("cannot create an xkb context");
	struct xkb_compose_table *ct = xkb_compose_table_new_from_locale(t.xkb,
		input_compose_locale(), XKB_COMPOSE_COMPILE_NO_FLAGS);
	if (ct) {
		t.compose = xkb_compose_state_new(ct, XKB_COMPOSE_STATE_NO_FLAGS);
		xkb_compose_table_unref(ct);
	}
	t.repeat_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	t.drag_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	t.resize_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	t.repeat_rate = REPEAT_RATE_DEFAULT;
	t.repeat_delay = REPEAT_DELAY_DEFAULT;

	t.display = wl_display_connect(NULL);
	if (!t.display)
		die_errno("cannot connect to Wayland display");
	t.registry = made(wl_display_get_registry(t.display));
	wl_registry_add_listener(t.registry, &reg_listener, NULL);
	if (wl_display_roundtrip(t.display) < 0)
		die_errno("the Wayland display is gone");
	if (!t.compositor || !t.shm || !t.wm_base)
		die("compositor lacks wl_compositor, wl_shm or xdg_wm_base");
	load_cursor_theme();

	t.surface = made(wl_compositor_create_surface(t.compositor));
	t.xsurface = made(xdg_wm_base_get_xdg_surface(t.wm_base, t.surface));
	xdg_surface_add_listener(t.xsurface, &xs_listener, NULL);
	t.toplevel = made(xdg_surface_get_toplevel(t.xsurface));
	xdg_toplevel_add_listener(t.toplevel, &tl_listener, NULL);
	xdg_toplevel_set_app_id(t.toplevel, app_id);
	xdg_toplevel_set_title(t.toplevel, title);
	/* before the first commit: the window comes up maximized, not moved there */
	if (maximized)
		xdg_toplevel_set_maximized(t.toplevel);
	send_min_size();
	/* The cells, where the compositor asks for them (mwc): it then picks sizes of
	 * whole cells in a resize, and mwt goes on taking each size as it comes. Before
	 * the first commit, for the sizes from the first one on. */
	if (t.grid_mgr)
		t.grid = lacking(mwc_size_grid_manager_v1_get_size_grid(t.grid_mgr, t.toplevel),
				 "size grid");
	send_cells();
	if (t.deco_mgr) {
		t.deco = lacking(zxdg_decoration_manager_v1_get_toplevel_decoration(t.deco_mgr, t.toplevel),
				 "decoration");
		if (t.deco) /* as without the manager */
			zxdg_toplevel_decoration_v1_set_mode(t.deco,
				ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	}
	/* before the roundtrip: a close in it would be lost */
	t.running = true;
	wl_surface_commit(t.surface);
	/* gone here, the command must not start: it would be hung up at once */
	if (wl_display_roundtrip(t.display) < 0)
		die_errno("the Wayland display is gone");

	if (t.running) /* closed already: no command to start and hang up */
		spawn(cmd);
	int wlfd = wl_display_get_fd(t.display);

	while (t.running) {
		/* A hidden window gets no frame callback, but a configure it acked
		 * waits for a commit: some compositors stall until it comes. */
		if (t.need_redraw && t.configured && (!t.frame_cb || t.acked))
			draw();
		while (wl_display_prepare_read(t.display) != 0)
			wl_display_dispatch_pending(t.display);
		bool wl_out = wl_display_flush(t.display) < 0 && errno == EAGAIN;
		if (!wl_out && send_title())
			wl_out = wl_display_flush(t.display) < 0 && errno == EAGAIN;

		struct pollfd fds[7 + MAX_XFERS] = {
			{ wlfd, POLLIN | (wl_out ? POLLOUT : 0), 0 },
			{ t.pty, POLLIN | (t.out.len ? POLLOUT : 0), 0 },
			{ t.repeat_fd, POLLIN, 0 },
			{ t.paste_fd, POLLIN, 0 },
			{ t.child.fd, POLLIN, 0 },
			{ t.drag_fd, POLLIN, 0 },
			{ t.resize_fd, POLLIN, 0 },
		};
		int nx = t.nxfers;
		for (int i = 0; i < nx; i++)
			fds[7 + i] = (struct pollfd){ t.xfers[i].fd, POLLOUT, 0 };
		/* Without a pidfd (before Linux 5.3, or denied by seccomp) only the
		 * pty's end shows the shell's, and jobs can keep the pty open: the
		 * child is asked for four times a second instead. */
		if (poll(fds, 7 + nx, t.child.fd >= 0 ? -1 : CHILD_POLL_MS) < 0) {
			wl_display_cancel_read(t.display);
			/* a signal with a handler, as make profile's sampler has:
			 * poll() is not restarted, SA_RESTART or not */
			if (errno == EINTR)
				continue;
			fprintf(stderr, "mwt: poll: %s\n", strerror(errno));
			t.failed = true;
			break;
		}
		if (t.child.fd < 0 && child_gone(&t.child)) {
			t.running = false;
			t.shell_ended = true;
		}
		if (fds[0].revents & POLLIN)
			wl_display_read_events(t.display);
		else
			wl_display_cancel_read(t.display);
		/* Dispatched first: a compositor sends wl_display.error and hangs
		 * up, and the hangup comes with the error, which only a dispatch
		 * reads and says. */
		if (wl_display_dispatch_pending(t.display) < 0 ||
		    (fds[0].revents & (POLLERR | POLLHUP))) {
			/* a protocol error, or the compositor gone: mwt's failure,
			 * not a window closed. libwayland before 1.23 reads 4 KiB at
			 * a time, and an error behind more is still unread: what is
			 * left is read and dispatched, which cannot block once the
			 * other end is gone. */
			if (!wl_display_get_error(t.display) &&
			    (fds[0].revents & (POLLERR | POLLHUP)))
				for (int i = 0; i < 1000 && wl_display_dispatch(t.display) >= 0; i++)
					;
			int e = wl_display_get_error(t.display);
			fprintf(stderr, "mwt: the Wayland display is gone%s%s\n", e ? ": " : "",
				e ? strerror(e) : "");
			t.failed = true;
			break;
		}
		/* A frame callback that just came draws before the pty is read: a
		 * turn of reading took up to READ_TURN_MS of the frame, and in a flood
		 * the frame came that much later. */
		if (t.need_redraw && t.configured && !t.frame_cb) {
			draw();
			wl_display_flush(t.display); /* or it waits for the turn too */
		}

		if (fds[1].revents & (POLLIN | POLLHUP | POLLERR))
			read_pty();
		if (fds[1].revents & POLLOUT)
			out_flush(&t.out, t.pty);
		if (fds[2].revents & POLLIN) {
			uint64_t n = 0;
			if (read(t.repeat_fd, &n, sizeof n) == sizeof n && t.repeat_key)
				for (uint64_t i = 0; i < MIN(n, REPEAT_BURST_MAX); i++)
					handle_key(t.repeat_key, true);
		}
		if (t.paste_fd >= 0 && (fds[3].revents & (POLLIN | POLLHUP | POLLERR)))
			read_paste();
		if (fds[4].revents & POLLIN) {
			t.running = false; /* the pty may stay open, held by jobs */
			t.shell_ended = true;
		}
		if (fds[5].revents & POLLIN) {
			uint64_t n; /* ticks missed are not made up: a row a tick */
			if (read(t.drag_fd, &n, sizeof n) == sizeof n)
				drag_tick();
		}
		if (fds[6].revents & POLLIN) {
			uint64_t n;
			if (read(t.resize_fd, &n, sizeof n) == sizeof n)
				update_grid();
		}
		/* slots may have moved during dispatch, so try them all */
		for (int i = 0; i < nx; i++)
			if (fds[7 + i].revents) {
				xfers_run();
				break;
			}
	}

	while (t.nxfers)
		xfer_drop(0);
	wl_registry_destroy(t.registry);
	wl_display_disconnect(t.display); /* the window goes first */
	/* The pty's end can come before the pidfd's: a shell that is about to end
	 * is reaped rather than taken for one mwt hung up. */
	if (t.shell_ended)
		child_wait(&t.child, HANGUP_GRACE_MS);
	child_hangup(&t.child, &t.pty, HANGUP_GRACE_MS);
	return t.failed ? EXIT_MWT : child_exit_code(&t.child);
}
