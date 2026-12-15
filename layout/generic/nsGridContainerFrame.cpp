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

/* RetroZilla (card 031): basic CSS Grid container frame. */

#include "nsGridContainerFrame.h"
#include "nsRZIntrinsicSize.h"
#include "nsPresContext.h"
#include "nsHTMLReflowState.h"
#include "nsHTMLReflowMetrics.h"
#include "nsITextContent.h"
#include "nsLayoutAtoms.h"
#include "nsIContent.h"
#include "nsStyleContext.h"
#include "nsCSSAnonBoxes.h"
#include "nsStyleConsts.h"
#include "nsCSSValue.h"
#include "nsCSSKeywords.h"
#include "nsIAtom.h"
#include "nsVoidArray.h"
#include "nsCRT.h"
#include "nsIPresShell.h"
#include "nsSpaceManager.h"
#include "nsReflowPath.h"
#include "nsContentUtils.h"
#include "nsLayoutUtils.h"

/* Per-child placement record used between the measuring pass and the
   positioning pass of Reflow(). */
struct RZGridItem {
  nsIFrame*            frame;
  nsHTMLReflowState*   reflowState;
  nsHTMLReflowMetrics* metrics;
  PRInt32              colStart, colSpan;
  PRInt32              rowStart, rowSpan;
  PRBool               colAuto;
  PRBool               rowAuto;
  nscoord              minISize;
  nscoord              prefISize;
  PRBool               wasDirty;
};

struct RZAutoTrackPattern {
  PRInt32  count;
  PRInt32  explicitCount;
  nscoord* sizes;
  PRBool*  autos;
  float*   frs;
  nscoord* mins;
  nscoord* maxs;

  RZAutoTrackPattern()
    : count(0), explicitCount(0), sizes(nsnull), autos(nsnull),
      frs(nsnull), mins(nsnull), maxs(nsnull) {}
  ~RZAutoTrackPattern() {
    delete[] sizes;
    delete[] autos;
    delete[] frs;
    delete[] mins;
    delete[] maxs;
  }
};

static PRBool
RZGrowTracks(PRInt32& aCount, PRInt32 aNewCount,
             nscoord*& aSizes, PRBool*& aAutos, float*& aFrs,
             nscoord*& aMins, nscoord*& aMaxs,
             const RZAutoTrackPattern& aPat)
{
  if (aNewCount <= aCount) {
    return PR_TRUE;
  }
  nscoord* newSizes = new nscoord[aNewCount];
  PRBool* newAutos = new PRBool[aNewCount];
  float* newFrs = new float[aNewCount];
  nscoord* newMins = new nscoord[aNewCount];
  nscoord* newMaxs = new nscoord[aNewCount];
  if (!newSizes || !newAutos || !newFrs || !newMins || !newMaxs) {
    delete[] newSizes;
    delete[] newAutos;
    delete[] newFrs;
    delete[] newMins;
    delete[] newMaxs;
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < aCount; i++) {
    newSizes[i] = aSizes[i];
    newAutos[i] = aAutos[i];
    newFrs[i] = aFrs[i];
    newMins[i] = aMins[i];
    newMaxs[i] = aMaxs[i];
  }
  for (; i < aNewCount; i++) {
    if (aPat.count > 0) {
      PRInt32 offset = i - aPat.explicitCount;
      PRInt32 p = offset >= 0 ? (offset % aPat.count) : 0;
      newSizes[i] = aPat.sizes[p];
      newAutos[i] = aPat.autos[p];
      newFrs[i] = aPat.frs[p];
      newMins[i] = aPat.mins[p];
      newMaxs[i] = aPat.maxs[p];
    } else {
      newSizes[i] = 0;
      newAutos[i] = PR_TRUE;
      newFrs[i] = 0.0f;
      newMins[i] = -1;
      newMaxs[i] = -1;
    }
  }
  delete[] aSizes;
  delete[] aAutos;
  delete[] aFrs;
  delete[] aMins;
  delete[] aMaxs;
  aSizes = newSizes;
  aAutos = newAutos;
  aFrs = newFrs;
  aMins = newMins;
  aMaxs = newMaxs;
  aCount = aNewCount;
  return PR_TRUE;
}

/* Collapse empty repeat(auto-fit, ...) tracks after Pass 1b placement so
   unused tracks and their gutters do not consume grid space. */
static void
RZCollapseEmptyAutoFitTracks(PRInt32& aCount, nscoord* aSizes, PRBool* aAutos,
                             float* aFrs, nscoord* aMins, nscoord* aMaxs,
                             const PRBool* aAutoFit, PRInt32 aAutoFitLen,
                             const nsVoidArray& aItems, PRBool aIsRow)
{
  if (!aAutoFit || aAutoFitLen <= 0 || aCount <= 1) {
    return;
  }
  PRInt32 k;
  PRBool hasAutoFit = PR_FALSE;
  for (k = 0; k < aAutoFitLen && k < aCount; k++) {
    if (aAutoFit[k]) {
      hasAutoFit = PR_TRUE;
      break;
    }
  }
  if (!hasAutoFit) {
    return;
  }
  PRBool* occupied = new PRBool[aCount];
  if (!occupied) {
    return;
  }
  for (k = 0; k < aCount; k++) {
    occupied[k] = PR_FALSE;
  }
  PRInt32 i, nItems = aItems.Count();
  for (i = 0; i < nItems; i++) {
    RZGridItem* it = NS_STATIC_CAST(RZGridItem*, aItems.ElementAt(i));
    PRInt32 start = aIsRow ? it->rowStart : it->colStart;
    PRInt32 span = aIsRow ? it->rowSpan : it->colSpan;
    PRInt32 s;
    for (s = 0; s < span; s++) {
      PRInt32 idx = start + s;
      if (idx >= 0 && idx < aCount) {
        occupied[idx] = PR_TRUE;
      }
    }
  }
  PRInt32 keptCount = 0;
  for (k = 0; k < aCount; k++) {
    if (!(k < aAutoFitLen && aAutoFit[k] && !occupied[k])) {
      keptCount++;
    }
  }
  if (keptCount == aCount) {
    delete[] occupied;
    return;
  }
  if (keptCount == 0) {
    /* Keep one zero-sized track so track count remains >= 1. */
    aSizes[0] = 0;
    aAutos[0] = PR_FALSE;
    aFrs[0] = 0.0f;
    aMins[0] = -1;
    aMaxs[0] = -1;
    aCount = 1;
    delete[] occupied;
    return;
  }
  PRInt32 oldCount = aCount;
  PRInt32* remap = new PRInt32[oldCount];
  if (!remap) {
    delete[] occupied;
    return;
  }
  PRInt32 dst = 0;
  for (k = 0; k < oldCount; k++) {
    remap[k] = dst;
    if (!(k < aAutoFitLen && aAutoFit[k] && !occupied[k])) {
      aSizes[dst] = aSizes[k];
      aAutos[dst] = aAutos[k];
      aFrs[dst] = aFrs[k];
      aMins[dst] = aMins[k];
      aMaxs[dst] = aMaxs[k];
      dst++;
    }
  }
  aCount = dst;
  for (i = 0; i < nItems; i++) {
    RZGridItem* it = NS_STATIC_CAST(RZGridItem*, aItems.ElementAt(i));
    if (aIsRow) {
      if (it->rowStart >= 0 && it->rowStart < oldCount) {
        it->rowStart = remap[it->rowStart];
      }
    } else {
      if (it->colStart >= 0 && it->colStart < oldCount) {
        it->colStart = remap[it->colStart];
      }
    }
  }
  delete[] remap;
  delete[] occupied;
}

struct RZGridOccupancy {
  PRInt32  mCols;
  PRInt32  mRows;
  PRUint8* mCells;

  RZGridOccupancy() : mCols(0), mRows(0), mCells(nsnull) {}
  ~RZGridOccupancy() { delete[] mCells; }

  PRBool IsFree(PRInt32 aCol, PRInt32 aColSpan,
                PRInt32 aRow, PRInt32 aRowSpan) const {
    PRInt32 rEnd = aRow + aRowSpan;
    PRInt32 cEnd = aCol + aColSpan;
    PRInt32 r, c;
    for (r = aRow; r < rEnd; r++) {
      if (r >= mRows) continue;
      for (c = aCol; c < cEnd; c++) {
        if (c >= mCols) continue;
        if (mCells[r * mCols + c] != 0) {
          return PR_FALSE;
        }
      }
    }
    return PR_TRUE;
  }

  void Occupy(PRInt32 aCol, PRInt32 aColSpan,
              PRInt32 aRow, PRInt32 aRowSpan) {
    static const PRInt32 kMaxGridTrack = 10000;
    static const PRUint32 kMaxGridCells = 4U * 1024U * 1024U;
    if (aCol < 0 || aRow < 0 || aColSpan <= 0 || aRowSpan <= 0) {
      return;
    }
    if (aCol >= kMaxGridTrack || aRow >= kMaxGridTrack) {
      return;
    }
    if (aColSpan > kMaxGridTrack - aCol) {
      aColSpan = kMaxGridTrack - aCol;
    }
    if (aRowSpan > kMaxGridTrack - aRow) {
      aRowSpan = kMaxGridTrack - aRow;
    }
    PRInt32 needCols = aCol + aColSpan;
    PRInt32 needRows = aRow + aRowSpan;
    if (needCols > mCols || needRows > mRows) {
      PRInt32 newCols = needCols > mCols ? needCols : mCols;
      PRInt32 newRows = needRows > mRows ? needRows : mRows;
      PRUint32 uNewCols = NS_STATIC_CAST(PRUint32, newCols);
      PRUint32 uNewRows = NS_STATIC_CAST(PRUint32, newRows);
      if (uNewCols == 0 || uNewRows == 0 ||
          uNewCols > PR_UINT32_MAX / uNewRows) {
        return;
      }
      PRUint32 totalCells = uNewCols * uNewRows;
      if (totalCells > kMaxGridCells) {
        return;
      }
      PRUint8* next = new PRUint8[totalCells];
      if (!next) {
        return;
      }
      memset(next, 0, NS_STATIC_CAST(size_t, totalCells));
      PRInt32 r, c;
      for (r = 0; r < mRows; r++) {
        for (c = 0; c < mCols; c++) {
          next[NS_STATIC_CAST(PRUint32, r) * uNewCols +
               NS_STATIC_CAST(PRUint32, c)] =
            mCells[NS_STATIC_CAST(PRUint32, r) * NS_STATIC_CAST(PRUint32, mCols) +
                   NS_STATIC_CAST(PRUint32, c)];
        }
      }
      delete[] mCells;
      mCells = next;
      mCols = newCols;
      mRows = newRows;
    }
    if (needCols > mCols || needRows > mRows) {
      return;
    }
    PRInt32 r, c;
    for (r = aRow; r < needRows; r++) {
      for (c = aCol; c < needCols; c++) {
        mCells[NS_STATIC_CAST(PRUint32, r) * NS_STATIC_CAST(PRUint32, mCols) +
               NS_STATIC_CAST(PRUint32, c)] = 1;
      }
    }
  }
};

static PRUint8
RZMapJustifyItemsToSelf(PRUint8 aJustifyItems)
{
  switch (aJustifyItems) {
    case NS_STYLE_JUSTIFY_ITEMS_STRETCH:    return NS_STYLE_JUSTIFY_SELF_STRETCH;
    case NS_STYLE_JUSTIFY_ITEMS_FLEX_START: return NS_STYLE_JUSTIFY_SELF_FLEX_START;
    case NS_STYLE_JUSTIFY_ITEMS_FLEX_END:   return NS_STYLE_JUSTIFY_SELF_FLEX_END;
    case NS_STYLE_JUSTIFY_ITEMS_CENTER:     return NS_STYLE_JUSTIFY_SELF_CENTER;
    case NS_STYLE_JUSTIFY_ITEMS_BASELINE:   return NS_STYLE_JUSTIFY_SELF_BASELINE;
    case NS_STYLE_JUSTIFY_ITEMS_START:      return NS_STYLE_JUSTIFY_SELF_START;
    case NS_STYLE_JUSTIFY_ITEMS_END:        return NS_STYLE_JUSTIFY_SELF_END;
    case NS_STYLE_JUSTIFY_ITEMS_LEFT:       return NS_STYLE_JUSTIFY_SELF_LEFT;
    case NS_STYLE_JUSTIFY_ITEMS_RIGHT:      return NS_STYLE_JUSTIFY_SELF_RIGHT;
    default:                                return NS_STYLE_JUSTIFY_SELF_NORMAL;
  }
}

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
    default:                              return NS_STYLE_ALIGN_SELF_STRETCH;
  }
}

enum RZContentAlignKind {
  eRZContentAlign_Start = 0,
  eRZContentAlign_End,
  eRZContentAlign_Center,
  eRZContentAlign_SpaceBetween,
  eRZContentAlign_SpaceAround,
  eRZContentAlign_SpaceEvenly
};

