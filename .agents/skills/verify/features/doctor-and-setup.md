# Doctor and setup

`osh-blood` provides read-only version, diagnostic, and setup status commands so users can verify binary identity, dialect shims, and shell integration without modifying system state.

## Sub-features

- `version-info` prints the `osh-blood` version, supported dialects, and Blood toolchain version.
- `doctor-health` checks binary and runtime health without mutating `$HOME` or `/etc/shells`.
- `login-shell-status` reports the current account login shell read-only.

## How to get to it (user POV)

- Run `osh --version`, `osh doctor`, or `osh login-shell status` in a terminal.

## Driving it with verify-osh.py

Preconditions:

- `OSH_BIN` points to an executable `osh-blood` binary.

- **Doctor bundle.** Run `python3 .agents/skills/verify/scripts/verify-osh.py doctor --bin "$OSH_BIN"`. Output JSON contains `"ok": true` with passing `version`, `doctor`, `zsh_echo`, and `mcp_initialize` checks.
- **Cache, shims, and login shell read-only check.** Run `python3 .agents/skills/verify/scripts/verify-osh.py cli --bin "$OSH_BIN" --dialect zsh --cmd "\"$OSH_BIN\" cache status && \"$OSH_BIN\" shims-dir && \"$OSH_BIN\" login-shell status" --scratch "$SCRATCH" --evidence "$EVIDENCE" --feature doctor-and-setup`. Exit code `0` and stdout reports cache dir, shims dir, and account shell status without modifying system files.

## Gotchas

- Never run `osh login-shell set` during automated verification.
- `osh doctor` always exits `0`; inspect `checks.doctor.detail` rather than relying on exit code alone.
- `verify-osh.py` isolates `HOME`/`ZDOTDIR`/`TMPDIR`/`XDG_CACHE_HOME` while inheriting caller `PATH`.
