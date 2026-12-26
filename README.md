# osh-blood

A clean-room POSIX `sh`, Bash 5.3, and Zsh 5.9.3 implementation of [OneShell (`osh`)](https://github.com/oneshell-sh/osh) written in [Blood](https://github.com/anomalyco/blood) (`0.0.23`). It includes a pure-Blood Tier-2 x86-64 OSR JIT (`osh.jit`), an AArch64 instruction encoder and codegen backend, and a pure-Blood interactive line editor (`osh.zle`).

[Architecture](docs/architecture.md) · [Parity and Roadmap](docs/parity-roadmap.md) · [Formal Specs](docs/tla/) · [OneShell (Rust)](https://github.com/oneshell-sh/osh)

> **Status.** Active development targeting Blood `0.0.23` (pinned in `workspace.blood`). Do not use `osh-blood` in production yet.

## Compatibility and verification

Every row below matches a check verified at `4a975e3` against `./osh-blood-release` (`7.85 MiB`, LTO full, zero LLVM runtime dependency).

| Suite | Result | Notes |
| --- | --- | --- |
| `blood check` and `blood lint` | `ok: check`, `0` errors, `0` warnings | Static layer DAG, FFI, LOC (`<= 720`), and `.unwrap(` guards pass |
| `blood test` (full workspace) | `1,108 / 1,108` passed | `app` 7, `core` 11, `hir` 3, `pattern` 24, `parse` 171, `state` 48, `sys` 110, `jit` 46, `builtins` 175, `vm` 391, `zle` 122 |
| `scripts/diff-posix.sh` (vs `/bin/sh`) | `65 / 65` passed | Both JIT ON and JIT OFF |
| `scripts/run-rust-posix-tests.py` | `33 / 33` passed | Both JIT ON and JIT OFF |
| Recorded dialect scripts | `5 / 5` passed | `functions.zsh`, `functions.bash`, `lookup.bash`, `nested_lines.bash`, `params.bash` |
| GNU Bash 5.3 upstream suite (`--timeout 90`) | `86 / 86` passed | `0` differing lines |
| Zsh 5.9.3 differential `.ztst` | `1,454 / 1,454` executed (`100.0%`) | `55` files (`51` active), `0` failures, `384` env skips, `0` timeouts |
| Zsh 5.9.3 upstream `Test/ztst.zsh` (`65` files) | `60 pass`, `1 skip`, `4` tracked | Skip is `P01privileged.ztst`; tracked are `A05execution.ztst`, `D03procsubst.ztst`, `D04parameter.ztst`, `E03posix.ztst`; `0` timeouts |
| Live PTY regression suites | `4 / 4` scripts passed | `test-pty-zle.py`, `test-pty-jobctl.py`, `test-pty-autosuggest.py`, `test-pty-atuin.py` |
| Formal verification | `5` TLA+ specs, `11` TLA+ mutants | Plus `pkg/verify` models, `8` `Spec.conform` suites, `23` `verify.breaks` mutants, `11` property tests, and 3-way JIT differential checks |

Run `./scripts/check-parity-gate.sh` to reproduce the full 7-step release gate, and run `./scripts/check-formal.sh` to check all TLA+ specs, negative-control mutants, and conformance tests.

## Benchmarks

Blood `v0.0.21` POSIX baseline on Linux x86-64 (`16` cores, `7` interleaved rounds, `1` warmup, identical stdout and exit status `0` on every run). Regenerate with `scripts/bench-vs-rust.py`.

| Workload | `osh` (Rust) JIT ON | `osh-blood` JIT ON | `osh-blood` vs `osh` | `osh-blood` JIT OFF | `osh` (Rust) JIT OFF | `dash` | `bash --posix` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `B1_startup_noop` (`50x -c ':'`) | `47.01 ms` (`0.94`/ea) | `32.88 ms` (`0.66`/ea) | `0.70x` (`1.43x` faster) | `33.86 ms` | `46.88 ms` | `25.60 ms` | `42.97 ms` |
| `B2_arith_loop_200k` | `2.32 ms` | `1.64 ms` | `0.71x` (`1.41x` faster) | `444.40 ms` | `256.61 ms` | `139.38 ms` | `360.45 ms` |
| `B3_branch_loop_50k` | `2.35 ms` | `1.52 ms` | `0.65x` (`1.55x` faster) | `274.91 ms` | `121.12 ms` | `76.24 ms` | `176.53 ms` |
| `B4_func_calls_10k` | `1.54 ms` | `0.89 ms` | `0.58x` (`1.73x` faster) | `44.97 ms` | `25.96 ms` | `9.26 ms` | `31.41 ms` |
| `B5_glob_trim_20k` | `2.26 ms` | `1.18 ms` | `0.52x` (`1.92x` faster) | `67.59 ms` | `42.68 ms` | `24.66 ms` | `65.46 ms` |
| `B6_e2e_mixed_script` (`~600L` file) | `4.14 ms` | `3.86 ms` | `0.93x` (`1.07x` faster) | `3.82 ms` | `3.99 ms` | `1.67 ms` | `3.61 ms` |

## Highlights

<details>
<summary>Workspace and safety boundaries</summary>

- Six Blood packages (`osh`, `osh.sys`, `osh.jit`, `osh.zle`, `osh.runtime`, and `osh-cli`) enforce strict acyclic layering through `scripts/check-parity-gate.sh`.
- Only `osh.sys` (`osh/sys/osh_sys.c`) and `osh.jit` (`osh/jit/osh_jit.c`) declare FFI symbols and link C11 shims. All other packages contain zero FFI and zero `std.Unsafe` usage.
- Production `.blood` files stay within `720` lines each and contain zero `.unwrap(` calls.
- Capability `provide { ... }` handlers live only in `app/`, `osh/sys/` test mocks, and `*_tests.blood` files.
- The release binary links no LLVM runtime and embeds Blood's pure `pkg/regex` engine.

</details>

<details>
<summary>Interactive ZLE, completion, and job control</summary>

- Pure-Blood `osh.zle` provides Emacs and Vi keymaps, undo and kill rings, bracketed paste, incremental history search, syntax highlighting, and never-clear inline rendering.
- Supports `zsh-autosuggestions`, `zsh-syntax-highlighting`, Atuin inline protocol (`zle -I`, multiline `zle reset-prompt`, `up-line`, `down-line`), and grouped multi-column completion menus.
- Includes Bash interactive programmable completion (`complete`, `compgen`, `compopt`) and Readline `bind -x` macros through `app/bash_comp_host.blood` and `app/bash_rl_host.blood`.
- Provides foreground and stopped job control (`fg`, `bg`, `jobs`, `wait`, `tcsetpgrp` handover and reclaim), Zsh `&|` and `&!` disown with OBC1 v5 bytecode serialization, and EINTR-safe I/O that ignores SIGCHLD-only interrupts.

</details>

<details>
<summary>Built-in Zsh modules</summary>

`zsh/attr`, `zsh/cap`, `zsh/clone`, `zsh/compctl`, `zsh/complete`, `zsh/complist`, `zsh/computil`, `zsh/curses`, `zsh/datetime`, `zsh/db/gdbm`, `zsh/deltochar`, `zsh/files`, `zsh/langinfo`, `zsh/mapfile`, `zsh/mathfunc`, `zsh/nearcolor`, `zsh/net/socket`, `zsh/net/tcp`, `zsh/param/private`, `zsh/parameter`, `zsh/pcre`, `zsh/regex`, `zsh/rlimits`, `zsh/sched`, `zsh/stat`, `zsh/system`, `zsh/termcap`, `zsh/terminfo`, `zsh/watch`, `zsh/zftp`, `zsh/zle`, `zsh/zleparameter`, `zsh/zprof`, `zsh/zpty`, `zsh/zselect`, `zsh/zutil`.

</details>

## Requirements

- Blood `0.0.23` (`toolchain: "0.0.23"` pinned in `workspace.blood`). Run `blood pkg fetch` to download pinned package dependencies.
- Clang 16 or newer on Linux x86-64 or macOS arm64. Tier-2 JIT execution currently targets x86-64; other architectures fall back to the Tier-1 VM via `JitRuntime.arch_supported()`.

## Quick start

```sh
export PATH="$HOME/.blood/bin:$PATH"
export BLOOD_CACHE_MAX_GB="${BLOOD_CACHE_MAX_GB:-16}"

blood pkg fetch
blood check
blood test app/cli_tests.blood
blood test -k osh_cli
blood build --release --lto full osh_cli.main -o ./osh-blood-release
./scripts/diff-posix.sh ./osh-blood-release
OSH_NO_JIT=1 ./scripts/diff-posix.sh ./osh-blood-release
```

The multicall binary dispatches by `argv[0]` or first argument for `osh`, `sh`, `dash`, `bash`, `rbash`, `zsh`, and `ksh`, and supports subcommands `shims-dir`, `install-shims`, `doctor`, `cache [status|clear]`, `login-shell [status|set|revert]`, `version`, and `help`. Set `OSH_NO_JIT=1` to disable Tier-2 OSR JIT compilation, or `OSH_NO_CACHE=1` to bypass the OBC1 bytecode cache.

## Documentation

| Document | Contents |
| --- | --- |
| [docs/architecture.md](docs/architecture.md) | Six-package layout, dependency DAG, Tier-2 JIT pipeline, formal verification, and FR-to-DP matrix |
| [docs/parity-roadmap.md](docs/parity-roadmap.md) | Codebase footprint, completed milestones, upstream Zsh baseline policy, and next milestones |
| [docs/tla/](docs/tla/) | Five TLA+ specs and eleven negative-control mutants verified by `everystate` |

## Next milestones

1. Run `osh.jit` ARM64 codegen (`osh/jit/arm64.blood` and `osh/jit/codegen_arm64.blood`) natively on ARM64 hardware and add ARM64 CI.
2. Close remaining upstream edge cases and expand Tier-2 OSR coverage for string and array loops.
3. Add automated CI workflows and release packaging.
