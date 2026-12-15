# Static security audit (`scripts/static_audit.py`)

RetroZilla parses untrusted network input in unsandboxed C and C++98. This
pipeline looks for the bug classes that become remote code execution in that
setting: buffer overflows and out-of-bounds access, integer overflow in
allocation sizes, use-after-free and double free, uninitialized reads, format
strings, NULL dereference and unchecked allocations, XPCOM refcount lifetime
errors, and SpiderMonkey GC rooting hazards.

It is **diff-scoped**: it never asks anyone to lint untouched 2006 upstream code.
It is **separate from the build**: nothing in `client.mk`, `configure` or any
`Makefile.in` references it, and the browser builds without any of its tools.

## Quick start

```bash
python3 scripts/static_audit.py                    # your branch: changes since nightly
python3 scripts/static_audit.py --base upstream    # everything the fork added or modified
python3 scripts/static_audit.py --paths netwerk/protocol/http/src   # on-demand directory audit
python3 scripts/static_audit.py --canary           # prove every layer fires (planted bugs)
python3 scripts/gate.py --static                   # full gate plus this stage (opt-in)
python3 scripts/gate.py --stage static             # only this stage
python3 -m unittest tests.test_static_audit        # unit tests (stdlib)
```

Outputs go to `/tmp/relict-static-audit-<time>/` (or `--out DIR`): `summary.txt`,
`findings.json`, `findings.sarif` (SARIF 2.1.0), and `compdb/` with the
captured `compile_commands.json` files. Nothing is written inside the repository
or the objdirs.

Exit status: `0` PASS, `1` FAIL (a gating finding, **or any layer with parse or
tool failures**), `2` usage error, `3` with `--require-all-layers` when a layer
is NOT RUN. A missing analyzer makes its layer NOT RUN, never PASS.

## Scope

| Option | Files analyzed | Lines that can fail the run |
| :--- | :--- | :--- |
| default (`--base nightly`) | C/C++ files changed since `merge-base(HEAD, nightly)`, committed or not, plus untracked new files | changed lines |
| `--base upstream` | everything changed since `merge-base(HEAD, origin/master)` (fallback: recorded base `e24fed2c`, "enable updater for 2.3") | changed lines |
| `--scope files` | same files | every line of those files |
| `--paths P...` | every source file under P (any tree, fork or upstream) | every line |

Findings elsewhere in an in-scope file are reported as context but never gate.
Findings in files outside the scope (upstream headers reached by an in-scope TU)
are dropped and counted. For a changed header, up to `--header-tus` (default 2)
translation units that include it and that an objdir really builds are analyzed
too, so a header-only change still gets compiler and analyzer coverage.
`tests/fixtures/static_audit/canary/` is excluded from every scope except
`--canary`.

Gating: an in-scope, unsuppressed finding with severity `>= --fail-on`
(default `high`). Triage priority combines severity with exposure: code that
parses untrusted input (`netwerk/`, `parser/`, `js/src/`, image decoders,
`layout/style/`, `content/`, `dom/src/`, NSS SSL, bundled decompressors) is
tier 1; tooling, tests and installers are tier 3 (see
`scripts/data/static_audit/config.json`).

## Layers

If an archaic header defeats one tool, another still covers the code.

### Layer A: compile database from the real build

