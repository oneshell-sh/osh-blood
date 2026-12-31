#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
  echo "usage: $0 <osh-blood-bin> [label-prefix]" >&2
  exit 2
fi

BIN="$1"
LABEL_PREFIX="${2:-osh-blood}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

assert_eq() {
  local label="$1"
  local got="$2"
  local want="$3"
  if [ "$got" != "$want" ]; then
    echo "SMOKE FAIL [$label]: got='$got' want='$want'" >&2
    exit 1
  fi
}

assert_eq "posix_arith" "$("$BIN" sh -c 's=0; for i in 1 2 3 4 5; do s=$((s+i)); done; echo "$s"')" "15"
assert_eq "indexed_array" "$("$BIN" bash -c 'a=(one two three); echo "${a[1]}|${#a[@]}|${a[@]}"')" "two|3|one two three"
assert_eq "assoc_array" "$("$BIN" bash -c 'declare -A m; m[k]=val; m[k]+=2; echo "${m[k]}|${!m[@]}"')" "val2|k"
assert_eq "regex_rematch" "$("$BIN" bash -c '[[ foo123 =~ ^([a-z]+)([0-9]+)$ ]] && echo "${BASH_REMATCH[0]}|${BASH_REMATCH[1]}|${BASH_REMATCH[2]}"')" "foo123|foo|123"
assert_eq "arith_for" "$("$BIN" bash -c 's=0; for ((i=1; i<=10; i++)); do ((s+=i)); done; echo "$s"')" "55"
assert_eq "brace_expand" "$("$BIN" bash -c 'echo {01..04} a{b,c}d')" "01 02 03 04 abd acd"
assert_eq "read_herestring" "$(timeout 5 "$BIN" bash -c 'read -d : x <<< "hello:world"; echo "$x"')" "hello"
assert_eq "read_array" "$(timeout 5 "$BIN" bash -c 'read -a arr <<< "a b c"; echo "${arr[1]}|${#arr[@]}"')" "b|3"
assert_eq "param_ops" "$("$BIN" bash -c 'v=hello_world; echo "${v/l/L}|${v//l/L}|${v^}|${v^^}|${v:6:5}"')" "heLlo_world|heLLo_worLd|Hello_world|HELLO_WORLD|world"
assert_eq "printf_v" "$("$BIN" bash -c 'printf -v out "%s=%d" age 42; echo "$out"')" "age=42"
assert_eq "pipestatus" "$("$BIN" bash -c 'false | true; echo "${PIPESTATUS[0]}|${PIPESTATUS[1]}"')" "1|0"
assert_eq "zsh_param_flags" "$("$BIN" zsh -fc 'foo=hello; print -r -- "${(U)foo}|${(L)foo}|${(C)foo}"')" "HELLO|hello|Hello"
assert_eq "zsh_options" "$("$BIN" zsh -fc 'setopt extendedglob; [[ foo123 = (#b)([a-z]##)([0-9]##) ]] && print -r -- "${match[1]}:${match[2]}"')" "foo:123"

# Fast builtins, Zsh modules, and vi-mode ZLE coverage smoke
MOD_TMP="$(mktemp -d "${TMPDIR:-/tmp}/osh-mod-smoke.XXXXXX")"
assert_eq "zsh_mod_datetime" "$("$BIN" zsh -fc 'zmodload zsh/datetime; strftime -r "%Y-%m-%d" "2026-01-02" >/dev/null; strftime "%Y" 0')" "1970"
assert_eq "zsh_mod_mathfunc" "$("$BIN" zsh -fc 'zmodload zsh/mathfunc; print -r -- $(( int(sqrt(9.0)) + abs(-2) ))')" "5"
assert_eq "zsh_mod_parameter" "$("$BIN" zsh -fc 'zmodload zsh/parameter; print -r -- "${+options}|${+commands}|${+functions}|${+aliases}"')" "1|1|1|1"
assert_eq "zsh_mod_zutil" "$("$BIN" zsh -fc 'zmodload zsh/zutil; zformat -f out "k=%s" "s:ok"; zstyle ":smoke:*" key val; zstyle -s ":smoke:*" key got; print -r -- "$out|$got"')" "k=ok|val"
assert_eq "zsh_mod_regex" "$("$BIN" zsh -fc 'zmodload zsh/regex; [[ abc123 =~ "^[a-z]+([0-9]+)$" ]] && print -r -- "${match[1]}"')" "123"
assert_eq "zsh_mod_files_sys_stat" "$("$BIN" zsh -fc "zmodload zsh/files zsh/system zsh/stat zsh/mapfile; d='$MOD_TMP'; zf_mkdir -p \"\$d/sub\"; sysopen -w -c -t -u fd \"\$d/f.txt\"; print -u \$fd hi; exec {fd}<&-; zf_mv \"\$d/f.txt\" \"\$d/sub/g.txt\"; zstat -H s \"\$d/sub/g.txt\"; print -r -- \"\${s[size]}|\${mapfile[\$d/sub/g.txt]:0:2}\"; zf_rm -r \"\$d/sub\"")" "3|hi"
assert_eq "zsh_builtins_core" "$("$BIN" zsh -fc 'd=/tmp; pushd -n "$d" >/dev/null; dirs -p >/dev/null; popd -n >/dev/null; umask >/dev/null; ulimit -n >/dev/null; times >/dev/null; hash -r; whence -w print >/dev/null; which print >/dev/null; typeset -i n=3; typeset -l lo=AB; typeset -u up=cd; typeset -r ro=7; repeat 2 n+=1; print -r -- "$n|$lo|$up|$ro"')" "5|ab|CD|7"
assert_eq "zsh_emulate_bindkey" "$("$BIN" zsh -fc 'emulate -L sh; x=1; emulate zsh; bindkey -l >/dev/null; print -r -- "$x"')" "1"
assert_eq "zsh_getopts_printf" "$("$BIN" zsh -fc 'set -- -a ok; getopts "a:" opt; printf "%s|%q|%x" "$OPTARG" "a b" 15')" "ok|a\\ b|f"
assert_eq "bash_builtins_comp" "$("$BIN" bash -c 'declare -i n=2; declare -l lo=XY; declare -u up=zw; declare -n ref=up; complete -W "alpha beta" mycmd; compgen -W "alpha beta" al >/dev/null; hash -r; type echo >/dev/null; command -v echo >/dev/null; builtin echo ok >/dev/null; getopts "x:" opt -x 9; echo "$n|$lo|$ref|$OPTARG"')" "2|xy|ZW|9"
assert_eq "bash_coproc" "$("$BIN" bash -c 'coproc cat; echo hi >&"${COPROC[1]}"; exec {COPROC[1]}>&-; read -r line <&"${COPROC[0]}"; echo "$line"')" "hi"
rm -rf "$MOD_TMP"

python3 - "$BIN" <<'PY_VI'
import fcntl, os, pty, select, shutil, subprocess, sys, tempfile, termios, time
bin_path = sys.argv[1]
d = tempfile.mkdtemp(prefix="osh_vi_smoke_")
sym = os.path.join(d, "osh")
os.symlink(bin_path, sym)
m, s = pty.openpty()
p = None
try:
    p = subprocess.Popen(
        [sym, "zsh", "-fi"],
        stdin=s, stdout=s, stderr=s,
        env=dict(os.environ, HOME=d, ZDOTDIR=d, TERM="xterm-256color"),
        close_fds=True,
        preexec_fn=lambda: (os.setsid(), fcntl.ioctl(s, termios.TIOCSCTTY, 0)),
    )
    os.close(s)
    s = -1
    time.sleep(0.2)
    os.write(m, b"bindkey -v\r")
    time.sleep(0.1)
    # Enter line, switch to vi normal, exercise 0/w/b/$/dw/u/yy/p motions & registers, then run.
    os.write(m, b"echo one two\x1b0wdwuyy$p\x1b\r")
    time.sleep(0.15)
    os.write(m, b'echo VI"_"DONE\r')
    buf = bytearray()
    dl = time.monotonic() + 4.0
    while b"VI_DONE" not in buf and time.monotonic() < dl:
        r, _, _ = select.select([m], [], [], 0.1)
        if r:
            buf.extend(os.read(m, 4096))
    assert b"VI_DONE" in buf, f"vi smoke missing marker: {bytes(buf)!r}"
    os.write(m, b"exit 0\r")
    p.wait(timeout=3.0)
finally:
    if s >= 0:
        os.close(s)
    os.close(m)
    if p is not None and p.poll() is None:
        p.kill()
        p.wait(timeout=2.0)
    shutil.rmtree(d, ignore_errors=True)
PY_VI

case "$("$BIN" --version)" in *osh-blood*) ;; *) echo "SMOKE FAIL [cli_version]" >&2; exit 1 ;; esac
case "$("$BIN" version)" in *osh-blood*) ;; *) echo "SMOKE FAIL [multicall_version]" >&2; exit 1 ;; esac
case "$("$BIN" sh --version)" in *osh-blood*) ;; *) echo "SMOKE FAIL [sh_version]" >&2; exit 1 ;; esac
"$BIN" help >/dev/null
"$BIN" shims-dir >/dev/null
"$BIN" cache status >/dev/null
"$BIN" doctor >/dev/null
"$BIN" login-shell status >/dev/null

