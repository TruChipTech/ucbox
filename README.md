# ucbox

**ucbox** packs about 85 common Unix commands into a single small program
written in C: a shell, the core file and text tools, system utilities, an
init system, a device manager, logins and networking. `make rootfs` turns it into a bootable
root filesystem. It is built for embedded systems, initramfs and rescue
images, containers, and any place where size and simplicity matter.

```
$ ucbox ls -lh Makefile
-rw-rw-r-- 1 dev dev 3.6K Dec 14 01:40 Makefile
$ ucbox ehco hi
ucbox: 'ehco': command not found
Did you mean: echo?
$ ucbox --install ~/bin           # then use ls, grep, sed ... directly
```

* **Boots a system.** ucbox init (or a sysvinit / systemd layout), mdev
  (or udev), getty/login, DHCP networking, and `make rootfs` for an
  initramfs, tar or ext4 image, all built as a normal user. Tested by
  booting it in QEMU (`make qemu-test`).
* **Small.** All 85 commands fit in a **380 KB** static binary with no
  library dependencies (x86-64, musl libc). A minimal build is **34 KB**,
  and a dynamically linked build of everything is about 210 KB.
* **Easy to configure.** `make menuconfig` opens the familiar Kconfig menu,
  with every command, feature and build option and its help text. Profiles
  (`make defconfig`, `make tiny_defconfig`) and a scripting tool
  (`scripts/config.sh`) cover non-interactive use.
* **Helpful.** Every command has `--help`, mistyped commands get
  suggestions, and output uses color on terminals.

---

## Contents

