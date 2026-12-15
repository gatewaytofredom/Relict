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
 * The Original Code is mozilla.org code.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   emk <VYV03354@nifty.ne.jp>
 *   RetroZilla Contributors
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

#include "nsImageWin.h"
#include "nsMemory.h"
#include "imgScaler.h"
#include "nsCPUDetect.h"
#include "nsRZOsCaps.h"
#include "rz_os_caps.h"
#include <stdlib.h>

typedef void (*RZDrawComposited24Fn)(unsigned char *aBits,
                                     PRInt32 aTargetRowBytes,
                                     const PRUint8 *aImageRGB,
                                     PRUint32 aStrideRGB,
                                     const PRUint8 *aImageAlpha,
                                     PRUint32 aStrideAlpha,
                                     int aWidth,
                                     int aHeight);

extern "C" void RZ_DrawComposited24_MMX(unsigned char *aBits,
                                        PRInt32 aTargetRowBytes,
                                        const PRUint8 *aImageRGB,
                                        PRUint32 aStrideRGB,
                                        const PRUint8 *aImageAlpha,
                                        PRUint32 aStrideAlpha,
                                        int aWidth,
                                        int aHeight);

static void
RZ_DrawComposited24_Scalar(unsigned char *aBits,
                           PRInt32 aTargetRowBytes,
                           const PRUint8 *aImageRGB,
                           PRUint32 aStrideRGB,
                           const PRUint8 *aImageAlpha,
                           PRUint32 aStrideAlpha,
                           int aWidth,
                           int aHeight)
{
  int y;
  for (y = 0; y < aHeight; y++) {
    unsigned char *targetRow = aBits + y * aTargetRowBytes;
    const unsigned char *imageRow = aImageRGB + y * aStrideRGB;
    const unsigned char *alphaRow = aImageAlpha + y * aStrideAlpha;
    int x;

    for (x = 0; x < aWidth;
         x++, targetRow += 3, imageRow += 3, alphaRow++) {
      unsigned alpha = *alphaRow;
      if (alpha == 0)
        continue;
      if (alpha == 255) {
        targetRow[0] = imageRow[0];
        targetRow[1] = imageRow[1];
        targetRow[2] = imageRow[2];
        continue;
      }
      MOZ_BLEND(targetRow[0], targetRow[0], imageRow[0], alpha);
      MOZ_BLEND(targetRow[1], targetRow[1], imageRow[1], alpha);
      MOZ_BLEND(targetRow[2], targetRow[2], imageRow[2], alpha);
    }
  }
}

static RZDrawComposited24Fn
RZ_SelectDrawComposited24Kernel(void)
{
  RZDrawComposited24Fn fn = RZ_DrawComposited24_Scalar;
#if defined(__GNUC__) && (defined(__i386__) || defined(_M_IX86))
  if (RZ_GetEffectiveISA() & RZ_CPU_ISA_MMX) {
    fn = RZ_DrawComposited24_MMX;
  }
#endif
  return fn;
}

static HDC sScratchDC = NULL;
static HBITMAP sScratchBitmap = NULL;
static HBITMAP sScratchOldBitmap = NULL;
static unsigned char *sScratchBits = nsnull;
static int sScratchWidth = 0;
static int sScratchHeight = 0;
static PRBool sScratchExitRegistered = PR_FALSE;

#define RZ_MAX_SCRATCH_DIB_DIM 1024

static void
RZ_InitAlpha24BitmapInfo(BITMAPINFOHEADER *aBmi, LONG aWidth, LONG aHeight)
{
  memset(aBmi, 0, sizeof(BITMAPINFOHEADER));
  aBmi->biSize = sizeof(BITMAPINFOHEADER);
  aBmi->biWidth = aWidth;
  aBmi->biHeight = aHeight;
  aBmi->biPlanes = 1;
  aBmi->biBitCount = 24;
}

static void
RZ_ReleaseScratchDIBInternal(void)
{
  if (sScratchDC) {
    if (sScratchOldBitmap) {
      ::SelectObject(sScratchDC, sScratchOldBitmap);
      sScratchOldBitmap = NULL;
    }
    if (sScratchBitmap) {
      ::DeleteObject(sScratchBitmap);
      sScratchBitmap = NULL;
    }
    ::DeleteDC(sScratchDC);
    sScratchDC = NULL;
  }
  sScratchBits = nsnull;
  sScratchWidth = 0;
  sScratchHeight = 0;
}

