# `osh-blood` architecture

`osh-blood` is a six-package Blood workspace (`osh`, `osh.sys`, `osh.jit`, `osh.zle`, `osh.runtime`, and `osh-cli`) implementing POSIX `sh`, Bash 5.3, and Zsh 5.9.3 with a pure-Blood Tier-2 OSR JIT and a pure-Blood interactive line editor.

## Workspace layout

```text
osh-blood/
├── workspace.blood                  # Pins toolchain "0.0.29" and workspace members
├── app/                             # Package `osh-cli`: thin multicall CLI wiring Live layers
│   ├── package.blood
│   ├── main.blood                   # Entrypoint, Live capability layers, dialect dispatch
│   ├── cli_args.blood               # argv[0] login/dialect parsing and GNU/Zsh flags
│   ├── startup_rc.blood             # Zsh, Bash, and POSIX startup and logout RC sequence
│   ├── multicall.blood              # shims-dir, install-shims, doctor, cache, version, help
│   ├── login_shell.blood            # /etc/shells validation and chsh integration
│   ├── script_exec.blood            # Script eval, -c eval, non-ZLE interactive stdin loop
│   ├── interactive.blood            # ZLE session setup, history tracker, OSC 7, PROMPT_SP
│   ├── interactive_loop.blood       # Key decode loop, fd watches, Bash RL and ZLE dispatch
│   ├── interactive_tty.blood        # Raw/cooked termios, ttyctl, TERM=dumb helpers
│   ├── interactive_zle_bridge.blood # Keymap sync, user widgets, comp menu, autosuggest bridge
│   ├── bash_comp_host.blood         # Bash interactive complete/compgen/compopt host
│   ├── bash_rl_host.blood           # Bash Readline key-sequence, macro, and bind -x host
│   ├── heredoc_check.blood          # Stdin heredoc completeness scanner
│   ├── stdin_eval.blood             # Stdin history expansion and Zsh parse diagnostics
│   ├── pretty_print.blood           # Bash --pretty-print formatter
│   └── cli_tests.blood
├── osh/                             # Package `osh`: pure frontend and state (zero FFI)
│   ├── package.blood
│   ├── core/                        # ByteStr, Symbol/Interner, ShellOptions, Span/Diag, quoting
│   ├── hir/                         # Arena-backed HirUnit, branded IDs, structural verifier
│   ├── pattern/                     # Glob, extglob, brace, and ERE bridge (pkg/regex)
│   ├── parse/                       # POSIX/Bash/Zsh lexer, parser, arith, cond, histexpand
│   └── state/                       # ScopeStack, PrivateFdTable, ShellState, ZshState, zle_comp_types
├── osh/sys/                         # Package `osh.sys` (FFI #1): osh_sys.c and typed effect services
├── osh/jit/                         # Package `osh.jit` (FFI #2): MIR, opt, x64/ARM64 codegen, osh_jit.c
├── osh/zle/                         # Package `osh.zle`: pure-Blood line editor (zero FFI)
├── osh/runtime/                     # Package `osh.runtime`
│   ├── package.blood
│   ├── builtins/                    # Static enum-dispatched POSIX, Bash, and Zsh builtins
│   └── vm/                          # Tier-1 bytecode VM, OBC1 v5 cache, OSR bridge, expansions
├── conformance/                     # Shared behavioral, MCP, PTY, and Zsh bench suites (synced with osh)
│   ├── run.py                       # Unified suite runner (--edition blood|rust --suite ci|pty|bench|all)
│   ├── sync.py                      # Manifest generator and dual-repo SHA-256 drift verifier
│   ├── MANIFEST.sha256              # Deterministic file digest manifest
│   ├── test-dialect-isolation.py    # Differential cross-dialect isolation harness vs zsh/bash/dash
│   ├── test-mcp-contract.py         # Standalone MCP contract and semantic regression suite
│   ├── bench-zsh-hot.py             # 9-scene Zsh hot-path benchmark harness (Z1-Z8 + Z7b)
│   ├── test-pty-zle.py              # PTY ZLE editing, paste, and completion tests
│   ├── test-pty-jobctl.py           # PTY foreground tpgid, disown, and job-control tests
│   ├── test-pty-autosuggest.py      # PTY autosuggest, wrapped Tab, and Bash bind -x tests
│   └── test-pty-atuin.py            # PTY Atuin inline protocol and multiline ZLE tests
├── scripts/
│   ├── check-parity-gate.sh         # Seven-step release gate
│   ├── check-formal.sh              # TLA+ everystate runner and conformance test driver
│   ├── check-coverage.sh            # Blood PGO coverage measurement and baseline gate
│   ├── diff-posix.sh                # 65-case differential suite vs /bin/sh
│   ├── run-rust-posix-tests.py      # 33-case shared POSIX suite
│   ├── bench-vs-rust.py             # Interleaved B1-B6 POSIX benchmark harness
│   └── test-dogfood-zshrc.py        # End-to-end ~/.zshrc smoke and startup profiler
└── docs/
    ├── assets/                      # Dark/light brand and benchmark SVGs
    ├── architecture.md
    ├── install.md
    ├── parity-roadmap.md
    └── tla/                         # Five TLA+ specs and eleven negative-control mutants
```

