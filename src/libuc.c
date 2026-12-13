/* SPDX-License-Identifier: MIT */
/*
 * libuc.c - shared helpers. Built with -ffunction-sections and linked with
 * --gc-sections, so helpers no enabled command uses are dropped from the binary.
 */
#include "libuc.h"
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#if FEATURE_SENDFILE
#include <sys/sendfile.h>
#endif

const char *applet_name = "ucbox";
const char *applet_usage;
jmp_buf *uc_exit_jmp;
int uc_login;

void uc_exit(int status)
{
	if (uc_exit_jmp)
		longjmp(*uc_exit_jmp, status + 1);
	exit(status);
}

/* ======================================================== messages */

static void vmsg(int err, const char *fmt, va_list ap)
{
	fflush(stdout);
	fprintf(stderr, "%s: ", applet_name);
	vfprintf(stderr, fmt, ap);
	if (err)
		fprintf(stderr, ": %s", strerror(err));
	fputc('\n', stderr);
}

void uc_warn(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vmsg(0, fmt, ap);
	va_end(ap);
}

void uc_pwarn(const char *fmt, ...)
{
	int e = errno;
	va_list ap;
	va_start(ap, fmt);
	vmsg(e, fmt, ap);
	va_end(ap);
}

void uc_die(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vmsg(0, fmt, ap);
	va_end(ap);
	uc_exit(1);
}

void uc_pdie(const char *fmt, ...)
{
	int e = errno;
	va_list ap;
	va_start(ap, fmt);
	vmsg(e, fmt, ap);
	va_end(ap);
	uc_exit(1);
}

void uc_help(FILE *f)
{
#if FEATURE_HELP
	const char *u = applet_usage ? applet_usage : "";
	const char *nl = strchr(u, '\n');
	fprintf(f, "Usage: %s %.*s\n", applet_name,
		nl ? (int)(nl - u) : (int)strlen(u), u);
	if (nl)
		fprintf(f, "\n%s\n", nl + 1);
#else
	fprintf(f, "%s: help not compiled in\n", applet_name);
#endif
}

int uc_usage(void)
{
#if FEATURE_HELP
	const char *u = applet_usage ? applet_usage : "";
	const char *nl = strchr(u, '\n');
	fprintf(stderr, "Usage: %s %.*s\nTry '%s --help' for more information.\n",
		applet_name, nl ? (int)(nl - u) : (int)strlen(u), u, applet_name);
#else
	fprintf(stderr, "%s: invalid arguments\n", applet_name);
#endif
	return 1;
}

/* ======================================================== memory */

void *xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);
	if (!p)
		uc_die("out of memory");
	return p;
}

void *xzalloc(size_t n)
{
	void *p = calloc(1, n ? n : 1);
	if (!p)
		uc_die("out of memory");
	return p;
}

void *xrealloc(void *o, size_t n)
{
	void *p = realloc(o, n ? n : 1);
	if (!p)
		uc_die("out of memory");
	return p;
}

char *xstrdup(const char *s)
{
	char *p = strdup(s);
	if (!p)
		uc_die("out of memory");
	return p;
}

char *xasprintf(const char *fmt, ...)
{
	va_list ap;
	int n;
	char *p;
	va_start(ap, fmt);
	n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	p = xmalloc(n + 1);
	va_start(ap, fmt);
	vsnprintf(p, n + 1, fmt, ap);
	va_end(ap);
	return p;
}

/* ======================================================== files */

static char *stdin_args[] = { "-", NULL };

char **uc_args(int argc, char **argv)
{
	return argc > 0 ? argv : stdin_args;
}

int uc_open_read(const char *p)
{
	int fd;
	if (!strcmp(p, "-"))
		return 0;
	fd = open(p, O_RDONLY);
	if (fd < 0)
		uc_pwarn("%s", p);
	return fd;
}

FILE *uc_fopen_read(const char *p)
{
	FILE *f;
	if (!strcmp(p, "-"))
		return stdin;
	f = fopen(p, "r");
	if (!f)
		uc_pwarn("%s", p);
	return f;
}

void uc_fclose(FILE *f)
{
	if (f == stdin)
		clearerr(stdin);
	else if (f)
		fclose(f);
}

