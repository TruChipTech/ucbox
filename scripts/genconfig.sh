#!/bin/sh
# SPDX-License-Identifier: MIT
# genconfig.sh - turn the Kconfig .config into build/config.mk, config.h
# and applets.h
#
#   genconfig.sh DOTCONFIG KCONFIG_TOP APPLET_DIR OUT_DIR
#
# Output files are rewritten only when their content changes, so a
# configuration change recompiles as little as possible.
set -e
cfg=$1; top=$2; adir=$3; out=$4
[ -f "$cfg" ] || { echo "genconfig: '$cfg' not found (run make menuconfig or make defconfig)" >&2; exit 1; }
mkdir -p "$out"

val() { # value of CONFIG_$1: y, empty, or the unquoted string
	sed -n "s/^CONFIG_$1=//p" "$cfg" | tail -n 1 |
		sed -e 's/^"\(.*\)"$/\1/' -e 's/\\"/"/g' -e 's/\\\\/\\/g'
}
isy() { [ "$(val "$1")" = y ]; }

changed=0
update() { # update FILE  (new content is in FILE.tmp)
	if [ -f "$1" ] && cmp -s "$1" "$1.tmp"; then rm -f "$1.tmp"; else mv "$1.tmp" "$1"; changed=1; fi
}

# ---------------------------------------------------------------- build opts
if isy TOOLCHAIN_CUSTOM && [ -n "$(val CC)" ]; then
	cc=$(val CC)
elif command -v musl-gcc >/dev/null 2>&1; then
	cc=musl-gcc
else
	cc=cc
fi
# "auto" is resolved by the Makefile against the compiler actually used
# (a CC given on the make command line overrides the configuration)
if isy LINK_STATIC; then link=static
elif isy LINK_DYNAMIC; then link=dynamic
else link=auto
fi
harden=n; isy HARDEN && harden=y

# ---------------------------------------------------------------- applets
objs=""
for f in "$adir"/*.c; do
	a=$(basename "$f" .c)
	isy "$(echo "$a" | tr 'a-z' 'A-Z')" && objs="$objs $a"
done

{
	echo "# generated from $cfg by scripts/genconfig.sh - do not edit"
	echo "CC := $cc"
	echo "LINK := $link"
	echo "HARDEN := $harden"
	[ -n "$(val OPT)" ] && echo "OPT := $(val OPT)"
	echo "EXTRA_CFLAGS := $(val EXTRA_CFLAGS)"
	echo "EXTRA_LDFLAGS := $(val EXTRA_LDFLAGS)"
	echo "APPLETS :=$objs"
	r=$(val ROOTFS_OUTPUT)
	echo "ROOTFS_OUTPUT := ${r:-output}"
} > "$out/config.mk.tmp"
update "$out/config.mk"

# ---------------------------------------------------------------- config.h
# every FEATURE_ symbol declared in Config.in gets a 0/1 define, so a
# feature hidden by a dependency is reliably 0
features=$(sed -n 's/^config \(FEATURE_[A-Z0-9_]*\).*/\1/p' "$top")
{
	echo "/* generated from $cfg - do not edit */"
	echo "#ifndef UC_CONFIG_H"
	echo "#define UC_CONFIG_H"
	for f in $features; do
		if isy "$f"; then echo "#define $f 1"; else echo "#define $f 0"; fi
	done
	printf '#define UC_CONFIG_STR \\\n'
	for f in $features; do
		v=n; isy "$f" && v=y
		printf '\t"%-22s %s\\n" \\\n' "$f" "$v"
	done
	echo '	""'
	echo "#endif"
} > "$out/config.h.tmp"
update "$out/config.h"

# ---------------------------------------------------------------- applets.h
# Each applet source carries   //applet:NAME FUNCTION   and   //usage:TEXT
# lines; gather them into one table, sorted for binary search.
help=n; isy FEATURE_HELP && help=y
for a in $objs; do
	awk '
	function emit() { if (name != "") printf "%s\t%s\t%s\n", name, fn, usage }
	/^\/\/applet:/ { emit(); split(substr($0, 10), p, " "); name = p[1]; fn = p[2]; usage = ""; first = 1; next }
	/^\/\/usage:/ {
		l = substr($0, 9); gsub(/\\/, "\\\\", l); gsub(/"/, "\\\"", l)
		usage = first ? l : usage "\\n" l; first = 0; next
	}
	END { emit() }' "$adir/$a.c"
done | LC_ALL=C sort | awk -F'\t' -v help="$help" '
	{ printf "APPLET(\"%s\", %s, \"%s\")\n", $1, $2, (help == "y" ? $3 : "") }
' > "$out/applets.h.tmp"
update "$out/applets.h"

if [ $changed = 1 ]; then
	echo "  CONFIG  $(wc -l < "$out/applets.h") commands"
fi
