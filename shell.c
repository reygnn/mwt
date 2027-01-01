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
	if (o->cap > OUT_KEEP) { /* SHELL4 */
		free(o->buf);
		o->buf = NULL;
		o->cap = 0;
	}
}

/* What went out is skipped, not moved: moving the rest after each write copied 22 GB
 * for a 17 MB paste. */
void out_flush(struct out *o, int fd)
{
	while (o->len) {
		ssize_t n = write(fd, o->buf + o->off, o->len);
		if (n < 0) {
			if (errno == EINTR) /* SHELL6 */
				continue;
			if (errno != EAGAIN) /* SHELL2 */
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
	if (fd < 0 || !n) /* SHELL1 */
		return true;
	if (o->off + o->len + n > o->cap) {
		/* Move only if no more is waiting than has gone out already. That
		 * bounds how often each byte is moved (SHELL4). */
		if (o->off && o->off >= o->len) {
			memmove(o->buf, o->buf + o->off, o->len);
			o->off = 0;
		}
		if (o->off + o->len + n > o->cap) {
			size_t cap = MAX(o->cap * 2, o->off + o->len + n + 4096);
			char *p = realloc(o->buf, cap);
			if (!p) /* SHELL3 */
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
	if (o->len > before)
		o->reply_len += MIN(n, o->len - before);
	return true;
}

bool shell_signal_char(int fd, unsigned char c)
{
	struct termios tm;
	/* SHELL7 */
	return fd >= 0 && c && tcgetattr(fd, &tm) == 0 && (tm.c_lflag & ISIG) &&
	       (c == tm.c_cc[VINTR] || c == tm.c_cc[VQUIT] || c == tm.c_cc[VSUSP]);
}

bool shell_signal_drops(const struct out *o, bool pasting, int fd, unsigned char c)
{
	return (o->len || pasting) && shell_signal_char(fd, c); /* SHELL8 */
}

/* SHELL8. TCSAFLUSH on the master flushes the slave's input. Whether the program had
 * read the opening bracket is unknown: closing once too often does less harm than
 * leaving it in a paste. */
void out_drop(struct out *o, int fd)
{
	struct termios tm;
	if (!o->len || tcgetattr(fd, &tm) < 0)
		return;
	out_empty(o);
	tcflush(fd, TCOFLUSH);
	tcsetattr(fd, TCSAFLUSH, &tm);
	/* If the program got only part of a bracket, the ESC of the next one ends
	 * it. */
	o->brackets.seen = 0;
	if (o->brackets.open)
		out_write(o, fd, "\033[201~", 6);
}

/* Closes every fd from lo up except keep (or -1). close_range() needs Linux 5.9 and
 * glibc 2.34, and seccomp may refuse it. Without /proc either, go up to the hard
 * limit: an fd may lie above the soft one if that was lowered after it was opened.
 * 2^20 is the default of fs.nr_open. */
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

/* Reports an error on mwt's stderr (err, or -1); keeps errno. The child's SIGPIPE is
 * at its default: with nobody reading stderr it would kill the child. */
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

/* Like tell(), and shows the message in the window too, through the pty. */
static void say(int err, const char *what, const char *why)
{
	int e = errno;
	dprintf(2, "mwt: %s: %s\n", what, why);
	errno = e;
	tell(err, what, why);
}

/* SHELL15 */
static int exec_code(int e)
{
	return e == ENOENT ? 127 : 126;
}

/* SHELL12. A path that is not absolute is refused: SHELL=bash would run from the
 * directory mwt was started in. $SHELL is set to the shell that runs, as vim's :sh,
 * tmux and sudo -s start it. */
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
	/* SHELL14 */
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
	/* With IUTF8 the line discipline erases characters, not bytes. It is set
	 * before the fork: the first input needs it, and the shell may change it
	 * later (SHELL14). */
	struct termios tm;
	if (tcgetattr(slave, &tm) == 0) {
		tm.c_iflag |= IUTF8;
		tcsetattr(slave, TCSANOW, &tm);
	}
	c->pid = fork();
	if (c->pid < 0) {
		int e = errno; /* SHELL16 */
		close(slave);
		close(*pty);
		*pty = -1;
		errno = e;
		return false;
	}
	if (c->pid == 0) {
		close(*pty);
		/* Keep a copy of mwt's stderr for the error message, as the window
		 * closes at once. It is close-on-exec, so a shell that starts does
		 * not get it. */
		int err = fcntl(2, F_DUPFD_CLOEXEC, 3);
		/* If login_tty() fails, fd 2 is still mwt's stderr (SHELL15). */
		if (login_tty(slave) < 0) {
			tell(err >= 0 ? err : 2, "login_tty", strerror(errno));
			_exit(125);
		}
		setenv("TERM", term, 1); /* SHELL13 */
		setenv("COLORTERM", "truecolor", 1);
		unsetenv("LINES");
		unsetenv("COLUMNS");
		/* The shell must not inherit ignored signals: `mwt &` from sh
		 * ignores SIGINT and SIGQUIT (SHELL13). */
		for (int sig = 1; sig < NSIG; sig++)
			signal(sig, SIG_DFL);
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		/* Descriptors that mwt inherited are still open: only its own are
		 * CLOEXEC (SHELL13). */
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
	/* The child has only stopped (SHELL17). */
	if (r == c->pid && !WIFEXITED(st) && !WIFSIGNALED(st))
		return false;
	if (r == c->pid || (r < 0 && errno == ECHILD)) {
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
	/* SHELL9 */
	while (total < turn->max && (!total || now_ms() < end)) {
		if (!shell_left(turn)) {
			ssize_t n = read(fd, turn->buf, turn->cap);
			if (n < 0 && errno == EINTR) /* SHELL6 */
				continue;
			if (n < 0 && errno == EAGAIN) /* SHELL11 */
				break;
			if (n <= 0) {
				*gone = true; /* EOF or EIO */
				break;
			}
			turn->at = 0;
			turn->len = (size_t)n;
		}
		size_t k = turn->got(turn->ud, turn->buf + turn->at, turn->len - turn->at);
		turn->at += k;
		total += k;
		/* Pause after the first read too: the writer may share the CPU, and
		 * the next read would find nothing yet (SHELL10). */
		if (!shell_left(turn) && turn->len < SHELL_SHORT_READ && turn->pause_us > 0) {
			struct timespec ts = { 0, (long)turn->pause_us * 1000 };
			nanosleep(&ts, NULL);
		}
		if (rest && !shell_left(turn)) /* SHELL24 */
			break;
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
		/* Without a pidfd, poll() only sleeps (SHELL18). */
		struct pollfd p = { c->fd, POLLIN, 0 };
		poll(&p, 1, c->fd >= 0 ? (int)left : (int)MIN(left, WAIT_POLL_MS));
	}
}

void child_hangup(struct child *c, int *pty, int ms)
{
	/* Check before the pty closes: closing it sends a SIGHUP too, and that is
	 * also mwt's doing (SHELL19). */
	if (!child_gone(c))
		c->hung = true;
	if (*pty >= 0) {
		close(*pty);
		*pty = -1;
	}
	if (child_gone(c)) /* SHELL17 */
		return;
	kill(c->pid, SIGHUP);
	child_wait(c, ms);
}
