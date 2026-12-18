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

/* RetroZilla (card 087 / card 195): CSS Flexbox container frame. */

#include "nsFlexContainerFrame.h"
#include "nsRZIntrinsicSize.h"
#include "nsPresContext.h"
#include "nsHTMLReflowState.h"
#include "nsHTMLReflowMetrics.h"
#include "nsIContent.h"
#include "nsStyleContext.h"
#include "nsCSSAnonBoxes.h"
#include "nsStyleConsts.h"
#include "nsCSSValue.h"
#include "nsIAtom.h"
#include "nsVoidArray.h"
#include "nsLayoutAtoms.h"
#include "nsSpaceManager.h"

nsFlexContainerFrame::nsFlexContainerFrame()
  : nsHTMLContainerFrame()
{
}

nsFlexContainerFrame::~nsFlexContainerFrame()
{
}

nsresult
NS_NewFlexContainerFrame(nsIPresShell* aPresShell, nsIFrame** aNewFrame)
{
  NS_PRECONDITION(aNewFrame, "null OUT ptr");
  if (!aNewFrame) {
    return NS_ERROR_NULL_POINTER;
  }
  nsFlexContainerFrame* it = new (aPresShell) nsFlexContainerFrame();
  if (!it) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  *aNewFrame = it;
  return NS_OK;
}

NS_IMETHODIMP
nsFlexContainerFrame::Destroy(nsPresContext* aPresContext)
{
  mAbsoluteContainer.DestroyFrames(this, aPresContext);
  return nsHTMLContainerFrame::Destroy(aPresContext);
}

NS_IMETHODIMP
nsFlexContainerFrame::SetInitialChildList(nsPresContext* aPresContext,
                                          nsIAtom*       aListName,
                                          nsIFrame*      aChildList)
{
  if (mAbsoluteContainer.GetChildListName() == aListName) {
    return mAbsoluteContainer.SetInitialChildList(this, aPresContext,
                                                  aListName, aChildList);
  }
  return nsHTMLContainerFrame::SetInitialChildList(aPresContext, aListName,
                                                   aChildList);
}

NS_IMETHODIMP
nsFlexContainerFrame::ReplaceFrame(nsIAtom*  aListName,
                                   nsIFrame* aOldFrame,
                                   nsIFrame* aNewFrame)
{
  if (mAbsoluteContainer.GetChildListName() == aListName) {
    return mAbsoluteContainer.ReplaceFrame(this, aListName, aOldFrame,
                                           aNewFrame);
  }
  return nsHTMLContainerFrame::ReplaceFrame(aListName, aOldFrame, aNewFrame);
}

nsIAtom*
nsFlexContainerFrame::GetAdditionalChildListName(PRInt32 aIndex) const
{
  return (0 == aIndex) ? mAbsoluteContainer.GetChildListName() : nsnull;
}

nsIFrame*
nsFlexContainerFrame::GetFirstChild(nsIAtom* aListName) const
{
  if (mAbsoluteContainer.GetChildListName() == aListName) {
    nsIFrame* result = nsnull;
    mAbsoluteContainer.FirstChild(this, aListName, &result);
    return result;
  }
  return nsHTMLContainerFrame::GetFirstChild(aListName);
}

nsIAtom*
nsFlexContainerFrame::GetType() const
{
  return nsLayoutAtoms::blockFrame;
}

#ifdef DEBUG
NS_IMETHODIMP
nsFlexContainerFrame::GetFrameName(nsString& aResult) const
{
  return MakeFrameName(NS_LITERAL_STRING("FlexContainer"), aResult);
}
#endif

static PRUint8
RZMapAlignItemsToSelf(PRUint8 aAlignItems)
{
  switch (aAlignItems) {
    case NS_STYLE_ALIGN_ITEMS_STRETCH:    return NS_STYLE_ALIGN_SELF_STRETCH;
    case NS_STYLE_ALIGN_ITEMS_FLEX_START: return NS_STYLE_ALIGN_SELF_FLEX_START;
    case NS_STYLE_ALIGN_ITEMS_FLEX_END:   return NS_STYLE_ALIGN_SELF_FLEX_END;
    case NS_STYLE_ALIGN_ITEMS_CENTER:     return NS_STYLE_ALIGN_SELF_CENTER;
    case NS_STYLE_ALIGN_ITEMS_BASELINE:   return NS_STYLE_ALIGN_SELF_BASELINE;
    case NS_STYLE_ALIGN_ITEMS_START:      return NS_STYLE_ALIGN_SELF_START;
    case NS_STYLE_ALIGN_ITEMS_END:        return NS_STYLE_ALIGN_SELF_END;
    default:                              return NS_STYLE_ALIGN_SELF_FLEX_START;
  }
}

