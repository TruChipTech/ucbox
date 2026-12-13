#!/bin/sh
# SPDX-License-Identifier: MIT
# mkrootfs.sh - build a bootable root filesystem from ucbox
#
#   mkrootfs.sh DOTCONFIG UCBOX APPLETS_H MKCPIO     build (make rootfs)
#   mkrootfs.sh --clean DOTCONFIG                    remove the output
#
# Reads the System and Root filesystem options from DOTCONFIG and writes
# OUTPUT/rootfs plus the selected images (rootfs.cpio.gz, rootfs.tar.gz,
# rootfs.ext4). Runs as a normal user: ownership and device nodes are
# set inside the images, not in the rootfs directory.
set -e

die() { echo "mkrootfs: $*" >&2; exit 1; }
warn() { echo "mkrootfs: warning: $*" >&2; }
note() { echo "  ROOTFS  $*"; }

val() {
	sed -n "s/^CONFIG_$1=//p" "$cfg" | tail -n 1 |
		sed -e 's/^"\(.*\)"$/\1/' -e 's/\\"/"/g' -e 's/\\\\/\\/g'
}
isy() { [ "$(val "$1")" = y ]; }

# the output directory must be ours before anything in it is deleted
check_out() {
	case $out in
	""|/|.|..|./|../|"$HOME"|"$HOME/") die "unsafe output directory '$out'" ;;
	esac
	if [ -d "$out" ] && [ ! -f "$out/.ucbox-output" ] && [ -n "$(ls -A "$out")" ]; then
		die "'$out' exists and was not created by mkrootfs; refusing to touch it"
	fi
}

if [ "$1" = --clean ]; then
	cfg=$2
	out=$(val ROOTFS_OUTPUT); out=${out:-output}
	check_out
	if [ -f "$out/.ucbox-output" ]; then
		rm -rf "$out"
		note "removed $out"
	fi
	exit 0
fi

cfg=$1; bin=$2; appl=$3; mkcpio=$4
[ -f "$cfg" ] && [ -x "$bin" ] && [ -f "$appl" ] || die "usage: mkrootfs.sh DOTCONFIG UCBOX APPLETS_H MKCPIO"

out=$(val ROOTFS_OUTPUT); out=${out:-output}
root=$out/rootfs
check_out
mkdir -p "$out"
: > "$out/.ucbox-output"
rm -rf "$root"

if isy INIT_SYSTEMD; then init=systemd
elif isy INIT_SYSVINIT; then init=sysvinit
else init=ucbox
fi
if isy DEV_UDEV; then devmgr=udev
elif isy DEV_DEVTMPFS; then devmgr=devtmpfs
else devmgr=mdev
fi
host=$(val ROOTFS_HOSTNAME); host=${host:-ucbox}
applets=$(sed -n 's/^APPLET("\([^"]*\)".*/\1/p' "$appl")
has() { echo "$applets" | grep -qx -- "$1"; }

note "building $root (init: $init, devices: $devmgr)"

# ---------------------------------------------------------------- layout
for d in bin sbin lib usr/bin usr/sbin usr/lib etc etc/init.d dev proc sys \
	 run tmp var var/log var/lib mnt media opt home root; do
	mkdir -p "$root/$d"
done
chmod 1777 "$root/tmp"
chmod 700 "$root/root"
ln -s ../run "$root/var/run"
ln -s ../tmp "$root/var/tmp"

cp "$bin" "$root/bin/ucbox"
chmod 755 "$root/bin/ucbox"
for a in $applets; do
	case $a in
	init|telinit) [ $init = ucbox ] && ln -s ../bin/ucbox "$root/sbin/$a" ;;
	halt|poweroff|reboot|mdev|getty|ifconfig|route|udhcpc) ln -s ../bin/ucbox "$root/sbin/$a" ;;
	*) ln -s ucbox "$root/bin/$a" ;;
	esac
done
ln -s sbin/init "$root/init"     # the kernel runs /init from an initramfs