python3 - "$BIN" <<'PY'
import json
import os
import subprocess
import sys
import tempfile
import time

bin_path = sys.argv[1]

def run_raw(*args, stdin=None):
    return subprocess.run([bin_path, *args], input=stdin, text=True, capture_output=True, timeout=15)

def mcp_call(cli_args, requests):
    # Send one-by-one when sequential ordering matters; return responses ordered by request order (matched by id).
    payload = "\n".join(r if isinstance(r, str) else json.dumps(r) for r in requests) + "\n"
    p = run_raw("mcp", *cli_args, stdin=payload)
    assert p.returncode == 0, f"mcp rc={p.returncode} stderr={p.stderr!r}"
    return [json.loads(line) for line in p.stdout.splitlines() if line.strip()]

def mcp_session(cli_args, requests):
    import select
    proc = subprocess.Popen(
        [bin_path, "mcp", *cli_args],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=0,
    )
    buf = b""
    out = []
    try:
        for req in requests:
            raw = (req if isinstance(req, str) else json.dumps(req)) + "\n"
            proc.stdin.write(raw.encode("utf-8"))
            proc.stdin.flush()
            if isinstance(req, dict) and "id" not in req:
                continue
            dl = time.monotonic() + 10.0
            got = None
            while time.monotonic() < dl:
                if b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    if line.strip():
                        got = json.loads(line.decode("utf-8"))
                        break
                    continue
                r, _, _ = select.select([proc.stdout.fileno()], [], [], max(0.05, dl - time.monotonic()))
                if not r:
                    continue
                chunk = os.read(proc.stdout.fileno(), 65536)
                if not chunk:
                    raise AssertionError(f"EOF waiting for response to {req!r}")
                buf += chunk
            assert got is not None, f"timeout waiting for {req!r}"
            out.append(got)
        proc.stdin.close()
        assert proc.wait(timeout=5) == 0, proc.stderr.read().decode("utf-8", "replace")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    return out

