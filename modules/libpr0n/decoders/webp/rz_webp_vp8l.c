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

/* VP8L (lossless WebP) decoder, strict C89, no SIMD. The bitstream layout
 * and algorithms follow the WebP lossless specification; see also
 * RFC 6386. */

#include "rz_webp_internal.h"

/* ------------------------------------------------------------------ */
/* LSB-first bit reader                                                */

void RzLBitReaderInit(RzLBitReader* br, const rz_u8* buf, rz_u32 len) {
  br->buf = buf;
  br->len = len;
  br->bit_pos = 0;
  br->eos = 0;
}

rz_u32 RzLReadBits(RzLBitReader* br, int n) {
  rz_u32 val = 0;
  int i;
  if (br->eos || n < 0 || n > 24) {
    br->eos = 1;
    return 0;
  }
  if ((rz_u32)n > br->len * 8 - br->bit_pos) {
    br->eos = 1;
    return 0;
  }
  for (i = 0; i < n; ++i) {
    rz_u32 pos = br->bit_pos + (rz_u32)i;
    val |= (rz_u32)((br->buf[pos >> 3] >> (pos & 7)) & 1) << i;
  }
  br->bit_pos += (rz_u32)n;
  return val;
}

int RzLReadBit(RzLBitReader* br) {
  rz_u32 pos;
  if (br->eos || br->bit_pos >= br->len * 8) {
    br->eos = 1;
    return 0;
  }
  pos = br->bit_pos++;
  return (br->buf[pos >> 3] >> (pos & 7)) & 1;
}

/* ------------------------------------------------------------------ */
/* Canonical Huffman decoding                                          */

int RzHuffBuild(RzHuffTree* tree, const rz_s32* code_lengths, int alphabet_size) {
  int len, sym;
  rz_s32 code;
  int total = 0;
  memset(tree->count, 0, sizeof(tree->count));
  memset(tree->first, 0, sizeof(tree->first));
  memset(tree->offset, 0, sizeof(tree->offset));
  for (sym = 0; sym < alphabet_size; ++sym) {
    rz_s32 l = code_lengths[sym];
    if (l < 0 || l > RZ_HUFF_MAX_BITS) return 0;
    if (l > 0) {
      tree->count[l]++;
      total++;
    }
  }
  if (total == 0) return 0;
  tree->num_symbols = total;
  if (total == 1) {
    for (sym = 0; sym < alphabet_size; ++sym)
      if (code_lengths[sym] > 0) { tree->single = sym; return 1; }
    return 0;
  }
  /* Canonical code assignment + over-subscription check. */
  code = 0;
  tree->offset[0] = 0;
  for (len = 1; len <= RZ_HUFF_MAX_BITS; ++len) {
    tree->first[len] = code;
    tree->offset[len + 1] = tree->offset[len] + tree->count[len];
    if (code + tree->count[len] > (1L << len)) return 0;
    code = (code + tree->count[len]) << 1;
  }
  for (sym = 0; sym < alphabet_size; ++sym) {
    rz_s32 l = code_lengths[sym];
    if (l > 0) tree->sorted[tree->offset[l]++] = (rz_u16)sym;
  }
  /* offset[] was consumed; rebuild it for decoding. */
  {
    int off = 0;
    for (len = 1; len <= RZ_HUFF_MAX_BITS; ++len) {
      tree->offset[len] = (rz_u16)off;
      off += tree->count[len];
    }
  }
  return 1;
}

int RzHuffDecode(const RzHuffTree* tree, RzLBitReader* br) {
  int len, code = 0;
  if (tree->num_symbols == 1) return tree->single;  /* zero-bit code */
  for (len = 1; len <= RZ_HUFF_MAX_BITS; ++len) {
    int bit = RzLReadBit(br);
    if (br->eos) return -1;
    code = (code << 1) | bit;
    if (tree->count[len] != 0 &&
        code >= tree->first[len] &&
        code < tree->first[len] + tree->count[len]) {
      return tree->sorted[tree->offset[len] + (code - tree->first[len])];
    }
  }
  return -1;
}

/* ------------------------------------------------------------------ */
/* VP8L decoder state                                                  */

#define RZ_NUM_LITERAL_CODES   256
#define RZ_NUM_LENGTH_CODES    24
#define RZ_NUM_DISTANCE_CODES  40
#define RZ_NUM_CODE_LENGTH_CODES 19
#define RZ_MAX_CACHE_BITS      11
#define RZ_NUM_TRANSFORMS      4

enum { RZ_GREEN = 0, RZ_RED = 1, RZ_BLUE = 2, RZ_ALPHA = 3, RZ_DIST = 4 };

static const rz_u16 RzAlphabetSize[5] = {
  RZ_NUM_LITERAL_CODES + RZ_NUM_LENGTH_CODES,
  RZ_NUM_LITERAL_CODES, RZ_NUM_LITERAL_CODES, RZ_NUM_LITERAL_CODES,
  RZ_NUM_DISTANCE_CODES
};

static const rz_u8 RzCodeLengthCodeOrder[RZ_NUM_CODE_LENGTH_CODES] = {
  17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
};

static const rz_u8 RzCodeLengthExtraBits[3] = { 2, 3, 7 };
static const rz_u8 RzCodeLengthRepeatOffsets[3] = { 3, 3, 11 };

