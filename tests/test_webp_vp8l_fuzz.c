/* ***** BEGIN LICENSE BLOCK *****
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * Standalone deterministic stress test and libFuzzer harness for rz_webp_vp8l.c.
 *
 * Build (deterministic stress + ASan/UBSan):
 *   clang -DRELICT_STANDALONE_MAIN -fsanitize=address,undefined \
 *     -fno-omit-frame-pointer -fno-strict-overflow -O1 -g \
 *     -Imodules/libpr0n/decoders/webp \
 *     tests/test_webp_vp8l_fuzz.c \
 *     modules/libpr0n/decoders/webp/rz_webp_vp8l.c \
 *     modules/libpr0n/decoders/webp/rz_webp_vp8.c \
 *     modules/libpr0n/decoders/webp/rz_webp_tables.c \
 *     modules/libpr0n/decoders/webp/rz_webp.c \
 *     -o /tmp/relict-webp-stress
 *
 * Build (libFuzzer + ASan/UBSan):
 *   clang -fsanitize=fuzzer,address,undefined \
 *     -fno-omit-frame-pointer -fno-strict-overflow -O1 -g \
 *     -Imodules/libpr0n/decoders/webp \
 *     tests/test_webp_vp8l_fuzz.c \
 *     modules/libpr0n/decoders/webp/rz_webp_vp8l.c \
 *     modules/libpr0n/decoders/webp/rz_webp_vp8.c \
 *     modules/libpr0n/decoders/webp/rz_webp_tables.c \
 *     modules/libpr0n/decoders/webp/rz_webp.c \
 *     -o /tmp/relict-webp-fuzzer
 *
 * ***** END LICENSE BLOCK ***** */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rz_webp.h"
#include "rz_webp_internal.h"

/* LSB-first bit writer for procedural VP8L seed construction. */
typedef struct {
  rz_u8 buf[256];
  rz_u32 bit_pos;
} BitWriter;

static void bw_init(BitWriter* bw) {
  memset(bw, 0, sizeof(*bw));
}

static void bw_put(BitWriter* bw, rz_u32 val, int nbits) {
  int i;
  for (i = 0; i < nbits; i++) {
    rz_u32 byte_idx = bw->bit_pos >> 3;
    rz_u32 bit_idx = bw->bit_pos & 7;
    if (byte_idx < sizeof(bw->buf)) {
      if ((val >> i) & 1) {
        bw->buf[byte_idx] |= (rz_u8)(1u << bit_idx);
      }
    }
    bw->bit_pos++;
  }
}

static rz_u32 bw_len(const BitWriter* bw) {
  return (bw->bit_pos + 7) >> 3;
}

/* Writes a minimal 1-symbol simple Huffman code (value `sym`). */
static void bw_put_simple_huff1(BitWriter* bw, rz_u32 sym) {
  bw_put(bw, 1, 1); /* is_simple_code = 1 */
  bw_put(bw, 0, 1); /* num_symbols - 1 = 0 (1 symbol) */
  if (sym <= 1) {
    bw_put(bw, 0, 1); /* is_first_8bits = 0 (1-bit symbol) */
    bw_put(bw, sym, 1);
  } else {
    bw_put(bw, 1, 1); /* is_first_8bits = 1 (8-bit symbol) */
    bw_put(bw, sym & 0xFF, 8);
  }
}

/* Writes a 5-tree single-symbol prefix group producing constant ARGB pixels. */
static void bw_put_const_huff_group(BitWriter* bw, rz_u8 g, rz_u8 r, rz_u8 b, rz_u8 a) {
  bw_put_simple_huff1(bw, g); /* green/length/cache */
  bw_put_simple_huff1(bw, r); /* red */
  bw_put_simple_huff1(bw, b); /* blue */
  bw_put_simple_huff1(bw, a); /* alpha */
  bw_put_simple_huff1(bw, 0); /* distance */
}

/* Exercises a single input across VP8L, VP8L-alpha, and RIFF WebP entry points. */
static void test_one_buffer(const rz_u8* data, size_t size) {
  int w = 0, h = 0, has_alpha = 0;
  rz_u32* px;

  if (size > 65536) {
    return;
  }

  px = RzVP8LDecode(data, (rz_u32)size, &w, &h);
  if (px) {
    free(px);
  }

  if (size >= 2) {
    int aw = (int)(data[0] & 0x1F) + 1;
    int ah = (int)(data[1] & 0x1F) + 1;
    px = RzVP8LDecodeAlpha(data + 2, (rz_u32)(size - 2), aw, ah);
    if (px) {
      free(px);
    }
  }

  if (RzWebPGetInfo(data, (rz_u32)size, &w, &h, &has_alpha)) {
    px = RzWebPDecode(data, (rz_u32)size, &w, &h, &has_alpha);
    if (px) {
      free(px);
    }
  }
}

