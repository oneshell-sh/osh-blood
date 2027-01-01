# Changelog

All notable changes to `osh-blood` are documented in this file.

## [Unreleased]

## [0.1.0-alpha.11] - 2027-01-01

### Added
- Added Shape A multi-dialect contracts (`ShellProfile`, `SpecialBuiltinMode`, `EchoMode`, `SyntaxPolicy`, and `EvalPolicy.policy_key() -> u64`) and Gate #16 `raw_dialect_checks` ratchet (`#79`).
- Added shared 6-mode conformance matrix `conformance/dialect_matrix.py` verified against host `dash`, `bash`, and `zsh` (`#79`).

### Fixed
- Fixed `dash -c 'echo "a\nb"'` escape expansion via `EchoMode.DashEscapes` and preserved Bash dialect identity under `bash --posix` (`#79`).
- Fixed `GrammarFamily.DashExt` routing in `parse_script_with_policy` so `dash` strictly rejects Bash-only syntax (`#82`).

### Changed
- Drained all **723** raw dialect checks in production code to `DialectCaps`/`EvalPolicy` and locked `OSH_MAX_RAW_DIALECT_CHECKS=0` (`#79`, `#80`, `#81`).
- Wired `SyntaxPolicy` and `EvalPolicy.policy_key()` into VM parse entrypoints and `bc_cache_key` (`#82`).

## [0.1.0-alpha.10] - 2027-01-01

### Changed
- Upgraded Blood toolchain pin, locked dependencies (`jsonrpc`, `mcp`, `mcp.client`, `mcp.tasks`, `mcp.testing`, `regex`, `verify`), and CI/release checksums from `0.0.29` to `0.0.30` (`#77`).

## [0.1.0-alpha.9] - 2027-01-01

### Changed
- Upgraded Blood toolchain pin and locked dependencies (`jsonrpc`, `mcp`, `mcp.client`, `mcp.tasks`, `mcp.testing`, `regex`, `verify`) from `0.0.28` to `0.0.29`, and migrated `osh/sys` and `osh/jit` package manifests to `Ffi.links` (`#75`).
- Grouped `ShellExtOps.posix_spawn_simple` null-redirection flags into `SpawnNullOptions` for zero `blood lint` findings.

## [0.1.0-alpha.8] - 2026-12-31

### Added
- Migrated `osh mcp` reactor to Blood `pkg/mcp`, `mcp.tasks`, and `mcp.testing` with full 6/6 MCP contract parity (`#57`, `#67`).
- Added project-local verification skill and feature map (`#69`, `#70`).

### Fixed
- Shadowed indexed/associative array prefix temp-env assignments (`in_alias= fn`) as exported scalars with full `VarCell` restoration, and supported Zsh comma-OR, executable `*`, and per-branch `-` glob qualifiers such as `*(N-*,N-/)` (`#73`).
- Reset `region_active` and `mark_byte` across prompts and on accept, and centralized per-line reset in `ZleEditor.begin_line` (`#71`, `#72`).
- Parsed and evaluated Zsh `//#`, `//%`, `/#%`, and `//#%` replace anchors (`#68`).
- Aligned Zsh default `fpath`, `:/` whole-word replace, and negated alternation globs (`#56`).

### Performance
- Added Blood-native OSR JIT fast path for associative-array loops (`#64`), decimal/assoc/SIMD-replace hot-path optimizations, and view-slice sweep (`#53`).

### Changed
- Upgraded Blood toolchain pin to `0.0.28` (`#55`).
- Completed architecture-v2 facades and structural ratchets (`EvalPolicy`, `ChildReaper`, `ZstyleHub`/`ZptyHub`/`ZleBridgeState`/`AutoloadIndex`, `OptionBank`, `VarStore`, `vm.jobs`, `vm.arith`, and shared conformance manifest `#54`, `#58`–`#63`, `#65`).
- Aligned README benchmarks and SVGs with website benchmarks (`#66`).

