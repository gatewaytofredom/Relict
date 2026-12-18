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
 * The Original Code is RetroZilla.
 *
 * The Initial Developer of the Original Code is
 * RetroZilla Contributors.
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

#include "nsHttp2Session.h"
#include "nsHttp2Stream.h"
#include "nsHttp2Hpack.h"
#include "nsHttpTransaction.h"
#include "nsHttpConnectionInfo.h"
#include "nsHttp.h"
#include "nsNetError.h"
#include "nsIInterfaceRequestor.h"
#include <string.h>

//-----------------------------------------------------------------------------
// nsHttp2Session
//-----------------------------------------------------------------------------

NS_IMPL_THREADSAFE_ADDREF(nsHttp2Session)
NS_IMPL_THREADSAFE_RELEASE(nsHttp2Session)

NS_IMETHODIMP
nsHttp2Session::QueryInterface(REFNSIID aIID, void **aInstancePtr)
{
  if (!aInstancePtr) {
    return NS_ERROR_NULL_POINTER;
  }
  if (aIID.Equals(NS_GET_IID(nsHttp2Session))) {
    *aInstancePtr = this;
    NS_ADDREF_THIS();
    return NS_OK;
  }
  if (aIID.Equals(NS_GET_IID(nsISupports))) {
    *aInstancePtr = NS_STATIC_CAST(nsAHttpConnection *, this);
    NS_ADDREF_THIS();
    return NS_OK;
  }
  *aInstancePtr = nsnull;
  return NS_ERROR_NO_INTERFACE;
}

nsHttp2Session::nsHttp2Session()
  : mConnection(nsnull)
  , mOutputOffset(0)
  , mHeaderBlockStreamId(0)
  , mHeaderBlockEndStream(PR_FALSE)
  , mContinuationCount(0)
  , mNextStreamId(1)
  , mMaxConcurrentStreams(100)
  , mPeerInitialWindowSize(NS_HTTP2_DEFAULT_WINDOW_SIZE)
  , mPeerMaxFrameSize(NS_HTTP2_DEFAULT_MAX_FRAME_SIZE)
  , mSendWindow(NS_HTTP2_DEFAULT_WINDOW_SIZE)
  , mRecvWindow(NS_HTTP2_DEFAULT_WINDOW_SIZE)
  , mPendingSessionWindowUpdate(0)
  , mGoAwayLastStreamId(0)
  , mPrefaceSent(PR_FALSE)
  , mGoAwayReceived(PR_FALSE)
  , mClosed(PR_FALSE)
  , mInWriteSegments(PR_FALSE)
{
}

nsHttp2Session::~nsHttp2Session()
{
  PRInt32 i;
  for (i = 0; i < mStreams.Count(); ++i) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    s->Close(NS_ERROR_ABORT);
    delete s;
  }
  mStreams.Clear();
  mReadyForWrite.Clear();
  NS_IF_RELEASE(mConnection);
}

PRBool
nsHttp2Session::CanAcceptStream() const
{
  if (mClosed || mGoAwayReceived) {
    return PR_FALSE;
  }
  return PRUint32(mStreams.Count()) < mMaxConcurrentStreams;
}

nsresult
nsHttp2Session::AddStream(nsAHttpTransaction *trans, PRUint8 caps)
{
  if (!trans || mClosed || mGoAwayReceived) {
    return NS_ERROR_FAILURE;
  }

  PRUint32 streamId = mNextStreamId;
  mNextStreamId += 2;

  nsHttp2Stream *stream =
    new nsHttp2Stream(this, trans, streamId, mPeerInitialWindowSize);
  if (!stream) {
    return NS_ERROR_OUT_OF_MEMORY;
  }

  trans->SetConnection(this);
  mStreams.AppendElement(stream);
  mReadyForWrite.AppendElement(stream);

  if (mConnection) {
    mConnection->ResumeSend();
  }
  return NS_OK;
}

nsHttp2Stream *
nsHttp2Session::FindStream(PRUint32 streamId)
{
  PRInt32 i;
  for (i = 0; i < mStreams.Count(); ++i) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    if (s->StreamId() == streamId) {
      return s;
    }
  }
  return nsnull;
}

void
nsHttp2Session::RemoveStream(nsHttp2Stream *stream, nsresult reason)
{
  mReadyForWrite.RemoveElement(stream);
  mStreams.RemoveElement(stream);
  stream->Close(reason);
  delete stream;
}

