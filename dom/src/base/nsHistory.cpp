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
 * The Original Code is mozilla.org code.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   Travis Bogard <travis@netscape.com>
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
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

#include "nsCOMPtr.h"
#include "nscore.h"
#include "nsHistory.h"
#include "nsIDOMWindowInternal.h"
#include "nsPIDOMWindow.h"
#include "nsIScriptGlobalObject.h"
#include "nsIDOMDocument.h"
#include "nsIDocument.h"
#include "nsIPresShell.h"
#include "nsPresContext.h"
#include "nsIDocShell.h"
#include "nsIDocShellTreeItem.h"
#include "nsIWebNavigation.h"
#include "nsIHistoryEntry.h"
#include "nsISHistoryInternal.h"
#include "nsISHEntry.h"
#include "nsIURI.h"
#include "nsIIOService.h"
#include "nsNetCID.h"
#include "nsDOMError.h"
#include "nsIPrefBranch.h"
#include "nsIPrefService.h"
#include "nsIXPConnect.h"
#include "nsIDOMDocumentEvent.h"
#include "nsIDOMEvent.h"
#include "nsIDOMEventTarget.h"
#include "nsIServiceManager.h"
#include "nsIInterfaceRequestorUtils.h"
#include "nsXPIDLString.h"
#include "nsReadableUtils.h"
#include "nsDOMClassInfo.h"
#include "nsContentUtils.h"
#include "nsDataHashtable.h"
#include "nsHashKeys.h"
#include "nsCRT.h"
#include "jsapi.h"

// Per-entry state values installed by pushState/replaceState. Keyed by
// nsISHEntry pointer; each slot roots its jsval on the JS runtime so the
// state object survives GC between traversals.
struct RZStateSlot {
  jsval mVal;
};

static nsDataHashtable<nsVoidPtrHashKey, RZStateSlot*> gRZEntryStates;
static PRBool gRZEntryStatesReady = PR_FALSE;

static nsresult
RZEnsureStateTable()
{
  if (!gRZEntryStatesReady) {
    if (!gRZEntryStates.Init())
      return NS_ERROR_OUT_OF_MEMORY;
    gRZEntryStatesReady = PR_TRUE;
  }
  return NS_OK;
}

// Compare scheme, host and port so a pushState URL must stay on the
// origin of the current document.
static PRBool
RZURIsSameOrigin(nsIURI *aURI1, nsIURI *aURI2)
{
  nsCAutoString scheme1, scheme2, host1, host2;
  PRInt32 port1 = -1, port2 = -1;

  aURI1->GetScheme(scheme1);
  aURI2->GetScheme(scheme2);
  aURI1->GetHost(host1);
  aURI2->GetHost(host2);
  aURI1->GetPort(&port1);
  aURI2->GetPort(&port2);

  return port1 == port2 &&
         nsCRT::strcasecmp(scheme1.get(), scheme2.get()) == 0 &&
         nsCRT::strcasecmp(host1.get(), host2.get()) == 0;
}

//
//  History class implementation 
//
nsHistory::nsHistory(nsIDocShell* aDocShell) : mDocShell(aDocShell)
{
}

nsHistory::~nsHistory()
{
}


// QueryInterface implementation for nsHistory
NS_INTERFACE_MAP_BEGIN(nsHistory)
  NS_INTERFACE_MAP_ENTRY_AMBIGUOUS(nsISupports, nsIDOMHistory)
  NS_INTERFACE_MAP_ENTRY(nsIDOMHistory)
  NS_INTERFACE_MAP_ENTRY(nsIDOMNSHistory)
  NS_DOM_INTERFACE_MAP_ENTRY_CLASSINFO(History)
NS_INTERFACE_MAP_END


NS_IMPL_ADDREF(nsHistory)
NS_IMPL_RELEASE(nsHistory)


void
nsHistory::SetDocShell(nsIDocShell *aDocShell)
{
  mDocShell = aDocShell; // Weak Reference
}

NS_IMETHODIMP
nsHistory::GetLength(PRInt32* aLength)
{
  nsCOMPtr<nsISHistory>   sHistory;

  // Get session History from docshell
  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);
  return sHistory->GetCount(aLength);
}

