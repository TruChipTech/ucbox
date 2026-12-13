/* SPDX-License-Identifier: MIT */
/* init - process 1: start and supervise the system from /etc/inittab */
#include "libuc.h"
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <termios.h>

//group:system
//summary:system init (PID 1), reads /etc/inittab
//applet:init init_main
//usage:[-c FILE] [RUNLEVEL | q]
//usage:As process 1: run the /etc/inittab entries, keep services running,
//usage:reap orphans and shut the system down cleanly on request.
//usage:Run by a user it controls the running init:
//usage:  init 0  power off   init 6  reboot   init 1-5,S  change runlevel
//usage:  init q  reload /etc/inittab          init  (no argument) show runlevel
//usage:  -c FILE  check an inittab (default /etc/inittab), print the table
//usage:inittab line: ID:RUNLEVELS:ACTION:COMMAND   (sysvinit files work too)
//usage:Actions: sysinit boot bootwait wait once respawn askfirst ctrlaltdel
//usage:  shutdown restart initdefault (other sysvinit actions are ignored)
//usage:An ID naming a device (console, tty1, ttyS0) runs COMMAND on it;
//usage:a COMMAND starting with '-' is started as a login shell.
//usage:Signals: HUP reload, USR1 halt, USR2/PWR poweroff, TERM reboot,
//usage:QUIT run the restart entry, INT (Ctrl-Alt-Del) ctrlaltdel entries.
//applet:telinit init_main
//usage:RUNLEVEL | q
//usage:Tell the running ucbox init to change runlevel or reload inittab
//usage:(0 power off, 6 reboot, 1-5/S runlevels, q reload).
//example:init -c /etc/inittab              # validate before rebooting
//example:telinit q                         # reload after editing inittab
//example:init 6                            # reboot through init

enum {
	A_SYSINIT = 1, A_BOOT, A_BOOTWAIT, A_WAIT, A_ONCE, A_RESPAWN, A_ASKFIRST,
	A_CTRLALTDEL, A_SHUTDOWN, A_RESTART, A_INITDEFAULT
};
static const char *const anames[] = {
	"", "sysinit", "boot", "bootwait", "wait", "once", "respawn", "askfirst",
	"ctrlaltdel", "shutdown", "restart", "initdefault"
};
/* sysvinit actions that are accepted but have no effect here */
static const char *const ignored[] = {
	"off", "ondemand", "powerwait", "powerfail", "powerokwait",
	"powerfailnow", "kbrequest", NULL
};

#define REQ_FILE "/run/ucbox-init.request"
#define LEVEL_FILE "/run/ucbox-init.runlevel"

struct entry {
	struct entry *next;
	char id[32], levels[16];
	int action;
	char *cmd;
	pid_t pid;
	time_t started, hold;
	int fast, stale;
};

static struct entry *tab;
static char runlevel = 'N', deflevel = '3';
static int sysv_style;          /* inittab uses runlevel fields */
static sigset_t sigs;

