# Changelog

All notable changes to RetroZilla are documented in this file.

## [Unreleased]

## [2.4.0-alpha.4] - 2026-12-14

| Platform | Archive | Requirements | Verified On |
| :--- | :--- | :--- | :--- |
| **Windows 95 - XP (32-bit)** | `retrozilla-2.4.0-alpha.4-win32-pentium2.zip` | Pentium II+ (no SSE), 64-128 MB RAM | Pentium II XP SP3 |
| **Linux (64-bit)** | `retrozilla-2.4.0-alpha.4-linux-x86_64.tar.xz` | x86_64, GTK2 | Ubuntu 24.04 |

Extract and run `retrozilla.exe` (Windows) or `./retrozilla` (Linux).

### Changes
- **JavaScript (SpiderMonkey):** Native `ArrayBuffer`, `DataView`, `TypedArray`, `Proxy`, `Reflect`, well-known `Symbol`s, `**` exponentiation, `0b`/`0o` literals, `globalThis`, `Function.prototype.bind`, `Date.prototype.toISOString`/`toJSON`, ES6 `Number.*`/`Math.*`, and `JSON.stringify` fixes (null object members, function/Symbol array elements).
- **CSS & Layout:** Layout-time `calc(% + px)` in containers, CSS Grid tracks, and gradient stops; `border-image` (9-slice and gradients), `mix-blend-mode`, RTL-aware logical properties, `background` shorthand slash-size and multi-layer positioning, `border-radius` overflow clipping, extra `filter()` functions, `-webkit-line-clamp`, 2D affine projection of 3D transforms, `@supports` value/selector validation, CSS Color 4 `rgb`/`rgba`/`hsl`/`hsla` forms + `none` keyword, and `getComputedStyle` alpha serialization.
- **DOM, Canvas & SVG:** `File`/`FileList`/`<input type="file">.files`, `window.matchMedia`, `postMessage`/`MessageChannel`, `history.pushState`/`replaceState`/`popstate`, `requestAnimationFrame`, `TextEncoder`/`TextDecoder`, basic `Intl`, modern `Event` constructors and listener options, Canvas 2D text/transforms/straight-alpha `ImageData`/channel clamping/invalid-style handling, SVG `<use>`/`<style>`/`<a>`, `<a download>`, and minimal media element stub.
- **Images, Fonts & Networking:** C89 zero-SSE WebP decoder, shared C89 Brotli decoder for HTTP `br` and WOFF2 `@font-face`, PNG-in-ICO, JPEG EXIF orientation, APNG frames, real CORS + XHR Level 2 + `blob:` URLs, `SameSite` cookies, and legacy TLS cipher lockdown.
- **Security & Stability:** Reject malformed HTTP/2 HPACK response headers (RFC 9113), fix `content`/`counter-*`/`stroke-dasharray: unset` and `text-shadow` restyle crashes, fix `putImageData({data: null})` crash, and restore Win32 XP+ plugin sibling DLL search under `SetDllDirectoryA("")` hardening.

<details>
<summary>Technical Details</summary>

- Win32 build passes `check_win95_imports.py` (Win95 OSR2 floor) and `check_no_sse.py` (zero SSE/SSE2).
- Checksums: `SHA256SUMS.txt`.

</details>

## [2.4.0-alpha.3] - 2026-12-09

### Release Notes
- Auto-bootstrap `glib`/`libIDL` symlinks in `$MOZ_TOOLS` inside `mozconfig-win32-pentium2.txt` and run `run_reftests.py --self-test` in `release.yml` so both Linux x86_64 and Win32 Pentium II release jobs succeed on clean GitHub Actions runners.
- Includes all RetroZilla 2.4.0-alpha.1/alpha.2 features and Pentium II hardware fixes.

## [2.4.0-alpha.2] - 2026-12-09

