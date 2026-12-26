#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"
export BLOOD_CACHE_MAX_GB="${BLOOD_CACHE_MAX_GB:-8}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OSH_REF="${OSH_REF:-/home/xus/code/github.com/oneshell-sh/osh}"
ZTST_ROOT="${ZTST_ROOT:-/tmp/zsh-5.9.3-ztst}"
cd "$ROOT"

BASELINE="$ROOT/scripts/coverage-baseline.json"
SUITE="ci"
REPORT_ONLY=0
WRITE_BASELINE=0
JSON_OUT=""
SELF_CHECK=0

usage() {
    cat <<'EOF'
Usage: scripts/check-coverage.sh [options]

Measure Blood code coverage in two layers:
  A. Runtime LLVM IR instrumentation coverage via `blood build --release --pgo=generate`
     + `llvm-profdata` across self-contained POSIX/Bash/Zsh/PTY workloads.
  B. Per-package unit test count floors via `blood test --list --json`.

Options:
  --baseline <path>   Baseline JSON path (default: scripts/coverage-baseline.json)
  --suite ci|full     Workload suite: ci (default, self-contained) or full (+bash/ztst)
  --report-only       Measure and report without failing on baseline regressions
  --write-baseline    Write/update baseline JSON from measured results
  --json-out <path>   Write structured JSON summary to <path>
  --self-check        Run offline positive/negative controls and exit
  -h, --help          Show this help text
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --baseline)
            [[ $# -ge 2 ]] || { echo "error: --baseline requires a path" >&2; exit 2; }
            BASELINE="$2"
            shift 2
            ;;
        --suite)
            [[ $# -ge 2 ]] || { echo "error: --suite requires ci or full" >&2; exit 2; }
            SUITE="$2"
            [[ "$SUITE" == "ci" || "$SUITE" == "full" ]] || { echo "error: --suite must be ci or full" >&2; exit 2; }
            shift 2
            ;;
        --report-only)
            REPORT_ONLY=1
            shift
            ;;
        --write-baseline)
            WRITE_BASELINE=1
            shift
            ;;
        --json-out)
            [[ $# -ge 2 ]] || { echo "error: --json-out requires a path" >&2; exit 2; }
            JSON_OUT="$2"
            shift 2
            ;;
        --self-check)
            SELF_CHECK=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "error: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

run_py_tool() {
    python3 - "$@" <<'PY'
import json
import os
import sys
from collections import Counter
from pathlib import Path

EXPECTED_PACKAGES = [
    "osh.builtins",
    "osh.core",
    "osh.hir",
    "osh.jit",
    "osh.parse",
    "osh.pattern",
    "osh.state",
    "osh.sys",
    "osh.vm",
    "osh.zle",
    "osh_cli",
]


def pct(covered: int, count: int) -> float:
    return round((100.0 * covered / count), 2) if count > 0 else 0.0


def classify_symbol(name: str) -> str | None:
    if not name.startswith("blood$"):
        return None
    body = name[6:].rsplit("$", 1)[0]
    if (
        body.startswith("std.")
        or body.startswith("regex_regex.")
        or body.startswith("regex.")
        or body.startswith("verify_")
        or body.startswith("priv._own.")
    ):
        return None
    if body.startswith("osh_osh."):
        parts = body.split(".")
        if len(parts) >= 2:
            return f"osh.{parts[1]}"
    if body.startswith("osh.runtime_osh."):
        parts = body.split(".")
        if len(parts) >= 3:
            return f"osh.{parts[2]}"
    if body.startswith("osh.sys_osh.sys."):
        return "osh.sys"
    if body.startswith("osh.jit_osh.jit."):
        return "osh.jit"
    if body.startswith("osh.zle_osh.zle."):
        return "osh.zle"
    if body.startswith("osh_cli_osh_cli.") or body.startswith("osh_cli."):
        return "osh_cli"
    raise ValueError(f"unclassified workspace blood$ symbol: {name}")


def parse_prof_show(text: str) -> dict:
    pkgs = {
        pkg: {"fn_hit": 0, "fn_total": 0, "blk_hit": 0, "blk_total": 0}
        for pkg in EXPECTED_PACKAGES
    }
    unclassified = []
    cur_name = None
    cur_fn_count = 0
    cur_blocks = None

    def flush() -> None:
        nonlocal cur_name, cur_fn_count, cur_blocks
        if cur_name is None:
            return
        try:
            pkg = classify_symbol(cur_name)
        except ValueError as exc:
            unclassified.append(str(exc))
            pkg = None
        if pkg is not None:
            counts = cur_blocks if cur_blocks is not None else [cur_fn_count]
            num_c = max(len(counts), 1)
            hit_blk = sum(1 for c in counts if c > 0)
            hit_fn = 1 if (cur_fn_count > 0 or hit_blk > 0) else 0
            d = pkgs.setdefault(pkg, {"fn_hit": 0, "fn_total": 0, "blk_hit": 0, "blk_total": 0})
            d["fn_total"] += 1
            d["fn_hit"] += hit_fn
            d["blk_total"] += num_c
            d["blk_hit"] += hit_blk
        cur_name = None
        cur_fn_count = 0
        cur_blocks = None

    for line in text.splitlines():
        if line.startswith("  ") and not line.startswith("    ") and line.rstrip().endswith(":"):
            flush()
            cur_name = line.strip()[:-1]
        elif line.startswith("    Function count:"):
            cur_fn_count = int(line.split(":", 1)[1].strip())
        elif line.startswith("    Block counts:"):
            s = line.split(":", 1)[1].strip()
            if s.startswith("[") and s.endswith("]"):
                inner = s[1:-1].strip()
                cur_blocks = [int(x.strip()) for x in inner.split(",") if x.strip()] if inner else []
        elif line.startswith("Instrumentation level:"):
            flush()
            break
    flush()

    if unclassified:
        sample = "; ".join(unclassified[:10])
        raise ValueError(f"{len(unclassified)} unclassified blood$ symbol(s): {sample}")

    return pkgs


def count_unit_tests(unit_json: dict) -> dict[str, int]:
    counts: Counter[str] = Counter()
    for ch in unit_json.get("choices") or []:
        name = ch.get("name", "")
        parts = name.split(".")
        pkg = ".".join(parts[:2]) if parts and parts[0] == "osh" and len(parts) >= 2 else (parts[0] if parts else "unknown")
        counts[pkg] += 1
    out = {pkg: int(counts.get(pkg, 0)) for pkg in EXPECTED_PACKAGES}
    for pkg, val in sorted(counts.items()):
        if pkg not in out:
            out[pkg] = int(val)
    return out


def build_summary(prof_pkgs: dict, unit_counts: dict[str, int], suite: str) -> dict:
    ws_fn_hit = 0
    ws_fn_total = 0
    ws_blk_hit = 0
    ws_blk_total = 0
    ws_units = 0
    packages_out = {}

    for pkg in sorted(set(prof_pkgs) | set(unit_counts)):
        p = prof_pkgs.get(pkg, {"fn_hit": 0, "fn_total": 0, "blk_hit": 0, "blk_total": 0})
        u = int(unit_counts.get(pkg, 0))
        ws_fn_hit += p["fn_hit"]
        ws_fn_total += p["fn_total"]
        ws_blk_hit += p["blk_hit"]
        ws_blk_total += p["blk_total"]
        ws_units += u
        packages_out[pkg] = {
            "functions": {
                "covered": p["fn_hit"],
                "count": p["fn_total"],
                "percent": pct(p["fn_hit"], p["fn_total"]),
            },
            "blocks": {
                "covered": p["blk_hit"],
                "count": p["blk_total"],
                "percent": pct(p["blk_hit"], p["blk_total"]),
            },
            "unit_tests": u,
        }

    return {
        "schema": "osh-blood-coverage-v1",
        "suite": suite,
        "workspace": {
            "functions": {
                "covered": ws_fn_hit,
                "count": ws_fn_total,
                "percent": pct(ws_fn_hit, ws_fn_total),
            },
            "blocks": {
                "covered": ws_blk_hit,
                "count": ws_blk_total,
                "percent": pct(ws_blk_hit, ws_blk_total),
            },
            "unit_tests": ws_units,
        },
        "packages": packages_out,
    }


def floor_pct(val: float, margin: float) -> float:
    return max(0.0, round(val - margin, 1))


def build_baseline(summary: dict) -> dict:
    ws = summary["workspace"]
    pkgs_base = {}
    for pkg, m in sorted(summary["packages"].items()):
        pkgs_base[pkg] = {
            "min_function_pct": floor_pct(m["functions"]["percent"], 3.5),
            "min_block_pct": floor_pct(m["blocks"]["percent"], 3.5),
            "min_unit_tests": int(m["unit_tests"]),
        }
    return {
        "schema": "osh-blood-coverage-baseline-v1",
        "suite": summary["suite"],
        "margins": {"workspace_pct": 2.0, "package_pct": 3.5},
        "workspace": {
            "min_function_pct": floor_pct(ws["functions"]["percent"], 2.0),
            "min_block_pct": floor_pct(ws["blocks"]["percent"], 2.0),
            "min_unit_tests": int(ws["unit_tests"]),
        },
        "packages": pkgs_base,
    }


def evaluate(summary: dict, baseline: dict) -> list[str]:
    errors = []
    ws = summary.get("workspace") or {}
    if (ws.get("functions") or {}).get("count", 0) <= 0:
        errors.append("zero instrumented Blood functions recorded")
        return errors

    ws_base = baseline.get("workspace") or {}
    if "min_function_pct" in ws_base:
        got = float(ws["functions"]["percent"])
        min_v = float(ws_base["min_function_pct"])
        if got < min_v:
            errors.append(f"workspace function coverage regression: {got:.2f}% < baseline {min_v:.1f}%")
    if "min_block_pct" in ws_base:
        got = float(ws["blocks"]["percent"])
        min_v = float(ws_base["min_block_pct"])
        if got < min_v:
            errors.append(f"workspace block coverage regression: {got:.2f}% < baseline {min_v:.1f}%")
    if "min_unit_tests" in ws_base:
        got_u = int(ws["unit_tests"])
        min_u = int(ws_base["min_unit_tests"])
        if got_u < min_u:
            errors.append(f"workspace unit test count regression: {got_u} < baseline {min_u}")

    pkgs = summary.get("packages") or {}
    pkgs_base = baseline.get("packages") or {}
    for pkg, base_entry in sorted(pkgs_base.items()):
        if pkg not in pkgs:
            errors.append(f"missing expected package in coverage report: {pkg}")
            continue
        m = pkgs[pkg]
        if "min_function_pct" in base_entry:
            got = float(m["functions"]["percent"])
            min_v = float(base_entry["min_function_pct"])
            if got < min_v:
                errors.append(f"package {pkg} function coverage regression: {got:.2f}% < baseline {min_v:.1f}%")
        if "min_block_pct" in base_entry:
            got = float(m["blocks"]["percent"])
            min_v = float(base_entry["min_block_pct"])
            if got < min_v:
                errors.append(f"package {pkg} block coverage regression: {got:.2f}% < baseline {min_v:.1f}%")
        if "min_unit_tests" in base_entry:
            got_u = int(m["unit_tests"])
            min_u = int(base_entry["min_unit_tests"])
            if got_u < min_u:
                errors.append(f"package {pkg} unit test count regression: {got_u} < baseline {min_u}")
    return errors


def format_table(summary: dict, baseline: dict | None) -> str:
    ws_base = (baseline or {}).get("workspace") or {}
    pk_base = (baseline or {}).get("packages") or {}
    lines = [
        f"{'Package':<16} {'Functions':>19} {'Blocks':>21} {'Tests':>7} {'Fn Min':>8}",
        "-" * 76,
    ]
    for pkg in sorted(summary["packages"]):
        m = summary["packages"][pkg]
        f_str = f"{m['functions']['percent']:5.1f}% ({m['functions']['covered']}/{m['functions']['count']})"
        b_str = f"{m['blocks']['percent']:5.1f}% ({m['blocks']['covered']}/{m['blocks']['count']})"
        min_f = pk_base.get(pkg, {}).get("min_function_pct")
        min_str = f"{min_f:5.1f}%" if min_f is not None else "    -"
        lines.append(f"{pkg:<16} {f_str:>19} {b_str:>21} {m['unit_tests']:>7} {min_str:>8}")
    lines.append("-" * 76)
    ws = summary["workspace"]
    f_str = f"{ws['functions']['percent']:5.1f}% ({ws['functions']['covered']}/{ws['functions']['count']})"
    b_str = f"{ws['blocks']['percent']:5.1f}% ({ws['blocks']['covered']}/{ws['blocks']['count']})"
    min_f = ws_base.get("min_function_pct")
    min_str = f"{min_f:5.1f}%" if min_f is not None else "    -"
    lines.append(f"{'WORKSPACE':<16} {f_str:>19} {b_str:>21} {ws['unit_tests']:>7} {min_str:>8}")
    lines.append(
        "Note: LLVM IR PGO function/block coverage excludes C11 shim (osh_sys.c) and unit-test-only paths; "
        "those are guarded by `blood test` and unit test count floors."
    )
    return "\n".join(lines)


def format_markdown(summary: dict, baseline: dict | None, errors: list[str]) -> str:
    ws_base = (baseline or {}).get("workspace") or {}
    pk_base = (baseline or {}).get("packages") or {}
    out = [
        "### Blood Code Coverage (osh-blood)",
        "",
        "| Package | Functions | Blocks | Unit Tests | Fn Min |",
        "| --- | ---: | ---: | ---: | ---: |",
    ]
    for pkg in sorted(summary["packages"]):
        m = summary["packages"][pkg]
        min_f = pk_base.get(pkg, {}).get("min_function_pct")
        min_str = f"{min_f:.1f}%" if min_f is not None else "-"
        out.append(
            f"| `{pkg}` | {m['functions']['percent']:.1f}% ({m['functions']['covered']}/{m['functions']['count']}) "
            f"| {m['blocks']['percent']:.1f}% ({m['blocks']['covered']}/{m['blocks']['count']}) "
            f"| {m['unit_tests']} | {min_str} |"
        )
    ws = summary["workspace"]
    min_f = ws_base.get("min_function_pct")
    min_str = f"{min_f:.1f}%" if min_f is not None else "-"
    out.append(
        f"| **WORKSPACE** | **{ws['functions']['percent']:.1f}%** ({ws['functions']['covered']}/{ws['functions']['count']}) "
        f"| **{ws['blocks']['percent']:.1f}%** ({ws['blocks']['covered']}/{ws['blocks']['count']}) "
        f"| **{ws['unit_tests']}** | **{min_str}** |"
    )
    out.append("")
    out.append(
        "> LLVM IR PGO function/block coverage excludes C11 shim (`osh_sys.c`) and unit-test-only paths; "
        "those are covered by `blood test` and the unit test count floors above."
    )
    if errors:
        out.append("")
        out.append("**Gate failures:**")
        for e in errors:
            out.append(f"- {e}")
    return "\n".join(out) + "\n"


def self_check() -> None:
    sample_show = """\
Counters:
  blood$osh_osh.core.ByteStr.from_bytes$abc123:
    Hash: 0x01
    Counters: 4
    Block counts: [10, 5, 0, 0]
  blood$osh.runtime_osh.vm.step_once$def456:
    Hash: 0x02
    Function count: 3
    Counters: 2
    Block counts: [3, 0]
  blood$osh.sys_osh.sys.open$111:
    Hash: 0x03
    Counters: 1
    Block counts: [1]
  blood$osh.jit_osh.jit.compile$222:
    Hash: 0x04
    Counters: 2
    Block counts: [0, 0]
  blood$osh.zle_osh.zle.render$333:
    Hash: 0x05
    Counters: 2
    Block counts: [2, 2]
  blood$osh_cli_osh_cli.main$444:
    Hash: 0x06
    Counters: 2
    Block counts: [1, 0]
  blood$std.Map.put$999:
    Hash: 0x07
    Counters: 1
    Block counts: [99]
  blood$regex_regex.match$888:
    Hash: 0x08
    Counters: 1
    Block counts: [88]
  blood$priv._own.s0ff9716726e14dff71ef06015e9a898364680d0239e256e145244$d42b69ebd8c3a51cdd47be90755bd464:
    Hash: 0x0a
    Counters: 1
    Block counts: [12]
  osh_sys_open:
    Hash: 0x09
    Counters: 1
    Block counts: [77]
Instrumentation level: IR  entry_first = 0
"""
    pkgs = parse_prof_show(sample_show)
    assert pkgs["osh.core"]["fn_hit"] == 1 and pkgs["osh.core"]["blk_hit"] == 2
    assert pkgs["osh.vm"]["fn_hit"] == 1 and pkgs["osh.vm"]["blk_hit"] == 1
    assert pkgs["osh.jit"]["fn_hit"] == 0 and pkgs["osh.jit"]["blk_total"] == 2
    assert pkgs["osh_cli"]["fn_hit"] == 1 and pkgs["osh_cli"]["blk_hit"] == 1

    # Unclassified blood$ symbol must fail loudly
    try:
        parse_prof_show("Counters:\n  blood$mystery_pkg.fn$123:\n    Counters: 1\n    Block counts: [1]\n")
        raise AssertionError("expected unclassified symbol ValueError")
    except ValueError as exc:
        assert "unclassified" in str(exc)

    unit_json = {
        "choices": [{"name": f"{pkg}.sample_test"} for pkg in EXPECTED_PACKAGES]
    }
    units = count_unit_tests(unit_json)
    summary = build_summary(pkgs, units, "ci")
    base = build_baseline(summary)
    assert evaluate(summary, base) == [], "expected passing baseline"

    bad = json.loads(json.dumps(summary))
    bad["workspace"]["functions"]["percent"] = 0.0
    assert any("workspace function coverage regression" in e for e in evaluate(bad, base))

    bad = json.loads(json.dumps(summary))
    bad["workspace"]["blocks"]["percent"] = 0.0
    assert any("workspace block coverage regression" in e for e in evaluate(bad, base))

    bad = json.loads(json.dumps(summary))
    bad["packages"]["osh.vm"]["functions"]["percent"] = 0.0
    assert any("package osh.vm function coverage regression" in e for e in evaluate(bad, base))

    bad = json.loads(json.dumps(summary))
    bad["packages"]["osh.core"]["unit_tests"] = 0
    assert any("package osh.core unit test count regression" in e for e in evaluate(bad, base))

    bad = json.loads(json.dumps(summary))
    del bad["packages"]["osh.zle"]
    assert any("missing expected package" in e and "osh.zle" in e for e in evaluate(bad, base))

    print("OK: osh-blood check-coverage self-check passed (8/8 controls)")


def main() -> None:
    cmd = sys.argv[1]
    if cmd == "self-check":
        self_check()
        return

    if cmd == "report":
        prof_show_path = Path(sys.argv[2])
        unit_json_path = Path(sys.argv[3])
        baseline_path = Path(sys.argv[4])
        suite = sys.argv[5]
        report_only = sys.argv[6] == "1"
        write_baseline = sys.argv[7] == "1"
        json_out = sys.argv[8]

        prof_pkgs = parse_prof_show(prof_show_path.read_text(encoding="utf-8", errors="replace"))
        unit_counts = count_unit_tests(json.loads(unit_json_path.read_text(encoding="utf-8")))
        summary = build_summary(prof_pkgs, unit_counts, suite)

        if json_out:
            out_p = Path(json_out)
            out_p.parent.mkdir(parents=True, exist_ok=True)
            out_p.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

        if write_baseline:
            base = build_baseline(summary)
            baseline_path.parent.mkdir(parents=True, exist_ok=True)
            baseline_path.write_text(json.dumps(base, indent=2) + "\n", encoding="utf-8")
            print(format_table(summary, base))
            print(f"\nWrote baseline to {baseline_path}")
            return

        baseline = None
        errors: list[str] = []
        if baseline_path.is_file():
            baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
            errors = evaluate(summary, baseline)
        elif not report_only:
            errors = [f"baseline file not found: {baseline_path}"]

        print(format_table(summary, baseline))

        step_summary = os.environ.get("GITHUB_STEP_SUMMARY", "")
        if step_summary:
            with open(step_summary, "a", encoding="utf-8") as fh:
                fh.write(format_markdown(summary, baseline, errors))

        if errors:
            print("\nCoverage gate findings:", file=sys.stderr)
            for e in errors:
                print(f"  FAIL: {e}", file=sys.stderr)
            if not report_only:
                sys.exit(1)
        else:
            print("\nOK: Blood code coverage and unit test floors meet baseline.")
        return

    raise SystemExit(f"unknown subcommand: {cmd}")


if __name__ == "__main__":
    main()
PY
}

if [[ "$SELF_CHECK" -eq 1 ]]; then
    run_py_tool self-check
    exit 0
fi

command -v blood >/dev/null 2>&1 || { echo "error: blood not found on PATH" >&2; exit 1; }

if [[ -z "${LLVM_PROFDATA:-}" ]]; then
    if command -v llvm-profdata >/dev/null 2>&1; then
        LLVM_PROFDATA="$(command -v llvm-profdata)"
    else
        CLANG_MAJOR="$(clang --version 2>/dev/null | sed -nE 's/.*version ([0-9]+).*/\1/p' | head -n1 || true)"
        if [[ -n "$CLANG_MAJOR" ]] && command -v "llvm-profdata-$CLANG_MAJOR" >/dev/null 2>&1; then
            LLVM_PROFDATA="$(command -v "llvm-profdata-$CLANG_MAJOR")"
        else
            LLVM_PROFDATA="$(compgen -c llvm-profdata- | sort -V | tail -n1 || true)"
            [[ -n "$LLVM_PROFDATA" ]] && LLVM_PROFDATA="$(command -v "$LLVM_PROFDATA")"
        fi
    fi
fi
if [[ -z "${LLVM_PROFDATA:-}" || ! -x "$LLVM_PROFDATA" ]]; then
    echo "error: llvm-profdata not found (install llvm package matching clang)" >&2
    exit 1
fi

TMP_DIR="$(mktemp -d "${TMPDIR:-/tmp}/osh-blood-cov.XXXXXX")"
mkdir -p "$TMP_DIR/prof"
trap 'rm -rf "$TMP_DIR"' EXIT

# Keep filename `osh-blood` so multicall dispatch treats argv[0] properly.
INST_BIN="$TMP_DIR/osh-blood"

echo "==> Building PGO-instrumented Blood release binary"
echo "    blood:         $(command -v blood)"
echo "    llvm-profdata: $LLVM_PROFDATA"
echo "    suite:         $SUITE"
blood build --release --pgo="generate=$TMP_DIR/prof" osh_cli.main -o "$INST_BIN"

export LLVM_PROFILE_FILE="$TMP_DIR/prof/cov-%4m.profraw"

assert_eq() {
    local label="$1"
    local got="$2"
    local want="$3"
    if [[ "$got" != "$want" ]]; then
        echo "SMOKE FAIL [$label]: got='$got' want='$want'" >&2
        exit 1
    fi
}

echo "==> Running Layer A coverage workload ($SUITE)"
assert_eq "posix_arith" "$("$INST_BIN" sh -c 's=0; for i in 1 2 3 4 5; do s=$((s+i)); done; echo "$s"')" "15"
assert_eq "indexed_array" "$("$INST_BIN" bash -c 'a=(one two three); echo "${a[1]}|${#a[@]}|${a[@]}"')" "two|3|one two three"
assert_eq "assoc_array" "$("$INST_BIN" bash -c 'declare -A m; m[k]=val; m[k]+=2; echo "${m[k]}|${!m[@]}"')" "val2|k"
assert_eq "regex_rematch" "$("$INST_BIN" bash -c '[[ foo123 =~ ^([a-z]+)([0-9]+)$ ]] && echo "${BASH_REMATCH[0]}|${BASH_REMATCH[1]}|${BASH_REMATCH[2]}"')" "foo123|foo|123"
assert_eq "arith_for" "$("$INST_BIN" bash -c 's=0; for ((i=1; i<=10; i++)); do ((s+=i)); done; echo "$s"')" "55"
assert_eq "brace_expand" "$("$INST_BIN" bash -c 'echo {01..04} a{b,c}d')" "01 02 03 04 abd acd"
assert_eq "read_herestring" "$(timeout 5 "$INST_BIN" bash -c 'read -d : x <<< "hello:world"; echo "$x"')" "hello"
assert_eq "read_array" "$(timeout 5 "$INST_BIN" bash -c 'read -a arr <<< "a b c"; echo "${arr[1]}|${#arr[@]}"')" "b|3"
assert_eq "param_ops" "$("$INST_BIN" bash -c 'v=hello_world; echo "${v/l/L}|${v//l/L}|${v^}|${v^^}|${v:6:5}"')" "heLlo_world|heLLo_worLd|Hello_world|HELLO_WORLD|world"
assert_eq "printf_v" "$("$INST_BIN" bash -c 'printf -v out "%s=%d" age 42; echo "$out"')" "age=42"
assert_eq "pipestatus" "$("$INST_BIN" bash -c 'false | true; echo "${PIPESTATUS[0]}|${PIPESTATUS[1]}"')" "1|0"
assert_eq "zsh_param_flags" "$("$INST_BIN" zsh -fc 'foo=hello; print -r -- "${(U)foo}|${(L)foo}|${(C)foo}"')" "HELLO|hello|Hello"
assert_eq "zsh_options" "$("$INST_BIN" zsh -fc 'setopt extendedglob; [[ foo123 = (#b)([a-z]##)([0-9]##) ]] && print -r -- "${match[1]}:${match[2]}"')" "foo:123"
case "$("$INST_BIN" --version)" in *osh-blood*) ;; *) echo "SMOKE FAIL [cli_version]" >&2; exit 1 ;; esac
case "$("$INST_BIN" version)" in *osh-blood*) ;; *) echo "SMOKE FAIL [multicall_version]" >&2; exit 1 ;; esac
case "$("$INST_BIN" sh --version)" in *osh-blood*) ;; *) echo "SMOKE FAIL [sh_version]" >&2; exit 1 ;; esac
"$INST_BIN" help >/dev/null
"$INST_BIN" shims-dir >/dev/null
"$INST_BIN" cache status >/dev/null
"$INST_BIN" doctor >/dev/null
"$INST_BIN" login-shell status >/dev/null

