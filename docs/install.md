# Installing and managing `osh-blood`

> **Experimental alpha:** Do not set `osh-blood` as your default login shell yet. For daily use or `chsh`, install the stable Rust edition from [oneshell-sh/osh](https://github.com/oneshell-sh/osh).

This guide covers isolated prebuilt installation, `--replace` mode, Homebrew, source builds, non-destructive verification, upgrades, and uninstallation.

## Install a prebuilt release

### Hosted installer script (isolated by default)

The `--blood` installer downloads a GitHub pre-release archive from `oneshell-sh/osh-blood`, verifies its SHA256 checksum, validates the staged binary, and installs `osh` into `~/.local/opt/osh-blood/bin/osh` with `--no-shims`. Any existing Rust `osh` installation in `~/.local/bin` stays untouched.

```sh
curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood
~/.local/opt/osh-blood/bin/osh zsh
```

To explicitly replace an existing `osh` binary in `~/.local/bin`, pass `--dest "$HOME/.local/bin" --replace`:

```sh
curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood --dest "$HOME/.local/bin" --replace
```

The installer refuses to overwrite an active login shell (exit 1) and refuses to overwrite an existing non-Blood `osh` binary without `--replace` (exit 2).

Supported flags and environment variables:

| Flag / variable | Description |
| --- | --- |
| `--blood` | Install the experimental Blood edition from `oneshell-sh/osh-blood` (isolated to `~/.local/opt/osh-blood/bin` with `--no-shims` by default; includes pre-releases) |
| `--replace` | Allow `--blood` to overwrite an existing non-Blood `osh` binary at `--dest` (still refuses overwriting an active login shell) |
| `--version <tag\|latest>` | Install a specific release tag (default: `latest`) |
| `--dest <dir>` | Binary install directory (default with `--blood`: `~/.local/opt/osh-blood/bin`) |
| `--shims-dir <dir>` | Override the multicall shims directory |
| `--no-shims` | Skip creating `zsh`, `bash`, `rbash`, `sh`, and `dash` shims (default with `--blood`) |
| `--dry-run` | Print planned actions without network requests or writes |
| `--uninstall` | Remove `osh` and matching symlinks from the shims directory |
| `GITHUB_TOKEN` / `GH_TOKEN` | Avoid GitHub API rate limits or download from a private repository |

Prebuilt archives are published for `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnu`, and `aarch64-apple-darwin`. Prebuilt Intel macOS (`x86_64-apple-darwin`) archives are not currently published. Tier-2 JIT execution targets x86-64; ARM64 builds fall back to the Tier-1 VM via `JitRuntime.arch_supported()`.

### Homebrew

```sh
brew tap oneshell-sh/tap
brew trust oneshell-sh/tap
brew install osh-blood
```

Homebrew 6.0+ requires trusting third-party taps first (omit `brew trust` on Homebrew < 6.0, or run `brew trust --formula oneshell-sh/tap/osh-blood` to trust only this formula).

## Build from source

Building from source requires Blood `0.0.23` (pinned in `workspace.blood`) and Clang 16 or newer.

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

## Post-install verification

Invoke each dialect explicitly without changing `PATH` or your login shell:

```sh
OSH_BIN="$HOME/.local/opt/osh-blood/bin/osh"
"$OSH_BIN" --version
"$OSH_BIN" zsh -fc 'print -l $ZSH_VERSION'
"$OSH_BIN" bash -c 'echo $BASH_VERSION'
"$OSH_BIN" sh -c 'echo posix-via-zsh-emulation'
"$OSH_BIN" dash -c 'echo strict-posix'
```

Useful multicall subcommands include `shims-dir`, `install-shims [dir]`, `doctor`, `cache [status|clear]`, `login-shell [status|set|revert]`, `version`, and `help`. Set `OSH_NO_JIT=1` to disable Tier-2 OSR JIT compilation, or `OSH_NO_CACHE=1` to bypass the OBC1 bytecode cache.

## Upgrading

Re-run the command matching your install method:

- Hosted installer: `curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood`
- Homebrew: `brew upgrade osh-blood`
- Source build: pull `main` and re-run `blood pkg fetch && blood build --release --lto full osh_cli.main -o ./osh-blood-release`

## Uninstalling

Remove the package matching your install method:

- Hosted installer (isolated default): `curl -fsSL https://oneshell.sh/install.sh | bash -s -- --blood --uninstall`
- Hosted installer (custom `--dest`): pass the same `--dest <dir>` flag with `--blood --uninstall`
- Homebrew: `brew uninstall osh-blood`
