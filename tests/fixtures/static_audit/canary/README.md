# Static audit canary (deliberately vulnerable code)

These files contain **planted, textbook memory-safety bugs**. They exist only to
prove that `scripts/static_audit.py` actually detects each bug class. They are
never compiled into RetroZilla: no `Makefile.in` lists them, and they live
outside every source directory the build visits.

- `relict_canary_memory.c`: C89 + NSPR (overflows, integer-overflow allocations,
  use-after-free, double free, format strings, uninitialized reads).
- `relict_canary_xpcom.cpp`: C++98 + XPCOM (delete/Release lifetime bugs,
  mismatched new[]/delete, dangling `.get()` of a temporary string).
- `relict_canary_js.c`: SpiderMonkey API (a GC thing left unrooted across a
  same-kind allocation).
- `relict_canary_clean.c`, `relict_canary_clean.cpp`: safe equivalents (the negative
  control) that must produce no gating finding.

Each planted bug carries a `RELICT-CANARY:<id>` marker on the line where analyzers
report it. `expectations.json` lists the ids and the bug classes.

Run: `python3 scripts/static_audit.py --canary`. The canary is analyzed with the
real compile flags of `netwerk/protocol/http/src` (C++) and `js/src` (C), on
every configured objdir platform. The run passes only when:
- every planted bug produces a gating finding;
- every analyzer that ran fired on at least one planted bug;
- no analyzer had a parse failure; and
- the clean files produce no gating finding.

Ordinary (diff or path) audits exclude this directory, so the canary never fails them.
