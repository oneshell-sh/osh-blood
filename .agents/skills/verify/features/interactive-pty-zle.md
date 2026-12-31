# Interactive PTY and ZLE

Interactive `osh-blood` sessions render prompts under `xterm-256color`, handle line editing and bracketed paste, and restore terminal state on exit without leaking stderr errors onto the prompt.

## Sub-features

- `pty-prompt` renders an interactive prompt and executes typed commands.
- `pty-paste` accepts bracketed paste with mid-line edits without emitting `float value` or `readonly variable` errors.
- `pty-exit` exits cleanly when given `exit` and leaves no stray child process.

## How to get to it (user POV)

- Launch `osh zsh -i` or `osh bash -i` in a terminal emulator (`TERM=xterm-256color`).

## Driving it with verify-osh.py

Preconditions:

- `verify-osh.py doctor --bin "$OSH_BIN"` reports `"ok": true`.

- **Interactive Zsh command execution.** Run `python3 .agents/skills/verify/scripts/verify-osh.py pty --bin "$OSH_BIN" --dialect zsh --send 'echo pty_ok\r' --expect 'pty_ok' --scratch "$SCRATCH" --evidence "$EVIDENCE" --feature interactive-pty-zle`. Exit code `0` and JSON output shows `"matched": true`.
- **Bracketed paste mid-line edit.** Run `python3 .agents/skills/verify/scripts/verify-osh.py pty --bin "$OSH_BIN" --dialect zsh --send '\x1b[200~echo "$(echo ok)" tail\x1b[201~\x1b[D\x1b[D\x1b[Dx\r' --expect 'ok txail' --scratch "$SCRATCH" --evidence "$EVIDENCE" --feature interactive-pty-zle`. Inspect `pty-*.log` and verify neither `float value` nor `readonly variable` appears.
- **Proof.** Check `pty-*.log` and `pty-*.json` under `$EVIDENCE/interactive-pty-zle/`.

## Gotchas

- `verify-osh.py` spawns via multicall `[dialect, "-i"]` and isolates `HOME`/`ZDOTDIR` so user plugins (such as `you-should-use` or `zsh-syntax-highlighting`) are not loaded; to reproduce a plugin bug, run a targeted PTY check with explicit plugin `source` lines.
- Old terminal tabs running `(deleted)` binaries in `/proc/<pid>/exe` will still show previously fixed bugs until restarted with `exec zsh`.
