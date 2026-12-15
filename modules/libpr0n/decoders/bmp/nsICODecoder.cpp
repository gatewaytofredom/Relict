/* vim:set tw=80 expandtab softtabstop=4 ts=4 sw=4: */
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
 * The Original Code is the Mozilla ICO Decoder.
 *
 * The Initial Developer of the Original Code is
 * Netscape.
 * Portions created by the Initial Developer are Copyright (C) 2001
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   David Hyatt <hyatt@netscape.com> (Original Author)
 *   Christian Biesinger <cbiesinger@web.de>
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

/* This is a Cross-Platform ICO Decoder, which should work everywhere, including
 * Big-Endian machines like the PowerPC. */

#include <stdlib.h>

#include "nsICODecoder.h"

#include "nsIInputStream.h"
#include "nsIComponentManager.h"
#include "imgIContainerObserver.h"

#include "imgILoad.h"

#include "nsIProperties.h"
#include "nsISupportsPrimitives.h"

#include "nsAutoPtr.h"
#include "nsServiceManagerUtils.h"
#include "nsIPrefBranch.h"

#include "png.h"

NS_IMPL_ISUPPORTS1(nsICODecoder, imgIDecoder)

/* PNG-in-ICO payloads are capped so a hostile directory entry cannot make
 * us buffer unbounded data (256x256 favicons are tiny). */
#define RZ_ICO_MAX_PNG_BYTES (32u * 1024u * 1024u)

static void PNGAPI rz_png_error_cb(png_structp png_ptr, png_const_charp msg)
{
  (void)msg;
  longjmp(png_ptr->jmpbuf, 1);
}

static void PNGAPI rz_png_warn_cb(png_structp png_ptr, png_const_charp msg)
{
  (void)png_ptr;
  (void)msg;
}

#define ICONCOUNTOFFSET 4
#define DIRENTRYOFFSET 6
#define BITMAPINFOSIZE 40
#define PREFICONSIZE 16

// ----------------------------------------
// Actual Data Processing
// ----------------------------------------

nsresult nsICODecoder::SetImageData()
{
  PRUint32 bpr;
  mFrame->GetImageBytesPerRow(&bpr);
 
  // Since the ICO is decoded into an exact sized array, the frame may use
  // more bytes per row of pixels than the decoding array.
#if defined(XP_MAC) || defined(XP_MACOSX)
  PRUint32 decodedLineLen = mDirEntry.mWidth * 4;
#else
  PRUint32 decodedLineLen = mDirEntry.mWidth * 3;
#endif

  PRUint8* decodeBufferPos = mDecodedBuffer;
  PRUint32 frameOffset = 0;

  for (PRUint32 i = 0;
       i < mDirEntry.mHeight;
       ++i, frameOffset += bpr, decodeBufferPos += decodedLineLen) {
    mFrame->SetImageData(decodeBufferPos, decodedLineLen, frameOffset);
  }

  nsIntRect r(0, 0, 0, 0);
  mFrame->GetWidth(&r.width);
  mFrame->GetHeight(&r.height);
  mObserver->OnDataAvailable(nsnull, mFrame, &r);

  return NS_OK;
}

nsresult nsICODecoder::SetAlphaData()
{
  // Alpha data was already set if bpp == 32
  if (mHaveAlphaData)
    return NS_OK;

  PRUint32 bpr;
  mFrame->GetAlphaBytesPerRow(&bpr);
  // In case the decoder and frame have different sized alpha buffers, we
  // take the smaller of the two row length values as the row length to copy.
  PRUint32 rowCopyLen = PR_MIN(bpr, mDirEntry.mWidth);
  PRUint8* alphaRow = (PRUint8*)malloc(rowCopyLen);
  if (!alphaRow)
    return NS_ERROR_OUT_OF_MEMORY;

  PRUint32 decoderRowSize = CalcAlphaRowSize();
  PRUint8* alphaBufferPos = mAlphaBuffer;
  PRUint32 frameOffset = 0;

  for (PRUint32 i = 0; i < mDirEntry.mHeight; i++) {
    PRInt8 byte = 0;
    PRUint32 k = 0;
    for (PRUint32 j = 0; j < rowCopyLen; ++j) {
      if ((j % 8) == 0)
        byte = alphaBufferPos[k++];
      alphaRow[j] = byte >> 7;
      byte <<= 1;
    }
    mFrame->SetAlphaData(alphaRow, rowCopyLen, frameOffset);
    frameOffset += bpr;
    alphaBufferPos += decoderRowSize;
  }
  free(alphaRow);
  return NS_OK;
}