./scripts/diff-posix.sh "$INST_BIN"
OSH_NO_JIT=1 ./scripts/diff-posix.sh "$INST_BIN"
python3 ./scripts/run-rust-posix-tests.py --shell "$INST_BIN" --prefix sh --label "osh-blood-cov (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell "$INST_BIN" --no-jit --prefix sh --env OSH_NO_JIT=1 --label "osh-blood-cov (JIT OFF)"
python3 ./scripts/test-pty-zle.py --shell "$INST_BIN" --mode zsh --expect-ghost
python3 ./scripts/test-pty-jobctl.py --shell "$INST_BIN"
python3 ./scripts/test-pty-autosuggest.py --shell "$INST_BIN"
python3 ./scripts/test-pty-atuin.py --shell "$INST_BIN"

if [[ "$SUITE" == "full" ]]; then
    if [[ -f "$OSH_REF/scripts/run-bash-tests.py" ]]; then
        python3 "$OSH_REF/scripts/run-bash-tests.py" \
            --shell "$INST_BIN" \
            --baseline "$OSH_REF/scripts/bash-tests-baseline.json" \
            --timeout 90
    else
        echo "warning: $OSH_REF/scripts/run-bash-tests.py not found; skipping bash suite" >&2
    fi
    if [[ -f "$OSH_REF/scripts/run-ztst.py" && -d "$ZTST_ROOT/Test" && -x /usr/bin/zsh ]]; then
        SYM_DIR="$TMP_DIR/sym"
        mkdir -p "$SYM_DIR"
        cp -f "$INST_BIN" "$SYM_DIR/osh"
        python3 "$OSH_REF/scripts/run-ztst.py" \
            --osh "$SYM_DIR/osh" \
            --zsh /usr/bin/zsh \
            --ztst-dir "$ZTST_ROOT/Test" \
            --baseline "$OSH_REF/scripts/ztst-baseline.json" \
            --show-failures 0
    else
        echo "warning: upstream ztst assets not found; skipping ztst suite" >&2
    fi
fi

mapfile -t PROFRAW_FILES < <(find "$TMP_DIR/prof" -name '*.profraw' -type f | sort)
if [[ "${#PROFRAW_FILES[@]}" -eq 0 ]]; then
    echo "error: no .profraw files produced in $TMP_DIR/prof" >&2
    exit 1
fi

echo "==> Merging ${#PROFRAW_FILES[@]} profile file(s)"
"$LLVM_PROFDATA" merge -output="$TMP_DIR/merged.profdata" "${PROFRAW_FILES[@]}"
"$LLVM_PROFDATA" show --all-functions --counts "$TMP_DIR/merged.profdata" > "$TMP_DIR/prof-show.txt"

echo "==> Collecting Layer B unit test inventory"
blood test --list --json > "$TMP_DIR/unit-tests.json"

run_py_tool report "$TMP_DIR/prof-show.txt" "$TMP_DIR/unit-tests.json" "$BASELINE" "$SUITE" "$REPORT_ONLY" "$WRITE_BASELINE" "$JSON_OUT"
