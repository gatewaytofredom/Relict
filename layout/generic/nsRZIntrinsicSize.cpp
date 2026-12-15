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

/* RetroZilla (card 195): Opt-in frame-keyed intrinsic size side-table,
   aspect-ratio transfer helper, and logical child iterator. */

#include "nsRZIntrinsicSize.h"
#include "nsIFrame.h"
#include "nsPresContext.h"
#include "nsHTMLReflowState.h"
#include "nsHTMLReflowMetrics.h"
#include "nsContainerFrame.h"
#include "nsIImageFrame.h"
#include "nsITextContent.h"
#include "nsLayoutAtoms.h"
#include "nsStyleStruct.h"
#include "nsStyleContext.h"
#include "nsCSSAnonBoxes.h"
#include "nsStyleConsts.h"
#include "nsCSSValue.h"
#include "nsSpaceManager.h"
#include "pldhash.h"

struct RZIntrinsicEntry : public PLDHashEntryHdr
{
  nsIFrame*        key;
  RZIntrinsicSizes sizes;
};

enum { kMaxProbingDepth = 64 };
static nsIFrame* sProbingFrames[kMaxProbingDepth];
static PRInt32 sProbingDepth = 0;

struct RZAutoProbeGuard
{
  PRBool mPushed;
  RZAutoProbeGuard(nsIFrame* aFrame) : mPushed(PR_FALSE) {
    if (sProbingDepth < kMaxProbingDepth) {
      sProbingFrames[sProbingDepth++] = aFrame;
      mPushed = PR_TRUE;
    }
  }
  ~RZAutoProbeGuard() {
    if (mPushed && sProbingDepth > 0) {
      sProbingFrames[--sProbingDepth] = nsnull;
    }
  }
};

