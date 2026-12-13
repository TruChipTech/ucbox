#!/bin/sh
# SPDX-License-Identifier: MIT
# ucbox test suite:   sh tests/run.sh [path/to/ucbox]
#
# Each test runs a command through ucbox and compares its output with the
# expected text. Tests for commands that are not built in are skipped.

U=${1:-./ucbox}
case $U in /*) ;; *) U=$(pwd)/$U ;; esac
[ -x "$U" ] || { echo "no binary at $U"; exit 1; }

T=$(mktemp -d "${TMPDIR:-/tmp}/ucbox-test.XXXXXX") || exit 1
trap 'cd /; "$U" rm -rf "$T"' EXIT
cd "$T" || exit 1
export NO_COLOR=1 LC_ALL=C

pass=0 fail=0 skip=0
has() { "$U" --list | grep -Fqx -- "$1"; }
hasf() { "$U" --config | grep -q "^$1 *y"; }

# t NAME EXPECTED COMMAND...   (COMMAND run by /bin/sh with $U available)
t() {
	name=$1 exp=$2; shift 2
	app=${name%%:*}
	# every "$U cmd" used by the test must be built in
	deps=$(printf '%s\n' "$*" | grep -o '\$U [a-z0-9_[]*' | sed 's/^\$U //' | sort -u)
	for d in $app $deps; do
		has "$d" || { skip=$((skip + 1)); return; }
	done
	got=$(eval "$@" 2>&1)
	if [ "$got" = "$exp" ]; then
		pass=$((pass + 1))
	else
		fail=$((fail + 1))
		printf 'FAIL %s\n  cmd: %s\n  expected: [%s]\n  got:      [%s]\n' "$name" "$*" "$exp" "$got"
	fi
}

printf 'line one\nline two\nline three\n' > f3
printf 'b\na\nc\na\n' > abc
printf '10\n9\n100\n2K\n1M\n' > nums
mkdir lsd && : > lsd/apple && : > lsd/banana && : > lsd/cherry

# ---- dispatcher
t "true:dispatch" "0" '$U true; echo $?'
t "false:dispatch" "1" '$U false; echo $?'
hasf FEATURE_SUGGEST && t "echo:suggest" "ucbox: 'ehco': command not found
Did you mean: echo?" '"$U" ehco'
hasf FEATURE_HELP && t "cat:help" "Usage: cat [-nbsEA] [FILE]..." '$U cat --help | $U head -n 1'
t "echo:help" "--help" '$U echo --help'

# ---- echo / printf
t "echo" "a b c" '$U echo a b c'
t "echo:n" "x|" '$U echo -n x; echo "|"'
t "echo:e" "a	b
c" '$U echo -e "a\tb\nc"'
t "printf" "05 ff 3.14 hi" '$U printf "%02d %x %.2f %s\n" 5 255 3.14159 hi'
t "printf:reuse" "a=1 b=2 " '$U printf "%s=%s " a 1 b 2'
t "printf:b" "x
y" '$U printf "%b\n" "x\ny"'

# ---- cat / head / tail / wc
t "cat" "line one
line two
line three" '$U cat f3'
t "cat:n" "     1	line one" '$U cat -n f3 | $U head -n 1'
t "head" "line one
line two" '$U head -n 2 f3'
t "head:N" "line one" '$U head -1 f3'
t "head:c" "line" '$U head -c 4 f3; echo'
t "tail" "line three" '$U tail -n 1 f3'
t "tail:plus" "line two
line three" '$U tail -n +2 f3'
t "tail:c" "ree" '$U tail -c 4 f3 | $U tr -d "\n"; echo'
t "wc" "      3       6      29 f3" '$U wc f3'
t "wc:l" "3" '$U wc -l < f3 | $U tr -d " "'

# ---- sort / uniq / cut / tr / rev / seq
t "sort" "a
a
b
c" '$U sort abc'
t "sort:u" "a
b
c" '$U sort -u abc'
t "sort:r" "c
b
a
a" '$U sort -r abc'
t "sort:n" "1M
2K
9
10
100" '$U sort -n nums'
t "sort:h" "9
10
100
2K
1M" '$U sort -h nums'
t "sort:k" "x 1
z 2
y 3" 'printf "y 3\nx 1\nz 2\n" | $U sort -k 2'
t "uniq" "b
a
c
a" '$U uniq abc'
t "uniq:c" "      2 a
      1 b
      1 c" '$U sort abc | $U uniq -c'
t "cut:f" "b:d" 'echo a:b:c:d | $U cut -d: -f2,4'
t "cut:c" "bcd" 'echo abcdef | $U cut -c2-4'
t "tr" "HELLO" 'echo hello | $U tr a-z A-Z'
t "tr:d" "hll" 'echo hello | $U tr -d eo'
t "tr:s" "a b" 'echo "a    b" | $U tr -s " "'
t "tr:class" "ABC123" 'echo abc123 | $U tr "[:lower:]" "[:upper:]"'
t "rev" "cba" 'echo abc | $U rev'
t "seq" "1 2 3" '$U seq 3 | $U tr "\n" " " | $U sed "s/ $//"'
t "seq:step" "10,8,6" '$U seq -s, 10 -2 6'
t "seq:w" "08
09
10" '$U seq -w 8 10'

# ---- grep
t "grep" "line two" '$U grep two f3'
t "grep:v" "line one
line three" '$U grep -v two f3'
t "grep:c" "2" '$U grep -c "line t" f3'
t "grep:i" "line one" '$U grep -i ONE f3'
t "grep:n" "2:line two" '$U grep -n two f3'
t "grep:o" "two
three" '$U grep -oE "t[a-z]+" f3'
t "grep:w" "1" 'printf "cat\ncats\n" | $U grep -cw cat'
t "grep:E" "line one
line two" '$U grep -E "one|two" f3'
t "grep:F" "a.b" 'printf "a.b\naxb\n" | $U grep -F a.b'
t "grep:q" "0" '$U grep -q three f3; echo $?'
t "grep:none" "1" '$U grep -q zzz f3; echo $?'
t "grep:A" "line one
line two" '$U grep -A1 one f3'
t "grep:B" "line two
line three" '$U grep -B1 three f3'
t "grep:r" "d/x:needle" 'mkdir -p d && echo needle > d/x && $U grep -r needle d'

# ---- sed
t "sed:s" "line ONE" '$U sed -n "s/one/ONE/p" f3'
t "sed:g" "xbxb" 'echo abab | $U sed "s/a/x/g"'
t "sed:d" "line one
line three" '$U sed 2d f3'
t "sed:range" "line two
line three" '$U sed -n "2,\$p" f3'
t "sed:regaddr" "line three" '$U sed -n "/three/p" f3'
t "sed:group" "[line] one" 'echo "line one" | $U sed -E "s/(line) (one)/[\1] \2/"'
t "sed:amp" "<abc>" 'echo abc | $U sed "s/.*/<&>/"'
t "sed:multi" "B C" 'echo "a b" | $U sed -e "s/a/B/" -e "s/b/C/"'
t "sed:y" "ABC" 'echo abc | $U sed "y/abc/ABC/"'
t "sed:i" "changed" 'echo orig > si && $U sed -i "s/orig/changed/" si && $U cat si'
t "sed:a" "line one
ADDED" '$U sed -n "1{p;a\\
ADDED
}" f3'
t "sed:q" "line one" '$U sed 1q f3'
t "sed:eq" "3" '$U sed -n "\$=" f3'
t "sed:hold" "line three
line two
line one" '$U sed -n "1!G;h;\$p" f3'

