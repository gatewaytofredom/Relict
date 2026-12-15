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
#include "nsIScriptContext.h"
#include "nsIScriptObjectPrincipal.h"
#include "nsString.h"
#include "nsDOMURL.h"
#include "nsDOMClassInfo.h"

/* RetroZilla (card 192): runtime-shared precompiled shim bytecode cache
   (nsRZShimScriptCache).  Each shim body is compiled at most once per
   JSRuntime via JS_CompileFunction and the resulting JSObject* is rooted
   on the runtime with JS_AddNamedRootRT so the GC cannot collect it.
   RZShimShutdown() removes the roots on XPCOM shutdown, before the
   runtime is destroyed. */
#define RZ_SHIM_CACHE_MAX 32

static struct RZShimCacheEntry {
  const RZShimDescriptor* desc;
  JSObject* fnObj;
} sShimCache[RZ_SHIM_CACHE_MAX];
static PRUint32 sShimCacheCount = 0;
static JSRuntime* sShimCacheRT = nsnull;

/* The declarative lazy-resolve table.  Each row names the shim id, the
   window globals that trigger it and the shim's install wrapper (which
   runs its RZShimDescriptor through nsRZShimScriptCache).  Function
   pointers are used instead of descriptor pointers because the descriptors
   live in other DSOs (content/, layout/) with hidden visibility. */
static const char* const kRZConsoleShimGlobals[] = { "console", nsnull };
static const char* const kRZPerformanceShimGlobals[] = { "performance", nsnull };
static const char* const kRZURLShimGlobals[] = { "URL", "URLSearchParams", nsnull };
static const char* const kRZEventShimGlobals[] = {
  "Event", "CustomEvent", "MouseEvent", "PointerEvent", "KeyboardEvent",
  "UIEvent", "FocusEvent", "InputEvent", "MessageEvent", "EventTarget", nsnull
};
static const char* const kRZBlobShimGlobals[] = { "Blob", "FileReader", "AbortController", "AbortSignal", nsnull };
static const char* const kRZFormDataShimGlobals[] = { "FormData", nsnull };
static const char* const kRZFetchShimGlobals[] = { "fetch", "Headers", "Request", "Response", nsnull };
static const char* const kRZMutationObserverShimGlobals[] = { "MutationObserver", nsnull };
static const char* const kRZObserversShimGlobals[] = { "ResizeObserver", "IntersectionObserver", nsnull };
static const char* const kRZCSSShimGlobals[] = { "CSS", nsnull };
static const char* const kRZMatchMediaShimGlobals[] = {
  "matchMedia", "MediaQueryList", nsnull
};
static const char* const kRZMessagingShimGlobals[] = {
  "postMessage", "MessageChannel", "MessagePort", nsnull
};
static const char* const kRZEncodingShimGlobals[] = {
  "TextEncoder", "TextDecoder", nsnull
};
static const char* const kRZIntlShimGlobals[] = {
  "Intl", nsnull
};
static const char* const kRZFileShimGlobals[] = {
  "File", "FileList", nsnull
};