def tool(req_id, name, arguments=None):
    params = {"name": name}
    if arguments is not None:
        params["arguments"] = arguments
    return {"jsonrpc": "2.0", "id": req_id, "method": "tools/call", "params": params}

def sc_of(resp):
    res = resp["result"]
    sc = res["structuredContent"]
    assert json.loads(res["content"][0]["text"]) == sc
    for banned in ("schema", "engine", "id", "op"):
        assert banned not in sc, (banned, sc)
    return sc, res.get("isError", False)

# 0. CLI surface: help only lists mcp, removed host commands exit 2 (via `osh` multicall), --dialect rejected
help_out = run_raw("help").stdout
assert "mcp [opts]" in help_out
with tempfile.TemporaryDirectory() as sym_td:
    osh_sym = os.path.join(sym_td, "osh")
    os.symlink(os.path.realpath(bin_path), osh_sym)
    for removed in ("inspect", "exec", "agent"):
        assert f"  {removed} " not in help_out, (removed, help_out)
        pr = subprocess.run([osh_sym, removed, "--help"], text=True, capture_output=True, timeout=10)
        assert pr.returncode == 2, (removed, pr.returncode, pr.stderr)
        assert "unknown applet" in pr.stderr, (removed, pr.stderr)

assert run_raw("mcp", "--help").returncode == 0
assert "osh mcp" in run_raw("mcp", "--help").stdout
assert run_raw("mcp", "bash", "--help").returncode == 0
for bad_args in (
    ("mcp", "--dialect", "bash"),
    ("mcp", "--dialect=zsh"),
    ("mcp", "fish"),
    ("mcp", "bash", "zsh"),
    ("mcp", "-c", "echo"),
    ("mcp", "--file", "/dev/null"),
    ("mcp", "--max-output=-1"),
    ("mcp", "--max-job-output=-1"),
    ("mcp", "--timeout-ms=-1"),
    ("mcp", "--truncate=bogus"),
    ("mcp", "--env=NOEQ"),
):
    pb = run_raw(*bad_args)
    assert pb.returncode == 2, (bad_args, pb.returncode, pb.stderr)
    if "--dialect" in " ".join(bad_args):
        assert "--dialect is removed; pass 'shell' per MCP tool call or optionally as 'osh mcp <shell> ...'" in pb.stderr, pb.stderr

