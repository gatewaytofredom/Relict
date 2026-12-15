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
 * The Original Code is RetroZilla MMX-vs-scalar parity test harness.
 *
 * Contributor(s):
 *   RetroZilla Contributors
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"), or
 * the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above.
 * ***** END LICENSE BLOCK ***** */

/* Standalone strict C++98 / VC6 SP5 scalar-vs-MMX parity harness (Card 153).
 *
 * Exercises all RetroZilla MMX pixel/alpha/blend/image-decode kernels directly
 * against their exact scalar reference implementations across:
 *   - Edge widths: 0, 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 63, 64, 65
 *   - Unaligned pointers: byte offsets 0..7
 *   - Alpha / opacity extremes: 0, 1, 2, 127, 128, 254, 255 (and 256)
 *   - Padded row strides + canary guard bytes before/after every row
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prtypes.h"

/* Production MMX kernel declarations */
extern "C" {
  void RZ_BlendSingleImage_MMX(PRUint32 aOpacity256,
                               PRInt32 aNumLines,
                               PRInt32 aNumBytes,
                               const PRUint8 *aSImage,
                               PRUint8 *aDImage,
                               PRInt32 aSLSpan,
                               PRInt32 aDLSpan);

  void RZ_BlendDualImage_MMX(PRUint32 aOpacity256,
                             PRInt32 aNumLines,
                             PRInt32 aNumBytes,
                             const PRUint8 *aSImage,
                             PRUint8 *aDImage,
                             const PRUint8 *aSecondSImage,
                             PRInt32 aSLSpan,
                             PRInt32 aDLSpan);

  void RZ_DrawComposited24_MMX(unsigned char *aBits,
                               PRInt32 aTargetRowBytes,
                               const PRUint8 *aImageRGB,
                               PRUint32 aStrideRGB,
                               const PRUint8 *aImageAlpha,
                               PRUint32 aStrideAlpha,
                               int aWidth,
                               int aHeight);

  void rz_test_force_png_mmx(int enabled);
  int rz_png_read_filter_row_mmx(unsigned char *row,
                                 unsigned char *prev_row,
                                 unsigned long rowbytes,
                                 unsigned long bpp,
                                 int filter);

  void rz_jpeg_ycc_rgb_convert_mmx(unsigned char *inptr0,
                                   unsigned char *inptr1,
                                   unsigned char *inptr2,
                                   unsigned char *outptr,
                                   unsigned int num_cols);
}

/* PNG filter constants (match modules/libimg/png/png.h) */
enum {
  RZ_PNG_FILTER_NONE  = 0,
  RZ_PNG_FILTER_SUB   = 1,
  RZ_PNG_FILTER_UP    = 2,
  RZ_PNG_FILTER_AVG   = 3,
  RZ_PNG_FILTER_PAETH = 4
};

/* Deterministic LCG PRNG (strict C++98, identical across Linux/MinGW/VC6) */
static PRUint32 gRngState = 0x13579BDFu;

static PRUint8
NextByte(void)
{
  gRngState = gRngState * 1664525u + 1013904223u;
  return (PRUint8)((gRngState >> 16) & 0xFFu);
}

static void
FillPattern(PRUint8 *aBuf, PRInt32 aLen)
{
  PRInt32 i;
  for (i = 0; i < aLen; i++) {
    aBuf[i] = NextByte();
  }
}

static int
AbsDiff(int a, int b)
{
  return a > b ? (a - b) : (b - a);
}

/* Edge widths, alignments, and alpha/opacity matrices required by Card 153 */
static const int kEdgeWidths[] = {
  0, 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 63, 64, 65
};
static const int kNumWidths = (int)(sizeof(kEdgeWidths) / sizeof(kEdgeWidths[0]));

