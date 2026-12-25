# `osh-blood` Architecture

`osh-blood` is a **5+1 package** Blood workspace (`osh`, `osh.sys`, `osh.jit`, `osh.runtime`, `osh.zle`, `osh-cli`) implementing a layered POSIX `sh`, Bash 5.3, and initial Zsh 5.9.3 vertical slice of OneShell (`osh`) with a pure-Blood Tier-2 x86-64 OSR JIT (`osh.jit`) and ARM64 encoder/codegen.

## Workspace Layout and Dependency DAG

```text
osh-blood/
├── workspace.blood        # Pins toolchain "0.0.23" and lists workspace members ("osh", "osh/**", "app")
├── app/                   # Thin multicall CLI (`osh`, `osh-blood`, `sh`, `dash`, `bash`, `rbash`, `zsh`, `ksh`, `shims-dir`, `install-shims`, `doctor`, `cache`, `login-shell`) wiring Live layers
│   ├── main.blood         # Entrypoint wiring Live capability layers, lazy ZshState init, dialect & execution dispatch
│   ├── cli_args.blood     # argv[0] login/dialect resolution, GNU/Zsh long & short flags, --dump-strings (rc=2), SHELLOPTS/BASHOPTS import
│   ├── startup_rc.blood   # Lazy Zsh fpath population, Zsh/Bash/POSIX startup & logout RC sequence
│   ├── multicall.blood    # shims-dir, atomic install-shims, doctor, cache [status|clear], version/help dispatch
│   ├── login_shell.blood  # /etc/shells & /etc/passwd validation and chsh integration for `osh login-shell`
│   ├── script_exec.blood  # Script file eval, -c alias-aware eval, non-ZLE stdin loop, SHLVL bump
│   ├── interactive.blood  # Interactive ZLE session setup (`ZleConfig`, `HistFileTracker.with_mode`, PS1/PS2/RPROMPT, PROMPT_COMMAND, OSC 7, PROMPT_SP)
│   ├── interactive_loop.blood # Interactive key decode loop (`should_timeout_escape`, user widget preapply, EINTR/SIGWINCH, `zle -F`, `Ctrl-O`, pre-exec clear)
│   ├── interactive_tty.blood  # TTY raw/cooked termios & `ttyctl` lock, TERM=dumb/NO_COLOR/OSC 7/PROMPT_SP helpers
│   ├── interactive_zle_bridge.blood # ZLE keymap sync, `user:` widget bridge (`$KEYS`/`$CUTBUFFER`/`$POSTDISPLAY`), autosuggest detection, compdef bridge
│   ├── heredoc_check.blood # Stdin heredoc completeness scanner
│   ├── stdin_eval.blood   # Stdin history expansion & Zsh parse diagnostic helpers
│   ├── pretty_print.blood # Bash `--pretty-print` formatter
│   └── cli_tests.blood    # Unit tests for invocation, --dump-strings, OSH_NO_JIT, multicall/shims, RC order, and POSTDISPLAY sync
├── osh/
│   ├── package.blood      # Package `osh`: core, hir, pattern, parse, state (pure + pkg/verify)
│   ├── core/              # Binary-safe ByteStr, Symbol/Interner, ShellOptions, Span/Diag, posix_quote
│   ├── hir/               # Arena-backed HirUnit, branded IDs, structural verifier
│   ├── pattern/           # Pure-Blood iterative binary-safe glob, extglob, ERE (pkg/regex), trim
│   ├── parse/             # Lexer (lexer_scan.blood, lexer_ops.blood, tokenize_zsh, zsh_cond_depth), parser.blood/parser_simple.blood, word.blood/word_param.blood, arith/cond/histexpand.blood/histexpand_mods.blood parsers, parse_diag.blood, case_parse.blood, func_fmt/func_body_fmt.blood/zsh_func_fmt.blood/heredoc_fmt.blood, zsh_parse/zsh_stmt_rewrites/zsh_rewrites/zsh_scan/zsh_ext/zsh_params, POSIX/Bash/Zsh grammar
│   ├── state/             # ScopeStack, PrivateFdTable, ShellState (`err_trap_fired`, `func_start_line`, `eval_depth`, `cmd_hash_hits`), VarAttrs (`unique`, `pad_mode`, `pad_width`) + var_format.blood + var_declare_fmt.blood, assoc/array (arrays_declare.blood)/history/comp/zsh_state (ZshMathFuncDef/last_math_val/last_signed_status/flock_paths/flock_fds/global_aliases/zmodload/tied_vars/enabled_features/private_vars/pending_emulate_eval/sticky_func_opts/active_sticky_opts/buf_stack)/zsh_prompt (shared prompt expander)/bash_hash (FNV-1 bucket order), FdTableLifecycle model
│   ├── sys/               # Package `osh.sys` (FFI #1): osh_sys.c (incl. SIGURG, TIOCSWINSZ, osh_sys_zpty_spawn_env, O_NONBLOCK, stat_meta, getpwuid_r/getgrgid_r/getpwnam_r, tty_set_echo, sig_disposition, g_sigchld_count, osh_has_non_chld_pending, encode_codepoint/decode_mb_char iconv) + libs:["m"] + Typed Effects (FdIo/ProcessOps/FsOps/SignalOps/SignalQueryOps/SigchldCountOps/LocaleEncodeOps/LocaleDecodeOps/JobCtlOps/TtyOps/TtySizeOps/FdNonblockOps/FileMetaOps/UserGroupOps/PasswdLookupOps/FdWatchOps/ZshSysOps/GroupOps/RealpathOps/ZshFilesOps/ZshFilesExtraOps/ZshNetOps/ZshAttrOps/MathOps/WcharOps/WcharLocaleOps/StrftimeOps/StrftimeBytesOps/HostnameOps/ZselectOps/TerminfoOps/ZptyOps/ZptySpawnOps/ZptyIoOps/FileLockOps/FileLockTimeoutOps/MonotonicClockOps/JobWaitOps/WcwidthOps/FsMutOps) + unified 22-op `ShellExtOps` facade (`shell_ext_ops.blood`) + 4 verify models + live PTY/ZptyOps/ZptySpawnOps/ZptyIoOps/SignalQueryOps/SigchldCountOps/LocaleEncodeOps/LocaleDecodeOps/ShellExtOps/zsh_tty_size/zsh_nonblock/zsh_stat_meta/zsh_user_group round-trip tests
│   ├── jit/               # Package `osh.jit` (FFI #2): MIR, 4 opt passes, HIR OSR lowerer, x64 + ARM64 encoders/codegens, backend.blood dispatch, osh_jit.c W^X CodeArena, 2 verify models
│   └── runtime/           # Package `osh.runtime` (deps include `osh.zle`, used solely by `vm/`): static DAG-checked builtins + vm
│       ├── builtins/      # Static enum-dispatched POSIX/Bash/Zsh builtins returning BuiltinOutcome (meta_state.blood, hash_cmd.blood, cd_pwd.blood, echo_builtin.blood, local_set.blood, printf_float.blood, shopt_unset.blood, bash_decl_func.blood, bash_decl_arith.blood, bash_decl_outcome.blood, bash_decl_sub.blood, builtin_helpers.blood, read_ifs.blood, kill_cmd.blood, wait_cmd.blood, history_fc.blood, bash_decl_helpers.blood, complete_cmd.blood, compgen_cmd.blood, zsh_typeset_compat.blood, zsh_builtins.blood, zsh_bindkey.blood, zsh_computil.blood, zsh_compadd.blood, zsh_compadd_match.blood, zsh_compadd_split.blood, zsh_compargs.blood, zsh_compargs_types.blood, zsh_compargs_spec.blood, zsh_compargs_excl.blood, zsh_compargs_opts.blood, zsh_compargs_walk.blood, zsh_compdesc.blood, zsh_db_gdbm.blood, autoload_suspend.blood, zsh_setopt.blood, zsh_terminfo.blood (echoti), zsh_whence.blood, zsh_print.blood, zsh_printf.blood, zsh_pcre.blood, zsh_zregexparse.blood, zsh_zmodload.blood, zsh_zmodload_features.blood, zsh_zpty.blood, zsh_zutil_cmds.blood, zsh_modules.blood, zsh_sysio_typeset.blood, zsh_compat.blood, zsh_typeset_pad.blood, zsh_system.blood; zero osh.vm/osh.jit/osh.zle imports)
│       └── vm/            # Tier-1 statement bytecode compiler/VM (vm.blood/vm_compound.blood/vm_ctrl.blood), OSR bridge, exec.blood/exec_dbg_try.blood/exec_builtin.blood/bash_exec_expand.blood, zsh_rm_star.blood (RM_STAR_SILENT pre-exec guard), zsh_zle_comp_hook.blood (inline DAG-safe zle completion seam w/ multi-group & menu replay), command_lookup.blood, alias_expand.blood/alias_heredoc.blood, array_expand.blood/array_dyn_env.blood, assoc_expand.blood/zsh_assoc_glob.blood, param_transform.blood/param_transform_fmt.blood, field_split.blood/field_split_utf8.blood, redir.blood/redir_xtrace.blood, assign_exec.blood, history_record.blood, arith.blood/arith_raw_eval.blood/arith_subscript.blood/arith_err_fmt.blood, func_call.blood, pipeline_status.blood, word_expand.blood, zsh_brace_expand.blood, zsh_hash_char.blood/zsh_backref_subst.blood, zsh_tied_sync.blood/zsh_runtime_hooks.blood, zsh_multio.blood, zsh_dyn_assoc.blood, zsh_scalar_sub.blood, zsh_raw_param.blood, zsh_trap_scope.blood, jobctl_exec.blood foreground handover/reclaim, whole-file source fast path (has_alias_def_cmd: main_hl 264.1ms->7.8ms), command_not_found_handler, emulate -c + sticky_func_opts, func_start_line + HirUnit.body_open_line relative diagnostics, zsh_expand.blood/zsh_expand_advanced_tests.blood 1-indexed/flags, zsh_rc_expand.blood, zsh_submatch.blood, glob_qualifiers.blood, glob_e_qual.blood, zsh_assign.blood, zsh_cond_helpers.blood, cond_ci_match.blood, zsh_extglob.blood/zsh_extglob_match.blood, zsh_charclass.blood, zsh_assoc_sub.blood, zsh_flag_ops.blood/zsh_sort_ops.blood, zsh_cmdsubst_flags.blood, zsh_cmdsubst_alt.blood, zsh_mods.blood/zsh_glob_sort.blood, zsh_unicode.blood/zsh_nested_expand.blood, arith_assign.blood, arith_diag.blood, zsh_mathfunc.blood, zsh_arith.blood/zsh_arith_base.blood, zsh_float_fmt.blood, xtrace_fmt.blood, expansion, arith, coproc, redir, pipelines, trap_autoload.blood, JobTableLifecycle model
│   ├── zle/           # Package `osh.zle` (pure, zero FFI/vm/jit/builtins): VT100/UTF-8 input + bracketed-paste (\x1b[200~..\x1b[201~), LineBuffer (Emacs/Vi), vi_ops.blood (Vi motions/operators/visual/text-objects/repeat/registers), vi_motions.blood, vi_normal.blood, vi_find.blood (f/F/t/T/;/,), vi_change.blood (./r/~), vi_edit.blood (i/I/a/A/s/S/C/cc/dd/yy/p/P), vi_visual.blood (v/V/J/%), vi_visual_textobj.blood (ia/aa shell-arg + visual iw/aw expansion), vi_textobj.blood (text objects + ViRegisters), vi_reg_redraw.blood (linewise/repeated put, :reg, InlineRedrawState), vi_operators.blood (operator-pending count+d/c/y+motion/text-obj), buffer_widgets.blood (push-line/quote-line/quote-region/copy-prev-shell-word/copy-earlier-word), undo.blood (128-snapshot UndoRing undo/redo/auto-undo/split-undo/vi-undo-change tx history), kill_ring.blood (32-entry KillRing, Ctrl-Y yank, Alt-Y yank-pop, Alt-D kill-word), prefix_arg.blood (digit-argument/neg-argument/universal-argument), region.blood (set-mark/exchange-point-and-mark/kill-region/copy-region-as-kill), word/char editing widgets (transpose-chars Ctrl-T, upcase/downcase/capitalize-word Alt-U/L/C), keymap.blood (KeymapRegistry) + keymap_table.blood (KeymapTable: 6 default keymaps, bindkey -A/-N/-D/-l/-M, zle -K), macro.blood (bindkey -s macro replay), hist_sync.blood, complete.blood live FS/PATH Tab completion + compstate.blood ($compstate/$PREFIX/$SUFFIX/$IPREFIX/$ISUFFIX/$WORDS/$CURRENT/zle_complete_apply), grouped CompMenu + menu_filter.blood (prefix/case-insensitive/substring/fuzzy + incremental menu-select search) + list_colors.blood (list-colors/group headers) + comp_groups.blood (DescribedCompItem/DescribedCompGroup, ZLS_COLORS>LS_COLORS, group-order, CompMenu.open_groups bridge, format_comptest_report) + comp_cycle.blood (MenuCycleState atomic menu-complete cycling) + comp_specs.blood (CompOptSpec _arguments/_describe parser & inline help) + comp_match.blood (CompAddAffixes -P/-S/-p/-s/-i/-I, UTF-8 prefix/suffix, capture_comp_context_from_buffers) + comp_matcher.blood (zstyle matcher-list) + CompMenuPolicy + lookup_compdef + bridge_compinit, widgets.blood (incl. kill-whole-line, list-choices + bidirectional Ctrl-R/Ctrl-S i-search), history_search.blood (Alt-P/Alt-N prefix search, up/down-line-or-beginning-search, SubstringSearchState, inline menu status/page/row helpers), vi_search.blood (/ ? n N vi history search), isearch.blood (IsearchSession Ctrl-R/Ctrl-S/$LASTSEARCH/glob/inline highlight), multiline.blood (MultilineBuffers $PREBUFFER/$LBUFFER/$RBUFFER, per-line Ctrl-A/Ctrl-E, self-insert-unmeta Alt-Enter, multi-line nav + BufferStack), vared.blood ($NUMERIC/universal-arg/recursive-edit/vared harness), zle_runtime.blood ($ZLE_STATE/zle -M/-R/-U/-I/push-line-or-edit), fd_hooks.blood ($PREDISPLAY/$POSTDISPLAY/zle -F fair round-robin dispatcher/widget bridge), paste_magic.blood ($ZLE_LINE_ABORTED/send-break/beep/$PASTED atomic bracketed-paste-magic & visual registers), editor_ops.blood (ZleEditor forwarding split), highlight.blood (region_highlight layer-merge delta-SGR), highlight_sgr.blood (unflattened overlapping SGR engine), display_layers.blood (HighlightLayer, zle -R status-line/PREDISPLAY/POSTDISPLAY inline composer), autosuggest.blood (ZleHookRegistry/POSTDISPLAY/region_highlight/zle -N), widget_registry.blood (WidgetRegistry zle -N/-A/-D/-l/-la, alias chains, WIDGET/LASTWIDGET/KEYS), widget_dispatch.blood (MenuSelectPhase/MenuSelectTransition, inline-only guard, resolve_and_classify_widget), zle_params.blood (ZleParamSnapshot/ZleSpecialParams 24 params + bindkey -L/FdWatchRegistry zle -F wired into ZleEditor), editor_keys.blood, inline never-clear renderer (contains_clear_screen guard) + live ghost-text, ZleEditor + FdWatchOps
├── scripts/
│   ├── check-parity-gate.sh # 7-step release gate (DAG/FFI/hygiene, check, test, build, smoke, diff-posix, rust-posix, bash focus)
│   ├── test-dogfood-zshrc.py # End-to-end ~/.zshrc dogfood + startup_compare + startup_phase_profile + tpgid_compare 1:1 handover/reclaim/zombie parity
│   └── diff-posix.sh        # 65-case differential suite comparing ./osh-blood (JIT on & off) vs /bin/sh
└── docs/
    └── architecture.md
```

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
    app["osh (app/main.blood)"] --> core
    app --> sys
    app --> hir
    app --> parse
    app --> state
    app --> jit
    app --> vm
