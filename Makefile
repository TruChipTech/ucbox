# SPDX-License-Identifier: MIT
#
# ucbox - tiny, configurable multi-call userland
#
#   make menuconfig       configure (Kconfig menu)
#   make                  build ./ucbox
#   make help             list all targets

KCONFIG_CONFIG ?= .config
BUILD   ?= build
OUT     ?= ucbox
PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DESTDIR ?=
OPT     ?= -Os
STRIP   ?= y
HOSTCC  ?= cc
QEMU    ?= qemu-system-x86_64
KERNEL  ?=
APPEND  ?=
CONSOLE ?= ttyS0
QEMU_ARGS ?=
QEMU_NET ?= -netdev user,id=net0 -device virtio-net-pci,netdev=net0
V       ?= 0
export KCONFIG_CONFIG

ifeq ($(V),0)
Q := @
else
Q :=
endif

KCONF := sh scripts/kconfig.sh

CONFIG_GOALS := menuconfig nconfig config oldconfig olddefconfig defconfig \
	savedefconfig allyesconfig allnoconfig alldefconfig listnewconfig \
	tinyconfig %_defconfig
NOCONFIG_GOALS := clean distclean help docs rootfs-clean

config_goals := $(filter $(CONFIG_GOALS),$(MAKECMDGOALS))
other_goals  := $(filter-out $(CONFIG_GOALS),$(MAKECMDGOALS))

ifneq ($(and $(config_goals),$(other_goals)),)
# ----------------------------------------------------------------------
# Mixed goals such as "make tiny_defconfig all": run them one at a time,
# so the build sees the new configuration.
# ----------------------------------------------------------------------
.PHONY: $(MAKECMDGOALS) __mixed
$(MAKECMDGOALS): __mixed
	@:
__mixed:
	@set -e; for g in $(MAKECMDGOALS); do $(MAKE) --no-print-directory $$g; done

else

