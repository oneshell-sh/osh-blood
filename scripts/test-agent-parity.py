#!/usr/bin/env python3
"""Cross-edition wire-contract parity suite for `osh inspect`, `osh exec`, and `osh agent`."""

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any


def run_cmd(
    bin_path: str, args: list[str], stdin: str = "", timeout: int = 15, extra_env: dict[str, str] | None = None
) -> subprocess.CompletedProcess[str]:
    env = {"PATH": "/usr/bin:/bin", "HOME": os.environ.get("HOME", "/tmp"), "TERM": "dumb"}
    if extra_env:
        env.update(extra_env)
    return subprocess.run(
        [bin_path, *args],
        input=stdin,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=env,
        timeout=timeout,
    )


def strip_volatile(obj: Any) -> Any:
    if isinstance(obj, dict):
        return {
            k: strip_volatile(v)
            for k, v in obj.items()
            if k not in ("engine", "version", "pid", "duration_ms", "policy_denied", "error")
        }
    if isinstance(obj, list):
        return [strip_volatile(x) for x in obj]
    return obj


def check_keys_equal(label: str, r_obj: dict[str, Any], b_obj: dict[str, Any]) -> None:
    if set(r_obj.keys()) != set(b_obj.keys()):
        raise AssertionError(
            f"[{label}] key mismatch:\n  rust : {sorted(r_obj.keys())}\n  blood: {sorted(b_obj.keys())}"
        )


def check_opt_str_presence(label: str, r_obj: dict[str, Any], b_obj: dict[str, Any], key: str) -> None:
    rv, bv = r_obj.get(key), b_obj.get(key)
    if (rv is None) != (bv is None):
        raise AssertionError(f"[{label}] {key} presence mismatch: rust={rv!r} blood={bv!r}")
    if rv is not None and (not isinstance(rv, str) or not isinstance(bv, str) or not rv or not bv):
        raise AssertionError(f"[{label}] {key} expected non-empty strings: rust={rv!r} blood={bv!r}")


def compare_help(rust_bin: str, blood_bin: str, sub: str) -> None:
    rp = run_cmd(rust_bin, [sub, "--help"])
    bp = run_cmd(blood_bin, [sub, "--help"])
    if rp.returncode != 0 or bp.returncode != 0:
        raise AssertionError(f"[help:{sub}] rc mismatch: rust={rp.returncode} blood={bp.returncode}")
    if sub not in rp.stdout or sub not in bp.stdout:
        raise AssertionError(f"[help:{sub}] missing subcommand name in help output")
    print(f"PASS help:{sub}")


def compare_inspect(rust_bin: str, blood_bin: str, label: str, args: list[str], stdin: str = "") -> None:
    rp = run_cmd(rust_bin, ["inspect", *args], stdin=stdin)
    bp = run_cmd(blood_bin, ["inspect", *args], stdin=stdin)
    if rp.returncode != bp.returncode:
        raise AssertionError(
            f"[inspect:{label}] rc mismatch: rust={rp.returncode} blood={bp.returncode}\n"
            f"  rust stdout={rp.stdout!r} stderr={rp.stderr!r}\n"
            f"  blood stdout={bp.stdout!r} stderr={bp.stderr!r}"
        )
    if rp.returncode == 2:
        print(f"PASS inspect:{label} (rc=2)")
        return
    rj, bj = json.loads(rp.stdout.strip()), json.loads(bp.stdout.strip())
    if rj["engine"] != "osh-rust" or bj["engine"] != "osh-blood":
        raise AssertionError(f"[inspect:{label}] bad engine tags: {rj['engine']} / {bj['engine']}")
    check_keys_equal(f"inspect:{label}", rj, bj)
    check_opt_str_presence(f"inspect:{label}", rj, bj, "error")
    rn, bn = strip_volatile(rj), strip_volatile(bj)
    if rn != bn:
        raise AssertionError(
            f"[inspect:{label}] payload mismatch:\n"
            f"  rust : {json.dumps(rn, sort_keys=True)}\n"
            f"  blood: {json.dumps(bn, sort_keys=True)}"
        )
    print(f"PASS inspect:{label}")