#define RZ_CODE_TO_PLANE_CODES 120
static const rz_u8 RzCodeToPlane[RZ_CODE_TO_PLANE_CODES] = {
  0x18, 0x07, 0x17, 0x19, 0x28, 0x06, 0x27, 0x29, 0x16, 0x1a,
  0x26, 0x2a, 0x38, 0x05, 0x37, 0x39, 0x15, 0x1b, 0x36, 0x3a,
  0x25, 0x2b, 0x48, 0x04, 0x47, 0x49, 0x14, 0x1c, 0x35, 0x3b,
  0x46, 0x4a, 0x24, 0x2c, 0x58, 0x45, 0x4b, 0x34, 0x3c, 0x03,
  0x57, 0x59, 0x13, 0x1d, 0x56, 0x5a, 0x23, 0x2d, 0x44, 0x4c,
  0x55, 0x5b, 0x33, 0x3d, 0x68, 0x02, 0x67, 0x69, 0x12, 0x1e,
  0x66, 0x6a, 0x22, 0x2e, 0x54, 0x5c, 0x43, 0x4d, 0x65, 0x6b,
  0x32, 0x3e, 0x78, 0x01, 0x77, 0x79, 0x53, 0x5d, 0x11, 0x1f,
  0x64, 0x6c, 0x42, 0x4e, 0x76, 0x7a, 0x21, 0x2f, 0x75, 0x7b,
  0x31, 0x3f, 0x63, 0x6d, 0x52, 0x5e, 0x00, 0x74, 0x7c, 0x41,
  0x4f, 0x10, 0x20, 0x62, 0x6e, 0x30, 0x73, 0x7d, 0x51, 0x5f,
  0x40, 0x72, 0x7e, 0x61, 0x6f, 0x50, 0x71, 0x7f, 0x60, 0x70
};

typedef struct {
  RzHuffTree trees[5];
} RzHTreeGroup;

typedef struct {
  int type;       /* 0=predictor 1=cross-color 2=subtract-green 3=color-indexing */
  int bits;
  int xsize, ysize;
  rz_u32* data;   /* palette or per-tile predictor/color codes */
} RzTransform;

typedef struct {
  int color_cache_bits;
  rz_u32* color_cache;      /* NULL when color_cache_bits == 0 */
  int huffman_subsample_bits;
  int huffman_xsize;
  int huffman_mask;
  rz_u32* huffman_image;    /* NULL when no meta-huffman */
  int num_htree_groups;
  RzHTreeGroup* htree_groups;
} RzVP8LMeta;

typedef struct {
  RzLBitReader br;
  RzVP8LMeta meta;
  RzTransform transforms[RZ_NUM_TRANSFORMS];
  int next_transform;
  rz_u32 transforms_seen;
  int width, height;      /* level-0 dimensions (transform_xsize/ysize) */
  int final_width;        /* width before color-indexing subsample */
} RzVP8LDecoder;

static int RzSubSampleSize(int size, int sampling_bits) {
  return (size + (1 << sampling_bits) - 1) >> sampling_bits;
}

/* ------------------------------------------------------------------ */
/* Pixel arithmetic helpers (per-channel, mod 256)                     */

static rz_u32 RzAddPixels(rz_u32 a, rz_u32 b) {
  rz_u32 ag = (a & 0xff00ff00u) + (b & 0xff00ff00u);
  rz_u32 rb = (a & 0x00ff00ffu) + (b & 0x00ff00ffu);
  return (ag & 0xff00ff00u) | (rb & 0x00ff00ffu);
}

static rz_u32 RzAverage2(rz_u32 a, rz_u32 b) {
  return (((a ^ b) & 0xfefefefeu) >> 1) + (a & b);
}

static rz_u32 RzAverage3(rz_u32 a, rz_u32 b, rz_u32 c) {
  return RzAverage2(RzAverage2(a, c), b);
}

static rz_u32 RzAverage4(rz_u32 a, rz_u32 b, rz_u32 c, rz_u32 d) {
  return RzAverage2(RzAverage2(a, b), RzAverage2(c, d));
}

static rz_u32 RzClip255(rz_u32 a) {
  if (a < 256) return a;
  return ~a >> 24;  /* 0 when negative, 255 when positive */
}

static int RzSub3(int a, int b, int c) {
  int pb = b - c;
  int pa = a - c;
  pb = pb < 0 ? -pb : pb;
  pa = pa < 0 ? -pa : pa;
  return pb - pa;
}

static rz_u32 RzSelect(rz_u32 a, rz_u32 b, rz_u32 c) {
  int pa_minus_pb =
      RzSub3((int)(a >> 24), (int)(b >> 24), (int)(c >> 24)) +
      RzSub3((int)((a >> 16) & 0xff), (int)((b >> 16) & 0xff), (int)((c >> 16) & 0xff)) +
      RzSub3((int)((a >> 8) & 0xff), (int)((b >> 8) & 0xff), (int)((c >> 8) & 0xff)) +
      RzSub3((int)(a & 0xff), (int)(b & 0xff), (int)(c & 0xff));
  return (pa_minus_pb <= 0) ? a : b;
}

static int RzAddSubFull(int a, int b, int c) {
  return (int)RzClip255((rz_u32)(a + b - c));
}

static rz_u32 RzClampedAddSubtractFull(rz_u32 c0, rz_u32 c1, rz_u32 c2) {
  int a = RzAddSubFull((int)(c0 >> 24), (int)(c1 >> 24), (int)(c2 >> 24));
  int r = RzAddSubFull((int)((c0 >> 16) & 0xff), (int)((c1 >> 16) & 0xff), (int)((c2 >> 16) & 0xff));
  int g = RzAddSubFull((int)((c0 >> 8) & 0xff), (int)((c1 >> 8) & 0xff), (int)((c2 >> 8) & 0xff));
  int b = RzAddSubFull((int)(c0 & 0xff), (int)(c1 & 0xff), (int)(c2 & 0xff));
  return ((rz_u32)a << 24) | ((rz_u32)r << 16) | ((rz_u32)g << 8) | (rz_u32)b;
}

