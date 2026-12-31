/* shell.c - see shell.h */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <utmp.h>

#include "shell_priv.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

struct out *out_new(void) /* SHELL21 */
{
	return calloc(1, sizeof(struct out));
}

void out_free(struct out *o)
{
	if (!o)
		return;
	free(o->buf);
	free(o);
}

size_t out_waiting(const struct out *o) /* SHELL22 */
{
	return o->len;
}

void out_empty(struct out *o)
{
	o->off = o->len = o->reply_len = 0;
	if (o->cap > OUT_KEEP) { /* a buffer a large paste grew (SHELL4) */
		free(o->buf);
		o->buf = NULL;
		o->cap = 0;
	}
}

/* The pty takes a few KiB a write. What it took is skipped, not moved: moving
 * the rest after each write copied a 17 MB paste 22 GB over (SHELL1). */
void out_flush(struct out *o, int fd)
{
	while (o->len) {
		ssize_t n = write(fd, o->buf + o->off, o->len);
		if (n < 0) {
			if (errno == EINTR) /* SHELL6 */
				continue;
			if (errno != EAGAIN) /* the program is gone (SHELL2) */
				out_empty(o);
			return;
		}
		track_brackets(&o->brackets, o->buf + o->off, (size_t)n);
		o->off += (size_t)n;
		o->len -= (size_t)n;
		o->reply_len = MIN(o->reply_len, o->len);
	}
	out_empty(o);
}

bool out_write(struct out *o, int fd, const char *s, size_t n)
{
	if (fd < 0 || !n) /* no pty, nothing written (SHELL1) */
		return true;
	if (o->off + o->len + n > o->cap) {
		/* moved to the front only when what waits is no more than what was
		 * written, so each byte is moved a bounded number of times (SHELL4) */
		if (o->off && o->off >= o->len) {
			memmove(o->buf, o->buf + o->off, o->len);
			o->off = 0;
		}
		if (o->off + o->len + n > o->cap) {
			size_t cap = MAX(o->cap * 2, o->off + o->len + n + 4096);
			char *p = realloc(o->buf, cap);
			if (!p) /* s dropped, what waits kept (SHELL3) */
				return false;
			o->buf = p;
			o->cap = cap;
		}
	}
	memcpy(o->buf + o->off + o->len, s, n);
	o->len += n;
	out_flush(o, fd);
	return true;
}

bool out_reply(struct out *o, int fd, const char *s, size_t n, size_t max)
{
	if (o->reply_len > max) /* SHELL5 */
		return true;
	size_t before = o->len;
	if (!out_write(o, fd, s, n))
		return false;
	if (o->len > before) /* only what of it still waits (SHELL5) */
		o->reply_len += MIN(n, o->len - before);
	return true;
}

bool shell_signal_char(int fd, unsigned char c)
{
	struct termios tm;
	/* NUL is a character turned off (SHELL7) */
	return fd >= 0 && c && tcgetattr(fd, &tm) == 0 && (tm.c_lflag & ISIG) &&
	       (c == tm.c_cc[VINTR] || c == tm.c_cc[VQUIT] || c == tm.c_cc[VSUSP]);
}

bool shell_signal_drops(const struct out *o, bool pasting, int fd, unsigned char c)
{
	return (o->len || pasting) && shell_signal_char(fd, c); /* SHELL8 */
}

/*
 * A key that raises a signal must not wait behind a paste the program does not
 * read, here or in the kernel, whose line buffer takes no more once it is full.
 * TCSAFLUSH on the master flushes the slave's input. A bracket that went out
 * open gets closed; one still waiting here goes with the rest, and the program
 * never sees it, so it needs no closing. What went out but was flushed in the
 * kernel unread cannot be told apart, and gets the closing too: a stray one
 * costs less than one missing, which would leave the program pasting whatever
 * is typed next (SHELL8).
 */
void out_drop(struct out *o, int fd)
{
	struct termios tm;
	if (!o->len || tcgetattr(fd, &tm) < 0)
		return;
	out_empty(o);
	tcflush(fd, TCOFLUSH);
	tcsetattr(fd, TCSAFLUSH, &tm);
	/* a bracket cut off halfway is ended by the ESC of the next */
	o->brackets.seen = 0;
	if (o->brackets.open)
		out_write(o, fd, "\033[201~", 6);
}

/* Every fd from lo up closed but keep (or -1): close_range, else what
 * /proc/self/fd lists, else each up to the hard limit, as one opened before the
 * soft limit was lowered may lie above it; at most 2^20, fs.nr_open's default.
 * close_range is not there before Linux 5.9, nor in glibc before 2.34, and a
 * seccomp filter may refuse it. */
