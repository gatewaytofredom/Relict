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

static const char* const kRZMessagingShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzMessagingInstalled) return;\n",
  "  win.__rzMessagingInstalled = true;\n",
  "  var doc = win.document;\n",
  "  function ownOrigin(){\n",
  "    try {\n",
  "      var l = win.location;\n",
  "      return l.protocol + '//' + l.host;\n",
  "    } catch (e) { return ''; }\n",
  "  }\n",
  "  function makeMsgEvent(data, origin, source){\n",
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
  "    return e;\n",
  "  }\n",
  "  function deliverToWindow(data, origin, source){\n",
  "    var ev = makeMsgEvent(data, origin, source);\n",
  "    try { win.dispatchEvent(ev); } catch (ex) {}\n",
  "    if (typeof win.onmessage === 'function'){\n",
  "      try { win.onmessage.call(win, ev); } catch (ex2) {}\n",
  "    }\n",
  "  }\n",
  "  win.postMessage = function(message, targetOrigin){\n",
  "    var origin = ownOrigin();\n",
  "    var to = (targetOrigin === undefined || targetOrigin === null)\n",
  "      ? '*' : String(targetOrigin);\n",
  "    if (to !== '*' && to !== '/' && to !== origin){\n",
  "      var err = new Error(\"Failed to execute 'postMessage': \" +\n",
  "        \"target origin '\" + to + \"' does not match recipient origin '\" +\n",
  "        origin + \"'\");\n",
  "      err.name = 'SyntaxError';\n",
  "      throw err;\n",
  "    }\n",
  "    win.setTimeout(function(){\n",
  "      deliverToWindow(message, origin, win);\n",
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
  return RZRunShimDescriptor(aWin, aGlobal, &gRZMessagingShimDescriptor);
}
