/* SPDX-License-Identifier: MIT */
/* find - search for files in a directory hierarchy */
#include "libuc.h"
#include <dirent.h>
#include <fnmatch.h>
#include <pwd.h>
#include <grp.h>

//group:files
//summary:search for files in a directory tree
//applet:find find_main
//usage:[PATH]... [EXPRESSION]
//usage:Search directory trees (default ".") and evaluate EXPRESSION
//usage:for each file. Default action is -print.
//usage:Tests ([+-]N means more than / less than / exactly N):
//usage:  -name PAT   -iname PAT   -path PAT   -type [fdlcbps]
//usage:  -size [+-]N[ckMG]   -mtime [+-]N (days)   -mmin [+-]N (minutes)
//usage:  -newer FILE   -empty   -perm [-/]MODE   -user NAME   -group NAME
//usage:  -links [+-]N  -true  -false
//usage:Actions:
//usage:  -print   -print0   -delete   -prune   -quit
//usage:  -exec CMD {} ;      -exec CMD {} +     (also -ok is not supported)
//usage:Operators:  ( EXPR )   ! EXPR   -not   EXPR -a EXPR   EXPR -o EXPR
//usage:Options:    -maxdepth N   -mindepth N   -depth   -xdev   -L (follow)
//example:find . -name "*.c"
//example:find /var/log -type f -mtime +7 -delete
//example:find . -size +10M -exec ls -lh {} \;
//example:find src -name "*.o" -print0 | xargs -0 rm
//example:find . -maxdepth 1 -type d ! -name ".*"

enum {
	T_NAME, T_INAME, T_PATH, T_TYPE, T_SIZE, T_MTIME, T_MMIN, T_NEWER,
	T_EMPTY, T_PERM, T_USER, T_GROUP, T_LINKS, T_TRUE, T_FALSE,
	T_PRINT, T_PRINT0, T_EXEC, T_DELETE, T_PRUNE, T_QUIT,
	T_NOT, T_AND, T_OR
};

struct node {
	int type, cmp;          /* cmp: -1 less, 0 equal, 1 more */
	struct node *l, *r;
	const char *s;
	long long n, unit;
	char **argv;            /* -exec */
	int argc, plus;
	char **batch;           /* -exec ... + */
	int nbatch;
};

static char **av;
static int ac, pos, rc, has_action;
static int maxdepth = -1, mindepth, depth_first, xdev, follow, prune, quit;
static dev_t root_dev;
static time_t now;

static struct node *mk(int t)
{
	struct node *n = xzalloc(sizeof(*n));
	n->type = t;
	return n;
}

static const char *need(const char *opt)
{
	if (pos >= ac)
		uc_die("missing argument to '%s'", opt);
	return av[pos++];
}

static void numarg(struct node *n, const char *s)
{
	char *e;
	n->cmp = *s == '+' ? 1 : *s == '-' ? -1 : 0;
	if (n->cmp)
		s++;
	n->n = strtoll(s, &e, 10);
	n->unit = 0;
	if (e == s)
		uc_die("invalid number '%s'", s);
	if (n->type == T_SIZE) {
		switch (*e) {
		case 0: case 'b': n->unit = 512; break;
		case 'c': n->unit = 1; break;
		case 'w': n->unit = 2; break;
		case 'k': n->unit = 1024; break;
		case 'M': n->unit = 1 << 20; break;
		case 'G': n->unit = 1 << 30; break;
		default: uc_die("invalid size '%s'", s);
		}
	} else if (*e) {
		uc_die("invalid number '%s'", s);
	}
}

static struct node *parse_or(void);

static struct node *parse_primary(void)
{
	const char *a = av[pos++];
	struct node *n;