static int RzAddSubHalf(int a, int b) {
  return (int)RzClip255((rz_u32)(a + (a - b) / 2));
}

static rz_u32 RzClampedAddSubtractHalf(rz_u32 c0, rz_u32 c1, rz_u32 c2) {
  rz_u32 ave = RzAverage2(c0, c1);
  int a = RzAddSubHalf((int)(ave >> 24), (int)(c2 >> 24));
  int r = RzAddSubHalf((int)((ave >> 16) & 0xff), (int)((c2 >> 16) & 0xff));
  int g = RzAddSubHalf((int)((ave >> 8) & 0xff), (int)((c2 >> 8) & 0xff));
  int b = RzAddSubHalf((int)(ave & 0xff), (int)(c2 & 0xff));
  return ((rz_u32)a << 24) | ((rz_u32)r << 16) | ((rz_u32)g << 8) | (rz_u32)b;
}

/* ------------------------------------------------------------------ */
/* Color cache                                                         */

static rz_u32 RzColorCacheHash(rz_u32 argb, int shift) {
  return (argb * 0x1e35a7bdu) >> shift;
}

/* ------------------------------------------------------------------ */
/* Copy length / distance decoding                                     */

static int RzGetCopyDistance(int symbol, RzLBitReader* br) {
  int extra_bits, offset;
  if (symbol < 4) return symbol + 1;
  extra_bits = (symbol - 2) >> 1;
  offset = (2 + (symbol & 1)) << extra_bits;
  return offset + (int)RzLReadBits(br, extra_bits) + 1;
}

static int RzPlaneCodeToDistance(int xsize, int plane_code) {
  if (plane_code > RZ_CODE_TO_PLANE_CODES) {
    return plane_code - RZ_CODE_TO_PLANE_CODES;
  } else {
    int dist_code = RzCodeToPlane[plane_code - 1];
    int yoffset = dist_code >> 4;
    int xoffset = 8 - (dist_code & 0xf);
    int dist = yoffset * xsize + xoffset;
    return (dist >= 1) ? dist : 1;
  }
}

/* ------------------------------------------------------------------ */
/* Huffman code reading                                                */

static int RzReadHuffmanCodeLengths(RzVP8LDecoder* dec,
                                    const rz_s32* clcl,
                                    int num_symbols,
                                    rz_s32* code_lengths) {
  RzLBitReader* br = &dec->br;
  RzHuffTree tree;
  rz_s32 clcl_lens[RZ_NUM_CODE_LENGTH_CODES];
  int symbol, max_symbol, prev_code_len = 8;
  int i;
  for (i = 0; i < RZ_NUM_CODE_LENGTH_CODES; ++i) clcl_lens[i] = clcl[i];
  if (!RzHuffBuild(&tree, clcl_lens, RZ_NUM_CODE_LENGTH_CODES)) return 0;
  if (RzLReadBits(br, 1)) {
    int length_nbits = 2 + 2 * (int)RzLReadBits(br, 3);
    max_symbol = 2 + (int)RzLReadBits(br, length_nbits);
    if (max_symbol > num_symbols) return 0;
  } else {
    max_symbol = num_symbols;
  }
  symbol = 0;
  while (symbol < num_symbols) {
    int code_len;
    if (max_symbol-- == 0) break;
    code_len = RzHuffDecode(&tree, br);
    if (code_len < 0) return 0;
    if (code_len < 16) {
      code_lengths[symbol++] = code_len;
      if (code_len != 0) prev_code_len = code_len;
    } else {
      int use_prev = (code_len == 16);
      int slot = code_len - 16;
      int extra_bits = RzCodeLengthExtraBits[slot];
      int repeat_offset = RzCodeLengthRepeatOffsets[slot];
      int repeat = (int)RzLReadBits(br, extra_bits) + repeat_offset;
      int length;
      if (symbol + repeat > num_symbols) return 0;
      length = use_prev ? prev_code_len : 0;
      while (repeat-- > 0) code_lengths[symbol++] = length;
    }
  }
  return !br->eos;
}

/* Reads one Huffman code definition; if tree_out is NULL the code is
 * validated but discarded. */
static int RzReadHuffmanCode(int alphabet_size, RzVP8LDecoder* dec,
                             rz_s32* code_lengths, RzHuffTree* tree_out) {
  RzLBitReader* br = &dec->br;
  int simple_code = (int)RzLReadBits(br, 1);
  int i;
  for (i = 0; i < alphabet_size; ++i) code_lengths[i] = 0;
  if (simple_code) {
    int num_symbols = (int)RzLReadBits(br, 1) + 1;
    int first_symbol_len_code = (int)RzLReadBits(br, 1);
    int symbol = (int)RzLReadBits(br, (first_symbol_len_code == 0) ? 1 : 8);
    if (symbol >= alphabet_size) return 0;
    code_lengths[symbol] = 1;
    if (num_symbols == 2) {
      symbol = (int)RzLReadBits(br, 8);
      if (symbol >= alphabet_size) return 0;
      code_lengths[symbol] = 1;
    }
  } else {
    rz_s32 clcl[RZ_NUM_CODE_LENGTH_CODES];
    int num_codes = (int)RzLReadBits(br, 4) + 4;
    for (i = 0; i < RZ_NUM_CODE_LENGTH_CODES; ++i) clcl[i] = 0;
    if (num_codes > RZ_NUM_CODE_LENGTH_CODES) return 0;
    for (i = 0; i < num_codes; ++i) {
      clcl[RzCodeLengthCodeOrder[i]] = (rz_s32)RzLReadBits(br, 3);
    }
    if (!RzReadHuffmanCodeLengths(dec, clcl, alphabet_size, code_lengths))
      return 0;
  }
  if (br->eos) return 0;
  if (tree_out != NULL) {
    if (!RzHuffBuild(tree_out, code_lengths, alphabet_size)) return 0;
  } else {
    RzHuffTree tmp;
    if (!RzHuffBuild(&tmp, code_lengths, alphabet_size)) return 0;
  }
  return 1;
}

