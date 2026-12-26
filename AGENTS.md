# Repository Agent Rules (`osh-blood`)

Enable the tracked pre-commit hook on fresh clones:

```sh
git config core.hooksPath .githooks
```

| Rule | Enforced by |
| --- | --- |
| Strict acyclic layer DAG across `osh.core`, `osh.hir`, `osh.pattern`, `osh.parse`, `osh.state`, `osh.sys`, `osh.jit`, `osh.zle`, `osh.builtins`, `osh.vm` | `scripts/check-structure.sh` (#1) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| FFI (`@export`, `@c_fn`, `extern service`, `ffi:`) and `std.Unsafe` only in `osh/sys` and `osh/jit` | `scripts/check-structure.sh` (#2) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| `provide { ... }` handlers only in `app/`, `osh/sys` test mocks, and `*_tests.blood` | `scripts/check-structure.sh` (#3) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| `<= 720` lines per `.blood` file | `scripts/check-structure.sh` (#4) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| Zero `.unwrap(` calls in non-test production `.blood` files | `scripts/check-structure.sh` (#5) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| Domain-only filenames, symbols, test titles, and non-test comments (no `waveN`, `wNN`, `codex`, `claude`, `gemini`, `challenger`, `audit_wave`, `phaseN`, `findingN`) | `scripts/check-structure.sh` (#6) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| Single release version source in `app/multicall.blood` (`version_str()`); no duplicated `osh-blood X.Y.Z` or `0.1.0-alpha.*` literals elsewhere | `scripts/check-structure.sh` (#7) + `.githooks/pre-commit` + `scripts/check-parity-gate.sh` + CI `verify` |
| Zero `blood lint` errors or warnings | `scripts/check-parity-gate.sh` + CI `verify` |
| Blood PGO coverage stays above committed floors | `scripts/check-coverage.sh` + `scripts/coverage-baseline.json` + CI `coverage` |