	if (!strcmp(a, "(")) {
		n = parse_or();
		if (pos >= ac || strcmp(av[pos], ")"))
			uc_die("missing ')'");
		pos++;
		return n;
	}
	if (!strcmp(a, "!") || !strcmp(a, "-not")) {
		n = mk(T_NOT);
		if (pos >= ac) uc_die("expected expression after '%s'", a);
		n->l = parse_primary();
		return n;
	}
#define IS(x) (!strcmp(a, x))
	if (IS("-name")) { n = mk(T_NAME); n->s = need(a); }
	else if (IS("-iname")) { n = mk(T_INAME); n->s = need(a); }
	else if (IS("-path") || IS("-wholename")) { n = mk(T_PATH); n->s = need(a); }
	else if (IS("-type")) { n = mk(T_TYPE); n->s = need(a); }
	else if (IS("-size")) { n = mk(T_SIZE); numarg(n, need(a)); }
	else if (IS("-mtime")) { n = mk(T_MTIME); numarg(n, need(a)); }
	else if (IS("-mmin")) { n = mk(T_MMIN); numarg(n, need(a)); }
	else if (IS("-links")) { n = mk(T_LINKS); numarg(n, need(a)); }
	else if (IS("-newer")) {
		struct stat st;
		n = mk(T_NEWER);
		n->s = need(a);
		if (stat(n->s, &st) < 0) uc_pdie("%s", n->s);
		n->n = st.st_mtime;
	}
	else if (IS("-empty")) n = mk(T_EMPTY);
	else if (IS("-perm")) {
		const char *m = need(a);
		mode_t md;
		n = mk(T_PERM);
		n->cmp = *m == '-' ? -1 : *m == '/' ? 1 : 0;
		if (n->cmp) m++;
		if (uc_parse_mode(m, 0, &md) < 0) uc_die("invalid mode '%s'", m);
		n->n = md;
	}
	else if (IS("-user")) {
		struct passwd *pw;
		n = mk(T_USER);
		n->s = need(a);
		pw = getpwnam(n->s);
		n->n = pw ? (long long)pw->pw_uid : uc_atoll(n->s);
	}
	else if (IS("-group")) {
		struct group *gr;
		n = mk(T_GROUP);
		n->s = need(a);
		gr = getgrnam(n->s);
		n->n = gr ? (long long)gr->gr_gid : uc_atoll(n->s);
	}
	else if (IS("-true")) n = mk(T_TRUE);
	else if (IS("-false")) n = mk(T_FALSE);
	else if (IS("-print")) { n = mk(T_PRINT); has_action = 1; }
	else if (IS("-print0")) { n = mk(T_PRINT0); has_action = 1; }
	else if (IS("-delete")) { n = mk(T_DELETE); has_action = 1; depth_first = 1; }
	else if (IS("-prune")) n = mk(T_PRUNE);
	else if (IS("-quit")) n = mk(T_QUIT);
	else if (IS("-exec")) {
		n = mk(T_EXEC);
		has_action = 1;
		n->argv = av + pos;
		while (pos < ac && strcmp(av[pos], ";") &&
		       !(!strcmp(av[pos], "+") && pos > 0 && !strcmp(av[pos - 1], "{}")))
			pos++;
		if (pos >= ac)
			uc_die("missing ';' or '+' after -exec");
		n->argc = (av + pos) - n->argv;
		n->plus = av[pos][0] == '+';
		if (n->plus)
			n->argc--; /* drop the trailing {} */
		if (n->argc < 1)
			uc_die("-exec needs a command");
		pos++;
	}
	/* options: always true */
	else if (IS("-maxdepth")) { maxdepth = (int)uc_atoll(need(a)); n = mk(T_TRUE); }
	else if (IS("-mindepth")) { mindepth = (int)uc_atoll(need(a)); n = mk(T_TRUE); }
	else if (IS("-depth")) { depth_first = 1; n = mk(T_TRUE); }
	else if (IS("-xdev") || IS("-mount")) { xdev = 1; n = mk(T_TRUE); }
	else if (IS("-follow")) { follow = 1; n = mk(T_TRUE); }
	else uc_die("unknown predicate '%s'", a);
#undef IS
	return n;
}