static RZContentAlignKind
RZNormalizeContentAlign(PRUint8 aVal, PRBool aIsAlignContent)
{
  if (aIsAlignContent) {
    switch (aVal) {
      case NS_STYLE_ALIGN_CONTENT_FLEX_END:      return eRZContentAlign_End;
      case NS_STYLE_ALIGN_CONTENT_CENTER:        return eRZContentAlign_Center;
      case NS_STYLE_ALIGN_CONTENT_SPACE_BETWEEN: return eRZContentAlign_SpaceBetween;
      case NS_STYLE_ALIGN_CONTENT_SPACE_AROUND:  return eRZContentAlign_SpaceAround;
      case NS_STYLE_ALIGN_CONTENT_SPACE_EVENLY:  return eRZContentAlign_SpaceEvenly;
      default:                                   return eRZContentAlign_Start;
    }
  }
  switch (aVal) {
    case NS_STYLE_JUSTIFY_CONTENT_FLEX_END:
    case NS_STYLE_JUSTIFY_CONTENT_END:           return eRZContentAlign_End;
    case NS_STYLE_JUSTIFY_CONTENT_CENTER:        return eRZContentAlign_Center;
    case NS_STYLE_JUSTIFY_CONTENT_SPACE_BETWEEN: return eRZContentAlign_SpaceBetween;
    case NS_STYLE_JUSTIFY_CONTENT_SPACE_AROUND:  return eRZContentAlign_SpaceAround;
    case NS_STYLE_JUSTIFY_CONTENT_SPACE_EVENLY:  return eRZContentAlign_SpaceEvenly;
    default:                                     return eRZContentAlign_Start;
  }
}

static void
RZComputeContentAlignment(PRBool aIsDefinite, nscoord aAvail,
                          PRInt32 aCount, const nscoord* aSizes,
                          nscoord aGap, PRUint8 aAlignVal,
                          PRBool aIsAlignContent,
                          nscoord& aStartOffset, nscoord& aExtraGap)
{
  aStartOffset = 0;
  aExtraGap = 0;
  if (!aIsDefinite || aCount <= 0 || !aSizes) {
    return;
  }
  nscoord total = aGap * (aCount - 1);
  PRInt32 idx;
  for (idx = 0; idx < aCount; idx++) {
    total += aSizes[idx];
  }
  nscoord freeSpace = aAvail - total;
  RZContentAlignKind kind = RZNormalizeContentAlign(aAlignVal, aIsAlignContent);
  switch (kind) {
    case eRZContentAlign_End:
      aStartOffset = freeSpace;
      break;
    case eRZContentAlign_Center:
      aStartOffset = freeSpace / 2;
      break;
    case eRZContentAlign_SpaceBetween:
      if (freeSpace > 0 && aCount > 1) {
        aExtraGap = freeSpace / (aCount - 1);
      }
      break;
    case eRZContentAlign_SpaceAround:
      if (freeSpace > 0) {
        aExtraGap = freeSpace / aCount;
        aStartOffset = aExtraGap / 2;
      }
      break;
    case eRZContentAlign_SpaceEvenly:
      if (freeSpace > 0) {
        aExtraGap = freeSpace / (aCount + 1);
        aStartOffset = aExtraGap;
      }
      break;
    default:
      break;
  }
}

static nscoord
RZComputeItemAlignOffset(nscoord aCellSize, nscoord aItemSize,
                         PRUint8 aAlign, PRBool aIsRow, PRBool aIsRTL)
{
  nscoord freeSpace = aCellSize - aItemSize;
  if (aIsRow) {
    if (aAlign == NS_STYLE_ALIGN_SELF_CENTER) {
      return freeSpace / 2;
    }
    if (aAlign == NS_STYLE_ALIGN_SELF_END ||
        aAlign == NS_STYLE_ALIGN_SELF_FLEX_END) {
      return freeSpace;
    }
    return 0;
  }
  if (aAlign == NS_STYLE_JUSTIFY_SELF_CENTER) {
    return freeSpace / 2;
  }
  if (aAlign == NS_STYLE_JUSTIFY_SELF_LEFT) {
    return 0;
  }
  if (aAlign == NS_STYLE_JUSTIFY_SELF_RIGHT) {
    return freeSpace;
  }
  if (aAlign == NS_STYLE_JUSTIFY_SELF_END ||
      aAlign == NS_STYLE_JUSTIFY_SELF_FLEX_END) {
    return aIsRTL ? 0 : freeSpace;
  }
  return aIsRTL ? freeSpace : 0;
}

/* Resolve a CSS length value (px, rem, em, fixed length, viewport, or 0)
   into app units.  Returns PR_TRUE if resolved, PR_FALSE otherwise. */
static PRBool
RZResolveLength(nsPresContext* aPresContext, nsStyleContext* aStyleContext,
                const nsCSSValue& aValue, nscoord& aOut)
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
  if (eCSSUnit_RootEM == unit) {
    nscoord rootSize = 0;
    if (aStyleContext) {
      nsStyleContext* root = aStyleContext;
      while (root->GetParent()) {
        root = root->GetParent();
      }
      rootSize = root->GetStyleFont()->mFont.size;
    } else {
      rootSize = aPresContext->GetDefaultFont(kPresContext_DefaultVariableFont_ID)->size;
    }
    aOut = NSToCoordRound(aValue.GetFloatValue() * (float)rootSize);
    return PR_TRUE;
  }
  if (eCSSUnit_EM == unit || eCSSUnit_Char == unit ||
      eCSSUnit_EN == unit || eCSSUnit_XHeight == unit) {
    nscoord fontSize = aStyleContext
      ? aStyleContext->GetStyleFont()->mFont.size
      : aPresContext->GetDefaultFont(kPresContext_DefaultVariableFont_ID)->size;
    float mult = (eCSSUnit_EN == unit || eCSSUnit_XHeight == unit) ? 0.5f : 1.0f;
    aOut = NSToCoordRound(aValue.GetFloatValue() * (float)fontSize * mult);
    return PR_TRUE;
  }
  if (eCSSUnit_ViewportWidth == unit) {
    nsRect vis = aPresContext->GetVisibleArea();
    aOut = NSToCoordRound((float)vis.width * (aValue.GetFloatValue() / 100.0f));
    return PR_TRUE;
  }
  if (eCSSUnit_ViewportHeight == unit) {
    nsRect vis = aPresContext->GetVisibleArea();
    aOut = NSToCoordRound((float)vis.height * (aValue.GetFloatValue() / 100.0f));
    return PR_TRUE;
  }
  if (eCSSUnit_ViewportMin == unit || eCSSUnit_ViewportMax == unit) {
    nsRect vis = aPresContext->GetVisibleArea();
    nscoord dim = (eCSSUnit_ViewportMin == unit)
      ? PR_MIN(vis.width, vis.height)
      : PR_MAX(vis.width, vis.height);
    aOut = NSToCoordRound((float)dim * (aValue.GetFloatValue() / 100.0f));
    return PR_TRUE;
  }
  return PR_FALSE;
}

/* Parse a serialized "fit-content(<number><unit>)" string into app units.
   Returns PR_TRUE if resolved, PR_FALSE otherwise. */
static PRBool
RZResolveFitContent(nsPresContext* aPresContext, nsStyleContext* aStyleContext,
                    const nsAString& aStr, nscoord aAvailable,
                    PRBool aAvailableDefinite, nscoord& aOut)
{
  if (!StringBeginsWith(aStr, NS_LITERAL_STRING("fit-content(")) ||
      aStr.Length() < 14 ||
      !StringEndsWith(aStr, NS_LITERAL_STRING(")"))) {
    return PR_FALSE;
  }
  nsAutoString inner(Substring(aStr, 12, aStr.Length() - 13));
  NS_ConvertUTF16toUTF8 utf8(inner);
  const char* p = utf8.get();
  char* endp = nsnull;
  double num = strtod(p, &endp);
  if (!endp || endp == p) {
    return PR_FALSE;
  }
  nsCAutoString unitStr(endp);
  if (unitStr.EqualsLiteral("%")) {
    if (!aAvailableDefinite) {
      return PR_FALSE;
    }
    aOut = (nscoord)((float)aAvailable * ((float)num / 100.0f));
    return PR_TRUE;
  }
  nsCSSValue val;
  if (unitStr.EqualsLiteral("px") || unitStr.IsEmpty()) {
    val.SetFloatValue((float)num, eCSSUnit_Pixel);
  } else if (unitStr.EqualsLiteral("rem")) {
    val.SetFloatValue((float)num, eCSSUnit_RootEM);
  } else if (unitStr.EqualsLiteral("em")) {
    val.SetFloatValue((float)num, eCSSUnit_EM);
  } else if (unitStr.EqualsLiteral("vw")) {
    val.SetFloatValue((float)num, eCSSUnit_ViewportWidth);
  } else if (unitStr.EqualsLiteral("vh")) {
    val.SetFloatValue((float)num, eCSSUnit_ViewportHeight);
  } else if (unitStr.EqualsLiteral("pt")) {
    val.SetFloatValue((float)num, eCSSUnit_Point);
  } else if (unitStr.EqualsLiteral("pc")) {
    val.SetFloatValue((float)num, eCSSUnit_Pica);
  } else if (unitStr.EqualsLiteral("in")) {
    val.SetFloatValue((float)num, eCSSUnit_Inch);
  } else if (unitStr.EqualsLiteral("cm")) {
    val.SetFloatValue((float)num, eCSSUnit_Centimeter);
  } else if (unitStr.EqualsLiteral("mm")) {
    val.SetFloatValue((float)num, eCSSUnit_Millimeter);
  } else {
    return PR_FALSE;
  }
  return RZResolveLength(aPresContext, aStyleContext, val, aOut);
}

/* Resolve a CSS math function (calc/min/max/clamp) in a grid track, gap,
   or minmax bound into non-negative app units. */
static PRBool
RZResolveMathTrack(nsPresContext* aPresContext, nsStyleContext* aStyleContext,
                   const nsCSSValue& aValue, nscoord aAvailable,
                   PRBool aAvailableDefinite, nscoord& aOut)
{
  if (!nsLayoutUtils::RZIsCSSMathValue(aValue)) {
    return PR_FALSE;
  }
  double twips = 0.0;
  if (!nsLayoutUtils::RZEvalMathValue(aValue, aStyleContext, aPresContext,
                                      (double)aAvailable, aAvailableDefinite,
                                      twips)) {
    return PR_FALSE;
  }
  nscoord res = NSToCoordRound((float)twips);
  if (res < 0) res = 0;
  aOut = res;
  return PR_TRUE;
}

/* Resolve a gap value (length or percent) to app units; anything else
   (normal/auto keywords) is zero. */
static nscoord
RZResolveGap(nsPresContext* aPresContext, nsStyleContext* aStyleContext,
             const nsCSSValue& aValue, nscoord aAvailable,
             PRBool aAvailableDefinite)
{
  if (eCSSUnit_Percent == aValue.GetUnit() && aAvailableDefinite) {
    return (nscoord)((float)aAvailable * aValue.GetPercentValue());
  }
  nscoord len = 0;
  if (RZResolveMathTrack(aPresContext, aStyleContext, aValue, aAvailable,
                         aAvailableDefinite, len)) {
    return len;
  }
  if (RZResolveLength(aPresContext, aStyleContext, aValue, len)) {
    return len;
  }
  return 0;
}

/* Resolve one minmax() bound (px/rem/length/percent/fr/fit-content/keyword)
   to app units.  Returns -1 when the bound is content-based (auto,
   min-content, max-content) or unresolvable (percent of an indefinite
   available size, or an fr bound on the min side); a nonzero aFrOut marks
   an fr bound. */
static nscoord
RZResolveMinmaxBound(nsPresContext* aPresContext, nsStyleContext* aStyleContext,
                     const nsCSSValue& aValue, nscoord aAvailable,
                     PRBool aAvailableDefinite, float& aFrOut)
{
  aFrOut = 0.0f;
  if (eCSSUnit_Percent == aValue.GetUnit() && aAvailableDefinite) {
    return (nscoord)((float)aAvailable * aValue.GetPercentValue());
  }
  if (eCSSUnit_Proportional == aValue.GetUnit()) {
    aFrOut = aValue.GetFloatValue();
    if (aFrOut < 0.0f) aFrOut = 0.0f;
    return -1;
  }
  nscoord len = 0;
  if (RZResolveMathTrack(aPresContext, aStyleContext, aValue, aAvailable,
                         aAvailableDefinite, len)) {
    return len;
  }
  if (RZResolveLength(aPresContext, aStyleContext, aValue, len)) {
    return len;
  }
  if (eCSSUnit_String == aValue.GetUnit()) {
    nsAutoString s;
    aValue.GetStringValue(s);
    if (RZResolveFitContent(aPresContext, aStyleContext, s, aAvailable,
                            aAvailableDefinite, len)) {
      return len;
    }
  }
  return -1;
}

/* Resolve a grid-template track list (an eCSSUnit_Array of px/percent/fr/
   keyword items, as parsed by cards 030/032/145) into concrete track sizes
   in app units.  Returns a newly allocated array of aCount sizes plus
   parallel "auto" flags, fr weights, and minmax floor/cap bounds (-1 = no
   bound; fr tracks are marked auto here and receive their final size from
   the caller after auto tracks are measured).
   Handles repeat(auto-fill|auto-fit, ...) and minmax(...) markers produced
   by the parser.
   Returns nsnull when the property has no explicit track list. */
