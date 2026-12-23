# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `448 / 448` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload).
  - Four exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle` — `159` states / `787` edges / `depth = 7` — all `Proved`) plus `12` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–22 tests: zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays (assoc key quoting incl. `~` removal from safe-key set & `@K` double-quoting, `${#assoc[$unset]}` & `${#a[-10]}` bad-subscript errors, array-elem `set -u` nounset diagnostics, flat key/value pair assignment `apply_assoc_flat_pairs`, dynamic live `BASH_ALIASES`/`BASH_CMDS`/`SHELLOPTS`/`BASHOPTS` reads, `alias -p`, balanced subscript checks `assoc` `509->373`, `array` `336->324`, `declare -A/-a/-n` filtering, `declare +A/+a`, `declare -ai` integer compound eval, `declare -t`/`+t`, `declare +r` readonly error, `unset -n`, `unset 'a[0]'`, `shopt localvar_unset`, `read x[1]`, `readonly -p` array formatting, `local -n`, `local -t`, `local -i` arith eval, `local b=("${!2}")` quoted indirect arrays), `complete`/`compopt` + upgraded `compgen` (`-a`, `helptopic` `%`/`(( ... ))`/`[[ ... ]]`/`{ ... }`, `setopt`, `shopt`, `-V`, `-X` extglob; `complete` `334->100`), `history`/`fc` (`fc -e cat`/`:`/`true` identity edit, `fc_subst` range clamping) + `record_history_entry` (`HISTCONTROL`/`HISTIGNORE`/`HISTSIZE`/`HISTFILESIZE`/`cmdhist`) + `history -c` base reset + `HISTTIMEFORMAT` multiline `-r` grouping + `set -o history` `$HISTFILE` auto-load + `fc` self-entry pop (`history` `438->170`), `histexpand.blood` history expansion engine (`!!`, `!n`, `!-n`, `!str`, `!?str?`, `^old^new^`, modifiers `:h/:t/:r/:e/:p/:q/:x/:s/:gs/:&`, `$'...'` ANSI-C escape guard; `histexpand` `268->33`), `decl_quoted_assign_mask` (incl. quoted fallthrough) + `decl_cmd_is_typeset` + readonly/export nameref forwarding (`attr` `8->ok`), non-POSIX readonly non-abort + `for ref in ...` raw rebinding + array-element nameref read/write/`${!r}`/`=X` + `declare`/`local` nameref target forwarding + `${!foo-unset}` invalid indirect diagnostic (`nameref` `560->284`), `declare -F` / `-xF` + `func_fmt.blood` redirs/nested indent/heredoc/`cprint` formatting (`func` `234->70`, `cprint` `53->ok`, `type` `100->26`), `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p` + `$'\x{...}'` braced hex/NUL truncation, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, `${var@Q/@E/@P/@A/@a/@K/@k/@u/@U/@L}` transforms (incl. `@P` readline-gated `\[`/`\]` and `@A`/`@K` assoc key quoting; `quotearray` `163->145`), `${!prefix*}`/`${!prefix@}` `PrefixNames`, indirect+op combos (`${!var:-d}`/`${!var#p}`/`${!var/a/b}`/`${!var@Q}` + `new-exp13/15.sub` diagnostics), no-fork `${ cmd; }` & `${| cmd; }` + `nofork_can_close` (`comsub2` `376->49`), UTF-8 codepoint `${#var}` & `${var:off:len}` + `patsub_replacement` + empty-pattern replace + `/${a///a/}` + `nocasematch` replace, extglob in `case` & param trim/replace (`extglob` `105->ok`), `GLOBIGNORE` + sub-second `GLOBSORT` (`FileStat.{mtime_nsec,atime_nsec}`) + `failglob` + leading-dot extglob + `globstar` symlink-to-dir + quoted `\/`/`\\*` (`glob-test` `118->8`), `star_break` `$*` joining + per-segment `IFS` snapshot, `[[ =~ ]]` masked ERE (incl. `[\[=G=][=g=]]` & `['[=d=]']`) & `[[ == ]]` backslash escaping + `R/o/a/N/O/G/g/u/k` unary ops + regex paren spaces + `cond-error1.sub` syntax diagnostics (`cond` `62->22`), unbraced `$var{x,y}` brace-before-param ordering, unquoted `\` pattern escaping in `case`, `select`, legacy `$[...]` arith + left-to-right prefix assigns + checked indexed subscripts + `let a=(5 + 3)`/`a=(4*3)/2` + `exp8.sub:30` DEL diagnostics (`exp-tests` `747->ok`, deterministic `RANDOM=42` seeding via `next_random_seeded`), non-POSIX `ArithErr` non-abort + unified Bash 5.3 arith error formatting + `arith10.sub` quoted subscripts + `parse_arith_expr_strict` wired in `let`/`.Raw` + arith base/ternary/lvalue/precedence/depth-128 checks (`arith` `307->116`), `arith-for` subst/error/formatting (`arith-for` `54->11`), `let --` + backtick `\"` unescaping in double quotes, `eval` compound array words + POSIX `try_read_cmd_subst` guard + substring raw label (`new-exp` `105->9`), `apply_temp_env_ex`/`restore_temp_env_ex` export bit preservation (`varenv` `177->148`), arith `$(...)` & `${...}` pre-expansion via `eval_arith_io` + array subscript lvalues + `"$(...)"` alias recursion + `eval_script_at_line` comsub line offsets (`comsub` `47->ok`), escaped `#` & comment skipping + `\\\n` / tab-prefixed `<<-` heredoc delimiters + 16-heredoc limit + `CaseTracker` state 3/4 + `validate_cmdsubst_syntax` + builtin error diagnostics (`comsub-posix` `90->ok`, `heredoc` `88->14`, `errors` `341->219`), `$((echo a);(echo b))` subshell disambiguation, `mapfile -c/-C` callback loop (`mapfile` `178->ok`), `source -p path`, `echo` `xpg_echo` support, `popd -- +8/-8`, `private_fds` base `100` + saved-FD collision relocation + ambiguous redirect / noclobber / `>&file` / non-aborting `.PushRedirFrame` (`redir` `182->44`), `coproc [NAME]` (`coproc` `ok`, fd 63/60 reuse & `-1 -1` on move-close), `{var}>`/`{var}>&-`/`N-` move-fd (`vredir` `124->1`), `&>`/`&>>` dual redirs, standalone/stacked `!` & `|&` (`posixpipe` `ok`), `MAX_PARSE_DEPTH=512`, `export -f/-fn/-pf` + Shellshock-safe `BASH_FUNC_<name>%%` + `format_eval_syntax_error_ex` (`exportfunc` `283->5`), `time` keyword, `BASH_XTRACEFD` & ANSI-C xtrace quoting, restricted shell (`rsh` `ok`), alias expansion (`alias` `ok`), `braces`/`more-exp`/`posixexp` (`ok`), nested `for`/`break`/`continue` + `break -- N`/`continue -- N` clamping, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words (incl. unclosed `[`), `shopt -s globstar`, full 59-option `shopt` + 27 `set -o`, `ENOEXEC` self re-exec in Bash mode, GNU long CLI options + `-O`/`+O` + `-t` `onecmd` + `-c` in `$-` + `SHELLOPTS`/`BASHOPTS` startup import/export (`app/cli_args.blood`; `invocation` `111->29`, `execscript` `109->90`), `DEBUG`/`ERR`/`RETURN` pseudo-traps (orthogonal `set -E` vs `set -T`, case-insensitive pseudo-signals, `trap -P`, canonical `SIG*` names; `trap` `135->41`, `dbg-support` `431->95`) + `dispatch_pending_traps_cf` + `trap -l`/`kill -l` 64-signal table, `help [-dms]` 77-topic builtin (`builtins` `257->63`, exact `source` truncation), `enable -n`/`enable` persistence (`disabled_builtins`), `exec [-cl] [-a name]` + `execfail` + cross-dialect `exec`/`&` fixes (`&` ignores `SIGINT`/`SIGQUIT`, Bash `exec /nonexistent` skips `EXIT` trap, non-POSIX Bash `A=1 exec` does not persist `A`, POSIX `exec </nonexistent` aborts unless `command exec`), `CDPATH` resolution, `shift --help` + `shopt shift_verbose` gating, `exit` numeric validation, `hash -lt`, `umask -p/-S`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `\uXXXX`/`\UXXXXXXXX` (`intl` `1,835->98`) + `%(fmt)T`/`%ls`/`%lc`/`%S`/`%C`/`%f/%e/%g`/`%q/%Q/%#q/%n/%b`/`-v arr[i]`, `test -N/-G/-O/-o/-v/-R` (arrays/assoc/subscripts), dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_SOURCE` backed by `CoreState.source_stack`/`BASH_LINENO`/`BASHPID`/`BASH_ARGV0`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS`), `builtin`/`caller` (`-z` option + `extdebug`-gated `0 NULL`/`main` + `source_stack` walk)/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f` + `declare -f` real `body_src`, streaming physical line offsets + `ArithCmd.line` + `ParseError.warnings` + `UnclosedCmdSubst`, `-ce` combined short flags, `$-` Bash 5.3 order, **`9/9` POSIX focus subset**, and **`51/86` (59.3%) GNU Bash 5.3 suites** (`2,858` diff lines)!
- Native binary: `3,049.2 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`3,049.2 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **51 / 86** (59.3%; **9/9 POSIX focus, 0 diff**; `alias`, `array2`, `attr`, `braces`, `case`, `comsub`, `comsub-eof`, `comsub-posix`, `coproc`, `cprint`, `dbg-support2`, `dirstack`, `dynvar`, `exp-tests`, `extglob`, `extglob2`, `extglob3`, `getopts`, `herestr`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `mapfile`, `more-exp`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote4`, `nquote5`, `parser`, `posix2`, `posixexp`, `posixexp2`, `posixpat`, `posixpipe`, `precedence`, `procsub`, `quote`, `read`, `rhs-exp`, `rsh`, `set-e`, `shopt`, `strip`, `test`, `tilde`, `tilde2`; `2,858` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 22 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `2.72 / 1.93 / 2.94`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 42.52 ms (`0.85`/ea) | **27.03 ms** (`0.54`/ea) | **0.64×** (`1.57×` faster) | **25.94 ms** | 45.35 ms | 31.01 ms | 43.55 ms |
| `B2_arith_loop_200k` | 2.43 ms (`2.32–2.49`) | **1.36 ms** (`1.27–1.50`) | **0.56×** (`1.79×` faster) | 414.57 ms | 259.43 ms | 139.32 ms | 359.63 ms |
| `B3_branch_loop_50k` | 2.48 ms (`2.38–2.63`) | **1.37 ms** (`1.30–1.71`) | **0.55×** (`1.81×` faster) | 256.59 ms | 122.61 ms | 76.09 ms | 178.16 ms |
| `B4_func_calls_10k` | 1.85 ms (`1.59–2.11`) | **1.00 ms** (`0.85–1.26`) | **0.54×** (`1.85×` faster) | 34.05 ms | 26.29 ms | 9.46 ms | 31.44 ms |
| `B5_glob_trim_20k` | 2.20 ms (`2.13–2.71`) | **1.11 ms** (`0.97–1.38`) | **0.50×** (`1.98×` faster) | 59.81 ms | 42.78 ms | 24.42 ms | 65.31 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.40 ms (`4.09–5.50`) | **3.21 ms** (`3.06–3.99`) | **0.73×** (`1.37×` faster) | **3.49 ms** | 4.33 ms | 1.94 ms | 3.92 ms |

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