static struct node *parse_and(void)
{
	struct node *l = parse_primary();
	while (pos < ac && strcmp(av[pos], "-o") && strcmp(av[pos], "-or") &&
	       strcmp(av[pos], ")")) {
		struct node *n = mk(T_AND);
		if (!strcmp(av[pos], "-a") || !strcmp(av[pos], "-and"))
			pos++;
		n->l = l;
		n->r = parse_primary();
		l = n;
	}
	return l;
}

static struct node *parse_or(void)
{
	struct node *l = parse_and();
	while (pos < ac && (!strcmp(av[pos], "-o") || !strcmp(av[pos], "-or"))) {
		struct node *n = mk(T_OR);
		pos++;
		n->l = l;
		n->r = parse_and();
		l = n;
	}
	return l;
}

static int cmpnum(const struct node *n, long long v)
{
	return n->cmp > 0 ? v > n->n : n->cmp < 0 ? v < n->n : v == n->n;
}

static char *subst(const char *arg, const char *path)
{
	const char *p = strstr(arg, "{}");
	if (!p)
		return xstrdup(arg);
	return xasprintf("%.*s%s%s", (int)(p - arg), arg, path, p + 2);
}

static int run_exec(struct node *n, const char *path)
{
	char **argv = xmalloc(sizeof(char *) * (n->argc + n->nbatch + 1));
	int i, k = 0, st;
	pid_t pid;
	if (n->plus) {
		for (i = 0; i < n->argc; i++)
			argv[k++] = n->argv[i];
		for (i = 0; i < n->nbatch; i++)
			argv[k++] = n->batch[i];
	} else {
		for (i = 0; i < n->argc; i++)
			argv[k++] = subst(n->argv[i], path);
	}
	argv[k] = NULL;
	pid = uc_spawn(argv);
	st = pid < 0 ? 1 : uc_wait(pid);
	if (!n->plus)
		for (i = 0; i < k; i++)
			free(argv[i]);
	free(argv);
	return st;
}

static void flush_exec(struct node *n)
{
	int i;
	if (!n)
		return;
	if (n->type == T_EXEC && n->plus && n->nbatch) {
		if (run_exec(n, NULL))
			rc = 1;
		for (i = 0; i < n->nbatch; i++)
			free(n->batch[i]);
		n->nbatch = 0;
	}
	flush_exec(n->l);
	flush_exec(n->r);
}

static int is_empty(const char *path, const struct stat *st)
{
	if (S_ISREG(st->st_mode))
		return st->st_size == 0;
	if (S_ISDIR(st->st_mode)) {
		DIR *d = opendir(path);
		struct dirent *de;
		int empty = 1;
		if (!d) return 0;
		while ((de = readdir(d)))
			if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) { empty = 0; break; }
		closedir(d);
		return empty;
	}
	return 0;
}

