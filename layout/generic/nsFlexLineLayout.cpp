/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
/* ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * The contents of this file are subject to the Mozilla Public License Version
 * 1.1 (the "License"); you may not use this file except in compliance with
 * the License. You may obtain a copy of the License at
 * http://www.mozilla.org/MPL/
 *
 * Software distributed under the License is distributed on an "AS IS" basis,
 * WITHOUT WARRANTY OF ANY KIND, either express or implied. See the License
 * for the specific language governing rights and limitations under the
 * License.
 *
 * The Original Code is RetroZilla.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/* RetroZilla (card 195): Flexbox line wrapping, flexible length resolution,
   and cross/main-axis alignment extracted from nsFlexContainerFrame.cpp. */

#include "nsRZIntrinsicSize.h"
#include "nsFlexContainerFrame.h"
#include "nsPresContext.h"
#include "nsHTMLReflowState.h"
#include "nsHTMLReflowMetrics.h"
#include "nsStyleContext.h"
#include "nsCSSAnonBoxes.h"
#include "nsStyleConsts.h"
#include "nsCSSValue.h"
#include "nsSpaceManager.h"
nscoord
RZFlexResolveGap(nsPresContext* aPresContext, const nsCSSValue& aValue,
                 nscoord aAvailable, PRBool aAvailableDefinite)
{
  float scale = aPresContext->ScaledPixelsToTwips();
  if (eCSSUnit_Pixel == aValue.GetUnit()) {
    return NSFloatPixelsToTwips(aValue.GetFloatValue(), scale);
  }
  if (eCSSUnit_Percent == aValue.GetUnit() && aAvailableDefinite) {
    return (nscoord)((float)aAvailable * aValue.GetPercentValue());
  }
  if (aValue.IsLengthUnit()) {
    return aValue.GetLengthTwips();
  }
  return 0;
}
nscoord
RZResolveFlexMargin(const nsStyleCoord& aCoord, nscoord aWidthAvail,
                    PRBool aWidthDefinite, PRBool& aIsAuto)
{
  aIsAuto = PR_FALSE;
  nsStyleUnit u = aCoord.GetUnit();
  if (u == eStyleUnit_Auto) {
    aIsAuto = PR_TRUE;
    return 0;
  }
  if (u == eStyleUnit_Coord) {
    return aCoord.GetCoordValue();
  }
  if (u == eStyleUnit_Percent) {
    return aWidthDefinite
      ? NSToCoordRound(aCoord.GetPercentValue() * (float)aWidthAvail)
      : 0;
  }
  if (u == eStyleUnit_Calc) {
    return aWidthDefinite ? aCoord.ResolveCalc(aWidthAvail) : 0;
  }
  return 0;
}
nscoord
RZResolveFlexCoord(const nsStyleCoord& aCoord, nscoord aAvailable,
                   PRBool aAvailableDefinite, nscoord aFallback)
{
  nsStyleUnit unit = aCoord.GetUnit();
  if (eStyleUnit_Coord == unit) {
    return aCoord.GetCoordValue();
  }
  if (eStyleUnit_Percent == unit && aAvailableDefinite) {
    return (nscoord)((float)aAvailable * aCoord.GetPercentValue());
  }
  if (eStyleUnit_Calc == unit && aAvailableDefinite) {
    return aCoord.ResolveCalc(aAvailable);
  }
  return aFallback;
}
nscoord
RZClampFlexCrossSize(const RZFlexItem* aItem, nscoord aCrossSize,
                     PRBool aIsRow, nscoord aCrossAvail, PRBool aCrossDefinite)
{
  const nsStylePosition* cpos = aItem->frame->GetStylePosition();
  const nsStyleCoord& minCrossProp = aIsRow ? cpos->mMinHeight : cpos->mMinWidth;
  const nsStyleCoord& maxCrossProp = aIsRow ? cpos->mMaxHeight : cpos->mMaxWidth;
  nscoord minCross = RZResolveFlexCoord(minCrossProp, aCrossAvail, aCrossDefinite, 0);
  nscoord maxCross = RZResolveFlexCoord(maxCrossProp, aCrossAvail, aCrossDefinite, NS_MAXSIZE);
  if (minCrossProp.GetUnit() != eStyleUnit_Null &&
      minCrossProp.GetUnit() != eStyleUnit_Auto &&
      cpos->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
    minCross += aItem->crossBP;
  }
  if (maxCrossProp.GetUnit() != eStyleUnit_Null &&
      maxCross < NS_MAXSIZE &&
      cpos->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
    maxCross += aItem->crossBP;
  }
  if (maxCross < minCross) maxCross = minCross;
  if (aCrossSize < minCross) aCrossSize = minCross;
  if (aCrossSize > maxCross) aCrossSize = maxCross;
  if (aCrossSize < aItem->crossBP) aCrossSize = aItem->crossBP;
  return aCrossSize;
}
void
RZApplyBlockifiedInlineSize(nsIFrame* aChild, nsHTMLReflowState& aRS,
                            nscoord aAvailW, PRBool aWidthDefinite,
                            nscoord aAvailH, PRBool aHeightDefinite, PRBool aSkipWidth)
{
  if (aChild->GetStyleDisplay()->mDisplay != NS_STYLE_DISPLAY_INLINE ||
      (aChild->GetStateBits() & NS_FRAME_REPLACED_ELEMENT)) {
    return;
  }
  const nsStylePosition* cpos = aChild->GetStylePosition();
  if (!aSkipWidth) {
    nscoord expW = RZResolveFlexCoord(cpos->mWidth, aAvailW, aWidthDefinite, NS_UNCONSTRAINEDSIZE);
    if (expW != NS_UNCONSTRAINEDSIZE) {
      if (cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) {
        expW -= aRS.mComputedBorderPadding.LeftRight();
        if (expW < 0) expW = 0;
      }
      aRS.mComputedWidth = expW;
    }
  }
  nscoord expH = RZResolveFlexCoord(cpos->mHeight, aAvailH, aHeightDefinite, NS_UNCONSTRAINEDSIZE);
  if (expH != NS_UNCONSTRAINEDSIZE) {
    if (cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) {
      expH -= aRS.mComputedBorderPadding.TopBottom();
      if (expH < 0) expH = 0;
    }
    aRS.mComputedHeight = expH;
  }
}
void
RZSortFlexItemsByOrder(nsVoidArray& aItems)
{
  PRInt32 nItems = aItems.Count();
  PRInt32 i, j;
  for (i = 1; i < nItems; ++i) {
    RZFlexItem* key = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(i));
    j = i - 1;
    while (j >= 0) {
      RZFlexItem* cur = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(j));
      if (cur->order <= key->order) break;
      aItems.ReplaceElementAt(cur, j + 1);
      --j;
    }
    aItems.ReplaceElementAt(key, j + 1);
  }
}