ssize_t uc_write_all(int fd, const void *buf, size_t n)
{
	const char *p = buf;
	size_t left = n;
	while (left) {
		ssize_t w = write(fd, p, left);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		p += w;
		left -= w;
	}
	return n;
}

int uc_copyfd(int in, int out)
{
	char buf[16384];
	ssize_t n;
#if FEATURE_SENDFILE
	int sent = 0;
	for (;;) {
		ssize_t s = sendfile(out, in, NULL, 1 << 30);
		if (s == 0)
			return 0;
		if (s > 0) {
			sent = 1;
			continue;
		}
		if (errno == EINTR)
			continue;
		if (!sent && (errno == EINVAL || errno == ENOSYS))
			break;  /* not supported for these fds: plain copy */
		return -1;
	}
#endif
	while ((n = read(in, buf, sizeof(buf))) != 0) {
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (uc_write_all(out, buf, n) < 0)
			return -1;
	}
	return 0;
}

char *uc_path_join(const char *a, const char *b)
{
	size_t la = strlen(a);
	return xasprintf((la && a[la - 1] == '/') ? "%s%s" : "%s/%s", a, b);
}

const char *uc_basename(const char *p)
{
	const char *s = strrchr(p, '/');
	return s ? s + 1 : p;
}

char *uc_read_file(const char *path, size_t *len)
{
	int fd = open(path, O_RDONLY);
	size_t cap = 4096, n = 0;
	char *b;
	ssize_t r;
	if (fd < 0)
		return NULL;
	b = xmalloc(cap);
	while ((r = read(fd, b + n, cap - n - 1)) > 0) {
		n += r;
		if (cap - n < 2)
			b = xrealloc(b, cap *= 2);
	}
	close(fd);
	b[n] = 0;
	if (len)
		*len = n;
	return b;
}

int uc_mkdir_p(const char *path, mode_t mode)
{
	char *p = xstrdup(path), *s = p;
	int rc = 0;
	struct stat st;

	while (*s == '/')
		s++;
	for (;;) {
		char *slash = strchr(s, '/');
		if (slash)
			*slash = 0;
		if (mkdir(p, slash ? 0777 : mode) < 0) {
			if (errno != EEXIST || stat(p, &st) < 0) {
				rc = -1;
				break;
			}
			if (!S_ISDIR(st.st_mode)) {
				errno = ENOTDIR;
				rc = -1;
				break;
			}
		}
		if (!slash)
			break;
		*slash = '/';
		s = slash + 1;
		while (*s == '/')
			s++;
		if (!*s)
			break;
	}
	free(p);
	return rc;
}

/* ======================================================== tree walking */

static int walk(const char *path, int depth, int flags, uc_walk_fn fn, void *ctx)
{
	struct stat st;
	int r, rc = 0;

	if (((flags & UC_WALK_FOLLOW) ? stat(path, &st) : lstat(path, &st)) < 0) {
		uc_pwarn("%s", path);
		return 1;
	}
	r = fn(path, &st, depth, 0, ctx);
	if (r < 0)
		rc = 1;
	if (S_ISDIR(st.st_mode) && r == 0) {
		DIR *d = opendir(path);
		struct dirent *de;
		if (!d) {
			uc_pwarn("%s", path);
			rc = 1;
		} else {
			while ((de = readdir(d))) {
				char *p;
				if (de->d_name[0] == '.' && (!de->d_name[1] ||
				    (de->d_name[1] == '.' && !de->d_name[2])))
					continue;
				p = uc_path_join(path, de->d_name);
				rc |= walk(p, depth + 1, flags, fn, ctx);
				free(p);
			}
			closedir(d);
		}
	}
	if (S_ISDIR(st.st_mode) && (flags & UC_WALK_POST) && r >= 0)
		if (fn(path, &st, depth, 1, ctx) < 0)
			rc = 1;
	return rc;
}

int uc_walk(const char *path, int flags, uc_walk_fn fn, void *ctx)
{
	return walk(path, 0, flags, fn, ctx);
}

