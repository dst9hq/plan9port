#define _GNU_SOURCE
#include <u.h>
#define NOPLAN9DEFINES
#include <libc.h>
#include <thread.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <termios.h>
#include "vtpty.h"

enum {
	Inputsize = 64*1024,
};

struct Vtlaunch {
	char *dir;
	char **argv;
	char **env;
	char **paths;
	char **shargv;
};

struct Vtpty {
	Lock lk;
	int master;
	int wake;
	int pid;
	int closing;
	int closed;
	int rows;
	int cols;
	int sizechanged;
	int start;
	int end;
	char input[Inputsize];
};

enum {
	Controllingtty,
	Redirecttty,
	Changedir,
	Execcommand,
};

typedef struct ChildError ChildError;
struct ChildError {
	int stage;
	int error;
};

static void
freeargv(char **argv)
{
	int i;

	if(argv != nil){
		for(i = 0; argv[i] != nil; i++)
			free(argv[i]);
		free(argv);
	}
}

static void
freelaunch(Vtlaunch *l)
{
	free(l->dir);
	freeargv(l->argv);
	freeargv(l->env);
	freeargv(l->paths);
	free(l->shargv);
	free(l);
}

static char**
childenv(char *dir)
{
	char **env;
	int i, n;

	for(n = 0; environ[n] != nil; n++)
		;
	env = calloc(n+5, sizeof *env);
	if(env == nil)
		return nil;
	n = 0;
	for(i = 0; environ[i] != nil; i++){
		if(strncmp(environ[i], "TERM=", 5) == 0 ||
		   strncmp(environ[i], "TERM_PROGRAM=", 13) == 0 ||
		   strncmp(environ[i], "termprog=", 9) == 0 ||
		   strncmp(environ[i], "PWD=", 4) == 0 ||
		   strncmp(environ[i], "LINES=", 6) == 0 ||
		   strncmp(environ[i], "COLUMNS=", 8) == 0)
			continue;
		env[n] = strdup(environ[i]);
		if(env[n++] == nil)
			goto Fail;
	}
	env[n] = strdup("TERM=xterm");
	if(env[n++] == nil)
		goto Fail;
	env[n] = strdup("TERM_PROGRAM=vt");
	if(env[n++] == nil)
		goto Fail;
	env[n] = strdup("termprog=vt");
	if(env[n++] == nil)
		goto Fail;
	env[n] = smprint("PWD=%s", dir);
	if(env[n] == nil)
		goto Fail;
	return env;

Fail:
	freeargv(env);
	return nil;
}

static char**
execpaths(char *cmd)
{
	char **paths;
	const char *path, *end;
	int n, i, explicit;

	explicit = strchr(cmd, '/') != nil;
	path = getenv("PATH");
	if(path == nil)
		path = "/bin:/usr/bin";
	n = 1;
	if(!explicit)
		for(end = path; *end; end++)
			if(*end == ':')
				n++;
	paths = calloc(n+1, sizeof *paths);
	if(paths == nil)
		return nil;
	for(i = 0; i < n; i++){
		end = strchr(path, ':');
		if(end == nil)
			end = path + strlen(path);
		if(explicit || end == path)
			paths[i] = strdup(cmd);
		else
			paths[i] = smprint("%.*s/%s", (int)(end - path), path, cmd);
		if(paths[i] == nil){
			freeargv(paths);
			return nil;
		}
		if(*end == ':')
			path = end + 1;
	}
	return paths;
}

/* Acme prepares the environment before handing launch off to the PTY proc. */
Vtlaunch*
vtptyprepare(char *dir, char **argv)
{
	Vtlaunch *l;
	char *shell, *rc, *defaultargv[3];
	int i, argc;

	l = calloc(1, sizeof *l);
	if(l == nil){
		werrstr("out of memory");
		return nil;
	}
	rc = nil;
	if(argv[0] == nil){
		shell = getenv("SHELL");
		if(shell == nil || *shell == 0){
			rc = unsharp("#9/bin/rc");
			if(rc == nil)
				goto Fail;
			shell = rc;
		}
		defaultargv[0] = shell;
		defaultargv[1] = "-i";
		defaultargv[2] = nil;
		argv = defaultargv;
	}
	for(argc = 0; argv[argc] != nil; argc++)
		;
	l->dir = strdup(dir);
	l->argv = calloc(argc+1, sizeof *l->argv);
	l->shargv = calloc(argc+2, sizeof *l->shargv);
	l->env = childenv(dir);
	l->paths = execpaths(argv[0]);
	if(l->dir == nil || l->argv == nil || l->shargv == nil ||
	   l->env == nil || l->paths == nil)
		goto Fail;
	for(i = 0; i < argc; i++){
		l->argv[i] = strdup(argv[i]);
		if(l->argv[i] == nil)
			goto Fail;
	}
	l->shargv[0] = "/bin/sh";
	for(i = 1; i < argc; i++)
		l->shargv[i+1] = l->argv[i];
	free(rc);
	return l;

Fail:
	free(rc);
	freelaunch(l);
	werrstr("out of memory");
	return nil;
}