Every TU gets its **exact** compile command from the configured objdirs
(`obj-linux-release`, `obj-win32-pentium2`, `obj-win32-i586-mmx`,
`obj-win32-i586`, `obj-win32-release`, or `$RELICT_OBJDIR_LINUX` /
`$RELICT_OBJDIR_WIN32`; a worktree without objdirs uses the main checkout's):

```
make -n -k -o Makefile MDDEPDIR=.relict-no-deps -C <objdir>/<dir> -W <topsrcdir>/<dir>/foo.cpp foo.o
```

GNU make still runs the recipes that remake *included makefiles* under `-n`, so
the dry run is made write-free deliberately and verified over whole objdirs:

- never `-B`: it makes `config/myconfig.mk` and `myrules.mk` out of date, which
  `rules.mk` then re-touches;
- `-W <source>` makes just the wanted object out of date. It must be the
  VPATH-resolved path: a bare name makes make treat the source as present in the
  objdir. Sources that are also explicit targets (`jsopcode.c: jsopcode.tbl`)
  get a second, bare-name round that resolves through the directory's VPATH;
- `-o Makefile` blocks the `Makefile: Makefile.in` regeneration rule;
- `MDDEPDIR=.relict-no-deps` blocks the `.deps/.all.pp` rewrite.

Further build facts the extractor replays:

- **Parent variables:** `modules/libpr0n/Makefile.in` appends `svg` to
  `MOZ_IMG_DECODERS` and passes it to sub-makes on the command line. Leaf dry
  runs get the same value (`parent_vars` in config).
- **NSS (coreconf):** commands come from a `-W` dry run of coreconf in the
  analyzed tree, with the objdir's `DEFAULT_GMAKE_FLAGS`.
- **Exact commands outside make:** the MinGW CRT shim compile from the cross
  wrapper, and the documented host command of its test (`synthesized`).
- **Borrowed flags:** TUs no Makefile builds (`fuzz/`, `gfx/tests/`) borrow a
  real directory's flags (`dir-template`).
- **Included sources:** files that are `#include`d rather than compiled
  (`unix_rand.c`, `nsFileSpecWin.cpp`) are analyzed through their includer on
  the right platform.
- **Windows code:** Windows-only TUs use the Win32 tree and the real MinGW
  compiler (the shell wrapper is bypassed for analysis).

When the analyzed tree is a git worktree, paths are rewritten from the objdir's
`topsrcdir` to the worktree. The exported `dist/` headers, which are symlinks
into `topsrcdir`, are mirrored into a shadow tree under the output directory
that points at the worktree's sources.

Then **every TU is parse-checked with clang** (`-fsyntax-only`). Two documented
clang adaptations are applied, and nothing else:

- the forced `-include config/gcc_hidden.h` (`#pragma GCC visibility push(hidden)`)
  is dropped, because clang rejects visibility mismatches that GCC tolerates and
  visibility does not affect analysis;
- in C, the pre-C99 constructs that GCC 13 accepts as warnings but clang 16+
  rejects by default are downgraded back to warnings (`-Wno-error=...`).

Measured on this tree: 289 of 293 fork TUs get commands (274 exact from make,
10 exact from coreconf, 2 exact synthesized, 5 borrowed), and all 289 parse with
zero errors. The remaining fork files have no toolchain on a Linux host and are
covered by Layer D only:

| File | Reason |
| :--- | :--- |
| `modules/libpr0n/decoders/icon/os2/nsIconChannel.cpp` | OS/2 only |
| `modules/libpr0n/decoders/icon/gtk/nsIconChannel.cpp` | needs libgnome headers (never built on this host) |
| `xpinstall/wizard/windows/test/xpi.c` | Windows backslash `#include` paths |

### Layer B: compiler security diagnostics

Each TU is recompiled with its exact flags and compiler (GCC 13, or MinGW
GCC 13 for Win32), with all original `-W`/`-O`/`-pedantic` flags removed and
this set added at `-O2` (the middle-end warnings need optimization), writing to
`/dev/null`:

`-Wformat=2 -Wformat-security -Werror=format-security -Wformat-overflow=2
-Wformat-truncation -Warray-bounds=2 -Wstringop-overflow=2 -Wstringop-overread
-Wstringop-truncation -Wuninitialized -Wmaybe-uninitialized -Wreturn-type
-Wshift-overflow=2 -Wshift-count-overflow -Wshift-count-negative
-Wshift-negative-value -Wimplicit-fallthrough=3 -Wuse-after-free=3
-Wfree-nonheap-object -Wmismatched-dealloc -Wdangling-pointer=2 -Walloc-zero
-Wvla -Walloca -Wnull-dereference -Wsizeof-pointer-memaccess -Wsizeof-pointer-div
-Wsizeof-array-argument -Wrestrict -Wtautological-compare -Warray-parameter=2`,
plus `-Wmismatched-new-delete -Wdelete-incomplete -Wclass-memaccess` for C++.

Only diagnostics tagged with one of these flags are reported. An `error:` that
is not a `-Werror=` finding is a parse failure and fails the run.

### Layer C: path-sensitive and AST analysis

- **clang-tidy 18 with the Clang Static Analyzer** (falls back to `clang --analyze`
  with the same checkers when clang-tidy is absent): `clang-analyzer-core.*`,
  `unix.*`, `security.*`, `cplusplus.*`, `valist.*`, the alpha cstring bounds and
  `ReturnPtrRange` checkers, `bugprone-*`, `cert-err34-c`, `cert-err52-cpp`,
  `cert-err60-cpp`, `cert-mem57-cpp`, `cert-str34-c`. Excluded: style and
  idiom checks that only add noise on 2006 Gecko code, every `modernize-*` and
  readability check (C++11+ advice conflicts with the C++98 / VC6 contract), and
  Annex K advice (`memcpy_s`, `strcpy_s` do not exist in the Win95 MSVCRT;
  Layer D gives portable advice instead).
- **cppcheck 2.13** with each TU's defines, include paths and forced includes,
  `--enable=warning,portability`, and `scripts/data/static_audit/gecko.cfg`.
  That file teaches cppcheck the NSPR/XPCOM/SpiderMonkey allocators and
  printf-style functions (`PR_Malloc`/`PR_Free`, `nsMemory::Alloc`, `JS_malloc`,
  `PL_strdup`, `PR_smprintf`, `PR_snprintf`); without it cppcheck reports nothing
  on a `PR_Malloc` double free. cppcheck runs the non-GCC configuration: it
  cannot parse GCC labels-as-values, which `js/src/jsinterp.c` selects with
  `__GNUC__ >= 3` (`JS_THREADED_INTERP`). So `__GNUC__` stays undefined, and
  cppcheck analyzes the switch-based interpreter that the VC6 / Win95 build
  ships. Class-design "warnings" (`duplInheritedMember`, `uninitMemberVar`, and
  others) are dropped: 732 hits in six TUs with no memory-safety signal, and
  `uninitMemberVar` is wrong for Gecko's zeroing `operator new`. Uninitialized
  reads are still found path-sensitively by clang and GCC. `syntaxError`,
  `unknownMacro` and internal errors are parse failures and fail the run.
  Two more configuration facts, both found by such failures:
  `dist/include/system_wrappers` is not passed to cppcheck, because those
  GCC-visibility wrappers reach the real header with `#include_next`, which
  cppcheck does not implement (it silently lost `jpeglib.h`, `zlib.h` and
  `png.h`). Win32 TUs also get `-DLPBYTE(x)=((LPBYTE)(x))`, an identical
  C-style cast that avoids a cppcheck 2.13 parser crash on
  `LPBYTE( url.get() )`.

### Layer D: deterministic RCE pattern rules

`scripts/relict_audit/layer_patterns.py` (stdlib only) masks comments and string
bodies, finds real call sites (declarations, definitions and member calls are
skipped), splits arguments at the top level, and knows function boundaries. It
needs no compiler, so it covers files no toolchain can parse, and code inside
macros. Rules: `relict-unbounded-copy`, `relict-scanf-unbounded`,
`relict-format-nonliteral` (including NSPR, `JS_ReportError` and `nsTextFormatter`;
va_list forwarding wrappers excepted), `relict-alloc-size-overflow` (`malloc`,
`calloc`, which is unchecked in the VC6 CRT, `PR_Malloc`, `nsMemory::Alloc`,
`JS_malloc`, arena macros, Win32 heap APIs, `new T[n]`; unguarded `*`, `<<`, `+`),
`relict-memop-length` (signed or subtracted lengths; an upper-bound-only check is
high), `relict-alloca-variable`, `relict-unchecked-alloc` (dereferenced before any NULL
check), `relict-unchecked-io` (tier 1 only), `relict-use-after-free`, `relict-double-free`,
`relict-use-after-release` (refcount-balance aware; borrowed parameters skipped),
`relict-dangling-get` (`.get()` of a temporary string or smart pointer kept in a
raw pointer), `relict-js-unrooted` (a GC thing held only by the newborn root
across a same-kind allocation or a call that can run page script, which is
high; the define-property family, which runs no script but can GC while
atomizing, is medium), `relict-js-root-leak` (a `return` while a
`JS_PUSH_TEMP_ROOT` is still linked into `cx`), `relict-js-root-layout`
(`JS_PUSH_TEMP_ROOT(cx, n > 1, &scalar, ...)`, which assumes adjacent locals),
and `relict-suppression-blanket`.

Two post-processing adjustments keep findings but lower their severity, each
with the reason stored in the finding's `extra.downgraded`:

- cppcheck `autoVariables` on a `JS_PUSH_TEMP_ROOT` line is the rooting idiom
  itself, and `relict-js-root-leak` checks the hazard behind it precisely.
- A `NOLINT(<exact-check>)` that ships verbatim in vendored third-party code is
  low, not high. A bare `NOLINT`, or any `NOLINT` in fork-written code, stays
  high.

## Suppressions

There is one mechanism, applied by the pipeline to every layer:

```c
/* relict-audit-allow(relict-unbounded-copy): source is the 3-byte literal "abc" checked above */
```

It must sit on the finding's line or the line above, name **one exact rule id**,
and carry a justification of at least 12 characters. Anything else is itself a
high finding (`relict-suppression-invalid`). Tool-native suppressions are refused:
`NOLINT`, `cppcheck-suppress`, `#pragma warning(disable...)` and
`#pragma GCC/clang diagnostic ignored` on changed lines are high findings
(`relict-suppression-blanket`), and cppcheck runs without `--inline-suppr`.

## Canary

`tests/fixtures/static_audit/canary/` holds 25 planted bugs in real Gecko,
XPCOM and SpiderMonkey code shapes, plus safe twins of each (the negative
control). `--canary` compiles them with the real flags of
`netwerk/protocol/http/src` (C++) and `js/src` (C) on every configured
platform, Linux and Win32 MinGW. It passes only if every planted bug gates,
every analyzer that ran fired at least once, no analyzer had a parse failure,
and the clean files produce no gating finding. The fixtures are in no
`Makefile.in`, and ordinary scopes exclude them.

## Tools

Recorded on the development host on 2026-12-14:

| Tool | Status |
| :--- | :--- |
| GCC 13.3, MinGW-w64 GCC 13 (i686) | installed; Layer B |
| clang 18.1.3 / 19 | installed; Layer A parse check and the `--analyze` fallback |
| clang-tidy 18.1.3 | not installed; unpacked user-locally from Ubuntu's `clang-tidy-18` package (no root) |
| cppcheck 2.13.0 | not installed; unpacked user-locally from Ubuntu's `cppcheck` + `libtinyxml2-10` packages |
| scan-build, CodeChecker | not installed; the same analyzer engine runs through clang-tidy or `clang --analyze` |
| bear | not installed and not needed: Layer A instruments the Makefiles directly |
| semgrep, flawfinder | not installed and not needed: Layer D is a stdlib rule engine |

`python3 scripts/static_audit.py --install-help` prints the no-root install
steps. Tools are found on `PATH`, through `$RELICT_CLANG_TIDY`, `$RELICT_CPPCHECK` and
`$RELICT_CLANG`, or under `$RELICT_STATIC_TOOLS_DIR` (default `~/.local/opt/relict-static-tools`).

## Gate integration

`scripts/gate.py --static` (or `--stage static`) runs
`static_audit.py --base nightly`. The stage is opt-in for normal developer runs
so minimal machines without optional analyzers keep working (reporting NOT RUN
when analyzers are absent, never fake PASS). When `--release` is passed,
`static` runs automatically and hard-fails the release gate if analyzers are
missing (`NOT RUN`) or if any findings fail.
