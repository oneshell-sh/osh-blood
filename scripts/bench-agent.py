#!/usr/bin/env python3
"""Benchmark `osh agent` (Rust & Blood) against `osh exec`, `bash -c`, and `zsh -fc`.

Follows benchmark discipline: warmups, interleaved rounds, median of >= 7 trials,
and stdout verification on every measurement.
"""

import argparse
import json
import os
import statistics
import subprocess
import sys
import time
from typing import Callable


def make_env(n_vars: int = 0) -> dict[str, str]:
    env = {"PATH": "/usr/bin:/bin", "HOME": os.environ.get("HOME", "/tmp"), "TERM": "dumb"}
    for i in range(n_vars):
        env[f"BENCH_ENV_{i:03d}"] = f"value_{i:03d}_payload_data"
    return env


def bench_median(fn: Callable[[], float], rounds: int = 7, warmups: int = 2) -> tuple[float, float, float]:
    for _ in range(warmups):
        fn()
    samples = sorted(fn() for _ in range(rounds))
    return statistics.median(samples), samples[0], samples[-1]


def bench_agent_turns(bin_path: str, reqs: list[dict], env: dict[str, str], check_fn: Callable[[dict], None]) -> float:
    p = subprocess.Popen(
        [bin_path, "agent", "--dialect=bash"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=env,
    )
    assert p.stdin is not None and p.stdout is not None
    # Warm session handshake outside timing
    p.stdin.write('{"id":-1,"op":"hello"}\n')
    p.stdin.flush()
    assert json.loads(p.stdout.readline())["ok"]

    t0 = time.perf_counter()
    for r in reqs:
        p.stdin.write(json.dumps(r) + "\n")
        p.stdin.flush()
        resp = json.loads(p.stdout.readline())
        check_fn(resp)
    dt_ms = (time.perf_counter() - t0) * 1000.0
    p.stdin.write('{"id":-2,"op":"close"}\n')
    p.stdin.flush()
    p.wait(timeout=5)
    return dt_ms


def bench_spawns(cmd: list[str], count: int, env: dict[str, str], want_stdout: str) -> float:
    t0 = time.perf_counter()
    for _ in range(count):
        out = subprocess.check_output(cmd, env=env, text=True)
        assert out == want_stdout, f"unexpected stdout: {out!r} != {want_stdout!r}"
    return (time.perf_counter() - t0) * 1000.0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--rust", required=True)
    ap.add_argument("--blood", required=True)
    ap.add_argument("--rounds", type=int, default=7)
    ap.add_argument("--turns", type=int, default=200)
    args = ap.parse_args()

    clean_env = make_env(0)
    rich_env = make_env(100)
    n = args.turns

    print(f"Benchmarking (rounds={args.rounds}, warmups=2, turns={n}, median ms / per-op us)")
    print(f"{'Workload':<38} {'Rust':>14} {'Blood':>14} {'Notes':>18}")
    print("-" * 88)

    def row(label: str, rust_fn: Callable[[], float], blood_fn: Callable[[], float], per_div: int) -> None:
        r_samples, b_samples = [], []
        for _ in range(2):
            rust_fn()
            blood_fn()
        for i in range(args.rounds):
            if i % 2 == 0:
                r_samples.append(rust_fn())
                b_samples.append(blood_fn())
            else:
                b_samples.append(blood_fn())
                r_samples.append(rust_fn())
        rm = statistics.median(r_samples)
        bm = statistics.median(b_samples)
        print(
            f"{label:<38} {rm:6.2f} ({rm/per_div*1000:5.1f}u) {bm:6.2f} ({bm/per_div*1000:5.1f}u) "
            f"{f'ratio {bm/rm:.2f}x':>18}"
        )

    hi_reqs = [{"id": i, "op": "exec", "command": "echo hi"} for i in range(n)]
    check_hi = lambda r: (r["ok"] and r["stdout"] == "hi\n") or (_ for _ in ()).throw(AssertionError(r))

    row(
        f"agent exec echo hi (clean env x{n})",
        lambda: bench_agent_turns(args.rust, hi_reqs, clean_env, check_hi),
        lambda: bench_agent_turns(args.blood, hi_reqs, clean_env, check_hi),
        n,
    )
    row(
        f"agent exec echo hi (100 env x{n})",
        lambda: bench_agent_turns(args.rust, hi_reqs, rich_env, check_hi),
        lambda: bench_agent_turns(args.blood, hi_reqs, rich_env, check_hi),
        n,
    )

    big_payload = "x" * 4000
    big_reqs = [{"id": i, "op": "exec", "command": f"echo {big_payload}"} for i in range(n)]
    check_big = lambda r: (r["ok"] and len(r["stdout"]) == 4001) or (_ for _ in ()).throw(AssertionError(r))
    row(
        f"agent exec 4KB payload (x{n})",
        lambda: bench_agent_turns(args.rust, big_reqs, clean_env, check_big),
        lambda: bench_agent_turns(args.blood, big_reqs, clean_env, check_big),
        n,
    )

    ins_reqs = [{"id": i, "op": "inspect", "command": "FOO=1 echo $(ls -la) | cat > out.txt"} for i in range(n)]
    check_ins = lambda r: (r["ok"] and len(r["commands"]) == 3) or (_ for _ in ()).throw(AssertionError(r))
    row(
        f"agent inspect nested (x{n})",
        lambda: bench_agent_turns(args.rust, ins_reqs, clean_env, check_ins),
        lambda: bench_agent_turns(args.blood, ins_reqs, clean_env, check_ins),
        n,
    )

    snap_reqs = []
    for i in range(n):
        snap_reqs.append({"id": i * 3, "op": "snapshot", "name": "cp"})
        snap_reqs.append({"id": i * 3 + 1, "op": "exec", "command": "export TMP_X=1"})
        snap_reqs.append({"id": i * 3 + 2, "op": "restore", "name": "cp"})
    check_ok = lambda r: r["ok"] or (_ for _ in ()).throw(AssertionError(r))
    row(
        f"agent snap+mut+restore (x{n})",
        lambda: bench_agent_turns(args.rust, snap_reqs, rich_env, check_ok),
        lambda: bench_agent_turns(args.blood, snap_reqs, rich_env, check_ok),
        n,
    )

    # Single-shot comparisons
    rm_ex, _, _ = bench_median(lambda: bench_spawns_json_check([args.rust, "exec", "--dialect=bash", "-c", "echo hi"], 50, clean_env, "hi\n"), rounds=args.rounds)
    bm_ex, _, _ = bench_median(lambda: bench_spawns_json_check([args.blood, "exec", "--dialect=bash", "-c", "echo hi"], 50, clean_env, "hi\n"), rounds=args.rounds)
    bash_m, _, _ = bench_median(lambda: bench_spawns(["/usr/bin/bash", "-c", "echo hi"], 50, clean_env, "hi\n"), rounds=args.rounds)
    zsh_m, _, _ = bench_median(lambda: bench_spawns(["/usr/bin/zsh", "-fc", "echo hi"], 50, clean_env, "hi\n"), rounds=args.rounds)

    print("-" * 88)
    print(f"50x cold spawn: osh exec (Rust) = {rm_ex:.2f} ms ({rm_ex/50*1000:.0f} us/call)")
    print(f"50x cold spawn: osh exec (Blood)= {bm_ex:.2f} ms ({bm_ex/50*1000:.0f} us/call)")
    print(f"50x cold spawn: /usr/bin/bash   = {bash_m:.2f} ms ({bash_m/50*1000:.0f} us/call)")
    print(f"50x cold spawn: /usr/bin/zsh    = {zsh_m:.2f} ms ({zsh_m/50*1000:.0f} us/call)")

    hot_cmd = "s=0; for ((i=0; i<200000; i++)); do s=$((s+i)); done; echo $s"
    hot_want = "19999900000\n"
    hot_req = [{"id": 0, "op": "exec", "command": hot_cmd}]
    check_hot = lambda r: (r["ok"] and r["stdout"] == hot_want) or (_ for _ in ()).throw(AssertionError(r))
    rh, _, _ = bench_median(lambda: bench_agent_turns(args.rust, hot_req, clean_env, check_hot), rounds=args.rounds)
    bh, _, _ = bench_median(lambda: bench_agent_turns(args.blood, hot_req, clean_env, check_hot), rounds=args.rounds)
    bash_h, _, _ = bench_median(lambda: bench_spawns(["/usr/bin/bash", "-c", hot_cmd], 1, clean_env, hot_want), rounds=args.rounds)
    print(f"200k arith loop: osh agent (Rust) = {rh:.2f} ms | osh agent (Blood) = {bh:.2f} ms | bash 5.3 = {bash_h:.2f} ms")
    return 0


def bench_spawns_json_check(cmd: list[str], count: int, env: dict[str, str], want_out: str) -> float:
    t0 = time.perf_counter()
    for _ in range(count):
        raw = subprocess.check_output(cmd, env=env, text=True)
        j = json.loads(raw)
        assert j["ok"] and j["stdout"] == want_out, j
    return (time.perf_counter() - t0) * 1000.0


if __name__ == "__main__":
    sys.exit(main())
