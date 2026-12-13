/* SPDX-License-Identifier: MIT */
/* mdev - create and remove device nodes in /dev */
#include "libuc.h"
#include <dirent.h>
#include <grp.h>
#include <pwd.h>
#include <regex.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/sysmacros.h>
#include <stdint.h>
#include <sys/wait.h>

/* kernel uevent netlink ABI (kept here: libc headers may lack linux/) */
#define UC_NETLINK_KOBJECT_UEVENT 15
struct uc_sockaddr_nl {
	sa_family_t nl_family;
	unsigned short nl_pad;
	uint32_t nl_pid;
	uint32_t nl_groups;
};

//group:system
//summary:device manager: populate /dev, handle hotplug
//applet:mdev mdev_main
//usage:[-s] [-d [-f]] [-n] [-v] [-c FILE] [-D DIR]
//usage:Create device nodes from sysfs and kernel events, using the rules
//usage:in /etc/mdev.conf (owner, mode, renaming, commands).
//usage:  -s       scan /sys and create nodes for all existing devices
//usage:  -d       daemon: listen for kernel events (netlink) and handle them
//usage:  -f       with -d, stay in the foreground
//usage:  -n       dry run: print what would be done
//usage:  -v       print every action
//usage:  -c FILE  rules file (default /etc/mdev.conf)
//usage:  -D DIR   device directory (default /dev)
//usage:Without -s or -d, handles one event from the environment (for use
//usage:as /proc/sys/kernel/hotplug). On "add" events with a MODALIAS,
//usage:/sbin/modprobe is run when present.
//usage:mdev.conf line:  [-][$VAR=]REGEX  USER:GROUP  MODE  [=PATH|>PATH|!]  [@|$|*CMD]
//usage:  REGEX matches the whole device name ($VAR=REGEX an event variable);
//usage:  =PATH moves the node, >PATH moves it and links the old name,
//usage:  ! creates no node; @CMD runs after creation, $CMD before
//usage:  removal, *CMD both (with $MDEV and $ACTION set). A leading '-'
//usage:  keeps matching later rules. First match wins.
//example:mdev -s                            # coldplug at boot
//example:mdev -d -s                         # coldplug, then handle hotplug events
//example:mdev -s -n                         # show what would be created
//example:echo /sbin/mdev > /proc/sys/kernel/hotplug

struct rule {
	int more;
	char *var;
	regex_t vre, re;
	uid_t uid;
	gid_t gid;
	mode_t mode;
	char op;            /* 0, '=', '>', '!' */
	char *path;
	char ctype;         /* 0, '@', '$', '*' */
	char *cmd;
};

struct ev {
	const char *action, *devpath, *subsystem, *devname, *major, *minor, *modalias;
	char **env;
};

static struct rule *rules;
static int nrules, dry, verbose;
static const char *devdir = "/dev";

/* ------------------------------------------------------------ rules */