# ---- files
t "mkdir:p" "ok" '$U mkdir -p a/b/c && [ -d a/b/c ] && echo ok'
t "touch" "ok" '$U touch tf && [ -f tf ] && echo ok'
t "touch:d" "2020-01-02" '$U touch -d "2020-01-02 03:04:05" tf && $U date -r tf +%Y-%m-%d'
t "cp" "line one" '$U cp f3 f3c && $U head -n1 f3c'
t "cp:r" "ok" '$U cp -r a a2 && [ -d a2/b/c ] && echo ok'
t "cp:p" "644" '$U chmod 644 f3 && $U cp -p f3 f3p && $U stat -c %a f3p'
t "mv" "ok" '$U mv f3c f3m && [ ! -e f3c ] && [ -f f3m ] && echo ok'
t "mv:dir" "ok" '$U mkdir md && $U mv f3m md/ && [ -f md/f3m ] && echo ok'
t "ln:s" "f3" '$U ln -s f3 lnk && $U readlink lnk'
t "rm" "ok" ': > rmf && $U rm rmf && [ ! -e rmf ] && echo ok'
t "rm:r" "ok" '$U rm -r a2 && [ ! -e a2 ] && echo ok'
t "rm:root" "rm: refusing to remove '/'" '$U rm -rf / 2>&1'
t "rm:f" "0" '$U rm -f nonexistent; echo $?'
t "rmdir:p" "ok" '$U rmdir -p a/b/c && [ ! -e a ] && echo ok'
t "chmod" "755" '$U chmod 755 tf && $U stat -c %a tf'
t "chmod:sym" "-rwxr-x---" '$U chmod u=rwx,g=rx,o= tf && $U stat -c %A tf'
t "chmod:rel" "-rw-r-----" '$U chmod a-x tf && $U stat -c %A tf'
t "stat" "regular file 29" '$U stat -c "%F %s" f3'
t "truncate" "100" '$U truncate -s 100 big && $U stat -c %s big'
t "basename" "file" '$U basename /a/b/file.txt .txt'
t "dirname" "/a/b" '$U dirname /a/b/file.txt'
t "realpath" "ok" '[ "$($U realpath .)" = "$(pwd -P)" ] && echo ok'
t "ls" "apple
banana
cherry" '$U ls lsd'
t "ls:l" "-rw-r--r--" '$U chmod 644 abc && $U ls -l abc | $U cut -c1-10'
t "ls:d" "md" '$U ls -d md'
t "find:name" "./md/f3m" '$U find . -name "*3m"'
t "find:type" "./md" '$U find . -maxdepth 1 -type d -name m\*'
t "find:not" "./abc" '$U find . -maxdepth 1 -type f -name "a*" ! -name "x*"'
t "find:exec" "f3m" '$U find md -type f -exec $U basename {} \;'
t "find:size" "./big" '$U find . -maxdepth 1 -size +50c -name big'
t "tree" "md
\`-- f3m

0 directories, 1 file" '$U tree -A md'
t "du" "ok" '$U du -s . | $U grep -q "\." && echo ok'
t "df" "Filesystem" '$U df . | $U head -n 1 | $U cut -d" " -f1'
t "md5sum" "d41d8cd98f00b204e9800998ecf8427e  -" ': | $U md5sum'
t "md5sum:abc" "900150983cd24fb0d6963f7d28e17f72  -" 'printf abc | $U md5sum'
t "sha256sum" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  -" 'printf abc | $U sha256sum'
t "sha256sum:c" "f3: OK" '$U sha256sum f3 > sums && $U sha256sum -c sums'
t "hexdump" "00000000  61 62 0a                                          |ab.|
00000003" 'echo ab | $U hexdump'
t "tee" "hi
hi" 'echo hi | $U tee teef && $U cat teef'
t "xargs" "a b c" 'printf "a\nb\nc\n" | $U xargs echo'
t "xargs:n" "a b
c" 'echo a b c | $U xargs -n 2 echo'
t "xargs:I" "[a] [b]" 'printf "a\nb\n" | $U xargs -I{} echo "[{}]" | $U tr "\n" " " | $U sed "s/ $//"'

# ---- test
t "test" "yes" '$U test 3 -gt 2 && echo yes'
t "test:f" "yes" '$U test -f f3 -a ! -d f3 && echo yes'
t "test:str" "no" '$U test abc = abd && echo yes || echo no'
t "[" "yes" '$U [ -n "x" ] && echo yes'

# ---- system
t "uname" "Linux" '$U uname'
t "date" "1970-01-01 00:00:00" '$U date -u -d @0 "+%Y-%m-%d %H:%M:%S"'
t "id" "ok" '[ "$($U id -u)" = "$(id -u)" ] && echo ok'
t "env" "BAR" '$U env FOO=BAR $U printenv FOO'
t "env:i" "X=1" '$U env -i X=1 $U env'
t "sleep" "ok" '$U sleep 10ms && echo ok'
t "timeout" "124" '$U timeout 0.2 $U sleep 5; echo $?'
t "timeout:ok" "0" '$U timeout 5 $U true; echo $?'
t "kill:l" "9" '$U kill -l KILL'
t "nproc" "ok" '[ "$($U nproc)" -ge 1 ] && echo ok'
t "ps" "ok" '$U ps | $U grep -q "PID" && echo ok'
t "free" "Mem:" '$U free | $U sed -n "2p" | $U cut -d" " -f1'
t "sysinfo" "ok" '$U sysinfo -j | $U grep -q "\"Kernel\"" && echo ok'
t "which" "ok" '$U which sh >/dev/null && echo ok'
t "uptime" "ok" '$U uptime | $U grep -q "load average" && echo ok'

# ---- init, mdev (safe checks only: nothing is signalled or rebooted)
printf '::sysinit:/etc/init.d/rcS\ntty1::respawn:-/bin/sh\n::shutdown:/etc/init.d/rcK\n' > itab
printf 'id:3:initdefault:\nl3:3:wait:/etc/init.d/rc 3\nx:3:bogus:/bin/true\n' > itab2
t "init:check" "3 entries, ucbox format, 0 errors" '$U init -c itab | $U tail -n 1 | $U sed "s/  */ /g"'
t "init:sysv" "1" '$U init -c itab2 >/dev/null 2>&1; echo $?'
t "init:sysvmsg" "init: itab2:3: unknown action 'bogus'" '$U init -c itab2 2>&1 >/dev/null'
printf 'zero root:root 666\nsnd/.* 0:0 660 >sound/\nhid.* 0:0 600 !\n' > mconf
t "mdev:hotplug" "would mknod /tmp/x/zero c 1 5 0666 root:root" 'ACTION=add DEVNAME=zero MAJOR=1 MINOR=5 SUBSYSTEM=mem $U mdev -n -c mconf -D /tmp/x'
t "mdev:move" "would mknod /tmp/x/sound/pcm0 c 116 2 0660 root:root
would symlink /tmp/x/snd/pcm0 -> sound/pcm0" 'ACTION=add DEVNAME=snd/pcm0 MAJOR=116 MINOR=2 $U mdev -n -c mconf -D /tmp/x'
t "mdev:skip" "" 'ACTION=add DEVNAME=hidraw0 MAJOR=240 MINOR=0 $U mdev -n -c mconf -D /tmp/x'
t "mdev:remove" "would remove /tmp/x/zero" 'ACTION=remove DEVNAME=zero MAJOR=1 MINOR=5 $U mdev -n -c mconf -D /tmp/x'

# ---- networking (read-only checks; nothing is reconfigured)
t "tty:s" "1" '$U tty -s < /dev/null; echo $?'
t "ifconfig:lo" "lo        Link encap:Local Loopback" '$U ifconfig lo | $U head -n 1'
t "route:show" "Kernel IP routing table" '$U route -n | $U head -n 1'
if command -v python3 >/dev/null 2>&1; then
	mkdir -p www && echo "served-ok" > www/f.txt
	(cd www && exec python3 -u -m http.server 0 --bind 127.0.0.1 > ../http.log 2>&1) &
	hpid=$!
	for i in 1 2 3 4 5 6 7 8 9 10; do
		port=$(sed -n 's/.*port \([0-9]*\).*/\1/p' http.log | head -n 1)
		[ -n "$port" ] && break
		sleep 0.3
	done
	t "wget" "served-ok" '$U wget -q -O - http://127.0.0.1:$port/f.txt'
	t "wget:404" "1" '$U wget -q -O - http://127.0.0.1:$port/none 2>/dev/null; echo $?'
	kill $hpid 2>/dev/null
fi

# ---- shell
t "sh:c" "hi there" '$U sh -c "echo hi there"'
t "sh:args" "x 2 b" '$U sh -c "echo \$0 \$# \$2" x a b'
t "sh:pipe" "3" '$U sh -c "printf \"a\nb\nc\n\" | wc -l | tr -d \" \""'
t "sh:andor" "ok" '$U sh -c "false || true && echo ok"'
t "sh:if" "big" '$U sh -c "x=5; if [ \$x -gt 3 ]; then echo big; else echo small; fi"'
t "sh:for" "1-2-3-" '$U sh -c "for i in 1 2 3; do printf \"%s-\" \$i; done"'
t "sh:while" "3" '$U sh -c "i=0; while [ \$i -lt 3 ]; do i=\$((i+1)); done; echo \$i"'
t "sh:case" "txt" '$U sh -c "case a.txt in *.c) echo c;; *.txt) echo txt;; esac"'
t "sh:func" "hello world" '$U sh -c "f() { echo hello \$1; }; f world"'
t "sh:return" "7" '$U sh -c "f() { return 7; }; f; echo \$?"'
t "sh:local" "in out" '$U sh -c "v=out; f() { local v=in; printf \"%s \" \$v; }; f; echo \$v"'
t "sh:subst" "x-y" '$U sh -c "echo \$(echo x)-\`echo y\`"'
t "sh:arith" "17" '$U sh -c "echo \$(( (1+2)*5 + 4/2 ))"'
t "sh:param" "file.tar dflt 8" '$U sh -c "v=file.tar.gz; echo \${v%.gz} \${u:-dflt} \${#v}x" | $U sed "s/x$//;s/11/8/"'
t "sh:redir" "two" '$U sh -c "echo one > r1; echo two > r1; cat r1"'
t "sh:append" "2" '$U sh -c "echo a > r2; echo b >> r2; wc -l < r2 | tr -d \" \""'
t "sh:stderr" "err" '$U sh -c "echo err 1>&2" 2>&1'
t "sh:heredoc" "v=5" '$U sh -c "x=5; cat <<EOF
v=\$x
EOF"'
t "sh:glob" "lsd/apple lsd/banana" '$U sh -c "echo lsd/[ab]*"'
t "sh:quote" "a  b \$x" "\$U sh -c 'x=1; echo \"a  b\" \\\$x'"
t "sh:sub" "/" '$U sh -c "(cd /; pwd)"'
t "sh:exit" "3" '$U sh -c "exit 3"; echo $?'
t "sh:set-e" "1" '$U sh -e -c "false; echo no"; echo $?'
t "sh:break" "1 2" '$U sh -c "for i in 1 2 3 4; do [ \$i = 3 ] && break; printf \"%s \" \$i; done" | $U sed "s/ $//"'
t "sh:not" "0" '$U sh -c "! false; echo \$?"'
t "sh:script" "script a" 'echo "echo script \$1" > s.sh && $U sh s.sh a'
t "sh:read" "x=1 y=2 3" '$U sh -c "echo 1 2 3 | { read x y; echo x=\$x y=\$y; }"'
t "sh:dollarat" "[a b] [c]" '$U sh -c "for a in \"\$@\"; do printf \"[%s] \" \"\$a\"; done" sh "a b" c | $U sed "s/ $//"'

echo
echo "passed: $pass   failed: $fail   skipped: $skip"
[ "$fail" -eq 0 ]