# 1. tools/list + multi-shell isolation + lazy snapshots + single & full reset
with tempfile.TemporaryDirectory() as td:
    allowed = os.path.join(td, "ws")
    outside = os.path.join(td, "ws2")
    os.makedirs(allowed)
    os.makedirs(outside)
    escape_link = os.path.join(allowed, "escape")
    os.symlink(outside, escape_link)

    reqs = [
        {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "smoke", "version": "0.1"}}},
        {"jsonrpc": "2.0", "id": 2, "method": "tools/list"},
        # Uninitialized slot snapshots returns [] cleanly without initializing
        tool(3, "snapshots", {"shell": "zsh"}),
        tool(4, "snapshots", {"shell": "dash"}),
        # Inspect across shells
        tool(5, "inspect", {"command": "X=1 echo hi $(ls /tmp) 2>&-"}),
        tool(6, "inspect", {"command": "zmodload zsh/net/tcp", "shell": "zsh"}),
        # Exec & isolate all 4 shells
        tool(7, "exec", {"command": "export V=bash_val; echo $V"}),
        tool(8, "exec", {"command": "export V=zsh_val; print -r -- ${(U)V}", "shell": "zsh"}),
        tool(9, "exec", {"command": "export V=sh_val; echo $V", "shell": "sh"}),
        tool(10, "exec", {"command": "export V=dash_val; echo $V", "shell": "dash"}),
        # Verify isolation after switching back
        tool(11, "exec", {"command": "echo $V", "shell": "bash"}),
        tool(12, "exec", {"command": "echo $V", "shell": "zsh"}),
        tool(13, "exec", {"command": "echo $V", "shell": "sh"}),
        tool(14, "exec", {"command": "echo $V", "shell": "dash"}),
        # Snapshot isolation & sorted order
        tool(15, "snapshot", {"name": "b_snap", "shell": "bash"}),
        tool(16, "snapshot", {"name": "a_snap", "shell": "bash"}),
        tool(17, "snapshot", {"name": "z_snap", "shell": "zsh"}),
        tool(18, "snapshots", {"shell": "bash"}),
        tool(19, "snapshots", {"shell": "zsh"}),
        tool(20, "exec", {"command": "export V=bash_mut; cd /", "shell": "bash"}),
        tool(21, "restore", {"name": "a_snap", "shell": "bash"}),
        tool(22, "exec", {"command": "echo $V:$PWD", "shell": "bash"}),
        # State with include_env
        tool(23, "state", {"shell": "zsh", "include_env": True}),
        # Single-shell reset resets ONLY zsh
        tool(24, "reset", {"shell": "zsh"}),
        tool(25, "exec", {"command": "echo ${V:-unset}", "shell": "zsh"}),
        tool(26, "snapshots", {"shell": "zsh"}),
        tool(27, "exec", {"command": "echo $V", "shell": "bash"}),
        # Full reset resets all shells
        tool(28, "reset", {}),
        tool(29, "exec", {"command": "echo ${V:-unset}", "shell": "bash"}),
        tool(30, "snapshots", {"shell": "bash"}),
        tool(31, "exec", {"command": "echo ${V:-unset}", "shell": "sh"}),
        tool(32, "exec", {"command": "echo ${V:-unset}", "shell": "dash"}),
        # Per-turn cwd/env + stdin + exit_requested + truncation + timeout
        tool(33, "exec", {"command": "printf '%s|%s|' \"$TK\" \"$PWD\"; cat", "cwd": "/", "env": {"TK": "tv"}, "stdin": "in"}),
        tool(34, "exec", {"command": "exit 42"}),
        tool(35, "exec", {"command": "printf '0123456789'", "max_output": 5, "truncate": "head"}),
        tool(36, "exec", {"command": "printf '0123456789'", "max_output": 5, "truncate": "tail"}),
        tool(37, "exec", {"command": "printf '" + ("A" * 60) + ("Z" * 60) + "'", "max_output": 60, "truncate": "middle"}),
        tool(47, "exec", {"command": "printf '" + ("A" * 60) + ("Z" * 60) + "'", "max_output": 60}),
        tool(38, "exec", {"command": "while :; do :; done", "timeout_ms": 150}),
        # Runtime error cases
        tool(39, "restore", {"name": "missing", "shell": "bash"}),
        tool(40, "exec", {"command": "echo x", "cwd": os.path.join(td, "no_such_dir")}),
        # Policy + allow-write-dir + symlink/dotdot
        tool(41, "exec", {"command": f"echo ok >'{allowed}/ok.txt'"}),
        tool(42, "exec", {"command": f"echo no >'{outside}/bad.txt'"}),
        tool(43, "exec", {"command": f"echo no >'{allowed}/../ws2/bad2.txt'"}),
        tool(44, "exec", {"command": f"echo no >'{escape_link}/bad3.txt'"}),
        tool(45, "inspect", {"command": f"echo no >'{outside}/x'"}),
        # Removed dialect arg rejected with -32602
        tool(46, "exec", {"command": "echo hi", "dialect": "bash"}),
    ]
    resps = mcp_session([f"--cwd={td}", f"--allow-write-dir={allowed}"], reqs)
    assert len(resps) == len(reqs), (len(resps), len(reqs))
    assert resps[0]["result"]["protocolVersion"] in ("2024-11-05", "2025-11-25")
    tools = resps[1]["result"]["tools"]
    assert [t["name"] for t in tools] == ["inspect", "exec", "snapshot", "restore", "state", "snapshots", "reset", "job"]
    for t in tools[:7]:
        assert "shell" in t["inputSchema"]["properties"]
    assert "background" in tools[1]["inputSchema"]["properties"]
    assert "action" in tools[7]["inputSchema"]["properties"]

    assert sc_of(resps[2]) == ({"ok": True, "shell": "zsh", "snapshots": []}, False)
    assert sc_of(resps[3]) == ({"ok": True, "shell": "dash", "snapshots": []}, False)
    ins_b, err = sc_of(resps[4])
    assert not err and ins_b["shell"] == "bash" and ins_b["features"]["has_cmd_subst"] is True
    ins_z, err = sc_of(resps[5])
    assert not err and ins_z["shell"] == "zsh" and ins_z["features"]["has_network_access"] is True

    assert sc_of(resps[6])[0]["stdout"] == "bash_val\n"
    assert sc_of(resps[7])[0]["stdout"] == "ZSH_VAL\n"
    assert sc_of(resps[8])[0]["stdout"] == "sh_val\n"
    assert sc_of(resps[9])[0]["stdout"] == "dash_val\n"
    assert sc_of(resps[10])[0]["stdout"] == "bash_val\n"
    assert sc_of(resps[11])[0]["stdout"] == "zsh_val\n"
    assert sc_of(resps[12])[0]["stdout"] == "sh_val\n"
    assert sc_of(resps[13])[0]["stdout"] == "dash_val\n"

    assert sc_of(resps[17])[0]["snapshots"] == ["a_snap", "b_snap"]
    assert sc_of(resps[18])[0]["snapshots"] == ["z_snap"]
    assert sc_of(resps[21])[0]["stdout"] == f"bash_val:{os.path.realpath(td)}\n"
    st_z, err = sc_of(resps[22])
    assert not err and st_z["shell"] == "zsh" and st_z["env"]["V"] == "zsh_val"
    assert sc_of(resps[23])[0]["shell"] == "zsh"
    assert sc_of(resps[24])[0]["stdout"] == "unset\n"
    assert sc_of(resps[25])[0]["snapshots"] == []
    assert sc_of(resps[26])[0]["stdout"] == "bash_val\n"
    assert sc_of(resps[27])[0]["shell"] == "bash"
    assert sc_of(resps[28])[0]["stdout"] == "unset\n"
    assert sc_of(resps[29])[0]["snapshots"] == []
    assert sc_of(resps[30])[0]["stdout"] == "unset\n"
    assert sc_of(resps[31])[0]["stdout"] == "unset\n"

    assert sc_of(resps[32])[0]["stdout"] == "tv|/|in"
    ex42, err = sc_of(resps[33])
    assert not err and ex42["exit_code"] == 42 and ex42["exit_requested"] is True
    assert sc_of(resps[34])[0]["stdout"] == "01234"
    assert sc_of(resps[35])[0]["stdout"] == "56789"
    mid = sc_of(resps[36])[0]
    assert mid["stdout_truncated"] is True and len(mid["stdout"]) <= 60 and "truncated" in mid["stdout"]
    def_mid = sc_of(resps[37])[0]
    assert def_mid["stdout_truncated"] is True and len(def_mid["stdout"]) <= 60 and "truncated" in def_mid["stdout"] and def_mid["stdout"].startswith("AAA") and def_mid["stdout"].endswith("ZZZ")
    to_sc, to_err = sc_of(resps[38])
    assert to_err is True and to_sc["timed_out"] is True and to_sc["exit_code"] == 124
    assert sc_of(resps[39])[1] is True and "unknown snapshot" in sc_of(resps[39])[0]["error"]
    assert sc_of(resps[40])[1] is True
    assert sc_of(resps[41])[1] is False
    for idx in (42, 43, 44):
        sc_p, err_p = sc_of(resps[idx])
        assert err_p is True and sc_p["policy_denied"].startswith("write outside allowed dirs:")
    ins_deny, ins_err = sc_of(resps[45])
    assert ins_err is True and ins_deny["policy"]["allowed"] is False
    assert resps[46]["error"]["code"] == -32602
    assert not os.listdir(outside)

