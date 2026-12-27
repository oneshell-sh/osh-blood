#!/usr/bin/env python3
"""Cross-edition parity suite for multi-shell `osh mcp` (stdio JSON-RPC 2.0)."""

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
    bin_path: str,
    args: list[str],
    stdin: str | bytes = "",
    timeout: int = 20,
    extra_env: dict[str, str] | None = None,
) -> subprocess.CompletedProcess[Any]:
    env = {"PATH": "/usr/bin:/bin", "HOME": os.environ.get("HOME", "/tmp"), "TERM": "dumb"}
    if extra_env:
        env.update(extra_env)
    is_bytes = isinstance(stdin, (bytes, bytearray))
    return subprocess.run(
        [bin_path, *args],
        input=stdin,
        text=not is_bytes,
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
            if k not in ("engine", "version", "pid", "duration_ms", "policy_denied", "error", "id")
        }
    if isinstance(obj, list):
        return [strip_volatile(x) for x in obj]
    return obj


def tool(req_id: Any, name: str, arguments: dict[str, Any] | None = None) -> dict[str, Any]:
    params: dict[str, Any] = {"name": name}
    if arguments is not None:
        params["arguments"] = arguments
    return {"jsonrpc": "2.0", "id": req_id, "method": "tools/call", "params": params}


def check_cli_surface(rust_bin: str, blood_bin: str) -> None:
    with tempfile.TemporaryDirectory() as sym_td:
        blood_osh = os.path.join(sym_td, "osh")
        os.symlink(os.path.realpath(blood_bin), blood_osh)
        for removed in ("inspect", "exec", "agent"):
            rp = run_cmd(rust_bin, [removed, "--help"])
            bp = run_cmd(blood_osh, [removed, "--help"])
            if rp.returncode != 2 or bp.returncode != 2:
                raise AssertionError(f"[removed:{removed}] expected rc=2: rust={rp.returncode} blood={bp.returncode}")

    for help_args in (["mcp", "--help"], ["mcp", "bash", "--help"]):
        rp = run_cmd(rust_bin, help_args)
        bp = run_cmd(blood_bin, help_args)
        if rp.returncode != 0 or bp.returncode != 0:
            raise AssertionError(f"[help:{help_args}] expected rc=0: rust={rp.returncode} blood={bp.returncode}")

    bad_cases = [
        ["mcp", "--dialect", "bash"],
        ["mcp", "--dialect=zsh"],
        ["mcp", "fish"],
        ["mcp", "bash", "zsh"],
        ["mcp", "-c", "echo"],
        ["mcp", "--file", "/dev/null"],
        ["mcp", "--max-output=-1"],
        ["mcp", "--timeout-ms=-1"],
        ["mcp", "--truncate=bogus"],
        ["mcp", "--env=NOEQ"],
        ["mcp", "--unknown"],
    ]
    for bad_args in bad_cases:
        rp = run_cmd(rust_bin, bad_args)
        bp = run_cmd(blood_bin, bad_args)
        if rp.returncode != 2 or bp.returncode != 2:
            raise AssertionError(f"[cli:{bad_args}] expected rc=2: rust={rp.returncode} blood={bp.returncode}")
    print("PASS cli surface (removed commands, help, --dialect, validation)")


def check_orphan_sleep_killed(label: str, bin_path: str) -> None:
    tag = f"osh_mcp_timeout_probe_{os.getpid()}_{int(time.time() * 1000)}"
    req = json.dumps(
        tool(1, "exec", {"command": f"sh -c 'exec -a {tag} /bin/sleep 10'", "timeout_ms": 150})
    ) + "\n"
    t0 = time.monotonic()
    p = run_cmd(bin_path, ["mcp", "bash"], stdin=req, timeout=5)
    dt_ms = (time.monotonic() - t0) * 1000
    assert p.returncode == 0, f"{label}: rc={p.returncode}"
    j = json.loads(p.stdout.strip())
    sc = j["result"]["structuredContent"]
    assert sc["timed_out"] is True and sc["exit_code"] == 124 and sc["ok"] is False, f"{label}: {sc}"
    assert dt_ms < 2500, f"{label}: timeout took {dt_ms:.1f}ms"
    time.sleep(0.1)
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