static int rm_cb(const char *p, const struct stat *st, int depth, int post, void *ctx)
{
	if (S_ISDIR(st->st_mode)) {
		if (!post)
			return 0;
		if (rmdir(p) < 0) {
			uc_pwarn("cannot remove '%s'", p);
			return -1;
		}
	} else if (unlink(p) < 0) {
		uc_pwarn("cannot remove '%s'", p);
		return -1;
	}
	if (*(int *)ctx)
		printf("removed '%s'\n", p);
	return 0;
}

int uc_remove_tree(const char *path, int verbose)
{
	return uc_walk(path, UC_WALK_POST, rm_cb, &verbose);
}

/* ======================================================== copying */

static void preserve(const char *dst, const struct stat *st)
{
	struct timespec ts[2];
	ts[0] = st->st_atim;
	ts[1] = st->st_mtim;
	if (lchown(dst, st->st_uid, st->st_gid) < 0) { /* not root: ignore */ }
	if (!S_ISLNK(st->st_mode))
		chmod(dst, st->st_mode & 07777);
	utimensat(AT_FDCWD, dst, ts, AT_SYMLINK_NOFOLLOW);
}

int uc_copy(const char *src, const char *dst, int flags)
{
	struct stat st, dt;
	int dexists, rc = 0;

	if (((flags & UC_CP_DEREF) ? stat(src, &st) : lstat(src, &st)) < 0) {
		uc_pwarn("%s", src);
		return 1;
	}
	dexists = lstat(dst, &dt) == 0;
	if (dexists && st.st_dev == dt.st_dev && st.st_ino == dt.st_ino) {
		uc_warn("'%s' and '%s' are the same file", src, dst);
		return 1;
	}

	if (S_ISDIR(st.st_mode)) {
		DIR *d;
		struct dirent *de;
		if (!(flags & UC_CP_RECURSIVE)) {
			uc_warn("omitting directory '%s'", src);
			return 1;
		}
		if (!dexists) {
			if (mkdir(dst, (st.st_mode & 07777) | 0700) < 0) {
				uc_pwarn("cannot create '%s'", dst);
				return 1;
			}
		} else if (!S_ISDIR(dt.st_mode)) {
			uc_warn("cannot overwrite non-directory '%s' with directory", dst);
			return 1;
		}
		if (flags & UC_CP_VERBOSE)
			printf("'%s' -> '%s'\n", src, dst);
		if (!(d = opendir(src))) {
			uc_pwarn("%s", src);
			return 1;
		}
		while ((de = readdir(d))) {
			char *s, *t;
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
				continue;
			s = uc_path_join(src, de->d_name);
			t = uc_path_join(dst, de->d_name);
			rc |= uc_copy(s, t, flags & ~UC_CP_DEREF);
			free(s);
			free(t);
		}
		closedir(d);
		if (flags & UC_CP_PRESERVE)
			preserve(dst, &st);
		else if (!dexists)
			chmod(dst, st.st_mode & 07777);
		return rc;
	}

	if (dexists) {
		if (flags & UC_CP_NOCLOBBER)
			return 0;
		if ((flags & UC_CP_UPDATE) && (dt.st_mtim.tv_sec > st.st_mtim.tv_sec ||
		    (dt.st_mtim.tv_sec == st.st_mtim.tv_sec &&
		     dt.st_mtim.tv_nsec >= st.st_mtim.tv_nsec)))
			return 0;
		if (S_ISDIR(dt.st_mode)) {
			uc_warn("cannot overwrite directory '%s' with non-directory", dst);
			return 1;
		}
	}
	if (flags & UC_CP_VERBOSE)
		printf("'%s' -> '%s'\n", src, dst);

	if (S_ISLNK(st.st_mode)) {
		char buf[PATH_MAX];
		ssize_t n = readlink(src, buf, sizeof(buf) - 1);
		if (n < 0) {
			uc_pwarn("%s", src);
			return 1;
		}
		buf[n] = 0;
		if (dexists)
			unlink(dst);
		if (symlink(buf, dst) < 0) {
			uc_pwarn("cannot create symlink '%s'", dst);
			return 1;
		}
		if (flags & UC_CP_PRESERVE)
			preserve(dst, &st);
		return 0;
	}

	if (S_ISREG(st.st_mode) || !(flags & UC_CP_RECURSIVE)) {
		int in, out;
		if ((in = open(src, O_RDONLY)) < 0) {
			uc_pwarn("%s", src);
			return 1;
		}
		out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777);
		if (out < 0 && dexists && (flags & UC_CP_FORCE)) {
			unlink(dst);
			out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777);
		}
		if (out < 0) {
			uc_pwarn("cannot create '%s'", dst);
			close(in);
			return 1;
		}
		if (uc_copyfd(in, out) < 0) {
			uc_pwarn("error copying '%s' to '%s'", src, dst);
			rc = 1;
		}
		close(in);
		if (close(out) < 0) {
			uc_pwarn("%s", dst);
			rc = 1;
		}
	} else {
		if (dexists)
			unlink(dst);
		if (mknod(dst, st.st_mode, st.st_rdev) < 0) {
			uc_pwarn("cannot create special file '%s'", dst);
			return 1;
		}
	}
	if (flags & UC_CP_PRESERVE)
		preserve(dst, &st);
	return rc;
}