NS_IMETHODIMP
nsHistory::GetCurrent(nsAString& aCurrent)
{
  PRInt32 curIndex=0;
  nsCAutoString curURL;
  nsCOMPtr<nsISHistory> sHistory;

  // Get SessionHistory from docshell
  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  // Get the current index at session History
  sHistory->GetIndex(&curIndex);
  nsCOMPtr<nsIHistoryEntry> curEntry;
  nsCOMPtr<nsIURI>     uri;

  // Get the SH entry for the current index
  sHistory->GetEntryAtIndex(curIndex, PR_FALSE, getter_AddRefs(curEntry));
  NS_ENSURE_TRUE(curEntry, NS_ERROR_FAILURE);

  // Get the URI for the current entry
  curEntry->GetURI(getter_AddRefs(uri));
  NS_ENSURE_TRUE(uri, NS_ERROR_FAILURE);
  uri->GetSpec(curURL);
  CopyUTF8toUTF16(curURL, aCurrent);

  return NS_OK;
}

NS_IMETHODIMP
nsHistory::GetPrevious(nsAString& aPrevious)
{
  PRInt32 curIndex;
  nsCAutoString prevURL;
  nsCOMPtr<nsISHistory>  sHistory;

  // Get session History from docshell
  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  // Get the current index at session History
  sHistory->GetIndex(&curIndex);
  nsCOMPtr<nsIHistoryEntry> prevEntry;
  nsCOMPtr<nsIURI>     uri;

  // Get the previous SH entry
  sHistory->GetEntryAtIndex((curIndex-1), PR_FALSE, getter_AddRefs(prevEntry));
  NS_ENSURE_TRUE(prevEntry, NS_ERROR_FAILURE);

  // Get the URI for the previous entry
  prevEntry->GetURI(getter_AddRefs(uri));
  NS_ENSURE_TRUE(uri, NS_ERROR_FAILURE);
  uri->GetSpec(prevURL);
  CopyUTF8toUTF16(prevURL, aPrevious);

  return NS_OK;
}

NS_IMETHODIMP
nsHistory::GetNext(nsAString& aNext)
{
  PRInt32 curIndex;
  nsCAutoString nextURL;
  nsCOMPtr<nsISHistory>  sHistory;

  // Get session History from docshell
  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  // Get the current index at session History
  sHistory->GetIndex(&curIndex);
  nsCOMPtr<nsIHistoryEntry> nextEntry;
  nsCOMPtr<nsIURI>     uri;

  // Get the next SH entry
  sHistory->GetEntryAtIndex((curIndex+1), PR_FALSE, getter_AddRefs(nextEntry));
  NS_ENSURE_TRUE(nextEntry, NS_ERROR_FAILURE);

  // Get the URI for the next entry
  nextEntry->GetURI(getter_AddRefs(uri));
  NS_ENSURE_TRUE(uri, NS_ERROR_FAILURE);
  uri->GetSpec(nextURL); 
  CopyUTF8toUTF16(nextURL, aNext);

  return NS_OK;
}

// Move the session history index to a pushState-created entry without
// starting a document load: just point the index at the entry and update
// the docshell URI so location (and the URL bar) follow along.
nsresult
nsHistory::TraversePushStateEntry(PRInt32 aIndex)
{
  nsCOMPtr<nsISHistory> sHistory;
  nsresult rv = GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  nsCOMPtr<nsIHistoryEntry> entry;
  rv = sHistory->GetEntryAtIndex(aIndex, PR_TRUE, getter_AddRefs(entry));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(entry, NS_ERROR_FAILURE);

  nsCOMPtr<nsISHEntry> shEntry(do_QueryInterface(entry));
  nsCOMPtr<nsIURI> uri;
  if (shEntry)
    shEntry->GetURI(getter_AddRefs(uri));
  if (uri) {
    nsCOMPtr<nsIDocShell> docShell(do_QueryInterface(mDocShell));
    if (docShell)
      docShell->SetCurrentURI(uri);
  }

  FirePopStateForIndex(aIndex);
  return NS_OK;
}

