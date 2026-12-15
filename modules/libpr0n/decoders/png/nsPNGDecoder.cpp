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

#include "nsPNGDecoder.h"

#include "nsMemory.h"
#include "nsRect.h"

#include "nsIComponentManager.h"
#include "nsIInputStream.h"

#include "imgIContainerObserver.h"

#include "nsColor.h"
#include "nsServiceManagerUtils.h"
#include "nsIPrefBranch.h"

#include "nspr.h"
#include "png.h"

static void PNGAPI info_callback(png_structp png_ptr, png_infop info_ptr);
static void PNGAPI row_callback(png_structp png_ptr, png_bytep new_row,
                           png_uint_32 row_num, int pass);
static void PNGAPI end_callback(png_structp png_ptr, png_infop info_ptr);
static void PNGAPI error_callback(png_structp png_ptr, png_const_charp error_msg);
static void PNGAPI warning_callback(png_structp png_ptr, png_const_charp warning_msg);

/* Cap on the accumulated fdAT payload of a single APNG frame. */
#define RZ_APNG_MAX_FRAME_DATA (64u * 1024u * 1024u)
/* Cap on any single PNG chunk length we are willing to track. */
#define RZ_APNG_MAX_CHUNK (64u * 1024u * 1024u)
/* acTL/fcTL staging buffer size (they are 8/26 bytes by spec). */
#define RZ_APNG_MAX_SMALL_CHUNK 32u

/* Big-endian readers for APNG chunk fields. */
static PRUint32 rz_png_be32(const png_byte* p)
{
  return ((PRUint32)p[0] << 24) | ((PRUint32)p[1] << 16) |
         ((PRUint32)p[2] << 8) | (PRUint32)p[3];
}

/* Scratch state for decoding one APNG frame (fdAT payload wrapped in a
 * minimal in-memory PNG stream, read through the progressive reader). */
typedef struct {
  nsPNGDecoder* dec;
  PRUint32 width, height, bpr, abpr, offx, offy;
  png_uint_32 rowbytes;
  int channels;
  PRUint8* line;
  PRUint8* alpha;
} RZAPNGFrameState;

static void PNGAPI apng_frame_info_cb(png_structp png_ptr, png_infop info_ptr)
{
  RZAPNGFrameState* st = (RZAPNGFrameState*)png_get_progressive_ptr(png_ptr);
  nsPNGDecoder* dec = st->dec;
  png_uint_32 width, height;
  int bit_depth, color_type, interlace_type, compression_type, filter_type;

  png_get_IHDR(png_ptr, info_ptr, &width, &height, &bit_depth, &color_type,
               &interlace_type, &compression_type, &filter_type);
  if (width != st->width || height != st->height)
    png_error(png_ptr, "APNG frame: bad frame dimensions");
  if (interlace_type != PNG_INTERLACE_NONE)
    png_error(png_ptr, "APNG frame: interlaced frame not supported");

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
    png_error(png_ptr, "APNG frame: bad channel count");
  st->rowbytes = png_get_rowbytes(png_ptr, info_ptr);
  if (st->rowbytes > PR_UINT32_MAX / height)
    png_error(png_ptr, "APNG frame: row size overflow");

  dec->mFrame->GetImageBytesPerRow(&st->bpr);
  dec->mFrame->GetAlphaBytesPerRow(&st->abpr);
  if (st->bpr < width * 3 || (st->channels == 4 && st->abpr < width))
    png_error(png_ptr, "APNG frame: frame row too small");

  st->line = (PRUint8*)nsMemory::Alloc(st->bpr);
  if (!st->line)
    png_error(png_ptr, "APNG frame: out of memory");
  if (st->channels == 4) {
    st->alpha = (PRUint8*)nsMemory::Alloc(st->abpr);
    if (!st->alpha)
      png_error(png_ptr, "APNG frame: out of memory");
  }
}

