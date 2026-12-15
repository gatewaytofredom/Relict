/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*-
 *
 * ***** BEGIN LICENSE BLOCK *****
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

/*
 * nsSVGDecoder: imgIDecoder for image/svg+xml (RetroZilla card 172).
 * Buffers the whole SVG document, then rasterizes it with nsSVGRenderer
 * into a single gfxIImageFrame.
 */

#include "nsSVGDecoder.h"
#include "nsSVGRenderer.h"

#include "nsMemory.h"
#include "nsRect.h"

#include "nsIComponentManager.h"
#include "nsIInputStream.h"

#include "imgIContainerObserver.h"

#include "nspr.h"

#ifdef PR_LOGGING
PRLogModuleInfo *gSVGLog = PR_NewLogModule("SVGDecoder");
#endif

/* refuse to buffer more than this much SVG source (8 MB) */
#define NS_SVG_MAX_SOURCE (8u * 1024u * 1024u)

/* case-insensitive search for "</svg" in the buffered source */
static PRBool svgDocLooksComplete(const nsCString &src, PRUint32 *aScanPos);

NS_IMPL_ISUPPORTS1(nsSVGDecoder, imgIDecoder)

nsSVGDecoder::nsSVGDecoder() :
  mScanPos(0),
  mDecoded(PR_FALSE),
  mError(PR_FALSE)
{
}

nsSVGDecoder::~nsSVGDecoder()
{
}

/** imgIDecoder methods **/

/* void init (in imgILoad aLoad); */
NS_IMETHODIMP nsSVGDecoder::Init(imgILoad *aLoad)
{
  mImageLoad = aLoad;
  mObserver = do_QueryInterface(aLoad);  // we're holding 2 strong refs to the request.
  return NS_OK;
}

/* void close (); */
NS_IMETHODIMP nsSVGDecoder::Close()
{
  /* best effort: rasterize whatever arrived even if truncated */
  if (!mDecoded)
    DecodeIfComplete(PR_TRUE);
  return NS_OK;
}

/* void flush (); */
NS_IMETHODIMP nsSVGDecoder::Flush()
{
  return NS_OK;
}

static NS_METHOD SVGReadInto(nsIInputStream *in,
                             void *closure,
                             const char *fromRawSegment,
                             PRUint32 toOffset,
                             PRUint32 count,
                             PRUint32 *writeCount)
{
  nsSVGDecoder *decoder = NS_STATIC_CAST(nsSVGDecoder *, closure);
  if (decoder->mError) {
    *writeCount = 0;
    return NS_ERROR_FAILURE;
  }
  if (decoder->mSource.Length() < NS_SVG_MAX_SOURCE)
    decoder->mSource.Append(fromRawSegment, count);
  *writeCount = count;
  return NS_OK;
}

/* unsigned long writeFrom (in nsIInputStream inStr, in unsigned long count); */
NS_IMETHODIMP nsSVGDecoder::WriteFrom(nsIInputStream *inStr, PRUint32 count, PRUint32 *_retval)
{
  NS_ASSERTION(inStr, "Got a null input stream!");

  if (mError) {
    *_retval = 0;
    return NS_ERROR_FAILURE;
  }

  nsresult rv = inStr->ReadSegments(SVGReadInto, this, count, _retval);
  if (NS_FAILED(rv)) return rv;

  /* SVG must be parsed as a whole; try to decode as soon as the document
   * looks complete so the image is available before OnStopRequest */
  if (!mDecoded && svgDocLooksComplete(mSource, &mScanPos))
    DecodeIfComplete(PR_FALSE);

  return NS_OK;
}

/* case-insensitive search for "</svg" in the buffered source */
static PRBool svgDocLooksComplete(const nsCString &src, PRUint32 *aScanPos)
{
  PRUint32 len = src.Length();
  PRUint32 i;
  if (len < 5) return PR_FALSE;
  i = *aScanPos;
  if (i > len - 5) i = len - 5;
  for (; i + 5 <= len; i++) {
    const char *p = src.get() + i;
    if (p[0] == '<' && p[1] == '/') {
      char c2 = p[2];
      char c3 = p[3];
      char c4 = p[4];
      if (c2 >= 'A' && c2 <= 'Z') c2 += 'a' - 'A';
      if (c3 >= 'A' && c3 <= 'Z') c3 += 'a' - 'A';
      if (c4 >= 'A' && c4 <= 'Z') c4 += 'a' - 'A';
      if (c2 == 's' && c3 == 'v' && c4 == 'g') return PR_TRUE;
    }
  }
  *aScanPos = (len > 4) ? (len - 4) : 0;
  return PR_FALSE;
}

