# `layout/generic/` Module Map (Layout Frames & Reflow)

Strict VC6-safe C++98, 2-space indent. Preserve `sizeof(nsIFrame)` on 128 MB RAM targets (use `nsPresContext` side-tables or `PropertyTable` rather than adding member fields to `nsIFrame`).

## Core Files & Entry Symbols
- `nsIFrame.h` (~1.6K LOC) / `nsFrame.cpp` (~7K LOC): Base frame interface (`Reflow`, `Paint`, `mRect`, `mState`, `GetProperty`/`SetProperty`, `Destroy`).
- `nsHTMLReflowState.h` / `nsHTMLReflowState.cpp` (~2.8K LOC): Computed box widths/heights/margins/border-padding passed into `Reflow`.
- `nsHTMLReflowMetrics.h`: Reflow output (`width`, `height`, `mMaximumWidth`, `mMaxElementWidth`, `mComputeMEW`, `NS_REFLOW_CALC_MAX_WIDTH`).
- `nsFlexContainerFrame.h` / `nsFlexContainerFrame.cpp` (~660 LOC) + `nsFlexLineLayout.cpp` (~520 LOC): CSS Flexbox container (`NS_NewFlexContainerFrame`, `Reflow`, line wrapping, alignment, gap, abspos children). `RZ_GetIntrinsicISizes` resizes a child's contents: call it before the child's own reflow, never after.
- `nsRZIntrinsicSize.h` / `nsRZIntrinsicSize.cpp` (~380 LOC): Opt-in `nsPresContext` intrinsic size side-table (`RZ_GetIntrinsicISizes`, `RZ_ApplyAspectRatio`, `RZLogicalChildIterator`).
- `nsRZQuarterTurn.h` / `nsRZQuarterTurn.cpp` (~190 LOC): Draws quarter-turn CSS transforms (icon arrows) on backends that cannot rotate, by turning surface pixels; used by `nsContainerFrame::PaintChild` and `PresShell::Paint`.
- `nsGridContainerFrame.h` / `nsGridContainerFrame.cpp` (~730 LOC): CSS Grid container (`NS_NewGridContainerFrame`, `RZResolveTracks`, `RZParsePlacement`, `Reflow`).
- `nsBlockFrame.cpp` (~7.7K LOC): Block formatting context, line layout, floats.
- `nsInlineFrame.cpp`, `nsTextFrame.cpp`, `nsImageFrame.cpp`: Inline, text, and replaced-element frames.

## Neighboring Layout Entry Points
- `layout/base/nsCSSFrameConstructor.cpp` (~14.6K LOC): Frame construction for `display: flex|grid|contents` (`ConstructFrameByDisplayType`).
- `layout/base/nsPresContext.{h,cpp}` / `layout/base/nsPresShell.cpp`: Arena allocation (`layout.frame_arena.chunk_size`), `PropertyTable`, reflow scheduling.
- `layout/svg/base/src/nsSVGOuterSVGFrame.cpp`: SVG intrinsic sizing and viewport layout.

## Coupled Files (Must Update Together)
- **New `.cpp` file:** Add to `layout/generic/Makefile.in` (`CPPSRCS`).
- **New frame type:** Register factory in `layout/base/nsCSSFrameConstructor.cpp` and atom in `layout/base/nsLayoutAtoms.{h,cpp}` if needed.

## Fast Incremental Build & Test Commands
```bash
# Incremental compile (Linux)
make -C obj-linux-release/layout/generic && make -C obj-linux-release/layout/build

# Targeted Flex / Grid browser tests
python3 scripts/run_modern_tests.py --only flex
python3 scripts/run_modern_tests.py --only grid

# CSS Flexbox WPT reftest subset
python3 scripts/run_reftests.py --suite css-flexbox-subset
```
