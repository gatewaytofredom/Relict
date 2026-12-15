# `layout/style/` Module Map (CSS Parser, Cascade & Style Structs)

Strict VC6-safe C++98, 2-space indent. No C++11, no unspaced `>>` templates, no sibling `for (PRInt32 i = ...)` in one block.

## Core Files & Entry Symbols
- `nsCSSParser.cpp` (~9K LOC): `CSSParserImpl` declarations and core property/rule parsing (`ParseColor`, `ParseVariant`, `ParseMediaRule`, `ParseSupportsRule`, `ParseLayerRule`, `ParseGrid*`, `ParseTransform*`, `ParseGradientValue`). Do not append large new features here; split into focused `nsCSSParser*.cpp` TUs (see Cards 145, 193).
- `nsCSSScanner.cpp`: CSS tokenizer (`nsCSSScanner::Next`, `UngetToken`).
- `nsCSSSelectorModern.cpp`: Selectors Level 4 `:not()` list and `:has()` relational parsing, matching, and invalidation.
- `nsCSSStyleSheet.cpp` (~4.6K LOC): Stylesheet rule storage, `@media`/`@layer` cascade ordering, selector matching.
- `nsRuleNode.cpp` (~5.8K LOC): Style struct computation (`ComputePositionData`, `ComputeDisplayData`, `ComputeBackgroundData`, `var()`/`calc()` resolution).
- `nsStyleStruct.h` / `nsStyleStruct.cpp`: Computed style structs (`nsStylePosition`, `nsStyleDisplay`, `nsStyleBackground`, etc.). Avoid bloating `nsStylePosition` on 128 MB RAM targets.
- `nsComputedDOMStyle.cpp` (~4.1K LOC): `window.getComputedStyle` property getters.
- `nsStyleSet.h` / `nsStyleSet.cpp`: Cascade levels (UA, user, author) and rule-tree matching.
- `nsCSSRules.cpp`: `@media`, `@import`, `@font-face`, style rules.
- `nsCSSAnimations.cpp` / `nsCSSParserAnimations.cpp` / `nsCSSAnimationRuntime.cpp`: `@keyframes` / `CSSKeyframesRule` / `CSSKeyframeRule`, `animation-*` / `transition-*` parsing, and `nsRZAnimationManager` timer/event runtime.
- `nsCSSParserBorderImage.cpp`: `border-image` shorthand/longhand parsing and formatting, `mix-blend-mode`, and RTL-aware logical inline pair shorthands.

## Coupled Files (Must Update Together)
- **New CSS property or shorthand:** Sync `nsCSSPropList.h`, `nsCSSProps.cpp` (`g<Method>SubpropTable` for shorthands, `k*KTable` for keyword tables), `nsCSSKeywordList.h`, `nsCSSStruct.h`, and `dom/public/idl/css/nsIDOMCSS2Properties.idl` if exposed on `element.style` (checked by `scripts/check_vc6_compat.py`).
- **New `.cpp` file:** Add to `layout/style/Makefile.in` (`CPPSRCS`).
- **New style keyword/enum:** Sync `nsStyleConsts.h`, `nsCSSKeywordList.h`, and `nsCSSProps.cpp`.

## Fast Incremental Build & Test Commands
```bash
# Incremental compile (Linux)
make -C obj-linux-release/layout/style && make -C obj-linux-release/layout/build

# Targeted CSS browser tests
python3 scripts/run_modern_tests.py --only rz-css-

# Fast reftests
python3 scripts/run_reftests.py --fast
```
