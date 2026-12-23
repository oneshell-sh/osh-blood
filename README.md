# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `432 / 432` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–21 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays (assoc key quoting incl. `~` removal from safe-key set, `${#assoc[$unset]}` bad-subscript error, flat key/value pair assignment `apply_assoc_flat_pairs`, dynamic live `BASH_ALIASES`/`BASH_CMDS`/`SHELLOPTS`/`BASHOPTS` reads, `alias -p`, balanced subscript checks `assoc` `509->375`, `declare -A/-a/-n` filtering, `declare +A/+a`, `declare -ai` integer compound eval, `declare +r` readonly error, `unset -n`, `unset 'a[0]'`, `shopt localvar_unset`, `read x[1]`, `readonly -p` array formatting, `local -n`, `local -i` arith eval, `local b=("${!2}")` quoted indirect arrays), `complete`/`compopt` + upgraded `compgen` (`-a`, `helptopic` `%`/`(( ... ))`/`[[ ... ]]`/`{ ... }`, `setopt`, `shopt`, `-V`, `-X` extglob; `complete` `334->100`), `history`/`fc` (`fc -e cat`/`:`/`true` identity edit) + `record_history_entry` (`HISTCONTROL`/`HISTIGNORE`/`HISTSIZE`/`HISTFILESIZE`/`cmdhist`) + `history -c` base reset + `HISTTIMEFORMAT` multiline `-r` grouping + `set -o history` `$HISTFILE` auto-load + `fc` self-entry pop (`history` `438->176`), `decl_quoted_assign_mask` (incl. quoted fallthrough) + `decl_cmd_is_typeset` + readonly/export nameref forwarding (`attr` `8->ok`), non-POSIX readonly non-abort + `for ref in ...` raw rebinding + array-element nameref read/write/`${!r}`/`=X` (`nameref` `560->391`), `declare -F` / `-xF` + `func_fmt.blood` redirs/nested indent/heredoc/`cprint` formatting (`func` `234->70`, `cprint` `53->ok`, `type` `100->26`), `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p` + `$'\x{...}'` braced hex/NUL truncation, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, `${var@Q/@E/@P/@A/@a/@K/@k/@u/@U/@L}` transforms (incl. `@P` readline-gated `\[`/`\]` and `@A` assoc key quoting; `quotearray` `163->145`), `${!prefix*}`/`${!prefix@}` `PrefixNames`, indirect+op combos (`${!var:-d}`/`${!var#p}`/`${!var/a/b}`/`${!var@Q}` + `new-exp13/15.sub` diagnostics), no-fork `${ cmd; }` & `${| cmd; }` + `nofork_can_close` (`comsub2` `376->49`), UTF-8 codepoint `${#var}` & `${var:off:len}` + `patsub_replacement` + empty-pattern replace + `/${a///a/}` + `nocasematch` replace, extglob in `case` & param trim/replace (`extglob` `105->ok`), `GLOBIGNORE` + sub-second `GLOBSORT` (`FileStat.{mtime_nsec,atime_nsec}`) + `failglob` + leading-dot extglob + `globstar` symlink-to-dir + quoted `\/`/`\\*` (`glob-test` `118->8`), `star_break` `$*` joining + per-segment `IFS` snapshot, `[[ =~ ]]` masked ERE (incl. `[\[=G=][=g=]]` & `['[=d=]']`) & `[[ == ]]` backslash escaping + `R/o/a/N/O/G/g/u/k` unary ops + regex paren spaces, unbraced `$var{x,y}` brace-before-param ordering, unquoted `\` pattern escaping in `case`, `select`, legacy `$[...]` arith + left-to-right prefix assigns + checked indexed subscripts + `let a=(5 + 3)`/`a=(4*3)/2` + `exp8.sub:30` DEL diagnostics (`exp-tests` `747->ok`, deterministic `RANDOM=42` seeding via `next_random_seeded`), non-POSIX `ArithErr` non-abort + unified Bash 5.3 arith error formatting + `arith10.sub` quoted subscripts + `parse_arith_expr_strict` wired in `let`/`.Raw` + arith base/ternary/lvalue/precedence/depth-128 checks (`arith` `307->126`), `arith-for` subst/error/formatting (`arith-for` `54->11`), `let --` + backtick `\"` unescaping in double quotes, `eval` compound array words + POSIX `try_read_cmd_subst` guard + substring raw label (`new-exp` `105->9`), `apply_temp_env_ex`/`restore_temp_env_ex` export bit preservation (`varenv` `177->148`), arith `$(...)` & `${...}` pre-expansion via `eval_arith_io` + array subscript lvalues + `"$(...)"` alias recursion + `eval_script_at_line` comsub line offsets (`comsub` `47->ok`), escaped `#` & comment skipping + `\\\n` / tab-prefixed `<<-` heredoc delimiters + 16-heredoc limit + `CaseTracker` state 3/4 + `validate_cmdsubst_syntax` + builtin error diagnostics (`comsub-posix` `90->ok`, `heredoc` `88->14`, `errors` `341->233`), `$((echo a);(echo b))` subshell disambiguation, `mapfile -c/-C` callback loop (`mapfile` `178->ok`), `source -p path`, `echo` `xpg_echo` support, `popd -- +8/-8`, `private_fds` base `100` + saved-FD collision relocation + ambiguous redirect / noclobber diagnostics (`redir` `182->55`), `coproc [NAME]` (`coproc` `ok`, fd 63/60 reuse & `-1 -1` on move-close), `{var}>`/`{var}>&-`/`N-` move-fd (`vredir` `124->1`), `&>`/`&>>` dual redirs, standalone/stacked `!` & `|&` (`posixpipe` `ok`), `MAX_PARSE_DEPTH=512`, `export -f/-fn/-pf` + Shellshock-safe `BASH_FUNC_<name>%%` (`exportfunc` `283->13`), `time` keyword, `BASH_XTRACEFD` & ANSI-C xtrace quoting, restricted shell (`rsh` `ok`), alias expansion (`alias` `ok`), `braces`/`more-exp`/`posixexp` (`ok`), nested `for`/`break`/`continue` + `break -- N`/`continue -- N` clamping, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words (incl. unclosed `[`), `shopt -s globstar`, full 59-option `shopt` + 27 `set -o`, `ENOEXEC` self re-exec in Bash mode, GNU long CLI options + `-O`/`+O` + `-t` `onecmd` + `SHELLOPTS`/`BASHOPTS` startup import/export (`app/cli_args.blood`; `invocation` `111->30`, `execscript` `109->104`), `DEBUG`/`ERR`/`RETURN` pseudo-traps + `functrace`/`-T` inheritance + `dispatch_pending_traps_cf` + `trap -l`/`kill -l` 64-signal table (`dbg-support` `431->95`), `help [-dms]` 77-topic builtin (`builtins` `257->63`, exact `source` truncation), `enable -n`/`enable` persistence (`disabled_builtins`), `exec [-cl] [-a name]` + `execfail` + cross-dialect `exec`/`&` fixes (`&` ignores `SIGINT`/`SIGQUIT`, Bash `exec /nonexistent` skips `EXIT` trap, non-POSIX Bash `A=1 exec` does not persist `A`, POSIX `exec </nonexistent` aborts unless `command exec`), `CDPATH` resolution, `shift --help` + `shopt shift_verbose` gating, `exit` numeric validation, `hash -lt`, `umask -p/-S`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `\uXXXX`/`\UXXXXXXXX` (`intl` `1,835->98`) + `%(fmt)T`/`%ls`/`%lc`/`%S`/`%C`/`%f/%e/%g`/`%q/%Q/%#q/%n/%b`/`-v arr[i]`, `test -N/-G/-O/-o/-v/-R` (arrays/assoc/subscripts), dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_SOURCE` backed by `CoreState.source_stack`/`BASH_LINENO`/`BASHPID`/`BASH_ARGV0`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS`), `builtin`/`caller` (`-z` option + `extdebug`-gated `0 NULL`/`main` + `source_stack` walk)/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f` + `declare -f` real `body_src`, streaming physical line offsets + `ArithCmd.line` + `ParseError.warnings` + `UnclosedCmdSubst`, `-ce` combined short flags, `$-` Bash 5.3 order, **`9/9` POSIX focus subset**, and **`51/86` (59.3%) GNU Bash 5.3 suites** (`3,412` diff lines)!
- Native binary: `2,984.4 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`2,984.4 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **51 / 86** (59.3%; **9/9 POSIX focus, 0 diff**; `alias`, `array2`, `attr`, `braces`, `case`, `comsub`, `comsub-eof`, `comsub-posix`, `coproc`, `cprint`, `dbg-support2`, `dirstack`, `dynvar`, `exp-tests`, `extglob`, `extglob2`, `extglob3`, `getopts`, `herestr`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `mapfile`, `more-exp`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote4`, `nquote5`, `parser`, `posix2`, `posixexp`, `posixexp2`, `posixpat`, `posixpipe`, `precedence`, `procsub`, `quote`, `read`, `rhs-exp`, `rsh`, `set-e`, `shopt`, `strip`, `test`, `tilde`, `tilde2`; `3,412` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 21 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `8.26 / 3.62 / 2.48` (elevated shared-host load). Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 104.13 ms (`2.08`/ea) | **89.04 ms** (`1.78`/ea) | **0.86×** (`1.17×` faster) | **83.76 ms** | 126.21 ms | 60.69 ms | 71.60 ms |
| `B2_arith_loop_200k` | 5.81 ms (`3.12–11.39`) | **3.68 ms** (`1.88–6.54`) | **0.63×** (`1.58×` faster) | 759.41 ms | 463.77 ms | 267.28 ms | 553.72 ms |
| `B3_branch_loop_50k` | 3.19 ms (`2.84–3.82`) | **1.92 ms** (`1.71–12.37`) | **0.60×** (`1.66×` faster) | 337.49 ms | 162.36 ms | 98.71 ms | 226.52 ms |
| `B4_func_calls_10k` | 3.14 ms (`2.79–7.99`) | **1.69 ms** (`1.34–6.35`) | **0.54×** (`1.86×` faster) | 44.68 ms | 34.17 ms | 12.44 ms | 40.80 ms |
| `B5_glob_trim_20k` | 3.32 ms (`3.10–3.66`) | **1.69 ms** (`1.58–1.90`) | **0.51×** (`1.96×` faster) | 81.02 ms | 58.95 ms | 33.48 ms | 88.11 ms |
| `B6_e2e_mixed_script` (~600L file) | 7.04 ms (`6.35–7.83`) | **4.86 ms** (`4.62–5.32`) | **0.69×** (`1.45×` faster) | **4.73 ms** | 6.50 ms | 2.58 ms | 5.54 ms |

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