static void PNGAPI apng_frame_row_cb(png_structp png_ptr, png_bytep new_row,
                                     png_uint_32 row_num, int pass)
{
  RZAPNGFrameState* st = (RZAPNGFrameState*)png_get_progressive_ptr(png_ptr);
  nsPNGDecoder* dec = st->dec;
  gfx_format format;
  PRUint32 pxl, len, off;
  (void)pass;
  if (!new_row || row_num >= st->height)
    return;

  row_num = (png_uint_32)(PRUint32)row_num;
  dec->mFrame->GetFormat(&format);

  /* bytes per pixel in the frame's color plane (4 for packed RGBA/BGRA),
   * and the byte offset/length of this row inside the frame */
  pxl = 3;
  if (format == gfxIFormats::RGBA || format == gfxIFormats::BGRA)
    pxl = 4;
  len = (st->offx == 0) ? st->bpr : st->width * pxl;
  off = (st->offy + (PRUint32)row_num) * st->bpr + st->offx * pxl;

  if (st->channels == 3) {
    if (st->bpr > st->rowbytes)
      memset(st->line, 0, st->bpr);
    memcpy(st->line, new_row, st->rowbytes);
    dec->mFrame->SetImageData(st->line, len, off);
  } else {
    PRUint32 px;
    PRUint8* cptr = st->line;
    PRUint8* aptr = st->alpha;
    const png_byte* src = new_row;
    memset(st->alpha, 0, st->abpr);
    switch (format) {
    case gfxIFormats::RGB_A1:
    case gfxIFormats::BGR_A1:
      for (px = 0; px < st->width; px++) {
        if (src[3]) {
          *cptr++ = src[0];
          *cptr++ = src[1];
          *cptr++ = src[2];
          aptr[px >> 3] |= 1 << (7 - (px & 0x7));
        } else {
          *cptr++ = 0;
          *cptr++ = 0;
          *cptr++ = 0;
        }
        src += 4;
      }
      dec->mFrame->SetAlphaData(st->alpha, (st->offx == 0) ? st->abpr : st->width, (st->offy + (PRUint32)row_num) * st->abpr + st->offx);
      dec->mFrame->SetImageData(st->line, len, off);
      break;
    case gfxIFormats::RGBA:
    case gfxIFormats::BGRA:
      memcpy(st->line, src, st->rowbytes < st->bpr ? st->rowbytes : st->bpr);
      dec->mFrame->SetImageData(st->line, len, off);
      break;
    default:
      /* RGB_A8 / BGR_A8: split color and alpha planes */
      for (px = 0; px < st->width; px++) {
        *cptr++ = *src++;
        *cptr++ = *src++;
        *cptr++ = *src++;
        *aptr++ = *src++;
      }
      dec->mFrame->SetAlphaData(st->alpha, (st->offx == 0) ? st->abpr : st->width, (st->offy + (PRUint32)row_num) * st->abpr + st->offx);
      dec->mFrame->SetImageData(st->line, len, off);
      break;
    }
  }
}

/* Write one PNG chunk (length + type + data + CRC) at out; returns the
 * number of bytes written. */
static PRUint32 rz_png_write_chunk(png_byte* out, const char* type,
                                   const png_byte* data, PRUint32 len)
{
  PRUint32 crc;
  out[0] = (png_byte)(len >> 24);
  out[1] = (png_byte)(len >> 16);
  out[2] = (png_byte)(len >> 8);
  out[3] = (png_byte)len;
  memcpy(out + 4, type, 4);
  if (len)
    memcpy(out + 8, data, len);
  crc = (PRUint32)crc32(0L, Z_NULL, 0);
  crc = (PRUint32)crc32(crc, out + 4, 4 + len);
  out[8 + len] = (png_byte)(crc >> 24);
  out[9 + len] = (png_byte)(crc >> 16);
  out[10 + len] = (png_byte)(crc >> 8);
  out[11 + len] = (png_byte)crc;
  return 12 + len;
}

#ifdef PR_LOGGING
PRLogModuleInfo *gPNGLog = PR_NewLogModule("PNGDecoder");
#endif

NS_IMPL_ISUPPORTS1(nsPNGDecoder, imgIDecoder)

nsPNGDecoder::nsPNGDecoder() :
  mPNG(nsnull), mInfo(nsnull),
  colorLine(nsnull), alphaLine(nsnull),
  interlacebuf(nsnull), ibpr(0),
  mError(PR_FALSE),
  mAPNGEnabled(PR_TRUE), mIsAPNG(PR_FALSE),
  mAPNGNumFrames(0), mAPNGSeenFrames(0),
  mCanvasW(0), mCanvasH(0),
  mIHDRBitDepth(8), mIHDRColorType(PNG_COLOR_TYPE_RGB),
  mPendingW(0), mPendingH(0), mPendingX(0), mPendingY(0),
  mPendingOpen(PR_FALSE),
  mFrameData(nsnull), mFrameDataLen(0), mFrameDataSize(0),
  mSigDone(PR_FALSE), mSigLen(0),
  mChunkActive(PR_FALSE), mChunkIntercept(PR_FALSE),
  mChunkHdrLen(0), mChunkLen(0), mChunkRemaining(0), mChunkDataSeen(0),
  mChunkDataLen(0)
{
  memset(mSigBuf, 0, sizeof(mSigBuf));
  memset(mChunkHdr, 0, sizeof(mChunkHdr));
  memset(mChunkType, 0, sizeof(mChunkType));
  memset(mChunkDataBuf, 0, sizeof(mChunkDataBuf));
}

nsPNGDecoder::~nsPNGDecoder()
{
  if (colorLine)
    nsMemory::Free(colorLine);
  if (alphaLine)
    nsMemory::Free(alphaLine);
  if (interlacebuf)
    nsMemory::Free(interlacebuf);
  if (mFrameData)
    nsMemory::Free(mFrameData);
}


/** imgIDecoder methods **/

