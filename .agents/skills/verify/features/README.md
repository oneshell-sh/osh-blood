# `osh-blood` verification map

This directory is the maintained source for verifying user-facing behavior of `osh-blood`. Read this index before driving the binary, then use the matching feature file as the recipe.

## Baseline preconditions

- Build or select `OSH_BIN` (`blood build --release app/main.blood -o /var/tmp/osh-blood-verify-bin` or `/home/xus/.local/bin/osh`).
- Set `RUN_ID`, `SCRATCH=/var/tmp/osh-blood-verify-scratch-$RUN_ID`, and `EVIDENCE=/var/tmp/osh-blood-verify-evidence/$RUN_ID`.
- Run `python3 .agents/skills/verify/scripts/verify-osh.py doctor --bin "$OSH_BIN"` and require `"ok": true`.
- Never drive the user's open interactive terminal sessions or touch their real `$HOME`.

## Driving conventions

- Start every recipe with an isolated `HOME`, `ZDOTDIR`, `TMPDIR`, and `XDG_CACHE_HOME` (handled automatically by `verify-osh.py`).
- Keep quoted shell scripts and JSON arguments literal.
- Do not delete proof artifacts under `$EVIDENCE` during cleanup.
- Use `cleanup --scratch "$SCRATCH"` after every run, including failed runs.

## Proof and skip reporting

- CLI proof includes the command, dialect, stdout, stderr, and exit code (`cli-*.json` and `cli-*.txt`).
- PTY proof includes the raw byte log (`pty-*.log`) and match metadata (`pty-*.json`).
- MCP proof includes full JSON-RPC request/response frames (`mcp-*.json`) and any expected filesystem side effect.
- Report an unreachable path with the attempted command and the unmet prerequisite.

## Feature entry contract

Each feature file starts with an H1 title and one paragraph describing the user-visible behavior, followed by exactly four H2 sections in this order:

1. `Sub-features`
2. `How to get to it (user POV)`
3. `Driving it with verify-osh.py`
4. `Gotchas`

## Features

- [Multi-dialect CLI](./multi-dialect-cli.md) covers `zsh`, `bash`, `sh`, and `dash` script execution and dialect isolation.
- [Interactive PTY and ZLE](./interactive-pty-zle.md) covers `xterm-256color` interactive prompts, line editing, and clean exit.
- [MCP reactor and policy](./mcp-reactor-policy.md) covers `osh mcp` JSON-RPC `initialize`, `exec`, `inspect`, and write-policy enforcement.
- [Doctor and setup](./doctor-and-setup.md) covers `osh --version`, `osh doctor`, and `osh setup` read-only status checks.