//-----------------------------------------------------------------------------
// nsAHttpTransaction
//-----------------------------------------------------------------------------

void
nsHttp2Session::SetConnection(nsAHttpConnection *conn)
{
  NS_IF_RELEASE(mConnection);
  mConnection = conn;
  NS_IF_ADDREF(mConnection);
}

void
nsHttp2Session::GetSecurityCallbacks(nsIInterfaceRequestor **cb)
{
  *cb = nsnull;
  if (mStreams.Count() > 0) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[0]);
    if (s->Transaction()) {
      s->Transaction()->GetSecurityCallbacks(cb);
    }
  }
}

void
nsHttp2Session::OnTransportStatus(nsresult status, PRUint64 progress)
{
  PRInt32 i;
  for (i = 0; i < mStreams.Count(); ++i) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    if (s->Transaction()) {
      s->Transaction()->OnTransportStatus(status, progress);
    }
  }
}

PRBool
nsHttp2Session::IsDone()
{
  return mClosed;
}

nsresult
nsHttp2Session::Status()
{
  return mClosed ? NS_BASE_STREAM_CLOSED : NS_OK;
}

PRUint32
nsHttp2Session::Available()
{
  return mOutputBuf.Length() - mOutputOffset;
}

nsresult
nsHttp2Session::EncodeAndQueueStreamHeaders(nsHttp2Stream *stream)
{
  PRUint32 n = 0;
  while (!stream->HeadersParsed()) {
    nsresult rv = stream->Transaction()->ReadSegments(stream, 4096, &n);
    if (rv == NS_BASE_STREAM_CLOSED || (NS_SUCCEEDED(rv) && n == 0)) {
      stream->MarkHeadersParsed();
      break;
    }
    if (rv == NS_BASE_STREAM_WOULD_BLOCK) {
      return NS_BASE_STREAM_WOULD_BLOCK;
    }
    if (NS_FAILED(rv)) {
      return rv;
    }
  }

  nsHttpTransaction *httpTrans =
    NS_STATIC_CAST(nsHttpTransaction *, stream->Transaction());
  nsHttpConnectionInfo *ci = nsnull;
  GetConnectionInfo(&ci);

  nsCString hpackBlock;
  nsresult rv = nsHttp2Hpack::EncodeRequest(httpTrans->RequestHead(), ci,
                                            stream->ReqHeaderBuf(), hpackBlock);
  NS_IF_RELEASE(ci);
  if (NS_FAILED(rv)) {
    return rv;
  }

  PRBool hasBody = (stream->ReqBodyBuf().Length() > 0) ||
                   (stream->Transaction()->Available() > 0);
  nsHttp2Frame::WriteHeaders(mOutputBuf, stream->StreamId(),
                             hpackBlock.get(), hpackBlock.Length(),
                             !hasBody, mPeerMaxFrameSize);
  stream->SetHeadersSent();
  if (!hasBody) {
    stream->SetReqBodyDone();
  }
  return NS_OK;
}

nsresult
nsHttp2Session::FlushStreamBody(nsHttp2Stream *stream)
{
  while (!stream->ReqBodyDone()) {
    if (stream->ReqBodyBuf().IsEmpty()) {
      PRUint32 n = 0;
      nsresult rv = stream->Transaction()->ReadSegments(stream, 8192, &n);
      if (rv == NS_BASE_STREAM_CLOSED || (NS_SUCCEEDED(rv) && n == 0)) {
        nsHttp2Frame::WriteData(mOutputBuf, stream->StreamId(),
                                nsnull, 0, PR_TRUE);
        stream->SetReqBodyDone();
        return NS_OK;
      }
      if (rv == NS_BASE_STREAM_WOULD_BLOCK) {
        return NS_BASE_STREAM_WOULD_BLOCK;
      }
      if (NS_FAILED(rv)) {
        return rv;
      }
    }

    PRInt32 win = (mSendWindow < stream->SendWindow())
                  ? mSendWindow : stream->SendWindow();
    if (win <= 0) {
      return NS_BASE_STREAM_WOULD_BLOCK;
    }

    PRUint32 avail = stream->ReqBodyBuf().Length();
    PRUint32 chunk = avail;
    if (PRInt32(chunk) > win) {
      chunk = PRUint32(win);
    }
    if (chunk > mPeerMaxFrameSize) {
      chunk = mPeerMaxFrameSize;
    }

    PRBool doneAfter = (chunk == avail) &&
                       (stream->Transaction()->Available() == 0);
    nsHttp2Frame::WriteData(mOutputBuf, stream->StreamId(),
                            stream->ReqBodyBuf().get(), chunk, doneAfter);
    stream->ReqBodyBuf().Cut(0, chunk);
    mSendWindow -= PRInt32(chunk);
    stream->AdjustSendWindow(-PRInt32(chunk));

    if (doneAfter) {
      stream->SetReqBodyDone();
    }
  }
  return NS_OK;
}