static PRBool
RZ_AcquireScratchDIB(HDC aTheHDC, int aWidth, int aHeight,
                     HDC *aOutMemDC, unsigned char **aOutScreenBits,
                     PRInt32 *aOutRowBytes)
{
  if (!RZ_IsScratchDIBEnabled() ||
      aWidth <= 0 || aHeight <= 0 ||
      aWidth > RZ_MAX_SCRATCH_DIB_DIM ||
      aHeight > RZ_MAX_SCRATCH_DIB_DIM) {
    return PR_FALSE;
  }

  if (!sScratchDC) {
    sScratchDC = ::CreateCompatibleDC(aTheHDC);
    if (sScratchDC && !sScratchExitRegistered) {
      atexit(RZ_ReleaseScratchDIBInternal);
      sScratchExitRegistered = PR_TRUE;
    }
  }
  if (!sScratchDC) {
    return PR_FALSE;
  }

  if (!sScratchBitmap || sScratchWidth < aWidth || sScratchHeight < aHeight) {
    int newW = aWidth > sScratchWidth ? aWidth : sScratchWidth;
    int newH = aHeight > sScratchHeight ? aHeight : sScratchHeight;
    BITMAPINFOHEADER sbmi;
    HBITMAP newBmp;

    if (newW > RZ_MAX_SCRATCH_DIB_DIM) {
      newW = RZ_MAX_SCRATCH_DIB_DIM;
    }
    if (newH > RZ_MAX_SCRATCH_DIB_DIM) {
      newH = RZ_MAX_SCRATCH_DIB_DIM;
    }
    if (sScratchOldBitmap) {
      ::SelectObject(sScratchDC, sScratchOldBitmap);
      sScratchOldBitmap = NULL;
    }
    if (sScratchBitmap) {
      ::DeleteObject(sScratchBitmap);
      sScratchBitmap = NULL;
    }
    sScratchBits = nsnull;
    sScratchWidth = 0;
    sScratchHeight = 0;

    RZ_InitAlpha24BitmapInfo(&sbmi, newW, newH);
    newBmp = ::CreateDIBSection(sScratchDC, (LPBITMAPINFO)&sbmi,
                                DIB_RGB_COLORS,
                                (LPVOID *)&sScratchBits, NULL, 0);
    if (newBmp) {
      HBITMAP prevBmp = (HBITMAP)::SelectObject(sScratchDC, newBmp);
      if (prevBmp && prevBmp != (HBITMAP)GDI_ERROR) {
        sScratchBitmap = newBmp;
        sScratchOldBitmap = prevBmp;
        sScratchWidth = newW;
        sScratchHeight = newH;
      } else {
        ::DeleteObject(newBmp);
        sScratchBits = nsnull;
      }
    }
  }

  if (sScratchBitmap && sScratchBits &&
      sScratchWidth >= aWidth && sScratchHeight >= aHeight) {
    PRInt32 rowBytes = ((sScratchWidth * 3) + 3) & ~3;
    *aOutMemDC = sScratchDC;
    *aOutRowBytes = rowBytes;
    /* Bottom-up DIB: GDI top-down y=[0..aHeight-1] maps to rows
     * [sScratchHeight - aHeight .. sScratchHeight - 1] in memory. */
    *aOutScreenBits = sScratchBits + (sScratchHeight - aHeight) * rowBytes;
    return PR_TRUE;
  }

  return PR_FALSE;
}

void
nsImageWin::ReleaseScratchDIB(void)
{
  RZ_ReleaseScratchDIBInternal();
}

static PRInt32
GetPlatform(void)
{
  const RZOsCaps *caps = RZ_GetOsCaps();
  return caps ? (PRInt32)caps->platform_id : 0;
}

static PRInt32
GetOsMajorVersion(void)
{
  const RZOsCaps *caps = RZ_GetOsCaps();
  return caps ? (PRInt32)caps->major_version : 0;
}

PRInt32 nsImageWin::gPlatform = GetPlatform();
PRInt32 nsImageWin::gOsMajorVersion = GetOsMajorVersion();

/** ---------------------------------------------------
 *  This is a helper routine to do the blending for the DrawComposited method
 *  @update 1/04/02 dwc
 */
void
nsImageWin::DrawComposited24(unsigned char *aBits,
                             PRUint8 *aImageRGB, PRUint32 aStrideRGB,
                             PRUint8 *aImageAlpha, PRUint32 aStrideAlpha,
                             int aWidth, int aHeight,
                             PRInt32 aTargetRowBytes)
{
  PRInt32 targetRowBytes = aTargetRowBytes > 0 ? aTargetRowBytes : (((aWidth * 3) + 3) & ~3);
  RZDrawComposited24Fn kernel = RZ_SelectDrawComposited24Kernel();
  kernel(aBits, targetRowBytes,
         aImageRGB, aStrideRGB,
         aImageAlpha, aStrideAlpha,
         aWidth, aHeight);
}

