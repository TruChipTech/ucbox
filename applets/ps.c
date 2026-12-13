/* SPDX-License-Identifier: MIT */
/* ps - report process status */
#include "libuc.h"
#include <dirent.h>
#include <pwd.h>

//group:system
//summary:list processes (with tree view)
//applet:ps ps_main
//usage:[-Tw] [-u USER] [-p PID,...]
//usage:List all processes: PID, user, state, memory, CPU time, command.
//usage:  -T       show processes as a parent/child tree
//usage:  -w       wide output: never truncate command lines
//usage:  -u USER  only processes of USER
//usage:  -p LIST  only the given PIDs (comma separated)
//usage:(-e, -A, -a, -x, -f and "aux" are accepted for compatibility)
//example:ps
//example:ps -T                            # process tree
//example:ps -u root
//example:ps -p 1,$$

struct proc {
	int pid, ppid;
	uid_t uid;
	char state;
	unsigned long rss_kb, ticks;
	char *cmd;
	int done;
};

static struct proc *procs;
static int nprocs, width, tree;
static long hz, pagekb;

static void load(void)
{
	DIR *d = opendir("/proc");
	struct dirent *de;
	int cap = 0;
	if (!d)
		uc_pdie("/proc");
	while ((de = readdir(d))) {
		char path[64], *buf, *p;
		struct proc pr;
		struct stat st;
		size_t len, i;
		unsigned long ut = 0, stt = 0, rss = 0;
		if (de->d_name[0] < '0' || de->d_name[0] > '9')
			continue;
		memset(&pr, 0, sizeof(pr));
		pr.pid = atoi(de->d_name);
		snprintf(path, sizeof(path), "/proc/%d", pr.pid);
		if (stat(path, &st) < 0)
			continue;
		pr.uid = st.st_uid;
		snprintf(path, sizeof(path), "/proc/%d/stat", pr.pid);
		if (!(buf = uc_read_file(path, NULL)))
			continue;
		p = strrchr(buf, ')');
		if (!p) { free(buf); continue; }
		{
			char *q = strchr(buf, '(');
			*p = 0;
			pr.cmd = xasprintf("[%s]", q ? q + 1 : "?");
		}
		/* fields after ')': state ppid ... utime(14) stime(15) ... rss(24) */
		{
			char *f = p + 2;
			int k;
			pr.state = *f;          /* field 3 */
			for (k = 4; k <= 24; k++) {
				f = strchr(f, ' ');
				if (!f) break;
				f++;            /* f now points at field k */
				if (k == 4) pr.ppid = atoi(f);
				else if (k == 14) ut = strtoul(f, NULL, 10);
				else if (k == 15) stt = strtoul(f, NULL, 10);
				else if (k == 24) rss = strtoul(f, NULL, 10);
			}
		}
		free(buf);
		pr.ticks = ut + stt;
		pr.rss_kb = rss * pagekb;
		snprintf(path, sizeof(path), "/proc/%d/cmdline", pr.pid);
		if ((buf = uc_read_file(path, &len)) && len) {
			while (len && !buf[len - 1]) len--;
			for (i = 0; i < len; i++)
				if (!buf[i] || buf[i] == '\n') buf[i] = ' ';
			buf[len] = 0;
			free(pr.cmd);
			pr.cmd = buf;
		} else {
			free(buf);
		}
		if (nprocs == cap)
			procs = xrealloc(procs, sizeof(*procs) * (cap = cap ? cap * 2 : 256));
		procs[nprocs++] = pr;
	}
	closedir(d);
}

