#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"
export BLOOD_CACHE_MAX_GB="${BLOOD_CACHE_MAX_GB:-8}"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OSH_REF="${OSH_REF:-$ROOT/../osh}"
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

echo "=== [0/7] Static structural guardrails and blood lint ==="
bash "$ROOT/scripts/check-structure.sh" "$ROOT"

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
