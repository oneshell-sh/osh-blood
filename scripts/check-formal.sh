#!/usr/bin/env bash
set -euo pipefail

export PATH="$HOME/.blood/bin:$PATH"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

command -v everystate >/dev/null 2>&1 || {
    echo "error: everystate not found on PATH" >&2
    exit 1
}

echo "==> Checking TLA+ specs with everystate"
for spec in \
    docs/tla/ZleAsyncWatchBridge.tla \
    docs/tla/IndexedArrayMaxKey.tla \
    docs/tla/OsrArithForBridge.tla \
    docs/tla/ZshDynamicScopeTypeset.tla \
    docs/tla/Obc1CacheCoherence.tla
do
    echo "  [SPEC] $spec"
    everystate "$spec"
done

echo "==> Checking TLA+ negative-control mutants (each must exit 12)"
count=0
for cfg in docs/tla/mutants/*.cfg; do
    spec_base="$(basename "$cfg" | cut -d_ -f1)"
    spec="docs/tla/${spec_base}.tla"
    set +e
    out="$(everystate -config "$cfg" "$spec" 2>&1)"
    rc=$?
    set -e
    if [ "$rc" -ne 12 ]; then
        echo "error: mutant $cfg exited $rc instead of 12 (invariant violation)" >&2
        echo "$out" >&2
        exit 1
    fi
    echo "  [OK] $cfg failed as expected (exit 12)"
    count=$((count + 1))
done
echo "==> Verified $count negative-control mutant(s)"

if [ "${1:-}" != "--tla-only" ]; then
    echo "==> Running Blood real-code conformance & property tests"
    blood test 'osh.state.prop IndexedArrayMaxKey conforms to naive Map reference across 300 random ops'
    blood test 'osh.zle.conform ZleAsyncWatchBridge delivers hup before pruning evicted fd 10'
    blood test 'osh.jit.conform OsrArithForBridge continue runs step and break skips step'
    blood test 'osh.jit.conform OsrArithForBridge DeoptDivZero discards dirty slot writes'
    blood test 'osh.jit.prop analyze_arith_for_loop randomized 40 loops MIR == x64'
    echo "==> Running VM seeded fuzz sweep"
    blood test --engine vm --seeds 0:50 'osh.jit.OsrDeoptBridge seeded fuzzing drives lowering and codegen'
fi
