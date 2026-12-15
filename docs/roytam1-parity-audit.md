# RetroZilla 2.4 vs. roytam1 (New Moon 28 / Serpent 52 `ia32`) Parity Audit

**Date:** 2026-12-10
**Baseline:** RetroZilla `2.4.0-alpha.3` (Gecko 1.8.1+, Pentium II zero-SSE, Win95 OSR2 floor) compared against `roytam1` New Moon 28 / Serpent 52 `ia32` (Goanna 4 / Gecko 52 ESR baseline).
**Goal:** Identify the highest-impact HTML, CSS, JS, DOM, font, image, and networking gaps that cause real sites working in `roytam1` builds to fail or render poorly in RetroZilla, while preserving RetroZilla's ~35 MB RAM footprint and Win95 / Pentium II floor.

---

## 1. Where RetroZilla Is Already At or Ahead of Goanna 4 / Gecko 52

- **JavaScript & Modules:** `let`/`const` block scoping, arrow functions, classes + ES2022 class fields, destructuring/spread/rest, generators, `for..of`, `async`/`await`, `?.`/`??`/`??=`, ES Modules (`<script type="module">`, `importmap`, dynamic `import()`), `Promise` + `finally`/`allSettled`/`any`, `Map`/`Set`/`WeakMap`/`WeakSet`, `JSON`, `RegExp` flags `u`/`y`/`s`/`d`, modern `Object`/`Array`/`String` methods.
- **CSS & Layout:** `@layer`, CSS Nesting, `@container`, CSS Custom Properties (`--*`, `light-dark()`), `:is()`/`:where()`/`:has()`, `oklch()`/`oklab()`/`hwb()`/`color-mix()`, `calc()`/`min()`/`max()`/`clamp()`, `vw`/`vh`/`rem`/`ch`, CSS Grid (`auto-fill`/`auto-fit`, `minmax()`, `fr`, `grid-auto-flow`), Flexbox (`gap`, wrapping, `order`), `position: sticky`, `aspect-ratio`, `display: contents`/`flow-root`, `box-shadow`, `text-shadow`, 2D `transform`, `@keyframes`/transitions, `object-fit`, Media Queries L4, `conic-gradient()`, `mask-image`.
- **HTML5, Networking & TLS:** NSS 3.42 with TLS 1.3 + modern `nssckbi` root CAs, HTTP/2 multiplexing, RFC 6455 `WebSocket`, `<dialog>` (`showModal()`), `<details>`/`<summary>`, `<template>`, `<picture>`/`srcset`/`sizes`, `loading="lazy"`, `<iframe srcdoc>`, HTML5 input types + `nsRZValidityState`, `MutationObserver`/`IntersectionObserver`/`ResizeObserver`, Custom Elements & Shadow DOM, `structuredClone`, SVG-in-`<img>` rasterizer, progressive JPEG.

---

## 2. Prioritized Parity Roadmap

### Wave 1: High-ROI Quick Wins (Small, Immediate Site Fixes)

