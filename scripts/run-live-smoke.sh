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

./scripts/diff-posix.sh "$BIN"
OSH_NO_JIT=1 ./scripts/diff-posix.sh "$BIN"
python3 ./scripts/run-rust-posix-tests.py --shell "$BIN" --prefix sh --label "${LABEL_PREFIX} (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell "$BIN" --no-jit --prefix sh --env OSH_NO_JIT=1 --label "${LABEL_PREFIX} (JIT OFF)"
python3 ./scripts/test-pty-zle.py --shell "$BIN" --mode zsh --expect-ghost
python3 ./scripts/test-pty-jobctl.py --shell "$BIN"
python3 ./scripts/test-pty-autosuggest.py --shell "$BIN"
python3 ./scripts/test-pty-atuin.py --shell "$BIN"
