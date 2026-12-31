# MCP reactor and policy

`osh-blood mcp` exposes stateful multi-shell execution and static inspection over stdio JSON-RPC with `ExecPolicy` flags such as `--no-write-redir`.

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
- **Proof.** Check `mcp-*.json` under `$EVIDENCE/mcp-reactor-policy/`.

## Gotchas

- Always verify the filesystem side effect (that the denied file was not created) in addition to checking `exit_code`.
- Pass each leading-dash MCP flag with `=`, e.g. `--flag=--no-write-redir`, so `argparse` does not parse it as a `verify-osh.py` option.
