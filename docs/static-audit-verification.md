# Relict Static Security Audit & Dynamic Verification Summary

This document summarizes the 5-layer static security audit architecture, the
dynamic sanitizer and fuzzing verification harnesses, and the defect categories
remediated on branch `feat/static-audit`.

## 1. 5-Layer Static Audit Architecture

The audit driver (`scripts/static_audit.py` and `scripts/relict_audit/`) runs
five independent layers over the fork diff against upstream (`origin/master`):

| Layer | Engine | Purpose |
| :--- | :--- | :--- |
| **A** | Compile DB extractor + `clang -fsyntax-only` | Extracts exact per-TU compiler flags from Linux and Win32 build trees (`obj-win32-pentium2`, `obj-win32-i586-mmx`, `obj-win32-i586`, `obj-win32-release`, or `RELICT_OBJDIR_WIN32`) and parse-verifies every TU. |
| **B** | GCC + MinGW-w64 GCC diagnostics | Runs `-Wall -Wextra` security diagnostics (`-Wformat-security`, `-Warray-bounds`, `-Wstringop-overflow`, `-Wmismatched-new-delete`, etc.) on both Linux and Win32 targets. |
| **C-clang** | `clang-tidy` 18 + Clang Static Analyzer | Runs dataflow and symbolic-execution checks (`clang-analyzer-core.*`, `unix.*`, `cplusplus.*`, `security.*`, `bugprone-*`). |
| **C-cppcheck** | `cppcheck` 2.13.0 + `gecko.cfg` | Runs cross-function lifetime, null-dereference, bounds, and uninitialized-variable checks with Gecko/NSPR/SpiderMonkey library annotations. |
| **D** | `relict-patterns` (Python stdlib) | Deterministic, parser-resilient RCE pattern rules tailored to C89/C++98 Gecko and SpiderMonkey 1.8.1 (unbounded copies, format strings, allocation-size overflow, signed memop lengths, UAF/double-free, dangling `.get()`, SpiderMonkey temp-root leaks/layout, unrooted GC locals, and `JS_GetPrivate` before `JSClass` validation). |

### Gate Policy (`scripts/gate.py`)

- Normal developer runs keep `--static` opt-in (`NOT RUN` when external tools
  are absent; never a fake `PASS`).
- Release runs (`--release`) automatically include `--stage static` and
  hard-fail if any tool is missing (`NOT RUN`), any layer is `DEGRADED`, or any
  gating finding (`severity >= high` on in-scope lines) is present.
- Tool discovery honors `RELICT_STATIC_TOOLS_DIR` and defaults to
  `~/.local/opt/relict-static-tools`.

### Final Full-Tree Audit Results (`d23ac3f8`)

- **Scope:** `merge-base(HEAD, origin/master)` (458 files, 294 source TUs, 395
  compiled TU instances across Linux and Win32).
- **Layer A:** `PASS` (395/395 TUs parsed, 0 unexpected gaps, 3 documented
  host-unbuildable gaps covered by Layer D).
- **Layer B:** `PASS` (0 parse failures).
- **Layer C (clang-tidy 18.1.3):** `PASS` (0 parse failures).
- **Layer C (cppcheck 2.13.0):** `PASS` (0 parse failures).
- **Layer D (relict-patterns):** `PASS` (458/458 files).
- **Gating findings:** `0` (`suppressed: 0`, `P0-critical: 0`).
- **Unit tests (`tests/test_static_audit.py`):** `33/33 OK`.
- **Canary suite (`scripts/static_audit.py --canary`):** `PASS` on both Linux
  and Win32 (`25/25` planted bugs detected, `25/25` clean twins passing, `0`
  parse failures).

## 2. Dynamic Verification Harnesses

All dynamic verification runs used isolated scratch build directories under
`/tmp/` without touching shared `obj-linux-release` or `obj-win32-pentium2`
trees.

### 2.1 SpiderMonkey Forced-GC (`JS_GC_ZEAL=1`, `gczeal(2)`) + ASan/UBSan

- **Build:** Standalone SpiderMonkey shell compiled from `js/src/` into
  `/tmp/relict-js-gc-asan/js` with GCC 13.3 (`-DDEBUG -DJS_GC_ZEAL=1
  -fsanitize=address,undefined -fno-sanitize=nonnull-attribute
  -fno-omit-frame-pointer -fno-strict-overflow -O1 -g`).
- **Architecture coverage note:** 64-bit Linux ASan + UBSan runtimes were used
  because 32-bit `libasan` / `gnu/stubs-32.h` are not installed on this host;
  32-bit Win32 codegen and diagnostics are covered by MinGW-w64 (`i686-w64-mingw32-gcc/g++`)
  in Layer B and unsigned 32-bit overflow guards in C/C++ code.
