#!/usr/bin/env python3
"""Vetted POSIX benchmark harness comparing osh-rust vs osh-blood vs dash vs bash.

Follows pstack benchmark-checklist discipline:
- Prints uptime, nproc, binary paths, sizes, and versions.
- Runs 1 uncounted warmup + N interleaved rounds across all configurations.
- Checks exact stdout parity and exit status 0 on every single measured run.
- Reports p50 (ms), min-max range (ms), errors, and ratio vs osh-rust (JIT ON).
"""

from __future__ import annotations

import argparse
import os
import statistics
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path


@dataclass
class ShellCfg:
    name: str
    cmd: list[str]
    env: dict[str, str]


@dataclass
class Workload:
    name: str
    desc: str
    script: str
    is_file: bool
    repeat: int
    expected: str


def build_e2e_script() -> str:
    lines = [
        "total=0",
        "mix() {",
        "  _x=$1",
        "  case $_x in",
        "    *0|*5) _x=$((_x + 7)) ;;",
        "    *1|*6) _x=$((_x * 2 + 1)) ;;",
        "    *2|*7) _x=$((_x + 13)) ;;",
        "    *) _x=$((_x + 3)) ;;",
        "  esac",
        "  total=$((total + _x))",
        "}",
    ]
    for i in range(1, 201):
        lines.append(f"p{i}='prefix_item_{i}_suffix'")
        lines.append(f"q{i}=${{p{i}#prefix_}}; r{i}=${{q{i}%_suffix}}; mix {i}")
    lines.append('hdr=$(cat <<EOF')
    lines.append('sum=$total')
    lines.append('EOF')
    lines.append(')')
    lines.append('echo "$hdr"')
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--rust-bin", required=True)
    parser.add_argument("--blood-bin", required=True)
    parser.add_argument("--rounds", type=int, default=7)
    args = parser.parse_args()

    rust_bin = str(Path(args.rust_bin).resolve())
    blood_bin = str(Path(args.blood_bin).resolve())

    print("=== HOST & BINARIES ===")
    print("uptime:", subprocess.check_output(["uptime"], text=True).strip())
    print("nproc:", subprocess.check_output(["nproc"], text=True).strip())
    for p in [rust_bin, blood_bin, "/usr/bin/dash", "/usr/bin/bash"]:
        st = Path(p).stat()
        print(f"  {p}: {st.st_size:,} bytes ({st.st_size/1024:.1f} KiB)")

    base_env = {"PATH": "/usr/local/bin:/usr/bin:/bin", "LC_ALL": "C", "OSH_NO_CACHE": "1"}
    configs = [
        ShellCfg("osh-rust (JIT ON)", [rust_bin, "sh"], dict(base_env)),
        ShellCfg("osh-rust (JIT OFF)", [rust_bin, "--no-jit", "sh"], dict(base_env)),
        ShellCfg("osh-blood (JIT ON)", [blood_bin, "sh"], dict(base_env)),
        ShellCfg("osh-blood (JIT OFF)", [blood_bin, "--no-jit", "sh"], dict(base_env, OSH_NO_JIT="1")),
        ShellCfg("dash", ["/usr/bin/dash"], dict(base_env)),
        ShellCfg("bash --posix", ["/usr/bin/bash", "--posix"], dict(base_env)),
    ]

    e2e_src = build_e2e_script()
    # Compute reference expected output for B3, B5, B6 via dash first
    def dash_out(src: str) -> str:
        r = subprocess.run(["/usr/bin/dash", "-c", src], stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=base_env, text=True, check=True)
        return r.stdout

    w_b3 = (
        "i=0; s=0; while [ \"$i\" -lt 50000 ]; do "
        "r=$((i % 3)); "
        "if [ \"$r\" -eq 0 ]; then s=$((s + i)); "
        "elif [ \"$r\" -eq 1 ]; then s=$((s + 1)); "
        "else s=$((s - 1)); fi; "
        "i=$((i + 1)); done; echo \"$s\""
    )
    w_b5 = (
        "i=0; hits=0; v='prefix_middle_suffix'; "
        "while [ \"$i\" -lt 20000 ]; do "
        "a=${v#prefix_}; b=${a%_suffix}; "
        "case $b in mid*) hits=$((hits + 1)) ;; esac; "
        "i=$((i + 1)); done; echo \"$hits\""
    )

    workloads = [
        Workload("B1_startup_noop", "50x `-c ':'`", ":", False, 50, ""),
        Workload(
            "B2_arith_loop_200k",
            "200k while arithmetic sum",
            'i=0; s=0; while [ "$i" -lt 200000 ]; do s=$((s + i)); i=$((i + 1)); done; echo "$s"',
            False, 1, "19999900000\n",
        ),
        Workload("B3_branch_loop_50k", "50k while if/elif/else % 3", w_b3, False, 1, dash_out(w_b3)),
        Workload(
            "B4_func_calls_10k",
            "10k POSIX function calls",
            'add() { s=$((s + $1)); }; i=0; s=0; while [ "$i" -lt 10000 ]; do add "$i"; i=$((i + 1)); done; echo "$s"',
            False, 1, "49995000\n",
        ),
        Workload("B5_glob_trim_20k", "20k ${#}/${%}/case glob", w_b5, False, 1, dash_out(w_b5)),
        Workload("B6_e2e_mixed_script", "~600L mixed POSIX file", e2e_src, True, 1, dash_out(e2e_src)),
    ]

    with tempfile.TemporaryDirectory(prefix="osh-bench-") as td:
        blood_sh = Path(td) / "sh"
        blood_sh.symlink_to(blood_bin)
        rust_dir = Path(td) / "rust"
        rust_dir.mkdir()
        rust_sh = rust_dir / "sh"
        rust_sh.symlink_to(rust_bin)
        configs = [
            ShellCfg("osh-rust (JIT ON)", [str(rust_sh)], dict(base_env)),
            ShellCfg("osh-rust (JIT OFF)", [str(rust_sh)], dict(base_env, OSH_NO_JIT="1")),
            ShellCfg("osh-blood (JIT ON)", [str(blood_sh)], dict(base_env)),
            ShellCfg("osh-blood (JIT OFF)", [str(blood_sh)], dict(base_env, OSH_NO_JIT="1")),
            ShellCfg("dash", ["/usr/bin/dash"], dict(base_env)),
            ShellCfg("bash --posix", ["/usr/bin/bash", "--posix"], dict(base_env)),
        ]
        e2e_path = Path(td) / "mixed.sh"
        e2e_path.write_text(e2e_src)

        for w in workloads:
            print(f"\n=== {w.name}: {w.desc} (expected={w.expected.strip()!r}, rounds={args.rounds}, 1 warmup) ===")
            argv_tail = [str(e2e_path)] if w.is_file else ["-c", w.script]
            timings: dict[str, list[float]] = {c.name: [] for c in configs}
            errors: dict[str, int] = {c.name: 0 for c in configs}

            def run_one(c: ShellCfg) -> tuple[float, bool]:
                t0 = time.perf_counter()
                ok = True
                for _ in range(w.repeat):
                    r = subprocess.run(
                        [*c.cmd, *argv_tail],
                        stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE,
                        env=c.env,
                        text=True,
                        timeout=60,
                    )
                    if r.returncode != 0 or r.stdout != w.expected:
                        ok = False
                        print(f"  ERROR {c.name}: rc={r.returncode} stdout={r.stdout!r} stderr={r.stderr!r}")
                        break
                dt_ms = (time.perf_counter() - t0) * 1000.0
                return dt_ms, ok

            # 1 uncounted warmup round
            for c in configs:
                run_one(c)

            # Interleaved measured rounds
            for _ in range(args.rounds):
                for c in configs:
                    dt_ms, ok = run_one(c)
                    timings[c.name].append(dt_ms)
                    if not ok:
                        errors[c.name] += 1

            base_p50 = statistics.median(timings["osh-rust (JIT ON)"])
            unit = "ms / 50 runs" if w.repeat > 1 else "ms"
            print(f"{'Config':<22} {'p50 ('+unit+')':>18} {'min-max':>22} {'vs rust-JIT':>12} {'err':>5}")
            for c in configs:
                xs = timings[c.name]
                p50 = statistics.median(xs)
                lo, hi = min(xs), max(xs)
                ratio = p50 / base_p50 if base_p50 > 0 else 0.0
                per = f" ({p50/w.repeat:.2f}ms/ea)" if w.repeat > 1 else ""
                print(f"{c.name:<22} {p50:>10.2f}{per:<8} {lo:>8.2f}-{hi:<8.2f}     {ratio:>8.2f}x {errors[c.name]:>5}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
