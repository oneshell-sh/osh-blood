<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/lockup-blood-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/lockup-blood-light.svg" />
    <img src="docs/assets/lockup-blood-light.svg" alt="OneShell Blood" height="48" />
  </picture>
</p>

<p align="center">
  <strong>Keep your dotfiles. Bleed the lag.</strong><br />
  Experimental Blood rewrite of OneShell (osh) for Zsh, Bash, POSIX sh, and dash.
</p>

<p align="center">
  <a href="https://github.com/oneshell-sh/osh-blood/releases"><img src="https://img.shields.io/github/v/release/oneshell-sh/osh-blood?include_prereleases&style=flat&label=alpha&labelColor=18181B&color=DC1F3A" alt="alpha release" /></a>
  <a href="https://github.com/anomalyco/blood"><img src="https://img.shields.io/badge/blood-0.0.25-52525B?style=flat&labelColor=18181B" alt="blood 0.0.25" /></a>
  <a href="LICENSE-MIT"><img src="https://img.shields.io/badge/license-MIT%20%2F%20Apache--2.0-52525B?style=flat&labelColor=18181B" alt="license" /></a>
</p>

<p align="center">
  <a href="https://oneshell.sh/blood">Website</a> &middot;
  <a href="docs/install.md">Docs</a> &middot;
  <a href="https://oneshell.sh/benchmarks#blood">Benchmarks</a> &middot;
  <a href="https://oneshell.sh/blog/rewriting-oneshell-in-blood">Blog</a> &middot;
  <a href="https://oneshell.sh/docs#faq">FAQ</a> &middot;
  <a href="https://github.com/oneshell-sh/osh">Rust Edition</a>
</p>

<p align="center">
  <sub>Note: OneShell (<code>osh</code> at <a href="https://oneshell.sh">oneshell.sh</a>) is a separate project from Oils for Unix (<a href="https://oils.pub">oils.pub</a>), which also ships a shell named <code>osh</code>.</sub>
</p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/bench-blood-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/bench-blood-light.svg" />
    <img src="docs/assets/bench-blood-light.svg" alt="osh-blood benchmark comparison against Rust osh 0.1.2: Dash glob and trim 1.90x faster, Dash calls 1.80x faster, startup 1.43x faster, Zsh calls 1.36x faster" width="720" />
  </picture>
  <br />
  <sub>osh-blood v0.1.0-alpha.2 (Blood v0.0.23, 7.85 MiB LTO full, no LLVM runtime) vs Rust osh 0.1.2, Linux x86-64, performance governor, median of 9 runs. Lower is better.</sub>
</p>

## Install