NS_IMETHODIMP
nsFlexContainerFrame::Reflow(nsPresContext*          aPresContext,
                             nsHTMLReflowMetrics&     aDesiredSize,
                             const nsHTMLReflowState& aReflowState,
                             nsReflowStatus&          aStatus)
{
  DISPLAY_REFLOW(aPresContext, this, aReflowState, aDesiredSize, aStatus);
  aStatus = NS_FRAME_COMPLETE;
  mState &= ~NS_FRAME_HAS_DIRTY_CHILDREN;

  nsAutoSpaceManager autoSpaceManager(NS_CONST_CAST(nsHTMLReflowState&, aReflowState));
  if (NS_FAILED(autoSpaceManager.CreateSpaceManagerFor(aPresContext, this))) {
    return NS_ERROR_OUT_OF_MEMORY;
  }

  nsStyleContext* sc = GetStyleContext();
  PRBool isScrolledContent = (sc->GetPseudoType() == nsCSSAnonBoxes::scrolledContent);
  if (isScrolledContent && sc->GetParent()) {
    sc = sc->GetParent();
  }
  const nsHTMLReflowState& constraintRS =
    (isScrolledContent && aReflowState.parentReflowState)
      ? *aReflowState.parentReflowState : aReflowState;
  const nsStylePosition* pos = sc->GetStylePosition();
  const nsRZFlexGridData* posFG = pos->FlexGrid();
  PRUint8 dir = posFG->mFlexDirection;
  PRBool isRow = (dir == NS_STYLE_FLEX_DIRECTION_ROW ||
                  dir == NS_STYLE_FLEX_DIRECTION_ROW_REVERSE);
  PRBool isReverse = (dir == NS_STYLE_FLEX_DIRECTION_ROW_REVERSE ||
                      dir == NS_STYLE_FLEX_DIRECTION_COLUMN_REVERSE);
  PRUint8 wrapMode = posFG->mFlexWrap;
  PRBool isWrap = (wrapMode == NS_STYLE_FLEX_WRAP_WRAP ||
                   wrapMode == NS_STYLE_FLEX_WRAP_WRAP_REVERSE);
  PRBool isWrapReverse = (wrapMode == NS_STYLE_FLEX_WRAP_WRAP_REVERSE);

  nscoord bpLeft = aReflowState.mComputedBorderPadding.left;
  nscoord bpTop  = aReflowState.mComputedBorderPadding.top;

  nscoord availW = aReflowState.mComputedWidth;
  PRBool widthDefinite = (availW != NS_UNCONSTRAINEDSIZE);
  if (!widthDefinite) {
    availW = aReflowState.availableWidth -
             aReflowState.mComputedBorderPadding.LeftRight();
    if (availW < 0) availW = 0;
  }
  nscoord availH = aReflowState.mComputedHeight;
  PRBool heightDefinite = (availH != NS_UNCONSTRAINEDSIZE);
  if (!heightDefinite && isScrolledContent &&
      constraintRS.mComputedHeight != NS_UNCONSTRAINEDSIZE) {
    availH = constraintRS.mComputedHeight;
    heightDefinite = PR_TRUE;
  }

  nscoord mainAvail = isRow ? availW : availH;
  PRBool mainDefinite = isRow ? widthDefinite : heightDefinite;
  nscoord crossAvail = isRow ? availH : availW;
  PRBool crossDefinite = isRow ? heightDefinite : widthDefinite;

  const nsCSSValue& rowGapVal =
    (posFG->mRowGap.GetUnit() != eCSSUnit_Null) ? posFG->mRowGap : posFG->mGap;
  const nsCSSValue& colGapVal =
    (posFG->mColumnGap.GetUnit() != eCSSUnit_Null) ? posFG->mColumnGap : posFG->mGap;
  nscoord rowGap = RZFlexResolveGap(aPresContext, rowGapVal, availH, heightDefinite);
  nscoord colGap = RZFlexResolveGap(aPresContext, colGapVal, availW, widthDefinite);
  nscoord mainGap = isRow ? colGap : rowGap;
  nscoord crossGap = isRow ? rowGap : colGap;

  // Step 1: Collect logical children and measure using cached intrinsic sizes
  nsVoidArray items;
  RZLogicalChildIterator iter(this, PR_TRUE, nsPoint(bpLeft, bpTop));
  nsIFrame* child;
  while ((child = iter.Next()) != nsnull) {
    RZFlexItem* it = new RZFlexItem();
    if (!it) continue;
    it->frame = child;
    it->baseline = 0;
    it->isBaselineAligned = PR_FALSE;
    it->minCrossContent = 0;
    it->maxCrossContent = 0;
    it->hasFitContentCross = PR_FALSE;

    const nsStylePosition* cpos = child->GetStylePosition();
    const nsRZFlexGridData* cposFG = cpos->FlexGrid();
    it->order = cposFG->mOrder;
    it->flexGrow = cposFG->mFlexGrow;
    it->flexShrink = cposFG->mFlexShrink;
    it->alignSelf = (cposFG->mAlignSelf == NS_STYLE_ALIGN_SELF_AUTO)
                    ? RZMapAlignItemsToSelf(posFG->mAlignItems)
                    : cposFG->mAlignSelf;

    const nsStyleMargin* cmarg = child->GetStyleMargin();
    PRBool leftAuto = PR_FALSE, rightAuto = PR_FALSE;
    PRBool topAuto = PR_FALSE, bottomAuto = PR_FALSE;
    nsStyleCoord mc;
    nscoord mLeft = RZResolveFlexMargin(cmarg->mMargin.GetLeft(mc), availW, widthDefinite, leftAuto);
    nscoord mRight = RZResolveFlexMargin(cmarg->mMargin.GetRight(mc), availW, widthDefinite, rightAuto);
    nscoord mTop = RZResolveFlexMargin(cmarg->mMargin.GetTop(mc), availH, heightDefinite, topAuto);
    nscoord mBottom = RZResolveFlexMargin(cmarg->mMargin.GetBottom(mc), availH, heightDefinite, bottomAuto);
    if (isRow) {
      it->marginMainStart = isReverse ? mRight : mLeft;
      it->marginMainStartAuto = isReverse ? rightAuto : leftAuto;
      it->marginMainEnd = isReverse ? mLeft : mRight;
      it->marginMainEndAuto = isReverse ? leftAuto : rightAuto;
      it->marginCrossStart = mTop;
      it->marginCrossStartAuto = topAuto;
      it->marginCrossEnd = mBottom;
      it->marginCrossEndAuto = bottomAuto;
    } else {
      it->marginMainStart = isReverse ? mBottom : mTop;
      it->marginMainStartAuto = isReverse ? bottomAuto : topAuto;
      it->marginMainEnd = isReverse ? mTop : mBottom;
      it->marginMainEndAuto = isReverse ? topAuto : bottomAuto;
      it->marginCrossStart = mLeft;
      it->marginCrossStartAuto = leftAuto;
      it->marginCrossEnd = mRight;
      it->marginCrossEndAuto = rightAuto;
    }

    const nsStyleCoord& crossSizeProp = isRow ? cpos->mHeight : cpos->mWidth;
    it->crossAuto = (crossSizeProp.GetUnit() == eStyleUnit_Auto ||
                     crossSizeProp.GetUnit() == eStyleUnit_Null ||
                     ((crossSizeProp.GetUnit() == eStyleUnit_Percent ||
                       crossSizeProp.GetUnit() == eStyleUnit_Calc) && !crossDefinite));

    const nsStyleCoord& basis = cposFG->mFlexBasis;
    const nsStyleCoord& mainSizeProp = isRow ? cpos->mWidth : cpos->mHeight;
    PRBool autoRowMeasure = isRow &&
      (basis.GetUnit() == eStyleUnit_Auto || basis.GetUnit() == eStyleUnit_Null) &&
      (mainSizeProp.GetUnit() == eStyleUnit_Auto || mainSizeProp.GetUnit() == eStyleUnit_Null);
    PRBool colFitMeasure = !isRow && it->crossAuto &&
      !(child->GetStateBits() & NS_FRAME_REPLACED_ELEMENT);

    nsHTMLReflowState* childRS =
      new nsHTMLReflowState(aPresContext, aReflowState, child,
                            nsSize(autoRowMeasure ? NS_UNCONSTRAINEDSIZE : availW,
                                   NS_UNCONSTRAINEDSIZE));
    nsHTMLReflowMetrics* childMetrics = new nsHTMLReflowMetrics(PR_FALSE);
    if (!childRS || !childMetrics) {
      delete childRS;
      delete childMetrics;
      delete it;
      continue;
    }

    it->mainBP = isRow ? childRS->mComputedBorderPadding.LeftRight()
                       : childRS->mComputedBorderPadding.TopBottom();
    it->crossBP = isRow ? childRS->mComputedBorderPadding.TopBottom()
                        : childRS->mComputedBorderPadding.LeftRight();

    const nsStyleCoord& minMainProp = isRow ? cpos->mMinWidth : cpos->mMinHeight;
    const nsStyleCoord& maxMainProp = isRow ? cpos->mMaxWidth : cpos->mMaxHeight;
    RZIntrinsicSizes csz;
    csz.minISize = 0;
    csz.prefISize = 0;
    csz.aspectRatioNum = 0;
    csz.aspectRatioDen = 0;
    csz.generation = 0;

    nscoord measuredMain = 0;
    if (isRow) {
      /* Card 195: skip speculative Step 1 ReflowChild for row items;
         RZ_GetIntrinsicISizes provides cached min/pref inline sizes. */
      csz = RZ_GetIntrinsicISizes(aPresContext, child, aReflowState);
      childMetrics->width = 0;
      childMetrics->height = 0;
      it->needsReflow = PR_TRUE;
      measuredMain = csz.prefISize;
      if (autoRowMeasure && csz.aspectRatioDen > 0) {
        nscoord itemCrossH = RZResolveFlexCoord(crossSizeProp, availH, heightDefinite, -1);
        if (itemCrossH > 0) {
          if (cpos->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
            itemCrossH += it->crossBP;
          }
          nscoord dummyMax = NS_MAXSIZE;
          RZ_ApplyAspectRatio(csz.aspectRatioNum, csz.aspectRatioDen,
                              itemCrossH, itemCrossH, measuredMain, dummyMax);
        }
      }
    } else {
      if (colFitMeasure) {
        childMetrics->mComputeMEW = PR_TRUE;
        childMetrics->mFlags |= NS_REFLOW_CALC_MAX_WIDTH;
      }
      RZApplyBlockifiedInlineSize(child, *childRS, availW, widthDefinite,
                                  availH, heightDefinite, PR_FALSE);
      nsReflowStatus childStatus = NS_FRAME_COMPLETE;
      if (child->GetStateBits() & NS_FRAME_FIRST_REFLOW) {
        childRS->reason = eReflowReason_Initial;
      }
      /* A flex or grid child reports the width it was offered as its maximum,
         so ask for its content widths or it never shrink-wraps.  Do this
         before the reflow below: measuring leaves the child's contents at
         their intrinsic sizes. */
      RZIntrinsicSizes nestedSizes;
      nestedSizes.minISize = 0;
      nestedSizes.prefISize = 0;
      PRUint8 childDisp = child->GetStyleDisplay()->mDisplay;
      if (colFitMeasure &&
          (childDisp == NS_STYLE_DISPLAY_FLEX ||
           childDisp == NS_STYLE_DISPLAY_INLINE_FLEX ||
           childDisp == NS_STYLE_DISPLAY_GRID ||
           childDisp == NS_STYLE_DISPLAY_INLINE_GRID)) {
        nestedSizes = RZ_GetIntrinsicISizes(aPresContext, child, aReflowState);
      }
      child->AddStateBits(NS_FRAME_IS_DIRTY);
      {
        nsAutoSpaceManager itemSM(*childRS);
        itemSM.CreateSpaceManagerFor(aPresContext, child);
        ReflowChild(child, aPresContext, *childMetrics, *childRS, 0, 0, 0, childStatus);
        FinishReflowChild(child, aPresContext, childRS, *childMetrics, 0, 0, NS_FRAME_NO_MOVE_FRAME);
      }
      if (colFitMeasure &&
          (childMetrics->mMaximumWidth > 0 || childMetrics->mMaxElementWidth > 0 ||
           !child->GetFirstChild(nsnull))) {
        nscoord minC = childMetrics->mMaxElementWidth;
        nscoord maxC = childMetrics->mMaximumWidth;
        if (nestedSizes.prefISize > 0) {
          minC = nestedSizes.minISize;
          maxC = nestedSizes.prefISize;
        }
        if (maxC < minC) maxC = minC;
        it->minCrossContent = minC;
        it->maxCrossContent = maxC;
        it->hasFitContentCross = PR_TRUE;

        PRBool colSingleStretch = !isWrap && crossDefinite &&
          (it->alignSelf == NS_STYLE_ALIGN_SELF_STRETCH) &&
          !it->marginCrossStartAuto && !it->marginCrossEndAuto;
        if (!colSingleStretch) {
          nscoord availCrossForItem = availW - it->marginCrossStart - it->marginCrossEnd;
          if (availCrossForItem < 0) availCrossForItem = 0;
          nscoord fitW = maxC;
          if (fitW > availCrossForItem) {
            fitW = PR_MAX(minC, availCrossForItem);
          }
          fitW = RZClampFlexCrossSize(it, fitW, PR_FALSE, crossAvail, crossDefinite);
          if (fitW != childMetrics->width) {
            nsSize fitAvail(fitW, NS_UNCONSTRAINEDSIZE);
            nsHTMLReflowState fitRS(aPresContext, aReflowState, child, fitAvail);
            fitRS.reason = (child->GetStateBits() & NS_FRAME_FIRST_REFLOW)
                             ? eReflowReason_Initial : eReflowReason_Resize;
            nscoord fitCW = fitW - it->crossBP;
            if (fitCW < 0) fitCW = 0;
            fitRS.mComputedWidth = fitCW;
            fitRS.availableWidth = fitW;
            child->AddStateBits(NS_FRAME_IS_DIRTY);
            nsReflowStatus fitSt = NS_FRAME_COMPLETE;
            {
              nsAutoSpaceManager itemSM(fitRS);
              itemSM.CreateSpaceManagerFor(aPresContext, child);
              ReflowChild(child, aPresContext, *childMetrics, fitRS, 0, 0, 0, fitSt);
              FinishReflowChild(child, aPresContext, &fitRS, *childMetrics, 0, 0, NS_FRAME_NO_MOVE_FRAME);
            }
          }
        }
      }
      it->needsReflow = PR_FALSE;
      measuredMain = childMetrics->height;
    }

    it->reflowState = childRS;
    it->metrics = childMetrics;

    if (RZ_IsIntrinsicSizeCoord(basis)) {
      it->baseMain = isRow
        ? RZ_ResolveIntrinsicSize(aPresContext, child, aReflowState, basis,
                                  mainAvail, it->mainBP, &csz)
        : measuredMain;
    } else if (basis.GetUnit() == eStyleUnit_Coord) {
      it->baseMain = basis.GetCoordValue() +
        ((cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) ? 0 : it->mainBP);
    } else if (basis.GetUnit() == eStyleUnit_Percent && mainDefinite) {
      it->baseMain = (nscoord)((float)mainAvail * basis.GetPercentValue()) +
        ((cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) ? 0 : it->mainBP);
    } else if (basis.GetUnit() == eStyleUnit_Calc && mainDefinite) {
      it->baseMain = basis.ResolveCalc(mainAvail) +
        ((cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) ? 0 : it->mainBP);
    } else if (RZ_IsIntrinsicSizeCoord(mainSizeProp)) {
      it->baseMain = isRow
        ? RZ_ResolveIntrinsicSize(aPresContext, child, aReflowState, mainSizeProp,
                                  mainAvail, it->mainBP, &csz)
        : measuredMain;
    } else if (mainSizeProp.GetUnit() == eStyleUnit_Coord) {
      it->baseMain = mainSizeProp.GetCoordValue() +
        ((cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) ? 0 : it->mainBP);
    } else if (mainSizeProp.GetUnit() == eStyleUnit_Percent && mainDefinite) {
      it->baseMain = (nscoord)((float)mainAvail * mainSizeProp.GetPercentValue()) +
        ((cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) ? 0 : it->mainBP);
    } else if (mainSizeProp.GetUnit() == eStyleUnit_Calc && mainDefinite) {
      it->baseMain = mainSizeProp.ResolveCalc(mainAvail) +
        ((cpos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) ? 0 : it->mainBP);
    } else {
      it->baseMain = measuredMain;
    }

    if (isRow && RZ_IsIntrinsicSizeCoord(maxMainProp)) {
      it->maxMain = RZ_ResolveIntrinsicSize(aPresContext, child, aReflowState,
                                            maxMainProp, mainAvail, it->mainBP, &csz);
    } else {
      it->maxMain = RZResolveFlexCoord(maxMainProp, mainAvail, mainDefinite, NS_MAXSIZE);
      if (maxMainProp.GetUnit() != eStyleUnit_Null &&
          it->maxMain < NS_MAXSIZE &&
          cpos->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
        it->maxMain += it->mainBP;
      }
    }

    if (isRow && RZ_IsIntrinsicSizeCoord(minMainProp)) {
      it->minMain = RZ_ResolveIntrinsicSize(aPresContext, child, aReflowState,
                                            minMainProp, mainAvail, it->mainBP, &csz);
    } else if (minMainProp.GetUnit() != eStyleUnit_Null &&
               minMainProp.GetUnit() != eStyleUnit_Auto) {
      it->minMain = RZResolveFlexCoord(minMainProp, mainAvail, mainDefinite, 0);
      if (cpos->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
        it->minMain += it->mainBP;
      }
    } else if ((isRow ? child->GetStyleDisplay()->mOverflowX
                      : child->GetStyleDisplay()->mOverflowY) == NS_STYLE_OVERFLOW_VISIBLE) {
      nscoord contentMin;
      if (isRow) {
        contentMin = csz.minISize;
        if (csz.aspectRatioDen > 0 && heightDefinite && availH > 0) {
          nscoord dummyMax = it->maxMain;
          RZ_ApplyAspectRatio(csz.aspectRatioNum, csz.aspectRatioDen,
                              availH, availH, contentMin, dummyMax);
        }
      } else {
        if (childRS->mComputedHeight != NS_UNCONSTRAINEDSIZE &&
            !(child->GetStateBits() & NS_FRAME_REPLACED_ELEMENT)) {
          nsSize probeAvail(availW, NS_UNCONSTRAINEDSIZE);
          nsHTMLReflowState probeRS(aPresContext, aReflowState, child, probeAvail);
          probeRS.mComputedHeight = NS_UNCONSTRAINEDSIZE;
          if (child->GetStateBits() & NS_FRAME_FIRST_REFLOW) {
            probeRS.reason = eReflowReason_Initial;
          }
          nsHTMLReflowMetrics probeMetrics(PR_FALSE);
          nsReflowStatus probeStatus = NS_FRAME_COMPLETE;
          child->AddStateBits(NS_FRAME_IS_DIRTY);
          {
            nsAutoSpaceManager itemSM(probeRS);
            itemSM.CreateSpaceManagerFor(aPresContext, child);
            ReflowChild(child, aPresContext, probeMetrics, probeRS, 0, 0, 0, probeStatus);
            FinishReflowChild(child, aPresContext, &probeRS, probeMetrics, 0, 0, NS_FRAME_NO_MOVE_FRAME);
          }
          contentMin = probeMetrics.height;
          it->needsReflow = PR_TRUE;
        } else {
          contentMin = childMetrics->height;
        }
      }
      nscoord specBound = it->maxMain;
      if (mainSizeProp.GetUnit() != eStyleUnit_Null &&
          mainSizeProp.GetUnit() != eStyleUnit_Auto) {
        nscoord specSize = RZResolveFlexCoord(mainSizeProp, mainAvail, mainDefinite, NS_MAXSIZE);
        if (specSize < NS_MAXSIZE && cpos->mBoxSizing != NS_STYLE_BOX_SIZING_BORDER) {
          specSize += it->mainBP;
        }
        if (specSize < specBound) specBound = specSize;
      }
      it->minMain = PR_MIN(contentMin, specBound);
      if (it->minMain < 0) it->minMain = 0;
    }
    if (it->maxMain < it->minMain) it->maxMain = it->minMain;

    it->hypoMain = it->baseMain;
    if (it->hypoMain < it->minMain) it->hypoMain = it->minMain;
    if (it->hypoMain > it->maxMain) it->hypoMain = it->maxMain;
    it->targetMain = it->hypoMain;
    it->frozen = PR_FALSE;
    it->crossSize = isRow ? childMetrics->height : childMetrics->width;

    items.AppendElement(it);
  }

  // Steps 2-6: Sort, wrap, resolve flex lengths, and align lines/items
  RZSortFlexItemsByOrder(items);

  nsVoidArray lines;
  RZPartitionFlexLines(items, lines, isWrap, mainDefinite, mainAvail, mainGap);
  RZResolveFlexLines(this, aPresContext, aReflowState, items, lines,
                     isRow, mainDefinite, mainAvail, mainGap,
                     widthDefinite, availW, heightDefinite, availH);

  nscoord maxLineMain = 0;
  nscoord totalLineCross = 0;
  RZAlignFlexLinesAndItems(this, aPresContext, aReflowState, items, lines,
                           isRow, isReverse, isWrap, isWrapReverse,
                           mainDefinite, mainAvail, mainGap,
                           crossDefinite, crossAvail, crossGap,
                           widthDefinite, availW, heightDefinite, availH,
                           bpLeft, bpTop, maxLineMain, totalLineCross);

  nscoord contentW = isRow ? (widthDefinite ? availW : maxLineMain)
                           : (widthDefinite ? availW : totalLineCross);
  nscoord contentH = isRow ? (heightDefinite ? availH : totalLineCross)
                           : (heightDefinite ? availH : maxLineMain);
  if (!widthDefinite) {
    if (constraintRS.mComputedMinWidth > 0 && contentW < constraintRS.mComputedMinWidth) {
      contentW = constraintRS.mComputedMinWidth;
    }
    if (constraintRS.mComputedMaxWidth != NS_UNCONSTRAINEDSIZE &&
        contentW > constraintRS.mComputedMaxWidth) {
      contentW = constraintRS.mComputedMaxWidth;
    }
  }
  if (!heightDefinite) {
    if (constraintRS.mComputedMinHeight > 0 && contentH < constraintRS.mComputedMinHeight) {
      contentH = constraintRS.mComputedMinHeight;
    }
    if (constraintRS.mComputedMaxHeight != NS_UNCONSTRAINEDSIZE &&
        contentH > constraintRS.mComputedMaxHeight) {
      contentH = constraintRS.mComputedMaxHeight;
    }
  }
  aDesiredSize.width = contentW + aReflowState.mComputedBorderPadding.LeftRight();
  aDesiredSize.height = contentH + aReflowState.mComputedBorderPadding.TopBottom();

  PRInt32 nItems = items.Count();
  PRInt32 nLines = lines.Count();
  nscoord containerAscent = aDesiredSize.height;
  if (nLines > 0) {
    RZFlexLine* ln0 = NS_STATIC_CAST(RZFlexLine*, lines.ElementAt(0));
    if (isRow && ln0->maxBaseline > 0) {
      containerAscent = bpTop + ln0->crossPos + ln0->maxBaseline;
    } else if (ln0->count > 0) {
      RZFlexItem* firstIt = NS_STATIC_CAST(RZFlexItem*, items.ElementAt(ln0->startIdx));
      if (firstIt->metrics->ascent != NS_INTRINSICSIZE && firstIt->metrics->ascent > 0) {
        containerAscent = firstIt->frame->GetPosition().y + firstIt->metrics->ascent;
      }
    }
  }
  aDesiredSize.ascent = containerAscent;
  aDesiredSize.descent = aDesiredSize.height - aDesiredSize.ascent;
  if (aDesiredSize.descent < 0) aDesiredSize.descent = 0;

  PRInt32 i;
  if (aDesiredSize.mFlags & NS_REFLOW_CALC_MAX_WIDTH) {
    aDesiredSize.mMaximumWidth = contentW +
      aReflowState.mComputedBorderPadding.LeftRight();
  }
  if (aDesiredSize.mComputeMEW) {
    nscoord mew = 0;
    if (widthDefinite) {
      mew = contentW;
    } else if (isRow) {
      for (i = 0; i < nItems; ++i) {
        RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, items.ElementAt(i));
        nscoord itemMew = it->minMain + it->marginMainStart + it->marginMainEnd;
        if (isWrap) {
          if (itemMew > mew) mew = itemMew;
        } else {
          mew += itemMew + (i > 0 ? mainGap : 0);
        }
      }
    } else {
      for (i = 0; i < nItems; ++i) {
        RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, items.ElementAt(i));
        nscoord itemMew = (it->hasFitContentCross ? it->minCrossContent : it->crossSize) +
          it->marginCrossStart + it->marginCrossEnd;
        if (itemMew > mew) mew = itemMew;
      }
    }
    if (!widthDefinite) {
      if (aReflowState.mComputedMinWidth > 0 && mew < aReflowState.mComputedMinWidth) {
        mew = aReflowState.mComputedMinWidth;
      }
      if (aReflowState.mComputedMaxWidth != NS_UNCONSTRAINEDSIZE &&
          mew > aReflowState.mComputedMaxWidth) {
        mew = aReflowState.mComputedMaxWidth;
      }
    }
    if (mew < 0) mew = 0;
    aDesiredSize.mMaxElementWidth = mew + aReflowState.mComputedBorderPadding.LeftRight();
  }

  aDesiredSize.mOverflowArea.SetRect(0, 0, aDesiredSize.width, aDesiredSize.height);
  for (i = 0; i < nItems; ++i) {
    RZFlexItem* it = NS_STATIC_CAST(RZFlexItem*, items.ElementAt(i));
    nsRect childOverflow = it->metrics->mOverflowArea + it->frame->GetPosition();
    aDesiredSize.mOverflowArea.UnionRect(aDesiredSize.mOverflowArea, childOverflow);
    delete it->reflowState;
    delete it->metrics;
    delete it;
  }
  for (i = 0; i < nLines; ++i) {
    delete NS_STATIC_CAST(RZFlexLine*, lines.ElementAt(i));
  }

  nsresult rv = NS_OK;
  if (mAbsoluteContainer.HasAbsoluteFrames()) {
    // The containing block for absolute children is the padding box.
    nsMargin border =
      aReflowState.mComputedBorderPadding - aReflowState.mComputedPadding;
    nscoord cbWidth = aDesiredSize.width - border.LeftRight();
    nscoord cbHeight = aDesiredSize.height - border.TopBottom();
    if (eReflowReason_Incremental == aReflowState.reason) {
      mAbsoluteContainer.IncrementalReflow(this, aPresContext, aReflowState,
                                           cbWidth, cbHeight);
    }
    // Reflow() replaces the rect it is given, so keep the in-flow overflow.
    nsRect absBounds;
    rv = mAbsoluteContainer.Reflow(this, aPresContext, aReflowState,
                                   cbWidth, cbHeight, &absBounds);
    aDesiredSize.mOverflowArea.UnionRect(aDesiredSize.mOverflowArea, absBounds);
  }
  // Without this, partial repaints and hit testing skip anything that
  // sticks out of the container.
  FinishAndStoreOverflow(&aDesiredSize);
  return rv;
}