static const RZShimResolveEntry gRZShimResolveTable[] = {
  { "rz-dom-console-shim", kRZConsoleShimGlobals,
    NS_ARRAY_LENGTH(kRZConsoleShimGlobals) - 1, RZInstallConsoleShim },
  { "rz-dom-performance-shim", kRZPerformanceShimGlobals,
    NS_ARRAY_LENGTH(kRZPerformanceShimGlobals) - 1, RZInstallPerformanceShim },
  { "rz-dom-url", kRZURLShimGlobals,
    NS_ARRAY_LENGTH(kRZURLShimGlobals) - 1, nsDOMURL::InstallBuiltins },
  { "rz-dom-event-builtins", kRZEventShimGlobals,
    NS_ARRAY_LENGTH(kRZEventShimGlobals) - 1, RZInstallEventBuiltins },
  { "rz-dom-blob-shims", kRZBlobShimGlobals,
    NS_ARRAY_LENGTH(kRZBlobShimGlobals) - 1, RZInstallBlobShims },
  { "rz-dom-formdata-shim", kRZFormDataShimGlobals,
    NS_ARRAY_LENGTH(kRZFormDataShimGlobals) - 1, RZInstallFormDataShim },
  { "rz-net-fetch-shims", kRZFetchShimGlobals,
    NS_ARRAY_LENGTH(kRZFetchShimGlobals) - 1, RZInstallFetchShims },
  { "rz-dom-mutationobserver-shim", kRZMutationObserverShimGlobals,
    NS_ARRAY_LENGTH(kRZMutationObserverShimGlobals) - 1, RZInstallMutationObserverShim },
  { "rz-dom-observers-shim", kRZObserversShimGlobals,
    NS_ARRAY_LENGTH(kRZObserversShimGlobals) - 1, RZInstallObserversShim },
  { "rz-dom-css-shim", kRZCSSShimGlobals,
    NS_ARRAY_LENGTH(kRZCSSShimGlobals) - 1, RZInstallCSSShim },
  { "rz-dom-matchmedia-shim", kRZMatchMediaShimGlobals,
    NS_ARRAY_LENGTH(kRZMatchMediaShimGlobals) - 1, RZInstallMatchMediaShim },
  { "rz-dom-messaging-shim", kRZMessagingShimGlobals,
    NS_ARRAY_LENGTH(kRZMessagingShimGlobals) - 1, RZInstallMessagingShim },
  { "rz-dom-encoding-shim", kRZEncodingShimGlobals,
    NS_ARRAY_LENGTH(kRZEncodingShimGlobals) - 1, RZInstallEncodingShim },
  { "rz-dom-intl-shim", kRZIntlShimGlobals,
    NS_ARRAY_LENGTH(kRZIntlShimGlobals) - 1, RZInstallIntlShim },
  { "rz-dom-file-shim", kRZFileShimGlobals,
    NS_ARRAY_LENGTH(kRZFileShimGlobals) - 1, RZInstallFileShim },
  { nsnull, nsnull, 0, nsnull }
};

static JSObject*
RZGetCachedShimFunction(JSContext* aCx, const RZShimDescriptor* aDesc,
                        JSObject* aGlobal)
{
  JSRuntime* rt = JS_GetRuntime(aCx);
  PRUint32 i;

  if (rt != sShimCacheRT) {
    /* New runtime (e.g. after a GC-triggered runtime swap): drop the old
       roots before they dangle. */
    RZShimShutdown();
    sShimCacheRT = rt;
  }

  for (i = 0; i < sShimCacheCount; i++) {
    if (sShimCache[i].desc == aDesc) {
      return sShimCache[i].fnObj;
    }
  }

  if (sShimCacheCount >= RZ_SHIM_CACHE_MAX || !aGlobal) {
    return nsnull;
  }

  /* Concatenate the chunks only when the shim is first compiled; pages
     that never touch this shim never pay for the concatenation either. */
  nsCAutoString src;
  for (i = 0; i < aDesc->numChunks; i++) {
    src.Append(aDesc->chunks[i]);
  }

  /* Compile the shim body as a function taking no arguments.  The body
     itself is an IIFE of the form (function(window){ ... })(this), so
     calling the compiled function with this == the window global runs
     the shim with win == the window global.  Compiling against aGlobal
     derives the window's principal, matching the page-script path. */
  JSFunction* fun = JS_CompileFunction(aCx, aGlobal, aDesc->id, 0, nsnull,
                                       src.get(), src.Length(),
                                       aDesc->fileName, 1);
  if (!fun) {
    return nsnull;
  }
  JSObject* fnObj = JS_GetFunctionObject(fun);
  if (!fnObj) {
    return nsnull;
  }

  sShimCache[sShimCacheCount].desc = aDesc;
  sShimCache[sShimCacheCount].fnObj = fnObj;
  JS_AddNamedRootRT(rt, &sShimCache[sShimCacheCount].fnObj, aDesc->id);
  sShimCacheCount++;

  return fnObj;
}

