# MCP reactor and policy

`osh-blood mcp` exposes stateful multi-shell execution across 4 slots (`zsh`, `bash`, `sh`, `dash`) with 8 tools (`inspect`, `exec`, `snapshot`, `restore`, `snapshots`, `reset`, `job`, `state`) and `ExecPolicy` flags (`--no-external`, `--no-write-redir`, `--allow-write-dir`, `--allow-cmd`, `--deny-cmd`, `--no-network`).

## Sub-features

- `mcp-init` responds to JSON-RPC `initialize` with `protocolVersion`.
- `mcp-exec` executes shell commands and returns structured stdout, stderr, and `exit_code`.
- `mcp-write-policy` enforces `--no-write-redir` on file writes and returns non-zero denial status.

## How to get to it (user POV)

- Configure an MCP client to launch `osh mcp` (with optional policy flags such as `--no-write-redir`) over stdio.

## Driving it with verify-osh.py

Preconditions:

- `verify-osh.py doctor --bin "$OSH_BIN"` reports `"ok": true`.

- **Basic exec.** Run `python3 .agents/skills/verify/scripts/verify-osh.py mcp --bin "$OSH_BIN" --tool exec --args '{"shell":"zsh","command":"echo mcp_ok"}' --scratch "$SCRATCH" --evidence "$EVIDENCE" --feature mcp-reactor-policy`. Exit code `0` and response JSON contains `mcp_ok`.
- **Write-policy denial.** Run `python3 .agents/skills/verify/scripts/verify-osh.py mcp --bin "$OSH_BIN" --tool exec --args "{\"shell\":\"zsh\",\"command\":\"echo denied > $SCRATCH/blocked.txt\"}" --flag=--no-write-redir --scratch "$SCRATCH" --evidence "$EVIDENCE" --feature mcp-reactor-policy`. Response reports `exit_code: 126` and `$SCRATCH/blocked.txt` does not exist.
- **Inspect write-redir denial.** Run `python3 .agents/skills/verify/scripts/verify-osh.py mcp --bin "$OSH_BIN" --tool inspect --args '{"shell":"zsh","command":"echo hi > /tmp/x"}' --flag=--no-write-redir --scratch "$SCRATCH" --evidence "$EVIDENCE" --feature mcp-reactor-policy`. Response reports `policy.allowed: false`.
- **Proof.** Check `mcp-*.json` under `$EVIDENCE/mcp-reactor-policy/`.

## Gotchas

- Always verify the filesystem side effect (that the denied file was not created) in addition to checking `exit_code`.
- Pass each leading-dash MCP flag with `=`, e.g. `--flag=--no-write-redir`, so `argparse` does not parse it as a `verify-osh.py` option.
- Known product gap relative to Rust `osh#38`: `osh-blood` does not yet port `mapfile` `ExecPolicy` enforcement, nested `command`/`builtin`/`exec` wrapper unwrapping in `inspect`, or 16 MiB pad-width caps.