```

Only `osh/sys` (FFI #1) and `osh/jit` (FFI #2) declare `ffi` and link C11 shims. All other modules have zero FFI declarations and zero `std.Unsafe` usage. `osh.jit` does not depend on `osh.sys` or `osh.state`. Internal layer edges inside `osh` and `osh.runtime` (including zero `osh.vm`/`osh.jit`/`osh.zle` imports in `osh/runtime/builtins/`, and zero `osh.vm`/`osh.jit`/`osh.builtins`/FFI in `osh.zle`) are statically enforced by `scripts/check-parity-gate.sh` `[0/7]`. `osh.runtime`'s dependency on `osh.zle` is acyclic and used solely from `osh/runtime/vm/zsh_zle_comp_hook.blood` for the inline `zle` completion seam.

### Capability `provide { ... }` Confinement & Build Workflow (`0.0.23`)

- **Handler confinement (`anomalyco/blood#5465`)**: Blood `0.0.23` cannot self-handle recursive/effect-polymorphic `provide { ... }` blocks inside library code; therefore `provide { ... }` blocks are strictly confined to `app/`, `osh/sys/` (test mocks), and `*_tests.blood` test suites. Production library functions in `osh/`, `osh/jit/`, `osh/runtime/`, and `osh/zle/` declare `needs { ... }` (using `ShellVmSys` / `ShellIoSys` / `ShellProcSys` / `JitRuntime`) and receive handlers from `app/main.blood` or test harnesses.
- **Toolchain & workflow**: `workspace.blood` pins `toolchain: "0.0.23"` (with `OLDEST_CHECKOUT_PIN = 0.0.23`, hydrate dependencies with `blood pkg fetch`). Use `blood test app/cli_tests.blood` (single-file test mode) for fast iteration, `BLOOD_CACHE_MAX_GB` to bound cache disk usage, and `blood check && blood test -k osh_cli && blood lint app/` + `blood build --release --lto full osh_cli.main -o ./osh-blood-release` for gate verification.