static const int kAlignOffsets[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static const int kNumAligns = (int)(sizeof(kAlignOffsets) / sizeof(kAlignOffsets[0]));

static const unsigned int kOpacities256[] = {
  0, 1, 2, 127, 128, 254, 255, 256
};
static const int kNumOpacities = (int)(sizeof(kOpacities256) / sizeof(kOpacities256[0]));

static const unsigned int kAlphaEdges[] = {
  0, 1, 2, 127, 128, 254, 255
};
static const int kNumAlphas = (int)(sizeof(kAlphaEdges) / sizeof(kAlphaEdges[0]));

static const PRUint8 kCanary = 0xA5u;

struct KernelStats {
  const char *name;
  int casesRun;
  int failures;
  int maxAbsDiff;
  int allowedDiff;
};

static void
PrintStats(const KernelStats &s)
{
  printf("  %-32s cases=%-5d max_diff=%-2d (tol=%-2d)  %s\n",
         s.name, s.casesRun, s.maxAbsDiff, s.allowedDiff,
         s.failures == 0 ? "PASS" : "FAIL");
}

/* =========================================================================
 * 1. nsBlender::DoSingleImageBlend scalar reference vs RZ_BlendSingleImage_MMX
 * ========================================================================= */
static void
ScalarBlendSingleImage(PRUint32 aOpacity256,
                       PRInt32 aNumLines,
                       PRInt32 aNumBytes,
                       const PRUint8 *aSImage,
                       PRUint8 *aDImage,
                       PRInt32 aSLSpan,
                       PRInt32 aDLSpan)
{
  PRInt32 y;
  PRInt32 i;
  if (aOpacity256 == 0 || aNumLines <= 0 || aNumBytes <= 0) {
    return;
  }
  for (y = 0; y < aNumLines; y++) {
    for (i = 0; i < aNumBytes; i++) {
      PRUint32 destPix = aDImage[i];
      aDImage[i] = (PRUint8)(destPix + ((((PRInt32)aSImage[i] - (PRInt32)destPix) * (PRInt32)aOpacity256) >> 8));
    }
    aSImage += aSLSpan;
    aDImage += aDLSpan;
  }
}

static KernelStats
TestBlendSingleImage(void)
{
  KernelStats st = { "RZ_BlendSingleImage_MMX", 0, 0, 0, 0 };
  const int kLines = 5;
  const int kPad = 16;
  const int kBufSize = 2048;
  PRUint8 srcRaw[kBufSize];
  PRUint8 dstRefRaw[kBufSize];
  PRUint8 dstMmxRaw[kBufSize];
  int wi;
  int ai;
  int oi;

  for (wi = 0; wi < kNumWidths; wi++) {
    int widthBytes = kEdgeWidths[wi];
    int sSpan = widthBytes + 11;
    int dSpan = widthBytes + 13;
    for (ai = 0; ai < kNumAligns; ai++) {
      int sOff = kAlignOffsets[ai];
      int dOff = kAlignOffsets[(ai + 3) % kNumAligns];
      for (oi = 0; oi < kNumOpacities; oi++) {
        PRUint32 op = kOpacities256[oi];
        int totalRef = kPad + dOff + kLines * dSpan + kPad;
        int idx;

        memset(srcRaw, kCanary, sizeof(srcRaw));
        memset(dstRefRaw, kCanary, sizeof(dstRefRaw));
        FillPattern(srcRaw + kPad + sOff, kLines * sSpan);
        FillPattern(dstRefRaw + kPad + dOff, kLines * dSpan);
        memcpy(dstMmxRaw, dstRefRaw, sizeof(dstRefRaw));

        ScalarBlendSingleImage(op, kLines, widthBytes,
                               srcRaw + kPad + sOff,
                               dstRefRaw + kPad + dOff,
                               sSpan, dSpan);
        RZ_BlendSingleImage_MMX(op, kLines, widthBytes,
                                srcRaw + kPad + sOff,
                                dstMmxRaw + kPad + dOff,
                                sSpan, dSpan);

        st.casesRun++;
        for (idx = 0; idx < totalRef; idx++) {
          int d = AbsDiff(dstRefRaw[idx], dstMmxRaw[idx]);
          if (d > st.maxAbsDiff) {
            st.maxAbsDiff = d;
          }
          if (d > st.allowedDiff) {
            if (st.failures < 5) {
              printf("FAIL SingleBlend w=%d sOff=%d dOff=%d op=%u byte=%d ref=%u mmx=%u\n",
                     widthBytes, sOff, dOff, (unsigned int)op, idx,
                     (unsigned int)dstRefRaw[idx], (unsigned int)dstMmxRaw[idx]);
            }
            st.failures++;
            break;
          }
        }
      }
    }
  }

  /* Exhaustive boundary corners: all (S, D) in {0,1,2,127,128,254,255} x all op 0..256 */
  {
    PRUint8 sRow[64];
    PRUint8 dRef[64];
    PRUint8 dMmx[64];
    PRUint32 op;
    int si;
    int di;
    for (op = 0; op <= 256; op++) {
      int n = 0;
      for (si = 0; si < kNumAlphas; si++) {
        for (di = 0; di < kNumAlphas; di++) {
          sRow[n] = (PRUint8)kAlphaEdges[si];
          dRef[n] = (PRUint8)kAlphaEdges[di];
          dMmx[n] = dRef[n];
          n++;
        }
      }
      ScalarBlendSingleImage(op, 1, n, sRow, dRef, n, n);
      RZ_BlendSingleImage_MMX(op, 1, n, sRow, dMmx, n, n);
      st.casesRun++;
      for (si = 0; si < n; si++) {
        int d = AbsDiff(dRef[si], dMmx[si]);
        if (d > st.maxAbsDiff) {
          st.maxAbsDiff = d;
        }
        if (d > st.allowedDiff) {
          st.failures++;
          break;
        }
      }
    }
  }

  return st;
}

/* =========================================================================
 * 2. nsBlender dual-buffer blend scalar reference vs RZ_BlendDualImage_MMX
 * ========================================================================= */
static void
ScalarBlendDualImage(PRUint32 aOpacity256,
                     PRInt32 aNumLines,
                     PRInt32 aNumBytes,
                     const PRUint8 *aSImage,
                     PRUint8 *aDImage,
                     const PRUint8 *aSecondSImage,
                     PRInt32 aSLSpan,
                     PRInt32 aDLSpan)
{
  PRInt32 y;
  PRInt32 i;
  if (aOpacity256 == 0 || aNumLines <= 0 || aNumBytes <= 0) {
    return;
  }
  if (aOpacity256 > 256) {
    aOpacity256 = 256;
  }
  for (y = 0; y < aNumLines; y++) {
    for (i = 0; i < aNumBytes; i++) {
      PRUint32 destPix = aDImage[i];
      PRUint32 onBlack = aSImage[i];
      PRUint32 onWhite = aSecondSImage[i];
      PRUint32 tmp = (255 + onBlack - onWhite) * destPix;
      PRUint32 adjD = ((tmp << 8) + tmp + 255) >> 16;
      aDImage[i] = (PRUint8)(destPix + ((((PRInt32)onBlack - (PRInt32)adjD) * (PRInt32)aOpacity256) >> 8));
    }
    aSImage += aSLSpan;
    aDImage += aDLSpan;
    aSecondSImage += aSLSpan;
  }
}

/* Synthesize physically valid dual-buffer (onBlack, onWhite) bytes from
 * (color, alpha): S = round(C * A / 255), T = S + (255 - A). */
static void
FillDualBufferPair(PRUint8 *aOnBlack, PRUint8 *aOnWhite, int aLen, int aMode)
{
  int i;
  for (i = 0; i < aLen; i++) {
    unsigned int alpha;
    unsigned int color;
    unsigned int s;
    unsigned int t;
    if (aMode == 0) {
      /* All fully transparent: S=0, T=255 (tests transparent fast-skip) */
      alpha = 0;
      color = 0;
    } else if (aMode == 1) {
      /* All fully opaque: S==T (tests opaque fast-path) */
      alpha = 255;
      color = NextByte();
    } else if (aMode == 2) {
      /* Mixed transparent/opaque/semi-transparent on 4-byte boundaries */
      int group = (i / 4) % 4;
      if (group == 0) {
        alpha = 0;
      } else if (group == 1) {
        alpha = 255;
      } else {
        alpha = kAlphaEdges[(i + group) % kNumAlphas];
      }
      color = NextByte();
    } else {
      alpha = NextByte();
      color = NextByte();
    }
    s = (color * alpha) / 255u;
    t = s + (255u - alpha);
    aOnBlack[i] = (PRUint8)s;
    aOnWhite[i] = (PRUint8)t;
  }
}

static KernelStats
TestBlendDualImage(void)
{
  KernelStats st = { "RZ_BlendDualImage_MMX", 0, 0, 0, 0 };
  const int kLines = 4;
  const int kPad = 16;
  const int kBufSize = 2048;
  PRUint8 onBlackRaw[kBufSize];
  PRUint8 onWhiteRaw[kBufSize];
  PRUint8 dstRefRaw[kBufSize];
  PRUint8 dstMmxRaw[kBufSize];
  int wi;
  int ai;
  int oi;
  int mode;

  for (wi = 0; wi < kNumWidths; wi++) {
    int widthBytes = kEdgeWidths[wi];
    int sSpan = widthBytes + 9;
    int dSpan = widthBytes + 11;
    for (ai = 0; ai < kNumAligns; ai++) {
      int sOff = kAlignOffsets[ai];
      int dOff = kAlignOffsets[(ai + 5) % kNumAligns];
      for (oi = 0; oi < kNumOpacities; oi++) {
        PRUint32 op = kOpacities256[oi];
        for (mode = 0; mode < 4; mode++) {
          int totalRef = kPad + dOff + kLines * dSpan + kPad;
          int idx;

          memset(onBlackRaw, kCanary, sizeof(onBlackRaw));
          memset(onWhiteRaw, kCanary, sizeof(onWhiteRaw));
          memset(dstRefRaw, kCanary, sizeof(dstRefRaw));
          FillDualBufferPair(onBlackRaw + kPad + sOff,
                             onWhiteRaw + kPad + sOff,
                             kLines * sSpan, mode);
          FillPattern(dstRefRaw + kPad + dOff, kLines * dSpan);
          memcpy(dstMmxRaw, dstRefRaw, sizeof(dstRefRaw));

          ScalarBlendDualImage(op, kLines, widthBytes,
                               onBlackRaw + kPad + sOff,
                               dstRefRaw + kPad + dOff,
                               onWhiteRaw + kPad + sOff,
                               sSpan, dSpan);
          RZ_BlendDualImage_MMX(op, kLines, widthBytes,
                                onBlackRaw + kPad + sOff,
                                dstMmxRaw + kPad + dOff,
                                onWhiteRaw + kPad + sOff,
                                sSpan, dSpan);

          st.casesRun++;
          for (idx = 0; idx < totalRef; idx++) {
            int d = AbsDiff(dstRefRaw[idx], dstMmxRaw[idx]);
            if (d > st.maxAbsDiff) {
              st.maxAbsDiff = d;
            }
            if (d > st.allowedDiff) {
              if (st.failures < 5) {
                printf("FAIL DualBlend w=%d sOff=%d dOff=%d op=%u mode=%d byte=%d ref=%u mmx=%u\n",
                       widthBytes, sOff, dOff, (unsigned int)op, mode, idx,
                       (unsigned int)dstRefRaw[idx], (unsigned int)dstMmxRaw[idx]);
              }
              st.failures++;
              break;
            }
          }
        }
      }
    }
  }

  return st;
}

/* =========================================================================
 * 3. nsImageWin::DrawComposited24 scalar reference vs RZ_DrawComposited24_MMX
 * ========================================================================= */
static void
ScalarDrawComposited24(unsigned char *aBits,
                       PRInt32 aTargetRowBytes,
                       const PRUint8 *aImageRGB,
                       PRUint32 aStrideRGB,
                       const PRUint8 *aImageAlpha,
                       PRUint32 aStrideAlpha,
                       int aWidth,
                       int aHeight)
{
  int y;
  int x;
  for (y = 0; y < aHeight; y++) {
    unsigned char *targetRow = aBits + y * aTargetRowBytes;
    const PRUint8 *imageRow = aImageRGB + y * aStrideRGB;
    const PRUint8 *alphaRow = aImageAlpha + y * aStrideAlpha;
    for (x = 0; x < aWidth; x++, targetRow += 3, imageRow += 3, alphaRow++) {
      unsigned int alpha = *alphaRow;
      unsigned int inv;
      unsigned int tmp0;
      unsigned int tmp1;
      unsigned int tmp2;
      if (alpha == 0) {
        continue;
      }
      if (alpha == 255) {
        targetRow[0] = imageRow[0];
        targetRow[1] = imageRow[1];
        targetRow[2] = imageRow[2];
        continue;
      }
      inv = 255u - alpha;
      tmp0 = targetRow[0] * inv + imageRow[0] * alpha;
      tmp1 = targetRow[1] * inv + imageRow[1] * alpha;
      tmp2 = targetRow[2] * inv + imageRow[2] * alpha;
      targetRow[0] = (unsigned char)(((tmp0 << 8) + tmp0 + 255u) >> 16);
      targetRow[1] = (unsigned char)(((tmp1 << 8) + tmp1 + 255u) >> 16);
      targetRow[2] = (unsigned char)(((tmp2 << 8) + tmp2 + 255u) >> 16);
    }
  }
}

static KernelStats
TestDrawComposited24(void)
{
  KernelStats st = { "RZ_DrawComposited24_MMX", 0, 0, 0, 0 };
  const int kHeight = 4;
  const int kPad = 16;
  const int kBufSize = 4096;
  PRUint8 rgbRaw[kBufSize];
  PRUint8 alphaRaw[kBufSize];
  PRUint8 dstRefRaw[kBufSize];
  PRUint8 dstMmxRaw[kBufSize];
  int wi;
  int ai;
  int ei;

  for (wi = 0; wi < kNumWidths; wi++) {
    int width = kEdgeWidths[wi];
    PRInt32 dstStride = ((width * 3) + 3) & ~3;
    PRUint32 rgbStride = (PRUint32)(width * 3 + 5);
    PRUint32 alphaStride = (PRUint32)(width + 7);
    if (dstStride == 0) {
      dstStride = 4;
    }

    for (ai = 0; ai < kNumAligns; ai++) {
      int dOff = kAlignOffsets[ai];
      int rOff = kAlignOffsets[(ai + 1) % kNumAligns];
      int aOff = kAlignOffsets[(ai + 2) % kNumAligns];

      /* Test both uniform edge-alpha rows and mixed random-alpha rows */
      for (ei = 0; ei <= kNumAlphas; ei++) {
        int totalDst = kPad + dOff + kHeight * dstStride + kPad;
        int idx;

        memset(rgbRaw, kCanary, sizeof(rgbRaw));
        memset(alphaRaw, kCanary, sizeof(alphaRaw));
        memset(dstRefRaw, kCanary, sizeof(dstRefRaw));

        FillPattern(rgbRaw + kPad + rOff, (PRInt32)(kHeight * rgbStride));
        FillPattern(dstRefRaw + kPad + dOff, kHeight * dstStride);
        if (ei < kNumAlphas) {
          memset(alphaRaw + kPad + aOff, (int)kAlphaEdges[ei], (size_t)(kHeight * alphaStride));
        } else {
          FillPattern(alphaRaw + kPad + aOff, (PRInt32)(kHeight * alphaStride));
        }
        memcpy(dstMmxRaw, dstRefRaw, sizeof(dstRefRaw));

        ScalarDrawComposited24(dstRefRaw + kPad + dOff, dstStride,
                               rgbRaw + kPad + rOff, rgbStride,
                               alphaRaw + kPad + aOff, alphaStride,
                               width, kHeight);
        RZ_DrawComposited24_MMX(dstMmxRaw + kPad + dOff, dstStride,
                                rgbRaw + kPad + rOff, rgbStride,
                                alphaRaw + kPad + aOff, alphaStride,
                                width, kHeight);

        st.casesRun++;
        for (idx = 0; idx < totalDst; idx++) {
          int d = AbsDiff(dstRefRaw[idx], dstMmxRaw[idx]);
          if (d > st.maxAbsDiff) {
            st.maxAbsDiff = d;
          }
          if (d > st.allowedDiff) {
            if (st.failures < 5) {
              printf("FAIL DrawComposited24 w=%d dOff=%d ei=%d byte=%d ref=%u mmx=%u\n",
                     width, dOff, ei, idx,
                     (unsigned int)dstRefRaw[idx], (unsigned int)dstMmxRaw[idx]);
            }
            st.failures++;
            break;
          }
        }
      }
    }
  }

  /* Sweep ALL 256 alpha values across boundary (bg, fg) pairs */
  {
    PRUint8 fgRow[49 * 3];
    PRUint8 bgRef[49 * 3];
    PRUint8 bgMmx[49 * 3];
    PRUint8 aRow[49];
    int a;
    int bi;
    int fi;
    for (a = 0; a <= 255; a++) {
      int p = 0;
      for (bi = 0; bi < kNumAlphas; bi++) {
        for (fi = 0; fi < kNumAlphas; fi++) {
          bgRef[p * 3 + 0] = (PRUint8)kAlphaEdges[bi];
          bgRef[p * 3 + 1] = (PRUint8)(255u - kAlphaEdges[bi]);
          bgRef[p * 3 + 2] = (PRUint8)((kAlphaEdges[bi] + fi) & 0xFF);
          fgRow[p * 3 + 0] = (PRUint8)kAlphaEdges[fi];
          fgRow[p * 3 + 1] = (PRUint8)(255u - kAlphaEdges[fi]);
          fgRow[p * 3 + 2] = (PRUint8)((kAlphaEdges[fi] ^ 0x55u) & 0xFF);
          aRow[p] = (PRUint8)a;
          p++;
        }
      }
      memcpy(bgMmx, bgRef, sizeof(bgRef));
      ScalarDrawComposited24(bgRef, p * 3, fgRow, (PRUint32)(p * 3), aRow, (PRUint32)p, p, 1);
      RZ_DrawComposited24_MMX(bgMmx, p * 3, fgRow, (PRUint32)(p * 3), aRow, (PRUint32)p, p, 1);
      st.casesRun++;
      for (bi = 0; bi < p * 3; bi++) {
        int d = AbsDiff(bgRef[bi], bgMmx[bi]);
        if (d > st.maxAbsDiff) {
          st.maxAbsDiff = d;
        }
        if (d > st.allowedDiff) {
          st.failures++;
          break;
        }
      }
    }
  }

  return st;
}

/* =========================================================================
 * 4. libpng row filter scalar reference vs rz_png_read_filter_row_mmx
 * ========================================================================= */
static void
ScalarPngFilterRow(PRUint8 *aRow,
                   const PRUint8 *aPrevRow,
                   unsigned long aRowBytes,
                   unsigned long aBpp,
                   int aFilter)
{
  unsigned long i;
  if (aRowBytes == 0) {
    return;
  }
  switch (aFilter) {
    case RZ_PNG_FILTER_UP:
      for (i = 0; i < aRowBytes; i++) {
        aRow[i] = (PRUint8)((aRow[i] + aPrevRow[i]) & 0xFFu);
      }
      break;

    case RZ_PNG_FILTER_SUB:
      for (i = aBpp; i < aRowBytes; i++) {
        aRow[i] = (PRUint8)((aRow[i] + aRow[i - aBpp]) & 0xFFu);
      }
      break;

    case RZ_PNG_FILTER_AVG:
      for (i = 0; i < aBpp && i < aRowBytes; i++) {
        aRow[i] = (PRUint8)((aRow[i] + (aPrevRow[i] >> 1)) & 0xFFu);
      }
      for (i = aBpp; i < aRowBytes; i++) {
        aRow[i] = (PRUint8)((aRow[i] + (((int)aPrevRow[i] + (int)aRow[i - aBpp]) >> 1)) & 0xFFu);
      }
      break;

    case RZ_PNG_FILTER_PAETH:
      for (i = 0; i < aBpp && i < aRowBytes; i++) {
        aRow[i] = (PRUint8)((aRow[i] + aPrevRow[i]) & 0xFFu);
      }
      for (i = aBpp; i < aRowBytes; i++) {
        int a = aRow[i - aBpp];
        int b = aPrevRow[i];
        int c = aPrevRow[i - aBpp];
        int p = b - c;
        int pc = a - c;
        int pa = p < 0 ? -p : p;
        int pb = pc < 0 ? -pc : pc;
        int pcc = (p + pc) < 0 ? -(p + pc) : (p + pc);
        int pred = (pa <= pb && pa <= pcc) ? a : (pb <= pcc) ? b : c;
        aRow[i] = (PRUint8)((aRow[i] + pred) & 0xFFu);
      }
      break;

    default:
      break;
  }
}

static KernelStats
TestPngFilter(int aFilter, const char *aName)
{
  KernelStats st = { aName, 0, 0, 0, 0 };
  const int kPad = 16;
  const int kBufSize = 1024;
  PRUint8 prevRaw[kBufSize];
  PRUint8 refRaw[kBufSize];
  PRUint8 mmxRaw[kBufSize];
  int wi;
  int ai;
  int pat;

  rz_test_force_png_mmx(1);

  /* Test both raw byte widths (including non-multiples of 4) and 4-bpp pixel widths */
  for (wi = 0; wi < kNumWidths * 2; wi++) {
    unsigned long rowBytes = (wi < kNumWidths)
                               ? (unsigned long)kEdgeWidths[wi]
                               : (unsigned long)(kEdgeWidths[wi - kNumWidths] * 4);
    unsigned long bpp = 4;
    for (ai = 0; ai < kNumAligns; ai++) {
      int rOff = kAlignOffsets[ai];
      int pOff = kAlignOffsets[(ai + 3) % kNumAligns];
      for (pat = 0; pat < 3; pat++) {
        int totalBuf = kPad + rOff + (int)rowBytes + kPad;
        int handled;
        int expectHandled;
        int idx;

        memset(prevRaw, kCanary, sizeof(prevRaw));
        memset(refRaw, kCanary, sizeof(refRaw));
        if (pat == 0) {
          FillPattern(prevRaw + kPad + pOff, (PRInt32)rowBytes);
          FillPattern(refRaw + kPad + rOff, (PRInt32)rowBytes);
        } else if (pat == 1) {
          /* Extreme 0x00 / 0xFF alternating values (Paeth tie + wrap stress) */
          unsigned long k;
          for (k = 0; k < rowBytes; k++) {
            prevRaw[kPad + pOff + k] = (k & 1u) ? 0xFFu : 0x00u;
            refRaw[kPad + rOff + k] = (k & 2u) ? 0xFFu : 0x01u;
          }
        } else if (rowBytes > 0) {
          /* Constant ties: a == b == c == 128 */
          size_t n = (size_t)rowBytes;
          memset(prevRaw + kPad + pOff, 0x80, n);
          memset(refRaw + kPad + rOff, 0x7F, n);
        }
        memcpy(mmxRaw, refRaw, sizeof(refRaw));

        handled = rz_png_read_filter_row_mmx(mmxRaw + kPad + rOff,
                                             prevRaw + kPad + pOff,
                                             rowBytes, bpp, aFilter);

        expectHandled = (aFilter == RZ_PNG_FILTER_UP) ? 1 : (rowBytes >= 8 ? 1 : 0);
        st.casesRun++;

        if (handled != expectHandled) {
          if (st.failures < 5) {
            printf("FAIL %s rowBytes=%lu bpp=%lu handled=%d expected=%d\n",
                   aName, rowBytes, bpp, handled, expectHandled);
          }
          st.failures++;
          continue;
        }

        if (handled) {
          ScalarPngFilterRow(refRaw + kPad + rOff,
                             prevRaw + kPad + pOff,
                             rowBytes, bpp, aFilter);
        }
        /* When unhandled (0), mmxRaw must equal untouched refRaw */
        for (idx = 0; idx < totalBuf; idx++) {
          int d = AbsDiff(refRaw[idx], mmxRaw[idx]);
          if (d > st.maxAbsDiff) {
            st.maxAbsDiff = d;
          }
          if (d > st.allowedDiff) {
            if (st.failures < 5) {
              printf("FAIL %s rowBytes=%lu rOff=%d pOff=%d pat=%d byte=%d ref=%u mmx=%u\n",
                     aName, rowBytes, rOff, pOff, pat, idx,
                     (unsigned int)refRaw[idx], (unsigned int)mmxRaw[idx]);
            }
            st.failures++;
            break;
          }
        }
      }
    }
  }

  /* Verify bpp=1,2,3 cleanly return 0 for SUB/AVG/PAETH without mutating row */
  if (aFilter != RZ_PNG_FILTER_UP) {
    unsigned long bpp;
    for (bpp = 1; bpp <= 3; bpp++) {
      int handled;
      FillPattern(prevRaw, 64);
      FillPattern(refRaw, 64);
      memcpy(mmxRaw, refRaw, 64);
      handled = rz_png_read_filter_row_mmx(mmxRaw, prevRaw, 64, bpp, aFilter);
      st.casesRun++;
      if (handled != 0 || memcmp(refRaw, mmxRaw, 64) != 0) {
        st.failures++;
      }
    }
  }

  return st;
}

/* =========================================================================
 * 5. libjpeg YCbCr->RGB scalar (IJG jdcolor.c 16-bit fixed-point) vs
 *    rz_jpeg_ycc_rgb_convert_mmx (14-bit pmulhw MMX + rounded scalar tail)
 * ========================================================================= */
static void
ScalarJpegYccToRgb(const PRUint8 *aY,
                   const PRUint8 *aCb,
                   const PRUint8 *aCr,
                   PRUint8 *aOutRGB,
                   unsigned int aNumCols)
{
  /* Exact IJG jdcolor.c constants (SCALEBITS = 16, ONE_HALF = 32768) */
  unsigned int col;
  for (col = 0; col < aNumCols; col++) {
    int y = (int)aY[col];
    int cb = (int)aCb[col] - 128;
    int cr = (int)aCr[col] - 128;
    int r = y + ((91881 * cr + 32768) >> 16);
    int g = y + ((-22554 * cb - 46802 * cr + 32768) >> 16);
    int b = y + ((116130 * cb + 32768) >> 16);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    aOutRGB[0] = (PRUint8)r;
    aOutRGB[1] = (PRUint8)g;
    aOutRGB[2] = (PRUint8)b;
    aOutRGB += 3;
  }
}

static KernelStats
TestJpegYccToRgb(void)
{
  /* Documented tolerance:
   *   R, B channels: <= 1 LSB (pmulhw truncates toward -inf vs +0.5 rounding)
   *   G channel:     <= 2 LSB (sum of two separate pmulhw truncations) */
  KernelStats st = { "rz_jpeg_ycc_rgb_convert_mmx", 0, 0, 0, 2 };
  const int kPad = 16;
  const int kBufSize = 1024;
  PRUint8 yRaw[kBufSize];
  PRUint8 cbRaw[kBufSize];
  PRUint8 crRaw[kBufSize];
  PRUint8 outRefRaw[kBufSize];
  PRUint8 outMmxRaw[kBufSize];
  int maxDiffRB = 0;
  int maxDiffG = 0;
  int wi;
  int ai;

  for (wi = 0; wi < kNumWidths; wi++) {
    unsigned int cols = (unsigned int)kEdgeWidths[wi];
    for (ai = 0; ai < kNumAligns; ai++) {
      int yOff = kAlignOffsets[ai];
      int cbOff = kAlignOffsets[(ai + 1) % kNumAligns];
      int crOff = kAlignOffsets[(ai + 2) % kNumAligns];
      int oOff = kAlignOffsets[(ai + 3) % kNumAligns];
      int totalOut = kPad + oOff + (int)(cols * 3) + kPad;
      int idx;

      memset(yRaw, kCanary, sizeof(yRaw));
      memset(cbRaw, kCanary, sizeof(cbRaw));
      memset(crRaw, kCanary, sizeof(crRaw));
      memset(outRefRaw, kCanary, sizeof(outRefRaw));

      FillPattern(yRaw + kPad + yOff, (PRInt32)cols);
      FillPattern(cbRaw + kPad + cbOff, (PRInt32)cols);
      FillPattern(crRaw + kPad + crOff, (PRInt32)cols);
      memcpy(outMmxRaw, outRefRaw, sizeof(outRefRaw));

      ScalarJpegYccToRgb(yRaw + kPad + yOff,
                         cbRaw + kPad + cbOff,
                         crRaw + kPad + crOff,
                         outRefRaw + kPad + oOff,
                         cols);
      rz_jpeg_ycc_rgb_convert_mmx(yRaw + kPad + yOff,
                                  cbRaw + kPad + cbOff,
                                  crRaw + kPad + crOff,
                                  outMmxRaw + kPad + oOff,
                                  cols);

      st.casesRun++;
      for (idx = 0; idx < totalOut; idx++) {
        int inGuard = (idx < kPad + oOff) || (idx >= kPad + oOff + (int)(cols * 3));
        int d = AbsDiff(outRefRaw[idx], outMmxRaw[idx]);
        if (inGuard) {
          if (d != 0) {
            printf("FAIL JPEG guard overwrite cols=%u idx=%d\n", cols, idx);
            st.failures++;
            break;
          }
          continue;
        }
        int chan = (idx - (kPad + oOff)) % 3;
        int chanTol = (chan == 1) ? 2 : 1;
        if (chan == 1) {
          if (d > maxDiffG) maxDiffG = d;
        } else {
          if (d > maxDiffRB) maxDiffRB = d;
        }
        if (d > st.maxAbsDiff) {
          st.maxAbsDiff = d;
        }
        if (d > chanTol) {
          if (st.failures < 5) {
            printf("FAIL JPEG YCC->RGB cols=%u chan=%d ref=%u mmx=%u (diff=%d > %d)\n",
                   cols, chan, (unsigned int)outRefRaw[idx], (unsigned int)outMmxRaw[idx],
                   d, chanTol);
          }
          st.failures++;
          break;
        }
      }
    }
  }

  /* Sweep full 256x256 (Cb, Cr) grid at Y=128 (and saturation extremes Y=0, Y=255) */
  {
    static const PRUint8 kYLevels[3] = { 0, 128, 255 };
    PRUint8 yLine[256];
    PRUint8 cbLine[256];
    PRUint8 crLine[256];
    PRUint8 refRGB[256 * 3];
    PRUint8 mmxRGB[256 * 3];
    int yi;
    int cb;
    int cr;
    for (yi = 0; yi < 3; yi++) {
      memset(yLine, kYLevels[yi], sizeof(yLine));
      for (cb = 0; cb < 256; cb++) {
        memset(cbLine, cb, sizeof(cbLine));
        for (cr = 0; cr < 256; cr++) {
          crLine[cr] = (PRUint8)cr;
        }
        ScalarJpegYccToRgb(yLine, cbLine, crLine, refRGB, 256);
        rz_jpeg_ycc_rgb_convert_mmx(yLine, cbLine, crLine, mmxRGB, 256);
        st.casesRun++;
        for (cr = 0; cr < 256 * 3; cr++) {
          int chan = cr % 3;
          int chanTol = (chan == 1) ? 2 : 1;
          int d = AbsDiff(refRGB[cr], mmxRGB[cr]);
          if (chan == 1) {
            if (d > maxDiffG) maxDiffG = d;
          } else {
            if (d > maxDiffRB) maxDiffRB = d;
          }
          if (d > st.maxAbsDiff) {
            st.maxAbsDiff = d;
          }
          if (d > chanTol) {
            if (st.failures < 5) {
              printf("FAIL JPEG grid Y=%u Cb=%d Cr=%d chan=%d ref=%u mmx=%u\n",
                     (unsigned int)kYLevels[yi], cb, cr / 3, chan,
                     (unsigned int)refRGB[cr], (unsigned int)mmxRGB[cr]);
            }
            st.failures++;
            break;
          }
        }
      }
    }
  }

  printf("    [detail] JPEG YCbCr->RGB max delta: R/B=%d (tol=1), G=%d (tol=2)\n",
         maxDiffRB, maxDiffG);
  return st;
}

int
main(void)
{
  KernelStats results[8];
  int totalFailures = 0;
  int totalCases = 0;
  int i;

  printf("RetroZilla Scalar-vs-MMX Parity Harness (C++98)\n");
  printf("================================================================\n");

  results[0] = TestBlendSingleImage();
  results[1] = TestBlendDualImage();
  results[2] = TestDrawComposited24();
  results[3] = TestPngFilter(RZ_PNG_FILTER_UP,    "rz_png_read_filter_row_mmx(UP)");
  results[4] = TestPngFilter(RZ_PNG_FILTER_SUB,   "rz_png_read_filter_row_mmx(SUB)");
  results[5] = TestPngFilter(RZ_PNG_FILTER_AVG,   "rz_png_read_filter_row_mmx(AVG)");
  results[6] = TestPngFilter(RZ_PNG_FILTER_PAETH, "rz_png_read_filter_row_mmx(PAETH)");
  results[7] = TestJpegYccToRgb();

  printf("----------------------------------------------------------------\n");
  for (i = 0; i < 8; i++) {
    PrintStats(results[i]);
    totalFailures += results[i].failures;
    totalCases += results[i].casesRun;
  }
  printf("================================================================\n");
  printf("TOTAL: %d test cases, %d failures -> %s\n",
         totalCases, totalFailures, totalFailures == 0 ? "ALL PASS" : "FAILED");

  return totalFailures == 0 ? 0 : 1;
}