static int RzDecodeImageStream(int xsize, int ysize, int is_level0,
                               RzVP8LDecoder* dec, rz_u32** decoded_data);

static int RzReadHuffmanCodes(RzVP8LDecoder* dec, int xsize, int ysize,
                              int color_cache_bits, int allow_recursion) {
  RzLBitReader* br = &dec->br;
  RzVP8LMeta* meta = &dec->meta;
  rz_u32* huffman_image = NULL;
  int num_htree_groups_max = 1;
  int num_htree_groups = 1;
  int* mapping = NULL;
  rz_s32 code_lengths[256 + 24 + 2048];
  int i, j;

  if (allow_recursion && RzLReadBits(br, 1)) {
    int huffman_precision = (int)RzLReadBits(br, 3) + 2;
    int huffman_xsize = RzSubSampleSize(xsize, huffman_precision);
    int huffman_ysize = RzSubSampleSize(ysize, huffman_precision);
    int huffman_pixs = huffman_xsize * huffman_ysize;
    if (huffman_xsize <= 0 || huffman_ysize <= 0 ||
        huffman_pixs > RZ_WEBP_MAX_PIXELS) {
      return 0;
    }
    if (!RzDecodeImageStream(huffman_xsize, huffman_ysize, 0, dec,
                             &huffman_image)) {
      return 0;
    }
    meta->huffman_subsample_bits = huffman_precision;
    for (i = 0; i < huffman_pixs; ++i) {
      int group = (int)((huffman_image[i] >> 8) & 0xffff);
      huffman_image[i] = (rz_u32)group;
      if (group >= num_htree_groups_max) num_htree_groups_max = group + 1;
    }
    if (num_htree_groups_max > 1000 || num_htree_groups_max > xsize * ysize) {
      mapping = (int*)malloc((size_t)num_htree_groups_max * sizeof(int));
      if (mapping == NULL) { free(huffman_image); return 0; }
      for (i = 0; i < num_htree_groups_max; ++i) mapping[i] = -1;
      num_htree_groups = 0;
      for (i = 0; i < huffman_pixs; ++i) {
        int* mapped = &mapping[huffman_image[i]];
        if (*mapped == -1) *mapped = num_htree_groups++;
        huffman_image[i] = (rz_u32)*mapped;
      }
    } else {
      num_htree_groups = num_htree_groups_max;
    }
  }
  if (br->eos) { free(huffman_image); free(mapping); return 0; }

  meta->huffman_image = huffman_image;
  meta->num_htree_groups = num_htree_groups;
  meta->htree_groups =
      (RzHTreeGroup*)calloc((size_t)num_htree_groups, sizeof(RzHTreeGroup));
  if (meta->htree_groups == NULL) {
    free(huffman_image); free(mapping);
    meta->huffman_image = NULL;
    return 0;
  }

  for (i = 0; i < num_htree_groups_max; ++i) {
    int discard = (mapping != NULL && mapping[i] == -1);
    RzHTreeGroup* group =
        discard ? NULL : &meta->htree_groups[mapping == NULL ? i : mapping[i]];
    for (j = 0; j < 5; ++j) {
      int alphabet_size = RzAlphabetSize[j];
      if (j == RZ_GREEN && color_cache_bits > 0)
        alphabet_size += 1 << color_cache_bits;
      if (!RzReadHuffmanCode(alphabet_size, dec, code_lengths,
                             discard ? NULL : &group->trees[j])) {
        free(mapping);
        return 0;
      }
    }
  }
  free(mapping);
  return 1;
}

/* ------------------------------------------------------------------ */
/* Transforms                                                          */

static int RzExpandColorMap(int num_colors, RzTransform* transform) {
  int i;
  int final_num_colors = 1 << (8 >> transform->bits);
  rz_u32* new_map = (rz_u32*)calloc((size_t)final_num_colors, sizeof(rz_u32));
  rz_u8* data;
  rz_u8* new_data;
  if (new_map == NULL) return 0;
  data = (rz_u8*)transform->data;
  new_data = (rz_u8*)new_map;
  new_map[0] = transform->data[0];
  for (i = 4; i < 4 * num_colors; ++i) {
    new_data[i] = (rz_u8)(data[i] + new_data[i - 4]);
  }
  for (; i < 4 * final_num_colors; ++i) {
    new_data[i] = 0;
  }
  free(transform->data);
  transform->data = new_map;
  return 1;
}

static int RzReadTransform(int* xsize, int ysize, RzVP8LDecoder* dec) {
  RzLBitReader* br = &dec->br;
  RzTransform* transform = &dec->transforms[dec->next_transform];
  int type = (int)RzLReadBits(br, 2);
  int ok = 1;

  if (dec->transforms_seen & (1u << type)) return 0;  /* duplicate */
  dec->transforms_seen |= 1u << type;

  transform->type = type;
  transform->xsize = *xsize;
  transform->ysize = ysize;
  transform->data = NULL;
  dec->next_transform++;
  if (dec->next_transform > RZ_NUM_TRANSFORMS) return 0;

  switch (type) {
    case 0:  /* predictor */
    case 1:  /* cross color */
      transform->bits = (int)RzLReadBits(br, 3) + 2;
      ok = RzDecodeImageStream(RzSubSampleSize(transform->xsize, transform->bits),
                               RzSubSampleSize(transform->ysize, transform->bits),
                               0, dec, &transform->data);
      break;
    case 3: {  /* color indexing */
      int num_colors = (int)RzLReadBits(br, 8) + 1;
      int bits = (num_colors > 16) ? 0 : (num_colors > 4) ? 1
                 : (num_colors > 2) ? 2 : 3;
      *xsize = RzSubSampleSize(transform->xsize, bits);
      transform->bits = bits;
      ok = RzDecodeImageStream(num_colors, 1, 0, dec, &transform->data);
      ok = ok && RzExpandColorMap(num_colors, transform);
      break;
    }
    case 2:  /* subtract green */
      break;
    default:
      return 0;
  }
  return ok && !br->eos;
}

