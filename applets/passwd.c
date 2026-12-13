/* SPDX-License-Identifier: MIT */
/* passwd - change a user's password */
#include "libuc.h"
#if defined(__has_include)
#if __has_include(<crypt.h>)
#include <crypt.h>          /* glibc/libxcrypt; musl declares crypt() in unistd.h */
#endif
#endif
#include <pwd.h>
#include <termios.h>

//group:system
//summary:change a user's password
//applet:passwd passwd_main
//usage:[-d] [USER]
//usage:Set the password of USER (default: yourself) in /etc/shadow (or
//usage:/etc/passwd if there is no shadow file). Passwords are stored as
//usage:SHA-512 crypt hashes. Changing another user's password needs root.
//usage:  -d  delete the password: log in without one
//example:passwd                            # change your own password
//example:passwd -d root                    # passwordless root (testing only)

static int ask(const char *prompt, char *buf, size_t n)
{
	struct termios t, o;
	int tty = tcgetattr(0, &o) == 0;
	ssize_t r;
	fputs(prompt, stdout);
	fflush(stdout);
	if (tty) {
		t = o;
		t.c_lflag &= ~(ECHO | ECHOE | ECHOK);
		tcsetattr(0, TCSANOW, &t);
	}
	r = read(0, buf, n - 1);
	if (tty) {
		tcsetattr(0, TCSANOW, &o);
		putchar('\n');
	}
	if (r <= 0)
		return -1;
	buf[r] = 0;
	buf[strcspn(buf, "\r\n")] = 0;
	return 0;
}

/* replace field 2 (and in shadow, field 3: last change) of USER's line */
static int update(const char *file, const char *user, const char *hash, int shadow)
{
	char *data = uc_read_file(file, NULL), *line, *save = NULL, *tmp;
	FILE *f;
	int found = 0;
	size_t ul = strlen(user);
	struct stat st;

	if (!data)
		return -1;
	tmp = xasprintf("%s.tmp", file);
	if (stat(file, &st) < 0)
		st.st_mode = shadow ? 0600 : 0644;
	f = fopen(tmp, "w");
	if (!f)
		uc_pdie("%s", tmp);
	fchmod(fileno(f), st.st_mode & 07777);
	for (line = strtok_r(data, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char *c1, *c2, *c3;
		if (strncmp(line, user, ul) || line[ul] != ':' || !(c1 = line + ul) ||
		    !(c2 = strchr(c1 + 1, ':'))) {
			fprintf(f, "%s\n", line);
			continue;
		}
		found = 1;
		if (shadow && (c3 = strchr(c2 + 1, ':')))
			fprintf(f, "%s:%s:%ld%s\n", user, hash, (long)(time(NULL) / 86400), c3);
		else
			fprintf(f, "%s:%s%s\n", user, hash, c2);
	}
	free(data);
	if (fclose(f) != 0 || !found) {
		unlink(tmp);
		if (!found)
			uc_die("user '%s' not found in %s", user, file);
		uc_pdie("%s", tmp);
	}
	if (rename(tmp, file) < 0)
		uc_pdie("%s", file);
	free(tmp);
	return 0;
}

int passwd_main(int argc, char **argv)
{
	int c, del = 0, fd;
	struct passwd *pw;
	char p1[256], p2[256], salt[32], hash[160];
	unsigned char rnd[16];
	static const char a64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	const char *x;
	int i;

	while ((c = getopt(argc, argv, "d")) != -1) {
		if (c == 'd') del = 1;
		else return uc_usage();
	}
	pw = optind < argc ? getpwnam(argv[optind]) : getpwuid(getuid());
	if (!pw)
		uc_die("unknown user '%s'", optind < argc ? argv[optind] : "?");
	if (getuid() != 0 && pw->pw_uid != getuid())
		uc_die("only root can change the password of %s", pw->pw_name);

	if (del) {
		hash[0] = 0;
	} else {
		printf("Changing password for %s\n", pw->pw_name);
		if (ask("New password: ", p1, sizeof(p1)) < 0 ||
		    ask("Retype password: ", p2, sizeof(p2)) < 0)
			return 1;
		if (strcmp(p1, p2))
			uc_die("passwords do not match");
		if (!*p1)
			uc_die("empty password (use -d to remove the password)");
		fd = open("/dev/urandom", O_RDONLY);
		if (fd < 0 || read(fd, rnd, sizeof(rnd)) != (ssize_t)sizeof(rnd))
			uc_pdie("/dev/urandom");
		close(fd);
		strcpy(salt, "$6$");
		for (i = 0; i < 16; i++)
			salt[3 + i] = a64[rnd[i] & 63];
		salt[19] = '$';
		salt[20] = 0;
		x = crypt(p1, salt);
		memset(p1, 0, sizeof(p1));
		memset(p2, 0, sizeof(p2));
		if (!x || x[0] == '*')
			uc_die("crypt failed");
		snprintf(hash, sizeof(hash), "%s", x);
	}
	if (access("/etc/shadow", F_OK) == 0)
		update("/etc/shadow", pw->pw_name, hash, 1);
	else
		update("/etc/passwd", pw->pw_name, hash, 0);
	printf("passwd: password for %s %s\n", pw->pw_name, del ? "removed" : "changed");
	return 0;
}