/* ======================================================== formatting */

char *uc_human(unsigned long long n, char *buf)
{
	static const char units[] = "BKMGTPE";
	double v = n;
	int i = 0;
	if (n < 1024) {
		sprintf(buf, "%llu", n);
		return buf;
	}
	while (v >= 1024 && i < 6) {
		v /= 1024;
		i++;
	}
	sprintf(buf, v < 9.95 ? "%.1f%c" : "%.0f%c", v, units[i]);
	return buf;
}

void uc_mode_string(mode_t m, char *b)
{
	static const char rwx[] = "rwxrwxrwx";
	int i;
	b[0] = S_ISDIR(m) ? 'd' : S_ISLNK(m) ? 'l' : S_ISCHR(m) ? 'c' :
	       S_ISBLK(m) ? 'b' : S_ISFIFO(m) ? 'p' : S_ISSOCK(m) ? 's' : '-';
	for (i = 0; i < 9; i++)
		b[i + 1] = (m & (0400 >> i)) ? rwx[i] : '-';
	if (m & S_ISUID)
		b[3] = (m & 0100) ? 's' : 'S';
	if (m & S_ISGID)
		b[6] = (m & 010) ? 's' : 'S';
	if (m & S_ISVTX)
		b[9] = (m & 01) ? 't' : 'T';
	b[10] = 0;
}

int uc_parse_mode(const char *s, mode_t cur, mode_t *out)
{
	mode_t m = cur & 07777, um;

	if (*s >= '0' && *s <= '7') {
		char *e;
		long v = strtol(s, &e, 8);
		if (*e || v > 07777)
			return -1;
		*out = v;
		return 0;
	}
	um = umask(0);
	umask(um);
	while (*s) {
		mode_t who = 0, perm;
		int defwho;
		for (; *s; s++) {
			if (*s == 'u') who |= 04700;
			else if (*s == 'g') who |= 02070;
			else if (*s == 'o') who |= 01007;
			else if (*s == 'a') who |= 07777;
			else break;
		}
		defwho = !who;
		if (!who)
			who = 07777;
		if (*s != '+' && *s != '-' && *s != '=')
			return -1;
		while (*s == '+' || *s == '-' || *s == '=') {
			char op = *s++;
			perm = 0;
			for (; *s && strchr("rwxXst", *s); s++) {
				switch (*s) {
				case 'r': perm |= 0444; break;
				case 'w': perm |= 0222; break;
				case 'x': perm |= 0111; break;
				case 'X': if (S_ISDIR(cur) || (cur & 0111)) perm |= 0111; break;
				case 's': perm |= 06000; break;
				case 't': perm |= 01000; break;
				}
			}
			perm &= who;
			if (defwho)
				perm &= ~um;
			if (op == '+')
				m |= perm;
			else if (op == '-')
				m &= ~perm;
			else
				m = (m & ~who) | perm;
		}
		if (*s == ',')
			s++;
		else if (*s)
			return -1;
	}
	*out = m;
	return 0;
}

