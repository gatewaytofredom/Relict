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
 * The Original Code is the RetroZilla WebP decoder.
 *
 * The Initial Developer of the Original Code is
 * the RetroZilla project.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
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

/* WebP RIFF container parsing and top-level decode dispatch.
 * Supports: plain "VP8 " (lossy), plain "VP8L" (lossless), and extended
 * "VP8X" files with an optional "ALPH" chunk (lossy + alpha). Animated
 * WebP (ANIM/ANMF) is out of scope: we decode the first frame's data
 * chunk only when it is a still image. */

#include "rz_webp_internal.h"

#define RZ_FOURCC(a, b, c, d) \
  ((rz_u32)(a) | ((rz_u32)(b) << 8) | ((rz_u32)(c) << 16) | ((rz_u32)(d) << 24))

#define RZ_TAG_RIFF RZ_FOURCC('R', 'I', 'F', 'F')
#define RZ_TAG_WEBP RZ_FOURCC('W', 'E', 'B', 'P')
#define RZ_TAG_VP8  RZ_FOURCC('V', 'P', '8', ' ')
#define RZ_TAG_VP8L RZ_FOURCC('V', 'P', '8', 'L')
#define RZ_TAG_VP8X RZ_FOURCC('V', 'P', '8', 'X')
#define RZ_TAG_ALPH RZ_FOURCC('A', 'L', 'P', 'H')

#define RZ_VP8X_FLAG_ALPHA 0x10

static rz_u32 RzLoadLE32(const rz_u8* p) {
  return (rz_u32)p[0] | ((rz_u32)p[1] << 8) |
         ((rz_u32)p[2] << 16) | ((rz_u32)p[3] << 24);
}

static rz_u32 RzLoadLE24(const rz_u8* p) {
  return (rz_u32)p[0] | ((rz_u32)p[1] << 8) | ((rz_u32)p[2] << 16);
}

static int RzMemEq(const rz_u8* a, const char* b, rz_u32 n) {
  rz_u32 i;
  for (i = 0; i < n; ++i) if (a[i] != (rz_u8)b[i]) return 0;
  return 1;
}

/* ------------------------------------------------------------------ */
/* Alpha channel (ALPH chunk)                                          */