def compare_exec(
    rust_bin: str,
    blood_bin: str,
    label: str,
    args: list[str],
    stdin: str = "",
    ignore_stderr_prefix: bool = False,
) -> tuple[dict[str, Any], dict[str, Any]]:
    rp = run_cmd(rust_bin, ["exec", *args], stdin=stdin)
    bp = run_cmd(blood_bin, ["exec", *args], stdin=stdin)
    if rp.returncode != bp.returncode:
        raise AssertionError(
            f"[exec:{label}] rc mismatch: rust={rp.returncode} blood={bp.returncode}\n"
            f"  rust stderr={rp.stderr!r}\n  blood stderr={bp.stderr!r}"
        )
    if rp.returncode == 2:
        print(f"PASS exec:{label} (rc=2)")
        return {}, {}
    rj, bj = json.loads(rp.stdout.strip()), json.loads(bp.stdout.strip())
    if rj["engine"] != "osh-rust" or bj["engine"] != "osh-blood":
        raise AssertionError(f"[exec:{label}] bad engine tags: {rj['engine']} / {bj['engine']}")
    check_keys_equal(f"exec:{label}", rj, bj)
    check_opt_str_presence(f"exec:{label}", rj, bj, "policy_denied")
    check_opt_str_presence(f"exec:{label}", rj, bj, "error")
    rn, bn = strip_volatile(rj), strip_volatile(bj)
    if ignore_stderr_prefix and rj.get("policy_denied"):
        if rj["policy_denied"] != bj["policy_denied"]:
            raise AssertionError(
                f"[exec:{label}] policy_denied mismatch:\n  rust : {rj['policy_denied']!r}\n  blood: {bj['policy_denied']!r}"
            )
        rn.pop("stderr", None)
        bn.pop("stderr", None)
        rn.pop("stderr_bytes", None)
        bn.pop("stderr_bytes", None)
    if rn != bn:
        raise AssertionError(
            f"[exec:{label}] payload mismatch:\n"
            f"  rust : {json.dumps(rn, sort_keys=True)}\n"
            f"  blood: {json.dumps(bn, sort_keys=True)}"
        )
    print(f"PASS exec:{label}")
    return rj, bj