/* void init (in imgILoad aLoad); */
NS_IMETHODIMP nsPNGDecoder::Init(imgILoad *aLoad)
{
#if defined(PNG_UNKNOWN_CHUNKS_SUPPORTED)
  static png_byte unused_chunks[]=
       { 98,  75,  71,  68, '\0',   /* bKGD */
         99,  72,  82,  77, '\0',   /* cHRM */
        104,  73,  83,  84, '\0',   /* hIST */
        105,  67,  67,  80, '\0',   /* iCCP */
        105,  84,  88, 116, '\0',   /* iTXt */
        111,  70,  70, 115, '\0',   /* oFFs */
        112,  67,  65,  76, '\0',   /* pCAL */
        115,  67,  65,  76, '\0',   /* sCAL */
        112,  72,  89, 115, '\0',   /* pHYs */
        115,  66,  73,  84, '\0',   /* sBIT */
        115,  80,  76,  84, '\0',   /* sPLT */
        116,  69,  88, 116, '\0',   /* tEXt */
        116,  73,  77,  69, '\0',   /* tIME */
        122,  84,  88, 116, '\0'};  /* zTXt */
#endif

  mImageLoad = aLoad;
  mObserver = do_QueryInterface(aLoad);  // we're holding 2 strong refs to the request.

  /* do png init stuff */

  /* Initialize the container's source image header. */
  /* Always decode to 24 bit pixdepth */

  mPNG = png_create_read_struct(PNG_LIBPNG_VER_STRING, 
                                NULL, error_callback, warning_callback);
  if (!mPNG) {
    return NS_ERROR_OUT_OF_MEMORY;
  }

  mInfo = png_create_info_struct(mPNG);
  if (!mInfo) {
    png_destroy_read_struct(&mPNG, NULL, NULL);
    return NS_ERROR_OUT_OF_MEMORY;
  }

#if defined(PNG_UNKNOWN_CHUNKS_SUPPORTED)
  /* Ignore unused chunks */
  png_set_keep_unknown_chunks(mPNG, 1, unused_chunks,
     (int)sizeof(unused_chunks)/5);   
#endif

  /* use this as libpng "progressive pointer" (retrieve in callbacks) */
  png_set_progressive_read_fn(mPNG, NS_STATIC_CAST(png_voidp, this),
                              info_callback, row_callback, end_callback);

  /* APNG support: acTL/fcTL/fdAT chunks are intercepted by our own chunk
   * parser in FeedData() (the in-tree libpng is built without unknown
   * chunk support).  Feature switch defaults to on. */
  PRBool apngEnabled = PR_TRUE;
  nsCOMPtr<nsIPrefBranch> prefs = do_GetService("@mozilla.org/preferences-service;1");
  if (prefs)
    prefs->GetBoolPref("image.apng.enabled", &apngEnabled);
  mAPNGEnabled = (PRPackedBool)(apngEnabled ? 1 : 0);

  return NS_OK;
}

/* void close (); */
NS_IMETHODIMP nsPNGDecoder::Close()
{
  if (mPNG)
    png_destroy_read_struct(&mPNG, mInfo ? &mInfo : NULL, NULL);

  if (mFrameData) {
    nsMemory::Free(mFrameData);
    mFrameData = nsnull;
  }
  mFrameDataLen = mFrameDataSize = 0;
  mPendingOpen = PR_FALSE;
  mSigDone = PR_FALSE;
  mSigLen = 0;
  mChunkActive = PR_FALSE;
  mChunkIntercept = PR_FALSE;
  mChunkHdrLen = 0;
  mChunkLen = mChunkRemaining = mChunkDataSeen = mChunkDataLen = 0;

  return NS_OK;
}

/* void flush (); */
NS_IMETHODIMP nsPNGDecoder::Flush()
{
    return NS_ERROR_NOT_IMPLEMENTED;
}


static NS_METHOD ReadDataOut(nsIInputStream* in,
                             void* closure,
                             const char* fromRawSegment,
                             PRUint32 toOffset,
                             PRUint32 count,
                             PRUint32 *writeCount)
{
  nsPNGDecoder *decoder = NS_STATIC_CAST(nsPNGDecoder*, closure);

  if (decoder->mError) {
    *writeCount = 0;
    return NS_ERROR_FAILURE;
  }

  // we need to do the setjmp here otherwise bad things will happen
  if (setjmp(decoder->mPNG->jmpbuf)) {
    png_destroy_read_struct(&decoder->mPNG, &decoder->mInfo, NULL);

    decoder->mError = PR_TRUE;
    *writeCount = 0;
    return NS_ERROR_FAILURE;
  }

  decoder->FeedData(NS_REINTERPRET_CAST(const png_byte*,
                                         NS_CONST_CAST(char*, fromRawSegment)),
                    count);

  *writeCount = count;
  return NS_OK;
}


/* unsigned long writeFrom (in nsIInputStream inStr, in unsigned long count); */
NS_IMETHODIMP nsPNGDecoder::WriteFrom(nsIInputStream *inStr, PRUint32 count, PRUint32 *_retval)
{
  NS_ASSERTION(inStr, "Got a null input stream!");

  nsresult rv;

  if (!mError)
    rv = inStr->ReadSegments(ReadDataOut, this, count, _retval);

  if (mError) {
    *_retval = 0;
    rv = NS_ERROR_FAILURE;
  }

  return rv;
}