/* ------------------------------------------------------------------ */
/* Inverse transforms                                                  */

static void RzPredAdd0(const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int x;
  (void)upper;
  for (x = 0; x < n; ++x) out[x] = RzAddPixels(in[x], 0xff000000u);
}
static void RzPredAdd2(const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) out[i] = RzAddPixels(in[i], upper[i]);
}
static void RzPredAdd3(const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) out[i] = RzAddPixels(in[i], upper[i + 1]);
}
static void RzPredAdd4(const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) out[i] = RzAddPixels(in[i], upper[i - 1]);
}
/* The predictor functions below follow libwebp semantics where the
 * "left" pixel of the first output pixel of a run is out[-1]. To keep
 * things simple we pass the left pixel explicitly. */

typedef void (*RzPredAdd)(rz_u32 left, const rz_u32* in, const rz_u32* upper,
                          int n, rz_u32* out);

static void RzPA0(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  (void)left; (void)upper; RzPredAdd0(in, upper, n, out);
}
static void RzPA1(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  (void)upper;
  for (i = 0; i < n; ++i) out[i] = left = RzAddPixels(in[i], left);
}
static void RzPA2(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  (void)left; RzPredAdd2(in, upper, n, out);
}
static void RzPA3(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  (void)left; RzPredAdd3(in, upper, n, out);
}
static void RzPA4(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  (void)left; RzPredAdd4(in, upper, n, out);
}
/* Note: within a run, the "left" pixel of run-pixel i is out[i-1]
 * (out[-1] for the first pixel), matching libwebp's predictor macro. */
static void RzPA5(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzAverage3(l, upper[i], upper[i + 1]));
  }
}
static void RzPA6(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzAverage2(l, upper[i - 1]));
  }
}
static void RzPA7(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzAverage2(l, upper[i]));
  }
}
static void RzPA8(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  (void)left;
  for (i = 0; i < n; ++i)
    out[i] = RzAddPixels(in[i], RzAverage2(upper[i - 1], upper[i]));
}
static void RzPA9(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  (void)left;
  for (i = 0; i < n; ++i)
    out[i] = RzAddPixels(in[i], RzAverage2(upper[i], upper[i + 1]));
}
static void RzPA10(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzAverage4(l, upper[i - 1], upper[i], upper[i + 1]));
  }
}
static void RzPA11(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzSelect(upper[i], l, upper[i - 1]));
  }
}
static void RzPA12(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzClampedAddSubtractFull(l, upper[i], upper[i - 1]));
  }
}
static void RzPA13(rz_u32 left, const rz_u32* in, const rz_u32* upper, int n, rz_u32* out) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 l = (i == 0) ? left : out[i - 1];
    out[i] = RzAddPixels(in[i], RzClampedAddSubtractHalf(l, upper[i], upper[i - 1]));
  }
}

static const RzPredAdd RzPredictorsAdd[14] = {
  RzPA0, RzPA1, RzPA2, RzPA3, RzPA4, RzPA5, RzPA6, RzPA7,
  RzPA8, RzPA9, RzPA10, RzPA11, RzPA12, RzPA13
};

static void RzPredictorInverse(const RzTransform* t, int y_start, int y_end,
                               const rz_u32* in, rz_u32* out) {
  int width = t->xsize;
  int y;
  if (y_start == 0) {
    /* First row: pixel 0 uses mode 0, the rest use mode 1 (left). */
    rz_u32 left;
    out[0] = RzAddPixels(in[0], 0xff000000u);
    left = out[0];
    for (y = 1; y < width; ++y) {
      out[y] = left = RzAddPixels(in[y], left);
    }
    in += width;
    out += width;
    y_start = 1;
  }
  {
    int tile_width = 1 << t->bits;
    int mask = tile_width - 1;
    int tiles_per_row = RzSubSampleSize(width, t->bits);
    const rz_u32* pred_mode_base = t->data + (y_start >> t->bits) * tiles_per_row;
    for (y = y_start; y < y_end; ++y) {
      const rz_u32* pred_mode_src = pred_mode_base;
      int x = 1;
      rz_u32 left;
      /* First pixel of the row uses mode 2 (top). */
      out[0] = RzAddPixels(in[0], out[-width]);
      left = out[0];
      while (x < width) {
        RzPredAdd func = RzPredictorsAdd[((*pred_mode_src++) >> 8) & 0xf];
        int x_end = (x & ~mask) + tile_width;
        if (x_end > width) x_end = width;
        func(left, in + x, out + x - width, x_end - x, out + x);
        left = out[x_end - 1];
        x = x_end;
      }
      in += width;
      out += width;
      /* advance when the *next* row starts a new tile row */
      if (((y + 1) & mask) == 0) pred_mode_base += tiles_per_row;
    }
  }
}

static void RzAddGreenToBlueAndRed(const rz_u32* src, int n, rz_u32* dst) {
  int i;
  for (i = 0; i < n; ++i) {
    rz_u32 argb = src[i];
    rz_u32 green = (argb >> 8) & 0xff;
    rz_u32 red_blue = (argb & 0x00ff00ffu) + ((green << 16) | green);
    red_blue &= 0x00ff00ffu;
    dst[i] = (argb & 0xff00ff00u) | red_blue;
  }
}

