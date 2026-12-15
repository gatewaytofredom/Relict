# RetroZilla

A fork of [rn10950/RetroZilla](https://github.com/rn10950/RetroZilla) (Gecko 1.8.1 / SeaMonkey) that adds newer CSS, JS, HTML5, and HTTP/2 support while keeping Windows 95 OSR2 through XP (Pentium II, no SSE) and Linux builds working. Tri-licensed MPL 1.1 / GPL 2.0 / LGPL 2.1.

## Downloads

Pre-built binaries are on **[GitHub Releases](https://github.com/gatewaytofredom/RetroZilla/releases)**. Extract and run `retrozilla.exe` (Windows) or `./retrozilla` (Linux).

| Build | Platform | Requirements |
| :--- | :--- | :--- |
| `retrozilla-*-win32-pentium2.zip` | Windows 95 OSR2 - XP (32-bit) | Pentium II+ (no SSE), 64-128 MB RAM |
| `retrozilla-*-linux-x86_64.tar.xz` | Linux (64-bit) | x86_64, GTK2 |

## Feature Support

`Yes` Supported · `~` Partial · `No` Not supported

| Feature | Status | Notes |
| :--- | :---: | :--- |
| **CSS Layout** | Yes | Grid, Flexbox, `position: sticky`, `aspect-ratio`, `min/max/clamp`, `min/max/fit-content`, `ch` |
| **CSS Cascade & Styling** | Yes | Variables (`--*`, `light-dark()`), `@layer`, Nesting, `:is()`/`:where()`, Media Queries L4, `unset`/`revert`, `oklch`/`oklab`/`hwb`, gradients |
| **CSS Transforms & Animations** | ~ | 2D `transform`, `@keyframes`, transitions, `CSS.supports()`; no 3D transforms |
| **Web Fonts (`@font-face`)** | ~ | Parsing supported; live WOFF/TTF loading partial |
| **JavaScript (ES6+)** | ~ | `let`/`const`, classes, arrows, destructuring, spread, `?.`/`??`, `Promise`, `async`/`await`, generators, ES modules, `Map`/`Set`/`WeakMap`, `JSON`; no `TypedArray`, `Proxy`, or Wasm |
| **DOM & Web APIs** | Yes | `fetch`, `WebSocket`, `URL`, `querySelector`, `classList`, `Mutation`/`Intersection`/`ResizeObserver`, `localStorage`, `crypto.getRandomValues` |
| **HTML5 & Graphics** | Yes | HTML5 parser & elements (`<dialog>`, `<details>`, `<template>`, `<picture>`), inline SVG, Canvas 2D, JPEG/PNG/GIF (MMX fast paths) |
| **Networking & TLS** | Yes | HTTP/2 (ALPN, multiplexing, flow control) and modern TLS |
| **WebP & Media Playback** | No | No WebP decoder or `<video>`/`<audio>` playback |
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

- **Branches:** `release/2.4` (2.4.x releases), `nightly` (default dev branch; target PRs here), `master` (upstream mirror).
- **Guides:** [docs/building.md](docs/building.md), [docs/RELEASING.md](docs/RELEASING.md), [AGENTS.md](AGENTS.md), and [contributing.md](contributing.md).
- **Credits:** Built on Mozilla / SeaMonkey / Gecko 1.8.1 and upstream RetroZilla by [rn10950](https://github.com/rn10950/RetroZilla).
