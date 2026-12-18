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

#include "nsRZQuarterTurn.h"
#include "nsIRenderingContext.h"
#include "nsIDrawingSurface.h"
#include "nsTransform2D.h"
#include "nsMemory.h"
#include <math.h>
#include <string.h>
#ifdef XP_WIN
#include <windows.h>
#endif

/* Larger boxes are left unrotated: the pixel copies would be too slow. */
static const nscoord kMaxSide = 256;

nsRZQuarterTurn::nsRZQuarterTurn()
  : mSquare(0, 0, 0, 0), mTurns(0)
{
}

void
nsRZQuarterTurn::Transform(nsIRenderingContext& aRC, const float aMatrix[6],
                           const nsSize& aSize)
{
  float a = aMatrix[0], b = aMatrix[1], c = aMatrix[2], d = aMatrix[3];
  if (0.0f == b && 0.0f == c && a > 0.0f && d > 0.0f) {
    aRC.Translate(NSToCoordRound(aMatrix[4]), NSToCoordRound(aMatrix[5]));
    aRC.Scale(a, d);
    return;
  }
  float cx = 0.5f * aSize.width, cy = 0.5f * aSize.height;
  aRC.Translate(NSToCoordRound(a * cx + c * cy + aMatrix[4] - cx),
                NSToCoordRound(b * cx + d * cy + aMatrix[5] - cy));
}

PRInt32
nsRZQuarterTurn::FromMatrix(const float aMatrix[6])
{
  float a = aMatrix[0], b = aMatrix[1], c = aMatrix[2], d = aMatrix[3];
  float scale = (float)sqrt(a * a + b * b);
  if (scale <= 0.0f || a * d - b * c <= 0.0f) {
    return 0;
  }
  float eps = 0.01f * scale;
  if (fabs(a - d) > eps || fabs(b + c) > eps) {
    return 0;
  }
  if (fabs(b) <= eps) {
    return a < 0.0f ? 2 : 0;
  }
  if (fabs(a) <= eps) {
    return b > 0.0f ? 1 : 3;
  }
  return 0;
}

/* Rotate the n x n pixel block at data by aTurns quarter turns clockwise. */
static PRBool
RotateSquare(PRUint8* aData, PRInt32 aStride, PRInt32 n, PRInt32 bpp,
             PRInt32 aTurns)
{
  PRUint8* copy = NS_STATIC_CAST(PRUint8*, nsMemory::Alloc(n * n * bpp));
  if (!copy) {
    return PR_FALSE;
  }
  PRInt32 x, y;
  for (y = 0; y < n; ++y) {
    memcpy(copy + y * n * bpp, aData + y * aStride, n * bpp);
  }
  for (y = 0; y < n; ++y) {
    for (x = 0; x < n; ++x) {
      PRInt32 sx, sy;
      if (1 == aTurns) {
        sx = y;
        sy = n - 1 - x;
      } else if (2 == aTurns) {
        sx = n - 1 - x;
        sy = n - 1 - y;
      } else {
        sx = n - 1 - y;
        sy = x;
      }
      memcpy(aData + y * aStride + x * bpp, copy + (sy * n + sx) * bpp, bpp);
    }
  }
  nsMemory::Free(copy);
  return PR_TRUE;
}

#ifdef XP_WIN
/* nsDrawingSurfaceWin::Lock returns the wrong rows of a partial region on
   Windows 98, so copy just the square through a top-down DIB section. */