static int RzColorTransformDelta(rz_s8 color_pred, rz_s8 color) {
  return ((int)color_pred * color) >> 5;
}

static void RzColorSpaceInverse(const RzTransform* t, int y_start, int y_end,
                                const rz_u32* src, rz_u32* dst) {
  int width = t->xsize;
  int tile_width = 1 << t->bits;
  int mask = tile_width - 1;
  int tiles_per_row = RzSubSampleSize(width, t->bits);
  int y = y_start;
  const rz_u32* pred_row = t->data + (y >> t->bits) * tiles_per_row;
  while (y < y_end) {
    const rz_u32* pred = pred_row;
    int x = 0;
    while (x < width) {
      rz_u32 color_code = *pred++;
      int g2r = (int)(rz_s8)(color_code & 0xff);
      int g2b = (int)(rz_s8)((color_code >> 8) & 0xff);
      int r2b = (int)(rz_s8)((color_code >> 16) & 0xff);
      int x_end = (x & ~mask) + tile_width;
      int i;
      if (x_end > width) x_end = width;
      for (i = x; i < x_end; ++i) {
        rz_u32 argb = src[i];
        int green = (int)(rz_s8)(argb >> 8);
        int new_red = (int)(argb >> 16) & 0xff;
        int new_blue = (int)(argb & 0xff);
        new_red += RzColorTransformDelta((rz_s8)g2r, (rz_s8)green);
        new_red &= 0xff;
        new_blue += RzColorTransformDelta((rz_s8)g2b, (rz_s8)green);
        new_blue += RzColorTransformDelta((rz_s8)r2b, (rz_s8)new_red);
        new_blue &= 0xff;
        dst[i] = (argb & 0xff00ff00u) | ((rz_u32)new_red << 16) | (rz_u32)new_blue;
      }
      x = x_end;
    }
    src += width;
    dst += width;
    ++y;
    if ((y & mask) == 0) pred_row += tiles_per_row;
  }
}

static void RzColorIndexInverse(const RzTransform* t, int y_start, int y_end,
                                const rz_u32* src, int src_width,
                                rz_u32* dst) {
  int bits_per_pixel = 8 >> t->bits;
  int width = t->xsize;
  const rz_u32* color_map = t->data;
  int y, x;
  if (bits_per_pixel < 8) {
    int pixels_per_byte = 1 << t->bits;
    int count_mask = pixels_per_byte - 1;
    rz_u32 bit_mask = (1u << bits_per_pixel) - 1;
    for (y = y_start; y < y_end; ++y) {
      rz_u32 packed = 0;
      int xr = 0;
      for (x = 0; x < width; ++x) {
        /* Packed indices are stored in the green byte of each word. */
        if ((x & count_mask) == 0) packed = (src[xr++] >> 8) & 0xff;
        dst[x] = color_map[packed & bit_mask];
        packed >>= bits_per_pixel;
      }
      src += src_width;
      dst += width;
    }
  } else {
    for (y = y_start; y < y_end; ++y) {
      for (x = 0; x < width; ++x) {
        dst[x] = color_map[(src[x] >> 8) & 0xff];
      }
      src += src_width;
      dst += width;
    }
  }
}


static int RzVP8LCheckDims(int w, int h, size_t* out_bytes) {
  rz_u32 uw, uh, pixels;
  if (w <= 0 || h <= 0 ||
      w > RZ_WEBP_MAX_DIMENSION || h > RZ_WEBP_MAX_DIMENSION) {
    return 0;
  }
  uw = (rz_u32)w;
  uh = (rz_u32)h;
  if (uw > (rz_u32)RZ_WEBP_MAX_PIXELS / uh) {
    return 0;
  }
  pixels = uw * uh;
  if (pixels > ((rz_u32)0xffffffffu) / (rz_u32)sizeof(rz_u32)) {
    return 0;
  }
  if (out_bytes != NULL) {
    *out_bytes = (size_t)pixels * sizeof(rz_u32);
  }
  return 1;
}

static void RzCacheFlush(RzVP8LMeta* meta, rz_u32** last_cached, rz_u32* src) {
  if (meta->color_cache != NULL && meta->color_cache_bits > 0 &&
      meta->color_cache_bits <= RZ_MAX_CACHE_BITS) {
    while (*last_cached < src) {
      rz_u32 v = **last_cached;
      (*last_cached)++;
      meta->color_cache[RzColorCacheHash(v, 32 - meta->color_cache_bits)] = v;
    }
  }
}

/* ------------------------------------------------------------------ */
/* Main pixel decode loop                                              */

static const RzHTreeGroup* RzGetHtreeGroupForPos(const RzVP8LMeta* meta,
                                                 int x, int y) {
  if (meta->huffman_image == NULL) return &meta->htree_groups[0];
  {
    int index = (y >> meta->huffman_subsample_bits) * meta->huffman_xsize +
                (x >> meta->huffman_subsample_bits);
    return &meta->htree_groups[meta->huffman_image[index]];
  }
}

