#!/bin/sh
# SPDX-License-Identifier: MIT
# kconfig.sh - run a Kconfig frontend on Config.in
#
#   kconfig.sh menuconfig | nconfig | config | oldconfig | olddefconfig
#   kconfig.sh allyesconfig | allnoconfig | alldefconfig | listnewconfig
#   kconfig.sh defconfig FILE          load a defconfig file
#   kconfig.sh savedefconfig FILE      write a minimal defconfig
#
# Uses kconfig-frontends (kconfig-mconf, kconfig-conf) when installed,
# otherwise Python kconfiglib. Without either, defconfig, olddefconfig and
# alldefconfig still work through a small built-in resolver (set
# UCBOX_NO_FRONTEND=1 to force it); the menus need a real frontend.
# The configuration file is $KCONFIG_CONFIG (default .config). Run from
# the top of the source tree.
set -e
: "${KCONFIG_CONFIG:=.config}"
export KCONFIG_CONFIG
mkdir -p "$(dirname "$KCONFIG_CONFIG")"
top=Config.in
act=$1
arg=$2

need_arg() { [ -n "$arg" ] || { echo "kconfig.sh: $act needs a file argument" >&2; exit 2; }; }

# mini_kconfig BASE: print a .config with Kconfig defaults, overridden by
# the assignments in BASE (a defconfig or an older .config)
mini_kconfig() {
	files=$top
	for f in $(sed -n 's/^source "\(.*\)"/\1/p' "$top"); do files="$files $f"; done
	awk -v base="$1" -f "$(dirname "$0")/minikconf.awk" "$1" $files
}

if command -v kconfig-conf >/dev/null 2>&1 && [ -z "$UCBOX_NO_FRONTEND" ]; then
	case $act in
	menuconfig)
		command -v kconfig-mconf >/dev/null 2>&1 ||
			{ echo "kconfig.sh: kconfig-mconf not found (install kconfig-frontends)" >&2; exit 1; }
		exec kconfig-mconf "$top" ;;
	nconfig)
		command -v kconfig-nconf >/dev/null 2>&1 || exec kconfig-mconf "$top"
		exec kconfig-nconf "$top" ;;
	config) exec kconfig-conf --oldaskconfig "$top" ;;
	defconfig) need_arg; exec kconfig-conf --defconfig="$arg" "$top" ;;
	savedefconfig) need_arg; exec kconfig-conf --savedefconfig="$arg" "$top" ;;
	oldconfig|olddefconfig|allyesconfig|allnoconfig|alldefconfig|listnewconfig)
		exec kconfig-conf --"$act" "$top" ;;
	esac
elif [ -z "$UCBOX_NO_FRONTEND" ] && python3 -c 'import kconfiglib' >/dev/null 2>&1; then
	case $act in
	menuconfig|nconfig) exec python3 -m menuconfig "$top" ;;
	config|oldconfig) exec python3 -m oldconfig "$top" ;;
	defconfig) need_arg; exec python3 -m defconfig --kconfig "$top" "$arg" ;;
	savedefconfig) need_arg; exec python3 -m savedefconfig --kconfig "$top" --out "$arg" ;;
	olddefconfig|allyesconfig|allnoconfig|alldefconfig|listnewconfig)
		exec python3 -m "$act" "$top" ;;
	esac
else
	# No frontend: the non-interactive actions are handled by a small
	# built-in resolver, enough for ucbox's Kconfig (bool/string symbols,
	# choices, "depends on SYM"), so a plain "make" never needs a tool.
	case $act in
	defconfig) need_arg; base=$arg ;;
	olddefconfig) base=$KCONFIG_CONFIG ;;
	alldefconfig) base=/dev/null ;;
	*) base= ;;
	esac
	if [ -n "$base" ]; then
		[ -f "$base" ] || base=/dev/null
		tmp=$KCONFIG_CONFIG.tmp.$$
		mini_kconfig "$base" > "$tmp"
		mv "$tmp" "$KCONFIG_CONFIG"
		echo "configuration written to $KCONFIG_CONFIG (built-in resolver)"
		exit 0
	fi
	{
		echo "kconfig.sh: no Kconfig frontend found. Install one of:"
		echo "    kconfig-frontends    (Debian/Ubuntu: apt install kconfig-frontends-nox)"
		echo "    kconfiglib           (any system with Python 3: pip install kconfiglib)"
	} >&2
	exit 1
fi
echo "kconfig.sh: unknown action '$act'" >&2
exit 2