// True when the entry was created by pushState/replaceState (it carries a
// state slot), so traversals to/from it must not reload the document.
static PRBool
RZEntryIsPushState(nsISHistory *aSHistory, PRInt32 aIndex)
{
  nsCOMPtr<nsIHistoryEntry> entry;
  if (NS_FAILED(aSHistory->GetEntryAtIndex(aIndex, PR_FALSE, getter_AddRefs(entry))) || !entry)
    return PR_FALSE;
  nsCOMPtr<nsISHEntry> shEntry(do_QueryInterface(entry));
  if (!shEntry)
    return PR_FALSE;
  RZEnsureStateTable();
  RZStateSlot *slot = nsnull;
  if (gRZEntryStates.Get(shEntry, &slot) && slot)
    return PR_TRUE;
  return PR_FALSE;
}

NS_IMETHODIMP
nsHistory::Back()
{
  nsCOMPtr<nsISHistory>  sHistory;

  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  PRInt32 curIndex = 0;
  nsresult rv = sHistory->GetIndex(&curIndex);
  NS_ENSURE_SUCCESS(rv, rv);

  if (curIndex > 0) {
    if (RZEntryIsPushState(sHistory, curIndex) ||
        RZEntryIsPushState(sHistory, curIndex - 1)) {
      // Both sides are pushState entries of the same document: traverse
      // in place, no reload.
      return TraversePushStateEntry(curIndex - 1);
    }
  }

  //QI SHistory to WebNavigation
  nsCOMPtr<nsIWebNavigation> webNav(do_QueryInterface(sHistory));
  NS_ENSURE_TRUE(webNav, NS_ERROR_FAILURE);
  rv = webNav->GoBack();
  if (NS_SUCCEEDED(rv) && curIndex > 0)
    FirePopStateForIndex(curIndex - 1);

  return NS_OK;
}

NS_IMETHODIMP
nsHistory::Forward()
{
  nsCOMPtr<nsISHistory>  sHistory;

  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  PRInt32 curIndex = 0;
  PRInt32 count = 0;
  nsresult rv = sHistory->GetIndex(&curIndex);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = sHistory->GetCount(&count);
  NS_ENSURE_SUCCESS(rv, rv);

  if (curIndex + 1 < count) {
    if (RZEntryIsPushState(sHistory, curIndex) ||
        RZEntryIsPushState(sHistory, curIndex + 1)) {
      return TraversePushStateEntry(curIndex + 1);
    }
  }

  //QI SHistory to WebNavigation
  nsCOMPtr<nsIWebNavigation> webNav(do_QueryInterface(sHistory));
  NS_ENSURE_TRUE(webNav, NS_ERROR_FAILURE);
  rv = webNav->GoForward();
  if (NS_SUCCEEDED(rv) && curIndex + 1 < count)
    FirePopStateForIndex(curIndex + 1);

  return NS_OK;
}

NS_IMETHODIMP
nsHistory::Go(PRInt32 aDelta)
{
  nsCOMPtr<nsISHistory> session_history;

  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(session_history));
  NS_ENSURE_TRUE(session_history, NS_ERROR_FAILURE);

  // QI SHistory to nsIWebNavigation
  nsCOMPtr<nsIWebNavigation> webnav(do_QueryInterface(session_history));
  NS_ENSURE_TRUE(webnav, NS_ERROR_FAILURE);

  PRInt32 curIndex=-1;
  PRInt32 len = 0;
  nsresult rv = session_history->GetIndex(&curIndex);  
  rv = session_history->GetCount(&len);
  
  PRInt32 index = curIndex + aDelta;
  if (index > -1  &&  index < len) {
    if (RZEntryIsPushState(session_history, curIndex) ||
        RZEntryIsPushState(session_history, index)) {
      TraversePushStateEntry(index);
      return NS_OK;
    }
    webnav->GotoIndex(index);
    if (index != curIndex)
      FirePopStateForIndex(index);
  }
  // We always want to return a NS_OK, since returning errors
  // from GotoIndex() can lead to exceptions and a possible leak
  // of history length
  return NS_OK;
}

