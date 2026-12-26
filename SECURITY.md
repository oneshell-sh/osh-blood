# Security policy

## Supported versions

| Version | Supported |
| --- | --- |
| `0.1.0-alpha.x` | Pre-release / best-effort |

`osh-blood` is experimental alpha software and is not recommended for production or default login shells. For supported stable releases, see [oneshell-sh/osh](https://github.com/oneshell-sh/osh/security/advisories).

## Report a vulnerability

Report suspected vulnerabilities privately through GitHub Security Advisories at https://github.com/oneshell-sh/osh-blood/security/advisories/new. Do not open public issues for security bugs.

Include these details in your report:

- A minimal reproduction script.
- The output of `osh --version`.
- Your operating system and CPU architecture.
- The observed impact.

Maintainers acknowledge reports within 72 hours and coordinate fixes and disclosure timelines with the reporter.

## Security boundaries in scope

- Multi-dialect lexer, parser, expansion engine, and bytecode VM safety.
- `osh.sys` C11 FFI boundary (`osh/sys/osh_sys.c`), privilege handling, and file-descriptor isolation.
- `osh.jit` W^X `CodeArena` protection (`osh/jit/osh_jit.c`) and OSR deoptimization bridge.
- `PrivateFdTable` isolation and descriptor rollback behavior.
- Interactive `osh.zle` terminal raw-mode handling and watched file-descriptor dispatch.
