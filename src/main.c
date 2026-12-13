/* SPDX-License-Identifier: MIT */
/*
 * main.c - ucbox multi-call dispatcher
 *
 * Invoked as "ucbox CMD ARGS..." or through a link named after a command.
 */
#include "libuc.h"

struct applet {
	const char *name;
	int (*main)(int, char **);
	const char *usage;
};

#define APPLET(n, f, u) int f(int, char **);
#include "applets.h"
#undef APPLET

static const struct applet applets[] = {
#if FEATURE_HELP
#define APPLET(n, f, u) { n, f, u },
#else
#define APPLET(n, f, u) { n, f, NULL },
#endif
#include "applets.h"
#undef APPLET
	{ NULL, NULL, NULL }
};
#define NAPPLETS ((int)ARRAY_SIZE(applets) - 1)

static int cmp_applet(const void *k, const void *e)
{
	return strcmp(k, ((const struct applet *)e)->name);
}

static const struct applet *find_applet(const char *name)
{
	return bsearch(name, applets, NAPPLETS, sizeof(applets[0]), cmp_applet);
}

int ucbox_has_applet(const char *name)
{
	return find_applet(name) != NULL;
}

const char *ucbox_applet_at(int i)
{
	return i >= 0 && i < NAPPLETS ? applets[i].name : NULL;
}

int ucbox_run(int argc, char **argv)
{
	const struct applet *a = find_applet(uc_basename(argv[0]));
	int r;

	if (!a)
		return -1;
	applet_name = a->name;
	applet_usage = a->usage;
	if (argc > 1 && !strcmp(argv[1], "--help") && strcmp(a->name, "echo") &&
	    strcmp(a->name, "test") && strcmp(a->name, "[")) {
		uc_help(stdout);
		return 0;
	}
	r = a->main(argc, argv);
	if (fflush(stdout) != 0 && errno != EPIPE) {
		uc_pwarn("write error");
		if (!r)
			r = 1;
	}
	return r;
}

/* ------------------------------------------------------------ helpers */

#if FEATURE_SUGGEST
static int distance(const char *a, const char *b)
{
	int la = strlen(a), lb = strlen(b), i, j, prev[33], cur[33];
	if (la > 32 || lb > 32)
		return 99;
	for (j = 0; j <= lb; j++)
		prev[j] = j;
	for (i = 1; i <= la; i++) {
		cur[0] = i;
		for (j = 1; j <= lb; j++) {
			int c = prev[j - 1] + (a[i - 1] != b[j - 1]);
			if (prev[j] + 1 < c) c = prev[j] + 1;
			if (cur[j - 1] + 1 < c) c = cur[j - 1] + 1;
			cur[j] = c;
		}
		memcpy(prev, cur, sizeof(int) * (lb + 1));
	}
	return prev[lb];
}
#endif

static int unknown(const char *name)
{
	fprintf(stderr, "ucbox: '%s': command not found\n", name);
#if FEATURE_SUGGEST
	{
		int i, n = 0;
		size_t len = strlen(name);
		for (i = 0; i < NAPPLETS; i++) {
			const char *a = applets[i].name;
			if (distance(name, a) <= (len > 3 ? 2 : 1) ||
			    (len >= 2 && !strncmp(a, name, len))) {
				fprintf(stderr, n++ ? ", %s" : "Did you mean: %s", a);
				if (n == 6)
					break;
			}
		}
		if (n)
			fputs("?\n", stderr);
	}
#endif
	return 127;
}

static const char *short_desc(const struct applet *a)
{
#if FEATURE_HELP
	const char *nl = a->usage ? strchr(a->usage, '\n') : NULL;
	return nl ? nl + 1 : "";
#else
	(void)a;
	return "";
#endif
}

static void list_columns(void)
{
	int i, cols, col = 0;
	size_t w = 0;
	int tw = uc_term_width();
	for (i = 0; i < NAPPLETS; i++)
		if (strlen(applets[i].name) > w)
			w = strlen(applets[i].name);
	w += 2;
	cols = (tw - 2) / w ? (tw - 2) / w : 1;
	for (i = 0; i < NAPPLETS; i++) {
		printf("%s%-*s", col ? "" : "  ", (int)w, applets[i].name);
		if (++col == cols || i + 1 == NAPPLETS) {
			putchar('\n');
			col = 0;
		}
	}
}

static int usage_main(void)
{
	printf("ucbox " UC_VERSION " - tiny, configurable multi-call userland\n\n"
	       "Usage: ucbox COMMAND [ARGS]...     run a command\n"
	       "       COMMAND [ARGS]...           via a link named COMMAND\n"
	       "       COMMAND --help              help for any command\n\n"
	       "Options:\n"
	       "  --list               list commands, one per line\n"
	       "  --list-full          list commands with descriptions\n"
#if FEATURE_INSTALL
	       "  --install [-H] [-f] DIR\n"
	       "                       create a link per command in DIR\n"
	       "                       (-H hard links, -f replace existing)\n"
	       "  --uninstall DIR      remove links that point to this binary\n"
#endif
	       "  --config             show the build configuration\n"
	       "  --version            show version\n\n"
	       "Commands (%u):\n", (unsigned)NAPPLETS);
	list_columns();
	return 0;
}

