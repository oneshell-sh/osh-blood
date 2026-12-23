#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "=== [1/6] blood check ==="
blood check

echo "=== [2/6] blood test ==="
blood test

echo "=== [3/6] blood build --release --lto thin ==="
blood build --release --lto thin osh.main -o ./osh-blood-release

echo "=== [4/6] diff-posix.sh (65 cases, JIT ON & OFF) ==="
./scripts/diff-posix.sh ./osh-blood-release
OSH_NO_JIT=1 ./scripts/diff-posix.sh ./osh-blood-release

echo "=== [5/6] run-rust-posix-tests.py (33 cases, JIT ON & OFF) ==="
python3 ./scripts/run-rust-posix-tests.py --shell ./osh-blood-release --prefix sh --label "osh-blood (JIT ON)"
python3 ./scripts/run-rust-posix-tests.py --shell ./osh-blood-release --no-jit --prefix sh --env OSH_NO_JIT=1 --label "osh-blood (JIT OFF)"

echo "=== [6/6] GNU Bash 5.3 POSIX focus subset (9 suites) ==="
python3 /home/xus/code/github.com/oneshell-sh/osh/scripts/run-bash-tests.py \
  --shell "$ROOT/osh-blood-release" \
  --no-baseline --timeout 10 \
  invert strip posix2 posixpat tilde quote posixexp2 case set-e

echo "=== GATE COMPLETE ==="