def compare_agent(rust_bin: str, blood_bin: str, cwd: str, allow_dir: str, outside_file: str) -> None:
    pre_close = [
        {"id": 1, "op": "hello"},
        {"id": 2, "op": "ping"},
        {"id": "ins1", "op": "inspect", "command": "echo $(ls -la) > out.txt", "dialect": "bash"},
        {"id": 3, "op": "exec", "command": "export AGENT_VAR=hello; greet() { echo \"hi $1\"; }; alias hi='echo alias-hi'; pwd"},
        {"id": 4, "op": "exec", "command": "greet world; cat", "stdin": "from-stdin\n"},
        {"id": 5, "op": "exec", "command": "echo no-env-diff"},
        {"id": 6, "op": "snapshot", "name": "base"},
        {"id": 7, "op": "snapshots"},
        {"id": 8, "op": "exec", "command": "export AGENT_VAR=mutated; export EXTRA=1"},
        {"id": 9, "op": "exec", "command": "echo $AGENT_VAR:$EXTRA"},
        {"id": 10, "op": "restore", "name": "base"},
        {"id": 11, "op": "exec", "command": "echo $AGENT_VAR:${EXTRA:-unset}"},
        {"id": 12, "op": "restore", "name": "missing"},
        {"id": 13, "op": "exec", "command": "echo $PWD:$TMP_OVERRIDE", "cwd": allow_dir, "env": {"TMP_OVERRIDE": "val1"}},
        {"id": 14, "op": "exec", "command": "echo after:$PWD:${TMP_OVERRIDE:-unset}"},
        {"id": 15, "op": "exec", "command": "printf '0123456789abcdef'", "max_output": 10, "truncate": "tail"},
        {"id": 16, "op": "exec", "command": "while true; do :; done", "timeout_ms": 150},
        {"id": 17, "op": "exec", "command": f"echo ok > {allow_dir}/agent_ok.txt"},
        {"id": 18, "op": "exec", "command": f"echo no > {outside_file}"},
        {"id": 19, "op": "state", "include_env": False},
        {"id": 20, "op": "state", "include_env": True},
        {"id": 21, "op": "exec", "command": "echo before-exit; exit 7"},
        {"id": 22, "op": "exec", "command": "echo alive-after-exit:$AGENT_VAR"},
        {"id": 23, "op": "reset"},
        {"id": 24, "op": "snapshots"},
        {"id": 25, "op": "state", "include_env": False},
        {"id": 26, "op": "exec", "command": "echo ${AGENT_VAR:-unset}"},
        {"id": 27, "op": "unknown_op"},
    ]
    ndjson = "\n".join(json.dumps(r) for r in pre_close) + "\n{bad json\n" + json.dumps({"id": 28, "op": "close"}) + "\n"
    args = ["agent", "--dialect=bash", f"--cwd={cwd}", f"--allow-write-dir={allow_dir}"]
    rp = run_cmd(rust_bin, args, stdin=ndjson)
    bp = run_cmd(blood_bin, args, stdin=ndjson)
    if rp.returncode != 0 or bp.returncode != 0:
        raise AssertionError(
            f"[agent] rc mismatch: rust={rp.returncode} blood={bp.returncode}\n"
            f"  rust stderr={rp.stderr!r}\n  blood stderr={bp.stderr!r}"
        )
    r_lines = [json.loads(line) for line in rp.stdout.splitlines() if line.strip()]
    b_lines = [json.loads(line) for line in bp.stdout.splitlines() if line.strip()]
    want_n = len(pre_close) + 2
    if len(r_lines) != want_n or len(b_lines) != want_n:
        raise AssertionError(f"[agent] line count mismatch: rust={len(r_lines)} blood={len(b_lines)} want={want_n}")

    for idx, (rj, bj) in enumerate(zip(r_lines, b_lines)):
        check_keys_equal(f"agent[{idx}]", rj, bj)
        check_opt_str_presence(f"agent[{idx}]", rj, bj, "policy_denied")
        check_opt_str_presence(f"agent[{idx}]", rj, bj, "error")
        rn, bn = strip_volatile(rj), strip_volatile(bj)
        if rj.get("policy_denied") is not None:
            if rj["policy_denied"] != bj["policy_denied"]:
                raise AssertionError(
                    f"[agent[{idx}] op={rj.get('op')}] policy_denied mismatch:\n  rust : {rj['policy_denied']!r}\n  blood: {bj['policy_denied']!r}"
                )
            rn.pop("stderr", None)
            bn.pop("stderr", None)
            rn.pop("stderr_bytes", None)
            bn.pop("stderr_bytes", None)
        if rn != bn:
            raise AssertionError(
                f"[agent[{idx}] op={rj.get('op')}] mismatch:\n"
                f"  rust : {json.dumps(rn, sort_keys=True)}\n"
                f"  blood: {json.dumps(bn, sort_keys=True)}"
            )
    if Path(outside_file).exists():
        raise AssertionError(f"[agent] write escaped allow-write-dir: {outside_file}")
    print(f"PASS agent stateful NDJSON session ({len(r_lines)} turns)")


