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
 * RetroZilla Contributors.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of the files may be used under the terms of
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

/* RetroZilla: CSS border-image 9-slice renderer (images and CSS gradients). */

#include "nsRZBorderImage.h"
#include "nsPresContext.h"
#include "nsIRenderingContext.h"
#include "nsStyleStruct.h"
#include "nsStyleConsts.h"
#include "nsIFrame.h"
#include "nsCSSRendering.h"
#include "nsCSSValue.h"
#include "imgIRequest.h"
#include "imgIContainer.h"
#include <math.h>

static nscoord
RZResolveBILength(const nsCSSValue& aVal, nsPresContext* aPresContext)
{
  nsCSSUnit u = aVal.GetUnit();
  if (eCSSUnit_Pixel == u) {
    return NSFloatPixelsToTwips(aVal.GetFloatValue(),
                                aPresContext->ScaledPixelsToTwips());
  }
  if (eCSSUnit_Point == u) {
    return NSToCoordRound(aVal.GetFloatValue() * 20.0f);
  }
  if (eCSSUnit_Inch == u) {
    return NSToCoordRound(aVal.GetFloatValue() * 1440.0f);
  }
  if (eCSSUnit_Centimeter == u) {
    return NSToCoordRound(aVal.GetFloatValue() * (1440.0f / 2.54f));
  }
  if (eCSSUnit_Millimeter == u) {
    return NSToCoordRound(aVal.GetFloatValue() * (1440.0f / 25.4f));
  }
  if (eCSSUnit_Pica == u) {
    return NSToCoordRound(aVal.GetFloatValue() * 240.0f);
  }
  if (eCSSUnit_EM == u || eCSSUnit_RootEM == u) {
    return NSFloatPixelsToTwips(aVal.GetFloatValue() * 16.0f,
                                aPresContext->ScaledPixelsToTwips());
  }
  return 0;
}

static nscoord
RZResolveBIOutset(const nsCSSValue& aVal, nscoord aBorderWidth,
                  nsPresContext* aPresContext)
{
  nsCSSUnit u = aVal.GetUnit();
  if (eCSSUnit_Number == u) {
    float n = aVal.GetFloatValue();
    return (n > 0.0f) ? NSToCoordRound((float)aBorderWidth * n) : 0;
  }
  if (aVal.IsLengthUnit()) {
    nscoord len = RZResolveBILength(aVal, aPresContext);
    return len > 0 ? len : 0;
  }
  return 0;
}

static nscoord
RZResolveBIWidth(const nsCSSValue& aVal, nscoord aBorderWidth,
                 nscoord aAreaDim, nscoord aSliceTwips,
                 nsPresContext* aPresContext)
{
  nsCSSUnit u = aVal.GetUnit();
  if (eCSSUnit_Null == u || eCSSUnit_Initial == u) {
    return aBorderWidth;
  }
  if (eCSSUnit_Auto == u) {
    return (aSliceTwips > 0) ? aSliceTwips : aBorderWidth;
  }
  if (eCSSUnit_Number == u) {
    float n = aVal.GetFloatValue();
    return (n > 0.0f) ? NSToCoordRound((float)aBorderWidth * n) : 0;
  }
  if (eCSSUnit_Percent == u) {
    float p = aVal.GetPercentValue();
    return (p > 0.0f) ? NSToCoordRound((float)aAreaDim * p) : 0;
  }
  if (aVal.IsLengthUnit()) {
    nscoord len = RZResolveBILength(aVal, aPresContext);
    return len > 0 ? len : 0;
  }
  return aBorderWidth;
}

static PRInt32
RZResolveBISlicePx(const nsCSSValue& aVal, PRInt32 aImgDim)
{
  nsCSSUnit u = aVal.GetUnit();
  PRInt32 res = aImgDim;
  if (eCSSUnit_Number == u) {
    res = (PRInt32)(aVal.GetFloatValue() + 0.5f);
  } else if (eCSSUnit_Percent == u) {
    res = (PRInt32)((float)aImgDim * aVal.GetPercentValue() + 0.5f);
  }
  if (res < 0) res = 0;
  if (res > aImgDim) res = aImgDim;
  return res;
}

