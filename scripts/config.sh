#!/bin/sh
# SPDX-License-Identifier: MIT
# config.sh - view and change the Kconfig .config from scripts
#
#   config.sh [-f FILE] list                  features and commands with state
#   config.sh [-f FILE] enable NAME...        turn on  (ls, sed, FEATURE_HELP ...)
#   config.sh [-f FILE] disable NAME...       turn off
#   config.sh [-f FILE] set NAME VALUE        set a string option (OPT, CC ...)
#   config.sh [-f FILE] get NAME              print a value
#
# NAME may be given as "ls", "LS" or "CONFIG_LS". After each change the
# configuration is passed through "olddefconfig", so Kconfig dependencies
# are honoured; a request that a dependency prevents is reported.
# FILE defaults to $KCONFIG_CONFIG or .config. For interactive use, run
# "make menuconfig".
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
cfg=${KCONFIG_CONFIG:-.config}
if [ "$1" = "-f" ]; then cfg=$2; shift 2; fi
case $cfg in /*) ;; *) cfg=$(pwd)/$cfg ;; esac

die() { echo "config: $*" >&2; exit 1; }
[ $# -ge 1 ] || { sed -n '3,14s/^# \{0,1\}//p' "$0"; exit 0; }
[ -f "$cfg" ] || die "$cfg not found (run: make defconfig)"

sym() { n=$(echo "$1" | tr 'a-z' 'A-Z'); echo "${n#CONFIG_}"; }

known() { grep -q "^config $1\$" "$here/Config.in" "$here/applets/Config.in"; }

get() {
	sed -n -e "s/^CONFIG_$1=//p" -e "s/^# CONFIG_$1 is not set/n/p" "$cfg" |
		tail -n 1 | sed 's/^"\(.*\)"$/\1/'
}

put() { # put SYM LINE
	tmp=$cfg.tmp.$$
	if grep -Eq "^(CONFIG_$1=|# CONFIG_$1 is not set)" "$cfg"; then
		awk -v s="$1" -v l="$2" '
			$0 ~ "^CONFIG_" s "=" || $0 == "# CONFIG_" s " is not set" { print l; next }
			{ print }' "$cfg" > "$tmp"
	else
		{ cat "$cfg"; echo "$2"; } > "$tmp"
	fi
	mv "$tmp" "$cfg"
}

siblings() { # other members of the Kconfig choice that SYM belongs to
	awk -v s="$1" '
		/^choice/ { c = 1; list = ""; found = 0; next }
		/^endchoice/ { if (found) print list; c = 0; next }
		c && /^config / { if ($2 == s) found = 1; else list = list " " $2 }' "$here/Config.in"
}

resolve() { # apply Kconfig rules; hide the expected choice-override notes
	(cd "$here" && KCONFIG_CONFIG=$cfg sh scripts/kconfig.sh olddefconfig 2>&1 >/dev/null |
		grep -v 'changes choice state' >&2 || true)
}

cmd=$1; shift
case $cmd in
list)
	printf '%-24s %s\n' FEATURE STATE
	for s in $(sed -n 's/^config \(FEATURE_[A-Z0-9_]*\)$/\1/p' "$here/Config.in"); do
		v=$(get "$s"); printf '%-24s %s\n' "$s" "${v:-n}"
	done
	echo
	printf '%-12s %-5s %s\n' COMMAND STATE DESCRIPTION
	on=0; total=0
	for f in "$here"/applets/*.c; do
		a=$(basename "$f" .c)
		v=$(get "$(sym "$a")"); v=${v:-n}
		total=$((total + 1)); [ "$v" = y ] && on=$((on + 1))
		printf '%-12s  %-4s %s\n' "$a" "$v" "$(sed -n 's|^//summary:||p' "$f")"
	done
	echo
	echo "$on of $total command files enabled in $cfg"
	;;
enable|disable)
	[ $# -ge 1 ] || die "$cmd: NAME required"
	for n in "$@"; do
		s=$(sym "$n")
		known "$s" || die "unknown option '$n' (see: config.sh list)"
		if [ "$cmd" = enable ]; then
			for o in $(siblings "$s"); do put "$o" "# CONFIG_$o is not set"; done
			put "$s" "CONFIG_$s=y"
		else
			put "$s" "# CONFIG_$s is not set"
		fi
	done
	resolve
	for n in "$@"; do
		s=$(sym "$n"); v=$(get "$s"); v=${v:-n}
		want=y; [ "$cmd" = disable ] && want=n
		if [ "$v" = "$want" ]; then echo "CONFIG_$s=$v"
		else echo "config: CONFIG_$s stays '$v' because of a dependency (see make menuconfig)" >&2
		fi
	done
	;;
set)
	[ $# -eq 2 ] || die "set NAME VALUE"
	s=$(sym "$1")
	known "$s" || die "unknown option '$1'"
	esc=$(printf '%s' "$2" | sed 's/[\\"]/\\&/g')
	put "$s" "CONFIG_$s=\"$esc\""
	resolve
	echo "CONFIG_$s=\"$(get "$s")\""
	;;
get)
	[ $# -eq 1 ] || die "get NAME"
	get "$(sym "$1")"
	;;
*)
	die "unknown command '$cmd'"
	;;
esac
