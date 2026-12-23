# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `120 / 120` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `fork`, `waitpid`, `stat`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining).
  - Three exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge` — all `Proved`) plus 8 negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials) and native x86-64 `@inline verify.property` (`raw` vs `opt` vs native JIT, `150` trials) with `verify.ReachTracker` proving non-vacuity for `ok_exit`, `deopt_div_zero`, `spilled_slots_gt_6`, and `untaken_branch_clean_dirty_bit`.
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–3 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse indexed/assoc arrays, keyed/append compound arrays, `-i`/`-l`/`-u`/namerefs, per-frame `getopts_char_idx`, Bash parser (spaced subscripts, `declare`/`local` array literals, `[[ ]]`, `(( ))`, `for (( ))`, `<<<`, `<(...)`/`>(...)`, `comsub-eof`, `${v/p/r}`, `${v^pat}`, `${v:o:l}`), ERE `pkg/regex` captures, extglob, brace expansion, `read -t` `poll(2)` timeout, `printf -v`, `declare -p/-f/-F/-i`, `source`, `ulimit`, `mapfile`/`readarray`, `export`/`readonly +=`, `shopt`, `pushd`/`popd`/`dirs`.
- Native binary: `1,610.5 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`1,610.5 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | 9 / 86 (`array2`, `extglob2`, `ifs`, `invert`, `nquote5`, `posixpat`, `precedence`, `rhs-exp`, `strip`; `13,354` diff lines; 3 timeouts: `jobs`, `procsub`, `read`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 3 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `1.37 / 1.05 / 0.81`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 40.04 ms (`0.80`/ea) | **25.08 ms** (`0.50`/ea) | **0.63×** (`1.60×` faster) | **24.48 ms** | 40.04 ms | 27.81 ms | 38.83 ms |
| `B2_arith_loop_200k` | 2.14 ms (`2.08–2.22`) | **1.27 ms** (`1.18–1.35`) | **0.59×** (`1.69×` faster) | **243.64 ms** | 255.27 ms | 137.10 ms | 354.20 ms |
| `B3_branch_loop_50k` | 2.18 ms (`2.08–2.20`) | **1.20 ms** (`1.12–1.30`) | **0.55×** (`1.82×` faster) | 140.23 ms | 125.37 ms | 72.82 ms | 173.83 ms |
| `B4_func_calls_10k` | 1.60 ms (`1.31–1.71`) | **0.68 ms** (`0.58–0.75`) | **0.42×** (`2.35×` faster) | **20.33 ms** | 29.86 ms | 9.16 ms | 31.09 ms |
| `B5_glob_trim_20k` | **2.07 ms** (`2.04–2.27`) | 37.80 ms (`37.67–38.58`) | 18.22× slower | **37.20 ms** | 46.56 ms | 24.46 ms | 64.95 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.18 ms (`3.93–4.82`) | **3.17 ms** (`2.84–3.80`) | **0.76×** (`1.32×` faster) | **3.21 ms** | 4.03 ms | 1.77 ms | 3.86 ms |

Wave 3 eliminated the Wave 2 Tier-1 (`JIT OFF`) 2× regression (`B2`: `477.49 → 243.64 ms`, `B3`: `267.54 → 140.23 ms`, `B4`: `36.01 → 20.33 ms`, `B5`: `66.11 → 37.20 ms`) via `Option<Map<...>>` scalar `VarCell`, `ScopeStack.has_nameref` bypass, and in-place `Map` updates (`index_of_opt` + `values_view_mut`).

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
