# Configuring ucbox

ucbox is configured with **Kconfig**, the configuration system used by the
Linux kernel. You choose commands and features in a menu (`make menuconfig`)
or with a profile (`make defconfig`, `make tiny_defconfig`), and the choices
are saved in `.config`.

* [Quick reference](#quick-reference)
* [Requirements](#requirements)
* [The menu](#the-menu)
* [Build options](#build-options)
* [Features](#features)
* [System](#system)
* [Root filesystem](#root-filesystem)
* [Commands](#commands)
* [Profiles (defconfigs)](#profiles-defconfigs)
* [Changing the configuration from scripts](#changing-the-configuration-from-scripts)
* [Several configurations side by side](#several-configurations-side-by-side)
* [How a build uses the configuration](#how-a-build-uses-the-configuration)
* [Recipes](#recipes)

---

## Quick reference

| Command | Effect |
|---|---|
| `make menuconfig` | Interactive ncurses menu |
| `make nconfig` | Alternative ncurses menu |
| `make config` | Answer questions line by line |
| `make oldconfig` | Ask only about options that are new since the last run |
| `make olddefconfig` | Give new options their default without asking |
| `make defconfig` | Everything enabled (`configs/default_defconfig`) |
| `make tiny_defconfig` / `make tinyconfig` | Small rescue profile (`configs/tiny_defconfig`) |
| `make NAME_defconfig` | Load `configs/NAME_defconfig` |
| `make allyesconfig` / `make allnoconfig` | Every option on / off |
| `make savedefconfig` | Write the current choices, minus defaults, to `./defconfig` |
| `make rootfs` | Build the root filesystem configured under System / Root filesystem |
| `./scripts/config.sh ...` | Change options from scripts (see below) |

If there is no `.config` when you run `make`, it is created from
`configs/default_defconfig` automatically.

---

## Requirements

One of these Kconfig frontends:

| Frontend | Install | Notes |
|---|---|---|
| **kconfig-frontends** | `apt install kconfig-frontends-nox` (Debian/Ubuntu) | Provides `kconfig-mconf`, `kconfig-nconf`, `kconfig-conf`. Preferred when installed. |
| **kconfiglib** | `pip install kconfiglib` | Pure Python. Used automatically when kconfig-frontends is missing. |

`scripts/kconfig.sh` chooses the frontend and runs it. Building from an
existing `.config` needs no frontend except when the Kconfig files have
changed (`make` then runs `olddefconfig`).

With kconfig-frontends, the configuration file must be on the same
filesystem as the source tree, because the tool writes a temporary file in
the current directory and renames it. Paths inside the tree such as
`build-arm/.config` always work.

---

## The menu

```
 .config - ucbox Configuration
 ┌──────────────────────── ucbox Configuration ─────────────────────────┐
 │        Build options  --->                                           │
 │        Features  --->                                                │
 │        Files and directories  --->                                   │
 │        Text processing  --->                                         │
 │        System and processes  --->                                    │
 │        Shell and scripting  --->                                     │
 └──────────────────────────────────────────────────────────────────────┘
```

Inside a command menu each entry shows the command and a short summary:

```
 [*] cat - concatenate files
 [*] chmod - change file permissions
 [*] chown, chgrp - change file owner and group
 [ ] tree - show directories as a tree
```

* Arrow keys move, Enter opens a submenu, Space or `Y`/`N` toggles.
* `?` shows help. For a command, the help is its full `--help` text.
* `/` searches for an option by name.
* Esc Esc goes back. When leaving the top menu, choose to save.

---

## Build options

Menu **Build options**:

| Option | Default | Meaning |
|---|---|---|
| Compiler: `TOOLCHAIN_AUTO` | ✓ | Use `musl-gcc` if it is installed, otherwise `cc`. |
| Compiler: `TOOLCHAIN_CUSTOM` + `CC` | | Use the given compiler, e.g. `clang` or `aarch64-linux-musl-gcc`. |
| Linking: `LINK_AUTO` | ✓ | Static with musl, dynamic otherwise. |
| Linking: `LINK_STATIC` / `LINK_DYNAMIC` | | Force static or dynamic linking. |
| `OPT` | `-Os` | Optimization flags. `-Os` is smallest; `-O2` is faster and about 15% larger. |
| `HARDEN` | n | `n` turns off distribution-default hardening (stack protector, `_FORTIFY_SOURCE`, CET), saving about 3%. `y` keeps it. |
| `EXTRA_CFLAGS`, `EXTRA_LDFLAGS` | empty | Added to every compile / link. |

Variables on the `make` command line override these (`make CC=clang OPT=-O2`).
Command-line-only variables:

| Variable | Meaning |
|---|---|
| `KCONFIG_CONFIG=file` | Configuration file (default `.config`) |
| `BUILD=dir` | Build directory (default `build`) |
| `OUT=name` | Output binary (default `ucbox`) |
| `STRIP=n` | Keep debug symbols |
| `V=1` | Show full compiler commands |

Changing the compiler or flags in any way rebuilds everything.

---

## Features

Menu **Features**:

| Symbol | Default | Effect when on | Approx. cost |
|---|---|---|---|
| `FEATURE_HELP` | y | `--help` text and descriptive usage errors for every command | ~20 KB |
| `FEATURE_SUGGEST` | y | "Did you mean: …?" for mistyped command names | < 1 KB |
| `FEATURE_COLOR` | y | Colors in `ls`, `tree`, `grep`, `hexdump`, `sysinfo` and the shell prompt (terminals only; `NO_COLOR` turns it off at run time) | < 1 KB |
| `FEATURE_INSTALL` | y | `ucbox --install DIR` / `--uninstall DIR` | < 1 KB |
| `FEATURE_SENDFILE` | y | Zero-copy `sendfile()` in `cat`, `cp`, `mv`, with fallback | < 1 KB |
| `FEATURE_PREFER_APPLETS` | y | When a command (`sh`, `env`, `xargs`, `find -exec`, `timeout`, `watch`) runs another command, use the built-in one before searching `PATH` | 0 |
| `FEATURE_SH_EDIT` | y | Shell line editing, history, TAB completion. **Depends on `SH`** | ~4 KB |

---

## System

Menu **System** chooses the init system and the device manager that
`make rootfs` sets up (details in [SYSTEM.md](SYSTEM.md)):

| Symbol | Default | Meaning |
|---|---|---|
| `INIT_UCBOX` | ✓ | ucbox init (uses the `init` and `reboot` commands) |
| `INIT_SYSVINIT` | | sysvinit layout (runlevels, `/etc/rcN.d`) |
| `INIT_SYSTEMD` | | systemd layout (units, default target); forces udev |
| `DEV_MDEV` | ✓ | mdev (uses the `mdev` command); not available with systemd |
| `DEV_UDEV` | | udev (default when systemd is chosen) |
| `DEV_DEVTMPFS` | | kernel devtmpfs only |

---

## Root filesystem

Menu **Root filesystem (make rootfs)**:

| Symbol | Default | Meaning |
|---|---|---|
| `ROOTFS_OUTPUT` | `output` | output directory |
| `ROOTFS_CPIO` / `ROOTFS_TAR` / `ROOTFS_EXT4` | y / y / n | images to create |
| `ROOTFS_EXT4_SIZE` | `32M` | ext4 image size |
| `ROOTFS_HOSTNAME` | `ucbox` | `/etc/hostname` |
| `ROOTFS_CONSOLE_SHELL` | y | login prompt (or shell) on `/dev/console` |
| `ROOTFS_LOGIN` | y | getty + login on consoles; root has no password |
| `ROOTFS_SERIAL_TTYS` | empty | more terminals with a login/shell, e.g. `"ttyS1 tty2"` |
| `ROOTFS_SERIAL_BAUD` | `115200` | speed for those terminals |
| `ROOTFS_NET` | y | bring up `lo` and run DHCP at boot |
| `ROOTFS_DHCP_IFACES` | `eth0` | interfaces configured by DHCP |
| `ROOTFS_OVERLAY` | empty | directory copied over the generated tree |
| `ROOTFS_HOST_UDEV` | y (with udev) | copy udev from the build host |
| `ROOTFS_HOST_SYSTEMD` | n | copy systemd from the build host (experimental) |
| `ROOTFS_HOST_BINS` | empty | other host programs to copy, with libraries |
| `ROOTFS_INIT_FALLBACK` | y | use ucbox init if sysvinit/systemd is missing |

---

## Commands

Each source file `applets/NAME.c` has one symbol, `NAME` in upper case:
`cat.c` is `CONFIG_CAT`, `sha256sum.c` is `CONFIG_SHA256SUM`. A few files
provide two commands:

| Symbol | Commands |
|---|---|
| `CHOWN` | `chown`, `chgrp` |
| `HEXDUMP` | `hexdump`, `xxd` |
| `TEST` | `test`, `[` |

The command menus are in `applets/Config.in`. This file is **generated**
by `scripts/genkconfig.sh` from comments in the sources, and `make`
regenerates it whenever an applet source changes:

| Source comment | Used for |
|---|---|
| `//group:files` | Which menu (`files`, `text`, `system`, `shell`) |
| `//summary:concatenate files` | The text after the name in the menu |
| `//usage:` lines | The help text (`?` in the menu) |

---

## Profiles (defconfigs)

Profiles live in `configs/` as minimal defconfig files: they list only
options that differ from the defaults.

| Profile | Contents |
|---|---|
| `configs/default_defconfig` | All commands and features (all defaults) |
| `configs/tiny_defconfig` | 43 essential commands for rescue images and initramfs: `sh`, `init`, `mdev`, core file tools, `grep`, `sed`, `mount`, `ifconfig`, `route`, `udhcpc`, `ping` ... A shell on the console instead of logins; no help text, colors or line editing |

To create your own profile:

```sh
make menuconfig                       # choose
make savedefconfig                    # writes ./defconfig
mv defconfig configs/router_defconfig
make router_defconfig                 # load it later
```

---

## Changing the configuration from scripts

`scripts/config.sh` edits `.config` without a menu, which is useful in CI
or build scripts. After each change it runs `olddefconfig`, so Kconfig
dependencies are respected, and it warns when a dependency prevents a change.

```
config.sh [-f FILE] list                  features and commands with state
config.sh [-f FILE] enable NAME...        turn on  (ls, sed, FEATURE_HELP ...)
config.sh [-f FILE] disable NAME...       turn off
config.sh [-f FILE] set NAME VALUE        set a string option (OPT, CC ...)
config.sh [-f FILE] get NAME              print a value
```

```sh
$ ./scripts/config.sh disable tree sed FEATURE_COLOR
CONFIG_TREE=n
CONFIG_SED=n
CONFIG_FEATURE_COLOR=n
$ ./scripts/config.sh set OPT -O2
CONFIG_OPT="-O2"
$ ./scripts/config.sh disable sh; ./scripts/config.sh enable FEATURE_SH_EDIT
CONFIG_SH=n
config: CONFIG_FEATURE_SH_EDIT stays 'n' because of a dependency (see make menuconfig)
```

NAME may be written as `ls`, `LS` or `CONFIG_LS`.

---

## Several configurations side by side

Give each build its own configuration file, build directory and output
name. Configuration and build goals can be combined in one command:

```sh
make KCONFIG_CONFIG=build-tiny/.config BUILD=build-tiny OUT=ucbox-tiny tiny_defconfig all
make KCONFIG_CONFIG=build-tiny/.config BUILD=build-tiny OUT=ucbox-tiny menuconfig
```

---

## How a build uses the configuration

```
applets/*.c ──> genkconfig.sh ──> applets/Config.in ─┐
                                        Config.in ───┼──> make menuconfig ──> .config
                                                     │
.config ──> genconfig.sh ──┬─> build/config.mk   compiler, flags, applet files to compile
                           ├─> build/config.h    #define FEATURE_xxx 0/1
                           └─> build/applets.h   sorted table: name, function, help text
```

* `make` includes `build/config.mk`, so only enabled `applets/*.c` files
  are compiled.
* Generated files are rewritten only when their content changes, so
  toggling one command recompiles only what depends on it.
* If `Config.in` or the applet sources change, `make` runs `olddefconfig`
  first, so new commands get their default value.
* `ucbox --config` prints the features and toolchain a binary was built with.

---

## Recipes

**Smallest binary for one job**

```sh
make allnoconfig
./scripts/config.sh enable sh cat ls mount
make
```

**Cross-compile for ARM (static)**

```sh
make KCONFIG_CONFIG=build-arm/.config BUILD=build-arm OUT=ucbox-arm defconfig
./scripts/config.sh -f build-arm/.config enable TOOLCHAIN_CUSTOM LINK_STATIC
./scripts/config.sh -f build-arm/.config set CC arm-linux-musleabihf-gcc
make KCONFIG_CONFIG=build-arm/.config BUILD=build-arm OUT=ucbox-arm
```

(or simply `make CC=arm-linux-musleabihf-gcc ...` on the command line)

**Debug build**

```sh
make OPT="-O0 -g" STRIP=n BUILD=build-dbg OUT=ucbox-dbg
```

**Root filesystem / initramfs**

When the binary is inside the target directory, `--install` creates
relative links (`ls -> ucbox`), so the directory can be packed as-is:

```sh
make KCONFIG_CONFIG=build-tiny/.config BUILD=build-tiny OUT=ucbox-tiny tiny_defconfig all
mkdir -p rootfs/bin
cp ucbox-tiny rootfs/bin/ucbox
rootfs/bin/ucbox --install rootfs/bin
```
