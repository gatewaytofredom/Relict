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
 * The Original Code is Mozilla Communicator client code.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   Original Author: David W. Hyatt (hyatt@netscape.com)
 *   Daniel Glazman <glazman@netscape.com>
 *   Roger B. Sidje <rbs@maths.uq.edu.au>
 *   Mats Palmgren <mats.palmgren@bredband.net>
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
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


/* RetroZilla (card 193): modern style computation seam translation unit
   (var()/calc()/min()/max()/clamp() math evaluation via CalcLength and
   RZEvalMathNode, percent-basis resolution against ancestor boxes, and
   the SetCoord/SetColor value setters used by Flex/Grid/Transform/
   Gradient/mask-image resolution).  Compiled as its own TU (listed in
   Makefile.in); it defines RZ_RULE_NODE_MODERN_TU and includes
   nsRuleNode.cpp, whose guard skips the non-modern code in this TU. */

#define RZ_RULE_NODE_MODERN_TU
#include "nsRuleNode.cpp"
#include "nsContentUtils.h"
#include "nsIRenderingContext.h"
#include <math.h>

nscoord CalcLength(const nsCSSValue& aValue,
                   const nsFont* aFont, 
                   nsStyleContext* aStyleContext,
                   nsPresContext* aPresContext,
                   PRBool& aInherited)
{
  NS_ASSERTION(aValue.IsLengthUnit(), "not a length unit");
  if (aValue.IsFixedLengthUnit()) {
    return aValue.GetLengthTwips();
  }
  nsCSSUnit unit = aValue.GetUnit();
  if (unit == eCSSUnit_Pixel) {
    return NSFloatPixelsToTwips(aValue.GetFloatValue(),
                                aPresContext->ScaledPixelsToTwips());
  }
  // Common code for all units other than pixels:
  aInherited = PR_TRUE;
  if (unit >= eCSSUnit_ViewportWidth && unit <= eCSSUnit_ViewportMax) {
    // Computed values now depend on the viewport, so a resize has to
    // recompute styles, exactly as for viewport media queries.
    aPresContext->SetHasViewportMediaQueries(PR_TRUE);
  }
  const nsFont* font;
  if (aStyleContext) {
    font = &aStyleContext->GetStyleFont()->mFont;
  } else {
    font = aFont;
  }
  switch (unit) {
    case eCSSUnit_EM: {
      return NSToCoordRound(aValue.GetFloatValue() * (float)font->size);
    }
    case eCSSUnit_Char: {
      nscoord zeroWidth = 0;
      nsCOMPtr<nsIFontMetrics> fm = aPresContext ? aPresContext->GetMetricsFor(*font) : nsnull;
      nsIDeviceContext* dc = aPresContext ? aPresContext->DeviceContext() : nsnull;
      nsIRenderingContext* rawRC = nsnull;
      if (fm && dc && NS_SUCCEEDED(dc->CreateRenderingContext(rawRC)) && rawRC) {
        nsCOMPtr<nsIRenderingContext> rc = dont_AddRef(rawRC);
        rc->SetFont(fm);
        PRUnichar zero = PRUnichar('0');
        if (NS_FAILED(rc->GetWidth(zero, zeroWidth)) || zeroWidth <= 0) {
          zeroWidth = 0;
        }
      }
      if (zeroWidth <= 0 && fm) {
        fm->GetAveCharWidth(zeroWidth);
      }
      if (zeroWidth <= 0) {
        zeroWidth = NSToCoordRound((float)font->size * 0.5f);
      }
      return NSToCoordRound(aValue.GetFloatValue() * (float)zeroWidth);
    }
    case eCSSUnit_EN: {
      return NSToCoordRound((aValue.GetFloatValue() * (float)font->size) / 2.0f);
    }
    case eCSSUnit_XHeight: {
      nsCOMPtr<nsIFontMetrics> fm = aPresContext->GetMetricsFor(*font);
      nscoord xHeight;
      fm->GetXHeight(xHeight);
      return NSToCoordRound(aValue.GetFloatValue() * (float)xHeight);
    }
    case eCSSUnit_CapHeight: {
      NS_NOTYETIMPLEMENTED("cap height unit");
      nscoord capHeight = ((font->size / 3) * 2); // XXX HACK!
      return NSToCoordRound(aValue.GetFloatValue() * (float)capHeight);
    }
    case eCSSUnit_RootEM: {
      nscoord rootSize;
      if (aStyleContext) {
        nsStyleContext* root = aStyleContext;
        while (root->GetParent()) {
          root = root->GetParent();
        }
        rootSize = root->GetStyleFont()->mFont.size;
      } else if (aFont) {
        rootSize = aFont->size;
      } else {
        rootSize = aPresContext->GetDefaultFont(kPresContext_DefaultVariableFont_ID)->size;
      }
      return NSToCoordRound(aValue.GetFloatValue() * (float)rootSize);
    }
    case eCSSUnit_ViewportWidth: {
      nsRect visArea = aPresContext->GetVisibleArea();
      return NSToCoordRound((float)visArea.width * (aValue.GetFloatValue() / 100.0f));
    }
    case eCSSUnit_ViewportHeight: {
      nsRect visArea = aPresContext->GetVisibleArea();
      return NSToCoordRound((float)visArea.height * (aValue.GetFloatValue() / 100.0f));
    }
    case eCSSUnit_ViewportMin: {
      nsRect visArea = aPresContext->GetVisibleArea();
      nscoord minDim = visArea.width < visArea.height ? visArea.width : visArea.height;
      return NSToCoordRound((float)minDim * (aValue.GetFloatValue() / 100.0f));
    }
    case eCSSUnit_ViewportMax: {
      nsRect visArea = aPresContext->GetVisibleArea();
      nscoord maxDim = visArea.width > visArea.height ? visArea.width : visArea.height;
      return NSToCoordRound((float)maxDim * (aValue.GetFloatValue() / 100.0f));
    }
    default:
      NS_NOTREACHED("unexpected unit");
      break;
  }
  return 0;
}


/* RetroZilla (card 034 / 144): complete CSS Values 4 math evaluation for
   min()/max()/clamp()/calc(), nested math, mixed units (px/em/rem/vw/vh/
   vmin/vmax/%), and arithmetic expressions (+, -, *, /). */

static nscoord
RZSideCoordForBasis(const nsStyleSides& aSides, PRUint8 aSide, nscoord aBasis)
{
  nsStyleCoord c;
  aSides.Get(aSide, c);
  if (c.GetUnit() == eStyleUnit_Coord) {
    return c.GetCoordValue();
  }
  if (c.GetUnit() == eStyleUnit_Percent) {
    return NSToCoordRound((float)aBasis * c.GetPercentValue());
  }
  if (c.GetUnit() == eStyleUnit_Calc) {
    return c.ResolveCalc(aBasis);
  }
  return 0;
}

static nscoord
RZResolveAncestorWidth(nsStyleContext* aAnc, nsPresContext* aPresContext,
                       PRInt32 aDepth)
{
  if (!aAnc || aDepth > 64) {
    return aPresContext->GetVisibleArea().width;
  }
  const nsStylePosition* pos = aAnc->GetStylePosition();
  nscoord w = 0;
  if (pos->mWidth.GetUnit() == eStyleUnit_Coord) {
    w = pos->mWidth.GetCoordValue();
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER ||
        pos->mBoxSizing == NS_STYLE_BOX_SIZING_PADDING) {
      const nsStylePadding* pad = aAnc->GetStylePadding();
      w -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_LEFT, w);
      w -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_RIGHT, w);
    }
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) {
      const nsStyleBorder* bdr = aAnc->GetStyleBorder();
      w -= bdr->GetBorderWidth(NS_SIDE_LEFT);
      w -= bdr->GetBorderWidth(NS_SIDE_RIGHT);
    }
  } else if (pos->mWidth.GetUnit() == eStyleUnit_Percent ||
             pos->mWidth.GetUnit() == eStyleUnit_Calc) {
    nscoord pw = RZResolveAncestorWidth(aAnc->GetParent(), aPresContext, aDepth + 1);
    w = (pos->mWidth.GetUnit() == eStyleUnit_Calc)
      ? pos->mWidth.ResolveCalc(pw)
      : NSToCoordRound((float)pw * pos->mWidth.GetPercentValue());
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER ||
        pos->mBoxSizing == NS_STYLE_BOX_SIZING_PADDING) {
      const nsStylePadding* pad = aAnc->GetStylePadding();
      w -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_LEFT, pw);
      w -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_RIGHT, pw);
    }
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) {
      const nsStyleBorder* bdr = aAnc->GetStyleBorder();
      w -= bdr->GetBorderWidth(NS_SIDE_LEFT);
      w -= bdr->GetBorderWidth(NS_SIDE_RIGHT);
    }
  } else {
    nscoord pw = RZResolveAncestorWidth(aAnc->GetParent(), aPresContext, aDepth + 1);
    const nsStyleMargin* mgn = aAnc->GetStyleMargin();
    const nsStylePadding* pad = aAnc->GetStylePadding();
    const nsStyleBorder* bdr = aAnc->GetStyleBorder();
    w = pw;
    w -= RZSideCoordForBasis(mgn->mMargin, NS_SIDE_LEFT, pw);
    w -= RZSideCoordForBasis(mgn->mMargin, NS_SIDE_RIGHT, pw);
    w -= bdr->GetBorderWidth(NS_SIDE_LEFT);
    w -= bdr->GetBorderWidth(NS_SIDE_RIGHT);
    w -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_LEFT, pw);
    w -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_RIGHT, pw);
  }
  if (pos->mMaxWidth.GetUnit() == eStyleUnit_Coord &&
      w > pos->mMaxWidth.GetCoordValue()) {
    w = pos->mMaxWidth.GetCoordValue();
  }
  if (pos->mMinWidth.GetUnit() == eStyleUnit_Coord &&
      w < pos->mMinWidth.GetCoordValue()) {
    w = pos->mMinWidth.GetCoordValue();
  }
  if (w < 0) w = 0;
  return w;
}

