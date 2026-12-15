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

#include "nsIView.h"
#include "nsIDrawingSurface.h"

static inline PRUint8
RZClampByte(PRInt32 aVal)
{
  if (aVal < 0) return 0;
  if (aVal > 255) return 255;
  return (PRUint8)aVal;
}

static void
RZApplyColorOpsToRGB(const nsRZViewFilter& aFilter,
                     PRUint8& aR, PRUint8& aG, PRUint8& aB)
{
  PRInt32 r = aR;
  PRInt32 g = aG;
  PRInt32 b = aB;
  PRUint8 k;
  for (k = 0; k < aFilter.mCount; k++) {
    const nsRZFilterOp& op = aFilter.mOps[k];
    if (eRZFilterOp_Brightness == op.mType) {
      PRInt32 amt256 = (PRInt32)(op.mAmount * 256.0f + 0.5f);
      r = (r * amt256 + 128) >> 8;
      g = (g * amt256 + 128) >> 8;
      b = (b * amt256 + 128) >> 8;
      if (r < 0) r = 0; else if (r > 255) r = 255;
      if (g < 0) g = 0; else if (g > 255) g = 255;
      if (b < 0) b = 0; else if (b > 255) b = 255;
    } else if (eRZFilterOp_Contrast == op.mType) {
      PRInt32 amt256 = (PRInt32)(op.mAmount * 256.0f + 0.5f);
      r = (((r - 128) * amt256 + 128) >> 8) + 128;
      g = (((g - 128) * amt256 + 128) >> 8) + 128;
      b = (((b - 128) * amt256 + 128) >> 8) + 128;
      if (r < 0) r = 0; else if (r > 255) r = 255;
      if (g < 0) g = 0; else if (g > 255) g = 255;
      if (b < 0) b = 0; else if (b > 255) b = 255;
    } else if (eRZFilterOp_Grayscale == op.mType) {
      float amt = op.mAmount;
      if (amt < 0.0f) amt = 0.0f;
      if (amt > 1.0f) amt = 1.0f;
      PRInt32 g256 = (PRInt32)(amt * 256.0f + 0.5f);
      PRInt32 lum = (54 * r + 183 * g + 19 * b + 128) >> 8;
      r = r + (((lum - r) * g256) >> 8);
      g = g + (((lum - g) * g256) >> 8);
      b = b + (((lum - b) * g256) >> 8);
    }
  }
  aR = (PRUint8)r;
  aG = (PRUint8)g;
  aB = (PRUint8)b;
}

