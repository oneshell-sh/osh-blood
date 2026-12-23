#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "=== [0/7] Static layer DAG & FFI boundary check ==="
check_forbidden() {
  local dir="$1"
  local pattern="$2"
  local hits
  hits="$(rg -n "$pattern" "$dir" --glob '*.blood' --glob '!*_tests.blood' | rg -v ':[0-9]+:[[:space:]]*//' || true)"
  if [ -n "$hits" ]; then
    echo "LAYER VIOLATION in $dir matching /$pattern/:"
    echo "$hits"
    exit 1
  fi
}
check_forbidden "pkg/osh/core" '\bosh\.(hir|pattern|parse|state|sys|jit|builtins|vm)\b'
check_forbidden "pkg/osh/hir" '\bosh\.(pattern|parse|state|sys|jit|builtins|vm)\b'
check_forbidden "pkg/osh/pattern" '\bosh\.(hir|parse|state|sys|jit|builtins|vm)\b'
check_forbidden "pkg/osh/parse" '\bosh\.(pattern|state|sys|jit|builtins|vm)\b'
check_forbidden "pkg/osh/state" '\bosh\.(parse|sys|jit|builtins|vm)\b'
check_forbidden "pkg/osh/runtime/builtins" '\bosh\.(vm|jit)\b'
check_forbidden "pkg/osh/jit" '\bosh\.(sys|state|pattern|parse|builtins|vm)\b'
check_forbidden "pkg/osh/sys" '\bosh\.(hir|pattern|parse|state|jit|builtins|vm)\b'
check_forbidden "pkg/osh/core" 'extern service|\bffi:'
check_forbidden "pkg/osh/hir" 'extern service|\bffi:'
check_forbidden "pkg/osh/pattern" 'extern service|\bffi:'
check_forbidden "pkg/osh/parse" 'extern service|\bffi:'
check_forbidden "pkg/osh/state" 'extern service|\bffi:'
check_forbidden "pkg/osh/runtime" 'extern service|\bffi:'
check_forbidden "app" 'extern service|\bffi:'
bad_names=""
while IFS= read -r f; do
  base="$(basename "$f")"
  case "$base" in
    *_tests.blood)
      if [[ "$base" =~ ^(w(1[7-9]|[2-9][0-9])_|wave[0-9]+|codex|challenger|audit_wave|phase[0-9]+) ]]; then
        bad_names+="$f (new wave/temp test name)"$'\n'
      fi
      ;;
    *)
      if [[ "$base" =~ ^(w[0-9]+_|wave[0-9]+|codex|challenger|audit_wave|phase[0-9]+) ]]; then
        bad_names+="$f (wave/temp production name)"$'\n'
      fi
      ;;
  esac
done < <(find app pkg -name '*.blood' | sort)
if [ -n "$bad_names" ]; then
  echo "FILENAME HYGIENE VIOLATION (use domain-based filenames):"
  printf "%s" "$bad_names"
  exit 1
fi
echo "ok: layer DAG, FFI boundaries, and filename hygiene clean"

echo "=== [1/7] blood check ==="
blood check

echo "=== [2/7] blood test ==="
blood test

echo "=== [3/7] blood build --release --lto thin ==="
blood build --release --lto thin osh_cli.main -o ./osh-blood-release

echo "=== [4/7] Wave 2 live smoke checks ==="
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
echo "ok: 10/10 Wave 2 smoke checks passed"

echo "=== [5/7] diff-posix.sh (65 cases, JIT ON & OFF) ==="
./scripts/diff-posix.sh ./osh-blood-release
OSH_NO_JIT=1 ./scripts/diff-posix.sh ./osh-blood-release

echo "=== [6/7] run-rust-posix-tests.py (33 cases, JIT ON & OFF) ==="
python3 ./scripts/run-rust-posix-tests.py --shell ./osh-blood-release --prefix sh --label "osh-blood (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell ./osh-blood-release --no-jit --prefix sh --env OSH_NO_JIT=1 --label "osh-blood (JIT OFF)"

echo "=== [7/7] GNU Bash 5.3 POSIX focus subset (9 suites) ==="
python3 /home/xus/code/github.com/oneshell-sh/osh/scripts/run-bash-tests.py \
  --shell "$ROOT/osh-blood-release" \
  --no-baseline --timeout 10 \
  invert strip posix2 posixpat tilde quote posixexp2 case set-e

echo "=== GATE COMPLETE ==="
