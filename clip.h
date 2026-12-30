/* clip.h - the bytes of a copy and of a paste on their way through pipes, fed
 * from the event loop, without Wayland: board.c starts them, as it is asked for a
 * copy or a paste, and mwt.c polls and takes what came. What the bytes of a paste
 * become is paste.c's. test_clip checks it headless.
 *
 * The rules of clip.c are here, CLIP1 to CLIP9 (RULES.md 1.2). SIGPIPE is ignored
 * by the caller. */
#ifndef CLIP_H
#define CLIP_H

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>

/* What is under way, in clip_priv.h, for clip.c and the tests that look inside
 * (CHECK8): what is sent to readers, and one paste. */
struct clip;

/* nothing under way; NULL without the memory */
struct clip *clip_new(void);
/* all of it cut off */
void clip_free(struct clip *c);

/* ---- what is copied, to who asks for it --------------------------------- */

/* text to the reader at fd, which is the reader's and is closed here.
 *
 * CLIP1. A reader gets the text as it was when it asked, whole, whatever is
 * copied after, and then the end.
 *
 * CLIP2. No reader is waited for: what its pipe does not take now goes out with
 * clip_send_more(), and one that does not read keeps no other from its text.
 *
 * CLIP3. CLIP_SENDS_MAX readers wait for the rest of their text at once. One more
 * cuts off the one that asked first. A text that goes into its pipe whole waits for
 * nothing and cuts off none.
 *
 * CLIP4. A reader that went away is let go, and the others are served on.
 *
 * CLIP5. Without the memory for its text a reader gets the end at once, and so
 * where its descriptor cannot be made not to wait. */
#define CLIP_SENDS_MAX 16
void clip_send(struct clip *c, const char *text, int fd);
void clip_send_more(struct clip *c);

/* ---- a paste, from who has it ------------------------------------------- */

/* A paste begins: the descriptor its source writes to, for the caller to hand on
 * and close, or -1.
 *
 * CLIP6. A source's end waits when the pipe is full, ours does not. Without a pipe
 * it is -1, and a paste under way stays.
 *
 * Only our end: a source that writes in a plain loop would stop at a full pipe,
 * and the paste would end there without a word.
 *
 * CLIP7. A paste that begins takes the place of the one under way, of which
 * nothing is left. */
int clip_receive(struct clip *c);

/* a paste is under way */
bool clip_receiving(const struct clip *c);

/* What came of the paste since, read as paste_read() says, max and turn its own.
 *
 * CLIP8. PASTE_MORE while its source has not ended, and with no paste under way.
 * Any other answer ends the paste: PASTE_OK with its text whole as paste_decode()
 * gives it, *out for the caller to free, or what was wrong with it. What was read
 * of it is not kept. */
int clip_take(struct clip *c, size_t max, size_t turn, char **out, size_t *len);

/* the paste under way, if any, is let go: its source sees the reader gone */
void clip_drop(struct clip *c);

/* ---- the event loop ------------------------------------------------------ */

/* What to poll for, written to fds. How many were written.
 *
 * CLIP9. The first is the paste's, for POLLIN, its fd -1 with none under way. Then
 * one for each reader not served yet, for POLLOUT. */
#define CLIP_FDS_MAX (1 + CLIP_SENDS_MAX)
int clip_fds(const struct clip *c, struct pollfd fds[CLIP_FDS_MAX]);

#endif
