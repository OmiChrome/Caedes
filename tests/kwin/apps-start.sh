#!/usr/bin/env bash
# Programs start detached, with the right arguments, folder and token, and nothing of ours leaks. A slow
# systemd does not hold them up, and what can't start says why.
. "$(dirname "$0")/lib.sh"
export OUT=$HOME/out INVOCATION_ID=ours XDG_ACTIVATION_TOKEN=old
apps=$XDG_DATA_DIRS/applications; mkdir -p "$HOME/work dir" "$HOME/bin" "$XDG_CONFIG_HOME"
export PATH=$HOME/bin:$PATH
# The harmless program: writes down how it was started, and stays until the test ends it.
cat >"$HOME/bin/test prog" <<'P'
#!/usr/bin/env -S python3 -IS
import os, sys, time
said = [f"arg <{a}>" for a in sys.argv[1:]]
for n in range(64):
    try: said.append(f"fd {n} {os.readlink(f'/proc/self/fd/{n}')}")
    except OSError: pass
env = lambda name: os.environ.get(name, "")
said += [f"dir {os.getcwd()}", f"token {env('XDG_ACTIVATION_TOKEN')} {env('DESKTOP_STARTUP_ID')}", f"invocation <{env('INVOCATION_ID')}>"]
said += [l.strip().replace("\t", " ") for l in open("/proc/self/status") if l[:6] in ("SigBlk", "SigIgn")]
said += [f"pid {os.getpid()}", f"session {os.getsid(0)}"]
open(env("OUT") + ".part", "w").write("\n".join(said) + "\n"); os.rename(env("OUT") + ".part", env("OUT")); time.sleep(600)
P
chmod +x "$HOME/bin/test prog"; cp "$HOME/bin/test prog" "$HOME/bin/faketerm"
printf '[General]\nTerminalApplication=faketerm --new\n' >"$XDG_CONFIG_HOME/kdeglobals"
printf '#!/no/such/interpreter\n' >"$HOME/bin/broken"; chmod +x "$HOME/bin/broken"
entry() { printf '[Desktop Entry]\nType=Application\nName=%s\n' "$2" >"$apps/org.test.$1.desktop"; cat >>"$apps/org.test.$1.desktop"; }
entry Exam "Prüfung 微信" <<P
Exec="$HOME/bin/test prog" "two words" "say \\\\"hi\\\\"" %U --name=%c \\\\\$HOME 50%% ;
Path=$HOME/work dir
Actions=other;
[Desktop Action other]
Name=Other
Exec="$HOME/bin/test prog" action
P
printf 'Terminal=true\nExec=top "a b"\n' | entry Term "Zebra monitor"
printf 'Exec=broken\n' | entry Broken "Quagga"
printf '#!/bin/sh\nexit 0\n' >"$HOME/bin/top"; chmod +x "$HOME/bin/top"
# A listening socket stands in for systemd, and a `busctl` that never ends for its answer. It notes the time
# while it lives: that shows how long we waited for it, however slowly this machine starts programs.
mkdir -p "$XDG_RUNTIME_DIR/systemd"
python3 -c 'import socket, sys, time; s = socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.listen(20); time.sleep(600)' "$XDG_RUNTIME_DIR/systemd/private" &
printf '#!/bin/sh\necho "$@" >>"%s/bus"\nwhile :; do read -r t _ </proc/uptime; echo "$t" >>"%s/waited"; sleep 0.02; done\n' "$HOME" "$HOME" >"$HOME/bin/busctl"; chmod +x "$HOME/bin/busctl"
wrote() { local i; for i in $(seq 1000); do [ -e "$OUT" ] && return; sleep 0.02; done; fail "the program did not run"; }
has() { grep -Fxq -- "$1" "$OUT" || fail "missing '$1' in: $(cat "$OUT")"; }
find_it() { rm -f "$OUT"; "$bin" show; expect shown 1; key ctrl+u; typed "$1"; expect item "app:org.test.$2.desktop"; }

exec 9</etc/passwd 8>"$HOME/leak"; start serve; exec 9<&- 8>&-
find_it prufung Exam; key return; wrote; expect shown 0
[ "$(grep -c '^arg' "$OUT")" = 6 ] || fail "wrong number of arguments: $(cat "$OUT")"
for a in "two words" 'say "hi"' "--name=Prüfung 微信" '$HOME' "50%" ";"; do has "arg <$a>"; done
has "dir $HOME/work dir"; has "invocation <>"; for n in 0 1 2; do has "fd $n /dev/null"; done
[ "$(grep -c '^fd' "$OUT")" = 3 ] || fail "descriptors leaked: $(cat "$OUT")"
grep -Eq '^token [^ ]+ [^ ]+$' "$OUT" && ! grep -q 'token old' "$OUT" || fail "no token of its own"
has "SigBlk: 0000000000000000"; has "SigIgn: 0000000001001000" # the two that Python itself ignores
app=$(sed -n 's/^pid //p' "$OUT")
[ "$(sed -n 's/^session //p' "$OUT")" != "$(ps -o sid= -p "$pid" | tr -d ' ')" ] || fail "still in our session"
[ "$(ps -o ppid= -p "$app" | tr -d ' ')" != "$pid" ] || fail "still our child"
awk 'NR == 1 {a = $1} {b = $1} END {exit !(NR && b - a < 0.9)}' "$HOME/waited" || fail "waited for systemd: $(sed -n '1p;$p' "$HOME/waited")"
grep -q 'StartTransientUnit ssa(sv)a(sa(sv)) app-caedes-org.test.Exam-[0-9a-f]*.scope fail 3 PIDs au 1 [0-9]* Slice s app.slice' "$HOME/bus" || fail "systemd call: $(cat "$HOME/bus")"

find_it prufung Exam; key ctrl+b down; expect menu Other; key return; wrote; has "arg <action>"
find_it zebra Term; key return; wrote; for a in --new -e top "a b"; do has "arg <$a>"; done; has "dir $HOME"
find_it quagga Broken; key return; expect said "broken could not be started: a program it needs is missing"; expect shown 1
"$bin" hide; "$bin" quit; wait "$pid"
kill -0 "$app" || fail "the program ended with us"
kill "$app" $(jobs -p) 2>/dev/null || true
echo "ok $name"