long long uc_atoll(const char *s)
{
	char *e;
	long long v;
	errno = 0;
	v = strtoll(s, &e, 10);
	if (!*s || *e || errno)
		uc_die("invalid number '%s'", s);
	return v;
}

unsigned long long uc_atosize(const char *s)
{
	char *e;
	unsigned long long v;
	errno = 0;
	v = strtoull(s, &e, 10);
	if (e == s || errno)
		uc_die("invalid size '%s'", s);
	switch (*e) {
	case 0: return v;
	case 'b': v *= 512; break;
	case 'k': case 'K': v <<= 10; break;
	case 'm': case 'M': v <<= 20; break;
	case 'g': case 'G': v <<= 30; break;
	case 't': case 'T': v <<= 40; break;
	default: uc_die("invalid size '%s'", s);
	}
	if (e[1] && strcmp(e + 1, "B") && strcmp(e + 1, "iB"))
		uc_die("invalid size '%s'", s);
	return v;
}

int uc_parse_duration(const char *s, double *out)
{
	double total = 0;
	if (!*s)
		return -1;
	while (*s) {
		char *e;
		double v = strtod(s, &e);
		if (e == s || v < 0)
			return -1;
		s = e;
		switch (*s) {
		case 'd': v *= 86400; s++; break;
		case 'h': v *= 3600; s++; break;
		case 'm':
			if (s[1] == 's') { v /= 1000; s += 2; }
			else { v *= 60; s++; }
			break;
		case 's': s++; break;
		case 0: break;
		default: return -1;
		}
		total += v;
	}
	*out = total;
	return 0;
}

void uc_sleep(double secs)
{
	struct timespec ts;
	ts.tv_sec = (time_t)secs;
	ts.tv_nsec = (long)((secs - (double)ts.tv_sec) * 1e9);
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
		;
}

int uc_parse_date(const char *s, time_t *out)
{
	static const char *fmts[] = {
		"%Y-%m-%d %H:%M:%S", "%Y-%m-%dT%H:%M:%S", "%Y-%m-%d %H:%M",
		"%Y-%m-%d", "%Y%m%d%H%M.%S", "%Y%m%d%H%M", "%H:%M:%S", "%H:%M", NULL
	};
	time_t now = time(NULL);
	struct tm tm;
	int i;

	if (*s == '@') {
		char *e;
		long long v = strtoll(s + 1, &e, 10);
		if (*e || e == s + 1)
			return -1;
		*out = (time_t)v;
		return 0;
	}
	if (!strcmp(s, "now")) { *out = now; return 0; }
	if (!strcmp(s, "yesterday")) { *out = now - 86400; return 0; }
	if (!strcmp(s, "tomorrow")) { *out = now + 86400; return 0; }
	for (i = 0; fmts[i]; i++) {
		char *e;
		localtime_r(&now, &tm);
		tm.tm_sec = 0;
		e = strptime(s, fmts[i], &tm);
		if (e && !*e) {
			if (!strchr(fmts[i], 'H')) /* date only: midnight */
				tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
			tm.tm_isdst = -1;
			*out = mktime(&tm);
			return 0;
		}
	}
	return -1;
}

int uc_unescape(const char **ps, int octal0)
{
	const char *s = *ps;
	int c = 0, i;

	switch (*s) {
	case 'a': c = '\a'; break;
	case 'b': c = '\b'; break;
	case 'e': c = 033; break;
	case 'f': c = '\f'; break;
	case 'n': c = '\n'; break;
	case 'r': c = '\r'; break;
	case 't': c = '\t'; break;
	case 'v': c = '\v'; break;
	case '\\': c = '\\'; break;
	case 'c': *ps = s + 1; return -1;
	case 'x':
		for (i = 0; i < 2 && isxdigit((unsigned char)s[1]); i++) {
			s++;
			c = c * 16 + (*s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10);
		}
		if (!i) { *ps = s + 1; return -2; }
		break;
	default:
		/* echo style: \0NNN   printf style: \NNN */
		if (octal0 ? *s == '0' : (*s >= '0' && *s <= '7')) {
			if (octal0) {
				i = 0;
			} else {
				c = *s - '0';
				i = 1;
			}
			for (; i < 3 && s[1] >= '0' && s[1] <= '7'; i++)
				c = c * 8 + (*++s - '0');
			break;
		}
		*ps = s + 1;
		return -2;
	}
	*ps = s + 1;
	return c & 0xff;
}