static nscoord
RZResolveAncestorHeight(nsStyleContext* aAnc, nsPresContext* aPresContext,
                        PRInt32 aDepth)
{
  if (!aAnc || aDepth > 64) {
    return aPresContext->GetVisibleArea().height;
  }
  const nsStylePosition* pos = aAnc->GetStylePosition();
  if (pos->mHeight.GetUnit() == eStyleUnit_Coord) {
    nscoord h = pos->mHeight.GetCoordValue();
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER ||
        pos->mBoxSizing == NS_STYLE_BOX_SIZING_PADDING) {
      const nsStylePadding* pad = aAnc->GetStylePadding();
      nscoord bw = RZResolveAncestorWidth(aAnc->GetParent(), aPresContext, aDepth + 1);
      h -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_TOP, bw);
      h -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_BOTTOM, bw);
    }
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) {
      const nsStyleBorder* bdr = aAnc->GetStyleBorder();
      h -= bdr->GetBorderWidth(NS_SIDE_TOP);
      h -= bdr->GetBorderWidth(NS_SIDE_BOTTOM);
    }
    if (pos->mMaxHeight.GetUnit() == eStyleUnit_Coord &&
        h > pos->mMaxHeight.GetCoordValue()) {
      h = pos->mMaxHeight.GetCoordValue();
    }
    if (pos->mMinHeight.GetUnit() == eStyleUnit_Coord &&
        h < pos->mMinHeight.GetCoordValue()) {
      h = pos->mMinHeight.GetCoordValue();
    }
    if (h < 0) h = 0;
    return h;
  }
  if (pos->mHeight.GetUnit() == eStyleUnit_Percent ||
      pos->mHeight.GetUnit() == eStyleUnit_Calc) {
    nscoord ph = RZResolveAncestorHeight(aAnc->GetParent(), aPresContext, aDepth + 1);
    nscoord h = (pos->mHeight.GetUnit() == eStyleUnit_Calc)
      ? pos->mHeight.ResolveCalc(ph)
      : NSToCoordRound((float)ph * pos->mHeight.GetPercentValue());
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER ||
        pos->mBoxSizing == NS_STYLE_BOX_SIZING_PADDING) {
      const nsStylePadding* pad = aAnc->GetStylePadding();
      nscoord bw = RZResolveAncestorWidth(aAnc->GetParent(), aPresContext, aDepth + 1);
      h -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_TOP, bw);
      h -= RZSideCoordForBasis(pad->mPadding, NS_SIDE_BOTTOM, bw);
    }
    if (pos->mBoxSizing == NS_STYLE_BOX_SIZING_BORDER) {
      const nsStyleBorder* bdr = aAnc->GetStyleBorder();
      h -= bdr->GetBorderWidth(NS_SIDE_TOP);
      h -= bdr->GetBorderWidth(NS_SIDE_BOTTOM);
    }
    if (pos->mMaxHeight.GetUnit() == eStyleUnit_Coord &&
        h > pos->mMaxHeight.GetCoordValue()) {
      h = pos->mMaxHeight.GetCoordValue();
    }
    if (pos->mMinHeight.GetUnit() == eStyleUnit_Coord &&
        h < pos->mMinHeight.GetCoordValue()) {
      h = pos->mMinHeight.GetCoordValue();
    }
    if (h < 0) h = 0;
    return h;
  }
  return RZResolveAncestorHeight(aAnc->GetParent(), aPresContext, aDepth + 1);
}

static PRBool
RZResolvePercentBasis(RZPercentBasis aBasis, const nsFont* aFont,
                      nsStyleContext* aStyleContext, nsPresContext* aPresContext,
                      nscoord& aOutBasis)
{
  switch (aBasis) {
    case eRZPercent_Width:
      aOutBasis = RZResolveAncestorWidth(
        aStyleContext ? aStyleContext->GetParent() : nsnull, aPresContext, 0);
      return PR_TRUE;
    case eRZPercent_Height:
      aOutBasis = RZResolveAncestorHeight(
        aStyleContext ? aStyleContext->GetParent() : nsnull, aPresContext, 0);
      return PR_TRUE;
    case eRZPercent_FontSize:
      if (aFont) {
        aOutBasis = aFont->size;
        return PR_TRUE;
      }
      return PR_FALSE;
    case eRZPercent_LineHeight:
      if (aStyleContext) {
        aOutBasis = aStyleContext->GetStyleFont()->mFont.size;
        return PR_TRUE;
      }
      return PR_FALSE;
    default:
      return PR_FALSE;
  }
}

static PRBool
RZReconcileLengthTypes(RZMathVal& aLeft, RZMathVal& aRight)
{
  if (aLeft.mIsLength == aRight.mIsLength) {
    return PR_TRUE;
  }
  if (aLeft.mIsLength && !aRight.mIsLength && aRight.mValue == 0.0) {
    aRight.mIsLength = PR_TRUE;
    return PR_TRUE;
  }
  if (!aLeft.mIsLength && aRight.mIsLength && aLeft.mValue == 0.0) {
    aLeft.mIsLength = PR_TRUE;
    return PR_TRUE;
  }
  return PR_FALSE;
}

static PRBool
RZComputeRoundedValue(PRInt32 aStrategy, double aVal, double aStep,
                      double& aOut)
{
  double step = fabs(aStep);
  if (step == 0.0 || aVal != aVal || step != step) {
    return PR_FALSE;
  }
  double ratio = aVal / step;
  double mult;
  switch (aStrategy) {
    case NS_CSS_ROUND_UP:
      mult = ceil(ratio);
      break;
    case NS_CSS_ROUND_DOWN:
      mult = floor(ratio);
      break;
    case NS_CSS_ROUND_TO_ZERO:
      mult = (ratio >= 0.0) ? floor(ratio) : ceil(ratio);
      break;
    case NS_CSS_ROUND_NEAREST:
    default:
      mult = floor(ratio + 0.5);
      break;
  }
  aOut = mult * step;
  return PR_TRUE;
}