static void
RZDrawRepeatedSlice(nsIRenderingContext& aRC, imgIContainer* aImage,
                    const nsRect& aSrc, const nsRect& aDst,
                    PRInt32 aRepeatX, PRInt32 aRepeatY)
{
  if (aSrc.width <= 0 || aSrc.height <= 0 ||
      aDst.width <= 0 || aDst.height <= 0) {
    return;
  }
  if (aRepeatX == NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH &&
      aRepeatY == NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH) {
    aRC.DrawImage(aImage, aSrc, aDst);
    return;
  }

  /* Tile along X and/or Y with clipping to aDst */
  nscoord tileW = aDst.width;
  nscoord tileH = aDst.height;
  if (aRepeatX != NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH) {
    tileW = NSToCoordRound((float)aSrc.width * ((float)aDst.height / (float)aSrc.height));
    if (tileW < 1) tileW = aSrc.width;
    if (aRepeatX == NS_STYLE_BORDER_IMAGE_REPEAT_ROUND && tileW > 0) {
      PRInt32 n = (PRInt32)((float)aDst.width / (float)tileW + 0.5f);
      if (n < 1) n = 1;
      tileW = aDst.width / n;
      if (tileW < 1) tileW = 1;
    }
  }
  if (aRepeatY != NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH) {
    tileH = NSToCoordRound((float)aSrc.height * ((float)aDst.width / (float)aSrc.width));
    if (tileH < 1) tileH = aSrc.height;
    if (aRepeatY == NS_STYLE_BORDER_IMAGE_REPEAT_ROUND && tileH > 0) {
      PRInt32 n = (PRInt32)((float)aDst.height / (float)tileH + 0.5f);
      if (n < 1) n = 1;
      tileH = aDst.height / n;
      if (tileH < 1) tileH = 1;
    }
  }

  aRC.PushState();
  aRC.SetClipRect(aDst, nsClipCombine_kIntersect);
  nscoord y;
  PRInt32 yCount = 0;
  for (y = aDst.y; y < aDst.YMost() && yCount < 256; y += tileH, ++yCount) {
    nscoord x;
    PRInt32 xCount = 0;
    for (x = aDst.x; x < aDst.XMost() && xCount < 256; x += tileW, ++xCount) {
      aRC.DrawImage(aImage, aSrc, nsRect(x, y, tileW, tileH));
    }
  }
  aRC.PopState();
}