void
nsFlexContainerFrame::PaintChildren(nsPresContext*      aPresContext,
                                    nsIRenderingContext& aRenderingContext,
                                    const nsRect&        aDirtyRect,
                                    nsFramePaintLayer    aWhichLayer,
                                    PRUint32             aFlags)
{
  PRInt32 count = 0;
  nsIFrame* kid;
  for (kid = mFrames.FirstChild(); kid; kid = kid->GetNextSibling()) {
    ++count;
  }
  if (count < 2) {
    nsContainerFrame::PaintChildren(aPresContext, aRenderingContext,
                                    aDirtyRect, aWhichLayer, aFlags);
    return;
  }

  nsVoidArray sorted;
  for (kid = mFrames.FirstChild(); kid; kid = kid->GetNextSibling()) {
    sorted.AppendElement(kid);
  }

  PRInt32 i, j;
  for (i = 1; i < count; ++i) {
    nsIFrame* key = NS_STATIC_CAST(nsIFrame*, sorted.ElementAt(i));
    PRInt32 keyOrder = key->GetStylePosition()->FlexGrid()->mOrder;
    j = i - 1;
    while (j >= 0) {
      nsIFrame* cur = NS_STATIC_CAST(nsIFrame*, sorted.ElementAt(j));
      if (cur->GetStylePosition()->FlexGrid()->mOrder <= keyOrder) break;
      sorted.ReplaceElementAt(cur, j + 1);
      --j;
    }
    sorted.ReplaceElementAt(key, j + 1);
  }

  for (i = 0; i < count; ++i) {
    kid = NS_STATIC_CAST(nsIFrame*, sorted.ElementAt(i));
    PaintChild(aPresContext, aRenderingContext, aDirtyRect, kid,
               aWhichLayer, aFlags);
  }
}