for a in sh mount mkdir; do
	has $a || warn "'$a' is not built in; the start-up scripts need it"
done
login=n
if isy ROOTFS_LOGIN; then
	if has getty && has login; then login=y
	else warn "logins need the getty and login commands: consoles get a shell"
	fi
fi
baud=$(val ROOTFS_SERIAL_BAUD); baud=${baud:-115200}
dhcp=""
if isy ROOTFS_NET; then
	dhcp=$(val ROOTFS_DHCP_IFACES)
	has ifconfig || warn "network setup needs ifconfig"
	[ -n "$dhcp" ] && ! has udhcpc && warn "DHCP needs the udhcpc command"
fi
[ $init = ucbox ] && ! has init && warn "ucbox init selected but the init command is not built"
[ $devmgr = mdev ] && ! has mdev && warn "mdev selected but not built: /dev will be devtmpfs only"

# ---------------------------------------------------------------- /etc
echo "$host" > "$root/etc/hostname"
cat > "$root/etc/hosts" <<EOF
127.0.0.1	localhost
127.0.1.1	$host
::1		localhost
EOF
cat > "$root/etc/passwd" <<'EOF'
root:x:0:0:root:/root:/bin/sh
nobody:x:65534:65534:nobody:/nonexistent:/bin/false
EOF
cat > "$root/etc/group" <<'EOF'
root:x:0:
tty:x:5:
disk:x:6:
kmem:x:15:
dialout:x:20:
audio:x:29:
video:x:44:
input:x:101:
nogroup:x:65534:
EOF
# no password for root: change it (or remove the image's login programs)
# before using the image anywhere but a test machine
cat > "$root/etc/shadow" <<'EOF'
root::19000:0:99999:7:::
nobody:*:19000:0:99999:7:::
EOF
chmod 600 "$root/etc/shadow"
cat > "$root/etc/fstab" <<'EOF'
# <fs>    <mount point>  <type>   <options>                 <dump> <pass>
proc      /proc          proc     defaults                  0 0
sysfs     /sys           sysfs    defaults                  0 0
devpts    /dev/pts       devpts   gid=5,mode=620            0 0
tmpfs     /dev/shm       tmpfs    mode=1777,nosuid,nodev    0 0
tmpfs     /run           tmpfs    mode=0755,nosuid,nodev    0 0
tmpfs     /tmp           tmpfs    mode=1777,nosuid,nodev    0 0
EOF
cat > "$root/etc/profile" <<'EOF'
# /etc/profile - login shell settings
export PATH=/sbin:/usr/sbin:/bin:/usr/bin
export HOME=${HOME:-/root}
[ -f /etc/motd ] && cat /etc/motd
EOF
cat > "$root/etc/os-release" <<EOF
NAME="ucbox Linux"
ID=ucbox
PRETTY_NAME="ucbox Linux ($init init, $devmgr)"
EOF
{
	printf '\nucbox Linux \\r (\\l)\n\n'
	if [ $login = y ]; then
		echo "Log in as root. No password is set (set one with passwd)."
		echo
	fi
} > "$root/etc/issue"
cat > "$root/etc/motd" <<EOF

Welcome to ucbox Linux ($init init, $devmgr). Type "ucbox" for commands.

EOF

cat > "$root/etc/mdev.conf" <<'EOF'
# /etc/mdev.conf - device node rules, see "mdev --help"
# [-][$VAR=]REGEX   USER:GROUP  MODE  [=PATH|>PATH|!]  [@|$|*COMMAND]
null            root:root    666
zero            root:root    666
full            root:root    666
random          root:root    666
urandom         root:root    666
tty             root:tty     666
console         root:tty     600
ptmx            root:tty     666
kmsg            root:root    640
mem             root:kmem    640
tty[0-9]+       root:tty     620
ttyS[0-9]+      root:dialout 660
ttyUSB[0-9]+    root:dialout 660
sd[a-z].*       root:disk    660
vd[a-z].*       root:disk    660
mmcblk.*        root:disk    660
nvme.*          root:disk    660
loop[0-9]+      root:disk    660
input/.*        root:input   660
snd/.*          root:audio   660
dri/.*          root:video   660
fb[0-9]+        root:video   660
EOF

