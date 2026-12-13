/* SPDX-License-Identifier: MIT */
/* test, [ - evaluate conditional expressions */
#include "libuc.h"

//group:shell
//summary:evaluate conditional expressions
//applet:test test_main
//usage:EXPRESSION
//usage:Exit 0 if EXPRESSION is true, 1 if false, 2 on error.
//usage:Files:   -e -f -d -L/-h -r -w -x -s -b -c -p -S FILE
//usage:         FILE1 -nt FILE2   FILE1 -ot FILE2   FILE1 -ef FILE2
//usage:Strings: -z STR   -n STR   STR   S1 = S2   S1 != S2   S1 < S2   S1 > S2
//usage:Numbers: N1 -eq -ne -lt -le -gt -ge N2
//usage:Logic:   ! EXPR   EXPR -a EXPR   EXPR -o EXPR   ( EXPR )
//applet:[ test_main
//usage:EXPRESSION ]
//usage:Same as test, with a closing ] argument.
//example:test -f /etc/passwd && echo exists
//example:[ "$a" = "$b" ] || echo differ
//example:[ $n -ge 10 -a $n -le 20 ]

static char **av;
static int ac, pos;

static NORETURN void syntax(const char *m)
{
	fprintf(stderr, "%s: %s\n", applet_name, m);
	uc_exit(2);
}

static long long num(const char *s)
{
	char *e;
	long long v;
	while (*s == ' ') s++;
	v = strtoll(s, &e, 10);
	if (e == s || *e) {
		fprintf(stderr, "%s: %s: integer expected\n", applet_name, s);
		uc_exit(2);
	}
	return v;
}

static int unary(const char *op, const char *a)
{
	struct stat st;
	switch (op[1]) {
	case 'z': return !*a;
	case 'n': return *a != 0;
	case 't': return isatty((int)num(a));
	case 'L': case 'h': return lstat(a, &st) == 0 && S_ISLNK(st.st_mode);
	case 'r': return access(a, R_OK) == 0;
	case 'w': return access(a, W_OK) == 0;
	case 'x': return access(a, X_OK) == 0;
	}
	if (stat(a, &st) < 0)
		return 0;
	switch (op[1]) {
	case 'e': return 1;
	case 'f': return S_ISREG(st.st_mode);
	case 'd': return S_ISDIR(st.st_mode);
	case 's': return st.st_size > 0;
	case 'b': return S_ISBLK(st.st_mode);
	case 'c': return S_ISCHR(st.st_mode);
	case 'p': return S_ISFIFO(st.st_mode);
	case 'S': return S_ISSOCK(st.st_mode);
	case 'u': return (st.st_mode & S_ISUID) != 0;
	case 'g': return (st.st_mode & S_ISGID) != 0;
	case 'k': return (st.st_mode & S_ISVTX) != 0;
	}
	return 0;
}

static int is_unary(const char *s)
{
	return s[0] == '-' && s[1] && !s[2] && strchr("znLhrwxefdsbcpStugk", s[1]);
}

static int binop(const char *a, const char *op, const char *b, int *res)
{
	struct stat sa, sb;
	if (!strcmp(op, "=") || !strcmp(op, "==")) *res = !strcmp(a, b);
	else if (!strcmp(op, "!=")) *res = strcmp(a, b) != 0;
	else if (!strcmp(op, "<")) *res = strcmp(a, b) < 0;
	else if (!strcmp(op, ">")) *res = strcmp(a, b) > 0;
	else if (!strcmp(op, "-eq")) *res = num(a) == num(b);
	else if (!strcmp(op, "-ne")) *res = num(a) != num(b);
	else if (!strcmp(op, "-lt")) *res = num(a) < num(b);
	else if (!strcmp(op, "-le")) *res = num(a) <= num(b);
	else if (!strcmp(op, "-gt")) *res = num(a) > num(b);
	else if (!strcmp(op, "-ge")) *res = num(a) >= num(b);
	else if (!strcmp(op, "-nt")) *res = stat(a, &sa) == 0 && (stat(b, &sb) < 0 || sa.st_mtime > sb.st_mtime);
	else if (!strcmp(op, "-ot")) *res = stat(b, &sb) == 0 && (stat(a, &sa) < 0 || sa.st_mtime < sb.st_mtime);
	else if (!strcmp(op, "-ef")) *res = stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
	else return 0;
	return 1;
}

static int expr_or(void);

static int primary(void)
{
	int r;
	if (pos >= ac)
		syntax("argument expected");
	if (!strcmp(av[pos], "!")) {
		pos++;
		return !primary();
	}
	if (!strcmp(av[pos], "(") && pos + 1 < ac) {
		pos++;
		r = expr_or();
		if (pos >= ac || strcmp(av[pos], ")"))
			syntax("missing )");
		pos++;
		return r;
	}
	if (pos + 2 < ac && binop(av[pos], av[pos + 1], av[pos + 2], &r)) {
		pos += 3;
		return r;
	}
	if (is_unary(av[pos]) && pos + 1 < ac) {
		pos += 2;
		return unary(av[pos - 2], av[pos - 1]);
	}
	return *av[pos++] != 0;
}

static int expr_and(void)
{
	int r = primary();
	while (pos < ac && !strcmp(av[pos], "-a")) {
		pos++;
		r = primary() && r;
	}
	return r;
}

static int expr_or(void)
{
	int r = expr_and();
	while (pos < ac && !strcmp(av[pos], "-o")) {
		pos++;
		r = expr_and() || r;
	}
	return r;
}

int test_main(int argc, char **argv)
{
	int r;
	if (!strcmp(applet_name, "[")) {
		if (strcmp(argv[argc - 1], "]"))
			syntax("missing ]");
		argc--;
	}
	av = argv + 1;
	ac = argc - 1;
	pos = 0;
	if (ac == 0)
		return 1;
	/* POSIX rules for small argument counts */
	if (ac == 1)
		return !*av[0];
	if (ac == 2 && !strcmp(av[0], "!"))
		return *av[1] != 0;
	if (ac == 3 && binop(av[0], av[1], av[2], &r))
		return !r;
	r = expr_or();
	if (pos < ac)
		syntax("too many arguments");
	return !r;
}