void
RZPartitionFlexLines(nsVoidArray& aItems, nsVoidArray& aLines,
                     PRBool aIsWrap, PRBool aMainDefinite,
                     nscoord aMainAvail, nscoord aMainGap)
{
  PRInt32 nItems = aItems.Count();
  if (nItems <= 0) {
    return;
  }
  PRInt32 lineStart = 0;
  nscoord lineSum = 0;
  PRInt32 i;
  for (i = 0; i < nItems; ++i) {
    RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(i));
    nscoord itemMarginMain = it->marginMainStart + it->marginMainEnd;
    nscoord needed = it->hypoMain + itemMarginMain + (i > lineStart ? aMainGap : 0);
    if (aIsWrap && aMainDefinite && i > lineStart &&
        lineSum + needed > aMainAvail) {
      RZFlexLine* ln = new RZFlexLine();
      ln->startIdx = lineStart;
      ln->count = i - lineStart;
      ln->crossSize = 0;
      ln->crossPos = 0;
      ln->maxBaseline = 0;
      aLines.AppendElement(ln);
      lineStart = i;
      lineSum = it->hypoMain + itemMarginMain;
    } else {
      lineSum += needed;
    }
  }
  RZFlexLine* lastLn = new RZFlexLine();
  lastLn->startIdx = lineStart;
  lastLn->count = nItems - lineStart;
  lastLn->crossSize = 0;
  lastLn->crossPos = 0;
  lastLn->maxBaseline = 0;
  aLines.AppendElement(lastLn);
}

