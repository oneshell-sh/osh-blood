# Parity Roadmap: `osh-blood` to Rust `osh` (`v0.1.2` / `876c806`)

Measured source gap (excluding tests):

| Subsystem | Rust `osh` (LOC) | Blood `osh-blood` (LOC) | Ratio |
| --- | ---: | ---: | ---: |
| `core` | 3,211 | 450 | 7.1x |
| `sys` | 12,312 | 1,171 | 10.5x |
| `hir` | 8,546 | 528 | 16.2x |
| `pattern` | 9,228 | 338 | 27.3x |
| `parse` | 16,771 | 1,896 | 8.8x |
| `state` | 17,134 | 466 | 36.8x |
| `jit` | 22,971 | 1,835 | 12.5x |
| `builtins` | 49,278 | 1,484 | 33.2x |
| `vm` | 57,556 | 2,224 | 25.9x |
| `zle` | 13,995 | 0 | absent |
| `app` / `osh` | 10,951 | 211 | 51.9x |
| **Total** | **221,953** | **10,603** | **20.9x** |

Closing a 21x scope gap requires 7 sequenced, verifiable waves. Each wave ends with a green release gate measured against the real Rust `osh` test suites and benchmarks.

## Wave 1 (Current): POSIX Core Parity + VM Hotpath + JIT Function Inlining
- **Scope**:
  - `osh-core` / `osh-parse`: POSIX/Bash `set` quoting (`\'`, `#` at index 0), line continuation inside double quotes, `"${x:-...}"` quote-state handling, unquoted tilde parsing in assignments (`foo=bar:~`, `PATH=~/bin:~/tmp/bin`, `~ch\et`).
  - `osh-pattern` / `osh-builtins`: POSIX.2 collating symbols (`[[.a.]]`, `[[.hyphen.]-9]`, invalid range handling), equivalence classes (`[[=b=]]`), `printf %q`, `set -o posix`.
  - `osh-vm`: Function `HirUnit` compaction on `Stmt.FuncDef`, lazy `OsrCache` creation only for chunks containing `OsrCheck`, unquoted fast path for `case` and `${#}`/`${%}` trimming, assignment colon-tilde expansion.
  - `osh-jit`: Pure-arithmetic shell function inlining inside `lower_hir.blood` (`analyze_while_loop_with_funcs`), unblocking `B4_func_calls_10k` native OSR execution.
- **Gate**: `scripts/check-parity-gate.sh` green (`blood check`, `blood test`, `diff-posix.sh` 65/65, `run-rust-posix-tests.py` 33/33, improved Bash 5.3 POSIX subset, `B4` / `B5` / `B6` benchmarked with `err = 0`).

## Wave 2: Bash 5.3 Data Model & Syntax
- Indexed and associative arrays, `declare` / `typeset` / `local` attributes, namerefs (`local -n`).
- `[[ ... ]]` with regex (`=~`), `(( ... ))`, `for (( ... ))`, brace expansion (`{a,b}`, `{1..10}`), extglob, process substitution (`<(...)` / `>(...)`), here-strings (`<<<`).
- **Gate**: >= 50 / 86 GNU Bash 5.3 official tests passing.

## Wave 3: Bash 5.3 Builtins & Runtime
- `shopt`, `mapfile` / `readarray`, `pushd` / `popd` / `dirs`, `complete` / `compgen`, `coproc`, `printf -v`, `read` flags (`-a`, `-d`, `-n`, `-t`, `-p`), `jobs` / `fg` / `bg`, `time` keyword.
- `PIPESTATUS`, `FUNCNAME`, `BASH_SOURCE`, `PROMPT_COMMAND`, `BASH_EXECUTION_STRING`, `trap` subshell/EXIT/ERR/DEBUG/RETURN parity.
- **Gate**: 86 / 86 GNU Bash 5.3 official tests passing (0 differing lines).

## Wave 4: Zsh 5.9.3 Dialect & Expansion
- `DialectId.Zsh` multicall mode, 1-based arrays, parameter expansion flags (`${(f)...}`, `${(s)...}`, `${(j)...}`, `${(q)...}`), glob qualifiers.
- `setopt` / `unsetopt`, `emulate`, `autoload`, `repeat`, `try` / `always`, `typeset -T`, `whence`, `print`, `zparseopts`.
- **Gate**: >= 900 / 1,454 Zsh 5.9.3 `.ztst` cases passing.