PRBool
RZ_IsProbingIntrinsicISizes(nsIFrame* aFrame)
{
  if (sProbingDepth >= kMaxProbingDepth) {
    return PR_TRUE;
  }
  PRInt32 i;
  for (i = 0; i < sProbingDepth; ++i) {
    if (sProbingFrames[i] == aFrame) {
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool
RZ_IsIntrinsicSizeCoord(const nsStyleCoord& aCoord)
{
  nsStyleUnit unit = aCoord.GetUnit();
  if (unit == eStyleUnit_FitContentCoord ||
      unit == eStyleUnit_FitContentPercent) {
    return PR_TRUE;
  }
  if (unit == eStyleUnit_Enumerated) {
    PRInt32 val = aCoord.GetIntValue();
    return (val == NS_STYLE_SIZE_MIN_CONTENT ||
            val == NS_STYLE_SIZE_MAX_CONTENT ||
            val == NS_STYLE_SIZE_FIT_CONTENT);
  }
  return PR_FALSE;
}

static const void* PR_CALLBACK
RZIntrinsicGetKey(PLDHashTable* aTable, PLDHashEntryHdr* aEntry)
{
  const RZIntrinsicEntry* e = NS_STATIC_CAST(const RZIntrinsicEntry*, aEntry);
  return e->key;
}

static PLDHashNumber PR_CALLBACK
RZIntrinsicHashKey(PLDHashTable* aTable, const void* aKey)
{
  return NS_PTR_TO_INT32(aKey) >> 2;
}

static PRBool PR_CALLBACK
RZIntrinsicMatchEntry(PLDHashTable* aTable,
                      const PLDHashEntryHdr* aEntry,
                      const void* aKey)
{
  const RZIntrinsicEntry* e = NS_STATIC_CAST(const RZIntrinsicEntry*, aEntry);
  return e->key == aKey;
}

static void PR_CALLBACK
RZIntrinsicClearEntry(PLDHashTable* aTable, PLDHashEntryHdr* aEntry)
{
  RZIntrinsicEntry* e = NS_STATIC_CAST(RZIntrinsicEntry*, aEntry);
  e->key = nsnull;
}

static PRBool PR_CALLBACK
RZIntrinsicInitEntry(PLDHashTable* aTable,
                     PLDHashEntryHdr* aEntry,
                     const void* aKey)
{
  RZIntrinsicEntry* e = NS_STATIC_CAST(RZIntrinsicEntry*, aEntry);
  e->key = NS_CONST_CAST(nsIFrame*, NS_STATIC_CAST(const nsIFrame*, aKey));
  e->sizes.minISize = 0;
  e->sizes.prefISize = 0;
  e->sizes.aspectRatioNum = 0;
  e->sizes.aspectRatioDen = 0;
  e->sizes.generation = 0;
  return PR_TRUE;
}

static PLDHashTableOps sIntrinsicTableOps = {
  PL_DHashAllocTable,
  PL_DHashFreeTable,
  RZIntrinsicGetKey,
  RZIntrinsicHashKey,
  RZIntrinsicMatchEntry,
  PL_DHashMoveEntryStub,
  RZIntrinsicClearEntry,
  PL_DHashFinalizeStub,
  RZIntrinsicInitEntry
};

static PLDHashTable*
RZEnsureIntrinsicTable(nsPresContext* aPresContext)
{
  PLDHashTable* table = aPresContext->GetIntrinsicSizeTable();
  if (!table) {
    table = PL_NewDHashTable(&sIntrinsicTableOps, nsnull,
                             sizeof(RZIntrinsicEntry), 16);
    if (!table) {
      return nsnull;
    }
    aPresContext->SetIntrinsicSizeTable(table);
  }
  return table;
}

/* -------------------------------------------------------------------------
 * RZLogicalChildIterator
 * ------------------------------------------------------------------------- */

RZLogicalChildIterator::RZLogicalChildIterator(nsIFrame* aContainer,
                                               PRBool aSkipPlaceholders,
                                               const nsPoint& aPlaceholderPos)
  : mSkipPlaceholders(aSkipPlaceholders),
    mPlaceholderPos(aPlaceholderPos)
{
  if (aContainer) {
    nsIFrame* first = aContainer->GetFirstChild(nsnull);
    if (first) {
      mStack.AppendElement(first);
    }
  }
}

nsIFrame*
RZLogicalChildIterator::Next()
{
  while (mStack.Count() > 0) {
    PRInt32 top = mStack.Count() - 1;
    nsIFrame* cur = NS_STATIC_CAST(nsIFrame*, mStack.ElementAt(top));
    mStack.RemoveElementAt(top);

    nsIFrame* sib = cur->GetNextSibling();
    if (sib) {
      mStack.AppendElement(sib);
    }

    if (cur->GetStyleDisplay()->mDisplay == NS_STYLE_DISPLAY_CONTENTS) {
      nsIFrame* inner = cur->GetFirstChild(nsnull);
      if (inner) {
        mStack.AppendElement(inner);
      }
      continue;
    }

    if (mSkipPlaceholders && cur->GetType() == nsLayoutAtoms::placeholderFrame) {
      cur->SetRect(nsRect(mPlaceholderPos.x, mPlaceholderPos.y, 0, 0));
      continue;
    }

    if (cur->GetType() == nsLayoutAtoms::textFrame) {
      nsCOMPtr<nsITextContent> textContent(do_QueryInterface(cur->GetContent()));
      if (textContent && textContent->IsOnlyWhitespace()) {
        continue;
      }
    }

    return cur;
  }
  return nsnull;
}

/* -------------------------------------------------------------------------
 * Aspect-ratio extraction and CSS Sizing Level 4 transfer
 * ------------------------------------------------------------------------- */

PRBool
RZ_ExtractAspectRatio(nsIFrame* aFrame, nscoord& aRatioNum, nscoord& aRatioDen)
{
  aRatioNum = 0;
  aRatioDen = 0;
  if (!aFrame) {
    return PR_FALSE;
  }
  const nsStylePosition* pos = aFrame->GetStylePosition();
  if (eCSSUnit_Array == pos->mAspectRatio.GetUnit()) {
    nsCSSValue::Array* ar = pos->mAspectRatio.GetArrayValue();
    if (ar && ar->Count() >= 1 && eCSSUnit_Number == ar->Item(0).GetUnit()) {
      float num = ar->Item(0).GetFloatValue();
      float den = 1.0f;
      if (ar->Count() >= 2 && eCSSUnit_Number == ar->Item(1).GetUnit()) {
        den = ar->Item(1).GetFloatValue();
      }
      if (num > 0.0f && den > 0.0f) {
        aRatioNum = NSToCoordRound(num * 1000.0f);
        aRatioDen = NSToCoordRound(den * 1000.0f);
        if (aRatioNum > 0 && aRatioDen > 0) {
          return PR_TRUE;
        }
      }
    }
  }
  return PR_FALSE;
}

void
RZ_ApplyAspectRatio(nscoord  aRatioNum,
                    nscoord  aRatioDen,
                    nscoord  aMinBlock,
                    nscoord  aMaxBlock,
                    nscoord& aMinInline,
                    nscoord& aMaxInline)
{
  if (aRatioNum <= 0 || aRatioDen <= 0) {
    return;
  }
  float ratio = (float)aRatioNum / (float)aRatioDen;
  if (aMinBlock > 0) {
    nscoord transferredMin = NSToCoordRound((float)aMinBlock * ratio);
    if (transferredMin > aMinInline) {
      aMinInline = transferredMin;
    }
  }
  if (aMaxBlock >= 0 && aMaxBlock != NS_UNCONSTRAINEDSIZE && aMaxBlock < NS_MAXSIZE) {
    nscoord transferredMax = NSToCoordRound((float)aMaxBlock * ratio);
    if (aMaxInline == NS_UNCONSTRAINEDSIZE || aMaxInline == NS_MAXSIZE ||
        transferredMax < aMaxInline) {
      aMaxInline = transferredMax;
    }
  }
  if (aMaxInline != NS_UNCONSTRAINEDSIZE && aMaxInline < NS_MAXSIZE &&
      aMaxInline < aMinInline) {
    aMaxInline = aMinInline;
  }
}

/* -------------------------------------------------------------------------
 * Cache store / remove / invalidate
 * ------------------------------------------------------------------------- */

static const PRUint32 kMaxIntrinsicCacheEntries = 8192;

void
RZ_StoreIntrinsicISizes(nsPresContext*          aPresContext,
                        nsIFrame*               aFrame,
                        const RZIntrinsicSizes& aSizes)
{
  if (!aPresContext || !aFrame) {
    return;
  }
  PLDHashTable* table = RZEnsureIntrinsicTable(aPresContext);
  if (!table) {
    return;
  }
  if (!(aFrame->GetStateBits() & NS_FRAME_HAS_INTRINSIC_CACHE) &&
      table->entryCount >= kMaxIntrinsicCacheEntries) {
    return;
  }
  RZIntrinsicEntry* entry = NS_STATIC_CAST(RZIntrinsicEntry*,
    PL_DHashTableOperate(table, aFrame, PL_DHASH_ADD));
  if (!entry) {
    return;
  }
  entry->sizes = aSizes;
  entry->sizes.generation = aPresContext->GetIntrinsicCacheGeneration();
  aFrame->AddStateBits(NS_FRAME_HAS_INTRINSIC_CACHE);
}

void
RZ_RemoveIntrinsicISizes(nsPresContext* aPresContext, nsIFrame* aFrame)
{
  if (!aPresContext || !aFrame) {
    return;
  }
  PLDHashTable* table = aPresContext->GetIntrinsicSizeTable();
  if (table) {
    PL_DHashTableOperate(table, aFrame, PL_DHASH_REMOVE);
  }
}

void
RZ_InvalidateIntrinsicISizes(nsPresContext* aPresContext, nsIFrame* aFrame)
{
  if (!aPresContext || !aFrame) {
    return;
  }
  if (aFrame->GetStateBits() & NS_FRAME_HAS_INTRINSIC_CACHE) {
    RZ_RemoveIntrinsicISizes(aPresContext, aFrame);
    aFrame->RemoveStateBits(NS_FRAME_HAS_INTRINSIC_CACHE);
  }
}

/* -------------------------------------------------------------------------
 * Fast paths and fallback intrinsic measurement
 * ------------------------------------------------------------------------- */

static nscoord
RZResolveFixedCoord(const nsStyleCoord& aCoord,
                    nscoord aBoxExtra,
                    PRUint8 aBoxSizing,
                    nscoord aFallback)
{
  if (aCoord.GetUnit() == eStyleUnit_Coord) {
    nscoord val = aCoord.GetCoordValue();
    if (aBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
      val += aBoxExtra;
    }
    return val;
  }
  return aFallback;
}

static nscoord
RZFixedMarginLR(nsIFrame* aFrame)
{
  const nsStyleMargin* marg = aFrame->GetStyleMargin();
  nsStyleCoord mcL, mcR;
  nscoord sum = 0;
  const nsStyleCoord& left = marg->mMargin.GetLeft(mcL);
  const nsStyleCoord& right = marg->mMargin.GetRight(mcR);
  if (left.GetUnit() == eStyleUnit_Coord) {
    sum += left.GetCoordValue();
  }
  if (right.GetUnit() == eStyleUnit_Coord) {
    sum += right.GetCoordValue();
  }
  return sum;
}

static const nsStylePosition*
RZFlexGridStylePosition(nsIFrame* aFrame)
{
  nsStyleContext* sc = aFrame->GetStyleContext();
  if (sc && sc->GetPseudoType() == nsCSSAnonBoxes::scrolledContent &&
      sc->GetParent()) {
    sc = sc->GetParent();
  }
  return sc ? sc->GetStylePosition() : aFrame->GetStylePosition();
}

static RZIntrinsicSizes
RZComputeFlexIntrinsicISizes(nsPresContext*           aPresContext,
                             nsIFrame*                aFrame,
                             const nsHTMLReflowState& aParentReflowState,
                             PRBool                   aForceRefresh)
{
  RZIntrinsicSizes out;
  out.minISize = 0;
  out.prefISize = 0;
  RZ_ExtractAspectRatio(aFrame, out.aspectRatioNum, out.aspectRatioDen);
  out.generation = aPresContext->GetIntrinsicCacheGeneration();

  const nsStylePosition* pos = RZFlexGridStylePosition(aFrame);
  const nsRZFlexGridData* posFG = pos->FlexGrid();
  PRUint8 dir = posFG->mFlexDirection;
  PRBool isRow = (dir == NS_STYLE_FLEX_DIRECTION_ROW ||
                  dir == NS_STYLE_FLEX_DIRECTION_ROW_REVERSE);
  PRBool isWrap = (posFG->mFlexWrap == NS_STYLE_FLEX_WRAP_WRAP ||
                   posFG->mFlexWrap == NS_STYLE_FLEX_WRAP_WRAP_REVERSE);

  nscoord colGap = 0;
  const nsCSSValue& colGapVal =
    (posFG->mColumnGap.GetUnit() != eCSSUnit_Null) ? posFG->mColumnGap : posFG->mGap;
  colGap = RZFlexResolveGap(aPresContext, colGapVal, 0, PR_FALSE);
  if (colGap < 0) colGap = 0;

  nsHTMLReflowState containerRS(aPresContext, aParentReflowState, aFrame,
                                nsSize(NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE));
  containerRS.mComputedWidth = NS_UNCONSTRAINEDSIZE;
  nscoord containerBP = containerRS.mComputedBorderPadding.LeftRight();

  nscoord sumMin = 0, sumPref = 0;
  nscoord maxMin = 0, maxPref = 0;
  PRInt32 nChildren = 0;

  RZLogicalChildIterator iter(aFrame, PR_TRUE, nsPoint(0, 0));
  nsIFrame* child;
  while ((child = iter.Next()) != nsnull) {
    RZIntrinsicSizes csz = RZ_GetIntrinsicISizes(aPresContext, child, containerRS, aForceRefresh);
    const nsStylePosition* cpos = child->GetStylePosition();
    nscoord childMarginLR = RZFixedMarginLR(child);

    nscoord childBP = 0;
    {
      RZAutoProbeGuard childGuard(child);
      nsHTMLReflowState crs(aPresContext, containerRS, child,
                            nsSize(NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE));
      childBP = crs.mComputedBorderPadding.LeftRight();
    }

    nscoord cMin = csz.minISize;
    nscoord cPref = csz.prefISize;

    const nsStyleCoord& basis = cpos->FlexGrid()->mFlexBasis;
    const nsStyleCoord& wProp = cpos->mWidth;
    if (isRow && RZ_IsIntrinsicSizeCoord(basis)) {
      cPref = RZ_ResolveIntrinsicSize(aPresContext, child, containerRS, basis,
                                      NS_UNCONSTRAINEDSIZE, childBP, &csz);
    } else if (isRow && basis.GetUnit() == eStyleUnit_Coord) {
      cPref = RZResolveFixedCoord(basis, childBP, cpos->mBoxSizing, cPref);
    } else if (RZ_IsIntrinsicSizeCoord(wProp)) {
      nscoord specW = RZ_ResolveIntrinsicSize(aPresContext, child, containerRS, wProp,
                                              NS_UNCONSTRAINEDSIZE, childBP, &csz);
      cPref = specW;
      if (isRow && child->GetStyleDisplay()->mOverflowX == NS_STYLE_OVERFLOW_VISIBLE) {
        if (specW < cMin) {
          cMin = specW;
        }
      } else {
        cMin = specW;
      }
    } else if (wProp.GetUnit() == eStyleUnit_Coord) {
      nscoord specW = RZResolveFixedCoord(wProp, childBP, cpos->mBoxSizing, cPref);
      cPref = specW;
      if (isRow && child->GetStyleDisplay()->mOverflowX == NS_STYLE_OVERFLOW_VISIBLE) {
        if (specW < cMin) {
          cMin = specW;
        }
      } else {
        cMin = specW;
      }
    }

    if (RZ_IsIntrinsicSizeCoord(cpos->mMinWidth)) {
      nscoord minW = RZ_ResolveIntrinsicSize(aPresContext, child, containerRS, cpos->mMinWidth,
                                             NS_UNCONSTRAINEDSIZE, childBP, &csz);
      if (minW > cMin) cMin = minW;
      if (minW > cPref) cPref = minW;
    } else if (cpos->mMinWidth.GetUnit() == eStyleUnit_Coord) {
      nscoord minW = RZResolveFixedCoord(cpos->mMinWidth, childBP, cpos->mBoxSizing, 0);
      if (minW > cMin) cMin = minW;
      if (minW > cPref) cPref = minW;
    }
    if (RZ_IsIntrinsicSizeCoord(cpos->mMaxWidth)) {
      nscoord maxW = RZ_ResolveIntrinsicSize(aPresContext, child, containerRS, cpos->mMaxWidth,
                                             NS_UNCONSTRAINEDSIZE, childBP, &csz);
      if (cPref > maxW) cPref = maxW;
      if (cMin > maxW) cMin = maxW;
    } else if (cpos->mMaxWidth.GetUnit() == eStyleUnit_Coord) {
      nscoord maxW = RZResolveFixedCoord(cpos->mMaxWidth, childBP, cpos->mBoxSizing, NS_MAXSIZE);
      if (cPref > maxW) cPref = maxW;
      if (cMin > maxW) cMin = maxW;
    }
    if (cPref < cMin) cPref = cMin;

    nscoord minWithM = cMin + childMarginLR;
    nscoord prefWithM = cPref + childMarginLR;
    if (isRow) {
      sumMin += minWithM;
      sumPref += prefWithM;
    }
    if (minWithM > maxMin) maxMin = minWithM;
    if (prefWithM > maxPref) maxPref = prefWithM;
    ++nChildren;
  }

  if (isRow) {
    nscoord totalGaps = (nChildren > 1) ? (nChildren - 1) * colGap : 0;
    nscoord contentPref = sumPref + totalGaps;
    nscoord contentMin = isWrap ? maxMin : (sumMin + totalGaps);
    if (contentPref < 0) contentPref = 0;
    if (contentMin < 0) contentMin = 0;
    out.prefISize = contentPref + containerBP;
    out.minISize = contentMin + containerBP;
  } else {
    out.prefISize = maxPref + containerBP;
    out.minISize = maxMin + containerBP;
  }

  if (pos->mWidth.GetUnit() == eStyleUnit_Coord) {
    nscoord specW = RZResolveFixedCoord(pos->mWidth, containerBP, pos->mBoxSizing, out.prefISize);
    out.prefISize = specW;
    if (aFrame->GetStyleDisplay()->mOverflowX != NS_STYLE_OVERFLOW_VISIBLE) {
      out.minISize = specW;
    } else if (specW < out.minISize) {
      out.minISize = specW;
    }
  }
  if (pos->mMinWidth.GetUnit() == eStyleUnit_Coord) {
    nscoord minW = RZResolveFixedCoord(pos->mMinWidth, containerBP, pos->mBoxSizing, 0);
    if (minW > out.minISize) out.minISize = minW;
    if (minW > out.prefISize) out.prefISize = minW;
  }
  if (pos->mMaxWidth.GetUnit() == eStyleUnit_Coord) {
    nscoord maxW = RZResolveFixedCoord(pos->mMaxWidth, containerBP, pos->mBoxSizing, NS_MAXSIZE);
    if (out.prefISize > maxW) out.prefISize = maxW;
    if (out.minISize > maxW) out.minISize = maxW;
  }
  if (out.prefISize < out.minISize) {
    out.prefISize = out.minISize;
  }
  return out;
}

static PRBool
RZResolveGridIntrinsicLength(nsPresContext* aPresContext,
                             const nsCSSValue& aValue,
                             nscoord& aOut)
{
  nsCSSUnit unit = aValue.GetUnit();
  if (eCSSUnit_Pixel == unit) {
    aOut = NSFloatPixelsToTwips(aValue.GetFloatValue(),
                                aPresContext->ScaledPixelsToTwips());
    return PR_TRUE;
  }
  if (eCSSUnit_Number == unit && aValue.GetFloatValue() == 0.0f) {
    aOut = 0;
    return PR_TRUE;
  }
  if (aValue.IsFixedLengthUnit()) {
    aOut = aValue.GetLengthTwips();
    return PR_TRUE;
  }
  return PR_FALSE;
}

static RZIntrinsicSizes
RZProbeFrameIntrinsicISizes(nsPresContext*           aPresContext,
                            nsIFrame*                aFrame,
                            const nsHTMLReflowState& aParentReflowState);

static RZIntrinsicSizes
RZComputeGridIntrinsicISizes(nsPresContext*           aPresContext,
                             nsIFrame*                aFrame,
                             const nsHTMLReflowState& aParentReflowState,
                             PRBool                   aForceRefresh)
{
  const nsStylePosition* pos = RZFlexGridStylePosition(aFrame);
  const nsRZFlexGridData* posFG = pos->FlexGrid();

  if (posFG->mGridTemplateAreas.GetUnit() != eCSSUnit_Null) {
    return RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
  }

  /* Bail out to full probe if any child has explicit grid placement or span. */
  {
    RZLogicalChildIterator checkIter(aFrame, PR_TRUE, nsPoint(0, 0));
    nsIFrame* checkChild;
    while ((checkChild = checkIter.Next()) != nsnull) {
      const nsRZFlexGridData* cfg = checkChild->GetStylePosition()->FlexGrid();
      if (cfg->mGridColumn.GetUnit() != eCSSUnit_Null ||
          cfg->mGridRow.GetUnit() != eCSSUnit_Null ||
          cfg->mGridColumnStart.GetUnit() != eCSSUnit_Null ||
          cfg->mGridColumnEnd.GetUnit() != eCSSUnit_Null ||
          cfg->mGridRowStart.GetUnit() != eCSSUnit_Null ||
          cfg->mGridRowEnd.GetUnit() != eCSSUnit_Null ||
          cfg->mGridArea.GetUnit() != eCSSUnit_Null) {
        return RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
      }
    }
  }

  /* Parse explicit column tracks if present; bail out on complex/repeat tracks. */
  nsVoidArray trackAuto;
  nsVoidArray trackFixed;
  nsVoidArray trackBoundMin;
  nsVoidArray trackBoundMax;
  nsVoidArray trackIsFr;

  PRBool hasExplicitCols = (posFG->mGridTemplateColumns.GetUnit() == eCSSUnit_Array);
  if (hasExplicitCols) {
    nsCSSValue::Array* arr = posFG->mGridTemplateColumns.GetArrayValue();
    if (!arr || arr->Count() == 0) {
      hasExplicitCols = PR_FALSE;
    } else {
      PRUint32 n = arr->Count();
      PRUint32 i;
      for (i = 0; i < n; ++i) {
        const nsCSSValue& v = arr->Item((PRUint16)i);
        if (eCSSUnit_String == v.GetUnit()) {
          nsAutoString s;
          v.GetStringValue(s);
          if (s.Length() > 8 && Substring(s, 0, 8).EqualsLiteral("rz-line:")) {
            continue;
          }
          if (s.EqualsLiteral("rz-minmax") && i + 2 < n) {
            const nsCSSValue& minV = arr->Item((PRUint16)(i + 1));
            const nsCSSValue& maxV = arr->Item((PRUint16)(i + 2));
            nscoord minB = -1, maxB = -1;
            PRBool isFr = PR_FALSE;
            if (!RZResolveGridIntrinsicLength(aPresContext, minV, minB)) {
              if (minV.GetUnit() == eCSSUnit_Proportional ||
                  minV.GetUnit() == eCSSUnit_Enumerated ||
                  minV.GetUnit() == eCSSUnit_Percent) {
                minB = -1;
              } else {
                return RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
              }
            }
            if (!RZResolveGridIntrinsicLength(aPresContext, maxV, maxB)) {
              if (maxV.GetUnit() == eCSSUnit_Proportional) {
                isFr = PR_TRUE;
                maxB = -1;
              } else if (maxV.GetUnit() == eCSSUnit_Enumerated ||
                         maxV.GetUnit() == eCSSUnit_Percent) {
                maxB = -1;
              } else {
                return RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
              }
            }
            if (minB >= 0 && maxB >= 0 && minB > maxB) {
              maxB = minB;
            }
            trackAuto.AppendElement(NS_INT32_TO_PTR(1));
            trackFixed.AppendElement(NS_INT32_TO_PTR(0));
            trackBoundMin.AppendElement(NS_INT32_TO_PTR(minB));
            trackBoundMax.AppendElement(NS_INT32_TO_PTR(maxB));
            trackIsFr.AppendElement(NS_INT32_TO_PTR(isFr ? 1 : 0));
            i += 2;
            continue;
          }
          return RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
        }
        nscoord fixedLen = 0;
        if (RZResolveGridIntrinsicLength(aPresContext, v, fixedLen)) {
          trackAuto.AppendElement(NS_INT32_TO_PTR(0));
          trackFixed.AppendElement(NS_INT32_TO_PTR(fixedLen));
          trackBoundMin.AppendElement(NS_INT32_TO_PTR(-1));
          trackBoundMax.AppendElement(NS_INT32_TO_PTR(-1));
          trackIsFr.AppendElement(NS_INT32_TO_PTR(0));
        } else if (v.GetUnit() == eCSSUnit_Proportional) {
          trackAuto.AppendElement(NS_INT32_TO_PTR(1));
          trackFixed.AppendElement(NS_INT32_TO_PTR(0));
          trackBoundMin.AppendElement(NS_INT32_TO_PTR(-1));
          trackBoundMax.AppendElement(NS_INT32_TO_PTR(-1));
          trackIsFr.AppendElement(NS_INT32_TO_PTR(1));
        } else if (v.GetUnit() == eCSSUnit_Enumerated ||
                   v.GetUnit() == eCSSUnit_Percent) {
          trackAuto.AppendElement(NS_INT32_TO_PTR(1));
          trackFixed.AppendElement(NS_INT32_TO_PTR(0));
          trackBoundMin.AppendElement(NS_INT32_TO_PTR(-1));
          trackBoundMax.AppendElement(NS_INT32_TO_PTR(-1));
          trackIsFr.AppendElement(NS_INT32_TO_PTR(0));
        } else {
          return RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
        }
      }
    }
  }

  PRBool autoFlowCol =
    ((posFG->mGridAutoFlow & NS_STYLE_GRID_AUTO_FLOW_COLUMN) != 0);
  PRInt32 colCount = trackAuto.Count();
  if (colCount == 0 && !autoFlowCol) {
    colCount = 1;
    trackAuto.AppendElement(NS_INT32_TO_PTR(1));
    trackFixed.AppendElement(NS_INT32_TO_PTR(0));
    trackBoundMin.AppendElement(NS_INT32_TO_PTR(-1));
    trackBoundMax.AppendElement(NS_INT32_TO_PTR(-1));
    trackIsFr.AppendElement(NS_INT32_TO_PTR(0));
  }

  const nsCSSValue& colGapVal =
    (posFG->mColumnGap.GetUnit() != eCSSUnit_Null) ? posFG->mColumnGap : posFG->mGap;
  nscoord colGap = RZFlexResolveGap(aPresContext, colGapVal, 0, PR_FALSE);
  if (colGap < 0) colGap = 0;

  nsHTMLReflowState containerRS(aPresContext, aParentReflowState, aFrame,
                                nsSize(NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE));
  containerRS.mComputedWidth = NS_UNCONSTRAINEDSIZE;
  nscoord containerBP = containerRS.mComputedBorderPadding.LeftRight();

  nsVoidArray colMinW;
  nsVoidArray colPrefW;
  PRInt32 k;
  for (k = 0; k < colCount; ++k) {
    nscoord fixed = NS_PTR_TO_INT32(trackFixed.ElementAt(k));
    colMinW.AppendElement(NS_INT32_TO_PTR(fixed));
    colPrefW.AppendElement(NS_INT32_TO_PTR(fixed));
  }

  PRInt32 childIdx = 0;
  RZLogicalChildIterator iter(aFrame, PR_TRUE, nsPoint(0, 0));
  nsIFrame* child;
  while ((child = iter.Next()) != nsnull) {
    RZIntrinsicSizes csz = RZ_GetIntrinsicISizes(aPresContext, child, containerRS, aForceRefresh);
    PRInt32 c;
    if (colCount == 0) {
      c = childIdx;
      trackAuto.AppendElement(NS_INT32_TO_PTR(1));
      trackFixed.AppendElement(NS_INT32_TO_PTR(0));
      trackBoundMin.AppendElement(NS_INT32_TO_PTR(-1));
      trackBoundMax.AppendElement(NS_INT32_TO_PTR(-1));
      trackIsFr.AppendElement(NS_INT32_TO_PTR(0));
      colMinW.AppendElement(NS_INT32_TO_PTR(0));
      colPrefW.AppendElement(NS_INT32_TO_PTR(0));
    } else if (autoFlowCol && !hasExplicitCols) {
      c = childIdx;
      if (c >= colMinW.Count()) {
        trackAuto.AppendElement(NS_INT32_TO_PTR(1));
        trackFixed.AppendElement(NS_INT32_TO_PTR(0));
        trackBoundMin.AppendElement(NS_INT32_TO_PTR(-1));
        trackBoundMax.AppendElement(NS_INT32_TO_PTR(-1));
        trackIsFr.AppendElement(NS_INT32_TO_PTR(0));
        colMinW.AppendElement(NS_INT32_TO_PTR(0));
        colPrefW.AppendElement(NS_INT32_TO_PTR(0));
      }
    } else {
      c = childIdx % colCount;
    }

    if (NS_PTR_TO_INT32(trackAuto.ElementAt(c)) != 0) {
      nscoord curMin = NS_PTR_TO_INT32(colMinW.ElementAt(c));
      nscoord curPref = NS_PTR_TO_INT32(colPrefW.ElementAt(c));
      if (csz.minISize > curMin) {
        colMinW.ReplaceElementAt(NS_INT32_TO_PTR(csz.minISize), c);
      }
      if (csz.prefISize > curPref) {
        colPrefW.ReplaceElementAt(NS_INT32_TO_PTR(csz.prefISize), c);
      }
    }
    ++childIdx;
  }

  PRInt32 finalCols = colMinW.Count();
  nscoord sumMin = 0;
  nscoord sumPref = 0;
  for (k = 0; k < finalCols; ++k) {
    nscoord cMin = NS_PTR_TO_INT32(colMinW.ElementAt(k));
    nscoord cPref = NS_PTR_TO_INT32(colPrefW.ElementAt(k));
    if (NS_PTR_TO_INT32(trackAuto.ElementAt(k)) != 0) {
      nscoord bMin = NS_PTR_TO_INT32(trackBoundMin.ElementAt(k));
      nscoord bMax = NS_PTR_TO_INT32(trackBoundMax.ElementAt(k));
      PRBool isFr = (NS_PTR_TO_INT32(trackIsFr.ElementAt(k)) != 0);
      if (bMin >= 0) {
        if (cMin < bMin) cMin = bMin;
        if (cPref < bMin) cPref = bMin;
      }
      if (!isFr && bMax >= 0) {
        if (cPref > bMax) cPref = bMax;
        if (cMin > bMax) cMin = bMax;
      }
    }
    if (cPref < cMin) cPref = cMin;
    sumMin += cMin;
    sumPref += cPref;
  }

  RZIntrinsicSizes out;
  nscoord totalGaps = (finalCols > 1) ? (finalCols - 1) * colGap : 0;
  out.minISize = sumMin + totalGaps + containerBP;
  out.prefISize = sumPref + totalGaps + containerBP;
  RZ_ExtractAspectRatio(aFrame, out.aspectRatioNum, out.aspectRatioDen);
  out.generation = aPresContext->GetIntrinsicCacheGeneration();

  if (pos->mWidth.GetUnit() == eStyleUnit_Coord) {
    nscoord specW = RZResolveFixedCoord(pos->mWidth, containerBP, pos->mBoxSizing, out.prefISize);
    out.prefISize = specW;
    if (aFrame->GetStyleDisplay()->mOverflowX != NS_STYLE_OVERFLOW_VISIBLE) {
      out.minISize = specW;
    } else if (specW < out.minISize) {
      out.minISize = specW;
    }
  }
  if (pos->mMinWidth.GetUnit() == eStyleUnit_Coord) {
    nscoord minW = RZResolveFixedCoord(pos->mMinWidth, containerBP, pos->mBoxSizing, 0);
    if (minW > out.minISize) out.minISize = minW;
    if (minW > out.prefISize) out.prefISize = minW;
  }
  if (pos->mMaxWidth.GetUnit() == eStyleUnit_Coord) {
    nscoord maxW = RZResolveFixedCoord(pos->mMaxWidth, containerBP, pos->mBoxSizing, NS_MAXSIZE);
    if (out.prefISize > maxW) out.prefISize = maxW;
    if (out.minISize > maxW) out.minISize = maxW;
  }
  if (out.prefISize < out.minISize) {
    out.prefISize = out.minISize;
  }
  return out;
}

static RZIntrinsicSizes
RZProbeFrameIntrinsicISizes(nsPresContext*           aPresContext,
                            nsIFrame*                aFrame,
                            const nsHTMLReflowState& aParentReflowState)
{
  RZIntrinsicSizes out;
  out.minISize = 0;
  out.prefISize = 0;
  RZ_ExtractAspectRatio(aFrame, out.aspectRatioNum, out.aspectRatioDen);
  out.generation = aPresContext->GetIntrinsicCacheGeneration();

  /* Caller (RZ_GetIntrinsicISizes) holds an RZAutoProbeGuard for aFrame. */
  nsHTMLReflowState probeRS(aPresContext, aParentReflowState, aFrame,
                            nsSize(NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE));
  probeRS.mComputedWidth = NS_UNCONSTRAINEDSIZE;
  nsHTMLReflowMetrics probeMetrics(PR_TRUE);
  probeMetrics.mFlags |= NS_REFLOW_CALC_MAX_WIDTH;
  if (aFrame->GetStateBits() & NS_FRAME_FIRST_REFLOW) {
    aFrame->AddStateBits(NS_FRAME_IS_DIRTY);
    probeRS.reason = eReflowReason_Initial;
  } else {
    aFrame->AddStateBits(NS_FRAME_IS_DIRTY);
    probeRS.reason = eReflowReason_Resize;
  }
  nsReflowStatus probeStatus = NS_FRAME_COMPLETE;
  {
    nsAutoSpaceManager itemSM(probeRS);
    itemSM.CreateSpaceManagerFor(aPresContext, aFrame);
    aFrame->WillReflow(aPresContext);
    aFrame->Reflow(aPresContext, probeMetrics, probeRS, probeStatus);
    nsContainerFrame::FinishReflowChild(aFrame, aPresContext, &probeRS,
                                        probeMetrics, 0, 0, NS_FRAME_NO_MOVE_FRAME);
  }

  out.minISize = probeMetrics.mMaxElementWidth;
  if (out.minISize < 0) out.minISize = 0;
  out.prefISize = probeMetrics.mMaximumWidth;
  if (out.prefISize <= 0) {
    out.prefISize = probeMetrics.width;
  }
  if (out.prefISize < out.minISize) {
    out.prefISize = out.minISize;
  }
  if (out.aspectRatioDen == 0 &&
      aFrame->GetType() == nsLayoutAtoms::svgOuterSVGFrame &&
      probeMetrics.width > 0 && probeMetrics.height > 0) {
    out.aspectRatioNum = probeMetrics.width;
    out.aspectRatioDen = probeMetrics.height;
  }
  return out;
}

RZIntrinsicSizes
RZ_GetIntrinsicISizes(nsPresContext*           aPresContext,
                      nsIFrame*                aFrame,
                      const nsHTMLReflowState& aParentReflowState,
                      PRBool                   aForceRefresh)
{
  RZIntrinsicSizes out;
  out.minISize = 0;
  out.prefISize = 0;
  out.aspectRatioNum = 0;
  out.aspectRatioDen = 0;
  out.generation = 0;

  if (!aPresContext || !aFrame || RZ_IsProbingIntrinsicISizes(aFrame)) {
    return out;
  }

  PRUint32 curGen = aPresContext->GetIntrinsicCacheGeneration();
  if (!aForceRefresh && (aFrame->GetStateBits() & NS_FRAME_HAS_INTRINSIC_CACHE)) {
    PLDHashTable* table = aPresContext->GetIntrinsicSizeTable();
    if (table) {
      RZIntrinsicEntry* entry = NS_STATIC_CAST(RZIntrinsicEntry*,
        PL_DHashTableOperate(table, aFrame, PL_DHASH_LOOKUP));
      if (PL_DHASH_ENTRY_IS_BUSY(entry) &&
          entry->sizes.generation == curGen &&
          !(aFrame->GetStateBits() & (NS_FRAME_IS_DIRTY | NS_FRAME_HAS_DIRTY_CHILDREN))) {
        return entry->sizes;
      }
    }
  }

  /* Guard all paths (flex, grid, image, probe) so constructing an
     nsHTMLReflowState for aFrame does not re-enter intrinsic resolution. */
  RZAutoProbeGuard probeGuard(aFrame);

  const nsStyleDisplay* disp = aFrame->GetStyleDisplay();
  PRBool isScroll = (aFrame->GetType() == nsLayoutAtoms::scrollFrame);
  PRBool isFlexDisp = (disp->mDisplay == NS_STYLE_DISPLAY_FLEX ||
                       disp->mDisplay == NS_STYLE_DISPLAY_INLINE_FLEX);
  PRBool isGridDisp = (disp->mDisplay == NS_STYLE_DISPLAY_GRID ||
                       disp->mDisplay == NS_STYLE_DISPLAY_INLINE_GRID);
  if (isFlexDisp || isGridDisp) {
    nsIFrame* target = aFrame;
    nscoord scrollBP = 0;
    if (isScroll) {
      nsIFrame* scrolled = aFrame->GetFirstChild(nsnull);
      if (scrolled) {
        target = scrolled;
        nsHTMLReflowState scrollRS(aPresContext, aParentReflowState, aFrame,
                                   nsSize(NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE));
        scrollBP = scrollRS.mComputedBorderPadding.LeftRight();
      } else {
        target = nsnull;
      }
    }
    if (target) {
      out = isFlexDisp
        ? RZComputeFlexIntrinsicISizes(aPresContext, target, aParentReflowState, aForceRefresh)
        : RZComputeGridIntrinsicISizes(aPresContext, target, aParentReflowState, aForceRefresh);
      if (isScroll && scrollBP > 0) {
        out.minISize += scrollBP;
        out.prefISize += scrollBP;
      }
    } else {
      out = RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
    }
  } else if (aFrame->GetType() == nsLayoutAtoms::imageFrame) {
    nsCOMPtr<nsIImageFrame> imgFrame(do_QueryInterface(aFrame));
    nsSize imgSize(0, 0);
    if (imgFrame && NS_SUCCEEDED(imgFrame->GetIntrinsicImageSize(imgSize)) &&
        imgSize.width > 0) {
      nsHTMLReflowState imgRS(aPresContext, aParentReflowState, aFrame,
                              nsSize(NS_UNCONSTRAINEDSIZE, NS_UNCONSTRAINEDSIZE));
      nscoord bpLR = imgRS.mComputedBorderPadding.LeftRight();
      out.minISize = imgSize.width + bpLR;
      out.prefISize = out.minISize;
      if (!RZ_ExtractAspectRatio(aFrame, out.aspectRatioNum, out.aspectRatioDen) &&
          imgSize.height > 0) {
        out.aspectRatioNum = imgSize.width;
        out.aspectRatioDen = imgSize.height;
      }
      out.generation = curGen;
    } else {
      out = RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
    }
  } else {
    out = RZProbeFrameIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
  }

  RZ_StoreIntrinsicISizes(aPresContext, aFrame, out);
  return out;
}

nscoord
RZ_ResolveIntrinsicSize(nsPresContext*           aPresContext,
                        nsIFrame*                aFrame,
                        const nsHTMLReflowState& aParentReflowState,
                        const nsStyleCoord&      aCoord,
                        nscoord                  aAvailBorderBox,
                        nscoord                  aChildBP,
                        const RZIntrinsicSizes*  aPrecomputedSizes)
{
  RZIntrinsicSizes sz = aPrecomputedSizes
    ? *aPrecomputedSizes
    : RZ_GetIntrinsicISizes(aPresContext, aFrame, aParentReflowState);
  nsStyleUnit unit = aCoord.GetUnit();
  if (unit == eStyleUnit_Enumerated) {
    switch (aCoord.GetIntValue()) {
      case NS_STYLE_SIZE_MIN_CONTENT:
        return sz.minISize;
      case NS_STYLE_SIZE_MAX_CONTENT:
        return sz.prefISize;
      case NS_STYLE_SIZE_FIT_CONTENT:
        if (aAvailBorderBox == NS_UNCONSTRAINEDSIZE ||
            aAvailBorderBox == NS_SHRINKWRAPWIDTH) {
          return sz.prefISize;
        }
        return PR_MIN(sz.prefISize, PR_MAX(sz.minISize, aAvailBorderBox));
      default:
        break;
    }
  } else if (unit == eStyleUnit_FitContentCoord) {
    nscoord arg = aCoord.GetFitContentCoordValue();
    if (aFrame && aFrame->GetStylePosition()->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
      arg += aChildBP;
    }
    return PR_MIN(sz.prefISize, PR_MAX(sz.minISize, arg));
  } else if (unit == eStyleUnit_FitContentPercent) {
    if (aAvailBorderBox == NS_UNCONSTRAINEDSIZE ||
        aAvailBorderBox == NS_SHRINKWRAPWIDTH) {
      return sz.prefISize;
    }
    nscoord arg = NSToCoordFloor((float)aAvailBorderBox * aCoord.GetFitContentPercentValue());
    if (aFrame && aFrame->GetStylePosition()->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
      arg += aChildBP;
    }
    return PR_MIN(sz.prefISize, PR_MAX(sz.minISize, arg));
  }
  return sz.prefISize;
}
