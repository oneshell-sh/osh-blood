# osh-blood

A clean-room POSIX `sh` and early Bash 5.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`v0.0.19`), including a pure-Blood Tier-2 x86-64 OSR JIT compiler (`osh.jit`) and Blood's pure `pkg/regex` engine.

> **Status:** Early prototype targeting Blood `v0.0.19` (pre-alpha). Do not use in production.

## Verified Status

- Layout: Blood-idiomatic **4+1 packages** (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh-cli`) with `Batch` internal layering and static DAG + FFI checks in `scripts/check-parity-gate.sh`.
- `blood check`: `ok: check` (`9.8 ms` warm).
- `blood test`: `487 / 487` passed, including:
  - C11 POSIX shim tests (`pipe`, `dup_above`, `FD_CLOEXEC`, `poll_readable`, `getrlimit`/`setrlimit`, `clock_realtime_us`, `getuid`/`geteuid`, `kill`, `fork`, `waitpid` with `WUNTRACED`/`WCONTINUED`, `stat`/`lstat` with `dev`/`ino`, `readdir`, `getcwd`, `signal`, plus `JobCtlOps`/`TtyOps`: `setpgid`/`getpgrp`/`tcsetpgrp`/`tcgetpgrp`, `sig_ignore_jobctl`/`sig_reset_child`, `execve_restore_sigs`, `tty_raw_enter`/`tty_raw_restore`/`winsize`, wired across all 4 foreground paths + interactive loop via `osh/runtime/vm/jobctl_exec.blood`, with real PTY handover/reclaim tests in `osh/sys/jobctl_pty_tests.blood`).
  - Live native x86-64 JIT tests (`0..100000` sum, divide-by-zero deopt, conditional `dirty_mask` writeback, `r12`/`r13`/`rbp` ModRM/SIB encoding, pure-arithmetic function inlining, and zero-alloc string-slice trim + `case` OSR matching `20,000`-iteration `B5` workload), plus target dispatch (`osh/jit/backend.blood`), pure-Blood ARM64 (AArch64) encoder + `compile_arm64` MIR lowering (`osh/jit/arm64.blood`, `codegen_arm64.blood`, `arm64_str_tests.blood`; `62/62` + `29/29` words verified with `llvm-mc -triple=aarch64 -disassemble`; execution unverified on x86-64 host).
  - Seven exhaustive `pkg/verify` formal models (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle`, `FgJobControl` — `14` states / `29` edges / `depth = 6` — `PipeAboveStdio` — `261` states / `278` edges / `depth = 3` — and `ZleFdWatchFairness` — `280` states / `1,580` edges / `depth = 8` — all `Proved`) plus `20` negative-control mutants verified with `verify.breaks`.
  - Real-implementation `verify.Spec.conform` proofs driving actual `osh.state.PrivateFdTable` (`102` states / `542` legal edges / `depth = 10`) and `osh.jit.CodeArena` (`55` states / `220` legal edges / `depth = 10`, via `JitRuntime.Mock`).
  - 3-way JIT differential verification (`mir_interp.blood`): pure `verify.compare` (`raw` vs `opt`, `200` trials), native integer x86-64 `@inline verify.property` (`150` trials, `4` ReachTracker labels), and native string-slice x86-64 `@inline verify.property` (`180` trials, `7` ReachTracker labels).
  - 8 `verify.property` PBT tests (`200` trials each, `1,600` total) across `osh.core`, `osh.pattern`, and `osh.parse`.
  - Wave 2–25 tests (all 28 legacy `w10..w16_*_tests.blood` renamed to domain names; zero-exception filename hygiene enforced by `[0/7]`): zero-map scalar `VarCell` + `has_nameref` bypass + in-place `Map` updates, sparse/assoc/compound arrays (assoc key quoting incl. `~` removal from safe-key set & `@K` double-quoting, `${#assoc[$unset]}` & `${#a[-10]}` bad-subscript errors, array-elem `set -u` nounset diagnostics, flat key/value pair assignment & `parse_compound_array_literal_home` tilde expansion, same-frame indexed<->assoc conversion rejection, dynamic live `BASH_ALIASES`/`BASH_CMDS`/`SHELLOPTS`/`BASHOPTS` reads + readonly write rejection, `alias -p`, balanced subscript checks `assoc` `509->325`, `array` `336->295`, `declare -A/-a/-n/-I` filtering, `declare +A/+a`, `declare -ai` integer compound eval, `declare -t`/`+t`, `declare +r` readonly error, `unset -n`, `unset 'a[0]'`, plain `unset` fn fallback, `shopt localvar_unset`, `read x[1]`, `readonly -p` array formatting, `local -n`, `local -t`, `local -i` arith eval, `local b=("${!2}")` quoted indirect arrays), `complete`/`compopt` + upgraded `compgen` (`-a`, `helptopic` `%`/`(( ... ))`/`[[ ... ]]`/`{ ... }`, `setopt`, `shopt`, `-V`, `-X` extglob; `complete` `334->100`), `history`/`fc` (`history -p`, `fc -e cat`/`:`/`true` identity edit, `fc_subst` range clamping) + `record_history_entry` (`HISTCONTROL`/`HISTIGNORE`/`HISTSIZE`/`HISTFILESIZE`/`cmdhist`) + `history -c` base reset + `HISTTIMEFORMAT` multiline `-r` grouping + `set -o history` `$HISTFILE` auto-load + `fc` self-entry pop (`history` `438->164`), `histexpand.blood` history expansion engine (`!!`, `!n`, `!-n`, `!str`, `!?str?`, `^old^new^`, modifiers `:h/:t/:r/:e/:p/:q/:x/:s/:gs/:&`, `$'...'` ANSI-C escape guard, IO-num redir splitting, `echo "'!'"`, heredoc body skip, POSIX-mode `"` guard; `histexpand` `268->6`), `decl_quoted_assign_mask` (incl. quoted fallthrough) + `decl_cmd_is_typeset` + readonly/export nameref forwarding (`attr` `8->ok`), non-POSIX readonly non-abort + `for ref in ...` raw rebinding + array-element nameref read/write/`${!r}`/`=X` + `declare`/`local` nameref target forwarding + `${!foo-unset}` invalid indirect diagnostic (`nameref` `560->284`), `declare -F` / `-xF` + `func_fmt.blood` redirs/nested indent/heredoc/`cprint` formatting (`func` `234->72`, `cprint` `53->ok`, `type` `100->26`), `declare -c` (`capcase`) + ANSI-C `$'...'` `declare -p` + `$'\x{...}'` braced hex/NUL truncation, `declare arr[k]=v`, `"$@"`/`"${arr[@]}"` empty quoted element preservation & broadcast param-ops, `${var@Q/@E/@P/@A/@a/@K/@k/@u/@U/@L}` transforms (incl. `@P` readline-gated `\[`/`\]` and `@A`/`@K` assoc key quoting; `quotearray` `163->111`), `${!prefix*}`/`${!prefix@}` `PrefixNames`, indirect+op combos (`${!var:-d}`/`${!var#p}`/`${!var/a/b}`/`${!var@Q}` + `new-exp13/15.sub` diagnostics), no-fork `${ cmd; }` & `${| cmd; }` + `nofork_can_close` + `func_depth` bump for `return` (`comsub2` `376->49`), UTF-8 codepoint `${#var}` & `${var:off:len}` + `patsub_replacement` + empty-pattern replace + `/${a///a/}` + `nocasematch` replace, extglob in `case` & param trim/replace (`extglob` `105->ok`), `GLOBIGNORE` + sub-second `GLOBSORT` (`FileStat.{mtime_nsec,atime_nsec}`) + `failglob` + leading-dot extglob + `globstar` symlink-to-dir + `pat_has_collapsed_globstar` + `walk_glob` depth reset + quoted `\/`/`\\*` (`glob-test` `118->8`, `globstar` `118->ok`), `star_break` `$*` joining + per-segment `IFS` snapshot, `[[ =~ ]]` masked ERE (incl. `[\[=G=][=g=]]` & `['[=d=]']`) & `[[ == ]]` backslash escaping + `R/o/a/N/O/G/g/u/k` unary ops + regex paren spaces + `cond-error1.sub` syntax diagnostics + `.ExecCondCmd` expanded `xtrace`/`BASH_COMMAND` + compound `.PushRedirFrame` (`cond` `62->4`), unbraced `$var{x,y}` brace-before-param ordering, unquoted `\` pattern escaping in `case`, `select`, legacy `$[...]` arith + left-to-right prefix assigns + checked indexed subscripts + `let a=(5 + 3)`/`a=(4*3)/2` + `exp8.sub:30` DEL diagnostics (`exp-tests` `747->ok`, deterministic `RANDOM=42` seeding via `next_random_seeded`), non-POSIX `ArithErr` non-abort + unified Bash 5.3 arith error formatting (deduped error token, `check_unary_operand`) + `arith10.sub` quoted subscripts + `parse_arith_expr_strict` wired in `let`/`.Raw` + arith base/ternary/lvalue/precedence/depth-128 checks (`arith` `307->116`), `arith-for` subst/error/formatting (`arith-for` `54->11`), `let --` + backtick `\"` unescaping in double quotes, `eval` compound array words + POSIX `try_read_cmd_subst` guard + substring raw label + `is_valid_io_num` + `has_paired_sq_in_param` `'}'}` (`new-exp` `105->6`), `VarAttrs.is_temp` + `apply_temp_env_ex`/`restore_temp_env_ex` export bit & `local`/`declare` inheritance (`varenv` `177->129`), arith `$(...)` & `${...}` pre-expansion via `eval_arith_io` + array subscript lvalues + `"$(...)"` alias recursion + `eval_script_at_line` comsub line offsets (`comsub` `47->ok`), escaped `#` & comment skipping + `\\\n` / tab-prefixed `<<-` heredoc delimiters + 16-heredoc limit + lifted unterminated cmdsubst heredocs + `CaseTracker` state 3/4 + `validate_cmdsubst_syntax` + `meta_state.blood` & `kill`/`bg`/`fg` error diagnostics (`comsub-posix` `90->ok`, `heredoc` `88->8`, `errors` `341->154`), `$((echo a);(echo b))` subshell disambiguation, `mapfile -c/-C` callback loop (`mapfile` `178->ok`), `source -p path`, `echo` `xpg_echo` support, `popd -- +8/-8`, `private_fds` base `100` + saved-FD collision relocation + ambiguous redirect / noclobber / `>&file` / non-aborting `.PushRedirFrame` (`redir` `182->38`), `coproc [NAME]` (`coproc` `ok`, fd 63/60 reuse & `-1 -1` on move-close), `{var}>`/`{var}>&-`/`N-` move-fd (`vredir` `124->1`), `&>`/`&>>` dual redirs, standalone/stacked `!` & `|&` (`posixpipe` `ok`), `MAX_PARSE_DEPTH=512`, `export -f/-fn/-pf` + Shellshock-safe `BASH_FUNC_<name>%%` + `format_eval_syntax_error_ex` (`exportfunc` `283->5`), `time` keyword, `BASH_XTRACEFD` & ANSI-C xtrace quoting, restricted shell (`rsh` `ok`), alias expansion (`alias` `ok`), `braces`/`more-exp`/`posixexp` (`ok`), nested `for`/`break`/`continue` + `break -- N`/`continue -- N` clamping, `.` CWD fallback outside POSIX, `**` + `base#digits` + `ArithExpr.Raw`, `BadSubst`, unquoted extglob words (incl. unclosed `[`), `shopt -s globstar`, full 59-option `shopt` + 27 `set -o`, `ENOEXEC` self re-exec in Bash mode, GNU long CLI options + `-O`/`+O` + `-t` `onecmd` + `-c` in `$-` + `SHELLOPTS`/`BASHOPTS` startup import/export + readonly write guards (`app/cli_args.blood`; `invocation` `111->27`, `execscript` `109->88`), `DEBUG`/`ERR`/`RETURN` pseudo-traps (orthogonal `set -E` vs `set -T`, `exit N` inside `EXIT`, pipeline/subshell/bg `ERR` clearing without `set -E`, non-recursive `run_return_trap`, case-insensitive pseudo-signals, `trap -P`, canonical `SIG*` names, `expand_ps4`; `trap` `135->22`, `dbg-support` `431->73`) + `dispatch_pending_traps_cf` + `trap -l`/`kill -l` 64-signal table, `help [-dms]` 77-topic builtin (`builtins` `257->53`, exact `source` truncation), `enable -n`/`enable` persistence (`disabled_builtins`), `exec [-cl] [-a name]` + `execfail` + cross-dialect `exec`/`&` fixes (`&` ignores `SIGINT`/`SIGQUIT`, Bash `exec /nonexistent` skips `EXIT` trap, non-POSIX Bash `A=1 exec` does not persist `A`, POSIX `exec </nonexistent` aborts unless `command exec`), `CDPATH` resolution, `shift --help` + `shopt shift_verbose` gating, `exit` numeric validation, `hash -lt`, `umask -p/-S`, exact `(dev, ino)` `-ef`, `merge_env_pairs`, `readonly += -i`, `printf` `\uXXXX`/`\UXXXXXXXX` (`intl` `1,835->98`) + `%(fmt)T`/`%ls`/`%lc`/`%S`/`%C`/`%f/%e/%g`/`%q/%Q/%#q/%n/%b`/`-v arr[i]`, `test -N/-G/-O/-o/-v/-R` (arrays/assoc/subscripts), dynamic vars (`LINENO`/`BASH_COMMAND`/`FUNCNAME`/`BASH_SOURCE` backed by `CoreState.source_stack`/`BASH_LINENO`/`BASHPID`/`BASH_ARGV0`/`RANDOM`/`SECONDS`/`EPOCH*`/`UID`/`EUID`/`GROUPS`), `builtin`/`caller` (`-z` option + `extdebug`-gated `0 NULL`/`main` + `source_stack` walk)/`hash`/`enable`, `pushd`/`popd`/`dirs` `+N`/`-N` + `~+N`/`~-N`, `type -t/-a/-p/-P/-f` + `declare -f` real `body_src`, streaming physical line offsets + `ArithCmd.line` + `ParseError.warnings` + `UnclosedCmdSubst`, `-ce` combined short flags, `$-` Bash 5.3 order, **`9/9` POSIX focus subset**, and **`52/86` (60.5%) GNU Bash 5.3 suites** (`2,426` diff lines)!