void
RZShimShutdown(void)
{
  PRUint32 i;
  for (i = 0; i < sShimCacheCount; i++) {
    if (sShimCacheRT) {
      JS_RemoveRootRT(sShimCacheRT, &sShimCache[i].fnObj);
    }
    sShimCache[i].desc = nsnull;
    sShimCache[i].fnObj = nsnull;
  }
  sShimCacheCount = 0;
  sShimCacheRT = nsnull;
}

/* RetroZilla (card 098): evaluate a shim script on a window global using
   the window's own script context and principal.  Plain JS_EvaluateScript
   from inside the resolve hook runs without principals and is rejected
   (or crashes), which is why the shims never took effect. */
PRBool
RZShimEvalOnWindow(nsGlobalWindow *aWin, JSObject *aGlobal,
                   const char *aScript, const char *aFileName)
{
  if (!aWin || !aGlobal || !aScript) {
    return PR_FALSE;
  }
  nsIScriptContext *scx = aWin->GetContextInternal();
  if (!scx || !scx->GetNativeContext()) {
    return PR_FALSE;
  }
  /* Pass a null principal so EvaluateString derives it from the global
     object (nsIScriptObjectPrincipal) — the same path page scripts use. */
  NS_ConvertUTF8toUTF16 src(aScript);
  PRBool is_undefined = PR_TRUE;
  nsresult rv = scx->EvaluateString(src, aGlobal, nsnull, aFileName, 0,
                                    nsnull, nsnull, &is_undefined);
  return NS_SUCCEEDED(rv) ? PR_TRUE : PR_FALSE;
}

/* RetroZilla (card 192): execute one shim on a window from its
   descriptor.  The shim body is compiled at most once per JSRuntime
   (nsRZShimScriptCache), cloned into this window's realm with
   JS_CloneFunctionObject and called with this == aGlobal on the window's
   own script context, so the resolve-hook path runs with the window's
   active principal. */
PRBool
RZRunShimDescriptor(nsGlobalWindow *aWin, JSObject *aGlobal,
                    const RZShimDescriptor *aDesc)
{
  if (!aWin || !aGlobal || !aDesc || !aDesc->chunks || !aDesc->numChunks) {
    return PR_FALSE;
  }
  nsIScriptContext *scx = aWin->GetContextInternal();
  if (!scx || !scx->GetNativeContext()) {
    return PR_FALSE;
  }
  JSContext *cx = (JSContext*) scx->GetNativeContext();

  JSObject *cached = RZGetCachedShimFunction(cx, aDesc, aGlobal);
  if (!cached) {
    return PR_FALSE;
  }

  /* Clone the cached function object into this realm (parented to the
     window global). */
  JSObject *fn = JS_CloneFunctionObject(cx, cached, aGlobal);
  if (!fn) {
    return PR_FALSE;
  }

  /* Execute the clone through the window's own script context so the call
     runs with the global's principal (the same path page scripts use, via
     nsIScriptObjectPrincipal) -- a bare JS_CallFunctionValue here runs
     without a subject principal and global lookups inside the shim
     (e.g. win.Element) silently fail.  The shim body is an IIFE of the
     form (function(window){ ... })(this), so calling the clone with
     this == the window global is enough. */
  jsval fval = OBJECT_TO_JSVAL(fn);
  /* RetroZilla (card 192): this define is done by the embedder, not by page
     script; suppress the AddProperty security check so shim installation
     also succeeds when it runs inside a script frame (e.g. a lazily
     resolved shim on an iframe appended by the page). */
  PRBool rzDoSecCheck = nsDOMClassInfo::sDoSecurityCheckInAddProperty;
  nsDOMClassInfo::sDoSecurityCheckInAddProperty = PR_FALSE;
  if (!JS_DefineProperty(cx, aGlobal, "__rzShimRun", fval, nsnull, nsnull, 0)) {
    nsDOMClassInfo::sDoSecurityCheckInAddProperty = rzDoSecCheck;
    return PR_FALSE;
  }
  NS_ConvertUTF8toUTF16 bootstrap(
    "try { __rzShimRun.call(window); } finally { delete window.__rzShimRun; }");
  PRBool is_undefined = PR_TRUE;
  nsresult rv = scx->EvaluateString(bootstrap, aGlobal, nsnull, aDesc->fileName,
                                    0, nsnull, nsnull, &is_undefined);
  nsDOMClassInfo::sDoSecurityCheckInAddProperty = rzDoSecCheck;
  return NS_SUCCEEDED(rv) ? PR_TRUE : PR_FALSE;
}

