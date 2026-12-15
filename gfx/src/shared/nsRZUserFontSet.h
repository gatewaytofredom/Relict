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
 * Portions created by the Initial Developer are Copyright (C) 2001
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   RetroZilla team
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the MPL, indicate your decision by
 * deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/* RetroZilla: user font (@font-face) loading.
   Downloads the font file referenced by @font-face src: url(...) ASYNCHRONOUSLY
   (the CSS parser never blocks on the network), decodes WOFF1 (bundled zlib)
   and WOFF2 (vendored C89 Brotli decoder in modules/brotli, resolved at
   runtime from librzbr.so / rzbr.dll) containers, rewrites the sfnt 'name'
   table so the CSS font-family acts as an alias of the internal family name,
   applies the font-weight / font-style descriptors to the OS/2, head and
   post tables, and registers the raw TTF/OTF data with the platform font
   system:
     - Linux/Xft: Fontconfig app font (FcConfigAppFontAddFile)
     - Win32:     AddFontMemResourceEx resolved via GetProcAddress
                  (Win2000+), falling back to temp-file AddFontResourceA
                  so the Windows 95 import floor is preserved.
   The implementation is header-only (static functions) so that both
   gfx/src/shared/nsRZUserFontSet.cpp and layout/style/nsCSSParserAtRules.cpp
   (which cannot link against gfxshared_s.a) can use it.  zlib entry points
   are resolved at runtime through NSPR (libmozz.so / MOZZ.DLL export the
   MOZ_Z_* symbols) to avoid any new link-time dependency. */

#ifndef nsRZUserFontSet_h__
#define nsRZUserFontSet_h__

#include "nspr.h"
#include "prlock.h"
#include "prlink.h"
#include "prprf.h"
#include "prmem.h"
#include "pratom.h"
#include "nsString.h"
#include "nsVoidArray.h"
#include "nsCOMPtr.h"
#include "nsNetUtil.h"
#include "nsIURI.h"
#include "nsIChannel.h"
#include "nsIHttpChannel.h"
#include "nsIInputStream.h"
#include "nsIStreamListener.h"
#include "nsIServiceManager.h"
#include "nsIPrefBranch.h"
#include "nsIWindowMediator.h"
#include "nsIDocShell.h"
#include "nsIPresShell.h"
#include "nsPresContext.h"
#include "nsIDOMWindow.h"
#include "nsIDOMWindowInternal.h"
#include "nsIBaseWindow.h"
#include "nsIWidget.h"
#include "nsIDeviceContext.h"
#include "nsISimpleEnumerator.h"
#include "nsReadableUtils.h"
#include "zlib/zlib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(XP_WIN)
#include <windows.h>
#endif

#if defined(XP_UNIX) && defined(MOZ_ENABLE_XFT)
#include <fontconfig/fontconfig.h>
#endif

/* ------------------------------------------------------------------ */
/* Pref helpers                                                        */
/* ------------------------------------------------------------------ */

static PRBool RZPrefEnabled(const char* aName, PRBool aDefault)
{
  nsCOMPtr<nsIPrefBranch> prefs =
    do_GetService("@mozilla.org/preferences-service;1");
  PRBool val = aDefault;
  if (!prefs) {
    return aDefault;
  }
  if (NS_FAILED(prefs->GetBoolPref(aName, &val))) {
    return aDefault;
  }
  return val;
}

/* ------------------------------------------------------------------ */
/* Big-endian helpers (WOFF/WOFF2 and sfnt structures are big-endian)  */
/* ------------------------------------------------------------------ */

static PRUint32 RZReadBE32(const char* p)
{
  const unsigned char* u = (const unsigned char*)p;
  return ((PRUint32)u[0] << 24) | ((PRUint32)u[1] << 16) |
         ((PRUint32)u[2] << 8)  |  (PRUint32)u[3];
}

static PRUint16 RZReadBE16(const char* p)
{
  const unsigned char* u = (const unsigned char*)p;
  return (PRUint16)(((PRUint16)u[0] << 8) | (PRUint16)u[1]);
}

static void RZWriteBE32(char* p, PRUint32 v)
{
  unsigned char* u = (unsigned char*)p;
  u[0] = (unsigned char)(v >> 24);
  u[1] = (unsigned char)(v >> 16);
  u[2] = (unsigned char)(v >> 8);
  u[3] = (unsigned char)(v);
}

static void RZWriteBE16(char* p, PRUint16 v)
{
  unsigned char* u = (unsigned char*)p;
  u[0] = (unsigned char)(v >> 8);
  u[1] = (unsigned char)(v);
}

/* ------------------------------------------------------------------ */
/* Bundled zlib, resolved at runtime (MOZ_Z_* exports of mozz)        */
/* ------------------------------------------------------------------ */

typedef int (*RZInflateInitFn)(z_stream*, const char*, int);
typedef int (*RZInflateFn)(z_stream*, int);
typedef int (*RZInflateEndFn)(z_stream*);

static PRLibrary* RZLoadMozZ(PRFuncPtr* aInflateInit, PRFuncPtr* aInflate,
                             PRFuncPtr* aInflateEnd)
{
  static PRLibrary* lib = nsnull;
  static PRBool tried = PR_FALSE;
  if (!tried) {
    tried = PR_TRUE;
#if defined(XP_WIN)
    lib = PR_LoadLibrary("mozz");
#else
    lib = PR_LoadLibrary("libmozz.so");
#endif
  }
  if (!lib) {
    return nsnull;
  }
  *aInflateInit = PR_FindFunctionSymbol(lib, "MOZ_Z_inflateInit_");
  *aInflate = PR_FindFunctionSymbol(lib, "MOZ_Z_inflate");
  *aInflateEnd = PR_FindFunctionSymbol(lib, "MOZ_Z_inflateEnd");
  if (!*aInflateInit || !*aInflate || !*aInflateEnd) {
    return nsnull;
  }
  return lib;
}

/* ------------------------------------------------------------------ */
/* Vendored C89 Brotli decoder, resolved at runtime from librzbr.so /  */
/* rzbr.dll (modules/brotli).  Signatures mirror rz_brotli.h.          */
/* ------------------------------------------------------------------ */

typedef int (*RZBrotliDecodeFn)(const unsigned char*, size_t,
                                unsigned char*, size_t, size_t*);

static PRLibrary* RZLoadBrotli(RZBrotliDecodeFn* aDecode)
{
  static PRLibrary* lib = nsnull;
  static PRBool tried = PR_FALSE;
  if (!tried) {
    tried = PR_TRUE;
#if defined(XP_WIN)
    lib = PR_LoadLibrary("rzbr");
#else
    lib = PR_LoadLibrary("librzbr.so");
#endif
  }
  if (!lib) {
    return nsnull;
  }
  *aDecode = (RZBrotliDecodeFn)PR_FindFunctionSymbol(lib, "RZ_BrotliDecode");
  if (!*aDecode) {
    return nsnull;
  }
  return lib;
}

/* ------------------------------------------------------------------ */
/* WOFF1 decoding (WOFF spec: zlib-compressed sfnt tables)            */
/* ------------------------------------------------------------------ */

#define RZ_WOFF_SIG 0x774F4646u /* "wOFF" */
#define RZ_WOF2_SIG 0x774F4632u /* "wOF2" */
#define RZ_SFNT_TTF 0x00010000u
#define RZ_SFNT_OTTO 0x4F54544Fu /* "OTTO" */

static PRBool RZIsRawSfnt(const char* aData, PRUint32 aLen)
{
  PRUint32 sig;
  if (aLen < 4) {
    return PR_FALSE;
  }
  sig = RZReadBE32(aData);
  return (sig == RZ_SFNT_TTF) || (sig == RZ_SFNT_OTTO) ||
         (sig == 0x74727565u) /* "true" */ || (sig == 0x74746366u) /* "ttcf" */;
}

static PRBool RZIsWOFF(const char* aData, PRUint32 aLen)
{
  return (aLen >= 4) && (RZReadBE32(aData) == RZ_WOFF_SIG);
}

static PRBool RZIsWOFF2(const char* aData, PRUint32 aLen)
{
  return (aLen >= 4) && (RZReadBE32(aData) == RZ_WOF2_SIG);
}

/* Decompress one WOFF table with zlib into aDst (aOrigLen bytes). */
static PRBool RZInflateTable(const char* aSrc, PRUint32 aCompLen,
                             char* aDst, PRUint32 aOrigLen)
{
  PRFuncPtr fInit, fInflate, fEnd;
  RZInflateInitFn pfnInit;
  RZInflateFn pfnInflate;
  RZInflateEndFn pfnEnd;
  z_stream zs;
  int ret;
  PRBool ok;

  if (!RZLoadMozZ(&fInit, &fInflate, &fEnd)) {
    return PR_FALSE;
  }
  pfnInit = (RZInflateInitFn)fInit;
  pfnInflate = (RZInflateFn)fInflate;
  pfnEnd = (RZInflateEndFn)fEnd;

  memset(&zs, 0, sizeof(zs));
  if (pfnInit(&zs, ZLIB_VERSION, (int)sizeof(z_stream)) != Z_OK) {
    return PR_FALSE;
  }
  zs.next_in = (Bytef*)aSrc;
  zs.avail_in = aCompLen;
  zs.next_out = (Bytef*)aDst;
  zs.avail_out = aOrigLen;
  ret = pfnInflate(&zs, Z_FINISH);
  ok = (ret == Z_STREAM_END) && (zs.total_out == aOrigLen);
  pfnEnd(&zs);
  return ok;
}

/* ------------------------------------------------------------------ */
/* sfnt construction helpers                                           */
/* ------------------------------------------------------------------ */

/* Per-table checksum: sum of big-endian uint32 words over the table data
   padded with zero bytes to a 4-byte boundary. */
static PRUint32 RZSfntChecksum(const char* aData, PRUint32 aLen)
{
  PRUint32 sum = 0;
  PRUint32 i;
  for (i = 0; i + 4 <= aLen; i += 4) {
    sum += RZReadBE32(aData + i);
  }
  if (i < aLen) {
    char tail[4];
    PRUint32 rem = aLen - i;
    memset(tail, 0, 4);
    memcpy(tail, aData + i, rem);
    sum += RZReadBE32(tail);
  }
  return sum;
}

/* Build a raw sfnt from (tag, data, len) triples.  The directory is sorted
   by tag as required by the sfnt spec; per-table checksums and
   head.checkSumAdjustment are computed. */