## [0.1.0-alpha.7] - 2026-12-30

### Fixed
- Preserved indirect recursion, autoload, and `which` hydration parity on `OBC1` cache hits, and unified Zsh subscript glob handling (`#48`).
- Reaped exited background and disowned children during foreground command waits (`record_reaped_child` + pre-`eval_script` reap + `wait_fg_child_reaping_others`) to prevent zombie accumulation during long-running foreground commands (`#50`).

### Performance
- Added SIMD `replace_byte_simd` (`u8x32`/`u8x16` + 256B stack chunk, speeding up `Z7b_zsh_param_sub_4kb` from `6.16 ms` to `2.70 ms`, `2.29×`), `u8x16` ASCII `visible_width` fast path, `std.bytes.find_byte` / `find_non_ascii` helpers, and 75 `: view [u8]` annotations reducing silent-clone review sites (`#49`, `#50`).

### Changed
- Upgraded Blood toolchain pin to `0.0.26` (`#49`) and then `0.0.27` (`#51`), added `@budget` suites and 50-seed VM formal sweeps, migrated `CI/verify-darwin` to an ARM64 Linux Darwin container (`#49`), and expanded PGO coverage smoke suites (`#50`).

## [0.1.0-alpha.6] - 2026-12-29

### Fixed
- Preserved raw `body_src` and `body_src_raw` in the `OBC1` bytecode cache (bumped `OBC1_VERSION` `5 -> 6`) so indirectly recursive functions (including `zsh-syntax-highlighting`) re-parse cleanly on cache hits instead of printing errors to the TTY and corrupting multiline redraw (`#46`).
- Scoped Zsh `builtin_readonly` existing-variable checks to the current local frame so recursive/nested `readonly` declarations shadow outer variables locally without emitting `readonly variable` errors (`#46`).

## [0.1.0-alpha.5] - 2026-12-29

### Fixed
- Reused unchanged multiline prompts on redraw without climbing above the prompt header or repeating `OSC 133;A/B`, added terminal tab-stop display-width handling, and normalized `\r`/`\r\n` bracketed paste line endings to `\n` (`#44`).

## [0.1.0-alpha.4] - 2026-12-29

### Added
- Guided `osh setup` wizard (shims, managed shell RC `PATH` block, MCP client config, `status`, `undo`, `snippet`) and styled `osh doctor` output with `shims: PATH:` status parity (`#34`, `#41`).
- Native ARM64 OSR JIT support with `ubuntu-24.04-arm` CI and Apple Silicon release smoke tests (`#28`, `#32`).
- Full PTY ZLE editing coverage for interactive POSIX `sh` and `dash` (`#30`).

### Performance
- Eliminated 24 silent-clone sites, deferred `FuncDefData`/`FuncEntry` raw body formatting, added SIMD/O(log n) parse paths, removed maps in HIR compaction, and replaced all 43 production `std.bytes.of_str` copies with `[u8]` views — reducing parse/function-definition instructions by 42%–57% with structural ratchets (`#35`, `#36`, `#37`, `#39`).

### Fixed
- Reaped exited untracked procsub/`bg_pids` (preserving exit codes for `wait $!`) to eliminate live zombie leaks (`#38`).
- Reaped zombie children inherited across `exec zsh` / `exec osh` on interactive startup (`#40`).
- Stripped backslash-newline (`\\\n`) line continuations in Zsh `${(z)...}` / `${(Z)...}` word splitting matching `/usr/bin/zsh`, fixing multiline syntax highlighting with `zsh-syntax-highlighting` (`#42`).
- Fixed Zsh `preexec` 3-arg alias expansion, `%>...>` truncation closing with `%<<`, and untrapped interactive `promptsubst` `SIGINT` cancellation (`#27`, `#31`, `#33`).
- Brought interactive Bash/POSIX `sh` prompt, `SIGINT`, and CI gates to Zsh parity (`#29`).

## [0.1.0-alpha.3] - 2026-12-27