/* ======================================================== signals */

static const struct { const char *name; int num; } sigs[] = {
	{"HUP", SIGHUP}, {"INT", SIGINT}, {"QUIT", SIGQUIT}, {"ILL", SIGILL},
	{"TRAP", SIGTRAP}, {"ABRT", SIGABRT}, {"BUS", SIGBUS}, {"FPE", SIGFPE},
	{"KILL", SIGKILL}, {"USR1", SIGUSR1}, {"SEGV", SIGSEGV}, {"USR2", SIGUSR2},
	{"PIPE", SIGPIPE}, {"ALRM", SIGALRM}, {"TERM", SIGTERM}, {"CHLD", SIGCHLD},
	{"CONT", SIGCONT}, {"STOP", SIGSTOP}, {"TSTP", SIGTSTP}, {"TTIN", SIGTTIN},
	{"TTOU", SIGTTOU}, {"URG", SIGURG}, {"XCPU", SIGXCPU}, {"XFSZ", SIGXFSZ},
	{"VTALRM", SIGVTALRM}, {"PROF", SIGPROF}, {"WINCH", SIGWINCH}, {"IO", SIGIO},
	{"SYS", SIGSYS},
};

int uc_parse_signal(const char *s)
{
	size_t i;
	if (*s >= '0' && *s <= '9') {
		char *e;
		long v = strtol(s, &e, 10);
		return (*e || v < 0 || v > 64) ? -1 : (int)v;
	}
	if (!strncasecmp(s, "SIG", 3))
		s += 3;
	for (i = 0; i < ARRAY_SIZE(sigs); i++)
		if (!strcasecmp(s, sigs[i].name))
			return sigs[i].num;
	return -1;
}

const char *uc_signal_name(int sig)
{
	size_t i;
	for (i = 0; i < ARRAY_SIZE(sigs); i++)
		if (sigs[i].num == sig)
			return sigs[i].name;
	return NULL;
}

/* ======================================================== terminal */

int uc_use_color(int fd)
{
#if FEATURE_COLOR
	const char *t = getenv("TERM");
	if (getenv("NO_COLOR") || (t && !strcmp(t, "dumb")))
		return 0;
	return isatty(fd);
#else
	(void)fd;
	return 0;
#endif
}

const char *uc_lscolor(mode_t m)
{
	if (S_ISDIR(m)) return "\033[1;34m";
	if (S_ISLNK(m)) return "\033[1;36m";
	if (S_ISFIFO(m)) return "\033[33m";
	if (S_ISSOCK(m)) return "\033[1;35m";
	if (S_ISBLK(m) || S_ISCHR(m)) return "\033[1;33m";
	if (m & 0111) return "\033[1;32m";
	return NULL;
}

int uc_term_width(void)
{
	struct winsize ws;
	const char *c = getenv("COLUMNS");
	if (c && atoi(c) > 0)
		return atoi(c);
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col)
		return ws.ws_col;
	return 80;
}

/* ======================================================== processes */

void uc_exec(char **argv)
{
	int argc = 0;
	while (argv[argc])
		argc++;
	/* built-in commands: exec ourselves (correct name in ps, fresh
	 * process state); call them directly only if /proc is missing */
#if FEATURE_PREFER_APPLETS
	if (!strchr(argv[0], '/') && ucbox_has_applet(argv[0])) {
		execv("/proc/self/exe", argv);
		exit(ucbox_run(argc, argv));
	}
#endif
	execvp(argv[0], argv);
	if (errno == ENOENT && !strchr(argv[0], '/') && ucbox_has_applet(argv[0])) {
		execv("/proc/self/exe", argv);
		exit(ucbox_run(argc, argv));
	}
	fprintf(stderr, "%s: %s: %s\n", applet_name, argv[0],
		errno == ENOENT ? "command not found" : strerror(errno));
	_exit(errno == ENOENT ? 127 : 126);
}