NS_IMETHODIMP
nsFlexContainerFrame::AppendFrames(nsIAtom*  aListName,
                                   nsIFrame* aFrameList)
{
  if (mAbsoluteContainer.GetChildListName() == aListName) {
    return mAbsoluteContainer.AppendFrames(this, aListName, aFrameList);
  }
  if (aListName) {
    return NS_ERROR_INVALID_ARG;
  }
  if (aFrameList) {
    mFrames.AppendFrames(this, aFrameList);
    nsPresContext* pc = GetPresContext();
    RZ_InvalidateIntrinsicISizes(pc, this);
    if (pc && pc->PresShell()) {
      ReflowDirtyChild(pc->PresShell(), nsnull);
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFlexContainerFrame::InsertFrames(nsIAtom*  aListName,
                                   nsIFrame* aPrevFrame,
                                   nsIFrame* aFrameList)
{
  if (mAbsoluteContainer.GetChildListName() == aListName) {
    return mAbsoluteContainer.InsertFrames(this, aListName, aPrevFrame,
                                           aFrameList);
  }
  if (aListName) {
    return NS_ERROR_INVALID_ARG;
  }
  if (aFrameList) {
    mFrames.InsertFrames(this, aPrevFrame, aFrameList);
    nsPresContext* pc = GetPresContext();
    RZ_InvalidateIntrinsicISizes(pc, this);
    if (pc && pc->PresShell()) {
      ReflowDirtyChild(pc->PresShell(), nsnull);
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFlexContainerFrame::RemoveFrame(nsIAtom*  aListName,
                                  nsIFrame* aOldFrame)
{
  if (mAbsoluteContainer.GetChildListName() == aListName) {
    return mAbsoluteContainer.RemoveFrame(this, aListName, aOldFrame);
  }
  if (aListName) {
    return NS_ERROR_INVALID_ARG;
  }
  if (aOldFrame) {
    nsPresContext* pc = GetPresContext();
    mFrames.DestroyFrame(pc, aOldFrame);
    RZ_InvalidateIntrinsicISizes(pc, this);
    if (pc && pc->PresShell()) {
      ReflowDirtyChild(pc->PresShell(), nsnull);
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFlexContainerFrame::ReflowDirtyChild(nsIPresShell* aPresShell,
                                       nsIFrame*     aChild)
{
  if (aPresShell && !(mState & NS_FRAME_HAS_DIRTY_CHILDREN)) {
    mState |= NS_FRAME_HAS_DIRTY_CHILDREN;
    aPresShell->AppendReflowCommand(this, eReflowType_ReflowDirty, nsnull);
  }
  return NS_OK;
}