PRUint32 nsICODecoder::CalcAlphaRowSize()
{
  PRUint32 rowSize = (mDirEntry.mWidth + 7) / 8; // +7 to round up
  if (rowSize % 4)
    rowSize += (4 - (rowSize % 4)); // Pad to DWORD Boundary
  return rowSize;
}

nsICODecoder::nsICODecoder()
{
  mPos = mNumColors = mRowBytes = mImageOffset = mCurrIcon = mNumIcons = 0;
  mCurLine = 1; // Otherwise decoder will never start
  mStatus = NS_OK;
  mColors = nsnull;
  mRow = nsnull;
  mHaveAlphaData = 0;
  mDecodingAndMask = PR_FALSE;
  mDecodedBuffer = nsnull;
  mAlphaBuffer = nsnull;
  mPNGBuffer = nsnull;
  mPNGBufferLen = mPNGBufferSize = 0;
  mPNGPhase = 0;
  mPNGEnabled = PR_TRUE;
  memset(mDirEntryArray, 0, sizeof(mDirEntryArray));
  memset(mBIHraw, 0, sizeof(mBIHraw));
}

nsICODecoder::~nsICODecoder()
{
}

NS_IMETHODIMP nsICODecoder::Init(imgILoad *aLoad)
{ 
  mObserver = do_QueryInterface(aLoad);
    
  mImage = do_CreateInstance("@mozilla.org/image/container;1");
  if (!mImage)
    return NS_ERROR_OUT_OF_MEMORY;

  mFrame = do_CreateInstance("@mozilla.org/gfx/image/frame;2");
  if (!mFrame)
    return NS_ERROR_OUT_OF_MEMORY;

  /* Feature switch for PNG-encoded ICO entries (default on). */
  PRBool pngEnabled = PR_TRUE;
  nsCOMPtr<nsIPrefBranch> prefs = do_GetService("@mozilla.org/preferences-service;1");
  if (prefs)
    prefs->GetBoolPref("image.ico.png.enabled", &pngEnabled);
  mPNGEnabled = (PRPackedBool)(pngEnabled ? 1 : 0);

  return aLoad->SetImage(mImage);
}

NS_IMETHODIMP nsICODecoder::Close()
{
  mObserver->OnStopContainer(nsnull, mImage);
  mObserver->OnStopDecode(nsnull, NS_OK, nsnull);
  mObserver = nsnull;

  mImage = nsnull;
  mFrame = nsnull;
 
  mPos = 0;

  delete[] mColors;
  mColors = nsnull;

  mCurLine = 0;
  mRowBytes = 0;
  mImageOffset = 0;
  mCurrIcon = 0;
  mNumIcons = 0;

  free(mRow);
  mRow = nsnull;

  mDecodingAndMask = PR_FALSE;
  free(mDecodedBuffer);
  free(mAlphaBuffer);
  free(mPNGBuffer);
  mPNGBuffer = nsnull;
  mPNGBufferLen = mPNGBufferSize = 0;
  mPNGPhase = 0;

  return NS_OK;
}

NS_IMETHODIMP nsICODecoder::Flush()
{
  // Set Data here because some ICOs don't have a complete AND Mask
  // see bug 115357
  if (mDecodingAndMask) {
    SetAlphaData();
    SetImageData();
    mObserver->OnStopFrame(nsnull, mFrame);
  }
  return NS_OK;
}


NS_METHOD nsICODecoder::ReadSegCb(nsIInputStream* aIn, void* aClosure,
                             const char* aFromRawSegment, PRUint32 aToOffset,
                             PRUint32 aCount, PRUint32 *aWriteCount) {
  nsICODecoder *decoder = NS_REINTERPRET_CAST(nsICODecoder*, aClosure);
  *aWriteCount = aCount;
  decoder->mStatus = decoder->ProcessData(aFromRawSegment, aCount);
  return decoder->mStatus;
}

NS_IMETHODIMP nsICODecoder::WriteFrom(nsIInputStream *aInStr, PRUint32 aCount, PRUint32 *aRetval)
{
  nsresult rv = aInStr->ReadSegments(ReadSegCb, this, aCount, aRetval);
  NS_ENSURE_SUCCESS(rv, rv);
  return mStatus;
}

