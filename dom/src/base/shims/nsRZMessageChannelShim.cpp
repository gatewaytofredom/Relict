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

#include "nsGlobalWindow.h"
#include "nsContentUtils.h"
#include "nsIScriptGlobalObject.h"
#include "nsIScriptContext.h"
#include "nsIScriptObjectPrincipal.h"
#include "nsIPrincipal.h"
#include "nsIURI.h"
#include "nsIJARURI.h"
#include "nsJSUtils.h"
#include "nsIDOMWindow.h"
#include "nsPIDOMWindow.h"
#include "nsIXPConnect.h"
#include "jsdbgapi.h"

/* RetroZilla: window.postMessage, MessageChannel and MessagePort.
   Gecko 1.8 has none of these, so this lazy shim installs:
   - window.postMessage(message, targetOrigin): enforces targetOrigin
     against the window's own origin (protocol + '//' + host); '*' and '/'
     always deliver, a mismatching origin throws a SyntaxError and delivers
     nothing.  Delivery is asynchronous (a 0 ms timeout) and dispatches a
     real 'message' event through window.dispatchEvent, so the event
     carries data / origin / source / lastEventId as expandos on a genuine
     nsIDOMEvent and reaches listeners registered with
     window.addEventListener('message', ...) or window.onmessage.
   - MessageChannel / MessagePort: port1.postMessage(msg) queues an
     asynchronous 'message' event on the other port; ports support
     onmessage, addEventListener / removeEventListener / dispatchEvent,
     start() and close().
   Strict ES3 syntax for SpiderMonkey 1.7, and every JS string literal
   stays strictly under VC6 SP5's 2,048-byte single literal limit (C2026),
   target <= 1,800 bytes per chunk. */

/* The negative-control proof run switches the shim off with this pref. */
#define RZ_MESSAGING_SHIM_PREF "retrozilla.dom.messaging.enabled"

static PRBool
RZMessagingShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_MESSAGING_SHIM_PREF, PR_TRUE);
}

/* Return { source: <caller outer Window>, origin: <caller origin> } by
   walking past postMessage's own JS frame to the caller's scripted frame. */
static JSBool
RZGetCallerInfo(JSContext* cx, JSObject* obj, uintN argc,
                jsval* argv, jsval* rval)
{
  JSStackFrame* fp = nsnull;
  JSStackFrame* firstScripted = nsnull;
  JSStackFrame* callerScripted = nsnull;
  while ((fp = ::JS_FrameIterator(cx, &fp)) != nsnull) {
    if (!::JS_GetFrameScript(cx, fp)) {
      continue;
    }
    if (!firstScripted) {
      firstScripted = fp;
    } else {
      callerScripted = fp;
      break;
    }
  }

  JSStackFrame* targetFrame = callerScripted ? callerScripted : firstScripted;
  nsIScriptGlobalObject* sgo = nsnull;
  if (targetFrame) {
    JSObject* scope = ::JS_GetFrameScopeChain(cx, targetFrame);
    if (scope) {
      sgo = nsJSUtils::GetStaticScriptGlobal(cx, scope);
    }
  }
  if (!sgo) {
    sgo = nsJSUtils::GetDynamicScriptGlobal(cx);
  }

  JSObject* res = ::JS_NewObject(cx, nsnull, nsnull, nsnull);
  if (!res) {
    return JS_FALSE;
  }
  *rval = OBJECT_TO_JSVAL(res);

  nsCAutoString originStr;
  originStr.AssignLiteral("null");

  if (sgo) {
    nsCOMPtr<nsPIDOMWindow> pwin = do_QueryInterface(sgo);
    nsIDOMWindow* outerWin = pwin ? pwin->GetOuterWindow() : nsnull;
    if (outerWin) {
      nsCOMPtr<nsIXPConnectJSObjectHolder> holder;
      nsresult rv = nsContentUtils::XPConnect()->WrapNative(
        cx, obj, outerWin, NS_GET_IID(nsIDOMWindow), getter_AddRefs(holder));
      if (NS_SUCCEEDED(rv) && holder) {
        JSObject* winObj = nsnull;
        holder->GetJSObject(&winObj);
        if (winObj) {
          jsval srcVal = OBJECT_TO_JSVAL(winObj);
          ::JS_SetProperty(cx, res, "source", &srcVal);
        }
      }
    }

    nsCOMPtr<nsIScriptObjectPrincipal> sop = do_QueryInterface(sgo);
    nsIPrincipal* prin = sop ? sop->GetPrincipal() : nsnull;
    if (prin) {
      nsCOMPtr<nsIURI> uri;
      prin->GetURI(getter_AddRefs(uri));
      if (uri) {
        nsCOMPtr<nsIJARURI> jarURI = do_QueryInterface(uri);
        if (jarURI) {
          nsCOMPtr<nsIURI> inner;
          if (NS_SUCCEEDED(jarURI->GetJARFile(getter_AddRefs(inner))) && inner) {
            uri = inner;
          }
        }
        nsCAutoString scheme, hostPort;
        if (NS_SUCCEEDED(uri->GetScheme(scheme)) &&
            NS_SUCCEEDED(uri->GetHostPort(hostPort)) &&
            !hostPort.IsEmpty() &&
            !scheme.EqualsLiteral("file")) {
          originStr = scheme + NS_LITERAL_CSTRING("://") + hostPort;
        }
      }
    }
  }

  JSString* originJSStr =
    ::JS_NewStringCopyN(cx, originStr.get(), originStr.Length());
  if (!originJSStr) {
    return JS_FALSE;
  }
  jsval originVal = STRING_TO_JSVAL(originJSStr);
  ::JS_SetProperty(cx, res, "origin", &originVal);
  return JS_TRUE;
}

