# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `357 / 357` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–17 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays (assoc key quoting, `declare -A/-a/-n` filtering, `declare +A/+a`, `unset -n`, `local -n`, `local b=("${!2}")` quoted indirect arrays), `decl_quoted_assign_mask` + readonly/export nameref forwarding (`attr` `8->4`), non-POSIX readonly non-abort (`nameref` `560->547`), `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p` + `$'\x{...}'` braced hex/NUL truncation, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, `${var@Q/@E/@P/@A/@a/@K/@k/@u/@U/@L}` transforms (incl. `@P` readline-gated `\[`/`\]`), `${!prefix*}`/`${!prefix@}` `PrefixNames`, indirect+op combos (`${!var:-d}`/`${!var#p}`/`${!var/a/b}`/`${!var@Q}` + `new-exp13/15.sub` diagnostics), no-fork `${ cmd; }` & `${| cmd; }` (`comsub2` `376->61`), UTF-8 codepoint `${#var}` & `${var:off:len}` + `patsub_replacement` + empty-pattern replace + `/${a///a/}` + `nocasematch` replace, extglob in `case` & param trim/replace (`extglob` `105->ok`), `GLOBIGNORE` + `GLOBSORT` + `failglob` + leading-dot extglob + `globstar` symlink-to-dir + quoted `\/`/`\\*` (`glob-test` `118->16`), `star_break` `$*` joining + per-segment `IFS` snapshot, `[[ =~ ]]` masked ERE (incl. `[\[=G=][=g=]]` & `['[=d=]']`) & `[[ == ]]` backslash escaping + `R/o/a/N/O/G/g/u/k` unary ops + regex paren spaces, unbraced `$var{x,y}` brace-before-param ordering, unquoted `\` pattern escaping in `case`, `select`, legacy `$[...]` arith + left-to-right prefix assigns + checked indexed subscripts (`exp-tests` `747->2`), backtick `\"` unescaping in double quotes, `eval` compound array words (`new-exp` `105->25`), arith `$(...)` & `${...}` pre-expansion via `eval_arith_io` + array subscript lvalues (`comsub` `47->14`), escaped `#` & comment skipping + `\\\n` heredoc delimiters in `$(...)` (`comsub-posix` `90->49`, `heredoc` `88->46`), `$((echo a);(echo b))` subshell disambiguation, `mapfile -c/-C` callback loop (`mapfile` `178->ok`), `source -p path`, `echo` `xpg_echo` support, `popd -- +8/-8`, `private_fds` base `100` + saved-FD collision relocation + ambiguous redirect / noclobber diagnostics (`redir` `182->59`), `coproc [NAME]` (`coproc` `ok`, fd 63/60 reuse & `-1 -1` on move-close), `{var}>`/`{var}>&-`/`N-` move-fd (`vredir` `124->1`), `&>`/`&>>` dual redirs, standalone/stacked `!` & `|&` (`posixpipe` `ok`), `MAX_PARSE_DEPTH=512`, `export -f/-fn/-pf` + Shellshock-safe `BASH_FUNC_<name>%%` (`exportfunc` `283->17`), `time` keyword, `BASH_XTRACEFD` & ANSI-C xtrace quoting, restricted shell (`rsh` `ok`), alias expansion (`alias` `ok`), `braces`/`more-exp`/`posixexp` (`ok`), nested `for`/`break`/`continue`, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words (incl. unclosed `[`), `shopt -s globstar`, full 59-option `shopt` + 27 `set -o`, `ENOEXEC` self re-exec in Bash mode, `DEBUG`/`ERR`/`RETURN` pseudo-traps + `dispatch_pending_traps_cf` + `trap -l`/`kill -l` 64-signal table, `compgen`, `help [-dms]` 77-topic builtin (`builtins` `257->65`, exact `source` truncation), `enable -n`/`enable` persistence (`disabled_builtins`), `exec [-cl] [-a name]` + `execfail` + cross-dialect `exec`/`&` fixes (`&` ignores `SIGINT`/`SIGQUIT`, Bash `exec /nonexistent` skips `EXIT` trap, non-POSIX Bash `A=1 exec` does not persist `A`, POSIX `exec </nonexistent` aborts unless `command exec`), `CDPATH` resolution, `shift --help`, `exit` numeric validation, `hash -lt`, `umask -p/-S`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `\uXXXX`/`\UXXXXXXXX` (`intl` `1,835->98`) + `%(fmt)T`/`%ls`/`%lc`/`%S`/`%C`/`%f/%e/%g`/`%q/%Q/%#q/%n/%b`/`-v arr[i]`, `test -N/-G/-O/-o/-v/-R` (arrays/assoc/subscripts), dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_LINENO`/`BASHPID`/`BASH_ARGV0`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS`), `builtin`/`caller`/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f` + `declare -f` real `body_src`, streaming physical line offsets + `ArithCmd.line` + `ParseError.warnings` + `UnclosedCmdSubst`, `-ce` combined short flags, `$-` Bash 5.3 order, **`9/9` POSIX focus subset**, and **`46/86` (53.5%) GNU Bash 5.3 suites** (`5,474` diff lines)!
- Native binary: `2,615.7 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`2,615.7 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **46 / 86** (53.5%; **9/9 POSIX focus, 0 diff**; `alias`, `array2`, `braces`, `case`, `comsub-eof`, `coproc`, `dbg-support2`, `dirstack`, `dynvar`, `extglob`, `extglob2`, `extglob3`, `getopts`, `herestr`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `mapfile`, `more-exp`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote4`, `nquote5`, `parser`, `posix2`, `posixexp`, `posixexp2`, `posixpat`, `posixpipe`, `precedence`, `procsub`, `quote`, `read`, `rhs-exp`, `rsh`, `set-e`, `shopt`, `strip`, `test`, `tilde`, `tilde2`; `5,474` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 17 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `7.55 / 17.17 / 13.71` (elevated background host load raised all binaries proportionally). Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 41.81 ms (`0.84`/ea) | **30.97 ms** (`0.62`/ea) | **0.74×** (`1.35×` faster) | **28.09 ms** | 40.59 ms | 32.07 ms | 39.44 ms |
| `B2_arith_loop_200k` | 2.51 ms (`2.29–2.56`) | **1.44 ms** (`1.35–1.56`) | **0.57×** (`1.74×` faster) | 442.20 ms | 275.19 ms | 147.76 ms | 386.93 ms |
| `B3_branch_loop_50k` | 2.44 ms (`2.22–2.75`) | **1.46 ms** (`1.31–1.54`) | **0.60×** (`1.67×` faster) | 271.95 ms | 125.44 ms | 78.54 ms | 185.48 ms |
| `B4_func_calls_10k` | 2.05 ms (`1.87–2.32`) | **1.05 ms** (`0.96–1.14`) | **0.51×** (`1.95×` faster) | 36.21 ms | 27.18 ms | 10.06 ms | 32.28 ms |
| `B5_glob_trim_20k` | 2.62 ms (`2.39–2.81`) | **1.05 ms** (`0.98–1.18`) | **0.40×** (`2.50×` faster) | 59.72 ms | 43.38 ms | 24.52 ms | 66.42 ms |
| `B6_e2e_mixed_script` (~600L file) | 5.01 ms (`4.72–5.36`) | **3.54 ms** (`3.45–3.84`) | **0.71×** (`1.42×` faster) | **3.48 ms** | 4.69 ms | 1.98 ms | 4.24 ms |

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
