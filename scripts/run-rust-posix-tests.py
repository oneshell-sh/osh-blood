#!/usr/bin/env python3
"""Run pure POSIX sh/dash cases ported from Rust osh's integration test suites.

Sources in oneshell-sh/osh/crates/osh/tests/:
- audit_wave2_posix.rs
- audit_wave3_posix.rs
- wave5_posix_and_bash.rs
- osr_test_command_parity.rs
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from dataclasses import dataclass
from typing import Callable


@dataclass
class Case:
    suite: str
    name: str
    args: list[str]
    env: dict[str, str]
    stdin: bytes
    check: Callable[[subprocess.CompletedProcess[bytes]], tuple[bool, str]]


def ok_stdout(expected: str) -> Callable[[subprocess.CompletedProcess[bytes]], tuple[bool, str]]:
    def _check(res: subprocess.CompletedProcess[bytes]) -> tuple[bool, str]:
        out = res.stdout.decode(errors="replace")
        if res.returncode != 0:
            return False, f"rc={res.returncode} stderr={res.stderr.decode(errors='replace')!r}"
        if out != expected:
            return False, f"stdout={out!r} expected={expected!r}"
        return True, ""
    return _check


def fail_no_after(res: subprocess.CompletedProcess[bytes]) -> tuple[bool, str]:
    out = res.stdout.decode(errors="replace")
    if res.returncode == 0:
        return False, f"expected nonzero rc, got 0 (stdout={out!r})"
    if "AFTER" in out:
        return False, f"should abort before AFTER, got stdout={out!r}"
    return True, ""


def build_cases() -> list[Case]:
    huge = "x" * (72 * 1024)
    medium = "medium_payload_longer_than_22_bytes"
    read_input = f"short\n{medium}\n\n{huge}\ntail\n".encode()
    read_expected = f"5\n{len(medium)}\n0\n{len(huge)}\n4\n"

    cases = [
        # --- audit_wave2_posix.rs ---
        Case(
            "wave2_posix", "bad_o_exits_2",
            ["-o", "nosuchopt", "-c", "echo hi"], {}, b"",
            lambda r: (r.returncode == 2, f"rc={r.returncode} expected=2"),
        ),
        Case(
            "wave2_posix", "isolate_path_peers",
            ["-c", 'PATH=/usr/bin:/bin; path=p; cdpath=c; fpath=f; manpath=m; mailpath=l; echo "$PATH|$path|$cdpath|$fpath|$manpath|$mailpath"'],
            {}, b"",
            ok_stdout("/usr/bin:/bin|p|c|f|m|l\n"),
        ),
        Case(
            "wave2_posix", "posix_flags_empty",
            ["-c", 'echo "$-"'], {}, b"",
            lambda r: (
                r.returncode == 0 and all(ch not in r.stdout.decode() for ch in "59Fyb"),
                f"rc={r.returncode} stdout={r.stdout!r}",
            ),
        ),
        Case(
            "wave2_posix", "posix_flags_f",
            ["-c", 'set -f; echo "$-"'], {}, b"",
            lambda r: (
                r.returncode == 0 and "f" in r.stdout.decode() and all(ch not in r.stdout.decode() for ch in "59Fyb"),
                f"rc={r.returncode} stdout={r.stdout!r}",
            ),
        ),
        Case(
            "wave2_posix", "posix_flags_euf",
            ["-c", 'set -euf; echo "$-"'], {}, b"",
            lambda r: (
                r.returncode == 0 and all(c in r.stdout.decode() for c in "efu") and all(ch not in r.stdout.decode() for ch in "59Fyb"),
                f"rc={r.returncode} stdout={r.stdout!r}",
            ),
        ),
        Case("wave2_posix", "abort_shift_99", ["-c", "shift 99; echo AFTER"], {}, b"", fail_no_after),
        Case("wave2_posix", "abort_set_bad_opt", ["-c", "set -o nosuchopt; echo AFTER"], {}, b"", fail_no_after),
        Case("wave2_posix", "abort_set_bad_flag", ["-c", "set -Z; echo AFTER"], {}, b"", fail_no_after),
        Case("wave2_posix", "abort_unset_readonly", ["-c", "readonly r=1; unset r; echo AFTER"], {}, b"", fail_no_after),
        Case("wave2_posix", "abort_export_bad_name", ["-c", "export 1bad=2; echo AFTER"], {}, b"", fail_no_after),
        Case("wave2_posix", "abort_readonly_bad_name", ["-c", "readonly 1bad=2; echo AFTER"], {}, b"", fail_no_after),
        Case("wave2_posix", "abort_eval_syntax", ["-c", 'eval "("; echo AFTER'], {}, b"", fail_no_after),
        Case(
            "wave2_posix", "command_suppress_shift",
            ["-c", "command shift 99; echo AFTER"], {}, b"",
            ok_stdout("AFTER\n"),
        ),
        Case(
            "wave2_posix", "return_mask_u8",
            ["-c", "f() { return 257; }; f; echo $?"], {}, b"",
            ok_stdout("1\n"),
        ),
        # --- audit_wave3_posix.rs ---
        Case(
            "wave3_posix", "eval_syntax_rc_2",
            ["-c", 'eval "("; echo AFTER'], {}, b"",
            lambda r: (r.returncode == 2 and b"AFTER" not in r.stdout, f"rc={r.returncode} stdout={r.stdout!r}"),
        ),
        Case(
            "wave3_posix", "eval_subshell_continues",
            ["-c", 'eval "(exit 2)"; echo AFTER:$?'], {}, b"",
            ok_stdout("AFTER:2\n"),
        ),
        # --- wave5_posix_and_bash.rs ---
        Case(
            "wave5_posix", "word_fast_path",
            ["-c", "printf '%s\\n' \"~[foo]\"\nprintf '%s\\n' \"'\"\nprintf '%s\\n' \"$((10 + 12))\"\nIFS=2\nset -- $((10 + 12))\nprintf '%s|%s\\n' \"$1\" \"$2\"\nprintf '%s\\n' '*.rs'\n"],
            {}, b"",
            ok_stdout("~[foo]\n'\n22\n|\n*.rs\n"),
        ),
        Case(
            "wave5_posix", "read_scratch_72kb",
            ["-c", 'while IFS= read -r line; do printf \'%s\\n\' "${#line}"; done'],
            {}, read_input,
            ok_stdout(read_expected),
        ),
    ]

    # --- osr_test_command_parity.rs (pure POSIX subset) ---
    osr_cases = [
        ("sum_bracket", "s=0; i=0; while [ $i -lt 60 ]; do s=$((s + i)); i=$((i+1)); done; echo $s", "1770\n"),
        ("sum_test", "s=0; i=0; while test $i -lt 60; do s=$((s+i)); i=$((i+1)); done; echo $s", "1770\n"),
        ("toggle_str", r'x=a; i=0; while [ $i -lt 60 ]; do if [ "$x" = a ]; then x=b; else x=a; fi; i=$((i+1)); done; echo $x', "a\n"),
        ("empty_z_bang", r'x=; i=0; n=0; while [ $i -lt 60 ]; do [ -z "$x" ] && n=$((n+1)); [ ! $i -gt 9 ] || n=$((n+100)); i=$((i+1)); done; echo "$n"', "5060\n"),
        ("leading_zero_lt", 'x=007; i=0; n=0; while [ $i -lt 60 ]; do [ $x -lt 8 ] && n=$((n+1)); i=$((i+1)); done; echo "$n"', "60\n"),
        ("empty_unquoted_eq", 'x=; i=0; n=0; while [ $i -lt 60 ]; do [ $x = a ]; n=$((n+$?)); i=$((i+1)); done; echo "$n"', "120\n"),
        ("star_literal_cmp", 'x=\'*\'; i=0; n=0; while [ $i -lt 60 ]; do [ $x = \'*\' ]; n=$((n+$?)); i=$((i+1)); done; echo "$n"', "120\n"),
        ("glob_not_in_bracket", r'x=ab; i=0; n=0; while [ $i -lt 60 ]; do [ "$x" = \'a*\' ]; n=$((n+$?)); i=$((i+1)); done; echo "$n"', "60\n"),
        ("non_int_gt", 'x=1.5; i=0; n=0; while [ $i -lt 60 ]; do [ $x -gt 1 ]; n=$((n+$?)); i=$((i+1)); done; echo "$n"', "120\n"),
        ("func_return_in_loop", r'f() { [ $1 -gt 5 ] && return 3; [ "$1" = 2 ]; }; n=0; i=0; while [ $i -lt 60 ]; do f $i; n=$((n+$?)); i=$((i+1)); done; echo "$n"', "167\n"),
        ("or_flag_compound", 'n=0; i=0; while [ $i -lt 60 ]; do [ $((i%3)) -eq 0 -o $i -gt 50 ] && n=$((n+1)); i=$((i+1)); done; echo "$n"', "26\n"),
        ("unquoted_n_becomes_empty", 'n=0; x=5; i=0; while [ $i -lt 60 ]; do [ -n $x ] && n=$((n+1)); [ $i -eq 45 ] && x=; i=$((i+1)); done; echo "$n"', "60\n"),
        ("int_becomes_nonint", 'n=0; x=5; i=0; while [ $i -lt 60 ]; do [ $x -eq 5 ] && n=$((n+1)); [ $i -eq 45 ] && x=q; i=$((i+1)); done; echo "$n"', "46\n"),
        ("octal_literal_decimal_eq", 'n=0; i=0; while [ $i -lt 60 ]; do [ 010 -eq 10 ] && n=$((n+1)); i=$((i+1)); done; echo "$n"', "60\n"),
        ("ifs_digit_split_bracket", 'n=0; IFS=3; i=0; while [ $i -lt 60 ]; do [ $i -lt 40 ]; n=$((n+$?)); i=$((i+1)); done; echo "$n"', "0\n"),
    ]
    for name, script, expected in osr_cases:
        cases.append(Case("osr_test_parity", name, ["-c", script], {}, b"", ok_stdout(expected)))
    return cases


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--shell", required=True, help="Shell binary path")
    parser.add_argument("--prefix", nargs="*", default=[], help="Extra prefix args (e.g., sh)")
    parser.add_argument("--no-jit", action="store_true", help="Pass --no-jit before prefix args")
    parser.add_argument("--env", action="append", default=[], help="Extra KEY=VAL env entries")
    parser.add_argument("--label", default="", help="Label for output")
    args = parser.parse_args()

    extra_env = dict(os.environ)
    extra_env["OSH_NO_CACHE"] = "1"
    for item in args.env:
        k, v = item.split("=", 1)
        extra_env[k] = v

    prefix_args = (["--no-jit"] if args.no_jit else []) + list(args.prefix)

    cases = build_cases()
    passed = 0
    failed = 0
    label = args.label or args.shell
    print(f"=== {label} ({len(cases)} shared Rust POSIX cases) ===")
    for c in cases:
        env = dict(extra_env)
        env.update(c.env)
        res = subprocess.run(
            [args.shell, *prefix_args, *c.args],
            input=c.stdin,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
            timeout=15,
        )
        ok, msg = c.check(res)
        if ok:
            passed += 1
        else:
            failed += 1
            print(f"  FAIL [{c.suite}] {c.name}: {msg}")
    print(f"SUMMARY [{label}]: passed={passed} failed={failed} total={len(cases)}")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
