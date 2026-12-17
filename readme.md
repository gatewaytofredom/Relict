# Relict

A fork of [rn10950/RetroZilla](https://github.com/rn10950/RetroZilla) (Gecko 1.8.1 / SeaMonkey) that adds newer CSS, JS, HTML5, and HTTP/2 support while attempting to keep Windows 95 OSR2 through XP and Linux builds working. Tri-licensed MPL 1.1 / GPL 2.0 / LGPL 2.1.

## AI USE DISCLAIMER
Extensive use of claude and gemini have been employed for backporting modern web standards into the Gecko 1.8.1 engine.

## Downloads

Pre-built alpha (`v0.1.0-alpha.1`) binaries are on **[GitHub Releases](https://github.com/gatewaytofredom/Relict/releases)**. Extract and run `retrozilla.exe` (Windows) or `./retrozilla` (Linux). Please report any bugs on **[Relict Issues](https://github.com/gatewaytofredom/Relict/issues)** rather than upstream RetroZilla.

| Build | Platform | Requirements |
| :--- | :--- | :--- |
| `relict-*-win32-pentium2.zip` | Windows 95 OSR2 - XP (32-bit) | Pentium II+ (no SSE), 64-128 MB RAM |
| `relict-*-linux-x86_64.tar.xz` | Linux (64-bit) | x86_64, GTK2 |

## Screenshots

| Windows XP SP3 (Physical Pentium II) | Windows 98 SE (Pentium II VM, 128 MB RAM) |
| :---: | :---: |
| ![VOGONS on Windows XP SP3 Pentium II](docs/screenshots/vogons-winxp-pentium2.png) | ![VOGONS on Windows 98 SE](docs/screenshots/vogons-win98se.png) |
| ![Wikipedia on Windows XP SP3 Pentium II](docs/screenshots/wikipedia-winxp-pentium2.png) | ![Wikipedia on Windows 98 SE](docs/screenshots/wikipedia-win98se.png) |

## Feature Support

`Yes` Supported · `~` Partial · `No` Not supported

| Feature | Status | Notes |
| :--- | :---: | :--- |
| **CSS Layout** | ~ | Grid (longhands, RTL), Flexbox (`gap`, RTL), `position: sticky`, `aspect-ratio`, `min/max/clamp`, `min/max/fit-content`, `ch`, `object-fit`/`object-position`, `border-image` |
| **CSS Cascade & Styling** | ~ | `--*` vars, `light-dark()`, `@layer`, Nesting, `@container`, `@supports`, `:is()`/`:where()`/`:has()`, Media Queries L4, `unset`/`revert`, `oklch`/`oklab`/`hwb`/`color-mix()`, `round()`/`abs()`, `filter`, `mix-blend-mode`, gradients |
| **CSS Transforms & Animations** | ~ | 2D `transform` (3D functions projected to 2D), `@keyframes`, transitions, `CSS.supports()`; no perspective/3D rotation |
| **Web Fonts (`@font-face`)** | Yes | Async WOFF2, WOFF, and TTF/OTF loading with family/weight/style matching |
| **JavaScript (ES6-ES2023)** | ~ | `let`/`const` TDZ, classes (private fields, static blocks), arrows, destructuring, spread, `?.`/`??`/`??=`, `Promise`, `async`/`await`, generators/`for-await-of`, ES modules, `Map`/`Set`/`WeakMap`/`WeakSet`, `TypedArray`/`ArrayBuffer`/`DataView`, `Proxy`/`Reflect`, `Symbol`, RegExp lookbehind/`\p{}`, `JSON`, ES2023 Array/Object methods; no `BigInt`, Wasm, or JIT |
| **DOM & Web APIs** | ~ | `fetch`/`Headers`/`AbortController`, XHR2/CORS, `FormData`, `Blob`/`File`/`blob:`, `WebSocket`, `URL`/`URLSearchParams`, `querySelector`, `classList`, `Mutation`/`Intersection`/`ResizeObserver`, Shadow DOM/Custom Elements, `history.pushState`, `matchMedia`, `postMessage`/`MessageChannel`, `TextEncoder`/`TextDecoder`, `Intl`, `structuredClone`, `localStorage`, `crypto.getRandomValues`; no WebGL/WebRTC/WebAudio/Service Workers/IndexedDB |
| **HTML5 & Graphics** | ~ | HTML5 parser & elements (`<dialog>`, `<details>`, `<template>`, `<picture>`, `<math>`, HTML5 entities), inline SVG (`<use>`/`<a>`), SVG-in-`<img>`, Canvas 2D (text, transforms, `ImageData`, `toBlob`), WebP, APNG, JPEG (EXIF), PNG, GIF, PNG-in-ICO (MMX fast paths) |
| **Networking & TLS** | Yes | HTTP/2 (ALPN, multiplexing, flow control), Brotli (`br`), CORS, `SameSite` cookies, `Referrer-Policy`, modern TLS (TLS 1.3) |
| **Video & Audio Playback** | No | Minimal `HTMLMediaElement` DOM stub only; no `<video>`/`<audio>` decoding or playback |
| **Heavy SPAs & Anti-Bot Walls** | No | YouTube player, Discord, Google Docs, and JS anti-bot challenges |
| **Modern OS Sandbox** | No | Single-process Gecko 1.8.1; use for general browsing, not banking |

## Building from Source

Full Linux, MinGW-w64 cross-compile, and VC6 SP5 instructions are in [docs/building.md](docs/building.md).

```bash
python3 scripts/setup_dev.py
python3 scripts/check_env.py

# Linux
MOZCONFIG="$PWD/mozconfig-linux.txt" make -f client.mk build

# Windows 95 / Pentium II (cross-compiled from Linux)
MOZCONFIG="$PWD/mozconfig-win32-pentium2.txt" make -f client.mk build

# Verification gate
python3 scripts/gate.py
```

## Branches & Contributing

- **Branches:** `stable` (current release branch, `v0.1.0-alpha.1`), `nightly` (default dev branch; target PRs here), `master` (upstream mirror).
- **Guides:** [docs/building.md](docs/building.md), [docs/RELEASING.md](docs/RELEASING.md), [AGENTS.md](AGENTS.md), and [contributing.md](contributing.md).
- **Credits:** Built on Mozilla / SeaMonkey / Gecko 1.8.1 and upstream RetroZilla by [rn10950](https://github.com/rn10950/RetroZilla).