nsresult nsICODecoder::ProcessData(const char* aBuffer, PRUint32 aCount) {
  if (!aCount) // aCount=0 means EOF
    return NS_OK;

  while (aCount && (mPos < ICONCOUNTOFFSET)) { // Skip to the # of icons.
    if (mPos == 2) { // if the third byte is 1: This is an icon, 2: a cursor
      if ((*aBuffer != 1) && (*aBuffer != 2)) {
        return NS_ERROR_FAILURE;
      }
      mIsCursor = (*aBuffer == 2);
    }
    mPos++; aBuffer++; aCount--;
  }

  if (mPos == ICONCOUNTOFFSET && aCount >= 2) {
    mNumIcons = LITTLE_TO_NATIVE16(((PRUint16*)aBuffer)[0]);
    aBuffer += 2;
    mPos += 2;
    aCount -= 2;
  }

  if (mNumIcons == 0)
    return NS_OK; // Nothing to do.

  PRUint16 colorDepth = 0;
  while (mCurrIcon < mNumIcons) {
    if (mPos >= DIRENTRYOFFSET + (mCurrIcon*sizeof(mDirEntryArray)) && 
        mPos < DIRENTRYOFFSET + ((mCurrIcon+1)*sizeof(mDirEntryArray))) {
      PRUint32 entryOffset = mPos - DIRENTRYOFFSET - mCurrIcon*sizeof(mDirEntryArray);
      PRUint32 toCopy = sizeof(mDirEntryArray) - entryOffset;
      if (toCopy > aCount)
        toCopy = aCount;
      memcpy(mDirEntryArray + entryOffset, aBuffer, toCopy);
      mPos += toCopy;
      aCount -= toCopy;
      aBuffer += toCopy;
    }
    if (aCount == 0)
      return NS_OK; // Need more data

    IconDirEntry e;
    if (mPos == 22+mCurrIcon*sizeof(mDirEntryArray)) {
      mCurrIcon++;
      ProcessDirEntry(e);
      if ((e.mWidth == PREFICONSIZE && e.mHeight == PREFICONSIZE && e.mBitCount >= colorDepth)
           || (mCurrIcon == mNumIcons && mImageOffset == 0)) {
        mImageOffset = e.mImageOffset;

        // ensure mImageOffset is >= the size of the direntry headers (bug #245631)
        // and cannot wrap 32-bit arithmetic in BITMAPINFOSIZE + color table checks
        PRUint32 minImageOffset = DIRENTRYOFFSET + mNumIcons*sizeof(mDirEntryArray);
        if (mImageOffset < minImageOffset ||
            mImageOffset > PR_UINT32_MAX - BITMAPINFOSIZE - 256 * 4 - 1)
          return NS_ERROR_FAILURE;

        colorDepth = e.mBitCount;
        memcpy(&mDirEntry, &e, sizeof(IconDirEntry));
      }
    }
  }

  while (aCount && mPos < mImageOffset) { // Skip to our offset
    mPos++; aBuffer++; aCount--;
  }

  // PNG-in-ICO: sniff the first 8 bytes at the image offset for the PNG
  // signature before treating the payload as a BMP.  mPNGPhase:
  // 0 = undecided, 1 = sniffing, 2 = accumulating PNG, 3 = PNG decoded,
  // 4 = confirmed BMP.
  if (mPNGPhase == 0 && mPNGEnabled && mPos >= mImageOffset)
    mPNGPhase = 1;

  if (mPNGPhase == 1 && aCount > 0) {
    while (aCount > 0 && mPNGBufferLen < 8) {
      if (mPNGBufferSize < 8) {
        PRUint8* newBuf = (PRUint8*)realloc(mPNGBuffer, 8);
        if (!newBuf)
          return NS_ERROR_OUT_OF_MEMORY;
        mPNGBuffer = newBuf;
        mPNGBufferSize = 8;
      }
      mPNGBuffer[mPNGBufferLen++] = (PRUint8)*aBuffer;
      aBuffer++; aCount--; mPos++;
    }
    if (mPNGBufferLen == 8) {
      static const PRUint8 pngSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
      if (memcmp(mPNGBuffer, pngSig, 8) == 0) {
        if (mDirEntry.mBytesInRes < 8 ||
            mDirEntry.mBytesInRes > RZ_ICO_MAX_PNG_BYTES)
          return NS_ERROR_FAILURE;
        mPNGPhase = 2;
      } else {
        // Not a PNG: hand the sniffed bytes to the BMP info header path.
        memcpy(mBIHraw, mPNGBuffer, 8);
        mPNGBufferLen = 0;
        mPNGPhase = 4;
      }
    } else {
      return NS_OK; // need more data to finish the signature
    }
  }

  if (mPNGPhase == 2) {
    // Accumulate the PNG payload until the directory entry size is reached.
    PRUint32 expected = mDirEntry.mBytesInRes;
    if (mPNGBufferLen >= expected) {
      return NS_OK;
    }
    PRUint32 remaining = expected - mPNGBufferLen;
    PRUint32 toCopy = (aCount < remaining) ? aCount : remaining;
    if (toCopy) {
      if (toCopy > PR_UINT32_MAX - mPNGBufferLen) {
        return NS_ERROR_FAILURE;
      }
      if (mPNGBufferLen + toCopy > mPNGBufferSize) {
        PRUint32 newSize = mPNGBufferSize ? mPNGBufferSize : 4096;
        while (newSize < mPNGBufferLen + toCopy) {
          if (newSize > PR_UINT32_MAX / 2)
            return NS_ERROR_FAILURE;
          newSize *= 2;
        }
        PRUint8* newBuf = (PRUint8*)realloc(mPNGBuffer, newSize);
        if (!newBuf)
          return NS_ERROR_OUT_OF_MEMORY;
        mPNGBuffer = newBuf;
        mPNGBufferSize = newSize;
      }
      if (!mPNGBuffer || toCopy > mPNGBufferSize - mPNGBufferLen) {
        return NS_ERROR_FAILURE;
      }
      memcpy(mPNGBuffer + mPNGBufferLen, aBuffer, toCopy);
      mPNGBufferLen += toCopy;
      aBuffer += toCopy;
      aCount -= toCopy;
      mPos += toCopy;
    }
    if (mPNGBufferLen == expected) {
      nsresult pngRv = DecodePNGPayload();
      mPNGPhase = 3;
      return pngRv;
    }
    return NS_OK;
  }

  if (mPNGPhase == 3)
    return NS_OK; // PNG payload fully handled; ignore any trailing bytes

  if (mCurrIcon == mNumIcons && mPos >= mImageOffset && mPos < mImageOffset + BITMAPINFOSIZE) {
    // We've found the icon.
    PRUint32 toCopy = sizeof(mBIHraw) - (mPos - mImageOffset);
    if (toCopy > aCount)
      toCopy = aCount;

    memcpy(mBIHraw + (mPos - mImageOffset), aBuffer, toCopy);
    mPos += toCopy;
    aCount -= toCopy;
    aBuffer += toCopy;
  }

  if (mPos == mImageOffset + BITMAPINFOSIZE) {
    ProcessInfoHeader();
    if (mBIH.bpp <= 8) {
      switch (mBIH.bpp) {
        case 1:
          mNumColors = 2;
          break;
        case 4:
          mNumColors = 16;
          break;
        case 8:
          mNumColors = 256;
          break;
        default:
          return NS_ERROR_FAILURE;
      }

      mColors = new colorTable[mNumColors];
      if (!mColors)
        return NS_ERROR_OUT_OF_MEMORY;
    }

    nsresult rv = mImage->Init(mDirEntry.mWidth, mDirEntry.mHeight, mObserver);
    NS_ENSURE_SUCCESS(rv, rv);

    if (mIsCursor) {
      nsCOMPtr<nsIProperties> props(do_QueryInterface(mImage));
      if (props) {
        nsCOMPtr<nsISupportsPRUint32> intwrapx = do_CreateInstance("@mozilla.org/supports-PRUint32;1");
        nsCOMPtr<nsISupportsPRUint32> intwrapy = do_CreateInstance("@mozilla.org/supports-PRUint32;1");

        if (intwrapx && intwrapy) {
          intwrapx->SetData(mDirEntry.mXHotspot);
          intwrapy->SetData(mDirEntry.mYHotspot);

          props->Set("hotspotX", intwrapx);
          props->Set("hotspotY", intwrapy);
        }
      }
    }

    rv = mObserver->OnStartContainer(nsnull, mImage);
    NS_ENSURE_SUCCESS(rv, rv);

    mCurLine = mDirEntry.mHeight;
    mRow = (PRUint8*)malloc((mDirEntry.mWidth * mBIH.bpp)/8 + 4);
    // +4 because the line is padded to a 4 bit boundary, but I don't want
    // to make exact calculations here, that's unnecessary.
    // Also, it compensates rounding error.
    if (!mRow)
      return NS_ERROR_OUT_OF_MEMORY;
    
    rv = mFrame->Init(0, 0, mDirEntry.mWidth, mDirEntry.mHeight, GFXFORMATALPHA8, 24);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = mImage->AppendFrame(mFrame);
    NS_ENSURE_SUCCESS(rv, rv);
    mObserver->OnStartFrame(nsnull, mFrame);
    NS_ENSURE_SUCCESS(rv, rv);
  }

  if (mColors && (mPos >= mImageOffset + BITMAPINFOSIZE) && 
                 (mPos < (mImageOffset + BITMAPINFOSIZE + mNumColors * 4))) {
    // We will receive (mNumColors * 4) bytes of color data
    PRUint32 colorBytes = mPos - (mImageOffset + 40); // Number of bytes already received
    PRUint8 colorNum = colorBytes / 4; // Color which is currently received
    PRUint8 at = colorBytes % 4;
    while (aCount && (mPos < (mImageOffset + BITMAPINFOSIZE + mNumColors * 4))) {
      switch (at) {
        case 0:
          mColors[colorNum].blue = *aBuffer;
          break;
        case 1:
          mColors[colorNum].green = *aBuffer;
          break;
        case 2:
          mColors[colorNum].red = *aBuffer;
          break;
        case 3:
          colorNum++; // This is a padding byte
          break;
      }
      mPos++; aBuffer++; aCount--;
      at = (at + 1) % 4;
    }
  }

  if (!mDecodingAndMask && (mPos >= (mImageOffset + BITMAPINFOSIZE + mNumColors*4))) {
    if (mPos == (mImageOffset + BITMAPINFOSIZE + mNumColors*4)) {
      // Increment mPos to avoid reprocessing the info header.
      mPos++;
#if defined(XP_MAC) || defined(XP_MACOSX)
      mDecodedBuffer = (PRUint8*)malloc(mDirEntry.mHeight*mDirEntry.mWidth*4);
#else
      mDecodedBuffer = (PRUint8*)malloc(mDirEntry.mHeight*mDirEntry.mWidth*3);
#endif
      if (!mDecodedBuffer)
        return NS_ERROR_OUT_OF_MEMORY;
    }
    PRUint32 alphaRowSize;
    mFrame->GetAlphaBytesPerRow(&alphaRowSize);
    nsAutoArrayPtr<PRUint8> alphaRow; // Will only be used if bpp == 32
    if (mBIH.bpp == 32) {
      alphaRow = new PRUint8[alphaRowSize];
      if (!alphaRow)
        return NS_ERROR_OUT_OF_MEMORY;
    }

    // Ensure memory has been allocated before decoding. If we get this far 
    // without allocated memory, the file is most likely invalid.
    NS_ASSERTION(mRow, "mRow is null");
    NS_ASSERTION(mDecodedBuffer, "mDecodedBuffer is null");
    if (!mRow || !mDecodedBuffer)
      return NS_ERROR_FAILURE;

    PRUint32 rowSize = (mBIH.bpp * mDirEntry.mWidth + 7) / 8; // +7 to round up
    if (rowSize % 4)
      rowSize += (4 - (rowSize % 4)); // Pad to DWORD Boundary
    PRUint32 toCopy;
    do {
        toCopy = rowSize - mRowBytes;
        if (toCopy) {
            if (toCopy > aCount)
                toCopy = aCount;
            memcpy(mRow + mRowBytes, aBuffer, toCopy);
            aCount -= toCopy;
            aBuffer += toCopy;
            mRowBytes += toCopy;
        }
        if (rowSize == mRowBytes) {
            mCurLine--;
            PRUint8* decoded = mDecodedBuffer + (mCurLine * mDirEntry.mWidth * GFXBYTESPERPIXEL);
            PRUint8* p = mRow;
            PRUint8* d = decoded;
            PRUint8* alphaPos = alphaRow; // only used if bpp == 32
            PRUint32 lpos = mDirEntry.mWidth;
            switch (mBIH.bpp) {
              case 1:
                while (lpos > 0) {
                  PRInt8 bit;
                  PRUint8 idx;
                  for (bit = 7; bit >= 0 && lpos > 0; bit--) {
                      idx = (*p >> bit) & 1;
                      SetPixel(d, idx, mColors);
                      --lpos;
                  }
                  ++p;
                }
                break;
              case 4:
                while (lpos > 0) {
                  Set4BitPixel(d, *p, lpos, mColors);
                  ++p;
                }
                break;
              case 8:
                while (lpos > 0) {
                  SetPixel(d, *p, mColors);
                  --lpos;
                  ++p;
                }
                break;
              case 16:
                while (lpos > 0) {
                  SetPixel(d,
                          (p[1] & 124) << 1,
                          ((p[1] & 3) << 6) | ((p[0] & 224) >> 2),
                          (p[0] & 31) << 3);

                  --lpos;
                  p+=2;
                }
                break;
              case 32:
              case 24:
                while (lpos > 0) {
                  SetPixel(d, p[2], p[1], p[0]);
                  p += 3;
                  --lpos;
                  if (mBIH.bpp == 32)
                    mHaveAlphaData |= *alphaPos++ = *p++; // Alpha value
                }
                break;
              default:
                // This is probably the wrong place to check this...
                return NS_ERROR_FAILURE;
            }

            if (mCurLine == 0)
              mDecodingAndMask = PR_TRUE;
              
            mRowBytes = 0;

            // If 32 bit image, gotta set the alpha data here
            if (mBIH.bpp == 32)
              mFrame->SetAlphaData(alphaRow, alphaRowSize, mCurLine * alphaRowSize);
        }
    } while (!mDecodingAndMask && aCount > 0);

  }

  if (mDecodingAndMask && !mHaveAlphaData) {
    PRUint32 rowSize = CalcAlphaRowSize();

    if (mPos == (1 + mImageOffset + BITMAPINFOSIZE + mNumColors*4)) {
      mPos++;
      mRowBytes = 0;
      mCurLine = mDirEntry.mHeight;
      free(mRow);
      mRow = (PRUint8*)malloc(rowSize);
      if (!mRow)
        return NS_ERROR_OUT_OF_MEMORY;
      mAlphaBuffer = (PRUint8*)malloc(mDirEntry.mHeight*rowSize);
      if (!mAlphaBuffer)
        return NS_ERROR_OUT_OF_MEMORY;
      memset(mAlphaBuffer, 0xff, mDirEntry.mHeight*rowSize);
    }

    // Ensure memory has been allocated before decoding.
    NS_ASSERTION(mRow, "mRow is null");
    NS_ASSERTION(mAlphaBuffer, "mAlphaBuffer is null");
    if (!mRow || !mAlphaBuffer)
      return NS_ERROR_FAILURE;

    PRUint32 toCopy;
    do {
        if (mCurLine == 0) {
          return NS_OK;
        }

        toCopy = rowSize - mRowBytes;
        if (toCopy) {
            if (toCopy > aCount)
                toCopy = aCount;
            memcpy(mRow + mRowBytes, aBuffer, toCopy);
            aCount -= toCopy;
            aBuffer += toCopy;
            mRowBytes += toCopy;
        }
        if ((rowSize - mRowBytes) == 0) {
            mCurLine--;
            PRUint8* decoded = mAlphaBuffer+(mCurLine*rowSize);
            PRUint8* p = mRow;
            PRUint32 lpos = 0;
            while (lpos < rowSize) {
              PRUint8 idx = *p;
              idx ^= 255;  // We complement the value, since our method of storing transparency is opposite
                           // what Win32 uses in its masks.
              decoded[lpos] = idx;
              lpos++;
              p++;
            }
            
            mRowBytes = 0;
        }
    } while (aCount > 0);
  }

  return NS_OK;
}

