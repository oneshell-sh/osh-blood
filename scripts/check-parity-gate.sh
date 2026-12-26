#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"
export BLOOD_CACHE_MAX_GB="${BLOOD_CACHE_MAX_GB:-8}"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OSH_REF="${OSH_REF:-/home/xus/code/github.com/oneshell-sh/osh}"
ZTST_ROOT="${ZTST_ROOT:-/tmp/zsh-5.9.3-ztst}"
cd "$ROOT"

TMP_DIRS=()
cleanup() {
  for d in "${TMP_DIRS[@]:-}"; do
    if [ -n "$d" ] && [ -e "$d" ]; then
      rm -rf "$d"
    fi
  done
}
trap cleanup EXIT

echo "=== [0/7] Static layer DAG, FFI/provide guardrails, LOC, unwrap, hygiene, and blood lint ==="
check_forbidden() {
  local dir="$1"
  local pattern="$2"
  local extra_glob="${3:-}"
  if [ ! -d "$dir" ]; then
    echo "MISSING DIR: $dir"
    exit 1
  fi
  local hits
  if [ -n "$extra_glob" ]; then
    hits="$(rg -n "$pattern" "$dir" --glob '*.blood' --glob "$extra_glob" | rg -v ':[0-9]+:[[:space:]]*//' || true)"
  else
    hits="$(rg -n "$pattern" "$dir" --glob '*.blood' --glob '!*_tests.blood' | rg -v ':[0-9]+:[[:space:]]*//' || true)"
  fi
  if [ -n "$hits" ]; then
    echo "LAYER VIOLATION in $dir matching /$pattern/:"
    echo "$hits"
    exit 1
  fi
}

# Layer DAG boundaries
check_forbidden "osh/core" '\bosh\.(hir|pattern|parse|state|sys|jit|builtins|vm|zle)\b'
check_forbidden "osh/hir" '\bosh\.(pattern|parse|state|sys|jit|builtins|vm|zle)\b'
check_forbidden "osh/pattern" '\bosh\.(hir|parse|state|sys|jit|builtins|vm|zle)\b'
check_forbidden "osh/parse" '\bosh\.(pattern|state|sys|jit|builtins|vm|zle)\b'
check_forbidden "osh/state" '\bosh\.(parse|sys|jit|builtins|vm|zle)\b'
check_forbidden "osh/runtime/builtins" '\bosh\.(vm|jit|zle)\b'
check_forbidden "osh/zle" '\bosh\.(vm|jit|builtins)\b'
check_forbidden "osh/jit" '\bosh\.(sys|state|pattern|parse|builtins|vm|zle)\b'
check_forbidden "osh/sys" '\bosh\.(hir|pattern|parse|state|jit|builtins|vm|zle)\b'

# FFI / Unsafe confinement (allowed ONLY in osh/sys and osh/jit)
for dir in app osh/core osh/hir osh/pattern osh/parse osh/state osh/runtime osh/zle; do
  check_forbidden "$dir" 'std\.Unsafe|@export|@c_fn|extern service|\bffi:' '*.blood'
done

# #5465 guardrail: `provide { ... }` forbidden in non-test production files under library/VM layers
for dir in osh/core osh/hir osh/pattern osh/parse osh/state osh/runtime osh/zle osh/jit; do
  check_forbidden "$dir" '\bprovide\s*\{'
done

# Line-count cap (<= 720 lines per .blood file)
long_files="$(find app osh -name '*.blood' -exec wc -l {} + | awk '$1 > 720 && $2 != "total" { print }')"
if [ -n "$long_files" ]; then
  echo "FILE LENGTH VIOLATION (> 720 lines):"
  echo "$long_files"
  exit 1
fi

# Zero `.unwrap(` calls in non-test production files
unwrap_hits="$(rg -n '\.unwrap\(' app osh --glob '*.blood' --glob '!*_tests.blood' || true)"
if [ -n "$unwrap_hits" ]; then
  echo "PRODUCTION .unwrap( VIOLATION:"
  echo "$unwrap_hits"
  exit 1
fi

# Filename, symbol, test-title, and non-test comment hygiene
python3 - <<'PY'
import re
import sys
from pathlib import Path

bad_name_pat = re.compile(r'^(?:w\d+_|wave\d*|codex|claude|gemini|challenger|audit_wave|phase\d+|finding\d+)', re.IGNORECASE)
bad_tok_pat = re.compile(r'\b(?:w\d{2,}|wave\d*|codex|claude|gemini|challenger|audit_wave|phase\d+|finding\d+)\b', re.IGNORECASE)
def_pat = re.compile(r'\b(?:fn|mod|struct|enum)\s+([A-Za-z_][A-Za-z0-9_]*)')
title_pat = re.compile(r'^\s*test\s+"([^"]*)"')