## Tier-2 Pure-Blood x86-64 OSR JIT (`osh/jit`)

- **HIR -> MIR OSR lowerer (`lower_hir.blood`).** Analyzes `Stmt.While` loops (including `until`, `!`, `[ ... ]` / `test ...`, `if`/`elif`/`else`, `&&`/`||`, `break`, `continue`, arithmetic assignments) into compact integer CFG/SSA MIR (`mir.blood`). Tracks `read_mask`, `write_mask`, and `cond_write_mask` for up to 64 distinct variables.
- **4 optimization passes (`opt.blood`).** Read-only loop-invariant slot hoisting into block 0, constant folding and algebraic simplification (`@overflow(wrap)`), copy propagation with intra-block redundant `LoadSlot` elimination, and DCE (preserving `StoreSlot`, `DivMod`, `Safepoint`).
- **x86-64 encoder and codegen (`x64.blood`, `codegen_x64.blood`).** Pure-Blood encoder modeled on MIT-licensed `anomalyco/blood/compiler/asm/x64.blood` with full ModRM/SIB handling and `rel32` backpatching. Promotes up to 6 loop slots into `r15`/`r8`/`r9`/`r10`/`rsi`/`rdi`, accumulates dirty slot bits in `rbx`, checks `pending_sig_ptr` at every loop header (`Safepoint`), and guards `rhs == 0` / `INT64_MIN / -1` before `idiv`.
- **W^X page-sealed `CodeArena` (`osh_jit.c`, `arena.blood`).** Linux allocates `PROT_NONE`, publishes fresh pages `PROT_NONE -> RW -> RX` with `0xCC` trap padding, and never remaps published pages back to writable. macOS uses `MAP_JIT` with `pthread_jit_write_protect_np` and `sys_icache_invalidate`. Exposed behind the `JitRuntime` service (`JitRuntime.Live` and pure `JitRuntime.Disabled`).
- **OSR bridge (`osh/runtime/vm/osr.blood`).** Triggers after `OSR_THRESHOLD = 32` header hits (unless `OSH_NO_JIT=1`, `xtrace`/`verbose`/`noexec`/`allexport`, or active traps). Validates `readonly` and `nounset` before entry, commits only slots set in `dirty_mask`, and deopts cleanly back to Tier-1 on division-by-zero or pending signal.
- **AArch64 (ARM64) encoder and codegen (`arm64.blood`, `codegen_arm64.blood`).** Pure-Blood ARMv8-A instruction encoder (`movz`/`movk`/`movn`, ALU, `sdiv`/`msub`, `cmp`/`csel`/`cset`, `b`/`bl`/`b.cond`/`cbz`/`cbnz`/`ret` with `rel26`/`rel19` backpatching, `ldr`/`str`/`stp`/`ldp`, `brk #0`) and AAPCS64 `compile_arm64(MirFunc)` lowering matching `codegen_x64.blood`'s ABI (`x19`–`x24` promoted slots, `x28` dirty mask, safepoint, `rhs == 0` & `INT64_MIN / -1` guards). `62/62` asserted machine words cross-checked via `llvm-mc -triple=aarch64 -disassemble`; native execution unverified on x86-64 hosts.