- Native binary: `3,091.8 KiB` (`./osh-blood-release`, includes pure Blood `pkg/regex` UCD 16.0.0 tables; no LLVM or external JIT dependency).
- Differential suite vs `/bin/sh` (`scripts/diff-posix.sh`): `65 / 65` passed (JIT ON and OFF).

## Cross-Implementation Comparison vs Rust `osh` (`876c806`, `v0.1.2`)

Release builds:
- `osh-rust`: `rust-forge build --release --locked --bin osh` (`12.9 MiB`, `target/forge/release/osh`)
- `osh-blood`: `blood build --release --lto thin osh_cli.main -o ./osh-blood-release` (`3,091.8 KiB`)
- References: `/usr/bin/dash` (`139.0 KiB`), `/usr/bin/bash` (`1.2 MiB`)

### Shared Test Suites

| Suite | `osh-blood` (JIT ON / OFF) | `osh-rust` (JIT ON / OFF) | `/usr/bin/dash` |
| --- | :---: | :---: | :---: |
| `scripts/diff-posix.sh` (65 cases vs `/bin/sh`) | **65 / 65** / **65 / 65** | 57 / 65 / 57 / 65 | — |
| `scripts/run-rust-posix-tests.py` (33 ported Rust POSIX cases) | **33 / 33** / **33 / 33** | 32 / 33 / 32 / 33 | 32 / 33 |
| GNU Bash 5.3 official suite (full 86 tests) | **52 / 86** (60.5%; **9/9 POSIX focus, 0 diff**; `alias`, `array2`, `attr`, `braces`, `case`, `comsub`, `comsub-eof`, `comsub-posix`, `coproc`, `cprint`, `dbg-support2`, `dirstack`, `dynvar`, `exp-tests`, `extglob`, `extglob2`, `extglob3`, `getopts`, `globstar`, `herestr`, `ifs`, `ifs-posix`, `input-test`, `invert`, `iquote`, `lastpipe`, `mapfile`, `more-exp`, `nquote`, `nquote1`, `nquote2`, `nquote3`, `nquote4`, `nquote5`, `parser`, `posix2`, `posixexp`, `posixexp2`, `posixpat`, `posixpipe`, `precedence`, `procsub`, `quote`, `read`, `rhs-exp`, `rsh`, `set-e`, `shopt`, `strip`, `test`, `tilde`, `tilde2`; `2,426` diff lines; 1 timeout: `jobs`) | **86 / 86** | — |