static nscoord*
RZResolveTracks(nsPresContext* aPresContext, nsStyleContext* aStyleContext,
                const nsCSSValue& aValue, nscoord aAvailable,
                PRBool aAvailableDefinite, nscoord aGap, PRInt32& aCount,
                PRBool*& aIsAuto, float*& aFr, nscoord*& aMin, nscoord*& aMax,
                PRBool** aAutoFitOut)
{
  aCount = 0;
  aIsAuto = nsnull;
  aFr = nsnull;
  aMin = nsnull;
  aMax = nsnull;
  if (aAutoFitOut) {
    *aAutoFitOut = nsnull;
  }
  if (aValue.GetUnit() != eCSSUnit_Array) {
    return nsnull;
  }
  nsCSSValue::Array* arr = aValue.GetArrayValue();
  if (!arr) {
    return nsnull;
  }
  PRUint32 n = arr->Count();
  if (0 == n) {
    return nsnull;
  }

  /* First expand the raw item list into a working list, expanding
     repeat(auto-fill/auto-fit, ...) markers against the available size. */
  nsVoidArray work;
  nsVoidArray workAutoFit;
  PRUint32 i;
  for (i = 0; i < n; i++) {
    const nsCSSValue& v = arr->Item((PRUint16)i);
    if (eCSSUnit_String == v.GetUnit()) {
      nsAutoString s;
      v.GetStringValue(s);
      if (s.EqualsLiteral("rz-minmax")) {
        /* RetroZilla (card 145): minmax(min, max) is stored as the marker
           followed by the two bounds; pack the bounds into a 2-item array */
        if (i + 2 < n) {
          nsCSSValue::Array* mm = nsCSSValue::Array::Create(2);
          if (mm) {
            mm->Item(0) = arr->Item((PRUint16)(i + 1));
            mm->Item(1) = arr->Item((PRUint16)(i + 2));
            nsCSSValue* mmv = new nsCSSValue();
            if (mmv) {
              /* SetArrayValue AddRefs the array; the nsCSSValue owns it */
              mmv->SetArrayValue(mm, eCSSUnit_Array);
              work.AppendElement(mmv);
              workAutoFit.AppendElement(nsnull);
            } else {
              mm->Release();
            }
          }
          i += 2; /* skip the two bounds; loop increment moves past them */
        } else {
          /* malformed minmax: treat as a plain auto track */
          work.AppendElement(new nsCSSValue(v));
          workAutoFit.AppendElement(nsnull);
        }
        continue;
      }
      if (s.Length() > 8 && Substring(s, 0, 8).EqualsLiteral("rz-line:")) {
        /* RetroZilla: named grid line marker; no track is created for it.
           The frame collects the names separately (RZCollectLineNames). */
        continue;
      }
      if (s.EqualsLiteral("rz-auto-fill") || s.EqualsLiteral("rz-auto-fit")) {
        if (i + 1 >= n) {
          continue;
        }
        PRBool isAutoFit = s.EqualsLiteral("rz-auto-fit");
        /* Compute the repetition size per CSS Grid 7.2.3.2 using definite
           max (or min when max is indefinite/fr) and resolved track lengths. */
        nscoord patternSize = 0;
        PRInt32 patTracks = 0;
        PRUint32 p;
        for (p = i + 1; p < n; p++) {
          const nsCSSValue& pv = arr->Item((PRUint16)p);
          if (eCSSUnit_String == pv.GetUnit()) {
            nsAutoString ps;
            pv.GetStringValue(ps);
            if (ps.Length() > 8 && Substring(ps, 0, 8).EqualsLiteral("rz-line:")) {
              continue;
            }
            if (ps.EqualsLiteral("rz-minmax") && p + 2 < n) {
              const nsCSSValue& minV = arr->Item((PRUint16)(p + 1));
              const nsCSSValue& maxV = arr->Item((PRUint16)(p + 2));
              float minFr = 0.0f, maxFr = 0.0f;
              nscoord minB = RZResolveMinmaxBound(aPresContext, aStyleContext, minV,
                                                  aAvailable, aAvailableDefinite, minFr);
              nscoord maxB = RZResolveMinmaxBound(aPresContext, aStyleContext, maxV,
                                                  aAvailable, aAvailableDefinite, maxFr);
              if (maxFr <= 0.0f && maxB >= 0) {
                patternSize += maxB;
              } else if (minB >= 0) {
                patternSize += minB;
              }
              patTracks++;
              p += 2;
              continue;
            }
          }
          nscoord patLen = 0;
          if (eCSSUnit_Percent == pv.GetUnit() && aAvailableDefinite) {
            patternSize += (nscoord)((float)aAvailable * pv.GetPercentValue());
          }
          else if (RZResolveMathTrack(aPresContext, aStyleContext, pv,
                                      aAvailable, aAvailableDefinite, patLen)) {
            patternSize += patLen;
          }
          else if (RZResolveLength(aPresContext, aStyleContext, pv, patLen)) {
            patternSize += patLen;
          }
          patTracks++;
        }
        PRInt32 reps = 1;
        if (aAvailableDefinite && patternSize > 0 && patTracks > 0) {
          nscoord unit = patternSize + patTracks * aGap;
          if (unit > 0) {
            reps = (PRInt32)((aAvailable + aGap) / unit);
            if (reps < 1) reps = 1;
          }
        }
        PRInt32 r;
        for (r = 0; r < reps; r++) {
          for (p = i + 1; p < n; p++) {
            const nsCSSValue& pv = arr->Item((PRUint16)p);
            if (eCSSUnit_String == pv.GetUnit()) {
              nsAutoString ps;
              pv.GetStringValue(ps);
              if (ps.Length() > 8 && Substring(ps, 0, 8).EqualsLiteral("rz-line:")) {
                continue;
              }
              if (ps.EqualsLiteral("rz-minmax") && p + 2 < n) {
                nsCSSValue::Array* mm = nsCSSValue::Array::Create(2);
                if (mm) {
                  mm->Item(0) = arr->Item((PRUint16)(p + 1));
                  mm->Item(1) = arr->Item((PRUint16)(p + 2));
                  nsCSSValue* mmv = new nsCSSValue();
                  if (mmv) {
                    mmv->SetArrayValue(mm, eCSSUnit_Array);
                    work.AppendElement(mmv);
                    workAutoFit.AppendElement(isAutoFit ? (void*)1 : nsnull);
                  } else {
                    mm->Release();
                  }
                }
                p += 2;
                continue;
              }
            }
            work.AppendElement(new nsCSSValue(pv));
            workAutoFit.AppendElement(isAutoFit ? (void*)1 : nsnull);
          }
        }
        i = n; /* skip the pattern; loop terminates */
        continue;
      }
    }
    work.AppendElement(new nsCSSValue(v));
    workAutoFit.AppendElement(nsnull);
  }

  PRInt32 count = work.Count();
  if (0 == count) {
    return nsnull;
  }
  nscoord* sizes = new nscoord[count];
  PRBool* autos = new PRBool[count];
  float* frs = new float[count];
  nscoord* mins = new nscoord[count];
  nscoord* maxs = new nscoord[count];
  PRBool* autoFits = aAutoFitOut ? new PRBool[count] : nsnull;
  if (!sizes || !autos || !frs || !mins || !maxs || (aAutoFitOut && !autoFits)) {
    delete[] sizes;
    delete[] autos;
    delete[] frs;
    delete[] mins;
    delete[] maxs;
    delete[] autoFits;
    PRInt32 j;
    for (j = 0; j < count; j++) {
      delete NS_STATIC_CAST(nsCSSValue*, work.ElementAt(j));
    }
    return nsnull;
  }
  if (autoFits) {
    for (i = 0; i < (PRUint32)count; i++) {
      autoFits[i] = (workAutoFit.ElementAt(i) != nsnull) ? PR_TRUE : PR_FALSE;
    }
  }
  for (i = 0; i < (PRUint32)count; i++) {
    const nsCSSValue& v = *NS_STATIC_CAST(nsCSSValue*, work.ElementAt(i));
    if (nsLayoutUtils::RZIsCSSMathValue(v)) {
      nscoord mathLen = 0;
      if (RZResolveMathTrack(aPresContext, aStyleContext, v, aAvailable,
                             aAvailableDefinite, mathLen)) {
        sizes[i] = mathLen;
        autos[i] = PR_FALSE;
      } else {
        sizes[i] = 0;
        autos[i] = PR_TRUE;
      }
      frs[i] = 0.0f;
      mins[i] = -1;
      maxs[i] = -1;
      continue;
    }
    if (eCSSUnit_Array == v.GetUnit() && v.GetArrayValue() &&
        2 == v.GetArrayValue()->Count()) {
      /* RetroZilla (card 145): minmax(min, max) packed as a 2-item array.
         Content-sized (auto) track with a floor from the min bound and a
         cap from the max bound; an fr max turns the track into an fr track
         floored at the min bound. */
      const nsCSSValue& minV = v.GetArrayValue()->Item(0);
      const nsCSSValue& maxV = v.GetArrayValue()->Item(1);
      float minFr = 0.0f, maxFr = 0.0f;
      nscoord minB = RZResolveMinmaxBound(aPresContext, aStyleContext, minV,
                                          aAvailable, aAvailableDefinite, minFr);
      nscoord maxB = RZResolveMinmaxBound(aPresContext, aStyleContext, maxV,
                                          aAvailable, aAvailableDefinite, maxFr);
      sizes[i] = 0;
      autos[i] = PR_TRUE;
      frs[i] = maxFr;
      mins[i] = minB;
      maxs[i] = maxFr > 0.0f ? -1 : maxB;
      continue;
    }
    nscoord resolvedLen = 0;
    if (RZResolveLength(aPresContext, aStyleContext, v, resolvedLen)) {
      sizes[i] = resolvedLen;
      autos[i] = PR_FALSE;
      frs[i] = 0.0f;
      mins[i] = -1;
      maxs[i] = -1;
      continue;
    }
    if (eCSSUnit_Percent == v.GetUnit()) {
      if (aAvailableDefinite) {
        /* GetPercentValue() returns the fraction (e.g. 0.5 for 50%) */
        sizes[i] = (nscoord)((float)aAvailable * v.GetPercentValue());
        autos[i] = PR_FALSE;
      }
      else {
        sizes[i] = 0;
        autos[i] = PR_TRUE;
      }
      frs[i] = 0.0f;
    }
    else if (eCSSUnit_Proportional == v.GetUnit()) {
      /* fr track: final size assigned by the caller after auto measurement */
      sizes[i] = 0;
      autos[i] = PR_TRUE;
      frs[i] = v.GetFloatValue();
      if (frs[i] < 0.0f) frs[i] = 0.0f;
    }
    else if (eCSSUnit_String == v.GetUnit()) {
      nsAutoString str;
      v.GetStringValue(str);
      nscoord fitCap = 0;
      if (RZResolveFitContent(aPresContext, aStyleContext, str, aAvailable,
                              aAvailableDefinite, fitCap)) {
        sizes[i] = 0;
        autos[i] = PR_TRUE;
        frs[i] = 0.0f;
        mins[i] = 0;
        maxs[i] = fitCap;
        continue;
      }
      /* min-content / max-content and other string tokens */
      sizes[i] = 0;
      autos[i] = PR_TRUE;
      frs[i] = 0.0f;
    }
    else {
      /* auto and other keywords */
      sizes[i] = 0;
      autos[i] = PR_TRUE;
      frs[i] = 0.0f;
    }
    mins[i] = -1;
    maxs[i] = -1;
  }
  PRInt32 j;
  for (j = 0; j < count; j++) {
    delete NS_STATIC_CAST(nsCSSValue*, work.ElementAt(j));
  }
  aCount = count;
  aIsAuto = autos;
  aFr = frs;
  aMin = mins;
  aMax = maxs;
  if (aAutoFitOut) {
    *aAutoFitOut = autoFits;
  }
  return sizes;
}

/* RetroZilla: a named grid line collected from a track list ([name]
   markers).  mLine is the 1-based line number the name refers to. */
struct RZGridLineName {
  nsAutoString mName;
  PRInt32 mLine;
};

/* Collect named grid lines from a raw grid-template track list value
   (an eCSSUnit_Array containing "rz-line:<name>" string markers produced by
   the parser).  aNames receives heap-allocated RZGridLineName items. */
