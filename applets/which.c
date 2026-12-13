/* SPDX-License-Identifier: MIT */
/* which - locate a command in PATH */
#include "libuc.h"

//group:system
//summary:locate a command in PATH
//applet:which which_main
//usage:[-a] COMMAND...
//usage:Print the full path of each COMMAND found in PATH.
//usage:Reports built-in commands that have no file in PATH.
//usage:  -a  print all matches, not just the first
//example:which sh
//example:which -a python3

int which_main(int argc, char **argv)
{
	int c, all = 0, rc = 0;
	const char *path = getenv("PATH");

	while ((c = getopt(argc, argv, "a")) != -1) {
		if (c == 'a') all = 1;
		else return uc_usage();
	}
	if (optind >= argc)
		return uc_usage();
	if (!path) path = "/usr/local/bin:/usr/bin:/bin";
	for (; optind < argc; optind++) {
		const char *name = argv[optind], *p = path;
		int found = 0;
		if (strchr(name, '/')) {
			if (access(name, X_OK) == 0) { puts(name); continue; }
			rc = 1;
			continue;
		}
		while (*p || p == path) {
			size_t l = strcspn(p, ":");
			char *f = xasprintf("%.*s/%s", (int)(l ? l : 1), l ? p : ".", name);
			struct stat st;
			if (stat(f, &st) == 0 && S_ISREG(st.st_mode) && access(f, X_OK) == 0) {
				puts(f);
				found = 1;
			}
			free(f);
			if (found && !all) break;
			p += l;
			if (!*p) break;
			p++;
		}
		if (!found) {
			if (ucbox_has_applet(name))
				printf("%s: ucbox built-in\n", name);
			else
				rc = 1;
		}
	}
	return rc;
}
