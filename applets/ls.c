/* SPDX-License-Identifier: MIT */
/* ls - list directory contents */
#include "libuc.h"
#include <dirent.h>
#include <pwd.h>
#include <grp.h>
#include <sys/sysmacros.h>

//group:files
//summary:list directory contents
//applet:ls ls_main
//usage:[-1aAlhdFRrtSinpG] [FILE]...
//usage:List information about FILEs (default: current directory).
//usage:Output is in columns on a terminal, colored unless NO_COLOR is set.
//usage:  -1  one entry per line          -l  long listing
//usage:  -a  include entries starting .  -A  like -a without . and ..
//usage:  -h  human-readable sizes        -d  list directories themselves
//usage:  -F  append indicator (*/=@|)    -p  append / to directories
//usage:  -R  list subdirectories         -r  reverse sort order
//usage:  -t  sort by modification time   -S  sort by size
//usage:  -i  show inode numbers          -n  numeric uid/gid
//usage:  -G  no color
//example:ls -la
//example:ls -lhS                          # largest first
//example:ls -lt | head                    # newest first
//example:ls -R src

struct ent {
	char *name;     /* display name */
	char *path;     /* full path for stat/readlink */
	struct stat st;
};

static int o_long, o_all, o_almost, o_human, o_dir, o_class, o_slash, o_rec;
static int o_rev, o_time, o_size, o_inode, o_numeric, o_one, color, many;

static int cmp_ent(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;
	int r = 0;
	if (o_time) {
		if (x->st.st_mtim.tv_sec != y->st.st_mtim.tv_sec)
			r = x->st.st_mtim.tv_sec < y->st.st_mtim.tv_sec ? 1 : -1;
		else if (x->st.st_mtim.tv_nsec != y->st.st_mtim.tv_nsec)
			r = x->st.st_mtim.tv_nsec < y->st.st_mtim.tv_nsec ? 1 : -1;
	} else if (o_size && x->st.st_size != y->st.st_size) {
		r = x->st.st_size < y->st.st_size ? 1 : -1;
	}
	if (!r)
		r = strcmp(x->name, y->name);
	return o_rev ? -r : r;
}

static char indicator(mode_t m)
{
	if (S_ISDIR(m)) return '/';
	if (!o_class) return 0;
	if (S_ISLNK(m)) return '@';
	if (S_ISFIFO(m)) return '|';
	if (S_ISSOCK(m)) return '=';
	if (m & 0111) return '*';
	return 0;
}

static int print_name(const struct ent *e)
{
	const char *c = color ? uc_lscolor(e->st.st_mode) : NULL;
	char ind = (o_class || o_slash) ? indicator(e->st.st_mode) : 0;
	int len = strlen(e->name);
	if (c)
		printf("%s%s" UC_RESET, c, e->name);
	else
		fputs(e->name, stdout);
	if (ind) {
		putchar(ind);
		len++;
	}
	return len;
}