# start-up script, shared by ucbox init and sysvinit
cat > "$root/etc/init.d/rcS" <<EOF
#!/bin/sh
# /etc/init.d/rcS - system start-up, run once by init
PATH=/sbin:/usr/sbin:/bin:/usr/bin
export PATH
DEVMGR=$devmgr

mount -t proc proc /proc 2>/dev/null
mount -t sysfs sysfs /sys 2>/dev/null
grep -q " /dev " /proc/mounts || mount -t devtmpfs devtmpfs /dev 2>/dev/null
mkdir -p /dev/pts /dev/shm
mount -a 2>/dev/null
hostname -F /etc/hostname 2>/dev/null

if [ "\$DEVMGR" = udev ]; then
	udevd=
	for d in /lib/systemd/systemd-udevd /usr/lib/systemd/systemd-udevd /sbin/udevd; do
		if [ -x \$d ]; then udevd=\$d; break; fi
	done
	if [ -n "\$udevd" ]; then
		\$udevd --daemon
		udevadm trigger --type=subsystems --action=add
		udevadm trigger --type=devices --action=add
		udevadm settle --timeout=10
	else
		echo "rcS: udevd not found, using mdev or devtmpfs"
		DEVMGR=mdev
	fi
fi
if [ "\$DEVMGR" = mdev ] && [ -x /sbin/mdev ]; then
	mdev -s
	mdev -d
fi

# network: loopback, then DHCP (continues in the background without a server)
if [ -x /sbin/ifconfig ]; then
	ifconfig lo 127.0.0.1 up
	for i in $dhcp; do
		if [ -e /sys/class/net/\$i ] && [ -x /sbin/udhcpc ]; then
			udhcpc -i \$i -b -t 3 -T 2
		fi
	done
fi

# services: /etc/init.d/S[0-9][0-9]* are started in order
for s in /etc/init.d/S[0-9][0-9]*; do
	[ -x "\$s" ] && "\$s" start
done
true
EOF

cat > "$root/etc/init.d/rcK" <<'EOF'
#!/bin/sh
# /etc/init.d/rcK - stop services at shutdown (init then stops the
# remaining processes and unmounts the filesystems)
for s in $(ls -r /etc/init.d/S[0-9][0-9]* 2>/dev/null); do
	[ -x "$s" ] && "$s" stop
done
sync
EOF

cat > "$root/etc/init.d/S50example" <<'EOF'
#!/bin/sh
# Example service. Files /etc/init.d/SNNname are run with "start" at boot
# and "stop" at shutdown, in order of NN. Make this file executable to
# enable it.
case "$1" in
start) echo "example: started" ;;
stop)  echo "example: stopped" ;;
*)     echo "usage: $0 start|stop"; exit 1 ;;
esac
EOF
chmod 755 "$root/etc/init.d/rcS" "$root/etc/init.d/rcK"
chmod 644 "$root/etc/init.d/S50example"

# ---------------------------------------------------------------- init
ttys=$(val ROOTFS_SERIAL_TTYS)

write_ucbox_inittab() {
	{
		echo "# /etc/inittab - ucbox init. Format: ID:RUNLEVELS:ACTION:COMMAND"
		echo "# (see \"init --help\"; check changes with \"init -c\")"
		echo "::sysinit:/etc/init.d/rcS"
		if [ $login = y ]; then
			isy ROOTFS_CONSOLE_SHELL && echo "console::respawn:/sbin/getty -L 0 console vt100"
			for t in $ttys; do echo "$t::respawn:/sbin/getty -L $baud $t vt100"; done
		else
			isy ROOTFS_CONSOLE_SHELL && echo "::askfirst:-/bin/sh"
			for t in $ttys; do echo "$t::respawn:-/bin/sh"; done
		fi
		echo "::ctrlaltdel:/sbin/reboot"
		echo "::shutdown:/etc/init.d/rcK"
		echo "::restart:/sbin/init"
	} > "$root/etc/inittab"
}