pid_t uc_spawn(char **argv)
{
	pid_t p;
	fflush(NULL);
	p = fork();
	if (p < 0)
		uc_pwarn("fork");
	else if (p == 0)
		uc_exec(argv);
	return p;
}

int uc_wait(pid_t pid)
{
	int st;
	while (waitpid(pid, &st, 0) < 0)
		if (errno != EINTR)
			return 127;
	return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

/* ======================================================== checksums */

static int hash_fd(int fd, const struct uc_hash *h, char *hex)
{
	unsigned char buf[16384], dg[64];
	void *ctx = xmalloc(h->ctxsize);
	ssize_t n;
	size_t i;
	h->init(ctx);
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		h->update(ctx, buf, n);
	h->final(ctx, dg);
	free(ctx);
	for (i = 0; i < h->dlen; i++)
		sprintf(hex + i * 2, "%02x", dg[i]);
	return n < 0 ? -1 : 0;
}

static int hash_path(const char *path, const struct uc_hash *h, char *hex)
{
	int fd = uc_open_read(path), r;
	if (fd < 0)
		return -1;
	r = hash_fd(fd, h, hex);
	if (r < 0)
		uc_pwarn("%s", path);
	if (fd)
		close(fd);
	return r;
}

int uc_hash_main(int argc, char **argv, const struct uc_hash *h)
{
	int c, check = 0, quiet = 0, status = 0, rc = 0;
	char hex[129];
	char **files;

	while ((c = getopt(argc, argv, "cqsbtw")) != -1) {
		if (c == 'c') check = 1;
		else if (c == 'q') quiet = 1;
		else if (c == 's') status = 1;
		else if (!strchr("btw", c)) return uc_usage();
	}
	files = uc_args(argc - optind, argv + optind);
	for (; *files; files++) {
		FILE *f;
		char *line = NULL;
		size_t cap = 0;
		ssize_t n;
		unsigned long bad = 0;
		if (!check) {
			if (hash_path(*files, h, hex) < 0) { rc = 1; continue; }
			printf("%s  %s\n", hex, *files);
			continue;
		}
		if (!(f = uc_fopen_read(*files))) { rc = 1; continue; }
		while ((n = getline(&line, &cap, f)) > 0) {
			char *name;
			if (line[n - 1] == '\n') line[--n] = 0;
			if ((size_t)n < h->dlen * 2 + 2 || line[h->dlen * 2] != ' ')
				continue;
			name = line + h->dlen * 2 + 1;
			if (*name == ' ' || *name == '*') name++;
			if (hash_path(name, h, hex) < 0 || strncasecmp(hex, line, h->dlen * 2)) {
				if (!status) printf("%s: FAILED\n", name);
				bad++;
				rc = 1;
			} else if (!quiet && !status) {
				printf("%s: OK\n", name);
			}
		}
		if (bad && !status)
			fprintf(stderr, "%s: WARNING: %lu computed checksum(s) did NOT match\n",
				applet_name, bad);
		free(line);
		uc_fclose(f);
	}
	return rc;
}

/* ======================================================== mount table */

static char *mnt_field(char **pp)
{
	char *p = *pp, *s, *o;
	while (*p == ' ' || *p == '\t')
		p++;
	if (!*p || *p == '\n' || *p == '#')
		return NULL;
	s = o = p;
	while (*p && *p != ' ' && *p != '\t' && *p != '\n') {
		if (p[0] == '\\' && p[1] >= '0' && p[1] <= '3' && p[2] && p[3]) {
			*o++ = (char)((p[1] - '0') * 64 + (p[2] - '0') * 8 + (p[3] - '0'));
			p += 4;
		} else {
			*o++ = *p++;
		}
	}
	if (*p)
		p++;
	*o = 0;
	*pp = p;
	return s;
}

int uc_mnt_next(FILE *f, struct uc_mnt *m, char **buf, size_t *cap)
{
	while (getline(buf, cap, f) > 0) {
		char *p = *buf;
		if (!(m->dev = mnt_field(&p)) || !(m->dir = mnt_field(&p)))
			continue;
		if (!(m->type = mnt_field(&p)))
			m->type = "auto";
		if (!(m->opts = mnt_field(&p)))
			m->opts = "defaults";
		return 0;
	}
	return -1;
}