> **Experimental alpha:** Do not set `osh-blood` as your default login shell yet. For daily use, install the stable Rust edition at [oneshell-sh/osh](https://github.com/oneshell-sh/osh).

**Script (isolated by default)** (Linux x86-64/arm64, macOS arm64):

Installs to `~/.local/opt/osh-blood/bin/osh` with `--no-shims`, leaving any existing Rust `osh` installation untouched.

```sh
curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood
~/.local/opt/osh-blood/bin/osh zsh
```

**Homebrew** (Homebrew 6.0+ requires `brew trust`; omit on older Homebrew):

```sh
brew tap oneshell-sh/tap && brew trust oneshell-sh/tap && brew install osh-blood
```

See [docs/install.md](docs/install.md) for `--replace`, source builds, installer flags, and uninstallation.

## Native MCP Server (`osh mcp`)

`osh mcp` runs a persistent, non-blocking stdio JSON-RPC 2.0 MCP server backed by a `poll`-based control-plane reactor and four lazily forked isolated shell worker slots (`bash`, `zsh`, `sh`, `dash`, selected per call via `"shell"`).

- **Tools (8):** `inspect` (static parse + policy check), `exec` (persistent state, optional `background: true`), `snapshot`, `restore`, `state`, `snapshots`, `reset` (single shell or all active shells), and `job` (`list`, `status`, `output`, `kill` with non-blocking `wait_ms`).
- **Safety & limits:** `--max-output <bytes>` (default `1048576`), `--max-response-bytes <bytes>` (default `0`, off; hard cap on JSON-RPC response line), `--audit-log <path>` (optional `0600` JSONL log, or `OSH_MCP_AUDIT_LOG`), `--max-job-output <bytes>` (default `16777216`, `0` = unlimited) enforced by a draining pipe supervisor that reports `stdout_truncated`/`stderr_truncated`, `--truncate <head|tail|middle>` (default `middle`), `--timeout-ms <ms>` (default `0`, off), plus `--no-external`, `--no-write-redir`, `--no-network`, `--allow-cmd`, `--deny-cmd`, and `--allow-write-dir`. Policy flags enforce shell-level guards (redirections, multios, file-writing builtins, direct command names), not OS-level sandboxing of arbitrary external child processes; use Landlock or containers for hard isolation.
- **Protocol features:** `initialize` instructions, `notifications/cancelled` (kills in-flight command without losing slot state), `notifications/progress` via `_meta.progressToken`, and crash isolation with automatic slot respawn.

```json
{
  "mcpServers": {
    "osh": {
      "command": "osh",
      "args": ["mcp", "bash", "--max-job-output=16777216"]
    }
  }
}
```

See the full protocol and flag reference in [oneshell-sh/osh `docs/agent.md`](https://github.com/oneshell-sh/osh/blob/main/docs/agent.md).

## Compatibility

`osh-blood` is a BusyBox-style multicall binary written in [Blood](https://github.com/anomalyco/blood) (`0.0.25`), with a pure-Blood Tier-2 x86-64 OSR JIT (`osh.jit`, Tier-1 VM fallback on ARM64) and a pure-Blood interactive line editor (`osh.zle`). Verification results below reflect `./osh-blood-release` (`7.85 MiB`, LTO full, zero LLVM runtime dependency).

| Suite | Result | Notes |
| --- | --- | --- |
| `blood check` and `blood lint` | `ok: check`, `0` errors, `0` warnings | Static layer DAG, FFI, LOC (`<= 720`), and `.unwrap(` guards pass |
| `blood test` (full workspace) | `1,156 / 1,156` passed | Verified on Blood `0.0.25` (includes property fuzzing and `@budget` checks) |
| `scripts/diff-posix.sh` | `65 / 65` passed | Both JIT ON and JIT OFF |
| `scripts/run-rust-posix-tests.py` | `33 / 33` passed | Both JIT ON and JIT OFF |
| GNU Bash 5.3 upstream suite | `86 / 86` passed | `0` differing lines (`--timeout 90`) |
| Zsh 5.9.3 differential (`.ztst`) | `1,454 / 1,454` executed (`100.0%`) | `0` failures, `384` env skips, `0` timeouts |
| Upstream `Test/ztst.zsh` (65 files) | `60 pass, 1 skip, 4 tracked` | Skip: `P01privileged.ztst`; tracked: `A05execution.ztst`, `D03procsubst.ztst`, `D04parameter.ztst`, `E03posix.ztst`; `0` timeouts |
| Live PTY regression suites | `4 / 4` passed | `test-pty-zle.py`, `test-pty-jobctl.py`, `test-pty-autosuggest.py`, `test-pty-atuin.py` |
| Formal verification | `5` TLA+ specs, `11` mutants | Plus `8` `Spec.conform` suites, `23` `verify.breaks` mutants, and 3-way JIT checks |

<details>
<summary>Benchmark breakdown (Blood v0.0.23 vs Rust osh 0.1.2 and native shells)</summary>

Linux x86-64, performance governor, median of 9 interleaved runs, identical stdout. Regenerate with `scripts/bench-vs-rust.py`.

| Dialect | Workload | `osh-blood` | `osh` (Rust 0.1.2) | vs Rust | Native | vs Native |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Zsh | 50k function calls | `1.59 ms` | `2.17 ms` | `1.36x` | `204.2 ms` (`zsh 5.9.3`) | `129x` |
| Zsh | Syntax highlighting load | `3.03 ms` | `3.71 ms` | `1.22x` | `5.36 ms` (`zsh 5.9.3`) | `1.77x` |
| Zsh | Oh My Zsh startup | `18.5 ms` | `20.6 ms` | `1.11x` | `24.7 ms` (`zsh 5.9.3`) | `1.33x` |
| Bash | 200k arithmetic loop | `1.65 ms` | `2.37 ms` | `1.44x` | `242.4 ms` (`bash 5.3`) | `147x` |
| Bash | 50k function calls | `1.61 ms` | `2.44 ms` | `1.51x` | `142.9 ms` (`bash 5.3`) | `89x` |
| Bash | `bash-completion` | `2.55 ms` | `3.66 ms` | `1.43x` | `5.45 ms` (`bash 5.3`) | `2.14x` |
| Dash | 100k arithmetic loop | `1.24 ms` | `2.08 ms` | `1.68x` | `81.2 ms` (`dash`) | `66x` |
| Dash | 50k function calls | `1.12 ms` | `2.01 ms` | `1.80x` | `56.2 ms` (`dash`) | `50x` |
| Dash | Glob & trim (20k) | `1.13 ms` | `2.14 ms` | `1.90x` | `24.6 ms` (`dash`) | `22x` |
| POSIX | Startup (`50x -c ':'`) | `32.7 ms` | `46.7 ms` | `1.43x` | n/a | n/a |

</details>

<details>
<summary>36 built-in Zsh modules</summary>

`zsh/attr`, `zsh/cap`, `zsh/clone`, `zsh/compctl`, `zsh/complete`, `zsh/complist`, `zsh/computil`, `zsh/curses`, `zsh/datetime`, `zsh/db/gdbm`, `zsh/deltochar`, `zsh/files`, `zsh/langinfo`, `zsh/mapfile`, `zsh/mathfunc`, `zsh/nearcolor`, `zsh/net/socket`, `zsh/net/tcp`, `zsh/param/private`, `zsh/parameter`, `zsh/pcre`, `zsh/regex`, `zsh/rlimits`, `zsh/sched`, `zsh/stat`, `zsh/system`, `zsh/termcap`, `zsh/terminfo`, `zsh/watch`, `zsh/zftp`, `zsh/zle`, `zsh/zleparameter`, `zsh/zprof`, `zsh/zpty`, `zsh/zselect`, `zsh/zutil`.

</details>

<details>
<summary>Interactive ZLE, completion, and job control</summary>

- Pure-Blood `osh.zle` provides Emacs and Vi keymaps, undo and kill rings, bracketed paste, incremental history search, syntax highlighting, and never-clear inline rendering.
- Supports `zsh-autosuggestions`, `zsh-syntax-highlighting`, Atuin inline protocol (`zle -I`, multiline `zle reset-prompt`, `up-line`, `down-line`), and grouped multi-column completion menus.
- Includes Bash interactive programmable completion (`complete`, `compgen`, `compopt`) and Readline `bind -x` macros through `app/bash_comp_host.blood` and `app/bash_rl_host.blood`.
- Provides foreground and stopped job control (`fg`, `bg`, `jobs`, `wait`, `tcsetpgrp` handover and reclaim), Zsh `&|` and `&!` disown with OBC1 v5 bytecode serialization, and EINTR-safe I/O that ignores SIGCHLD-only interrupts.

</details>

<details>
<summary>Workspace and safety boundaries</summary>

- Six Blood packages (`osh`, `osh.sys`, `osh.jit`, `osh.zle`, `osh.runtime`, and `osh-cli`) enforce strict acyclic layering through `scripts/check-parity-gate.sh`.
- Only `osh.sys` (`osh/sys/osh_sys.c`) and `osh.jit` (`osh/jit/osh_jit.c`) declare FFI symbols and link C11 shims. All other packages contain zero FFI and zero `std.Unsafe` usage.
- Production `.blood` files stay within `720` lines each and contain zero `.unwrap(` calls.
- Capability `provide { ... }` handlers live only in `app/`, `osh/sys/` test mocks, and `*_tests.blood` files.
- The release binary links no LLVM runtime and embeds Blood's pure `pkg/regex` engine.

</details>

## Documentation

| Document | Contents |
| --- | --- |
| [docs/install.md](docs/install.md) | Isolated install, `--replace`, Homebrew, source builds, flags, and uninstall |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Six-package workspace layout, guardrails, and verification suite |
| [docs/architecture.md](docs/architecture.md) | Package DAG, Tier-2 JIT pipeline, formal verification, and FR-to-DP matrix |
| [docs/parity-roadmap.md](docs/parity-roadmap.md) | Codebase footprint, completed milestones, Zsh baseline policy, and next steps |
| [docs/tla/](docs/tla/) | Five TLA+ specs and eleven negative-control mutants verified by `everystate` |
| [CHANGELOG.md](CHANGELOG.md) | Release notes for `0.1.0-alpha.2` and `0.1.0-alpha.1` |
| [SECURITY.md](SECURITY.md) | Pre-release support policy and private vulnerability reporting |
| [Blog post](https://oneshell.sh/blog/rewriting-oneshell-in-blood) | Design mapping vs Rust `osh`, benchmarks, and alpha limits |

## Building from source

Requires Blood `0.0.25` (pinned in `workspace.blood`) and Clang 16 or newer on Linux x86-64/arm64 or macOS arm64. Tier-2 JIT execution currently targets x86-64; other architectures fall back to the Tier-1 VM via `JitRuntime.arch_supported()`.

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood pkg fetch && blood check && blood build --release --lto full osh_cli.main -o ./osh-blood-release
```

See [CONTRIBUTING.md](CONTRIBUTING.md) for the package layout, static guardrails, and test suite.

## License

Dual-licensed under [MIT](LICENSE-MIT) or [Apache-2.0](LICENSE-APACHE).
