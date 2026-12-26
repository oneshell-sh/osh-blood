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
    return subprocess.run([bin_path, *args], input=stdin, text=True, capture_output=True, timeout=10)

# 0. per-subcommand --help
for sub in ("inspect", "exec", "agent"):
    ph = run_raw(sub, "--help")
    assert ph.returncode == 0 and f"osh {sub}" in ph.stdout, (sub, ph.returncode, ph.stdout, ph.stderr)

# 1. inspect: basic + nested $(...) + close target:null + dialect echo + policy denial exit 1 + CLI error exit 2
p = run_raw("inspect", "--dialect=bash", "-c", "X=1 echo hi $(ls /tmp) 2>&-")
assert p.returncode == 0, p.stderr
rep = json.loads(p.stdout)
assert rep["schema"] == "osh.inspect.v1" and rep["engine"] == "osh-blood"
assert rep["dialect"] == "bash" and rep["ok"] is True and rep["policy"]["allowed"] is True
assert rep["features"]["has_cmd_subst"] is True
assert len(rep["commands"]) == 2 and rep["commands"][1]["in_cmd_subst"] is True
assert rep["commands"][0]["head"] == "echo" and rep["commands"][1]["head"] == "ls"
assert any(r["op"] == "close" and r["fd"] == 2 and r["target"] is None for r in rep["redirs"])

p_ps = run_raw("inspect", "--dialect", "bash", "-c", "diff <(echo a) >(cat)")
assert p_ps.returncode == 0
assert [c["head"] for c in json.loads(p_ps.stdout)["commands"]] == ["diff", "echo", "cat"]

p_sh = run_raw("inspect", "--dialect", "dash", "-c", "echo ok")
assert p_sh.returncode == 0 and json.loads(p_sh.stdout)["dialect"] == "dash"

p_deny = run_raw("inspect", "--no-write-redir", "--no-network", "-c", "echo x >/tmp/a >/dev/tcp/1.2.3.4/80")
assert p_deny.returncode == 1
r_deny = json.loads(p_deny.stdout)
assert r_deny["ok"] is True and r_deny["policy"]["allowed"] is False and len(r_deny["policy"]["violations"]) >= 2
assert "write redirection denied: /tmp/a" in r_deny["policy"]["violations"]
assert "network access denied: /dev/tcp/1.2.3.4/80" in r_deny["policy"]["violations"]

p_cli = run_raw("inspect", "-c", "echo", "--file", "/tmp/nonexistent")
assert p_cli.returncode == 2
assert run_raw("exec", "--env", "NOEQ").returncode == 2

# 2. exec: env diff, policy denial fast-fail & runtime, allow-write-dir, clear-env/env, timeout, truncation, audit
p_ex = run_raw("exec", "--dialect", "bash", "-c", "export OSH_AGENT_T=42; printf 'out'; printf 'err' >&2")
assert p_ex.returncode == 0, p_ex.stderr
ex = json.loads(p_ex.stdout)
assert ex["schema"] == "osh.exec.v1" and ex["engine"] == "osh-blood" and ex["ok"] is True
assert ex["exit_code"] == 0 and ex["timed_out"] is False
assert ex["stdout"] == "out" and ex["stderr"] == "err"
assert ex["stdout_bytes"] == 3 and ex["stderr_bytes"] == 3
assert ex["env_changed"].get("OSH_AGENT_T") == "42" and "_" not in ex["env_changed"]

p_env = run_raw("exec", "--clear-env", "--env", "ONLY_ONE=yes", "-c", "printf '%s|%s' \"$ONLY_ONE\" \"${PATH-unset}\"")
assert p_env.returncode == 0
assert json.loads(p_env.stdout)["stdout"] == "yes|unset"

p_wr = run_raw("exec", "--no-write-redir", "-c", "echo hi >/tmp/should_not_exist")
assert p_wr.returncode == 0
ex_wr = json.loads(p_wr.stdout)
assert ex_wr["ok"] is False and ex_wr["exit_code"] == 126
assert ex_wr["policy_denied"] == "write redirection denied: /tmp/should_not_exist"