def compare_agent_perf_edge_cases(rust_bin: str, blood_bin: str, cwd: str, allow_dir: str) -> None:
    redir_file = f"{allow_dir}/edge_redir.txt"
    spill_cmd = "chunk=$(printf 'A%.0s' {1..1000}); i=0; while [ $i -lt 270 ]; do printf '%s\\n' \"$chunk\"; i=$((i+1)); done"
    reqs = [
        {"id": 1, "op": "exec", "command": "echo first; /usr/bin/printf 'second\\n'; echo third"},
        {"id": 2, "op": "exec", "command": "echo o1; echo e1 >&2; echo o2"},
        {"id": 3, "op": "exec", "command": f"echo hi > {redir_file}; echo after"},
        {"id": 4, "op": "exec", "command": "echo recovered"},
        {"id": 5, "op": "exec", "command": "x=$(echo sub); echo \"[$x]\""},
        {"id": 6, "op": "exec", "command": "exec 1>&-; echo closed_write"},
        {"id": 7, "op": "exec", "command": "echo alive_after_close"},
        {"id": 8, "op": "exec", "command": spill_cmd, "max_output": 80, "truncate": "middle"},
        {"id": 9, "op": "exec", "command": spill_cmd, "max_output": 100, "truncate": "tail"},
        {"id": 10, "op": "exec", "command": "echo post_spill"},
        {"id": 11, "op": "exec", "command": "export TMP_NOOP=1; unset TMP_NOOP"},
        {"id": 12, "op": "exec", "command": "export KEEP_E=old"},
        {"id": 13, "op": "exec", "command": "export KEEP_E=new; export KEEP_E=old"},
        {"id": 14, "op": "exec", "command": "export -n KEEP_E"},
        {"id": 15, "op": "exec", "command": "f() { local -x LOC_E=inner; echo $LOC_E; }; f; echo ${LOC_E:-unset}"},
        {"id": 16, "op": "exec", "command": "set -a; AUTO_E=yes; set +a"},
        {"id": 17, "op": "exec", "command": "TEMP_E=1 /usr/bin/true; echo ${TEMP_E:-unset}"},
        {"id": 18, "op": "exec", "command": "/usr/bin/printf pipe_ok | /usr/bin/cat"},
        {"id": 19, "op": "exec", "command": "y=$(/usr/bin/printf cs_ok); echo $y"},
        {"id": 20, "op": "exec", "command": "/usr/bin/true"},
        {"id": 21, "op": "close"},
    ]
    ndjson = "\n".join(json.dumps(r) for r in reqs) + "\n"
    args = ["agent", "--dialect=bash", f"--cwd={cwd}", f"--allow-write-dir={allow_dir}"]
    rp = run_cmd(rust_bin, args, stdin=ndjson)
    bp = run_cmd(blood_bin, args, stdin=ndjson)
    if rp.returncode != 0 or bp.returncode != 0:
        raise AssertionError(f"[agent_edge] rc mismatch: rust={rp.returncode} blood={bp.returncode}")
    r_lines = [json.loads(line) for line in rp.stdout.splitlines() if line.strip()]
    b_lines = [json.loads(line) for line in bp.stdout.splitlines() if line.strip()]
    if len(r_lines) != len(reqs) or len(b_lines) != len(reqs):
        raise AssertionError(f"[agent_edge] line count mismatch: rust={len(r_lines)} blood={len(b_lines)} want={len(reqs)}")
    for idx, (rj, bj) in enumerate(zip(r_lines, b_lines)):
        check_keys_equal(f"agent_edge[{idx}]", rj, bj)
        rn, bn = strip_volatile(rj), strip_volatile(bj)
        if idx == 5:
            # Closed stdout diagnostic wording differs between editions; verify recovery next turn.
            rn.pop("stderr", None)
            bn.pop("stderr", None)
            rn.pop("stderr_bytes", None)
            bn.pop("stderr_bytes", None)
        if rn != bn:
            raise AssertionError(
                f"[agent_edge[{idx}] id={rj.get('id')}] mismatch:\n"
                f"  rust : {json.dumps(rn, sort_keys=True)}\n"
                f"  blood: {json.dumps(bn, sort_keys=True)}"
            )
    assert r_lines[1]["stdout"] == "o1\no2\n" and r_lines[1]["stderr"] == "e1\n"
    assert r_lines[6]["stdout"] == "alive_after_close\n"
    assert r_lines[7]["stdout_bytes"] == 270270 and r_lines[7]["stdout_truncated"] is True
    assert r_lines[9]["stdout"] == "post_spill\n"
    assert r_lines[19]["spawned"] == ["/usr/bin/true"]
    assert r_lines[18]["spawned"] == ["/usr/bin/printf"]
    assert "/usr/bin/printf" in r_lines[17]["spawned"] and "/usr/bin/cat" in r_lines[17]["spawned"]
    print(f"PASS agent_perf_edge_cases ({len(r_lines)} turns)")