| # | Area | Gap | RetroZilla Seams | Complexity |
| :--- | :--- | :--- | :--- | :---: |
| 1 | **JS** | `Function.prototype.bind` missing | `js/src/jsfun.c` | Small (C89) |
| 2 | **JS** | `Date.prototype.toISOString` & `toJSON` missing (breaks `JSON.stringify(new Date())`) | `js/src/jsdate.c` | Small (C89) |
| 3 | **JS** | `Number.*` ES6 statics (`isNaN`, `isFinite`, `isInteger`, `MAX_SAFE_INTEGER`, etc.) & ES6 `Math.*` (`trunc`, `sign`, `imul`, `clz32`, `hypot`, `cbrt`, `log2`, `log10`, etc.) | `js/src/jsnum.c`, `js/src/jsmath.c` | Small (C89) |
| 4 | **DOM** | Fix `Event` / `addEventListener` options (`{once, passive, capture}`) lazy-install bug (only installs if `CustomEvent` is touched) + add `MouseEvent`/`KeyboardEvent`/`UIEvent`/`EventTarget` | `content/events/src/nsDOMEvent.cpp`, `dom/src/base/shims/nsRZShimRegistry.cpp` | Small-Medium |
| 5 | **DOM** | `requestAnimationFrame` / `cancelAnimationFrame` | `dom/src/base/shims/` | Small |
| 6 | **DOM** | ChildNode / ParentNode / ElementTraversal (`remove`, `append`, `prepend`, `before`, `after`, `replaceWith`, `outerHTML`, `firstElementChild`, `nextElementSibling`, `Node.contains`, `NodeList.forEach` + `@@iterator`) | `dom/src/base/shims/nsRZDOMMiscShim.cpp` | Small |
| 7 | **CSS** | Project `translate3d`/`translateZ`/`scale3d`/`rotateZ`/`matrix3d` to 2D affine instead of silently dropping them (fixes off-canvas drawers & carousels) | `layout/generic/nsFrame.cpp` (`RZComputeTransform`) | Small |
| 8 | **CSS** | `@supports` value validation, nested parentheses `((a: b) and (c: d))`, and `selector(...)` | `layout/style/nsCSSParserAtRules.cpp` | Small-Medium |
| 9 | **CSS** | CSS Grid placement longhands (`grid-column-start`/`end`, `grid-row-start`/`end`) + named lines | `layout/style/nsCSSPropList.h`, `nsCSSProps.cpp`, `nsCSSParserGrid.cpp` | Small-Medium |
| 10 | **CSS** | `object-position` for `object-fit` images | `layout/style/nsCSSPropList.h`, `layout/generic/nsImageFrame.cpp` | Small |
| 11 | **CSS** | `clip-path: inset()` on HTML (Tailwind `.sr-only`), `column-gap` wiring in `nsColumnSetFrame.cpp`, unprefixed `cursor: grab`/`grabbing`/`zoom-in`/`zoom-out` | `layout/style/`, `layout/generic/nsColumnSetFrame.cpp`, `nsFrame.cpp` | Small |
| 12 | **Images** | PNG-in-ICO decoding (modern 256x256 favicons) + JPEG EXIF orientation | `modules/libpr0n/decoders/bmp/nsICODecoder.cpp`, `jpeg/nsJPEGDecoder.cpp` | Small |
| 13 | **Net** | `SameSite` cookie attribute + `Referrer-Policy` + disable SSL 3.0/RC4/3DES by default | `netwerk/cookie/src/`, `netwerk/protocol/http/src/`, `security/manager/ssl/src/` | Small |

### Wave 2: Core Platform Parity (Medium, Unlocks Modern Web Apps & CDNs)

| # | Area | Gap | RetroZilla Seams | Complexity |
| :--- | :--- | :--- | :--- | :---: |
| 1 | **Net** | Real CORS (`Origin`, `Access-Control-Allow-*`, `withCredentials`, preflight) in `nsXMLHttpRequest.cpp` / Necko (currently blocked by Gecko 1.8.1 `CheckSameOriginURI`) | `content/base/src/nsXMLHttpRequest.cpp`, `netwerk/protocol/http/src/nsHttpChannel.cpp` | Medium |
| 2 | **Net + Fonts** | Vendored C89 Brotli decoder shared by **HTTP `br` Content-Encoding** AND **WOFF2 `@font-face`** | `netwerk/streamconv/converters/nsHTTPCompressConv.cpp`, `gfx/src/shared/nsRZUserFontSet.h`, `layout/style/nsCSSParserAtRules.cpp` | Medium |
| 3 | **Fonts** | `@font-face` `font-family` alias & weight/style matching + async `nsIStreamLoader` fetch (currently ignores `aFamily` and fetches synchronously) | `gfx/src/shared/nsRZUserFontSet.{h,cpp}` | Medium |
| 4 | **Images** | **WebP decoder** (vendored C89 `libwebp` decode-only, `WEBP_DISABLE_SIMD` / zero-SSE on PII Win32) | `modules/libpr0n/decoders/webp/`, `modules/libpr0n/build/nsImageModule.cpp` | Medium |
| 5 | **DOM** | `window.matchMedia` (`MediaQueryList` + `change` listener) | `dom/src/base/`, `layout/style/nsMediaFeatures.cpp` | Medium |
| 6 | **DOM** | `history.pushState` / `replaceState` / `history.state` + `popstate` | `dom/src/base/nsHistory.{h,cpp}`, `docshell/` | Medium |
| 7 | **DOM** | `window.postMessage` & `MessageChannel` / `MessagePort` | `dom/src/base/nsGlobalWindow.cpp`, `dom/src/base/shims/` | Medium |
| 8 | **DOM + Net** | `XMLHttpRequest` Level 2 (`responseType`, `response`, `timeout`, `upload`), `blob:` URI scheme + `URL.createObjectURL()`/`revokeObjectURL()`, `Blob.text()` Promise fix, full `FormData` methods | `content/base/src/nsXMLHttpRequest.cpp`, `nsDOMBlob.cpp`, `dom/src/base/nsDOMURL.cpp`, `netwerk/protocol/blob/` | Medium |
| 9 | **Canvas** | Canvas 2D `fillText`/`strokeText`/`measureText`/`font`/`textAlign`/`textBaseline`, `transform`/`setTransform`, `createImageData`, `toBlob` | `dom/public/idl/canvas/nsIDOMCanvasRenderingContext2D.idl`, `content/canvas/src/nsCanvasRenderingContext2D.cpp` | Medium |
| 10 | **CSS** | `background` shorthand `/ <background-size>` + multi-layer commas + 3/4-value `background-position` | `layout/style/nsCSSParserValues.cpp`, `nsRuleNode.cpp`, `layout/base/nsCSSRendering.cpp` | Medium |
| 11 | **CSS** | `overflow: hidden` clipping to `border-radius` (prevents square `<img>` corners bleeding out of circular avatars/cards) + elliptical `border-radius` `/` syntax | `layout/generic/nsGfxScrollFrame.cpp`, `nsImageFrame.cpp`, `layout/style/nsCSSParserValues.cpp` | Medium-Large |
| 12 | **CSS** | Remaining `filter` functions (`blur`, `drop-shadow`, `saturate`, `sepia`, `invert`, `hue-rotate`) + `-webkit-line-clamp` | `layout/style/nsCSSParserValues.cpp`, `layout/generic/nsContainerFrame.cpp`, `nsBlockFrame.cpp` | Medium |
| 13 | **SVG / HTML** | SVG-in-`<img>` `<use>`/`<symbol>`/`<style>`, inline SVG `<a href>`/`<mask>`/`<pattern>`, `<a download>`, APNG frames, minimal `HTMLMediaElement` DOM stub (`canPlayType`/`play()`/`pause()`) | `modules/libpr0n/decoders/svg/`, `content/svg/`, `content/html/content/src/`, `modules/libpr0n/decoders/png/` | Small-Medium |

