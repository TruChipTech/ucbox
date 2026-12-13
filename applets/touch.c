/* SPDX-License-Identifier: MIT */
/* touch - change file timestamps / create empty files */
#include "libuc.h"

//group:files
//summary:change timestamps, create empty files
//applet:touch touch_main
//usage:[-acm] [-d DATE] [-r REF] FILE...
//usage:Update access and modification times; create missing FILEs.
//usage:  -a       change only the access time
//usage:  -m       change only the modification time
//usage:  -c       do not create missing files
//usage:  -d DATE  use DATE: "YYYY-MM-DD [HH:MM[:SS]]", "@EPOCH",
//usage:           "HH:MM", now, yesterday, tomorrow
//usage:  -r REF   use the times of file REF
//example:touch newfile
//example:touch -d "2024-01-01 00:00" old
//example:touch -r reference.txt target.txt

int touch_main(int argc, char **argv)
{
	int c, nocreate = 0, a = 0, m = 0, rc = 0;
	struct timespec ts[2];
	struct stat st;
	time_t t;

	ts[0].tv_nsec = ts[1].tv_nsec = UTIME_NOW;
	while ((c = getopt(argc, argv, "acmd:r:fh")) != -1) {
		switch (c) {
		case 'a': a = 1; break;
		case 'm': m = 1; break;
		case 'c': nocreate = 1; break;
		case 'd':
			if (uc_parse_date(optarg, &t) < 0)
				uc_die("invalid date '%s'", optarg);
			ts[0].tv_sec = ts[1].tv_sec = t;
			ts[0].tv_nsec = ts[1].tv_nsec = 0;
			break;
		case 'r':
			if (stat(optarg, &st) < 0)
				uc_pdie("%s", optarg);
			ts[0] = st.st_atim;
			ts[1] = st.st_mtim;
			break;
		case 'f': case 'h': break;
		default: return uc_usage();
		}
	}
	if (a && !m) ts[1].tv_nsec = UTIME_OMIT;
	if (m && !a) ts[0].tv_nsec = UTIME_OMIT;
	if (optind >= argc)
		return uc_usage();
	for (; optind < argc; optind++) {
		const char *f = argv[optind];
		if (utimensat(AT_FDCWD, f, ts, 0) == 0)
			continue;
		if (errno == ENOENT && !nocreate) {
			int fd = open(f, O_WRONLY | O_CREAT, 0666);
			if (fd >= 0) {
				futimens(fd, ts);
				close(fd);
				continue;
			}
		} else if (errno == ENOENT) {
			continue;
		}
		uc_pwarn("cannot touch '%s'", f);
		rc = 1;
	}
	return rc;
}