static int RzGradientPredictor(int a, int b, int c) {
  /* a = left, b = top, c = top-left */
  int p = a + b - c;
  int pa = p - a;
  int pb = p - b;
  int pc = p - c;
  if (pa < 0) pa = -pa;
  if (pb < 0) pb = -pb;
  if (pc < 0) pc = -pc;
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

static void RzUnfilterAlpha(rz_u8* data, int width, int height, int filter) {
  int x, y;
  if (filter == 0) return;  /* none */
  for (y = 0; y < height; ++y) {
    rz_u8* row = data + (size_t)y * width;
    const rz_u8* prev = (y > 0) ? row - width : NULL;
    if (filter == 1) {  /* horizontal */
      rz_u8 pred = (prev == NULL) ? 0 : prev[0];
      for (x = 0; x < width; ++x) {
        row[x] = (rz_u8)(pred + row[x]);
        pred = row[x];
      }
    } else if (filter == 2) {  /* vertical */
      if (prev == NULL) {
        rz_u8 pred = 0;
        for (x = 0; x < width; ++x) {
          row[x] = (rz_u8)(pred + row[x]);
          pred = row[x];
        }
      } else {
        for (x = 0; x < width; ++x) row[x] = (rz_u8)(prev[x] + row[x]);
      }
    } else {  /* gradient */
      if (prev == NULL) {
        rz_u8 pred = 0;
        for (x = 0; x < width; ++x) {
          row[x] = (rz_u8)(pred + row[x]);
          pred = row[x];
        }
      } else {
        int top = prev[0], top_left = top, left = top;
        for (x = 0; x < width; ++x) {
          top = prev[x];
          left = (int)row[x] + RzGradientPredictor(left, top, top_left);
          left &= 0xff;
          top_left = top;
          row[x] = (rz_u8)left;
        }
      }
    }
  }
}

/* Decodes an ALPH chunk payload into a malloc'd alpha plane of w*h bytes.
 * Returns NULL on any error. */
static rz_u8* RzDecodeAlpha(const rz_u8* data, rz_u32 size, int w, int h) {
  rz_u8* alpha;
  int method, filter, pre;
  if (data == NULL || size < 1) return NULL;
  method = data[0] & 3;
  filter = (data[0] >> 2) & 3;
  pre = (data[0] >> 4) & 3;
  if ((data[0] >> 6) != 0) return NULL;         /* reserved bits */
  if (method > 1 || filter > 3 || pre > 1) return NULL;
  if (pre != 0) return NULL;  /* level pre-processing unsupported: fail cleanly */

  if (w <= 0 || h <= 0 ||
      w > RZ_WEBP_MAX_DIMENSION || h > RZ_WEBP_MAX_DIMENSION ||
      (rz_u32)w > (rz_u32)RZ_WEBP_MAX_PIXELS / (rz_u32)h) {
    return NULL;
  }
  {
    size_t alpha_bytes = (size_t)(rz_u32)w * (size_t)(rz_u32)h;
    alpha = (rz_u8*)calloc(alpha_bytes, 1);
  }
  if (alpha == NULL) return NULL;

  if (method == 0) {  /* uncompressed */
    if (size - 1 < (rz_u32)w * h) {
      free(alpha);
      return NULL;
    }
    memcpy(alpha, data + 1, (size_t)w * h);
  } else {  /* VP8L-compressed; the alpha value is the green byte */
    rz_u32* argb;
    int i;
    argb = RzVP8LDecodeAlpha(data + 1, size - 1, w, h);
    if (argb == NULL) {
      free(argb);
      free(alpha);
      return NULL;
    }
    for (i = 0; i < w * h; ++i) alpha[i] = (rz_u8)((argb[i] >> 8) & 0xff);
    free(argb);
  }
  RzUnfilterAlpha(alpha, w, h, filter);
  return alpha;
}

/* ------------------------------------------------------------------ */
/* Container                                                           */

typedef struct {
  const rz_u8* vp8;   rz_u32 vp8_size;
  const rz_u8* vp8l;  rz_u32 vp8l_size;
  const rz_u8* alph;  rz_u32 alph_size;
  int has_vp8x;
  int vp8x_alpha;
  int canvas_w, canvas_h;
} RzWebPChunks;

/* Walks the RIFF chunks. Returns 1 on structurally valid container. */
static int RzParseChunks(const rz_u8* data, rz_u32 size, RzWebPChunks* chunks) {
  rz_u32 pos;
  memset(chunks, 0, sizeof(*chunks));
  if (size < 12) return 0;
  if (!RzMemEq(data, "RIFF", 4) || !RzMemEq(data + 8, "WEBP", 4)) return 0;
  pos = 12;
  while (pos + 8 <= size) {
    rz_u32 tag = RzLoadLE32(data + pos);
    rz_u32 csize = RzLoadLE32(data + pos + 4);
    const rz_u8* payload = data + pos + 8;
    rz_u32 avail = size - pos - 8;
    if (csize > avail) {
      /* Truncated chunk: clamp to what is actually present; decoders
       * will fail cleanly if the payload is incomplete. */
      csize = avail;
    }
    switch (tag) {
      case RZ_TAG_VP8:
        chunks->vp8 = payload;
        chunks->vp8_size = csize;
        break;
      case RZ_TAG_VP8L:
        chunks->vp8l = payload;
        chunks->vp8l_size = csize;
        break;
      case RZ_TAG_ALPH:
        chunks->alph = payload;
        chunks->alph_size = csize;
        break;
      case RZ_TAG_VP8X:
        if (csize >= 10) {
          chunks->has_vp8x = 1;
          chunks->vp8x_alpha = (payload[0] & RZ_VP8X_FLAG_ALPHA) ? 1 : 0;
          chunks->canvas_w = (int)RzLoadLE24(payload + 4) + 1;
          chunks->canvas_h = (int)RzLoadLE24(payload + 7) + 1;
        }
        break;
      default:
        break;  /* ignore ICCP/ANIM/EXIF/XMP/unknown */
    }
    pos += 8 + csize + (csize & 1);  /* chunks are padded to even sizes */
  }
  return 1;
}

int RzWebPGetInfo(const rz_u8* data, rz_u32 size,
                  int* width, int* height, int* has_alpha) {
  RzWebPChunks chunks;
  int w = 0, h = 0, alpha = 0;
  if (data == NULL || size < 12) return 0;
  if (!RzMemEq(data, "RIFF", 4) || !RzMemEq(data + 8, "WEBP", 4)) return 0;
  if (!RzParseChunks(data, size, &chunks)) return 0;
  if (chunks.has_vp8x) {
    w = chunks.canvas_w;
    h = chunks.canvas_h;
    alpha = chunks.vp8x_alpha;
  } else if (chunks.vp8l != NULL && chunks.vp8l_size >= 5) {
    RzLBitReader br;
    RzLBitReaderInit(&br, chunks.vp8l, chunks.vp8l_size);
    if (RzLReadBits(&br, 8) != 0x2f) return 0;
    w = (int)RzLReadBits(&br, 14) + 1;
    h = (int)RzLReadBits(&br, 14) + 1;
    alpha = (int)RzLReadBits(&br, 1);
    if (RzLReadBits(&br, 3) != 0) return 0;
  } else if (chunks.vp8 != NULL && chunks.vp8_size >= 10) {
    const rz_u8* p = chunks.vp8;
    rz_u32 bits = (rz_u32)p[0] | ((rz_u32)p[1] << 8) | ((rz_u32)p[2] << 16);
    if ((bits & 1) == 0 && RzMemEq(p + 3, "\x9d\x01\x2a", 3)) {
      w = ((rz_u32)p[6] | ((rz_u32)p[7] << 8)) & 0x3fff;
      h = ((rz_u32)p[8] | ((rz_u32)p[9] << 8)) & 0x3fff;
    }
  }
  if (w <= 0 || h <= 0) return 0;
  if (width != NULL) *width = w;
  if (height != NULL) *height = h;
  if (has_alpha != NULL) *has_alpha = alpha;
  return 1;
}

rz_u32* RzWebPDecode(const rz_u8* data, rz_u32 size,
                     int* width, int* height, int* has_alpha) {
  RzWebPChunks chunks;
  rz_u32* argb = NULL;
  int w = 0, h = 0, alpha = 0;

  if (data == NULL || size < 12) return NULL;
  if (!RzMemEq(data, "RIFF", 4) || !RzMemEq(data + 8, "WEBP", 4)) return NULL;
  if (!RzParseChunks(data, size, &chunks)) return NULL;

  if (chunks.vp8l != NULL) {
    /* Lossless (alpha carried inside the VP8L stream). */
    argb = RzVP8LDecode(chunks.vp8l, chunks.vp8l_size, &w, &h);
    if (argb == NULL) return NULL;
    alpha = 0;
    {
      /* Detect alpha by scanning (cheap and exact for our purposes). */
      int i, n = w * h;
      for (i = 0; i < n; ++i) {
        if ((argb[i] >> 24) != 0xff) { alpha = 1; break; }
      }
    }
  } else if (chunks.vp8 != NULL) {
    /* Lossy. */
    argb = RzVP8Decode(chunks.vp8, chunks.vp8_size, &w, &h);
    if (argb == NULL) return NULL;
    alpha = chunks.vp8x_alpha;
    if (alpha && chunks.alph != NULL) {
      rz_u8* plane = RzDecodeAlpha(chunks.alph, chunks.alph_size, w, h);
      if (plane == NULL) {
        free(argb);
        return NULL;
      }
      {
        int i, n = w * h;
        for (i = 0; i < n; ++i) {
          argb[i] = (argb[i] & 0x00ffffffu) | ((rz_u32)plane[i] << 24);
        }
      }
      free(plane);
    } else {
      int i, n = w * h;
      for (i = 0; i < n; ++i) argb[i] |= 0xff000000u;
    }
  } else {
    return NULL;  /* no image data chunk */
  }

  if (w > RZ_WEBP_MAX_DIMENSION || h > RZ_WEBP_MAX_DIMENSION ||
      (rz_u32)w * (rz_u32)h > RZ_WEBP_MAX_PIXELS) {
    free(argb);
    return NULL;
  }
  if (width != NULL) *width = w;
  if (height != NULL) *height = h;
  if (has_alpha != NULL) *has_alpha = alpha;
  return argb;
}