static void
RZCollectLineNames(const nsCSSValue& aValue, nsVoidArray& aNames)
{
  if (aValue.GetUnit() != eCSSUnit_Array) {
    return;
  }
  nsCSSValue::Array* arr = aValue.GetArrayValue();
  if (!arr) {
    return;
  }
  PRUint32 n = arr->Count();
  PRInt32 track = 0; /* number of track items seen so far */
  PRUint32 i;
  for (i = 0; i < n; i++) {
    const nsCSSValue& v = arr->Item((PRUint16)i);
    if (eCSSUnit_String == v.GetUnit()) {
      nsAutoString s;
      v.GetStringValue(s);
      if (s.Length() > 8 && Substring(s, 0, 8).EqualsLiteral("rz-line:")) {
        RZGridLineName* ln = new RZGridLineName;
        if (ln) {
          ln->mName = Substring(s, 8, s.Length() - 8);
          ln->mLine = track + 1;
          aNames.AppendElement(ln);
        }
        continue;
      }
      if (s.EqualsLiteral("rz-minmax")) {
        /* minmax marker consumes one track plus two bound values */
        track++;
        i += 2;
        continue;
      }
      if (s.EqualsLiteral("rz-auto-fill") || s.EqualsLiteral("rz-auto-fit")) {
        /* the pattern follows; count each pattern item once */
        PRInt32 p;
        for (p = (PRInt32)(i + 1); p < (PRInt32)n; p++) {
          track++;
        }
        i = n; /* skip the pattern */
        continue;
      }
    }
    track++;
  }
}

/* Resolve a named grid line to a 1-based line number.  Returns PR_FALSE
   when the name is unknown. */