nsresult
nsHttp2Session::PumpOutboundStreams()
{
  if (!mPrefaceSent) {
    mPrefaceSent = PR_TRUE;
    mOutputBuf.AppendLiteral(NS_HTTP2_CONNECTION_PREFACE);
    nsHttp2Setting localSettings[4];
    localSettings[0].id = NS_HTTP2_SETTINGS_HEADER_TABLE_SIZE;
    localSettings[0].value = 0;
    localSettings[1].id = NS_HTTP2_SETTINGS_ENABLE_PUSH;
    localSettings[1].value = 0;
    localSettings[2].id = NS_HTTP2_SETTINGS_INITIAL_WINDOW_SIZE;
    localSettings[2].value = NS_HTTP2_DEFAULT_WINDOW_SIZE;
    localSettings[3].id = NS_HTTP2_SETTINGS_MAX_HEADER_LIST_SIZE;
    localSettings[3].value = NS_HTTP2_MAX_HEADER_BLOCK_SIZE;
    nsHttp2Frame::WriteSettings(mOutputBuf, localSettings, 4, PR_FALSE);
  }

  PRInt32 i = 0;
  while (i < mReadyForWrite.Count()) {
    nsHttp2Stream *stream = NS_STATIC_CAST(nsHttp2Stream *, mReadyForWrite[i]);
    nsresult rv = NS_OK;
    if (!stream->HeadersSent()) {
      rv = EncodeAndQueueStreamHeaders(stream);
    }
    if (NS_SUCCEEDED(rv) && stream->HeadersSent() && !stream->ReqBodyDone()) {
      rv = FlushStreamBody(stream);
    }
    if (stream->ReqBodyDone()) {
      mReadyForWrite.RemoveElementAt(i);
      continue;
    }
    if (NS_FAILED(rv) && rv != NS_BASE_STREAM_WOULD_BLOCK) {
      nsHttp2Frame::WriteRstStream(mOutputBuf, stream->StreamId(),
                                   NS_HTTP2_CANCEL);
      RemoveStream(stream, rv);
      continue;
    }
    ++i;
  }
  return NS_OK;
}

nsresult
nsHttp2Session::ReadSegments(nsAHttpSegmentReader *reader,
                             PRUint32 count,
                             PRUint32 *countRead)
{
  *countRead = 0;
  if (mClosed) {
    return NS_BASE_STREAM_CLOSED;
  }
  if (mStreams.Count() == 0 && mOutputBuf.Length() <= mOutputOffset) {
    return NS_BASE_STREAM_CLOSED;
  }

  if (mOutputOffset >= mOutputBuf.Length()) {
    mOutputBuf.Truncate();
    mOutputOffset = 0;
    PumpOutboundStreams();
  }

  PRUint32 avail = mOutputBuf.Length() - mOutputOffset;
  if (avail == 0) {
    return NS_BASE_STREAM_WOULD_BLOCK;
  }

  PRUint32 toSend = (avail < count) ? avail : count;
  nsresult rv = reader->OnReadSegment(mOutputBuf.get() + mOutputOffset,
                                      toSend, countRead);
  if (NS_SUCCEEDED(rv)) {
    mOutputOffset += *countRead;
    if (mOutputOffset >= mOutputBuf.Length()) {
      mOutputBuf.Truncate();
      mOutputOffset = 0;
      if (mStreams.Count() == 0 && mConnection) {
        mConnection->ResumeRecv();
      }
    }
  }
  return rv;
}