PRBool
RZPaintBorderImage(nsPresContext* aPresContext,
                   nsIRenderingContext& aRC,
                   nsIFrame* aForFrame,
                   const nsRect& aDirtyRect,
                   const nsRect& aBorderArea,
                   const nsMargin& aBorderWidths,
                   const nsStyleBorder& aBorderStyle)
{
  if (!aBorderStyle.HasBorderImage()) {
    return PR_FALSE;
  }
  const nsRZBorderImageData* bi = aBorderStyle.mBorderImage;
  if (!bi) {
    return PR_FALSE;
  }

  /* 1. Compute border-image outset and expanded border-image area */
  nsMargin outset(0, 0, 0, 0);
  if (eCSSUnit_Array == bi->mOutset.GetUnit()) {
    nsCSSValue::Array* oArr = bi->mOutset.GetArrayValue();
    if (oArr && oArr->Count() == 4) {
      outset.top = RZResolveBIOutset(oArr->Item(0), aBorderWidths.top, aPresContext);
      outset.right = RZResolveBIOutset(oArr->Item(1), aBorderWidths.right, aPresContext);
      outset.bottom = RZResolveBIOutset(oArr->Item(2), aBorderWidths.bottom, aPresContext);
      outset.left = RZResolveBIOutset(oArr->Item(3), aBorderWidths.left, aPresContext);
    }
  }
  nsRect area = aBorderArea;
  area.Inflate(outset);
  if (area.width <= 0 || area.height <= 0) {
    return PR_FALSE;
  }

  /* 2. Extract slice fill flag and repeat modes */
  PRBool fillCenter = PR_FALSE;
  nsCSSValue::Array* sliceArr = nsnull;
  if (eCSSUnit_Array == bi->mSlice.GetUnit()) {
    sliceArr = bi->mSlice.GetArrayValue();
    if (sliceArr && sliceArr->Count() == 5 &&
        eCSSUnit_Integer == sliceArr->Item(4).GetUnit() &&
        sliceArr->Item(4).GetIntValue() != 0) {
      fillCenter = PR_TRUE;
    }
  }

  PRInt32 repeatX = NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH;
  PRInt32 repeatY = NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH;
  if (eCSSUnit_Array == bi->mRepeat.GetUnit()) {
    nsCSSValue::Array* rArr = bi->mRepeat.GetArrayValue();
    if (rArr && rArr->Count() == 2) {
      if (eCSSUnit_Enumerated == rArr->Item(0).GetUnit()) {
        repeatX = rArr->Item(0).GetIntValue();
      }
      if (eCSSUnit_Enumerated == rArr->Item(1).GetUnit()) {
        repeatY = rArr->Item(1).GetIntValue();
      }
    }
  }

  /* 3. Gradient source path */
  if (eCSSUnit_Array == bi->mSource.GetUnit()) {
    nsMargin bw = aBorderWidths;
    if (eCSSUnit_Array == bi->mWidth.GetUnit()) {
      nsCSSValue::Array* wArr = bi->mWidth.GetArrayValue();
      if (wArr && wArr->Count() == 4) {
        bw.top = RZResolveBIWidth(wArr->Item(0), aBorderWidths.top, area.height, aBorderWidths.top, aPresContext);
        bw.right = RZResolveBIWidth(wArr->Item(1), aBorderWidths.right, area.width, aBorderWidths.right, aPresContext);
        bw.bottom = RZResolveBIWidth(wArr->Item(2), aBorderWidths.bottom, area.height, aBorderWidths.bottom, aPresContext);
        bw.left = RZResolveBIWidth(wArr->Item(3), aBorderWidths.left, area.width, aBorderWidths.left, aPresContext);
      }
    }
    if (fillCenter) {
      nsCSSRendering::PaintGradient(aPresContext, aRC, area, bi->mSource);
      return PR_TRUE;
    }
    /* Paint 4 border strips clipped to top, bottom, left, right */
    nsRect strips[4];
    strips[0] = nsRect(area.x, area.y, area.width, bw.top);
    strips[1] = nsRect(area.x, area.YMost() - bw.bottom, area.width, bw.bottom);
    strips[2] = nsRect(area.x, area.y + bw.top, bw.left,
                       PR_MAX(0, area.height - bw.top - bw.bottom));
    strips[3] = nsRect(area.XMost() - bw.right, area.y + bw.top, bw.right,
                       PR_MAX(0, area.height - bw.top - bw.bottom));
    PRInt32 si;
    for (si = 0; si < 4; ++si) {
      if (strips[si].width > 0 && strips[si].height > 0) {
        aRC.PushState();
        aRC.SetClipRect(strips[si], nsClipCombine_kIntersect);
        nsCSSRendering::PaintGradient(aPresContext, aRC, area, bi->mSource);
        aRC.PopState();
      }
    }
    return PR_TRUE;
  }

  /* 4. Image source 9-slice path */
  if (!bi->mImageRequest) {
    return PR_FALSE;
  }
  nsCOMPtr<imgIContainer> image;
  bi->mImageRequest->GetImage(getter_AddRefs(image));
  if (!image) {
    return PR_FALSE;
  }
  PRInt32 imgW = 0, imgH = 0;
  if (NS_FAILED(image->GetWidth(&imgW)) || NS_FAILED(image->GetHeight(&imgH)) ||
      imgW <= 0 || imgH <= 0) {
    return PR_FALSE;
  }

  PRInt32 sTop = imgH, sRight = imgW, sBottom = imgH, sLeft = imgW;
  if (sliceArr && sliceArr->Count() == 5) {
    sTop = RZResolveBISlicePx(sliceArr->Item(0), imgH);
    sRight = RZResolveBISlicePx(sliceArr->Item(1), imgW);
    sBottom = RZResolveBISlicePx(sliceArr->Item(2), imgH);
    sLeft = RZResolveBISlicePx(sliceArr->Item(3), imgW);
  }
  if (sTop + sBottom > imgH && sTop + sBottom > 0) {
    float f = (float)imgH / (float)(sTop + sBottom);
    sTop = (PRInt32)((float)sTop * f);
    sBottom = imgH - sTop;
  }
  if (sLeft + sRight > imgW && sLeft + sRight > 0) {
    float f = (float)imgW / (float)(sLeft + sRight);
    sLeft = (PRInt32)((float)sLeft * f);
    sRight = imgW - sLeft;
  }

  float p2t = aPresContext->ScaledPixelsToTwips();
  nscoord sTopT = NSIntPixelsToTwips(sTop, p2t);
  nscoord sRightT = NSIntPixelsToTwips(sRight, p2t);
  nscoord sBottomT = NSIntPixelsToTwips(sBottom, p2t);
  nscoord sLeftT = NSIntPixelsToTwips(sLeft, p2t);
  nscoord imgWT = NSIntPixelsToTwips(imgW, p2t);
  nscoord imgHT = NSIntPixelsToTwips(imgH, p2t);

  nsMargin bw = aBorderWidths;
  if (eCSSUnit_Array == bi->mWidth.GetUnit()) {
    nsCSSValue::Array* wArr = bi->mWidth.GetArrayValue();
    if (wArr && wArr->Count() == 4) {
      bw.top = RZResolveBIWidth(wArr->Item(0), aBorderWidths.top, area.height, sTopT, aPresContext);
      bw.right = RZResolveBIWidth(wArr->Item(1), aBorderWidths.right, area.width, sRightT, aPresContext);
      bw.bottom = RZResolveBIWidth(wArr->Item(2), aBorderWidths.bottom, area.height, sBottomT, aPresContext);
      bw.left = RZResolveBIWidth(wArr->Item(3), aBorderWidths.left, area.width, sLeftT, aPresContext);
    }
  }
  if (bw.left + bw.right > area.width && bw.left + bw.right > 0) {
    float f = (float)area.width / (float)(bw.left + bw.right);
    bw.left = NSToCoordRound((float)bw.left * f);
    bw.right = area.width - bw.left;
  }
  if (bw.top + bw.bottom > area.height && bw.top + bw.bottom > 0) {
    float f = (float)area.height / (float)(bw.top + bw.bottom);
    bw.top = NSToCoordRound((float)bw.top * f);
    bw.bottom = area.height - bw.top;
  }

  nscoord srcMidW = imgWT - sLeftT - sRightT;
  nscoord srcMidH = imgHT - sTopT - sBottomT;
  nscoord dstMidW = area.width - bw.left - bw.right;
  nscoord dstMidH = area.height - bw.top - bw.bottom;

  /* 4 Corners */
  if (sLeftT > 0 && sTopT > 0 && bw.left > 0 && bw.top > 0) {
    aRC.DrawImage(image, nsRect(0, 0, sLeftT, sTopT),
                  nsRect(area.x, area.y, bw.left, bw.top));
  }
  if (sRightT > 0 && sTopT > 0 && bw.right > 0 && bw.top > 0) {
    aRC.DrawImage(image, nsRect(imgWT - sRightT, 0, sRightT, sTopT),
                  nsRect(area.XMost() - bw.right, area.y, bw.right, bw.top));
  }
  if (sLeftT > 0 && sBottomT > 0 && bw.left > 0 && bw.bottom > 0) {
    aRC.DrawImage(image, nsRect(0, imgHT - sBottomT, sLeftT, sBottomT),
                  nsRect(area.x, area.YMost() - bw.bottom, bw.left, bw.bottom));
  }
  if (sRightT > 0 && sBottomT > 0 && bw.right > 0 && bw.bottom > 0) {
    aRC.DrawImage(image, nsRect(imgWT - sRightT, imgHT - sBottomT, sRightT, sBottomT),
                  nsRect(area.XMost() - bw.right, area.YMost() - bw.bottom, bw.right, bw.bottom));
  }

  /* 4 Edges */
  if (srcMidW > 0 && dstMidW > 0) {
    if (sTopT > 0 && bw.top > 0) {
      RZDrawRepeatedSlice(aRC, image, nsRect(sLeftT, 0, srcMidW, sTopT),
                          nsRect(area.x + bw.left, area.y, dstMidW, bw.top),
                          repeatX, NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH);
    }
    if (sBottomT > 0 && bw.bottom > 0) {
      RZDrawRepeatedSlice(aRC, image, nsRect(sLeftT, imgHT - sBottomT, srcMidW, sBottomT),
                          nsRect(area.x + bw.left, area.YMost() - bw.bottom, dstMidW, bw.bottom),
                          repeatX, NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH);
    }
  }
  if (srcMidH > 0 && dstMidH > 0) {
    if (sLeftT > 0 && bw.left > 0) {
      RZDrawRepeatedSlice(aRC, image, nsRect(0, sTopT, sLeftT, srcMidH),
                          nsRect(area.x, area.y + bw.top, bw.left, dstMidH),
                          NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH, repeatY);
    }
    if (sRightT > 0 && bw.right > 0) {
      RZDrawRepeatedSlice(aRC, image, nsRect(imgWT - sRightT, sTopT, sRightT, srcMidH),
                          nsRect(area.XMost() - bw.right, area.y + bw.top, bw.right, dstMidH),
                          NS_STYLE_BORDER_IMAGE_REPEAT_STRETCH, repeatY);
    }
  }

  /* Optional center fill */
  if (fillCenter && srcMidW > 0 && srcMidH > 0 && dstMidW > 0 && dstMidH > 0) {
    RZDrawRepeatedSlice(aRC, image, nsRect(sLeftT, sTopT, srcMidW, srcMidH),
                        nsRect(area.x + bw.left, area.y + bw.top, dstMidW, dstMidH),
                        repeatX, repeatY);
  }

  return PR_TRUE;
}
