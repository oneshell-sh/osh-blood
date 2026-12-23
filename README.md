# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `208 / 208` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–10 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays, `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p`, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, alias expansion (case/heredoc-aware + validation + cycle-guarded), nested `for`/`break`/`continue`, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words, `shopt -s globstar`, full 59-option `shopt` + 27 `set -o` (incl. `interactive-comments`), `DEBUG`/`ERR`/`RETURN` pseudo-traps, `compgen`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `INT_MAX` guards & `%f`/`%e`/`%g`/`%q`/`%Q`/`%#q`/`%n`/`%b`/`-v arr[i]`, `test` `-G`/`-O`/`-o`/`-v`/`-R`/`<`/`>`/`-nt`/`-ot`/`-t`, binary ELF check, `case` `;&`/`;;&`, `${v~pat}`/`${v~~pat}`, `shopt -s lastpipe`, `$(< file)`, direct-exec background jobs + `JobEntry.job_control` + `WUNTRACED` `fg %1`, dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_LINENO`/`BASHPID`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS` noassign), `builtin`/`caller`/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f`, streaming physical line offsets, paired single quotes in double-quoted `${...}`, and `dbg-support2`/`nquote`/`read`/`getopts`/`posix2`/`procsub` (`ok` in Bash 5.3!).
- Native binary: `2,075.6 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`2,075.6 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **25 / 86** (`array2`, `dbg-support2`, `extglob2`, `extglob3`, `getopts`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote5`, `posix2`, `posixpat`, `precedence`, `procsub`, `read`, `rhs-exp`, `strip`, `tilde`, `tilde2`; `9,659` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 10 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `2.10 / 2.54 / 2.36`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 47.01 ms (`0.94`/ea) | **27.16 ms** (`0.54`/ea) | **0.58×** (`1.73×` faster) | **24.50 ms** | 41.76 ms | 27.17 ms | 39.26 ms |
| `B2_arith_loop_200k` | 2.46 ms (`2.27–2.54`) | **1.36 ms** (`1.23–1.46`) | **0.55×** (`1.81×` faster) | 360.31 ms | 248.06 ms | 142.44 ms | 367.59 ms |
| `B3_branch_loop_50k` | 2.41 ms (`2.27–2.71`) | **1.24 ms** (`1.18–1.42`) | **0.52×** (`1.94×` faster) | 212.32 ms | 118.22 ms | 75.54 ms | 176.98 ms |
| `B4_func_calls_10k` | 1.74 ms (`1.59–2.13`) | **0.81 ms** (`0.65–0.95`) | **0.46×** (`2.15×` faster) | 28.67 ms | 25.58 ms | 9.42 ms | 31.44 ms |
| `B5_glob_trim_20k` | 2.23 ms (`2.13–2.49`) | **0.93 ms** (`0.89–1.02`) | **0.42×** (`2.40×` faster) | 48.92 ms | 41.50 ms | 24.49 ms | 65.34 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.17 ms (`3.92–4.65`) | **3.27 ms** (`3.17–3.58`) | **0.79×** (`1.28×` faster) | **3.27 ms** | 4.06 ms | 1.77 ms | 3.53 ms |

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