static void parse_rules(const char *file)
{
	FILE *f = fopen(file, "r");
	char *line = NULL;
	size_t cap = 0;
	int no = 0;

	if (!f)
		return;    /* no rules: defaults for everything */
	while (getline(&line, &cap, f) > 0) {
		char *p = line, *tok[3], *rest;
		struct rule r;
		int i;
		char *colon, *eq;
		no++;
		memset(&r, 0, sizeof(r));
		while (*p == ' ' || *p == '\t') p++;
		if (!*p || *p == '#' || *p == '\n')
			continue;
		p[strcspn(p, "\n")] = 0;
		for (i = 0; i < 3; i++) {
			while (*p == ' ' || *p == '\t') p++;
			tok[i] = p;
			while (*p && *p != ' ' && *p != '\t') p++;
			if (*p) *p++ = 0;
			if (!*tok[i]) break;
		}
		if (i < 3) {
			uc_warn("%s:%d: expected REGEX USER:GROUP MODE", file, no);
			continue;
		}
		rest = p;
		p = tok[0];
		if (*p == '-') { r.more = 1; p++; }
		if (*p == '$' && (eq = strchr(p, '='))) {
			*eq = 0;
			r.var = xstrdup(p + 1);
			if (regcomp(&r.vre, eq + 1, REG_EXTENDED | REG_NOSUB) != 0) {
				uc_warn("%s:%d: bad regex", file, no);
				continue;
			}
			p = (char *)"";
		}
		if (*p && regcomp(&r.re, p, REG_EXTENDED) != 0) {
			uc_warn("%s:%d: bad regex '%s'", file, no, p);
			continue;
		}
		if (!*p) regcomp(&r.re, ".*", REG_EXTENDED);
		colon = strchr(tok[1], ':');
		if (!colon) {
			uc_warn("%s:%d: expected USER:GROUP", file, no);
			continue;
		}
		*colon = 0;
		{
			struct passwd *pw = getpwnam(tok[1]);
			struct group *gr = getgrnam(colon + 1);
			r.uid = pw ? pw->pw_uid : (uid_t)strtoul(tok[1], NULL, 10);
			r.gid = gr ? gr->gr_gid : (gid_t)strtoul(colon + 1, NULL, 10);
		}
		r.mode = (mode_t)strtoul(tok[2], NULL, 8);
		while (*rest == ' ' || *rest == '\t') rest++;
		if (*rest == '=' || *rest == '>' || *rest == '!') {
			r.op = *rest++;
			if (r.op != '!') {
				char *s = rest;
				while (*rest && *rest != ' ' && *rest != '\t') rest++;
				r.path = strndup(s, rest - s);
			}
			while (*rest == ' ' || *rest == '\t') rest++;
		}
		if (*rest == '@' || *rest == '$' || *rest == '*') {
			r.ctype = *rest++;
			r.cmd = xstrdup(rest);
		}
		rules = xrealloc(rules, sizeof(*rules) * (nrules + 1));
		rules[nrules++] = r;
	}
	free(line);
	fclose(f);
}

static int full_match(regex_t *re, const char *s)
{
	regmatch_t m;
	return regexec(re, s, 1, &m, 0) == 0 && m.rm_so == 0 && m.rm_eo == (regoff_t)strlen(s);
}

static const char *ev_get(struct ev *e, const char *name)
{
	char **p;
	size_t l = strlen(name);
	if (!e->env)
		return getenv(name);
	for (p = e->env; *p; p++)
		if (!strncmp(*p, name, l) && (*p)[l] == '=')
			return *p + l + 1;
	return NULL;
}

/* ------------------------------------------------------------ actions */

static void run_cmd(const char *cmd, const char *mdev, struct ev *e)
{
	pid_t pid;
	if (dry || verbose)
		printf("%srun: %s  (MDEV=%s)\n", dry ? "would " : "", cmd, mdev);
	if (dry)
		return;
	fflush(NULL);
	pid = fork();
	if (pid == 0) {
		char **p;
		if (e->env)
			for (p = e->env; *p; p++)
				putenv(*p);
		setenv("MDEV", mdev, 1);
		setenv("ACTION", e->action, 1);
		execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
		_exit(127);
	}
	if (pid > 0)
		uc_wait(pid);
}

static void mkdirs(const char *path)
{
	char *d = xstrdup(path), *s = strrchr(d, '/');
	if (s && s != d) {
		*s = 0;
		uc_mkdir_p(d, 0755);
	}
	free(d);
}