void
RZResolveFlexLines(nsFlexContainerFrame* aContainer, nsPresContext* aPresContext,
                   const nsHTMLReflowState& aReflowState, nsVoidArray& aItems,
                   nsVoidArray& aLines, PRBool aIsRow,
                   PRBool aMainDefinite, nscoord aMainAvail,
                   nscoord aMainGap, PRBool aWidthDefinite,
                   nscoord aAvailW, PRBool aHeightDefinite,
                   nscoord aAvailH)
{
  PRInt32 nLines = aLines.Count();
  PRInt32 lIdx, i, iter;
  for (lIdx = 0; lIdx < nLines; ++lIdx) {
    RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(lIdx));
    nscoord gapTotal = aMainGap * (ln->count - 1);
    nscoord hypoSum = 0;
    for (i = 0; i < ln->count; ++i) {
      RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
      it->targetMain = it->hypoMain;
      it->frozen = PR_FALSE;
      hypoSum += it->hypoMain + it->marginMainStart + it->marginMainEnd;
    }

    if (aMainDefinite) {
      nscoord initialFree = aMainAvail - gapTotal - hypoSum;
      PRBool growing = (initialFree > 0);
      for (i = 0; i < ln->count; ++i) {
        RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
        float factor = growing ? it->flexGrow : it->flexShrink;
        if (factor <= 0.0f) {
          it->frozen = PR_TRUE;
        }
      }

      for (iter = 0; iter < ln->count + 1; ++iter) {
        nscoord used = gapTotal;
        float totalFactor = 0.0f;
        PRInt32 unfrozenCount = 0;
        for (i = 0; i < ln->count; ++i) {
          RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
          if (it->frozen) {
            used += it->targetMain + it->marginMainStart + it->marginMainEnd;
          } else {
            used += it->baseMain + it->marginMainStart + it->marginMainEnd;
            totalFactor += growing
              ? it->flexGrow
              : (it->flexShrink * (float)(it->baseMain > 0 ? it->baseMain : 1));
            ++unfrozenCount;
          }
        }
        if (unfrozenCount == 0 || totalFactor <= 0.0f) break;
        nscoord remFree = aMainAvail - used;
        if (growing && remFree < 0) remFree = 0;
        if (!growing && remFree > 0) remFree = 0;
        PRBool anyClamped = PR_FALSE;
        for (i = 0; i < ln->count; ++i) {
          RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
          if (it->frozen) continue;
          float w = growing
            ? it->flexGrow
            : (it->flexShrink * (float)(it->baseMain > 0 ? it->baseMain : 1));
          nscoord proposed = it->baseMain + (nscoord)((float)remFree * (w / totalFactor));
          if (proposed < it->minMain) {
            it->targetMain = it->minMain;
            it->frozen = PR_TRUE;
            anyClamped = PR_TRUE;
          } else if (proposed > it->maxMain) {
            it->targetMain = it->maxMain;
            it->frozen = PR_TRUE;
            anyClamped = PR_TRUE;
          } else {
            it->targetMain = proposed;
          }
        }
        if (!anyClamped) break;
      }
    }

    nscoord lineCross = 0;
    nscoord maxAbove = 0;
    nscoord maxBelow = 0;
    PRBool hasBaseline = PR_FALSE;
    for (i = 0; i < ln->count; ++i) {
      RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
      nscoord prevMain = aIsRow ? it->metrics->width : it->metrics->height;
      if (it->needsReflow || it->targetMain != prevMain) {
        nsSize avail2(aAvailW, aHeightDefinite ? aAvailH : NS_UNCONSTRAINEDSIZE);
        nsHTMLReflowState rs2(aPresContext, aReflowState, it->frame, avail2);
        rs2.reason = (it->needsReflow || (it->frame->GetStateBits() & NS_FRAME_FIRST_REFLOW))
                       ? eReflowReason_Initial : eReflowReason_Resize;
        RZApplyBlockifiedInlineSize(it->frame, rs2, aAvailW, aWidthDefinite,
                                    aAvailH, aHeightDefinite, PR_FALSE);
        if (aIsRow) {
          if (it->frame->GetStyleDisplay()->mDisplay != NS_STYLE_DISPLAY_INLINE ||
              (it->frame->GetStateBits() & NS_FRAME_REPLACED_ELEMENT) ||
              it->targetMain != it->baseMain) {
            nscoord contentW = it->targetMain - it->mainBP;
            if (contentW < 0) contentW = 0;
            rs2.mComputedWidth = contentW;
          }
          rs2.availableWidth = it->targetMain;
        } else {
          nscoord contentH = it->targetMain - it->mainBP;
          if (contentH < 0) contentH = 0;
          rs2.mComputedHeight = contentH;
          rs2.availableHeight = it->targetMain;
          if (it->crossAuto && it->hasFitContentCross) {
            nscoord cw = it->crossSize - it->crossBP;
            if (cw < 0) cw = 0;
            rs2.mComputedWidth = cw;
            rs2.availableWidth = it->crossSize;
          }
        }
        it->frame->AddStateBits(NS_FRAME_IS_DIRTY);
        nsReflowStatus st = NS_FRAME_COMPLETE;
        {
          nsAutoSpaceManager itemSM(rs2);
          itemSM.CreateSpaceManagerFor(aPresContext, it->frame);
          aContainer->ReflowChild(it->frame, aPresContext, *it->metrics, rs2, 0, 0, 0, st);
          nsContainerFrame::FinishReflowChild(it->frame, aPresContext, &rs2, *it->metrics,
                                              0, 0, NS_FRAME_NO_MOVE_FRAME);
        }
        it->needsReflow = PR_FALSE;
      }
      it->crossSize = aIsRow ? it->metrics->height : it->metrics->width;
      it->isBaselineAligned = aIsRow &&
        (it->alignSelf == NS_STYLE_ALIGN_SELF_BASELINE) &&
        !it->marginCrossStartAuto && !it->marginCrossEndAuto;
      if (it->isBaselineAligned) {
        nscoord bl = it->metrics->ascent;
        if (bl == NS_INTRINSICSIZE || bl <= 0) {
          bl = it->crossSize;
        }
        it->baseline = bl;
        nscoord above = it->marginCrossStart + bl;
        nscoord below = it->crossSize - bl + it->marginCrossEnd;
        if (above > maxAbove) maxAbove = above;
        if (below > maxBelow) maxBelow = below;
        hasBaseline = PR_TRUE;
      } else {
        nscoord itemCrossOuter = it->crossSize + it->marginCrossStart + it->marginCrossEnd;
        if (itemCrossOuter > lineCross) {
          lineCross = itemCrossOuter;
        }
      }
    }
    if (hasBaseline) {
      nscoord baselineSpan = maxAbove + maxBelow;
      if (baselineSpan > lineCross) {
        lineCross = baselineSpan;
      }
      ln->maxBaseline = maxAbove;
    } else {
      ln->maxBaseline = 0;
    }
    ln->crossSize = lineCross;
  }
}

