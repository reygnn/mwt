/* shell.h - the shell on its pty, without Wayland: what waits to be written to
 * it, and the child itself. mwt.c polls, test_shell checks it with real ptys,
 * pipes and processes.
 *
 * Its rules are here and nowhere else (RULES.md 1.2), each where what it is
 * about is declared. One is about every call:
 *
 * SHELL6. A call that a signal interrupted is made again: it is neither an
 * error nor the end. mwt installs no signal handler, so none is reached; the
 * first handler makes them live. */
#ifndef SHELL_H
#define SHELL_H

#include <stdbool.h>
#include <stddef.h>

/* ---- what waits for the pty -------------------------------------------- */

/* SHELL4. The buffer holds what waits and does not grow by what has gone out.
 * Emptied, one larger than OUT_KEEP is given back. */
#define OUT_KEEP (64 * 1024)

/* What waits for the pty, in shell_priv.h, for shell.c and the tests that look
 * inside (CHECK8). */
struct out;

/* SHELL21. At first nothing waits, and there is no child: it is gone, has no
 * pidfd, and its exit code is 0. Without the memory for it out_new() and
 * child_new() give NULL. */
struct out *out_new(void);
/* what waits is dropped */
void out_free(struct out *o);

/* The bytes that wait.
 *
 * SHELL22. What waits is what was written and has not gone out. With any the pty
 * is to be polled for POLLOUT, and out_flush() called when it takes more. */
size_t out_waiting(const struct out *o);

/* Nothing waits any more. */
void out_empty(struct out *o);

/* What waits, as much as fd takes now.
 *
 * SHELL2. An error of the pty other than "not now" drops what waits: the
 * program is gone. */
void out_flush(struct out *o, int fd);

/* s after what waits already.
 *
 * SHELL1. What is written goes to the pty in order: as much as it takes now,
 * the rest when it takes more. Nothing is written to a pty that is not there
 * (fd < 0).
 *
 * SHELL3. Out of memory drops s, not what waits, and the answer is false. */
bool out_write(struct out *o, int fd, const char *s, size_t n);

/* A reply to the program; false when out of memory.
 *
 * SHELL5. A reply is dropped while more than max bytes of replies wait. Only
 * replies count, and never more than waits in all: one that has gone out still
 * counts while as many bytes wait behind it.
 *
 * A program that asks and does not read is not waiting for the answer; behind a
 * large paste it may well read on. */
bool out_reply(struct out *o, int fd, const char *s, size_t n, size_t max);

/* SHELL7. A character raises a signal when the pty has ISIG and it is its INTR,
 * QUIT or SUSP character. One that is turned off is none. */
bool shell_signal_char(int fd, unsigned char c);

/* SHELL8. A key that raises a signal drops what waits, when something does: in
 * the buffer, or as a paste still being read (pasting). With something in the
 * buffer also what the kernel holds for the program unread goes, and a paste
 * bracket that went out open is closed.
 *
 * shell_signal_drops() says whether c is such a key now: the terminal is asked
 * only when something waits, not at every key. out_drop() does it. */
bool shell_signal_drops(const struct out *o, bool pasting, int fd, unsigned char c);
void out_drop(struct out *o, int fd);

/* ---- reading ------------------------------------------------------------ */

/* A turn of reading what the program wrote: into buf, cap at a time, each piece
 * to got().
 *
 * SHELL9. A turn reads until max bytes have come or for ms milliseconds,
 * whichever comes first, but always once; the read that passes max is taken
 * whole. It ends when stop_fd is readable.
 *
 * So frames and keys wait no longer than that.
 *
 * SHELL10. A read shorter than SHELL_SHORT_READ waits pause_us before the next,
 * and no other does.
 *
 * The pty passes output on as it comes: yes gave 16 B a read, and read() took
 * most of the CPU. */
struct shell_turn {
	char *buf;
	size_t cap, max;
	int ms, pause_us;
	int stop_fd;
	void (*got)(void *ud, const char *s, size_t n);
	void *ud;
};
#define SHELL_SHORT_READ 1024

/* Reads a turn from fd and returns the bytes read.
 *
 * SHELL11. The program is gone (*gone) at EOF or an error of the read, which is
 * EIO on a pty, and not when there is nothing to read now. */
size_t shell_read(int fd, const struct shell_turn *turn, bool *gone);

/* ---- the child ----------------------------------------------------------- */

/* The shell, in shell_priv.h, for shell.c and the tests that look inside
 * (CHECK8). */
struct child;

/* no child yet (SHELL21) */
struct child *child_new(void);
/* its pidfd closed; a child that runs goes on */
void child_free(struct child *c);

/* Its pidfd, readable once it ended, for the event loop.
 *
 * SHELL23. Without one (before Linux 5.3, or denied by seccomp) it is -1, and the
 * caller asks child_gone() every now and then. */
int child_fd(const struct child *c);

/* The shell started on a new pty, whose master is *pty.
 *
 * SHELL12. The shell is argv; without one $SHELL, then the passwd entry's, then
 * /bin/sh, each tried once. A $SHELL that is not an absolute path or does not
 * start gives way to the next, with a line on the pty and on mwt's stderr, and
 * SHELL is set to the one that runs.
 *
 * SHELL13. The child has TERM=term, COLORTERM=truecolor, no LINES or COLUMNS,
 * default signals, none blocked, and no descriptor but 0 to 2.
 *
 * SHELL14. The pty has the size given, in characters and in pixels, and IUTF8;
 * its master does not block and is close-on-exec.
 *
 * SHELL15. What does not start ends the child with 127 when it is not there,
 * else 126, as in sh, and says why on the pty and on mwt's stderr. A child that
 * cannot take the pty does not end with 0.
 *
 * SHELL16. Without a pty or a fork the answer is false, with the errno of what
 * failed, nothing left open and *pty -1. */
bool child_spawn(struct child *c, int *pty, char **argv, const char *term, int cols,
		 int rows, int xpixel, int ypixel);

/* SHELL17. The child is gone when it is reaped here or was already (ECHILD).
 * Then its pid is 0, so that no signal goes to a pid that may be another's, and
 * its status is kept. One that only stopped is not gone: a child that made mwt
 * its tracer stops at each signal it gets, and the kernel tells mwt of that
 * stop even without WUNTRACED. mwt is no debugger and does not let it go on; it
 * stands until mwt ends. */
bool child_gone(struct child *c);

/* SHELL18. Waiting reaps the child if it ends within ms. */
void child_wait(struct child *c, int ms);

/* SHELL19. Hanging up closes the pty, sends SIGHUP and waits ms, and c->hung
 * says whether the child was still running. There is no SIGKILL.
 *
 * What ignores SIGHUP (nohup) or takes longer has a reason. */
void child_hangup(struct child *c, int *pty, int ms);

/* SHELL20. mwt's exit code is the child's; 128 and the signal for one a signal
 * ended; 0 when the hangup ended it or its status is not known.
 *
 * Closing the window is how a terminal ends, not a failure: a launcher that runs
 * mwt as a systemd unit would mark every closed window failed. */
int child_exit_code(const struct child *c);

#endif