static const char* const kRZMessagingShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzMessagingInstalled) return;\n",
  "  win.__rzMessagingInstalled = true;\n",
  "  var doc = win.document;\n",
  "  function ownOrigin(){\n",
  "    try {\n",
  "      var l = win.location;\n",
  "      if (l.origin) return l.origin;\n",
  "      if (!l.host) return 'null';\n",
  "      return l.protocol + '//' + l.host;\n",
  "    } catch (e) { return 'null'; }\n",
  "  }\n",
  "  function cloneForTarget(val, seen){\n",
  "    if (val === null || val === undefined) return val;\n",
  "    var t = typeof val;\n",
  "    if (t !== 'object') return val;\n",
  "    var tag = '';\n",
  "    try { tag = Object.prototype.toString.call(val); } catch (e) {}\n",
  "    if (tag === '[object Date]'){\n",
  "      return new win.Date(val.getTime());\n",
  "    }\n",
  "    if (tag === '[object RegExp]'){\n",
  "      var fl = (val.global ? 'g' : '') +\n",
  "        (val.ignoreCase ? 'i' : '') + (val.multiline ? 'm' : '');\n",
  "      return new win.RegExp(val.source, fl);\n",
  "    }\n",
  "    for (var i = 0; i < seen.length; i++){\n",
  "      if (seen[i].src === val) return seen[i].dst;\n",
  "    }\n",
  "    if (tag === '[object Array]'){\n",
  "      var arr = new win.Array();\n",
  "      seen.push({ src: val, dst: arr });\n",
  "      for (var j = 0; j < val.length; j++){\n",
  "        arr[j] = cloneForTarget(val[j], seen);\n",
  "      }\n",
  "      return arr;\n",
  "    }\n",
  "    var out = new win.Object();\n",
  "    seen.push({ src: val, dst: out });\n",
  "    for (var k in val){\n",
  "      if (Object.prototype.hasOwnProperty.call(val, k)){\n",
  "        out[k] = cloneForTarget(val[k], seen);\n",
  "      }\n",
  "    }\n",
  "    return out;\n",
  "  }\n",
  "  function makeMsgEvent(data, origin, source, ports){\n",
  "    var e;\n",
  "    try {\n",
  "      e = doc.createEvent('Events');\n",
  "      e.initEvent('message', false, false);\n",
  "    } catch (ex) {\n",
  "      e = { type: 'message' };\n",
  "    }\n",
  "    try { e.data = data; } catch (x) {}\n",
  "    try { e.origin = origin; } catch (x2) {}\n",
  "    try { e.source = source; } catch (x3) {}\n",
  "    try { e.lastEventId = ''; } catch (x4) {}\n",
  "    try { e.ports = ports || []; } catch (x5) {}\n",
  "    return e;\n",
  "  }\n",
  "  function deliverToWindow(data, origin, source, ports){\n",
  "    var ev = makeMsgEvent(data, origin, source, ports);\n",
  "    try { win.dispatchEvent(ev); } catch (ex) {}\n",
  "    if (typeof win.onmessage === 'function'){\n",
  "      try { win.onmessage.call(win, ev); } catch (ex2) {}\n",
  "    }\n",
  "  }\n",
  "  win.postMessage = function(message, targetOrigin, transfer){\n",
  "    var info = win.__rzCallerInfo ? win.__rzCallerInfo() : null;\n",
  "    var recipientOrigin = ownOrigin();\n",
  "    var callerOrigin = (info && info.origin) ? info.origin : recipientOrigin;\n",
  "    var callerSource = (info && info.source) ? info.source : win;\n",
  "    var to = (targetOrigin === undefined || targetOrigin === null)\n",
  "      ? '*' : String(targetOrigin);\n",
  "    if (to === '/'){\n",
  "      if (callerOrigin !== recipientOrigin){\n",
  "        var errS = new Error(\"Failed to execute 'postMessage': \" +\n",
  "          \"target origin '/' does not match recipient origin '\" +\n",
  "          recipientOrigin + \"'\");\n",
  "        errS.name = 'SyntaxError';\n",
  "        throw errS;\n",
  "      }\n",
  "    } else if (to !== '*' && to !== recipientOrigin){\n",
  "      var err = new Error(\"Failed to execute 'postMessage': \" +\n",
  "        \"target origin '\" + to + \"' does not match recipient origin '\" +\n",
  "        recipientOrigin + \"'\");\n",
  "      err.name = 'SyntaxError';\n",
  "      throw err;\n",
  "    }\n",
  "    var cloned = cloneForTarget(message, []);\n",
  "    var ports = new win.Array();\n",
  "    if (transfer && typeof transfer.length === 'number'){\n",
  "      for (var i = 0; i < transfer.length; i++){\n",
  "        ports.push(transfer[i]);\n",
  "      }\n",
  "    }\n",
  "    win.setTimeout(function(){\n",
  "      deliverToWindow(cloned, callerOrigin, callerSource, ports);\n",
  "    }, 0);\n",
  "  };\n",
  "  function RZMessagePort(){\n",
  "    this.__rzOther = null;\n",
  "    this.__rzClosed = false;\n",
  "    this.__rzListeners = [];\n",
  "    this.onmessage = null;\n",
  "  }\n",
  "  RZMessagePort.prototype.__rzHas = function(cb){\n",
  "    var L = this.__rzListeners;\n",
  "    for (var i = 0; i < L.length; i++){ if (L[i] === cb) return true; }\n",
  "    return false;\n",
  "  };\n",
  "  RZMessagePort.prototype.addEventListener = function(type, cb){\n",
  "    if (type === 'message' && typeof cb === 'function' &&\n",
  "        !this.__rzHas(cb))\n",
  "      this.__rzListeners.push(cb);\n",
  "  };\n",
  "  RZMessagePort.prototype.removeEventListener = function(type, cb){\n",
  "    if (type !== 'message') return;\n",
  "    var L = this.__rzListeners;\n",
  "    for (var i = 0; i < L.length; i++){\n",
  "      if (L[i] === cb){ L.splice(i, 1); return; }\n",
  "    }\n",
  "  };\n",
  "  RZMessagePort.prototype.__rzDeliver = function(data, sourcePort){\n",
  "    if (this.__rzClosed) return;\n",
  "    var ev = makeMsgEvent(data, '', sourcePort);\n",
  "    try { ev.target = this; } catch (x) {}\n",
  "    var L = this.__rzListeners.slice(0);\n",
  "    for (var i = 0; i < L.length; i++){\n",
  "      try { L[i].call(this, ev); } catch (ex) {}\n",
  "    }\n",
  "    if (typeof this.onmessage === 'function'){\n",
  "      try { this.onmessage.call(this, ev); } catch (ex2) {}\n",
  "    }\n",
  "  };\n",
  "  RZMessagePort.prototype.dispatchEvent = function(ev){\n",
  "    if (ev && ev.type === 'message') this.__rzDeliver(ev.data, ev.source);\n",
  "    return true;\n",
  "  };\n",
  "  RZMessagePort.prototype.postMessage = function(message){\n",
  "    if (this.__rzClosed || !this.__rzOther) return;\n",
  "    var other = this.__rzOther;\n",
  "    var self = this;\n",
  "    win.setTimeout(function(){ other.__rzDeliver(message, self); }, 0);\n",
  "  };\n",
  "  RZMessagePort.prototype.start = function(){};\n",
  "  RZMessagePort.prototype.close = function(){\n",
  "    this.__rzClosed = true;\n",
  "    this.__rzListeners = [];\n",
  "    this.onmessage = null;\n",
  "  };\n",
  "  function RZMessageChannel(){\n",
  "    var p1 = new RZMessagePort();\n",
  "    var p2 = new RZMessagePort();\n",
  "    p1.__rzOther = p2;\n",
  "    p2.__rzOther = p1;\n",
  "    this.port1 = p1;\n",
  "    this.port2 = p2;\n",
  "  }\n",
  "  win.MessageChannel = RZMessageChannel;\n",
  "  win.MessagePort = RZMessagePort;\n",
  "})(this);\n",
};

static const char* const kRZMessagingShimGlobals[] = {
  "postMessage",
  "MessageChannel",
  "MessagePort",
  nsnull
};

const RZShimDescriptor gRZMessagingShimDescriptor = {
  "rz-dom-messaging-shim",
  "rz-dom-messaging-shim.js",
  kRZMessagingShimChunks,
  NS_ARRAY_LENGTH(kRZMessagingShimChunks),
  kRZMessagingShimGlobals,
  NS_ARRAY_LENGTH(kRZMessagingShimGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

/* Lazy entry point: install postMessage / MessageChannel / MessagePort on
   first access of any of those globals. */
PRBool
RZInstallMessagingShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZMessagingShimPrefEnabled()) {
    return PR_FALSE;
  }
  if (!aWin || !aGlobal) {
    return PR_FALSE;
  }
  nsIScriptContext* scx = aWin->GetContextInternal();
  if (scx && scx->GetNativeContext()) {
    JSContext* cx = (JSContext*)scx->GetNativeContext();
    ::JS_DefineFunction(cx, aGlobal, "__rzCallerInfo", RZGetCallerInfo, 0, 0);
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZMessagingShimDescriptor);
}