/* RetroZilla (card 192): lazy resolve hook for nsWindowSH::GlobalResolve.
   Looks aName up in the lazy shim table and, on first hit, executes the
   owning shim on this window. */
PRBool
RZResolveWindowShim(nsGlobalWindow *aWin, JSContext *aCx, JSObject *aGlobal,
                    const char *aName)
{
  PRUint32 i, j;
  if (!aWin || !aGlobal || !aName) {
    return PR_FALSE;
  }
  for (i = 0; gRZShimResolveTable[i].id; i++) {
    const RZShimResolveEntry *entry = &gRZShimResolveTable[i];
    for (j = 0; j < entry->numGlobals; j++) {
      if (entry->globals[j] && strcmp(entry->globals[j], aName) == 0) {
        return entry->install(aWin, aGlobal);
      }
    }
  }
  return PR_FALSE;
}

/* RetroZilla (card 098/192): install the eager window shims on a freshly
   loaded inner window.  Called from nsGlobalWindow::SetNewDocument, i.e.
   on the window's own context with the document principal, before any
   page script runs.  Card 192: only the tiny prototype patches stay
   eager (dataset factory, Element/DocumentFragment prototype helpers,
   innerText, the DOM misc Element patches and WebSocket); every
   constructor-style shim (console, performance, URL, CustomEvent, Blob,
   FormData, fetch, MutationObserver, Resize/IntersectionObserver,
   customElements) is resolved lazily on first global access.  The DOM
   tree helpers (ChildNode/ParentNode/ElementTraversal, outerHTML,
   Node.contains, NodeList iteration) and requestAnimationFrame are cheap
   prototype/window patches, so they are installed eagerly too. */
void
RZInstallWindowShims(nsGlobalWindow *aWin)
{
  if (!aWin || !aWin->GetGlobalJSObject()) {
    return;
  }
  JSObject *g = aWin->GetGlobalJSObject();
  {
    nsIScriptContext *fscx = aWin->GetContextInternal();
    JSContext *fcx = fscx ? (JSContext*) fscx->GetNativeContext() : nsnull;
    if (fcx) {
      RZDefineDatasetFactory(fcx, g);
    }
  }
  RZInstallWebSocketShim(aWin, g);
  /* The addEventListener options wrapper ({capture, once, passive}) is
     installed eagerly: pages call addEventListener directly on fresh
     windows without touching any constructor global first. */
  RZInstallEventShim(aWin, g);
  /* RetroZilla (card 192): WebComponents stays eager: attachShadow /
     shadowRoot (incl. declarative shadow DOM at parse time) are prototype
     patches that must exist before any script or parser upgrade runs. */
  RZInstallWebComponentsShim(aWin, g);
  RZInstallInnerTextShim(aWin, g);
  RZInstallDOMMiscShim(aWin, g);
  RZInstallDOMTreeShim(aWin, g);
  RZInstallRAFShim(aWin, g);
  RZInstallFileInputShim(aWin, g);
  RZInstallDOMShims(aWin, g);
}
