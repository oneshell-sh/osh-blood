# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `101 / 101` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `fork`, `waitpid`, `stat`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining).
  - Three exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge` — all `Proved`) plus 8 negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials) and native x86-64 `@inline verify.property` (`raw` vs `opt` vs native JIT, `150` trials) with `verify.ReachTracker` proving non-vacuity for `ok_exit`, `deopt_div_zero`, `spilled_slots_gt_6`, and `untaken_branch_clean_dirty_bit`.
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2 tests: sparse indexed/assoc arrays, negative indices, `-l`/`-u`, namerefs, Bash parser (`[[ ]]`, `(( ))`, `for (( ))`, `<<<`, `<(...)`/`>(...)`, `${v/p/r}`, `${v^}`, `${v:o:l}`), ERE `pkg/regex` captures, extglob, brace expansion, `read` flags, `printf -v`, `declare`, `shopt`, `pushd`/`popd`/`dirs`.
- Native binary: `1,561.4 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`1,561.4 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | 6 / 86 (`array2`, `extglob2`, `invert`, `posixpat`, `precedence`, `strip`; 3 timeouts: `getopts`, `jobs`, `read`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 2 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `1.77 / 0.75 / 0.69`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 41.46 ms (`0.83`/ea) | **23.76 ms** (`0.48`/ea) | **0.57×** (`1.74×` faster) | 27.19 ms | 38.81 ms |
| `B2_arith_loop_200k` | 2.17 ms (`2.08–2.26`) | **1.41 ms** (`1.26–1.45`) | **0.65×** (`1.54×` faster) | 138.96 ms | 358.82 ms |
| `B3_branch_loop_50k` | 2.19 ms (`2.00–2.36`) | **1.24 ms** (`1.13–1.51`) | **0.57×** (`1.77×` faster) | 75.74 ms | 177.43 ms |
| `B4_func_calls_10k` | 1.59 ms (`1.42–1.99`) | **0.81 ms** (`0.68–0.93`) | **0.51×** (`1.96×` faster) | 9.35 ms | 31.38 ms |
| `B5_glob_trim_20k` | **2.22 ms** (`2.02–2.41`) | 67.79 ms (`67.53–75.19`) | 30.51× slower | 24.52 ms | 66.08 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.74 ms (`4.59–5.60`) | **3.87 ms** (`3.80–4.96`) | **0.82×** (`1.22×` faster) | 2.04 ms | 4.13 ms |

Known Wave 2 Tier-1 regression to fix in Wave 3: `osh-blood` `JIT OFF` slowed ~2× (`B2`: `237.86 → 477.49 ms`) due to unconditional nameref lookup and per-`VarCell` empty array map handling on scalar variables.

See [docs/parity-roadmap.md](docs/parity-roadmap.md) for the 7-wave plan covering Bash 5.3, Zsh 5.9.3, 26 Zsh modules, `osh.zle`, and ARM64 / string-glob JIT lowering.

## Requirements

- Blood `0.0.19` (`toolchain: "0.0.19"` pinned in `workspace.blood`).
- Clang 16+ on Linux x86-64 / macOS arm64 (Tier-2 JIT currently targets x86-64; other architectures fall back cleanly to Tier-1 via `JitRuntime.arch_supported()`).

## Quick Start

```sh
export PATH="$HOME/.blood/bin:$PATH"

blood check
blood test
blood build osh_cli.main -o ./osh-blood
./scripts/diff-posix.sh ./osh-blood
OSH_NO_JIT=1 ./scripts/diff-posix.sh ./osh-blood
```

## Documentation

- [docs/architecture.md](docs/architecture.md) — 10-package dependency DAG, FR-to-DP matrix, Tier-2 JIT pipeline, and Blood-vs-Rust design mapping.

## Next Milestones

1. Port the x86-64 encoder/codegen pattern to ARM64 (`arm64.blood`).
2. Extend `osh.jit` OSR coverage to hot functions, `for` loops, and string/glob helpers.
3. Add Bash 5.3 and Zsh 5.9.3 frontend/option/expansion parity (`DialectId.Bash`, `DialectId.Zsh`).
4. Integrate Blood's pure `pkg/regex` (`Dialect.PosixEre` and PCRE) and interactive line editing over `pkg/terminal` / `pkg/pty`.