nsresult
nsHttp2Session::WriteSegments(nsAHttpSegmentWriter *writer,
                              PRUint32 count,
                              PRUint32 *countWritten)
{
  *countWritten = 0;
  if (mClosed) {
    return NS_BASE_STREAM_CLOSED;
  }
  if (mStreams.Count() == 0 && mOutputBuf.Length() <= mOutputOffset) {
    return NS_BASE_STREAM_CLOSED;
  }

  // Real flow-control backpressure (Card 230): if every active stream has
  // unread buffered response bytes exceeding one window, pause socket reads
  // until ResumeRecv() drains a consumer pipe.
  if (AllStreamsBackpressured()) {
    return NS_BASE_STREAM_WOULD_BLOCK;
  }

  char buf[8192];
  PRUint32 toRead = (count < sizeof(buf)) ? count : sizeof(buf);
  PRUint32 n = 0;
  nsresult rv = writer->OnWriteSegment(buf, toRead, &n);
  if (NS_FAILED(rv) || n == 0) {
    return rv;
  }
  *countWritten = n;

  mInWriteSegments = PR_TRUE;
  PRUint32 pos = 0;
  while (pos < n) {
    PRUint32 consumed = 0;
    rv = mFrameParser.Feed(buf + pos, n - pos, &consumed);
    pos += consumed;
    if (NS_FAILED(rv)) {
      // Inbound frame violated our advertised max frame size or padding rules (Card 232).
      nsHttp2Frame::WriteGoAway(mOutputBuf, mGoAwayLastStreamId,
                                NS_HTTP2_FRAME_SIZE_ERROR);
      if (mConnection) {
        mConnection->ResumeSend();
      }
      mClosed = PR_TRUE;
      mInWriteSegments = PR_FALSE;
      return NS_ERROR_NET_INTERRUPT;
    }
    if (mFrameParser.IsComplete()) {
      rv = ProcessIncomingFrame();
      mFrameParser.Reset();
      if (NS_FAILED(rv)) {
        mInWriteSegments = PR_FALSE;
        return rv;
      }
    }
    if (consumed == 0) {
      break;
    }
  }
  mInWriteSegments = PR_FALSE;

  if (mOutputBuf.Length() > mOutputOffset && mConnection) {
    mConnection->ResumeSend();
  }

  MaybeReclaimIfIdle();
  if (mClosed) {
    return mGoAwayReceived ? NS_ERROR_NET_RESET : NS_BASE_STREAM_CLOSED;
  }
  if (mStreams.Count() == 0 && mOutputBuf.Length() <= mOutputOffset) {
    return NS_BASE_STREAM_CLOSED;
  }
  return NS_OK;
}

nsresult
nsHttp2Session::ProcessIncomingFrame()
{
  const nsHttp2FrameHeader &hdr = mFrameParser.Header();
  const PRUint8 *payload = mFrameParser.Payload();
  PRUint32 len = mFrameParser.PayloadLength();

  switch (hdr.type) {
    case NS_HTTP2_FRAME_SETTINGS:
      return HandleSettingsFrame(hdr, payload, len);
    case NS_HTTP2_FRAME_WINDOW_UPDATE:
      return HandleWindowUpdateFrame(hdr, payload, len);
    case NS_HTTP2_FRAME_PING:
      return HandlePingFrame(hdr, payload, len);
    case NS_HTTP2_FRAME_RST_STREAM:
      return HandleRstStreamFrame(hdr, payload, len);
      case NS_HTTP2_FRAME_GOAWAY:
      return HandleGoAwayFrame(hdr, payload, len);
    case NS_HTTP2_FRAME_HEADERS:
    case NS_HTTP2_FRAME_CONTINUATION:
      return HandleHeadersOrContinuation(hdr, payload, len);
    case NS_HTTP2_FRAME_DATA:
      return HandleDataFrame(hdr, payload, len);
    default:
      // Ignore PRIORITY and unknown extension frames per RFC 9113.
      return NS_OK;
  }
}