case $init in
ucbox)
	write_ucbox_inittab
	;;
sysvinit)
	{
		echo "# /etc/inittab - sysvinit format (also understood by ucbox init)"
		echo "id:3:initdefault:"
		echo "si::sysinit:/etc/init.d/rcS"
		for l in 0 1 2 3 4 5 6; do echo "l$l:$l:wait:/etc/init.d/rc $l"; done
		if [ $login = y ]; then
			isy ROOTFS_CONSOLE_SHELL && echo "co:2345:respawn:/sbin/getty -L 0 console vt100"
		else
			isy ROOTFS_CONSOLE_SHELL && echo "co:2345:respawn:/bin/sh -l"
		fi
		for t in $ttys; do
			id=$(echo "$t" | sed 's/.*\(....\)$/\1/')
			if [ $login = y ]; then
				echo "$id:2345:respawn:/sbin/getty -L $baud $t vt100"
			else
				echo "$id:2345:respawn:/bin/sh -l </dev/$t >/dev/$t 2>&1"
			fi
		done
		echo "ca::ctrlaltdel:/sbin/reboot"
	} > "$root/etc/inittab"
	cat > "$root/etc/init.d/rc" <<'EOF'
#!/bin/sh
# /etc/init.d/rc RUNLEVEL - run the kill (K) then start (S) links of a runlevel
rl=$1
export RUNLEVEL=$rl
[ -d /etc/rc$rl.d ] || exit 0
for s in /etc/rc$rl.d/K[0-9][0-9]*; do [ -x "$s" ] && "$s" stop; done
for s in /etc/rc$rl.d/S[0-9][0-9]*; do [ -x "$s" ] && "$s" start; done
true
EOF
	cat > "$root/etc/init.d/halt" <<'EOF'
#!/bin/sh
# End of runlevel 0/6 under sysvinit: unmount and stop. (ucbox init does
# this itself, so the script does nothing there.)
[ "$1" = start ] || exit 0
[ "$(readlink /proc/1/exe)" = /bin/ucbox ] && exit 0
sync
umount -a -r
if [ "$RUNLEVEL" = 6 ]; then exec reboot -f; else exec poweroff -f; fi
EOF
	chmod 755 "$root/etc/init.d/rc" "$root/etc/init.d/halt"
	for l in 0 1 2 3 4 5 6 S; do mkdir -p "$root/etc/rc$l.d"; done
	ln -s ../init.d/halt "$root/etc/rc0.d/S90halt"
	ln -s ../init.d/halt "$root/etc/rc6.d/S90reboot"
	mv "$root/etc/init.d/S50example" "$root/etc/init.d/example"
	for l in 2 3 4 5; do ln -s ../init.d/example "$root/etc/rc$l.d/S50example"; done
	for l in 0 1 6; do ln -s ../init.d/example "$root/etc/rc$l.d/K50example"; done
	;;
systemd)
	write_ucbox_inittab      # used only if ucbox init is the fallback
	mkdir -p "$root/etc/systemd/system/multi-user.target.wants" "$root/lib/systemd/system"
	: > "$root/etc/machine-id"
	ln -s /lib/systemd/system/multi-user.target "$root/etc/systemd/system/default.target"
	cat > "$root/etc/systemd/system/ucbox-console.service" <<'EOF'
[Unit]
Description=Shell on the console (ucbox)
After=systemd-user-sessions.service
ConditionPathExists=/dev/console

[Service]
ExecStart=-@CONSOLE_CMD@
StandardInput=tty
StandardOutput=tty
TTYPath=/dev/console
TTYReset=yes
TTYVHangup=yes
Restart=always
RestartSec=0

