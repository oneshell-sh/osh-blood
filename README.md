# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `187 / 187` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–9 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays, `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p`, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, alias expansion (case/heredoc-aware + validation + cycle-guarded), nested `for`/`break`/`continue`, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words, `shopt -s globstar`, full 59-option `shopt` + 27 `set -o` (incl. `interactive-comments`), `DEBUG`/`ERR`/`RETURN` pseudo-traps, `compgen`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `INT_MAX` guards & `%Q`/`%b`/`-v arr[i]`, `test` `-O`/`-o`/`-v`/`-R`/`<`/`>`/`-nt`/`-ot`/`-t`, binary ELF check, `case` `;&`/`;;&`, `${v~pat}`/`${v~~pat}`, `shopt -s lastpipe`, `$(< file)`, direct-exec background jobs + `JobEntry.job_control` + `WUNTRACED` `fg %1`, dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_LINENO`/`BASHPID`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`), `read`/`getopts`/`posix2`/`procsub` (`ok` in Bash 5.3!).
- Native binary: `1,925.6 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`1,925.6 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **23 / 86** (`array2`, `extglob2`, `extglob3`, `getopts`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `nquote1`, `nquote2`, `nquote3`, `nquote5`, `posix2`, `posixpat`, `precedence`, `procsub`, `read`, `rhs-exp`, `strip`, `tilde`, `tilde2`; `10,653` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 9 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `2.43 / 5.22 / 3.34`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 40.46 ms (`0.81`/ea) | **25.45 ms** (`0.51`/ea) | **0.63×** (`1.59×` faster) | **24.78 ms** | 42.36 ms | 28.59 ms | 40.83 ms |
| `B2_arith_loop_200k` | 2.24 ms (`2.07–2.52`) | **1.42 ms** (`1.30–1.53`) | **0.64×** (`1.58×` faster) | 334.21 ms | 271.10 ms | 141.99 ms | 371.33 ms |
| `B3_branch_loop_50k` | 2.29 ms (`2.11–2.42`) | **1.37 ms** (`1.28–1.43`) | **0.60×** (`1.67×` faster) | 195.87 ms | 127.36 ms | 76.41 ms | 179.42 ms |
| `B4_func_calls_10k` | 1.90 ms (`1.68–1.96`) | **0.85 ms** (`0.74–1.08`) | **0.45×** (`2.24×` faster) | **26.82 ms** | 30.79 ms | 9.42 ms | 31.89 ms |
| `B5_glob_trim_20k` | 2.37 ms (`2.22–2.59`) | **1.11 ms** (`0.97–1.27`) | **0.47×** (`2.14×` faster) | 47.85 ms | 47.34 ms | 24.66 ms | 66.16 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.24 ms (`4.19–4.67`) | **3.32 ms** (`3.15–3.98`) | **0.78×** (`1.28×` faster) | **3.40 ms** | 4.11 ms | 1.60 ms | 3.78 ms |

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