nsresult
nsHttp2Session::HandleSettingsFrame(const nsHttp2FrameHeader &hdr,
                                    const PRUint8 *payload, PRUint32 len)
{
  if (hdr.flags & NS_HTTP2_FLAG_ACK) {
    return NS_OK;
  }
  nsHttp2Setting settings[16];
  PRUint32 count = 0;
  if (!nsHttp2Frame::ParseSettings(payload, len, settings, 16, &count)) {
    return NS_ERROR_NET_RESET;
  }
  PRUint32 i;
  for (i = 0; i < count; ++i) {
    switch (settings[i].id) {
      case NS_HTTP2_SETTINGS_MAX_CONCURRENT_STREAMS:
        mMaxConcurrentStreams = settings[i].value;
        break;
      case NS_HTTP2_SETTINGS_INITIAL_WINDOW_SIZE: {
        PRInt32 newWin = PRInt32(settings[i].value);
        PRInt32 delta = newWin - mPeerInitialWindowSize;
        mPeerInitialWindowSize = newWin;
        PRInt32 j;
        for (j = 0; j < mStreams.Count(); ++j) {
          nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[j]);
          s->AdjustSendWindow(delta);
        }
        break;
      }
      case NS_HTTP2_SETTINGS_MAX_FRAME_SIZE:
        if (settings[i].value >= NS_HTTP2_DEFAULT_MAX_FRAME_SIZE &&
            settings[i].value <= NS_HTTP2_MAX_ALLOWED_FRAME_SIZE) {
          // Peer's MAX_FRAME_SIZE limits outbound frames only; keep inbound
          // mFrameParser capped at our own advertised limit (Card 232).
          mPeerMaxFrameSize = settings[i].value;
        }
        break;
      default:
        break;
    }
  }
  nsHttp2Frame::WriteSettings(mOutputBuf, nsnull, 0, PR_TRUE);
  return NS_OK;
}

nsresult
nsHttp2Session::HandleWindowUpdateFrame(const nsHttp2FrameHeader &hdr,
                                        const PRUint8 *payload, PRUint32 len)
{
  PRUint32 inc = 0;
  if (!nsHttp2Frame::ParseWindowUpdate(payload, len, &inc)) {
    return NS_ERROR_NET_RESET;
  }
  if (hdr.streamId == 0) {
    mSendWindow += PRInt32(inc);
  } else {
    nsHttp2Stream *s = FindStream(hdr.streamId);
    if (s) {
      s->AdjustSendWindow(PRInt32(inc));
    }
  }
  if (mReadyForWrite.Count() > 0 && mConnection) {
    mConnection->ResumeSend();
  }
  return NS_OK;
}

nsresult
nsHttp2Session::HandlePingFrame(const nsHttp2FrameHeader &hdr,
                                const PRUint8 *payload, PRUint32 len)
{
  if (len != 8 || !payload) {
    return NS_ERROR_NET_RESET;
  }
  if (!(hdr.flags & NS_HTTP2_FLAG_ACK)) {
    nsHttp2Frame::WritePing(mOutputBuf, payload, PR_TRUE);
  }
  return NS_OK;
}

nsresult
nsHttp2Session::HandleRstStreamFrame(const nsHttp2FrameHeader &hdr,
                                     const PRUint8 *payload, PRUint32 len)
{
  PRUint32 errCode = 0;
  if (!nsHttp2Frame::ParseRstStream(payload, len, &errCode)) {
    return NS_ERROR_NET_RESET;
  }
  nsHttp2Stream *s = FindStream(hdr.streamId);
  if (s) {
    // Per RFC 9113 section 8.7, only REFUSED_STREAM guarantees the request
    // was not processed (Card 229). Map other codes to NS_ERROR_NET_INTERRUPT
    // so non-idempotent requests (POST) are never auto-resubmitted.
    nsresult reason = (errCode == NS_HTTP2_REFUSED_STREAM)
                      ? NS_ERROR_NET_RESET
                      : NS_ERROR_NET_INTERRUPT;
    RemoveStream(s, reason);
  }
  return NS_OK;
}

nsresult
nsHttp2Session::HandleGoAwayFrame(const nsHttp2FrameHeader &hdr,
                                  const PRUint8 *payload, PRUint32 len)
{
  PRUint32 lastId = 0;
  PRUint32 errCode = 0;
  if (!nsHttp2Frame::ParseGoAway(payload, len, &lastId, &errCode)) {
    return NS_ERROR_NET_RESET;
  }
  mGoAwayReceived = PR_TRUE;
  mGoAwayLastStreamId = lastId;

  PRInt32 i = 0;
  while (i < mStreams.Count()) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    if (s->StreamId() > lastId) {
      RemoveStream(s, NS_ERROR_NET_RESET);
      continue;
    }
    ++i;
  }
  return NS_OK;
}