# 2. Policy flags (--no-external, --no-write-redir, --no-network, --clear-env)
p_pol = mcp_session(
    ["--no-external", "--no-write-redir", "--no-network", "--clear-env", "--env=ONLY=yes"],
    [
        {"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "smoke", "version": "0.1"}}},
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        tool(1, "exec", {"command": "printf '%s|%s' \"$ONLY\" \"${PATH-unset}\""}),
        tool(2, "exec", {"command": "/bin/true"}),
        tool(3, "exec", {"command": "echo hi >/tmp/should_not_exist"}),
    ],
)
assert sc_of(p_pol[1])[0]["stdout"] == "yes|unset"
assert sc_of(p_pol[2])[1] is True and sc_of(p_pol[2])[0]["exit_code"] == 126
assert sc_of(p_pol[3])[1] is True and sc_of(p_pol[3])[0]["policy_denied"] == "write redirection denied: /tmp/should_not_exist"

# 3. Non-blocking reactor: control-plane ping/inspect, multi-shell concurrency,
#    notifications/cancelled (state preserved + zero orphan), notifications/progress,
#    worker crash isolation & respawn, and detached background jobs inheriting live state.
class McpClient:
    def __init__(self, *cli_args):
        self.proc = subprocess.Popen(
            [bin_path, "mcp", *cli_args],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
        )
        self.buf = b""
        self.send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25", "capabilities": {}, "clientInfo": {"name": "smoke", "version": "0.1"}}})
        assert "capabilities" in self.read_until_id(1)["result"]
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def send(self, obj):
        self.proc.stdin.write((json.dumps(obj) + "\n").encode("utf-8"))
        self.proc.stdin.flush()

    def read_until_id(self, target_id, notes=None, timeout=8.0):
        import select
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                if not line.strip():
                    continue
                msg = json.loads(line.decode("utf-8"))
                if msg.get("id") == target_id:
                    return msg
                if notes is not None:
                    notes.append(msg)
            rem = max(0.05, deadline - time.monotonic())
            rlist, _, _ = select.select([self.proc.stdout.fileno()], [], [], rem)
            if not rlist:
                continue
            chunk = os.read(self.proc.stdout.fileno(), 65536)
            if not chunk:
                raise AssertionError(f"EOF waiting for id={target_id}")
            self.buf += chunk
        raise AssertionError(f"timeout waiting for id={target_id}")

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()

cli = McpClient("bash")
try:
    notes = []
    # (1) Control-plane non-blocking + (2) multi-shell concurrency (zsh replies before bash sleep finishes)
    cli.send(tool(100, "exec", {"command": "sleep 1.2; echo bash_done", "shell": "bash"}))
    t0 = time.monotonic()
    cli.send({"jsonrpc": "2.0", "id": 101, "method": "ping"})
    assert cli.read_until_id(101, notes)["result"] == {}
    cli.send(tool(102, "inspect", {"command": "echo hi", "shell": "bash"}))
    assert sc_of(cli.read_until_id(102, notes))[1] is False
    cli.send(tool(103, "exec", {"command": "echo zsh_fast", "shell": "zsh"}))
    z_resp = cli.read_until_id(103, notes)
    assert sc_of(z_resp)[0]["stdout"] == "zsh_fast\n"
    dt_fast = time.monotonic() - t0
    assert dt_fast < 0.9, f"control-plane/zsh blocked on bash sleep: {dt_fast:.2f}s"
    assert sc_of(cli.read_until_id(100, notes))[0]["stdout"] == "bash_done\n"

    # (3) notifications/cancelled preserves state + zero orphan child
    tag = f"osh_mcp_cancel_probe_{os.getpid()}_{int(time.time() * 1000)}"
    cli.send(tool(110, "exec", {"command": "export KEEP=alive", "shell": "bash"}))
    assert sc_of(cli.read_until_id(110))[1] is False
    cli.send(tool(111, "exec", {"command": f"bash -c 'exec -a {tag} /bin/sleep 10'", "shell": "bash"}))
    time.sleep(0.15)
    cli.send({"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": 111}})
    cli.send(tool(112, "exec", {"command": "echo $KEEP", "shell": "bash"}))
    post_notes = []
    r112 = cli.read_until_id(112, post_notes, timeout=5.0)
    assert all(m.get("id") != 111 for m in post_notes), f"cancelled req 111 emitted reply: {post_notes}"
    assert sc_of(r112)[0]["stdout"] == "alive\n"
    time.sleep(0.1)
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            cmdline = open(f"/proc/{entry}/cmdline", "rb").read().decode("utf-8", "replace")
        except OSError:
            continue
        assert tag not in cmdline, f"orphan cancelled child PID {entry}: {cmdline!r}"

    # (4) notifications/progress
    prog_notes = []
    cli.send({
        "jsonrpc": "2.0", "id": 120, "method": "tools/call",
        "params": {
            "name": "exec",
            "arguments": {"command": "sleep 0.65; echo prog_done", "shell": "bash"},
            "_meta": {"progressToken": "p-tok-1"},
        },
    })
    r120 = cli.read_until_id(120, prog_notes, timeout=5.0)
    assert sc_of(r120)[0]["stdout"] == "prog_done\n"
    p_msgs = [m for m in prog_notes if m.get("method") == "notifications/progress" and m["params"]["progressToken"] == "p-tok-1"]
    assert len(p_msgs) >= 2, f"expected progress ticks, got {prog_notes}"

    # (5) Worker crash fault isolation & respawn
    cli.send(tool(130, "exec", {"command": "export ZKEEP=ok", "shell": "zsh"}))
    assert sc_of(cli.read_until_id(130))[1] is False
    cli.send(tool(131, "exec", {"command": "kill -9 $$", "shell": "bash"}))
    crash_sc, crash_err = sc_of(cli.read_until_id(131))
    assert crash_err is True and "terminated unexpectedly" in crash_sc["error"], crash_sc
    cli.send(tool(132, "exec", {"command": "echo $ZKEEP", "shell": "zsh"}))
    assert sc_of(cli.read_until_id(132))[0]["stdout"] == "ok\n"
    cli.send(tool(133, "exec", {"command": "echo respawned", "shell": "bash"}))
    assert sc_of(cli.read_until_id(133))[0]["stdout"] == "respawned\n"

    # (6) Background jobs inherit live slot vars + incremental output + wait_ms + list + kill
    cli.send(tool(140, "exec", {"command": "export BGV=from_bash", "shell": "bash"}))
    assert sc_of(cli.read_until_id(140))[1] is False
    cli.send(tool(141, "exec", {"command": "echo $BGV; sleep 0.2; echo end_bg", "shell": "bash", "background": True}))
    bg_sc, bg_err = sc_of(cli.read_until_id(141))
    assert not bg_err and bg_sc["status"] == "running" and bg_sc["pid"] == bg_sc["pgid"]
    jid = bg_sc["job_id"]
    cli.send(tool(142, "job", {"action": "list"}))
    lst_sc, lst_err = sc_of(cli.read_until_id(142))
    assert not lst_err and any(j["job_id"] == jid for j in lst_sc["jobs"])
    cli.send(tool(143, "job", {"action": "output", "job_id": jid, "wait_ms": 2000}))
    out1, _ = sc_of(cli.read_until_id(143))
    cli.send(tool(144, "job", {"action": "status", "job_id": jid, "wait_ms": 2000}))
    st_done, _ = sc_of(cli.read_until_id(144))
    assert st_done["status"] == "exited" and st_done["exit_code"] == 0, st_done
    cli.send(tool(145, "job", {"action": "output", "job_id": jid, "stdout_offset": out1["stdout_offset"], "wait_ms": 1000}))
    out2, _ = sc_of(cli.read_until_id(145))
    combined = out1["stdout"] + out2["stdout"]
    assert combined == "from_bash\nend_bg\n", repr(combined)

    # Kill running background job
    cli.send(tool(146, "exec", {"command": "sleep 30", "shell": "bash", "background": True}))
    kj_id = sc_of(cli.read_until_id(146))[0]["job_id"]
    cli.send(tool(147, "job", {"action": "kill", "job_id": kj_id}))
    k_sc, k_err = sc_of(cli.read_until_id(147))
    assert not k_err and k_sc["status"] == "killed"
    cli.send(tool(148, "job", {"action": "status", "job_id": 99999}))
    uk_sc, uk_err = sc_of(cli.read_until_id(148))
    assert uk_err is True and "unknown job_id" in uk_sc["error"]

    cli.proc.stdin.close()
    assert cli.proc.wait(timeout=5) == 0
