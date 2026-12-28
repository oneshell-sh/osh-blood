# Parity status and roadmap

This document tracks the measured codebase footprint of `osh-blood`, completed parity milestones, the upstream Zsh 5.9.3 baseline policy, and remaining work.

## Codebase footprint

Measured from tracked source files under `app/` and `osh/` (`*.blood`, `*.c`, `*.h`; `*_tests.blood` counted separately).

| Layer | Production files | Production LOC | Test files | Test LOC |
| --- | ---: | ---: | ---: | ---: |
| `app` | `16` | `6,520` | `1` | `342` |
| `osh` (package manifest) | `1` | `25` | `0` | `0` |
| `osh/core` | `5` | `996` | `2` | `360` |
| `osh/hir` | `3` | `964` | `1` | `35` |
| `osh/jit` | `16` | `5,079` | `11` | `3,686` |
| `osh/parse` | `31` | `13,514` | `23` | `5,036` |
| `osh/pattern` | `7` | `2,428` | `3` | `599` |
| `osh/runtime` (package manifest) | `1` | `20` | `0` | `0` |
| `osh/runtime/builtins` | `81` | `34,194` | `29` | `9,113` |
| `osh/runtime/vm` | `118` | `54,476` | `39` | `12,136` |
| `osh/state` | `21` | `6,782` | `11` | `3,260` |
| `osh/sys` | `34` | `7,897` | `38` | `5,853` |
| `osh/zle` | `52` | `17,690` | `36` | `6,652` |
| **Total** | **`386`** | **`150,585`** | **`194`** | **`47,072`** |

The largest `.blood` file is `osh/runtime/vm/assign_exec.blood` at `720` lines. Regenerate counts with `find app osh -type f \( -name '*.blood' -o -name '*.c' -o -name '*.h' \) -exec wc -l {} +`.

## Completed parity milestones

- **POSIX core.** `scripts/diff-posix.sh` passes `65 / 65` cases and `scripts/run-rust-posix-tests.py` passes `33 / 33` cases with both Tier-2 JIT ON and OFF.
- **GNU Bash 5.3.** Official upstream suite passes `86 / 86` tests with `0` differing lines (`--timeout 90`), covering indexed and associative arrays, namerefs, `[[ =~ ]]`, `(( ... ))`, `for (( ... ))`, extglob, `shopt`, `mapfile`, `coproc`, `complete`/`compgen`/`compopt`, `histexpand`, traps, and `enable -f`.
- **Zsh 5.9.3.** Differential `.ztst` suite executes `1,454 / 1,454` cases (`100.0%`, `0` failures, `384` env skips, `0` timeouts). Upstream `Test/ztst.zsh` passes `60` files with `1` allowed skip, `4` tracked baseline files, and `0` timeouts. Built-in Zsh modules and the OBC1 v5 bytecode cache are implemented.
- **Interactive `osh.zle` and job control.** Emacs and Vi editing, bracketed paste, syntax highlighting, `zsh-autosuggestions`, `zsh-syntax-highlighting`, Atuin inline protocol (`zle -I`, multiline `zle reset-prompt`, `up-line`, `down-line`), multi-column completion overlay, Bash interactive `complete`/`compopt` and Readline `bind -x` macros, foreground and stopped job control (`fg`, `bg`, `jobs`, `wait`), Zsh `&|`/`&!` disown, and EINTR-safe I/O.
- **Tier-2 OSR JIT.** Pure-Blood MIR, four optimization passes, live x86-64 and ARM64 codegen (`osh/jit/codegen_x64.blood`, `osh/jit/arm64.blood`, `osh/jit/codegen_arm64.blood`) covering `While`, `ForArith`, function inlining, and string-slice `case` loops, W^X `CodeArena` with AArch64 `brk #0` trap padding and I-cache invalidation, dispatched via `JitRuntime.host_target()` / `compile_for_host`.
- **Native multi-shell MCP reactor.** `osh mcp` exposes `inspect`, `exec`, `snapshot`, `restore`, `state`, `snapshots`, `reset`, and `job` over stdio JSON-RPC 2.0 with four isolated shell worker slots (`bash`, `zsh`, `sh`, `dash`), `middle` default output truncation, non-blocking cancellation and progress notifications, worker crash respawn, and detached background jobs with `--max-job-output` disk quota enforcement (`16 MiB` default, `0` = unlimited).
- **Formal verification.** Five TLA+ specs (`docs/tla/`) and `11` negative-control mutants pass `everystate`, alongside `pkg/verify` state-machine models, `8` real-implementation `Spec.conform` suites, `23` `verify.breaks` mutants, `11` property tests, and 3-way JIT differential checks.
- **CI, coverage, and release packaging.** `.github/workflows/ci.yml` runs static guardrails, `blood lint`, `blood check`, `blood test` on both `ubuntu-24.04` (x86-64) and `ubuntu-24.04-arm` (native ARM64 JIT + OSR parity), and Blood PGO coverage gating (`scripts/check-coverage.sh`). `.github/workflows/release.yml` builds and publishes Linux x86-64/ARM64 and macOS ARM64 release tarballs with `SHA256SUMS`.

## Upstream Zsh 5.9.3 baseline policy

- **`P01privileged.ztst` (allowed skip).** Requires root privileges and is skipped identically under `/usr/bin/zsh`.
- **`A05execution.ztst` (1 pinned known gap).** Upstream Zsh 5.9.3 marks `wait %%` returning `0` as a `# TBD` bug. `osh-blood` intentionally keeps the POSIX-correct `127` exit status.
- **`xpass_only` files.** `D03procsubst.ztst`, `D04parameter.ztst`, and `E03posix.ztst` pass upstream `XFail` cases and stay tracked in the upstream baseline so real regressions fail the gate.

## Next milestones

1. **Broader OSR coverage.** Lower more string, glob, and array hot loops into Tier-2 MIR.
2. **Interactive startup and plugin latency.** Keep tightening cold and warm startup for large Zsh plugin stacks.

## Non-goals

- **Fish shell dialect.** `osh-blood` targets Bourne and POSIX-family shells (`sh`, `dash`, `bash`, `rbash`, `zsh`, and `ksh`).
- **Runtime LLVM dependency.** The Tier-2 JIT backend remains pure Blood with only the minimal C11 `CodeArena` trampoline.
