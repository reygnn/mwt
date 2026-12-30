/* board.h - the clipboard and the primary selection at the compositor: the devices
 * of the seat, the source of what mwt copied, the offer of what another client did.
 * Wayland and nothing of the terminal: mwt.c has the text and says when, clip.c the
 * bytes on their way through the pipes, paste.c the types. tests/seat.py checks it,
 * and tests/wayland.py where libwayland has no memory.
 *
 * The rules of board.c are here, BOARD1 to BOARD5 (RULES.md 1.2); when the devices
 * are asked for is MWT1. */
#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>
#include <wayland-client.h>

#include "clip.h"

struct zwp_primary_selection_device_manager_v1;

enum board_which { BOARD_CLIPBOARD, BOARD_PRIMARY };

struct board;

/* Without a manager or a seat, so neither can be copied to nor pasted from. clip is
 * the caller's and outlives it. NULL without the memory. */
struct board *board_new(struct clip *clip);

/* ---- the compositor's ------------------------------------------------------- */

/* The managers as they are bound, and the seat; one of them NULL is not there. The
 * devices are asked for once both are (MWT1); without the memory for one stderr says
 * so and it stays away until the next seat. */
void board_managers(struct board *b, struct wl_data_device_manager *clipboard,
		    struct zwp_primary_selection_device_manager_v1 *primary);
void board_seat(struct board *b, struct wl_seat *seat);

/* The seat goes, before it is released.
 *
 * BOARD1. Its devices and all offers go with it. What mwt copied stays its own, to be
 * pasted, until the compositor cancels it. */
void board_seat_gone(struct board *b);

/* ---- a copy ----------------------------------------------------------------- */

/* text, allocated and board.c's from here on, goes to one of the two, with the serial
 * of the event that asked for it.
 *
 * BOARD2. It is offered in every type of paste.c's list and takes the place of what
 * mwt copied there before, whose source goes. NULL and an empty text change nothing,
 * nor does any without a device.
 *
 * BOARD3. Without the memory for a source the one before stays, and gives the new
 * text: what was copied last is what is pasted. */
void board_copy(struct board *b, enum board_which which, char *text, uint32_t serial);

/* ---- a paste ---------------------------------------------------------------- */

/* What there is to paste.
 *
 *   nothing   none, or in no type mwt takes
 *   own       *text, mwt's own copy, until the next one: no other client is asked,
 *             and none is where mwt itself would have to answer meanwhile
 *   asked     the client that has it writes, and clip_take() has it (clip.h); the
 *             request is still to be flushed
 *   no pipe   errno says why
 *
 * BOARD4. It is that of the last offer, in the best type it names (PASTE12). A source
 * of mwt's counts before any offer until it is cancelled, as the compositor sends mwt
 * its own text as an offer too.
 *
 * BOARD5. An offer another takes the place of is destroyed. So is what is dragged over
 * the window, as mwt takes no drop: with the drag's leave or the next one's enter. */
enum board_paste { BOARD_NOTHING, BOARD_OWN, BOARD_ASKED, BOARD_NO_PIPE };
enum board_paste board_paste(struct board *b, enum board_which which, const char **text);

#endif
