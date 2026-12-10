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

#ifndef _nsWebPDecoder_h
#define _nsWebPDecoder_h

#include "nsCOMPtr.h"
#include "imgIDecoder.h"
#include "imgIContainer.h"
#include "imgIDecoderObserver.h"
#include "gfxIImageFrame.h"

#define NS_WEBPDECODER_CID \
{ /* {7a3f9c21-4e5b-4c8a-9d2e-1f6b8a0c5e73} */ \
  0x7a3f9c21, \
  0x4e5b, \
  0x4c8a, \
  { 0x9d, 0x2e, 0x1f, 0x6b, 0x8a, 0x0c, 0x5e, 0x73 } \
}

/* Decoder for WebP files (image/webp): VP8 lossy, VP8L lossless and
 * ALPH alpha, handled by the self-contained C89 core in rz_webp*.c.
 * The whole stream is accumulated and decoded in one shot once the
 * RIFF container is complete (or when the stream is closed). */
class nsWebPDecoder : public imgIDecoder
{
public:
    NS_DECL_ISUPPORTS
    NS_DECL_IMGIDECODER

    nsWebPDecoder();
    ~nsWebPDecoder();

private:
    /** Callback for ReadSegments to avoid copying the data */
    static NS_METHOD ReadSegCb(nsIInputStream* aIn, void* aClosure,
                               const char* aFromRawSegment, PRUint32 aToOffset,
                               PRUint32 aCount, PRUint32 *aWriteCount);

    /** Appends stream data to mBuffer; decodes once the file is complete */
    NS_METHOD ProcessData(const char* aBuffer, PRUint32 aCount);

    /** Decodes the accumulated buffer and emits the container/frame events */
    nsresult FinishDecode();

    nsCOMPtr<imgIDecoderObserver> mObserver;

    nsCOMPtr<imgIContainer> mImage;
    nsCOMPtr<gfxIImageFrame> mFrame;

    PRUint8* mBuffer;   /* accumulated raw WebP bytes */
    PRUint32 mLength;   /* bytes in mBuffer */
    PRUint32 mCapacity; /* allocated size of mBuffer */
    PRInt32  mExpected; /* total file size from the RIFF header, -1 unknown */
    PRBool   mDecoded;  /* FinishDecode already produced a frame */
    PRBool   mFailed;   /* decode failed (malformed input) */
};

#endif