nsresult
nsHttp2Session::HandleHeadersOrContinuation(const nsHttp2FrameHeader &hdr,
                                            const PRUint8 *payload, PRUint32 len)
{
  if (hdr.type == NS_HTTP2_FRAME_HEADERS) {
    mHeaderBlockBuf.Truncate();
    mHeaderBlockStreamId = hdr.streamId;
    mHeaderBlockEndStream = (hdr.flags & NS_HTTP2_FLAG_END_STREAM) != 0;
    mContinuationCount = 0;
  } else if (hdr.streamId != mHeaderBlockStreamId) {
    return NS_ERROR_NET_RESET;
  } else {
    ++mContinuationCount;
    if (mContinuationCount > NS_HTTP2_MAX_CONTINUATION_FRAMES) {
      mHeaderBlockBuf.Truncate();
      nsHttp2Frame::WriteGoAway(mOutputBuf, mGoAwayLastStreamId,
                                NS_HTTP2_ENHANCE_YOUR_CALM);
      mClosed = PR_TRUE;
      return NS_ERROR_NET_INTERRUPT;
    }
  }

  if (len > 0 && payload) {
    if (len > NS_HTTP2_MAX_HEADER_BLOCK_SIZE ||
        mHeaderBlockBuf.Length() > NS_HTTP2_MAX_HEADER_BLOCK_SIZE - len) {
      mHeaderBlockBuf.Truncate();
      nsHttp2Frame::WriteGoAway(mOutputBuf, mGoAwayLastStreamId,
                                NS_HTTP2_ENHANCE_YOUR_CALM);
      mClosed = PR_TRUE;
      return NS_ERROR_NET_INTERRUPT;
    }
    mHeaderBlockBuf.Append(NS_REINTERPRET_CAST(const char *, payload), len);
  }

  if (!(hdr.flags & NS_HTTP2_FLAG_END_HEADERS)) {
    return NS_OK;
  }

  nsHttp2Stream *s = FindStream(mHeaderBlockStreamId);
  if (!s) {
    mHeaderBlockBuf.Truncate();
    return NS_OK;
  }

  // Second HEADERS block after response headers is trailers (Card 231):
  // decode to keep HPACK state consistent, discard fields, honor END_STREAM.
  if (s->RespHeadersDone()) {
    nsCString ignored;
    PRUint16 ignoredStatus = 0;
    nsresult trv = nsHttp2Hpack::DecodeResponse(
      NS_REINTERPRET_CAST(const PRUint8 *, mHeaderBlockBuf.get()),
      mHeaderBlockBuf.Length(), ignored, &ignoredStatus, PR_TRUE);
    mHeaderBlockBuf.Truncate();
    if (NS_FAILED(trv)) {
      nsHttp2Frame::WriteRstStream(mOutputBuf, s->StreamId(),
                                   NS_HTTP2_PROTOCOL_ERROR);
      RemoveStream(s, NS_ERROR_NET_INTERRUPT);
      return NS_OK;
    }
    if (mHeaderBlockEndStream) {
      s->SetRemoteEndStream();
    }
    return DeliverStreamResponse(s);
  }

  nsCString http1Hdrs;
  PRUint16 status = 0;
  nsresult rv = nsHttp2Hpack::DecodeResponse(
    NS_REINTERPRET_CAST(const PRUint8 *, mHeaderBlockBuf.get()),
    mHeaderBlockBuf.Length(), http1Hdrs, &status, PR_FALSE);
  mHeaderBlockBuf.Truncate();
  if (NS_FAILED(rv)) {
    // Missing or invalid :status in initial response headers (Card 231).
    nsHttp2Frame::WriteRstStream(mOutputBuf, s->StreamId(),
                                 NS_HTTP2_PROTOCOL_ERROR);
    RemoveStream(s, NS_ERROR_NET_INTERRUPT);
    return NS_OK;
  }

  // Informational 1xx headers are ignored before final response headers.
  if (status >= 100 && status < 200) {
    return NS_OK;
  }

  s->RespBuf().Append(http1Hdrs);
  s->AddSynthHeaderBytes(http1Hdrs.Length());
  s->SetRespHeadersDone();
  if (mHeaderBlockEndStream) {
    s->SetRemoteEndStream();
  }
  return DeliverStreamResponse(s);
}