static PRBool RZBuildSfnt(PRUint32 aFlavor,
                          const PRUint32* aTags, const char** aDatas,
                          const PRUint32* aLens, PRUint32 aCount,
                          nsCString& aOut)
{
  PRUint32* order = nsnull;
  PRUint32 sfntSize;
  PRUint32 maxPow2;
  PRUint32 entrySelector;
  PRUint32 searchRange;
  PRUint32 rangeShift;
  PRUint32 curOffset;
  PRUint32 headOffset = 0;
  PRUint32 headLen = 0;
  PRUint32 i;
  PRUint32 j;
  PRBool ok = PR_FALSE;
  char* out;

  if (aCount == 0 || aCount > 256u) {
    return PR_FALSE;
  }
  order = (PRUint32*)PR_Malloc(aCount * sizeof(PRUint32));
  if (!order) {
    return PR_FALSE;
  }
  for (i = 0; i < aCount; ++i) {
    order[i] = i;
  }

  sfntSize = 12u + aCount * 16u;
  for (i = 0; i < aCount; ++i) {
    PRUint32 padded;
    if (aLens[i] > 16u * 1024u * 1024u) {
      goto done;
    }
    padded = (aLens[i] + 3u) & ~3u;
    if (padded > (16u * 1024u * 1024u) - sfntSize) {
      goto done;
    }
    sfntSize += padded;
  }

  /* Sort table indices by tag. */
  for (i = 1; i < aCount; ++i) {
    PRUint32 key = order[i];
    PRUint32 keyTag = aTags[key];
    j = i;
    while (j > 0 && aTags[order[j - 1]] > keyTag) {
      order[j] = order[j - 1];
      --j;
    }
    order[j] = key;
  }

  maxPow2 = 1;
  entrySelector = 0;
  while ((maxPow2 << 1) <= aCount) {
    maxPow2 <<= 1;
    ++entrySelector;
  }
  searchRange = maxPow2 * 16;
  rangeShift = aCount * 16 - searchRange;

  aOut.SetLength(sfntSize);
  out = aOut.BeginWriting();
  if (!out) {
    goto done;
  }
  memset(out, 0, sfntSize);
  RZWriteBE32(out + 0, aFlavor);
  RZWriteBE16(out + 4, (PRUint16)aCount);
  RZWriteBE16(out + 6, (PRUint16)searchRange);
  RZWriteBE16(out + 8, (PRUint16)entrySelector);
  RZWriteBE16(out + 10, (PRUint16)rangeShift);

  curOffset = 12 + aCount * 16;
  for (i = 0; i < aCount; ++i) {
    PRUint32 idx = order[i];
    char* rec = out + 12 + i * 16;
    RZWriteBE32(rec + 0, aTags[idx]);
    RZWriteBE32(rec + 8, curOffset);
    RZWriteBE32(rec + 12, aLens[idx]);
    if (aTags[idx] == 0x68656164u /* "head" */ && aLens[idx] >= 12u) {
      headOffset = curOffset;
      headLen = aLens[idx];
      memcpy(out + curOffset, aDatas[idx], aLens[idx]);
      RZWriteBE32(out + curOffset + 8, 0u);
      RZWriteBE32(rec + 4, RZSfntChecksum(out + curOffset, aLens[idx]));
    } else {
      RZWriteBE32(rec + 4, RZSfntChecksum(aDatas[idx], aLens[idx]));
      if (aLens[idx] > 0) {
        memcpy(out + curOffset, aDatas[idx], aLens[idx]);
      }
    }
    curOffset += (aLens[idx] + 3u) & ~3u;
  }
  if (headOffset > 0 && headLen >= 12u) {
    PRUint32 totalSum = RZSfntChecksum(out, sfntSize);
    RZWriteBE32(out + headOffset + 8, 0xB1B0AFBAu - totalSum);
  }
  ok = PR_TRUE;

done:
  PR_Free(order);
  return ok;
}

/* Convert a WOFF1 font to a raw sfnt (TTF/OTF) in aOut. */
static PRBool RZDecodeWOFF(const char* aData, PRUint32 aLen, nsCString& aOut)
{
  PRUint32 flavor;
  PRUint32 numTables;
  PRUint32 dirEnd;
  PRUint32 i;
  PRUint32 j;
  PRUint32* tags = nsnull;
  PRUint32* offsets = nsnull;
  PRUint32* compLens = nsnull;
  PRUint32* origLens = nsnull;
  PRUint32* checksums = nsnull;
  char** tables = nsnull;
  PRUint32* order = nsnull;
  PRUint32 sfntSize;
  PRUint32 maxPow2;
  PRUint32 entrySelector;
  PRUint32 searchRange;
  PRUint32 rangeShift;
  PRUint32 curOffset;
  PRBool ok = PR_FALSE;
  char* out;

  if (aLen < 44) {
    return PR_FALSE;
  }
  flavor = RZReadBE32(aData + 4);
  numTables = RZReadBE16(aData + 12);
  dirEnd = 44 + numTables * 20;
  if (numTables == 0 || dirEnd > aLen) {
    return PR_FALSE;
  }

  tags = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  offsets = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  compLens = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  origLens = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  checksums = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  tables = (char**)PR_Malloc(numTables * sizeof(char*));
  order = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  if (!tags || !offsets || !compLens || !origLens || !checksums || !tables || !order) {
    goto done;
  }
  for (i = 0; i < numTables; ++i) {
    tables[i] = nsnull;
  }

  sfntSize = 12 + numTables * 16;
  for (i = 0; i < numTables; ++i) {
    const char* e = aData + 44 + i * 20;
    tags[i] = RZReadBE32(e);
    offsets[i] = RZReadBE32(e + 4);
    compLens[i] = RZReadBE32(e + 8);
    origLens[i] = RZReadBE32(e + 12);
    checksums[i] = RZReadBE32(e + 16);
    order[i] = i;
    if ((PRUint64)offsets[i] + compLens[i] > aLen) {
      goto done;
    }
    sfntSize += (origLens[i] + 3) & ~3u;
  }

  /* Decompress each table. */
  for (i = 0; i < numTables; ++i) {
    tables[i] = (char*)PR_Malloc(origLens[i] ? origLens[i] : 1);
    if (!tables[i]) {
      goto done;
    }
    if (compLens[i] == origLens[i]) {
      memcpy(tables[i], aData + offsets[i], origLens[i]);
    } else if (!RZInflateTable(aData + offsets[i], compLens[i],
                               tables[i], origLens[i])) {
      goto done;
    }
  }

  /* Sort table indices by tag (sfnt directory must be tag-ordered). */
  for (i = 1; i < numTables; ++i) {
    PRUint32 key = order[i];
    PRUint32 keyTag = tags[key];
    j = i;
    while (j > 0 && tags[order[j - 1]] > keyTag) {
      order[j] = order[j - 1];
      --j;
    }
    order[j] = key;
  }

  /* sfnt header search fields. */
  maxPow2 = 1;
  entrySelector = 0;
  while ((maxPow2 << 1) <= numTables) {
    maxPow2 <<= 1;
    ++entrySelector;
  }
  searchRange = maxPow2 * 16;
  rangeShift = numTables * 16 - searchRange;

  aOut.SetLength(sfntSize);
  out = aOut.BeginWriting();
  if (!out) {
    goto done;
  }
  memset(out, 0, sfntSize);
  RZWriteBE32(out + 0, flavor);
  RZWriteBE16(out + 4, (PRUint16)numTables);
  RZWriteBE16(out + 6, (PRUint16)searchRange);
  RZWriteBE16(out + 8, (PRUint16)entrySelector);
  RZWriteBE16(out + 10, (PRUint16)rangeShift);

  curOffset = 12 + numTables * 16;
  for (i = 0; i < numTables; ++i) {
    PRUint32 idx = order[i];
    char* rec = out + 12 + i * 16;
    RZWriteBE32(rec + 0, tags[idx]);
    RZWriteBE32(rec + 4, checksums[idx]);
    RZWriteBE32(rec + 8, curOffset);
    RZWriteBE32(rec + 12, origLens[idx]);
    memcpy(out + curOffset, tables[idx], origLens[idx]);
    curOffset += (origLens[idx] + 3) & ~3u;
  }
  ok = PR_TRUE;

done:
  if (tables) {
    for (i = 0; i < numTables; ++i) {
      if (tables[i]) {
        PR_Free(tables[i]);
      }
    }
    PR_Free(tables);
  }
  if (tags) PR_Free(tags);
  if (offsets) PR_Free(offsets);
  if (compLens) PR_Free(compLens);
  if (origLens) PR_Free(origLens);
  if (checksums) PR_Free(checksums);
  if (order) PR_Free(order);
  return ok;
}

/* ------------------------------------------------------------------ */
/* WOFF2 decoding (WOFF2 spec: one brotli stream over the table data)  */
/* ------------------------------------------------------------------ */

/* WOFF2 "known tags" list (spec section 5.1); index 63 means explicit. */
static const char* const RZWOFF2KnownTags[63] = {
  "cmap", "head", "hhea", "hmtx", "maxp", "name", "OS/2", "post", "cvt ",
  "fpgm", "glyf", "loca", "prep", "CFF ", "VORG", "EBDT", "EBLC", "gasp",
  "hdmx", "kern", "LTSH", "PCLT", "VDMX", "vhea", "vmtx", "BASE", "GDEF",
  "GPOS", "GSUB", "EBSC", "JSTF", "MATH", "CBDT", "CBLC", "COLR", "CPAL",
  "SVG ", "sbix", "acnt", "avar", "bdat", "bloc", "bsln", "cvar", "fdsc",
  "feat", "fmtx", "fvar", "gvar", "hsty", "just", "lcar", "mort", "morx",
  "opbd", "prop", "trak", "Zapf", "Silf", "Glat", "Gloc", "Feat", "Sill"
};

/* UIntBase128 decode (WOFF2 spec section 4).  Returns 0 on malformed input
   (*aUsed == 0). */
static PRUint32 RZReadBase128(const char* aData, PRUint32 aLen, PRUint32* aUsed)
{
  PRUint32 result = 0;
  PRUint32 i = 0;
  *aUsed = 0;
  for (;;) {
    unsigned char b;
    if (i >= aLen || i >= 5) {
      return 0;
    }
    b = (unsigned char)aData[i++];
    if (i == 1 && b == 0x80) {
      return 0; /* overlong encoding of zero is invalid */
    }
    if (result & 0xFE000000u) {
      return 0; /* 32-bit overflow */
    }
    result = (result << 7) | (PRUint32)(b & 0x7f);
    if (!(b & 0x80)) {
      break;
    }
  }
  *aUsed = i;
  return result;
}