void
RZApplyViewColorFilter(const nsRZViewFilter& aFilter,
                       nsIDrawingSurface* aBlack,
                       nsIDrawingSurface* aWhite,
                       PRInt32 aWidth,
                       PRInt32 aHeight)
{
  if (!aFilter.HasColorFilter() || !aBlack || aWidth <= 0 || aHeight <= 0) {
    return;
  }

  nsPixelFormat fmt;
  if (NS_FAILED(aBlack->GetPixelFormat(&fmt))) {
    return;
  }

  PRUint8* blackBits = nsnull;
  PRInt32 blackStride = 0;
  PRInt32 blackRowBytes = 0;
  if (NS_FAILED(aBlack->Lock(0, 0, (PRUint32)aWidth, (PRUint32)aHeight,
                             (void**)&blackBits, &blackStride,
                             &blackRowBytes, 0))) {
    return;
  }

  PRInt32 bpp = blackRowBytes / aWidth;
  if (bpp != 3 && bpp != 4) {
    aBlack->Unlock();
    return;
  }

  PRUint8* whiteBits = nsnull;
  PRInt32 whiteStride = 0;
  PRInt32 whiteRowBytes = 0;
  if (aWhite) {
    if (NS_FAILED(aWhite->Lock(0, 0, (PRUint32)aWidth, (PRUint32)aHeight,
                               (void**)&whiteBits, &whiteStride,
                               &whiteRowBytes, 0)) ||
        whiteRowBytes != blackRowBytes) {
      if (whiteBits) {
        aWhite->Unlock();
      }
      whiteBits = nsnull;
    }
  }

  PRBool hasGrayscale = PR_FALSE;
  PRUint8 k;
  for (k = 0; k < aFilter.mCount; k++) {
    if (eRZFilterOp_Grayscale == aFilter.mOps[k].mType) {
      hasGrayscale = PR_TRUE;
      break;
    }
  }

  PRUint8 lut[256];
  if (!hasGrayscale) {
    PRInt32 idx;
    for (idx = 0; idx < 256; idx++) {
      float v = (float)idx;
      PRUint8 opIdx;
      for (opIdx = 0; opIdx < aFilter.mCount; opIdx++) {
        const nsRZFilterOp& op = aFilter.mOps[opIdx];
        if (eRZFilterOp_Brightness == op.mType) {
          v = v * op.mAmount;
        } else if (eRZFilterOp_Contrast == op.mType) {
          v = (v - 127.5f) * op.mAmount + 127.5f;
        }
      }
      lut[idx] = RZClampByte((PRInt32)(v + 0.5f));
    }
  }

  PRInt32 rOff = fmt.mRedShift >> 3;
  PRInt32 gOff = fmt.mGreenShift >> 3;
  PRInt32 bOff = fmt.mBlueShift >> 3;
  if (rOff < 0 || rOff >= bpp || gOff < 0 || gOff >= bpp || bOff < 0 || bOff >= bpp) {
    rOff = 2; gOff = 1; bOff = 0;
  }

  PRInt32 y;
  for (y = 0; y < aHeight; y++) {
    PRUint8* rowB = blackBits + y * blackStride;
    PRUint8* rowW = whiteBits ? (whiteBits + y * whiteStride) : nsnull;
    PRInt32 x;
    for (x = 0; x < aWidth; x++) {
      PRUint8* pB = rowB + x * bpp;
      if (!rowW) {
        if (!hasGrayscale) {
          pB[rOff] = lut[pB[rOff]];
          pB[gOff] = lut[pB[gOff]];
          pB[bOff] = lut[pB[bOff]];
        } else {
          RZApplyColorOpsToRGB(aFilter, pB[rOff], pB[gOff], pB[bOff]);
        }
      } else {
        PRUint8* pW = rowW + x * bpp;
        PRUint8 rB = pB[rOff], gB = pB[gOff], bB = pB[bOff];
        PRUint8 rW = pW[rOff], gW = pW[gOff], bW = pW[bOff];
        if (rB == 0 && gB == 0 && bB == 0 &&
            rW == 255 && gW == 255 && bW == 255) {
          continue;
        }
        if (rB == rW && gB == gW && bB == bW) {
          if (!hasGrayscale) {
            rB = lut[rB]; gB = lut[gB]; bB = lut[bB];
          } else {
            RZApplyColorOpsToRGB(aFilter, rB, gB, bB);
          }
          pB[rOff] = rB; pB[gOff] = gB; pB[bOff] = bB;
          pW[rOff] = rB; pW[gOff] = gB; pW[bOff] = bB;
        } else {
          PRInt32 aR = 255 + (PRInt32)rB - (PRInt32)rW;
          PRInt32 aG = 255 + (PRInt32)gB - (PRInt32)gW;
          PRInt32 aB = 255 + (PRInt32)bB - (PRInt32)bW;
          PRInt32 a = (aR + aG + aB + 1) / 3;
          if (a <= 0) {
            continue;
          }
          if (a > 255) a = 255;
          PRUint8 cR = RZClampByte(((PRInt32)rB * 255 + (a >> 1)) / a);
          PRUint8 cG = RZClampByte(((PRInt32)gB * 255 + (a >> 1)) / a);
          PRUint8 cB = RZClampByte(((PRInt32)bB * 255 + (a >> 1)) / a);
          if (!hasGrayscale) {
            cR = lut[cR]; cG = lut[cG]; cB = lut[cB];
          } else {
            RZApplyColorOpsToRGB(aFilter, cR, cG, cB);
          }
          PRUint8 nrB = (PRUint8)(((PRInt32)cR * a + 127) / 255);
          PRUint8 ngB = (PRUint8)(((PRInt32)cG * a + 127) / 255);
          PRUint8 nbB = (PRUint8)(((PRInt32)cB * a + 127) / 255);
          pB[rOff] = nrB; pB[gOff] = ngB; pB[bOff] = nbB;
          pW[rOff] = (PRUint8)(255 - a + nrB);
          pW[gOff] = (PRUint8)(255 - a + ngB);
          pW[bOff] = (PRUint8)(255 - a + nbB);
        }
      }
    }
  }

  if (whiteBits) {
    aWhite->Unlock();
  }
  aBlack->Unlock();
}

/* RetroZilla: CSS mix-blend-mode compositing (W3C Compositing Level 1).
   Matches NS_STYLE_MIX_BLEND_MODE_* values in nsStyleConsts.h. */
