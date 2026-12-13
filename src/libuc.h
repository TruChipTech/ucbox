/* SPDX-License-Identifier: MIT */
/*
 * libuc.h - shared helpers for all ucbox commands
 */
#ifndef UC_LIBUC_H
#define UC_LIBUC_H

#define _GNU_SOURCE
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdarg.h>
#include <limits.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <setjmp.h>

/* ---- feature defaults (when absent from the config file) ---- */
#ifndef FEATURE_HELP
#define FEATURE_HELP 1
#endif
#ifndef FEATURE_SUGGEST
#define FEATURE_SUGGEST 1
#endif
#ifndef FEATURE_COLOR
#define FEATURE_COLOR 1
#endif
#ifndef FEATURE_INSTALL
#define FEATURE_INSTALL 1
#endif
#ifndef FEATURE_SENDFILE
#define FEATURE_SENDFILE 1
#endif
#ifndef FEATURE_PREFER_APPLETS
#define FEATURE_PREFER_APPLETS 1
#endif
#ifndef FEATURE_SH_EDIT
#define FEATURE_SH_EDIT 1
#endif

#define UC_VERSION "1.0.0"
#ifndef UC_CC
#define UC_CC "unknown"
#endif
#ifndef UC_STATIC
#define UC_STATIC "?"
#endif
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define NORETURN __attribute__((noreturn))
#define UC_RESET "\033[0m"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

extern const char *applet_name;
extern const char *applet_usage;

/* ---- multi-call dispatcher (main.c) ---- */
int ucbox_run(int argc, char **argv);          /* -1 if no such applet */
int ucbox_has_applet(const char *name);
const char *ucbox_applet_at(int i);            /* NULL past the end */

/* when set, uc_exit()/uc_die() longjmp here (value = status + 1) instead
 * of exiting: lets the shell run small commands in-process */
extern jmp_buf *uc_exit_jmp;
extern int uc_login;                           /* started as "-name" */
NORETURN void uc_exit(int status);

/* ---- messages ---- */
void uc_warn(const char *fmt, ...);            /* "name: msg" */
void uc_pwarn(const char *fmt, ...);           /* "name: msg: strerror" */
NORETURN void uc_die(const char *fmt, ...);
NORETURN void uc_pdie(const char *fmt, ...);
int uc_usage(void);                            /* short usage, returns 1 */
void uc_help(FILE *f);                         /* full help text */

/* ---- memory ---- */
void *xmalloc(size_t n);
void *xzalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xasprintf(const char *fmt, ...);

/* ---- files & I/O ---- */
char **uc_args(int argc, char **argv);         /* argv, or {"-"} if empty */
int uc_open_read(const char *path);            /* "-" = stdin; warns */
FILE *uc_fopen_read(const char *path);         /* "-" = stdin; warns */
void uc_fclose(FILE *f);
ssize_t uc_write_all(int fd, const void *buf, size_t n);
int uc_copyfd(int in, int out);                /* zero-copy when possible */
char *uc_path_join(const char *dir, const char *name);
const char *uc_basename(const char *path);
int uc_mkdir_p(const char *path, mode_t mode);
int uc_remove_tree(const char *path, int verbose);

#define UC_CP_RECURSIVE 1
#define UC_CP_PRESERVE  2
#define UC_CP_NOCLOBBER 4
#define UC_CP_FORCE     8
#define UC_CP_VERBOSE   16
#define UC_CP_DEREF     32
#define UC_CP_UPDATE    64
int uc_copy(const char *src, const char *dst, int flags);

/* recursive walk: callback returns 0, UC_WALK_SKIP (don't descend) or -1 */
#define UC_WALK_FOLLOW 1
#define UC_WALK_POST   2
#define UC_WALK_SKIP   1
typedef int (*uc_walk_fn)(const char *path, const struct stat *st,
			  int depth, int post, void *ctx);
int uc_walk(const char *path, int flags, uc_walk_fn fn, void *ctx);

/* ---- formatting & parsing ---- */
char *uc_human(unsigned long long n, char *buf);            /* buf[16] */
void uc_mode_string(mode_t m, char *buf);                   /* buf[11] */
int uc_parse_mode(const char *s, mode_t cur, mode_t *out);
long long uc_atoll(const char *s);                          /* dies */
unsigned long long uc_atosize(const char *s);               /* 10K, 2M */
int uc_parse_duration(const char *s, double *out);          /* 1m30s */
void uc_sleep(double secs);
int uc_parse_date(const char *s, time_t *out);
int uc_unescape(const char **ps, int octal0);  /* -1: \c   -2: unknown */
int uc_parse_signal(const char *s);
const char *uc_signal_name(int sig);

/* ---- terminal ---- */
int uc_use_color(int fd);
const char *uc_lscolor(mode_t m);
int uc_term_width(void);

/* ---- processes ---- */
NORETURN void uc_exec(char **argv);    /* PATH and built-in commands */
pid_t uc_spawn(char **argv);
int uc_wait(pid_t pid);                /* exit status, 128+sig */
char *uc_read_file(const char *path, size_t *len);

/* ---- mount table (/proc/mounts, /etc/fstab) ---- */
struct uc_mnt { char *dev, *dir, *type, *opts; };
int uc_mnt_next(FILE *f, struct uc_mnt *m, char **buf, size_t *cap);

/* ---- checksum commands (md5sum, sha256sum) ---- */
struct uc_hash {
	size_t ctxsize, dlen;
	void (*init)(void *ctx);
	void (*update)(void *ctx, const unsigned char *p, size_t n);
	void (*final)(void *ctx, unsigned char *digest);
};
int uc_hash_main(int argc, char **argv, const struct uc_hash *h);

#endif