static PRUint32 RZTagFrom4(const char* p)
{
  const unsigned char* u = (const unsigned char*)p;
  return ((PRUint32)u[0] << 24) | ((PRUint32)u[1] << 16) |
         ((PRUint32)u[2] << 8) | (PRUint32)u[3];
}

/* ------------------------------------------------------------------ */
/* WOFF2 transformed glyf / loca reconstruction (W3C WOFF2 sec 5.1-5.3)*/
/* ------------------------------------------------------------------ */

#define RZ_WOFF2_MAX_SFNT_SIZE   (16u * 1024u * 1024u)
#define RZ_WOFF2_MAX_GLYF_OUT    (16u * 1024u * 1024u)
#define RZ_WOFF2_MAX_GLYPHS      65535u
#define RZ_WOFF2_MAX_POINTS      65535u
#define RZ_WOFF2_MAX_COMPONENTS  4096u

#define RZ_COMP_ARG_1_AND_2_ARE_WORDS    0x0001u
#define RZ_COMP_WE_HAVE_A_SCALE          0x0008u
#define RZ_COMP_MORE_COMPONENTS          0x0020u
#define RZ_COMP_WE_HAVE_AN_X_AND_Y_SCALE 0x0040u
#define RZ_COMP_WE_HAVE_A_TWO_BY_TWO     0x0080u
#define RZ_COMP_WE_HAVE_INSTRUCTIONS     0x0100u

struct RZWOFF2Stream {
  const unsigned char* data;
  PRUint32 len;
  PRUint32 pos;
};

static PRBool RZWOFF2ReadU8(RZWOFF2Stream* aStream, PRUint8* aOut)
{
  if (aStream->pos >= aStream->len) {
    return PR_FALSE;
  }
  *aOut = aStream->data[aStream->pos++];
  return PR_TRUE;
}

static PRBool RZWOFF2ReadBE16(RZWOFF2Stream* aStream, PRUint16* aOut)
{
  if (aStream->len - aStream->pos < 2u) {
    return PR_FALSE;
  }
  *aOut = (PRUint16)(((PRUint16)aStream->data[aStream->pos] << 8) |
                     (PRUint16)aStream->data[aStream->pos + 1u]);
  aStream->pos += 2u;
  return PR_TRUE;
}

static PRBool RZWOFF2ReadS16(RZWOFF2Stream* aStream, PRInt16* aOut)
{
  PRUint16 v = 0;
  if (!RZWOFF2ReadBE16(aStream, &v)) {
    return PR_FALSE;
  }
  *aOut = (PRInt16)v;
  return PR_TRUE;
}

static PRBool RZWOFF2ReadBE32(RZWOFF2Stream* aStream, PRUint32* aOut)
{
  if (aStream->len - aStream->pos < 4u) {
    return PR_FALSE;
  }
  *aOut = ((PRUint32)aStream->data[aStream->pos] << 24) |
          ((PRUint32)aStream->data[aStream->pos + 1u] << 16) |
          ((PRUint32)aStream->data[aStream->pos + 2u] << 8) |
          (PRUint32)aStream->data[aStream->pos + 3u];
  aStream->pos += 4u;
  return PR_TRUE;
}

static PRBool RZWOFF2ReadBytes(RZWOFF2Stream* aStream,
                               const unsigned char** aOut,
                               PRUint32 aCount)
{
  if (aCount > aStream->len - aStream->pos) {
    return PR_FALSE;
  }
  *aOut = aStream->data + aStream->pos;
  aStream->pos += aCount;
  return PR_TRUE;
}

/* 255UInt16 variable-length integer (WOFF2 spec section 2.5.2). */
static PRBool RZWOFF2Read255UInt16(RZWOFF2Stream* aStream, PRUint16* aOut)
{
  PRUint8 code = 0;
  PRUint8 val = 0;
  if (!RZWOFF2ReadU8(aStream, &code)) {
    return PR_FALSE;
  }
  if (code == 253u) {
    return RZWOFF2ReadBE16(aStream, aOut);
  }
  if (code == 255u) {
    if (!RZWOFF2ReadU8(aStream, &val)) {
      return PR_FALSE;
    }
    *aOut = (PRUint16)((PRUint32)val + 253u);
    return PR_TRUE;
  }
  if (code == 254u) {
    if (!RZWOFF2ReadU8(aStream, &val)) {
      return PR_FALSE;
    }
    *aOut = (PRUint16)((PRUint32)val + 506u);
    return PR_TRUE;
  }
  *aOut = (PRUint16)code;
  return PR_TRUE;
}

struct RZWOFF2Buf {
  char* data;
  PRUint32 len;
  PRUint32 cap;
  PRUint32 maxCap;
};

static PRBool RZWOFF2BufReserve(RZWOFF2Buf* aBuf, PRUint32 aExtra)
{
  PRUint32 needed;
  PRUint32 newCap;
  char* next;
  if (aExtra > aBuf->maxCap || aBuf->len > aBuf->maxCap - aExtra) {
    return PR_FALSE;
  }
  needed = aBuf->len + aExtra;
  if (needed <= aBuf->cap) {
    return PR_TRUE;
  }
  newCap = aBuf->cap ? aBuf->cap : 256u;
  while (newCap < needed) {
    if (newCap > aBuf->maxCap / 2u) {
      newCap = aBuf->maxCap;
      break;
    }
    newCap *= 2u;
  }
  next = (char*)(aBuf->data ? PR_Realloc(aBuf->data, newCap)
                            : PR_Malloc(newCap));
  if (!next) {
    return PR_FALSE;
  }
  aBuf->data = next;
  aBuf->cap = newCap;
  return PR_TRUE;
}

static PRBool RZWOFF2BufAppend(RZWOFF2Buf* aBuf, const void* aSrc,
                               PRUint32 aLen)
{
  if (aLen == 0) {
    return PR_TRUE;
  }
  if (!RZWOFF2BufReserve(aBuf, aLen)) {
    return PR_FALSE;
  }
  memcpy(aBuf->data + aBuf->len, aSrc, aLen);
  aBuf->len += aLen;
  return PR_TRUE;
}

static PRBool RZWOFF2BufPushU8(RZWOFF2Buf* aBuf, PRUint8 aVal)
{
  if (!RZWOFF2BufReserve(aBuf, 1u)) {
    return PR_FALSE;
  }
  aBuf->data[aBuf->len++] = (char)aVal;
  return PR_TRUE;
}

static PRBool RZWOFF2BufPushBE16(RZWOFF2Buf* aBuf, PRUint16 aVal)
{
  char b[2];
  RZWriteBE16(b, aVal);
  return RZWOFF2BufAppend(aBuf, b, 2u);
}

/* Decode one WOFF2 triplet-encoded point delta (WOFF2 spec section 5.2). */
static PRBool RZWOFF2DecodeTriplet(PRUint8 aFlag, RZWOFF2Stream* aGlyphStream,
                                   PRBool* aOnCurve, PRInt32* aDx, PRInt32* aDy)
{
  PRUint32 idx = (PRUint32)(aFlag & 0x7fu);
  const unsigned char* b = nsnull;
  PRInt32 dx = 0;
  PRInt32 dy = 0;

  *aOnCurve = ((aFlag & 0x80u) == 0);

  if (idx < 10u) {
    PRInt32 mag;
    if (!RZWOFF2ReadBytes(aGlyphStream, &b, 1u)) {
      return PR_FALSE;
    }
    mag = (PRInt32)((idx >> 1) * 256u + (PRUint32)b[0]);
    dy = (idx & 1u) ? mag : -mag;
  } else if (idx < 20u) {
    PRUint32 k = idx - 10u;
    PRInt32 mag;
    if (!RZWOFF2ReadBytes(aGlyphStream, &b, 1u)) {
      return PR_FALSE;
    }
    mag = (PRInt32)((k >> 1) * 256u + (PRUint32)b[0]);
    dx = (k & 1u) ? mag : -mag;
  } else if (idx < 84u) {
    PRUint32 k = idx - 20u;
    PRInt32 xMag;
    PRInt32 yMag;
    if (!RZWOFF2ReadBytes(aGlyphStream, &b, 1u)) {
      return PR_FALSE;
    }
    xMag = (PRInt32)(1u + ((k >> 4) & 3u) * 16u +
                     (((PRUint32)b[0] >> 4) & 0x0fu));
    yMag = (PRInt32)(1u + ((k >> 2) & 3u) * 16u +
                     ((PRUint32)b[0] & 0x0fu));
    dx = (k & 1u) ? xMag : -xMag;
    dy = (k & 2u) ? yMag : -yMag;
  } else if (idx < 120u) {
    PRUint32 k = idx - 84u;
    PRUint32 grp = k >> 2;
    PRInt32 xMag;
    PRInt32 yMag;
    if (!RZWOFF2ReadBytes(aGlyphStream, &b, 2u)) {
      return PR_FALSE;
    }
    xMag = (PRInt32)(1u + (grp / 3u) * 256u + (PRUint32)b[0]);
    yMag = (PRInt32)(1u + (grp % 3u) * 256u + (PRUint32)b[1]);
    dx = (k & 1u) ? xMag : -xMag;
    dy = (k & 2u) ? yMag : -yMag;
  } else if (idx < 124u) {
    PRUint32 k = idx - 120u;
    PRInt32 xMag;
    PRInt32 yMag;
    if (!RZWOFF2ReadBytes(aGlyphStream, &b, 3u)) {
      return PR_FALSE;
    }
    xMag = (PRInt32)(((PRUint32)b[0] << 4) | ((PRUint32)b[1] >> 4));
    yMag = (PRInt32)((((PRUint32)b[1] & 0x0fu) << 8) | (PRUint32)b[2]);
    dx = (k & 1u) ? xMag : -xMag;
    dy = (k & 2u) ? yMag : -yMag;
  } else {
    PRUint32 k = idx - 124u;
    PRInt32 xMag;
    PRInt32 yMag;
    if (!RZWOFF2ReadBytes(aGlyphStream, &b, 4u)) {
      return PR_FALSE;
    }
    xMag = (PRInt32)(((PRUint32)b[0] << 8) | (PRUint32)b[1]);
    yMag = (PRInt32)(((PRUint32)b[2] << 8) | (PRUint32)b[3]);
    dx = (k & 1u) ? xMag : -xMag;
    dy = (k & 2u) ? yMag : -yMag;
  }

  *aDx = dx;
  *aDy = dy;
  return PR_TRUE;
}