nsresult nsSVGDecoder::DecodeIfComplete(PRBool aForce)
{
  PRUint8 *pixels = nsnull;
  PRInt32 width = 0, height = 0;
  gfx_format format;
  PRUint32 bpr;
  nsresult rv;

  if (mDecoded) return NS_OK;
  if (!aForce && !svgDocLooksComplete(mSource, &mScanPos)) return NS_OK;
  if (mSource.IsEmpty()) return NS_ERROR_FAILURE;

  mDecoded = PR_TRUE;

  rv = nsSVGRenderer::Rasterize(mSource.get(), mSource.Length(),
                                &pixels, &width, &height);
  if (NS_FAILED(rv) || !pixels || width <= 0 || height <= 0) {
    if (pixels) nsMemory::Free(pixels);
    mError = PR_TRUE;
    if (mObserver) {
      mObserver->OnStartDecode(nsnull);
      mObserver->OnStopDecode(nsnull, NS_ERROR_FAILURE, nsnull);
    }
    return NS_ERROR_FAILURE;
  }

  if (mObserver)
    mObserver->OnStartDecode(nsnull);

  mImage = do_CreateInstance("@mozilla.org/image/container;1");
  if (!mImage) {
    nsMemory::Free(pixels);
    mError = PR_TRUE;
    if (mObserver) mObserver->OnStopDecode(nsnull, NS_ERROR_OUT_OF_MEMORY, nsnull);
    return NS_ERROR_OUT_OF_MEMORY;
  }

  mImageLoad->SetImage(mImage);

  mImage->Init(width, height, mObserver);

  if (mObserver)
    mObserver->OnStartContainer(nsnull, mImage);

  mFrame = do_CreateInstance("@mozilla.org/gfx/image/frame;2");
  if (!mFrame) {
    nsMemory::Free(pixels);
    mError = PR_TRUE;
    if (mObserver) mObserver->OnStopDecode(nsnull, NS_ERROR_OUT_OF_MEMORY, nsnull);
    return NS_ERROR_OUT_OF_MEMORY;
  }

  /* Use an 8-bit alpha channel format with a separate alpha plane
   * (RGB_A8, or BGR_A8 on little-endian Windows-like platforms), exactly
   * like the PNG decoder.  Packed RGBA/BGRA frames are not understood by
   * the pre-thebes canvas drawImage path in this tree. */
  mImage->GetPreferredAlphaChannelFormat(&format);
#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  format += 1; /* RGB_A8 -> BGR_A8 */
#endif

  rv = mFrame->Init(0, 0, width, height, format, 24);
  if (NS_FAILED(rv)) {
    nsMemory::Free(pixels);
    mError = PR_TRUE;
    if (mObserver) mObserver->OnStopDecode(nsnull, rv, nsnull);
    return rv;
  }

  mImage->AppendFrame(mFrame);

  if (mObserver)
    mObserver->OnStartFrame(nsnull, mFrame);

  mFrame->GetImageBytesPerRow(&bpr);
  {
    PRUint32 abpr = 0;
    PRUint8 *colorRow = nsnull;
    PRUint8 *alphaRow = nsnull;
    PRBool isOneBitAlpha = (format == gfxIFormats::RGB_A1 ||
                            format == gfxIFormats::BGR_A1);

    mFrame->GetAlphaBytesPerRow(&abpr);

    if (height <= 0 ||
        (bpr > 0 && bpr > PR_UINT32_MAX / (PRUint32)height) ||
        (abpr > 0 && abpr > PR_UINT32_MAX / (PRUint32)height)) {
      nsMemory::Free(pixels);
      mError = PR_TRUE;
      if (mObserver) mObserver->OnStopDecode(nsnull, NS_ERROR_OUT_OF_MEMORY, nsnull);
      return NS_ERROR_OUT_OF_MEMORY;
    }

    colorRow = (PRUint8 *)nsMemory::Alloc(bpr);
    alphaRow = (PRUint8 *)nsMemory::Alloc(abpr);
    if (!colorRow || !alphaRow) {
      if (colorRow) nsMemory::Free(colorRow);
      if (alphaRow) nsMemory::Free(alphaRow);
      nsMemory::Free(pixels);
      mError = PR_TRUE;
      if (mObserver) mObserver->OnStopDecode(nsnull, NS_ERROR_OUT_OF_MEMORY, nsnull);
      return NS_ERROR_OUT_OF_MEMORY;
    }

    /* Split packed RGBA into color and alpha planes one row at a time.
     * gfxImageFrame::SetImageData/SetAlphaData flip each row individually on
     * MOZ_PLATFORM_IMAGES_BOTTOM_TO_TOP (Win32), so bulk height*stride calls
     * fail bounds checks and leave frame buffers uninitialized. */
    rv = NS_OK;
    {
      PRInt32 x, y;
      for (y = 0; y < height; y++) {
        const PRUint8 *srcRow = pixels + (size_t)y * (size_t)width * 4;
        memset(colorRow, 0, bpr);
        memset(alphaRow, 0, abpr);
        for (x = 0; x < width; x++) {
          const PRUint8 *src = srcRow + (size_t)x * 4;
          PRUint8 *dst = colorRow + (size_t)x * 3;
#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
          dst[0] = src[2]; /* B */
          dst[1] = src[1]; /* G */
          dst[2] = src[0]; /* R */
#else
          dst[0] = src[0]; /* R */
          dst[1] = src[1]; /* G */
          dst[2] = src[2]; /* B */
#endif
          if (isOneBitAlpha) {
            if (src[3] >= 128) {
              alphaRow[x >> 3] |= (PRUint8)(0x80 >> (x & 7));
            }
          } else {
            alphaRow[x] = src[3];
          }
        }
        rv = mFrame->SetAlphaData(alphaRow, abpr, (PRUint32)y * abpr);
        if (NS_FAILED(rv)) break;
        rv = mFrame->SetImageData(colorRow, bpr, (PRUint32)y * bpr);
        if (NS_FAILED(rv)) break;
      }
    }
    nsMemory::Free(pixels);
    nsMemory::Free(alphaRow);
    nsMemory::Free(colorRow);
    if (NS_FAILED(rv)) {
      mError = PR_TRUE;
      if (mObserver) mObserver->OnStopDecode(nsnull, rv, nsnull);
      return rv;
    }
  }

  if (mObserver) {
    nsIntRect r(0, 0, width, height);
    mObserver->OnDataAvailable(nsnull, mFrame, &r);
    mObserver->OnStopFrame(nsnull, mFrame);
    mObserver->OnStopContainer(nsnull, mImage);
    mObserver->OnStopDecode(nsnull, NS_OK, nsnull);
  }

  // We are never going to change the data of this frame again.
  mFrame->SetMutable(PR_FALSE);

  return NS_OK;
}