static int RzDecodeImageData(RzVP8LDecoder* dec, rz_u32* data,
                             int width, int height) {
  RzLBitReader* br = &dec->br;
  RzVP8LMeta* meta = &dec->meta;
  rz_u32* src = data;
  rz_u32* const src_end = data + (size_t)width * height;
  rz_u32* last_cached = data;
  const RzHTreeGroup* group = RzGetHtreeGroupForPos(meta, 0, 0);
  const int mask = meta->huffman_mask;
  int col = 0, row = 0;
  int len_code_limit = RZ_NUM_LITERAL_CODES + RZ_NUM_LENGTH_CODES;
  int color_cache_limit = len_code_limit + (1 << meta->color_cache_bits);
  rz_u32* color_cache = meta->color_cache;

  while (src < src_end) {
    int code;
    if ((col & mask) == 0) group = RzGetHtreeGroupForPos(meta, col, row);
    code = RzHuffDecode(&group->trees[RZ_GREEN], br);
    if (code < 0) return 0;
    if (code < RZ_NUM_LITERAL_CODES) {  /* literal */
      int red = RzHuffDecode(&group->trees[RZ_RED], br);
      int blue = RzHuffDecode(&group->trees[RZ_BLUE], br);
      int alpha = RzHuffDecode(&group->trees[RZ_ALPHA], br);
      if (red < 0 || blue < 0 || alpha < 0) return 0;
      *src = ((rz_u32)alpha << 24) | ((rz_u32)red << 16) |
             ((rz_u32)code << 8) | (rz_u32)blue;
      ++src; ++col;
      if (col >= width) {
        col = 0; ++row;
      RzCacheFlush(meta, &last_cached, src);
      }
    } else if (code < len_code_limit) {  /* backward reference */
      int length_sym = code - RZ_NUM_LITERAL_CODES;
      int length = RzGetCopyDistance(length_sym, br);
      int dist_symbol = RzHuffDecode(&group->trees[RZ_DIST], br);
      int dist_code, dist;
      if (dist_symbol < 0) return 0;
      dist_code = RzGetCopyDistance(dist_symbol, br);
      dist = RzPlaneCodeToDistance(width, dist_code);
      if (br->eos) return 0;
      if (src - data < dist || src_end - src < length) return 0;
      {
        rz_u32* from = src - dist;
        int i;
        for (i = 0; i < length; ++i) src[i] = from[i];
      }
      src += length;
      col += length;
      while (col >= width) {
        col -= width;
        ++row;
      }
      RzCacheFlush(meta, &last_cached, src);
    } else if (code < color_cache_limit) {  /* color cache */
      int key = code - len_code_limit;
      RzCacheFlush(meta, &last_cached, src);
      *src = color_cache[key];
      ++src; ++col;
      if (col >= width) {
        col = 0; ++row;
      RzCacheFlush(meta, &last_cached, src);
      }
    } else {
      return 0;
    }
  }
  return !br->eos;
}

/* ------------------------------------------------------------------ */
/* Top-level stream decoding (recursive for transforms/meta-huffman)  */

static void RzClearMeta(RzVP8LMeta* meta) {
  free(meta->huffman_image);
  free(meta->htree_groups);
  free(meta->color_cache);
  meta->huffman_image = NULL;
  meta->htree_groups = NULL;
  meta->color_cache = NULL;
  meta->color_cache_bits = 0;
  meta->num_htree_groups = 0;
  meta->huffman_subsample_bits = 0;
  meta->huffman_xsize = 0;
  meta->huffman_mask = 0;
}

static int RzDecodeImageStream(int xsize, int ysize, int is_level0,
                               RzVP8LDecoder* dec, rz_u32** decoded_data) {
  int ok = 1;
  int transform_xsize = xsize;
  int transform_ysize = ysize;
  RzLBitReader* br = &dec->br;
  RzVP8LMeta* meta = &dec->meta;
  rz_u32* data = NULL;
  size_t data_bytes = 0;
  int color_cache_bits = 0;

  RzClearMeta(meta);

  if (is_level0) {
    while (ok && RzLReadBits(br, 1)) {
      ok = RzReadTransform(&transform_xsize, transform_ysize, dec);
    }
    if (br->eos) ok = 0;
  }

  if (ok && RzLReadBits(br, 1)) {
    color_cache_bits = (int)RzLReadBits(br, 4);
    ok = (color_cache_bits >= 1 && color_cache_bits <= RZ_MAX_CACHE_BITS);
  }

  ok = ok && RzReadHuffmanCodes(dec, transform_xsize, transform_ysize,
                                color_cache_bits, is_level0);
  if (!ok) goto End;

  free(meta->color_cache);
  meta->color_cache = NULL;
  meta->color_cache_bits = color_cache_bits;
  if (color_cache_bits > 0) {
    meta->color_cache =
        (rz_u32*)calloc((size_t)1 << color_cache_bits, sizeof(rz_u32));
    if (meta->color_cache == NULL) { ok = 0; goto End; }
  }
  meta->huffman_xsize = RzSubSampleSize(transform_xsize, meta->huffman_subsample_bits);
  meta->huffman_mask = (meta->huffman_subsample_bits == 0)
                       ? ~0 : (1 << meta->huffman_subsample_bits) - 1;

  if (!RzVP8LCheckDims(transform_xsize, transform_ysize, &data_bytes)) {
    ok = 0;
    goto End;
  }

  if (is_level0) {
    dec->width = transform_xsize;
    dec->height = transform_ysize;
    goto End;
  }

  data = (rz_u32*)calloc(1, data_bytes);
  if (data == NULL) { ok = 0; goto End; }
  ok = RzDecodeImageData(dec, data, transform_xsize, transform_ysize);

 End:
  if (!ok) {
    free(data);
    data = NULL;
    RzClearMeta(meta);
  } else if (decoded_data != NULL) {
    *decoded_data = data;
  }
  if (!is_level0) RzClearMeta(meta);
  return ok;
}