## Blood-vs-Rust Architectural Mapping

| Concern | Rust `osh` | Blood `osh-blood` |
| --- | --- | --- |
| Binary-safe strings | `SmallBytes` (24B enum) | `osh.core.ByteStr` wrapping `std.bytes.Bytes` |
| OS capability boundary | 7-trait `OsWorld` + `MockWorld` | Typed Effects (`FdIo`, `ProcessOps`, `FsOps`, `SignalOps`, `JobCtlOps`, `TtyOps`) with `*.Live` & `*.Null` |
| Unsafe / C isolation | `osh-sys` + `osh-jit` | `osh/sys/osh_sys.c` + `osh/jit/osh_jit.c` |
| Builtin dispatch seam | `&mut dyn EvalHost<W>` callbacks | `BuiltinKind` + `BuiltinOutcome` enum (no closures, no `osh.builtins -> osh.vm` edge) |
| Tier-2 JIT backend | `osh-forge-*` (`109k`L Rust) | Pure-Blood MIR + `x64.blood` + `arm64.blood`/`codegen_arm64.blood` encoders |
| Formal verification | 7 TLA+ specs / `everystate` | 8 built-in `pkg/verify` models — ALL 7 Rust TLA+ specs + `JobTableLifecycle` (`FdTableLifecycle`, `JitCodeArenaLifecycle`, `OsrDeoptBridge`, `JobTableLifecycle`, `FgJobControl` `14`/`29`/`6`, `PipeAboveStdio` `261`/`278`/`3`, `ZleFdWatchFairness` `280`/`1,580`/`8`, `HistFileSync` `10,014`/`24,610`/`13`) + 23 `verify.breaks` mutants, 2 real-impl `Spec.conform` proofs, 3-way JIT differential + `ReachTracker`, 8 PBT suites |