## Wave 5: 26 Zsh Modules & Bytecode Cache
- Built-in modules: `zsh/parameter`, `zsh/datetime`, `zsh/stat`, `zsh/system`, `zsh/mathfunc`, `zsh/regex`, `zsh/pcre`, `zsh/zutil`, `zsh/zprof`, `zsh/zpty`, `zsh/zselect`, `zsh/sched`, `zsh/net/tcp`, `zsh/net/socket`, `zsh/curses`, `zsh/zle`, `zsh/zleparameter`, `zsh/attr`, `zsh/clone`, `zsh/db/gdbm`, `zsh/nearcolor`, `zsh/param/private`, `zsh/termcap`, `zsh/terminfo`, `zsh/watch`, `zsh/zftp`.
- On-disk bytecode cache (`.zwc` equivalent) respecting `OSH_NO_CACHE=1`.
- **Gate**: 1,454 / 1,454 Zsh 5.9.3 `.ztst` executed; 59 / 65 upstream `Test/ztst.zsh` passing.

## Wave 6: Interactive Editor, Job Control & Formal Conformance
- New `pkg/osh/zle` (raw mode, fd watch fairness, completion UI, syntax highlighting, history sync).
  - **Known design constraints synced from Rust `osh`**:
    - Under `alwayslastprompt` (default on), `compinit` / `_main_complete` must render through ZLE's structured multi-column/grouped overlay with arrow-key menu navigation instead of writing raw single-column stdout (only `setopt noalwayslastprompt` writes raw stdout; ref `osh/crates/osh-zle/src/completion/menu.rs`, `osh/crates/osh-builtins/src/comp/render.rs`, `osh/crates/osh/tests/pty_compinit_menu.rs`).
    - `zle redisplay` must only redraw the prompt/line inline and must NOT clear the screen (`clear-screen`).
- Full foreground/background job control and PTY test matrix.
  - **Known gap synced from Rust `osh` (`herdr` `/proc/<pid>/stat` `tpgid` detection)**:
    - Add `setpgid`/`getpgrp`/`tcsetpgrp`/`tcgetpgrp` to `pkg/osh/sys/osh_sys.c` and reset `SIGINT`/`SIGQUIT`/`SIGTSTP`/`SIGTTIN`/`SIGTTOU` to `SIG_DFL` in `reset_signals_for_child()`.
    - Initialize the interactive shell PGID and ignore job-control signals in `app/main.blood`'s interactive loop.
    - Route normal external commands, `command <ext>`, `exec <ext>`, and `exec_pipeline` through a **single shared** foreground `setpgid` + `tcsetpgrp` handover + signal reset + TTY reclaim path (ref `osh/crates/osh-vm/src/vm/external.rs` `spawn_direct_fg`, `osh/crates/osh-builtins/src/system/lookup.rs`, `osh/crates/osh-vm/src/vm/step/exec_builtin.rs`, `osh/crates/osh/tests/pty_jobctl_tui.rs`).
    - **`exec <external>` parity gaps synced from Rust `osh`**:
      - Honor `shopt -s execfail` and interactive-mode non-exit on `execve` failure in `pkg/osh/runtime/vm/exec.blood` (currently unconditionally returns `.Some(.Exit(code))`).
      - Save/restore `sigaction` on `execve` failure, roll back redirs via `f2.restore`, and rely on `O_CLOEXEC`/`FD_CLOEXEC` for private FDs instead of calling `close_private_fds` before `execve` (ref `osh/crates/osh-sys/src/unix/fork_exec.rs` `exec_replace_with_envp`, `osh/crates/osh-vm/src/vm/step/exec_builtin.rs`).
      - Parse `exec -c`, `-l`, and `-a name` in `pkg/osh/runtime/builtins/meta.blood` (`builtin_exec`).
- All 7 TLA+ state machines conformed via `verify.Spec.conform` (`HistFileSync`, `FgJobControl`, `OsrDeoptBridge`, `ZleFdWatchFairness`, `PipeAboveStdio`, `FdTableLifecycle`, `JitCodeArenaLifecycle`).

## Wave 7: ARM64 Tier-2 JIT & String/Glob/Array Lowering
- Pure-Blood ARM64 encoder/codegen (`pkg/osh/jit/arm64.blood`).
- Lower `${#}`, `${%}`, `case` glob (`B5`), and array indexing into native Tier-2 OSR loops.
- **Gate**: Full release benchmark parity or lead across `B1`–`B6` vs Rust `osh` (`err = 0`).