static void handle(struct ev *e)
{
	const char *name = e->devname;
	char path[PATH_MAX], link[PATH_MAX] = "";
	struct rule def, *r = &def;
	int i, block, add, remove, node = 1;
	unsigned maj, min;

	if (!e->action)
		e->action = "add";
	add = !strcmp(e->action, "add");
	remove = !strcmp(e->action, "remove");

	if (add && e->modalias && !dry && access("/sbin/modprobe", X_OK) == 0) {
		char *av[] = { "modprobe", "-b", "-q", (char *)e->modalias, NULL };
		pid_t p = uc_spawn(av);
		if (p > 0) uc_wait(p);
	}
	if (!e->major || !e->minor)
		return;
	if (!name && e->devpath)
		name = uc_basename(e->devpath);
	if (!name || !*name || strstr(name, ".."))
		return;
	if (!add && !remove)
		return;
	maj = (unsigned)strtoul(e->major, NULL, 10);
	min = (unsigned)strtoul(e->minor, NULL, 10);
	block = (e->subsystem && !strcmp(e->subsystem, "block")) ||
		(e->devpath && strstr(e->devpath, "/block/"));

	memset(&def, 0, sizeof(def));
	def.mode = 0660;
	for (i = 0; i < nrules; i++) {
		struct rule *t = &rules[i];
		if (t->var) {
			const char *v = ev_get(e, t->var);
			if (!v || !full_match(&t->vre, v))
				continue;
		} else if (!full_match(&t->re, name)) {
			continue;
		}
		r = t;
		if (!t->more)
			break;
	}

	snprintf(path, sizeof(path), "%s/%s", devdir, name);
	if (r->op == '!')
		node = 0;
	else if (r->op == '=' || r->op == '>') {
		size_t l = strlen(r->path);
		if (l && r->path[l - 1] == '/')
			snprintf(path, sizeof(path), "%s/%s%s", devdir, r->path, uc_basename(name));
		else
			snprintf(path, sizeof(path), "%s/%s", devdir, r->path);
		if (r->op == '>')
			snprintf(link, sizeof(link), "%s/%s", devdir, name);
	}

	if (remove) {
		if (r->cmd && (r->ctype == '$' || r->ctype == '*'))
			run_cmd(r->cmd, path + strlen(devdir) + 1, e);
		if (dry || verbose)
			printf("%sremove %s%s%s\n", dry ? "would " : "", path, *link ? " and link " : "", link);
		if (!dry) {
			if (node) unlink(path);
			if (*link) unlink(link);
		}
		return;
	}
	if (node) {
		struct passwd *pw = getpwuid(r->uid);
		struct group *gr = getgrgid(r->gid);
		if (dry || verbose)
			printf("%smknod %s %c %u %u %04o %s:%s\n", dry ? "would " : "", path,
			       block ? 'b' : 'c', maj, min, (unsigned)r->mode,
			       pw ? pw->pw_name : "?", gr ? gr->gr_name : "?");
		if (!dry) {
			mkdirs(path);
			if (unlink(path) < 0 && errno == EBUSY) {
				/* bind-mounted node (e.g. a container's console): keep it */
			} else if (mknod(path, (block ? S_IFBLK : S_IFCHR) | (r->mode & 07777), makedev(maj, min)) < 0) {
				uc_pwarn("mknod %s", path);
			} else {
				chmod(path, r->mode & 07777);
				if (chown(path, r->uid, r->gid) < 0) { /* not root */ }
			}
		}
		if (*link) {
			if (dry || verbose)
				printf("%ssymlink %s -> %s\n", dry ? "would " : "", link, path + strlen(devdir) + 1);
			if (!dry) {
				mkdirs(link);
				unlink(link);
				if (symlink(path + strlen(devdir) + 1, link) < 0)
					uc_pwarn("symlink %s", link);
			}
		}
	}
	if (r->cmd && (r->ctype == '@' || r->ctype == '*'))
		run_cmd(r->cmd, path + strlen(devdir) + 1, e);
}

/* ------------------------------------------------------------ sources */

static void scan_dir(const char *dir, const char *subsys_default)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	if (!d)
		return;
	while ((de = readdir(d))) {
		char p[PATH_MAX], real[PATH_MAX], sub[PATH_MAX + 16], *ue, *line, *save = NULL;
		char *env[8], devname[256] = "", major[16] = "", minor[16] = "";
		struct ev e;
		ssize_t n;
		if (de->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "%s/%s", dir, de->d_name);
		if (!realpath(p, real))
			continue;
		snprintf(sub, sizeof(sub), "%s/uevent", real);
		if (!(ue = uc_read_file(sub, NULL)))
			continue;
		for (line = strtok_r(ue, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
			if (!strncmp(line, "DEVNAME=", 8)) snprintf(devname, sizeof(devname), "%s", line + 8);
			else if (!strncmp(line, "MAJOR=", 6)) snprintf(major, sizeof(major), "%s", line + 6);
			else if (!strncmp(line, "MINOR=", 6)) snprintf(minor, sizeof(minor), "%s", line + 6);
		}
		free(ue);
		memset(&e, 0, sizeof(e));
		e.action = "add";
		e.devpath = strncmp(real, "/sys", 4) ? real : real + 4;
		snprintf(sub, sizeof(sub), "%s/subsystem", real);
		n = readlink(sub, p, sizeof(p) - 1);
		if (n > 0) {
			p[n] = 0;
			e.subsystem = uc_basename(p);
		} else {
			e.subsystem = subsys_default;
		}
		e.devname = *devname ? devname : NULL;
		e.major = *major ? major : NULL;
		e.minor = *minor ? minor : NULL;
		env[0] = NULL;
		e.env = env;
		handle(&e);
	}
	closedir(d);
}