/** ---------------------------------------------------
 *  Blend the image into a 24 bit buffer.. using an 8 bit alpha mask
 *  @update 1/04/02 dwc
 */
nsresult
nsImageWin::DrawComposited(HDC TheHDC, int aDX, int aDY,
                           int aDWidth, int aDHeight,
                           int aSX, int aSY, int aSWidth, int aSHeight,
                           int aOrigDWidth, int aOrigDHeight)
{
  PRBool scaling = PR_FALSE;
  /* Both scaled and unscaled images come through this code */
  if ((aDWidth != aSWidth) || (aDHeight != aSHeight)) {
    scaling = PR_TRUE;
    aDWidth = aOrigDWidth;
    aDHeight = aOrigDHeight;
    aSWidth = mBHead->biWidth;
    aSHeight = mBHead->biHeight;
  }

  HDC memDC = NULL;
  HBITMAP tmpBitmap = NULL;
  HBITMAP oldBitmap = NULL;
  unsigned char *screenBits = nsnull;
  PRInt32 targetRowBytes = ((aDWidth * 3) + 3) & ~3;
  PRBool usingScratch = RZ_AcquireScratchDIB(TheHDC, aDWidth, aDHeight,
                                             &memDC, &screenBits,
                                             &targetRowBytes);

  if (!usingScratch) {
    BITMAPINFOHEADER bmi;
    memDC = ::CreateCompatibleDC(TheHDC);
    if (!memDC)
      return NS_ERROR_OUT_OF_MEMORY;

    RZ_InitAlpha24BitmapInfo(&bmi, aDWidth, aDHeight);
    tmpBitmap = ::CreateDIBSection(memDC, (LPBITMAPINFO)&bmi, DIB_RGB_COLORS,
                                   (LPVOID *)&screenBits, NULL, 0);
    if (!tmpBitmap) {
      ::DeleteDC(memDC);
      NS_WARNING("nsImageWin::DrawComposited failed to create tmpBitmap\n");
      return NS_ERROR_OUT_OF_MEMORY;
    }
    oldBitmap = (HBITMAP)::SelectObject(memDC, tmpBitmap);
    if (!oldBitmap || oldBitmap == (HBITMAP)GDI_ERROR) {
      ::DeleteObject(tmpBitmap);
      ::DeleteDC(memDC);
      return NS_ERROR_OUT_OF_MEMORY;
    }
  }

  /* Copy from the HDC */
  BOOL retval = ::BitBlt(memDC, 0, 0, aDWidth, aDHeight,
                         TheHDC, aDX, aDY, SRCCOPY);
  if (!retval || !::GdiFlush()) {
    if (!usingScratch) {
      /* select the old object again... */
      ::SelectObject(memDC, oldBitmap);
      ::DeleteObject(tmpBitmap);
      ::DeleteDC(memDC);
    }
    return NS_ERROR_FAILURE;
  }

  PRUint8 *imageRGB, *imageAlpha;
  PRUint32 strideRGB, strideAlpha;

  if (scaling) {
    /* Scale our image to match; guard multiplication against 32-bit overflow */
    if (aDWidth <= 0 || aDHeight <= 0 ||
        (PRUint32)aDWidth > (PR_UINT32_MAX / 3U) / (PRUint32)aDHeight) {
      if (!usingScratch) {
        ::SelectObject(memDC, oldBitmap);
        ::DeleteObject(tmpBitmap);
        ::DeleteDC(memDC);
      }
      return NS_ERROR_OUT_OF_MEMORY;
    }
    PRUint32 pixels = (PRUint32)aDWidth * (PRUint32)aDHeight;
    imageRGB = (PRUint8 *)nsMemory::Alloc(3U * pixels);
    imageAlpha = (PRUint8 *)nsMemory::Alloc(pixels);

    if (!imageRGB || !imageAlpha) {
      if (imageRGB)
        nsMemory::Free(imageRGB);
      if (imageAlpha)
        nsMemory::Free(imageAlpha);
      if (!usingScratch) {
        ::SelectObject(memDC, oldBitmap);
        ::DeleteObject(tmpBitmap);
        ::DeleteDC(memDC);
      }
      return NS_ERROR_FAILURE;
    }

    strideRGB = 3 * aDWidth;
    strideAlpha = aDWidth;
    RectStretch(aSWidth, aSHeight, aDWidth, aDHeight,
                0, 0, aDWidth - 1, aDHeight - 1,
                mImageBits, mRowBytes, imageRGB, strideRGB, 24);
    RectStretch(aSWidth, aSHeight, aDWidth, aDHeight,
                0, 0, aDWidth - 1, aDHeight - 1,
                mAlphaBits, mARowBytes, imageAlpha, strideAlpha, 8);
  } else {
    imageRGB = mImageBits + aSY * mRowBytes + aSX * 3;
    imageAlpha = mAlphaBits + aSY * mARowBytes + aSX;
    strideRGB = mRowBytes;
    strideAlpha = mARowBytes;
  }

  /* Do composite */
  DrawComposited24(screenBits, imageRGB, strideRGB, imageAlpha, strideAlpha,
                   aDWidth, aDHeight, targetRowBytes);

  if (scaling) {
    /* Free scaled images */
    nsMemory::Free(imageRGB);
    nsMemory::Free(imageAlpha);
  }

  /* Copy back to the HDC */
  /* Use StretchBlt instead of BitBlt here so that we get proper dithering */
  if (scaling) {
    /* only copy back the valid portion of the image */
    retval = ::StretchBlt(TheHDC, aDX, aDY,
                          aDWidth, (mDecodedY2 * aDHeight + aSHeight - 1) / aSHeight,
                          memDC, 0, 0,
                          aDWidth, (mDecodedY2 * aDHeight + aSHeight - 1) / aSHeight,
                          SRCCOPY);
  } else {
    retval = ::StretchBlt(TheHDC, aDX, aDY, aDWidth, aDHeight,
                          memDC, 0, 0, aDWidth, aDHeight, SRCCOPY);
  }

  if (!usingScratch) {
    ::SelectObject(memDC, oldBitmap);
    ::DeleteObject(tmpBitmap);
    ::DeleteDC(memDC);
  }

  if (!retval) {
    return NS_ERROR_FAILURE;
  }

  return NS_OK;
}

