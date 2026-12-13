/* SPDX-License-Identifier: MIT */
/* login - authenticate a user and start their shell */
#include "libuc.h"
#if defined(__has_include)
#if __has_include(<crypt.h>)
#include <crypt.h>          /* glibc/libxcrypt; musl declares crypt() in unistd.h */
#endif
#endif
#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <termios.h>

//group:system
//summary:log in: check the password and start a shell
//applet:login login_main
//usage:[-f] [USER]
//usage:Ask for a user name (if not given) and password, then start the
//usage:user's shell as a login shell in their home directory.
//usage:Passwords come from /etc/shadow (or /etc/passwd); an empty
//usage:password field logs in without asking. "*" or "!" locks the account.
//usage:  -f  user is already authenticated (only root may use this)
//example:login root

static int read_line(const char *prompt, char *buf, size_t n, int echo)
{
	struct termios t, o;
	int tty = tcgetattr(0, &o) == 0;
	ssize_t r;
	fputs(prompt, stdout);
	fflush(stdout);
	if (tty && !echo) {
		t = o;
		t.c_lflag &= ~(ECHO | ECHOE | ECHOK | ECHONL);
		tcsetattr(0, TCSANOW, &t);
	}
	r = read(0, buf, n - 1);
	if (tty && !echo) {
		tcsetattr(0, TCSANOW, &o);
		putchar('\n');
	}
	if (r <= 0)
		return -1;
	buf[r] = 0;
	buf[strcspn(buf, "\r\n")] = 0;
	return 0;
}

static const char *hash_of(struct passwd *pw)
{
	struct spwd *sp;
	if (strcmp(pw->pw_passwd, "x"))
		return pw->pw_passwd;
	sp = getspnam(pw->pw_name);
	return sp ? sp->sp_pwdp : "!";
}

int login_main(int argc, char **argv)
{
	int c, pre = 0, tries;
	char user[64] = "", pass[256];
	struct passwd *pw = NULL;
	const char *shell, *tty;
	char *argv0;

	while ((c = getopt(argc, argv, "fp")) != -1) {
		if (c == 'f') pre = 1;
		else if (c != 'p') return uc_usage();
	}
	if (pre && getuid() != 0)
		uc_die("-f is only allowed for root");
	if (optind < argc)
		snprintf(user, sizeof(user), "%s", argv[optind]);
	signal(SIGALRM, SIG_DFL);
	alarm(60);   /* don't sit on a terminal forever */

	for (tries = 0; tries < 3; tries++) {
		const char *h;
		if (!*user && read_line("login: ", user, sizeof(user), 1) < 0)
			return 1;
		if (!*user)
			continue;
		pw = getpwnam(user);
		h = pw ? hash_of(pw) : "!";
		if (pre && pw)
			break;
		if (pw && !*h)
			break;          /* empty password: no question */
		if (read_line("Password: ", pass, sizeof(pass), 0) < 0)
			return 1;
		if (pw && *h != '*' && *h != '!') {
			const char *x = crypt(pass, h);
			if (x && !strcmp(x, h)) {
				memset(pass, 0, sizeof(pass));
				break;
			}
		}
		memset(pass, 0, sizeof(pass));
		uc_sleep(2);
		puts("Login incorrect");
		pw = NULL;
		user[0] = 0;
	}
	alarm(0);
	if (!pw)
		return 1;

	tty = ttyname(0);
	if (tty) {
		struct group *g = getgrnam("tty");
		if (chown(tty, pw->pw_uid, g ? g->gr_gid : pw->pw_gid) == 0)
			chmod(tty, 0620);
	}
	if (initgroups(pw->pw_name, pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 ||
	    setuid(pw->pw_uid) < 0)
		uc_pdie("cannot switch to user %s", pw->pw_name);
	shell = pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
	{
		const char *term = getenv("TERM");
		char *t = term ? xstrdup(term) : NULL;
		clearenv();
		if (t) setenv("TERM", t, 1);
	}
	setenv("HOME", pw->pw_dir, 1);
	setenv("SHELL", shell, 1);
	setenv("USER", pw->pw_name, 1);
	setenv("LOGNAME", pw->pw_name, 1);
	setenv("PATH", pw->pw_uid ? "/bin:/usr/bin" : "/sbin:/usr/sbin:/bin:/usr/bin", 1);
	if (chdir(pw->pw_dir) < 0) {
		printf("No home directory %s, using /\n", pw->pw_dir);
		if (chdir("/") < 0) { /* nothing better */ }
		setenv("HOME", "/", 1);
	}
	argv0 = xasprintf("-%s", uc_basename(shell));
	execl(shell, argv0, (char *)NULL);
	uc_pdie("%s", shell);
}
