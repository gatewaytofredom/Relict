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
 *   Stuart Parmenter <pavlov@netscape.com>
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

#ifndef nsPNGDecoder_h__
#define nsPNGDecoder_h__

#include "imgIDecoder.h"

#include "imgIContainer.h"
#include "imgIDecoderObserver.h"
#include "gfxIImageFrame.h"
#include "imgILoad.h"


#include "nsCOMPtr.h"

#include "png.h"

#define NS_PNGDECODER_CID \
{ /* 36fa00c2-1dd2-11b2-be07-d16eeb4c50ed */         \
     0x36fa00c2,                                     \
     0x1dd2,                                         \
     0x11b2,                                         \
    {0xbe, 0x07, 0xd1, 0x6e, 0xeb, 0x4c, 0x50, 0xed} \
}

class nsPNGDecoder : public imgIDecoder
{
public:
  NS_DECL_ISUPPORTS
  NS_DECL_IMGIDECODER

  nsPNGDecoder();
  virtual ~nsPNGDecoder();

public:
  /* APNG (acTL/fcTL/fdAT) multi-frame support.  The chunks are intercepted
   * by our own incremental chunk parser (FeedData); fdAT payloads are
   * buffered and each frame is decoded with a small in-memory libpng
   * progressive read. */
  void FeedData(const png_byte* p, PRUint32 count);
  void HandleACTL(const png_byte* data, PRUint32 size);
  void HandleFCTL(const png_byte* data, PRUint32 size);
  void HandleFDAT(const png_byte* data, PRUint32 size, PRUint32 chunkOffset);
  void FinishPendingFrame();
  nsresult DecodeFrameData(PRUint32 w, PRUint32 h, PRUint32 x, PRUint32 y);

public:
  nsCOMPtr<imgIContainer> mImage;
  nsCOMPtr<gfxIImageFrame> mFrame;
  nsCOMPtr<imgILoad> mImageLoad;
  nsCOMPtr<imgIDecoderObserver> mObserver; // this is just qi'd from mRequest for speed

  png_structp mPNG;
  png_infop mInfo;
  PRUint8 *colorLine, *alphaLine;
  PRUint8 *interlacebuf;
  PRUint32 ibpr;
  PRPackedBool mError;

  /* APNG state */
  PRPackedBool mAPNGEnabled;
  PRPackedBool mIsAPNG;
  PRUint32 mAPNGNumFrames;   // frame count from acTL
  PRUint32 mAPNGSeenFrames;  // fcTL chunks seen so far
  PRUint32 mCanvasW, mCanvasH;
  int mIHDRBitDepth, mIHDRColorType;
  /* APNG frames after the first are decoded into the container's single
   * frame (this imgIContainer holds exactly one frame), at the fcTL
   * offset. */
  PRUint32 mPendingW, mPendingH, mPendingX, mPendingY;
  PRPackedBool mPendingOpen;
  PRUint8* mFrameData;       // accumulated fdAT payload of pending frame
  PRUint32 mFrameDataLen;
  PRUint32 mFrameDataSize;

  /* incremental chunk parser state (APNG chunk interception) */
  PRPackedBool mSigDone;
  PRUint8 mSigBuf[8];
  PRUint32 mSigLen;
  PRPackedBool mChunkActive;
  PRPackedBool mChunkIntercept;
  PRUint8 mChunkHdr[8];
  PRUint32 mChunkHdrLen;
  PRUint32 mChunkLen;        // data length of the active chunk
  PRUint32 mChunkRemaining;  // data + CRC bytes left in the active chunk
  PRUint32 mChunkDataSeen;   // data bytes consumed in the active chunk
  png_byte mChunkType[4];
  PRUint8 mChunkDataBuf[32]; // staging buffer for acTL/fcTL
  PRUint32 mChunkDataLen;
};

#endif // nsPNGDecoder_h__