void
info_callback(png_structp png_ptr, png_infop info_ptr)
{
/*  int number_passes;   NOT USED  */
  png_uint_32 width, height;
  int bit_depth, color_type, interlace_type, compression_type, filter_type;
  int channels;
  double aGamma;

  png_bytep trans=NULL;
  int num_trans =0;

  /* always decode to 24-bit RGB or 32-bit RGBA  */
  png_get_IHDR(png_ptr, info_ptr, &width, &height, &bit_depth, &color_type,
               &interlace_type, &compression_type, &filter_type);

  /* remember the canvas geometry and IHDR fields for APNG frame handling */
  {
    nsPNGDecoder *d = NS_STATIC_CAST(nsPNGDecoder*, png_get_progressive_ptr(png_ptr));
    if (d) {
      d->mCanvasW = width;
      d->mCanvasH = height;
      d->mIHDRBitDepth = bit_depth;
      d->mIHDRColorType = color_type;
    }
  }

  /* limit image dimensions (bug #251381) */
#define MOZ_PNG_MAX_DIMENSION 1000000L
  if (width > MOZ_PNG_MAX_DIMENSION || height > MOZ_PNG_MAX_DIMENSION) {
    nsPNGDecoder *decoder = NS_STATIC_CAST(nsPNGDecoder*,
                                           png_get_progressive_ptr(png_ptr));
    longjmp(decoder->mPNG->jmpbuf, 1);
  }
#undef MOZ_PNG_MAX_DIMENSION

  if (color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_expand(png_ptr);

  if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
    png_set_expand(png_ptr);

  if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) {
    png_get_tRNS(png_ptr, info_ptr, &trans, &num_trans, NULL);
    png_set_expand(png_ptr);
  }

  if (bit_depth == 16)
    png_set_strip_16(png_ptr);

  if (color_type == PNG_COLOR_TYPE_GRAY ||
      color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
      png_set_gray_to_rgb(png_ptr);


#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  // windows likes BGR
  png_set_bgr(png_ptr);
#endif

  if (png_get_gAMA(png_ptr, info_ptr, &aGamma)) {
      if ((aGamma <= 0.0) || (aGamma > 21474.83)) {
          aGamma = 0.45455;
          png_set_gAMA(png_ptr, info_ptr, aGamma);
      }
      png_set_gamma(png_ptr, 2.2, aGamma);
  }
  else
      png_set_gamma(png_ptr, 2.2, 0.45455);

  /* let libpng expand interlaced images */
  if (interlace_type == PNG_INTERLACE_ADAM7) {
    /* number_passes = */
    png_set_interlace_handling(png_ptr);
  }

  /* now all of those things we set above are used to update various struct
   * members and whatnot, after which we can get channels, rowbytes, etc. */
  png_read_update_info(png_ptr, info_ptr);
  channels = png_get_channels(png_ptr, info_ptr);
  PR_ASSERT(channels == 3 || channels == 4);

  /*---------------------------------------------------------------*/
  /* copy PNG info into imagelib structs (formerly png_set_dims()) */
  /*---------------------------------------------------------------*/

  PRInt32 alpha_bits = 1;

  if (channels > 3) {
    /* check if alpha is coming from a tRNS chunk and is binary */
    if (num_trans) {
      /* if it's not a indexed color image, tRNS means binary */
      if (color_type == PNG_COLOR_TYPE_PALETTE) {
        for (int i=0; i<num_trans; i++) {
          if ((trans[i] != 0) && (trans[i] != 255)) {
            alpha_bits = 8;
            break;
          }
        }
      }
    } else {
      alpha_bits = 8;
    }
  }

  nsPNGDecoder *decoder = NS_STATIC_CAST(nsPNGDecoder*, png_get_progressive_ptr(png_ptr));

  if (decoder->mObserver)
    decoder->mObserver->OnStartDecode(nsnull);

  decoder->mImage = do_CreateInstance("@mozilla.org/image/container;1");
  if (!decoder->mImage)
    longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY

  decoder->mImageLoad->SetImage(decoder->mImage);

  // since the png is only 1 frame, initalize the container to the width and height of the frame
  decoder->mImage->Init(width, height, decoder->mObserver);

  if (decoder->mObserver)
    decoder->mObserver->OnStartContainer(nsnull, decoder->mImage);

  decoder->mFrame = do_CreateInstance("@mozilla.org/gfx/image/frame;2");
  if (!decoder->mFrame)
    longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY

  gfx_format format;

  if (channels == 3) {
    format = gfxIFormats::RGB;
  } else if (channels > 3) {
    if (alpha_bits == 8) {
      decoder->mImage->GetPreferredAlphaChannelFormat(&format);
    } else if (alpha_bits == 1) {
      format = gfxIFormats::RGB_A1;
    }
  }

#if defined(XP_WIN) || defined(XP_OS2) || defined(XP_BEOS) || defined(MOZ_WIDGET_PHOTON)
  // XXX this works...
  format += 1; // RGB to BGR
#endif

  // then initalize the frame and append it to the container
  nsresult rv = decoder->mFrame->Init(0, 0, width, height, format, 24);
  if (NS_FAILED(rv))
    longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY

  decoder->mImage->AppendFrame(decoder->mFrame);

  if (decoder->mObserver)
    decoder->mObserver->OnStartFrame(nsnull, decoder->mFrame);

  PRUint32 bpr, abpr;
  decoder->mFrame->GetImageBytesPerRow(&bpr);
  decoder->mFrame->GetAlphaBytesPerRow(&abpr);
  decoder->colorLine = (PRUint8 *)nsMemory::Alloc(bpr);
  if (!decoder->colorLine) {
    longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY
  }
  if (channels > 3) {
    decoder->alphaLine = (PRUint8 *)nsMemory::Alloc(abpr);
    if (!decoder->alphaLine) {
      longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY
    }
  }

  if (interlace_type == PNG_INTERLACE_ADAM7) {
    if (channels > 3) {
      if (width > PR_UINT32_MAX / channels) {
        longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY
      }
      decoder->ibpr = channels*width;
    } else {
      decoder->ibpr = bpr;
    }
    if (decoder->ibpr == 0 || height > PR_UINT32_MAX / decoder->ibpr) {
      longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY
    }
    decoder->interlacebuf = (PRUint8 *)nsMemory::Alloc(decoder->ibpr*height);
    if (!decoder->interlacebuf) {
      longjmp(decoder->mPNG->jmpbuf, 5); // NS_ERROR_OUT_OF_MEMORY
    }            
  }

  return;
}





void
row_callback(png_structp png_ptr, png_bytep new_row,
             png_uint_32 row_num, int pass)
{
  /* libpng comments:
   *
   * this function is called for every row in the image.  If the
   * image is interlacing, and you turned on the interlace handler,
   * this function will be called for every row in every pass.
   * Some of these rows will not be changed from the previous pass.
   * When the row is not changed, the new_row variable will be NULL.
   * The rows and passes are called in order, so you don't really
   * need the row_num and pass, but I'm supplying them because it
   * may make your life easier.
   *
   * For the non-NULL rows of interlaced images, you must call
   * png_progressive_combine_row() passing in the row and the
   * old row.  You can call this function for NULL rows (it will
   * just return) and for non-interlaced images (it just does the
   * memcpy for you) if it will make the code easier.  Thus, you
   * can just do this for all cases:
   *
   *    png_progressive_combine_row(png_ptr, old_row, new_row);
   *
   * where old_row is what was displayed for previous rows.  Note
   * that the first pass (pass == 0 really) will completely cover
   * the old row, so the rows do not have to be initialized.  After
   * the first pass (and only for interlaced images), you will have
   * to pass the current row, and the function will combine the
   * old row and the new row.
   */
  nsPNGDecoder *decoder = NS_STATIC_CAST(nsPNGDecoder*, png_get_progressive_ptr(png_ptr));

  PRInt32 height;
  decoder->mFrame->GetHeight(&height);
  if (row_num >= height)
    return;

  PRUint32 bpr, abpr;
  decoder->mFrame->GetImageBytesPerRow(&bpr);
  decoder->mFrame->GetAlphaBytesPerRow(&abpr);

  png_bytep line;
  if (decoder->interlacebuf) {
    line = decoder->interlacebuf+(row_num*decoder->ibpr);
    png_progressive_combine_row(png_ptr, line, new_row);
  }
  else
    line = new_row;

  if (new_row) {
    PRInt32 width;
    decoder->mFrame->GetWidth(&width);
    PRUint32 iwidth = width;

    gfx_format format;
    decoder->mFrame->GetFormat(&format);
    PRUint8 *aptr, *cptr;

    // The mac specific ifdefs in the code below are there to make sure we
    // always fill in 4 byte pixels right now, which is what the mac always
    // allocates for its pixel buffers in true color mode. This will change
    // when we start storing images with color palettes when they don't need
    // true color support (GIFs).
    switch (format) {
    case gfxIFormats::RGB:
    case gfxIFormats::BGR:
#if defined(XP_MAC) || defined(XP_MACOSX)
        cptr = decoder->colorLine;
        for (PRUint32 x=0; x<iwidth; x++) {
          *cptr++ = 0;
          *cptr++ = *line++;
          *cptr++ = *line++;
          *cptr++ = *line++;
        }
        decoder->mFrame->SetImageData(decoder->colorLine, bpr, row_num*bpr);
#else
        decoder->mFrame->SetImageData((PRUint8*)line, bpr, row_num*bpr);
#endif
      break;
    case gfxIFormats::RGB_A1:
    case gfxIFormats::BGR_A1:
      {
        cptr = decoder->colorLine;
        aptr = decoder->alphaLine;
        memset(aptr, 0, abpr);
        for (PRUint32 x=0; x<iwidth; x++) {
#if defined(XP_MAC) || defined(XP_MACOSX)
          *cptr++ = 0;
#endif
          if (line[3]) {
            *cptr++ = *line++;
            *cptr++ = *line++;
            *cptr++ = *line++;
            aptr[x>>3] |= 1<<(7-x&0x7);
            line++;
          } else {
            *cptr++ = 0;
            *cptr++ = 0;
            *cptr++ = 0;
            line += 4;
          }
        }
        decoder->mFrame->SetAlphaData(decoder->alphaLine, abpr, row_num*abpr);
        decoder->mFrame->SetImageData(decoder->colorLine, bpr, row_num*bpr);
      }
      break;
    case gfxIFormats::RGB_A8:
    case gfxIFormats::BGR_A8:
      {
        cptr = decoder->colorLine;
        aptr = decoder->alphaLine;
        for (PRUint32 x=0; x<iwidth; x++) {
#if defined(XP_MAC) || defined(XP_MACOSX)
          *cptr++ = 0;
#endif
          *cptr++ = *line++;
          *cptr++ = *line++;
          *cptr++ = *line++;
          *aptr++ = *line++;
        }
        decoder->mFrame->SetAlphaData(decoder->alphaLine, abpr, row_num*abpr);
        decoder->mFrame->SetImageData(decoder->colorLine, bpr, row_num*bpr);
      }
      break;
    case gfxIFormats::RGBA:
    case gfxIFormats::BGRA:
#if defined(XP_MAC) || defined(XP_MACOSX)
      {
        cptr = decoder->colorLine;
        aptr = decoder->alphaLine;
        for (PRUint32 x=0; x<iwidth; x++) {
          *cptr++ = 0;
          *cptr++ = *line++;
          *cptr++ = *line++;
          *cptr++ = *line++;
          *aptr++ = *line++;
        }
        decoder->mFrame->SetAlphaData(decoder->alphaLine, abpr, row_num*abpr);
        decoder->mFrame->SetImageData(decoder->colorLine, bpr, row_num*bpr);
      }
#else
      decoder->mFrame->SetImageData(line, bpr, row_num*bpr);
#endif
      break;
    }

    nsIntRect r(0, row_num, width, 1);
    decoder->mObserver->OnDataAvailable(nsnull, decoder->mFrame, &r);
  }
}



void
end_callback(png_structp png_ptr, png_infop info_ptr)
{
  /* libpng comments:
   *
   * this function is called when the whole image has been read,
   * including any chunks after the image (up to and including
   * the IEND).  You will usually have the same info chunk as you
   * had in the header, although some data may have been added
   * to the comments and time fields.
   *
   * Most people won't do much here, perhaps setting a flag that
   * marks the image as finished.
   */

  nsPNGDecoder *decoder = NS_STATIC_CAST(nsPNGDecoder*, png_get_progressive_ptr(png_ptr));

  /* decode any APNG frame whose fdAT data ended with the last fcTL */
  decoder->FinishPendingFrame();

  if (decoder->mObserver) {
    decoder->mObserver->OnStopFrame(nsnull, decoder->mFrame);
    decoder->mObserver->OnStopContainer(nsnull, decoder->mImage);
    decoder->mObserver->OnStopDecode(nsnull, NS_OK, nsnull);
  }

  // We are never going to change the data of this frame again.  Let the OS
  // do what it wants with this image.
  decoder->mFrame->SetMutable(PR_FALSE);
}


void
error_callback(png_structp png_ptr, png_const_charp error_msg)
{
  PR_LOG(gPNGLog, PR_LOG_ERROR, ("libpng error: %s\n", error_msg));
  longjmp(png_ptr->jmpbuf, 1);
}


void
warning_callback(png_structp png_ptr, png_const_charp warning_msg)
{
  /* convert tRNS warning to error (bug #251381) */
  if (strncmp(warning_msg, "Missing PLTE before tRNS", 24) == 0)
    png_error(png_ptr, warning_msg);
  PR_LOG(gPNGLog, PR_LOG_WARNING, ("libpng warning: %s\n", warning_msg));
}


/* ------------------------------------------------------------------ */
/* APNG (acTL/fcTL/fdAT) multi-frame decoding                          */
/* ------------------------------------------------------------------ */

/* Incremental PNG chunk parser used to intercept APNG chunks (acTL, fcTL,
 * fdAT) before the bytes reach libpng.  Everything else is forwarded to
 * the progressive reader unchanged, so plain PNG files behave exactly as
 * before. */
void
nsPNGDecoder::FeedData(const png_byte* p, PRUint32 count)
{
  while (count > 0) {
    if (!mSigDone) {
      PRUint32 n = (count < 8 - mSigLen) ? count : 8 - mSigLen;
      png_process_data(mPNG, mInfo, NS_REINTERPRET_CAST(png_bytep, NS_CONST_CAST(png_byte*, p)), n);
      memcpy(mSigBuf + mSigLen, p, n);
      mSigLen += n;
      p += n;
      count -= n;
      if (mSigLen == 8)
        mSigDone = PR_TRUE;
      continue;
    }

    if (!mChunkActive) {
      PRUint32 n = (count < 8 - mChunkHdrLen) ? count : 8 - mChunkHdrLen;
      memcpy(mChunkHdr + mChunkHdrLen, p, n);
      mChunkHdrLen += n;
      p += n;
      count -= n;
      if (mChunkHdrLen == 8) {
        mChunkLen = rz_png_be32(mChunkHdr);
        memcpy(mChunkType, mChunkHdr + 4, 4);
        mChunkActive = PR_TRUE;
        mChunkRemaining = mChunkLen + 4; /* data + CRC */
        mChunkDataSeen = 0;
        mChunkIntercept = PR_FALSE;
        if (mAPNGEnabled && mChunkLen <= RZ_APNG_MAX_CHUNK &&
            (mIsAPNG || memcmp(mChunkType, "acTL", 4) == 0) &&
            (memcmp(mChunkType, "acTL", 4) == 0 ||
             memcmp(mChunkType, "fcTL", 4) == 0 ||
             memcmp(mChunkType, "fdAT", 4) == 0)) {
          /* APNG chunk: handle ourselves, do not forward to libpng */
          mChunkIntercept = PR_TRUE;
          mChunkDataLen = 0;
        } else {
          if (mChunkLen > RZ_APNG_MAX_CHUNK) {
            /* absurd chunk length: treat as corrupt */
            mError = PR_TRUE;
            longjmp(mPNG->jmpbuf, 1);
          }
          png_process_data(mPNG, mInfo, mChunkHdr, 8);
        }
      }
      continue;
    }

    /* inside a chunk body (data + CRC) */
    {
      PRUint32 n = (count < mChunkRemaining) ? count : mChunkRemaining;
      if (mChunkIntercept) {
        PRUint32 dataAvail = mChunkLen - mChunkDataSeen;
        PRUint32 dataPart = (n < dataAvail) ? n : dataAvail;
        if (dataPart > 0) {
          if (memcmp(mChunkType, "fdAT", 4) == 0) {
            HandleFDAT(p, dataPart, mChunkDataSeen);
          } else {
            /* acTL / fcTL: small fixed-size chunks, buffer whole */
            if (mChunkDataLen + dataPart <= RZ_APNG_MAX_SMALL_CHUNK) {
              memcpy(mChunkDataBuf + mChunkDataLen, p, dataPart);
              mChunkDataLen += dataPart;
            }
          }
          mChunkDataSeen += dataPart;
        }
        /* any remaining bytes of this segment are CRC: skip them */
      } else {
        png_process_data(mPNG, mInfo, NS_REINTERPRET_CAST(png_bytep, NS_CONST_CAST(png_byte*, p)), n);
      }
      p += n;
      count -= n;
      mChunkRemaining -= n;
      if (mChunkRemaining == 0) {
        mChunkActive = PR_FALSE;
        mChunkHdrLen = 0;
        if (mChunkIntercept) {
          if (memcmp(mChunkType, "acTL", 4) == 0)
            HandleACTL(mChunkDataBuf, mChunkDataLen);
          else if (memcmp(mChunkType, "fcTL", 4) == 0)
            HandleFCTL(mChunkDataBuf, mChunkDataLen);
          /* fdAT was streamed through HandleFDAT already */
        }
      }
    }
  }
}

void
nsPNGDecoder::HandleACTL(const png_byte* data, PRUint32 size)
{
  PRUint32 numPlays;
  if (size < 8)
    return;
  mIsAPNG = PR_TRUE;
  mAPNGNumFrames = rz_png_be32(data);
  numPlays = rz_png_be32(data + 4); /* informational; container has no loop API */
  (void)numPlays;
}

void
nsPNGDecoder::HandleFCTL(const png_byte* data, PRUint32 size)
{
  PRUint32 w, h, x, y;

  if (!mIsAPNG || !mImage || size < 26)
    return;

  w = rz_png_be32(data + 4);
  h = rz_png_be32(data + 8);
  x = rz_png_be32(data + 12);
  y = rz_png_be32(data + 16);

  /* the frame region must stay inside the canvas */
  if (w == 0 || h == 0 || w > mCanvasW || h > mCanvasH ||
      x > mCanvasW - w || y > mCanvasH - h)
    return;

  if (mAPNGSeenFrames == 0) {
    /* the first fcTL (before IDAT) describes the default image that
     * row_callback decodes into mFrame */
    mAPNGSeenFrames = 1;
    return;
  }

  /* a new fcTL finalizes the previous frame and starts the next one;
   * frames after the first are decoded into the container's single
   * frame (mFrame) at the fcTL offset */
  FinishPendingFrame();
  mAPNGSeenFrames++;

  mPendingW = w;
  mPendingH = h;
  mPendingX = x;
  mPendingY = y;
  mFrameDataLen = 0;
  mPendingOpen = PR_TRUE;
}

void
nsPNGDecoder::HandleFDAT(const png_byte* data, PRUint32 size,
                         PRUint32 chunkOffset)
{
  /* fdAT payload = 4-byte sequence number + raw IDAT-style data; the
   * data may arrive in several pieces across stream segments. */
  PRUint32 skip = 0;
  if (!mPendingOpen)
    return;
  if (chunkOffset < 4)
    skip = 4 - chunkOffset; /* skip the sequence number */
  if (size <= skip)
    return;
  data += skip;
  size -= skip;

  if (size > RZ_APNG_MAX_FRAME_DATA ||
      mFrameDataLen > RZ_APNG_MAX_FRAME_DATA - size)
    return; /* cap: drop the frame instead of exhausting memory */

  if (mFrameDataLen + size > mFrameDataSize) {
    PRUint32 newSize = mFrameDataSize ? mFrameDataSize : 4096;
    PRUint8* newBuf;
    while (newSize < mFrameDataLen + size) {
      if (newSize > PR_UINT32_MAX / 2)
        return;
      newSize *= 2;
    }
    newBuf = (PRUint8*)nsMemory::Realloc(mFrameData, newSize);
    if (!newBuf)
      return;
    mFrameData = newBuf;
    mFrameDataSize = newSize;
  }
  memcpy(mFrameData + mFrameDataLen, data, size);
  mFrameDataLen += size;
}

void
nsPNGDecoder::FinishPendingFrame()
{
  if (!mPendingOpen)
    return;
  mPendingOpen = PR_FALSE;

  if (mFrame && mFrameDataLen > 0)
    DecodeFrameData(mPendingW, mPendingH, mPendingX, mPendingY);
  if (mObserver && mFrame) {
    nsIntRect r((PRInt32)mPendingX, (PRInt32)mPendingY,
                (PRInt32)mPendingW, (PRInt32)mPendingH);
    mObserver->OnDataAvailable(nsnull, mFrame, &r);
  }
  mFrameDataLen = 0;
}

/* Decode the buffered fdAT payload of the pending APNG frame into the
 * container's frame (mFrame) at offset (x, y).  The payload is wrapped in
 * a minimal in-memory PNG stream (signature + IHDR + IDAT + IEND) and
 * read with the in-tree libpng progressive reader. */
nsresult
nsPNGDecoder::DecodeFrameData(PRUint32 w, PRUint32 h, PRUint32 x, PRUint32 y)
{
  static const png_byte sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
  png_byte ihdr[13];
  png_byte* buf;
  PRUint32 bufLen, pos;
  png_structp png_ptr;
  png_infop info_ptr;
  RZAPNGFrameState st;

  (void)x;
  (void)y;

  if (!mFrame || mFrameDataLen == 0)
    return NS_ERROR_FAILURE;
  if (w == 0 || h == 0 || w > PR_UINT32_MAX / 4 || h > PR_UINT32_MAX / (w * 4))
    return NS_ERROR_FAILURE;
  if (mFrameDataLen > PR_UINT32_MAX - 64)
    return NS_ERROR_FAILURE;

  bufLen = 8 + (12 + 13) + (12 + mFrameDataLen) + 12;
  buf = (png_byte*)nsMemory::Alloc(bufLen);
  if (!buf)
    return NS_ERROR_OUT_OF_MEMORY;

  memcpy(buf, sig, 8);
  pos = 8;
  ihdr[0] = (png_byte)(w >> 24);
  ihdr[1] = (png_byte)(w >> 16);
  ihdr[2] = (png_byte)(w >> 8);
  ihdr[3] = (png_byte)w;
  ihdr[4] = (png_byte)(h >> 24);
  ihdr[5] = (png_byte)(h >> 16);
  ihdr[6] = (png_byte)(h >> 8);
  ihdr[7] = (png_byte)h;
  ihdr[8] = (png_byte)mIHDRBitDepth;
  ihdr[9] = (png_byte)mIHDRColorType;
  ihdr[10] = 0; /* compression */
  ihdr[11] = 0; /* filter */
  ihdr[12] = 0; /* interlace: APNG frame data is never interlaced */
  pos += rz_png_write_chunk(buf + pos, "IHDR", ihdr, 13);
  pos += rz_png_write_chunk(buf + pos, "IDAT", mFrameData, mFrameDataLen);
  pos += rz_png_write_chunk(buf + pos, "IEND", NULL, 0);

  png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL,
                                   error_callback, warning_callback);
  if (!png_ptr) {
    nsMemory::Free(buf);
    return NS_ERROR_OUT_OF_MEMORY;
  }
  info_ptr = png_create_info_struct(png_ptr);
  if (!info_ptr) {
    png_destroy_read_struct(&png_ptr, NULL, NULL);
    nsMemory::Free(buf);
    return NS_ERROR_OUT_OF_MEMORY;
  }

  st.dec = this;
  st.width = w;
  st.height = h;
  st.bpr = st.abpr = 0;
  st.offx = x;
  st.offy = y;
  st.rowbytes = 0;
  st.channels = 0;
  st.line = nsnull;
  st.alpha = nsnull;

  png_set_progressive_read_fn(png_ptr, &st,
                              apng_frame_info_cb, apng_frame_row_cb, NULL);

  if (setjmp(png_ptr->jmpbuf)) {
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    if (st.line) nsMemory::Free(st.line);
    if (st.alpha) nsMemory::Free(st.alpha);
    nsMemory::Free(buf);
    return NS_ERROR_FAILURE;
  }

  png_process_data(png_ptr, info_ptr, buf, bufLen);

  png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
  if (st.line) nsMemory::Free(st.line);
  if (st.alpha) nsMemory::Free(st.alpha);
  nsMemory::Free(buf);
  return NS_OK;
}
