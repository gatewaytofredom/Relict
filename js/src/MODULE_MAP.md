# `js/src/` Module Map (SpiderMonkey 1.7)

Strict C89, 4-space indent, `/* ... */` comments, declarations at top of `{ ... }` blocks.

## Core Files & Entry Symbols
- `jsparse.c` (~10K LOC): Recursive-descent parser (`js_ParseTokenStream`, `js_CompileTokenStream`, `FunctionDefEx`, `FunctionBody`, `ParseClass`, `ParseForOf`, `PushLexicalScope`, `ForStatement`). Prefer extracting ES6 feature helpers to small TUs (see Card 194).
- `jsemit.c` (~7K LOC): Bytecode emitter (`js_EmitTree`, `js_EmitFunctionBytecode`, `BindNameToSlot`).
- `jsinterp.c` (~6.3K LOC): Bytecode VM (`js_Invoke`, `js_Interpret`). Keep the main opcode switch compact; place cold ES6 slow paths in helper functions.
- `jsopcode.tbl` + `jsopcode.c`: Bytecode definitions (`nuses`/`ndefs` MUST match `jsinterp.c` stack pushes/pops exactly) and decompiler (`js_DecompileFunction`).
- `jsgc.c` (~3.2K LOC): Stop-the-world mark-sweep GC (`js_GC`, `js_MarkGCThing`, `ScanDelayedChildren`, `RZ_GC_MAX_BYTES_CAP`).
- `jsfun.h` / `jsfun.c`: `JSFunction` layout (`JSFUN_INTERPRETED`, `JSFUN_ARROW`), `js_GetCallObject`.
- `jsscan.c`: Lexer (`js_GetToken`, `js_PeekToken`, `TSF_OPERAND` regex-vs-division mode).
- `jsobj.c`, `jsarray.c`, `jsstr.c`, `jsregexp.c`: Core built-in objects and ES6 stdlib methods.

## RetroZilla ES6 Native Modules (Preferred Pattern)
- `jspromise.h` / `jspromise.c`: Native ES6 `Promise` and FIFO microtask queue (`JS_EnqueueMicrotask`, `JS_DrainMicrotasks`).
- `jsmap.h` / `jsmap.c`: Native `Map`, `Set`, `WeakMap`, `WeakSet` (`js_WeakCollectionsGC` hook called from `jsgc.c`).
- `jssymbol.h` / `jssymbol.c`: Native `Symbol` registry and well-known symbols (`@@iterator`).
- `jsjson.h` / `jsjson.c`: Native `JSON.parse` / `JSON.stringify`.
- `jstypedarray.h` / `jstypedarray.c`: Native `ArrayBuffer`, `DataView` (big/little endian accessors), and the nine `TypedArray` classes with custom indexed-element object ops; backing buffers are malloc'd and freed by the ArrayBuffer finalizer, views GC-mark their buffer (`js_InitTypedArrayClass`, registered in `jsapi.c`).
- `jsproxy.h` / `jsproxy.c`: Native ES6 `Proxy` (non-native objects with a custom `JSObjectOps` vtable dispatching to handler traps: get/set/has/deleteProperty/apply/construct/ownKeys/getOwnPropertyDescriptor/defineProperty/getPrototypeOf/setPrototypeOf, plus `Proxy.revocable`) and the `Reflect` built-in (`js_InitProxyClass`, registered in `jsapi.c`; `jsobj.c`/`jsapi.c` route scope-walking entry points through the ops for proxies).

## Coupled Files (Must Update Together)
- **New `.c` file:** Add to BOTH `js/src/Makefile.in` (`CSRCS`) and `js/src/js.mak` (VC6 nmake; checked by `scripts/check_vc6_compat.py`).
- **New opcode:** Sync `jsopcode.tbl`, `jsopcode.c`, `jsemit.c`, and `jsinterp.c` (`nuses`/`ndefs` + `SAVE_SP_AND_PC` GC rooting).
- **New global builtin:** Register lazy resolution in `jsapi.c` and `dom/src/base/nsDOMClassInfo.cpp` if exposed on browser `window`.

## Fast Incremental Build & Test Commands
```bash
# Incremental compile (Linux)
make -C obj-linux-release/js/src && make -C obj-linux-release/layout/build

# Targeted JS tests (xpcshell + browser)
python3 scripts/run_modern_tests.py --only rz-js-

# Test262 conformance subset
python3 scripts/run_test262.py
```
