# SPDX-License-Identifier: MIT
# minikconf.awk - small Kconfig resolver, used when no Kconfig frontend is
# installed, so "make" works on any machine with awk.
#
#   awk -v base=BASE -f scripts/minikconf.awk BASE Config.in applets/Config.in
#
# Prints a .config: Kconfig defaults, overridden by the assignments in BASE
# (a defconfig or an older .config). It understands what ucbox's Kconfig
# files use: bool and string symbols, menus, choices, "default X [if E]",
# "depends on E" and "select S", where E is SYM, !SYM or E && E.

function ev(e,   n, i, t, a) {
	if (e == "") return 1
	n = split(e, a, /[ \t]*&&[ \t]*/)
	for (i = 1; i <= n; i++) {
		t = a[i]; gsub(/[ \t()]/, "", t)
		if (substr(t, 1, 1) == "!") { if (val[substr(t, 2)] == "y") return 0 }
		else if (val[t] != "y") return 0
	}
	return 1
}

function unquote(v) {
	if (v ~ /^".*"$/) v = substr(v, 2, length(v) - 2)
	return v
}

# ---------------------------------------------------------------- BASE
FILENAME == base {
	if (match($0, /^CONFIG_[A-Za-z0-9_]+=/)) {
		s = substr($0, 8, RLENGTH - 8)
		over[s] = unquote(substr($0, RLENGTH + 1))
	} else if (match($0, /^# CONFIG_[A-Za-z0-9_]+ is not set/)) {
		s = $2; sub(/^CONFIG_/, "", s); over[s] = "n"
	}
	next
}

# ---------------------------------------------------------------- Kconfig
/^[^ \t]/        { inhelp = 0 }
inhelp           { next }
/^menu "/        { t = $0; sub(/^menu "/, "", t); sub(/".*$/, "", t); order[++n] = "#" t; next }
/^choice/        { inch = ++nc; cur = ""; next }
/^endchoice/     { inch = 0; cur = ""; next }
/^config /       { cur = $2; order[++n] = cur; type[cur] = "bool"
                   if (inch) { chof[cur] = inch; mem[inch, ++nm[inch]] = cur }
                   next }
/^[ \t]+help/    { inhelp = 1; next }
/^[ \t]+string/  { if (cur != "") type[cur] = "string"; next }
/^[ \t]+default[ \t]/ {
	v = $0; sub(/^[ \t]+default[ \t]+/, "", v); c = ""
	if (match(v, /[ \t]+if[ \t]+/)) { c = substr(v, RSTART + RLENGTH); v = substr(v, 1, RSTART - 1) }
	v = unquote(v)
	if (cur != "") { dv[cur, ++nd[cur]] = v; dc[cur, nd[cur]] = c }
	else if (inch) { cv[inch, ++ncd[inch]] = v; cc[inch, ncd[inch]] = c }
	next
}
/^[ \t]+depends on/ { d = $0; sub(/^[ \t]+depends on[ \t]+/, "", d); if (cur != "") dep[cur] = d; next }
/^[ \t]+select[ \t]/ { if (cur != "") { sf[++ns] = cur; st[ns] = $2 }; next }

END {
	for (pass = 1; pass <= 3; pass++) {
		for (i = 1; i <= n; i++) {
			s = order[i]
			if (s ~ /^#/ || (s in chof)) continue
			def = type[s] == "bool" ? "n" : ""
			if (!ev(dep[s])) { val[s] = def; continue }
			if (s in over) { val[s] = over[s]; continue }
			val[s] = def
			for (k = 1; k <= nd[s]; k++) if (ev(dc[s, k])) { val[s] = dv[s, k]; break }
		}
		for (c = 1; c <= nc; c++) {
			ch = ""
			for (k = 1; k <= nm[c]; k++) { m = mem[c, k]; if (over[m] == "y" && ev(dep[m])) ch = m }
			if (ch == "") for (k = 1; k <= ncd[c]; k++) if (ev(cc[c, k]) && ev(dep[cv[c, k]])) { ch = cv[c, k]; break }
			if (ch == "") for (k = 1; k <= nm[c]; k++) if (ev(dep[mem[c, k]])) { ch = mem[c, k]; break }
			for (k = 1; k <= nm[c]; k++) val[mem[c, k]] = mem[c, k] == ch ? "y" : "n"
		}
		for (k = 1; k <= ns; k++) if (val[sf[k]] == "y") val[st[k]] = "y"
	}
	print "#\n# Automatically generated file; DO NOT EDIT.\n# ucbox Configuration\n#"
	for (i = 1; i <= n; i++) {
		s = order[i]
		if (s ~ /^#/) { printf "\n#\n# %s\n#\n", substr(s, 2); continue }
		if (!ev(dep[s])) continue
		if (type[s] == "string") printf "CONFIG_%s=\"%s\"\n", s, val[s]
		else if (val[s] == "y") printf "CONFIG_%s=y\n", s
		else printf "# CONFIG_%s is not set\n", s
	}
}