void
nsICODecoder::ProcessDirEntry(IconDirEntry& aTarget)
{
  memset(&aTarget, 0, sizeof(aTarget));
  memcpy(&aTarget.mWidth, mDirEntryArray, sizeof(aTarget.mWidth));
  memcpy(&aTarget.mHeight, mDirEntryArray+1, sizeof(aTarget.mHeight));
  memcpy(&aTarget.mColorCount, mDirEntryArray+2, sizeof(aTarget.mColorCount));
  memcpy(&aTarget.mReserved, mDirEntryArray+3, sizeof(aTarget.mReserved));
  
  memcpy(&aTarget.mPlanes, mDirEntryArray+4, sizeof(aTarget.mPlanes));
  aTarget.mPlanes = LITTLE_TO_NATIVE16(aTarget.mPlanes);

  memcpy(&aTarget.mBitCount, mDirEntryArray+6, sizeof(aTarget.mBitCount));
  aTarget.mBitCount = LITTLE_TO_NATIVE16(aTarget.mBitCount);

  memcpy(&aTarget.mBytesInRes, mDirEntryArray+8, sizeof(aTarget.mBytesInRes));
  aTarget.mBytesInRes = LITTLE_TO_NATIVE32(aTarget.mBytesInRes);

  memcpy(&aTarget.mImageOffset, mDirEntryArray+12, sizeof(aTarget.mImageOffset));
  aTarget.mImageOffset = LITTLE_TO_NATIVE32(aTarget.mImageOffset);
}