[Install]
WantedBy=multi-user.target
EOF
	cat > "$root/etc/systemd/system/ucbox-services.service" <<'EOF'
[Unit]
Description=ucbox /etc/init.d services
After=local-fs.target

[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/bin/sh -c 'for s in /etc/init.d/S[0-9][0-9]*; do [ -x "$s" ] && "$s" start; done; true'
ExecStop=/etc/init.d/rcK

[Install]
WantedBy=multi-user.target
EOF
	if [ $login = y ]; then cmd="/sbin/getty -L 0 console vt100"; else cmd="/bin/sh -l"; fi
	sed -i "s|@CONSOLE_CMD@|$cmd|" "$root/etc/systemd/system/ucbox-console.service"
	if isy ROOTFS_CONSOLE_SHELL; then
		ln -s ../ucbox-console.service "$root/etc/systemd/system/multi-user.target.wants/ucbox-console.service"
	fi
	ln -s ../ucbox-services.service "$root/etc/systemd/system/multi-user.target.wants/ucbox-services.service"
	;;
esac

# ---------------------------------------------------------------- host copies
copy_lib_deps() { # FILE: copy the shared libraries FILE needs
	ldd "$1" 2>/dev/null | awk '/=> \// { print $3 } /^[ \t]*\// { print $1 }' |
	while read -r lib; do
		[ -e "$root$lib" ] && continue
		mkdir -p "$root$(dirname "$lib")"
		cp -L "$lib" "$root$lib"
	done
}

copy_host() { # PATH...: copy programs with their libraries
	for f in "$@"; do
		if [ ! -e "$f" ]; then warn "host file $f not found, skipped"; continue; fi
		mkdir -p "$root$(dirname "$f")"
		cp -L "$f" "$root$f"
		copy_lib_deps "$f"
	done
}

copy_host_dir() { # DIR...: copy directories (and libraries of programs in them)
	for d in "$@"; do
		[ -d "$d" ] || { warn "host directory $d not found, skipped"; continue; }
		mkdir -p "$root$d"
		cp -RL "$d/." "$root$d/" 2>/dev/null || cp -R "$d/." "$root$d/"
		find "$root$d" -type f -perm -u+x | while read -r f; do
			copy_lib_deps "$f"
		done
	done
}

if isy ROOTFS_HOST_UDEV; then
	note "copying udev from the build host"
	copy_host /bin/udevadm
	for u in /lib/systemd/systemd-udevd /usr/lib/systemd/systemd-udevd /sbin/udevd; do
		[ -e "$u" ] && { copy_host "$u"; break; }
	done
	# rules, hardware database and the core probe helpers; distribution
	# extras (printer setup, phone tools ...) would pull in large libraries
	copy_host_dir /lib/udev/rules.d
	[ -f /lib/udev/hwdb.bin ] && copy_host /lib/udev/hwdb.bin
	for h in /lib/udev/*_id /lib/udev/mtd_probe; do
		[ -f "$h" ] && copy_host "$h"
	done
	[ -d /etc/udev ] && copy_host_dir /etc/udev
fi
if isy ROOTFS_HOST_SYSTEMD; then
	note "copying systemd from the build host (experimental)"
	copy_host_dir /lib/systemd
	copy_host /bin/systemctl /bin/journalctl
fi
bins=$(val ROOTFS_HOST_BINS)
[ -n "$bins" ] && { note "copying host programs: $bins"; copy_host $bins; }

# ---------------------------------------------------------------- overlay
overlay=$(val ROOTFS_OVERLAY)
if [ -n "$overlay" ]; then
	[ -d "$overlay" ] || die "overlay directory '$overlay' not found"
	note "applying overlay $overlay"
	cp -a "$overlay/." "$root/"     # -a: keep the overlay's modes
fi

# ---------------------------------------------------------------- init check
fallback() { # NAME
	if isy ROOTFS_INIT_FALLBACK && has init; then
		warn "$1 not found in the image: /sbin/init -> ucbox init (fallback)"
		ln -sf ../bin/ucbox "$root/sbin/init"
		[ -e "$root/sbin/telinit" ] || ln -s ../bin/ucbox "$root/sbin/telinit"
	else
		warn "$1 not found in the image: it will not boot (provide it in the overlay)"
	fi
}
case $init in
sysvinit) [ -e "$root/sbin/init" ] || fallback "sysvinit (/sbin/init)" ;;
systemd)
	if [ -x "$root/lib/systemd/systemd" ]; then
		[ -e "$root/sbin/init" ] || ln -s ../lib/systemd/systemd "$root/sbin/init"
	else
		fallback "systemd (/lib/systemd/systemd)"
	fi
	;;
esac

# ---------------------------------------------------------------- images
rm -f "$out/rootfs.cpio.gz" "$out/rootfs.tar.gz" "$out/rootfs.ext4"
if isy ROOTFS_CPIO; then
	spec=$out/rootfs.cpio.spec
	(cd "$root" && find . -mindepth 1 | LC_ALL=C sort) | while read -r p; do
		n=${p#./}
		f=$root/$n
		case $n in *" "*) warn "skipping '$n' (spaces are not supported)"; continue ;; esac
		if [ -L "$f" ]; then echo "slink $n $(readlink "$f") 777 0 0"
		elif [ -d "$f" ]; then echo "dir $n $(stat -c %a "$f") 0 0"
		elif [ -f "$f" ]; then echo "file $n $f $(stat -c %a "$f") 0 0"
		fi
	done > "$spec"
	echo "nod dev/console 600 0 0 c 5 1" >> "$spec"
	echo "nod dev/null 666 0 0 c 1 3" >> "$spec"
	"$mkcpio" "$spec" | gzip -9n > "$out/rootfs.cpio.gz"
	rm -f "$spec"
fi

# tar and ext4: under fakeroot (when installed) files are owned by root and
# /dev/console, /dev/null are included
if isy ROOTFS_TAR || isy ROOTFS_EXT4; then
	size=$(val ROOTFS_EXT4_SIZE)
	cat > "$out/.pack.sh" <<EOF
set -e
root="$root"; out="$out"
if [ "\$FAKED" = 1 ]; then
	chown -R 0:0 "\$root"
	mknod -m 600 "\$root/dev/console" c 5 1
	mknod -m 666 "\$root/dev/null" c 1 3
fi
if [ "$(val ROOTFS_TAR)" = y ]; then
	tar --numeric-owner --owner=0 --group=0 -czf "\$out/rootfs.tar.gz" -C "\$root" .
fi
if [ "$(val ROOTFS_EXT4)" = y ]; then
	mke2fs -q -t ext4 -L rootfs -E root_owner=0:0 -d "\$root" "\$out/rootfs.ext4" "${size:-32M}"
fi
rm -f "\$root/dev/console" "\$root/dev/null"
EOF
	if isy ROOTFS_EXT4 && ! command -v mke2fs >/dev/null 2>&1; then
		die "rootfs.ext4 needs mke2fs (e2fsprogs) on the build host"
	fi
	if command -v fakeroot >/dev/null 2>&1; then
		fakeroot sh -c "FAKED=1 sh '$out/.pack.sh'"
	else
		warn "fakeroot not installed: tar/ext4 contents keep your user id and have no /dev nodes"
		sh "$out/.pack.sh"
	fi
	rm -f "$out/.pack.sh"
fi

# ---------------------------------------------------------------- summary
note "done:"
for f in "$root" "$out/rootfs.cpio.gz" "$out/rootfs.tar.gz" "$out/rootfs.ext4"; do
	[ -e "$f" ] && printf '            %-28s %s\n' "$f" "$(du -sh "$f" | cut -f1)"
done
if [ -f "$out/rootfs.cpio.gz" ]; then
	echo "  Boot it:  make qemu KERNEL=/path/to/bzImage"
fi
