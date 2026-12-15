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
 * The Original Code is the RetroZilla WebP decoder.
 *
 * The Initial Developer of the Original Code is
 * the RetroZilla project.
 * Portions created by the Initial Developer are Copyright (C) 2026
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

#include <stdlib.h>
#include <string.h>

#include "nsWebPDecoder.h"
#include "rz_webp.h"

#include "nsIInputStream.h"
#include "nsIComponentManager.h"
#include "nsServiceManagerUtils.h"
#include "imgIContainerObserver.h"
#include "imgILoad.h"
#include "nsIPrefService.h"
#include "nsIPrefBranch.h"

#include "prlog.h"

#ifdef PR_LOGGING
PRLogModuleInfo *gWebPLog = PR_NewLogModule("WebPDecoder");
#endif

/* Refuse to buffer more than this much raw input, independent of the
 * dimension caps in the C core, so a bogus RIFF size cannot OOM us. */
#define NS_WEBP_MAX_INPUT (96u * 1024u * 1024u)

NS_IMPL_ISUPPORTS1(nsWebPDecoder, imgIDecoder)

nsWebPDecoder::nsWebPDecoder()
{
    mBuffer = nsnull;
    mLength = 0;
    mCapacity = 0;
    mExpected = -1;
    mDecoded = PR_FALSE;
    mFailed = PR_FALSE;
}

nsWebPDecoder::~nsWebPDecoder()
{
    if (mBuffer)
        free(mBuffer);
}

NS_IMETHODIMP nsWebPDecoder::Init(imgILoad *aLoad)
{
    PR_LOG(gWebPLog, PR_LOG_DEBUG, ("nsWebPDecoder::Init(%p)\n", aLoad));

    nsresult rv;
    mObserver = do_QueryInterface(aLoad);

    mImage = do_CreateInstance("@mozilla.org/image/container;1", &rv);
    if (NS_FAILED(rv))
        return rv;

    mFrame = do_CreateInstance("@mozilla.org/gfx/image/frame;2", &rv);
    if (NS_FAILED(rv))
        return rv;

    return aLoad->SetImage(mImage);
}

NS_IMETHODIMP nsWebPDecoder::Close()
{
    PR_LOG(gWebPLog, PR_LOG_DEBUG, ("nsWebPDecoder::Close()\n"));

    /* If the stream ended before the RIFF container was complete (or the
     * size header lied), try to decode what we have; truncated data fails
     * cleanly inside the C core. */
    if (!mDecoded && !mFailed)
        FinishDecode();

    if (mObserver) {
        mObserver->OnStopContainer(nsnull, mImage);
        mObserver->OnStopDecode(nsnull, mFailed ? NS_ERROR_FAILURE : NS_OK, nsnull);
        mObserver = nsnull;
    }
    mImage = nsnull;
    mFrame = nsnull;
    return NS_OK;
}

NS_IMETHODIMP nsWebPDecoder::Flush()
{
    if (mFrame)
        mFrame->SetMutable(PR_FALSE);
    return NS_OK;
}

NS_METHOD nsWebPDecoder::ReadSegCb(nsIInputStream* aIn, void* aClosure,
                                   const char* aFromRawSegment, PRUint32 aToOffset,
                                   PRUint32 aCount, PRUint32 *aWriteCount)
{
    nsWebPDecoder *decoder = NS_REINTERPRET_CAST(nsWebPDecoder*, aClosure);
    *aWriteCount = aCount;
    return decoder->ProcessData(aFromRawSegment, aCount);
}

NS_IMETHODIMP nsWebPDecoder::WriteFrom(nsIInputStream *aInStr, PRUint32 aCount, PRUint32 *aRetval)
{
    PR_LOG(gWebPLog, PR_LOG_DEBUG, ("nsWebPDecoder::WriteFrom(%p, %lu, %p)\n", aInStr, aCount, aRetval));
    return aInStr->ReadSegments(ReadSegCb, this, aCount, aRetval);
}

NS_METHOD nsWebPDecoder::ProcessData(const char* aBuffer, PRUint32 aCount)
{
    if (mFailed)
        return NS_ERROR_FAILURE;
    if (mDecoded)
        return NS_OK;

    /* The image.webp.enabled pref (default true) gates WebP support; when
     * disabled we fail the stream so the load errors out cleanly. This also
     * gives tests a negative control for the decoder registration. */
    if (mLength == 0) {
        nsresult rv;
        nsCOMPtr<nsIPrefBranch> prefs(do_GetService("@mozilla.org/preferences-service;1", &rv));
        if (NS_SUCCEEDED(rv)) {
            PRBool enabled = PR_TRUE;
            rv = prefs->GetBoolPref("image.webp.enabled", &enabled);
            if (NS_SUCCEEDED(rv) && !enabled) {
                mFailed = PR_TRUE;
                return NS_ERROR_FAILURE;
            }
        }
    }

    if (mLength + aCount > NS_WEBP_MAX_INPUT) {
        mFailed = PR_TRUE;
        return NS_ERROR_FAILURE;
    }

    if (mLength + aCount > mCapacity) {
        PRUint32 newCap = (mCapacity == 0) ? 8192 : mCapacity;
        PRUint8* newBuf;
        while (newCap < mLength + aCount)
            newCap *= 2;
        newBuf = (PRUint8*)realloc(mBuffer, newCap);
        if (!newBuf) {
            mFailed = PR_TRUE;
            return NS_ERROR_OUT_OF_MEMORY;
        }
        mBuffer = newBuf;
        mCapacity = newCap;
    }
    memcpy(mBuffer + mLength, aBuffer, aCount);
    mLength += aCount;

    /* Once we have the 12-byte RIFF header we know the total file size. */
    if (mExpected < 0 && mLength >= 12 &&
        mBuffer[0] == 'R' && mBuffer[1] == 'I' && mBuffer[2] == 'F' &&
        mBuffer[3] == 'F' && mBuffer[8] == 'W' && mBuffer[9] == 'E' &&
        mBuffer[10] == 'B' && mBuffer[11] == 'P') {
        rz_u32 riffSize = (rz_u32)mBuffer[4] | ((rz_u32)mBuffer[5] << 8) |
                          ((rz_u32)mBuffer[6] << 16) | ((rz_u32)mBuffer[7] << 24);
        mExpected = (PRInt32)(riffSize + 8);
    }

    if (mExpected >= 0 && (PRInt32)mLength >= mExpected)
        return FinishDecode();

    return NS_OK;
}