#if FEATURE_INSTALL
static int install(int argc, char **argv, int uninstall)
{
	char self[PATH_MAX];
	const char *dir = NULL, *target = self;
	int hard = 0, force = 0, i, count = 0, rc = 0;
	ssize_t n;
	struct stat sst;

	applet_name = "ucbox";
	for (i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "-H")) hard = 1;
		else if (!strcmp(argv[i], "-s")) hard = 0;
		else if (!strcmp(argv[i], "-f")) force = 1;
		else dir = argv[i];
	}
	if (!dir)
		uc_die("missing directory (ucbox --%sinstall DIR)", uninstall ? "un" : "");
	n = readlink("/proc/self/exe", self, sizeof(self) - 1);
	if (n < 0)
		uc_pdie("cannot locate own binary");
	self[n] = 0;
	if (stat(self, &sst) < 0)
		uc_pdie("%s", self);
	if (!uninstall && uc_mkdir_p(dir, 0755) < 0)
		uc_pdie("%s", dir);
	/* binary inside DIR: use relative links ("ls -> ucbox") so the
	 * directory can be moved or packed into an image */
	{
		char rd[PATH_MAX];
		const char *b = strrchr(self, '/');
		if (b && realpath(dir, rd) && (size_t)(b - self) == strlen(rd) &&
		    !strncmp(self, rd, b - self))
			target = b + 1;
		else if (b && b == self && realpath(dir, rd) && !strcmp(rd, "/"))
			target = b + 1;
	}

	for (i = 0; i < NAPPLETS; i++) {
		char *p = uc_path_join(dir, applets[i].name);
		struct stat st;
		if (uninstall) {
			char t[PATH_MAX];
			ssize_t l = readlink(p, t, sizeof(t) - 1);
			int ours = 0;
			if (l > 0) {
				t[l] = 0;
				ours = !strcmp(t, self) || !strcmp(t, target);
			} else if (lstat(p, &st) == 0) {
				ours = st.st_ino == sst.st_ino && st.st_dev == sst.st_dev;
			}
			if (ours && unlink(p) == 0)
				count++;
		} else {
			if (force)
				unlink(p);
			if ((hard ? link(self, p) : symlink(target, p)) < 0) {
				if (errno == EEXIST)
					uc_warn("%s exists, skipped (use -f to replace)", p);
				else
					uc_pwarn("%s", p);
				rc = 1;
			} else {
				count++;
			}
		}
		free(p);
	}
	printf("ucbox: %s %d links in %s\n", uninstall ? "removed" : "created", count, dir);
	return rc;
}
#endif

int main(int argc, char **argv)
{
	const char *base = uc_basename(argv[0]);
	const char *o;

	/* login shells are started as "-sh": strip the dash */
	if (base[0] == '-' && base[1]) {
		base++;
		uc_login = 1;
		argv[0] = (char *)base;
	}
	int r;
	int i;

	/* called through a link named after a command? (any other name,
	 * e.g. "ucbox" or "ucbox-1.0", behaves as the multi-call front end) */
	if (strncmp(base, "ucbox", 5)) {
		r = ucbox_run(argc, argv);
		if (r >= 0)
			return r;
	}
	if (argc < 2)
		return usage_main();

	o = argv[1];
	if (o[0] == '-' && o[1] == '-') {
		if (!strcmp(o, "--help"))
			return usage_main();
		if (!strcmp(o, "--version")) {
			puts("ucbox " UC_VERSION);
			return 0;
		}
		if (!strcmp(o, "--list") || !strcmp(o, "--list-full")) {
			for (i = 0; i < NAPPLETS; i++) {
				if (o[6])
					printf("%-12s %s\n", applets[i].name, short_desc(&applets[i]));
				else
					puts(applets[i].name);
			}
			return 0;
		}
		if (!strcmp(o, "--config")) {
			printf("ucbox %s, %u commands\n%s%-22s %s\n%-22s %s\n", UC_VERSION,
			       (unsigned)NAPPLETS, UC_CONFIG_STR, "CC", UC_CC, "STATIC", UC_STATIC);
			return 0;
		}
#if FEATURE_INSTALL
		if (!strcmp(o, "--install") || !strcmp(o, "--uninstall"))
			return install(argc - 2, argv + 2, o[2] == 'u');
#endif
		fprintf(stderr, "ucbox: unknown option '%s' (try --help)\n", o);
		return 1;
	}
	r = ucbox_run(argc - 1, argv + 1);
	return r >= 0 ? r : unknown(argv[1]);
}
