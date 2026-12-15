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

#ifndef nsRZShimRegistry_h___
#define nsRZShimRegistry_h___

#include "nscore.h"
#include "prtypes.h"
#include "jsapi.h"

class nsGlobalWindow;

/* RetroZilla (card 192): a declarative description of one window shim.
   The JS body is stored as an array of small string chunks (each chunk is
   strictly under VC6's 2,048-byte single-literal limit, target <= 1,800
   bytes) so the source can live in one place without C2026 violations.
   The shim body is wrapped in (function(window){ ... }) by the script
   cache and compiled at most once per JSRuntime; per window it is only
   cloned and executed lazily, on first access of one of its globals. */
#define RZ_SHIM_FLAG_LAZY 0x1  /* resolve lazily via nsWindowSH::GlobalResolve */

/* This tree predates NS_ARRAY_LENGTH in nscore.h; provide a C++98-safe
   fallback for the descriptor tables. */
#ifndef NS_ARRAY_LENGTH
#define NS_ARRAY_LENGTH(a) (sizeof(a) / sizeof((a)[0]))
#endif

typedef struct RZShimDescriptor {
  const char* id;               /* unique shim id, also the JS function name */
  const char* fileName;         /* filename reported to the JS engine */
  const char* const* chunks;    /* JS source chunks, concatenated in order */
  PRUint32 numChunks;
  const char* const* globals;   /* window globals this shim installs */
  PRUint32 numGlobals;
  PRUint32 flags;
} RZShimDescriptor;

/* RetroZilla (card 098): evaluate a shim script on a window global using
   the window's own script context and principal.  Plain JS_EvaluateScript
   from inside the resolve hook runs without principals and is rejected
   (or crashes), which is why the shims never took effect. */
PRBool RZShimEvalOnWindow(nsGlobalWindow* aWin, JSObject* aGlobal,
                          const char* aScript, const char* aFileName);

/* RetroZilla (card 192): run one shim from its descriptor.  The chunks are
   compiled once per JSRuntime into nsRZShimScriptCache (a rooted
   JSObject*), then cloned into aGlobal's realm with JS_CloneFunctionObject
   and executed under the window's active nsIScriptContext.  Idempotent:
   the shim bodies guard themselves with per-window flags. */
PRBool RZRunShimDescriptor(nsGlobalWindow* aWin, JSObject* aGlobal,
                           const RZShimDescriptor* aDesc);

/* RetroZilla (card 192): lazy resolve hook called from
   nsWindowSH::GlobalResolve.  If aName is a global provided by a lazy shim
   that has not run on this window yet, the shim is executed now and
   PR_TRUE is returned.  Pages that never touch the name pay 0 bytes and
   0 ms for that shim. */
PRBool RZResolveWindowShim(nsGlobalWindow* aWin, JSContext* aCx,
                           JSObject* aGlobal, const char* aName);

/* RetroZilla (card 192): drop all cached shim function roots.  Called on
   XPCOM shutdown before the JS runtime is destroyed. */
void RZShimShutdown(void);

/* RetroZilla (card 098): install the eager window shims on a freshly
   loaded inner window.  Called from nsGlobalWindow::SetNewDocument, i.e.
   on the window's own context with the document principal, before any
   page script runs.  Card 192: only the tiny prototype patches (dataset,
   insertAdjacentHTML, the lazy attachShadow trigger, innerText and the
   other Element/DocumentFragment prototype helpers) are installed here;
   every constructor-style shim resolves lazily on first access. */
void RZInstallWindowShims(nsGlobalWindow* aWin);

/* RetroZilla (card 155): defined in dom/src/base/shims/nsRZConsoleShim.cpp */
PRBool RZInstallConsoleShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 156): defined in dom/src/base/shims/nsRZPerformanceShim.cpp */
PRBool RZInstallPerformanceShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 062): defined in dom/src/base/shims/nsRZWebSocketShim.cpp */
PRBool RZInstallWebSocketShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 091): defined in dom/src/base/shims/nsRZWebComponentsShim.cpp */
PRBool RZInstallWebComponentsShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 157): defined in dom/src/base/shims/nsRZInnerTextShim.cpp */
PRBool RZInstallInnerTextShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 154): defined in dom/src/base/shims/nsRZDOMMiscShim.cpp */
PRBool RZInstallDOMMiscShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZDOMMiscShim.cpp: the eager ChildNode /
   ParentNode / ElementTraversal / insertAdjacent / outerHTML /
   Node.contains / NodeList-iteration prototype patches
   (RZInstallDOMTreeShim), gated by the retrozilla.dom.tree.enabled pref. */
