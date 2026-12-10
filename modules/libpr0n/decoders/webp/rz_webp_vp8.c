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

/* VP8 (lossy WebP) decoder: keyframes only, strict C89, zero SIMD.
 * Implements RFC 6386 sections 9 (headers), 11 (intra modes), 13 (tokens)
 * and 14/15 (transforms, prediction, in-loop filter). Inter (P) frames
 * are rejected cleanly, which covers all still lossy WebP images. */

#include "rz_webp_internal.h"
#include <stdlib.h>

/* ------------------------------------------------------------------ */
/* Boolean decoder (RFC 6386 annex A)                                  */

typedef struct {
  const rz_u8* buf;
  const rz_u8* buf_end;
  const rz_u8* buf_max;
  rz_u32 value;   /* 32-bit window, LSB = next bit */
  int bits;       /* number of valid bits in value (may be negative) */
  int range;      /* 0..255, stored as range-1 internally like libwebp */
  int eof;
} RzBoolReader;

static int RzLog2Floor(rz_u32 n) {
  int r = 0;
  while (n > 1) { n >>= 1; ++r; }
  return r;
}

static void RzBoolLoadFinal(RzBoolReader* br) {
  if (br->buf < br->buf_end) {
    br->bits += 8;
    br->value = (rz_u32)(*br->buf++) | (br->value << 8);
  } else if (!br->eof) {
    br->value <<= 8;
    br->bits += 8;
    br->eof = 1;
  } else {
    br->bits = 0;  /* avoid undefined shifts */
  }
}

static rz_u32 RzBSwap32(rz_u32 v) {
  return ((v & 0x000000ffu) << 24) | ((v & 0x0000ff00u) << 8) |
         ((v & 0x00ff0000u) >> 8) | ((v & 0xff000000u) >> 24);
}

static void RzBoolLoad(RzBoolReader* br) {
  if (br->buf < br->buf_max) {
    rz_u32 w;
    /* read 4 bytes little-endian, byteswap so first stream byte is the
     * most significant of the 24 loaded bits (as libwebp does) */
    w = (rz_u32)br->buf[0] | ((rz_u32)br->buf[1] << 8) |
        ((rz_u32)br->buf[2] << 16) | ((rz_u32)br->buf[3] << 24);
    br->buf += 3;
    br->value = (RzBSwap32(w) >> 8) | (br->value << 24);
    br->bits += 24;
  } else {
    RzBoolLoadFinal(br);
  }
}

static void RzBoolInit(RzBoolReader* br, const rz_u8* start, rz_u32 size) {
  br->range = 255 - 1;
  br->value = 0;
  br->bits = -8;
  br->eof = 0;
  br->buf = start;
  br->buf_end = start + size;
  br->buf_max = (size >= 4) ? start + size - 3 : start;
  RzBoolLoad(br);
}

static int RzBoolGetBit(RzBoolReader* br, int prob) {
  rz_u32 range = (rz_u32)br->range;
  int pos, shift;
  rz_u32 split, value;
  int bit;
  if (br->bits < 0) RzBoolLoad(br);
  pos = br->bits;
  split = (range * (rz_u32)prob) >> 8;
  value = br->value >> pos;
  bit = (value > split);
  if (bit) {
    range -= (rz_u32)split;
    br->value -= (rz_u32)(split + 1) << pos;
  } else {
    range = (rz_u32)split + 1;
  }
  shift = 7 ^ RzLog2Floor(range);
  range <<= shift;
  br->bits -= shift;
  br->range = (int)range - 1;
  return bit;
}

static int RzBoolGetSigned(RzBoolReader* br, int v) {
  int pos, mask;
  rz_u32 split, value;
  if (br->bits < 0) RzBoolLoad(br);
  pos = br->bits;
  split = ((rz_u32)br->range) >> 1;
  value = br->value >> pos;
  mask = (int)((rz_s32)(split - value) >> 31);  /* -1 or 0 */
  br->bits -= 1;
  br->range += mask;
  br->range |= 1;
  br->value -= (rz_u32)((split + 1) & mask) << pos;
  return (v ^ mask) - mask;
}

static rz_u32 RzBoolGetValue(RzBoolReader* br, int num_bits) {
  rz_u32 v = 0;
  while (num_bits-- > 0) {
    v |= (rz_u32)RzBoolGetBit(br, 0x80) << num_bits;
  }
  return v;
}

static int RzBoolGetSignedValue(RzBoolReader* br, int num_bits) {
  int value = (int)RzBoolGetValue(br, num_bits);
  return RzBoolGetBit(br, 0x80) ? -value : value;
}

/* ------------------------------------------------------------------ */
/* Decoder state                                                       */

#define RZ_NUM_SEGMENTS 4
#define RZ_NUM_REF_LF_DELTAS 4
#define RZ_NUM_MODE_LF_DELTAS 4

enum {
  RZ_B_DC_PRED = 0, RZ_B_TM_PRED = 1, RZ_B_VE_PRED = 2, RZ_B_HE_PRED = 3,
  RZ_B_RD_PRED = 4, RZ_B_VR_PRED = 5, RZ_B_LD_PRED = 6, RZ_B_VL_PRED = 7,
  RZ_B_HD_PRED = 8, RZ_B_HU_PRED = 9,
  RZ_DC_PRED = 0, RZ_V_PRED = 2, RZ_H_PRED = 3, RZ_TM_PRED = 1,
  RZ_B_DC_PRED_NOTOP = 4, RZ_B_DC_PRED_NOLEFT = 5, RZ_B_DC_PRED_NOTOPLEFT = 6
};

typedef struct {
  int use_segment;
  int update_map;
  int absolute_delta;
  int quantizer[RZ_NUM_SEGMENTS];
  int filter_strength[RZ_NUM_SEGMENTS];
} RzSegmentHeader;

typedef struct {
  int simple;
  int level;
  int sharpness;
  int use_lf_delta;
  int ref_lf_delta[RZ_NUM_REF_LF_DELTAS];
  int mode_lf_delta[RZ_NUM_MODE_LF_DELTAS];
} RzFilterHeader;

typedef struct {
  rz_u8 probas[3][11];   /* per band (band index via RzWebPBands) and ctx */
} RzBandProbas;

typedef struct {
  RzBandProbas bands[4][8];           /* [type][band] */
  const RzBandProbas* bands_ptr[4][17];
  rz_u8 segments[RZ_NUM_SEGMENTS - 1];
  int use_skip_proba;
  rz_u8 skip_p;
} RzProba;

typedef struct {
  rz_u16 y1_mat[2];    /* [0]=DC [1]=AC */
  rz_u16 y2_mat[2];
  rz_u16 uv_mat[2];
} RzQuantMatrix;

typedef struct {
  rz_u8 segment;
  rz_u8 skip;
  rz_u8 is_i4x4;
  rz_u8 imodes[16];
  rz_u8 uvmode;
  rz_s16 coeffs[24 * 16];
  rz_u32 non_zero_y;
  rz_u32 non_zero_uv;
} RzMBData;

typedef struct {
  int f_ilevel;
  int f_limit;
  int hev_thresh;
  int f_inner;
} RzFInfo;

typedef struct {
  /* frame */
  int key_frame, show, profile, partition_length;
  int width, height, mb_w, mb_h;
  /* headers */
  RzSegmentHeader seg;
  RzFilterHeader filt;
  RzProba proba;
  RzQuantMatrix dqm[RZ_NUM_SEGMENTS];
  int filter_type;   /* 0=off 1=simple 2=complex */
  RzFInfo fstrengths[RZ_NUM_SEGMENTS][2];
  /* readers */
  RzBoolReader br;          /* partition 0 */
  const rz_u8* tok_start;   /* debug: start of token partition 0 */
  RzBoolReader parts[8];    /* token partitions (up to 8) */
  int num_parts_minus_one;
  /* per-row state */
  RzMBData* mb_data;        /* mb_w entries */
  rz_u8* intra_t;            /* 4 modes per MB, mb_w*4 bytes, malloc'd */
  rz_u8 intra_l[4];
  int* mb_nz;        /* per-MB nz, carried across rows (top neighbor) */
  int* mb_nz_dc;
  int left_nz, left_nz_dc;
  /* image planes with 1-pixel border */
  rz_u8* y_plane;  /* (mb_w*16+2) x (mb_h*16+2), data at (1 + stride) */
  rz_u8* u_plane;
  rz_u8* v_plane;
  rz_u8* y_base;
  rz_u8* u_base;
  rz_u8* v_base;
  int y_stride, uv_stride;
} RzVP8Decoder;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */

static rz_u8 RzClip8(int v) {
  return (!(v & ~0xff)) ? (rz_u8)v : (v < 0) ? 0 : 255;
}