### Added
- Native non-blocking multi-shell `osh mcp` stdio JSON-RPC 2.0 reactor with four isolated shell slots (`bash`, `zsh`, `sh`, `dash`), `notifications/cancelled`, `notifications/progress`, worker crash respawn, and detached background jobs via `exec(background=true)` and `job`.
- Background job per-stream disk quota via `--max-job-output <bytes>` (default `16777216`, `0` = unlimited) enforced by a draining pipe supervisor (`app/agent_mcp_bg.blood`), emitting `stdout_truncated` and `stderr_truncated` in `job(status/output)`.
- Added `--max-response-bytes` JSON-aware output capping and optional `--audit-log` JSONL plus `doctor` MCP diagnostics.
- `initialize.instructions` emitted by `osh mcp`, matching the Rust edition.
- Added dialect isolation, MCP contract, and dogfood PTY CI gates.
- "Native MCP Server (`osh mcp`)" section in `README.md`.

### Changed
- Upgraded Blood toolchain and dependencies to `0.0.25`.
- Changed default `--truncate` mode for `osh mcp` from `head` to `middle` (`app/agent_cli.blood`).
- Aligned `--blood` install docs and `README.md` with the default homepage layout (`~/.local/bin/osh` + shims).

### Performance
- Pre-reserved output buffer and switched escape-mode `echo` to contiguous run scanning up to `'\\'` (`osh/runtime/builtins/echo_builtin.blood`).
- Deduplicated interactive OBC1 cache keys, throttled eviction scans, and avoided redundant `stat`+`access` syscalls on `PATH` misses.

### Fixed
- Unified write-path `ExecPolicy` enforcement, enforced strict response caps, and hardened MCP reactor/audit paths.
- Restored empty positional parameters in `source` and synced OBC1 alias/dialect keys.

## [0.1.0-alpha.2] - 2026-12-26

### Added
- Added Blood PGO coverage check and CI workflow (`scripts/check-coverage.sh`, `.github/workflows/ci.yml`).
- Aligned `README.md`, dark/light brand and benchmark SVGs (`docs/assets/`), `docs/install.md`, `CONTRIBUTING.md`, `SECURITY.md`, and `CHANGELOG.md` with `oneshell-sh/osh`.

### Changed
- Bumped CLI and multicall version banners to `0.1.0-alpha.2` (`app/cli_args.blood`, `app/multicall.blood`).
- Updated `docs/parity-roadmap.md` and `docs/architecture.md` to reflect completed CI, coverage, and release packaging workflows.

### Fixed
- Updated `scripts/diff-posix.sh` to use `bash --posix` as reference with a non-zero fatal exit check.
- Installed `zsh` in the CI coverage job so `compinit` PTY tests have completion functions available.

## [0.1.0-alpha.1] - 2026-12-26

### Added
- Initial experimental pre-release of the clean-room Blood (`0.0.23`) rewrite of OneShell (`osh`).
- Six-package workspace (`osh`, `osh.sys`, `osh.jit`, `osh.zle`, `osh.runtime`, `osh-cli`) with strict acyclic layering, `<= 720` line cap, zero production `.unwrap(`, and isolated C11 shims in `osh.sys` and `osh.jit`.
- Pure-Blood Tier-2 x86-64 OSR JIT (`osh.jit`) with W^X `CodeArena`, AArch64 instruction encoder/codegen backend, and Tier-1 VM fallback on non-x86-64 targets.
- Pure-Blood interactive line editor (`osh.zle`), 36 built-in Zsh modules, OBC1 v5 bytecode cache, job control, and Bash interactive programmable completion and `bind -x` macros.
- Five TLA+ specifications (`docs/tla/`) with 11 negative-control mutants via `everystate`, plus `pkg/verify` conformance suites and 23 mutants.
- Multi-platform release workflow (`.github/workflows/release.yml`) publishing `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnu`, and `aarch64-apple-darwin` archives with `SHA256SUMS`.