static void close_from(int lo, int keep)
{
#ifdef SYS_close_range
	if (keep < lo) {
		if (syscall(SYS_close_range, (unsigned)lo, ~0U, 0U) == 0)
			return;
	} else if ((keep == lo || syscall(SYS_close_range, (unsigned)lo, (unsigned)keep - 1, 0U) == 0) &&
		   syscall(SYS_close_range, (unsigned)keep + 1, ~0U, 0U) == 0) {
		return;
	}
#endif
	DIR *d = opendir("/proc/self/fd");
	if (d) {
		int dfd = dirfd(d);
		for (struct dirent *e; (e = readdir(d));) {
			int fd = atoi(e->d_name);
			if (fd >= lo && fd != dfd && fd != keep)
				close(fd);
		}
		closedir(d);
		return;
	}
	struct rlimit rl;
	long max = getrlimit(RLIMIT_NOFILE, &rl) < 0 ? 65536 : (long)MIN(rl.rlim_max, 1 << 20);
	for (long fd = lo; fd < max; fd++)
		if (fd != keep)
			close((int)fd);
}

/* Why what was to start did not, on mwt's stderr (err, or -1); errno kept.
 * The child has SIGPIPE back at its default by now: a stderr nobody reads any
 * more (a launcher gone, `| head -0`) would kill it, and the shell after it
 * would not start. Ignored, a SIGPIPE raised is dropped. */
static void tell(int err, const char *what, const char *why)
{
	int e = errno;
	if (err >= 0) {
		struct sigaction ign = { .sa_handler = SIG_IGN }, old;
		sigaction(SIGPIPE, &ign, &old);
		dprintf(err, "mwt: %s: %s\n", what, why);
		sigaction(SIGPIPE, &old, NULL);
	}
	errno = e;
}

/* the same on the pty too, which the window shows */
static void say(int err, const char *what, const char *why)
{
	int e = errno;
	dprintf(2, "mwt: %s: %s\n", what, why);
	errno = e;
	tell(err, what, why);
}

/* sh's codes for a command that does not start: 127 only for none there (SHELL15) */
static int exec_code(int e)
{
	return e == ENOENT ? 127 : 126;
}

/* $SHELL, the passwd entry's, /bin/sh: the first that starts, each once.
 * SHELL=bash would be run from the directory mwt was started in, if at all.
 * Another than $SHELL becomes $SHELL: what the shell starts from it (vim's :sh,
 * tmux, sudo -s) would fail the same way (SHELL12). */
static void exec_shell(int err)
{
	const char *env = getenv("SHELL");
	struct passwd *pw = getpwuid(getuid());
	const char *sh[] = {
		env && *env ? env : NULL,
		pw && pw->pw_shell && *pw->pw_shell ? pw->pw_shell : NULL,
		"/bin/sh",
	};
	errno = ENOENT;
	for (int i = 0; i < 3; i++) {
		bool tried = !sh[i];
		for (int j = 0; j < i && !tried; j++)
			tried = sh[j] && !strcmp(sh[i], sh[j]);
		if (tried)
			continue;
		if (sh[i][0] != '/') {
			say(err, sh[i], "not an absolute path");
			errno = ENOENT;
			continue;
		}
		if (i && setenv("SHELL", sh[i], 1) < 0) {
			say(err, sh[i], strerror(errno));
			continue;
		}
		execl(sh[i], sh[i], (char *)NULL);
		say(err, sh[i], strerror(errno));
	}
}

struct child *child_new(void) /* SHELL21 */
{
	struct child *c = malloc(sizeof *c);
	if (c)
		*c = (struct child){ .pid = 0, .fd = -1, .status = -1, .hung = false };
	return c;
}

void child_free(struct child *c)
{
	if (!c)
		return;
	if (c->fd >= 0)
		close(c->fd);
	free(c);
}

int child_fd(const struct child *c) /* SHELL23 */
{
	return c->fd;
}

bool child_spawn(struct child *c, int *pty, char **argv, const char *term, int cols,
		 int rows, int xpixel, int ypixel)
{
	/* in characters and in pixels (SHELL14) */
	struct winsize ws = { (unsigned short)rows, (unsigned short)cols, (unsigned short)xpixel,
			      (unsigned short)ypixel };
	int slave;
	c->pid = -1;
	c->fd = -1;
	c->status = -1;
	c->hung = false;
	*pty = -1;
	if (openpty(pty, &slave, NULL, NULL, &ws) < 0) /* SHELL16 */
		return false;
	/* mwt speaks only UTF-8: the line discipline erases characters, not
	 * bytes. Set before the fork, so the first input already finds it and
	 * nothing undoes what the shell sets later (SHELL14). */
	struct termios tm;
	if (tcgetattr(slave, &tm) == 0) {
		tm.c_iflag |= IUTF8;
		tcsetattr(slave, TCSANOW, &tm);
	}
	c->pid = fork();
	if (c->pid < 0) {
		int e = errno; /* for the caller's message (SHELL16) */
		close(slave);
		close(*pty);
		*pty = -1;
		errno = e;
		return false;
	}
	if (c->pid == 0) {
		close(*pty);
		/* mwt's stderr, for why nothing started: the window that would show
		 * it closes at once. Close-on-exec, so a shell that starts does not
		 * get it. */
		int err = fcntl(2, F_DUPFD_CLOEXEC, 3);
		/* mwt's failure, not the command's. login_tty fails before it
		 * moves the pty onto 0 to 2: without a copy, 2 is mwt's stderr
		 * still (SHELL15). */
		if (login_tty(slave) < 0) {
			tell(err >= 0 ? err : 2, "login_tty", strerror(errno));
			_exit(125);
		}
		setenv("TERM", term, 1); /* SHELL13 */
		setenv("COLORTERM", "truecolor", 1);
		unsetenv("LINES");
		unsetenv("COLUMNS");
		/* what mwt ignores or was started ignoring is not for the shell:
		 * `mwt &` from sh ignores SIGINT and SIGQUIT; nor what the program
		 * that started mwt had blocked (SHELL13) */
		for (int sig = 1; sig < NSIG; sig++)
			signal(sig, SIG_DFL);
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		/* nor what mwt was given open: what mwt opens is CLOEXEC, an fd
		 * its parent left open would reach the shell and all it starts (SHELL13) */
		close_from(3, err);
		if (argv && argv[0]) {
			execvp(argv[0], argv);
			say(err, argv[0], strerror(errno));
		} else {
			exec_shell(err);
		}
		_exit(exec_code(errno)); /* SHELL15 */
	}
	close(slave);
	fcntl(*pty, F_SETFL, fcntl(*pty, F_GETFL) | O_NONBLOCK); /* SHELL14 */
	fcntl(*pty, F_SETFD, FD_CLOEXEC);
	c->fd = (int)syscall(SYS_pidfd_open, c->pid, 0);
	return true;
}