nsresult nsWebPDecoder::FinishDecode()
{
    int width = 0, height = 0, hasAlpha = 0;
    rz_u32* pixels;
    gfx_format format;
    nsresult rv;
    PRUint32 bpr = 0, abpr = 0;
    PRUint8* color = nsnull;
    PRUint8* alpha = nsnull;
    int x, y;

    if (mDecoded || mFailed)
        return mFailed ? NS_ERROR_FAILURE : NS_OK;

    pixels = RzWebPDecode(mBuffer, mLength, &width, &height, &hasAlpha);
    if (!pixels || width <= 0 || height <= 0) {
        mFailed = PR_TRUE;
        return NS_ERROR_FAILURE;
    }

    /* The C core emits packed 0xAARRGGBB pixels. The old gfx image code
     * wants a 24-bit color plane plus a separate 8-bit alpha plane, with
     * 4-byte aligned rows, so deinterleave into padded buffers. */
#if defined(WORDS_BIGENDIAN) || defined(IS_BIG_ENDIAN)
    format = hasAlpha ? gfxIFormats::RGB_A8 : gfxIFormats::RGB;
#else
    format = hasAlpha ? gfxIFormats::BGR_A8 : gfxIFormats::BGR;
#endif

    rv = mImage->Init(width, height, mObserver);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = mObserver->OnStartContainer(nsnull, mImage);
    NS_ENSURE_SUCCESS(rv, rv);

    rv = mFrame->Init(0, 0, width, height, format, 24);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = mImage->AppendFrame(mFrame);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = mObserver->OnStartFrame(nsnull, mFrame);
    NS_ENSURE_SUCCESS(rv, rv);

    rv = mFrame->GetImageBytesPerRow(&bpr);
    NS_ENSURE_SUCCESS(rv, rv);
    if (hasAlpha) {
        rv = mFrame->GetAlphaBytesPerRow(&abpr);
        NS_ENSURE_SUCCESS(rv, rv);
    }

    if (height <= 0 ||
        (bpr > 0 && bpr > PR_UINT32_MAX / (PRUint32)height) ||
        (hasAlpha && abpr > 0 && abpr > PR_UINT32_MAX / (PRUint32)height)) {
        free(pixels);
        return NS_ERROR_OUT_OF_MEMORY;
    }
    color = (PRUint8*)malloc((size_t)bpr);
    if (!color) { free(pixels); return NS_ERROR_OUT_OF_MEMORY; }
    if (hasAlpha) {
        alpha = (PRUint8*)malloc((size_t)abpr);
        if (!alpha) { free(pixels); free(color); return NS_ERROR_OUT_OF_MEMORY; }
    }

    /* Upload one row at a time: gfxImageFrame::SetImageData/SetAlphaData flip
     * each row individually on MOZ_PLATFORM_IMAGES_BOTTOM_TO_TOP (Win32), so
     * bulk height*stride calls fail bounds checks on Windows. */
    rv = NS_OK;
    for (y = 0; y < height; ++y) {
        const rz_u32* src = pixels + (size_t)y * width;
        memset(color, 0, (size_t)bpr);
        if (alpha)
            memset(alpha, 0, (size_t)abpr);
        for (x = 0; x < width; ++x) {
            rz_u32 px = src[x];
#if defined(WORDS_BIGENDIAN) || defined(IS_BIG_ENDIAN)
            color[x * 3 + 0] = (PRUint8)((px >> 16) & 0xff); /* R */
            color[x * 3 + 1] = (PRUint8)((px >> 8) & 0xff);  /* G */
            color[x * 3 + 2] = (PRUint8)(px & 0xff);         /* B */
#else
            color[x * 3 + 0] = (PRUint8)(px & 0xff);         /* B */
            color[x * 3 + 1] = (PRUint8)((px >> 8) & 0xff);  /* G */
            color[x * 3 + 2] = (PRUint8)((px >> 16) & 0xff); /* R */
#endif
            if (alpha)
                alpha[x] = (PRUint8)((px >> 24) & 0xff);     /* A */
        }
        rv = mFrame->SetImageData(color, bpr, (PRUint32)y * bpr);
        if (NS_FAILED(rv)) break;
        if (alpha) {
            rv = mFrame->SetAlphaData(alpha, abpr, (PRUint32)y * abpr);
            if (NS_FAILED(rv)) break;
        }
    }
    free(pixels);
    free(color);
    if (alpha)
        free(alpha);
    NS_ENSURE_SUCCESS(rv, rv);

    mFrame->SetMutable(PR_FALSE);

    nsIntRect r(0, 0, width, height);
    rv = mObserver->OnDataAvailable(nsnull, mFrame, &r);
    NS_ENSURE_SUCCESS(rv, rv);

    mDecoded = PR_TRUE;
    return NS_OK;
}