violations = []
for base in ("app", "osh"):
    for p in sorted(Path(base).rglob("*.blood")):
        if bad_name_pat.search(p.name):
            violations.append(f"FILENAME {p}")
        is_test = p.name.endswith("_tests.blood")
        is_arm64 = str(p).startswith("osh/jit/arm64")
        for idx, line in enumerate(p.read_text(errors="replace").splitlines(), 1):
            code_part = line.split("//", 1)[0] if is_arm64 else line
            for m in def_pat.finditer(code_part):
                if bad_tok_pat.search(m.group(1)):
                    violations.append(f"SYMBOL {p}:{idx}: {m.group(1)}")
            mt = title_pat.match(line)
            if mt and bad_tok_pat.search(mt.group(1)):
                violations.append(f"TEST_TITLE {p}:{idx}: {mt.group(1)}")
            if not is_test and not is_arm64:
                ci = line.find("//")
                if ci != -1 and bad_tok_pat.search(line[ci:]):
                    violations.append(f"COMMENT {p}:{idx}: {line[ci:].strip()[:100]}")

if violations:
    print("HYGIENE VIOLATIONS:")
    for v in violations[:40]:
        print(" ", v)
    sys.exit(1)
PY

# `blood lint` clean check (warnings == 0, errors == 0)
LINT_DIR="$(mktemp -d /tmp/osh-gate-lint.XXXXXX)"
TMP_DIRS+=("$LINT_DIR")
LINT_LOG="$LINT_DIR/blood-lint.log"
set +e
blood lint >"$LINT_LOG" 2>&1
LINT_RC=$?
set -e
python3 - "$LINT_LOG" "$LINT_RC" <<'PY'
import re
import sys
from collections import Counter
from pathlib import Path

log = Path(sys.argv[1]).read_text(errors="replace")
rc = int(sys.argv[2])
sev = Counter()
cats = Counter()
hard_errors = []
for line in log.splitlines():
    m = re.search(r'\b(error|warning|advice)\s+lint\[([^\]]+)\]', line)
    if m:
        sev[m.group(1)] += 1
        cats[(m.group(1), m.group(2))] += 1
    elif re.match(r'^(?:error|fatal)\b', line.strip()):
        hard_errors.append(line)

print(f"blood lint: errors={sev['error']} warnings={sev['warning']} advice={sev['advice']} (rc={rc})")
if rc != 0 or hard_errors or sev["error"] > 0 or sev["warning"] > 0:
    if rc != 0 and not hard_errors and sev["error"] == 0 and sev["warning"] == 0:
        for line in log.splitlines()[:20]:
            print("  LINT:", line)
    for e in hard_errors[:10]:
        print("  HARD ERROR:", e)
    for (s, k), n in cats.most_common():
        if s in ("error", "warning"):
            print(f"  {n:5d}  {s}  {k}")
    sys.exit(1)
PY

echo "ok: static layer DAG, FFI/provide guardrails, LOC, unwrap, hygiene, and blood lint clean"

echo "=== [1/7] blood check ==="
blood check

echo "=== [2/7] blood test (full workspace) ==="
blood test

echo "=== [3/7] blood build --release --lto full ==="
blood build --release --lto full osh_cli.main -o ./osh-blood-release