static int RzClip(int v, int lo, int hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

static int RzAbs(int v) { return v < 0 ? -v : v; }

/* ------------------------------------------------------------------ */
/* Header parsing                                                      */

static int RzParseSegmentHeader(RzBoolReader* br, RzSegmentHeader* hdr,
                                RzProba* proba) {
  int s;
  hdr->use_segment = RzBoolGetBit(br, 0x80);
  if (hdr->use_segment) {
    hdr->update_map = RzBoolGetBit(br, 0x80);
    if (RzBoolGetBit(br, 0x80)) {  /* update data */
      hdr->absolute_delta = RzBoolGetBit(br, 0x80);
      for (s = 0; s < RZ_NUM_SEGMENTS; ++s) {
        hdr->quantizer[s] = RzBoolGetBit(br, 0x80) ?
            RzBoolGetSignedValue(br, 7) : 0;
      }
      for (s = 0; s < RZ_NUM_SEGMENTS; ++s) {
        hdr->filter_strength[s] = RzBoolGetBit(br, 0x80) ?
            RzBoolGetSignedValue(br, 6) : 0;
      }
    }
    if (hdr->update_map) {
      for (s = 0; s < RZ_NUM_SEGMENTS - 1; ++s) {
        proba->segments[s] = RzBoolGetBit(br, 0x80) ?
            (rz_u8)RzBoolGetValue(br, 8) : 255;
      }
    }
  } else {
    hdr->update_map = 0;
  }
  return !br->eof;
}

static int RzParseFilterHeader(RzBoolReader* br, RzFilterHeader* hdr,
                               RzVP8Decoder* dec) {
  int i;
  hdr->simple = RzBoolGetBit(br, 0x80);
  hdr->level = (int)RzBoolGetValue(br, 6);
  hdr->sharpness = (int)RzBoolGetValue(br, 3);
  hdr->use_lf_delta = RzBoolGetBit(br, 0x80);
  if (hdr->use_lf_delta) {
    if (RzBoolGetBit(br, 0x80)) {
      for (i = 0; i < RZ_NUM_REF_LF_DELTAS; ++i) {
        if (RzBoolGetBit(br, 0x80))
          hdr->ref_lf_delta[i] = RzBoolGetSignedValue(br, 6);
      }
      for (i = 0; i < RZ_NUM_MODE_LF_DELTAS; ++i) {
        if (RzBoolGetBit(br, 0x80))
          hdr->mode_lf_delta[i] = RzBoolGetSignedValue(br, 6);
      }
    }
  }
  dec->filter_type = (hdr->level == 0) ? 0 : hdr->simple ? 1 : 2;
  return !br->eof;
}

static int RzParsePartitions(RzVP8Decoder* dec, const rz_u8* buf, rz_u32 size) {
  RzBoolReader* br = &dec->br;
  const rz_u8* sz = buf;
  rz_u32 size_left = size;
  rz_u32 last_part, p;
  const rz_u8* part_start;

  dec->num_parts_minus_one = (1 << (int)RzBoolGetValue(br, 2)) - 1;
  if (dec->num_parts_minus_one > 7) return 0;
  last_part = (rz_u32)dec->num_parts_minus_one;
  if (size < 3 * last_part) return 0;
  part_start = buf + last_part * 3;
  size_left -= last_part * 3;
  for (p = 0; p < last_part; ++p) {
    rz_u32 psize = (rz_u32)sz[0] | ((rz_u32)sz[1] << 8) | ((rz_u32)sz[2] << 16);
    if (psize > size_left) psize = size_left;
    RzBoolInit(dec->parts + p, part_start, psize);
    part_start += psize;
    size_left -= psize;
    sz += 3;
  }
  RzBoolInit(dec->parts + last_part, part_start, size_left);
  return 1;
}

static int RzClipQ(int v, int m) {
  return v < 0 ? 0 : (v > m ? m : v);
}

static void RzParseQuant(RzVP8Decoder* dec) {
  RzBoolReader* br = &dec->br;
  int base_q0 = (int)RzBoolGetValue(br, 7);
  int dqy1_dc = RzBoolGetBit(br, 0x80) ? RzBoolGetSignedValue(br, 4) : 0;
  int dqy2_dc = RzBoolGetBit(br, 0x80) ? RzBoolGetSignedValue(br, 4) : 0;
  int dqy2_ac = RzBoolGetBit(br, 0x80) ? RzBoolGetSignedValue(br, 4) : 0;
  int dquv_dc = RzBoolGetBit(br, 0x80) ? RzBoolGetSignedValue(br, 4) : 0;
  int dquv_ac = RzBoolGetBit(br, 0x80) ? RzBoolGetSignedValue(br, 4) : 0;
  RzSegmentHeader* hdr = &dec->seg;
  int i;
  for (i = 0; i < RZ_NUM_SEGMENTS; ++i) {
    int q;
    RzQuantMatrix* m;
    if (hdr->use_segment) {
      q = hdr->quantizer[i];
      if (!hdr->absolute_delta) q += base_q0;
    } else {
      if (i > 0) { dec->dqm[i] = dec->dqm[0]; continue; }
      q = base_q0;
    }
    m = &dec->dqm[i];
    m->y1_mat[0] = RzWebPDcTable[RzClipQ(q + dqy1_dc, 127)];
    m->y1_mat[1] = RzWebPAcTable[RzClipQ(q, 127)];
    m->y2_mat[0] = (rz_u16)(RzWebPDcTable[RzClipQ(q + dqy2_dc, 127)] * 2);
    m->y2_mat[1] = (rz_u16)((RzWebPAcTable[RzClipQ(q + dqy2_ac, 127)] * 101581) >> 16);
    if (m->y2_mat[1] < 8) m->y2_mat[1] = 8;
    m->uv_mat[0] = RzWebPDcTable[RzClipQ(q + dquv_dc, 117)];
    m->uv_mat[1] = RzWebPAcTable[RzClipQ(q + dquv_ac, 127)];
  }
}

static void RzParseProba(RzBoolReader* br, RzVP8Decoder* dec) {
  RzProba* proba = &dec->proba;
  int t, b, c, p;
  for (t = 0; t < 4; ++t) {
    for (b = 0; b < 8; ++b) {
      for (c = 0; c < 3; ++c) {
        for (p = 0; p < 11; ++p) {
          int v = RzBoolGetBit(br, RzWebPCoeffsUpdateProba[t][b][c][p]) ?
                  (int)RzBoolGetValue(br, 8) : RzWebPCoeffsProba0[t][b][c][p];
          proba->bands[t][b].probas[c][p] = (rz_u8)v;
        }
      }
    }
    for (b = 0; b < 17; ++b) {
      proba->bands_ptr[t][b] = &proba->bands[t][RzWebPBands[b]];
    }
  }
  proba->use_skip_proba = RzBoolGetBit(br, 0x80);
  if (proba->use_skip_proba) {
    proba->skip_p = (rz_u8)RzBoolGetValue(br, 8);
  }
}

/* ------------------------------------------------------------------ */
/* Token (residual) decoding                                           */

static int RzGetLargeValue(RzBoolReader* br, const rz_u8* p) {
  int v;
  int b;
  b = RzBoolGetBit(br, p[3]); 
  if (!b) {
    b = RzBoolGetBit(br, p[4]); 
    if (!b) {
      v = 2;
    } else {
      v = 3 + RzBoolGetBit(br, p[5]);
    }
  } else {
    b = RzBoolGetBit(br, p[6]); 
    if (!b) {
      b = RzBoolGetBit(br, p[7]); 
      if (!b) {
        v = 5 + RzBoolGetBit(br, 159);
      } else {
        v = 7 + 2 * RzBoolGetBit(br, 165);
        v += RzBoolGetBit(br, 145);
      }
    } else {
      const rz_u8* tab;
      int bit1 = RzBoolGetBit(br, p[8]); 
      int bit0 = RzBoolGetBit(br, p[9 + bit1]); 
      int cat = 2 * bit1 + bit0;
      v = 0;
      if (cat == 0) tab = RzWebPCat3;
      else if (cat == 1) tab = RzWebPCat4;
      else if (cat == 2) tab = RzWebPCat5;
      else tab = RzWebPCat6;
      for (; *tab; ++tab) {
        v += v + RzBoolGetBit(br, *tab);
      }
      v += 3 + (8 << cat);
    }
  }
  return v;
}

/* Returns the position of the last non-zero coeff plus one. */
static int RzGetCoeffs(RzBoolReader* br, const RzBandProbas* const* prob,
                       int ctx, const rz_u16* dq, int n, rz_s16* out) {
  const rz_u8* p = prob[n]->probas[ctx];
  for (; n < 16; ++n) {
    int b0 = RzBoolGetBit(br, p[0]);
    if (!b0) {
      return n;
    }
    for (;;) {
      int b1 = RzBoolGetBit(br, p[1]);
      if (b1) break;
      p = prob[++n]->probas[0];
      if (n == 16) return 16;
    }
    {
      int v;
      int b2 = RzBoolGetBit(br, p[2]);
      if (!b2) {
        v = 1;
        p = prob[n + 1]->probas[1];
      } else {
        v = RzGetLargeValue(br, p);
        p = prob[n + 1]->probas[2];
      }
      out[RzWebPZigzag[n]] = (rz_s16)(RzBoolGetSigned(br, v) * (int)dq[n > 0]);
    }
  }
  return 16;
}

static rz_u32 RzNzCodeBits(rz_u32 nz_coeffs, int nz, int dc_nz) {
  nz_coeffs <<= 2;
  nz_coeffs |= (nz > 3) ? 3u : (nz > 1) ? 2u : (rz_u32)dc_nz;
  return nz_coeffs;
}

static void RzWHT(const rz_s16* in, rz_s16* out);

/* Returns non-zero if the MB is "flat" (no residuals). */
static int RzParseResiduals(RzVP8Decoder* dec, int mb_x,
                            RzBoolReader* token_br) {
  const RzProba* proba = &dec->proba;
  RzMBData* block = dec->mb_data + mb_x;
  const RzQuantMatrix* q = &dec->dqm[block->segment];
  rz_s16* dst = block->coeffs;
  rz_u8 tnz, lnz;
  rz_u32 non_zero_y = 0;
  rz_u32 non_zero_uv = 0;
  rz_u32 out_t_nz, out_l_nz;
  int x, y, ch, first;
  const RzBandProbas* const* ac_proba;

  memset(dst, 0, 24 * 16 * sizeof(rz_s16));
  if (!block->is_i4x4) {
    rz_s16 dc[16];
    int ctx = dec->mb_nz_dc[mb_x] + dec->left_nz_dc;
    int nz;
    int i;
    memset(dc, 0, sizeof(dc));
    nz = RzGetCoeffs(token_br, proba->bands_ptr[1], ctx, q->y2_mat, 0, dc);
    dec->mb_nz_dc[mb_x] = dec->left_nz_dc = (nz > 0);
    if (nz > 1) {
      RzWHT(dc, dst);
    } else {
      int dc0 = (dc[0] + 3) >> 3;
      for (i = 0; i < 16 * 16; i += 16) dst[i] = (rz_s16)dc0;
    }
    first = 1;
    ac_proba = proba->bands_ptr[0];
  } else {
    first = 0;
    ac_proba = proba->bands_ptr[3];
  }

  tnz = (rz_u8)(dec->mb_nz[mb_x] & 0x0f);
  lnz = (rz_u8)(dec->left_nz & 0x0f);
  for (y = 0; y < 4; ++y) {
    rz_u32 nz_coeffs = 0;
    int l = lnz & 1;
    for (x = 0; x < 4; ++x) {
      int ctx = l + (tnz & 1);
      int nz = RzGetCoeffs(token_br, ac_proba, ctx, q->y1_mat, first, dst);
      l = (nz > first);
      tnz = (rz_u8)((tnz >> 1) | (l << 7));
      nz_coeffs = RzNzCodeBits(nz_coeffs, nz, dst[0] != 0);
      dst += 16;
    }
    tnz >>= 4;
    lnz = (rz_u8)((lnz >> 1) | (l << 7));
    non_zero_y = (non_zero_y << 8) | nz_coeffs;
  }
  out_t_nz = tnz;
  out_l_nz = lnz >> 4;

  for (ch = 0; ch < 4; ch += 2) {
    rz_u32 nz_coeffs = 0;
    int l;
    tnz = (rz_u8)(dec->mb_nz[mb_x] >> (4 + ch));
    lnz = (rz_u8)(dec->left_nz >> (4 + ch));
    for (y = 0; y < 2; ++y) {
      l = lnz & 1;
      for (x = 0; x < 2; ++x) {
        int ctx = l + (tnz & 1);
        int nz = RzGetCoeffs(token_br, proba->bands_ptr[2], ctx, q->uv_mat, 0, dst);
        l = (nz > 0);
        tnz = (rz_u8)((tnz >> 1) | (l << 3));
        nz_coeffs = RzNzCodeBits(nz_coeffs, nz, dst[0] != 0);
        dst += 16;
      }
      tnz >>= 2;
      lnz = (rz_u8)((lnz >> 1) | (l << 5));
    }
    non_zero_uv |= nz_coeffs << (4 * ch);
    out_t_nz |= ((rz_u32)tnz << 4) << ch;
    out_l_nz |= ((rz_u32)(lnz & 0xf0)) << ch;
  }
  dec->mb_nz[mb_x] = (int)out_t_nz;
  dec->left_nz = (int)out_l_nz;

  block->non_zero_y = non_zero_y;
  block->non_zero_uv = non_zero_uv;

  return !(non_zero_y | non_zero_uv);
}

/* ------------------------------------------------------------------ */
/* Integer transforms (RFC 6386 paragraph 14.3/14.4)                  */

#define RZ_MUL1(a) ((((a) * 20091) >> 16) + (a))
#define RZ_MUL2(a) (((a) * 35468) >> 16)

static void RzIDCTOne(const rz_s16* in, rz_u8* dst, int stride) {
  int C[16];
  int i;
  for (i = 0; i < 4; ++i) {  /* vertical pass */
    int a = in[0] + in[8];
    int b = in[0] - in[8];
    int c = RZ_MUL2(in[4]) - RZ_MUL1(in[12]);
    int d = RZ_MUL1(in[4]) + RZ_MUL2(in[12]);
    C[i * 4 + 0] = a + d;
    C[i * 4 + 1] = b + c;
    C[i * 4 + 2] = b - c;
    C[i * 4 + 3] = a - d;
    in++;
  }
  for (i = 0; i < 4; ++i) {  /* horizontal pass */
    const int* tmp = C + i;
    int dc = tmp[0] + 4;
    int a = dc + tmp[8];
    int b = dc - tmp[8];
    int c = RZ_MUL2(tmp[4]) - RZ_MUL1(tmp[12]);
    int d = RZ_MUL1(tmp[4]) + RZ_MUL2(tmp[12]);
    rz_u8* row = dst + i * stride;
    row[0] = RzClip8(row[0] + ((a + d) >> 3));
    row[1] = RzClip8(row[1] + ((b + c) >> 3));
    row[2] = RzClip8(row[2] + ((b - c) >> 3));
    row[3] = RzClip8(row[3] + ((a - d) >> 3));
  }
}

static void RzIDCTTwo(const rz_s16* in, rz_u8* dst, int stride, int do_two) {
  RzIDCTOne(in, dst, stride);
  if (do_two) RzIDCTOne(in + 16, dst + 4, stride);
}

static void RzIDCTAC3(const rz_s16* in, rz_u8* dst, int stride) {
  int a = in[0] + 4;
  int c4 = RZ_MUL2(in[4]);
  int d4 = RZ_MUL1(in[4]);
  int c1 = RZ_MUL2(in[1]);
  int d1 = RZ_MUL1(in[1]);
  static const int sel[4] = { 1, 0, -1, -1 };  /* d4/c4 sign per row */
  int y;
  for (y = 0; y < 4; ++y) {
    int DC = a + (y == 0 ? d4 : (y == 1 ? c4 : (y == 2 ? -c4 : -d4)));
    rz_u8* row = dst + y * stride;
    row[0] = RzClip8(row[0] + ((DC + d1) >> 3));
    row[1] = RzClip8(row[1] + ((DC + c1) >> 3));
    row[2] = RzClip8(row[2] + ((DC - c1) >> 3));
    row[3] = RzClip8(row[3] + ((DC - d1) >> 3));
  }
  (void)sel;
}

static void RzIDCTDC(const rz_s16* in, rz_u8* dst, int stride) {
  int DC = (in[0] + 4) >> 3;
  int i, j;
  for (j = 0; j < 4; ++j) {
    rz_u8* row = dst + j * stride;
    for (i = 0; i < 4; ++i) row[i] = RzClip8(row[i] + DC);
  }
}

static void RzIDCTUV(const rz_s16* in, rz_u8* dst, int stride) {
  RzIDCTTwo(in + 0 * 16, dst, stride, 1);
  RzIDCTTwo(in + 2 * 16, dst + 4 * stride, stride, 1);
}

static void RzIDCTDCUV(const rz_s16* in, rz_u8* dst, int stride) {
  if (in[0 * 16]) RzIDCTDC(in + 0 * 16, dst, stride);
  if (in[1 * 16]) RzIDCTDC(in + 1 * 16, dst + 4, stride);
  if (in[2 * 16]) RzIDCTDC(in + 2 * 16, dst + 4 * stride, stride);
  if (in[3 * 16]) RzIDCTDC(in + 3 * 16, dst + 4 * stride + 4, stride);
}

static void RzDoTransform(rz_u32 bits, const rz_s16* src, rz_u8* dst, int stride) {
  switch (bits >> 30) {
    case 3: RzIDCTOne(src, dst, stride); break;
    case 2: RzIDCTAC3(src, dst, stride); break;
    case 1: RzIDCTDC(src, dst, stride); break;
    default: break;
  }
}

static void RzDoUVTransform(rz_u32 bits, const rz_s16* src, rz_u8* dst, int stride) {
  if (bits & 0xff) {
    if (bits & 0xaa) RzIDCTUV(src, dst, stride);
    else RzIDCTDCUV(src, dst, stride);
  }
}

/* WHT (4x4 Hadamard) on the Y2 DC block. */
static void RzWHT(const rz_s16* in, rz_s16* out) {
  int tmp[16];
  int i;
  for (i = 0; i < 4; ++i) {
    int a0 = in[0 + i] + in[12 + i];
    int a1 = in[4 + i] + in[8 + i];
    int a2 = in[4 + i] - in[8 + i];
    int a3 = in[0 + i] - in[12 + i];
    tmp[0 + i] = a0 + a1;
    tmp[8 + i] = a0 - a1;
    tmp[4 + i] = a3 + a2;
    tmp[12 + i] = a3 - a2;
  }
  for (i = 0; i < 4; ++i) {
    int dc = tmp[0 + i * 4] + 3;
    int a0 = dc + tmp[3 + i * 4];
    int a1 = tmp[1 + i * 4] + tmp[2 + i * 4];
    int a2 = tmp[1 + i * 4] - tmp[2 + i * 4];
    int a3 = dc - tmp[3 + i * 4];
    out[0] = (rz_s16)((a0 + a1) >> 3);
    out[16] = (rz_s16)((a3 + a2) >> 3);
    out[32] = (rz_s16)((a0 - a1) >> 3);
    out[48] = (rz_s16)((a3 - a2) >> 3);
    out += 64;
  }
}

/* ------------------------------------------------------------------ */
/* Intra prediction                                                    */

typedef void (*RzPredFunc)(rz_u8* dst, int stride);

#define RZ_AVG3(a, b, c) ((rz_u8)(((a) + 2 * (b) + (c) + 2) >> 2))
#define RZ_AVG2(a, b) ((rz_u8)(((a) + (b) + 1) >> 1))

static void RzPredTM(rz_u8* dst, int s, int size) {
  const rz_u8* top = dst - s;
  int topleft = top[-1];
  int x, y;
  for (y = 0; y < size; ++y) {
    int left = dst[-1 + y * s];
    for (x = 0; x < size; ++x) {
      dst[x + y * s] = RzClip8(top[x] + left - topleft);
    }
  }
}

/* 16x16 luma */
static void RzPredLuma16VE(rz_u8* dst, int s) {
  int j;
  for (j = 0; j < 16; ++j) memcpy(dst + j * s, dst - s, 16);
}
static void RzPredLuma16HE(rz_u8* dst, int s) {
  int j;
  for (j = 0; j < 16; ++j) memset(dst + j * s, dst[-1 + j * s], 16);
}
static void RzPredLuma16TM16(rz_u8* dst, int s) { RzPredTM(dst, s, 16); }
static void RzPredPut16(rz_u8* dst, int s, int v) {
  int j;
  for (j = 0; j < 16; ++j) memset(dst + j * s, v, 16);
}
static void RzPredLuma16DC(rz_u8* dst, int s) {
  int DC = 16, j;
  for (j = 0; j < 16; ++j) DC += dst[-1 + j * s] + dst[j - s];
  RzPredPut16(dst, s, DC >> 5);
}
static void RzPredLuma16DCNoTop(rz_u8* dst, int s) {
  int DC = 8, j;
  for (j = 0; j < 16; ++j) DC += dst[-1 + j * s];
  RzPredPut16(dst, s, DC >> 4);
}
static void RzPredLuma16DCNoLeft(rz_u8* dst, int s) {
  int DC = 8, i;
  for (i = 0; i < 16; ++i) DC += dst[i - s];
  RzPredPut16(dst, s, DC >> 4);
}
static void RzPredLuma16DCNoTopLeft(rz_u8* dst, int s) {
  RzPredPut16(dst, s, 0x80);
}

/* 4x4 luma */
static void RzPredLuma4VE(rz_u8* dst, int s) {
  const rz_u8* top = dst - s;
  rz_u8 vals[4];
  int i;
  vals[0] = RZ_AVG3(top[-1], top[0], top[1]);
  vals[1] = RZ_AVG3(top[0], top[1], top[2]);
  vals[2] = RZ_AVG3(top[1], top[2], top[3]);
  vals[3] = RZ_AVG3(top[2], top[3], top[4]);
  for (i = 0; i < 4; ++i) memcpy(dst + i * s, vals, 4);
}
static void RzPredLuma4HE(rz_u8* dst, int s) {
  int A = dst[-1 - s], B = dst[-1], C = dst[-1 + s], D = dst[-1 + 2 * s], E = dst[-1 + 3 * s];
  rz_u8* r;
  r = dst;       memset(r, RZ_AVG3(A, B, C), 4);
  r = dst + s;   memset(r, RZ_AVG3(B, C, D), 4);
  r = dst + 2*s; memset(r, RZ_AVG3(C, D, E), 4);
  r = dst + 3*s; memset(r, RZ_AVG3(D, E, E), 4);
}
static void RzPredLuma4DC(rz_u8* dst, int s) {
  rz_u32 dc = 4;
  int i;
  for (i = 0; i < 4; ++i) dc += dst[i - s] + dst[-1 + i * s];
  dc >>= 3;
  for (i = 0; i < 4; ++i) memset(dst + i * s, (int)dc, 4);
}
#define RZ_DST4(x, y) dst[(x) + (y) * s]
static void RzPredLuma4RD(rz_u8* dst, int s) {
  int I = dst[-1 + 0*s], J = dst[-1 + 1*s], K = dst[-1 + 2*s], L = dst[-1 + 3*s];
  int X = dst[-1 - s], A = dst[0 - s], B = dst[1 - s], C = dst[2 - s], D = dst[3 - s];
  RZ_DST4(0,3) = RZ_AVG3(J, K, L);
  RZ_DST4(1,3) = RZ_DST4(0,2) = RZ_AVG3(I, J, K);
  RZ_DST4(2,3) = RZ_DST4(1,2) = RZ_DST4(0,1) = RZ_AVG3(X, I, J);
  RZ_DST4(3,3) = RZ_DST4(2,2) = RZ_DST4(1,1) = RZ_DST4(0,0) = RZ_AVG3(A, X, I);
  RZ_DST4(3,2) = RZ_DST4(2,1) = RZ_DST4(1,0) = RZ_AVG3(B, A, X);
  RZ_DST4(3,1) = RZ_DST4(2,0) = RZ_AVG3(C, B, A);
  RZ_DST4(3,0) = RZ_AVG3(D, C, B);
}
static void RzPredLuma4LD(rz_u8* dst, int s) {
  int A = dst[0 - s], B = dst[1 - s], C = dst[2 - s], D = dst[3 - s];
  int E = dst[4 - s], F = dst[5 - s], G = dst[6 - s], H = dst[7 - s];
  RZ_DST4(0, 0) = RZ_AVG3(A, B, C);
  RZ_DST4(1, 0) = RZ_DST4(0, 1) = RZ_AVG3(B, C, D);
  RZ_DST4(2, 0) = RZ_DST4(1, 1) = RZ_DST4(0, 2) = RZ_AVG3(C, D, E);
  RZ_DST4(3, 0) = RZ_DST4(2, 1) = RZ_DST4(1, 2) = RZ_DST4(0, 3) = RZ_AVG3(D, E, F);
  RZ_DST4(3, 1) = RZ_DST4(2, 2) = RZ_DST4(1, 3) = RZ_AVG3(E, F, G);
  RZ_DST4(3, 2) = RZ_DST4(2, 3) = RZ_AVG3(F, G, H);
  RZ_DST4(3, 3) = RZ_AVG3(G, H, H);
}
static void RzPredLuma4VR(rz_u8* dst, int s) {
  int I = dst[-1 + 0*s], J = dst[-1 + 1*s], K = dst[-1 + 2*s];
  int X = dst[-1 - s], A = dst[0 - s], B = dst[1 - s], C = dst[2 - s], D = dst[3 - s];
  RZ_DST4(0, 0) = RZ_DST4(1, 2) = RZ_AVG2(X, A);
  RZ_DST4(1, 0) = RZ_DST4(2, 2) = RZ_AVG2(A, B);
  RZ_DST4(2, 0) = RZ_DST4(3, 2) = RZ_AVG2(B, C);
  RZ_DST4(3, 0) = RZ_AVG2(C, D);
  RZ_DST4(0, 3) = RZ_AVG3(K, J, I);
  RZ_DST4(0, 2) = RZ_AVG3(J, I, X);
  RZ_DST4(0, 1) = RZ_DST4(1, 3) = RZ_AVG3(I, X, A);
  RZ_DST4(1, 1) = RZ_DST4(2, 3) = RZ_AVG3(X, A, B);
  RZ_DST4(2, 1) = RZ_DST4(3, 3) = RZ_AVG3(A, B, C);
  RZ_DST4(3, 1) = RZ_AVG3(B, C, D);
}
static void RzPredLuma4VL(rz_u8* dst, int s) {
  int A = dst[0 - s], B = dst[1 - s], C = dst[2 - s], D = dst[3 - s];
  int E = dst[4 - s], F = dst[5 - s], G = dst[6 - s], H = dst[7 - s];
  RZ_DST4(0, 0) = RZ_AVG2(A, B);
  RZ_DST4(1, 0) = RZ_DST4(0, 2) = RZ_AVG2(B, C);
  RZ_DST4(2, 0) = RZ_DST4(1, 2) = RZ_AVG2(C, D);
  RZ_DST4(3, 0) = RZ_DST4(2, 2) = RZ_AVG2(D, E);
  RZ_DST4(0, 1) = RZ_AVG3(A, B, C);
  RZ_DST4(1, 1) = RZ_DST4(0, 3) = RZ_AVG3(B, C, D);
  RZ_DST4(2, 1) = RZ_DST4(1, 3) = RZ_AVG3(C, D, E);
  RZ_DST4(3, 1) = RZ_DST4(2, 3) = RZ_AVG3(D, E, F);
  RZ_DST4(3, 2) = RZ_AVG3(E, F, G);
  RZ_DST4(3, 3) = RZ_AVG3(F, G, H);
}
static void RzPredLuma4HU(rz_u8* dst, int s) {
  int I = dst[-1 + 0*s], J = dst[-1 + 1*s], K = dst[-1 + 2*s], L = dst[-1 + 3*s];
  RZ_DST4(0, 0) = RZ_AVG2(I, J);
  RZ_DST4(2, 0) = RZ_DST4(0, 1) = RZ_AVG2(J, K);
  RZ_DST4(2, 1) = RZ_DST4(0, 2) = RZ_AVG2(K, L);
  RZ_DST4(1, 0) = RZ_AVG3(I, J, K);
  RZ_DST4(3, 0) = RZ_DST4(1, 1) = RZ_AVG3(J, K, L);
  RZ_DST4(3, 1) = RZ_DST4(1, 2) = RZ_AVG3(K, L, L);
  RZ_DST4(3, 2) = RZ_DST4(2, 2) = RZ_DST4(0, 3) = RZ_DST4(1, 3) = RZ_DST4(2, 3) = RZ_DST4(3, 3) = L;
}
static void RzPredLuma4HD(rz_u8* dst, int s) {
  int I = dst[-1 + 0*s], J = dst[-1 + 1*s], K = dst[-1 + 2*s], L = dst[-1 + 3*s];
  int X = dst[-1 - s], A = dst[0 - s], B = dst[1 - s], C = dst[2 - s];
  RZ_DST4(0, 0) = RZ_DST4(2, 1) = RZ_AVG2(I, X);
  RZ_DST4(0, 1) = RZ_DST4(2, 2) = RZ_AVG2(J, I);
  RZ_DST4(0, 2) = RZ_DST4(2, 3) = RZ_AVG2(K, J);
  RZ_DST4(0, 3) = RZ_AVG2(L, K);
  RZ_DST4(3, 0) = RZ_AVG3(A, B, C);
  RZ_DST4(2, 0) = RZ_AVG3(X, A, B);
  RZ_DST4(1, 0) = RZ_DST4(3, 1) = RZ_AVG3(I, X, A);
  RZ_DST4(1, 1) = RZ_DST4(3, 2) = RZ_AVG3(J, I, X);
  RZ_DST4(1, 2) = RZ_DST4(3, 3) = RZ_AVG3(K, J, I);
  RZ_DST4(1, 3) = RZ_AVG3(L, K, J);
}

static void RzPredLuma4TM(rz_u8* dst, int s) { RzPredTM(dst, s, 4); }

/* 8x8 chroma */
static void RzPredChroma8VE(rz_u8* dst, int s) {
  int j;
  for (j = 0; j < 8; ++j) memcpy(dst + j * s, dst - s, 8);
}
static void RzPredChroma8HE(rz_u8* dst, int s) {
  int j;
  for (j = 0; j < 8; ++j) memset(dst + j * s, dst[-1 + j * s], 8);
}
static void RzPredPut8(rz_u8* dst, int s, int v) {
  int j;
  for (j = 0; j < 8; ++j) memset(dst + j * s, v, 8);
}
static void RzPredChroma8DC(rz_u8* dst, int s) {
  int dc0 = 8, i;
  for (i = 0; i < 8; ++i) dc0 += dst[i - s] + dst[-1 + i * s];
  RzPredPut8(dst, s, dc0 >> 4);
}
static void RzPredChroma8DCNoLeft(rz_u8* dst, int s) {
  int dc0 = 4, i;
  for (i = 0; i < 8; ++i) dc0 += dst[i - s];
  RzPredPut8(dst, s, dc0 >> 3);
}
static void RzPredChroma8DCNoTop(rz_u8* dst, int s) {
  int dc0 = 4, i;
  for (i = 0; i < 8; ++i) dc0 += dst[-1 + i * s];
  RzPredPut8(dst, s, dc0 >> 3);
}
static void RzPredChroma8DCNoTopLeft(rz_u8* dst, int s) {
  RzPredPut8(dst, s, 0x80);
}
static void RzPredChroma8TM(rz_u8* dst, int s) { RzPredTM(dst, s, 8); }

static const RzPredFunc RzPredLuma4Tab[10] = {
  RzPredLuma4DC, RzPredLuma4TM, RzPredLuma4VE, RzPredLuma4HE, RzPredLuma4RD,
  RzPredLuma4VR, RzPredLuma4LD, RzPredLuma4VL, RzPredLuma4HD, RzPredLuma4HU
};
static const RzPredFunc RzPredLuma16Tab[7] = {
  RzPredLuma16DC, RzPredLuma16TM16, RzPredLuma16VE, RzPredLuma16HE,
  RzPredLuma16DCNoTop, RzPredLuma16DCNoLeft, RzPredLuma16DCNoTopLeft
};
static const RzPredFunc RzPredChroma8Tab[7] = {
  RzPredChroma8DC, RzPredChroma8TM, RzPredChroma8VE, RzPredChroma8HE,
  RzPredChroma8DCNoTop, RzPredChroma8DCNoLeft, RzPredChroma8DCNoTopLeft
};

/* ------------------------------------------------------------------ */
/* In-loop filter (RFC 6386 paragraph 15)                              */

static void RzDoFilter2(rz_u8* p, int step) {
  int p1 = p[-2*step], p0 = p[-step], q0 = p[0], q1 = p[step];
  int a = 3 * (q0 - p0) + RzClip(p1 - q1, -128, 127);
  int a1 = RzClip((a + 4) >> 3, -16, 15);
  int a2 = RzClip((a + 3) >> 3, -16, 15);
  p[-step] = RzClip8(p0 + a2);
  p[0] = RzClip8(q0 - a1);
}

static void RzDoFilter4(rz_u8* p, int step) {
  int p1 = p[-2*step], p0 = p[-step], q0 = p[0], q1 = p[step];
  int a = 3 * (q0 - p0);
  int a1 = RzClip((a + 4) >> 3, -16, 15);
  int a2 = RzClip((a + 3) >> 3, -16, 15);
  int a3 = (a1 + 1) >> 1;
  p[-2*step] = RzClip8(p1 + a3);
  p[-step] = RzClip8(p0 + a2);
  p[0] = RzClip8(q0 - a1);
  p[step] = RzClip8(q1 - a3);
}

static void RzDoFilter6(rz_u8* p, int step) {
  int p2 = p[-3*step], p1 = p[-2*step], p0 = p[-step];
  int q0 = p[0], q1 = p[step], q2 = p[2*step];
  int a = RzClip(3 * (q0 - p0) + RzClip(p1 - q1, -128, 127), -128, 127);
  int a1 = (27 * a + 63) >> 7;
  int a2 = (18 * a + 63) >> 7;
  int a3 = (9 * a + 63) >> 7;
  p[-3*step] = RzClip8(p2 + a3);
  p[-2*step] = RzClip8(p1 + a2);
  p[-step] = RzClip8(p0 + a1);
  p[0] = RzClip8(q0 - a1);
  p[step] = RzClip8(q1 - a2);
  p[2*step] = RzClip8(q2 - a3);
}

static int RzHev(const rz_u8* p, int step, int thresh) {
  int p1 = p[-2*step], p0 = p[-step], q0 = p[0], q1 = p[step];
  return (RzAbs(p1 - p0) > thresh) || (RzAbs(q1 - q0) > thresh);
}

static int RzNeedsFilter(const rz_u8* p, int step, int t) {
  int p1 = p[-2*step], p0 = p[-step], q0 = p[0], q1 = p[step];
  return (4 * RzAbs(p0 - q0) + RzAbs(p1 - q1)) <= t;
}

static int RzNeedsFilter2(const rz_u8* p, int step, int t, int it) {
  int p3 = p[-4*step], p2 = p[-3*step], p1 = p[-2*step];
  int p0 = p[-step], q0 = p[0];
  int q1 = p[step], q2 = p[2*step], q3 = p[3*step];
  if ((4 * RzAbs(p0 - q0) + RzAbs(p1 - q1)) > t) return 0;
  return RzAbs(p3 - p2) <= it && RzAbs(p2 - p1) <= it &&
         RzAbs(p1 - p0) <= it && RzAbs(q3 - q2) <= it &&
         RzAbs(q2 - q1) <= it && RzAbs(q1 - q0) <= it;
}

static void RzFilterLoop26(rz_u8* p, int hstride, int vstride, int size,
                           int thresh, int ithresh, int hev_thresh) {
  int thresh2 = 2 * thresh + 1;
  while (size-- > 0) {
    if (RzNeedsFilter2(p, hstride, thresh2, ithresh)) {
      if (RzHev(p, hstride, hev_thresh)) RzDoFilter2(p, hstride);
      else RzDoFilter6(p, hstride);
    }
    p += vstride;
  }
}

static void RzFilterLoop24(rz_u8* p, int hstride, int vstride, int size,
                           int thresh, int ithresh, int hev_thresh) {
  int thresh2 = 2 * thresh + 1;
  while (size-- > 0) {
    if (RzNeedsFilter2(p, hstride, thresh2, ithresh)) {
      if (RzHev(p, hstride, hev_thresh)) RzDoFilter2(p, hstride);
      else RzDoFilter4(p, hstride);
    }
    p += vstride;
  }
}

static void RzSimpleVFilter16(rz_u8* p, int stride, int thresh) {
  int i, thresh2 = 2 * thresh + 1;
  for (i = 0; i < 16; ++i)
    if (RzNeedsFilter(p + i, stride, thresh2)) RzDoFilter2(p + i, stride);
}
static void RzSimpleHFilter16(rz_u8* p, int stride, int thresh) {
  int i, thresh2 = 2 * thresh + 1;
  for (i = 0; i < 16; ++i)
    if (RzNeedsFilter(p + i * stride, 1, thresh2)) RzDoFilter2(p + i * stride, 1);
}
static void RzSimpleVFilter16i(rz_u8* p, int stride, int thresh) {
  int k;
  for (k = 3; k > 0; --k) { p += 4 * stride; RzSimpleVFilter16(p, stride, thresh); }
}
static void RzSimpleHFilter16i(rz_u8* p, int stride, int thresh) {
  int k;
  for (k = 3; k > 0; --k) { p += 4; RzSimpleHFilter16(p, stride, thresh); }
}

static void RzVFilter16(rz_u8* p, int stride, int t, int it, int hev) {
  RzFilterLoop26(p, stride, 1, 16, t, it, hev);
}
static void RzHFilter16(rz_u8* p, int stride, int t, int it, int hev) {
  RzFilterLoop26(p, 1, stride, 16, t, it, hev);
}
static void RzVFilter16i(rz_u8* p, int stride, int t, int it, int hev) {
  int k;
  for (k = 3; k > 0; --k) { p += 4 * stride; RzFilterLoop24(p, stride, 1, 16, t, it, hev); }
}
static void RzHFilter16i(rz_u8* p, int stride, int t, int it, int hev) {
  int k;
  for (k = 3; k > 0; --k) { p += 4; RzFilterLoop24(p, 1, stride, 16, t, it, hev); }
}
static void RzVFilter8(rz_u8* u, rz_u8* v, int stride, int t, int it, int hev) {
  RzFilterLoop26(u, stride, 1, 8, t, it, hev);
  RzFilterLoop26(v, stride, 1, 8, t, it, hev);
}
static void RzHFilter8(rz_u8* u, rz_u8* v, int stride, int t, int it, int hev) {
  RzFilterLoop26(u, 1, stride, 8, t, it, hev);
  RzFilterLoop26(v, 1, stride, 8, t, it, hev);
}
static void RzVFilter8i(rz_u8* u, rz_u8* v, int stride, int t, int it, int hev) {
  RzFilterLoop24(u + 4 * stride, stride, 1, 8, t, it, hev);
  RzFilterLoop24(v + 4 * stride, stride, 1, 8, t, it, hev);
}
static void RzHFilter8i(rz_u8* u, rz_u8* v, int stride, int t, int it, int hev) {
  RzFilterLoop24(u + 4, 1, stride, 8, t, it, hev);
  RzFilterLoop24(v + 4, 1, stride, 8, t, it, hev);
}

/* ------------------------------------------------------------------ */
/* Reconstruction + filtering of one macroblock row                   */

static int RzCheckMode(int mb_x, int mb_y, int mode) {
  if (mode == RZ_DC_PRED) {
    if (mb_x == 0) return (mb_y == 0) ? RZ_B_DC_PRED_NOTOPLEFT : RZ_B_DC_PRED_NOLEFT;
    return (mb_y == 0) ? RZ_B_DC_PRED_NOTOP : RZ_DC_PRED;
  }
  return mode;
}

static void RzPrecomputeFilterStrengths(RzVP8Decoder* dec) {
  if (dec->filter_type > 0) {
    int s, i4x4;
    for (s = 0; s < RZ_NUM_SEGMENTS; ++s) {
      int base_level;
      if (dec->seg.use_segment) {
        base_level = dec->seg.filter_strength[s];
        if (!dec->seg.absolute_delta) base_level += dec->filt.level;
      } else {
        base_level = dec->filt.level;
      }
      for (i4x4 = 0; i4x4 <= 1; ++i4x4) {
        RzFInfo* info = &dec->fstrengths[s][i4x4];
        int level = base_level;
        if (dec->filt.use_lf_delta) {
          level += dec->filt.ref_lf_delta[0];
          if (i4x4) level += dec->filt.mode_lf_delta[0];
        }
        level = level < 0 ? 0 : (level > 63 ? 63 : level);
        if (level > 0) {
          int ilevel = level;
          if (dec->filt.sharpness > 0) {
            if (dec->filt.sharpness > 4) ilevel >>= 2;
            else ilevel >>= 1;
            if (ilevel > 9 - dec->filt.sharpness) ilevel = 9 - dec->filt.sharpness;
          }
          if (ilevel < 1) ilevel = 1;
          info->f_ilevel = ilevel;
          info->f_limit = 2 * level + ilevel;
          info->hev_thresh = (level >= 40) ? 2 : (level >= 15) ? 1 : 0;
        } else {
          info->f_limit = 0;
        }
        info->f_inner = i4x4;
      }
    }
  }
}

/* Reconstruct one MB row into the planes, then apply the loop filter. */
static void RzReconstructRow(RzVP8Decoder* dec, int mb_y) {
  int mb_x;
  int y_base = mb_y * 16;
  int uv_base = mb_y * 8;
  rz_u8* u_dst;
  rz_u8* v_dst;
  rz_u32 bits;
  rz_u32 bits_uv;
  const rz_s16* coeffs;
  int n;
  for (mb_x = 0; mb_x < dec->mb_w; ++mb_x) {
    RzMBData* block = dec->mb_data + mb_x;
    rz_u8* y_dst = dec->y_plane + (size_t)y_base * dec->y_stride + mb_x * 16;
    {
      /* Extend the top-right pixels down the MB's right border: for the
       * rightmost MB use its own top-right corner, else the row above the
       * next MB (VP8 "top right" prediction support). */
      int j;
      const rz_u8* tr = dec->y_plane + (size_t)(y_base - 1) * dec->y_stride +
                        mb_x * 16 + (mb_x + 1 < dec->mb_w ? 16 : 15);
      rz_u8 trv[4];
      if (mb_x + 1 < dec->mb_w) {
        memcpy(trv, tr, 4);
      } else {
        memset(trv, tr[0], 4);
      }
      for (j = 0; j < 16; ++j) {
        memcpy(y_dst + 16 + (size_t)j * dec->y_stride, trv, 4);
      }
    }
    u_dst = dec->u_plane + (size_t)uv_base * dec->uv_stride + mb_x * 8;
    v_dst = dec->v_plane + (size_t)uv_base * dec->uv_stride + mb_x * 8;
    bits = block->non_zero_y;
    bits_uv = block->non_zero_uv;
    coeffs = block->coeffs;

    if (block->is_i4x4) {
      for (n = 0; n < 16; ++n, bits <<= 2) {
        rz_u8* dst = y_dst + (n & 3) * 4 + (n >> 2) * 4 * dec->y_stride;
        RzPredLuma4Tab[block->imodes[n]](dst, dec->y_stride);
        RzDoTransform(bits, coeffs + n * 16, dst, dec->y_stride);
      }
    } else {
      int pred_func = RzCheckMode(mb_x, mb_y, block->imodes[0]);
      RzPredLuma16Tab[pred_func](y_dst, dec->y_stride);
      if (bits != 0) {
        for (n = 0; n < 16; ++n, bits <<= 2) {
          RzDoTransform(bits, coeffs + n * 16,
                        y_dst + (n & 3) * 4 + (n >> 2) * 4 * dec->y_stride,
                        dec->y_stride);
        }
      }
    }
    {
      int pred_func = RzCheckMode(mb_x, mb_y, block->uvmode);
      RzPredChroma8Tab[pred_func](u_dst, dec->uv_stride);
      RzPredChroma8Tab[pred_func](v_dst, dec->uv_stride);
      RzDoUVTransform(bits_uv, coeffs + 16 * 16, u_dst, dec->uv_stride);
      RzDoUVTransform(bits_uv >> 8, coeffs + 20 * 16, v_dst, dec->uv_stride);
    }
  }
}

static void RzFilterMB(RzVP8Decoder* dec, int mb_x, int mb_y) {
  RzMBData* block = dec->mb_data + mb_x;
  RzFInfo finfo = dec->fstrengths[block->segment][block->is_i4x4];
  int y_base = mb_y * 16;
  int uv_base = mb_y * 8;
  rz_u8* y_dst = dec->y_plane + (size_t)y_base * dec->y_stride + mb_x * 16;
  int ilevel, limit, hev;
  if (block->non_zero_y || block->non_zero_uv) finfo.f_inner |= 1;
  ilevel = finfo.f_ilevel;
  limit = finfo.f_limit;
  hev = finfo.hev_thresh;
  if (limit == 0) return;
  if (dec->filter_type == 1) {  /* simple */
    if (mb_x > 0) RzSimpleHFilter16(y_dst, dec->y_stride, limit + 4);
    if (finfo.f_inner) RzSimpleHFilter16i(y_dst, dec->y_stride, limit);
    if (mb_y > 0) RzSimpleVFilter16(y_dst, dec->y_stride, limit + 4);
    if (finfo.f_inner) RzSimpleVFilter16i(y_dst, dec->y_stride, limit);
  } else {  /* complex */
    rz_u8* u_dst = dec->u_plane + (size_t)uv_base * dec->uv_stride + mb_x * 8;
    rz_u8* v_dst = dec->v_plane + (size_t)uv_base * dec->uv_stride + mb_x * 8;
    if (mb_x > 0) {
      RzHFilter16(y_dst, dec->y_stride, limit + 4, ilevel, hev);
      RzHFilter8(u_dst, v_dst, dec->uv_stride, limit + 4, ilevel, hev);
    }
    if (finfo.f_inner) {
      RzHFilter16i(y_dst, dec->y_stride, limit, ilevel, hev);
      RzHFilter8i(u_dst, v_dst, dec->uv_stride, limit, ilevel, hev);
    }
    if (mb_y > 0) {
      RzVFilter16(y_dst, dec->y_stride, limit + 4, ilevel, hev);
      RzVFilter8(u_dst, v_dst, dec->uv_stride, limit + 4, ilevel, hev);
    }
    if (finfo.f_inner) {
      RzVFilter16i(y_dst, dec->y_stride, limit, ilevel, hev);
      RzVFilter8i(u_dst, v_dst, dec->uv_stride, limit, ilevel, hev);
    }
  }
}

/* ------------------------------------------------------------------ */
/* Intra mode parsing for one MB row                                   */

static void RzParseIntraMode(RzVP8Decoder* dec, int mb_x) {
  int b;
  RzBoolReader* br = &dec->br;
  rz_u8* top = dec->intra_t + 4 * mb_x;
  rz_u8* left = dec->intra_l;
  RzMBData* block = dec->mb_data + mb_x;

  if (dec->seg.update_map) {
    block->segment = !RzBoolGetBit(br, dec->proba.segments[0]) ?
                     RzBoolGetBit(br, dec->proba.segments[1]) :
                     RzBoolGetBit(br, dec->proba.segments[2]) + 2;
  } else {
    block->segment = 0;
  }
  if (dec->proba.use_skip_proba) block->skip = (rz_u8)RzBoolGetBit(br, dec->proba.skip_p);

  b = RzBoolGetBit(br, 145);
  block->is_i4x4 = (rz_u8)!b;
  if (!block->is_i4x4) {
    int ymode = RzBoolGetBit(br, 156) ?
                (RzBoolGetBit(br, 128) ? RZ_TM_PRED : RZ_H_PRED) :
                (RzBoolGetBit(br, 163) ? RZ_V_PRED : RZ_DC_PRED);
    int i;
    block->imodes[0] = (rz_u8)ymode;
    for (i = 0; i < 4; ++i) { top[i] = (rz_u8)ymode; left[i] = (rz_u8)ymode; }
  } else {
    rz_u8* modes = block->imodes;
    int y, x;
    for (y = 0; y < 4; ++y) {
      int ymode = left[y];
      for (x = 0; x < 4; ++x) {
        const rz_u8* prob = RzWebPBModesProba[top[x]][ymode];
        int i;
        int bb = RzBoolGetBit(br, prob[0]); 
        i = RzWebPYModesIntra4[bb];
        while (i > 0) {
          if (i > 8 || 2 * i + 1 >= 18) { br->eof = 1; return; }
          bb = RzBoolGetBit(br, prob[i]); 
          i = RzWebPYModesIntra4[2 * i + bb];
        }
        ymode = -i;
        if (ymode < 0 || ymode > 9) { br->eof = 1; return; }
        top[x] = (rz_u8)ymode;
      }
      memcpy(modes, top, 4);
      modes += 4;
      left[y] = (rz_u8)ymode;
    }
  }
  block->uvmode = (rz_u8)(!RzBoolGetBit(br, 142) ? RZ_DC_PRED :
                          !RzBoolGetBit(br, 114) ? RZ_V_PRED :
                          RzBoolGetBit(br, 183) ? RZ_TM_PRED : RZ_H_PRED);
}

/* ------------------------------------------------------------------ */
/* YUV -> RGB (BT.601 full range, as used by VP8/WebP)                 */

static int RzMultHi(int v, int coeff) { return (v * coeff) >> 8; }

static int RzYUVToR(int y, int v) {
  int r = RzMultHi(y, 19077) + RzMultHi(v, 26149) - 14234;
  return ((r & ~0x3fffu) == 0) ? (r >> 6) : (r < 0 ? 0 : 255);
}
static int RzYUVToG(int y, int u, int v) {
  int g = RzMultHi(y, 19077) - RzMultHi(u, 6419) - RzMultHi(v, 13320) + 8708;
  return ((g & ~0x3fffu) == 0) ? (g >> 6) : (g < 0 ? 0 : 255);
}
static int RzYUVToB(int y, int u) {
  int b = RzMultHi(y, 19077) + RzMultHi(u, 33050) - 17685;
  return ((b & ~0x3fffu) == 0) ? (b >> 6) : (b < 0 ? 0 : 255);
}

/* ------------------------------------------------------------------ */
/* Main entry                                                          */

rz_u32* RzVP8Decode(const rz_u8* data, rz_u32 size,
                    int* width, int* height) {
  RzVP8Decoder dec;
  rz_u32* out = NULL;
  const rz_u8* buf = data;
  rz_u32 buf_size = size;
  rz_u32 bits;
  int mb_y, mb_x;

  memset(&dec, 0, sizeof(dec));
  if (buf_size < 10) goto Fail;

  /* Frame tag (paragraph 9.1) */
  bits = (rz_u32)buf[0] | ((rz_u32)buf[1] << 8) | ((rz_u32)buf[2] << 16);
  dec.key_frame = !(bits & 1);
  dec.profile = (int)((bits >> 1) & 7);
  dec.show = (int)((bits >> 4) & 1);
  dec.partition_length = (int)(bits >> 5);
  if (!dec.key_frame) goto Fail;         /* inter frames unsupported */
  if (dec.profile > 3) goto Fail;
  if (!dec.show) goto Fail;
  buf += 3;
  buf_size -= 3;
  if (buf_size < 7) goto Fail;
  if (!(buf[0] == 0x9d && buf[1] == 0x01 && buf[2] == 0x2a)) goto Fail;
  dec.width = (int)(((rz_u32)buf[4] << 8 | buf[3]) & 0x3fff);
  dec.height = (int)(((rz_u32)buf[6] << 8 | buf[5]) & 0x3fff);
  buf += 7;
  buf_size -= 7;
  if (dec.width <= 0 || dec.height <= 0) goto Fail;
  if (dec.width > RZ_WEBP_MAX_DIMENSION || dec.height > RZ_WEBP_MAX_DIMENSION ||
      (rz_u32)dec.width * dec.height > RZ_WEBP_MAX_PIXELS) goto Fail;
  dec.mb_w = (dec.width + 15) >> 4;
  dec.mb_h = (dec.height + 15) >> 4;
  if (dec.partition_length > (int)buf_size) goto Fail;

  RzBoolInit(&dec.br, buf, (rz_u32)dec.partition_length);
  buf += dec.partition_length;
  buf_size -= dec.partition_length;

  RzBoolGetBit(&dec.br, 0x80);  /* colorspace */
  RzBoolGetBit(&dec.br, 0x80);  /* clamp type */
  if (!RzParseSegmentHeader(&dec.br, &dec.seg, &dec.proba)) goto Fail;
  if (!RzParseFilterHeader(&dec.br, &dec.filt, &dec)) goto Fail;
  if (!RzParsePartitions(&dec, buf, buf_size)) goto Fail;
  RzParseQuant(&dec);
  RzBoolGetBit(&dec.br, 0x80);  /* refresh entropy probs: ignored */
  RzParseProba(&dec.br, &dec);
  if (dec.br.eof) {  goto Fail; }

  /* allocations */
  dec.mb_data = (RzMBData*)calloc((size_t)dec.mb_w, sizeof(RzMBData));
  dec.mb_nz = (int*)calloc((size_t)dec.mb_w, sizeof(int));
  dec.mb_nz_dc = (int*)calloc((size_t)dec.mb_w, sizeof(int));
  dec.y_stride = dec.mb_w * 16 + 8;
  dec.uv_stride = dec.mb_w * 8 + 8;
  dec.y_plane = (rz_u8*)calloc((size_t)dec.y_stride * (dec.mb_h * 16 + 2), 1);
  dec.u_plane = (rz_u8*)calloc((size_t)dec.uv_stride * (dec.mb_h * 8 + 2), 1);
  dec.v_plane = (rz_u8*)calloc((size_t)dec.uv_stride * (dec.mb_h * 8 + 2), 1);
  out = (rz_u32*)malloc((size_t)dec.width * dec.height * sizeof(rz_u32));
  if (!dec.mb_data || !dec.mb_nz || !dec.mb_nz_dc ||
      !dec.y_plane || !dec.u_plane || !dec.v_plane || !out) goto Fail;

  /* plane borders: left column 129, top row 127, corner 127 */
  {
    int x, y;
    rz_u8* p;
    p = dec.y_plane;
    for (y = 0; y < dec.mb_h * 16 + 2; ++y) p[y * dec.y_stride] = 129;
    for (x = 0; x < dec.y_stride; ++x) p[x] = 127;
    p = dec.u_plane;
    for (y = 0; y < dec.mb_h * 8 + 2; ++y) p[y * dec.uv_stride] = 129;
    for (x = 0; x < dec.uv_stride; ++x) p[x] = 127;
    p = dec.v_plane;
    for (y = 0; y < dec.mb_h * 8 + 2; ++y) p[y * dec.uv_stride] = 129;
    for (x = 0; x < dec.uv_stride; ++x) p[x] = 127;
  }
  /* point into the bordered area; keep base pointers for free() */
  dec.y_base = dec.y_plane;
  dec.u_base = dec.u_plane;
  dec.v_base = dec.v_plane;
  dec.y_plane += 1 + dec.y_stride;
  dec.u_plane += 1 + dec.uv_stride;
  dec.v_plane += 1 + dec.uv_stride;

  dec.tok_start = dec.parts[0].buf;
  RzPrecomputeFilterStrengths(&dec);
  dec.intra_t = (rz_u8*)malloc((size_t)dec.mb_w * 4);
  if (!dec.intra_t) goto Fail;
  memset(dec.intra_t, RZ_B_DC_PRED, (size_t)dec.mb_w * 4);

  for (mb_y = 0; mb_y < dec.mb_h; ++mb_y) {
    RzBoolReader* token_br = &dec.parts[mb_y & dec.num_parts_minus_one];

    int x;
    /* parse modes for the whole MB row */
    dec.left_nz = 0;
    dec.left_nz_dc = 0;
    memset(dec.intra_l, RZ_B_DC_PRED, sizeof(dec.intra_l));
    for (x = 0; x < dec.mb_w; ++x) {
      RzParseIntraMode(&dec, x);
      if (dec.br.eof) {  goto Fail; }
    }
    /* top modes for the next MB row = bottom 4x4 row of this MB row */
    for (x = 0; x < dec.mb_w; ++x) {
      RzMBData* blk = dec.mb_data + x;
      rz_u8* dst = dec.intra_t + 4 * x;
      if (blk->is_i4x4) {
        memcpy(dst, blk->imodes + 12, 4);
      } else {
        memset(dst, blk->imodes[0], 4);
      }
    }
    /* residuals + reconstruction + filter */
    for (mb_x = 0; mb_x < dec.mb_w; ++mb_x) {
      RzMBData* block = dec.mb_data + mb_x;
      int skip = dec.proba.use_skip_proba ? block->skip : 0;
      if (!skip) {
        RzParseResiduals(&dec, mb_x, token_br);
        if (token_br->eof) {  goto Fail; }
      } else {
        dec.mb_nz[mb_x] = dec.left_nz = 0;
        if (!block->is_i4x4) dec.mb_nz_dc[mb_x] = dec.left_nz_dc = 0;
        block->non_zero_y = 0;
        block->non_zero_uv = 0;
      }
    }
    RzReconstructRow(&dec, mb_y);
    if (dec.filter_type > 0) {
      for (mb_x = 0; mb_x < dec.mb_w; ++mb_x) RzFilterMB(&dec, mb_x, mb_y);
    }
  }

  /* YUV -> ARGB */
  {
    int x, y;
    for (y = 0; y < dec.height; ++y) {
      const rz_u8* yrow = dec.y_plane + (size_t)y * dec.y_stride;
      const rz_u8* urow = dec.u_plane + (size_t)(y / 2) * dec.uv_stride;
      const rz_u8* vrow = dec.v_plane + (size_t)(y / 2) * dec.uv_stride;
      rz_u32* orow = out + (size_t)y * dec.width;
      for (x = 0; x < dec.width; ++x) {
        int yy = yrow[x];
        int u = urow[x / 2];
        int v = vrow[x / 2];
        orow[x] = 0xff000000u |
                  ((rz_u32)RzYUVToR(yy, v) << 16) |
                  ((rz_u32)RzYUVToG(yy, u, v) << 8) |
                  (rz_u32)RzYUVToB(yy, u);
      }
    }
  }

  if (width != NULL) *width = dec.width;
  if (height != NULL) *height = dec.height;
  free(dec.mb_data);
  free(dec.mb_nz);
  free(dec.mb_nz_dc);
  free(dec.intra_t);
  free(dec.y_base);
  free(dec.u_base);
  free(dec.v_base);
  return out;

 Fail:
  free(dec.mb_data);
  free(dec.mb_nz);
  free(dec.mb_nz_dc);
  free(dec.intra_t);
  free(dec.y_base);
  free(dec.u_base);
  free(dec.v_base);
  free(out);
  return NULL;
}