APPLET_SRCS := $(wildcard applets/*.c)

# Track the set of applet files, so adding or removing one regenerates
# the Kconfig menus and the command table.
ifeq ($(filter $(NOCONFIG_GOALS),$(MAKECMDGOALS)),)
$(shell mkdir -p $(BUILD); printf '%s\n' $(APPLET_SRCS) | cmp -s - $(BUILD)/applets.list 2>/dev/null || printf '%s\n' $(APPLET_SRCS) > $(BUILD)/applets.list)
endif

# The build needs the configuration; configuration targets don't.
ifeq ($(filter $(CONFIG_GOALS) $(NOCONFIG_GOALS),$(MAKECMDGOALS)),)
-include $(BUILD)/config.mk
endif

CFLAGS_BASE := -std=gnu99 -Wall -Wextra -Wno-unused-parameter \
	-Wno-sign-compare -Wno-missing-field-initializers \
	-ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables \
	-fno-unwind-tables -fmerge-all-constants \
	-I$(BUILD) -Isrc

# HARDEN=n (default) drops distro-default hardening flags that cost size
ifneq ($(HARDEN),y)
CFLAGS_BASE += -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
CFLAGS_BASE += $(shell $(CC) -fcf-protection=none -E -x c /dev/null >/dev/null 2>&1 && echo -fcf-protection=none)
endif

LDFLAGS_BASE := -Wl,--gc-sections -Wl,-O1 -Wl,--build-id=none -Wl,-z,norelro
ifneq ($(STRIP),n)
LDFLAGS_BASE += -s
endif
# LINK=auto: static when the compiler is musl, dynamic otherwise
ifeq ($(LINK),static)
STATIC := y
else ifeq ($(LINK),dynamic)
STATIC := n
else
STATIC := $(if $(findstring musl,$(CC)),y,n)
endif
ifeq ($(STATIC),y)
LDFLAGS_BASE += -static
endif

# login/passwd need crypt(): in libc with musl, in libcrypt with glibc
ifneq ($(filter login passwd,$(APPLETS)),)
LDLIBS += -Wl,--as-needed $(shell printf 'int main(void){return 0;}' | $(CC) -x c - -lcrypt -o /dev/null 2>/dev/null && echo -lcrypt)
endif

ALL_CFLAGS  = $(OPT) $(CFLAGS_BASE) $(EXTRA_CFLAGS) $(CFLAGS)
ALL_LDFLAGS = $(LDFLAGS_BASE) $(EXTRA_LDFLAGS) $(LDFLAGS)

OBJS := $(BUILD)/main.o $(BUILD)/libuc.o $(patsubst %,$(BUILD)/applets/%.o,$(APPLETS))

# Rebuild everything when the compiler or flags change.
ifneq ($(wildcard $(BUILD)/config.mk),)
FLAGS_LINE := $(CC) $(ALL_CFLAGS) | $(ALL_LDFLAGS)
$(shell printf '%s\n' '$(FLAGS_LINE)' | cmp -s - $(BUILD)/flags 2>/dev/null || printf '%s\n' '$(FLAGS_LINE)' > $(BUILD)/flags)
endif

.PHONY: all clean distclean install uninstall test size docs help \
	rootfs rootfs-clean qemu qemu-test \
	$(filter-out %_defconfig,$(CONFIG_GOALS))

all: $(OUT)

$(OUT): $(OBJS)
	@echo "  LD      $@"
	$(Q)$(CC) $(ALL_CFLAGS) -o $@ $(OBJS) $(ALL_LDFLAGS) $(LDLIBS)
	@echo "  SIZE    $$(wc -c < $@) bytes ($(words $(APPLETS)) applet files, cc=$(CC) static=$(STATIC))"

# ---------------------------------------------------------------- config

# Kconfig menu of commands, generated from the applet sources
applets/Config.in: $(APPLET_SRCS) $(BUILD)/applets.list scripts/genkconfig.sh
	@sh scripts/genkconfig.sh applets > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; echo "  GEN     $@"; fi

# No configuration yet: start from the default profile. Kconfig files
# changed: bring the configuration up to date (new symbols get defaults).
$(KCONFIG_CONFIG): Config.in applets/Config.in
	@if [ -f $@ ]; then \
		$(KCONF) olddefconfig >/dev/null; echo "  UPD     $@"; \
	else \
		echo "  GEN     $@ (no configuration yet: using configs/default_defconfig)"; \
		$(KCONF) defconfig configs/default_defconfig >/dev/null; \
	fi
	@touch $@

$(BUILD)/config.mk: $(KCONFIG_CONFIG) Config.in scripts/genconfig.sh $(APPLET_SRCS) $(BUILD)/applets.list
	$(Q)sh scripts/genconfig.sh $(KCONFIG_CONFIG) Config.in applets $(BUILD)

$(BUILD)/config.h $(BUILD)/applets.h: $(BUILD)/config.mk

$(BUILD)/flags:
	@mkdir -p $(BUILD)
	@touch $@

menuconfig nconfig config oldconfig olddefconfig allyesconfig allnoconfig \
alldefconfig listnewconfig: applets/Config.in
	@$(KCONF) $@

defconfig: applets/Config.in
	@$(KCONF) defconfig configs/default_defconfig

tinyconfig: tiny_defconfig

%_defconfig: applets/Config.in
	@if [ ! -f configs/$@ ]; then \
		echo "no such profile: configs/$@"; \
		echo "available: $$(cd configs && echo *_defconfig)"; exit 1; fi
	@$(KCONF) defconfig configs/$@

savedefconfig: applets/Config.in
	@$(KCONF) savedefconfig defconfig
	@echo "minimal configuration written to ./defconfig"

# ---------------------------------------------------------------- compile

# main.c reports the toolchain in "ucbox --config"
$(BUILD)/main.o: ALL_CFLAGS += -DUC_CC='"$(CC)"' -DUC_STATIC='"$(STATIC)"'

$(BUILD)/%.o: src/%.c src/libuc.h $(BUILD)/config.h $(BUILD)/applets.h $(BUILD)/flags
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(ALL_CFLAGS) -c -o $@ $<

$(BUILD)/applets/%.o: applets/%.c src/libuc.h $(BUILD)/config.h $(BUILD)/flags
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	$(Q)$(CC) $(ALL_CFLAGS) -c -o $@ $<

# ---------------------------------------------------------------- rootfs

# host tool: writes initramfs (cpio) archives without needing root
$(BUILD)/mkcpio: scripts/mkcpio.c
	@mkdir -p $(BUILD)
	@echo "  HOSTCC  $<"
	$(Q)$(HOSTCC) -O2 -o $@ $<

rootfs: $(OUT) $(BUILD)/mkcpio
	@sh scripts/mkrootfs.sh $(KCONFIG_CONFIG) $(OUT) $(BUILD)/applets.h $(BUILD)/mkcpio

rootfs-clean:
	@sh scripts/mkrootfs.sh --clean $(KCONFIG_CONFIG)

qemu: rootfs
	@if [ -z "$(KERNEL)" ]; then echo "usage: make qemu KERNEL=/path/to/bzImage [APPEND=...]"; exit 1; fi
	$(QEMU) -m 256 -nographic -no-reboot $(QEMU_NET) $(QEMU_ARGS) -kernel $(KERNEL) \
		-initrd $(ROOTFS_OUTPUT)/rootfs.cpio.gz \
		-append "console=$(CONSOLE) rdinit=/sbin/init panic=-1 $(APPEND)"

# automated boot test: login, network, poweroff (see README)
qemu-test: rootfs
	@if [ -z "$(KERNEL)" ]; then echo "usage: make qemu-test KERNEL=/path/to/bzImage"; exit 1; fi
	@QEMU="$(QEMU)" QEMU_NET="$(QEMU_NET)" QEMU_ARGS="$(QEMU_ARGS)" CONSOLE="$(CONSOLE)" \
		python3 tests/qemu_test.py $(KERNEL) $(ROOTFS_OUTPUT)/rootfs.cpio.gz

# ---------------------------------------------------------------- other

clean:
	rm -rf $(BUILD) $(OUT)

distclean: clean
	@if [ -f $(KCONFIG_CONFIG) ]; then sh scripts/mkrootfs.sh --clean $(KCONFIG_CONFIG); fi
	rm -rf build-* $(KCONFIG_CONFIG) $(KCONFIG_CONFIG).old defconfig

install: $(OUT)
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 $(OUT) $(DESTDIR)$(BINDIR)/ucbox
	$(DESTDIR)$(BINDIR)/ucbox --install $(DESTDIR)$(BINDIR) || true

uninstall:
	-$(DESTDIR)$(BINDIR)/ucbox --uninstall $(DESTDIR)$(BINDIR)
	rm -f $(DESTDIR)$(BINDIR)/ucbox

test: $(OUT)
	@sh tests/run.sh ./$(OUT)

size: $(OUT)
	@echo "binary: $$(wc -c < $(OUT)) bytes"
	@size $(OBJS) 2>/dev/null | sort -k4 -n -r | head -25

docs:
	sh scripts/gendocs.sh > docs/COMMANDS.md

help:
	@echo "Configuration:"
	@echo "  menuconfig       interactive menu (ncurses)"
	@echo "  nconfig          alternative ncurses menu"
	@echo "  config           line-by-line questions"
	@echo "  oldconfig        ask only about new options"
	@echo "  olddefconfig     new options get their defaults"
	@echo "  defconfig        everything enabled (configs/default_defconfig)"
	@echo "  NAME_defconfig   load configs/NAME_defconfig"
	@echo "  tinyconfig       same as tiny_defconfig"
	@echo "  allyesconfig     every option on"
	@echo "  allnoconfig      every option off"
	@echo "  savedefconfig    write a minimal ./defconfig"
	@echo "Build:"
	@echo "  all (default)    build ./$(OUT)"
	@echo "  test             run the test suite"
	@echo "  size             per-object size breakdown"
	@echo "  docs             regenerate docs/COMMANDS.md"
	@echo "  rootfs           build a root filesystem and images (see menu Root filesystem)"
	@echo "  rootfs-clean     remove the rootfs output directory"
	@echo "  qemu             boot the initramfs: make qemu KERNEL=bzImage [APPEND=...]"
	@echo "                   (QEMU=..., QEMU_ARGS=..., QEMU_NET=..., CONSOLE=ttyS0)"
	@echo "  qemu-test        boot in QEMU and test login, network and shutdown"
	@echo "  install          install to \$$(DESTDIR)\$$(BINDIR) with links"
	@echo "  uninstall        remove installed binary and links"
	@echo "  clean            remove build output"
	@echo "  distclean        also remove the configuration"
	@echo "Variables: KCONFIG_CONFIG=$(KCONFIG_CONFIG) BUILD=$(BUILD) OUT=$(OUT) PREFIX=$(PREFIX)"
	@echo "           CC=... OPT=... STRIP=n (keep symbols) V=1 (verbose commands)"

endif