static void msg(const char *fmt, ...)
{
	char buf[512];
	int n;
	va_list ap;
	n = snprintf(buf, sizeof(buf), "init: ");
	va_start(ap, fmt);
	n += vsnprintf(buf + n, sizeof(buf) - n - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
	buf[n++] = '\n';
	uc_write_all(2, buf, n);
}

/* ------------------------------------------------------------ inittab */

static char *trim(char *s)
{
	char *e;
	while (*s == ' ' || *s == '\t') s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r')) e--;
	*e = 0;
	return s;
}

static struct entry *add_entry(struct entry ***tail, const char *id,
			       const char *levels, int action, const char *cmd)
{
	struct entry *e = xzalloc(sizeof(*e));
	snprintf(e->id, sizeof(e->id), "%s", id);
	snprintf(e->levels, sizeof(e->levels), "%s", levels);
	e->action = action;
	e->cmd = xstrdup(cmd);
	**tail = e;
	*tail = &e->next;
	return e;
}

/* returns the parsed table, NULL if the file can't be opened; *errors
 * counts bad lines (reported on stderr) */
static struct entry *parse_tab(const char *path, int *errors, int *sysv, char *dl)
{
	FILE *f = fopen(path, "r");
	struct entry *head = NULL, **tail = &head;
	char *line = NULL;
	size_t cap = 0;
	int no = 0;

	*errors = 0;
	*sysv = 0;
	if (!f)
		return NULL;
	while (getline(&line, &cap, f) > 0) {
		char *s = trim(line), *f1, *f2, *f3, *f4;
		int a = 0, i;
		no++;
		if (!*s || *s == '#')
			continue;
		f1 = s;
		if (!(f2 = strchr(f1, ':')) || !(f3 = strchr(f2 + 1, ':')) ||
		    !(f4 = strchr(f3 + 1, ':'))) {
			fprintf(stderr, "init: %s:%d: expected ID:RUNLEVELS:ACTION:COMMAND\n", path, no);
			(*errors)++;
			continue;
		}
		*f2++ = 0;
		*f3++ = 0;
		*f4++ = 0;
		f1 = trim(f1); f2 = trim(f2); f3 = trim(f3); f4 = trim(f4);
		for (i = 1; i < (int)ARRAY_SIZE(anames); i++)
			if (!strcmp(f3, anames[i])) a = i;
		if (!a) {
			for (i = 0; ignored[i]; i++)
				if (!strcmp(f3, ignored[i])) break;
			if (!ignored[i]) {
				fprintf(stderr, "init: %s:%d: unknown action '%s'\n", path, no, f3);
				(*errors)++;
			}
			continue;
		}
		if (a == A_INITDEFAULT) {
			if (*f2) *dl = f2[0];
			*sysv = 1;
			continue;
		}
		if (!*f4) {
			fprintf(stderr, "init: %s:%d: missing command\n", path, no);
			(*errors)++;
			continue;
		}
		if (*f2 && a != A_SYSINIT && a != A_BOOT && a != A_BOOTWAIT)
			*sysv = 1;
		add_entry(&tail, f1, f2, a, f4);
	}
	free(line);
	fclose(f);
	return head;
}

static struct entry *default_tab(void)
{
	struct entry *head = NULL, **tail = &head;
	add_entry(&tail, "", "", A_SYSINIT, "/etc/init.d/rcS");
	add_entry(&tail, "", "", A_ASKFIRST, "-/bin/sh");
	add_entry(&tail, "", "", A_CTRLALTDEL, "/sbin/reboot");
	add_entry(&tail, "", "", A_RESTART, "/sbin/init");
	return head;
}

static void load_tab(int reload)
{
	int errors, sysv;
	char dl = deflevel;
	struct entry *n = parse_tab("/etc/inittab", &errors, &sysv, &dl), *e, *o;

	if (!n && !reload) {
		msg("no /etc/inittab, using built-in defaults");
		tab = default_tab();
		return;
	}
	if (!n && reload) {
		msg("cannot read /etc/inittab, keeping the current table");
		return;
	}
	/* carry running processes over to identical new entries */
	for (e = n; e; e = e->next)
		for (o = tab; o; o = o->next)
			if (o->pid && !strcmp(o->id, e->id) && o->action == e->action &&
			    !strcmp(o->cmd, e->cmd)) {
				e->pid = o->pid;
				e->started = o->started;
				o->pid = 0;
			}
	/* processes of removed entries keep running but are not respawned */
	{
		struct entry **tail = &n;
		while (*tail)
			tail = &(*tail)->next;
		for (o = tab; o; o = e) {
			e = o->next;
			if (o->pid) {
				o->stale = 1;
				o->next = NULL;
				*tail = o;
				tail = &o->next;
			}
		}
	}
	tab = n;
	sysv_style = sysv;
	deflevel = dl;
}

/* ------------------------------------------------------------ processes */

/* an ID naming a character device (tty1, ttyS0, /dev/console) selects
 * the terminal; other IDs (sysvinit style "co", "l3") leave PATH alone */
static int is_tty_id(const char *id, char *path, size_t n)
{
	struct stat st;
	char p[64];
	if (!*id || strchr(id, ' '))
		return 0;
	snprintf(p, sizeof(p), id[0] == '/' ? "%s" : "/dev/%s", id);
	if (stat(p, &st) < 0 || !S_ISCHR(st.st_mode))
		return 0;
	snprintf(path, n, "%s", p);
	return 1;
}

static NORETURN void exec_cmd(const char *cmd)
{
	char *argv[64], *buf, *p, *name;
	int argc = 0, login = cmd[0] == '-';
	const char *c = login ? cmd + 1 : cmd;

	if (strpbrk(c, "~`!$^&*()=|\\{}[];\"'<>?")) {
		argv[argc++] = "/bin/sh";
		argv[argc++] = "-c";
		argv[argc++] = xasprintf("exec %s", c);
	} else {
		buf = xstrdup(c);
		for (p = strtok(buf, " \t"); p && argc < 63; p = strtok(NULL, " \t"))
			argv[argc++] = p;
	}
	argv[argc] = NULL;
	name = argv[0];
	if (login)
		argv[0] = xasprintf("-%s", uc_basename(name));
	if (strchr(name, '/'))
		execv(name, argv);
	else
		execvp(name, argv);
	msg("cannot run '%s': %s", name, strerror(errno));
	_exit(127);
}

static void child_setup(const char *id)
{
	struct sigaction sa;
	char tty[64] = "/dev/console";
	int fd, i;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_DFL;
	for (i = 1; i < 32; i++)
		sigaction(i, &sa, NULL);
	sigprocmask(SIG_UNBLOCK, &sigs, NULL);
	setsid();
	is_tty_id(id, tty, sizeof(tty));
	fd = open(tty, O_RDWR | O_NOCTTY);
	if (fd < 0)
		fd = open("/dev/null", O_RDWR);
	if (fd >= 0) {
		ioctl(fd, TIOCSCTTY, 0);
		for (i = 0; i < 3; i++)
			dup2(fd, i);
		if (fd > 2)
			close(fd);
	}
	if (isatty(0)) {
		struct termios t;
		if (tcgetattr(0, &t) == 0) {
			t.c_lflag |= ICANON | ECHO | ECHOE | ISIG;
			t.c_iflag |= ICRNL;
			t.c_oflag |= OPOST | ONLCR;
			tcsetattr(0, TCSANOW, &t);
		}
	}
}

static pid_t spawn(struct entry *e)
{
	pid_t pid = fork();
	if (pid < 0) {
		msg("fork failed: %s", strerror(errno));
		return -1;
	}
	if (pid == 0) {
		child_setup(e->id);
		if (e->action == A_ASKFIRST) {
			char c;
			static const char ask[] = "\nPlease press Enter to activate this console. ";
			uc_write_all(1, ask, sizeof(ask) - 1);
			while (read(0, &c, 1) == 1 && c != '\n')
				;
		}
		exec_cmd(e->cmd);
	}
	e->pid = pid;
	e->started = time(NULL);
	return pid;
}

static void child_exited(pid_t pid)
{
	struct entry *e;
	time_t now = time(NULL);
	for (e = tab; e; e = e->next) {
		if (e->pid != pid)
			continue;
		e->pid = 0;
		if (e->action != A_RESPAWN && e->action != A_ASKFIRST)
			return;
		if (now - e->started < 2) {
			if (++e->fast >= 5) {
				msg("'%s' is respawning too fast, waiting 5 seconds", e->cmd);
				e->hold = now + 5;
				e->fast = 0;
			}
		} else {
			e->fast = 0;
		}
		return;
	}
}

static void reap(void)
{
	pid_t p;
	int st;
	while ((p = waitpid(-1, &st, WNOHANG)) > 0)
		child_exited(p);
}

static void wait_for(pid_t pid)
{
	int st;
	for (;;) {
		pid_t r = waitpid(-1, &st, 0);
		if (r < 0 && errno == EINTR)
			continue;
		if (r < 0)
			return;
		child_exited(r);
		if (r == pid)
			return;
	}
}

static int in_level(const struct entry *e, char rl)
{
	return !e->levels[0] || strchr(e->levels, rl) ||
	       (rl == 'S' && strchr(e->levels, 's'));
}

static void run_action(int action, int wait)
{
	struct entry *e;
	for (e = tab; e; e = e->next)
		if (e->action == action && !e->stale) {
			pid_t p = spawn(e);
			if (wait && p > 0)
				wait_for(p);
		}
}

/* ------------------------------------------------------------ shutdown */

static void kill_all(void)
{
	int i;
	struct entry *e;
	for (e = tab; e; e = e->next)
		e->stale = 1;           /* nothing respawns from here on */
	sync();
	kill(-1, SIGTERM);
	msg("sent SIGTERM to all processes");
	for (i = 0; i < 20; i++) {  /* up to 2 s for a clean exit */
		while (waitpid(-1, NULL, WNOHANG) > 0) ;
		if (kill(-1, 0) < 0 && errno == ESRCH)
			break;
		uc_sleep(0.1);
	}
	kill(-1, SIGKILL);
	msg("sent SIGKILL to all processes");
	for (i = 0; i < 10 && waitpid(-1, NULL, WNOHANG) >= 0; i++)
		uc_sleep(0.05);
	for (e = tab; e; e = e->next)
		e->stale = 0, e->pid = 0;
}

/* unmount everything except the kernel filesystems init still needs,
 * newest first, then make / read-only */
static void unmount_all(void)
{
	FILE *f = fopen("/proc/mounts", "r");
	struct uc_mnt m;
	char *buf = NULL, **d = NULL;
	size_t cap = 0;
	int n = 0;

	if (f) {
		while (uc_mnt_next(f, &m, &buf, &cap) == 0) {
			d = xrealloc(d, sizeof(char *) * (n + 1));
			d[n++] = xstrdup(m.dir);
		}
		fclose(f);
	}
	sync();
	while (n-- > 0) {
		if (!strcmp(d[n], "/") || !strcmp(d[n], "/proc") ||
		    !strcmp(d[n], "/sys") || !strcmp(d[n], "/dev"))
			continue;
		if (umount2(d[n], 0) < 0)
			mount(NULL, d[n], NULL, MS_REMOUNT | MS_RDONLY, NULL);
	}
	mount(NULL, "/", NULL, MS_REMOUNT | MS_RDONLY, NULL);
	sync();
}

static void enter_runlevel(char rl);

static NORETURN void shutdown_system(int how, int from_level)
{
	static const char *what[] = { "halt", "power off", "reboot" };
	int cmd = how == 0 ? RB_HALT_SYSTEM : how == 1 ? RB_POWER_OFF : RB_AUTOBOOT;

	/* sysvinit style: run the scripts of runlevel 0 or 6 first */
	if (sysv_style && !from_level) {
		char rl = how == 2 ? '6' : '0';
		struct entry *e;
		for (e = tab; e; e = e->next)
			if (e->levels[0] && strchr(e->levels, rl)) {
				enter_runlevel(rl);
				break;
			}
	}
	msg("the system is going down for %s", what[how]);
	run_action(A_SHUTDOWN, 1);   /* e.g. rcK: stop services */
	kill_all();
	unmount_all();
	msg("requesting system %s", what[how]);
	uc_sleep(0.2);
	reboot(cmd);
	if (errno == EPERM) {
		/* not allowed to reboot: we are the init of a container */
		msg("not permitted to %s (container?), exiting", what[how]);
		exit(0);
	}
	msg("reboot() failed: %s", strerror(errno));
	for (;;)
		pause();
}

static void save_level(char prev, char cur)
{
	int fd = open(LEVEL_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		char b[4] = { prev, ' ', cur, '\n' };
		uc_write_all(fd, b, 4);
		close(fd);
	}
}

static void enter_runlevel(char rl)
{
	struct entry *e;
	char prev = runlevel;
	if (rl >= 'a' && rl <= 'z') rl -= 32;
	runlevel = rl;
	save_level(prev, rl);
	if (prev != 'N')
		msg("switching to runlevel %c", rl);
	/* stop services that don't belong to the new runlevel: TERM, then
	 * KILL whatever is still running after 3 seconds */
	{
		int n = 0, i;
		for (e = tab; e; e = e->next)
			if ((e->action == A_RESPAWN || e->action == A_ASKFIRST) && e->pid &&
			    !in_level(e, rl)) {
				kill(e->pid, SIGTERM);
				e->stale = 1;
				n++;
			}
		for (i = 0; n && i < 30; i++) {
			reap();
			for (n = 0, e = tab; e; e = e->next)
				if (e->stale && e->pid) n++;
			if (n) uc_sleep(0.1);
		}
		for (e = tab; e; e = e->next)
			if (e->stale && e->pid) {
				kill(e->pid, SIGKILL);
				wait_for(e->pid);
			}
	}
	for (e = tab; e; e = e->next) {
		if (!in_level(e, rl) || e->stale)
			continue;
		if (e->action == A_WAIT) {
			pid_t p = spawn(e);
			if (p > 0) wait_for(p);
		} else if (e->action == A_ONCE) {
			spawn(e);
		}
	}
	for (e = tab; e; e = e->next)
		if (e->stale && !e->pid)
			e->stale = 0;
	if (rl == '0')
		shutdown_system(1, 1);
	if (rl == '6')
		shutdown_system(2, 1);
}

static time_t respawn(void)
{
	struct entry *e;
	time_t now = time(NULL), next = 0;
	for (e = tab; e; e = e->next) {
		if ((e->action != A_RESPAWN && e->action != A_ASKFIRST) || e->pid ||
		    e->stale || !in_level(e, runlevel))
			continue;
		if (now >= e->hold)
			spawn(e);
		else if (!next || e->hold < next)
			next = e->hold;
	}
	return next;
}

static void handle_request(void)
{
	char b[4] = "";
	int fd = open(REQ_FILE, O_RDONLY);
	if (fd < 0)
		return;
	if (read(fd, b, 1) == 1) {
		unlink(REQ_FILE);
		close(fd);
		enter_runlevel(b[0]);
		return;
	}
	close(fd);
	unlink(REQ_FILE);
}

static void restart(void)
{
	struct entry *e;
	for (e = tab; e; e = e->next)
		if (e->action == A_RESTART)
			break;
	if (!e) {
		msg("no restart entry in inittab");
		return;
	}
	msg("restarting: %s", e->cmd);
	run_action(A_SHUTDOWN, 1);
	kill_all();
	sigprocmask(SIG_UNBLOCK, &sigs, NULL);
	exec_cmd(e->cmd);
}

/* ------------------------------------------------------------ front ends */

static int check(const char *path)
{
	int errors, sysv, n = 0;
	char dl = '3';
	struct entry *t = parse_tab(path, &errors, &sysv, &dl), *e;
	if (!t && errno) {
		uc_pwarn("%s", path);
		return 1;
	}
	printf("%-10s %-8s %-11s %s\n", "ID", "LEVELS", "ACTION", "COMMAND");
	for (e = t; e; e = e->next, n++)
		printf("%-10s %-8s %-11s %s\n", *e->id ? e->id : "-",
		       *e->levels ? e->levels : "-", anames[e->action], e->cmd);
	printf("%d entries, ", n);
	if (sysv)
		printf("sysvinit format, default runlevel %c, ", dl);
	else
		printf("ucbox format, ");
	printf("%d error%s\n", errors, errors == 1 ? "" : "s");
	return errors ? 1 : 0;
}

static int same_binary_as_pid1(void)
{
	char a[PATH_MAX], b[PATH_MAX];
	ssize_t x = readlink("/proc/1/exe", a, sizeof(a) - 1);
	ssize_t y = readlink("/proc/self/exe", b, sizeof(b) - 1);
	if (x < 0 || y < 0)
		return -1;   /* unknown (e.g. no permission) */
	a[x] = b[y] = 0;
	return !strcmp(a, b);
}

static int telinit(const char *arg)
{
	int sig = 0;
	char c;

	if (!arg) {
		char *s = uc_read_file(LEVEL_FILE, NULL);
		if (!s) {
			uc_warn("runlevel unknown (is ucbox init running?)");
			return 1;
		}
		fputs(s, stdout);
		free(s);
		return 0;
	}
	if (strlen(arg) != 1 || !strchr("0123456qQsS", arg[0]))
		return uc_usage();
	if (same_binary_as_pid1() != 1) {
		char *comm = uc_read_file("/proc/1/comm", NULL);
		uc_warn("process 1 is not ucbox init (%s)", comm ? strtok(comm, "\n") : "?");
		return 1;
	}
	c = arg[0];
	if (c == '0') sig = SIGUSR2;
	else if (c == '6') sig = SIGTERM;
	else if (c == 'q' || c == 'Q') sig = SIGHUP;
	else {
		int fd = open(REQ_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd < 0 || uc_write_all(fd, &c, 1) < 0)
			uc_pdie("%s", REQ_FILE);
		close(fd);
		sig = SIGHUP;
	}
	if (kill(1, sig) < 0)
		uc_pdie("cannot signal init");
	return 0;
}

int init_main(int argc, char **argv)
{
	struct sigaction sa;
	int i, fd;

	if (getpid() != 1 || !strcmp(applet_name, "telinit")) {
		int c;
		while ((c = getopt(argc, argv, "c::")) != -1) {
			if (c == 'c')
				return check(optarg ? optarg : (optind < argc ? argv[optind] : "/etc/inittab"));
			return uc_usage();
		}
		return telinit(optind < argc ? argv[optind] : NULL);
	}

	/* ---- we are process 1 ---- */
	umask(022);
	if (chdir("/") < 0) { /* keep going */ }
	setsid();
	fd = open("/dev/console", O_RDWR | O_NOCTTY);
	if (fd < 0)
		fd = open("/dev/null", O_RDWR);
	if (fd >= 0) {
		for (i = 0; i < 3; i++) dup2(fd, i);
		if (fd > 2) close(fd);
	}
	setenv("PATH", "/sbin:/usr/sbin:/bin:/usr/bin", 1);
	setenv("SHELL", "/bin/sh", 1);
	setenv("HOME", "/", 0);
	if (!getenv("TERM")) setenv("TERM", "linux", 1);
	reboot(RB_DISABLE_CAD);   /* Ctrl-Alt-Del sends us SIGINT */

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_IGN;
	sigaction(SIGTSTP, &sa, NULL);
	sigaction(SIGTTOU, &sa, NULL);
	sigaction(SIGTTIN, &sa, NULL);
	sigaction(SIGPIPE, &sa, NULL);
	sigemptyset(&sigs);
	sigaddset(&sigs, SIGCHLD); sigaddset(&sigs, SIGHUP); sigaddset(&sigs, SIGINT);
	sigaddset(&sigs, SIGQUIT); sigaddset(&sigs, SIGTERM); sigaddset(&sigs, SIGUSR1);
	sigaddset(&sigs, SIGUSR2); sigaddset(&sigs, SIGPWR);
	sigprocmask(SIG_BLOCK, &sigs, NULL);

	msg("ucbox init " UC_VERSION " starting");
	load_tab(0);
	/* kernel command line words: single, S, 1-5 select the runlevel */
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "single") || !strcmp(argv[i], "S") || !strcmp(argv[i], "s"))
			deflevel = 'S';
		else if (argv[i][0] >= '1' && argv[i][0] <= '5' && !argv[i][1])
			deflevel = argv[i][0];
	}
	run_action(A_SYSINIT, 1);
	run_action(A_BOOTWAIT, 1);
	run_action(A_BOOT, 0);
	enter_runlevel(deflevel);

	for (;;) {
		siginfo_t si;
		struct timespec ts = { 3600, 0 };
		time_t next;
		int sig;

		reap();
		next = respawn();
		if (next) {
			time_t now = time(NULL);
			ts.tv_sec = next > now ? next - now : 1;
		}
		sig = sigtimedwait(&sigs, &si, &ts);
		switch (sig) {
		case SIGHUP:
			msg("reloading /etc/inittab");
			load_tab(1);
			handle_request();
			break;
		case SIGINT: run_action(A_CTRLALTDEL, 0); break;
		case SIGQUIT: restart(); break;
		case SIGUSR1: shutdown_system(0, 0);
		case SIGUSR2: case SIGPWR: shutdown_system(1, 0);
		case SIGTERM: shutdown_system(2, 0);
		default: break;
		}
	}
}
