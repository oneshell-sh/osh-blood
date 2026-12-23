# osh-blood

A clean-room POSIX `sh` vertical slice of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`).

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- `blood check`: `ok: check` across all 10 workspace packages.
- `blood test`: `68 / 68` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `fork`, `waitpid`, `stat`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding).
  - Three exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge` — all `Proved`) plus 8 negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials) and native x86-64 `@inline verify.property` (`raw` vs `opt` vs native JIT, `150` trials) with `verify.ReachTracker` proving non-vacuity for `ok_exit`, `deopt_div_zero`, `spilled_slots_gt_6`, and `untaken_branch_clean_dirty_bit`.
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse` (`posix_quote` unwrap & full parser round-trip, `Interner` idempotence, escaped literals, shortest vs longest prefix/suffix stripping, parser crash-freedom + `verify_unit` soundness).
  - `compiler/prove`-friendly `requires` and bounds hardening in `glob.blood`, `lexer.blood`, and `x64.blood` (measured `--emit ir` net checks in `glob` + `lexer`: `34 -> 22`, `-35%`).
- Native binary: `562 KB` (`./osh-blood`, `+81 KB` over the 481 KB VM-only build) with no LLVM or external JIT dependency.
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`):
  - JIT ON: `65 / 65` passed (`0` diffs on stdout and exit status).
  - JIT OFF (`OSH_NO_JIT=1`): `65 / 65` passed (`0` diffs on stdout and exit status).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh.main -o ./osh-blood-release` (`647.5 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (19-test POSIX subset) | 3 / 19 (`invert`, `posixpat`, `strip`; 1 timeout `read`) | **18 / 19** (`21` diffs in `trap`) | — |

### Vetted POSIX Benchmarks — Wave 1 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `0.93 / 0.77 / 0.81`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 40.42 ms (`0.81`/ea) | **23.21 ms** (`0.46`/ea) | **0.57×** (`1.74×` faster) | 29.02 ms | 43.26 ms |
| `B2_arith_loop_200k` | 2.11 ms (`1.98–2.21`) | **1.19 ms** (`1.17–1.31`) | **0.56×** (`1.77×` faster) | 138.69 ms | 358.23 ms |
| `B3_branch_loop_50k` | 2.19 ms (`2.10–2.39`) | **1.11 ms** (`1.05–1.29`) | **0.51×** (`1.97×` faster) | 74.55 ms | 173.38 ms |
| `B4_func_calls_10k` | 1.48 ms (`1.26–1.93`) | **0.68 ms** (`0.58–0.93`) | **0.46×** (`2.18×` faster) | 9.31 ms | 31.24 ms |
| `B5_glob_trim_20k` | **2.05 ms** (`1.99–3.22`) | 36.99 ms (`36.67–37.36`) | 18.07× slower | 24.34 ms | 64.41 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.29 ms (`3.86–5.15`) | **3.02 ms** (`2.77–4.17`) | **0.70×** (`1.42×` faster) | 1.72 ms | 3.75 ms |

See [docs/parity-roadmap.md](docs/parity-roadmap.md) for the 7-wave plan covering Bash 5.3, Zsh 5.9.3, 26 Zsh modules, `osh-zle`, and ARM64 / string-glob JIT lowering.

## Requirements

- Blood `0.0.19` (`toolchain: "0.0.19"` pinned in `workspace.blood`).
- Clang 16+ on Linux x86-64 / macOS arm64 (Tier-2 JIT currently targets x86-64; other architectures fall back cleanly to Tier-1 via `JitRuntime.arch_supported()`).

## Quick Start

```sh
export PATH="$HOME/.blood/bin:$PATH"

blood check
blood test
blood build osh.main -o ./osh-blood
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