PRBool
nsRZQuarterTurn::Turn(nsIRenderingContext& aRC, PRInt32 aTurns)
{
  void* native = nsnull;
  aRC.RetrieveCurrentNativeGraphicData(&native);
  HDC dc = NS_STATIC_CAST(HDC, native);
  if (!dc) {
    return PR_FALSE;
  }
  PRInt32 n = mSquare.width;
  BITMAPINFO info;
  memset(&info, 0, sizeof(info));
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = n;
  info.bmiHeader.biHeight = -n;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  void* bits = nsnull;
  HDC memDC = ::CreateCompatibleDC(dc);
  HBITMAP bitmap = ::CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits,
                                      NULL, 0);
  PRBool turned = PR_FALSE;
  if (memDC && bitmap && bits) {
    HGDIOBJ old = ::SelectObject(memDC, bitmap);
    if (::BitBlt(memDC, 0, 0, n, n, dc, mSquare.x, mSquare.y, SRCCOPY)) {
      ::GdiFlush();
      if (RotateSquare(NS_STATIC_CAST(PRUint8*, bits), n * 4, n, 4, aTurns)) {
        turned = ::BitBlt(dc, mSquare.x, mSquare.y, n, n, memDC, 0, 0,
                          SRCCOPY) ? PR_TRUE : PR_FALSE;
      }
    }
    ::SelectObject(memDC, old);
  }
  if (bitmap) {
    ::DeleteObject(bitmap);
  }
  if (memDC) {
    ::DeleteDC(memDC);
  }
  return turned;
}
#else
PRBool
nsRZQuarterTurn::Turn(nsIRenderingContext& aRC, PRInt32 aTurns)
{
  nsIDrawingSurface* surface = nsnull;
  aRC.GetDrawingSurface(&surface);
  if (!surface) {
    return PR_FALSE;
  }
  void* bits = nsnull;
  PRInt32 stride = 0, widthBytes = 0;
  PRInt32 n = mSquare.width;
  if (NS_FAILED(surface->Lock(mSquare.x, mSquare.y, n, n, &bits, &stride,
                              &widthBytes, 0))) {
    return PR_FALSE;
  }
  PRBool turned = PR_FALSE;
  PRInt32 bpp = widthBytes / n;
  if (bits && bpp > 0) {
    turned = RotateSquare(NS_STATIC_CAST(PRUint8*, bits), stride, n, bpp,
                          aTurns);
  }
  surface->Unlock();
  return turned;
}
#endif

PRBool
nsRZQuarterTurn::Begin(nsIRenderingContext& aRC, const nsRect& aBox,
                       PRInt32 aTurns)
{
  nsIDrawingSurface* surface = nsnull;
  aRC.GetDrawingSurface(&surface);
  nsTransform2D* transform = nsnull;
  aRC.GetCurrentTransform(transform);
  if (!surface || !transform || aBox.IsEmpty()) {
    return PR_FALSE;
  }
  PRBool offscreen = PR_FALSE;
  PRUint32 surfaceW = 0, surfaceH = 0;
  surface->IsOffscreen(&offscreen);
  surface->GetDimensions(&surfaceW, &surfaceH);
  if (!offscreen) {
    return PR_FALSE;
  }

  nsRect px(aBox);
  transform->TransformCoord(&px.x, &px.y, &px.width, &px.height);
  nscoord side = PR_MAX(px.width, px.height);
  if (side < 2 || side > kMaxSide) {
    return PR_FALSE;
  }
  mSquare.SetRect(px.x + (px.width - side) / 2, px.y + (px.height - side) / 2,
                  side, side);
  if (mSquare.x < 0 || mSquare.y < 0 ||
      mSquare.XMost() > nscoord(surfaceW) ||
      mSquare.YMost() > nscoord(surfaceH)) {
    return PR_FALSE;
  }

  /* the square in the context's coordinates */
  float tx = 0.0f, ty = 0.0f, sx = 1.0f, sy = 1.0f;
  transform->GetTranslation(&tx, &ty);
  transform->TransformNoXLate(&sx, &sy);
  if (sx <= 0.0f || sy <= 0.0f) {
    return PR_FALSE;
  }
  nsRect clip(nscoord(floor((mSquare.x - tx) / sx)),
              nscoord(floor((mSquare.y - ty) / sy)),
              nscoord(ceil(mSquare.width / sx)),
              nscoord(ceil(mSquare.height / sy)));
  /* The clip has to cover the whole square, because painting lands in its
     mirror image. */
  aRC.PushState();
  aRC.SetClipRect(clip, nsClipCombine_kReplace);

  /* Turn backwards now so that End() restores the background. */
  if (!Turn(aRC, 4 - aTurns)) {
    aRC.PopState();
    return PR_FALSE;
  }
  mTurns = aTurns;
  return PR_TRUE;
}

void
nsRZQuarterTurn::End(nsIRenderingContext& aRC)
{
  Turn(aRC, mTurns);
  aRC.PopState();
}
