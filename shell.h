/* shell.h - the shell on its pty, without Wayland: what waits to be written to
 * it, and the child itself. mwt.c polls, test_shell checks it with real ptys,
 * pipes and processes.
 *
 * The rules of shell.c are here, SHELL1 to SHELL24 (RULES.md 1.2). One is about
 * every call:
 *
 * SHELL6. A call that a signal interrupted is made again: that is neither an error
 * nor the end. mwt installs no signal handler, so no call is interrupted yet: the
 * rule is there for the first handler. */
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
 * SHELL5. A reply is dropped while more than max bytes of replies wait: a program
 * that asks and does not read is not waiting for the answer. Only replies count,
 * as one that asks behind a large paste may well read on.
 *
 * A reply that has gone out still counts while as many bytes wait behind it. */
bool out_reply(struct out *o, int fd, const char *s, size_t n, size_t max);

/* SHELL7. A character raises a signal when the pty has ISIG and it is its INTR,
 * QUIT or SUSP character. One that is turned off is none. */
bool shell_signal_char(int fd, unsigned char c);

/* SHELL8. A key that raises a signal drops what waits: in the buffer, or as a
 * paste still being read (pasting). With something in the buffer, what the kernel
 * holds for the program unread goes too, and a paste bracket that went out open
 * is closed.
 *
 * shell_signal_drops() says whether c is such a key and something waits. It asks
 * the terminal only then, not at every key. out_drop() does it. */
bool shell_signal_drops(const struct out *o, bool pasting, int fd, unsigned char c);
void out_drop(struct out *o, int fd);

/* ---- reading ------------------------------------------------------------ */

/* A turn of reading what the program wrote: into buf, cap at a time, each piece
 * to got().
 *
 * SHELL9. A turn ends when max bytes have come, after ms milliseconds, or when
 * stop_fd is readable, so frames and keys wait no longer. got() is called once at
 * least where there is something to read, and what passes max with it stays taken.
 *
 * SHELL24. got() takes a byte at least of what it is given, and may leave the rest:
 * a few bytes can ask for much work (vt.h VT50). The rest stays in the turn's
 * buffer. It counts as read once taken, the time and stop_fd are asked in between,
 * and it goes on before anything else is read, in this turn or the next. While
 * there is some, shell_left(), the next turn is due at once: the pty may have
 * nothing more to wake the caller. Nor does the caller draw then: keys and the
 * compositor are served amid a read, but a picture is what whole reads left. So a
 * turn that began with a rest ends with it, or in a flood none would ever come.
 *
 * SHELL10. After a read shorter than SHELL_SHORT_READ the next waits pause_us,
 * and after no other. The pty passes output on as it comes: yes gave 16 B a read,
 * and read() took most of the CPU. */
struct shell_turn {
	char *buf;
	size_t cap, max;
	int ms, pause_us;
	int stop_fd;
	size_t (*got)(void *ud, const char *s, size_t n); /* how many it took */
	void *ud;
	size_t at, len; /* shell_read()'s: buf[at] to buf[len - 1] are left (SHELL24) */
};
#define SHELL_SHORT_READ 1024

bool shell_left(const struct shell_turn *turn);

/* Reads a turn from fd and returns the bytes got() took.
 *
 * SHELL11. The program is gone (*gone) at EOF or an error of the read, which is
 * EIO on a pty, and not when there is nothing to read now. */
size_t shell_read(int fd, struct shell_turn *turn, bool *gone);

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
 * SHELL12. The shell is argv, and SHELL stays as it is. Without argv it is $SHELL,
 * then the passwd entry's, then /bin/sh, each tried once, and SHELL is set to the
 * one that runs. A $SHELL that is not an absolute path or does not start gives way
 * to the next, with a line on the pty and on mwt's stderr.
 *
 * SHELL13. The child has TERM=term, COLORTERM=truecolor, no LINES or COLUMNS,
 * default signals, none blocked, and no descriptor but 0 to 2.
 *
 * SHELL14. The pty has the size given, in characters and in pixels, and IUTF8;
 * its master does not block and is close-on-exec.
 *
 * SHELL15. A child whose program does not start ends with 127 when that is not
 * there, else with 126, as in sh. It says why on the pty and on mwt's stderr. A
 * child that cannot take the pty does not end with 0.
 *
 * SHELL16. Without a pty or a fork the answer is false, with the errno of what
 * failed, nothing left open and *pty -1. */
bool child_spawn(struct child *c, int *pty, char **argv, const char *term, int cols,
		 int rows, int xpixel, int ypixel);

/* SHELL17. The child is gone when it is reaped here or was already (ECHILD). Its
 * status is kept, and its pid is 0 then: no signal goes to a pid that may be
 * another's. One that only stopped is not gone.
 *
 * A child that made mwt its tracer stops at each signal, and the kernel tells mwt
 * so even without WUNTRACED. mwt is no debugger and does not let it go on: the
 * child stands until mwt ends. */
bool child_gone(struct child *c);

/* SHELL18. Waiting reaps the child if it ends within ms. */
void child_wait(struct child *c, int ms);

/* SHELL19. Hanging up closes the pty, sends SIGHUP and waits ms. c->hung says
 * whether the child was still running. There is no SIGKILL: what ignores SIGHUP
 * (nohup) or takes longer has a reason. */
void child_hangup(struct child *c, int *pty, int ms);

/* SHELL20. mwt's exit code is the child's; 128 and the signal for one a signal
 * ended; 0 when the hangup ended it or its status is not known.
 *
 * Closing the window is how a terminal ends, not a failure: a launcher that runs
 * mwt as a systemd unit would mark every closed window failed. */
int child_exit_code(const struct child *c);

#endif
