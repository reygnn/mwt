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

#include "shell.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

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

bool child_spawn(struct child *c, int *pty, char **argv, const char *term, int cols,
		 int rows)
{
	struct winsize ws = { (unsigned short)rows, (unsigned short)cols, 0, 0 };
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
	if (WIFEXITED(c->status))
		return WEXITSTATUS(c->status);
	if (WIFSIGNALED(c->status))
		return 128 + WTERMSIG(c->status);
	return 0;
}

static int64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

size_t shell_read(int fd, const struct shell_turn *turn, bool *gone)
{
	size_t total = 0;
	int64_t end = now_ms() + turn->ms;
	/* always one read, the one past max taken whole (SHELL9) */
	while (total < turn->max && (!total || now_ms() < end)) {
		ssize_t n = read(fd, turn->buf, turn->cap);
		if (n > 0) {
			turn->got(turn->ud, turn->buf, (size_t)n);
			total += (size_t)n;
			/* After the first read too: the writer may share the CPU, and
			 * the next read would find nothing yet. An echo waits once (SHELL10). */
			if ((size_t)n < SHELL_SHORT_READ && turn->pause_us > 0) {
				struct timespec ts = { 0, (long)turn->pause_us * 1000 };
				nanosleep(&ts, NULL);
			}
			struct pollfd p = { turn->stop_fd, POLLIN, 0 };
			if (turn->stop_fd >= 0 && poll(&p, 1, 0) > 0) /* SHELL9 */
				break;
			continue;
		}
		if (n < 0 && errno == EINTR) /* SHELL6 */
			continue;
		if (n < 0 && errno == EAGAIN) /* not now (SHELL11) */
			break;
		*gone = true; /* EOF or EIO (SHELL11) */
		break;
	}
	return total;
}

#define WAIT_POLL_MS 20
#define OPENER_WAIT_MS 1000 /* for the opener's exec, see opener_spawn */
#define OPENER_FORKED (-1) /* in the pipe: the grandchild is there; errnos are > 0 */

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

bool opener_spawn(char *const argv[], const char *token)
{
	/* the opener's errno if exec fails; closed by an exec that works */
	int p[2];
	if (pipe2(p, O_CLOEXEC) < 0)
		return false;
	pid_t pid = fork();
	if (pid < 0) {
		int e = errno;
		close(p[0]);
		close(p[1]);
		errno = e;
		return false;
	}
	if (pid == 0) {
		close(p[0]);
		setsid(); /* a hangup of mwt's session is not the browser's (SHELL21) */
		pid_t g = fork();
		if (g < 0) /* its errno as the exit status, for mwt's message (SHELL24) */
			_exit(errno > 0 && errno < 256 ? errno : EAGAIN);
		if (g > 0)
			_exit(0); /* the opener is no child of mwt's (SHELL23) */
		/* first: the opener's process is there. SIGPIPE is still ignored,
		 * as in mwt, should mwt have stopped waiting. */
		int here = OPENER_FORKED;
		while (write(p[1], &here, sizeof here) < 0 && errno == EINTR) /* SHELL6 */
			;
		for (int sig = 1; sig < NSIG; sig++) /* SHELL21 */
			signal(sig, SIG_DFL);
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		/* stdout too: a browser's chatter is not for mwt's output, and a
		 * pipe on it would wait for the browser to end. stderr stays, for
		 * what goes wrong (SHELL21). */
		int null = open("/dev/null", O_RDWR);
		if (null >= 0) {
			dup2(null, 0);
			dup2(null, 1);
			if (null > 1)
				close(null);
		}
		/* the pipe as 3, still closed by exec, and nothing above it (SHELL21) */
		if (p[1] != 3 && dup3(p[1], 3, O_CLOEXEC) < 0) {
			int e = errno;
			ssize_t w;
			signal(SIGPIPE, SIG_IGN); /* mwt may have stopped waiting */
			while ((w = write(p[1], &e, sizeof e)) < 0 && errno == EINTR) /* SHELL6 */
				;
			if (w != sizeof e)
				fprintf(stderr, "mwt: %s: %s\n", argv[0], strerror(e));
			_exit(127);
		}
		close_from(4, -1);
		/* also as its older name, which GTK 3 reads, as GLib sets both;
		 * one mwt was started with is not for the link (SHELL22) */
		if (token) {
			setenv("XDG_ACTIVATION_TOKEN", token, 1);
			setenv("DESKTOP_STARTUP_ID", token, 1);
		} else {
			unsetenv("XDG_ACTIVATION_TOKEN");
			unsetenv("DESKTOP_STARTUP_ID");
		}
		execvp(argv[0], argv);
		/* mwt stopped waiting after OPENER_WAIT_MS: then stderr. A write
		 * that lands just before mwt closes the pipe unread is lost (SHELL24). */
		int e = errno;
		ssize_t w;
		signal(SIGPIPE, SIG_IGN);
		while ((w = write(3, &e, sizeof e)) < 0 && errno == EINTR) /* SHELL6 */
			;
		if (w != sizeof e)
			fprintf(stderr, "mwt: %s: %s\n", argv[0], strerror(e));
		_exit(127);
	}
	close(p[1]);
	int st;
	pid_t r;
	while ((r = waitpid(pid, &st, 0)) < 0 && errno == EINTR) /* SHELL6, SHELL23 */
		;
	if (r == pid && WIFEXITED(st) && WEXITSTATUS(st)) {
		close(p[0]);
		errno = WEXITSTATUS(st); /* the second fork failed (SHELL24) */
		return false;
	}
	/* What the grandchild says: OPENER_FORKED as it begins, then the errno
	 * of what failed, or EOF from a working exec. Each an int, which a pipe
	 * writes whole. The exec comes at once, so this waits no time; one that
	 * hangs before it holds mwt up no longer than OPENER_WAIT_MS (SHELL24). */
	bool forked = false, eof = false;
	int err = 0;
	struct pollfd pf = { p[0], POLLIN, 0 };
	for (int64_t end = now_ms() + OPENER_WAIT_MS; !eof && !err;) {
		int64_t left = end - now_ms();
		/* timed out: what came at the last moment still counts */
		int k = poll(&pf, 1, left > 0 ? (int)left : 0);
		if (k < 0 && errno == EINTR) /* SHELL6 */
			continue;
		if (k <= 0)
			break;
		int v;
		ssize_t n = read(p[0], &v, sizeof v);
		if (n < 0 && errno == EINTR) /* SHELL6 */
			continue;
		if (n != sizeof v)
			eof = true;
		else if (v == OPENER_FORKED)
			forked = true;
		else
			err = v;
	}
	close(p[0]);
	if (err) {
		errno = err;
		return false;
	}
	/* EOF with no word: there never was a grandchild, the child between
	 * died before its fork (a SIGKILL from outside; SHELL24) */
	if (eof && !forked) {
		errno = ECHILD;
		return false;
	}
	return true;
}
