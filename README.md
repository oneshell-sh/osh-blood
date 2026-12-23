# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `310 / 310` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–15 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays (assoc key quoting, `declare -A/-a/-n` filtering, `declare +A/+a`, `unset -n`, `local -n`), `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p` + `$'\x{...}'` braced hex/NUL truncation, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, `${var@Q/@E/@P/@A/@a/@K/@k/@u/@U/@L}` transforms, UTF-8 codepoint `${#var}` & `${var:off:len}` + `patsub_replacement` + `nocasematch` replace, `star_break` `$*` joining + per-segment `IFS` snapshot, `[[ =~ ]]` masked ERE & `[[ == ]]` backslash escaping + `R/o/a/N/O/G/g/u/k` unary ops + regex paren spaces, unbraced `$var{x,y}` brace-before-param ordering, unquoted `\` pattern escaping in `case`, `select`, legacy `$[...]` arith (`exp-tests` `747->12`), `case` inside `$(...)`, substring ternary `:` splitting, `coproc [NAME]` (`coproc` `ok`, fd 63/60 reuse & `-1 -1` on move-close), `{var}>`/`{var}>&-`/`N-` move-fd (`vredir` `124->1`), `&>`/`&>>` dual redirs, standalone/stacked `!` & `|&` (`posixpipe` `ok`), `MAX_PARSE_DEPTH=512`, `export -f/-fn/-pf` + Shellshock-safe `BASH_FUNC_<name>%%` (`exportfunc` `283->17`), `time` keyword, `BASH_XTRACEFD` & ANSI-C xtrace quoting, restricted shell (`rsh` `ok`), alias expansion (`alias` `ok`), `braces`/`more-exp`/`posixexp` (`ok`), nested `for`/`break`/`continue`, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words (incl. unclosed `[`), `shopt -s globstar`, full 59-option `shopt` + 27 `set -o`, `ENOEXEC` self re-exec in Bash mode, `DEBUG`/`ERR`/`RETURN` pseudo-traps + `dispatch_pending_traps_cf` + `trap -l`/`kill -l` 64-signal table, `compgen`, `enable -s/-d`, `hash -lt`, `umask -p/-S`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `\uXXXX`/`\UXXXXXXXX` (`intl` `1,835->98`) + `%(fmt)T`/`%ls`/`%lc`/`%S`/`%C`/`%f/%e/%g`/`%q/%Q/%#q/%n/%b`/`-v arr[i]`, `test -N/-G/-O/-o/-v/-R` (arrays/assoc/subscripts), dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_LINENO`/`BASHPID`/`BASH_ARGV0`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS`), `builtin`/`caller`/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f` + `declare -f` real `body_src`, streaming physical line offsets + `ArithCmd.line` + `ParseError.warnings` + `UnclosedCmdSubst`, `-ce` combined short flags, `$-` Bash 5.3 order, **`9/9` POSIX focus subset**, and **`44/86` (51.2%) GNU Bash 5.3 suites** (`6,864` diff lines)!
- Native binary: `2,468.9 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`2,468.9 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **44 / 86** (51.2%; **9/9 POSIX focus, 0 diff**; `alias`, `array2`, `braces`, `case`, `comsub-eof`, `coproc`, `dbg-support2`, `dirstack`, `dynvar`, `extglob2`, `extglob3`, `getopts`, `herestr`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `more-exp`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote4`, `nquote5`, `parser`, `posix2`, `posixexp`, `posixexp2`, `posixpat`, `posixpipe`, `precedence`, `procsub`, `quote`, `read`, `rhs-exp`, `rsh`, `set-e`, `shopt`, `strip`, `test`, `tilde`, `tilde2`; `6,864` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 15 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `7.10 / 4.94 / 2.89` (elevated background host load raised all binaries proportionally). Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 60.71 ms (`1.21`/ea) | **37.01 ms** (`0.74`/ea) | **0.61×** (`1.64×` faster) | **38.89 ms** | 62.83 ms | 42.15 ms | 53.90 ms |
| `B2_arith_loop_200k` | 2.78 ms (`2.74–2.94`) | **1.66 ms** (`1.54–1.93`) | **0.59×** (`1.67×` faster) | 433.78 ms | 299.93 ms | 160.24 ms | 424.53 ms |
| `B3_branch_loop_50k` | 2.79 ms (`2.77–3.01`) | **1.62 ms** (`1.44–1.74`) | **0.58×** (`1.72×` faster) | 268.55 ms | 141.43 ms | 86.48 ms | 207.74 ms |
| `B4_func_calls_10k` | 2.81 ms (`2.69–3.02`) | **1.56 ms** (`1.19–1.67`) | **0.55×** (`1.80×` faster) | 40.60 ms | 33.14 ms | 12.28 ms | 40.54 ms |
| `B5_glob_trim_20k` | 3.27 ms (`3.11–3.32`) | **1.51 ms** (`1.38–1.64`) | **0.46×** (`2.17×` faster) | 68.01 ms | 55.48 ms | 31.72 ms | 83.25 ms |
| `B6_e2e_mixed_script` (~600L file) | 6.35 ms (`6.16–6.80`) | **4.12 ms** (`3.83–4.53`) | **0.65×** (`1.54×` faster) | **4.09 ms** | 5.74 ms | 2.34 ms | 5.00 ms |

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