/* The child of a multithreaded Acme calls only async-signal-safe operations
 * before exec. Search the PATH candidates the parent prepared. */
static void
childerror(int fd, int stage)
{
	ChildError e;
	int n;

	e.stage = stage;
	e.error = errno;
	do
		n = write(fd, &e, sizeof e);
	while(n < 0 && errno == EINTR);
	_exit(127);
}

static void
childclosefds(int keep, long maxfd)
{
	int i;

#ifdef SYS_close_range
	if((keep == 3 || syscall(SYS_close_range, 3U, (unsigned)keep-1, 0U) == 0) &&
	   syscall(SYS_close_range, (unsigned)keep+1, ~0U, 0U) == 0)
		return;
#endif
	for(i = 3; i < maxfd; i++)
		if(i != keep)
			close(i);
}

static void
execchild(Vtlaunch *l, int slave, int errfd, long maxfd)
{
	int i, denied;
	struct sigaction sa = {0};
	sigset_t empty;

	if(setsid() < 0 || ioctl(slave, TIOCSCTTY, 0) < 0)
		childerror(errfd, Controllingtty);
	for(i = 0; i < 3; i++){
		if(i == slave){
			if(fcntl(i, F_SETFD, 0) < 0)
				childerror(errfd, Redirecttty);
		}else if(dup2(slave, i) < 0)
			childerror(errfd, Redirecttty);
	}
	childclosefds(errfd, maxfd);
	if(chdir(l->dir) < 0)
		childerror(errfd, Changedir);

	sa.sa_handler = SIG_DFL;
	sigemptyset(&sa.sa_mask);
	for(i = 1; i < NSIG; i++)
		if(i != SIGKILL && i != SIGSTOP)
			sigaction(i, &sa, nil);
	sigemptyset(&empty);
	sigprocmask(SIG_SETMASK, &empty, nil);

	denied = 0;
	for(i = 0; l->paths[i] != nil; i++){
		execve(l->paths[i], l->argv, l->env);
		switch(errno){
		case ENOEXEC:
			l->shargv[1] = l->paths[i];
			execve("/bin/sh", l->shargv, l->env);
			childerror(errfd, Execcommand);
			break;
		case EACCES:
			denied = 1;
			break;
		case ENOENT:
		case ENOTDIR:
			break;
		default:
			childerror(errfd, Execcommand);
		}
	}
	if(denied)
		errno = EACCES;
	else
		errno = ENOENT;
	childerror(errfd, Execcommand);
}

static void
reapchild(void *arg)
{
	int pid, status, n;

	pid = (int)(intptr_t)arg;
	do
		n = waitpid(pid, &status, 0);
	while(n < 0 && errno == EINTR);
}

static void
closefd(int fd)
{
	if(fd >= 0)
		close(fd);
}

Vtpty*
vtptyopen(Vtlaunch *l, int rows, int cols)
{
	Vtpty *t;
	struct winsize ws = {0};
	struct termios mode;
	sigset_t all, old;
	int master, slave, wake, errfd[2], pid, n, err;
	long maxfd;
	char path[256];
	char *what;
	ChildError e;

	master = slave = wake = errfd[0] = errfd[1] = -1;
	t = calloc(1, sizeof *t);
	what = "allocating terminal";
	if(t == nil)
		goto Fail;
	what = "opening PTY master";
	master = posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
	if(master < 0)
		goto Fail;
	if(grantpt(master) < 0 || unlockpt(master) < 0)
		goto Fail;
	n = ptsname_r(master, path, sizeof path);
	if(n != 0){
		errno = n;
		goto Fail;
	}
	what = "opening PTY slave";
	slave = open(path, O_RDWR|O_NOCTTY|O_CLOEXEC);
	if(slave < 0)
		goto Fail;
	what = "configuring PTY slave";
	if(tcgetattr(slave, &mode) < 0)
		goto Fail;
	mode.c_iflag |= IUTF8;
	if(tcsetattr(slave, TCSANOW, &mode) < 0)
		goto Fail;
	ws.ws_row = rows;
	ws.ws_col = cols;
	if(ioctl(slave, TIOCSWINSZ, &ws) < 0)
		goto Fail;
	what = "creating PTY wake descriptor";
	wake = eventfd(0, EFD_NONBLOCK|EFD_CLOEXEC);
	if(wake < 0)
		goto Fail;
	what = "creating launch error pipe";
	if(pipe2(errfd, O_CLOEXEC) < 0)
		goto Fail;
	if(errfd[1] < 3){
		n = fcntl(errfd[1], F_DUPFD_CLOEXEC, 3);
		if(n < 0)
			goto Fail;
		close(errfd[1]);
		errfd[1] = n;
	}

	what = "starting PTY child";
	maxfd = sysconf(_SC_OPEN_MAX);
	if(maxfd < 0)
		maxfd = 1024;
	sigfillset(&all);
	n = pthread_sigmask(SIG_BLOCK, &all, &old);
	if(n != 0){
		errno = n;
		goto Fail;
	}
	pid = fork();
	err = errno;
	if(pid == 0)
		execchild(l, slave, errfd[1], maxfd);
	pthread_sigmask(SIG_SETMASK, &old, nil);
	if(pid < 0){
		errno = err;
		goto Fail;
	}

	close(slave);
	slave = -1;
	close(errfd[1]);
	errfd[1] = -1;
	do
		n = read(errfd[0], &e, sizeof e);
	while(n < 0 && errno == EINTR);
	if(n != 0){
		err = n < 0 ? errno : EIO;
		if(n == sizeof e){
			err = e.error;
			switch(e.stage){
			case Controllingtty:
				what = "setting controlling terminal";
				break;
			case Redirecttty:
				what = "redirecting terminal";
				break;
			case Changedir:
				what = l->dir;
				break;
			case Execcommand:
				what = l->argv[0];
				break;
			}
		}else
			kill(pid, SIGKILL);
		reapchild((void*)(intptr_t)pid);
		errno = err;
		goto Fail;
	}
	close(errfd[0]);
	freelaunch(l);
	t->master = master;
	t->wake = wake;
	t->pid = pid;
	t->rows = rows;
	t->cols = cols;
	return t;

Fail:
	err = errno;
	werrstr("%s: %s", what, strerror(err));
	closefd(errfd[0]);
	closefd(errfd[1]);
	closefd(wake);
	closefd(slave);
	closefd(master);
	free(t);
	freelaunch(l);
	return nil;
}