static int eval(struct node *n, const char *path, const struct stat *st)
{
	const char *base;
	switch (n->type) {
	case T_AND: return eval(n->l, path, st) && eval(n->r, path, st);
	case T_OR: return eval(n->l, path, st) || eval(n->r, path, st);
	case T_NOT: return !eval(n->l, path, st);
	case T_NAME: case T_INAME:
		base = uc_basename(path);
		if (!*base) base = path;
		return fnmatch(n->s, base, n->type == T_INAME ? FNM_CASEFOLD : 0) == 0;
	case T_PATH: return fnmatch(n->s, path, 0) == 0;
	case T_TYPE: {
		mode_t m = st->st_mode;
		switch (n->s[0]) {
		case 'f': return S_ISREG(m);
		case 'd': return S_ISDIR(m);
		case 'l': return S_ISLNK(m);
		case 'c': return S_ISCHR(m);
		case 'b': return S_ISBLK(m);
		case 'p': return S_ISFIFO(m);
		case 's': return S_ISSOCK(m);
		}
		return 0;
	}
	case T_SIZE: return cmpnum(n, (st->st_size + n->unit - 1) / n->unit);
	case T_MTIME: return cmpnum(n, (now - st->st_mtime) / 86400);
	case T_MMIN: return cmpnum(n, (now - st->st_mtime + 59) / 60);
	case T_LINKS: return cmpnum(n, st->st_nlink);
	case T_NEWER: return st->st_mtime > n->n;
	case T_EMPTY: return is_empty(path, st);
	case T_PERM: {
		mode_t m = st->st_mode & 07777;
		if (n->cmp < 0) return (m & n->n) == n->n;
		if (n->cmp > 0) return n->n ? (m & n->n) != 0 : 1;
		return m == n->n;
	}
	case T_USER: return st->st_uid == (uid_t)n->n;
	case T_GROUP: return st->st_gid == (gid_t)n->n;
	case T_TRUE: return 1;
	case T_FALSE: return 0;
	case T_PRINT: puts(path); return 1;
	case T_PRINT0: fputs(path, stdout); putchar(0); return 1;
	case T_PRUNE: prune = 1; return 1;
	case T_QUIT: quit = 1; return 1;
	case T_DELETE:
		if ((S_ISDIR(st->st_mode) ? rmdir(path) : unlink(path)) < 0) {
			uc_pwarn("cannot delete '%s'", path);
			rc = 1;
			return 0;
		}
		return 1;
	case T_EXEC:
		if (n->plus) {
			n->batch = xrealloc(n->batch, sizeof(char *) * (n->nbatch + 1));
			n->batch[n->nbatch++] = xstrdup(path);
			if (n->nbatch >= 512)
				flush_exec(n);
			return 1;
		}
		return run_exec(n, path) == 0;
	}
	return 0;
}

static void walk(struct node *root, const char *path, int depth)
{
	struct stat st;
	if (quit)
		return;
	if ((follow ? stat(path, &st) : lstat(path, &st)) < 0 &&
	    (!follow || lstat(path, &st) < 0)) {
		uc_pwarn("%s", path);
		rc = 1;
		return;
	}
	if (depth == 0)
		root_dev = st.st_dev;
	else if (xdev && st.st_dev != root_dev)
		return;
	prune = 0;
	if (!depth_first && depth >= mindepth)
		eval(root, path, &st);
	if (S_ISDIR(st.st_mode) && !prune && !quit && (maxdepth < 0 || depth < maxdepth)) {
		DIR *d = opendir(path);
		struct dirent *de;
		if (!d) {
			uc_pwarn("%s", path);
			rc = 1;
		} else {
			while (!quit && (de = readdir(d))) {
				char *p;
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
					continue;
				p = uc_path_join(path, de->d_name);
				walk(root, p, depth + 1);
				free(p);
			}
			closedir(d);
		}
	}
	if (depth_first && depth >= mindepth && !quit)
		eval(root, path, &st);
}

int find_main(int argc, char **argv)
{
	struct node *root;
	int i, npaths = 0;
	char **paths;

	now = time(NULL);
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-L") || !strcmp(argv[i], "-H")) { follow = 1; continue; }
		if (argv[i][0] == '-' || !strcmp(argv[i], "(") || !strcmp(argv[i], "!"))
			break;
		npaths++;
	}
	paths = argv + (i - npaths);
	av = argv;
	ac = argc;
	pos = i;
	root = pos < ac ? parse_or() : mk(T_TRUE);
	if (pos < ac)
		uc_die("unexpected '%s'", av[pos]);
	if (!has_action) {
		struct node *n = mk(T_AND);
		n->l = root;
		n->r = mk(T_PRINT);
		root = n;
	}
	if (!npaths)
		walk(root, ".", 0);
	for (i = 0; i < npaths && !quit; i++) {
		if (!strcmp(paths[i], "-L") || !strcmp(paths[i], "-H"))
			continue;
		walk(root, paths[i], 0);
	}
	flush_exec(root);
	return rc;
}