static inline PRUint8
RZBlendChannel(PRUint8 aMode, PRUint8 aCb, PRUint8 aCs)
{
  PRInt32 b = aCb;
  PRInt32 s = aCs;
  switch (aMode) {
    case 1: /* multiply */
      return (PRUint8)((b * s + 127) / 255);
    case 2: /* screen */
      return (PRUint8)(b + s - ((b * s + 127) / 255));
    case 3: /* overlay */
      if (b < 128) {
        return (PRUint8)((2 * b * s + 127) / 255);
      }
      return (PRUint8)(255 - ((2 * (255 - b) * (255 - s) + 127) / 255));
    case 4: /* darken */
      return (b < s) ? (PRUint8)b : (PRUint8)s;
    case 5: /* lighten */
      return (b > s) ? (PRUint8)b : (PRUint8)s;
    case 6: /* color-dodge */
      if (b == 0) return 0;
      if (s == 255) return 255;
      return RZClampByte((b * 255) / (255 - s));
    case 7: /* color-burn */
      if (b == 255) return 255;
      if (s == 0) return 0;
      return RZClampByte(255 - (((255 - b) * 255) / s));
    case 8: /* hard-light */
      if (s < 128) {
        return (PRUint8)((2 * b * s + 127) / 255);
      }
      return (PRUint8)(255 - ((2 * (255 - b) * (255 - s) + 127) / 255));
    case 9: /* soft-light */ {
      float fb = (float)b / 255.0f;
      float fs = (float)s / 255.0f;
      float r;
      if (fs <= 0.5f) {
        r = fb - (1.0f - 2.0f * fs) * fb * (1.0f - fb);
      } else {
        float d = (fb <= 0.25f)
                    ? (((16.0f * fb - 12.0f) * fb + 4.0f) * fb)
                    : (fb + (1.0f - fb) * 0.5f);
        r = fb + (2.0f * fs - 1.0f) * (d - fb);
      }
      return RZClampByte((PRInt32)(r * 255.0f + 0.5f));
    }
    case 10: /* difference */
      return (PRUint8)(b > s ? (b - s) : (s - b));
    case 11: /* exclusion */
      return (PRUint8)(b + s - ((2 * b * s + 127) / 255));
    default:
      return aCs;
  }
}