static void print_long(struct ent *v, size_t n)
{
	size_t i;
	int wl = 1, wu = 1, wg = 1, ws = 1, wi = 1;
	char buf[64], hb[16];
	time_t now = time(NULL);
	unsigned long long blocks = 0;

	/* first pass: column widths */
	for (i = 0; i < n; i++) {
		struct stat *s = &v[i].st;
		struct passwd *pw = o_numeric ? NULL : getpwuid(s->st_uid);
		struct group *gr = o_numeric ? NULL : getgrgid(s->st_gid);
		int l;
		blocks += s->st_blocks;
		l = snprintf(buf, sizeof(buf), "%lu", (unsigned long)s->st_nlink); if (l > wl) wl = l;
		l = pw ? (int)strlen(pw->pw_name) : snprintf(buf, sizeof(buf), "%u", s->st_uid); if (l > wu) wu = l;
		l = gr ? (int)strlen(gr->gr_name) : snprintf(buf, sizeof(buf), "%u", s->st_gid); if (l > wg) wg = l;
		if (S_ISCHR(s->st_mode) || S_ISBLK(s->st_mode))
			l = snprintf(buf, sizeof(buf), "%u, %u", major(s->st_rdev), minor(s->st_rdev));
		else
			l = strlen(o_human ? uc_human(s->st_size, hb) : (snprintf(buf, sizeof(buf), "%lld", (long long)s->st_size), buf));
		if (l > ws) ws = l;
		l = snprintf(buf, sizeof(buf), "%lu", (unsigned long)s->st_ino); if (l > wi) wi = l;
	}
	if (many >= 0)
		printf("total %s\n", o_human ? uc_human(blocks * 512, hb) :
		       (snprintf(buf, sizeof(buf), "%llu", blocks / 2), buf));

	for (i = 0; i < n; i++) {
		struct stat *s = &v[i].st;
		struct passwd *pw = o_numeric ? NULL : getpwuid(s->st_uid);
		struct group *gr = o_numeric ? NULL : getgrgid(s->st_gid);
		char mode[11], tbuf[32];
		struct tm tm;

		if (o_inode)
			printf("%*lu ", wi, (unsigned long)s->st_ino);
		uc_mode_string(s->st_mode, mode);
		printf("%s %*lu ", mode, wl, (unsigned long)s->st_nlink);
		if (pw) printf("%-*s ", wu, pw->pw_name); else printf("%-*u ", wu, s->st_uid);
		if (gr) printf("%-*s ", wg, gr->gr_name); else printf("%-*u ", wg, s->st_gid);
		if (S_ISCHR(s->st_mode) || S_ISBLK(s->st_mode)) {
			snprintf(buf, sizeof(buf), "%u, %u", major(s->st_rdev), minor(s->st_rdev));
			printf("%*s ", ws, buf);
		} else if (o_human) {
			printf("%*s ", ws, uc_human(s->st_size, hb));
		} else {
			printf("%*lld ", ws, (long long)s->st_size);
		}
		localtime_r(&s->st_mtime, &tm);
		strftime(tbuf, sizeof(tbuf),
			 (s->st_mtime > now - 15778476 && s->st_mtime < now + 3600)
			 ? "%b %e %H:%M" : "%b %e  %Y", &tm);
		printf("%s ", tbuf);
		print_name(&v[i]);
		if (S_ISLNK(s->st_mode)) {
			char t[PATH_MAX];
			ssize_t l = readlink(v[i].path, t, sizeof(t) - 1);
			if (l >= 0) {
				t[l] = 0;
				printf(" -> %s", t);
			}
		}
		putchar('\n');
	}
}

static void print_columns(struct ent *v, size_t n)
{
	size_t i, maxw = 0, cols, rows, r, c;
	int tw;

	if (o_one || !isatty(1)) {
		for (i = 0; i < n; i++) {
			if (o_inode) printf("%lu ", (unsigned long)v[i].st.st_ino);
			print_name(&v[i]);
			putchar('\n');
		}
		return;
	}
	for (i = 0; i < n; i++) {
		size_t l = strlen(v[i].name) + ((o_class || o_slash) ? 1 : 0);
		if (o_inode) l += 8;
		if (l > maxw) maxw = l;
	}
	maxw += 2;
	tw = uc_term_width();
	cols = tw / maxw ? tw / maxw : 1;
	rows = (n + cols - 1) / cols;
	for (r = 0; r < rows; r++) {
		for (c = 0; c < cols; c++) {
			size_t idx = c * rows + r;
			int w;
			if (idx >= n) break;
			if (o_inode) printf("%7lu ", (unsigned long)v[idx].st.st_ino);
			w = print_name(&v[idx]) + (o_inode ? 8 : 0);
			if (c + 1 < cols && (c + 1) * rows + r < n)
				printf("%*s", (int)(maxw - w), "");
		}
		putchar('\n');
	}
}

static void print_list(struct ent *v, size_t n)
{
	qsort(v, n, sizeof(*v), cmp_ent);
	if (o_long)
		print_long(v, n);
	else
		print_columns(v, n);
}