PRBool RZInstallDOMTreeShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZRAFShim.cpp: the eager
   requestAnimationFrame / cancelAnimationFrame window globals
   (RZInstallRAFShim), gated by the retrozilla.dom.raf.enabled pref. */
PRBool RZInstallRAFShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 052): defined in content/html/content/src/nsGenericHTMLElement.cpp */
PRBool RZInstallDOMShims(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 053): defined in content/base/src/nsDOMBlob.cpp / nsDOMFormData.cpp */
PRBool RZInstallBlobShims(nsGlobalWindow* aWin, JSObject* aGlobal);
PRBool RZInstallFormDataShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 054): defined in content/base/src/nsDOMMutationObserver.cpp */
PRBool RZInstallMutationObserverShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 055): defined in layout/base/nsDOMObservers.cpp */
PRBool RZInstallObserversShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 061): defined in content/base/src/nsDOMFetchTypes.cpp */
PRBool RZInstallFetchShims(nsGlobalWindow* aWin, JSObject* aGlobal);

PRBool RZInstallCSSShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZEventShim.cpp: the eager
   addEventListener/removeEventListener/dispatchEvent options wrapper
   (RZInstallEventShim) and the lazy event constructor / EventTarget
   builtins (RZInstallEventBuiltins). */
PRBool RZInstallEventShim(nsGlobalWindow* aWin, JSObject* aGlobal);
PRBool RZInstallEventBuiltins(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZMatchMediaShim.cpp: the lazy
   window.matchMedia / MediaQueryList builtin (RZInstallMatchMediaShim),
   gated by the retrozilla.dom.matchmedia.enabled pref. */
PRBool RZInstallMatchMediaShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZMessageChannelShim.cpp: the lazy
   window.postMessage / MessageChannel / MessagePort builtins
   (RZInstallMessagingShim), gated by the retrozilla.dom.messaging.enabled
   pref. */
PRBool RZInstallMessagingShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZEncodingShim.cpp: the lazy
   window.TextEncoder / TextDecoder UTF-8 codecs over Uint8Array
   (RZInstallEncodingShim), gated by the retrozilla.dom.encoding.enabled
   pref. */
PRBool RZInstallEncodingShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZIntlShim.cpp: the lazy window.Intl
   DateTimeFormat / NumberFormat / Collator builtins (RZInstallIntlShim),
   gated by the retrozilla.dom.intl.enabled pref. */
PRBool RZInstallIntlShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* Defined in dom/src/base/shims/nsRZFileShim.cpp: the eager
   HTMLInputElement.prototype.files getter/setter (RZInstallFileInputShim)
   and lazy window.File / FileList builtins (RZInstallFileShim), gated by
   the retrozilla.dom.file.enabled pref. */
PRBool RZInstallFileInputShim(nsGlobalWindow* aWin, JSObject* aGlobal);
PRBool RZInstallFileShim(nsGlobalWindow* aWin, JSObject* aGlobal);

/* RetroZilla (card 098): defined in content/base/src/nsRZDataset.cpp */
nsresult RZDefineDatasetFactory(JSContext* aCx, JSObject* aGlobal);

/* RetroZilla (card 192): one row of the lazy-resolve table kept in
   nsRZShimRegistry.cpp.  Each shim file owns its full RZShimDescriptor
   (with the chunked JS source) and exposes the thin RZInstall* wrapper
   below; the table maps trigger global names to that wrapper, so no
   cross-DSO data symbols are referenced (the shim descriptors live in
   content/, layout/ and dom/ DSOs with hidden visibility). */
typedef struct RZShimResolveEntry {
  const char* id;
  const char* const* globals;   /* window globals that trigger this shim */
  PRUint32 numGlobals;
  PRBool (*install)(nsGlobalWindow* aWin, JSObject* aGlobal);
} RZShimResolveEntry;

#endif /* nsRZShimRegistry_h___ */
