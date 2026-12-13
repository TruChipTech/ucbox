/* SPDX-License-Identifier: MIT */
/* halt, poweroff, reboot - stop the system through whatever init runs */
#include "libuc.h"
#include <signal.h>
#include <sys/reboot.h>

//group:system
//summary:halt, power off or reboot the system
//applet:reboot reboot_main
//usage:[-fn] [-d SECS]
//usage:Reboot the system. The request goes to the running init, which
//usage:is detected: ucbox init (signal), systemd (systemctl) or
//usage:sysvinit (shutdown/telinit).
//usage:  -f       force: reboot immediately without asking init
//usage:  -n       with -f, don't sync disks first
//usage:  -d SECS  wait SECS (units allowed: 5, 1m) first
//applet:halt reboot_main
//usage:[-fn] [-d SECS]
//usage:Halt the system (stop the CPU, leave power on). Options as reboot.
//applet:poweroff reboot_main
//usage:[-fn] [-d SECS]
//usage:Power off the system. Options as reboot.
//example:reboot
//example:poweroff -d 30s
//example:reboot -f                        # emergency: no clean shutdown

static int pid1_is_us(void)
{
	char a[PATH_MAX], b[PATH_MAX];
	ssize_t x = readlink("/proc/1/exe", a, sizeof(a) - 1);
	ssize_t y = readlink("/proc/self/exe", b, sizeof(b) - 1);
	if (x < 0 || y < 0)
		return 0;
	a[x] = b[y] = 0;
	/* also accept "deleted" after an upgrade of the binary */
	return !strncmp(a, b, y);
}

static void try_exec(const char *path, char *const argv[])
{
	if (access(path, X_OK) == 0) {
		fflush(NULL);
		execv(path, argv);
	}
}

int reboot_main(int argc, char **argv)
{
	int c, force = 0, nosync = 0, how;
	double delay = 0;
	char *comm;
	static const int cmds[] = { RB_HALT_SYSTEM, RB_POWER_OFF, RB_AUTOBOOT };
	static const int sigs[] = { SIGUSR1, SIGUSR2, SIGTERM };
	static const char *verbs[] = { "halt", "poweroff", "reboot" };
	static const char *sdflag[] = { "-H", "-P", "-r" };

	while ((c = getopt(argc, argv, "fnd:wi")) != -1) {
		switch (c) {
		case 'f': force = 1; break;
		case 'n': nosync = 1; break;
		case 'd':
			if (uc_parse_duration(optarg, &delay) < 0) uc_die("invalid delay '%s'", optarg);
			break;
		case 'w': return 0;   /* "only write wtmp": nothing to do */
		case 'i': break;
		default: return uc_usage();
		}
	}
	how = !strcmp(applet_name, "halt") ? 0 : !strcmp(applet_name, "poweroff") ? 1 : 2;
	if (delay > 0)
		uc_sleep(delay);

	if (force) {
		if (!nosync)
			sync();
		reboot(cmds[how]);
		uc_pdie("cannot %s", verbs[how]);
	}

	if (pid1_is_us()) {
		if (kill(1, sigs[how]) < 0)
			uc_pdie("cannot signal init");
		return 0;
	}
	comm = uc_read_file("/proc/1/comm", NULL);
	if (comm && !strncmp(comm, "systemd", 7)) {
		char *av[] = { "systemctl", (char *)verbs[how], NULL };
		try_exec("/bin/systemctl", av);
		try_exec("/usr/bin/systemctl", av);
	} else {
		/* sysvinit and friends */
		char *sd[] = { "shutdown", (char *)sdflag[how], "now", NULL };
		char *ti[] = { "telinit", how == 2 ? "6" : "0", NULL };
		try_exec("/sbin/shutdown", sd);
		try_exec("/usr/sbin/shutdown", sd);
		try_exec("/sbin/telinit", ti);
	}
	/* unknown init: the signals understood by most small inits */
	if (kill(1, sigs[how]) < 0)
		uc_pdie("cannot signal init");
	return 0;
}