nsresult
nsHttp2Session::HandleDataFrame(const nsHttp2FrameHeader &hdr,
                                const PRUint8 *payload, PRUint32 len)
{
  nsHttp2Stream *s = FindStream(hdr.streamId);
  PRUint32 rawLen = mFrameParser.RawPayloadLength();
  if (rawLen > 0) {
    mRecvWindow -= PRInt32(rawLen);
  }

  if (!s) {
    // Unknown/closed stream: credit session window immediately so dead streams
    // cannot stall the connection.
    if (rawLen > 0) {
      CreditSessionWindow(rawLen);
    }
    return NS_OK;
  }

  if (rawLen > 0) {
    s->ConsumeRecvWindow(PRInt32(rawLen));
  }
  // Padding bytes (rawLen - len) are discarded immediately and never buffered.
  if (rawLen > len) {
    PRUint32 padBytes = rawLen - len;
    CreditSessionWindow(padBytes);
    CreditStreamWindow(s, padBytes);
  }

  if (len > 0 && payload) {
    s->RespBuf().Append(NS_REINTERPRET_CAST(const char *, payload), len);
  }
  if (hdr.flags & NS_HTTP2_FLAG_END_STREAM) {
    s->SetRemoteEndStream();
  }
  return DeliverStreamResponse(s);
}

void
nsHttp2Session::CreditSessionWindow(PRUint32 consumed)
{
  if (consumed == 0) {
    return;
  }
  if (consumed > 0x7FFFFFFFU - mPendingSessionWindowUpdate) {
    mPendingSessionWindowUpdate = 0x7FFFFFFFU;
  } else {
    mPendingSessionWindowUpdate += consumed;
  }
  if (mPendingSessionWindowUpdate >= (NS_HTTP2_DEFAULT_WINDOW_SIZE / 2)) {
    PRUint32 inc = mPendingSessionWindowUpdate;
    PRInt32 maxAdd = 0x7FFFFFFF - mRecvWindow;
    if (maxAdd > 0) {
      if (inc > PRUint32(maxAdd)) {
        inc = PRUint32(maxAdd);
      }
      mRecvWindow += PRInt32(inc);
      mPendingSessionWindowUpdate -= inc;
      nsHttp2Frame::WriteWindowUpdate(mOutputBuf, 0, inc);
    }
  }
}

void
nsHttp2Session::CreditStreamWindow(nsHttp2Stream *stream, PRUint32 consumed)
{
  if (!stream || consumed == 0 || stream->RemoteEndStream()) {
    return;
  }
  stream->AddPendingWindowUpdate(consumed);
  if (stream->PendingWindowUpdate() >= (NS_HTTP2_DEFAULT_WINDOW_SIZE / 2)) {
    PRUint32 inc = stream->PendingWindowUpdate();
    PRInt32 maxAdd = 0x7FFFFFFF - stream->RecvWindow();
    if (maxAdd > 0) {
      if (inc > PRUint32(maxAdd)) {
        inc = PRUint32(maxAdd);
      }
      stream->AddRecvWindow(PRInt32(inc));
      stream->ResetPendingWindowUpdate();
      nsHttp2Frame::WriteWindowUpdate(mOutputBuf, stream->StreamId(), inc);
    }
  }
}

PRBool
nsHttp2Session::AllStreamsBackpressured() const
{
  if (mStreams.Count() == 0) {
    return PR_FALSE;
  }
  PRUint32 totalBuffered = 0;
  PRInt32 i;
  for (i = 0; i < mStreams.Count(); ++i) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    if (s->RespOffset() >= s->RespBuf().Length()) {
      return PR_FALSE;
    }
    totalBuffered += (s->RespBuf().Length() - s->RespOffset());
  }
  return totalBuffered >= NS_HTTP2_DEFAULT_WINDOW_SIZE;
}

nsresult
nsHttp2Session::DeliverStreamResponse(nsHttp2Stream *stream)
{
  PRUint32 totalDelivered = 0;
  while (stream->RespOffset() < stream->RespBuf().Length()) {
    PRUint32 offsetBefore = stream->RespOffset();
    PRUint32 n = 0;
    nsresult rv = stream->Transaction()->WriteSegments(stream, 8192, &n);
    PRUint32 consumed = stream->RespOffset() - offsetBefore;
    if (consumed > 0) {
      totalDelivered += consumed;
    }
    if (rv == NS_BASE_STREAM_WOULD_BLOCK ||
        (NS_SUCCEEDED(rv) && consumed == 0)) {
      break;
    }
    if (NS_FAILED(rv)) {
      PRUint32 unbuffered = stream->RespBuf().Length() - stream->RespOffset();
      PRUint32 dataBytes = stream->ConsumeDeliveredBytes(totalDelivered + unbuffered);
      CreditSessionWindow(dataBytes);
      RemoveStream(stream, rv);
      return NS_OK;
    }
  }
  stream->CompactRespBuf();

  if (totalDelivered > 0) {
    PRUint32 dataBytes = stream->ConsumeDeliveredBytes(totalDelivered);
    if (dataBytes > 0) {
      CreditSessionWindow(dataBytes);
      CreditStreamWindow(stream, dataBytes);
    }
  }

  if (stream->RemoteEndStream() &&
      stream->RespOffset() >= stream->RespBuf().Length()) {
    RemoveStream(stream, NS_OK);
  }
  return NS_OK;
}