int LLVMFuzzerTestOneInput(const rz_u8* data, size_t size) {
  test_one_buffer(data, size);
  return 0;
}

#ifdef RELICT_STANDALONE_MAIN

static rz_u32 g_rng = 0x12345678u;

static rz_u32 next_u32(void) {
  rz_u32 x = g_rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

/* Build a valid VP8L stream with configurable dimensions and color_cache_bits. */
static void make_vp8l_seed(BitWriter* bw, int w, int h, int cache_bits,
                           int with_predictor_xform, int xform_cache_bits) {
  bw_init(bw);
  bw_put(bw, 0x2F, 8);               /* signature */
  bw_put(bw, (rz_u32)(w - 1), 14);   /* width - 1 */
  bw_put(bw, (rz_u32)(h - 1), 14);   /* height - 1 */
  bw_put(bw, 1, 1);                  /* alpha_is_used */
  bw_put(bw, 0, 3);                  /* version = 0 */

  if (with_predictor_xform) {
    bw_put(bw, 1, 1); /* has_transform = 1 */
    bw_put(bw, 0, 2); /* PREDICTOR_TRANSFORM = 0 */
    bw_put(bw, 0, 3); /* size_bits = 0 + 2 = 2 (block size 4x4) */
    if (xform_cache_bits > 0) {
      bw_put(bw, 1, 1);
      bw_put(bw, (rz_u32)xform_cache_bits, 4);
    } else {
      bw_put(bw, 0, 1);
    }
    bw_put_const_huff_group(bw, 1, 0, 0, 255);
  }

  bw_put(bw, 0, 1); /* no more transforms */

  if (cache_bits > 0) {
    bw_put(bw, 1, 1);
    bw_put(bw, (rz_u32)cache_bits, 4);
  } else {
    bw_put(bw, 0, 1);
  }
  bw_put(bw, 0, 1); /* use_meta_huffman = 0 */
  bw_put_const_huff_group(bw, 0x44, 0x22, 0x66, 0xFF);
}

/* Build a VP8L stream with an out-of-window LZ77 backward reference. */
static void make_vp8l_oob_lz77(BitWriter* bw) {
  bw_init(bw);
  bw_put(bw, 0x2F, 8);
  bw_put(bw, 3, 14); /* w = 4 */
  bw_put(bw, 3, 14); /* h = 4 */
  bw_put(bw, 0, 1);
  bw_put(bw, 0, 3);
  bw_put(bw, 0, 1); /* no transforms */
  bw_put(bw, 0, 1); /* no color cache */
  bw_put(bw, 0, 1); /* no meta huffman */
  /* Green alphabet: 1-symbol simple code for 256 (LZ77 length code 0) -> impossible in 8-bit simple;
   * use normal code lengths with over-subscribed / invalid codes to stress RzHuffBuild. */
  bw_put(bw, 0, 1); /* normal code */
  bw_put(bw, 15, 4); /* num_code_lengths = 19 */
  {
    int i;
    for (i = 0; i < 19; i++) {
      bw_put(bw, 1, 3); /* over-subscribed code length table */
    }
  }
}

int main(void) {
  BitWriter seeds[8];
  int num_seeds = 0;
  int i, w, h;
  rz_u32* px;

  /* 1. Malformed / truncated headers */
  {
    static const rz_u8 bad_sig[8] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0, 0, 0 };
    static const rz_u8 bad_ver[8] = { 0x2F, 0x00, 0x00, 0x00, 0xE0, 0, 0, 0 };
    px = RzVP8LDecode(NULL, 0, &w, &h);
    if (px) { fprintf(stderr, "FAIL: NULL input succeeded\n"); return 1; }
    px = RzVP8LDecode(bad_sig, sizeof(bad_sig), &w, &h);
    if (px) { fprintf(stderr, "FAIL: bad signature succeeded\n"); return 1; }
    px = RzVP8LDecode(bad_ver, sizeof(bad_ver), &w, &h);
    if (px) { fprintf(stderr, "FAIL: bad version succeeded\n"); return 1; }
    for (i = 0; i < 5; i++) {
      px = RzVP8LDecode(bad_ver, (rz_u32)i, &w, &h);
      if (px) { fprintf(stderr, "FAIL: truncated header %d succeeded\n", i); return 1; }
    }
  }

  /* 2. Extreme width/height overflow ceilings (Win9x low-RAM guard) */
  {
    BitWriter huge;
    bw_init(&huge);
    bw_put(&huge, 0x2F, 8);
    bw_put(&huge, 16383, 14); /* w = 16384 */
    bw_put(&huge, 16383, 14); /* h = 16384 -> 268M pixels > RZ_WEBP_MAX_PIXELS */
    bw_put(&huge, 0, 1);
    bw_put(&huge, 0, 3);
    px = RzVP8LDecode(huge.buf, bw_len(&huge), &w, &h);
    if (px) { fprintf(stderr, "FAIL: 16384x16384 overflow accepted\n"); return 1; }

    /* Negative, zero, and 32-bit overflow dimensions on RzVP8LDecodeAlpha */
    px = RzVP8LDecodeAlpha(huge.buf, bw_len(&huge), -1, 10);
    if (px) { fprintf(stderr, "FAIL: negative alpha width accepted\n"); return 1; }
    px = RzVP8LDecodeAlpha(huge.buf, bw_len(&huge), 0, 10);
    if (px) { fprintf(stderr, "FAIL: zero alpha width accepted\n"); return 1; }
    px = RzVP8LDecodeAlpha(huge.buf, bw_len(&huge), 65536, 65536);
    if (px) { fprintf(stderr, "FAIL: 65536x65536 alpha overflow accepted\n"); return 1; }
    px = RzVP8LDecodeAlpha(huge.buf, bw_len(&huge), 0x40000001, 4);
    if (px) { fprintf(stderr, "FAIL: 0x40000001x4 alpha overflow accepted\n"); return 1; }
  }

  /* 3. Valid streams + changing color_cache_bits across transforms & sequential decodes */
  make_vp8l_seed(&seeds[num_seeds++], 4, 4, 0, 0, 0);
  make_vp8l_seed(&seeds[num_seeds++], 4, 4, 4, 0, 0);
  make_vp8l_seed(&seeds[num_seeds++], 4, 4, 11, 0, 0);
  make_vp8l_seed(&seeds[num_seeds++], 8, 8, 11, 1, 4);  /* transform cache 4 -> main cache 11 */
  make_vp8l_seed(&seeds[num_seeds++], 8, 8, 0, 1, 8);   /* transform cache 8 -> main no cache */
  make_vp8l_seed(&seeds[num_seeds++], 8, 8, 6, 1, 0);   /* transform no cache -> main cache 6 */
  make_vp8l_seed(&seeds[num_seeds++], 4, 4, 12, 0, 0);  /* invalid cache_bits=12 (>11) */
  make_vp8l_oob_lz77(&seeds[num_seeds++]);

  for (i = 0; i < num_seeds; i++) {
    rz_u32 len = bw_len(&seeds[i]);
    rz_u32 k;
    px = RzVP8LDecode(seeds[i].buf, len, &w, &h);
    if (i < 6) {
      if (!px || w <= 0 || h <= 0) {
        fprintf(stderr, "FAIL: valid seed %d failed to decode\n", i);
        return 1;
      }
      free(px);
    } else if (px) {
      fprintf(stderr, "FAIL: invalid seed %d unexpectedly decoded\n", i);
      free(px);
      return 1;
    }
    /* Truncate at every prefix length */
    for (k = 0; k < len; k++) {
      test_one_buffer(seeds[i].buf, k);
    }
  }

  /* 4. 10,000 deterministic bit/byte mutations under ASan + UBSan */
  for (i = 0; i < 10000; i++) {
    rz_u8 mutated[128];
    const BitWriter* base = &seeds[i % num_seeds];
    rz_u32 len = bw_len(base);
    int nflips, f;
    if (len > sizeof(mutated)) {
      len = (rz_u32)sizeof(mutated);
    }
    memcpy(mutated, base->buf, len);
    if ((next_u32() & 3u) == 0 && len < sizeof(mutated)) {
      rz_u32 extra = next_u32() % (rz_u32)(sizeof(mutated) - len + 1);
      rz_u32 j;
      for (j = 0; j < extra; j++) {
        mutated[len + j] = (rz_u8)(next_u32() & 0xFFu);
      }
      len += extra;
    }
    nflips = (int)(next_u32() % 6u) + 1;
    for (f = 0; f < nflips && len > 0; f++) {
      rz_u32 pos = next_u32() % len;
      mutated[pos] ^= (rz_u8)(1u << (next_u32() & 7u));
    }
    test_one_buffer(mutated, len);
  }

  printf("PASS [webp-vp8l-stress]: headers, overflow ceilings, cache-bit transitions, truncations, and 10000 mutations clean\n");
  return 0;
}

#endif /* RELICT_STANDALONE_MAIN */