void nsICODecoder::ProcessInfoHeader() {
  memset(&mBIH, 0, sizeof(mBIH));
  // Ignoring the size; it should always be 40 for icons, anyway

  memcpy(&mBIH.width, mBIHraw + 4, sizeof(mBIH.width));
  memcpy(&mBIH.height, mBIHraw + 8, sizeof(mBIH.height));
  memcpy(&mBIH.planes, mBIHraw + 12, sizeof(mBIH.planes));
  memcpy(&mBIH.bpp, mBIHraw + 14, sizeof(mBIH.bpp));
  memcpy(&mBIH.compression, mBIHraw + 16, sizeof(mBIH.compression));
  memcpy(&mBIH.image_size, mBIHraw + 20, sizeof(mBIH.image_size));
  memcpy(&mBIH.xppm, mBIHraw + 24, sizeof(mBIH.xppm));
  memcpy(&mBIH.yppm, mBIHraw + 28, sizeof(mBIH.yppm));
  memcpy(&mBIH.colors, mBIHraw + 32, sizeof(mBIH.colors));
  memcpy(&mBIH.important_colors, mBIHraw + 36, sizeof(mBIH.important_colors));

  // Convert endianness
  mBIH.width = LITTLE_TO_NATIVE32(mBIH.width);
  mBIH.height = LITTLE_TO_NATIVE32(mBIH.height);
  mBIH.planes = LITTLE_TO_NATIVE16(mBIH.planes);
  mBIH.bpp = LITTLE_TO_NATIVE16(mBIH.bpp);

  mBIH.compression = LITTLE_TO_NATIVE32(mBIH.compression);
  mBIH.image_size = LITTLE_TO_NATIVE32(mBIH.image_size);
  mBIH.xppm = LITTLE_TO_NATIVE32(mBIH.xppm);
  mBIH.yppm = LITTLE_TO_NATIVE32(mBIH.yppm);
  mBIH.colors = LITTLE_TO_NATIVE32(mBIH.colors);
  mBIH.important_colors = LITTLE_TO_NATIVE32(mBIH.important_colors);
}

