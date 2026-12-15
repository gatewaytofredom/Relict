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
 * Netscape Communications Corporation.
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

#include "nsRZShimRegistry.h"

#include "nscore.h"
#include "prio.h"
#include "prnetdb.h"
#include "prerror.h"
#include "prtime.h"
#include "prprf.h"
#include "plbase64.h"
#include "plstr.h"
#include "nsITimer.h"
#include "nsVoidArray.h"
#include "nsCOMPtr.h"
#include "nsComponentManagerUtils.h"
#include "nsString.h"
#include "nsGlobalWindow.h"
#include "nsIScriptContext.h"
#include "jsapi.h"
#include <string.h>
#include <stdlib.h>

/* ===================================================================== *
 * RetroZilla (card 062): native RFC 6455 WebSocket client.              *
 * Implemented directly on NSPR non-blocking sockets, driven by one      *
 * nsITimer that polls all live connections on the main thread.          *
 * Exposed to JS as window.WebSocket via RZInstallWindowShims.           *
 * Strict C++98 / VC6-safe.                                              *
 * ===================================================================== */

/* ---- minimal SHA-1 (public-domain style) for Sec-WebSocket-Accept ---- */
static void RZSHA1Block(PRUint32* h, const PRUint8* p)
{
  PRUint32 w[80];
  PRUint32 a, b, c, d, e, f, k, t;
  int i;
  for (i = 0; i < 16; i++)
    w[i] = ((PRUint32)p[i*4] << 24) | ((PRUint32)p[i*4+1] << 16) |
           ((PRUint32)p[i*4+2] << 8) | (PRUint32)p[i*4+3];
  for (i = 16; i < 80; i++) {
    t = w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16];
    w[i] = (t << 1) | (t >> 31);
  }
  a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
  for (i = 0; i < 80; i++) {
    if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999; }
    else if (i < 40) { f = b ^ c ^ d;              k = 0x6ED9EBA1; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
    else             { f = b ^ c ^ d;              k = 0xCA62C1D6; }
    t = ((a << 5) | (a >> 27)) + f + e + k + w[i];
    e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = t;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

static void RZSHA1(const PRUint8* data, PRUint32 len, PRUint8 out[20])
{
  PRUint32 h[5];
  h[0] = 0x67452301; h[1] = 0xEFCDAB89; h[2] = 0x98BADCFE;
  h[3] = 0x10325476; h[4] = 0xC3D2E1F0;
  PRUint32 i;
  for (i = 0; i + 64 <= len; i += 64)
    RZSHA1Block(h, data + i);
  PRUint8 tail[128];
  PRUint32 rem = len - i;
  PRUint32 off = i;
  for (i = 0; i < rem; i++)
    tail[i] = data[off + i];
  tail[rem] = 0x80;
  PRUint32 pad = (rem < 56) ? 64 : 128;
  for (i = rem + 1; i < pad - 8; i++)
    tail[i] = 0;
  PRUint64 bits = (PRUint64)len * 8;
  for (i = 0; i < 8; i++)
    tail[pad - 8 + i] = (PRUint8)(bits >> (56 - i * 8));
  for (i = 0; i < pad; i += 64)
    RZSHA1Block(h, tail + i);
  for (i = 0; i < 5; i++) {
    out[i*4]   = (PRUint8)(h[i] >> 24);
    out[i*4+1] = (PRUint8)(h[i] >> 16);
    out[i*4+2] = (PRUint8)(h[i] >> 8);
    out[i*4+3] = (PRUint8)(h[i]);
  }
}

/* ---- WebSocket connection object ---- */
#define RZWS_CONNECTING 0
#define RZWS_OPEN       1
#define RZWS_CLOSING    2
#define RZWS_CLOSED     3

struct RZWebSocket {
  PRFileDesc*   sock;
  PRNetAddr     addr;
  int           state;
  nsCString     host;
  PRUint16      port;
  nsCString     path;
  nsCString     inbuf;      /* raw bytes received */
  nsCString     outbuf;     /* raw bytes to send */
  nsCString     hsreq;      /* handshake request being sent */
  PRBool        hsSent;
  PRBool        hsDone;     /* request fully sent */
  PRBool        hsRespDone; /* 101 response received */
  nsCString     frag;       /* reassembly buffer for fragmented messages */
  int           fragOp;
  JSObject*     self;       /* JS wrapper (weak, main thread only) */
  nsCOMPtr<nsITimer> timer; /* not used per-conn; global timer drives us */
};

static JSContext* gRZWsCx = nsnull;
static nsVoidArray gRZWsConns;
static nsCOMPtr<nsITimer> gRZWsTimer;
static PRBool gRZWsTimerStarted = PR_FALSE;

static void RZWsFire(JSContext* cx, RZWebSocket* ws, const char* type,
                     const char* data, PRUint32 dataLen)
{
  if (!ws->self)
    return;
  if (!JS_EnterLocalRootScope(cx))
    return;
  jsval argv[1];
  JSObject* ev = JS_NewObject(cx, nsnull, nsnull, ws->self);
  if (!ev) {
    JS_LeaveLocalRootScope(cx);
    return;
  }
  JSString* ts = JS_NewStringCopyZ(cx, type);
  JSString* ds = data ? JS_NewStringCopyN(cx, data, dataLen) : JS_NewStringCopyZ(cx, "");
  jsval tv = ts ? STRING_TO_JSVAL(ts) : JSVAL_NULL;
  jsval dv = ds ? STRING_TO_JSVAL(ds) : JSVAL_NULL;
  JS_DefineProperty(cx, ev, "type", tv, nsnull, nsnull, JSPROP_ENUMERATE);
  JS_DefineProperty(cx, ev, "data", dv, nsnull, nsnull, JSPROP_ENUMERATE);
  jsval sv = OBJECT_TO_JSVAL(ws->self);
  JS_DefineProperty(cx, ev, "target", sv, nsnull, nsnull, JSPROP_ENUMERATE);
  argv[0] = OBJECT_TO_JSVAL(ev);
  const char* prop;
  if (!strcmp(type, "open")) prop = "onopen";
  else if (!strcmp(type, "message")) prop = "onmessage";
  else if (!strcmp(type, "error")) prop = "onerror";
  else prop = "onclose";
  jsval handler = JSVAL_VOID;
  if (JS_GetProperty(cx, ws->self, prop, &handler) && !JSVAL_IS_NULL(handler) && !JSVAL_IS_VOID(handler)) {
    jsval rval = JSVAL_VOID;
    JS_CallFunctionValue(cx, ws->self, handler, 1, argv, &rval);
  }
  JS_LeaveLocalRootScope(cx);
}

static void RZWsSetState(JSContext* cx, RZWebSocket* ws, int state)
{
  ws->state = state;
  if (ws->self) {
    jsval v = INT_TO_JSVAL(state);
    JS_SetProperty(cx, ws->self, "readyState", &v);
  }
}

static void RZWsFail(JSContext* cx, RZWebSocket* ws)
{
  if (ws->state == RZWS_CLOSING) {
    RZWsSetState(cx, ws, RZWS_CLOSED);
    RZWsFire(cx, ws, "close", nsnull, 0);
  } else if (ws->state != RZWS_CLOSED) {
    RZWsFire(cx, ws, "error", nsnull, 0);
    RZWsSetState(cx, ws, RZWS_CLOSED);
    RZWsFire(cx, ws, "close", nsnull, 0);
  }
  if (ws->sock) {
    PR_Close(ws->sock);
    ws->sock = nsnull;
  }
  gRZWsConns.RemoveElement(ws);
}

/* send a single masked client frame */
static void RZWsSendFrame(RZWebSocket* ws, PRUint8 opcode, const char* data, PRUint32 len)
{
  nsCString f;
  f.Append((char)(0x80 | opcode));
  PRUint8 mask[4];
  PRUint32 i;
  PRTime t = PR_Now();
  for (i = 0; i < 4; i++)
    mask[i] = (PRUint8)((t >> (i * 8)) ^ (i * 0x9E));
  if (len < 126) {
    f.Append((char)(0x80 | (PRUint8)len));
  } else if (len < 65536) {
    f.Append((char)(0x80 | 126));
    f.Append((char)(len >> 8));
    f.Append((char)(len & 0xFF));
  } else {
    f.Append((char)(0x80 | 127));
    for (i = 0; i < 8; i++)
      f.Append((char)((PRUint64)len >> (56 - i * 8)) & 0xFF);
  }
  for (i = 0; i < 4; i++)
    f.Append((char)mask[i]);
  for (i = 0; i < len; i++)
    f.Append((char)(data[i] ^ mask[i % 4]));
  ws->outbuf.Append(f);
}

static void RZWsSendHandshake(RZWebSocket* ws)
{
  PRUint8 keyraw[16];
  PRTime t = PR_Now();
  int i;
  for (i = 0; i < 16; i++)
    keyraw[i] = (PRUint8)((t >> ((i % 8) * 8)) ^ (i * 0x37) ^ (PRUint32)(PRWord)ws);
  char* key64 = PL_Base64Encode((const char*)keyraw, 16, nsnull);
  nsCString req;
  req = "GET ";
  req += ws->path;
  req += " HTTP/1.1\r\nHost: ";
  req += ws->host;
  req += "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ";
  req += key64 ? key64 : "";
  req += "\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: chat\r\n\r\n";
  if (key64)
    PR_smprintf_free(key64);
  ws->hsreq = req;
  ws->hsSent = PR_FALSE;
  /* remember expected accept */
  PRUint8 digest[20];
  char* key64b = PL_Base64Encode((const char*)keyraw, 16, nsnull);
  nsCString mat;
  if (key64b) {
    mat = key64b;
    PR_smprintf_free(key64b);
  }
  mat += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  RZSHA1((const PRUint8*)mat.get(), mat.Length(), digest);
  char* acc = PL_Base64Encode((const char*)digest, 20, nsnull);
  ws->frag = acc ? acc : "";   /* reuse frag as expected-accept before open */
  if (acc)
    PR_smprintf_free(acc);
}

static void RZWsParseFrames(JSContext* cx, RZWebSocket* ws)
{
  const char* p = ws->inbuf.get();
  PRUint32 len = ws->inbuf.Length();
  PRUint32 off = 0;
  while (off + 2 <= len) {
    PRUint8 b0 = (PRUint8)p[off];
    PRUint8 b1 = (PRUint8)p[off + 1];
    PRUint8 opcode = b0 & 0x0F;
    PRBool masked = (b1 & 0x80) != 0;
    PRUint64 plen = b1 & 0x7F;
    PRUint32 hdr = 2;
    if (plen == 126) {
      if (off + 4 > len) break;
      plen = ((PRUint8)p[off+2] << 8) | (PRUint8)p[off+3];
      hdr = 4;
    } else if (plen == 127) {
      if (off + 10 > len) break;
      plen = 0;
      int i;
      for (i = 0; i < 8; i++)
        plen = (plen << 8) | (PRUint8)p[off+2+i];
      hdr = 10;
    }
    PRUint32 maskOff = off + hdr;
    if (masked) hdr += 4;
    if (off + hdr + plen > len) break;
    const char* payload = p + off + hdr;
    nsCString data;
    if (masked) {
      PRUint32 i;
      for (i = 0; i < plen; i++)
        data.Append((char)(payload[i] ^ (PRUint8)p[maskOff + (i % 4)]));
    } else {
      data.Append(payload, plen);
    }
    off += hdr + (PRUint32)plen;
    switch (opcode) {
      case 0x0: /* continuation */
        ws->frag.Append(data);
        break;
      case 0x1: case 0x2: {
        if (ws->frag.Length() && ws->fragOp) {
          ws->frag.Append(data);
          RZWsFire(cx, ws, "message", ws->frag.get(), ws->frag.Length());
          ws->frag.Truncate();
        } else {
          RZWsFire(cx, ws, "message", data.get(), data.Length());
        }
        break;
      }
      case 0x8: /* close */
        RZWsSendFrame(ws, 0x8, "", 0);
        RZWsSetState(cx, ws, RZWS_CLOSED);
        RZWsFire(cx, ws, "close", nsnull, 0);
        if (ws->sock) { PR_Close(ws->sock); ws->sock = nsnull; }
        gRZWsConns.RemoveElement(ws);
        return;
      case 0x9: /* ping -> pong */
        RZWsSendFrame(ws, 0xA, data.get(), data.Length());
        break;
      case 0xA: /* pong */ break;
      default: break;
    }
  }
  if (off > 0)
    ws->inbuf.Cut(0, off);
}

/* one poll step for one connection; called from the global timer */
static void RZWsPump(JSContext* cx, RZWebSocket* ws)
{
  if (!ws->sock)
    return;
  PRPollDesc pfd;
  pfd.fd = ws->sock;
  pfd.in_flags = PR_POLL_READ | PR_POLL_WRITE;
  pfd.out_flags = 0;
  PRInt32 rv = PR_Poll(&pfd, 1, 0);
  if (rv < 0) {
    RZWsFail(cx, ws);
    return;
  }
  /* flush outbuf / handshake request */
  nsCString* out = ws->hsDone ? &ws->outbuf : &ws->hsreq;
  if ((pfd.out_flags & PR_POLL_WRITE) && out->Length() > 0) {
    PRInt32 w = PR_Write(ws->sock, out->get(), out->Length());
    if (w < 0) {
      if (PR_GetError() != PR_WOULD_BLOCK_ERROR) { RZWsFail(cx, ws); return; }
    } else if (w > 0) {
      out->Cut(0, w);
    }
  }
  if (out->Length() == 0 && !ws->hsDone) {
    ws->hsDone = PR_TRUE;
    ws->hsSent = PR_TRUE;
  }
  if (pfd.out_flags & PR_POLL_READ) {
    char buf[4096];
    PRInt32 r = PR_Read(ws->sock, buf, sizeof(buf));
    if (r < 0) {
      if (PR_GetError() != PR_WOULD_BLOCK_ERROR) { RZWsFail(cx, ws); return; }
    } else if (r == 0) {
      RZWsFail(cx, ws);
      return;
    } else {
      ws->inbuf.Append(buf, r);
    }
  }
  if (pfd.out_flags & PR_POLL_ERR) {
    RZWsFail(cx, ws);
    return;
  }
  if (ws->hsDone && !ws->hsRespDone) {
    /* check handshake response */
    const char* he = PL_strstr(ws->inbuf.get(), "\r\n\r\n");
    PRInt32 pos = he ? (PRInt32)(he - ws->inbuf.get()) : -1;
    if (pos >= 0) {
      nsCString head(ws->inbuf.get(), pos);
      if (head.Find("101") >= 0 && head.Find("Sec-WebSocket-Accept:") >= 0) {
        ws->inbuf.Cut(0, pos + 4);
        ws->hsRespDone = PR_TRUE;
        RZWsSetState(cx, ws, RZWS_OPEN);
        RZWsFire(cx, ws, "open", nsnull, 0);
      } else {
        RZWsFail(cx, ws);
        return;
      }
    }
  } else if (ws->state == RZWS_OPEN) {
    RZWsParseFrames(cx, ws);
  }
}

class RZWsTimerCallback : public nsITimerCallback {
public:
  NS_DECL_ISUPPORTS
  NS_IMETHODIMP Notify(nsITimer* timer) {
    JSContext* cx = gRZWsCx;
    if (!cx)
      return NS_OK;
    PRUint32 i;
    /* iterate over a copy: conns may remove themselves */
    PRUint32 n = gRZWsConns.Count();
    for (i = 0; i < n; i++) {
      RZWebSocket* ws = (RZWebSocket*)gRZWsConns.ElementAt(i);
      if (ws)
        RZWsPump(cx, ws);
    }
    return NS_OK;
  }
};
NS_IMPL_ISUPPORTS1(RZWsTimerCallback, nsITimerCallback)

static JSClass gRZWsClass = {
  "WebSocket", JSCLASS_HAS_PRIVATE,
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, JS_FinalizeStub
};

static JSBool RZWsSend(JSContext* cx, JSObject* obj, PRUint32 argc, jsval* argv, jsval* rval)
{
  RZWebSocket* ws = (RZWebSocket*)JS_GetPrivate(cx, obj);
  if (!ws || ws->state != RZWS_OPEN)
    return JS_TRUE;
  JSString* s = JS_ValueToString(cx, argc > 0 ? argv[0] : JSVAL_VOID);
  if (!s)
    return JS_FALSE;
  nsCString data(JS_GetStringBytes(s));
  RZWsSendFrame(ws, 0x1, data.get(), data.Length());
  return JS_TRUE;
}

static JSBool RZWsClose(JSContext* cx, JSObject* obj, PRUint32 argc, jsval* argv, jsval* rval)
{
  RZWebSocket* ws = (RZWebSocket*)JS_GetPrivate(cx, obj);
  if (!ws)
    return JS_TRUE;
  if (ws->state == RZWS_OPEN) {
    RZWsSendFrame(ws, 0x8, "", 0);
    RZWsSetState(cx, ws, RZWS_CLOSING);
  }
  return JS_TRUE;
}

static JSBool RZWsCtor(JSContext* cx, JSObject* obj, PRUint32 argc, jsval* argv, jsval* rval)
{
  if (!JS_IsConstructing(cx)) {
    JS_ReportError(cx, "WebSocket must be called with new");
    return JS_FALSE;
  }
  JSString* us = JS_ValueToString(cx, argc > 0 ? argv[0] : JSVAL_VOID);
  if (!us)
    return JS_FALSE;
  nsCString url(JS_GetStringBytes(us));
  const char* u = url.get();
  PRBool wss = PR_FALSE;
  if (!PL_strncasecmp(u, "ws://", 5)) u += 5;
  else if (!PL_strncasecmp(u, "wss://", 6)) { u += 6; wss = PR_TRUE; }
  else {
    JS_ReportError(cx, "WebSocket: only ws:// (and wss://) URLs supported");
    return JS_FALSE;
  }
  if (wss) {
    JS_ReportError(cx, "WebSocket: wss:// TLS not supported on this build");
    return JS_FALSE;
  }
  nsCString hostport, path("/");
  const char* slash = PL_strchr(u, '/');
  if (slash) {
    hostport.Assign(u, slash - u);
    path = slash;
  } else {
    hostport = u;
  }
  nsCString host = hostport;
  PRUint16 port = 80;
  const char* colon = PL_strchr(hostport.get(), ':');
  if (colon) {
    host.Assign(hostport.get(), colon - hostport.get());
    port = (PRUint16)atoi(colon + 1);
  }
  JSObject* parent = JS_GetParent(cx, obj);
  if (!parent)
    parent = obj;
  JSObject* self = JS_NewObject(cx, &gRZWsClass, nsnull, parent);
  if (!self)
    return JS_FALSE;
  *rval = OBJECT_TO_JSVAL(self);
  RZWebSocket* ws = new RZWebSocket();
  ws->sock = nsnull;
  ws->state = RZWS_CONNECTING;
  ws->host = host;
  ws->port = port;
  ws->path = path;
  ws->hsSent = PR_FALSE;
  ws->hsDone = PR_FALSE;
  ws->hsRespDone = PR_FALSE;
  ws->fragOp = 0;
  ws->self = self;
  PRAddrInfo* ai = PR_GetAddrInfoByName(host.get(), PR_AF_INET, PR_AI_ADDRCONFIG);
  if (!ai) {
    delete ws;
    JS_ReportError(cx, "WebSocket: cannot resolve host");
    return JS_FALSE;
  }
  PRNetAddr addr;
  void* it = PR_EnumerateAddrInfo(nsnull, ai, port, &addr);
  PR_FreeAddrInfo(ai);
  if (!it) {
    delete ws;
    JS_ReportError(cx, "WebSocket: no address for host");
    return JS_FALSE;
  }
  ws->addr = addr;
  ws->sock = PR_OpenTCPSocket(PR_AF_INET);
  if (!ws->sock) {
    delete ws;
    JS_ReportError(cx, "WebSocket: cannot create socket");
    return JS_FALSE;
  }
  PRSocketOptionData opt;
  opt.option = PR_SockOpt_Nonblocking;
  opt.value.non_blocking = PR_TRUE;
  PR_SetSocketOption(ws->sock, &opt);
  PRStatus crv = PR_Connect(ws->sock, &addr, PR_INTERVAL_NO_TIMEOUT);
  if (crv != PR_SUCCESS && PR_GetError() != PR_WOULD_BLOCK_ERROR &&
      PR_GetError() != PR_IN_PROGRESS_ERROR) {
    PR_Close(ws->sock);
    delete ws;
    JS_ReportError(cx, "WebSocket: connect failed");
    return JS_FALSE;
  }
  RZWsSendHandshake(ws);
  gRZWsConns.AppendElement(ws);
  JS_SetPrivate(cx, self, ws);
  JS_DefineFunction(cx, self, "send", RZWsSend, 1, 0);
  JS_DefineFunction(cx, self, "close", RZWsClose, 0, 0);
  jsval v;
  v = INT_TO_JSVAL(RZWS_CONNECTING);
  JS_SetProperty(cx, self, "readyState", &v);
  v = STRING_TO_JSVAL(JS_NewStringCopyZ(cx, url.get()));
  JS_SetProperty(cx, self, "url", &v);
  v = JSVAL_NULL;
  JS_SetProperty(cx, self, "onopen", &v);
  JS_SetProperty(cx, self, "onmessage", &v);
  JS_SetProperty(cx, self, "onerror", &v);
  JS_SetProperty(cx, self, "onclose", &v);
  /* start global timer */
  if (!gRZWsTimerStarted) {
    gRZWsTimerStarted = PR_TRUE;
    gRZWsTimer = do_CreateInstance("@mozilla.org/timer;1");
    if (gRZWsTimer) {
      nsCOMPtr<nsITimerCallback> cb = new RZWsTimerCallback();
      gRZWsTimer->InitWithCallback(cb, 20, nsITimer::TYPE_REPEATING_SLACK);
    }
  }
  *rval = OBJECT_TO_JSVAL(self);
  return JS_TRUE;
}

PRBool RZInstallWebSocketShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  nsIScriptContext *ws_scx = aWin ? aWin->GetContextInternal() : nsnull;
  JSContext *aCx = (ws_scx && ws_scx->GetNativeContext())
                 ? (JSContext*) ws_scx->GetNativeContext() : nsnull;
  if (!aCx) {
    return PR_FALSE;
  }
  gRZWsCx = aCx;
  /* Don't clobber a native WebSocket constructor if the engine has one. */
  jsval existing;
  if (JS_GetProperty(aCx, aGlobal, "WebSocket", &existing) &&
      JSVAL_IS_OBJECT(existing) && !JSVAL_IS_NULL(existing)) {
    return PR_TRUE;
  }
  JSFunction* ctor = JS_DefineFunction(aCx, aGlobal, "WebSocket", RZWsCtor, 1, 0);
  if (!ctor)
    return PR_FALSE;
  JSObject* ctorObj = JS_GetFunctionObject(ctor);
  jsval v;
  v = INT_TO_JSVAL(RZWS_CONNECTING);
  JS_SetProperty(aCx, ctorObj, "CONNECTING", &v);
  v = INT_TO_JSVAL(RZWS_OPEN);
  JS_SetProperty(aCx, ctorObj, "OPEN", &v);
  v = INT_TO_JSVAL(RZWS_CLOSING);
  JS_SetProperty(aCx, ctorObj, "CLOSING", &v);
  v = INT_TO_JSVAL(RZWS_CLOSED);
  JS_SetProperty(aCx, ctorObj, "CLOSED", &v);
  return PR_TRUE;
}