static void free_ents(struct ent *v, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++) {
		free(v[i].name);
		free(v[i].path);
	}
	free(v);
}

static int list_dir(const char *dir, int header)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	struct ent *v = NULL;
	size_t n = 0, cap = 0, i;
	int rc = 0;

	if (!d) {
		uc_pwarn("cannot open directory '%s'", dir);
		return 1;
	}
	if (header)
		printf("%s:\n", dir);
	while ((de = readdir(d))) {
		const char *nm = de->d_name;
		if (nm[0] == '.') {
			if (!o_all && !o_almost) continue;
			if (o_almost && (!nm[1] || (nm[1] == '.' && !nm[2]))) continue;
		}
		if (n == cap)
			v = xrealloc(v, (cap = cap ? cap * 2 : 64) * sizeof(*v));
		v[n].name = xstrdup(nm);
		v[n].path = uc_path_join(dir, nm);
		if (lstat(v[n].path, &v[n].st) < 0) {
			uc_pwarn("%s", v[n].path);
			memset(&v[n].st, 0, sizeof(v[n].st));
			rc = 1;
		}
		n++;
	}
	closedir(d);
	many = 0;
	print_list(v, n);
	if (o_rec) {
		for (i = 0; i < n; i++) {
			const char *nm = v[i].name;
			if (!S_ISDIR(v[i].st.st_mode) || (nm[0] == '.' &&
			    (!nm[1] || (nm[1] == '.' && !nm[2]))))
				continue;
			putchar('\n');
			rc |= list_dir(v[i].path, 1);
		}
	}
	free_ents(v, n);
	return rc;
}

int ls_main(int argc, char **argv)
{
	int c, rc = 0, nocolor = 0;
	struct ent *files = NULL;
	char **dirs = NULL;
	size_t nf = 0, nd = 0, i;

	while ((c = getopt(argc, argv, "1aAlhdFRrtSinpGgoCx")) != -1) {
		switch (c) {
		case '1': o_one = 1; break;
		case 'a': o_all = 1; break;
		case 'A': o_almost = 1; break;
		case 'l': case 'g': case 'o': o_long = 1; break;
		case 'h': o_human = 1; break;
		case 'd': o_dir = 1; break;
		case 'F': o_class = 1; break;
		case 'p': o_slash = 1; break;
		case 'R': o_rec = 1; break;
		case 'r': o_rev = 1; break;
		case 't': o_time = 1; break;
		case 'S': o_size = 1; break;
		case 'i': o_inode = 1; break;
		case 'n': o_numeric = o_long = 1; break;
		case 'G': nocolor = 1; break;
		case 'C': case 'x': break;
		default: return uc_usage();
		}
	}
	color = !nocolor && uc_use_color(1);
	argc -= optind;
	argv += optind;
	if (argc == 0) {
		static char *dot[] = { ".", NULL };
		argv = dot;
		argc = 1;
	}
	files = xmalloc(sizeof(*files) * argc);
	dirs = xmalloc(sizeof(*dirs) * argc);
	for (i = 0; i < (size_t)argc; i++) {
		struct stat st;
		if (stat(argv[i], &st) < 0 && lstat(argv[i], &st) < 0) {
			uc_pwarn("cannot access '%s'", argv[i]);
			rc = 2;
			continue;
		}
		if (S_ISDIR(st.st_mode) && !o_dir) {
			dirs[nd++] = argv[i];
		} else {
			if (o_long || o_class)
				lstat(argv[i], &st);
			files[nf].name = xstrdup(argv[i]);
			files[nf].path = xstrdup(argv[i]);
			files[nf].st = st;
			nf++;
		}
	}
	many = -1;
	if (nf)
		print_list(files, nf);
	free_ents(files, nf);
	for (i = 0; i < nd; i++) {
		if (nf || i)
			putchar('\n');
		rc |= list_dir(dirs[i], nd + nf > 1 || o_rec);
	}
	free(dirs);
	return rc;
}