finally:
    cli.close()

# 4. Background job disk quota (--max-job-output) caps output and reports stdout_truncated
cli_q = McpClient("bash", "--max-job-output", "1024")
try:
    big_cmd = "i=0; chunk=$(printf 'X%.0s' {1..256}); while [ $i -lt 40 ]; do printf '%s' \"$chunk\"; i=$((i+1)); done"
    cli_q.send(tool(200, "exec", {"command": big_cmd, "shell": "bash", "background": True}))
    q_bg, q_err = sc_of(cli_q.read_until_id(200))
    assert not q_err, q_bg
    q_jid = q_bg["job_id"]
    cli_q.send(tool(201, "job", {"action": "status", "job_id": q_jid, "wait_ms": 5000}))
    q_st, q_st_err = sc_of(cli_q.read_until_id(201))
    assert not q_st_err and q_st["status"] == "exited" and q_st["exit_code"] == 0, q_st
    assert q_st["stdout_bytes"] == 1024 and q_st["stdout_truncated"] is True and q_st["stderr_truncated"] is False, q_st
    cli_q.send(tool(202, "job", {"action": "output", "job_id": q_jid, "max_bytes": 4096}))
    q_out, q_out_err = sc_of(cli_q.read_until_id(202))
    assert not q_out_err and len(q_out["stdout"]) == 1024 and q_out["stdout_truncated"] is True and q_out["stderr_truncated"] is False, q_out
    cli_q.proc.stdin.close()
    assert cli_q.proc.wait(timeout=5) == 0
