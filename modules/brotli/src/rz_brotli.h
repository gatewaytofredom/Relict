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

/* RetroZilla: small stable C89 API over the vendored Brotli decoder, shared
   by nsHTTPCompressConv (Content-Encoding: br) and the WOFF2 container
   decoder in nsRZUserFontSet.h.  Consumers resolve these symbols at runtime
   from librzbr.so / rzbr.dll via NSPR PR_LoadLibrary + PR_FindFunctionSymbol,
   so no link-time dependency on this library is needed anywhere.

   All functions are plain C89.  No SSE/SSE2 is used anywhere in this library
   (scalar reference decoder only), keeping the Win95 / Pentium II floor. */

#ifndef RZ_BROTLI_H_
#define RZ_BROTLI_H_

#include <stddef.h>

#if defined(_MSC_VER) && (_MSC_VER < 1600)
typedef unsigned __int8 rz_uint8_t;
typedef unsigned __int64 rz_uint64_t;
#else
#define RZ_BROTLI_STDINT_HEADER <stdint.h>
#include RZ_BROTLI_STDINT_HEADER
typedef uint8_t rz_uint8_t;
typedef uint64_t rz_uint64_t;
#endif

/* Export the RZ_ API even though the tree builds with hidden visibility by
   default (config/gcc_hidden.h); on Win32 the rzbr.def file does the same. */
#if defined(__GNUC__) && __GNUC__ >= 4
#define RZ_BROTLI_API __attribute__((visibility("default")))
#else
#define RZ_BROTLI_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* RZ_BrotliDecPush return codes. */
#define RZ_BROTLI_PUSH_ERROR   (-1) /* corrupt stream or bad arguments */
#define RZ_BROTLI_PUSH_MORE     1  /* progress made; call again with more
                                      input and/or a fresh output buffer */
#define RZ_BROTLI_PUSH_DONE     2  /* brotli stream finished cleanly */

/* RZ_BrotliDecode return codes. */
#define RZ_BROTLI_DECODE_ERROR  0
#define RZ_BROTLI_DECODE_OK     1

/* Create a streaming decoder handle (opaque).  Returns NULL on OOM. */
RZ_BROTLI_API void* RZ_BrotliDecCreate(void);

/* Destroy a handle created by RZ_BrotliDecCreate.  NULL is allowed. */
RZ_BROTLI_API void RZ_BrotliDecDestroy(void* aDec);

/* Feed compressed input and collect decompressed output.
   aIn/aInLen: next chunk of brotli data (may be fully consumed or not).
   aConsumed: receives the number of input bytes consumed by this call.
   aOut/aOutCap: output buffer for this call.
   aProduced: receives the number of output bytes written by this call.
   Returns RZ_BROTLI_PUSH_ERROR, RZ_BROTLI_PUSH_MORE or RZ_BROTLI_PUSH_DONE.
   When the return is RZ_BROTLI_PUSH_MORE and *aConsumed == aInLen, simply
   call again with the next input chunk.  When *aProduced == aOutCap and
   input remains, call again with a fresh (larger) output buffer. */
RZ_BROTLI_API int RZ_BrotliDecPush(void* aDec,
                     const rz_uint8_t* aIn, size_t aInLen, size_t* aConsumed,
                     rz_uint8_t* aOut, size_t aOutCap, size_t* aProduced);

/* One-shot decode of a complete brotli stream into aOut (capacity aOutCap).
   aOutLen receives the number of decompressed bytes.  Returns
   RZ_BROTLI_DECODE_OK on success, RZ_BROTLI_DECODE_ERROR on failure (bad
   stream, or output larger than aOutCap). */
RZ_BROTLI_API int RZ_BrotliDecode(const rz_uint8_t* aIn, size_t aInLen,
                    rz_uint8_t* aOut, size_t aOutCap, size_t* aOutLen);

#ifdef __cplusplus
}
#endif

#endif /* RZ_BROTLI_H_ */
