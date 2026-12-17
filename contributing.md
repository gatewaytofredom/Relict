# Contributing to Relict

Relict is an independent fork of [rn10950/RetroZilla](https://github.com/rn10950/RetroZilla) hosted at [gatewaytofredom/Relict](https://github.com/gatewaytofredom/Relict).

## Reporting Issues

- **Report all Relict bugs, crashes, and feature requests on [gatewaytofredom/Relict/issues](https://github.com/gatewaytofredom/Relict/issues).**
- **Do not report Relict issues to upstream `rn10950/RetroZilla`.** Relict diverges significantly from upstream RetroZilla (modern CSS, JS, HTML5, HTTP/2, and graphics changes), so bugs encountered in Relict belong here unless you have reproduced them on an unmodified upstream RetroZilla build.
- When filing a bug report, include the Relict version/commit, operating system and CPU (for example, Windows 98 SE / Pentium II or Linux x86_64), and a URL or minimal HTML/JS reproduction when possible.

## Git Branches

- `stable` - Current Relict release branch (tracks the latest published release, e.g. `v0.1.0-alpha.1`).
- `nightly` - Default development and integration branch. Target all pull requests here.
- `release/X.Y` - Optional stabilization branches cut from `nightly` for release series.
- `master` - Read-only mirror of upstream `rn10950/RetroZilla`. Do not open pull requests against `master`.

## Submitting Pull Requests

1. Run `python3 scripts/setup_dev.py` once to enable the repository git hooks (`pre-commit`, `commit-msg`, `pre-push`).
2. Branch from `nightly` using a short-lived branch (`feat/<slug>` or `fix/<slug>`).
3. Follow the portability and style requirements in [AGENTS.md](AGENTS.md):
   - Strict C89 in `.c` files and VC6-safe C++98 in `.cpp`/`.h` files (no C++11+ features).
   - Keep Windows 95 OSR2 / NT 4.0 API compatibility and zero SSE/SSE2 instructions on Win32 Pentium II builds.
   - All contributions must be compatible with the repository's **MPL 1.1 / GPL 2.0 / LGPL 2.1** tri-license (do not copy MPL 2.0-only code from modern Firefox).
4. Add regression tests in `rzTests/` with a sidecar in `rzTests/expectations/` for behavioral changes.
5. Run the verification gate (`python3 scripts/gate.py`) before opening a PR against `nightly`. See [docs/building.md](docs/building.md) for Linux, MinGW-w64 cross-compile, and VC6 SP5 build instructions.
6. Keep commits focused, self-contained, and formatted as `type(scope): summary` (for example, `fix(layout): ...` or `feat(css): ...`).

*Please check back to this document from time to time for updated standards.*