void
nsImageWin::BlitImage(HDC aDstDC, HDC aDstMaskDC, PRInt32 aDstX, PRInt32 aDstY,
                      PRInt32 aWidth, PRInt32 aHeight,
                      HDC aSrcDC, HDC aSrcMaskDC, PRInt32 aSrcX, PRInt32 aSrcY,
                      PRBool aUseAlphaBlend)
{
  if (aUseAlphaBlend) {
    BLENDFUNCTION blendFunction;
    blendFunction.BlendOp = AC_SRC_OVER;
    blendFunction.BlendFlags = 0;
    blendFunction.SourceConstantAlpha = 255;
    blendFunction.AlphaFormat = 1;
    gAlphaBlend(aDstDC, aDstX, aDstY, aWidth, aHeight,
                aSrcDC, aSrcX, aSrcY, aWidth, aHeight, blendFunction);
  } else {
    if (aSrcMaskDC) {
      if (aDstMaskDC == aDstDC) {
        ::BitBlt(aDstDC, aDstX, aDstY, aWidth, aHeight,
                 aSrcMaskDC, aSrcX, aSrcY, SRCAND);
        ::BitBlt(aDstDC, aDstX, aDstY, aWidth, aHeight,
                 aSrcDC, aSrcX, aSrcY, SRCPAINT);
      } else {
        ::BitBlt(aDstMaskDC, aDstX, aDstY, aWidth, aHeight,
                 aSrcMaskDC, aSrcX, aSrcY, SRCCOPY);
        ::BitBlt(aDstDC, aDstX, aDstY, aWidth, aHeight,
                 aSrcDC, aSrcX, aSrcY, SRCCOPY);
      }
    } else {
      ::BitBlt(aDstDC, aDstX, aDstY, aWidth, aHeight,
               aSrcDC, aSrcX, aSrcY, SRCCOPY);
    }
  }
}

ALPHABLENDPROC nsImageWin::gAlphaBlend = NULL;

PRBool
nsImageWin::CanAlphaBlend(void)
{
#ifdef WINCE
  gAlphaBlend = nsnull;
  return PR_FALSE;
#else
  static PRBool alreadyChecked = PR_FALSE;

  if (!alreadyChecked) {
    if (RZ_HasOsApi(RZ_OS_API_ALPHA_BLEND)) {
      const RZOsCaps *caps = RZ_GetOsCaps();
      /* Disable AlphaBlend() on Win98 (4.10) to avoid Win98 AlphaBlend() bug. */
      if (caps &&
          (caps->platform_id != 1u ||
           caps->major_version != 4u ||
           caps->minor_version != 10u)) {
        const RZOsProcTable *procs = RZ_GetOsProcTable();
        if (procs && procs->pAlphaBlend) {
          gAlphaBlend = NS_REINTERPRET_CAST(ALPHABLENDPROC, procs->pAlphaBlend);
        }
      }
    }
    alreadyChecked = PR_TRUE;
  }

  return gAlphaBlend != NULL;
#endif
}