NS_IMETHODIMP
nsHistory::Go()
{
  nsCOMPtr<nsIXPCNativeCallContext> ncc;
  nsresult rv = nsContentUtils::XPConnect()->
    GetCurrentNativeCallContext(getter_AddRefs(ncc));
  NS_ENSURE_SUCCESS(rv, rv);

  if (!ncc)
    return NS_ERROR_NOT_AVAILABLE;

  PRUint32 argc;
  ncc->GetArgc(&argc);

  PRInt32 delta = 0;

  if (argc > 0) {
    jsval *argv = nsnull;

    ncc->GetArgvPtr(&argv);
    NS_ENSURE_TRUE(argv, NS_ERROR_UNEXPECTED);

    if (!JSVAL_IS_INT(argv[0])) {
      // Not an index, don't do anything.

      return NS_OK;
    }

    delta = JSVAL_TO_INT(argv[0]);
  }

  if (delta == 0) {
    nsCOMPtr<nsPIDOMWindow> window(do_GetInterface(mDocShell));

    if (window && window->IsHandlingResizeEvent()) {
      // history.go(0) (aka location.reload()) was called on a window
      // that is handling a resize event. Sites do this since Netscape
      // 4.x needed it, but we don't, and it's a horrible experience
      // for nothing.  In stead of reloading the page, just clear
      // style data and reflow the page since some sites may use this
      // trick to work around gecko reflow bugs, and this should have
      // the same effect.

      nsCOMPtr<nsIDocument> doc =
        do_QueryInterface(window->GetExtantDocument());

      nsIPresShell *shell;
      nsPresContext *pcx;
      if (doc && (shell = doc->GetShellAt(0)) &&
          (pcx = shell->GetPresContext())) {
        pcx->ClearStyleDataAndReflow();
      }

      return NS_OK;
    }
  }

  return Go(delta);
}

NS_IMETHODIMP
nsHistory::Item(PRUint32 aIndex, nsAString& aReturn)
{
  aReturn.Truncate();

  nsresult rv = NS_OK;
  nsCOMPtr<nsISHistory>  session_history;

  GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(session_history));
  NS_ENSURE_TRUE(session_history, NS_ERROR_FAILURE);

 	nsCOMPtr<nsIHistoryEntry> sh_entry;
 	nsCOMPtr<nsIURI> uri;

  rv = session_history->GetEntryAtIndex(aIndex, PR_FALSE,
                                        getter_AddRefs(sh_entry));

  if (sh_entry) {
    rv = sh_entry->GetURI(getter_AddRefs(uri));
  }

  if (uri) {
    nsCAutoString urlCString;
    rv = uri->GetSpec(urlCString);

    CopyUTF8toUTF16(urlCString, aReturn);
  }

  return rv;
}

nsresult
nsHistory::GetSessionHistoryFromDocShell(nsIDocShell * aDocShell,
                                         nsISHistory ** aReturn)
{

  NS_ENSURE_TRUE(aDocShell, NS_ERROR_FAILURE);
  /* The docshell we have may or may not be
   * the root docshell. So, get a handle to
   * SH from the root docshell
   */

  // QI mDocShell to nsIDocShellTreeItem
  nsCOMPtr<nsIDocShellTreeItem> dsTreeItem(do_QueryInterface(mDocShell));
  NS_ENSURE_TRUE(dsTreeItem, NS_ERROR_FAILURE);

  // Get the root DocShell from it
  nsCOMPtr<nsIDocShellTreeItem> root;
  dsTreeItem->GetSameTypeRootTreeItem(getter_AddRefs(root));
  NS_ENSURE_TRUE(root, NS_ERROR_FAILURE);

  //QI root to nsIWebNavigation
  nsCOMPtr<nsIWebNavigation>   webNav(do_QueryInterface(root));
  NS_ENSURE_TRUE(webNav, NS_ERROR_FAILURE);

  //Get  SH from nsIWebNavigation
  return webNav->GetSessionHistory(aReturn);

}

//*****************************************************************************
// nsHistory: HTML5 session history API (state, pushState, replaceState,
// popstate)
//*****************************************************************************

PRBool
nsHistory::PushStateEnabled()
{
  PRBool enabled = PR_TRUE;
  nsCOMPtr<nsIPrefBranch> prefs(do_GetService(NS_PREFSERVICE_CONTRACTID));
  if (prefs) {
    if (NS_FAILED(prefs->GetBoolPref("dom.history.pushstate.enabled",
                                     &enabled)))
      enabled = PR_TRUE;
  }
  return enabled;
}