finally:
    cli_q.close()

# 5. Unlimited background job output (--max-job-output=0) skips truncation
cli_u = McpClient("bash", "--max-job-output=0")
try:
    big_cmd = "i=0; chunk=$(printf 'Y%.0s' {1..256}); while [ $i -lt 40 ]; do printf '%s' \"$chunk\"; i=$((i+1)); done"
    cli_u.send(tool(210, "exec", {"command": big_cmd, "shell": "bash", "background": True}))
    u_bg, u_err = sc_of(cli_u.read_until_id(210))
    assert not u_err, u_bg
    u_jid = u_bg["job_id"]
    cli_u.send(tool(211, "job", {"action": "status", "job_id": u_jid, "wait_ms": 5000}))
    u_st, u_st_err = sc_of(cli_u.read_until_id(211))
    assert not u_st_err and u_st["status"] == "exited" and u_st["exit_code"] == 0, u_st
    assert u_st["stdout_bytes"] == 10240 and u_st["stdout_truncated"] is False and u_st["stderr_truncated"] is False, u_st
    cli_u.proc.stdin.close()
    assert cli_u.proc.wait(timeout=5) == 0
finally:
    cli_u.close()
PY

./scripts/diff-posix.sh "$BIN"
OSH_NO_JIT=1 ./scripts/diff-posix.sh "$BIN"
python3 ./scripts/run-rust-posix-tests.py --shell "$BIN" --prefix sh --label "${LABEL_PREFIX} (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell "$BIN" --no-jit --prefix sh --env OSH_NO_JIT=1 --label "${LABEL_PREFIX} (JIT OFF)"
PTY_TMP="$(mktemp -d "${TMPDIR:-/tmp}/osh-live-pty.XXXXXX")"
trap 'rm -rf "$PTY_TMP"' EXIT