static int daemon_loop(void)
{
	struct uc_sockaddr_nl sa;
	int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, UC_NETLINK_KOBJECT_UEVENT);
	int size = 1 << 20;
	char buf[8192 + 1];

	if (fd < 0)
		uc_pdie("netlink socket");
	memset(&sa, 0, sizeof(sa));
	sa.nl_family = AF_NETLINK;
	sa.nl_groups = 1;
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		uc_pdie("netlink bind");
	signal(SIGCHLD, SIG_DFL);
	for (;;) {
		ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
		char *env[64], *p;
		int ne = 0;
		struct ev e;
		if (n <= 0) {
			if (n < 0 && (errno == EINTR || errno == ENOBUFS)) continue;
			uc_pdie("netlink receive");
		}
		buf[n] = 0;
		if (!strchr(buf, '@'))   /* not a kernel message (e.g. libudev) */
			continue;
		memset(&e, 0, sizeof(e));
		for (p = buf + strlen(buf) + 1; p < buf + n && ne < 63; p += strlen(p) + 1) {
			env[ne++] = p;
			if (!strncmp(p, "ACTION=", 7)) e.action = p + 7;
			else if (!strncmp(p, "DEVPATH=", 8)) e.devpath = p + 8;
			else if (!strncmp(p, "SUBSYSTEM=", 10)) e.subsystem = p + 10;
			else if (!strncmp(p, "DEVNAME=", 8)) e.devname = p + 8;
			else if (!strncmp(p, "MAJOR=", 6)) e.major = p + 6;
			else if (!strncmp(p, "MINOR=", 6)) e.minor = p + 6;
			else if (!strncmp(p, "MODALIAS=", 9)) e.modalias = p + 9;
		}
		env[ne] = NULL;
		e.env = env;
		handle(&e);
		fflush(stdout);
	}
}

int mdev_main(int argc, char **argv)
{
	int c, scan = 0, daemon = 0, fg = 0;
	const char *conf = "/etc/mdev.conf";

	while ((c = getopt(argc, argv, "sdfnvc:D:")) != -1) {
		switch (c) {
		case 's': scan = 1; break;
		case 'd': daemon = 1; break;
		case 'f': fg = 1; break;
		case 'n': dry = 1; break;
		case 'v': verbose = 1; break;
		case 'c': conf = optarg; break;
		case 'D': devdir = optarg; break;
		default: return uc_usage();
		}
	}
	umask(0);
	parse_rules(conf);
	if (scan) {
		scan_dir("/sys/dev/char", NULL);
		scan_dir("/sys/dev/block", "block");
	}
	if (daemon) {
		if (!fg) {
			pid_t p = fork();
			if (p < 0) uc_pdie("fork");
			if (p > 0) return 0;
			setsid();
			if (!verbose) {
				int fd = open("/dev/null", O_RDWR);
				if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); if (fd > 2) close(fd); }
			}
		}
		return daemon_loop();
	}
	if (!scan) {   /* hotplug helper: one event from the environment */
		struct ev e;
		memset(&e, 0, sizeof(e));
		e.action = getenv("ACTION");
		e.devpath = getenv("DEVPATH");
		e.subsystem = getenv("SUBSYSTEM");
		e.devname = getenv("DEVNAME");
		e.major = getenv("MAJOR");
		e.minor = getenv("MINOR");
		e.modalias = getenv("MODALIAS");
		if (!e.action && !e.devpath)
			return uc_usage();
		handle(&e);
	}
	return 0;
}
