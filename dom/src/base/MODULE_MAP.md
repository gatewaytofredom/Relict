# `dom/src/base/` Module Map (Window Globals, ClassInfo & Shims)

Strict VC6-safe C++98, 2-space indent. Every embedded JS string literal MUST be <= 1,800 bytes (VC6 SP5 C2026 limit is 2,048 bytes). Always use `NS_REINTERPRET_CAST(const PRUnichar*, JS_GetStringChars(...))` for Win32 compatibility.

## Core Files & Entry Symbols
- `shims/nsRZShimRegistry.{h,cpp}`: Central window shim registry (`RZShimEvalOnWindow`, `RZInstallWindowShims`, called from `nsGlobalWindow::SetNewDocument`). Add new JS shims as standalone files in `dom/src/base/shims/`, never inline in `nsDOMClassInfo.cpp`.
- `shims/nsRZConsoleShim.cpp`: `console` global shim.
- `shims/nsRZPerformanceShim.cpp`: `performance.now()` / timing shim (reference VC6 multi-chunk literal pattern: `kPerfShimPart1..5`).
- `shims/nsRZWebSocketShim.cpp`: Native RFC 6455 `WebSocket` implementation.
- `shims/nsRZWebComponentsShim.cpp`: Custom Elements & Shadow DOM shim.
- `shims/nsRZDOMMiscShim.cpp` / `shims/nsRZInnerTextShim.cpp`: Modern DOM convenience helpers (incl. the eager ChildNode/ParentNode/ElementTraversal, outerHTML, Node.contains and NodeList-iteration patches in the `rz-dom-tree-shim` descriptor).
- `shims/nsRZRAFShim.cpp`: Eager `requestAnimationFrame` / `cancelAnimationFrame` window globals (bounded 16 ms timeout per pending frame, cancelled on cancel and on window unload).
- `shims/nsRZMatchMediaShim.cpp`: Lazy `window.matchMedia` / `MediaQueryList` (matches, media, addListener/removeListener, addEventListener('change'), re-evaluated on window resize), mirroring the layout media query evaluator in `layout/style/nsCSSStyleSheet.cpp`.
- `shims/nsRZMessageChannelShim.cpp`: Lazy `window.postMessage` (targetOrigin check + async MessageEvent) and `MessageChannel` / `MessagePort`.
- `shims/nsRZEncodingShim.cpp`: Lazy `TextEncoder` / `TextDecoder` UTF-8 codecs over `Uint8Array`, gated by the `retrozilla.dom.encoding.enabled` pref.
- `shims/nsRZIntlShim.cpp`: Lazy `Intl.DateTimeFormat` / `Intl.NumberFormat` / `Intl.Collator`, gated by the `retrozilla.dom.intl.enabled` pref.
- `shims/nsRZFileShim.cpp`: Eager `HTMLInputElement.prototype.files` getter/setter plus lazy `File` (extending `Blob`) / `FileList`, gated by the `retrozilla.dom.file.enabled` pref.
- `shims/nsRZEventShim.cpp`: Eager `addEventListener` options wrapper (`{capture, once, passive}`) plus lazy `Event`/`CustomEvent`/`MouseEvent`/`KeyboardEvent`/`UIEvent`/`FocusEvent`/`InputEvent`/`MessageEvent`/`EventTarget` constructors.
- `nsDOMURL.cpp`: `window.URL` and `URLSearchParams` (`nsDOMURL::InstallBuiltins`).
- `nsDOMClassInfo.cpp` (~10.2K LOC): XPConnect DOM wrappers, `sClassInfoData[]`, `nsWindowSH::GlobalResolve`, `nsWindowSH::NewResolve`.
- `nsGlobalWindow.cpp` (~8.6K LOC): Inner/outer window lifecycle (`SetNewDocument`, `FreeInnerObjects`, `SetDocShell`).
- `nsJSEnvironment.cpp`: `nsJSContext` script evaluation, GC scheduling, error reporting.

## Coupled Files (Must Update Together)
- **New shim in `dom/src/base/shims/`:** Register in `shims/nsRZShimRegistry.h`, `shims/nsRZShimRegistry.cpp`, and `dom/src/base/Makefile.in` (`SHIM_CPPSRCS` / `CPPSRCS`).
- **New DOM ClassInfo entry:** Sync `dom/public/nsIDOMClassInfo.h` (`eDOMClassInfo_<Name>_id`) and `dom/src/base/nsDOMClassInfo.cpp` (`NS_DEFINE_CLASSINFO_DATA*` + `DOM_CLASSINFO_MAP_BEGIN*`; checked by `scripts/check_vc6_compat.py`).

## Fast Incremental Build & Test Commands
```bash
# Incremental compile (Linux)
make -C obj-linux-release/dom/src/base && make -C obj-linux-release/layout/build

# Targeted DOM & Web Component browser tests
python3 scripts/run_modern_tests.py --only rz-dom-
python3 scripts/run_modern_tests.py --only web-components
```