def compare_mcp_session(rust_bin: str, blood_bin: str, cwd: str, allow_dir: str, outside_file: str, symlink_out: str) -> None:
    msgs: list[bytes] = []

    def add(obj: Any) -> None:
        msgs.append((json.dumps(obj) + "\n").encode("utf-8"))

    # Handshake, ping, notifications, exact tools/list schema equality
    add({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "parity"}}})
    add({"jsonrpc": "2.0", "id": 2, "method": "initialize", "params": {"protocolVersion": "2099-01-01"}})
    add({"jsonrpc": "2.0", "id": 3, "method": "initialize", "params": {"protocolVersion": None}})
    add({"jsonrpc": "2.0", "id": 4, "method": "initialize", "params": {"protocolVersion": 123}})
    add({"jsonrpc": "2.0", "method": "notifications/initialized"})
    add({"jsonrpc": "2.0", "method": "notifications/bad", "params": [1, 2]})
    add({"jsonrpc": "2.0", "id": 0, "method": "ping"})
    add({"jsonrpc": "2.0", "id": "", "method": "ping", "params": None})
    add({"jsonrpc": "2.0", "id": None, "method": "ping"})
    add({"jsonrpc": "2.0", "id": 5, "method": "tools/list"})

    # Lazy snapshots on uninitialized slots
    add(tool(6, "snapshots", {"shell": "zsh"}))
    add(tool(7, "snapshots", {"shell": "sh"}))
    add(tool(8, "snapshots", {"shell": "dash"}))

    # Inspect across shells
    add(tool(10, "inspect", {"command": "echo $(ls -la)", "shell": "bash"}))
    add(tool(11, "inspect", {"command": "zmodload zsh/net/tcp", "shell": "zsh"}))
    add(tool(12, "inspect", {"command": f"echo no > {outside_file}"}))

    # 4-shell isolation (bash, zsh, sh, dash)
    add(tool(20, "exec", {"command": "export V=bash_v; echo $V"}))
    add(tool(21, "exec", {"command": "export V=zsh_v; print -r -- ${(U)V}", "shell": "zsh"}))
    add(tool(22, "exec", {"command": "export V=sh_v; echo $V", "shell": "sh"}))
    add(tool(23, "exec", {"command": "export V=dash_v; echo $V", "shell": "dash"}))
    add(tool(24, "exec", {"command": "echo $V", "shell": "bash"}))
    add(tool(25, "exec", {"command": "echo $V", "shell": "zsh"}))
    add(tool(26, "exec", {"command": "echo $V", "shell": "sh"}))
    add(tool(27, "exec", {"command": "echo $V", "shell": "dash"}))

    # Per-shell snapshots, sorted order, restore, missing snapshot
    add(tool(30, "snapshot", {"name": "zeta", "shell": "bash"}))
    add(tool(31, "snapshot", {"name": "alpha", "shell": "bash"}))
    add(tool(32, "snapshot", {"name": "zs", "shell": "zsh"}))
    add(tool(33, "snapshots", {"shell": "bash"}))
    add(tool(34, "snapshots", {"shell": "zsh"}))
    add(tool(35, "exec", {"command": "export V=mut", "shell": "bash"}))
    add(tool(36, "restore", {"name": "alpha", "shell": "bash"}))
    add(tool(37, "exec", {"command": "echo $V", "shell": "bash"}))
    add(tool(38, "restore", {"name": "missing", "shell": "bash"}))

    # Single-shell reset vs full reset
    add(tool(40, "reset", {"shell": "zsh"}))
    add(tool(41, "exec", {"command": "echo ${V:-unset}", "shell": "zsh"}))
    add(tool(42, "snapshots", {"shell": "zsh"}))
    add(tool(43, "exec", {"command": "echo $V", "shell": "bash"}))
    add(tool(44, "reset", {}))
    add(tool(45, "exec", {"command": "echo ${V:-unset}", "shell": "bash"}))
    add(tool(46, "snapshots", {"shell": "bash"}))
    add(tool(47, "exec", {"command": "echo ${V:-unset}", "shell": "sh"}))
    add(tool(48, "exec", {"command": "echo ${V:-unset}", "shell": "dash"}))

    # Stdin, per-turn cwd/env, truncation, >128KiB spill, timeout, policy, state
    spill_cmd = "chunk=$(printf 'A%.0s' {1..1000}); i=0; while [ $i -lt 270 ]; do printf '%s\\n' \"$chunk\"; i=$((i+1)); done"
    add(tool(50, "exec", {"command": "export MCP_V=hi; cat", "stdin": "in-data\n"}))
    add(tool(51, "exec", {"command": "echo $PWD:$TE", "cwd": allow_dir, "env": {"TE": "ok"}}))
    add(tool(52, "exec", {"command": "printf '0123456789abcdef'", "max_output": 8, "truncate": "tail"}))
    add(tool(53, "exec", {"command": spill_cmd, "max_output": 80, "truncate": "middle"}))
    add(tool(54, "exec", {"command": "echo post_spill"}))
    add(tool(55, "exec", {"command": "while true; do :; done", "timeout_ms": 150}))
    add(tool(56, "exec", {"command": f"echo ok > {allow_dir}/ok.txt"}))
    add(tool(57, "exec", {"command": f"echo no > {outside_file}"}))
    add(tool(58, "exec", {"command": f"echo no > {symlink_out}"}))
    add(tool(59, "state", {"include_env": False}))
    add(tool(60, "state", {"include_env": True}))
    for si in range(17):
        add(tool(100 + si, "snapshot", {"name": f"s{si:02d}"}))
    add(tool(200, "reset", None))
    add(tool(201, "snapshots"))

    # JSON-RPC error boundaries: -32700, -32600, -32601, -32602
    msgs.append(b"   \n")
    msgs.append(b"\xff\xfe\n")
    msgs.append(b"{bad json\n")
    msgs.append(b'{"jsonrpc":"1.0","id":300,"method":"ping","bad":01}\n')
    add([1, 2, 3])
    add({"jsonrpc": "1.0", "id": 301, "method": "ping"})
    add({"jsonrpc": "2.0", "id": 302, "method": ""})
    add({"jsonrpc": "2.0", "id": 303, "method": "ping", "params": "bad"})
    add({"jsonrpc": "2.0", "id": 304, "method": "no/such/method"})
    add({"jsonrpc": "2.0", "id": 305, "method": "tools/call", "params": None})
    add({"jsonrpc": "2.0", "id": 306, "method": "tools/call", "params": {"name": "unknown"}})
    add(tool(307, "exec", {"command": "echo", "extra": 1}))
    add(tool(308, "exec", {"command": "echo", "dialect": "bash"}))
    add(tool(309, "exec", {"command": "echo", "shell": "fish"}))
    add(tool(310, "exec", {"command": "echo", "max_output": True}))
    add(tool(311, "exec", {"command": "echo", "timeout_ms": -1}))
    add(tool(312, "exec", {"command": "echo", "env": {"A=B": "1"}}))
    add(tool(313, "snapshot", {"name": ""}))
    add(tool(314, "state", {"include_env": "yes"}))
    add(tool(315, "reset", {"k": 1}))
    add(tool(316, "inspect", {"command": "echo hi", "dialect": "bash"}))

    payload = b"".join(msgs)
    cli_args = ["mcp", "bash", f"--cwd={cwd}", f"--allow-write-dir={allow_dir}"]
    rp = run_cmd(rust_bin, cli_args, stdin=payload)
    bp = run_cmd(blood_bin, cli_args, stdin=payload)
    if rp.returncode != 0 or bp.returncode != 0:
        raise AssertionError(f"[mcp] rc mismatch: rust={rp.returncode} blood={bp.returncode}")
    r_lines = [json.loads(line) for line in rp.stdout.decode("utf-8").splitlines() if line.strip()]
    b_lines = [json.loads(line) for line in bp.stdout.decode("utf-8").splitlines() if line.strip()]
    if len(r_lines) != len(b_lines):
        raise AssertionError(f"[mcp] response count mismatch: rust={len(r_lines)} blood={len(b_lines)}")

    for idx, (rj, bj) in enumerate(zip(r_lines, b_lines)):
        if rj.get("id") != bj.get("id") or rj.get("jsonrpc") != bj.get("jsonrpc"):
            raise AssertionError(f"[mcp[{idx}]] envelope mismatch:\n  rust : {rj}\n  blood: {bj}")
        if "error" in rj or "error" in bj:
            if rj.get("error", {}).get("code") != bj.get("error", {}).get("code"):
                raise AssertionError(f"[mcp[{idx}]] error code mismatch:\n  rust : {rj}\n  blood: {bj}")
            continue
        rr, br = rj["result"], bj["result"]
        if "structuredContent" in rr:
            if rr["isError"] != br["isError"]:
                raise AssertionError(f"[mcp[{idx}]] isError mismatch: rust={rr['isError']} blood={br['isError']}")
            r_sc, b_sc = rr["structuredContent"], br["structuredContent"]
            for banned in ("schema", "engine", "id", "op"):
                if banned in r_sc or banned in b_sc:
                    raise AssertionError(f"[mcp[{idx}]] banned key {banned!r} present")
            if json.loads(rr["content"][0]["text"]) != r_sc or json.loads(br["content"][0]["text"]) != b_sc:
                raise AssertionError(f"[mcp[{idx}]] text != structuredContent")
            rn, bn = strip_volatile(r_sc), strip_volatile(b_sc)
            if r_sc.get("policy_denied") is not None:
                rn.pop("stderr", None); bn.pop("stderr", None)
                rn.pop("stderr_bytes", None); bn.pop("stderr_bytes", None)
            if rn != bn:
                raise AssertionError(f"[mcp[{idx}]] structuredContent mismatch:\n  rust : {rn}\n  blood: {bn}")
        else:
            if strip_volatile(rr) != strip_volatile(br):
                raise AssertionError(f"[mcp[{idx}]] result mismatch:\n  rust : {rr}\n  blood: {br}")

    if Path(outside_file).exists():
        raise AssertionError(f"[mcp] write escaped allow-write-dir: {outside_file}")
    print(f"PASS mcp multi-shell stdio JSON-RPC 2.0 parity ({len(r_lines)} responses)")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--rust", required=True)
    ap.add_argument("--blood", required=True)
    args = ap.parse_args()

    check_cli_surface(args.rust, args.blood)
    with tempfile.TemporaryDirectory(prefix="osh-mcp-parity-") as td:
        td_path = Path(td)
        ws = td_path / "ws"
        ws.mkdir()
        outside = td_path / "outside.txt"
        symlink_out = ws / "escape_link"
        symlink_out.symlink_to(outside)
        compare_mcp_session(args.rust, args.blood, str(td_path), str(ws), str(outside), str(symlink_out))
    check_orphan_sleep_killed("rust", args.rust)
    check_orphan_sleep_killed("blood", args.blood)
    print("\nALL MCP CROSS-EDITION PARITY CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
