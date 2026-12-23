# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `269 / 269` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–13 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays, `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p` + `$'\x{...}'` braced hex/NUL truncation, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, `${var@Q/@E/@P/@A/@a/@K/@k/@u/@U/@L}` transforms, UTF-8 codepoint `${#var}` & `${var:off:len}` + `patsub_replacement`, `star_break` `$*` joining, unbraced `$var{x,y}` brace-before-param ordering, unquoted `\` pattern escaping in `case`, `select`, `&>`/`&>>` dual redirs, `time` keyword, `BASH_XTRACEFD` & ANSI-C xtrace quoting, restricted shell (`-r`/`--restricted`/`rbash`, `set +r`, `cd`, `hash`, `exec`, `command -p`, output redirs, `PATH`/`SHELL`), alias expansion (case/heredoc-aware + validation + cycle-guarded + cross-line `-c` + POSIX keyword guard + `BASH_ALIASES`), nested `for`/`break`/`continue`, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst` (incl. `${!?}`, `${!-}`, `${#:}`, `${'x1'%'t'}`), unquoted extglob words, `shopt -s globstar`, full 59-option `shopt` + 27 `set -o` (incl. `interactive-comments`/`nolog`/`compgen -A shopt` + Bash 5.3.20 `set -o/+o posix` toggles), `ENOEXEC` self re-exec in Bash mode, `DEBUG`/`ERR`/`RETURN` pseudo-traps, `compgen`, `enable -s/-d`, `hash -lt`, `umask -p/-S` symbolic modes, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `INT_MAX` guards & `%f`/`%e`/`%g`/`%q`/`%Q`/`%#q`/`%n`/`%b`/`%(fmt)T` (POSIX `TZ`)/`%ls`/`%lc`/`%S`/`%C`/`-v arr[i]`, `test` `-N` (`FileStat.atime_sec`)/`-G`/`-O`/`-o`/`-v`/`-R`/`<`/`>`/`-nt`/`-ot`/`-t`, binary ELF check, `case` `;&`/`;;&` & readonly arith abort, `${v~pat}`/`${v~~pat}`, `shopt -s lastpipe`, `$(< file)`, direct-exec background jobs + `JobEntry.job_control` + `WUNTRACED` `fg %1`, dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_LINENO`/`BASHPID`/`BASH_ARGV0`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS` dynamic array & noassign), `builtin`/`caller`/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f` + `declare -f` real `body_src`, streaming physical line offsets + `ArithCmd.line` + `ParseError.warnings` + `UnclosedCmdSubst`, `-ce` combined short flags, `$-` Bash 5.3 order, unquoted `${p:+w}`/`${p:-w}` splitting, brace single-element sequences, and **`9/9` POSIX focus subset** + `41/86` GNU Bash 5.3 suites!
- Native binary: `2,299.8 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`2,299.8 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **41 / 86** (**9/9 POSIX focus, 0 diff**; `alias`, `array2`, `braces`, `case`, `comsub-eof`, `dbg-support2`, `dirstack`, `dynvar`, `extglob2`, `extglob3`, `getopts`, `herestr`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `more-exp`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote4`, `nquote5`, `parser`, `posix2`, `posixexp`, `posixexp2`, `posixpat`, `precedence`, `procsub`, `quote`, `read`, `rhs-exp`, `set-e`, `shopt`, `strip`, `test`, `tilde`, `tilde2`; `8,322` diff lines; 2 timeouts: `jobs`, `trap` [`trap4.sub`/`trap9.sub` newly reached after non-POSIX `.Trap` error gating]) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 13 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `1.70 / 1.58 / 1.37`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 46.51 ms (`0.93`/ea) | **24.58 ms** (`0.49`/ea) | **0.53×** (`1.89×` faster) | **27.42 ms** | 43.18 ms | 29.49 ms | 42.15 ms |
| `B2_arith_loop_200k` | 2.46 ms (`2.34–2.57`) | **1.31 ms** (`1.22–1.39`) | **0.53×** (`1.88×` faster) | 306.91 ms | 248.72 ms | 138.43 ms | 359.82 ms |
| `B3_branch_loop_50k` | 2.37 ms (`2.31–2.48`) | **1.25 ms** (`1.23–1.33`) | **0.53×** (`1.90×` faster) | 191.65 ms | 116.07 ms | 74.56 ms | 175.08 ms |
| `B4_func_calls_10k` | 2.10 ms (`1.57–2.59`) | **0.86 ms** (`0.79–1.09`) | **0.41×** (`2.44×` faster) | 25.90 ms | 25.71 ms | 9.48 ms | 31.32 ms |
| `B5_glob_trim_20k` | 2.21 ms (`2.10–2.51`) | **0.99 ms** (`0.84–1.09`) | **0.45×** (`2.23×` faster) | 46.65 ms | 41.60 ms | 24.76 ms | 65.05 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.40 ms (`4.19–4.73`) | **3.25 ms** (`3.06–3.81`) | **0.74×** (`1.35×` faster) | **3.14 ms** | 4.46 ms | 1.92 ms | 4.09 ms |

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
