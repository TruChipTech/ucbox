/* SPDX-License-Identifier: MIT */
/* tree - list directory contents as a tree */
#include "libuc.h"
#include <dirent.h>
#include <fnmatch.h>

//group:files
//summary:show directories as a tree
//applet:tree tree_main
//usage:[-adfsphAn] [-L LEVEL] [-I PATTERN] [-P PATTERN] [DIR]...
//usage:Show directories as an indented tree.
//usage:  -a          include hidden files
//usage:  -d          list directories only
//usage:  -f          print full path of each entry
//usage:  -s          show size in bytes      -h  human-readable size
//usage:  -p          show permissions
//usage:  -L LEVEL    descend at most LEVEL directories
//usage:  -I PATTERN  exclude names matching PATTERN (a|b allowed)
//usage:  -P PATTERN  list only files matching PATTERN
//usage:  -A          ASCII lines instead of UTF-8 box drawing
//usage:  -n          no color
//example:tree
//example:tree -L 2 -d /etc
//example:tree -I "node_modules|.git"
//example:tree -hA

static int o_all, o_dirs, o_full, o_size, o_human, o_perm, o_ascii, color;
static int maxlevel = -1;
static const char *exclude, *include;
static unsigned long ndirs, nfiles;

static int match_any(const char *pats, const char *name)
{
	char buf[256];
	const char *p = pats;
	while (*p) {
		size_t l = strcspn(p, "|");
		if (l < sizeof(buf)) {
			memcpy(buf, p, l);
			buf[l] = 0;
			if (fnmatch(buf, name, 0) == 0)
				return 1;
		}
		p += l;
		if (*p) p++;
	}
	return 0;
}

static int cmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void print_entry(const char *path, const char *name, const struct stat *st)
{
	const char *c = color ? uc_lscolor(st->st_mode) : NULL;
	if (o_perm || o_size || o_human) {
		char m[11], h[16];
		putchar('[');
		if (o_perm) {
			uc_mode_string(st->st_mode, m);
			fputs(m, stdout);
			if (o_size || o_human) putchar(' ');
		}
		if (o_human) printf("%5s", uc_human(st->st_size, h));
		else if (o_size) printf("%10lld", (long long)st->st_size);
		fputs("]  ", stdout);
	}
	if (c) printf("%s%s" UC_RESET, c, o_full ? path : name);
	else fputs(o_full ? path : name, stdout);
	if (S_ISLNK(st->st_mode)) {
		char t[PATH_MAX];
		ssize_t l = readlink(path, t, sizeof(t) - 1);
		if (l >= 0) { t[l] = 0; printf(" -> %s", t); }
	}
	putchar('\n');
}

static void tree(const char *dir, char *prefix, size_t plen, int level)
{
	DIR *d;
	struct dirent *de;
	char **names = NULL;
	size_t n = 0, cap = 0, i;

	if (maxlevel >= 0 && level >= maxlevel)
		return;
	if (!(d = opendir(dir))) {
		printf("%s  [error opening dir]\n", prefix);
		return;
	}
	while ((de = readdir(d))) {
		const char *nm = de->d_name;
		if (!strcmp(nm, ".") || !strcmp(nm, ".."))
			continue;
		if (nm[0] == '.' && !o_all)
			continue;
		if (exclude && match_any(exclude, nm))
			continue;
		if (n == cap)
			names = xrealloc(names, (cap = cap ? cap * 2 : 32) * sizeof(char *));
		names[n++] = xstrdup(nm);
	}
	closedir(d);
	qsort(names, n, sizeof(char *), cmp);

	for (i = 0; i < n; i++) {
		char *path = uc_path_join(dir, names[i]);
		struct stat st;
		int last = i + 1 == n, isdir;
		if (lstat(path, &st) < 0)
			memset(&st, 0, sizeof(st));
		isdir = S_ISDIR(st.st_mode);
		if ((o_dirs && !isdir) || (include && !isdir && !match_any(include, names[i]))) {
			free(path);
			free(names[i]);
			continue;
		}
		fputs(prefix, stdout);
		fputs(o_ascii ? (last ? "`-- " : "|-- ")
		      : (last ? "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 " : "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80 "),
		      stdout);
		print_entry(path, names[i], &st);
		if (isdir) {
			const char *add = o_ascii ? (last ? "    " : "|   ")
				: (last ? "    " : "\xe2\x94\x82   ");
			size_t al = strlen(add);
			ndirs++;
			if (plen + al < 4000) {
				memcpy(prefix + plen, add, al + 1);
				tree(path, prefix, plen + al, level + 1);
				prefix[plen] = 0;
			}
		} else {
			nfiles++;
		}
		free(path);
		free(names[i]);
	}
	free(names);
}

int tree_main(int argc, char **argv)
{
	int c, nocolor = 0, i;
	char prefix[4096];
	const char *lang;

	lang = getenv("LC_ALL");
	if (!lang || !*lang) lang = getenv("LC_CTYPE");
	if (!lang || !*lang) lang = getenv("LANG");
	o_ascii = !(lang && (strstr(lang, "UTF-8") || strstr(lang, "utf8")));

	while ((c = getopt(argc, argv, "adfsphAnL:I:P:")) != -1) {
		switch (c) {
		case 'a': o_all = 1; break;
		case 'd': o_dirs = 1; break;
		case 'f': o_full = 1; break;
		case 's': o_size = 1; break;
		case 'h': o_human = 1; break;
		case 'p': o_perm = 1; break;
		case 'A': o_ascii = 1; break;
		case 'n': nocolor = 1; break;
		case 'L': maxlevel = (int)uc_atoll(optarg); break;
		case 'I': exclude = optarg; break;
		case 'P': include = optarg; break;
		default: return uc_usage();
		}
	}
	color = !nocolor && uc_use_color(1);
	if (optind == argc) {
		static char *dot[] = { ".", NULL };
		argv = dot;
		argc = 1;
		optind = 0;
	}
	for (i = optind; i < argc; i++) {
		struct stat st;
		if (stat(argv[i], &st) < 0) {
			uc_pwarn("%s", argv[i]);
			continue;
		}
		if (color && uc_lscolor(st.st_mode))
			printf("%s%s" UC_RESET "\n", uc_lscolor(st.st_mode), argv[i]);
		else
			puts(argv[i]);
		prefix[0] = 0;
		if (S_ISDIR(st.st_mode))
			tree(argv[i], prefix, 0, 0);
	}
	printf("\n%lu director%s", ndirs, ndirs == 1 ? "y" : "ies");
	if (!o_dirs)
		printf(", %lu file%s", nfiles, nfiles == 1 ? "" : "s");
	putchar('\n');
	return 0;
}