nsresult
nsHistory::GetScriptContext(nsIScriptContext **aScx)
{
  NS_ENSURE_ARG_POINTER(aScx);
  *aScx = nsnull;

  nsCOMPtr<nsPIDOMWindow> window(do_GetInterface(mDocShell));
  NS_ENSURE_TRUE(window, NS_ERROR_FAILURE);
  nsCOMPtr<nsIScriptGlobalObject> sgo(do_QueryInterface(window));
  NS_ENSURE_TRUE(sgo, NS_ERROR_FAILURE);
  nsIScriptContext *scx = sgo->GetContext();
  NS_ENSURE_TRUE(scx, NS_ERROR_FAILURE);
  NS_ADDREF(*aScx = scx);
  return NS_OK;
}

nsresult
nsHistory::ParseStateArgs(jsval *aDataVal, nsAString &aUrl)
{
  NS_ENSURE_ARG_POINTER(aDataVal);
  *aDataVal = JSVAL_NULL;
  aUrl.Truncate();

  nsCOMPtr<nsIXPCNativeCallContext> ncc;
  nsresult rv = nsContentUtils::XPConnect()->
    GetCurrentNativeCallContext(getter_AddRefs(ncc));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(ncc, NS_ERROR_NOT_AVAILABLE);

  PRUint32 argc = 0;
  rv = ncc->GetArgc(&argc);
  NS_ENSURE_SUCCESS(rv, rv);
  if (argc < 1)
    return NS_ERROR_XPC_NOT_ENOUGH_ARGS;

  jsval *argv = nsnull;
  rv = ncc->GetArgvPtr(&argv);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(argv, NS_ERROR_UNEXPECTED);

  // First argument: the state object (any JS value).
  *aDataVal = argv[0];

  // Optional third argument: the URL to display.
  if (argc >= 3 && JSVAL_IS_STRING(argv[2])) {
    JSString *str = JSVAL_TO_STRING(argv[2]);
    const jschar *chars = JS_GetStringChars(str);
    if (chars)
      aUrl.Assign(NS_REINTERPRET_CAST(const PRUnichar *, chars));
  }
  return NS_OK;
}

nsresult
nsHistory::GetCurrentSHEntry(nsISHEntry **aEntry)
{
  NS_ENSURE_ARG_POINTER(aEntry);
  *aEntry = nsnull;

  nsCOMPtr<nsISHistory> sHistory;
  nsresult rv = GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  PRInt32 index = 0;
  rv = sHistory->GetIndex(&index);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIHistoryEntry> entry;
  rv = sHistory->GetEntryAtIndex(index, PR_FALSE, getter_AddRefs(entry));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(entry, NS_ERROR_FAILURE);

  return CallQueryInterface(entry, aEntry);
}

nsresult
nsHistory::ResolveStateURL(const nsAString &aUrl, nsIURI **aOut)
{
  NS_ENSURE_ARG_POINTER(aOut);
  *aOut = nsnull;

  // Resolve against the document base URI when available, otherwise
  // against the current URI of the docshell.
  nsCOMPtr<nsIURI> base;
  nsCOMPtr<nsPIDOMWindow> window(do_GetInterface(mDocShell));
  if (window) {
    nsCOMPtr<nsIDOMDocument> domDoc;
    nsresult rv = window->GetDocument(getter_AddRefs(domDoc));
    if (NS_SUCCEEDED(rv)) {
      nsCOMPtr<nsIDocument> doc(do_QueryInterface(domDoc));
      if (doc) {
        nsIURI *baseURI = doc->GetBaseURI();
        if (baseURI)
          base = baseURI;
      }
    }
  }
  if (!base) {
    nsCOMPtr<nsIWebNavigation> webNav(do_QueryInterface(mDocShell));
    NS_ENSURE_TRUE(webNav, NS_ERROR_FAILURE);
    nsresult rv = webNav->GetCurrentURI(getter_AddRefs(base));
    NS_ENSURE_SUCCESS(rv, rv);
  }
  NS_ENSURE_TRUE(base, NS_ERROR_FAILURE);

  // No URL argument keeps the current URL.
  if (aUrl.IsEmpty())
    return base->Clone(aOut);

  nsCOMPtr<nsIIOService> ioService(do_GetService(NS_IOSERVICE_CONTRACTID));
  NS_ENSURE_TRUE(ioService, NS_ERROR_FAILURE);

  nsCAutoString spec;
  spec.Assign(NS_ConvertUTF16toUTF8(aUrl));
  return ioService->NewURI(spec, nsnull, base, aOut);
}