static void RzApplyInverseTransforms(RzVP8LDecoder* dec, rz_u32* pixels,
                                     int width, int height,
                                     rz_u32* scratch) {
  int n = dec->next_transform;
  rz_u32* rows_in = pixels;
  rz_u32* rows_out = scratch;
  int src_width = dec->width;  /* decoded (possibly subsampled) width */
  while (n-- > 0) {
    RzTransform* t = &dec->transforms[n];
    switch (t->type) {
      case 2:  /* subtract green */
        RzAddGreenToBlueAndRed(rows_in, t->xsize * height, rows_out);
        break;
      case 0:  /* predictor */
        RzPredictorInverse(t, 0, height, rows_in, rows_out);
        break;
      case 1:  /* cross color */
        RzColorSpaceInverse(t, 0, height, rows_in, rows_out);
        break;
      case 3:  /* color indexing */
        RzColorIndexInverse(t, 0, height, rows_in, src_width, rows_out);
        src_width = t->xsize;
        break;
      default:
        break;
    }
    {
      rz_u32* tmp = rows_in;
      rows_in = rows_out;
      rows_out = tmp;
    }
  }
  if (rows_in != pixels) {
    memcpy(pixels, rows_in, (size_t)width * height * sizeof(rz_u32));
  }
}

static rz_u32* RzVP8LDecodeInner(const rz_u8* data, rz_u32 size,
                                 int* width, int* height, int has_sig) {
  RzVP8LDecoder dec;
  rz_u32* pixels = NULL;
  rz_u32* scratch = NULL;
  size_t buf_bytes = 0;
  int w, h, alpha, i;
  int ok = 0;

  if (data == NULL || size < 5) return NULL;
  RzLBitReaderInit(&dec.br, data, size);
  memset(&dec.meta, 0, sizeof(dec.meta));
  memset(dec.transforms, 0, sizeof(dec.transforms));
  dec.next_transform = 0;
  dec.transforms_seen = 0;

  if (has_sig && RzLReadBits(&dec.br, 8) != 0x2f) goto Done;
  w = (int)RzLReadBits(&dec.br, 14) + 1;
  h = (int)RzLReadBits(&dec.br, 14) + 1;
  alpha = (int)RzLReadBits(&dec.br, 1);
  if (RzLReadBits(&dec.br, 3) != 0) goto Done;  /* version */
  if (dec.br.eos) goto Done;
  if (!RzVP8LCheckDims(w, h, &buf_bytes)) {
    goto Done;
  }

  if (!RzDecodeImageStream(w, h, 1, &dec, NULL)) {  goto Done; }
  if (dec.br.eos) {  goto Done; }
  if (dec.width <= 0 || dec.height <= 0 || dec.width > w || dec.height > h) {
    goto Done;
  }

  pixels = (rz_u32*)calloc(1, buf_bytes);
  scratch = (rz_u32*)calloc(1, buf_bytes);
  if (pixels == NULL || scratch == NULL) goto Done;
  if (!RzDecodeImageData(&dec, pixels, dec.width, dec.height)) {  goto Done; }
  if (dec.br.eos) {  goto Done; }

  /* The decoded buffer may be narrower than w when color indexing was
   * used; the inverse transforms restore the full width. */
  RzApplyInverseTransforms(&dec, pixels, w, h, scratch);

  /* Clear any alpha if the stream did not declare one. */
  if (!alpha) {
    for (i = 0; i < w * h; ++i) pixels[i] |= 0xff000000u;
  }

  if (width != NULL) *width = w;
  if (height != NULL) *height = h;
  ok = 1;

 Done:
  for (i = 0; i < dec.next_transform; ++i) free(dec.transforms[i].data);
  RzClearMeta(&dec.meta);
  if (!ok) {
    free(pixels);
    pixels = NULL;
  }
  free(scratch);
  return pixels;
}

rz_u32* RzVP8LDecode(const rz_u8* data, rz_u32 size,
                     int* width, int* height) {
  return RzVP8LDecodeInner(data, size, width, height, 1);
}

/* Alpha plane stream (ALPH chunk): same as VP8L but without the 0x2f
 * signature; dimensions come from the outer VP8X/VP8 chunk. */
rz_u32* RzVP8LDecodeAlpha(const rz_u8* data, rz_u32 size, int w, int h) {
  RzVP8LDecoder dec;
  rz_u32* pixels = NULL;
  rz_u32* scratch = NULL;
  size_t buf_bytes = 0;
  int alpha, i;
  int ok = 0;
  int dw = 0, dh = 0;

  if (data == NULL || size < 5) return NULL;
  if (!RzVP8LCheckDims(w, h, &buf_bytes)) return NULL;
  RzLBitReaderInit(&dec.br, data, size);
  memset(&dec.meta, 0, sizeof(dec.meta));
  memset(dec.transforms, 0, sizeof(dec.transforms));
  dec.next_transform = 0;
  dec.transforms_seen = 0;

  /* No VP8L signature/header here: the stream is a bare image stream. */
  alpha = 1;
  (void)dw; (void)dh;

  if (!RzDecodeImageStream(w, h, 1, &dec, NULL)) {  goto Done; }
  if (dec.br.eos) {  goto Done; }
  if (dec.width <= 0 || dec.height <= 0 || dec.width > w || dec.height > h) {
    goto Done;
  }

  pixels = (rz_u32*)calloc(1, buf_bytes);
  scratch = (rz_u32*)calloc(1, buf_bytes);
  if (pixels == NULL || scratch == NULL) goto Done;
  if (!RzDecodeImageData(&dec, pixels, dec.width, dec.height)) {  goto Done; }
  if (dec.br.eos) {  goto Done; }

  RzApplyInverseTransforms(&dec, pixels, w, h, scratch);
  if (!alpha) {
    for (i = 0; i < w * h; ++i) pixels[i] |= 0xff000000u;
  }
  ok = 1;

 Done:
  for (i = 0; i < dec.next_transform; ++i) free(dec.transforms[i].data);
  RzClearMeta(&dec.meta);
  if (!ok) {
    free(pixels);
    pixels = NULL;
  }
  free(scratch);
  (void)dw; (void)dh;
  return pixels;
}