static PRInt16 RZClampS16(PRInt32 aVal)
{
  if (aVal < -32768) {
    return (PRInt16)-32768;
  }
  if (aVal > 32767) {
    return (PRInt16)32767;
  }
  return (PRInt16)aVal;
}

/* Reconstruct raw TrueType glyf and loca tables from a WOFF2 transform
   version 0 glyf stream (W3C WOFF2 spec sections 5.1 to 5.3).
   Caller owns *aOutGlyf and *aOutLoca (free with PR_Free). */
static PRBool RZDecodeWOFF2GlyfTransform(const unsigned char* aData,
                                         PRUint32 aLen,
                                         PRBool aHaveMaxp,
                                         PRUint16 aMaxpNumGlyphs,
                                         char** aOutGlyf,
                                         PRUint32* aOutGlyfLen,
                                         char** aOutLoca,
                                         PRUint32* aOutLocaLen,
                                         PRUint16* aOutIndexFormat)
{
  RZWOFF2Stream hdr;
  PRUint16 reserved = 0;
  PRUint16 optionFlags = 0;
  PRUint16 numGlyphs = 0;
  PRUint16 indexFormat = 0;
  PRUint32 streamSizes[7];
  RZWOFF2Stream streams[7];
  const unsigned char* bboxBitmap = nsnull;
  const unsigned char* overlapBitmap = nsnull;
  PRUint32 bboxBitmapLen = 0;
  PRUint32 off = 36u;
  PRUint32 s;
  PRUint32 g;
  PRUint32* locaOffsets = nsnull;
  RZWOFF2Buf glyfBuf;
  RZWOFF2Buf xBuf;
  RZWOFF2Buf yBuf;
  PRUint16* endPts = nsnull;
  PRUint32 endPtsCap = 0;
  PRUint8* rawFlags = nsnull;
  PRUint32 rawFlagsCap = 0;
  char* locaData = nsnull;
  PRUint32 locaLen = 0;
  PRUint16 outIndexFormat = 0;
  PRBool ok = PR_FALSE;

  *aOutGlyf = nsnull;
  *aOutGlyfLen = 0;
  *aOutLoca = nsnull;
  *aOutLocaLen = 0;
  *aOutIndexFormat = 0;

  memset(&glyfBuf, 0, sizeof(glyfBuf));
  memset(&xBuf, 0, sizeof(xBuf));
  memset(&yBuf, 0, sizeof(yBuf));
  glyfBuf.maxCap = RZ_WOFF2_MAX_GLYF_OUT;
  xBuf.maxCap = RZ_WOFF2_MAX_POINTS * 2u;
  yBuf.maxCap = RZ_WOFF2_MAX_POINTS * 2u;

  if (!aData || aLen < 36u) {
    return PR_FALSE;
  }

  hdr.data = aData;
  hdr.len = aLen;
  hdr.pos = 0;
  if (!RZWOFF2ReadBE16(&hdr, &reserved) ||
      !RZWOFF2ReadBE16(&hdr, &optionFlags) ||
      !RZWOFF2ReadBE16(&hdr, &numGlyphs) ||
      !RZWOFF2ReadBE16(&hdr, &indexFormat)) {
    return PR_FALSE;
  }
  if (reserved != 0 || (optionFlags & ~1u) != 0) {
    return PR_FALSE;
  }
  if (numGlyphs == 0) { /* PRUint16 naturally caps at 65535 */
    return PR_FALSE;
  }
  if (aHaveMaxp && numGlyphs != aMaxpNumGlyphs) {
    return PR_FALSE;
  }
  if (indexFormat != 0u && indexFormat != 1u) {
    return PR_FALSE;
  }

  for (s = 0; s < 7u; ++s) {
    if (!RZWOFF2ReadBE32(&hdr, &streamSizes[s])) {
      return PR_FALSE;
    }
    if (streamSizes[s] > aLen - off) {
      return PR_FALSE;
    }
    streams[s].data = aData + off;
    streams[s].len = streamSizes[s];
    streams[s].pos = 0;
    off += streamSizes[s];
  }

  if (optionFlags & 1u) {
    PRUint32 overlapLen = ((PRUint32)numGlyphs + 7u) >> 3;
    if (overlapLen > aLen - off) {
      return PR_FALSE;
    }
    overlapBitmap = aData + off;
    off += overlapLen;
  }

  /* streams[0]: nContour, [1]: nPoints, [2]: flag, [3]: glyph,
     [4]: composite, [5]: bbox, [6]: instruction. */
  bboxBitmapLen = (((PRUint32)numGlyphs + 31u) >> 5) * 4u;
  if (!RZWOFF2ReadBytes(&streams[5], &bboxBitmap, bboxBitmapLen)) {
    return PR_FALSE;
  }

  locaOffsets = (PRUint32*)PR_Malloc(((PRUint32)numGlyphs + 1u) *
                                     sizeof(PRUint32));
  if (!locaOffsets) {
    goto done;
  }

  for (g = 0; g < (PRUint32)numGlyphs; ++g) {
    PRInt16 nContour = 0;
    PRBool hasBbox = ((bboxBitmap[g >> 3] & (0x80u >> (g & 7u))) != 0);

    locaOffsets[g] = glyfBuf.len;
    if (!RZWOFF2ReadS16(&streams[0], &nContour)) {
      goto done;
    }

    if (nContour == 0) {
      /* Empty glyph: must not have an explicit bbox. */
      if (hasBbox) {
        goto done;
      }
      continue;
    }

    if (nContour == -1) {
      /* Composite glyph: explicit bbox is mandatory. */
      PRInt16 xMin = 0, yMin = 0, xMax = 0, yMax = 0;
      PRBool haveInstr = PR_FALSE;
      PRUint32 compCount = 0;
      PRBool more = PR_TRUE;

      if (!hasBbox ||
          !RZWOFF2ReadS16(&streams[5], &xMin) ||
          !RZWOFF2ReadS16(&streams[5], &yMin) ||
          !RZWOFF2ReadS16(&streams[5], &xMax) ||
          !RZWOFF2ReadS16(&streams[5], &yMax)) {
        goto done;
      }
      if (!RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)nContour) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)xMin) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)yMin) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)xMax) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)yMax)) {
        goto done;
      }

      while (more) {
        PRUint16 compFlags = 0;
        PRUint16 glyphIdx = 0;
        PRUint32 argSize;
        const unsigned char* argBytes = nsnull;

        if (compCount >= RZ_WOFF2_MAX_COMPONENTS) {
          goto done;
        }
        ++compCount;

        if (!RZWOFF2ReadBE16(&streams[4], &compFlags) ||
            !RZWOFF2ReadBE16(&streams[4], &glyphIdx)) {
          goto done;
        }
        argSize = (compFlags & RZ_COMP_ARG_1_AND_2_ARE_WORDS) ? 4u : 2u;
        if (compFlags & RZ_COMP_WE_HAVE_A_SCALE) {
          argSize += 2u;
        } else if (compFlags & RZ_COMP_WE_HAVE_AN_X_AND_Y_SCALE) {
          argSize += 4u;
        } else if (compFlags & RZ_COMP_WE_HAVE_A_TWO_BY_TWO) {
          argSize += 8u;
        }
        if (!RZWOFF2ReadBytes(&streams[4], &argBytes, argSize)) {
          goto done;
        }
        if (!RZWOFF2BufPushBE16(&glyfBuf, compFlags) ||
            !RZWOFF2BufPushBE16(&glyfBuf, glyphIdx) ||
            !RZWOFF2BufAppend(&glyfBuf, argBytes, argSize)) {
          goto done;
        }
        if (compFlags & RZ_COMP_WE_HAVE_INSTRUCTIONS) {
          haveInstr = PR_TRUE;
        }
        more = ((compFlags & RZ_COMP_MORE_COMPONENTS) != 0);
      }

      if (haveInstr) {
        PRUint16 instrLen = 0;
        const unsigned char* instrBytes = nsnull;
        if (!RZWOFF2Read255UInt16(&streams[3], &instrLen) ||
            !RZWOFF2ReadBytes(&streams[6], &instrBytes, instrLen)) {
          goto done;
        }
        if (!RZWOFF2BufPushBE16(&glyfBuf, instrLen) ||
            !RZWOFF2BufAppend(&glyfBuf, instrBytes, instrLen)) {
          goto done;
        }
      }
    } else if (nContour > 0) {
      /* Simple glyph. */
      PRUint32 numContours = (PRUint32)nContour;
      PRUint32 totalPoints = 0;
      PRUint32 c;
      PRUint32 p;
      PRInt32 curX = 0;
      PRInt32 curY = 0;
      PRInt32 minX = 0, minY = 0, maxX = 0, maxY = 0;
      PRInt16 xMin = 0, yMin = 0, xMax = 0, yMax = 0;
      PRUint16 instrLen = 0;
      const unsigned char* instrBytes = nsnull;
      PRBool overlapSimple = PR_FALSE;

      if (overlapBitmap &&
          ((overlapBitmap[g >> 3] & (0x80u >> (g & 7u))) != 0)) {
        overlapSimple = PR_TRUE;
      }

      if (numContours > endPtsCap) {
        PRUint16* nextEnd = (PRUint16*)PR_Realloc(endPts,
                                                  numContours * sizeof(PRUint16));
        if (!nextEnd) {
          goto done;
        }
        endPts = nextEnd;
        endPtsCap = numContours;
      }

      for (c = 0; c < numContours; ++c) {
        PRUint16 ptsInContour = 0;
        if (!RZWOFF2Read255UInt16(&streams[1], &ptsInContour)) {
          goto done;
        }
        if (ptsInContour == 0 ||
            (PRUint32)ptsInContour > RZ_WOFF2_MAX_POINTS - totalPoints) {
          goto done;
        }
        totalPoints += (PRUint32)ptsInContour;
        endPts[c] = (PRUint16)(totalPoints - 1u);
      }

      if (totalPoints > rawFlagsCap) {
        PRUint8* nextFlags = (PRUint8*)PR_Realloc(rawFlags, totalPoints);
        if (!nextFlags) {
          goto done;
        }
        rawFlags = nextFlags;
        rawFlagsCap = totalPoints;
      }

      xBuf.len = 0;
      yBuf.len = 0;

      for (p = 0; p < totalPoints; ++p) {
        PRUint8 wFlag = 0;
        PRBool onCurve = PR_FALSE;
        PRInt32 dx = 0;
        PRInt32 dy = 0;
        PRUint8 ttFlag = 0;

        if (!RZWOFF2ReadU8(&streams[2], &wFlag) ||
            !RZWOFF2DecodeTriplet(wFlag, &streams[3], &onCurve, &dx, &dy)) {
          goto done;
        }
        if (dx < -32768 || dx > 32767 || dy < -32768 || dy > 32767) {
          goto done;
        }
        curX += dx;
        curY += dy;
        if (p == 0) {
          minX = maxX = curX;
          minY = maxY = curY;
        } else {
          if (curX < minX) minX = curX;
          if (curX > maxX) maxX = curX;
          if (curY < minY) minY = curY;
          if (curY > maxY) maxY = curY;
        }

        if (onCurve) {
          ttFlag |= 0x01u;
        }
        if (p == 0 && overlapSimple) {
          ttFlag |= 0x40u;
        }

        if (dx == 0) {
          ttFlag |= 0x10u;
        } else if (dx >= -255 && dx <= 255) {
          ttFlag |= 0x02u;
          if (dx > 0) {
            ttFlag |= 0x10u;
          }
          if (!RZWOFF2BufPushU8(&xBuf, (PRUint8)(dx > 0 ? dx : -dx))) {
            goto done;
          }
        } else {
          if (!RZWOFF2BufPushBE16(&xBuf, (PRUint16)(PRInt16)dx)) {
            goto done;
          }
        }

        if (dy == 0) {
          ttFlag |= 0x20u;
        } else if (dy >= -255 && dy <= 255) {
          ttFlag |= 0x04u;
          if (dy > 0) {
            ttFlag |= 0x20u;
          }
          if (!RZWOFF2BufPushU8(&yBuf, (PRUint8)(dy > 0 ? dy : -dy))) {
            goto done;
          }
        } else {
          if (!RZWOFF2BufPushBE16(&yBuf, (PRUint16)(PRInt16)dy)) {
            goto done;
          }
        }

        rawFlags[p] = ttFlag;
      }

      if (!RZWOFF2Read255UInt16(&streams[3], &instrLen) ||
          !RZWOFF2ReadBytes(&streams[6], &instrBytes, instrLen)) {
        goto done;
      }

      if (hasBbox) {
        if (!RZWOFF2ReadS16(&streams[5], &xMin) ||
            !RZWOFF2ReadS16(&streams[5], &yMin) ||
            !RZWOFF2ReadS16(&streams[5], &xMax) ||
            !RZWOFF2ReadS16(&streams[5], &yMax)) {
          goto done;
        }
      } else {
        xMin = RZClampS16(minX);
        yMin = RZClampS16(minY);
        xMax = RZClampS16(maxX);
        yMax = RZClampS16(maxY);
      }

      /* Write TrueType simple glyph: header, endPts, instructions, flags,
         xCoordinates, yCoordinates. */
      if (!RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)nContour) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)xMin) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)yMin) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)xMax) ||
          !RZWOFF2BufPushBE16(&glyfBuf, (PRUint16)yMax)) {
        goto done;
      }
      for (c = 0; c < numContours; ++c) {
        if (!RZWOFF2BufPushBE16(&glyfBuf, endPts[c])) {
          goto done;
        }
      }
      if (!RZWOFF2BufPushBE16(&glyfBuf, instrLen) ||
          !RZWOFF2BufAppend(&glyfBuf, instrBytes, instrLen)) {
        goto done;
      }

      /* RLE-encode TrueType point flags. */
      p = 0;
      while (p < totalPoints) {
        PRUint8 f = rawFlags[p];
        PRUint32 run = 1u;
        while (p + run < totalPoints && rawFlags[p + run] == f && run < 256u) {
          ++run;
        }
        if (run >= 3u) {
          if (!RZWOFF2BufPushU8(&glyfBuf, (PRUint8)(f | 0x08u)) ||
              !RZWOFF2BufPushU8(&glyfBuf, (PRUint8)(run - 1u))) {
            goto done;
          }
        } else {
          PRUint32 r;
          for (r = 0; r < run; ++r) {
            if (!RZWOFF2BufPushU8(&glyfBuf, f)) {
              goto done;
            }
          }
        }
        p += run;
      }

      if (!RZWOFF2BufAppend(&glyfBuf, xBuf.data, xBuf.len) ||
          !RZWOFF2BufAppend(&glyfBuf, yBuf.data, yBuf.len)) {
        goto done;
      }
    } else {
      /* nContour < -1 is invalid. */
      goto done;
    }

    /* Pad each non-empty glyph to a 4-byte boundary. */
    while ((glyfBuf.len & 3u) != 0) {
      if (!RZWOFF2BufPushU8(&glyfBuf, 0u)) {
        goto done;
      }
    }
  }

  locaOffsets[numGlyphs] = glyfBuf.len;

  outIndexFormat = indexFormat;
  if (outIndexFormat == 0u && glyfBuf.len > 0x1FFFEu) {
    outIndexFormat = 1u;
  }
  locaLen = ((PRUint32)numGlyphs + 1u) * (outIndexFormat ? 4u : 2u);
  locaData = (char*)PR_Malloc(locaLen);
  if (!locaData) {
    goto done;
  }
  for (g = 0; g <= (PRUint32)numGlyphs; ++g) {
    if (outIndexFormat == 0u) {
      RZWriteBE16(locaData + g * 2u, (PRUint16)(locaOffsets[g] >> 1));
    } else {
      RZWriteBE32(locaData + g * 4u, locaOffsets[g]);
    }
  }

  *aOutGlyf = glyfBuf.data;
  *aOutGlyfLen = glyfBuf.len;
  glyfBuf.data = nsnull;
  *aOutLoca = locaData;
  *aOutLocaLen = locaLen;
  locaData = nsnull;
  *aOutIndexFormat = outIndexFormat;
  ok = PR_TRUE;

