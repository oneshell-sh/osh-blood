# Contributing to `osh-blood`

Thank you for contributing to `osh-blood`. Building from source requires Blood `0.0.26` (pinned in `workspace.blood`), Clang 16 or newer, `ripgrep`, and Python 3.

Before opening a pull request, keep changes within the strict package boundaries below, avoid adding FFI or `std.Unsafe` outside `osh/sys` and `osh/jit`, keep production `.blood` files at or below `720` lines, and avoid production `.unwrap(` calls. See [docs/architecture.md](docs/architecture.md) for the full dependency DAG and design invariants.

## Workspace layout

| Package | Path | Responsibility |
| --- | --- | --- |
| `osh` | `osh/core`, `osh/hir`, `osh/pattern`, `osh/parse`, `osh/state` | Pure frontend, typed HIR, pattern/ERE bridge, multi-dialect parser, and shell state (zero FFI) |
| `osh.sys` | `osh/sys` | Isolated OS syscall boundary (`osh_sys.c`), typed effect services, and test mocks (FFI #1) |
| `osh.jit` | `osh/jit` | Pure-Blood MIR, optimization passes, x86-64/ARM64 codegen, and W^X `CodeArena` (`osh_jit.c`, FFI #2) |
| `osh.zle` | `osh/zle` | Pure-Blood interactive line editor, keymaps, syntax highlighting, and completion UI (zero FFI) |
| `osh.runtime` | `osh/runtime/builtins`, `osh/runtime/vm` | Builtins, 36 Zsh modules, Tier-1 bytecode VM, OBC1 v5 cache, and OSR bridge (zero FFI) |
| `osh-cli` | `app/` | Thin multicall CLI wiring Live capability handlers, RC startup, and interactive PTY loop |

## Structural rules

- **Acyclic layering.** Dependencies flow strictly upward (`osh.core` at the base, `osh.vm` and `osh-cli` at the top).
- **FFI confinement.** Only `osh/sys` and `osh/jit` may declare FFI symbols or use `std.Unsafe`.
- **Capability scoping.** `provide { ... }` handlers live only in `app/`, `osh/sys/` test mocks, and `*_tests.blood` files.
- **File size and safety.** Every `.blood` file must stay at `<= 720` lines with zero `.unwrap(` calls in non-test production code.

## Verification

Run the local verification suite from the repository root:

```sh
export PATH="$HOME/.blood/bin:$PATH"
export BLOOD_CACHE_MAX_GB="${BLOOD_CACHE_MAX_GB:-16}"

blood pkg fetch
blood check
blood lint
blood test
bash scripts/check-parity-gate.sh
bash scripts/check-formal.sh
bash scripts/check-coverage.sh --baseline scripts/coverage-baseline.json
```

`scripts/check-parity-gate.sh` runs all static guardrails, `blood lint`, `blood check`, `blood test`, release build, live PTY suites, POSIX differential tests, GNU Bash 5.3 upstream tests, and Zsh 5.9.3 differential/upstream suites.