* [Highlights](#highlights)
* [Quick start](#quick-start)
* [Using ucbox](#using-ucbox)
* [Configuration](#configuration)
* [Commands](#commands)
* [Building a bootable system](#building-a-bootable-system)
* [Testing with QEMU](#testing-with-qemu)
* [Building](#building)
* [Testing](#testing)
* [Project layout](#project-layout)
* [Documentation](#documentation)
* [License](#license)

---

## Highlights

| Feature | What it gives you |
|---|---|
| **Kconfig configuration** | `make menuconfig` / `nconfig` / `oldconfig` / `savedefconfig` work as they do in other Kconfig projects. The command menus and their help are generated from the sources, so they always match the code. Dependencies are enforced (line editing requires the shell). |
| **Built-in help for everything** | `COMMAND --help` prints usage, options and a description. Compile it out with `FEATURE_HELP = n` to save space. |
| **"Did you mean?"** | `ucbox ehco` → `Did you mean: echo?` |
| **Self-installing** | `ucbox --install DIR` creates a symlink (or `-H` hard link) for every command; `--uninstall` removes only links that point to this binary. |
| **Introspection** | `ucbox --list`, `--list-full` (with descriptions), `--config` (what this binary was built with). |
| **Works under any name** | Run it as `ucbox`, through a link named after a command, or renamed to anything else. |
| **Fast copying** | `cat`, `cp` and `mv` use zero-copy `sendfile()` when the kernel supports it. |
| **Cross-filesystem `mv`** | Falls back to copy and delete, keeping permissions, owners and timestamps. |
| **Human-friendly output** | `-h` sizes in `ls`, `du`, `df`, `free`, `tree`; `sort -h` sorts human sizes (`2K < 1M < 1G`). |
| **Color** | `ls`, `tree`, `grep` (match highlighting), `hexdump`, `sysinfo` and the shell prompt. Used only on a terminal; set `NO_COLOR` to turn it off. |
| **Durations with units** | `sleep 1m30s`, `timeout 2h …`, `watch -n 0.5 …`, `tail -s 250ms` |
| **Extra tools** | `sysinfo` (one-screen system overview, also as JSON), `tree`, `timeout`, `watch`, `ps -T` (process tree), `hexdump` with colors, `md5sum`/`sha256sum` with `-c` checking. |
| **A comfortable shell** | Line editing, persistent history, TAB completion of commands and files, a colored prompt, functions, `local`, `case`, here-documents and `$(( ))` arithmetic. `echo`, `printf` and `test` run inside the shell without starting a process. |
| **Works without links** | When a command isn't installed on `PATH`, the shell, `env`, `xargs`, `find -exec`, `timeout` and `watch` use the built-in version. |
| **Init system** | ucbox init reads simple or sysvinit-style `/etc/inittab` (runlevels included), respawns services, reaps orphans and shuts down cleanly. `init -c` validates an inittab before you reboot. `halt`/`poweroff`/`reboot` detect whether ucbox init, sysvinit or systemd is running. |
| **Device manager** | `mdev -s` coldplug, `mdev -d` netlink hotplug daemon, `/etc/mdev.conf` rules (owner, mode, renaming, symlinks, commands), module autoloading, and `-n` dry runs. |
| **Logins** | `getty` + `login` on consoles, `passwd` with SHA-512 hashes. The generated image lets root log in without a password (for testing; set one with `passwd`). |
| **Networking** | `ifconfig`, `route`, `ping`, `udhcpc` (DHCP client with lease renewal, works without an address via raw sockets), `wget` (HTTP). The rootfs brings up `lo` and runs DHCP on `eth0` at boot. |
| **Root filesystem builder** | `make rootfs` creates a complete, bootable tree plus initramfs/tar/ext4 images for ucbox init, sysvinit or systemd, with mdev, udev or devtmpfs. `make qemu` boots it. |
| **Safe defaults** | `rm` refuses to remove `/`, `.` and `..`. `sed -i` writes a temporary file and renames it over the original. |

---

## Quick start

```sh
make menuconfig   # optional: choose commands and features
make              # build ./ucbox (uses the default profile if not configured)
make test         # run the test suite (156 tests)
./ucbox           # list available commands
./ucbox sysinfo   # try one
```

Install system-wide (binary plus one link per command):

```sh
sudo make install PREFIX=/usr/local
```

Or put it anywhere and create the links yourself:

```sh
cp ucbox /bin/
/bin/ucbox --install /bin           # symlinks
/bin/ucbox --install -H /bin        # hard links instead
/bin/ucbox --install -f /bin        # replace existing files
```

---

## Using ucbox

There are three ways to run a command:

```sh
ucbox ls -l          # 1. as an argument to ucbox
ls -l                # 2. through a link named "ls" pointing at ucbox
./ucbox-v1 ls -l     # 3. any other binary name works like (1)
```

Front-end options:

| Option | Description |
|---|---|
| `ucbox` / `ucbox --help` | Usage and the list of built-in commands |
| `ucbox --list` | Command names, one per line (for scripts) |
| `ucbox --list-full` | Command names with one-line descriptions |
| `ucbox --config` | Features and build options this binary was built with |
| `ucbox --install [-H] [-f] DIR` | Create links for all commands in DIR |
| `ucbox --uninstall DIR` | Remove links in DIR that point to this binary |
| `ucbox --version` | Version |
| `COMMAND --help` | Help for any command |

Exit status follows common conventions: `0` success, `1` failure,
`2` usage or syntax error (`test`, `sh`), `124` timeout (`timeout`),
`126`/`127` cannot execute / not found, `128+N` killed by signal N.

---

## Configuration

ucbox uses **Kconfig**. The choices are stored in `.config`.

```sh
make menuconfig            # interactive menu
make defconfig             # everything enabled
make tiny_defconfig        # minimal rescue profile
make allnoconfig           # nothing, then add what you need:
./scripts/config.sh enable sh cat ls mount
make savedefconfig         # save your choices as a small ./defconfig
```

```
 ┌──────────────────────── ucbox Configuration ─────────────────────────┐
 │        Build options  --->      compiler, static/dynamic, -Os, flags │
 │        Features  --->           --help text, colors, line editing ...│
 │        Files and directories  --->                                   │
 │        Text processing  --->                                         │
 │        System and processes  --->                                    │
 │        Shell and scripting  --->                                     │
 └──────────────────────────────────────────────────────────────────────┘
```

A Kconfig frontend is needed only to change the configuration: either
**kconfig-frontends** (`apt install kconfig-frontends-nox`) or
**kconfiglib** (`pip install kconfiglib`). The build picks one automatically.
See **[docs/CONFIG.md](docs/CONFIG.md)** for every option.

---

## Commands

| Group | Commands |
|---|---|
| **Files and directories** | `basename` `cat` `chgrp` `chmod` `chown` `cp` `df` `dirname` `du` `find` `ln` `ls` `mkdir` `mv` `readlink` `realpath` `rm` `rmdir` `stat` `sync` `touch` `tree` `truncate` |
| **Text processing** | `cut` `echo` `grep` `head` `hexdump` `md5sum` `printf` `rev` `sed` `seq` `sha256sum` `sort` `tail` `tee` `tr` `uniq` `wc` `xargs` `xxd` `yes` |
| **System and processes** | `clear` `date` `dmesg` `env` `free` `getty` `halt` `hostname` `id` `init` `kill` `login` `mdev` `mount` `nproc` `passwd` `poweroff` `printenv` `ps` `pwd` `reboot` `sleep` `sysinfo` `telinit` `timeout` `tty` `umount` `uname` `uptime` `watch` `which` `whoami` |
| **Networking** | `ifconfig` `ping` `route` `udhcpc` `wget` |
| **Shell and scripting** | `sh` `test` `[` `true` `false` |

The full reference with all options and examples is in
**[docs/COMMANDS.md](docs/COMMANDS.md)**. A few examples:

```sh
ucbox grep -rn TODO src/                # matches highlighted on a tty
ucbox find . -name '*.log' -mtime +7 -exec rm {} +
ucbox du -sh * | ucbox sort -h
ucbox sed -i.bak 's/^#\(Port\)/\1/' /etc/ssh/sshd_config
ucbox tree -L 2 -I 'node_modules|.git'
ucbox timeout 30s ./flaky-test || echo "timed out or failed"
ucbox watch -n 1 'ps | grep nginx'
ucbox sysinfo -j > status.json
ucbox ps -T
```

---

## Building a bootable system

```sh
make menuconfig            # System: init (ucbox/sysvinit/systemd), devices (mdev/udev)
make rootfs                # output/rootfs + rootfs.cpio.gz + rootfs.tar.gz
make qemu KERNEL=/path/to/bzImage
```

```
init: ucbox init 1.0.0 starting
udhcpc: sending discover on eth0
udhcpc: lease of 10.0.2.15 obtained from 10.0.2.2, lease time 86400

ucbox Linux 6.8.0-155-generic (console)

Log in as root. No password is set (set one with passwd).

ucbox login: root

Welcome to ucbox Linux (ucbox init, mdev). Type "ucbox" for commands.

root@ucbox:~# ping -c 2 10.0.2.2
PING 10.0.2.2 (10.0.2.2): 56 data bytes
64 bytes from 10.0.2.2: seq=0 ttl=255 time=47.708 ms
64 bytes from 10.0.2.2: seq=1 ttl=255 time=8.408 ms
...
root@ucbox:~# poweroff
init: the system is going down for power off
init: sent SIGTERM to all processes
init: sent SIGKILL to all processes
init: requesting system power off
```

The image can also be used as an initramfs, unpacked onto a partition,
written as an ext4 image, or imported as a container. See
**[docs/SYSTEM.md](docs/SYSTEM.md)** for init, inittab, mdev, udev, the
sysvinit and systemd layouts, and adding your own services.

---

## Testing with QEMU

These steps boot the generated root filesystem in QEMU, log in as root
(no password), and use the network. They were run on Ubuntu 24.04 with
QEMU 8.2 and an Ubuntu 6.8 kernel.

**1. Install QEMU**

```sh
sudo apt install qemu-system-x86          # Debian/Ubuntu
```

**2. Get a kernel image (bzImage) that you can read**

The kernel needs virtio-net, virtio-pci, devtmpfs, the 8250 serial console
and initramfs support built in. Debian and Ubuntu generic kernels have
them. Distributions keep `/boot/vmlinuz-*` readable only by root, so use
one of these:

```sh
# a) copy the running kernel (needs sudo once)
sudo install -m 644 /boot/vmlinuz-$(uname -r) ~/vmlinuz

# b) without root: download a kernel package and unpack it
apt-get download linux-image-6.8.0-155-generic    # any linux-image-*-generic
dpkg-deb -x linux-image-6.8.0-155-generic_*.deb kernel
cp kernel/boot/vmlinuz-* ~/vmlinuz && chmod 644 ~/vmlinuz
```

**3. Build and boot**

```sh
make defconfig
make qemu KERNEL=~/vmlinuz
```

`make qemu` builds the rootfs and runs:

```
qemu-system-x86_64 -m 256 -nographic -no-reboot \
    -netdev user,id=net0 -device virtio-net-pci,netdev=net0 \
    -kernel ~/vmlinuz -initrd output/rootfs.cpio.gz \
    -append "console=ttyS0 rdinit=/sbin/init panic=-1"
```

**4. Log in and try things**

At `ucbox login:` type `root` and press Enter. No password is asked.

```sh
ifconfig eth0                 # 10.0.2.15, assigned by DHCP at boot
route -n                      # default route via 10.0.2.2
cat /etc/resolv.conf          # nameserver 10.0.2.3
ping -c 3 10.0.2.2            # QEMU's virtual gateway
wget -O - http://10.0.2.2:8000/   # a web server on the host, e.g.
                                  # "python3 -m http.server 8000" started there
passwd                        # set a root password; log out and in again
poweroff                      # shuts down and quits QEMU
```

QEMU's user networking (no root needed on the host) gives the guest:

| Address | Meaning |
|---|---|
| 10.0.2.15 | the guest (from DHCP) |
| 10.0.2.2 | gateway; also reaches services on the host's 127.0.0.1 |
| 10.0.2.3 | DNS server (forwards to the host's resolver) |

TCP and UDP to the internet work through the host. `ping` to addresses
other than 10.0.2.2 only works if the host allows unprivileged ICMP
(`net.ipv4.ping_group_range`). Quit QEMU at any time with **Ctrl-A X**.

**5. Automated test**

```sh
make qemu-test KERNEL=~/vmlinuz
```

This boots the image, drives the serial console like a user, and checks
login, network and shutdown (about a minute without KVM):

```
PASS  boots to a login prompt
PASS  root logs in without a password
PASS  shell runs as root on the console
PASS  udhcpc: eth0 got 10.0.2.15
PASS  default route via 10.0.2.2
PASS  DNS server 10.0.2.3 in resolv.conf
PASS  udhcpc keeps running to renew
PASS  ping 10.0.2.2
PASS  wget from the host over TCP
PASS  passwd sets a password
PASS  wrong password is rejected
PASS  correct password logs in
PASS  poweroff shuts down cleanly

qemu-test: 13 of 13 checks passed (console log: /tmp/ucbox-qemu-test.log)
```

The wget check serves a file from a temporary web server on the host.
Variables `QEMU`, `QEMU_ARGS`, `QEMU_NET` and `CONSOLE` adapt it to other
machines (e.g. `QEMU_ARGS="-enable-kvm"` for speed).

**Security note:** the image lets root log in without a password, which
is meant for testing. Set a password (`passwd`, or an `/etc/shadow` in
the overlay directory) before using an image anywhere else.

---

## Building

Requirements: a C99 compiler (gcc or clang), `make`, a POSIX `sh`, `sed`
and `awk`, and a Kconfig frontend to change the configuration (see above).
Linux is the target.

| Command | Result |
|---|---|
| `make` | Build `./ucbox` from `.config` |
| `make KCONFIG_CONFIG=build-tiny/.config BUILD=build-tiny OUT=ucbox-tiny tiny_defconfig all` | Separate build with its own configuration |
| `make CC=clang` | Use another compiler (overrides the config) |
| `make CC=aarch64-linux-musl-gcc STATIC=y` | Cross-compile |
| `make V=1` | Show full compiler commands |
| `make size` | Per-object size breakdown |
| `make docs` | Regenerate `docs/COMMANDS.md` from the sources |
| `make rootfs` / `make rootfs-clean` | Build / remove the root filesystem and images |
| `make qemu KERNEL=bzImage` | Boot the initramfs in QEMU (with networking) |
| `make qemu-test KERNEL=bzImage` | Boot in QEMU and test login, network, shutdown |
| `make install PREFIX=/usr DESTDIR=/tmp/root` | Staged install for packaging |
| `make clean` / `make distclean` | Remove build output / also the configuration |
| `make help` | List all targets |

With **musl** (`musl-gcc`) installed, the default config produces a fully
static binary that runs on any Linux of the same CPU architecture. With
glibc, the default is a dynamic build.

Measured sizes (x86-64, gcc 13, `-Os`):

| Configuration | Commands | Size |
|---|---:|---:|
| Default, static musl | 85 | 380 KB |
| Tiny profile, static musl | 43 | 262 KB |
| Shell only (`sh test true false`), static musl | 5 | 116 KB |
| Seven core file tools, static musl | 7 | 86 KB |
| `echo` only, static musl | 1 | 34 KB |
| Default, dynamic glibc | 85 | 207 KB |

---

## Testing

```sh
make test                         # tests ./ucbox
sh tests/run.sh ./ucbox-tiny      # test any build
```

The test suite only runs the tests whose commands are built in, so it
works with any configuration.

---

## Project layout

```
ucbox/
├── Makefile             build, configure, install, test, docs
├── Config.in            Kconfig: build options and features
├── LICENSE              MIT
├── configs/             profiles: default_defconfig, tiny_defconfig
├── src/
│   ├── main.c           dispatcher, --install, --list, suggestions
│   ├── libuc.c          shared helpers (I/O, copy, walk, parsing ...)
│   └── libuc.h
├── applets/             one file per command (cat.c, ls.c, sh.c, ...)
│   └── Config.in        Kconfig menus of commands (generated)
├── scripts/
│   ├── kconfig.sh       runs the Kconfig frontend (menuconfig, defconfig ...)
│   ├── genkconfig.sh    applets/*.c -> applets/Config.in
│   ├── genconfig.sh     .config -> build/config.{mk,h}, applets.h
│   ├── config.sh        change .config from scripts (enable/disable/set)
│   ├── minikconf.awk    built-in Kconfig resolver (no frontend needed)
│   ├── mkrootfs.sh      make rootfs: tree, inittab/rc files, images
│   ├── mkcpio.c         host tool: initramfs archives without root
│   └── gendocs.sh       generates docs/COMMANDS.md
├── tests/run.sh         test suite
├── tests/qemu_test.py   boot test in QEMU (make qemu-test)
└── docs/                COMMANDS.md, CONFIG.md, SHELL.md, INTERNALS.md
```

---

## Documentation

| Document | Contents |
|---|---|
| [docs/COMMANDS.md](docs/COMMANDS.md) | Every command: synopsis, options, examples |
| [docs/CONFIG.md](docs/CONFIG.md) | Kconfig configuration: menus, options, profiles, scripting |
| [docs/SYSTEM.md](docs/SYSTEM.md) | init, halt/reboot, mdev/udev, sysvinit/systemd layouts, `make rootfs` |
| [docs/SHELL.md](docs/SHELL.md) | The `sh` shell: syntax, expansions, built-ins, line editing |
| [docs/INTERNALS.md](docs/INTERNALS.md) | Architecture, and how to add a new command |

---

## License

ucbox is released under the [MIT License](LICENSE).