### Wave 3: Foundational Engine Upgrades (Large)

| # | Area | Gap | Notes | Complexity |
| :--- | :--- | :--- | :--- | :---: |
| 1 | **JS** | `ArrayBuffer`, `DataView`, `TypedArray` (`Uint8Array` .. `Float64Array`) + `TextEncoder`/`TextDecoder` | Unlocks `crypto.getRandomValues(new Uint8Array(...))`, binary XHR/fetch/WS, canvas `ImageData`, modern JS libraries | Large (C89) |
| 2 | **JS** | `Proxy` and `Reflect` | Required by Vue 3, MobX, Immer, and modern reactive frameworks | Large (C89) |
| 3 | **JS** | `Symbol` well-known symbols (`toStringTag`, `toPrimitive`, `hasInstance`, etc.) + `**` operator, `0b`/`0o` literals, `globalThis`, `new.target`, `Object.getOwnPropertyDescriptors`, `String.codePointAt`/`fromCodePoint` | Closes remaining ES6-ES2019 spec gaps | Medium (C89) |
| 4 | **DOM** | Basic `Intl` (`DateTimeFormat`, `NumberFormat`, `Collator`) + `File`/`FileList` + `<input type="file">.files` | Prevents crashes on dashboards and upload forms | Medium |
| 5 | **CSS** | Layout-time `calc()` with `%` + `px` in auto-sized containers, gradients, and grid tracks; `border-image`; `mix-blend-mode`; RTL logical properties | Eliminates remaining CSS layout edge-case breakage | Medium-Large |

---

## 3. Explicitly Out of Scope for the Pentium II / Win95 Floor (P2)

These exist in Goanna 4 / Gecko 52 (or newer) but are poor fits for 64-128 MB Pentium II hardware without SSE:
- **JS JIT (IonMonkey / Baseline):** Massive multi-year surface; interpreter + MMX fast paths keep RAM tiny.
- **Full HTML5 `<video>` codecs (H.264/VP9/AV1) & MSE:** Impractical on a Pentium II without SSE (a minimal `HTMLMediaElement` stub prevents JS crashes; optional audio-only playback via `winmm.dll` `waveOut*` is feasible later).
- **WebGL, WebRTC, WebAudio, Service Workers, WebAssembly, IndexedDB, SVG `<filter>` primitives, `backdrop-filter`, `writing-mode` vertical flow.**