bool child_gone(struct child *c)
{
	if (c->pid <= 0)
		return true;
	int st;
	pid_t r = waitpid(c->pid, &st, WNOHANG);
	/* stopped, not ended, and not reaped (SHELL17) */
	if (r == c->pid && !WIFEXITED(st) && !WIFSIGNALED(st))
		return false;
	if (r == c->pid || (r < 0 && errno == ECHILD)) { /* SHELL17 */
		if (r == c->pid)
			c->status = st;
		c->pid = 0;
		return true;
	}
	return false;
}

int child_exit_code(const struct child *c)
{
	if (c->hung || c->status < 0) /* SHELL20 */
		return 0;
	if (WIFSIGNALED(c->status))
		return 128 + WTERMSIG(c->status);
	return WEXITSTATUS(c->status);
}

static int64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool shell_left(const struct shell_turn *turn)
{
	return turn->at < turn->len;
}

size_t shell_read(int fd, struct shell_turn *turn, bool *gone)
{
	size_t total = 0;
	bool rest = shell_left(turn);
	int64_t end = now_ms() + turn->ms;
	/* always one piece, the one past max taken whole (SHELL9) */
	while (total < turn->max && (!total || now_ms() < end)) {
		if (!shell_left(turn)) {
			ssize_t n = read(fd, turn->buf, turn->cap);
			if (n < 0 && errno == EINTR) /* SHELL6 */
				continue;
			if (n < 0 && errno == EAGAIN) /* not now (SHELL11) */
				break;
			if (n <= 0) {
				*gone = true; /* EOF or EIO (SHELL11) */
				break;
			}
			turn->at = 0;
			turn->len = (size_t)n;
		}
		size_t k = turn->got(turn->ud, turn->buf + turn->at, turn->len - turn->at);
		turn->at += k;
		total += k;
		if (rest && !shell_left(turn)) /* the caller may draw now (SHELL24) */
			break;
		/* After the first read too: the writer may share the CPU, and
		 * the next read would find nothing yet. An echo waits once (SHELL10). */
		if (!shell_left(turn) && turn->len < SHELL_SHORT_READ && turn->pause_us > 0) {
			struct timespec ts = { 0, (long)turn->pause_us * 1000 };
			nanosleep(&ts, NULL);
		}
		struct pollfd p = { turn->stop_fd, POLLIN, 0 };
		if (turn->stop_fd >= 0 && poll(&p, 1, 0) > 0) /* SHELL9 */
			break;
	}
	return total;
}

#define WAIT_POLL_MS 20

void child_wait(struct child *c, int ms)
{
	int64_t end = now_ms() + ms;
	for (;;) {
		if (child_gone(c))
			return;
		int64_t left = end - now_ms();
		if (left <= 0)
			return;
		/* Without a pidfd (kernel < 5.3) this polls every WAIT_POLL_MS: a
		 * close waits for the shell, so more often than the event loop's (SHELL18). */
		struct pollfd p = { c->fd, POLLIN, 0 };
		poll(&p, 1, c->fd >= 0 ? (int)left : (int)MIN(left, WAIT_POLL_MS));
	}
}

void child_hangup(struct child *c, int *pty, int ms)
{
	/* before the pty closes: the kernel's SIGHUP for it is mwt's too (SHELL19) */
	if (!child_gone(c))
		c->hung = true;
	if (*pty >= 0) {
		close(*pty);
		*pty = -1;
	}
	if (child_gone(c)) /* no SIGHUP to a pid that may be reused (SHELL17, SHELL19) */
		return;
	kill(c->pid, SIGHUP);
	child_wait(c, ms);
}