nsresult
nsHistory::SetStateForEntry(nsISHEntry *aEntry, jsval aVal)
{
  NS_ENSURE_ARG(aEntry);
  nsresult rv = RZEnsureStateTable();
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIScriptContext> scx;
  rv = GetScriptContext(getter_AddRefs(scx));
  NS_ENSURE_SUCCESS(rv, rv);
  JSContext *cx = NS_STATIC_CAST(JSContext *, scx->GetNativeContext());
  NS_ENSURE_TRUE(cx, NS_ERROR_FAILURE);
  JSRuntime *rt = JS_GetRuntime(cx);

  RZStateSlot *old = nsnull;
  if (gRZEntryStates.Get(aEntry, &old) && old) {
    if (JSVAL_IS_GCTHING(old->mVal))
      JS_RemoveRootRT(rt, &old->mVal);
    delete old;
  }

  RZStateSlot *slot = new RZStateSlot;
  if (!slot)
    return NS_ERROR_OUT_OF_MEMORY;
  slot->mVal = aVal;
  if (JSVAL_IS_GCTHING(aVal) && !JS_AddNamedRootRT(rt, &slot->mVal,
                                                   "rz-history-state")) {
    delete slot;
    return NS_ERROR_OUT_OF_MEMORY;
  }
  gRZEntryStates.Put(aEntry, slot);
  return NS_OK;
}

nsresult
nsHistory::GetStateForEntry(nsISHEntry *aEntry, jsval *aVal)
{
  NS_ENSURE_ARG_POINTER(aVal);
  *aVal = JSVAL_NULL;
  if (!aEntry)
    return NS_OK;

  nsresult rv = RZEnsureStateTable();
  NS_ENSURE_SUCCESS(rv, rv);

  RZStateSlot *slot = nsnull;
  if (gRZEntryStates.Get(aEntry, &slot) && slot)
    *aVal = slot->mVal;
  return NS_OK;
}

// Keep the script-visible history.state property in sync. A plain expando
// on the wrapper is used because this XPConnect cannot double-wrap plain
// JS objects back out of an nsIVariant attribute.
nsresult
nsHistory::SetStateExpando(jsval aVal)
{
  nsCOMPtr<nsIScriptContext> scx;
  nsresult rv = GetScriptContext(getter_AddRefs(scx));
  NS_ENSURE_SUCCESS(rv, rv);
  JSContext *cx = NS_STATIC_CAST(JSContext *, scx->GetNativeContext());
  NS_ENSURE_TRUE(cx, NS_ERROR_FAILURE);
  nsCOMPtr<nsPIDOMWindow> window(do_GetInterface(mDocShell));
  NS_ENSURE_TRUE(window, NS_ERROR_FAILURE);
  nsCOMPtr<nsIScriptGlobalObject> sgo(do_QueryInterface(window));
  NS_ENSURE_TRUE(sgo, NS_ERROR_FAILURE);
  JSObject *global = sgo->GetGlobalJSObject();
  NS_ENSURE_TRUE(global, NS_ERROR_FAILURE);

  nsCOMPtr<nsIXPConnectJSObjectHolder> holder;
  rv = nsContentUtils::XPConnect()->WrapNative(cx, global,
                                               NS_STATIC_CAST(nsIDOMHistory*, this),
                                               NS_GET_IID(nsIDOMHistory),
                                               getter_AddRefs(holder));
  NS_ENSURE_SUCCESS(rv, rv);
  JSObject *histObj = nsnull;
  if (holder)
    holder->GetJSObject(&histObj);
  if (!histObj)
    return NS_ERROR_FAILURE;

  JS_DefineProperty(cx, histObj, "state", aVal, nsnull, nsnull,
                    JSPROP_ENUMERATE);
  return NS_OK;
}

