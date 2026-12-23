# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `171 / 171` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid`, `stat`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–7 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays, `declare arr[k]=v`, array/positional slicing & broadcast param-ops, `**` exponentiation + `base#digits` (`2..64`) + `ArithExpr.Raw` runtime expansion + zero-alloc `parse_fast_decimal_i64`, `BadSubst` deferral, unquoted extglob words, `shopt -s globstar` (`lstat` safe), full 59-option Bash 5.3 `shopt` registry + `shopt -o`, 25 `set -o` options, `[[ -ef/-nt/-ot ]]`, `printf` Bash 5.3 escapes/`%b`/`\c`/`-v arr[i]`, `test` `<`/`>`/`-nt`/`-ot`/`-t`, brace zero-pad/signed/stepped ranges, `case` `;&`/`;;&`, `${v~pat}`/`${v~~pat}`, `shopt -s lastpipe`, `$(< file)`, direct-exec background jobs + `JobEntry.job_control` + `jobs`/`fg`/`bg`/`disown`/`kill`/`wait -n -p`, `read` escaped IFS & timeout clearing, dynamic vars, `readonly`/`export` Bash flags & compound arrays, `procsub` `$!`, ANSI-C `$'...'`, `$"..."`, streaming script fallback, bare `exec` redirs, `> 60 KiB` forked heredoc/herestring writer, non-POSIX tilde-after-`=`/`:`.
- Native binary: `1,827.2 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`1,827.2 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | 16 / 86 (`array2`, `extglob2`, `extglob3`, `ifs`, `input-test`, `invert`, `lastpipe`, `nquote1`, `nquote5`, `posixpat`, `precedence`, `procsub`, `rhs-exp`, `strip`, `tilde`, `tilde2`; **`9,809` diff lines**; 6 timeouts: `arith-for`, `array`, `builtins`, `heredoc`, `jobs`, `printf`; `execscript` `BIN`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 7 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `1.09 / 1.19 / 1.05`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 47.34 ms (`0.95`/ea) | **29.43 ms** (`0.59`/ea) | **0.62×** (`1.61×` faster) | **28.45 ms** | 46.59 ms | 30.07 ms | 43.59 ms |
| `B2_arith_loop_200k` | 2.20 ms (`1.99–2.26`) | **1.34 ms** (`1.28–1.44`) | **0.61×** (`1.64×` faster) | 276.65 ms | 262.05 ms | 139.59 ms | 363.50 ms |
| `B3_branch_loop_50k` | 2.23 ms (`2.09–2.32`) | **1.23 ms** (`1.15–1.25`) | **0.55×** (`1.81×` faster) | 164.63 ms | 125.61 ms | 74.40 ms | 175.84 ms |
| `B4_func_calls_10k` | 1.90 ms (`1.74–2.25`) | **0.86 ms** (`0.74–1.30`) | **0.45×** (`2.21×` faster) | **23.29 ms** | 30.19 ms | 9.67 ms | 31.86 ms |
| `B5_glob_trim_20k` | 2.26 ms (`2.10–2.50`) | **0.92 ms** (`0.85–1.27`) | **0.41×** (`2.46×` faster) | **41.34 ms** | 46.63 ms | 25.02 ms | 65.54 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.40 ms (`4.10–4.75`) | **3.74 ms** (`3.29–4.28`) | **0.85×** (`1.18×` faster) | **3.42 ms** | 4.40 ms | 1.83 ms | 4.02 ms |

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