static PRBool
RZEvalMathNode(const nsCSSValue& aNode, const nsFont* aFont,
               nsStyleContext* aStyleContext, nsPresContext* aPresContext,
               RZPercentBasis aPercentBasis, PRBool& aInherited,
               PRInt32 aDepth, RZMathVal& aOut)
{
  if (aDepth > 32) {
    return PR_FALSE;
  }
  if (aNode.IsLengthUnit()) {
    nscoord len;
    if (aFont) {
      // Called from SetFont: avoid calling aStyleContext->GetStyleFont().
      if (aNode.GetUnit() == eCSSUnit_RootEM) {
        aInherited = PR_TRUE;
        nsStyleContext* root = aStyleContext ? aStyleContext->GetParent() : nsnull;
        nscoord rootSize;
        if (root) {
          while (root->GetParent()) {
            root = root->GetParent();
          }
          rootSize = root->GetStyleFont()->mFont.size;
        } else {
          rootSize = aFont->size;
        }
        len = NSToCoordRound(aNode.GetFloatValue() * (float)rootSize);
      } else {
        len = CalcLength(aNode, aFont, nsnull, aPresContext, aInherited);
      }
    } else {
      len = CalcLength(aNode, nsnull, aStyleContext, aPresContext, aInherited);
    }
    aOut.mValue = (double)len;
    aOut.mIsLength = PR_TRUE;
    return PR_TRUE;
  }
  if (aNode.GetUnit() == eCSSUnit_Percent) {
    aInherited = PR_TRUE;
    nscoord basis = 0;
    if (!RZResolvePercentBasis(aPercentBasis, aFont, aStyleContext,
                               aPresContext, basis)) {
      return PR_FALSE;
    }
    aOut.mValue = (double)basis * (double)aNode.GetPercentValue();
    aOut.mIsLength = PR_TRUE;
    return PR_TRUE;
  }
  if (aNode.GetUnit() == eCSSUnit_Number) {
    aOut.mValue = (double)aNode.GetFloatValue();
    aOut.mIsLength = PR_FALSE;
    return PR_TRUE;
  }
  if (aNode.GetUnit() != eCSSUnit_Array) {
    return PR_FALSE;
  }

  nsCSSValue::Array* arr = aNode.GetArrayValue();
  if (!arr || arr->Count() < 2 ||
      arr->Item(0).GetUnit() != eCSSUnit_Enumerated) {
    return PR_FALSE;
  }
  PRInt32 fn = arr->Item(0).GetIntValue();
  PRUint16 count = arr->Count();

  if (fn == NS_CSS_MATH_CALC) {
    if (count != 2) return PR_FALSE;
    return RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                          aPercentBasis, aInherited, aDepth + 1, aOut);
  }
  if (fn == NS_CSS_MATH_ADD || fn == NS_CSS_MATH_SUB) {
    if (count != 3) return PR_FALSE;
    RZMathVal lhs, rhs;
    if (!RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, lhs) ||
        !RZEvalMathNode(arr->Item(2), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, rhs)) {
      return PR_FALSE;
    }
    if (!RZReconcileLengthTypes(lhs, rhs)) {
      return PR_FALSE;
    }
    aOut.mValue = (fn == NS_CSS_MATH_ADD) ? (lhs.mValue + rhs.mValue)
                                          : (lhs.mValue - rhs.mValue);
    aOut.mIsLength = lhs.mIsLength;
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_MUL) {
    if (count != 3) return PR_FALSE;
    RZMathVal lhs, rhs;
    if (!RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, lhs) ||
        !RZEvalMathNode(arr->Item(2), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, rhs)) {
      return PR_FALSE;
    }
    if (lhs.mIsLength && rhs.mIsLength) {
      return PR_FALSE;
    }
    aOut.mValue = lhs.mValue * rhs.mValue;
    aOut.mIsLength = lhs.mIsLength || rhs.mIsLength;
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_DIV) {
    if (count != 3) return PR_FALSE;
    RZMathVal lhs, rhs;
    if (!RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, lhs) ||
        !RZEvalMathNode(arr->Item(2), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, rhs)) {
      return PR_FALSE;
    }
    if (rhs.mValue == 0.0 || (!lhs.mIsLength && rhs.mIsLength)) {
      return PR_FALSE;
    }
    aOut.mValue = lhs.mValue / rhs.mValue;
    aOut.mIsLength = (lhs.mIsLength && !rhs.mIsLength) ? PR_TRUE : PR_FALSE;
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_CLAMP) {
    if (count != 4) return PR_FALSE;
    RZMathVal mn, val, mx;
    if (!RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, mn) ||
        !RZEvalMathNode(arr->Item(2), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, val) ||
        !RZEvalMathNode(arr->Item(3), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, mx)) {
      return PR_FALSE;
    }
    if (!RZReconcileLengthTypes(mn, val) ||
        !RZReconcileLengthTypes(val, mx) ||
        !RZReconcileLengthTypes(mn, val)) {
      return PR_FALSE;
    }
    // CSS Values 4: clamp(MIN, VAL, MAX) = max(MIN, min(VAL, MAX))
    double res = val.mValue;
    if (res > mx.mValue) res = mx.mValue;
    if (res < mn.mValue) res = mn.mValue;
    aOut.mValue = res;
    aOut.mIsLength = mn.mIsLength;
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_MIN || fn == NS_CSS_MATH_MAX) {
    RZMathVal best;
    if (!RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, best)) {
      return PR_FALSE;
    }
    PRUint16 i;
    for (i = 2; i < count; ++i) {
      RZMathVal cur;
      if (!RZEvalMathNode(arr->Item(i), aFont, aStyleContext, aPresContext,
                          aPercentBasis, aInherited, aDepth + 1, cur)) {
        return PR_FALSE;
      }
      if (!RZReconcileLengthTypes(best, cur)) {
        return PR_FALSE;
      }
      if (fn == NS_CSS_MATH_MIN) {
        if (cur.mValue < best.mValue) best.mValue = cur.mValue;
      } else {
        if (cur.mValue > best.mValue) best.mValue = cur.mValue;
      }
    }
    aOut = best;
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_ABS) {
    if (count != 2) return PR_FALSE;
    RZMathVal inner;
    if (!RZEvalMathNode(arr->Item(1), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, inner)) {
      return PR_FALSE;
    }
    aOut.mValue = fabs(inner.mValue);
    aOut.mIsLength = inner.mIsLength;
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_ROUND) {
    if (count != 4 || arr->Item(1).GetUnit() != eCSSUnit_Enumerated) {
      return PR_FALSE;
    }
    PRInt32 strategy = arr->Item(1).GetIntValue();
    RZMathVal valA, valB;
    if (!RZEvalMathNode(arr->Item(2), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, valA) ||
        !RZEvalMathNode(arr->Item(3), aFont, aStyleContext, aPresContext,
                        aPercentBasis, aInherited, aDepth + 1, valB)) {
      return PR_FALSE;
    }
    if (!RZReconcileLengthTypes(valA, valB)) {
      return PR_FALSE;
    }
    double rounded;
    if (!RZComputeRoundedValue(strategy, valA.mValue, valB.mValue, rounded)) {
      return PR_FALSE;
    }
    aOut.mValue = rounded;
    aOut.mIsLength = valA.mIsLength;
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool
RZEvalMathFunction(const nsCSSValue& aValue,
                   const nsFont* aFont,
                   nsStyleContext* aStyleContext,
                   nsPresContext* aPresContext,
                   RZPercentBasis aPercentBasis,
                   PRBool& aInherited,
                   nscoord& aResult)
{
  if (aValue.GetUnit() != eCSSUnit_Array) {
    return PR_FALSE;
  }
  RZMathVal out;
  if (!RZEvalMathNode(aValue, aFont, aStyleContext, aPresContext,
                      aPercentBasis, aInherited, 0, out)) {
    return PR_FALSE;
  }
  if (!out.mIsLength) {
    if (out.mValue == 0.0) {
      aResult = 0;
      return PR_TRUE;
    }
    return PR_FALSE;
  }
  // Reject NaN (out.mValue != out.mValue) and clamp extreme values.
  if (out.mValue != out.mValue) {
    return PR_FALSE;
  }
  double clamped = out.mValue;
  if (clamped > 100000000.0) clamped = 100000000.0;
  if (clamped < -100000000.0) clamped = -100000000.0;
  aResult = NSToCoordRound((float)clamped);
  return PR_TRUE;
}

struct RZLinearCalcVal {
  double mLength;
  double mPercent;
  double mScalar;
  PRBool mIsLength;
  PRBool mHasPercent;
};

static PRBool
RZEvalLinearCalcNode(const nsCSSValue& aNode,
                     nsStyleContext* aStyleContext,
                     nsPresContext* aPresContext,
                     PRBool& aInherited,
                     PRInt32 aDepth,
                     RZLinearCalcVal& aOut)
{
  if (aDepth > 32) {
    return PR_FALSE;
  }
  if (aNode.IsLengthUnit()) {
    nscoord len = CalcLength(aNode, nsnull, aStyleContext, aPresContext, aInherited);
    aOut.mLength = (double)len;
    aOut.mPercent = 0.0;
    aOut.mScalar = 0.0;
    aOut.mIsLength = PR_TRUE;
    aOut.mHasPercent = PR_FALSE;
    return PR_TRUE;
  }
  if (aNode.GetUnit() == eCSSUnit_Percent) {
    aOut.mLength = 0.0;
    aOut.mPercent = (double)aNode.GetPercentValue();
    aOut.mScalar = 0.0;
    aOut.mIsLength = PR_TRUE;
    aOut.mHasPercent = PR_TRUE;
    return PR_TRUE;
  }
  if (aNode.GetUnit() == eCSSUnit_Number) {
    aOut.mLength = 0.0;
    aOut.mPercent = 0.0;
    aOut.mScalar = (double)aNode.GetFloatValue();
    aOut.mIsLength = PR_FALSE;
    aOut.mHasPercent = PR_FALSE;
    return PR_TRUE;
  }
  if (aNode.GetUnit() != eCSSUnit_Array) {
    return PR_FALSE;
  }
  nsCSSValue::Array* arr = aNode.GetArrayValue();
  if (!arr || arr->Count() < 2 ||
      arr->Item(0).GetUnit() != eCSSUnit_Enumerated) {
    return PR_FALSE;
  }
  PRInt32 fn = arr->Item(0).GetIntValue();
  PRUint16 count = arr->Count();
  if (fn == NS_CSS_MATH_CALC) {
    if (count != 2) return PR_FALSE;
    return RZEvalLinearCalcNode(arr->Item(1), aStyleContext, aPresContext,
                                aInherited, aDepth + 1, aOut);
  }
  if (fn == NS_CSS_MATH_ADD || fn == NS_CSS_MATH_SUB) {
    if (count != 3) return PR_FALSE;
    RZLinearCalcVal lhs, rhs;
    if (!RZEvalLinearCalcNode(arr->Item(1), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, lhs) ||
        !RZEvalLinearCalcNode(arr->Item(2), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, rhs)) {
      return PR_FALSE;
    }
    if (lhs.mIsLength != rhs.mIsLength) {
      if (lhs.mIsLength && rhs.mScalar == 0.0) {
        rhs.mIsLength = PR_TRUE;
        rhs.mLength = 0.0;
        rhs.mPercent = 0.0;
      } else if (rhs.mIsLength && lhs.mScalar == 0.0) {
        lhs.mIsLength = PR_TRUE;
        lhs.mLength = 0.0;
        lhs.mPercent = 0.0;
      } else {
        return PR_FALSE;
      }
    }
    aOut.mIsLength = lhs.mIsLength;
    aOut.mHasPercent = lhs.mHasPercent || rhs.mHasPercent;
    if (lhs.mIsLength) {
      aOut.mLength = (fn == NS_CSS_MATH_ADD) ? (lhs.mLength + rhs.mLength)
                                             : (lhs.mLength - rhs.mLength);
      aOut.mPercent = (fn == NS_CSS_MATH_ADD) ? (lhs.mPercent + rhs.mPercent)
                                              : (lhs.mPercent - rhs.mPercent);
      aOut.mScalar = 0.0;
    } else {
      aOut.mLength = 0.0;
      aOut.mPercent = 0.0;
      aOut.mScalar = (fn == NS_CSS_MATH_ADD) ? (lhs.mScalar + rhs.mScalar)
                                             : (lhs.mScalar - rhs.mScalar);
    }
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_MUL) {
    if (count != 3) return PR_FALSE;
    RZLinearCalcVal lhs, rhs;
    if (!RZEvalLinearCalcNode(arr->Item(1), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, lhs) ||
        !RZEvalLinearCalcNode(arr->Item(2), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, rhs)) {
      return PR_FALSE;
    }
    if (lhs.mIsLength && rhs.mIsLength) {
      return PR_FALSE;
    }
    if (lhs.mIsLength) {
      aOut.mLength = lhs.mLength * rhs.mScalar;
      aOut.mPercent = lhs.mPercent * rhs.mScalar;
      aOut.mScalar = 0.0;
      aOut.mIsLength = PR_TRUE;
      aOut.mHasPercent = lhs.mHasPercent;
    } else if (rhs.mIsLength) {
      aOut.mLength = rhs.mLength * lhs.mScalar;
      aOut.mPercent = rhs.mPercent * lhs.mScalar;
      aOut.mScalar = 0.0;
      aOut.mIsLength = PR_TRUE;
      aOut.mHasPercent = rhs.mHasPercent;
    } else {
      aOut.mLength = 0.0;
      aOut.mPercent = 0.0;
      aOut.mScalar = lhs.mScalar * rhs.mScalar;
      aOut.mIsLength = PR_FALSE;
      aOut.mHasPercent = PR_FALSE;
    }
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_DIV) {
    if (count != 3) return PR_FALSE;
    RZLinearCalcVal lhs, rhs;
    if (!RZEvalLinearCalcNode(arr->Item(1), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, lhs) ||
        !RZEvalLinearCalcNode(arr->Item(2), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, rhs)) {
      return PR_FALSE;
    }
    if (rhs.mIsLength || rhs.mScalar == 0.0) {
      return PR_FALSE;
    }
    if (lhs.mIsLength) {
      aOut.mLength = lhs.mLength / rhs.mScalar;
      aOut.mPercent = lhs.mPercent / rhs.mScalar;
      aOut.mScalar = 0.0;
      aOut.mIsLength = PR_TRUE;
      aOut.mHasPercent = lhs.mHasPercent;
    } else {
      aOut.mLength = 0.0;
      aOut.mPercent = 0.0;
      aOut.mScalar = lhs.mScalar / rhs.mScalar;
      aOut.mIsLength = PR_FALSE;
      aOut.mHasPercent = PR_FALSE;
    }
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_ABS) {
    if (count != 2) return PR_FALSE;
    RZLinearCalcVal inner;
    if (!RZEvalLinearCalcNode(arr->Item(1), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, inner) ||
        inner.mHasPercent) {
      return PR_FALSE;
    }
    aOut = inner;
    if (aOut.mIsLength) {
      aOut.mLength = fabs(aOut.mLength);
    } else {
      aOut.mScalar = fabs(aOut.mScalar);
    }
    return PR_TRUE;
  }
  if (fn == NS_CSS_MATH_ROUND) {
    if (count != 4 || arr->Item(1).GetUnit() != eCSSUnit_Enumerated) {
      return PR_FALSE;
    }
    PRInt32 strategy = arr->Item(1).GetIntValue();
    RZLinearCalcVal valA, valB;
    if (!RZEvalLinearCalcNode(arr->Item(2), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, valA) ||
        !RZEvalLinearCalcNode(arr->Item(3), aStyleContext, aPresContext,
                              aInherited, aDepth + 1, valB) ||
        valA.mHasPercent || valB.mHasPercent) {
      return PR_FALSE;
    }
    if (valA.mIsLength != valB.mIsLength) {
      if (valA.mIsLength && valB.mScalar == 0.0) {
        valB.mIsLength = PR_TRUE;
        valB.mLength = 0.0;
      } else if (valB.mIsLength && valA.mScalar == 0.0) {
        valA.mIsLength = PR_TRUE;
        valA.mLength = 0.0;
      } else {
        return PR_FALSE;
      }
    }
    double rawA = valA.mIsLength ? valA.mLength : valA.mScalar;
    double rawB = valB.mIsLength ? valB.mLength : valB.mScalar;
    double rounded;
    if (!RZComputeRoundedValue(strategy, rawA, rawB, rounded)) {
      return PR_FALSE;
    }
    aOut.mIsLength = valA.mIsLength;
    aOut.mHasPercent = PR_FALSE;
    aOut.mPercent = 0.0;
    if (valA.mIsLength) {
      aOut.mLength = rounded;
      aOut.mScalar = 0.0;
    } else {
      aOut.mLength = 0.0;
      aOut.mScalar = rounded;
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool SetCoord(const nsCSSValue& aValue, nsStyleCoord& aCoord,
                       const nsStyleCoord& aParentCoord,
                       PRInt32 aMask, nsStyleContext* aStyleContext,
                       nsPresContext* aPresContext, PRBool& aInherited,
                       RZPercentBasis aPercentBasis,
                       PRBool aClampNonNeg)
{
  PRBool  result = PR_TRUE;
  if (aValue.GetUnit() == eCSSUnit_Null) {
    result = PR_FALSE;
  }
  else if (aValue.GetUnit() == eCSSUnit_Array &&
           aValue.GetArrayValue()->Count() == 2 &&
           aValue.GetArrayValue()->Item(0).GetUnit() == eCSSUnit_Enumerated &&
           aValue.GetArrayValue()->Item(0).GetIntValue() == NS_CSS_FUNC_FIT_CONTENT) {
    const nsCSSValue& arg = aValue.GetArrayValue()->Item(1);
    if (arg.GetUnit() == eCSSUnit_Percent) {
      float pct = arg.GetPercentValue();
      if (aClampNonNeg && pct < 0.0f) pct = 0.0f;
      aCoord.SetFitContentPercentValue(pct);
    } else if (arg.GetUnit() == eCSSUnit_Array) {
      nscoord mathResult;
      if (RZEvalMathFunction(arg, nsnull, aStyleContext, aPresContext,
                             aPercentBasis, aInherited, mathResult)) {
        if (aClampNonNeg && mathResult < 0) mathResult = 0;
        aCoord.SetFitContentCoordValue(mathResult);
      } else {
        result = PR_FALSE;
      }
    } else if (arg.IsLengthUnit()) {
      nscoord len = CalcLength(arg, nsnull, aStyleContext, aPresContext, aInherited);
      if (aClampNonNeg && len < 0) len = 0;
      aCoord.SetFitContentCoordValue(len);
    } else {
      result = PR_FALSE;
    }
  }
  else if (aValue.GetUnit() == eCSSUnit_Array &&
           ((aMask & SETCOORD_LENGTH) != 0 || (aMask & SETCOORD_PERCENT) != 0)) {
    /* Preserve linear calc(% + length) pairs through style structs so layout
       can resolve percentages against the true containing-block size. */
    PRBool storedCalc = PR_FALSE;
    if ((aMask & SETCOORD_LENGTH) != 0 &&
        (aMask & SETCOORD_PERCENT) != 0 &&
        (aPercentBasis == eRZPercent_Width || aPercentBasis == eRZPercent_Height) &&
        nsContentUtils::GetBoolPref("layout.css.calc-layout-time.enabled", PR_TRUE)) {
      RZLinearCalcVal linear;
      PRBool linearInherited = aInherited;
      if (RZEvalLinearCalcNode(aValue, aStyleContext, aPresContext,
                               linearInherited, 0, linear) &&
          linear.mIsLength && linear.mHasPercent &&
          linear.mPercent == linear.mPercent &&
          linear.mLength == linear.mLength) {
        aInherited = linearInherited;
        double clampedLen = linear.mLength;
        if (clampedLen > 100000000.0) clampedLen = 100000000.0;
        if (clampedLen < -100000000.0) clampedLen = -100000000.0;
        aCoord.SetCalcValue((float)linear.mPercent,
                            NSToCoordRound((float)clampedLen),
                            aClampNonNeg);
        storedCalc = PR_TRUE;
      }
    }
    if (!storedCalc) {
      /* RetroZilla (card 034 / 144): min()/max()/clamp()/calc() evaluate to a length */
      nscoord mathResult;
      if (RZEvalMathFunction(aValue, nsnull, aStyleContext, aPresContext,
                             aPercentBasis, aInherited, mathResult)) {
        if (aClampNonNeg && mathResult < 0) {
          mathResult = 0;
        }
        aCoord.SetCoordValue(mathResult);
      } else {
        result = PR_FALSE;
      }
    }
  }
  else if (((aMask & SETCOORD_LENGTH) != 0) && 
           aValue.IsLengthUnit()) {
    aCoord.SetCoordValue(CalcLength(aValue, nsnull, aStyleContext, aPresContext, aInherited));
  } 
  else if (((aMask & SETCOORD_PERCENT) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Percent)) {
    aCoord.SetPercentValue(aValue.GetPercentValue());
  } 
  else if (((aMask & SETCOORD_INTEGER) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Integer)) {
    aCoord.SetIntValue(aValue.GetIntValue(), eStyleUnit_Integer);
  } 
  else if (((aMask & SETCOORD_ENUMERATED) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Enumerated)) {
    aCoord.SetIntValue(aValue.GetIntValue(), eStyleUnit_Enumerated);
  } 
  else if (((aMask & SETCOORD_AUTO) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Auto)) {
    aCoord.SetAutoValue();
  } 
  else if (((aMask & SETCOORD_INHERIT) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Inherit)) {
    aCoord = aParentCoord;  // just inherit value from parent
    aInherited = PR_TRUE;
  }
  else if (((aMask & SETCOORD_NORMAL) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Normal)) {
    aCoord.SetNormalValue();
  }
  else if (((aMask & SETCOORD_FACTOR) != 0) && 
           (aValue.GetUnit() == eCSSUnit_Number)) {
    aCoord.SetFactorValue(aValue.GetFloatValue());
  }
  else {
    result = PR_FALSE;  // didn't set anything
  }
  return result;
}

PRBool SetColor(const nsCSSValue& aValue, const nscolor aParentColor, 
                       nsPresContext* aPresContext, nsStyleContext *aContext,
                       nscolor& aResult, PRBool& aInherited)
{
  PRBool  result = PR_FALSE;
  nsCSSUnit unit = aValue.GetUnit();

  if (eCSSUnit_Color == unit) {
    aResult = aValue.GetColorValue();
    result = PR_TRUE;
  }
  else if (eCSSUnit_String == unit) {
    nsAutoString  value;
    aValue.GetStringValue(value);
    nscolor rgba;
    if (NS_ColorNameToRGB(value, &rgba)) {
      aResult = rgba;
      result = PR_TRUE;
    }
  }
  else if (eCSSUnit_Integer == unit) {
    PRInt32 intValue = aValue.GetIntValue();
    if (0 <= intValue) {
      nsILookAndFeel* look = aPresContext->LookAndFeel();
      nsILookAndFeel::nsColorID colorID = (nsILookAndFeel::nsColorID) intValue;
      if (NS_SUCCEEDED(look->GetColor(colorID, aResult))) {
        result = PR_TRUE;
      }
    }
    else {
      switch (intValue) {
        case NS_COLOR_MOZ_HYPERLINKTEXT:
          aResult = aPresContext->DefaultLinkColor();
          break;
        case NS_COLOR_MOZ_VISITEDHYPERLINKTEXT:
          aResult = aPresContext->DefaultVisitedLinkColor();
          break;
        case NS_COLOR_MOZ_ACTIVEHYPERLINKTEXT:
          aResult = aPresContext->DefaultActiveLinkColor();
          break;
        case NS_COLOR_CURRENTCOLOR:
          // The data computed from this can't be shared in the rule tree 
          // because they could be used on a node with a different color
          aInherited = PR_TRUE;
          aResult = aContext->GetStyleColor()->mColor;
          break;
        default:
          NS_NOTREACHED("Should never have an unknown negative colorID.");
          break;
      }
      result = PR_TRUE;
    }
  }
  else if (eCSSUnit_Inherit == unit) {
    aResult = aParentColor;
    result = PR_TRUE;
    aInherited = PR_TRUE;
  }
  else if (eCSSUnit_Array == unit) {
    nsCSSValue::Array* arr = aValue.GetArrayValue();
    if (arr && arr->Count() == 3 &&
        eCSSUnit_Enumerated == arr->Item(0).GetUnit() &&
        NS_CSS_FUNC_LIGHT_DARK == arr->Item(0).GetIntValue()) {
      aInherited = PR_TRUE;
      PRBool isDark = PR_FALSE;
      if (aContext) {
        const nsStyleVisibility* vis = aContext->GetStyleVisibility();
        if (vis && vis->mColorScheme == NS_STYLE_COLOR_SCHEME_DARK) {
          isDark = PR_TRUE;
        }
      }
      result = SetColor(arr->Item(isDark ? 2 : 1), aParentColor,
                        aPresContext, aContext, aResult, aInherited);
    }
    else if (arr && arr->Count() == 7 &&
             eCSSUnit_Enumerated == arr->Item(0).GetUnit() &&
             NS_CSS_FUNC_COLOR_MIX == arr->Item(0).GetIntValue()) {
      PRInt32 space = arr->Item(1).GetIntValue();
      PRInt32 hueMethod = arr->Item(2).GetIntValue();
      double p1 = (double)arr->Item(4).GetPercentValue();
      double p2 = (double)arr->Item(6).GetPercentValue();
      double total = p1 + p2;
      if (total > 0.0) {
        double alphaMult = (total < 1.0) ? total : 1.0;
        double w1 = p1 / total;
        double w2 = p2 / total;
        nscolor c1 = NS_RGBA(0, 0, 0, 0);
        nscolor c2 = NS_RGBA(0, 0, 0, 0);
        PRBool ok1 = PR_FALSE;
        PRBool ok2 = PR_FALSE;
        if (eCSSUnit_Integer == arr->Item(3).GetUnit() &&
            NS_STYLE_COLOR_TRANSPARENT == arr->Item(3).GetIntValue()) {
          ok1 = PR_TRUE;
        } else {
          ok1 = SetColor(arr->Item(3), aParentColor, aPresContext, aContext,
                         c1, aInherited);
        }
        if (eCSSUnit_Integer == arr->Item(5).GetUnit() &&
            NS_STYLE_COLOR_TRANSPARENT == arr->Item(5).GetIntValue()) {
          ok2 = PR_TRUE;
        } else {
          ok2 = SetColor(arr->Item(5), aParentColor, aPresContext, aContext,
                         c2, aInherited);
        }
        if (ok1 && ok2) {
          result = RZComputeColorMix(c1, c2, w1, w2, alphaMult,
                                     space, hueMethod, aResult);
        }
      }
    }
  }
  return result;
}

/* RetroZilla (card 211): compute word-break and overflow-wrap into nsStyleText */
void
nsRuleNode::RZComputeWordWrap(const nsCSSText& aTextData,
                              nsStyleText* aText,
                              const nsStyleText* aParentText,
                              nsStyleContext* aContext,
                              PRBool& aInherited)
{
  nsCSSUnit wbUnit = aTextData.mWordBreak.GetUnit();
  if (eCSSUnit_Enumerated == wbUnit) {
    aText->mWordBreak = (PRUint8)aTextData.mWordBreak.GetIntValue();
  } else if (eCSSUnit_Normal == wbUnit || eCSSUnit_Initial == wbUnit) {
    aText->mWordBreak = NS_STYLE_WORD_BREAK_NORMAL;
  } else if (eCSSUnit_Inherit == wbUnit) {
    aInherited = PR_TRUE;
    aText->mWordBreak = aParentText->mWordBreak;
  }

  nsCSSUnit owUnit = aTextData.mOverflowWrap.GetUnit();
  if (eCSSUnit_Enumerated == owUnit) {
    aText->mOverflowWrap = (PRUint8)aTextData.mOverflowWrap.GetIntValue();
  } else if (eCSSUnit_Normal == owUnit || eCSSUnit_Initial == owUnit) {
    aText->mOverflowWrap = NS_STYLE_OVERFLOW_WRAP_NORMAL;
  } else if (eCSSUnit_Inherit == owUnit) {
    aInherited = PR_TRUE;
    aText->mOverflowWrap = aParentText->mOverflowWrap;
  }
}

/* RetroZilla (card 211): compute box-shadow list into nsStyleBorder */
void
nsRuleNode::RZComputeBoxShadow(const nsCSSMargin& aMarginData,
                               nsStyleBorder* aBorder,
                               const nsStyleBorder* aParentBorder,
                               nsStyleContext* aContext,
                               PRBool& aInherited)
{
  nsCSSUnit unit = aMarginData.mBoxShadow.GetUnit();
  if (eCSSUnit_Null == unit) {
    return;
  }

  nsRZBoxShadowItem::DestroyList(aBorder->mBoxShadow);
  aBorder->mBoxShadow = nsnull;

  if (eCSSUnit_None == unit || eCSSUnit_Initial == unit) {
    return;
  }

  if (eCSSUnit_Inherit == unit) {
    aInherited = PR_TRUE;
    if (aParentBorder->mBoxShadow) {
      aBorder->mBoxShadow = aParentBorder->mBoxShadow->CloneList();
    }
    return;
  }

  if (eCSSUnit_Array != unit) {
    return;
  }

  nsCSSValue::Array* outerArr = aMarginData.mBoxShadow.GetArrayValue();
  if (!outerArr) {
    return;
  }

  nsRZBoxShadowItem* head = nsnull;
  nsRZBoxShadowItem** tail = &head;
  PRUint16 count = outerArr->Count();
  PRUint16 i;
  for (i = 0; i < count; i++) {
    const nsCSSValue& itemVal = outerArr->Item(i);
    if (eCSSUnit_Array != itemVal.GetUnit()) {
      continue;
    }
    nsCSSValue::Array* itemArr = itemVal.GetArrayValue();
    if (!itemArr || itemArr->Count() < 6) {
      continue;
    }
    nsRZBoxShadowItem* item = new nsRZBoxShadowItem();
    if (!item) {
      nsRZBoxShadowItem::DestroyList(head);
      return;
    }
    item->mInset = (eCSSUnit_Null != itemArr->Item(0).GetUnit());
    if (itemArr->Item(1).IsLengthUnit()) {
      item->mOffsetX = CalcLength(itemArr->Item(1), nsnull, aContext,
                                  mPresContext, aInherited);
    }
    if (itemArr->Item(2).IsLengthUnit()) {
      item->mOffsetY = CalcLength(itemArr->Item(2), nsnull, aContext,
                                  mPresContext, aInherited);
    }
    if (itemArr->Item(3).IsLengthUnit()) {
      item->mBlurRadius = CalcLength(itemArr->Item(3), nsnull, aContext,
                                     mPresContext, aInherited);
      if (item->mBlurRadius < 0) {
        item->mBlurRadius = 0;
      }
    }
    if (itemArr->Item(4).IsLengthUnit()) {
      item->mSpreadRadius = CalcLength(itemArr->Item(4), nsnull, aContext,
                                       mPresContext, aInherited);
    }
    if (eCSSUnit_Null != itemArr->Item(5).GetUnit()) {
      nscolor c = NS_RGB(0, 0, 0);
      if (SetColor(itemArr->Item(5), c, mPresContext, aContext,
                   c, aInherited)) {
        item->mHasColor = PR_TRUE;
        item->mColor = c;
      }
    }
    *tail = item;
    tail = &item->mNext;
  }
  aBorder->mBoxShadow = head;
}

/* RetroZilla (card 213): compute -webkit-text-fill-color into nsStyleText */
void
nsRuleNode::RZComputeWebkitTextFillColor(const nsCSSText& aTextData,
                                         nsStyleText* aText,
                                         const nsStyleText* aParentText,
                                         nsStyleContext* aContext,
                                         PRBool& aInherited)
{
  nsCSSUnit unit = aTextData.mWebkitTextFillColor.GetUnit();
  if (eCSSUnit_Null == unit) {
    return;
  }
  if (eCSSUnit_Initial == unit) {
    aText->mHasTextFillColor = PR_FALSE;
    aText->mTextFillColor = NS_RGB(0, 0, 0);
    return;
  }
  if (eCSSUnit_Inherit == unit) {
    aInherited = PR_TRUE;
    aText->mHasTextFillColor = aParentText->mHasTextFillColor;
    aText->mTextFillColor = aParentText->mTextFillColor;
    return;
  }
  if (eCSSUnit_Integer == unit &&
      NS_COLOR_CURRENTCOLOR == aTextData.mWebkitTextFillColor.GetIntValue()) {
    aText->mHasTextFillColor = PR_FALSE;
    aText->mTextFillColor = NS_RGB(0, 0, 0);
    return;
  }
  if (eCSSUnit_Enumerated == unit &&
      NS_STYLE_BG_COLOR_TRANSPARENT == aTextData.mWebkitTextFillColor.GetIntValue()) {
    aText->mHasTextFillColor = PR_TRUE;
    aText->mTextFillColor = NS_RGBA(0, 0, 0, 0);
    return;
  }
  nscolor parentFill = aParentText->mHasTextFillColor
                         ? aParentText->mTextFillColor
                         : aContext->GetStyleColor()->mColor;
  nscolor resolved = parentFill;
  if (SetColor(aTextData.mWebkitTextFillColor, parentFill,
               mPresContext, aContext, resolved, aInherited)) {
    aText->mHasTextFillColor = PR_TRUE;
    aText->mTextFillColor = resolved;
  }
}

/* Compute CSS Text Decoration Level 3 text-decoration-color into
   nsStyleTextReset (non-inherited; initial value is currentcolor). */
void
nsRuleNode::RZComputeTextDecorationColor(const nsCSSText& aTextData,
                                         nsStyleTextReset* aText,
                                         const nsStyleTextReset* aParentText,
                                         nsStyleContext* aContext,
                                         PRBool& aInherited)
{
  nsCSSUnit unit = aTextData.mTextDecorationColor.GetUnit();
  if (eCSSUnit_Null == unit) {
    return;
  }
  if (eCSSUnit_Initial == unit || eCSSUnit_Unset == unit) {
    aText->mHasTextDecorationColor = PR_FALSE;
    aText->mTextDecorationColor = NS_RGB(0, 0, 0);
    return;
  }
  if (eCSSUnit_Inherit == unit) {
    aInherited = PR_TRUE;
    aText->mHasTextDecorationColor = aParentText->mHasTextDecorationColor;
    aText->mTextDecorationColor = aParentText->mTextDecorationColor;
    return;
  }
  if (eCSSUnit_Integer == unit &&
      NS_COLOR_CURRENTCOLOR == aTextData.mTextDecorationColor.GetIntValue()) {
    aText->mHasTextDecorationColor = PR_FALSE;
    aText->mTextDecorationColor = NS_RGB(0, 0, 0);
    return;
  }
  if (eCSSUnit_Enumerated == unit &&
      NS_STYLE_BG_COLOR_TRANSPARENT == aTextData.mTextDecorationColor.GetIntValue()) {
    aText->mHasTextDecorationColor = PR_TRUE;
    aText->mTextDecorationColor = NS_RGBA(0, 0, 0, 0);
    return;
  }
  nscolor parentDecor = aParentText->mHasTextDecorationColor
                          ? aParentText->mTextDecorationColor
                          : NS_RGB(0, 0, 0);
  nscolor resolved = parentDecor;
  if (SetColor(aTextData.mTextDecorationColor, parentDecor,
               mPresContext, aContext, resolved, aInherited)) {
    aText->mHasTextDecorationColor = PR_TRUE;
    aText->mTextDecorationColor = resolved;
  }
}

/* RetroZilla (card 214): compute CSS filter into nsStyleDisplay */
void
nsRuleNode::RZComputeFilter(const nsCSSDisplay& aDisplayData,
                            nsStyleDisplay* aDisplay,
                            const nsStyleDisplay* aParentDisplay,
                            nsStyleContext* aContext,
                            PRBool& aInherited)
{
  nsCSSUnit unit = aDisplayData.mFilter.GetUnit();
  if (eCSSUnit_Null == unit) {
    return;
  }
  if (eCSSUnit_Enumerated == unit) {
    PRInt32 kw = aDisplayData.mFilter.GetIntValue();
    if (eCSSKeyword_inherit == kw) {
      aInherited = PR_TRUE;
      aDisplay->mFilter = aParentDisplay->mFilter;
    } else {
      aDisplay->mFilter.Reset();
    }
    return;
  }
  if (eCSSUnit_Array == unit) {
    aDisplay->mFilter = aDisplayData.mFilter;
  }
}

/* static */ PRBool
nsRuleNode::RZIsBlendBorderImageRTLEnabled()
{
  return nsContentUtils::GetBoolPref("layout.css.blend-borderimage-rtl.enabled",
                                     PR_TRUE);
}

/* RetroZilla: compute mix-blend-mode into nsStyleDisplay */
void
nsRuleNode::RZComputeMixBlendMode(const nsCSSDisplay& aDisplayData,
                                  nsStyleDisplay* aDisplay,
                                  const nsStyleDisplay* aParentDisplay,
                                  nsStyleContext* aContext,
                                  PRBool& aInherited)
{
  nsCSSUnit unit = aDisplayData.mMixBlendMode.GetUnit();
  if (eCSSUnit_Null == unit) {
    return;
  }
  if (!RZIsBlendBorderImageRTLEnabled()) {
    aDisplay->mMixBlendMode = NS_STYLE_MIX_BLEND_MODE_NORMAL;
    return;
  }
  if (eCSSUnit_Enumerated == unit) {
    aDisplay->mMixBlendMode = (PRUint8)aDisplayData.mMixBlendMode.GetIntValue();
  } else if (eCSSUnit_Inherit == unit) {
    aInherited = PR_TRUE;
    aDisplay->mMixBlendMode = aParentDisplay->mMixBlendMode;
  } else if (eCSSUnit_Initial == unit) {
    aDisplay->mMixBlendMode = NS_STYLE_MIX_BLEND_MODE_NORMAL;
  }
}

/* RetroZilla: resolve inset-inline-start/end respecting direction: rtl */
void
nsRuleNode::RZApplyLogicalOffsets(const nsCSSPosition& aPosData,
                                  nsStylePosition* aPos,
                                  const nsStylePosition* aParentPos,
                                  nsStyleContext* aContext,
                                  PRBool& aInherited)
{
  PRBool hasStart = (eCSSUnit_Null != aPosData.mOffsetStart.GetUnit());
  PRBool hasEnd = (eCSSUnit_Null != aPosData.mOffsetEnd.GetUnit());
  if (!hasStart && !hasEnd) {
    return;
  }
  aInherited = PR_TRUE;
  PRBool rtl = (aContext->GetStyleVisibility()->mDirection ==
                NS_STYLE_DIRECTION_RTL) && RZIsBlendBorderImageRTLEnabled();
  nsStyleCoord coord;
  nsStyleCoord parentCoord;
  if (hasStart) {
    PRUint8 side = rtl ? NS_SIDE_RIGHT : NS_SIDE_LEFT;
    aParentPos->mOffset.Get(side, parentCoord);
    if (SetCoord(aPosData.mOffsetStart, coord, parentCoord, SETCOORD_LPAH,
                 aContext, mPresContext, aInherited, eRZPercent_Width)) {
      aPos->mOffset.Set(side, coord);
    }
  }
  if (hasEnd) {
    PRUint8 side = rtl ? NS_SIDE_LEFT : NS_SIDE_RIGHT;
    aParentPos->mOffset.Get(side, parentCoord);
    if (SetCoord(aPosData.mOffsetEnd, coord, parentCoord, SETCOORD_LPAH,
                 aContext, mPresContext, aInherited, eRZPercent_Width)) {
      aPos->mOffset.Set(side, coord);
    }
  }
}

/* RetroZilla: resolve border-inline-start/end longhands respecting direction: rtl */
static void
RZApplyOneLogicalBorderSide(nsRuleNode* aRuleNode,
                            nsPresContext* aPresContext,
                            nsStyleContext* aContext,
                            const nsStyleBorder* aParentBorder,
                            nsStyleBorder* aBorder,
                            PRUint8 aSide,
                            const nsCSSValue& aWidthVal,
                            const nsCSSValue& aStyleVal,
                            const nsCSSValue& aColorVal,
                            PRBool& aInherited)
{
  nsStyleCoord coord;
  nsStyleCoord parentCoord;
  nsCSSUnit wUnit = aWidthVal.GetUnit();
  if (eCSSUnit_Enumerated == wUnit) {
    aBorder->SetBorderWidth(aSide,
      (aPresContext->GetBorderWidthTable())[aWidthVal.GetIntValue()]);
  } else if (SetCoord(aWidthVal, coord, parentCoord,
                      SETCOORD_LENGTH, aContext, aPresContext,
                      aInherited)) {
    if (coord.GetUnit() == eStyleUnit_Coord) {
      aBorder->SetBorderWidth(aSide, coord.GetCoordValue());
    }
  } else if (eCSSUnit_Inherit == wUnit) {
    aInherited = PR_TRUE;
    aBorder->SetBorderWidth(aSide, aParentBorder->GetBorderWidth(aSide));
  } else if (eCSSUnit_Initial == wUnit) {
    aBorder->SetBorderWidth(aSide,
      (aPresContext->GetBorderWidthTable())[NS_STYLE_BORDER_WIDTH_MEDIUM]);
  }

  nsCSSUnit sUnit = aStyleVal.GetUnit();
  if (eCSSUnit_Enumerated == sUnit) {
    aBorder->SetBorderStyle(aSide, (PRUint8)aStyleVal.GetIntValue());
  } else if (eCSSUnit_None == sUnit || eCSSUnit_Initial == sUnit) {
    aBorder->SetBorderStyle(aSide, NS_STYLE_BORDER_STYLE_NONE);
  } else if (eCSSUnit_Inherit == sUnit) {
    aInherited = PR_TRUE;
    aBorder->SetBorderStyle(aSide, aParentBorder->GetBorderStyle(aSide));
  }

  nsCSSUnit cUnit = aColorVal.GetUnit();
  if (eCSSUnit_Inherit == cUnit) {
    nsStyleContext* parentContext = aContext->GetParent();
    if (parentContext) {
      aInherited = PR_TRUE;
      nscolor borderColor = NS_RGB(0, 0, 0);
      PRBool transparent = PR_FALSE;
      PRBool foreground = PR_FALSE;
      aParentBorder->GetBorderColor(aSide, borderColor, transparent, foreground);
      if (transparent) {
        aBorder->SetBorderTransparent(aSide);
      } else if (foreground) {
        aBorder->SetBorderColor(aSide, parentContext->GetStyleColor()->mColor);
      } else {
        aBorder->SetBorderColor(aSide, borderColor);
      }
    } else {
      aBorder->SetBorderToForeground(aSide);
    }
  } else if (eCSSUnit_Null != cUnit) {
    nscolor borderColor = NS_RGB(0, 0, 0);
    nscolor unused = NS_RGB(0, 0, 0);
    if (SetColor(aColorVal, unused, aPresContext, aContext,
                 borderColor, aInherited)) {
      aBorder->SetBorderColor(aSide, borderColor);
    } else if (eCSSUnit_Enumerated == cUnit) {
      if (NS_STYLE_COLOR_TRANSPARENT == aColorVal.GetIntValue()) {
        aBorder->SetBorderTransparent(aSide);
      } else if (NS_STYLE_COLOR_MOZ_USE_TEXT_COLOR == aColorVal.GetIntValue()) {
        aBorder->SetBorderToForeground(aSide);
      }
    }
  }
}

void
nsRuleNode::RZApplyLogicalBorders(const nsCSSMargin& aMarginData,
                                  nsStyleBorder* aBorder,
                                  const nsStyleBorder* aParentBorder,
                                  nsStyleContext* aContext,
                                  PRBool& aInherited)
{
  PRBool hasStart =
    (eCSSUnit_Null != aMarginData.mBorderStartWidth.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderStartStyle.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderStartColor.GetUnit());
  PRBool hasEnd =
    (eCSSUnit_Null != aMarginData.mBorderEndWidth.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderEndStyle.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderEndColor.GetUnit());
  if (!hasStart && !hasEnd) {
    return;
  }
  aInherited = PR_TRUE;
  PRBool rtl = (aContext->GetStyleVisibility()->mDirection ==
                NS_STYLE_DIRECTION_RTL) && RZIsBlendBorderImageRTLEnabled();
  if (hasStart) {
    RZApplyOneLogicalBorderSide(this, mPresContext, aContext, aParentBorder,
                                aBorder, rtl ? NS_SIDE_RIGHT : NS_SIDE_LEFT,
                                aMarginData.mBorderStartWidth,
                                aMarginData.mBorderStartStyle,
                                aMarginData.mBorderStartColor,
                                aInherited);
  }
  if (hasEnd) {
    RZApplyOneLogicalBorderSide(this, mPresContext, aContext, aParentBorder,
                                aBorder, rtl ? NS_SIDE_LEFT : NS_SIDE_RIGHT,
                                aMarginData.mBorderEndWidth,
                                aMarginData.mBorderEndStyle,
                                aMarginData.mBorderEndColor,
                                aInherited);
  }
}

/* RetroZilla: compute border-image-* longhands into nsStyleBorder */
void
nsRuleNode::RZComputeBorderImage(const nsCSSMargin& aMarginData,
                                 nsStyleBorder* aBorder,
                                 const nsStyleBorder* aParentBorder,
                                 nsStyleContext* aContext,
                                 PRBool& aInherited)
{
  PRBool hasAny =
    (eCSSUnit_Null != aMarginData.mBorderImageSource.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderImageSlice.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderImageWidth.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderImageOutset.GetUnit()) ||
    (eCSSUnit_Null != aMarginData.mBorderImageRepeat.GetUnit());
  if (!hasAny) {
    return;
  }
  if (!RZIsBlendBorderImageRTLEnabled()) {
    delete aBorder->mBorderImage;
    aBorder->mBorderImage = nsnull;
    return;
  }
  if (!aBorder->mBorderImage) {
    aBorder->mBorderImage = new nsRZBorderImageData();
    if (!aBorder->mBorderImage) {
      return;
    }
  }
  nsRZBorderImageData* bi = aBorder->mBorderImage;
  const nsRZBorderImageData* pbi = aParentBorder ? aParentBorder->mBorderImage : nsnull;

  /* border-image-source */
  nsCSSUnit srcUnit = aMarginData.mBorderImageSource.GetUnit();
  if (eCSSUnit_None == srcUnit || eCSSUnit_Initial == srcUnit) {
    bi->mSource.Reset();
    bi->mImageRequest = nsnull;
  } else if (eCSSUnit_Inherit == srcUnit) {
    aInherited = PR_TRUE;
    if (pbi) {
      bi->mSource = pbi->mSource;
      bi->mImageRequest = pbi->mImageRequest;
    } else {
      bi->mSource.Reset();
      bi->mImageRequest = nsnull;
    }
  } else if (eCSSUnit_URL == srcUnit) {
    bi->mSource = aMarginData.mBorderImageSource;
    nsCSSValue imgCopy(aMarginData.mBorderImageSource);
    imgCopy.StartImageLoad(mPresContext->GetDocument(), PR_TRUE);
    bi->mImageRequest = imgCopy.GetImageValue();
  } else if (eCSSUnit_Image == srcUnit) {
    bi->mSource = aMarginData.mBorderImageSource;
    bi->mImageRequest = aMarginData.mBorderImageSource.GetImageValue();
  } else if (eCSSUnit_Array == srcUnit) {
    bi->mSource = aMarginData.mBorderImageSource;
    bi->mImageRequest = nsnull;
  }

  /* border-image-slice */
  nsCSSUnit slUnit = aMarginData.mBorderImageSlice.GetUnit();
  if (eCSSUnit_Initial == slUnit) {
    bi->mSlice.Reset();
  } else if (eCSSUnit_Inherit == slUnit) {
    aInherited = PR_TRUE;
    if (pbi) {
      bi->mSlice = pbi->mSlice;
    } else {
      bi->mSlice.Reset();
    }
  } else if (eCSSUnit_Null != slUnit) {
    bi->mSlice = aMarginData.mBorderImageSlice;
  }

  /* border-image-width */
  nsCSSUnit wUnit = aMarginData.mBorderImageWidth.GetUnit();
  if (eCSSUnit_Initial == wUnit) {
    bi->mWidth.Reset();
  } else if (eCSSUnit_Inherit == wUnit) {
    aInherited = PR_TRUE;
    if (pbi) {
      bi->mWidth = pbi->mWidth;
    } else {
      bi->mWidth.Reset();
    }
  } else if (eCSSUnit_Null != wUnit) {
    bi->mWidth = aMarginData.mBorderImageWidth;
  }

  /* border-image-outset */
  nsCSSUnit oUnit = aMarginData.mBorderImageOutset.GetUnit();
  if (eCSSUnit_Initial == oUnit) {
    bi->mOutset.Reset();
  } else if (eCSSUnit_Inherit == oUnit) {
    aInherited = PR_TRUE;
    if (pbi) {
      bi->mOutset = pbi->mOutset;
    } else {
      bi->mOutset.Reset();
    }
  } else if (eCSSUnit_Null != oUnit) {
    bi->mOutset = aMarginData.mBorderImageOutset;
  }

  /* border-image-repeat */
  nsCSSUnit rUnit = aMarginData.mBorderImageRepeat.GetUnit();
  if (eCSSUnit_Initial == rUnit) {
    bi->mRepeat.Reset();
  } else if (eCSSUnit_Inherit == rUnit) {
    aInherited = PR_TRUE;
    if (pbi) {
      bi->mRepeat = pbi->mRepeat;
    } else {
      bi->mRepeat.Reset();
    }
  } else if (eCSSUnit_Null != rUnit) {
    bi->mRepeat = aMarginData.mBorderImageRepeat;
  }
}

/* RetroZilla (card 326): compute text-shadow list into nsStyleText */
void
nsRuleNode::RZComputeTextShadow(const nsCSSText& aTextData,
                                nsStyleText* aText,
                                const nsStyleText* aParentText,
                                nsStyleContext* aContext,
                                PRBool& aInherited)
{
  if (!aTextData.mTextShadow) {
    return;
  }

  nsRZBoxShadowItem::DestroyList(aText->mTextShadow);
  aText->mTextShadow = nsnull;

  if (!nsContentUtils::GetBoolPref("layout.css.text-shadow.enabled", PR_TRUE)) {
    return;
  }

  nsCSSUnit xUnit = aTextData.mTextShadow->mXOffset.GetUnit();
  if (eCSSUnit_None == xUnit || eCSSUnit_Initial == xUnit) {
    return;
  }

  if (eCSSUnit_Inherit == xUnit) {
    aInherited = PR_TRUE;
    if (aParentText->mTextShadow) {
      aText->mTextShadow = aParentText->mTextShadow->CloneList();
    }
    return;
  }

  nsRZBoxShadowItem* head = nsnull;
  nsRZBoxShadowItem** tail = &head;
  const nsCSSShadow* cur = aTextData.mTextShadow;
  while (cur) {
    nsRZBoxShadowItem* item = new nsRZBoxShadowItem();
    if (!item) {
      nsRZBoxShadowItem::DestroyList(head);
      return;
    }
    if (cur->mXOffset.IsLengthUnit()) {
      item->mOffsetX = CalcLength(cur->mXOffset, nsnull, aContext,
                                  mPresContext, aInherited);
    }
    if (cur->mYOffset.IsLengthUnit()) {
      item->mOffsetY = CalcLength(cur->mYOffset, nsnull, aContext,
                                  mPresContext, aInherited);
    }
    if (cur->mRadius.IsLengthUnit()) {
      item->mBlurRadius = CalcLength(cur->mRadius, nsnull, aContext,
                                     mPresContext, aInherited);
      if (item->mBlurRadius < 0) {
        item->mBlurRadius = 0;
      }
    }
    if (eCSSUnit_Null != cur->mColor.GetUnit()) {
      nscolor c = NS_RGB(0, 0, 0);
      if (SetColor(cur->mColor, c, mPresContext, aContext,
                   c, aInherited)) {
        item->mHasColor = PR_TRUE;
        item->mColor = c;
      }
    }
    *tail = item;
    tail = &item->mNext;
    cur = cur->mNext;
  }
  aText->mTextShadow = head;
}

static nsCSSUnit
RZGetPtrPropFirstUnit(nsCSSType aType, const void* aPtr)
{
  switch (aType) {
    case eCSSType_ValueList:
      return NS_STATIC_CAST(const nsCSSValueList*, aPtr)->mValue.GetUnit();
    case eCSSType_CounterData:
      return NS_STATIC_CAST(const nsCSSCounterData*, aPtr)->mCounter.GetUnit();
    case eCSSType_Quotes:
      return NS_STATIC_CAST(const nsCSSQuotes*, aPtr)->mOpen.GetUnit();
    case eCSSType_Shadow:
      return NS_STATIC_CAST(const nsCSSShadow*, aPtr)->mXOffset.GetUnit();
    default:
      return eCSSUnit_Null;
  }
}

void
RZClearExpiredReverts(const RZRulePropCheck* aProps, PRInt32 aNProps,
                      nsRuleDataStruct* aData, PRUint8 aNodeOrigin,
                      PRBool aLayerChanged, PRBool aClearAll,
                      const PRUint8* aRevertOrigin,
                      PRBool* aHasPendingRevert)
{
  *aHasPendingRevert = PR_FALSE;
  PRInt32 slotIdx = 0;
  PRInt32 i;
  for (i = 0; i < aNProps; ++i) {
    char* base = NS_REINTERPRET_CAST(char*, aData) + aProps[i].offset;
    switch (aProps[i].type) {
      case eCSSType_Value:
      case eCSSType_ValuePair:
      case eCSSType_Rect: {
        PRInt32 count = (aProps[i].type == eCSSType_Rect) ? 4 :
                        (aProps[i].type == eCSSType_ValuePair) ? 2 : 1;
        nsCSSValue* vals = NS_REINTERPRET_CAST(nsCSSValue*, base);
        PRInt32 k;
        for (k = 0; k < count; ++k) {
          nsCSSUnit u = vals[k].GetUnit();
          if (eCSSUnit_Revert == u) {
            if (aClearAll ||
                (slotIdx < 128 && aRevertOrigin[slotIdx] > 0 &&
                 aNodeOrigin < aRevertOrigin[slotIdx] - 1)) {
              vals[k].Reset();
            } else {
              *aHasPendingRevert = PR_TRUE;
            }
          } else if (eCSSUnit_RevertLayer == u) {
            if (aClearAll || aLayerChanged) {
              vals[k].Reset();
            } else {
              *aHasPendingRevert = PR_TRUE;
            }
          }
          ++slotIdx;
        }
        break;
      }
      case eCSSType_ValueList:
      case eCSSType_CounterData:
      case eCSSType_Quotes:
      case eCSSType_Shadow: {
        void** ptr = NS_REINTERPRET_CAST(void**, base);
        if (*ptr) {
          nsCSSUnit u = RZGetPtrPropFirstUnit(aProps[i].type, *ptr);
          if (eCSSUnit_Revert == u) {
            if (aClearAll ||
                (slotIdx < 128 && aRevertOrigin[slotIdx] > 0 &&
                 aNodeOrigin < aRevertOrigin[slotIdx] - 1)) {
              *ptr = nsnull;
            } else {
              *aHasPendingRevert = PR_TRUE;
            }
          } else if (eCSSUnit_RevertLayer == u) {
            if (aClearAll || aLayerChanged) {
              *ptr = nsnull;
            } else {
              *aHasPendingRevert = PR_TRUE;
            }
          }
        }
        ++slotIdx;
        break;
      }
      default:
        break;
    }
  }
}

void
RZResolveUnsetAndRecordReverts(const RZRulePropCheck* aProps, PRInt32 aNProps,
                               nsRuleDataStruct* aData, PRBool aIsReset,
                               PRUint8 aNodeOrigin, PRUint8* aRevertOrigin,
                               PRBool* aUsedRevert, PRBool* aHasPendingRevert)
{
  *aHasPendingRevert = PR_FALSE;
  PRInt32 slotIdx = 0;
  PRInt32 i;
  for (i = 0; i < aNProps; ++i) {
    char* base = NS_REINTERPRET_CAST(char*, aData) + aProps[i].offset;
    switch (aProps[i].type) {
      case eCSSType_Value:
      case eCSSType_ValuePair:
      case eCSSType_Rect: {
        PRInt32 count = (aProps[i].type == eCSSType_Rect) ? 4 :
                        (aProps[i].type == eCSSType_ValuePair) ? 2 : 1;
        nsCSSValue* vals = NS_REINTERPRET_CAST(nsCSSValue*, base);
        PRInt32 k;
        for (k = 0; k < count; ++k) {
          nsCSSUnit u = vals[k].GetUnit();
          if (eCSSUnit_Unset == u) {
            if (aIsReset) {
              vals[k].SetInitialValue();
            } else {
              vals[k].SetInheritValue();
            }
          } else if (eCSSUnit_Revert == u) {
            if (!*aUsedRevert) {
              memset(aRevertOrigin, 0, 128);
              *aUsedRevert = PR_TRUE;
            }
            if (slotIdx < 128 && aRevertOrigin[slotIdx] == 0) {
              aRevertOrigin[slotIdx] = aNodeOrigin + 1;
            }
            *aHasPendingRevert = PR_TRUE;
          } else if (eCSSUnit_RevertLayer == u) {
            if (!*aUsedRevert) {
              memset(aRevertOrigin, 0, 128);
              *aUsedRevert = PR_TRUE;
            }
            *aHasPendingRevert = PR_TRUE;
          }
          ++slotIdx;
        }
        break;
      }
      case eCSSType_ValueList:
      case eCSSType_CounterData:
      case eCSSType_Quotes:
      case eCSSType_Shadow: {
        void** ptr = NS_REINTERPRET_CAST(void**, base);
        if (*ptr) {
          nsCSSUnit u = RZGetPtrPropFirstUnit(aProps[i].type, *ptr);
          if (eCSSUnit_Revert == u) {
            if (!*aUsedRevert) {
              memset(aRevertOrigin, 0, 128);
              *aUsedRevert = PR_TRUE;
            }
            if (slotIdx < 128 && aRevertOrigin[slotIdx] == 0) {
              aRevertOrigin[slotIdx] = aNodeOrigin + 1;
            }
            *aHasPendingRevert = PR_TRUE;
          } else if (eCSSUnit_RevertLayer == u) {
            if (!*aUsedRevert) {
              memset(aRevertOrigin, 0, 128);
              *aUsedRevert = PR_TRUE;
            }
            *aHasPendingRevert = PR_TRUE;
          }
        }
        ++slotIdx;
        break;
      }
      default:
        break;
    }
  }
}

