/* board.c - see board.h */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "primary-selection-unstable-v1-client-protocol.h"

#include "board.h"
#include "paste.h"

struct board {
	struct clip *clip; /* what is on its way */
	struct wl_seat *seat;
	char *text[2];     /* what mwt copied, by enum board_which */
	bool asked[2];     /* for the device of this seat (MWT1) */

	/* the clipboard */
	struct wl_data_device_manager *ddm;
	struct wl_data_device *ddev;
	struct wl_data_source *source;
	struct wl_data_offer *offer, *dragged;

	/* the primary selection */
	struct zwp_primary_selection_device_manager_v1 *psm;
	struct zwp_primary_selection_device_v1 *pdev;
	struct zwp_primary_selection_source_v1 *psource;
	struct zwp_primary_selection_offer_v1 *poffer;
};

struct board *board_new(struct clip *clip)
{
	struct board *b = calloc(1, sizeof *b);
	if (b)
		b->clip = clip;
	return b;
}

/* ---- sources: what mwt copied ------------------------------------------------ */

static void ds_target(void *d, struct wl_data_source *s, const char *m) { (void)d; (void)s; (void)m; }
static void ds_send(void *d, struct wl_data_source *s, const char *m, int fd)
{
	(void)s; (void)m;
	struct board *b = d;
	clip_send(b->clip, b->text[BOARD_CLIPBOARD], fd);
}
static void ds_cancelled(void *d, struct wl_data_source *s)
{
	struct board *b = d;
	if (s == b->source)
		b->source = NULL;
	wl_data_source_destroy(s);
}
static void ds_noop(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void ds_action(void *d, struct wl_data_source *s, uint32_t a) { (void)d; (void)s; (void)a; }
static const struct wl_data_source_listener ds_listener = {
	ds_target, ds_send, ds_cancelled, ds_noop, ds_noop, ds_action,
};

static void ps_send(void *d, struct zwp_primary_selection_source_v1 *s, const char *m, int fd)
{
	(void)s; (void)m;
	struct board *b = d;
	clip_send(b->clip, b->text[BOARD_PRIMARY], fd);
}
static void ps_cancelled(void *d, struct zwp_primary_selection_source_v1 *s)
{
	struct board *b = d;
	if (s == b->psource)
		b->psource = NULL;
	zwp_primary_selection_source_v1_destroy(s);
}
static const struct zwp_primary_selection_source_v1_listener ps_listener = {
	ps_send, ps_cancelled,
};

/* The new source first: out of memory the old one stays, and as it sends the text
 * there is, the new one is copied all the same (BOARD3). */
static void set_clipboard(struct board *b, uint32_t serial)
{
	struct wl_data_source *src = wl_data_device_manager_create_data_source(b->ddm);
	if (!src)
		return;
	if (b->source)
		wl_data_source_destroy(b->source);
	b->source = src;
	for (int i = 0; i < MIME_COUNT; i++)
		wl_data_source_offer(src, mimes[i]);
	wl_data_source_add_listener(src, &ds_listener, b);
	wl_data_device_set_selection(b->ddev, src, serial);
}

static void set_primary(struct board *b, uint32_t serial)
{
	struct zwp_primary_selection_source_v1 *src =
		zwp_primary_selection_device_manager_v1_create_source(b->psm);
	if (!src)
		return;
	if (b->psource)
		zwp_primary_selection_source_v1_destroy(b->psource);
	b->psource = src;
	for (int i = 0; i < MIME_COUNT; i++)
		zwp_primary_selection_source_v1_offer(src, mimes[i]);
	zwp_primary_selection_source_v1_add_listener(src, &ps_listener, b);
	zwp_primary_selection_device_v1_set_selection(b->pdev, src, serial);
}

void board_copy(struct board *b, enum board_which which, char *text, uint32_t serial) /* BOARD2 */
{
	bool device = which == BOARD_PRIMARY ? b->pdev != NULL : b->ddev != NULL;
	if (!text || !*text || !device) {
		free(text);
		return;
	}
	free(b->text[which]);
	b->text[which] = text;
	if (which == BOARD_PRIMARY)
		set_primary(b, serial);
	else
		set_clipboard(b, serial);
}

/* ---- offers: what another client did ------------------------------------------ */

/* The best rank of an offer's types (mime_rank()) is its user data, this before any
 * is known and for one of none mwt takes. Out of memory an offer gets no rank and no
 * listener: its events go unheard, and there is nothing to paste from it. */
#define MIME_NONE MIME_COUNT

static int *new_rank(void)
{
	int *rank = malloc(sizeof *rank);
	if (rank)
		*rank = MIME_NONE;
	return rank;
}

static void take_type(int *rank, const char *mime)
{
	int r = mime_rank(mime);
	if (r < *rank)
		*rank = r;
}

static void offer_offer(void *d, struct wl_data_offer *o, const char *mime)
{
	(void)o;
	take_type(d, mime);
}
static void offer_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static const struct wl_data_offer_listener offer_listener = {
	offer_offer, offer_actions, offer_actions,
};

static void poffer_offer(void *d, struct zwp_primary_selection_offer_v1 *o, const char *mime)
{
	(void)o;
	take_type(d, mime);
}
static const struct zwp_primary_selection_offer_v1_listener poffer_listener = {
	poffer_offer,
};

/* BOARD5: o, or none for NULL, where at was */
static void replace_offer(struct wl_data_offer **at, struct wl_data_offer *o)
{
	if (*at) {
		free(wl_data_offer_get_user_data(*at));
		wl_data_offer_destroy(*at);
	}
	*at = o;
}

static void replace_poffer(struct zwp_primary_selection_offer_v1 **at,
			   struct zwp_primary_selection_offer_v1 *o)
{
	if (*at) {
		free(zwp_primary_selection_offer_v1_get_user_data(*at));
		zwp_primary_selection_offer_v1_destroy(*at);
	}
	*at = o;
}

/* ---- the devices --------------------------------------------------------------- */

static void dd_data_offer(void *d, struct wl_data_device *dd, struct wl_data_offer *o)
{
	(void)d; (void)dd;
	int *rank = new_rank();
	if (rank)
		wl_data_offer_add_listener(o, &offer_listener, rank);
}
static void dd_enter(void *d, struct wl_data_device *dd, uint32_t serial,
		     struct wl_surface *s, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{
	(void)dd; (void)serial; (void)s; (void)x; (void)y;
	replace_offer(&((struct board *)d)->dragged, o);
}
static void dd_leave(void *d, struct wl_data_device *dd)
{
	(void)dd;
	replace_offer(&((struct board *)d)->dragged, NULL);
}
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t tm, wl_fixed_t x, wl_fixed_t y)
{
	(void)d; (void)dd; (void)tm; (void)x; (void)y;
}
static void dd_drop(void *d, struct wl_data_device *dd) { (void)d; (void)dd; }
static void dd_selection(void *d, struct wl_data_device *dd, struct wl_data_offer *o)
{
	(void)dd;
	replace_offer(&((struct board *)d)->offer, o);
}
static const struct wl_data_device_listener dd_listener = {
	dd_data_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_selection,
};

static void pd_data_offer(void *d, struct zwp_primary_selection_device_v1 *pd,
			  struct zwp_primary_selection_offer_v1 *o)
{
	(void)d; (void)pd;
	int *rank = new_rank();
	if (rank)
		zwp_primary_selection_offer_v1_add_listener(o, &poffer_listener, rank);
}
static void pd_selection(void *d, struct zwp_primary_selection_device_v1 *pd,
			 struct zwp_primary_selection_offer_v1 *o)
{
	(void)pd;
	replace_poffer(&((struct board *)d)->poffer, o);
}
static const struct zwp_primary_selection_device_v1_listener pd_listener = {
	pd_data_offer, pd_selection,
};

/* Once a seat: MWT1 */
static void ask_devices(struct board *b)
{
	if (b->seat && b->ddm && !b->asked[BOARD_CLIPBOARD]) {
		b->asked[BOARD_CLIPBOARD] = true;
		b->ddev = wl_data_device_manager_get_data_device(b->ddm, b->seat);
		if (b->ddev)
			wl_data_device_add_listener(b->ddev, &dd_listener, b);
		else
			fputs("mwt: no clipboard: out of memory\n", stderr);
	}
	if (b->seat && b->psm && !b->asked[BOARD_PRIMARY]) {
		b->asked[BOARD_PRIMARY] = true;
		b->pdev = zwp_primary_selection_device_manager_v1_get_device(b->psm, b->seat);
		if (b->pdev)
			zwp_primary_selection_device_v1_add_listener(b->pdev, &pd_listener, b);
		else
			fputs("mwt: no primary selection: out of memory\n", stderr);
	}
}

void board_managers(struct board *b, struct wl_data_device_manager *clipboard,
		    struct zwp_primary_selection_device_manager_v1 *primary)
{
	b->ddm = clipboard;
	b->psm = primary;
	ask_devices(b);
}

void board_seat(struct board *b, struct wl_seat *seat)
{
	b->seat = seat;
	ask_devices(b);
}

void board_seat_gone(struct board *b) /* BOARD1 */
{
	replace_offer(&b->dragged, NULL);
	replace_offer(&b->offer, NULL);
	replace_poffer(&b->poffer, NULL);
	if (b->ddev)
		wl_data_device_release(b->ddev);
	if (b->pdev)
		zwp_primary_selection_device_v1_destroy(b->pdev);
	b->ddev = NULL;
	b->pdev = NULL;
	b->seat = NULL;
	b->asked[BOARD_CLIPBOARD] = b->asked[BOARD_PRIMARY] = false; /* a new seat asks anew */
}

/* ---- a paste --------------------------------------------------------------------- */

enum board_paste board_paste(struct board *b, enum board_which which, const char **text) /* BOARD4 */
{
	bool primary = which == BOARD_PRIMARY;
	if (b->text[which] && (primary ? b->psource != NULL : b->source != NULL)) {
		*text = b->text[which];
		return BOARD_OWN;
	}
	const int *rank = NULL;
	if (primary && b->poffer)
		rank = zwp_primary_selection_offer_v1_get_user_data(b->poffer);
	else if (!primary && b->offer)
		rank = wl_data_offer_get_user_data(b->offer);
	if (!rank || *rank >= MIME_NONE)
		return BOARD_NOTHING;
	int fd = clip_receive(b->clip);
	if (fd < 0)
		return BOARD_NO_PIPE;
	if (primary)
		zwp_primary_selection_offer_v1_receive(b->poffer, mimes[*rank], fd);
	else
		wl_data_offer_receive(b->offer, mimes[*rank], fd);
	close(fd); /* the source has its own */
	return BOARD_ASKED;
}