void
nsHttp2Session::MaybeReclaimIfIdle()
{
  // Never call mConnection->CloseTransaction() re-entrantly from inside
  // WriteSegments / ResumeRecv / CloseTransaction (Card 224). When GOAWAY has
  // drained the last stream, mark the session closed so nsHttpConnection
  // tears it down after the current callback returns.
  if (mStreams.Count() == 0 && mGoAwayReceived) {
    mClosed = PR_TRUE;
  }
}

void
nsHttp2Session::Close(nsresult reason)
{
  if (NS_FAILED(reason) || mGoAwayReceived || mStreams.Count() > 0) {
    mClosed = PR_TRUE;
    nsresult streamReason = NS_FAILED(reason) ? reason : NS_ERROR_NET_RESET;
    while (mStreams.Count() > 0) {
      nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[0]);
      RemoveStream(s, streamReason);
    }
  }
  NS_IF_RELEASE(mConnection);
}

//-----------------------------------------------------------------------------
// nsAHttpConnection (for child nsHttpTransaction streams)
//-----------------------------------------------------------------------------

nsresult
nsHttp2Session::OnHeadersAvailable(nsAHttpTransaction *trans,
                                   nsHttpRequestHead *reqHead,
                                   nsHttpResponseHead *respHead,
                                   PRBool *reset)
{
  *reset = PR_FALSE;
  return NS_OK;
}

nsresult
nsHttp2Session::ResumeSend()
{
  if (mConnection) {
    return mConnection->ResumeSend();
  }
  return NS_OK;
}

nsresult
nsHttp2Session::ResumeRecv()
{
  PRInt32 i = 0;
  while (i < mStreams.Count()) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    if (s->RespOffset() < s->RespBuf().Length() || s->RemoteEndStream()) {
      PRInt32 before = mStreams.Count();
      DeliverStreamResponse(s);
      if (mStreams.Count() < before) {
        continue;
      }
    }
    ++i;
  }
  MaybeReclaimIfIdle();
  if (mOutputBuf.Length() > mOutputOffset && mConnection) {
    mConnection->ResumeSend();
  }
  if (mConnection) {
    return mConnection->ResumeRecv();
  }
  return NS_OK;
}

void
nsHttp2Session::CloseTransaction(nsAHttpTransaction *trans, nsresult reason)
{
  PRInt32 i;
  for (i = 0; i < mStreams.Count(); ++i) {
    nsHttp2Stream *s = NS_STATIC_CAST(nsHttp2Stream *, mStreams[i]);
    if (s->Transaction() == trans) {
      if (NS_FAILED(reason) && !mClosed) {
        nsHttp2Frame::WriteRstStream(mOutputBuf, s->StreamId(), NS_HTTP2_CANCEL);
        if (mConnection) {
          mConnection->ResumeSend();
        }
      }
      RemoveStream(s, reason);
      break;
    }
  }
  MaybeReclaimIfIdle();
}

void
nsHttp2Session::GetConnectionInfo(nsHttpConnectionInfo **ci)
{
  if (mConnection) {
    mConnection->GetConnectionInfo(ci);
  } else {
    *ci = nsnull;
  }
}

void
nsHttp2Session::GetSecurityInfo(nsISupports **secinfo)
{
  if (mConnection) {
    mConnection->GetSecurityInfo(secinfo);
  } else {
    *secinfo = nsnull;
  }
}

PRBool
nsHttp2Session::IsPersistent()
{
  return PR_TRUE;
}

PRBool
nsHttp2Session::IsReused()
{
  return mNextStreamId > 3;
}

nsresult
nsHttp2Session::PushBack(const char *data, PRUint32 length)
{
  return NS_ERROR_UNEXPECTED;
}