### Release Notes
- Bootstrap `$MOZ_TOOLS/bin/nsinstall` in `mozconfig-win32-pentium2.txt` and add host `xpidl` deps (`libglib2.0-dev`, `libidl-dev`, `pkg-config`, `unzip`) to Win32 GitHub Actions jobs so `release.yml` builds Win32 Pentium II binaries cleanly in fresh containers.
- Includes all RetroZilla 2.4.0-alpha.1 features and Pentium II hardware fixes.

## [2.4.0-alpha.1] - 2026-12-09

### Release Notes
- First pre-built test binaries for the RetroZilla 2.4.0 release line (`linux-x86_64` and `win32-pentium2` zero-SSE MinGW-w64 builds).
- Verified live on physical Pentium II hardware (Windows XP SP3, 128 MB RAM) loading HTTPS sites (`example.com`, `news.ycombinator.com`, `en.wikipedia.org`) with `check_win95_imports.py` and `check_no_sse.py` passing.
- Fixed MinGW Win32 `xptcstubs` `__stdcall` ABI stack corruption under `-fomit-frame-pointer` and clean-build `WINDRES` resolution in `mozconfig-win32-pentium2.txt`.
- Next milestone (`2.4.0-rc.1`): complete `docs/RELEASE_SMOKE_CHECKLIST.md` on Windows 98SE and Windows 95 OSR2 VMs.

### Target Milestone: RetroZilla 2.4.0
Goal: Verified test and stable binaries running on Windows XP Pentium II hardware (zero SSE/SSE2), Windows 98SE VM, Windows 95 OSR2 VM, and Linux x86_64.

### Highlights since RetroZilla 2.3
- **Modern CSS & Layout:** CSS Grid (`grid-auto-flow`, `grid-auto-rows/columns`, `justify-items`/`justify-self`, `fr`/`minmax()`/gap), CSS Flexbox, CSS Custom Properties, `calc()`/`min()`/`max()`/`clamp()`, `aspect-ratio`, `position: sticky`, 2D transforms, `conic-gradient()` and multi-layer `background-image`, `hwb()` and modern color syntax, `min-content`/`max-content`/`fit-content`, `ch` unit, Media Queries L4 (`hover`, `pointer`, `orientation`, `aspect-ratio`, `not`), `unset`/`revert`/`revert-layer`/`all`, unprefixed `::selection`/`::placeholder`/`::marker`, unprefixed `appearance`/`user-select`/`background-origin`/`columns`, `@keyframes` + `animation-*`/`transition-*` + `CSS.supports()`.
- **Modern HTML & DOM:** HTML5 semantic and form elements (`datalist`, `progress`, `meter`, `output`, `bdi`, `ruby`/`rt`/`rp`, `data`, `search`, `slot`, `video`/`audio`/`track`), `contentEditable`/`isContentEditable`, `HTMLLabelElement.control`, `autofocus`, `input.multiple`, `querySelector`/`classList`, `dataset`, `insertAdjacentHTML`, `<template>`, `<picture>`/`srcset`, inline SVG, `MutationObserver`, `IntersectionObserver`, `ResizeObserver`, `URL`/`URLSearchParams`, `Fetch`/`Headers`/`Request`/`Response`, `WebSocket`, `FormData`/`Blob`/`FileReader`.
- **JavaScript (SpiderMonkey):** ES6+ syntax and built-ins (`let`/`const`, arrow functions, destructuring, default/rest/spread, classes, `Symbol`/iterators/`for..of`, `Map`/`Set`/`WeakMap`/`WeakSet`, generators, optional chaining, nullish coalescing, `JSON`).
- **Networking, Security & Image Decoders:** HTTP/2 (ALPN, flow control, connection reuse), modern TLS / NSS root updates, hardened PNG/JPEG/GIF/BMP/ICO/SVG decoders, Pentium II zero-SSE runtime-gated MMX acceleration, Win95 OSR2 import-table floor auditing.
- **Release & Developer Tooling:** Versioned `.githooks/`, `scripts/setup_dev.py`, `scripts/gate.py --release`, `scripts/release.py`, and tag-driven GitHub Actions release builds.