PRBool
RZApplyViewBlendMode(PRUint8 aBlendMode,
                     nsIDrawingSurface* aSrcBlack,
                     nsIDrawingSurface* aSrcWhite,
                     nsIDrawingSurface* aDst,
                     PRInt32 aDstX,
                     PRInt32 aDstY,
                     PRInt32 aWidth,
                     PRInt32 aHeight,
                     float aOpacity)
{
  if (aBlendMode == 0 || !aSrcBlack || !aDst || aWidth <= 0 || aHeight <= 0) {
    return PR_FALSE;
  }
  if (aDstX < 0 || aDstY < 0) {
    return PR_FALSE;
  }

  nsPixelFormat srcFmt, dstFmt;
  if (NS_FAILED(aSrcBlack->GetPixelFormat(&srcFmt)) ||
      NS_FAILED(aDst->GetPixelFormat(&dstFmt))) {
    return PR_FALSE;
  }

  PRUint8* srcBBits = nsnull;
  PRInt32 srcBStride = 0, srcBRowBytes = 0;
  if (NS_FAILED(aSrcBlack->Lock(0, 0, (PRUint32)aWidth, (PRUint32)aHeight,
                                (void**)&srcBBits, &srcBStride,
                                &srcBRowBytes, 0))) {
    return PR_FALSE;
  }

  PRInt32 srcBpp = srcBRowBytes / aWidth;
  if (srcBpp != 3 && srcBpp != 4) {
    aSrcBlack->Unlock();
    return PR_FALSE;
  }

  PRUint8* dstBits = nsnull;
  PRInt32 dstStride = 0, dstRowBytes = 0;
  if (NS_FAILED(aDst->Lock(aDstX, aDstY, (PRUint32)aWidth, (PRUint32)aHeight,
                           (void**)&dstBits, &dstStride, &dstRowBytes, 0))) {
    aSrcBlack->Unlock();
    return PR_FALSE;
  }

  PRInt32 dstBpp = dstRowBytes / aWidth;
  if (dstBpp != 3 && dstBpp != 4) {
    aDst->Unlock();
    aSrcBlack->Unlock();
    return PR_FALSE;
  }

  PRUint8* srcWBits = nsnull;
  PRInt32 srcWStride = 0, srcWRowBytes = 0;
  if (aSrcWhite) {
    if (NS_FAILED(aSrcWhite->Lock(0, 0, (PRUint32)aWidth, (PRUint32)aHeight,
                                  (void**)&srcWBits, &srcWStride,
                                  &srcWRowBytes, 0)) ||
        srcWRowBytes != srcBRowBytes) {
      if (srcWBits) {
        aSrcWhite->Unlock();
      }
      srcWBits = nsnull;
    }
  }

  PRInt32 srOff = srcFmt.mRedShift >> 3;
  PRInt32 sgOff = srcFmt.mGreenShift >> 3;
  PRInt32 sbOff = srcFmt.mBlueShift >> 3;
  if (srOff < 0 || srOff >= srcBpp || sgOff < 0 || sgOff >= srcBpp ||
      sbOff < 0 || sbOff >= srcBpp) {
    srOff = 2; sgOff = 1; sbOff = 0;
  }

  PRInt32 drOff = dstFmt.mRedShift >> 3;
  PRInt32 dgOff = dstFmt.mGreenShift >> 3;
  PRInt32 dbOff = dstFmt.mBlueShift >> 3;
  if (drOff < 0 || drOff >= dstBpp || dgOff < 0 || dgOff >= dstBpp ||
      dbOff < 0 || dbOff >= dstBpp) {
    drOff = 2; dgOff = 1; dbOff = 0;
  }

  PRInt32 op255 = (PRInt32)(aOpacity * 255.0f + 0.5f);
  if (op255 < 0) op255 = 0;
  if (op255 > 255) op255 = 255;

  PRInt32 y;
  for (y = 0; y < aHeight; ++y) {
    PRUint8* sRowB = srcBBits + y * srcBStride;
    PRUint8* sRowW = srcWBits ? (srcWBits + y * srcWStride) : nsnull;
    PRUint8* dRow = dstBits + y * dstStride;
    PRInt32 x;
    for (x = 0; x < aWidth; ++x) {
      PRUint8* pSB = sRowB + x * srcBpp;
      PRUint8* pD = dRow + x * dstBpp;
      PRUint8 sR = pSB[srOff], sG = pSB[sgOff], sB = pSB[sbOff];
      PRInt32 alpha = 255;

      if (sRowW) {
        PRUint8* pSW = sRowW + x * srcBpp;
        PRUint8 wR = pSW[srOff], wG = pSW[sgOff], wB = pSW[sbOff];
        if (sR == 0 && sG == 0 && sB == 0 && wR == 255 && wG == 255 && wB == 255) {
          continue;
        }
        if (sR != wR || sG != wG || sB != wB) {
          PRInt32 aR = 255 + (PRInt32)sR - (PRInt32)wR;
          PRInt32 aG = 255 + (PRInt32)sG - (PRInt32)wG;
          PRInt32 aB = 255 + (PRInt32)sB - (PRInt32)wB;
          alpha = (aR + aG + aB + 1) / 3;
          if (alpha <= 0) {
            continue;
          }
          if (alpha > 255) alpha = 255;
          sR = RZClampByte(((PRInt32)sR * 255 + (alpha >> 1)) / alpha);
          sG = RZClampByte(((PRInt32)sG * 255 + (alpha >> 1)) / alpha);
          sB = RZClampByte(((PRInt32)sB * 255 + (alpha >> 1)) / alpha);
        }
      }

      PRInt32 effAlpha = (alpha * op255 + 127) / 255;
      if (effAlpha <= 0) {
        continue;
      }

      PRUint8 dR = pD[drOff], dG = pD[dgOff], dB = pD[dbOff];
      PRUint8 bR = RZBlendChannel(aBlendMode, dR, sR);
      PRUint8 bG = RZBlendChannel(aBlendMode, dG, sG);
      PRUint8 bB = RZBlendChannel(aBlendMode, dB, sB);

      if (effAlpha >= 255) {
        pD[drOff] = bR;
        pD[dgOff] = bG;
        pD[dbOff] = bB;
      } else {
        PRInt32 inv = 255 - effAlpha;
        pD[drOff] = (PRUint8)((bR * effAlpha + dR * inv + 127) / 255);
        pD[dgOff] = (PRUint8)((bG * effAlpha + dG * inv + 127) / 255);
        pD[dbOff] = (PRUint8)((bB * effAlpha + dB * inv + 127) / 255);
      }
    }
  }

  if (srcWBits) {
    aSrcWhite->Unlock();
  }
  aDst->Unlock();
  aSrcBlack->Unlock();
  return PR_TRUE;
}