/* Scratch state for one progressive PNG-in-ICO decode. */
typedef struct {
  nsICODecoder* dec;
  PRUint8* line;
  PRUint8* alpha;
  PRUint32 width, height, bpr, abpr;
  png_uint_32 rowbytes;
  int channels;
} RZICOPNGState;

void PNGAPI
nsICODecoder::png_info_callback(png_structp png_ptr, png_infop info_ptr)
{
  RZICOPNGState* st = (RZICOPNGState*)png_get_progressive_ptr(png_ptr);
  nsICODecoder* dec = st->dec;
  png_uint_32 width, height;
  int bit_depth, color_type, interlace_type, compression_type, filter_type;
  gfx_format format;
  nsresult rv;

  png_get_IHDR(png_ptr, info_ptr, &width, &height, &bit_depth, &color_type,
               &interlace_type, &compression_type, &filter_type);

  /* ICO entries are at most 256x256; enforce the cap and overflow-safe
   * size math on everything derived from the header. */
  if (width == 0 || height == 0 || width > 256 || height > 256)
    png_error(png_ptr, "PNG-in-ICO: bad dimensions");
  if (width > PR_UINT32_MAX / 4 || height > PR_UINT32_MAX / (width * 4))
    png_error(png_ptr, "PNG-in-ICO: dimensions overflow");
  if (interlace_type != PNG_INTERLACE_NONE)
    png_error(png_ptr, "PNG-in-ICO: interlaced payload not supported");

  if (color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_expand(png_ptr);
  if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
    png_set_expand(png_ptr);
  if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
    png_set_expand(png_ptr);
  if (bit_depth == 16)
    png_set_strip_16(png_ptr);
  if (color_type == PNG_COLOR_TYPE_GRAY ||
      color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
    png_set_gray_to_rgb(png_ptr);
#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  png_set_bgr(png_ptr);
#endif

  png_read_update_info(png_ptr, info_ptr);
  st->channels = png_get_channels(png_ptr, info_ptr);
  if (st->channels != 3 && st->channels != 4)
    png_error(png_ptr, "PNG-in-ICO: bad channel count");
  st->rowbytes = png_get_rowbytes(png_ptr, info_ptr);
  if (st->rowbytes > PR_UINT32_MAX / height)
    png_error(png_ptr, "PNG-in-ICO: row size overflow");
  st->width = (PRUint32)width;
  st->height = (PRUint32)height;

  rv = dec->mImage->Init((PRInt32)width, (PRInt32)height, dec->mObserver);
  if (NS_FAILED(rv))
    png_error(png_ptr, "PNG-in-ICO: container init failed");
  if (dec->mIsCursor) {
    nsCOMPtr<nsIProperties> props(do_QueryInterface(dec->mImage));
    if (props) {
      nsCOMPtr<nsISupportsPRUint32> intwrapx = do_CreateInstance("@mozilla.org/supports-PRUint32;1");
      nsCOMPtr<nsISupportsPRUint32> intwrapy = do_CreateInstance("@mozilla.org/supports-PRUint32;1");
      if (intwrapx && intwrapy) {
        intwrapx->SetData(dec->mDirEntry.mXHotspot);
        intwrapy->SetData(dec->mDirEntry.mYHotspot);
        props->Set("hotspotX", intwrapx);
        props->Set("hotspotY", intwrapy);
      }
    }
  }
  rv = dec->mObserver->OnStartContainer(nsnull, dec->mImage);
  if (NS_FAILED(rv))
    png_error(png_ptr, "PNG-in-ICO: OnStartContainer failed");

  format = gfxIFormats::RGB;
  if (st->channels == 4)
    dec->mImage->GetPreferredAlphaChannelFormat(&format);
#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  format += 1; // RGB to BGR
#endif

  rv = dec->mFrame->Init(0, 0, (PRInt32)width, (PRInt32)height, format, 24);
  if (NS_FAILED(rv))
    png_error(png_ptr, "PNG-in-ICO: frame init failed");
  rv = dec->mImage->AppendFrame(dec->mFrame);
  if (NS_FAILED(rv))
    png_error(png_ptr, "PNG-in-ICO: AppendFrame failed");
  dec->mObserver->OnStartFrame(nsnull, dec->mFrame);

  dec->mFrame->GetImageBytesPerRow(&st->bpr);
  dec->mFrame->GetAlphaBytesPerRow(&st->abpr);
  if (st->bpr < width * 3 || (st->channels == 4 && st->abpr < width))
    png_error(png_ptr, "PNG-in-ICO: frame row too small");

  st->line = (PRUint8*)malloc(st->bpr);
  if (!st->line)
    png_error(png_ptr, "PNG-in-ICO: out of memory");
  if (st->channels == 4) {
    st->alpha = (PRUint8*)malloc(st->abpr);
    if (!st->alpha)
      png_error(png_ptr, "PNG-in-ICO: out of memory");
  }
}

void PNGAPI
nsICODecoder::png_row_callback(png_structp png_ptr, png_bytep new_row,
                               png_uint_32 row_num, int pass)
{
  RZICOPNGState* st = (RZICOPNGState*)png_get_progressive_ptr(png_ptr);
  (void)pass;
  if (!new_row || row_num >= st->height)
    return;

  if (st->channels == 3) {
    if (st->bpr > st->rowbytes)
      memset(st->line, 0, st->bpr);
    memcpy(st->line, new_row, st->rowbytes);
    st->dec->mFrame->SetImageData(st->line, st->bpr, (PRUint32)row_num * st->bpr);
  } else {
    PRUint32 x;
    PRUint8* cptr = st->line;
    PRUint8* aptr = st->alpha;
    const png_byte* p = new_row;
    memset(st->alpha, 0, st->abpr);
    for (x = 0; x < st->width; x++) {
      *cptr++ = *p++;
      *cptr++ = *p++;
      *cptr++ = *p++;
      *aptr++ = *p++;
    }
    st->dec->mFrame->SetAlphaData(st->alpha, st->abpr, (PRUint32)row_num * st->abpr);
    st->dec->mFrame->SetImageData(st->line, st->bpr, (PRUint32)row_num * st->bpr);
  }
}

/* Decode a buffered PNG payload (PNG-encoded ICO entry) into mFrame using
 * the in-tree libpng progressive reader.  All allocations are
 * overflow-checked and freed on every exit path so malformed payloads
 * cannot leak. */
nsresult nsICODecoder::DecodePNGPayload()
{
  png_structp png_ptr;
  png_infop info_ptr;
  RZICOPNGState st;

  png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL,
                                   rz_png_error_cb, rz_png_warn_cb);
  if (!png_ptr)
    return NS_ERROR_OUT_OF_MEMORY;
  info_ptr = png_create_info_struct(png_ptr);
  if (!info_ptr) {
    png_destroy_read_struct(&png_ptr, NULL, NULL);
    return NS_ERROR_OUT_OF_MEMORY;
  }

  st.dec = this;
  st.line = nsnull;
  st.alpha = nsnull;
  st.width = st.height = st.bpr = st.abpr = 0;
  st.rowbytes = 0;
  st.channels = 0;

  png_set_progressive_read_fn(png_ptr, &st,
                              png_info_callback, png_row_callback, NULL);

  if (setjmp(png_ptr->jmpbuf)) {
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    free(st.line);
    free(st.alpha);
    return NS_ERROR_FAILURE;
  }

  png_process_data(png_ptr, info_ptr, mPNGBuffer, mPNGBufferLen);

  nsIntRect r(0, 0, (PRInt32)st.width, (PRInt32)st.height);
  mObserver->OnDataAvailable(nsnull, mFrame, &r);
  mObserver->OnStopFrame(nsnull, mFrame);

  png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
  free(st.line);
  free(st.alpha);
  return NS_OK;
}

