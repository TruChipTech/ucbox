# Booting a system with ucbox

ucbox can be the whole userland of a small Linux system. It provides an
init (process 1), commands to halt, power off and reboot, a device
manager, logins (getty, login, passwd), networking (ifconfig, route,
ping, udhcpc, wget), and `make rootfs`, which builds a bootable root
filesystem.
Instead of ucbox init you can lay the system out for **sysvinit** or
**systemd**, and instead of mdev you can use **udev**.

* [Quick start](#quick-start)
* [Choosing init and device manager](#choosing-init-and-device-manager)
* [ucbox init](#ucbox-init)
* [halt, poweroff, reboot](#halt-poweroff-reboot)
* [mdev](#mdev)
* [udev](#udev)
* [Logins](#logins)
* [Networking](#networking)
* [The root filesystem](#the-root-filesystem)
* [Booting the image](#booting-the-image)
* [Adding your own services and files](#adding-your-own-services-and-files)
* [Limitations](#limitations)

---

## Quick start

```sh
make defconfig            # ucbox init + mdev (the defaults)
make rootfs               # builds output/rootfs, rootfs.cpio.gz, rootfs.tar.gz
make qemu KERNEL=/path/to/bzImage
```

The kernel needs initramfs and devtmpfs support (standard in distribution
kernels) and a console driver for the `console=` you boot with.

---

## Choosing init and device manager

`make menuconfig` → **System**:

| Init system | What `make rootfs` sets up | Needs from you |
|---|---|---|
| **ucbox init** (default) | `/etc/inittab` (ucbox format), `/etc/init.d/rcS`, `rcK` | nothing |
| **sysvinit** | sysvinit inittab with runlevels, `/etc/init.d/rc`, `/etc/rc0.d … rc6.d` | sysvinit's `/sbin/init` in the overlay ¹ |
| **systemd** | `/sbin/init → systemd`, `default.target`, a console-shell unit, a unit for `/etc/init.d/S*` services | systemd in the overlay, or copied from the build host (experimental) ¹ |

| Device manager | At boot | Needs from you |
|---|---|---|
| **mdev** (default) | `mdev -s` (coldplug), then `mdev -d` (hotplug daemon) | nothing |
| **udev** | `udevd --daemon`, `udevadm trigger`, `udevadm settle` | udev in the overlay, or copied from the build host (default) |
| **devtmpfs** | only the kernel's devtmpfs | nothing |

¹ With **"Use ucbox init when the selected init is missing"** (on by default),
the image still boots without them: `/sbin/init` then points at ucbox init,
which understands sysvinit-style inittab files and runlevels.

systemd requires udev, so mdev can't be selected together with systemd.

---

## ucbox init

ucbox init runs as process 1. It runs the entries of `/etc/inittab`,
restarts services that exit, reaps orphaned processes, and shuts the
system down cleanly.

### /etc/inittab

```
ID:RUNLEVELS:ACTION:COMMAND
```

| Field | Meaning |
|---|---|
| ID | Empty, a label, or a **terminal name** (`tty1`, `ttyS0`, `console`, `/dev/ttyAMA0`): if `/dev/ID` is a terminal, COMMAND runs on it. Otherwise COMMAND uses `/dev/console`. |
| RUNLEVELS | Empty (all runlevels) or digits such as `2345`, `S` for single user |
| ACTION | See below |
| COMMAND | Program and arguments. A leading `-` starts a login shell (`-/bin/sh` reads `/etc/profile`). Commands with shell syntax (`|`, `>`, `$` ...) are run with `/bin/sh -c`. |

| Action | When | Waits? |
|---|---|---|
| `sysinit` | first, at boot | yes |
| `bootwait` / `boot` | at boot, after sysinit | yes / no |
| `wait` | when entering a runlevel that matches | yes |
| `once` | when entering a runlevel that matches | no |
| `respawn` | kept running in matching runlevels | – |
| `askfirst` | like respawn, but asks "Please press Enter" first | – |
| `ctrlaltdel` | on Ctrl-Alt-Del | no |
| `shutdown` | at shutdown, before processes are stopped | yes |
| `restart` | on SIGQUIT: init execs this command instead of itself | – |
| `initdefault` | sets the default runlevel (RUNLEVELS field) | – |

Other sysvinit actions (`powerfail`, `ondemand`, `off` ...) are accepted
and ignored. Without `/etc/inittab`, init uses:

```
::sysinit:/etc/init.d/rcS
::askfirst:-/bin/sh
::ctrlaltdel:/sbin/reboot
::restart:/sbin/init
```

Check a file before rebooting:

```
$ init -c /etc/inittab
ID         LEVELS   ACTION      COMMAND
-          -        sysinit     /etc/init.d/rcS
-          -        askfirst    -/bin/sh
ttyS0      -        respawn     -/bin/sh
...
6 entries, ucbox format, 0 errors
```

### Runlevels

If the inittab uses runlevel fields (sysvinit style), ucbox init starts in
the `initdefault` runlevel (or 3), or the one given on the kernel command
line (`single`, `S`, `1` … `5`). On a change, services that don't belong
to the new runlevel get SIGTERM, then SIGKILL after 3 seconds; then the
new runlevel's `wait` and `once` entries run. Entering runlevel 0 or 6
runs that runlevel's entries, then powers off / reboots.

### Controlling init

| Command | Effect | Signal |
|---|---|---|
| `init 0`, `poweroff` | power off | SIGUSR2 (or SIGPWR) |
| `halt` | halt | SIGUSR1 |
| `init 6`, `reboot` | reboot | SIGTERM |
| `init 1` … `init 5`, `init S` | change runlevel | (request file + SIGHUP) |
| `init q`, `telinit q` | reload `/etc/inittab` (running services are kept) | SIGHUP |
| `init` | print previous and current runlevel (`N 3`) | – |
| Ctrl-Alt-Del | run `ctrlaltdel` entries | SIGINT |

`telinit` refuses to signal anything unless process 1 is ucbox init.

### Shutdown sequence

1. With a sysvinit-style inittab, run the entries of runlevel 0 or 6.
2. Run the `shutdown` entries (e.g. `/etc/init.d/rcK` stops services).
3. SIGTERM to all processes, up to 2 seconds to exit, then SIGKILL.
4. Unmount filesystems (newest first), remount `/` read-only, sync.
5. Halt, power off or reboot. In a container, where this isn't
   permitted, init exits instead, which stops the container.

Services that restart more than 5 times within 2 seconds each are paused
for 5 seconds ("respawning too fast").

---

## halt, poweroff, reboot

```
reboot | halt | poweroff  [-f] [-n] [-d DELAY]
```

They find out what runs as process 1 and use its mechanism:

| Process 1 | Request sent as |
|---|---|
| ucbox init | signal (USR1 / USR2 / TERM) |
| systemd | `systemctl halt / poweroff / reboot` |
| sysvinit (or other) | `shutdown -H / -P / -r now`, else `telinit 0 / 6`, else signal |

`-f` skips init and stops the machine immediately (after `sync` unless
`-n`). `-d 30s` waits first.

---

## mdev

```
mdev -s            create nodes for all devices in /sys (coldplug)
mdev -d            daemon: handle kernel hotplug events from netlink
mdev               handle one event from the environment (hotplug helper)
   -n dry run  -v verbose  -c FILE rules  -D DIR device directory
```

The rootfs runs `mdev -s` and then `mdev -d` in `/etc/init.d/rcS`. To use
the older one-process-per-event method instead:
`echo /sbin/mdev > /proc/sys/kernel/hotplug`.

On "add" events with a `MODALIAS`, `/sbin/modprobe` is run if present
(copy kmod's modprobe into the image to load modules automatically).

### /etc/mdev.conf

```
[-][$VAR=]REGEX   USER:GROUP   MODE   [=PATH | >PATH | !]   [@ | $ | *]COMMAND
```

| Part | Meaning |
|---|---|
| `REGEX` | extended regex matched against the **whole** device name (`sd[a-z][0-9]*`, `input/.*`) |
| `$VAR=REGEX` | match an event variable instead, e.g. `$SUBSYSTEM=net` |
| `-` prefix | after this rule matches, continue with later rules |
| `USER:GROUP MODE` | owner (names or numbers) and octal permissions |
| `=PATH` | create the node at PATH (a trailing `/` keeps the name: `=input/`) |
| `>PATH` | like `=`, and make the original name a symlink to it |
| `!` | create no node |
| `@CMD` / `$CMD` / `*CMD` | run CMD after creation / before removal / both, with `$MDEV` (node path) and `$ACTION` set |

The first matching rule wins; devices that match nothing get
`root:root 660`. Example:

```
null        root:root   666
tty[0-9]+   root:tty    620
sd[a-z].*   root:disk   660  @/etc/mdev/automount.sh
snd/.*      root:audio  660  >sound/
hidraw.*    root:root   600  !
```

Preview the effect of a rules file without changing anything:
`mdev -s -n -c ./mdev.conf`.

---

## udev

With **udev** selected, rcS looks for `systemd-udevd` or `udevd`, starts it,
replays the kernel's events and waits for them to finish. If no udevd is
found at boot, it falls back to mdev (when built in) or plain devtmpfs.

"Copy udev from the build host" (on by default with udev) copies
`udevadm`, `systemd-udevd`, the rules, the hardware database, the core
`*_id` helpers and their shared libraries. This works when the target has
the build host's CPU architecture and adds about 25 MB. For other
targets, put a udev built for the target in the overlay directory.

---

## Logins

With "Log in on consoles" (on by default) the console runs
`getty -L 0 console vt100`, which shows `/etc/issue` and asks for a name;
`login` then checks the password and starts the user's shell.

* root has an **empty password** in the generated `/etc/shadow`, so
  `root` + Enter logs in. Set one with `passwd`; `passwd -d USER` removes it.
* Passwords are stored as SHA-512 crypt hashes (`$6$...`) in `/etc/shadow`
  (or `/etc/passwd` if there is no shadow file). `*` or `!` locks an account.
* After three failed attempts login exits and getty starts over;
  a login prompt left alone for 60 seconds also starts over.
* Terminals in "Extra logins/shells on these terminals" get
  `getty -L <speed> <tty> vt100`.

To add a user, add lines to `/etc/passwd`, `/etc/group` and `/etc/shadow`
(e.g. in the overlay) and create the home directory, then set the
password with `passwd USER`.

Without the login option, consoles get a shell directly (with "Please
press Enter" on the console).

---

## Networking

At boot, rcS runs `ifconfig lo 127.0.0.1 up`, then `udhcpc -i IF -b` for
each interface in "Interfaces configured by DHCP" (default `eth0`).

| Command | Purpose |
|---|---|
| `udhcpc -i eth0` | DHCP: sets address, netmask, broadcast, default route and `/etc/resolv.conf`, then renews the lease in the background (`-q` exits instead, `-b` doesn't block boot when there's no server, `-s SCRIPT` hands the values to a script) |
| `ifconfig [-a] [IF ...]` | show interfaces (IPv4, IPv6, counters) or set address/netmask/mtu/MAC, up/down |
| `route [-n]` / `route add default gw GW` | show or change the IPv4 routing table |
| `ping [-c N] HOST` | ICMP echo with round-trip statistics |
| `wget [-O FILE] URL` | HTTP download (http:// only, follows redirects) |

Static configuration instead of DHCP: clear the interface list in the
menu and add a service such as `/etc/init.d/S10network`:

```sh
#!/bin/sh
[ "$1" = start ] || exit 0
ifconfig eth0 192.168.1.50/24 up
route add default gw 192.168.1.1
echo "nameserver 192.168.1.1" > /etc/resolv.conf
```

---

## The root filesystem

`make rootfs` writes to `output/` (menu option "Output directory"):

| Output | Contents |
|---|---|
| `output/rootfs/` | the tree, owned by your user (`tar` / `cpio` are root-owned) |
| `output/rootfs.cpio.gz` | initramfs: files owned by root, plus `/dev/console` and `/dev/null` |
| `output/rootfs.tar.gz` | same tree; with `fakeroot` installed, root-owned and with the device nodes |
| `output/rootfs.ext4` | ext4 image (optional; needs `mke2fs`) |

Everything runs as a normal user. The cpio archive is written by
`scripts/mkcpio`, a small host tool built automatically.

Layout (ucbox init + mdev):

```
/bin/ucbox                 the binary; /bin/<command> links to it
/sbin/{init,telinit,halt,poweroff,reboot,mdev,getty,ifconfig,route,udhcpc} -> ../bin/ucbox
/init -> sbin/init         started by the kernel from an initramfs
/etc/inittab               see above
/etc/init.d/rcS            mounts, hostname, device manager, S* services
/etc/init.d/rcK            stops S* services at shutdown
/etc/init.d/S50example     example service (not executable = disabled)
/etc/fstab                 proc, sysfs, devpts, /dev/shm, /run, /tmp
/etc/mdev.conf             device permissions
/etc/passwd group shadow   root (no password!), nobody
/etc/issue                 shown by getty before "login:"
/etc/hostname hosts profile motd os-release
/dev /proc /sys /run /tmp /var /root /home /mnt /media /opt /usr /lib
```

The sysvinit layout adds `/etc/init.d/rc`, `/etc/rc{0..6,S}.d/` with
`S`/`K` links, and `/etc/init.d/halt`. The systemd layout adds
`/etc/systemd/system/` units and an empty `/etc/machine-id`.

**Security note:** root has no password, which is convenient for testing.
Set one (in the overlay's `/etc/shadow`) before using an image anywhere
else.

---

## Booting the image

**QEMU** (needs a kernel image you can read; see "Testing with QEMU" in
the README for how to get one, and `make qemu-test` for an automated
login/network check):

```sh
make qemu KERNEL=/path/to/bzImage
make qemu KERNEL=bzImage APPEND="single"            # extra kernel arguments
make qemu QEMU=qemu-system-aarch64 QEMU_ARGS="-M virt -cpu cortex-a57" \
          CONSOLE=ttyAMA0 KERNEL=Image                # other architectures
```

This runs `qemu -kernel KERNEL -initrd output/rootfs.cpio.gz -append
"console=ttyS0 rdinit=/sbin/init panic=-1"` with a virtio network card on
QEMU's user network. Log in as `root` (no password) and run `poweroff`
to quit.

**As an initramfs** of your own kernel: point `CONFIG_INITRAMFS_SOURCE`
at `output/rootfs.cpio.gz`, or pass it to the boot loader as the initrd.

**On a disk partition:** unpack `rootfs.tar.gz` onto it (as root) or
write `rootfs.ext4`, then boot with `root=/dev/XXX rw`.

**As a container** (handy for testing init):

```sh
docker import output/rootfs.tar.gz ucbox
docker run -it --rm ucbox /sbin/init
```

Inside a container, mounting and rebooting are restricted; init exits
when told to power off.

---

## Adding your own services and files

* **Overlay directory** (menu option): its contents are copied over the
  generated tree, keeping modes. Use it for configuration, your programs,
  `/etc/shadow` with a password, or sysvinit/systemd/udev for the target.
* **Services, ucbox init:** an executable `/etc/init.d/SNNname`
  accepting `start` and `stop`; run in NN order at boot and in reverse at
  shutdown.
* **Services, sysvinit:** `/etc/init.d/name` plus links
  `/etc/rcN.d/SNNname` (start) and `KNNname` (stop) per runlevel.
* **Services, systemd:** unit files in `/etc/systemd/system/`. The
  `ucbox-services.service` unit also runs `/etc/init.d/S*` scripts.
* **Programs from the build host:** "Other host programs to copy" takes
  absolute paths; their shared libraries are copied too.
* **More shells on terminals:** "Extra shells on these terminals", e.g.
  `ttyS1 tty2`.

---

## Limitations

* Networking is IPv4 with the classic tools; there is no `ip`, no
  IPv6 configuration (addresses are shown), no wireless setup, and
  `wget` has no TLS (http:// only).
* The systemd layout with systemd copied from the build host is
  experimental and has not been boot-tested.
* Files with spaces in their names are skipped in the cpio image.
* With kconfig-frontends, the configuration file must be on the same
  filesystem as the source tree.