run_pty() {
  local log="$1"; shift
  python3 -c 'import os, signal, sys; signal.signal(signal.SIGINT, signal.SIG_DFL); signal.signal(signal.SIGQUIT, signal.SIG_DFL); os.execvp(sys.argv[1], sys.argv[1:])' \
    python3 "$@" >"$log" 2>&1
}

run_pty "$PTY_TMP/zle.log" ./conformance/test-pty-zle.py --shell "$BIN" --mode zsh --expect-ghost &
PID_ZLE=$!
run_pty "$PTY_TMP/zle-bash.log" ./conformance/test-pty-zle.py --shell "$BIN" --mode bash &
PID_ZLE_BASH=$!
run_pty "$PTY_TMP/zle-sh.log" ./conformance/test-pty-zle.py --shell "$BIN" --mode sh &
PID_ZLE_SH=$!
run_pty "$PTY_TMP/jobctl.log" ./conformance/test-pty-jobctl.py --shell "$BIN" &
PID_JOBCTL=$!
run_pty "$PTY_TMP/autosuggest.log" ./conformance/test-pty-autosuggest.py --shell "$BIN" &
PID_AUTOSUGGEST=$!
run_pty "$PTY_TMP/atuin.log" ./conformance/test-pty-atuin.py --shell "$BIN" &
PID_ATUIN=$!

PTY_FAIL=0
if wait "$PID_ZLE"; then RC_ZLE=0; else RC_ZLE=$?; fi
cat "$PTY_TMP/zle.log"; [[ "$RC_ZLE" -eq 0 ]] || PTY_FAIL=1
if wait "$PID_ZLE_BASH"; then RC_ZLE_BASH=0; else RC_ZLE_BASH=$?; fi
cat "$PTY_TMP/zle-bash.log"; [[ "$RC_ZLE_BASH" -eq 0 ]] || PTY_FAIL=1
if wait "$PID_ZLE_SH"; then RC_ZLE_SH=0; else RC_ZLE_SH=$?; fi
cat "$PTY_TMP/zle-sh.log"; [[ "$RC_ZLE_SH" -eq 0 ]] || PTY_FAIL=1
if wait "$PID_JOBCTL"; then RC_JOBCTL=0; else RC_JOBCTL=$?; fi
cat "$PTY_TMP/jobctl.log"; [[ "$RC_JOBCTL" -eq 0 ]] || PTY_FAIL=1
if wait "$PID_AUTOSUGGEST"; then RC_AUTOSUGGEST=0; else RC_AUTOSUGGEST=$?; fi
cat "$PTY_TMP/autosuggest.log"; [[ "$RC_AUTOSUGGEST" -eq 0 ]] || PTY_FAIL=1
if wait "$PID_ATUIN"; then RC_ATUIN=0; else RC_ATUIN=$?; fi
cat "$PTY_TMP/atuin.log"; [[ "$RC_ATUIN" -eq 0 ]] || PTY_FAIL=1
if [[ "$PTY_FAIL" -ne 0 ]]; then
  echo "error: one or more PTY smoke suites failed (zle=$RC_ZLE zle_bash=$RC_ZLE_BASH zle_sh=$RC_ZLE_SH jobctl=$RC_JOBCTL autosuggest=$RC_AUTOSUGGEST atuin=$RC_ATUIN)" >&2
  exit 1
fi