static PRBool
RZResolveLineName(const nsAString& aName, nsVoidArray* aLineNames,
                  PRInt32& aLine)
{
  if (! aLineNames) {
    return PR_FALSE;
  }
  PRInt32 i, count = aLineNames->Count();
  for (i = 0; i < count; i++) {
    RZGridLineName* ln = NS_STATIC_CAST(RZGridLineName*, aLineNames->ElementAt(i));
    if (ln && ln->mName == aName) {
      aLine = ln->mLine;
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

/* Parse a grid-column / grid-row value (an eCSSUnit_Array of integer line
   numbers, named lines (strings), the NS_GRID_LINE_SEP '/' separator, and
   'span N', as parsed by card 030) into a 0-based start index and span.
   Line numbers are 1-based; negative numbers count from the end.  aIsAuto
   is PR_TRUE when no start line was given (auto-placement). */
static void
RZParsePlacement(const nsCSSValue& aValue, PRInt32 aTrackCount,
                 PRInt32& aStart, PRInt32& aSpan, PRBool& aIsAuto,
                 nsVoidArray* aLineNames = nsnull)
{
  aStart = 0;
  aSpan = 1;
  aIsAuto = PR_TRUE;
  if (aTrackCount < 1) {
    aTrackCount = 1;
  }
  if (aValue.GetUnit() != eCSSUnit_Array) {
    return;
  }
  nsCSSValue::Array* arr = aValue.GetArrayValue();
  if (!arr) {
    return;
  }
  PRUint32 n = arr->Count();
  PRInt32 startLine = 0, endLine = 0, spanN = 1;
  nsAutoString startName, endName;
  PRBool haveStart = PR_FALSE, haveSep = PR_FALSE;
  PRBool haveEnd = PR_FALSE, haveSpan = PR_FALSE, needSpanNum = PR_FALSE;
  PRBool haveStartName = PR_FALSE, haveEndName = PR_FALSE;
  PRUint32 i;
  for (i = 0; i < n; i++) {
    const nsCSSValue& v = arr->Item((PRUint16)i);
    if (eCSSUnit_Integer == v.GetUnit()) {
      PRInt32 line = v.GetIntValue();
      if (line > 10000) line = 10000;
      else if (line < -10000) line = -10000;
      if (needSpanNum) {
        spanN = line;
        needSpanNum = PR_FALSE;
      }
      else if (!haveStart && !haveStartName && !haveSep) {
        startLine = line;
        haveStart = PR_TRUE;
      }
      else if (haveSep && !haveEnd && !haveEndName) {
        endLine = line;
        haveEnd = PR_TRUE;
      }
    }
    else if (eCSSUnit_String == v.GetUnit()) {
      /* RetroZilla: named grid line (custom-ident) */
      nsAutoString s;
      v.GetStringValue(s);
      if (needSpanNum) {
        /* span <custom-ident> is not supported; ignore the name */
        needSpanNum = PR_FALSE;
      }
      else if (!haveStart && !haveStartName && !haveSep) {
        startName = s;
        haveStartName = PR_TRUE;
      }
      else if (haveSep && !haveEnd && !haveEndName) {
        endName = s;
        haveEndName = PR_TRUE;
      }
    }
    else if (eCSSUnit_Enumerated == v.GetUnit()) {
      if (NS_GRID_LINE_SEP == v.GetIntValue()) {
        haveSep = PR_TRUE;
      }
      else if (eCSSKeyword_span == v.GetIntValue()) {
        haveSpan = PR_TRUE;
        needSpanNum = PR_TRUE;
      }
    }
  }
  /* resolve named lines to 1-based line numbers */
  if (haveStartName) {
    PRInt32 line = 0;
    if (RZResolveLineName(startName, aLineNames, line)) {
      startLine = line;
      haveStart = PR_TRUE;
    }
  }
  if (haveEndName) {
    PRInt32 line = 0;
    if (RZResolveLineName(endName, aLineNames, line)) {
      endLine = line;
      haveEnd = PR_TRUE;
    }
  }
  if (haveSpan) {
    aSpan = spanN;
  }
  if (haveStart) {
    aIsAuto = PR_FALSE;
    PRInt32 s = startLine > 0 ? startLine - 1 : aTrackCount + startLine + 1;
    if (s < 0) s = 0;
    aStart = s;
    if (haveEnd && !haveSpan) {
      PRInt32 e = endLine > 0 ? endLine - 1 : aTrackCount + endLine + 1;
      if (e < 0) e = 0;
      PRInt32 span = e - s;
      if (span < 1) span = 1;
      aSpan = span;
    }
  }
  if (aStart < 0) {
    aStart = 0;
  } else if (aStart >= 10000) {
    aStart = 9999;
  }
  if (aSpan < 1) {
    aSpan = 1;
  } else if (aSpan > 10000 - aStart) {
    aSpan = 10000 - aStart;
  }
}

/* RetroZilla: combine the grid-*-start / grid-*-end longhand values into
   the same array shape the grid-column / grid-row shorthand produces
   (start items, NS_GRID_LINE_SEP, end items), so RZParsePlacement can
   consume both identically.  Returns PR_FALSE on allocation failure. */
static PRBool
RZCombineLineLonghands(const nsCSSValue& aStart, const nsCSSValue& aEnd,
                       nsCSSValue& aOut)
{
  nsVoidArray items;
  PRBool haveEnd = (eCSSUnit_Null != aEnd.GetUnit());
  if (eCSSUnit_Null != aStart.GetUnit()) {
    if (eCSSUnit_Array == aStart.GetUnit() && aStart.GetArrayValue()) {
      nsCSSValue::Array* sa = aStart.GetArrayValue();
      PRUint32 i;
      for (i = 0; i < sa->Count(); i++) {
        nsCSSValue* c = new nsCSSValue(sa->Item((PRUint16)i));
        if (c) items.AppendElement(c);
      }
    } else {
      nsCSSValue* c = new nsCSSValue(aStart);
      if (c) items.AppendElement(c);
    }
  }
  if (haveEnd) {
    nsCSSValue* sep = new nsCSSValue();
    if (sep) {
      sep->SetIntValue(NS_GRID_LINE_SEP, eCSSUnit_Enumerated);
      items.AppendElement(sep);
    }
    if (eCSSUnit_Array == aEnd.GetUnit() && aEnd.GetArrayValue()) {
      nsCSSValue::Array* ea = aEnd.GetArrayValue();
      PRUint32 i;
      for (i = 0; i < ea->Count(); i++) {
        nsCSSValue* c = new nsCSSValue(ea->Item((PRUint16)i));
        if (c) items.AppendElement(c);
      }
    } else {
      nsCSSValue* c = new nsCSSValue(aEnd);
      if (c) items.AppendElement(c);
    }
  }
  if (0 == items.Count()) {
    return PR_FALSE;
  }
  PRInt32 count = items.Count();
  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
  if (! arr) {
    PRInt32 i;
    for (i = 0; i < count; i++) {
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    }
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < count; i++) {
    nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    arr->Item((PRUint16)i) = *v;
    delete v;
  }
  aOut.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

/* RetroZilla (card 145): a named grid area rectangle from
   grid-template-areas, in 0-based track coordinates. */
struct RZGridArea {
  nsAutoString name;
  PRInt32 colStart, colSpan;
  PRInt32 rowStart, rowSpan;
};

static PRBool
RZIsSpaceChar(PRUnichar aCh)
{
  return (aCh == ' ' || aCh == '\t' || aCh == '\n' ||
          aCh == '\r' || aCh == '\f');
}

/* Parse the container's grid-template-areas value (an eCSSUnit_Array of
   row strings, as parsed by card 145) into named rectangles stored in
   aAreas (caller deletes the RZGridArea items).  aCols/aRows receive the
   matrix dimensions in cells (0 when the value has no area matrix). */
static PRInt32
RZParseAreas(const nsCSSValue& aValue, nsVoidArray& aAreas,
             PRInt32& aCols, PRInt32& aRows)
{
  aCols = 0;
  aRows = 0;
  if (aValue.GetUnit() != eCSSUnit_Array) {
    return 0;
  }
  nsCSSValue::Array* arr = aValue.GetArrayValue();
  if (!arr) {
    return 0;
  }
  PRUint32 n = arr->Count();
  if (0 == n) {
    return 0;
  }
  PRInt32 row;
  for (row = 0; row < (PRInt32)n; row++) {
    const nsCSSValue& rv = arr->Item((PRUint16)row);
    if (eCSSUnit_String != rv.GetUnit()) {
      continue;
    }
    nsAutoString rowStr;
    rv.GetStringValue(rowStr);
    aRows++;
    PRInt32 col = 0;
    PRInt32 len = (PRInt32)rowStr.Length();
    PRInt32 i = 0;
    while (i < len) {
      while (i < len && RZIsSpaceChar(rowStr.CharAt(i))) {
        i++;
      }
      if (i >= len) {
        break;
      }
      nsAutoString cell;
      while (i < len && !RZIsSpaceChar(rowStr.CharAt(i))) {
        cell.Append(rowStr.CharAt(i));
        i++;
      }
      if (cell.Length() > 0 && !cell.EqualsLiteral(".")) {
        RZGridArea* area = nsnull;
        PRInt32 a, na = aAreas.Count();
        for (a = 0; a < na; a++) {
          RZGridArea* cand = NS_STATIC_CAST(RZGridArea*, aAreas.ElementAt(a));
          if (cand->name == cell) {
            area = cand;
            break;
          }
        }
        if (! area) {
          area = new RZGridArea;
          if (area) {
            area->name = cell;
            area->colStart = col;
            area->colSpan = 1;
            area->rowStart = row;
            area->rowSpan = 1;
            aAreas.AppendElement(area);
          }
        } else {
          if (col < area->colStart) {
            area->colSpan += area->colStart - col;
            area->colStart = col;
          }
          if (col + 1 > area->colStart + area->colSpan) {
            area->colSpan = col + 1 - area->colStart;
          }
          if (row < area->rowStart) {
            area->rowSpan += area->rowStart - row;
            area->rowStart = row;
          }
          if (row + 1 > area->rowStart + area->rowSpan) {
            area->rowSpan = row + 1 - area->rowStart;
          }
        }
      }
      col++;
    }
    if (col > aCols) {
      aCols = col;
    }
  }
  return aAreas.Count();
}

static RZGridArea*
RZFindArea(nsVoidArray& aAreas, const nsAString& aName)
{
  PRInt32 a, na = aAreas.Count();
  for (a = 0; a < na; a++) {
    RZGridArea* cand = NS_STATIC_CAST(RZGridArea*, aAreas.ElementAt(a));
    if (cand->name == aName) {
      return cand;
    }
  }
  return nsnull;
}

/* RetroZilla (card 145): parse a grid-area line list (an eCSSUnit_Array of
   integers, 'span N', and '/' separators in row-start / column-start /
   row-end / column-end order) into column and row placements.  Missing
   groups leave the corresponding axis on auto-placement. */
static void
RZParseGridAreaLines(const nsCSSValue& aValue, PRInt32 aColCount,
                     PRInt32 aRowCount,
                     PRInt32& aColStart, PRInt32& aColSpan, PRBool& aColAuto,
                     PRInt32& aRowStart, PRInt32& aRowSpan, PRBool& aRowAuto)
{
  aColStart = 0;
  aColSpan = 1;
  aColAuto = PR_TRUE;
  aRowStart = 0;
  aRowSpan = 1;
  aRowAuto = PR_TRUE;
  if (aValue.GetUnit() != eCSSUnit_Array) {
    return;
  }
  nsCSSValue::Array* arr = aValue.GetArrayValue();
  if (!arr) {
    return;
  }
  PRUint32 n = arr->Count();
  if (0 == n) {
    return;
  }
  /* split into up to 4 slash-separated groups of heap-allocated value
     copies: 0 = row-start, 1 = column-start, 2 = row-end, 3 = column-end */
  nsVoidArray groups[4];
  PRInt32 cur = 0;
  PRUint32 u;
  for (u = 0; u < n; u++) {
    const nsCSSValue& v = arr->Item((PRUint16)u);
    if (eCSSUnit_Enumerated == v.GetUnit() &&
        NS_GRID_LINE_SEP == v.GetIntValue()) {
      if (cur < 3) {
        cur++;
      }
      continue;
    }
    nsCSSValue* copy = new nsCSSValue(v);
    if (copy) {
      groups[cur].AppendElement(copy);
    }
  }
  /* row value = group0 [/ group2]; column value = group1 [/ group3] */
  nsCSSValue rowVal, colVal;
  PRInt32 rN = groups[0].Count() + (groups[2].Count() > 0 ? 1 + groups[2].Count() : 0);
  PRInt32 cN = groups[1].Count() + (groups[3].Count() > 0 ? 1 + groups[3].Count() : 0);
  if (rN > 0) {
    nsCSSValue::Array* ra = nsCSSValue::Array::Create((PRUint16)rN);
    if (ra) {
      PRInt32 p = 0, j;
      for (j = 0; j < groups[0].Count(); j++) {
        ra->Item((PRUint16)p++) = *NS_STATIC_CAST(nsCSSValue*, groups[0].ElementAt(j));
      }
      if (groups[2].Count() > 0) {
        nsCSSValue sep;
        sep.SetIntValue(NS_GRID_LINE_SEP, eCSSUnit_Enumerated);
        ra->Item((PRUint16)p++) = sep;
        for (j = 0; j < groups[2].Count(); j++) {
          ra->Item((PRUint16)p++) = *NS_STATIC_CAST(nsCSSValue*, groups[2].ElementAt(j));
        }
      }
      /* SetArrayValue AddRefs the array; rowVal owns it now */
      rowVal.SetArrayValue(ra, eCSSUnit_Array);
    }
  }
  if (cN > 0) {
    nsCSSValue::Array* ca = nsCSSValue::Array::Create((PRUint16)cN);
    if (ca) {
      PRInt32 p = 0, j;
      for (j = 0; j < groups[1].Count(); j++) {
        ca->Item((PRUint16)p++) = *NS_STATIC_CAST(nsCSSValue*, groups[1].ElementAt(j));
      }
      if (groups[3].Count() > 0) {
        nsCSSValue sep;
        sep.SetIntValue(NS_GRID_LINE_SEP, eCSSUnit_Enumerated);
        ca->Item((PRUint16)p++) = sep;
        for (j = 0; j < groups[3].Count(); j++) {
          ca->Item((PRUint16)p++) = *NS_STATIC_CAST(nsCSSValue*, groups[3].ElementAt(j));
        }
      }
      colVal.SetArrayValue(ca, eCSSUnit_Array);
    }
  }
  {
    PRInt32 g, j;
    for (g = 0; g < 4; g++) {
      for (j = 0; j < groups[g].Count(); j++) {
        delete NS_STATIC_CAST(nsCSSValue*, groups[g].ElementAt(j));
      }
    }
  }
  if (rN > 0) {
    RZParsePlacement(rowVal, aRowCount, aRowStart, aRowSpan, aRowAuto);
  }
  if (cN > 0) {
    RZParsePlacement(colVal, aColCount, aColStart, aColSpan, aColAuto);
  }
}

nsresult
NS_NewGridContainerFrame(nsIPresShell* aPresShell, nsIFrame** aNewFrame)
{
  NS_PRECONDITION(aNewFrame, "null OUT ptr");
  if (nsnull == aNewFrame) {
    return NS_ERROR_NULL_POINTER;
  }
  nsGridContainerFrame* it = new (aPresShell) nsGridContainerFrame;
  if (nsnull == it) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  *aNewFrame = it;
  return NS_OK;
}

nsGridContainerFrame::nsGridContainerFrame()
{
}

nsGridContainerFrame::~nsGridContainerFrame()
{
}

nsIAtom*
nsGridContainerFrame::GetType() const
{
  static nsIAtom* sGridContainerFrameAtom = nsnull;
  if (!sGridContainerFrameAtom) {
    sGridContainerFrameAtom = do_GetAtom("gridContainerFrame").get();
  }
  return sGridContainerFrameAtom;
}

#ifdef DEBUG
NS_IMETHODIMP
nsGridContainerFrame::GetFrameName(nsString& aResult) const
{
  return NS_ERROR_NOT_IMPLEMENTED;
}
#endif

NS_IMETHODIMP
nsGridContainerFrame::Reflow(nsPresContext*          aPresContext,
                             nsHTMLReflowMetrics&     aDesiredSize,
                             const nsHTMLReflowState& aReflowState,
                             nsReflowStatus&          aStatus)
{
  aStatus = NS_FRAME_COMPLETE;
  RemoveStateBits(NS_FRAME_HAS_DIRTY_CHILDREN);

  nsAutoSpaceManager autoSpaceManager(
    NS_CONST_CAST(nsHTMLReflowState&, aReflowState));
  if (NS_FAILED(autoSpaceManager.CreateSpaceManagerFor(aPresContext, this))) {
    return NS_ERROR_OUT_OF_MEMORY;
  }

  nsStyleContext* sc = GetStyleContext();
  PRBool isScrolledContent = (sc->GetPseudoType() == nsCSSAnonBoxes::scrolledContent);
  if (isScrolledContent && sc->GetParent()) {
    sc = sc->GetParent();
  }
  const nsStylePosition* pos = sc->GetStylePosition();
  const nsRZFlexGridData* posFG = pos->FlexGrid();

  nscoord availW = aReflowState.mComputedWidth;
  PRBool widthDefinite = (availW != NS_UNCONSTRAINEDSIZE);
  if (!widthDefinite) {
    availW = aReflowState.availableWidth;
    if (availW == NS_UNCONSTRAINEDSIZE) {
      availW = 0;
    }
  }
  nscoord availH = aReflowState.mComputedHeight;
  PRBool heightDefinite = (availH != NS_UNCONSTRAINEDSIZE);
  if (!heightDefinite && isScrolledContent && aReflowState.parentReflowState &&
      aReflowState.parentReflowState->mComputedHeight != NS_UNCONSTRAINEDSIZE) {
    availH = aReflowState.parentReflowState->mComputedHeight;
    heightDefinite = PR_TRUE;
  }

  /* RetroZilla (card 032): row-gap / column-gap / grid-gap / gap */
  nscoord colGap = RZResolveGap(aPresContext, sc, posFG->mColumnGap, availW, widthDefinite);
  nscoord rowGap = RZResolveGap(aPresContext, sc, posFG->mRowGap, availH, heightDefinite);
  if (0 == colGap && 0 == rowGap) {
    const nsCSSValue& gapVal = (posFG->mGap.GetUnit() != eCSSUnit_Null)
                                 ? posFG->mGap : posFG->mGridGap;
    if (eCSSUnit_Array == gapVal.GetUnit()) {
      /* shorthand stored as a 1-2 item array: row then column */
      nsCSSValue::Array* g = gapVal.GetArrayValue();
      if (g && g->Count() >= 1) {
        rowGap = RZResolveGap(aPresContext, sc, g->Item(0), availH, heightDefinite);
        colGap = g->Count() >= 2 ? RZResolveGap(aPresContext, sc, g->Item(1), availW, widthDefinite)
                                 : rowGap;
      }
    } else if (eCSSUnit_Null != gapVal.GetUnit()) {
      rowGap = RZResolveGap(aPresContext, sc, gapVal, availH, heightDefinite);
      colGap = RZResolveGap(aPresContext, sc, gapVal, availW, widthDefinite);
    }
  }

  PRInt32 colCount = 0, rowCount = 0;
  PRBool* colAuto = nsnull;
  PRBool* rowAuto = nsnull;
  float* colFr = nsnull;
  float* rowFr = nsnull;
  nscoord* colMin = nsnull;
  nscoord* colMax = nsnull;
  nscoord* rowMin = nsnull;
  nscoord* rowMax = nsnull;
  PRBool* colAutoFit = nsnull;
  PRBool* rowAutoFit = nsnull;
  nscoord* colW = RZResolveTracks(aPresContext, sc, posFG->mGridTemplateColumns,
                                  availW, widthDefinite, colGap,
                                  colCount, colAuto, colFr, colMin, colMax,
                                  &colAutoFit);
  nscoord* rowH = RZResolveTracks(aPresContext, sc, posFG->mGridTemplateRows,
                                  availH, heightDefinite, rowGap,
                                  rowCount, rowAuto, rowFr, rowMin, rowMax,
                                  &rowAutoFit);
  PRInt32 colAutoFitLen = colCount;
  PRInt32 rowAutoFitLen = rowCount;

  PRBool gridModernEnabled =
    nsContentUtils::GetBoolPref("layout.css.grid-auto-flow.enabled", PR_TRUE);
  RZAutoTrackPattern autoColPat, autoRowPat;
  if (gridModernEnabled) {
    autoColPat.sizes = RZResolveTracks(aPresContext, sc, posFG->mGridAutoColumns,
                                       availW, widthDefinite, colGap,
                                       autoColPat.count, autoColPat.autos,
                                       autoColPat.frs, autoColPat.mins,
                                       autoColPat.maxs, nsnull);
    autoRowPat.sizes = RZResolveTracks(aPresContext, sc, posFG->mGridAutoRows,
                                       availH, heightDefinite, rowGap,
                                       autoRowPat.count, autoRowPat.autos,
                                       autoRowPat.frs, autoRowPat.mins,
                                       autoRowPat.maxs, nsnull);
  }

  nsVoidArray areas;
  PRInt32 areaCols = 0, areaRows = 0;
  RZParseAreas(posFG->mGridTemplateAreas, areas, areaCols, areaRows);

  /* RetroZilla: named grid lines from the explicit track lists, used to
     resolve named lines in grid-column/row(-start/end) placements. */
  nsVoidArray colLineNames, rowLineNames;
  RZCollectLineNames(posFG->mGridTemplateColumns, colLineNames);
  RZCollectLineNames(posFG->mGridTemplateRows, rowLineNames);

  PRInt32 explicitCols = colCount > areaCols ? colCount : areaCols;
  PRInt32 explicitRows = rowCount > areaRows ? rowCount : areaRows;
  autoColPat.explicitCount = explicitCols;
  autoRowPat.explicitCount = explicitRows;

  PRBool isColFlow = gridModernEnabled &&
    ((posFG->mGridAutoFlow & NS_STYLE_GRID_AUTO_FLOW_COLUMN) != 0);
  PRBool isDense = gridModernEnabled &&
    ((posFG->mGridAutoFlow & NS_STYLE_GRID_AUTO_FLOW_DENSE) != 0);

  if (colCount < 1) {
    if (autoColPat.count > 0) {
      RZGrowTracks(colCount, 1, colW, colAuto, colFr, colMin, colMax, autoColPat);
    } else {
      colCount = 1;
      colW = new nscoord[1];
      colAuto = new PRBool[1];
      colFr = new float[1];
      colMin = new nscoord[1];
      colMax = new nscoord[1];
      colW[0] = (!isColFlow && widthDefinite) ? availW : 0;
      colAuto[0] = isColFlow || !widthDefinite;
      colFr[0] = 0.0f;
      colMin[0] = -1;
      colMax[0] = -1;
    }
  }
  if (rowCount < 1) {
    if (autoRowPat.count > 0) {
      RZGrowTracks(rowCount, 1, rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
    } else {
      rowCount = 1;
      rowH = new nscoord[1];
      rowAuto = new PRBool[1];
      rowFr = new float[1];
      rowMin = new nscoord[1];
      rowMax = new nscoord[1];
      rowH[0] = 0;
      rowAuto[0] = PR_TRUE;
      rowFr[0] = 0.0f;
      rowMin[0] = -1;
      rowMax[0] = -1;
    }
  }

  /* RetroZilla (card 145): named areas from grid-template-areas define
     additional implicit tracks when the matrix is larger than the explicit
     track lists. */
  if (areaCols > colCount) {
    RZGrowTracks(colCount, areaCols, colW, colAuto, colFr, colMin, colMax, autoColPat);
  }
  if (areaRows > rowCount) {
    RZGrowTracks(rowCount, areaRows, rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
  }

  nscoord bpLeft = aReflowState.mComputedBorderPadding.left;
  nscoord bpTop  = aReflowState.mComputedBorderPadding.top;
  PRBool isIncremental =
    (aReflowState.reason == eReflowReason_Incremental ||
     aReflowState.reason == eReflowReason_Dirty);

  /* Pass 1a: collect logical children and parse their explicit/auto placement. */
  nsVoidArray items;
  RZLogicalChildIterator iter(this, PR_TRUE, nsPoint(bpLeft, bpTop));
  nsIFrame* child;
  while ((child = iter.Next()) != nsnull) {
    const nsStylePosition* cpos = child->GetStyleContext()->GetStylePosition();
    const nsRZFlexGridData* cposFG = cpos->FlexGrid();
    RZGridItem* it = new RZGridItem;
    if (!it) {
      continue;
    }
    it->frame = child;
    it->reflowState = nsnull;
    it->metrics = nsnull;
    PRBool colAutoItem, rowAutoItem;
    const nsCSSValue& areaVal = cposFG->mGridArea;
    if (eCSSUnit_String == areaVal.GetUnit()) {
      nsAutoString areaName;
      areaVal.GetStringValue(areaName);
      RZGridArea* area = RZFindArea(areas, areaName);
      if (area) {
        it->colStart = area->colStart;
        it->colSpan = area->colSpan;
        it->rowStart = area->rowStart;
        it->rowSpan = area->rowSpan;
        colAutoItem = PR_FALSE;
        rowAutoItem = PR_FALSE;
      } else {
        colAutoItem = PR_TRUE;
        rowAutoItem = PR_TRUE;
        it->colStart = 0;
        it->colSpan = 1;
        it->rowStart = 0;
        it->rowSpan = 1;
      }
    } else if (eCSSUnit_Array == areaVal.GetUnit()) {
      RZParseGridAreaLines(areaVal, colCount, rowCount,
                           it->colStart, it->colSpan, colAutoItem,
                           it->rowStart, it->rowSpan, rowAutoItem);
    } else {
      /* RetroZilla: grid placement longhands (grid-column/row-start/end)
         take precedence when set; otherwise the grid-column/grid-row
         shorthand value is used.  Both go through RZParsePlacement so the
         resulting placement is identical. */
      const nsCSSValue& colStartV = cposFG->mGridColumnStart;
      const nsCSSValue& colEndV = cposFG->mGridColumnEnd;
      const nsCSSValue& rowStartV = cposFG->mGridRowStart;
      const nsCSSValue& rowEndV = cposFG->mGridRowEnd;
      if (eCSSUnit_Null != colStartV.GetUnit() ||
          eCSSUnit_Null != colEndV.GetUnit()) {
        nsCSSValue colCombined;
        if (RZCombineLineLonghands(colStartV, colEndV, colCombined)) {
          RZParsePlacement(colCombined, colCount,
                           it->colStart, it->colSpan, colAutoItem,
                           &colLineNames);
        } else {
          RZParsePlacement(cposFG->mGridColumn, colCount,
                           it->colStart, it->colSpan, colAutoItem,
                           &colLineNames);
        }
      } else {
        RZParsePlacement(cposFG->mGridColumn, colCount,
                         it->colStart, it->colSpan, colAutoItem,
                         &colLineNames);
      }
      if (eCSSUnit_Null != rowStartV.GetUnit() ||
          eCSSUnit_Null != rowEndV.GetUnit()) {
        nsCSSValue rowCombined;
        if (RZCombineLineLonghands(rowStartV, rowEndV, rowCombined)) {
          RZParsePlacement(rowCombined, rowCount,
                           it->rowStart, it->rowSpan, rowAutoItem,
                           &rowLineNames);
        } else {
          RZParsePlacement(cposFG->mGridRow, rowCount,
                           it->rowStart, it->rowSpan, rowAutoItem,
                           &rowLineNames);
        }
      } else {
        RZParsePlacement(cposFG->mGridRow, rowCount,
                         it->rowStart, it->rowSpan, rowAutoItem,
                         &rowLineNames);
      }
    }
    it->colAuto = colAutoItem;
    it->rowAuto = rowAutoItem;
    items.AppendElement(it);
  }

  /* Pass 1b: CSS Grid auto-placement (definite -> axis-locked -> auto) with
     grid-auto-flow (row | column | dense) and implicit track creation. */
  {
    RZGridOccupancy occ;
    PRInt32 nCollected = items.Count();
    PRInt32 idx;
    for (idx = 0; idx < nCollected; idx++) {
      RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(idx));
      if (!it->colAuto && !it->rowAuto) {
        if (it->colStart + it->colSpan > colCount) {
          RZGrowTracks(colCount, it->colStart + it->colSpan,
                       colW, colAuto, colFr, colMin, colMax, autoColPat);
        }
        if (it->rowStart + it->rowSpan > rowCount) {
          RZGrowTracks(rowCount, it->rowStart + it->rowSpan,
                       rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
        }
        occ.Occupy(it->colStart, it->colSpan, it->rowStart, it->rowSpan);
      }
    }
    /* Items locked to the primary flow axis (definite row in row-flow, or
       definite col in column-flow) are placed next. */
    for (idx = 0; idx < nCollected; idx++) {
      RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(idx));
      if (!isColFlow && !it->rowAuto && it->colAuto) {
        if (it->rowStart + it->rowSpan > rowCount) {
          RZGrowTracks(rowCount, it->rowStart + it->rowSpan,
                       rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
        }
        if (it->colSpan > colCount) {
          RZGrowTracks(colCount, it->colSpan,
                       colW, colAuto, colFr, colMin, colMax, autoColPat);
        }
        PRInt32 c = 0;
        while (!occ.IsFree(c, it->colSpan, it->rowStart, it->rowSpan)) {
          c++;
        }
        it->colStart = c;
        if (it->colStart + it->colSpan > colCount) {
          RZGrowTracks(colCount, it->colStart + it->colSpan,
                       colW, colAuto, colFr, colMin, colMax, autoColPat);
        }
        occ.Occupy(it->colStart, it->colSpan, it->rowStart, it->rowSpan);
      } else if (isColFlow && !it->colAuto && it->rowAuto) {
        if (it->colStart + it->colSpan > colCount) {
          RZGrowTracks(colCount, it->colStart + it->colSpan,
                       colW, colAuto, colFr, colMin, colMax, autoColPat);
        }
        if (it->rowSpan > rowCount) {
          RZGrowTracks(rowCount, it->rowSpan,
                       rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
        }
        PRInt32 r = 0;
        while (!occ.IsFree(it->colStart, it->colSpan, r, it->rowSpan)) {
          r++;
        }
        it->rowStart = r;
        if (it->rowStart + it->rowSpan > rowCount) {
          RZGrowTracks(rowCount, it->rowStart + it->rowSpan,
                       rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
        }
        occ.Occupy(it->colStart, it->colSpan, it->rowStart, it->rowSpan);
      }
    }
    /* Remaining auto-placed items. */
    PRInt32 cursorCol = 0, cursorRow = 0;
    for (idx = 0; idx < nCollected; idx++) {
      RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(idx));
      if (!it->colAuto && !it->rowAuto) continue;
      if (!isColFlow && !it->rowAuto && it->colAuto) continue;
      if (isColFlow && !it->colAuto && it->rowAuto) continue;
      if (isDense) {
        cursorCol = 0;
        cursorRow = 0;
      }
      if (!isColFlow) {
        if (!it->colAuto) {
          if (it->colStart + it->colSpan > colCount) {
            RZGrowTracks(colCount, it->colStart + it->colSpan,
                         colW, colAuto, colFr, colMin, colMax, autoColPat);
          }
          PRInt32 r = isDense ? 0 : cursorRow;
          while (!occ.IsFree(it->colStart, it->colSpan, r, it->rowSpan)) {
            r++;
          }
          it->rowStart = r;
          if (!isDense) {
            cursorRow = r;
            cursorCol = it->colStart + it->colSpan;
            if (cursorCol >= colCount) {
              cursorCol = 0;
              cursorRow++;
            }
          }
        } else {
          if (it->colSpan > colCount) {
            RZGrowTracks(colCount, it->colSpan,
                         colW, colAuto, colFr, colMin, colMax, autoColPat);
          }
          PRInt32 r = cursorRow;
          PRInt32 c = cursorCol;
          for (;;) {
            if (c + it->colSpan > colCount) {
              c = 0;
              r++;
            }
            if (occ.IsFree(c, it->colSpan, r, it->rowSpan)) {
              break;
            }
            c++;
          }
          it->colStart = c;
          it->rowStart = r;
          if (!isDense) {
            cursorCol = c + it->colSpan;
            cursorRow = r;
            if (cursorCol >= colCount) {
              cursorCol = 0;
              cursorRow++;
            }
          }
        }
      } else {
        if (!it->rowAuto) {
          if (it->rowStart + it->rowSpan > rowCount) {
            RZGrowTracks(rowCount, it->rowStart + it->rowSpan,
                         rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
          }
          PRInt32 c = isDense ? 0 : cursorCol;
          while (!occ.IsFree(c, it->colSpan, it->rowStart, it->rowSpan)) {
            c++;
          }
          it->colStart = c;
          if (!isDense) {
            cursorCol = c;
            cursorRow = it->rowStart + it->rowSpan;
            if (cursorRow >= rowCount) {
              cursorRow = 0;
              cursorCol++;
            }
          }
        } else {
          if (it->rowSpan > rowCount) {
            RZGrowTracks(rowCount, it->rowSpan,
                         rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
          }
          PRInt32 c = cursorCol;
          PRInt32 r = cursorRow;
          for (;;) {
            if (r + it->rowSpan > rowCount) {
              r = 0;
              c++;
            }
            if (occ.IsFree(c, it->colSpan, r, it->rowSpan)) {
              break;
            }
            r++;
          }
          it->colStart = c;
          it->rowStart = r;
          if (!isDense) {
            cursorRow = r + it->rowSpan;
            cursorCol = c;
            if (cursorRow >= rowCount) {
              cursorRow = 0;
              cursorCol++;
            }
          }
        }
      }
      if (it->colStart + it->colSpan > colCount) {
        RZGrowTracks(colCount, it->colStart + it->colSpan,
                     colW, colAuto, colFr, colMin, colMax, autoColPat);
      }
      if (it->rowStart + it->rowSpan > rowCount) {
        RZGrowTracks(rowCount, it->rowStart + it->rowSpan,
                     rowH, rowAuto, rowFr, rowMin, rowMax, autoRowPat);
      }
      occ.Occupy(it->colStart, it->colSpan, it->rowStart, it->rowSpan);
    }
  }

  RZCollapseEmptyAutoFitTracks(colCount, colW, colAuto, colFr, colMin, colMax,
                               colAutoFit, colAutoFitLen, items, PR_FALSE);
  RZCollapseEmptyAutoFitTracks(rowCount, rowH, rowAuto, rowFr, rowMin, rowMax,
                               rowAutoFit, rowAutoFitLen, items, PR_TRUE);

  /* Pass 1c: measure items and auto tracks using cached intrinsic sizes. */
  PRBool hasRowFr = PR_FALSE;
  if (heightDefinite && rowFr) {
    PRInt32 rk;
    for (rk = 0; rk < rowCount; rk++) {
      if (rowFr[rk] > 0.0f) {
        hasRowFr = PR_TRUE;
        break;
      }
    }
  }
  PRInt32 itemIdx;
  for (itemIdx = 0; itemIdx < items.Count(); itemIdx++) {
    RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(itemIdx));
    nsIFrame* child = it->frame;
    const nsStylePosition* cpos = child->GetStyleContext()->GetStylePosition();

    nscoord w = 0, h = 0;
    PRBool wAuto = PR_FALSE, hAuto = PR_FALSE;
    PRInt32 k;
    for (k = 0; k < it->colSpan; k++) {
      PRInt32 c = it->colStart + k;
      if (c >= colCount) break;
      if (colAuto[c]) wAuto = PR_TRUE; else w += colW[c];
    }
    for (k = 0; k < it->rowSpan; k++) {
      PRInt32 r = it->rowStart + k;
      if (r >= rowCount) break;
      if (rowAuto[r]) hAuto = PR_TRUE; else h += rowH[r];
    }

    RZIntrinsicSizes csz = RZ_GetIntrinsicISizes(aPresContext, child, aReflowState);
    it->minISize = csz.minISize;
    it->prefISize = csz.prefISize;

    PRBool onPath = (aReflowState.reason == eReflowReason_Incremental &&
                     aReflowState.path &&
                     aReflowState.path->GetSubtreeFor(child) != nsnull);
    PRBool childDirty = onPath ||
      (child->GetStateBits() & (NS_FRAME_FIRST_REFLOW |
                                NS_FRAME_IS_DIRTY |
                                NS_FRAME_HAS_DIRTY_CHILDREN)) != 0;
    it->wasDirty = childDirty;

    nsHTMLReflowMetrics* childMetrics = new nsHTMLReflowMetrics(PR_FALSE);
    if (!childMetrics) {
      continue;
    }
    it->metrics = childMetrics;

    PRUint8 cDisp = child->GetStyleDisplay()->mDisplay;
    PRBool isChildFlexOrGrid =
      (cDisp == NS_STYLE_DISPLAY_FLEX || cDisp == NS_STYLE_DISPLAY_INLINE_FLEX ||
       cDisp == NS_STYLE_DISPLAY_GRID || cDisp == NS_STYLE_DISPLAY_INLINE_GRID);
    PRBool isChildWidthAuto =
      (eStyleUnit_Auto == cpos->mWidth.GetUnit());
    PRBool needPass1ColWidth = PR_FALSE;
    if (it->colSpan > 1) {
      needPass1ColWidth = PR_TRUE;
    } else if (it->colSpan == 1 && it->colStart < colCount && colAuto[it->colStart]) {
      PRInt32 cIdx = it->colStart;
      if (colFr[cIdx] > 0.0f && widthDefinite) {
        needPass1ColWidth = PR_FALSE;
      } else if (colFr[cIdx] <= 0.0f &&
                 (isChildFlexOrGrid || ((isChildWidthAuto || !widthDefinite) && it->prefISize > 0))) {
        needPass1ColWidth = PR_FALSE;
      } else {
        needPass1ColWidth = PR_TRUE;
      }
    }
    PRBool needPass1Reflow = needPass1ColWidth || hasRowFr;

    if (isIncremental && !childDirty) {
      /* Incremental reflow fast path (card 244): clean grid items reuse their
         cached size and overflow rect in Pass 1 instead of running a full
         speculative ReflowChild. */
      nsSize prevSize = child->GetSize();
      it->reflowState = nsnull;
      childMetrics->width = prevSize.width;
      childMetrics->height = prevSize.height;
      childMetrics->mOverflowArea = child->GetOverflowRect();
    } else if (!needPass1Reflow) {
      /* Track width is already known or derived from cached intrinsic size,
         and Pass 2 will reflow the item at its final column width and sync
         auto row heights. Skip the redundant Pass 1 speculative reflow. */
      it->reflowState = nsnull;
      childMetrics->width = 0;
      childMetrics->height = 0;
    } else {
      nscoord availForW = wAuto ? availW : w;
      nscoord availForH = hAuto ? NS_UNCONSTRAINEDSIZE : h;
      nsHTMLReflowState* childRS =
        new nsHTMLReflowState(aPresContext, aReflowState, child,
                              nsSize(availForW, availForH));
      if (!childRS) {
        delete childMetrics;
        it->metrics = nsnull;
        continue;
      }
      if (!wAuto) {
        nscoord cw = w - childRS->mComputedBorderPadding.LeftRight();
        if (cw < 0) cw = 0;
        childRS->mComputedWidth = cw;
      }
      if (!hAuto) {
        nscoord ch = h - childRS->mComputedBorderPadding.TopBottom();
        if (ch < 0) ch = 0;
        childRS->mComputedHeight = ch;
      }
      it->reflowState = childRS;
      if (child->GetStateBits() & NS_FRAME_FIRST_REFLOW) {
        child->AddStateBits(NS_FRAME_IS_DIRTY);
        childRS->reason = eReflowReason_Initial;
      }
      nsReflowStatus childStatus = NS_FRAME_COMPLETE;
      {
        nsAutoSpaceManager itemSM(*childRS);
        itemSM.CreateSpaceManagerFor(aPresContext, child);
        ReflowChild(child, aPresContext, *childMetrics, *childRS, 0, 0, 0, childStatus);
        FinishReflowChild(child, aPresContext, childRS, *childMetrics, 0, 0, NS_FRAME_NO_MOVE_FRAME);
      }
    }

    /* grow auto tracks to fit the measured child (single-track non-fr auto
       columns use cached intrinsic prefISize for flex/grid items or when
       container width is indefinite; multi-span items do not dump their full
       width into non-fr auto columns when a spanned fr track will absorb it) */
    if (it->colSpan == 1) {
      PRInt32 c = it->colStart;
      if (c < colCount && colAuto[c]) {
        nscoord trackNeed = childMetrics->width;
        if (colFr[c] <= 0.0f &&
            (isChildFlexOrGrid || ((isChildWidthAuto || !widthDefinite) && it->prefISize > 0))) {
          trackNeed = it->prefISize;
          if (widthDefinite && trackNeed > availW) {
            trackNeed = PR_MAX(it->minISize, availW);
          }
        }
        if (trackNeed > colW[c]) colW[c] = trackNeed;
      }
    } else {
      PRBool hasFrSpanned = PR_FALSE;
      PRInt32 autoCount = 0;
      nscoord knownW = (it->colSpan - 1) * colGap;
      for (k = 0; k < it->colSpan; k++) {
        PRInt32 c = it->colStart + k;
        if (c >= colCount) break;
        if (colFr[c] > 0.0f && widthDefinite) {
          hasFrSpanned = PR_TRUE;
        } else if (colAuto[c]) {
          autoCount++;
          knownW += colW[c];
        } else {
          knownW += colW[c];
        }
      }
      if (!hasFrSpanned && autoCount > 0 && childMetrics->width > knownW) {
        nscoord extra = (childMetrics->width - knownW) / autoCount;
        for (k = 0; k < it->colSpan; k++) {
          PRInt32 c = it->colStart + k;
          if (c >= colCount) break;
          if (colAuto[c]) colW[c] += extra;
        }
      }
    }
    for (k = 0; k < it->rowSpan; k++) {
      PRInt32 r = it->rowStart + k;
      if (r >= rowCount) break;
      if (rowAuto[r] && childMetrics->height > rowH[r]) rowH[r] = childMetrics->height;
    }
  }

  /* RetroZilla (card 145): clamp content-sized (auto) tracks to their
     minmax() floor/cap now that every child has been measured. */
  {
    PRInt32 k2;
    for (k2 = 0; k2 < colCount; k2++) {
      if (colMin[k2] >= 0 && colW[k2] < colMin[k2]) colW[k2] = colMin[k2];
      if (colFr[k2] <= 0.0f && colMax[k2] >= 0 && colW[k2] > colMax[k2]) {
        colW[k2] = colMax[k2];
      }
    }
    for (k2 = 0; k2 < rowCount; k2++) {
      if (rowMin[k2] >= 0 && rowH[k2] < rowMin[k2]) rowH[k2] = rowMin[k2];
      if (rowFr[k2] <= 0.0f && rowMax[k2] >= 0 && rowH[k2] > rowMax[k2]) {
        rowH[k2] = rowMax[k2];
      }
    }
  }

  /* RetroZilla (card 032): distribute the remaining space among fr tracks
     (only along a definite axis; otherwise fr tracks stay content-sized). */
  PRInt32 k;
  if (widthDefinite && colFr) {
    nscoord used = colGap * (colCount - 1);
    float totalFr = 0.0f;
    for (k = 0; k < colCount; k++) {
      if (colFr[k] > 0.0f) totalFr += colFr[k];
      else used += colW[k];
    }
    if (totalFr > 0.0f) {
      float divisor = totalFr < 1.0f ? 1.0f : totalFr;
      nscoord remaining = availW - used;
      if (remaining < 0) remaining = 0;
      for (k = 0; k < colCount; k++) {
        if (colFr[k] > 0.0f) {
          colW[k] = (nscoord)((float)remaining * colFr[k] / divisor);
          colAuto[k] = PR_FALSE;
        }
      }
    }
  }
  if (heightDefinite && rowFr) {
    nscoord used = rowGap * (rowCount - 1);
    float totalFr = 0.0f;
    for (k = 0; k < rowCount; k++) {
      if (rowFr[k] > 0.0f) totalFr += rowFr[k];
      else used += rowH[k];
    }
    if (totalFr > 0.0f) {
      float divisor = totalFr < 1.0f ? 1.0f : totalFr;
      nscoord remaining = availH - used;
      if (remaining < 0) remaining = 0;
      for (k = 0; k < rowCount; k++) {
        if (rowFr[k] > 0.0f) {
          rowH[k] = (nscoord)((float)remaining * rowFr[k] / divisor);
          rowAuto[k] = PR_FALSE;
        }
      }
    }
  }

  /* RetroZilla (card 145): re-apply the minmax() floor to fr tracks after
     the fr distribution (minmax(100px, 1fr) never goes below 100px). */
  for (k = 0; k < colCount; k++) {
    if (colFr[k] > 0.0f && colMin[k] >= 0 && colW[k] < colMin[k]) {
      colW[k] = colMin[k];
    }
  }
  for (k = 0; k < rowCount; k++) {
    if (rowFr[k] > 0.0f && rowMin[k] >= 0 && rowH[k] < rowMin[k]) {
      rowH[k] = rowMin[k];
    }
  }

  nscoord colStartOffset = 0, colExtraGap = 0;
  nscoord rowStartOffset = 0, rowExtraGap = 0;
  if (gridModernEnabled) {
    RZComputeContentAlignment(widthDefinite, availW, colCount, colW, colGap,
                              posFG->mJustifyContent, PR_FALSE,
                              colStartOffset, colExtraGap);
    RZComputeContentAlignment(heightDefinite, availH, rowCount, rowH, rowGap,
                              posFG->mAlignContent, PR_TRUE,
                              rowStartOffset, rowExtraGap);
  }

  PRBool isRTL = (GetStyleVisibility()->mDirection == NS_STYLE_DIRECTION_RTL);
  nscoord contentW = colGap * (colCount > 0 ? colCount - 1 : 0);
  for (k = 0; k < colCount; k++) contentW += colW[k];
  nscoord containerW = widthDefinite ? availW : contentW;

  /* Pass 2: position every child at its final grid cell. */
  PRInt32 i, nItems = items.Count();
  for (i = 0; i < nItems; i++) {
    RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(i));
    nscoord w = 0, h = 0;
    PRBool wAuto = PR_FALSE, hAuto = PR_FALSE;
    PRInt32 k;
    for (k = 0; k < it->colSpan; k++) {
      PRInt32 c = it->colStart + k;
      if (c >= colCount) break;
      w += colW[c];
    }
    for (k = 0; k < it->rowSpan; k++) {
      PRInt32 r = it->rowStart + k;
      if (r >= rowCount) break;
      if (rowAuto[r]) hAuto = PR_TRUE; else h += rowH[r];
    }
    if (it->colSpan > 1 && !wAuto) {
      w += (it->colSpan - 1) * (colGap + colExtraGap);
    }
    if (it->rowSpan > 1 && !hAuto) {
      h += (it->rowSpan - 1) * (rowGap + rowExtraGap);
    }
    nscoord colOffset = colStartOffset + it->colStart * (colGap + colExtraGap);
    for (k = 0; k < it->colStart; k++) colOffset += colW[k];
    nscoord x = isRTL ? (bpLeft + containerW - colOffset - w)
                      : (bpLeft + colOffset);
    nscoord y = bpTop + rowStartOffset + it->rowStart * (rowGap + rowExtraGap);
    for (k = 0; k < it->rowStart; k++) y += rowH[k];

    const nsStylePosition* cpos = it->frame->GetStyleContext()->GetStylePosition();
    const nsRZFlexGridData* cposFG = cpos->FlexGrid();
    PRUint8 jSelf = cposFG->mJustifySelf;
    PRUint8 jAlign = (jSelf == NS_STYLE_JUSTIFY_SELF_AUTO)
                     ? RZMapJustifyItemsToSelf(posFG->mJustifyItems)
                     : jSelf;
    PRUint8 aSelf = cposFG->mAlignSelf;
    PRUint8 aAlign = (aSelf == NS_STYLE_ALIGN_SELF_AUTO)
                     ? RZMapAlignItemsToSelf(posFG->mAlignItems)
                     : aSelf;
    PRBool isWidthAuto = (eStyleUnit_Auto == cpos->mWidth.GetUnit());
    PRBool isHeightAuto = (eStyleUnit_Auto == cpos->mHeight.GetUnit());
    PRBool willStretch = !wAuto &&
      (!gridModernEnabled ||
       (isWidthAuto && (jAlign == NS_STYLE_JUSTIFY_SELF_STRETCH ||
                        jAlign == NS_STYLE_JUSTIFY_SELF_NORMAL)));
    PRBool willStretchH = !hAuto &&
      (!gridModernEnabled ||
       (isHeightAuto && aAlign == NS_STYLE_ALIGN_SELF_STRETCH));

    nsSize curSize = it->frame->GetSize();
    if (isIncremental && !it->wasDirty && willStretch && willStretchH &&
        curSize.width == w && (hAuto || curSize.height == h)) {
      /* Incremental reflow fast path (card 244): clean sibling grid items whose
         track sizes did not change only need repositioning if moved. */
      nsPoint curPos = it->frame->GetPosition();
      if (curPos.x != x || curPos.y != y) {
        it->frame->SetPosition(nsPoint(x, y));
        nsContainerFrame::PositionFrameView(it->frame);
        nsContainerFrame::PositionChildViews(it->frame);
      }
    } else {
      nsSize availFinal(wAuto ? availW : w, hAuto ? NS_UNCONSTRAINEDSIZE : h);
      nsHTMLReflowState rsFinal(aPresContext, aReflowState, it->frame, availFinal);
      rsFinal.reason = eReflowReason_Resize;
      RZApplyBlockifiedInlineSize(it->frame, rsFinal,
                                  wAuto ? availW : w, wAuto ? widthDefinite : PR_TRUE,
                                  hAuto ? availH : h, hAuto ? heightDefinite : PR_TRUE,
                                  PR_FALSE);
      if (!wAuto) {
        if (willStretch) {
          nscoord cw = w - rsFinal.mComputedBorderPadding.LeftRight();
          if (cw < 0) cw = 0;
          rsFinal.mComputedWidth = cw;
          rsFinal.availableWidth = w;
        } else if (isWidthAuto) {
          nscoord fitW = it->prefISize;
          if (fitW > w) {
            fitW = PR_MAX(it->minISize, w);
          }
          nscoord cw = fitW - rsFinal.mComputedBorderPadding.LeftRight();
          if (cw < 0) cw = 0;
          rsFinal.mComputedWidth = cw;
          rsFinal.availableWidth = fitW;
        }
      }
      if (!hAuto && willStretchH) {
        nscoord ch = h - rsFinal.mComputedBorderPadding.TopBottom();
        if (ch < 0) ch = 0;
        rsFinal.mComputedHeight = ch;
        rsFinal.availableHeight = h;
      }
      if (it->frame->GetStateBits() & NS_FRAME_FIRST_REFLOW) {
        rsFinal.reason = eReflowReason_Initial;
      }
      if (it->reflowState &&
          it->reflowState->mComputedWidth == rsFinal.mComputedWidth &&
          it->reflowState->availableWidth == rsFinal.availableWidth &&
          it->reflowState->mComputedHeight == rsFinal.mComputedHeight &&
          it->reflowState->availableHeight == rsFinal.availableHeight &&
          curSize.width == it->metrics->width &&
          curSize.height == it->metrics->height) {
        nscoord alignedX = x;
        if (!wAuto && !willStretch) {
          alignedX += RZComputeItemAlignOffset(w, it->metrics->width, jAlign, PR_FALSE, isRTL);
        }
        nscoord alignedY = y;
        if (!hAuto && !willStretchH) {
          alignedY += RZComputeItemAlignOffset(h, it->metrics->height, aAlign, PR_TRUE, isRTL);
        }
        nsPoint curPos = it->frame->GetPosition();
        if (curPos.x != alignedX || curPos.y != alignedY) {
          it->frame->SetPosition(nsPoint(alignedX, alignedY));
          nsContainerFrame::PositionFrameView(it->frame);
          nsContainerFrame::PositionChildViews(it->frame);
        }
      } else {
        it->frame->AddStateBits(NS_FRAME_IS_DIRTY);
        nsReflowStatus childStatus = NS_FRAME_COMPLETE;
        {
          nsAutoSpaceManager itemSM(rsFinal);
          itemSM.CreateSpaceManagerFor(aPresContext, it->frame);
          ReflowChild(it->frame, aPresContext, *it->metrics, rsFinal, x, y,
                      0, childStatus);
          nscoord alignedX = x;
          if (!wAuto && !willStretch) {
            alignedX += RZComputeItemAlignOffset(w, it->metrics->width, jAlign, PR_FALSE, isRTL);
          }
          nscoord alignedY = y;
          if (!hAuto && !willStretchH) {
            alignedY += RZComputeItemAlignOffset(h, it->metrics->height, aAlign, PR_TRUE, isRTL);
          }
          FinishReflowChild(it->frame, aPresContext, &rsFinal, *it->metrics,
                            alignedX, alignedY, 0);
        }
      }
    }
  }

  /* RetroZilla: Pass 1 measured items before column widths were finalized.
     Now that Pass 2 has reflowed every item at its final column width,
     re-sync content-sized (auto) row track heights from the actual Pass 2
     item heights and shift any moved rows so subsequent rows (such as a
     page footer below wrapping or multi-column content) never overlap. */
  if (rowCount > 0 && nItems > 0) {
    nscoord* pass2RowH = new nscoord[rowCount];
    if (pass2RowH) {
      PRInt32 rIdx;
      for (rIdx = 0; rIdx < rowCount; rIdx++) {
        pass2RowH[rIdx] = rowAuto[rIdx] ? 0 : rowH[rIdx];
      }
      for (i = 0; i < nItems; i++) {
        RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(i));
        if (it->rowSpan == 1 && it->rowStart < rowCount && rowAuto[it->rowStart]) {
          if (it->metrics->height > pass2RowH[it->rowStart]) {
            pass2RowH[it->rowStart] = it->metrics->height;
          }
        }
      }
      for (i = 0; i < nItems; i++) {
        RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(i));
        if (it->rowSpan > 1) {
          nscoord spanH = (it->rowSpan - 1) * rowGap;
          PRInt32 autoSpan = 0;
          PRInt32 s;
          for (s = 0; s < it->rowSpan; s++) {
            PRInt32 r = it->rowStart + s;
            if (r >= rowCount) break;
            spanH += pass2RowH[r];
            if (rowAuto[r]) autoSpan++;
          }
          if (autoSpan > 0 && it->metrics->height > spanH) {
            nscoord extra = (it->metrics->height - spanH) / autoSpan;
            nscoord rem = (it->metrics->height - spanH) - extra * autoSpan;
            for (s = 0; s < it->rowSpan; s++) {
              PRInt32 r = it->rowStart + s;
              if (r >= rowCount) break;
              if (rowAuto[r]) {
                pass2RowH[r] += extra;
                autoSpan--;
                if (autoSpan == 0) pass2RowH[r] += rem;
              }
            }
          }
        }
      }
      PRBool rowsChanged = PR_FALSE;
      for (rIdx = 0; rIdx < rowCount; rIdx++) {
        if (rowAuto[rIdx]) {
          if (rowMin[rIdx] >= 0 && pass2RowH[rIdx] < rowMin[rIdx]) {
            pass2RowH[rIdx] = rowMin[rIdx];
          }
          if (rowFr[rIdx] <= 0.0f && rowMax[rIdx] >= 0 &&
              pass2RowH[rIdx] > rowMax[rIdx]) {
            pass2RowH[rIdx] = rowMax[rIdx];
          }
          if (pass2RowH[rIdx] != rowH[rIdx]) {
            rowsChanged = PR_TRUE;
          }
        }
      }
      if (rowsChanged) {
        nscoord newRowStartOffset = 0;
        nscoord newRowExtraGap = 0;
        if (gridModernEnabled) {
          RZComputeContentAlignment(heightDefinite, availH, rowCount, pass2RowH,
                                    rowGap, posFG->mAlignContent, PR_TRUE,
                                    newRowStartOffset, newRowExtraGap);
        }
        for (i = 0; i < nItems; i++) {
          RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(i));
          nscoord newCellY = bpTop + newRowStartOffset +
                             it->rowStart * (rowGap + newRowExtraGap);
          nscoord oldCellY = bpTop + rowStartOffset +
                             it->rowStart * (rowGap + rowExtraGap);
          for (rIdx = 0; rIdx < it->rowStart && rIdx < rowCount; rIdx++) {
            newCellY += pass2RowH[rIdx];
            oldCellY += rowH[rIdx];
          }
          nsPoint pos = it->frame->GetPosition();
          nscoord finalY = newCellY + (pos.y - oldCellY);
          if (pos.y != finalY) {
            pos.y = finalY;
            it->frame->SetPosition(pos);
            nsContainerFrame::PositionFrameView(it->frame);
            nsContainerFrame::PositionChildViews(it->frame);
          }
        }
        for (rIdx = 0; rIdx < rowCount; rIdx++) {
          rowH[rIdx] = pass2RowH[rIdx];
        }
      }
      delete[] pass2RowH;
    }
  }

  /* Container size: definite axis uses the available size, otherwise the
     sum of the track sizes clamped to min/max constraints. */
  nscoord contentH = rowGap * (rowCount - 1);
  for (k = 0; k < rowCount; k++) contentH += rowH[k];
  nscoord finalContentW = widthDefinite ? availW : contentW;
  nscoord finalContentH = heightDefinite ? availH : contentH;
  if (!widthDefinite) {
    if (aReflowState.mComputedMinWidth > 0 &&
        finalContentW < aReflowState.mComputedMinWidth) {
      finalContentW = aReflowState.mComputedMinWidth;
    }
    if (aReflowState.mComputedMaxWidth != NS_UNCONSTRAINEDSIZE &&
        finalContentW > aReflowState.mComputedMaxWidth) {
      finalContentW = aReflowState.mComputedMaxWidth;
    }
  }
  if (!heightDefinite) {
    if (aReflowState.mComputedMinHeight > 0 &&
        finalContentH < aReflowState.mComputedMinHeight) {
      finalContentH = aReflowState.mComputedMinHeight;
    }
    if (aReflowState.mComputedMaxHeight != NS_UNCONSTRAINEDSIZE &&
        finalContentH > aReflowState.mComputedMaxHeight) {
      finalContentH = aReflowState.mComputedMaxHeight;
    }
  }
  aDesiredSize.width =
    finalContentW + aReflowState.mComputedBorderPadding.LeftRight();
  aDesiredSize.height =
    finalContentH + aReflowState.mComputedBorderPadding.TopBottom();
  aDesiredSize.ascent = aDesiredSize.height;
  aDesiredSize.descent = 0;
  if (aDesiredSize.mFlags & NS_REFLOW_CALC_MAX_WIDTH) {
    aDesiredSize.mMaximumWidth =
      finalContentW + aReflowState.mComputedBorderPadding.LeftRight();
  }
  if (aDesiredSize.mComputeMEW) {
    nscoord mewContent = colGap * (colCount - 1);
    for (k = 0; k < colCount; k++) {
      nscoord trackMin = colW[k];
      if (colAuto[k] || colFr[k] > 0.0f) {
        nscoord itemMinSum = 0;
        for (i = 0; i < nItems; i++) {
          RZGridItem* git = NS_STATIC_CAST(RZGridItem*, items.ElementAt(i));
          if (git->colSpan == 1 && git->colStart == k && git->minISize > itemMinSum) {
            itemMinSum = git->minISize;
          }
        }
        if (colMin[k] >= 0 && itemMinSum < colMin[k]) itemMinSum = colMin[k];
        if (colFr[k] > 0.0f) {
          trackMin = itemMinSum;
        } else if (itemMinSum < trackMin) {
          trackMin = itemMinSum;
        }
      }
      mewContent += trackMin;
    }
    aDesiredSize.mMaxElementWidth =
      (widthDefinite ? availW : mewContent) + aReflowState.mComputedBorderPadding.LeftRight();
  }
  aDesiredSize.mOverflowArea.SetRect(0, 0, aDesiredSize.width, aDesiredSize.height);

  for (i = 0; i < nItems; i++) {
    RZGridItem* it = NS_STATIC_CAST(RZGridItem*, items.ElementAt(i));
    if (it->metrics) {
      nsRect childOverflow = it->metrics->mOverflowArea + it->frame->GetPosition();
      aDesiredSize.mOverflowArea.UnionRect(aDesiredSize.mOverflowArea, childOverflow);
      delete it->metrics;
    }
    delete it->reflowState;
    delete it;
  }
  delete[] colW;
  delete[] rowH;
  delete[] colAuto;
  delete[] rowAuto;
  delete[] colFr;
  delete[] rowFr;
  delete[] colMin;
  delete[] colMax;
  delete[] rowMin;
  delete[] rowMax;
  delete[] colAutoFit;
  delete[] rowAutoFit;
  {
    PRInt32 a, na = areas.Count();
    for (a = 0; a < na; a++) {
      delete NS_STATIC_CAST(RZGridArea*, areas.ElementAt(a));
    }
  }
  {
    PRInt32 a, na = colLineNames.Count();
    for (a = 0; a < na; a++) {
      delete NS_STATIC_CAST(RZGridLineName*, colLineNames.ElementAt(a));
    }
    na = rowLineNames.Count();
    for (a = 0; a < na; a++) {
      delete NS_STATIC_CAST(RZGridLineName*, rowLineNames.ElementAt(a));
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsGridContainerFrame::ReflowDirtyChild(nsIPresShell* aPresShell,
                                       nsIFrame*     aChild)
{
  AddStateBits(NS_FRAME_IS_DIRTY);
  if (aPresShell && !(GetStateBits() & NS_FRAME_HAS_DIRTY_CHILDREN)) {
    AddStateBits(NS_FRAME_HAS_DIRTY_CHILDREN);
    if (mParent) {
      return mParent->ReflowDirtyChild(aPresShell, this);
    }
    aPresShell->AppendReflowCommand(this, eReflowType_ReflowDirty, nsnull);
  }
  return NS_OK;
}

NS_IMETHODIMP
nsGridContainerFrame::AppendFrames(nsIAtom*  aListName,
                                   nsIFrame* aFrameList)
{
  if (aListName) {
    return NS_ERROR_INVALID_ARG;
  }
  if (aFrameList) {
    mFrames.AppendFrames(this, aFrameList);
    nsPresContext* pc = GetPresContext();
    RZ_InvalidateIntrinsicISizes(pc, this);
    if (pc) {
      ReflowDirtyChild(pc->PresShell(), nsnull);
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsGridContainerFrame::InsertFrames(nsIAtom*  aListName,
                                   nsIFrame* aPrevFrame,
                                   nsIFrame* aFrameList)
{
  if (aListName) {
    return NS_ERROR_INVALID_ARG;
  }
  if (aFrameList) {
    mFrames.InsertFrames(this, aPrevFrame, aFrameList);
    nsPresContext* pc = GetPresContext();
    RZ_InvalidateIntrinsicISizes(pc, this);
    if (pc) {
      ReflowDirtyChild(pc->PresShell(), nsnull);
    }
  }
  return NS_OK;
}

NS_IMETHODIMP
nsGridContainerFrame::RemoveFrame(nsIAtom*  aListName,
                                  nsIFrame* aOldFrame)
{
  if (aListName) {
    return NS_ERROR_INVALID_ARG;
  }
  if (aOldFrame) {
    nsPresContext* pc = GetPresContext();
    mFrames.DestroyFrame(pc, aOldFrame);
    RZ_InvalidateIntrinsicISizes(pc, this);
    if (pc) {
      ReflowDirtyChild(pc->PresShell(), nsnull);
    }
  }
  return NS_OK;
}