void
RZAlignFlexLinesAndItems(nsFlexContainerFrame* aContainer, nsPresContext* aPresContext,
                         const nsHTMLReflowState& aReflowState, nsVoidArray& aItems,
                         nsVoidArray& aLines, PRBool aIsRow,
                         PRBool aIsReverse, PRBool aIsWrap,
                         PRBool aIsWrapReverse, PRBool aMainDefinite,
                         nscoord aMainAvail, nscoord aMainGap,
                         PRBool aCrossDefinite, nscoord aCrossAvail,
                         nscoord aCrossGap, PRBool aWidthDefinite,
                         nscoord aAvailW, PRBool aHeightDefinite,
                         nscoord aAvailH, nscoord aBpLeft,
                         nscoord aBpTop, nscoord& aMaxLineMain,
                         nscoord& aTotalLineCross)
{
  nsStyleContext* sc = aContainer->GetStyleContext();
  PRBool isScrolledContent = (sc->GetPseudoType() == nsCSSAnonBoxes::scrolledContent);
  if (isScrolledContent && sc->GetParent()) {
    sc = sc->GetParent();
  }
  const nsHTMLReflowState& constraintRS =
    (isScrolledContent && aReflowState.parentReflowState)
      ? *aReflowState.parentReflowState : aReflowState;
  const nsStylePosition* pos = sc->GetStylePosition();
  PRBool isRTL = (aContainer->GetStyleVisibility()->mDirection == NS_STYLE_DIRECTION_RTL);
  PRBool mainReverse = (aIsRow && isRTL) ? !aIsReverse : aIsReverse;
  PRInt32 nLines = aLines.Count();
  PRInt32 lIdx, i;
  if (isRTL) {
    PRInt32 nItems = aItems.Count();
    for (i = 0; i < nItems; ++i) {
      RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(i));
      if (aIsRow) {
        nscoord tmpM = it->marginMainStart;
        it->marginMainStart = it->marginMainEnd;
        it->marginMainEnd = tmpM;
        PRBool tmpA = it->marginMainStartAuto;
        it->marginMainStartAuto = it->marginMainEndAuto;
        it->marginMainEndAuto = tmpA;
      } else {
        nscoord tmpM = it->marginCrossStart;
        it->marginCrossStart = it->marginCrossEnd;
        it->marginCrossEnd = tmpM;
        PRBool tmpA = it->marginCrossStartAuto;
        it->marginCrossStartAuto = it->marginCrossEndAuto;
        it->marginCrossEndAuto = tmpA;
      }
    }
  }
  nscoord containerMinCross = aIsRow ? constraintRS.mComputedMinHeight
                                     : constraintRS.mComputedMinWidth;
  nscoord containerMaxCross = aIsRow ? constraintRS.mComputedMaxHeight
                                     : constraintRS.mComputedMaxWidth;
  if (containerMinCross < 0) containerMinCross = 0;
  aTotalLineCross = aCrossGap * (nLines > 0 ? nLines - 1 : 0);
  for (lIdx = 0; lIdx < nLines; ++lIdx) {
    RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(lIdx));
    aTotalLineCross += ln->crossSize;
  }
  if (!aIsWrap && nLines == 1) {
    RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(0));
    if (aCrossDefinite) {
      ln->crossSize = aCrossAvail;
      aTotalLineCross = aCrossAvail;
    } else {
      if (ln->crossSize < containerMinCross) {
        ln->crossSize = containerMinCross;
      }
      if (containerMaxCross != NS_UNCONSTRAINEDSIZE &&
          ln->crossSize > containerMaxCross) {
        ln->crossSize = containerMaxCross;
      }
      aTotalLineCross = ln->crossSize;
    }
  }

  nscoord crossTarget = aCrossDefinite ? aCrossAvail : aTotalLineCross;
  if (crossTarget < containerMinCross) crossTarget = containerMinCross;
  if (containerMaxCross != NS_UNCONSTRAINEDSIZE &&
      crossTarget > containerMaxCross) {
    crossTarget = containerMaxCross;
  }
  nscoord crossFree = crossTarget - aTotalLineCross;
  nscoord crossCursor = 0;
  nscoord crossExtraGap = 0;
  if (aIsWrap && nLines >= 1 && crossFree != 0) {
    if (crossFree > 0) {
      switch (pos->FlexGrid()->mAlignContent) {
        case NS_STYLE_ALIGN_CONTENT_FLEX_END: crossCursor = crossFree; break;
        case NS_STYLE_ALIGN_CONTENT_CENTER:   crossCursor = crossFree / 2; break;
        case NS_STYLE_ALIGN_CONTENT_SPACE_BETWEEN:
          if (nLines > 1) crossExtraGap = crossFree / (nLines - 1);
          break;
        case NS_STYLE_ALIGN_CONTENT_SPACE_AROUND:
          crossExtraGap = crossFree / nLines; crossCursor = crossExtraGap / 2;
          break;
        case NS_STYLE_ALIGN_CONTENT_SPACE_EVENLY:
          crossExtraGap = crossFree / (nLines + 1); crossCursor = crossExtraGap;
          break;
        case NS_STYLE_ALIGN_CONTENT_STRETCH: {
          nscoord perLine = crossFree / nLines;
          nscoord remainder = crossFree - perLine * nLines;
          for (lIdx = 0; lIdx < nLines; ++lIdx) {
            RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(lIdx));
            ln->crossSize += perLine + (lIdx < remainder ? 1 : 0);
          }
          break;
        }
        default: break;
      }
    } else {
      switch (pos->FlexGrid()->mAlignContent) {
        case NS_STYLE_ALIGN_CONTENT_FLEX_END: crossCursor = crossFree; break;
        case NS_STYLE_ALIGN_CONTENT_CENTER:
        case NS_STYLE_ALIGN_CONTENT_SPACE_AROUND:
        case NS_STYLE_ALIGN_CONTENT_SPACE_EVENLY: crossCursor = crossFree / 2; break;
        default: break;
      }
    }
  }

  for (lIdx = 0; lIdx < nLines; ++lIdx) {
    PRInt32 orderIdx = aIsWrapReverse ? (nLines - 1 - lIdx) : lIdx;
    RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(orderIdx));
    ln->crossPos = (!aIsRow && isRTL)
      ? (crossTarget - crossCursor - ln->crossSize)
      : crossCursor;
    crossCursor += ln->crossSize + aCrossGap + crossExtraGap;
  }

  nscoord containerMinMain = aIsRow ? constraintRS.mComputedMinWidth
                                    : constraintRS.mComputedMinHeight;
  nscoord containerMaxMain = aIsRow ? constraintRS.mComputedMaxWidth
                                    : constraintRS.mComputedMaxHeight;
  if (containerMinMain < 0) containerMinMain = 0;

  aMaxLineMain = 0;
  for (lIdx = 0; lIdx < nLines; ++lIdx) {
    RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(lIdx));
    nscoord lineMainScan = aMainGap * (ln->count - 1);
    for (i = 0; i < ln->count; ++i) {
      RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
      lineMainScan += it->targetMain + it->marginMainStart + it->marginMainEnd;
    }
    if (lineMainScan > aMaxLineMain) aMaxLineMain = lineMainScan;
  }

  nscoord resolvedContainerMain = aMainDefinite ? aMainAvail : aMaxLineMain;
  if (!aMainDefinite) {
    if (resolvedContainerMain < containerMinMain) {
      resolvedContainerMain = containerMinMain;
    }
    if (containerMaxMain != NS_UNCONSTRAINEDSIZE &&
        resolvedContainerMain > containerMaxMain) {
      resolvedContainerMain = containerMaxMain;
    }
  }

  for (lIdx = 0; lIdx < nLines; ++lIdx) {
    RZFlexLine* ln = NS_STATIC_CAST(RZFlexLine*, aLines.ElementAt(lIdx));
    nscoord lineMainUsed = aMainGap * (ln->count - 1);
    PRInt32 autoMainCount = 0;
    for (i = 0; i < ln->count; ++i) {
      RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
      lineMainUsed += it->targetMain + it->marginMainStart + it->marginMainEnd;
      if (it->marginMainStartAuto) ++autoMainCount;
      if (it->marginMainEndAuto) ++autoMainCount;
    }
    nscoord containerMain = resolvedContainerMain;
    nscoord mainFree = containerMain - lineMainUsed;
    if (autoMainCount > 0 && mainFree > 0) {
      nscoord perAuto = mainFree / autoMainCount;
      for (i = 0; i < ln->count; ++i) {
        RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
        if (it->marginMainStartAuto) it->marginMainStart += perAuto;
        if (it->marginMainEndAuto) it->marginMainEnd += perAuto;
      }
      mainFree = 0;
    }
    if (mainFree < 0) mainFree = 0;
    nscoord mainStart = 0;
    nscoord mainExtraGap = 0;
    switch (pos->FlexGrid()->mJustifyContent) {
      case NS_STYLE_JUSTIFY_CONTENT_FLEX_END:
      case NS_STYLE_JUSTIFY_CONTENT_END:           mainStart = mainFree; break;
      case NS_STYLE_JUSTIFY_CONTENT_CENTER:        mainStart = mainFree / 2; break;
      case NS_STYLE_JUSTIFY_CONTENT_SPACE_BETWEEN:
        if (ln->count > 1) mainExtraGap = mainFree / (ln->count - 1);
        break;
      case NS_STYLE_JUSTIFY_CONTENT_SPACE_AROUND:
        mainExtraGap = mainFree / ln->count; mainStart = mainExtraGap / 2;
        break;
      case NS_STYLE_JUSTIFY_CONTENT_SPACE_EVENLY:
        mainExtraGap = mainFree / (ln->count + 1); mainStart = mainExtraGap;
        break;
      default: break;
    }

    nscoord mainCursor = mainStart;
    for (i = 0; i < ln->count; ++i) {
      RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, aItems.ElementAt(ln->startIdx + i));
      nscoord itemCross = it->crossSize;
      nscoord crossOffset = it->marginCrossStart;
      nsSize avail3(aAvailW, aHeightDefinite ? aAvailH : NS_UNCONSTRAINEDSIZE);
      nsHTMLReflowState rs3(aPresContext, aReflowState, it->frame, avail3);
      rs3.reason = (it->frame->GetStateBits() & NS_FRAME_FIRST_REFLOW)
                     ? eReflowReason_Initial : eReflowReason_Resize;
      RZApplyBlockifiedInlineSize(it->frame, rs3, aAvailW, aWidthDefinite,
                                  aAvailH, aHeightDefinite, PR_FALSE);
      if (aIsRow) {
        nscoord cw = it->targetMain - it->mainBP;
        if (cw < 0) cw = 0;
        rs3.mComputedWidth = cw;
        rs3.availableWidth = it->targetMain;
      } else {
        nscoord ch = it->targetMain - it->mainBP;
        if (ch < 0) ch = 0;
        rs3.mComputedHeight = ch;
        rs3.availableHeight = it->targetMain;
      }
      PRBool willStretch = (it->alignSelf == NS_STYLE_ALIGN_SELF_STRETCH &&
                            it->crossAuto &&
                            !it->marginCrossStartAuto && !it->marginCrossEndAuto);
      if (willStretch) {
        itemCross = ln->crossSize - it->marginCrossStart - it->marginCrossEnd;
        itemCross = RZClampFlexCrossSize(it, itemCross, aIsRow, aCrossAvail, aCrossDefinite);
        if (aIsRow) {
          nscoord ch = itemCross - it->crossBP;
          if (ch < 0) ch = 0;
          rs3.mComputedHeight = ch;
        } else {
          nscoord cw = itemCross - it->crossBP;
          if (cw < 0) cw = 0;
          rs3.mComputedWidth = cw;
          rs3.availableWidth = itemCross;
        }
      } else {
        if (!aIsRow && it->crossAuto && it->hasFitContentCross) {
          nscoord lineAvail = ln->crossSize - it->marginCrossStart - it->marginCrossEnd;
          if (lineAvail < 0) lineAvail = 0;
          nscoord fitW = it->maxCrossContent;
          if (fitW > lineAvail) {
            fitW = PR_MAX(it->minCrossContent, lineAvail);
          }
          itemCross = RZClampFlexCrossSize(it, fitW, PR_FALSE, aCrossAvail, aCrossDefinite);
          nscoord cw = itemCross - it->crossBP;
          if (cw < 0) cw = 0;
          rs3.mComputedWidth = cw;
          rs3.availableWidth = itemCross;
        }
        nscoord itemCrossFree = ln->crossSize - (itemCross + it->marginCrossStart + it->marginCrossEnd);
        crossOffset = it->marginCrossStart;
        if (it->marginCrossStartAuto || it->marginCrossEndAuto) {
          if (itemCrossFree > 0) {
            if (it->marginCrossStartAuto && it->marginCrossEndAuto) {
              crossOffset += itemCrossFree / 2;
            } else if (it->marginCrossStartAuto) {
              crossOffset += itemCrossFree;
            }
          }
        } else if (it->isBaselineAligned) {
          crossOffset = ln->maxBaseline - it->baseline;
        } else if (it->alignSelf == NS_STYLE_ALIGN_SELF_CENTER) {
          crossOffset += itemCrossFree / 2;
        } else if (it->alignSelf == NS_STYLE_ALIGN_SELF_FLEX_END ||
                   it->alignSelf == NS_STYLE_ALIGN_SELF_END) {
          crossOffset += itemCrossFree;
        }
      }

      nscoord itemMainPos;
      if (mainReverse) {
        itemMainPos = containerMain - mainCursor - it->marginMainStart - it->targetMain;
      } else {
        itemMainPos = mainCursor + it->marginMainStart;
      }
      nscoord itemCrossPos = (!aIsRow && isRTL)
        ? (ln->crossPos + ln->crossSize - crossOffset - itemCross)
        : (ln->crossPos + crossOffset);
      nscoord x = aBpLeft + (aIsRow ? itemMainPos : itemCrossPos);
      nscoord y = aBpTop  + (aIsRow ? itemCrossPos : itemMainPos);
      nscoord curMain = aIsRow ? it->metrics->width : it->metrics->height;
      nscoord curCross = aIsRow ? it->metrics->height : it->metrics->width;
      PRBool needResize = it->needsReflow || (it->targetMain != curMain) ||
        (itemCross != curCross);
      if (needResize) {
        it->frame->AddStateBits(NS_FRAME_IS_DIRTY);
        nsReflowStatus st = NS_FRAME_COMPLETE;
        {
          nsAutoSpaceManager itemSM(rs3);
          itemSM.CreateSpaceManagerFor(aPresContext, it->frame);
          aContainer->ReflowChild(it->frame, aPresContext, *it->metrics, rs3, x, y, 0, st);
          nsContainerFrame::FinishReflowChild(it->frame, aPresContext, &rs3, *it->metrics, x, y, 0);
        }
      } else {
        it->frame->SetPosition(nsPoint(x, y));
        nsContainerFrame::PositionFrameView(it->frame);
        nsContainerFrame::PositionChildViews(it->frame);
      }

      mainCursor += it->marginMainStart + it->targetMain + it->marginMainEnd + aMainGap + mainExtraGap;
    }
  }
}