def check_orphan_sleep_killed(label: str, bin_path: str) -> None:
    tag = f"osh_timeout_probe_{os.getpid()}_{int(time.time() * 1000)}"
    cmd = f"sh -c 'exec -a {tag} /bin/sleep 10'"
    t0 = time.monotonic()
    p = run_cmd(bin_path, ["exec", "--dialect=bash", "--timeout-ms=150", "-c", cmd], timeout=5)
    dt_ms = (time.monotonic() - t0) * 1000
    assert p.returncode == 0, f"{label}: rc={p.returncode}"
    j = json.loads(p.stdout.strip())
    assert j["timed_out"] is True and j["exit_code"] == 124 and j["ok"] is False, f"{label}: {j}"
    assert dt_ms < 2500, f"{label}: timeout took {dt_ms:.1f}ms"
    time.sleep(0.1)
    # Check /proc directly (never pkill -f or name-based kills)
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            cmdline = Path(f"/proc/{entry}/cmdline").read_text(errors="replace")
        except OSError:
            continue
        if tag in cmdline:
            raise AssertionError(f"{label}: orphan sleep child PID {entry} still alive: {cmdline!r}")
    print(f"PASS timeout_orphan_check:{label} ({dt_ms:.0f} ms)")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--rust", required=True)
    ap.add_argument("--blood", required=True)
    args = ap.parse_args()

    for sub in ("inspect", "exec", "agent"):
        compare_help(args.rust, args.blood, sub)

    with tempfile.TemporaryDirectory(prefix="osh-agent-parity-") as td:
        td_path = Path(td)
        ws = td_path / "ws"
        ws2 = td_path / "ws2"
        ws.mkdir()
        ws2.mkdir()
        outside = td_path / "outside.txt"
        symlink_out = ws / "escape_link"
        symlink_out.symlink_to(outside)
        script_file = td_path / "sample.sh"
        script_file.write_text("FOO=1 echo ok\n")

        # 1. inspect parity (v1 + v2)
        compare_inspect(args.rust, args.blood, "bash_simple", ["--dialect=bash", "-c", "echo hi"])
        compare_inspect(args.rust, args.blood, "bash_assign_only", ["--dialect=bash", "-c", "FOO=1 BAR=2"])
        compare_inspect(args.rust, args.blood, "bash_cmdsubst_preorder", ["--dialect=bash", "-c", "echo $(ls -la)"])
        compare_inspect(args.rust, args.blood, "bash_procsubst_preorder", ["--dialect=bash", "-c", "diff <(echo a) >(cat)"])
        compare_inspect(args.rust, args.blood, "bash_subshell_pipe_bg", ["--dialect=bash", "-c", "(echo a | cat) &"])
        compare_inspect(args.rust, args.blood, "bash_redirs_close_null", ["--dialect=bash", "-c", "echo a > out.txt 2>&1 3>&-"])
        compare_inspect(args.rust, args.blood, "bash_dyn_head", ["--dialect=bash", "-c", "$CMD arg1"])
        compare_inspect(args.rust, args.blood, "bash_glob_arg", ["--dialect=bash", "-c", "echo *.rs"])
        compare_inspect(args.rust, args.blood, "bash_eval", ["--dialect=bash", "-c", "eval 'echo hi'"])
        compare_inspect(args.rust, args.blood, "bash_dev_tcp", ["--dialect=bash", "--no-network", "-c", "echo x > /dev/tcp/127.0.0.1/80"])
        compare_inspect(args.rust, args.blood, "zsh_zmodload_net", ["--dialect=zsh", "--no-network", "-c", "zmodload zsh/net/tcp"])
        compare_inspect(args.rust, args.blood, "sh_dialect_file", ["--dialect=sh", f"--file={script_file}"])
        compare_inspect(args.rust, args.blood, "dash_dialect", ["--dialect=dash", "-c", "echo ok"])
        compare_inspect(args.rust, args.blood, "policy_deny_cmd", ["--dialect=bash", "--deny-cmd=rm", "-c", "rm -rf /tmp/x"])
        compare_inspect(args.rust, args.blood, "policy_allow_cmd", ["--dialect=bash", "--allow-cmd=echo", "-c", "echo ok; cat /etc/hosts"])
        compare_inspect(args.rust, args.blood, "policy_no_external", ["--dialect=bash", "--no-external", "-c", "f() { echo hi; }; f; /bin/ls"])
        compare_inspect(args.rust, args.blood, "policy_allow_write_dir", ["--dialect=bash", f"--allow-write-dir={ws}", "-c", f"echo a > {ws}/ok; echo b > {ws2}/no"])
        compare_inspect(args.rust, args.blood, "syntax_error", ["--dialect=bash", "-c", "if true; then echo"])
        compare_inspect(args.rust, args.blood, "usage_both_c_file", ["-c", "echo a", "--file", str(script_file)])

        # 2. exec parity (v1 + v2)
        compare_exec(args.rust, args.blood, "basic_stdout_stderr", ["--dialect=bash", f"--cwd={td}", "-c", "echo out; echo err >&2; exit 3"])
        compare_exec(args.rust, args.blood, "clear_env_and_env", ["--dialect=bash", "--clear-env", "--env=ONLY=one", "--env=TWO=2", "-c", "echo $ONLY:$TWO:${HOME:-unset}"])
        compare_exec(args.rust, args.blood, "env_diff_and_cwd", ["--dialect=bash", f"--cwd={td}", "-c", "export ADDED=42; unset HOME; cd /"])
        compare_exec(args.rust, args.blood, "truncate_head", ["--dialect=bash", "--max-output=10", "--truncate=head", "-c", "printf '0123456789abcdef'"])
        compare_exec(args.rust, args.blood, "truncate_tail", ["--dialect=bash", "--max-output=10", "--truncate=tail", "-c", "printf '0123456789abcdef'"])
        compare_exec(args.rust, args.blood, "truncate_middle", ["--dialect=bash", "--max-output=60", "--truncate=middle", "-c", "printf 'A%.0s' {1..120}"])
        compare_exec(args.rust, args.blood, "large_stdio_no_deadlock", ["--dialect=bash", "-c", "i=0; while [ $i -lt 2000 ]; do echo out_$i; echo err_$i >&2; i=$((i+1)); done"])
        compare_exec(args.rust, args.blood, "spawned_audit", ["--dialect=bash", "-c", "/bin/true; /bin/echo audit-ok"])
        compare_exec(args.rust, args.blood, "policy_static_write", ["--dialect=bash", "--no-write-redir", "-c", "echo x > /tmp/no"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_dyn_write", ["--dialect=bash", "--no-write-redir", "-c", "p=/tmp/no; echo x > \"$p\""], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_allow_write_ok", ["--dialect=bash", f"--allow-write-dir={ws}", "-c", f"echo ok > {ws}/f.txt; cat {ws}/f.txt"])
        compare_exec(args.rust, args.blood, "policy_allow_write_prefix", ["--dialect=bash", f"--allow-write-dir={ws}", "-c", f"echo x > {ws2}/bad"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_allow_write_dotdot", ["--dialect=bash", f"--allow-write-dir={ws}", "-c", f"p={ws}/../outside.txt; echo x > \"$p\""], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_allow_write_symlink", ["--dialect=bash", f"--allow-write-dir={ws}", "-c", f"echo x > {symlink_out}"], ignore_stderr_prefix=True)
        assert not outside.exists(), f"escape write created {outside}"
        compare_exec(args.rust, args.blood, "policy_dyn_cmd", ["--dialect=bash", "--deny-cmd=true", "-c", "c=true; $c"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_allow_cmd", ["--dialect=bash", "--allow-cmd=echo", "-c", "/bin/true"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_no_external_fn_ok", ["--dialect=bash", "--no-external", "-c", "f() { echo fn-ok; }; f"])
        compare_exec(args.rust, args.blood, "policy_no_external_block", ["--dialect=bash", "--no-external", "-c", "c=/bin/true; $c"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_dyn_net_mod", ["--dialect=zsh", "--no-network", "-c", "m=zsh/net/tcp; zmodload $m"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "policy_eval_bypass", ["--dialect=bash", "--no-write-redir", "-c", "eval 'echo x > /tmp/no'"], ignore_stderr_prefix=True)
        compare_exec(args.rust, args.blood, "timeout_tight_loop", ["--dialect=bash", "--timeout-ms=150", "-c", "while true; do :; done"])
        check_orphan_sleep_killed("rust", args.rust)
        check_orphan_sleep_killed("blood", args.blood)

        # 3. agent persistent NDJSON session parity (v1 + v2)
        compare_agent(args.rust, args.blood, str(td_path), str(ws), str(outside))
        compare_agent_perf_edge_cases(args.rust, args.blood, str(td_path), str(ws))

    print("\nALL V2 CROSS-EDITION PARITY CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