- **Execution:** `ASAN_OPTIONS=detect_leaks=0:abort_on_error=1:detect_stack_use_after_return=1`,
  `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`, `gczeal(2)` (GC on every
  allocation).
- **Regression coverage:** `rz-js-array-root-safety.js`,
  `rz-js-object-fromentries-safety.js`, `rz-js-json-parse-empty-root.js`,
  `rz-js-generator-typecheck.js`, and `rz-js-promise-root-safety.js` (17/17
  assertions `PASS`, 0 ASan errors, 0 UBSan errors, 0 crashes).
- **Additional dynamic find:** ASan `detect_stack_use_after_return=1` caught a
  live parser stack-use-after-return in `FunctionBody` (`js/src/jsparse.c`) on
  syntax errors inside nested statements, fixed in `510ee48c`.

### 2.2 Standalone WebP VP8L ASan/UBSan Stress & libFuzzer Harness

- **Harness:** `tests/test_webp_vp8l_fuzz.c` (strict C89, supporting both
  standalone deterministic stress mode via `-DRELICT_STANDALONE_MAIN` and Clang
  `libFuzzer` mode via `LLVMFuzzerTestOneInput`).
- **Deterministic stress run:** Compiled with Clang 18.1.3
  (`-fsanitize=address,undefined -fno-strict-overflow -O1 -g -Wall -Wextra`)
  and run with `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1` and
  `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`. Verified malformed headers,
  extreme width/height overflow ceilings, `color_cache_bits` transitions across
  transforms and sequential decodes, invalid Huffman tables, every-byte
  truncations, and 10,000 deterministic mutations (`PASS [webp-vp8l-stress]`,
  0 errors, 0 leaks).
- **libFuzzer soak:** Compiled with `-fsanitize=fuzzer,address,undefined` and
  run against `RzVP8LDecode`, `RzVP8LDecodeAlpha`, and `RzWebPDecode`:
  `95,274` executions in 16 seconds (`5,954 exec/s`, `492` corpus units
  discovered, 0 crashes, 0 ASan/UBSan errors, 0 leaks).

## 3. Defect Categories Resolved by Commit

| Category | Commit(s) | Summary |
| :--- | :--- | :--- |
| Audit infrastructure & gate integration | `fd7da6a7`, `102a491a`, `59c59340`, `25b8f76e` | 5-layer `relict_audit` framework, 33 unit tests, 25-bug/25-twin canary suite, `--release` gating, Win32 objdir discovery, and `relict-js-private-typecheck` / temp-root array rules. |
| Global compiler hardening | `561379e1` | Enabled `-fno-strict-overflow` globally for GCC and MinGW Linux/Win32 builds. |
| Layout & widget memory safety | `02e278ea`, `3cfb20ae` | CSS Grid line clamping and unsigned overflow guards in `Occupy`; strong reference guard across re-entrant `nsWindow::Destroy` teardown. |
| SpiderMonkey temp-root & parser stack lifetime | `821a0252`, `1131c8f2`, `510ee48c`, `a8eda527` | Popped temp roots on all early-return error paths in `Array.prototype.includes`, `Array.from`, `Array.prototype.flat`, and `Object.fromEntries` (with explicit `jsval roots[4]` array); guarded `js_PopStatement` after `FunctionBody` parse errors. |
| SpiderMonkey GC rooting & type/init safety | `e228b2a9`, `d5357073`, `5ffd1b47`, `c121ef25`, `16717e7a`, `d14c5a71`, `b851db8c` | Initialized `JSON.parse` and Generator `jsval` locals; validated `JSClass` before `JS_GetPrivate` in Generator methods; rooted Promise, Array, Object, String, Function, Map, Proxy, Symbol, DOM observer, URL, and WebSocket JS locals across GC/script calls. |
| Image decoders, `<canvas>`, & buffer bounds | `78c7c67b`, `32fb1516`, `316e9e81`, `ed0b3de2`, `97c52c8c`, `3def14b0` | Per-stream VP8L meta/color-cache clearing and Win9x dimension ceilings; `RZSHA1` tail overflow fix; unsigned-division overflow guards in `<canvas>` `CheckSaneImageSize` (verified intact under `-O2`); explicit unsigned overflow guards in regexp/SVG/WebP/ICO decoders; standalone VP8L stress/libFuzzer harness. |
| Analyzer initialization & hygiene sweep | `d23ac3f8` | Zero-initialized decoder buffers and out-parameters across WebP, Brotli, JS, CSS, and Canvas; guarded `srcset` index bounds; matched `noinline` on `NS_DECL_AND_IMPL_ZEROING_OPERATOR_NEW` `operator delete`. |