### Vetted POSIX Benchmarks — Wave 25 (7 interleaved rounds, 1 warmup, `err = 0`)

Host: Linux x86-64, 16 cores, load avg `2.64 / 4.10 / 6.36`. Exact stdout and exit status `0` verified on every run.

| Workload | `osh-rust` JIT ON (p50) | `osh-blood` JIT ON (p50) | `osh-blood` vs `osh-rust` | `osh-blood` JIT OFF (p50) | `osh-rust` JIT OFF (p50) | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (50× `-c ':'`) | 38.37 ms (`0.77`/ea) | **25.02 ms** (`0.50`/ea) | **0.65×** (`1.53×` faster) | **25.47 ms** | 36.35 ms | 27.42 ms | 37.06 ms |
| `B2_arith_loop_200k` | 2.37 ms (`2.24–2.50`) | **1.32 ms** (`1.25–1.45`) | **0.56×** (`1.80×` faster) | 421.59 ms | 258.67 ms | 142.49 ms | 365.37 ms |
| `B3_branch_loop_50k` | 2.30 ms (`2.22–2.37`) | **1.28 ms** (`1.24–1.38`) | **0.56×** (`1.80×` faster) | 257.98 ms | 120.33 ms | 75.31 ms | 176.66 ms |
| `B4_func_calls_10k` | 2.21 ms (`1.50–2.96`) | **1.00 ms** (`0.74–1.85`) | **0.45×** (`2.21×` faster) | 36.10 ms | 27.07 ms | 9.67 ms | 33.63 ms |
| `B5_glob_trim_20k` | 2.24 ms (`2.03–2.52`) | **1.00 ms** (`0.91–1.17`) | **0.45×** (`2.24×` faster) | 60.11 ms | 43.40 ms | 24.82 ms | 65.71 ms |
| `B6_e2e_mixed_script` (~600L file) | 4.13 ms (`3.96–4.55`) | **3.29 ms** (`3.08–3.58`) | **0.80×** (`1.26×` faster) | **3.14 ms** | 4.15 ms | 1.80 ms | 3.63 ms |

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