done:
  if (glyfBuf.data) PR_Free(glyfBuf.data);
  if (xBuf.data) PR_Free(xBuf.data);
  if (yBuf.data) PR_Free(yBuf.data);
  if (endPts) PR_Free(endPts);
  if (rawFlags) PR_Free(rawFlags);
  if (locaOffsets) PR_Free(locaOffsets);
  if (locaData) PR_Free(locaData);
  return ok;
}

/* Convert a WOFF2 font to a raw sfnt in aOut.  Supports null-transformed
   tables (transformVersion 0 for regular tables, 3 for glyf/loca) as well
   as the standard WOFF2 glyf/loca transform (transformVersion 0). */
static PRBool RZDecodeWOFF2(const char* aData, PRUint32 aLen, nsCString& aOut)
{
  PRUint32 flavor;
  PRUint32 numTables;
  PRUint32 totalCompSize;
  PRUint32 pos;
  PRUint32 compStart;
  PRUint32 decompLen;
  PRUint32 i;
  PRUint32* tags = nsnull;
  PRUint32* origLens = nsnull;
  PRUint32* streamLens = nsnull;
  PRUint32* streamOffs = nsnull;
  const char** datas = nsnull;
  char* decomp = nsnull;
  char* rebuiltGlyf = nsnull;
  PRUint32 rebuiltGlyfLen = 0;
  char* rebuiltLoca = nsnull;
  PRUint32 rebuiltLocaLen = 0;
  PRUint16 rebuiltIndexFormat = 0;
  PRInt32 glyfIdx = -1;
  PRInt32 locaIdx = -1;
  PRInt32 headIdx = -1;
  PRInt32 maxpIdx = -1;
  PRBool glyfTransformed = PR_FALSE;
  PRBool locaTransformed = PR_FALSE;
  RZBrotliDecodeFn pfnDecode = nsnull;
  size_t outLen = 0;
  PRBool ok = PR_FALSE;

  if (aLen < 48) {
    return PR_FALSE;
  }
  flavor = RZReadBE32(aData + 4);
  numTables = RZReadBE16(aData + 12);
  totalCompSize = RZReadBE32(aData + 20);
  if (numTables == 0 || numTables > 256) {
    return PR_FALSE;
  }

  tags = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  origLens = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  streamLens = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  streamOffs = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  datas = (const char**)PR_Malloc(numTables * sizeof(char*));
  if (!tags || !origLens || !streamLens || !streamOffs || !datas) {
    goto done;
  }

  pos = 48;
  decompLen = 0;
  for (i = 0; i < numTables; ++i) {
    unsigned char flags;
    PRUint32 used;
    PRUint32 tagIdx;
    PRUint32 transform;
    PRUint32 origLen;
    PRUint32 streamLen;
    if (pos >= aLen) {
      goto done;
    }
    flags = (unsigned char)aData[pos++];
    tagIdx = flags & 0x3f;
    transform = (PRUint32)(flags >> 6);
    if (tagIdx == 0x3f) {
      if (pos + 4 > aLen) {
        goto done;
      }
      tags[i] = RZTagFrom4(aData + pos);
      pos += 4;
    } else {
      tags[i] = RZTagFrom4(RZWOFF2KnownTags[tagIdx]);
    }
    origLen = RZReadBase128(aData + pos, aLen - pos, &used);
    if (used == 0) {
      goto done;
    }
    pos += used;

    if (tags[i] == RZTagFrom4("glyf")) {
      if (glyfIdx >= 0) {
        goto done;
      }
      glyfIdx = (PRInt32)i;
      if (transform == 0u) {
        glyfTransformed = PR_TRUE;
        streamLen = RZReadBase128(aData + pos, aLen - pos, &used);
        if (used == 0) {
          goto done;
        }
        pos += used;
      } else if (transform == 3u) {
        streamLen = origLen;
      } else {
        goto done;
      }
    } else if (tags[i] == RZTagFrom4("loca")) {
      if (locaIdx >= 0) {
        goto done;
      }
      locaIdx = (PRInt32)i;
      if (transform == 0u) {
        locaTransformed = PR_TRUE;
        streamLen = RZReadBase128(aData + pos, aLen - pos, &used);
        if (used == 0 || streamLen != 0u) {
          goto done;
        }
        pos += used;
      } else if (transform == 3u) {
        streamLen = origLen;
      } else {
        goto done;
      }
    } else {
      if (transform != 0u) {
        goto done;
      }
      streamLen = origLen;
      if (tags[i] == RZTagFrom4("head")) {
        headIdx = (PRInt32)i;
      } else if (tags[i] == RZTagFrom4("maxp")) {
        maxpIdx = (PRInt32)i;
      }
    }

    origLens[i] = origLen;
    streamLens[i] = streamLen;
    streamOffs[i] = decompLen;
    if (streamLen > RZ_WOFF2_MAX_SFNT_SIZE ||
        decompLen > RZ_WOFF2_MAX_SFNT_SIZE - streamLen) {
      goto done; /* sanity cap and overflow guard */
    }
    decompLen += streamLen;
  }

  if (glyfTransformed != locaTransformed) {
    goto done;
  }

  compStart = pos;
  if (totalCompSize == 0 || totalCompSize > aLen - compStart) {
    goto done;
  }

  if (!RZLoadBrotli(&pfnDecode)) {
    goto done;
  }
  decomp = (char*)PR_Malloc(decompLen ? decompLen : 1);
  if (!decomp) {
    goto done;
  }
  {
    int drc = pfnDecode((const unsigned char*)(aData + compStart), totalCompSize,
                (unsigned char*)decomp, decompLen, &outLen);
    if (drc != 1 || outLen != decompLen) {
      goto done;
    }
  }

  for (i = 0; i < numTables; ++i) {
    datas[i] = decomp + streamOffs[i];
  }

  if (glyfTransformed) {
    PRBool haveMaxp = PR_FALSE;
    PRUint16 maxpGlyphs = 0;
    if (maxpIdx >= 0 && origLens[maxpIdx] >= 6u) {
      haveMaxp = PR_TRUE;
      maxpGlyphs = RZReadBE16(decomp + streamOffs[maxpIdx] + 4u);
    }
    if (!RZDecodeWOFF2GlyfTransform(
          (const unsigned char*)(decomp + streamOffs[glyfIdx]),
          streamLens[glyfIdx],
          haveMaxp, maxpGlyphs,
          &rebuiltGlyf, &rebuiltGlyfLen,
          &rebuiltLoca, &rebuiltLocaLen,
          &rebuiltIndexFormat)) {
      goto done;
    }
    datas[glyfIdx] = rebuiltGlyf;
    origLens[glyfIdx] = rebuiltGlyfLen;
    datas[locaIdx] = rebuiltLoca;
    origLens[locaIdx] = rebuiltLocaLen;
    if (headIdx >= 0 && origLens[headIdx] >= 54u) {
      RZWriteBE16(decomp + streamOffs[headIdx] + 50u, rebuiltIndexFormat);
    }
  }

  ok = RZBuildSfnt(flavor, tags, datas, origLens, numTables, aOut);

done:
  if (rebuiltGlyf) PR_Free(rebuiltGlyf);
  if (rebuiltLoca) PR_Free(rebuiltLoca);
  if (decomp) {
    PR_Free(decomp);
  }
  if (tags) PR_Free(tags);
  if (origLens) PR_Free(origLens);
  if (streamLens) PR_Free(streamLens);
  if (streamOffs) PR_Free(streamOffs);
  if (datas) PR_Free(datas);
  return ok;
}

