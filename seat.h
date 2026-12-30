/* seat.h - the seat: its keyboard and its pointer as they come and go, their events
 * handed on to keyboard.c and pointer.c, and the image of the pointer over the
 * window. Wayland and no decision of its own: what an event does is theirs.
 * tests/seat.py checks it, tests/window.py the image, and tests/wayland.py where
 * libwayland has no memory. */
#ifndef SEAT_H
#define SEAT_H

#include <stdint.h>
#include <wayland-client.h>

#include "board.h"
#include "keyboard.h"
#include "pointer.h"

struct seat;

/* Without a seat. The keyboard, the pointer and the board are the caller's and
 * outlive it; window says what the window is at an event of the pointer. NULL
 * without the memory. */
struct seat *seat_new(struct keyboard *keys, struct pointer *ptr, struct board *board,
		      struct pointer_in (*window)(void *ud), void *ud);

/* A wl_seat among the globals, and one gone, by their names in the registry. The
 * first is taken and any other left alone while it is there; with it goes all that
 * hangs on it, so that a later one is taken. */
void seat_global(struct seat *s, struct wl_registry *r, uint32_t name, uint32_t version);
void seat_global_gone(struct seat *s, uint32_t name);

/* The image of the pointer, from the user's theme. Should there be none to be had
 * it is tried again at each enter, and the compositor's stays till then. */
void seat_cursor(struct seat *s, struct wl_compositor *compositor, struct wl_shm *shm);

/* The serial of the last event a copy can be made with, of a key, a button or the
 * focus; 0 before any. It is that of the event being handled. */
uint32_t seat_serial(const struct seat *s);

#endif