## Functional Requirements to Design Parameters Matrix

| ID | Requirement | Primary Package |
| --- | --- | --- |
| FR1 | Binary-safe strings, symbols, options, quoting | `osh.core` |
| FR2 | Capability-split POSIX syscalls, signals, mock layers | `osh.sys` |
| FR3 | Arena semantic HIR and verifier | `osh.hir` |
| FR4 | Iterative POSIX globbing and prefix/suffix trim | `osh.pattern` |
| FR5 | POSIX lexing (heredocs, nested subst), word, arith, grammar | `osh.parse` |
| FR6 | Scoped vars, `PrivateFdTable`, `ShellState`, `FdTableLifecycle` model | `osh.state` |
| FR7 | MIR, opt passes, OSR lowerer, x64 JIT, W^X `CodeArena`, 2 verify models | `osh.jit` |
| FR8 | Core POSIX builtins without VM cycle | `osh.builtins` |
| FR9 | Tier-1 bytecode VM, OSR bridge, expansion, redir rollback, pipelines | `osh.vm` |
| FR10 | Thin CLI, flag parsing, exit trap, Live layer wiring | `osh` (`app/`) |

| FR \ DP | core | sys | hir | pattern | parse | state | jit | builtins | vm | app |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **FR1** | **X** | | | | | | | | | |
| **FR2** | X | **X** | | | | | | | | |
| **FR3** | X | | **X** | | | | | | | |
| **FR4** | X | | | **X** | | | | | | |
| **FR5** | X | | X | | **X** | | | | | |
| **FR6** | X | | X | X | | **X** | | | | |
| **FR7** | X | | X | | | | **X** | | | |
| **FR8** | X | X | X | X | | X | | **X** | | |
| **FR9** | X | X | X | X | X | X | X | X | **X** | |
| **FR10** | X | X | X | | X | X | X | | X | **X** |

The dependency matrix is strictly lower triangular.