nsresult
nsHistory::FirePopStateForIndex(PRInt32 aIndex)
{
  nsCOMPtr<nsISHistory> sHistory;
  nsresult rv = GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(sHistory, NS_ERROR_FAILURE);

  nsCOMPtr<nsIHistoryEntry> entry;
  rv = sHistory->GetEntryAtIndex(aIndex, PR_FALSE, getter_AddRefs(entry));
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsISHEntry> shEntry(do_QueryInterface(entry));

  jsval stateVal = JSVAL_NULL;
  if (shEntry)
    GetStateForEntry(shEntry, &stateVal);

  nsCOMPtr<nsPIDOMWindow> window(do_GetInterface(mDocShell));
  NS_ENSURE_TRUE(window, NS_ERROR_FAILURE);
  nsCOMPtr<nsIDOMDocument> domDoc;
  rv = window->GetDocument(getter_AddRefs(domDoc));
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsIDOMDocumentEvent> docEvent(do_QueryInterface(domDoc));
  NS_ENSURE_TRUE(docEvent, NS_ERROR_FAILURE);

  nsCOMPtr<nsIDOMEvent> event;
  rv = docEvent->CreateEvent(NS_LITERAL_STRING("Events"), getter_AddRefs(event));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(event, NS_ERROR_FAILURE);
  rv = event->InitEvent(NS_LITERAL_STRING("popstate"), PR_FALSE, PR_FALSE);
  NS_ENSURE_SUCCESS(rv, rv);

  // Attach event.state for the listeners.
  nsCOMPtr<nsIScriptContext> scx;
  rv = GetScriptContext(getter_AddRefs(scx));
  NS_ENSURE_SUCCESS(rv, rv);
  JSContext *cx = NS_STATIC_CAST(JSContext *, scx->GetNativeContext());
  NS_ENSURE_TRUE(cx, NS_ERROR_FAILURE);
  nsCOMPtr<nsIScriptGlobalObject> sgo(do_QueryInterface(window));
  NS_ENSURE_TRUE(sgo, NS_ERROR_FAILURE);
  JSObject *global = sgo->GetGlobalJSObject();
  NS_ENSURE_TRUE(global, NS_ERROR_FAILURE);

  nsCOMPtr<nsIXPConnectJSObjectHolder> holder;
  rv = nsContentUtils::XPConnect()->WrapNative(cx, global, event,
                                               NS_GET_IID(nsIDOMEvent),
                                               getter_AddRefs(holder));
  NS_ENSURE_SUCCESS(rv, rv);
  JSObject *eventObj = nsnull;
  if (holder)
    holder->GetJSObject(&eventObj);
  if (eventObj) {
    JS_DefineProperty(cx, eventObj, "state", stateVal, nsnull, nsnull,
                      JSPROP_ENUMERATE);
  }

  // history.state must reflect the entry we just traversed to.
  SetStateExpando(stateVal);

  nsCOMPtr<nsIDOMEventTarget> target(do_QueryInterface(window));
  NS_ENSURE_TRUE(target, NS_ERROR_FAILURE);
  PRBool cancelled = PR_FALSE;
  target->DispatchEvent(event, &cancelled);
  return NS_OK;
}

NS_IMETHODIMP
nsHistory::GetState(nsIVariant **aState)
{
  NS_ENSURE_ARG_POINTER(aState);
  *aState = nsnull;

  if (!PushStateEnabled())
    return NS_OK;

  nsCOMPtr<nsISHEntry> entry;
  nsresult rv = GetCurrentSHEntry(getter_AddRefs(entry));
  NS_ENSURE_SUCCESS(rv, rv);
  if (!entry)
    return NS_OK;

  jsval val = JSVAL_NULL;
  rv = GetStateForEntry(entry, &val);
  NS_ENSURE_SUCCESS(rv, rv);
  if (JSVAL_IS_NULL(val))
    return NS_OK;

  nsCOMPtr<nsIScriptContext> scx;
  rv = GetScriptContext(getter_AddRefs(scx));
  NS_ENSURE_SUCCESS(rv, rv);
  JSContext *cx = NS_STATIC_CAST(JSContext *, scx->GetNativeContext());
  NS_ENSURE_TRUE(cx, NS_ERROR_FAILURE);
  return nsContentUtils::XPConnect()->JSToVariant(cx, val, aState);
}