static void print_one(struct proc *p, const char *prefix)
{
	char user[16], tbuf[32];
	struct passwd *pw = getpwuid(p->uid);
	unsigned long s = p->ticks / hz;
	int used, room;
	if (pw) snprintf(user, sizeof(user), "%.8s", pw->pw_name);
	else snprintf(user, sizeof(user), "%u", p->uid);
	snprintf(tbuf, sizeof(tbuf), "%lu:%02lu", s / 60, s % 60);
	used = printf("%7d %-8s %c %7lu %7s ", p->pid, user, p->state, p->rss_kb, tbuf);
	if (prefix) used += printf("%s", prefix);
	room = width > 0 ? width - used : 0;
	if (width > 0 && room > 0 && (int)strlen(p->cmd) > room)
		printf("%.*s\n", room, p->cmd);
	else
		puts(p->cmd);
}

static void print_tree(int ppid, char *prefix, size_t plen)
{
	int i, last = -1;
	for (i = 0; i < nprocs; i++)
		if (procs[i].ppid == ppid && !procs[i].done && procs[i].pid != ppid)
			last = i;
	for (i = 0; i <= last; i++) {
		struct proc *p = &procs[i];
		char line[512];
		if (p->ppid != ppid || p->done || p->pid == ppid)
			continue;
		p->done = 1;
		snprintf(line, sizeof(line), "%s%s", prefix, i == last ? "`- " : "|- ");
		print_one(p, line);
		if (plen + 4 < 400) {
			strcpy(prefix + plen, i == last ? "   " : "|  ");
			print_tree(p->pid, prefix, plen + 3);
			prefix[plen] = 0;
		}
	}
}

static int cmp_pid(const void *a, const void *b)
{
	return ((const struct proc *)a)->pid - ((const struct proc *)b)->pid;
}

int ps_main(int argc, char **argv)
{
	int c, i, wide = 0;
	long uid = -1;
	const char *pids = NULL;

	if (argc > 1 && argv[1][0] != '-') /* BSD style "ps aux" */
		argv[1] = "-e";
	while ((c = getopt(argc, argv, "TwfeAaxlu:p:")) != -1) {
		switch (c) {
		case 'T': tree = 1; break;
		case 'w': wide = 1; break;
		case 'u': {
			struct passwd *pw = getpwnam(optarg);
			uid = pw ? (long)pw->pw_uid : (long)uc_atoll(optarg);
			break;
		}
		case 'p': pids = optarg; break;
		case 'f': case 'e': case 'A': case 'a': case 'x': case 'l': break;
		default: return uc_usage();
		}
	}
	hz = sysconf(_SC_CLK_TCK);
	if (hz <= 0) hz = 100;
	pagekb = sysconf(_SC_PAGESIZE) / 1024;
	width = (!wide && isatty(1)) ? uc_term_width() : 0;
	load();
	qsort(procs, nprocs, sizeof(*procs), cmp_pid);
	if (uid >= 0 || pids) {
		int k = 0;
		for (i = 0; i < nprocs; i++) {
			int keep = 1;
			if (uid >= 0 && procs[i].uid != (uid_t)uid) keep = 0;
			if (pids) {
				const char *p = pids;
				int found = 0;
				while (*p) {
					if (atoi(p) == procs[i].pid) found = 1;
					p += strcspn(p, ",");
					if (*p) p++;
				}
				if (!found) keep = 0;
			}
			if (keep) procs[k++] = procs[i];
		}
		nprocs = k;
	}
	printf("%7s %-8s %c %7s %7s %s\n", "PID", "USER", 'S', "RSS(K)", "TIME", "COMMAND");
	if (tree) {
		char prefix[512] = "";
		/* roots: processes whose parent is not in the list */
		for (i = 0; i < nprocs; i++) {
			int j, has_parent = 0;
			for (j = 0; j < nprocs; j++)
				if (procs[j].pid == procs[i].ppid && j != i) { has_parent = 1; break; }
			if (!has_parent && !procs[i].done) {
				procs[i].done = 1;
				print_one(&procs[i], NULL);
				print_tree(procs[i].pid, prefix, 0);
			}
		}
	} else {
		for (i = 0; i < nprocs; i++)
			print_one(&procs[i], NULL);
	}
	return 0;
}