## Package and layer dependency DAG

```mermaid
flowchart BT
    core["osh.core (pure)"]
    sys["osh.sys (FFI #1)"] --> core
    hir["osh.hir (pure)"] --> core
    pat["osh.pattern (pure)"] --> core
    parse["osh.parse (pure)"] --> core
    parse --> hir
    state["osh.state (pure + verify)"] --> core
    state --> hir
    state --> pat
    jit["osh.jit (FFI #2 + verify)"] --> core
    jit --> hir
    zle["osh.zle (pure)"] --> core
    zle --> sys
    bi["osh.builtins"] --> core
    bi --> sys
    bi --> hir
    bi --> pat
    bi --> state
    vm["osh.vm"] --> core
    vm --> sys
    vm --> hir
    vm --> pat
    vm --> parse
    vm --> state
    vm --> jit
    vm --> bi
    vm --> zle
    app["osh-cli (app/main.blood)"] --> core
    app --> sys
    app --> hir
    app --> parse
    app --> state
    app --> jit
    app --> zle
    app --> vm
```

`scripts/check-parity-gate.sh` step `[0/7]` enforces these static boundaries on every build:

- Only `osh/sys` (FFI #1) and `osh/jit` (FFI #2) declare FFI symbols and link C11 shims. All other packages contain zero FFI and zero `std.Unsafe` usage.
- `osh/jit` has no dependency on `osh/sys` or `osh/state`.
- `osh/runtime/builtins` has zero imports from `osh.vm`, `osh.jit`, or `osh.zle`.
- `osh/zle` has zero imports from `osh.vm`, `osh.jit`, or `osh.builtins`.
- `osh/runtime`'s dependency on `osh/zle` is used only by the inline completion hook in `osh/runtime/vm/zsh_zle_comp_hook.blood`.
- Every `.blood` file stays at or below `720` lines, and production files contain zero `.unwrap(` calls.

### Capability handler confinement

Blood `0.0.23` cannot self-handle recursive or effect-polymorphic `provide { ... }` blocks inside library layers (`anomalyco/blood#5465`). Therefore, `provide { ... }` blocks are allowed only in `app/`, `osh/sys/` test mocks, and `*_tests.blood` files. Production library functions declare `needs { ... }` effects (such as `ShellVmSys`, `ShellIoSys`, `ShellProcSys`, and `JitRuntime`) and receive live handlers from `app/main.blood` or mock layers from tests.

## Tier-2 OSR JIT (`osh/jit`)

- **HIR-to-MIR lowerer (`osh/jit/lower_hir.blood`).** Lowers `Stmt.While` and `Stmt.ForArith` loops (including `until`, `!`, `[ ... ]`, `test ...`, `if`/`elif`/`else`, `&&`/`||`, `break`, `continue`, arithmetic assignments, pure-arithmetic function inlining, and string-slice / `case` OSR loops) into compact SSA MIR (`osh/jit/mir.blood`). Tracks `read_mask`, `write_mask`, and `cond_write_mask` for up to `64` slots.
- **Optimization passes (`osh/jit/opt.blood`).** Runs four passes: loop-invariant slot hoisting into block 0, constant folding and algebraic simplification with wrapping overflow, copy propagation with intra-block redundant `LoadSlot` elimination, and dead-code elimination preserving `StoreSlot`, `DivMod`, and `Safepoint`.
- **x86-64 encoder and codegen (`osh/jit/x64.blood`, `osh/jit/codegen_x64.blood`).** Pure-Blood x86-64 encoder with ModRM/SIB and `rel32` backpatching. Promotes up to `6` loop slots into `r15`, `r8`, `r9`, `r10`, `rsi`, and `rdi`, accumulates dirty slot bits in `rbx`, polls `pending_sig_ptr` at every loop header (`Safepoint`), and guards `rhs == 0` and `INT64_MIN / -1` before `idiv`.
- **AArch64 encoder and codegen (`osh/jit/arm64.blood`, `osh/jit/codegen_arm64.blood`).** Pure-Blood ARMv8-A encoder and AAPCS64 lowering matching `codegen_x64.blood`'s exit codes (`0` = Ok, `1` = DeoptDivZero, `2` = DeoptSignal) and promotion model (`x19` through `x24`, `x28` dirty mask). Instruction words are checked with `llvm-mc -triple=aarch64 -disassemble`; native execution on ARM64 hardware is not yet verified.
- **W^X page-sealed `CodeArena` (`osh/jit/osh_jit.c`, `osh/jit/arena.blood`).** On Linux, allocates `PROT_NONE`, transitions fresh pages `PROT_NONE` -> `RW` -> `RX` with `0xCC` trap padding, and never remaps published pages writable. On macOS, uses `MAP_JIT` with `pthread_jit_write_protect_np` and `sys_icache_invalidate`.
- **OSR bridge (`osh/runtime/vm/osr.blood`).** Enters native code after `OSR_THRESHOLD = 32` loop-header hits unless `OSH_NO_JIT=1`, `xtrace`, `verbose`, `noexec`, `allexport`, or active traps disable it. Validates `readonly` and `nounset` before entry, writes back only slots marked in `dirty_mask`, and deopts cleanly to Tier-1 on divide-by-zero or pending signal.

## Formal verification

`osh-blood` uses two complementary formal verification layers:

1. **TLA+ specs (`docs/tla/`, checked by `scripts/check-formal.sh` via `everystate`).** Five specs (`IndexedArrayMaxKey`, `Obc1CacheCoherence`, `OsrArithForBridge`, `ZleAsyncWatchBridge`, `ZshDynamicScopeTypeset`) plus `11` negative-control mutants under `docs/tla/mutants/` that must each exit `12`.
2. **In-tree `pkg/verify` models and conformance suites.** Eight real-implementation `Spec.conform` suites (`osh/state/fd_conform_tests.blood`, `osh/state/job_verify_tests.blood`, `osh/state/scope_pool_verify_tests.blood`, `osh/jit/arena_conform_tests.blood`, `osh/sys/pipe_above_stdio_conform_tests.blood`, `osh/sys/fg_jobctl_conform_tests.blood`, `osh/sys/histfile_conform_tests.blood`, `osh/sys/zle_watch_conform_tests.blood`), `23` `verify.breaks` mutants, `11` `verify.property` tests, and 3-way JIT differential checks (`osh/jit/jit_diff_tests.blood`).

## Blood-vs-Rust architectural mapping

| Concern | Rust `osh` | Blood `osh-blood` |
| --- | --- | --- |
| Binary-safe strings | `SmallBytes` (`24 B` enum) | `osh.core.ByteStr` wrapping `std.bytes.Bytes` |
| OS capability boundary | Seven-trait `OsWorld` and `MockWorld` | Typed effects (`FdIo`, `ProcessOps`, `FsOps`, `SignalOps`, `JobCtlOps`, `TtyOps`, `ShellExtOps`) with `*.Live` and `*.Null` |
| Unsafe and C isolation | `osh-sys` and `osh-jit` | `osh/sys/osh_sys.c` and `osh/jit/osh_jit.c` |
| Builtin dispatch seam | `&mut dyn EvalHost<W>` callbacks | `BuiltinKind` and `BuiltinOutcome` enums (no `osh.builtins` to `osh.vm` edge) |
| Tier-2 JIT backend | `osh-forge-*` crates | Pure-Blood MIR, `osh/jit/x64.blood`, and `osh/jit/arm64.blood` |
| Formal verification | TLA+ specs via `everystate` | Five TLA+ specs (`11` mutants) plus `pkg/verify` models (`8` `Spec.conform` suites, `23` `verify.breaks` mutants) |

## Functional requirements to design parameters matrix

| ID | Requirement | Primary layer |
| --- | --- | --- |
| FR1 | Binary-safe strings, symbols, options, quoting | `osh.core` |
| FR2 | Capability-split POSIX syscalls, signals, mock layers | `osh.sys` |
| FR3 | Arena semantic HIR and verifier | `osh.hir` |
| FR4 | Iterative glob, extglob, brace, and ERE bridge | `osh.pattern` |
| FR5 | POSIX, Bash, and Zsh lexing, parsing, and diagnostics | `osh.parse` |
| FR6 | Scoped vars, `PrivateFdTable`, `ShellState`, job table | `osh.state` |
| FR7 | MIR, opt passes, OSR lowerer, x64/ARM64 codegen, `CodeArena` | `osh.jit` |
| FR8 | Pure-Blood interactive editor, keymaps, completion, history sync | `osh.zle` |
| FR9 | Core POSIX, Bash, and Zsh builtins without VM cycle | `osh.builtins` |
| FR10 | Tier-1 bytecode VM, OBC1 v5 cache, OSR bridge, expansions, jobctl | `osh.vm` |
| FR11 | Thin multicall CLI, RC sequence, Bash RL/progcomp hosts, Live layers | `osh-cli` |

| FR \ DP | core | sys | hir | pattern | parse | state | jit | zle | builtins | vm | app |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **FR1** | **X** | | | | | | | | | | |
| **FR2** | X | **X** | | | | | | | | | |
| **FR3** | X | | **X** | | | | | | | | |
| **FR4** | X | | | **X** | | | | | | | |
| **FR5** | X | | X | | **X** | | | | | | |
| **FR6** | X | | X | X | | **X** | | | | | |
| **FR7** | X | | X | | | | **X** | | | | |
| **FR8** | X | X | | | | | | **X** | | | |
| **FR9** | X | X | X | X | | X | | | **X** | | |
| **FR10** | X | X | X | X | X | X | X | X | X | **X** | |
| **FR11** | X | X | X | | X | X | X | X | | X | **X** |

The dependency matrix is strictly lower triangular.
