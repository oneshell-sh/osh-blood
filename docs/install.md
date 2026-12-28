# Installing and managing `osh-blood`

This guide covers prebuilt installation, side-by-side installs, Homebrew, source builds, non-destructive verification, upgrades, and uninstallation.

## Install a prebuilt release

### Hosted installer script

The `--blood` installer downloads a GitHub pre-release archive from `oneshell-sh/osh-blood`, verifies its SHA256 checksum, validates the staged binary, and installs `osh` into `~/.local/bin/osh` with multicall shims in `~/.local/libexec/osh` (matching the default installer layout).

```sh
curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood
osh zsh
```

To keep a side-by-side install without modifying `~/.local/bin`, pass `--dest <dir>` and `--no-shims`:

```sh
curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood --dest "$HOME/.local/opt/osh-blood/bin" --no-shims
```

Supported flags and environment variables:

| Flag / variable | Description |
| --- | --- |
| `--blood` | Install the Blood edition from `oneshell-sh/osh-blood` into `~/.local/bin` with shims (includes pre-releases) |
| `--replace` | Backward-compatible no-op (`--blood` now installs into `--dest` directly) |
| `--version <tag\|latest>` | Install a specific release tag (default: `latest`) |
| `--dest <dir>` | Binary install directory (default: `~/.local/bin`) |
| `--shims-dir <dir>` | Override the multicall shims directory |
| `--no-shims` | Skip creating `zsh`, `bash`, `rbash`, `sh`, and `dash` shims |
| `--dry-run` | Print planned actions without network requests or writes |
| `--uninstall` | Remove `osh` and matching symlinks from the shims directory |
| `GITHUB_TOKEN` / `GH_TOKEN` | Avoid GitHub API rate limits or download from a private repository |

Prebuilt archives are published for `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnu`, and `aarch64-apple-darwin`. Prebuilt Intel macOS (`x86_64-apple-darwin`) archives are not currently published. Tier-2 OSR JIT execution supports both x86-64 and ARM64 (`JitRuntime.arch_supported()`).

### Homebrew

```sh
brew tap oneshell-sh/tap
brew trust oneshell-sh/tap
brew install osh-blood
```

Homebrew 6.0+ requires trusting third-party taps first (omit `brew trust` on Homebrew < 6.0, or run `brew trust --formula oneshell-sh/tap/osh-blood` to trust only this formula).

## Build from source

Building from source requires Blood `0.0.25` (pinned in `workspace.blood`) and Clang 16 or newer.

```sh
export PATH="$HOME/.blood/bin:$PATH"
export BLOOD_CACHE_MAX_GB="${BLOOD_CACHE_MAX_GB:-16}"

git clone https://github.com/oneshell-sh/osh-blood.git
cd osh-blood
blood pkg fetch
blood check
blood build --release --lto full osh_cli.main -o ./osh-blood-release
```

See [CONTRIBUTING.md](../CONTRIBUTING.md) for static guardrails and the full verification suite.

## Guided setup (`osh setup`)

Run the built-in guided setup to install shims, smoke-test the target dialect, and configure reversible Tier A activation (`# >>> osh >>>` managed `PATH` block), optional AI MCP configs, and the bundled Agent Skill:

```sh
osh setup              # interactive wizard on a TTY
osh setup --dry-run    # preview planned changes without writing files
osh setup --yes        # non-interactive Tier A setup (never triggers chsh)
osh setup status       # read-only readiness checklist
osh setup snippet      # print shell PATH, terminal emulator, and MCP snippets
osh setup mcp --print  # preview MCP configs (Claude, Codex, Cursor, Antigravity, OpenCode)
osh setup mcp --all    # configure detected AI MCP clients idempotently
osh setup --skill      # install bundled SKILL.md to ~/.agents/skills/osh/SKILL.md
osh setup undo --mcp   # remove managed RC blocks and osh MCP entries
```

## Post-install verification

Invoke each dialect explicitly without changing `PATH` or your login shell:

```sh
OSH_BIN="$HOME/.local/bin/osh"
"$OSH_BIN" --version
"$OSH_BIN" zsh -fc 'print -l $ZSH_VERSION'
"$OSH_BIN" bash -c 'echo $BASH_VERSION'
"$OSH_BIN" sh -c 'echo posix-sh'
"$OSH_BIN" dash -c 'echo strict-posix'
```

Useful multicall subcommands include `setup [status|mcp|snippet|undo]`, `shims-dir`, `install-shims [dir]`, `doctor`, `cache [status|clear]`, `login-shell [status|set|revert]`, `version`, and `help`. Set `OSH_NO_JIT=1` to disable Tier-2 OSR JIT compilation, or `OSH_NO_CACHE=1` to bypass the OBC1 bytecode cache.

## Upgrading

Re-run the command matching your install method:

- Hosted installer: `curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood`
- Homebrew: `brew upgrade osh-blood`
- Source build: pull `main` and re-run `blood pkg fetch && blood build --release --lto full osh_cli.main -o ./osh-blood-release`

## Uninstalling

Remove the package matching your install method:

- Hosted installer (default): `curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood --uninstall`
- Hosted installer (custom `--dest`): pass the same `--dest <dir>` flag with `--blood --uninstall`
- Homebrew: `brew uninstall osh-blood`