NS_IMETHODIMP
nsHistory::PushState()
{
  if (!PushStateEnabled())
    return NS_ERROR_DOM_NOT_SUPPORTED_ERR;

  jsval data = JSVAL_NULL;
  nsAutoString url;
  nsresult rv = ParseStateArgs(&data, url);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIURI> newURI;
  rv = ResolveStateURL(url, getter_AddRefs(newURI));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(newURI, NS_ERROR_FAILURE);

  // Enforce same-origin before touching location or session history.
  nsCOMPtr<nsIWebNavigation> webNav(do_QueryInterface(mDocShell));
  NS_ENSURE_TRUE(webNav, NS_ERROR_FAILURE);
  nsCOMPtr<nsIURI> curURI;
  rv = webNav->GetCurrentURI(getter_AddRefs(curURI));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(curURI, NS_ERROR_FAILURE);
  if (!RZURIsSameOrigin(newURI, curURI))
    return NS_ERROR_DOM_SECURITY_ERR;

  nsCOMPtr<nsISHEntry> curEntry;
  rv = GetCurrentSHEntry(getter_AddRefs(curEntry));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(curEntry, NS_ERROR_FAILURE);

  // Clone the current entry (sharing its document) and add the clone with
  // the new URI; AddEntry truncates any forward entries.
  nsCOMPtr<nsISHEntry> newEntry;
  rv = curEntry->Clone(getter_AddRefs(newEntry));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(newEntry, NS_ERROR_OUT_OF_MEMORY);
  rv = newEntry->SetURI(newURI);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsISHistory> sHistory;
  rv = GetSessionHistoryFromDocShell(mDocShell, getter_AddRefs(sHistory));
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsISHistoryInternal> sHistInternal(do_QueryInterface(sHistory));
  NS_ENSURE_TRUE(sHistInternal, NS_ERROR_FAILURE);
  rv = sHistInternal->AddEntry(newEntry, PR_TRUE);
  NS_ENSURE_SUCCESS(rv, rv);

  // Point the docshell at the new URI so location updates without a load.
  nsCOMPtr<nsIDocShell> docShell(do_QueryInterface(mDocShell));
  if (docShell)
    docShell->SetCurrentURI(newURI);

  rv = SetStateForEntry(newEntry, data);
  NS_ENSURE_SUCCESS(rv, rv);
  SetStateExpando(data);
  return NS_OK;
}

NS_IMETHODIMP
nsHistory::ReplaceState()
{
  if (!PushStateEnabled())
    return NS_ERROR_DOM_NOT_SUPPORTED_ERR;

  jsval data = JSVAL_NULL;
  nsAutoString url;
  nsresult rv = ParseStateArgs(&data, url);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIURI> newURI;
  rv = ResolveStateURL(url, getter_AddRefs(newURI));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(newURI, NS_ERROR_FAILURE);

  // Enforce same-origin before touching location or session history.
  nsCOMPtr<nsIWebNavigation> webNav(do_QueryInterface(mDocShell));
  NS_ENSURE_TRUE(webNav, NS_ERROR_FAILURE);
  nsCOMPtr<nsIURI> curURI;
  rv = webNav->GetCurrentURI(getter_AddRefs(curURI));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(curURI, NS_ERROR_FAILURE);
  if (!RZURIsSameOrigin(newURI, curURI))
    return NS_ERROR_DOM_SECURITY_ERR;

  nsCOMPtr<nsISHEntry> curEntry;
  rv = GetCurrentSHEntry(getter_AddRefs(curEntry));
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(curEntry, NS_ERROR_FAILURE);

  // Replace the current entry in place.
  rv = curEntry->SetURI(newURI);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIDocShell> docShell(do_QueryInterface(mDocShell));
  if (docShell)
    docShell->SetCurrentURI(newURI);

  rv = SetStateForEntry(curEntry, data);
  NS_ENSURE_SUCCESS(rv, rv);
  SetStateExpando(data);
  return NS_OK;
}