static void
wakeworker(Vtpty *t)
{
	int n;

	do
		n = eventfd_write(t->wake, 1);
	while(n < 0 && errno == EINTR);
}

int
vtptywrite(Vtpty *t, const char *s, int n)
{
	lock(&t->lk);
	if(t->closing || t->closed || n < 0 ||
	   n > sizeof t->input - (t->end - t->start)){
		unlock(&t->lk);
		return -1;
	}
	if(t->end+n > sizeof t->input){
		memmove(t->input, t->input + t->start, t->end - t->start);
		t->end -= t->start;
		t->start = 0;
	}
	memmove(t->input + t->end, s, n);
	t->end += n;
	wakeworker(t);
	unlock(&t->lk);
	return n;
}

void
vtptysize(Vtpty *t, int rows, int cols)
{
	lock(&t->lk);
	if(!t->closing && !t->closed && (rows != t->rows || cols != t->cols)){
		t->rows = rows;
		t->cols = cols;
		t->sizechanged = 1;
		wakeworker(t);
	}
	unlock(&t->lk);
}

void
vtptyhangup(Vtpty *t)
{
	lock(&t->lk);
	if(!t->closed && !t->closing){
		t->closing = 1;
		wakeworker(t);
	}
	unlock(&t->lk);
}

static void
finish(Vtpty *t)
{
	int closing, pid, status, n;

	lock(&t->lk);
	closing = t->closing;
	t->closed = 1;
	pid = t->pid;
	unlock(&t->lk);
	close(t->master);
	close(t->wake);
	/* The master close hangs up the foreground job. Also notify the
	 * session leader, which can have a different process group. */
	if(closing){
		kill(-pid, SIGHUP);
		kill(-pid, SIGCONT);
	}
	do
		n = waitpid(pid, &status, WNOHANG);
	while(n < 0 && errno == EINTR);
	if(n == 0)
		proccreate(reapchild, (void*)(intptr_t)pid, 16384);
}

/* Only the PTY proc calls this function. It owns these descriptors until EOF. */
int
vtptyread(Vtpty *t, char *buf, int size)
{
	struct pollfd fds[2];
	struct winsize ws = {0};
	eventfd_t count;
	int n;

	fds[0].fd = t->master;
	fds[1].fd = t->wake;
	fds[1].events = POLLIN;
	for(;;){
		lock(&t->lk);
		if(t->closing){
			unlock(&t->lk);
			break;
		}
		if(t->sizechanged){
			ws.ws_row = t->rows;
			ws.ws_col = t->cols;
			t->sizechanged = 0;
			ioctl(t->master, TIOCSWINSZ, &ws);
		}
		fds[0].events = POLLIN;
		if(t->end > t->start){
			n = write(t->master, t->input + t->start, t->end - t->start);
			if(n > 0)
				t->start += n;
			else if(n < 0 && errno != EAGAIN && errno != EINTR)
				t->start = t->end;
			if(t->start == t->end)
				t->start = t->end = 0;
			else
				fds[0].events |= POLLOUT;
		}
		unlock(&t->lk);

		n = poll(fds, nelem(fds), -1);
		if(n < 0){
			if(errno == EINTR)
				continue;
			break;
		}
		if(fds[1].revents & POLLIN){
			do
				n = eventfd_read(t->wake, &count);
			while(n < 0 && errno == EINTR);
		}
		if(fds[0].revents & (POLLIN|POLLHUP|POLLERR|POLLNVAL)){
			n = read(t->master, buf, size);
			if(n > 0)
				return n;
			if(n < 0 && (errno == EINTR || errno == EAGAIN))
				continue;
			/* Linux PTYs report EIO when the last slave closes. */
			break;
		}
	}
	finish(t);
	return 0;
}

void
vtptyfree(Vtpty *t)
{
	free(t);
}
