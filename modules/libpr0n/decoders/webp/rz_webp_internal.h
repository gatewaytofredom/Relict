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

/* Internal declarations shared by the rz_webp_*.c decoder units. */

#ifndef RZ_WEBP_INTERNAL_H
#define RZ_WEBP_INTERNAL_H

#include <stdlib.h>
#include <string.h>
#include "rz_webp.h"

/* ------------------------------------------------------------------ */
/* LSB-first bit reader used by VP8L (RFC 6386 annex / WebP lossless). */

typedef struct {
  const rz_u8* buf;
  rz_u32 len;          /* buffer length in bytes */
  rz_u32 bit_pos;      /* absolute bit position */
  int eos;             /* set when reading past the end */
} RzLBitReader;

void RzLBitReaderInit(RzLBitReader* br, const rz_u8* buf, rz_u32 len);
/* Reads n (0..24) bits, LSB first. Sets eos and returns 0 when out of data. */
rz_u32 RzLReadBits(RzLBitReader* br, int n);
/* Reads a single bit (used by the Huffman decoder). */
int RzLReadBit(RzLBitReader* br);

/* ------------------------------------------------------------------ */
/* Canonical Huffman decoder for VP8L. Codes are transmitted MSB first
 * over the LSB-first bit stream, so we accumulate code = (code<<1)|bit
 * and match against the canonical ranges. */

#define RZ_HUFF_MAX_BITS 15

typedef struct {
  rz_u16 count[RZ_HUFF_MAX_BITS + 2];  /* codes per length */
  rz_s32 first[RZ_HUFF_MAX_BITS + 2];  /* first canonical code per length */
  rz_u16 offset[RZ_HUFF_MAX_BITS + 2]; /* index into sorted[] per length */
  rz_u16 sorted[256 + 24 + 2048];      /* symbols sorted by (length, symbol) */
  int num_symbols;                     /* number of non-zero-length symbols */
  int single;                          /* the only symbol when num_symbols==1 */
} RzHuffTree;

/* Builds a tree from code_lengths[0..alphabet_size-1]. Returns 0 on
 * invalid (over-subscribed or empty) input, 1 on success. */
int RzHuffBuild(RzHuffTree* tree, const rz_s32* code_lengths, int alphabet_size);
/* Decodes one symbol. Returns -1 on stream error. */
int RzHuffDecode(const RzHuffTree* tree, RzLBitReader* br);

/* ------------------------------------------------------------------ */
/* VP8L decoder (lossless, also used for the ALPH chunk). */

/* Decodes a VP8L stream (starting at the 0x2f signature byte) into a
 * malloc'd ARGB buffer. Returns NULL on error. */
rz_u32* RzVP8LDecodeAlpha(const rz_u8* data, rz_u32 size, int w, int h);
rz_u32* RzVP8LDecode(const rz_u8* data, rz_u32 size,
                     int* width, int* height);

/* ------------------------------------------------------------------ */
/* VP8 decoder (lossy keyframes only; inter frames fail cleanly). */

/* Decodes a raw VP8 chunk ("VP8 " payload) into a malloc'd ARGB buffer.
 * Returns NULL on error or for non-key frames. */
rz_u32* RzVP8Decode(const rz_u8* data, rz_u32 size,
                    int* width, int* height);

/* ------------------------------------------------------------------ */
/* Tables from rz_webp_tables.c (BSD libwebp constants). */

extern const rz_u8 RzWebPCoeffsProba0[4][8][3][11];
extern const rz_u8 RzWebPCoeffsUpdateProba[4][8][3][11];
extern const rz_s8 RzWebPYModesIntra4[18];
extern const rz_u8 RzWebPBModesProba[10][10][9];
extern const rz_u8 RzWebPBands[17];
extern const rz_u8 RzWebPZigzag[16];
extern const rz_u16 RzWebPScan[16];
extern const rz_u8 RzWebPLog2Range[128];
extern const rz_u8 RzWebPNewRange[128];
extern const rz_u8 RzWebPDcTable[128];
extern const rz_u16 RzWebPAcTable[128];
extern const rz_u8 RzWebPCat3[4];
extern const rz_u8 RzWebPCat4[5];
extern const rz_u8 RzWebPCat5[6];
extern const rz_u8 RzWebPCat6[12];

#endif /* RZ_WEBP_INTERNAL_H */