/* ------------------------------------------------------------------ */
/* sfnt face patching: font-family alias + weight/style descriptors    */
/* ------------------------------------------------------------------ */

static PRBool RZSfntFindTable(const char* aSfnt, PRUint32 aLen,
                              PRUint32 aTag, PRUint32* aOff, PRUint32* aTableLen)
{
  PRUint32 numTables;
  PRUint32 i;
  if (aLen < 12) {
    return PR_FALSE;
  }
  numTables = RZReadBE16(aSfnt + 4);
  if (12 + numTables * 16 > aLen) {
    return PR_FALSE;
  }
  for (i = 0; i < numTables; ++i) {
    const char* rec = aSfnt + 12 + i * 16;
    if (RZReadBE32(rec) == aTag) {
      *aOff = RZReadBE32(rec + 8);
      *aTableLen = RZReadBE32(rec + 12);
      if ((PRUint64)*aOff + *aTableLen > aLen) {
        return PR_FALSE;
      }
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

/* Encode a UTF-16 string as UTF-16BE (platform 3) or lossy ASCII/latin1
   (platform 1) into aOut. */
static void RZEncodeNameString(const nsAString& aStr, PRUint16 aPlatform,
                               nsCString& aOut)
{
  PRUint32 i;
  PRUint32 len = aStr.Length();
  aOut.Truncate();
  if (aPlatform == 3) {
    nsPromiseFlatString flat(aStr);
    const PRUnichar* chars = flat.get();
    for (i = 0; i < len; ++i) {
      char b[2];
      RZWriteBE16(b, (PRUint16)chars[i]);
      aOut.Append(b, 2);
    }
  } else {
    nsCAutoString utf8;
    utf8 = NS_ConvertUTF16toUTF8(aStr);
    aOut = utf8;
  }
}

/* Rewrite the sfnt so that the CSS @font-face descriptors take effect:
   - font-family alias: name records 1 (and 16 when present) are replaced
     with the alias, so platform matching by family name hits the alias even
     when the sfnt internal name differs;
   - font-weight: OS/2.usWeightClass and head.macStyle bold bit;
   - font-style: head.macStyle italic bit and post.italicAngle.
   aSfnt is the decoded sfnt; the patched sfnt is returned in aOut. */
static PRBool RZPatchSfntFace(const nsCString& aSfnt,
                              const nsAString& aFamilyAlias,
                              PRBool aApplyAlias,
                              const nsAString& aWeight,
                              const nsAString& aStyle,
                              nsCString& aOut)
{
  PRUint32 sfntLen = aSfnt.Length();
  const char* sfnt = aSfnt.get();
  PRUint32 numTables;
  PRUint32 i;
  PRUint32 nameOff = 0, nameLen = 0;
  PRUint32 os2Off = 0, os2Len = 0;
  PRUint32 headOff = 0, headLen = 0;
  PRUint32 postOff = 0, postLen = 0;
  char* work = nsnull;
  nsCString newName;
  PRUint32* tags = nsnull;
  const char** datas = nsnull;
  PRUint32* lens = nsnull;
  PRBool ok = PR_FALSE;

  if (sfntLen < 12) {
    return PR_FALSE;
  }
  numTables = RZReadBE16(sfnt + 4);
  if (12 + numTables * 16 > sfntLen) {
    return PR_FALSE;
  }

  tags = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  datas = (const char**)PR_Malloc(numTables * sizeof(char*));
  lens = (PRUint32*)PR_Malloc(numTables * sizeof(PRUint32));
  work = (char*)PR_Malloc(sfntLen ? sfntLen : 1);
  if (!tags || !datas || !lens || !work) {
    goto done;
  }
  memcpy(work, sfnt, sfntLen);

  if (!RZSfntFindTable(work, sfntLen, RZTagFrom4("name"), &nameOff, &nameLen)) {
    goto done;
  }
  RZSfntFindTable(work, sfntLen, RZTagFrom4("OS/2"), &os2Off, &os2Len);
  RZSfntFindTable(work, sfntLen, RZTagFrom4("head"), &headOff, &headLen);
  RZSfntFindTable(work, sfntLen, RZTagFrom4("post"), &postOff, &postLen);

  /* --- weight / style descriptors (in-place, same length) --- */
  if (!aWeight.IsEmpty()) {
    nsAutoString w(aWeight);
    PRInt32 weightVal = 0;
    if (w.LowerCaseEqualsLiteral("bold") || w.LowerCaseEqualsLiteral("bolder")) {
      weightVal = 700;
    } else if (w.LowerCaseEqualsLiteral("normal") || w.LowerCaseEqualsLiteral("lighter")) {
      weightVal = 400;
    } else {
      weightVal = atoi(NS_LossyConvertUCS2toASCII(w).get());
    }
    if (weightVal > 0 && os2Off && os2Len >= 6) {
      RZWriteBE16(work + os2Off + 4, (PRUint16)weightVal); /* usWeightClass */
    }
    if (headOff && headLen >= 46) {
      PRUint16 macStyle = RZReadBE16(work + headOff + 44);
      if (weightVal >= 600) {
        macStyle |= 0x0001; /* bold */
      } else {
        macStyle &= (PRUint16)~0x0001u;
      }
      RZWriteBE16(work + headOff + 44, macStyle);
    }
  }
  if (!aStyle.IsEmpty()) {
    nsAutoString s(aStyle);
    PRBool italic = s.LowerCaseEqualsLiteral("italic") ||
                    s.LowerCaseEqualsLiteral("oblique");
    if (headOff && headLen >= 46) {
      PRUint16 macStyle = RZReadBE16(work + headOff + 44);
      if (italic) {
        macStyle |= 0x0002; /* italic */
      } else {
        macStyle &= (PRUint16)~0x0002u;
      }
      RZWriteBE16(work + headOff + 44, macStyle);
    }
    if (postOff && postLen >= 8) {
      /* italicAngle is a 16.16 fixed at offset 4; -12 degrees when italic */
      RZWriteBE32(work + postOff + 4, italic ? 0xFFF40000u : 0u);
    }
  }

  /* --- family alias: rebuild the 'name' table --- */
  if (aApplyAlias && !aFamilyAlias.IsEmpty()) {
    const char* nameTbl = work + nameOff;
    PRUint32 count;
    PRUint32 stringOffset;
    PRUint32 recCount;
    PRUint32 r;
    PRUint32 newCount;
    PRUint32 storageLen;
    PRUint32 curStr;
    nsCString aliasP3;
    nsCString aliasP1;
    PRBool haveName1 = PR_FALSE;
    char* nt;

    if (nameLen < 6) {
      goto done;
    }
    count = RZReadBE16(nameTbl + 2);
    stringOffset = RZReadBE16(nameTbl + 4);
    if (6 + count * 12 > nameLen) {
      goto done;
    }
    RZEncodeNameString(aFamilyAlias, 3, aliasP3);
    RZEncodeNameString(aFamilyAlias, 1, aliasP1);

    /* First pass: count records, check for a nameID 1, compute storage. */
    newCount = count;
    storageLen = 0;
    for (r = 0; r < count; ++r) {
      const char* rec = nameTbl + 6 + r * 12;
      PRUint16 platformID = RZReadBE16(rec);
      PRUint16 nameID = RZReadBE16(rec + 6);
      PRUint16 length = RZReadBE16(rec + 8);
      PRUint16 offset = RZReadBE16(rec + 10);
      if (nameID == 1) {
        haveName1 = PR_TRUE;
      }
      if ((nameID == 1 || nameID == 16) &&
          (PRUint32)stringOffset + offset + length <= nameLen) {
        storageLen += (platformID == 3) ? aliasP3.Length() : aliasP1.Length();
      } else {
        if ((PRUint32)stringOffset + offset + length <= nameLen) {
          storageLen += length;
        }
      }
    }
    if (!haveName1) {
      newCount += 2; /* add platform 3 and platform 1 family records */
      storageLen += aliasP3.Length() + aliasP1.Length();
    }

    newName.SetLength(6 + newCount * 12 + storageLen);
    nt = newName.BeginWriting();
    if (!nt) {
      goto done;
    }
    memset(nt, 0, newName.Length());
    RZWriteBE16(nt + 0, 0); /* format 0 */
    RZWriteBE16(nt + 2, (PRUint16)newCount);
    RZWriteBE16(nt + 4, (PRUint16)(6 + newCount * 12));
    curStr = 6 + newCount * 12;

    recCount = 0;
    for (r = 0; r < count; ++r) {
      const char* rec = nameTbl + 6 + r * 12;
      PRUint16 platformID = RZReadBE16(rec);
      PRUint16 encodingID = RZReadBE16(rec + 2);
      PRUint16 languageID = RZReadBE16(rec + 4);
      PRUint16 nameID = RZReadBE16(rec + 6);
      PRUint16 length = RZReadBE16(rec + 8);
      PRUint16 offset = RZReadBE16(rec + 10);
      char* nrec = nt + 6 + recCount * 12;
      const nsCString* repl = nsnull;
      PRUint32 slen;
      if ((PRUint32)stringOffset + offset + length > nameLen) {
        continue; /* drop out-of-range records */
      }
      if (nameID == 1 || nameID == 16) {
        repl = (platformID == 3) ? &aliasP3 : &aliasP1;
      }
      RZWriteBE16(nrec + 0, platformID);
      RZWriteBE16(nrec + 2, encodingID);
      RZWriteBE16(nrec + 4, languageID);
      RZWriteBE16(nrec + 6, nameID);
      if (repl) {
        slen = repl->Length();
        RZWriteBE16(nrec + 8, (PRUint16)slen);
        RZWriteBE16(nrec + 10, (PRUint16)(curStr - (6 + newCount * 12)));
        memcpy(nt + curStr, repl->get(), slen);
        curStr += slen;
      } else {
        RZWriteBE16(nrec + 8, length);
        RZWriteBE16(nrec + 10, (PRUint16)(curStr - (6 + newCount * 12)));
        memcpy(nt + curStr, nameTbl + stringOffset + offset, length);
        curStr += length;
      }
      ++recCount;
    }
    if (!haveName1) {
      /* platform 3, encoding 1, language 0x409 */
      char* nrec = nt + 6 + recCount * 12;
      RZWriteBE16(nrec + 0, 3);
      RZWriteBE16(nrec + 2, 1);
      RZWriteBE16(nrec + 4, 0x0409);
      RZWriteBE16(nrec + 6, 1);
      RZWriteBE16(nrec + 8, (PRUint16)aliasP3.Length());
      RZWriteBE16(nrec + 10, (PRUint16)(curStr - (6 + newCount * 12)));
      memcpy(nt + curStr, aliasP3.get(), aliasP3.Length());
      curStr += aliasP3.Length();
      ++recCount;
      /* platform 1, encoding 0, language 0 */
      nrec = nt + 6 + recCount * 12;
      RZWriteBE16(nrec + 0, 1);
      RZWriteBE16(nrec + 2, 0);
      RZWriteBE16(nrec + 4, 0);
      RZWriteBE16(nrec + 6, 1);
      RZWriteBE16(nrec + 8, (PRUint16)aliasP1.Length());
      RZWriteBE16(nrec + 10, (PRUint16)(curStr - (6 + newCount * 12)));
      memcpy(nt + curStr, aliasP1.get(), aliasP1.Length());
      curStr += aliasP1.Length();
      ++recCount;
    }

    /* Replace the name table in the working sfnt. */
    for (i = 0; i < numTables; ++i) {
      const char* rec = work + 12 + i * 16;
      tags[i] = RZReadBE32(rec);
      datas[i] = work + RZReadBE32(rec + 8);
      lens[i] = RZReadBE32(rec + 12);
      if (tags[i] == RZTagFrom4("name")) {
        datas[i] = newName.get();
        lens[i] = newName.Length();
      }
    }
    ok = RZBuildSfnt(RZReadBE32(work), tags, datas, lens, numTables, aOut);
    goto done;
  }

  /* No alias: still emit the (weight/style-patched) sfnt via rebuild so the
     patched OS/2/head/post tables are picked up. */
  for (i = 0; i < numTables; ++i) {
    const char* rec = work + 12 + i * 16;
    tags[i] = RZReadBE32(rec);
    datas[i] = work + RZReadBE32(rec + 8);
    lens[i] = RZReadBE32(rec + 12);
  }
  ok = RZBuildSfnt(RZReadBE32(work), tags, datas, lens, numTables, aOut);

done:
  if (work) {
    PR_Free(work);
  }
  if (tags) PR_Free(tags);
  if (datas) PR_Free(datas);
  if (lens) PR_Free(lens);
  return ok;
}

/* ------------------------------------------------------------------ */
/* Platform registration                                               */
/* ------------------------------------------------------------------ */

static nsresult RZWriteTempFontFile(const char* aData, PRUint32 aLen,
                                    nsCString& aPathOut)
{
  static PRUint32 sCounter = 0;
  char pathBuf[1024];
  const char* dir = nsnull;
  FILE* f;

#if defined(XP_WIN)
  char dirBuf[1024];
  DWORD dirLen = GetTempPathA(sizeof(dirBuf), dirBuf);
  if (dirLen == 0 || dirLen > sizeof(dirBuf)) {
    return NS_ERROR_FAILURE;
  }
  if (GetTempFileNameA(dirBuf, "rzf", 0, pathBuf) == 0) {
    return NS_ERROR_FAILURE;
  }
#else
  dir = getenv("TMPDIR");
  if (!dir || !*dir) {
    dir = "/tmp";
  }
  ++sCounter;
  PR_snprintf(pathBuf, sizeof(pathBuf), "%s/rzfont-%lu-%lu.ttf",
              dir, (unsigned long)PR_Now(), (unsigned long)sCounter);
#endif

  f = fopen(pathBuf, "wb");
  if (!f) {
    return NS_ERROR_FAILURE;
  }
  if (fwrite(aData, 1, aLen, f) != aLen) {
    fclose(f);
    return NS_ERROR_FAILURE;
  }
  fclose(f);
  aPathOut.Assign(pathBuf);
  return NS_OK;
}

#if defined(XP_WIN)
typedef HANDLE (WINAPI *PFNAddFontMemResourceEx)(void*, DWORD, void*, DWORD*);
#endif

/* Register raw sfnt data with the platform font system.  Never imports a
   Win2000+ font API unconditionally. */
static nsresult RZRegisterFontData(const char* aData, PRUint32 aLen)
{
#if defined(XP_UNIX) && defined(MOZ_ENABLE_XFT)
  /* Fontconfig: add as an application font of the current config.  The
     temp file is intentionally never deleted; fontconfig may re-read it. */
  nsCString path;
  nsresult rv = RZWriteTempFontFile(aData, aLen, path);
  if (NS_FAILED(rv)) {
    return rv;
  }
  if (FcConfigAppFontAddFile(0, (const FcChar8*)path.get()) != FcTrue) {
    return NS_ERROR_FAILURE;
  }
  return NS_OK;
#elif defined(XP_WIN)
  HMODULE gdi = GetModuleHandleA("gdi32.dll");
  if (gdi) {
    PFNAddFontMemResourceEx addMem =
      (PFNAddFontMemResourceEx)GetProcAddress(gdi, "AddFontMemResourceEx");
    if (addMem) {
      DWORD count = 0;
      HANDLE h = addMem((void*)aData, (DWORD)aLen, nsnull, &count);
      if (h && count > 0) {
        return NS_OK;
      }
    }
  }
  /* Win95 fallback: temp file + AddFontResourceA (present since Win3.1). */
  {
    nsCString path;
    nsresult rv = RZWriteTempFontFile(aData, aLen, path);
    if (NS_FAILED(rv)) {
      return rv;
    }
    if (AddFontResourceA(path.get()) == 0) {
      return NS_ERROR_FAILURE;
    }
    return NS_OK;
  }
#else
  /* No user-font API on this platform: accept silently. */
  (void)aData;
  (void)aLen;
  return NS_OK;
#endif
}

/* After an asynchronously loaded font is registered with the platform,
   flush every window's gfx font cache so the next layout re-resolves the
   family instead of reusing the pre-registration fallback metrics. */
static void RZFlushWindowFontCache(nsIDOMWindow* aWin)
{
  nsCOMPtr<nsIDocShell> ds = do_QueryInterface(aWin);
  if (!ds) {
    return;
  }
  nsCOMPtr<nsIPresShell> ps;
  if (NS_FAILED(ds->GetPresShell(getter_AddRefs(ps))) || !ps) {
    return;
  }
  nsPresContext* pc = ps->GetPresContext();
  if (!pc) {
    return;
  }
  nsIDeviceContext* dc = pc->DeviceContext();
  if (dc) {
    dc->FlushFontCache();
  }
}

static void RZFlushFontCaches()
{
  nsCOMPtr<nsIWindowMediator> wm =
    do_GetService("@mozilla.org/appshell/window-mediator;1");
  if (!wm) {
    return;
  }
  /* Most recent browser window first (the nsnull lookup tends to return the
     hidden window), then most recent window of any type, then all windows. */
  nsAutoString browserType(NS_ConvertASCIItoUCS2("navigator:browser"));
  nsCOMPtr<nsIDOMWindowInternal> recentBrowser;
  if (NS_SUCCEEDED(wm->GetMostRecentWindow(browserType.get(),
                                           getter_AddRefs(recentBrowser))) &&
      recentBrowser) {
    nsCOMPtr<nsIDOMWindow> win = do_QueryInterface(recentBrowser);
    if (win) {
      RZFlushWindowFontCache(win);
    }
  }
  nsCOMPtr<nsIDOMWindowInternal> recent;
  if (NS_SUCCEEDED(wm->GetMostRecentWindow(nsnull, getter_AddRefs(recent))) && recent) {
    nsCOMPtr<nsIDOMWindow> recentWin = do_QueryInterface(recent);
    if (recentWin) {
      RZFlushWindowFontCache(recentWin);
    }
  }
  nsCOMPtr<nsISimpleEnumerator> iter;
  if (NS_SUCCEEDED(wm->GetEnumerator(nsnull, getter_AddRefs(iter))) && iter) {
    for (;;) {
      PRBool more = PR_FALSE;
      nsCOMPtr<nsISupports> sup;
      if (NS_FAILED(iter->GetNext(getter_AddRefs(sup))) || !sup) {
        break;
      }
      nsCOMPtr<nsIDOMWindow> win = do_QueryInterface(sup);
      if (win) {
        RZFlushWindowFontCache(win);
      }
      iter->HasMoreElements(&more);
      if (!more) {
        break;
      }
    }
  }
}

/* ------------------------------------------------------------------ */
/* Decode + patch + register one downloaded font file                  */
/* ------------------------------------------------------------------ */

static nsresult RZProcessUserFont(const nsAString& aFamily,
                                  const nsAString& aWeight,
                                  const nsAString& aStyle,
                                  const nsCString& aData)
{
  nsCString sfnt;
  nsCString patched;
  const char* raw;
  PRUint32 rawLen;

  raw = aData.get();
  rawLen = aData.Length();
  if (RZIsWOFF2(raw, rawLen)) {
    if (!RZPrefEnabled("retrozilla.font-face.woff2", PR_TRUE)) {
      return NS_ERROR_NOT_AVAILABLE;
    }
    if (!RZDecodeWOFF2(raw, rawLen, sfnt)) {
      return NS_ERROR_INVALID_ARG;
    }
    raw = sfnt.get();
    rawLen = sfnt.Length();
  } else if (RZIsWOFF(raw, rawLen)) {
    if (!RZDecodeWOFF(raw, rawLen, sfnt)) {
      return NS_ERROR_INVALID_ARG;
    }
    raw = sfnt.get();
    rawLen = sfnt.Length();
  } else if (!RZIsRawSfnt(raw, rawLen)) {
    return NS_ERROR_INVALID_ARG;
  }

  if (!RZPatchSfntFace(sfnt.Length() ? sfnt : aData, aFamily,
                       RZPrefEnabled("retrozilla.font-face.alias", PR_TRUE),
                       aWeight, aStyle, patched) || patched.Length() == 0) {
    /* Patching is best-effort: fall back to the unpatched sfnt. */
    if (NS_FAILED(RZRegisterFontData(raw, rawLen))) {
      return NS_ERROR_FAILURE;
    }
  } else if (NS_FAILED(RZRegisterFontData(patched.get(), patched.Length()))) {
    return NS_ERROR_FAILURE;
  }
  /* The font arrived off the parse path: make existing documents re-resolve
     font families instead of keeping the fallback metrics. */
  RZFlushFontCaches();
  return NS_OK;
}

/* ------------------------------------------------------------------ */
/* Asynchronous font fetch                                             */
/* ------------------------------------------------------------------ */

/* Stream listener that accumulates the font file off the CSS parse path
   and processes it in OnStopRequest, so @font-face never blocks the main
   thread on the network.  Defined inline in this header-only TU; both
   libgklayout and gfxshared_s compile their own private copy. */
class RZUserFontFetch : public nsIStreamListener
{
public:
  RZUserFontFetch(const nsAString& aFamily, const nsAString& aWeight,
                  const nsAString& aStyle, const nsStringArray& aCandidates)
    : mRefCnt(0), mFamily(aFamily), mWeight(aWeight), mStyle(aStyle), mIndex(0)
  {
    mCandidates.Clear();
    mCandidates = aCandidates;
  }

  nsresult StartNext()
  {
    while (mIndex < mCandidates.Count()) {
      nsAutoString urlSpec;
      mCandidates.StringAt(mIndex, urlSpec);
      ++mIndex;
      if (urlSpec.IsEmpty()) {
        continue;
      }
      nsCOMPtr<nsIURI> uri;
      nsresult rv = NS_NewURI(getter_AddRefs(uri), urlSpec);
      if (NS_FAILED(rv) || !uri) {
        continue;
      }
      mData.Truncate();
      AddRef(); /* kickoff reference, dropped in OnStopRequest */
      rv = NS_OpenURI(this, nsnull, uri);
      if (NS_SUCCEEDED(rv)) {
        return NS_OK;
      }
      Release();
    }
    return NS_ERROR_FAILURE;
  }

  NS_IMETHOD QueryInterface(const nsIID& aIID, void** aResult)
  {
    if (!aResult) {
      return NS_ERROR_NULL_POINTER;
    }
    if (aIID.Equals(NS_GET_IID(nsISupports)) ||
        aIID.Equals(NS_GET_IID(nsIRequestObserver)) ||
        aIID.Equals(NS_GET_IID(nsIStreamListener))) {
      *aResult = (nsIStreamListener*)this;
      AddRef();
      return NS_OK;
    }
    *aResult = nsnull;
    return NS_ERROR_NO_INTERFACE;
  }
  NS_IMETHODIMP_(nsrefcnt) AddRef()
  {
    return (nsrefcnt)PR_AtomicIncrement(&mRefCnt);
  }
  NS_IMETHODIMP_(nsrefcnt) Release()
  {
    PRInt32 c = PR_AtomicDecrement(&mRefCnt);
    if (c == 0) {
      delete this;
    }
    return (nsrefcnt)c;
  }

  NS_IMETHOD OnStartRequest(nsIRequest* aRequest, nsISupports* aCtxt)
  {
    (void)aRequest;
    (void)aCtxt;
    return NS_OK;
  }
  NS_IMETHOD OnDataAvailable(nsIRequest* aRequest, nsISupports* aCtxt,
                             nsIInputStream* aStream,
                             PRUint32 aSourceOffset, PRUint32 aCount)
  {
    char buf[4096];
    PRUint32 n;
    nsresult rv;
    (void)aRequest;
    (void)aCtxt;
    (void)aSourceOffset;
    while (aCount > 0) {
      PRUint32 chunk = (aCount < (PRUint32)sizeof(buf)) ? aCount
                                                         : (PRUint32)sizeof(buf);
      rv = aStream->Read(buf, chunk, &n);
      if (NS_FAILED(rv)) {
        return rv;
      }
      if (n == 0) {
        break;
      }
      mData.Append(buf, n);
      aCount -= n;
    }
    return NS_OK;
  }
  NS_IMETHOD OnStopRequest(nsIRequest* aRequest, nsISupports* aCtxt,
                           nsresult aStatus)
  {
    PRBool loaded = PR_FALSE;
    (void)aCtxt;
    if (NS_SUCCEEDED(aStatus) && mData.Length() > 0) {
      PRBool httpOk = PR_TRUE;
      if (aRequest) {
        nsCOMPtr<nsIHttpChannel> httpChan = do_QueryInterface(aRequest);
        if (httpChan) {
          PRBool succeeded = PR_TRUE;
          if (NS_SUCCEEDED(httpChan->GetRequestSucceeded(&succeeded)) &&
              !succeeded) {
            httpOk = PR_FALSE;
          }
        }
      }
      if (httpOk &&
          NS_SUCCEEDED(RZProcessUserFont(mFamily, mWeight, mStyle, mData))) {
        loaded = PR_TRUE;
      }
    }
    mData.Truncate();
    if (!loaded) {
      StartNext();
    }
    Release(); /* drop the kickoff reference */
    return NS_OK;
  }

private:
  virtual ~RZUserFontFetch() {}
  PRInt32 mRefCnt;
  nsAutoString mFamily;
  nsAutoString mWeight;
  nsAutoString mStyle;
  nsStringArray mCandidates;
  PRInt32 mIndex;
  nsCString mData;
};

/* ------------------------------------------------------------------ */
/* Public entry point used by layout/style/nsCSSParserAtRules.cpp      */
/* ------------------------------------------------------------------ */

static nsresult RZLoadUserFontFace(const nsAString& aFamily,
                                   const nsAString& aWeight,
                                   const nsAString& aStyle,
                                   const nsStringArray& aURLSpecs)
{
  static nsVoidArray seenURLs;
  static PRLock* seenLock = nsnull;
  nsStringArray candidates;
  nsCAutoString spec;
  RZUserFontFetch* listener;
  nsresult rv;
  PRInt32 i;
  PRInt32 count;
  PRInt32 srcCount;
  PRInt32 limit;
  PRBool seen = PR_FALSE;
  PRBool fallbackEnabled;

  srcCount = aURLSpecs.Count();
  if (srcCount <= 0) {
    return NS_ERROR_INVALID_ARG;
  }

  fallbackEnabled = RZPrefEnabled("retrozilla.font-face.src-fallback", PR_TRUE);
  limit = fallbackEnabled ? srcCount : 1;
  for (i = 0; i < limit; ++i) {
    nsAutoString url;
    aURLSpecs.StringAt(i, url);
    if (!url.IsEmpty()) {
      candidates.AppendString(url);
    }
  }
  if (candidates.Count() == 0) {
    return NS_ERROR_MALFORMED_URI;
  }

  /* Dedup key: family + weight + style + candidate URL list, because several
     @font-face rules may share one src URL under different family aliases and
     fallback candidates must still be tried on failure. */
  spec.Assign(NS_ConvertUTF16toUTF8(aFamily));
  spec.Append('\n');
  spec.Append(NS_ConvertUTF16toUTF8(aWeight));
  spec.Append('\n');
  spec.Append(NS_ConvertUTF16toUTF8(aStyle));
  count = candidates.Count();
  for (i = 0; i < count; ++i) {
    nsAutoString url;
    candidates.StringAt(i, url);
    spec.Append('\n');
    spec.Append(NS_ConvertUTF16toUTF8(url));
  }

  if (!seenLock) {
    seenLock = PR_NewLock();
  }
  if (seenLock) {
    PR_Lock(seenLock);
  }
  count = seenURLs.Count();
  for (i = 0; i < count; ++i) {
    nsCString* s = NS_STATIC_CAST(nsCString*, seenURLs.ElementAt(i));
    if (s && s->Equals(spec)) {
      seen = PR_TRUE;
      break;
    }
  }
  if (!seen) {
    nsCString* copy = new nsCString(spec);
    if (copy) {
      seenURLs.AppendElement(copy);
    }
  }
  if (seenLock) {
    PR_Unlock(seenLock);
  }
  if (seen) {
    return NS_OK;
  }

  listener = new RZUserFontFetch(aFamily, aWeight, aStyle, candidates);
  if (!listener) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  listener->AddRef(); /* local guard across StartNext() */
  rv = listener->StartNext();
  listener->Release();
  return rv;
}

static nsresult RZLoadUserFontFace(const nsAString& aFamily,
                                   const nsAString& aWeight,
                                   const nsAString& aStyle,
                                   const nsAString& aURLSpec)
{
  nsStringArray urls;
  if (aURLSpec.IsEmpty()) {
    return NS_ERROR_MALFORMED_URI;
  }
  urls.AppendString(aURLSpec);
  return RZLoadUserFontFace(aFamily, aWeight, aStyle, urls);
}

#endif /* nsRZUserFontSet_h__ */