echo "=== [4/7] Live array/expansion smoke & PTY regressions ==="
assert_eq() {
  local label="$1"
  local got="$2"
  local want="$3"
  if [ "$got" != "$want" ]; then
    echo "SMOKE FAIL [$label]: got='$got' want='$want'"
    exit 1
  fi
}
assert_eq "indexed_array" "$(./osh-blood-release bash -c 'a=(one two three); echo "${a[1]}|${#a[@]}|${a[@]}"')" "two|3|one two three"
assert_eq "assoc_array" "$(./osh-blood-release bash -c 'declare -A m; m[k]=val; m[k]+=2; echo "${m[k]}|${!m[@]}"')" "val2|k"
assert_eq "regex_rematch" "$(./osh-blood-release bash -c '[[ foo123 =~ ^([a-z]+)([0-9]+)$ ]] && echo "${BASH_REMATCH[0]}|${BASH_REMATCH[1]}|${BASH_REMATCH[2]}"')" "foo123|foo|123"
assert_eq "arith_for" "$(./osh-blood-release bash -c 's=0; for ((i=1; i<=10; i++)); do ((s+=i)); done; echo "$s"')" "55"
assert_eq "brace_expand" "$(./osh-blood-release bash -c 'echo {01..04} a{b,c}d')" "01 02 03 04 abd acd"
assert_eq "read_herestring" "$(timeout 5 ./osh-blood-release bash -c 'read -d : x <<< "hello:world"; echo "$x"')" "hello"
assert_eq "read_array" "$(timeout 5 ./osh-blood-release bash -c 'read -a arr <<< "a b c"; echo "${arr[1]}|${#arr[@]}"')" "b|3"
assert_eq "param_ops" "$(./osh-blood-release bash -c 'v=hello_world; echo "${v/l/L}|${v//l/L}|${v^}|${v^^}|${v:6:5}"')" "heLlo_world|heLLo_worLd|Hello_world|HELLO_WORLD|world"
assert_eq "printf_v" "$(./osh-blood-release bash -c 'printf -v out "%s=%d" age 42; echo "$out"')" "age=42"
assert_eq "pipestatus" "$(./osh-blood-release bash -c 'false | true; echo "${PIPESTATUS[0]}|${PIPESTATUS[1]}"')" "1|0"

python3 ./scripts/test-pty-zle.py --shell ./osh-blood-release --mode zsh --expect-ghost
python3 ./scripts/test-pty-jobctl.py --shell ./osh-blood-release
python3 ./scripts/test-pty-autosuggest.py --shell ./osh-blood-release
python3 ./scripts/test-pty-atuin.py --shell ./osh-blood-release
echo "ok: live smoke & PTY regressions passed"

echo "=== [5/7] diff-posix.sh & run-rust-posix-tests.py (JIT ON & OFF) + 5/5 recorded scripts ==="
./scripts/diff-posix.sh ./osh-blood-release
OSH_NO_JIT=1 ./scripts/diff-posix.sh ./osh-blood-release
python3 ./scripts/run-rust-posix-tests.py --shell ./osh-blood-release --prefix sh --label "osh-blood (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell ./osh-blood-release --no-jit --prefix sh --env OSH_NO_JIT=1 --label "osh-blood (JIT OFF)"

python3 - "$ROOT/osh-blood-release" "$OSH_REF/crates/osh/tests/scripts" <<'PY'
import subprocess
import sys
from pathlib import Path

bin_path = sys.argv[1]
scripts_dir = Path(sys.argv[2])
cases = [
    ("zsh", "functions.zsh"),
    ("bash", "functions.bash"),
    ("bash", "lookup.bash"),
    ("bash", "nested_lines.bash"),
    ("bash", "params.bash"),
]
failed = []
for dialect, script in cases:
    no_rc = "--norc" if dialect == "bash" else "-f"
    expected = (scripts_dir / f"{script}.out").read_text()
    p = subprocess.run(
        [bin_path, dialect, no_rc, script],
        cwd=scripts_dir,
        env={"PATH": "/usr/bin:/bin"},
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=15,
    )
    if p.stdout != expected:
        failed.append((dialect, script, p.returncode, len(p.stdout), len(expected)))
    else:
        print(f"PASS recorded script: {dialect} {script}")
if failed:
    for d, s, rc, gl, el in failed:
        print(f"FAIL recorded script: {d} {s} (rc={rc}, got_len={gl}, exp_len={el})")
    sys.exit(1)
PY

echo "=== [6/7] GNU Bash 5.3 upstream suite (86/86, --timeout 90, gated by bash-tests-baseline.json) ==="
python3 "$OSH_REF/scripts/run-bash-tests.py" \
  --shell "$ROOT/osh-blood-release" \
  --baseline "$OSH_REF/scripts/bash-tests-baseline.json" \
  --timeout 90

echo "=== [7/7] Upstream Zsh 5.9.3 (65/65) & Diff Zsh (1,454/1,454) ==="
SYM_DIR="$(mktemp -d /tmp/osh-gate-sym.XXXXXX)"
TMP_DIRS+=("$SYM_DIR")
cp -f "$ROOT/osh-blood-release" "$SYM_DIR/osh"

python3 "$OSH_REF/scripts/run-upstream-ztst.py" \
  --ztst-root "$ZTST_ROOT" \
  --osh "$SYM_DIR/osh" \
  --zsh /usr/bin/zsh \
  --continue \
  --show-failures 0 \
  --baseline "$OSH_REF/scripts/ztst-upstream-baseline.json"

python3 "$OSH_REF/scripts/run-ztst.py" \
  --osh "$SYM_DIR/osh" \
  --zsh /usr/bin/zsh \
  --ztst-dir "$ZTST_ROOT/Test" \
  --baseline "$OSH_REF/scripts/ztst-baseline.json" \
  --show-failures 0

echo "=== GATE COMPLETE ==="
