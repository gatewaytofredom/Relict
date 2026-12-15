/* -*- Mode: C; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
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
 * The Original Code is RetroZilla code wrapping the MIT-licensed Google
 * Brotli reference decoder (see LICENSE.brotli in this directory).
 *
 * ***** END LICENSE BLOCK ***** */

/* Strict C89 wrapper around the vendored Brotli reference decoder.  The
   wrapper hides the BrotliDecoderState struct so consumers only need the
   prototypes in rz_brotli.h (resolved at runtime through NSPR). */

#include "rz_brotli.h"

#include <stdlib.h>
#include <string.h>

#include <brotli/decode.h>

typedef struct RZBrotliDec {
  BrotliDecoderState* state;
  size_t total_out; /* cumulative output counter maintained by the decoder */
} RZBrotliDec;

void* RZ_BrotliDecCreate(void)
{
  RZBrotliDec* dec = (RZBrotliDec*)malloc(sizeof(RZBrotliDec));
  if (!dec) {
    return NULL;
  }
  dec->total_out = 0;
  dec->state = BrotliDecoderCreateInstance(NULL, NULL, NULL);
  if (!dec->state) {
    free(dec);
    return NULL;
  }
  return (void*)dec;
}

void RZ_BrotliDecDestroy(void* aDec)
{
  RZBrotliDec* dec = (RZBrotliDec*)aDec;
  if (!dec) {
    return;
  }
  if (dec->state) {
    BrotliDecoderDestroyInstance(dec->state);
  }
  free(dec);
}

int RZ_BrotliDecPush(void* aDec,
                     const rz_uint8_t* aIn, size_t aInLen, size_t* aConsumed,
                     rz_uint8_t* aOut, size_t aOutCap, size_t* aProduced)
{
  RZBrotliDec* dec = (RZBrotliDec*)aDec;
  size_t avail_in;
  size_t avail_out;
  size_t before;
  const uint8_t* next_in;
  uint8_t* next_out;
  BrotliDecoderResult result;

  if (!dec || !dec->state || (!aIn && aInLen) || (!aOut && aOutCap)) {
    return RZ_BROTLI_PUSH_ERROR;
  }
  if (aConsumed) {
    *aConsumed = 0;
  }
  if (aProduced) {
    *aProduced = 0;
  }

  avail_in = aInLen;
  avail_out = aOutCap;
  next_in = (const uint8_t*)aIn;
  next_out = (uint8_t*)aOut;
  before = dec->total_out;

  result = BrotliDecoderDecompressStream(dec->state, &avail_in, &next_in,
                                         &avail_out, &next_out,
                                         &dec->total_out);

  if (aConsumed) {
    *aConsumed = aInLen - avail_in;
  }
  if (aProduced) {
    /* total_out is cumulative across calls; report the per-call delta. */
    *aProduced = dec->total_out - before;
  }

  if (result == BROTLI_DECODER_RESULT_ERROR) {
    return RZ_BROTLI_PUSH_ERROR;
  }
  if (result == BROTLI_DECODER_RESULT_SUCCESS) {
    return RZ_BROTLI_PUSH_DONE;
  }
  return RZ_BROTLI_PUSH_MORE;
}

int RZ_BrotliDecode(const rz_uint8_t* aIn, size_t aInLen,
                    rz_uint8_t* aOut, size_t aOutCap, size_t* aOutLen)
{
  size_t avail_out = aOutCap;
  BrotliDecoderResult result;

  if (!aIn || !aOut || !aOutLen) {
    return RZ_BROTLI_DECODE_ERROR;
  }
  *aOutLen = 0;
  result = BrotliDecoderDecompress(aInLen, (const uint8_t*)aIn,
                                   &avail_out, (uint8_t*)aOut);
  if (result != BROTLI_DECODER_RESULT_SUCCESS) {
    return RZ_BROTLI_DECODE_ERROR;
  }
  /* BrotliDecoderDecompress sets avail_out to the number of bytes written. */
  *aOutLen = avail_out;
  return RZ_BROTLI_DECODE_OK;
}