p_ext = run_raw("exec", "--no-external", "-c", "/bin/true")
assert p_ext.returncode == 0
ex_ext = json.loads(p_ext.stdout)
assert ex_ext["ok"] is False and ex_ext["exit_code"] == 126
assert ex_ext["policy_denied"].startswith("external commands disabled: ") and "true" in ex_ext["policy_denied"], ex_ext

p_aud = run_raw("exec", "-c", "/bin/true")
assert p_aud.returncode == 0
ex_aud = json.loads(p_aud.stdout)
assert "/bin/true" in ex_aud["spawned"], ex_aud

with tempfile.TemporaryDirectory() as td:
    allowed = os.path.join(td, "ws")
    outside = os.path.join(td, "ws2")
    os.makedirs(allowed)
    os.makedirs(outside)
    escape_link = os.path.join(allowed, "escape")
    os.symlink(outside, escape_link)

    ok_w = run_raw("exec", "--allow-write-dir", allowed, "-c", f"echo ok >'{allowed}/ok.txt'")
    assert json.loads(ok_w.stdout)["ok"] is True
    bad_out = run_raw("exec", "--allow-write-dir", allowed, "-c", f"echo x >'{outside}/bad.txt'")
    assert json.loads(bad_out.stdout)["policy_denied"].startswith("write outside allowed dirs:")
    bad_dot = run_raw("exec", "--allow-write-dir", allowed, "-c", f"echo x >'{allowed}/../ws2/bad2.txt'")
    assert json.loads(bad_dot.stdout)["policy_denied"].startswith("write outside allowed dirs:")
    bad_sym = run_raw("exec", "--allow-write-dir", allowed, "-c", f"echo x >'{escape_link}/bad3.txt'")
    assert json.loads(bad_sym.stdout)["policy_denied"].startswith("write outside allowed dirs:")

t0 = time.monotonic()
p_to_loop = run_raw("exec", "--timeout-ms=150", "-c", "while :; do :; done")
dt_loop = time.monotonic() - t0
ex_to_loop = json.loads(p_to_loop.stdout)
assert ex_to_loop["ok"] is False and ex_to_loop["timed_out"] is True and ex_to_loop["exit_code"] == 124
assert dt_loop < 3.0, dt_loop

t0 = time.monotonic()
p_to_slp = run_raw("exec", "--timeout-ms", "150", "-c", "sleep 10")
dt_slp = time.monotonic() - t0
ex_to_slp = json.loads(p_to_slp.stdout)
assert ex_to_slp["ok"] is False and ex_to_slp["timed_out"] is True and ex_to_slp["exit_code"] == 124
assert dt_slp < 3.0, dt_slp

p_th = run_raw("exec", "--max-output", "5", "--truncate", "head", "-c", "printf '0123456789'")
ex_th = json.loads(p_th.stdout)
assert ex_th["stdout"] == "01234" and ex_th["stdout_truncated"] is True and ex_th["stdout_bytes"] == 10

p_tt = run_raw("exec", "--max-output", "5", "--truncate", "tail", "-c", "printf '0123456789'")
ex_tt = json.loads(p_tt.stdout)
assert ex_tt["stdout"] == "56789" and ex_tt["stdout_truncated"] is True and ex_tt["stdout_bytes"] == 10

big_cmd = "printf '" + ("A" * 60) + ("Z" * 60) + "'"
p_tm = run_raw("exec", "--max-output", "60", "--truncate", "middle", "-c", big_cmd)
ex_tm = json.loads(p_tm.stdout)
assert ex_tm["stdout_truncated"] is True and ex_tm["stdout_bytes"] == 120
assert len(ex_tm["stdout"]) <= 60 and "truncated" in ex_tm["stdout"] and ex_tm["stdout"].startswith("A") and ex_tm["stdout"].endswith("Z")

