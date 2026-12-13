#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Boot the ucbox initramfs in QEMU and test it over the serial console.

    python3 tests/qemu_test.py KERNEL INITRD        (or: make qemu-test KERNEL=...)

Checks: login as root without a password, DHCP address/route/DNS from
QEMU user networking, ping, HTTP download from a temporary server on the
host, passwd + login with a password, and a clean poweroff.

Environment: QEMU (default qemu-system-x86_64), QEMU_NET, QEMU_ARGS,
CONSOLE (default ttyS0), BOOT_TIMEOUT (default 240 s).
"""
import os, pty, re, secrets, select, shlex, socket, subprocess, sys, tempfile, threading, time
import http.server, functools

if len(sys.argv) != 3:
    sys.exit(__doc__)
kernel, initrd = sys.argv[1], sys.argv[2]
qemu = os.environ.get("QEMU", "qemu-system-x86_64")
net = os.environ.get("QEMU_NET", "-netdev user,id=net0 -device virtio-net-pci,netdev=net0")
extra = os.environ.get("QEMU_ARGS", "")
console = os.environ.get("CONSOLE", "ttyS0")
boot_timeout = int(os.environ.get("BOOT_TIMEOUT", "240"))

# ---------------------------------------------------------------- host web server
www = tempfile.mkdtemp(prefix="ucbox-qemu-www.")
token = secrets.token_hex(8)
with open(os.path.join(www, "token.txt"), "w") as f:
    f.write(token + "\n")
handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=www)
http.server.SimpleHTTPRequestHandler.log_message = lambda *a: None
srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()

# ---------------------------------------------------------------- qemu on a pty
cmd = [qemu, "-m", "256", "-nographic", "-no-reboot"] + shlex.split(net) + shlex.split(extra) + [
    "-kernel", kernel, "-initrd", initrd,
    "-append", f"console={console} rdinit=/sbin/init panic=-1 quiet"]
print("+", " ".join(shlex.quote(c) for c in cmd), flush=True)
pid, fd = pty.fork()
if pid == 0:
    os.execvp(cmd[0], cmd)

log = open(os.path.join(tempfile.gettempdir(), "ucbox-qemu-test.log"), "wb")
buf = b""

def expect(pattern, timeout):
    """wait until pattern (regex) appears after the read position; return text before it"""
    global buf
    rx = re.compile(pattern.encode())
    end = time.time() + timeout
    while True:
        m = rx.search(buf)
        if m:
            text = buf[:m.end()]
            buf = buf[m.end():]
            return text.decode(errors="replace")
        left = end - time.time()
        if left <= 0:
            return None
        r, _, _ = select.select([fd], [], [], min(left, 0.5))
        if r:
            try:
                data = os.read(fd, 65536)
            except OSError:
                return None
            log.write(data); log.flush()
            buf += data

def send(s):
    os.write(fd, s.encode())

def run(command, timeout=60):
    """run a shell command in the guest, return (status, output)"""
    send(f"echo ==B''EGIN==; {command}; echo ==E''ND $?==\r")
    if expect(r"==BEGIN==\r*\n", timeout) is None:
        return None, ""
    out = expect(r"==END (\d+)==", timeout)
    if out is None:
        return None, ""
    st = int(re.search(r"==END (\d+)==", out).group(1))
    body = re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", out[:out.rfind("==END")]).replace("\r", "")
    expect(r"qt# ", 10)
    return st, body

results = []
def check(name, ok, detail=""):
    results.append((name, ok))
    print(f"{'PASS' if ok else 'FAIL'}  {name}" + (f"   [{detail.strip()[:200]}]" if not ok and detail else ""), flush=True)
    return ok

def login(user, password=None):
    if expect(r"login: ", 60) is None:
        return False
    send(user + "\r")
    if password is not None:
        if expect(r"Password: ", 20) is None:
            return False
        send(password + "\r")
    if expect(r"# ", 30) is None:
        return False
    send("PS1='qt# '\r")
    return expect(r"qt# ", 20) is not None

try:
    t0 = time.time()
    out = expect(r"login: ", boot_timeout)
    check("boots to a login prompt", out is not None, "no login prompt (see the log)")
    if out is None:
        raise SystemExit
    print(f"      (boot took {time.time() - t0:.0f} s)")
    send("root\r")
    out = expect(r"# |Password: ", 30)
    check("root logs in without a password", out is not None and "Password" not in out, out or "")
    send("PS1='qt# '\r")
    expect(r"qt# ", 20)

    st, out = run("id -un; tty")
    check("shell runs as root on the console", st == 0 and out.startswith("root"), out)

    # DHCP may still be finishing in the background on a slow emulated CPU
    for _ in range(20):
        st, out = run("ifconfig eth0")
        if "10.0.2.15" in out:
            break
        time.sleep(1)
    check("udhcpc: eth0 got 10.0.2.15", "inet addr:10.0.2.15" in out, out)
    st, out = run("route -n")
    check("default route via 10.0.2.2", re.search(r"0\.0\.0\.0\s+10\.0\.2\.2\s+0\.0\.0\.0\s+UG", out) is not None, out)
    st, out = run("cat /etc/resolv.conf")
    check("DNS server 10.0.2.3 in resolv.conf", "nameserver 10.0.2.3" in out, out)
    st, out = run("ps | grep -v grep | grep -c udhcpc")
    check("udhcpc keeps running to renew", st == 0 and out.strip() not in ("", "0"), out)
    st, out = run("ping -c 2 -i 0.5 10.0.2.2", 30)
    check("ping 10.0.2.2", st == 0 and "2 received" in out, out)
    st, out = run(f"wget -O /tmp/token.txt http://10.0.2.2:{port}/token.txt && cat /tmp/token.txt", 60)
    check("wget from the host over TCP", st == 0 and token in out, out)

    # password: set, then log in again with wrong and right password
    send("passwd root\r")
    ok = expect(r"New password: ", 20) is not None
    send("ucbox-test-pw\r")
    ok = ok and expect(r"Retype password: ", 20) is not None
    send("ucbox-test-pw\r")
    ok = ok and expect(r"password for root changed", 20) is not None
    check("passwd sets a password", ok)
    expect(r"qt# ", 10)
    send("exit\r")
    ok = expect(r"login: ", 60) is not None
    send("root\r")
    ok = ok and expect(r"Password: ", 20) is not None
    send("wrong-password\r")
    check("wrong password is rejected", ok and expect(r"Login incorrect", 30) is not None)
    check("correct password logs in", login("root", "ucbox-test-pw"))

    send("poweroff\r")
    out = expect(r"reboot: Power down|Power down", 90)
    check("poweroff shuts down cleanly", out is not None and "going down" in out, out or "")
finally:
    try:
        for _ in range(50):
            if os.waitpid(pid, os.WNOHANG)[0]:
                break
            time.sleep(0.1)
        else:
            os.kill(pid, 9)
    except ChildProcessError:
        pass
    srv.shutdown()

passed = sum(1 for _, ok in results if ok)
print(f"\nqemu-test: {passed} of {len(results)} checks passed (console log: {log.name})")
sys.exit(0 if results and passed == len(results) else 1)
