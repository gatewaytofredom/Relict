# Changelog

All notable changes to RetroZilla are documented in this file.

## [Unreleased]

## [0.1.0-alpha.2] - 2026-12-18

| Platform | Archive | Requirements | Verified On |
| :--- | :--- | :--- | :--- |
| **Windows 95 - XP (32-bit)** | `relict-0.1.0-alpha.2-win32-pentium2.zip` | Pentium II+ (no SSE), 64-128 MB RAM | Win98 SE VM |
| **Linux (64-bit)** | `relict-0.1.0-alpha.2-linux-x86_64.tar.xz` | x86_64, GTK2 | Ubuntu 24.04 |

Extract and run `retrozilla.exe` (Windows) or `./retrozilla` (Linux).

### Changes
- Fixed forum logins over HTTP/2: cookies, content type and length are now sent with POST requests.
- Fixed reply editors and menus on modern forum themes: scripts that expect to run after page load now do, and toggles under `:not()` update.
- Fixed layout problems: text boxes shrinking on resize or scroll, `vw`/`vh` sizes after maximizing, and positioned `::before`/`::after` icons.
- Better drop-down boxes, sized backgrounds, soft shadows and rotated icons such as "back to top" arrows.
- New opt-in crash reporter on Windows: a dialog asks before sending, and reports do not include the page URL.
- Fixed crashes and errors in JavaScript destructuring, `async` functions, `Object.freeze`, CSS `var()` and Brotli-compressed pages.
- Report bugs on `gatewaytofredom/Relict/issues` (not upstream `rn10950/RetroZilla`).

<details>
<summary>Technical Details</summary>

- Win32 build passes `check_win95_imports.py` (Win95 OSR2 floor) and `check_no_sse.py` (zero SSE/SSE2).
- Checksums: `SHA256SUMS.txt`.

</details>

## [0.1.0-alpha.1] - 2026-12-16

| Platform | Archive | Requirements | Verified On |
| :--- | :--- | :--- | :--- |
| **Windows 95 - XP (32-bit)** | `relict-0.1.0-alpha.1-win32-pentium2.zip` | Pentium II+ (no SSE), 64-128 MB RAM | Pentium II XP SP3, Win98 SE VM |
| **Linux (64-bit)** | `relict-0.1.0-alpha.1-linux-x86_64.tar.xz` | x86_64, GTK2 | Ubuntu 24.04 |

Extract and run `retrozilla.exe` (Windows) or `./retrozilla` (Linux).

### Changes
- First numbered Relict pre-release (`v0.1.0-alpha.1`) establishing the `stable` release branch and `relict-<version>-*` binary archives.
- Modernized CSS, HTML5, DOM, SpiderMonkey JS (ES6-ES2023 subset), WebP/SVG/WOFF2, HTTP/2, Brotli, and TLS 1.3 support on Gecko 1.8.1 while preserving Windows 95 OSR2 API imports and Pentium II zero-SSE compatibility.
- Fixed Win32 bottom-up SVG/WebP image upload corruption and flex-item table initial reflow bugs (verified live on Windows 98 SE and Windows XP SP3 Pentium II hardware rendering VOGONS, English Wikipedia, Hacker News, and OldVersion).
- Hardened SpiderMonkey GC rooting, WebP VP8L decoder bounds, CSS Grid bounds, and signed-overflow compiler flags (`-fno-strict-overflow`) backed by a 5-layer static audit and ASan/UBSan harnesses.
- Report bugs on `gatewaytofredom/Relict/issues` (not upstream `rn10950/RetroZilla`).

<details>
<summary>Technical Details</summary>

- Win32 build passes `check_win95_imports.py` (Win95 OSR2 floor) and `check_no_sse.py` (zero SSE/SSE2).
- Checksums: `SHA256SUMS.txt`.

</details>

### Target Milestone: RetroZilla 2.4.0
Goal: Verified test and stable binaries running on Windows XP Pentium II hardware (zero SSE/SSE2), Windows 98SE VM, Windows 95 OSR2 VM, and Linux x86_64.

### Highlights since RetroZilla 2.3
- **Modern CSS & Layout:** CSS Grid (`grid-auto-flow`, `grid-auto-rows/columns`, `justify-items`/`justify-self`, `fr`/`minmax()`/gap), CSS Flexbox, CSS Custom Properties, `calc()`/`min()`/`max()`/`clamp()`, `aspect-ratio`, `position: sticky`, 2D transforms, `conic-gradient()` and multi-layer `background-image`, `hwb()` and modern color syntax, `min-content`/`max-content`/`fit-content`, `ch` unit, Media Queries L4 (`hover`, `pointer`, `orientation`, `aspect-ratio`, `not`), `unset`/`revert`/`revert-layer`/`all`, unprefixed `::selection`/`::placeholder`/`::marker`, unprefixed `appearance`/`user-select`/`background-origin`/`columns`, `@keyframes` + `animation-*`/`transition-*` + `CSS.supports()`.
- **Modern HTML & DOM:** HTML5 semantic and form elements (`datalist`, `progress`, `meter`, `output`, `bdi`, `ruby`/`rt`/`rp`, `data`, `search`, `slot`, `video`/`audio`/`track`), `contentEditable`/`isContentEditable`, `HTMLLabelElement.control`, `autofocus`, `input.multiple`, `querySelector`/`classList`, `dataset`, `insertAdjacentHTML`, `<template>`, `<picture>`/`srcset`, inline SVG, `MutationObserver`, `IntersectionObserver`, `ResizeObserver`, `URL`/`URLSearchParams`, `Fetch`/`Headers`/`Request`/`Response`, `WebSocket`, `FormData`/`Blob`/`FileReader`.
- **JavaScript (SpiderMonkey):** ES6+ syntax and built-ins (`let`/`const`, arrow functions, destructuring, default/rest/spread, classes, `Symbol`/iterators/`for..of`, `Map`/`Set`/`WeakMap`/`WeakSet`, generators, optional chaining, nullish coalescing, `JSON`).
- **Networking, Security & Image Decoders:** HTTP/2 (ALPN, flow control, connection reuse), modern TLS / NSS root updates, hardened PNG/JPEG/GIF/BMP/ICO/SVG decoders, Pentium II zero-SSE runtime-gated MMX acceleration, Win95 OSR2 import-table floor auditing.
- **Release & Developer Tooling:** Versioned `.githooks/`, `scripts/setup_dev.py`, `scripts/gate.py --release`, `scripts/release.py`, and tag-driven GitHub Actions release builds.