# 3. agent: persistent NDJSON session + snapshot/restore/snapshots + per-turn overrides + capabilities
reqs = [
    {"id": 1, "op": "hello"},
    {"id": 2, "op": "exec", "command": "export SESS_V=hello; fn_a() { echo $SESS_V; }; fn_a; cat", "stdin": "piped"},
    {"id": 3, "op": "snapshot", "name": "cp1"},
    {"id": 4, "op": "exec", "command": "export SESS_V=changed; export TEMP_DROP=1; fn_b() { echo b; }"},
    {"id": 5, "op": "snapshots"},
    {"id": 6, "op": "restore", "name": "cp1"},
    {"id": 7, "op": "state", "include_env": True},
    {"id": 8, "op": "exec", "command": "printf '%s|%s' \"$TURN_K\" \"$PWD\"", "cwd": "/", "env": {"TURN_K": "tv"}},
    {"id": 9, "op": "exec", "command": "exit 42"},
    {"id": 10, "op": "exec", "command": "echo no_env_change"},
    {"id": 11, "op": "inspect", "command": "eval 'echo z'", "dialect": "zsh"},
    {"id": 12, "op": "reset"},
    {"id": 13, "op": "state", "include_env": True},
    {"id": 14, "op": "close"},
]
payload = "\n".join(json.dumps(r) for r in reqs[:-1]) + "\n{bad\n" + json.dumps(reqs[-1]) + "\n"
p_ag = run_raw("agent", "--dialect", "bash", stdin=payload)
assert p_ag.returncode == 0, p_ag.stderr
lines = [json.loads(ln) for ln in p_ag.stdout.strip().splitlines()]
assert len(lines) == 15, lines
caps = lines[0]["capabilities"]
for want in ("inspect", "exec", "state", "reset", "close", "policy", "stdin", "timeout", "truncate", "snapshot", "audit"):
    assert want in caps, caps
assert lines[0]["op"] == "hello" and lines[0]["engine"] == "osh-blood"
assert lines[1]["op"] == "exec" and lines[1]["stdout"] == "hello\npiped" and lines[1]["env_changed"]["SESS_V"] == "hello"
assert lines[2]["op"] == "snapshot" and lines[2]["ok"] is True and lines[2]["snapshot_count"] == 1 and "cwd" in lines[2], lines[2]
assert lines[3]["op"] == "exec" and lines[3]["env_changed"]["SESS_V"] == "changed"
assert lines[4]["op"] == "snapshots" and lines[4]["snapshots"] == ["cp1"]
assert lines[5]["op"] == "restore" and lines[5]["ok"] is True
assert lines[6]["op"] == "state" and "fn_a" in lines[6]["functions"] and "fn_b" not in lines[6]["functions"]
assert lines[6]["env"]["SESS_V"] == "hello" and "TEMP_DROP" not in lines[6]["env"]
assert lines[7]["op"] == "exec" and lines[7]["stdout"] == "tv|/"
assert lines[8]["op"] == "exec" and lines[8]["exit_code"] == 42 and lines[8]["exit_requested"] is True
assert lines[9]["op"] == "exec" and lines[9]["env_changed"] == {} and lines[9]["env_unset"] == []
assert lines[10]["op"] == "inspect" and lines[10]["dialect"] == "zsh" and lines[10]["features"]["has_eval_or_source"] is True
assert lines[11]["op"] == "reset" and lines[11]["ok"] is True
assert lines[12]["op"] == "state" and "fn_a" not in lines[12]["functions"] and "SESS_V" not in lines[12]["env"]
assert lines[13]["op"] == "error" and lines[13]["ok"] is False
assert lines[14]["op"] == "close" and lines[14]["ok"] is True
PY

./scripts/diff-posix.sh "$BIN"
OSH_NO_JIT=1 ./scripts/diff-posix.sh "$BIN"
python3 ./scripts/run-rust-posix-tests.py --shell "$BIN" --prefix sh --label "${LABEL_PREFIX} (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell "$BIN" --no-jit --prefix sh --env OSH_NO_JIT=1 --label "${LABEL_PREFIX} (JIT OFF)"
python3 ./scripts/test-pty-zle.py --shell "$BIN" --mode zsh --expect-ghost
python3 ./scripts/test-pty-jobctl.py --shell "$BIN"
python3 ./scripts/test-pty-autosuggest.py --shell "$BIN"
python3 ./scripts/test-pty-atuin.py --shell "$BIN"
