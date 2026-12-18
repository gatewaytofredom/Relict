/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*- */
// vim: ft=cpp tw=78 sw=2 et ts=2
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
 * The Original Code is Mozilla.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications.
 * Portions created by the Initial Developer are Copyright (C) 2001
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   Vidur Apparao <vidur@netscape.com> (original author)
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

#include "nsScriptLoader.h"
#include "nsDocument.h"
#include "nsIDOMCharacterData.h"
#include "nsParserUtils.h"
#include "nsIMIMEHeaderParam.h"
#include "nsICharsetConverterManager.h"
#include "nsIUnicodeDecoder.h"
#include "nsIContent.h"
#include "nsHTMLAtoms.h"
#include "nsNetUtil.h"
#include "nsIScriptGlobalObject.h"
#include "nsIScriptContext.h"
#include "nsINodeInfo.h"
#include "nsIScriptSecurityManager.h"
#include "nsIPrincipal.h"
#include "nsContentPolicyUtils.h"
#include "nsPIDOMWindow.h"
#include "nsIHttpChannel.h"
#include "nsIScriptElement.h"
#include "nsIDOMHTMLScriptElement.h"
#include "nsIDOMElement.h"
#include "nsIDocShell.h"
#include "jsapi.h"
#include "jspubtd.h"
#include "jspromise.h"
#include "nsContentUtils.h"
#include "nsUnicharUtils.h"
#include "nsAutoPtr.h"
#include "nsIEventQueue.h"
#include "nsEventQueueUtils.h"
#include "nsIJSContextStack.h"

struct RZModuleEntry {
  nsCString mSpec;
  JSObject* mNamespace;
  PRBool mEvaluated;
};

static NS_DEFINE_CID(kCharsetConverterManagerCID, NS_ICHARSETCONVERTERMANAGER_CID);

//////////////////////////////////////////////////////////////
// Per-request data structure
//////////////////////////////////////////////////////////////

class nsScriptLoadRequest : public nsISupports {
public:
  nsScriptLoadRequest(nsIScriptElement* aElement,
                      nsIScriptLoaderObserver* aObserver,
                      const char* aVersionString,
                      PRBool aHasE4XOption);
  virtual ~nsScriptLoadRequest();

  NS_DECL_ISUPPORTS

  void FireScriptAvailable(nsresult aResult,
                           const nsAFlatString& aScript);
  void FireScriptEvaluated(nsresult aResult);

  nsCOMPtr<nsIScriptElement> mElement;
  nsCOMPtr<nsIScriptLoaderObserver> mObserver;
  PRPackedBool mLoading;             // Are we still waiting for a load to complete?
  PRPackedBool mWasPending;          // Processed immediately or pending
  PRPackedBool mIsInline;            // Is the script inline or loaded?
  PRPackedBool mHasE4XOption;        // Has E4X=1 script type parameter
  PRPackedBool mIsModule;            // Is this an ES module?
  PRPackedBool mIsAsync;             // Is this a non-blocking async classic script?
  PRPackedBool mIsDeferred;          // Is this a defer classic script?
  PRPackedBool mIsModuleDep;         // Is this a fetched ES module dependency?
  PRPackedBool mDepsFetched;         // Have static module deps been scanned?
  PRPackedBool mIsDynamicImport;     // Is this a dynamic import() request?
  nsString mScriptText;              // Holds script for loaded scripts
  nsString mModuleScriptText;        // Saved module source across async deps
  const char* mJSVersion;            // We don't own this string
  nsCOMPtr<nsIURI> mURI;
  nsCOMPtr<nsIURI> mFinalURI;
  PRInt32 mLineNo;
  PRInt32 mPendingDeps;
  nsRefPtr<nsScriptLoadRequest> mParentModule;
  nsCString mModuleSpec;
  JSContext* mPromiseCx;
  JSObject* mResolveFn;
  JSObject* mRejectFn;

  PRBool MatchesModuleSpec(const nsACString& aSpec) const
  {
    if (aSpec.IsEmpty()) {
      return PR_FALSE;
    }
    if (!mModuleSpec.IsEmpty() && mModuleSpec.Equals(aSpec)) {
      return PR_TRUE;
    }
    nsCAutoString uriSpec;
    if (mURI && NS_SUCCEEDED(mURI->GetSpec(uriSpec)) && uriSpec.Equals(aSpec)) {
      return PR_TRUE;
    }
    if (mFinalURI && NS_SUCCEEDED(mFinalURI->GetSpec(uriSpec)) && uriSpec.Equals(aSpec)) {
      return PR_TRUE;
    }
    return PR_FALSE;
  }

  PRBool IsModuleInAncestorChain(const nsACString& aSpec) const
  {
    const nsScriptLoadRequest* cur = this;
    while (cur) {
      if (cur->MatchesModuleSpec(aSpec)) {
        return PR_TRUE;
      }
      cur = cur->mParentModule;
    }
    return PR_FALSE;
  }
};

nsScriptLoadRequest::nsScriptLoadRequest(nsIScriptElement* aElement,
                                         nsIScriptLoaderObserver* aObserver,
                                         const char* aVersionString,
                                         PRBool aHasE4XOption) :
  mElement(aElement), mObserver(aObserver),
  mLoading(PR_TRUE), mWasPending(PR_FALSE),
  mIsInline(PR_TRUE), mHasE4XOption(aHasE4XOption),
  mIsModule(PR_FALSE), mIsAsync(PR_FALSE), mIsDeferred(PR_FALSE), mIsModuleDep(PR_FALSE),
  mDepsFetched(PR_FALSE), mIsDynamicImport(PR_FALSE),
  mJSVersion(aVersionString), mLineNo(1),
  mPendingDeps(0), mPromiseCx(nsnull),
  mResolveFn(nsnull), mRejectFn(nsnull)
{
}

nsScriptLoadRequest::~nsScriptLoadRequest()
{
  if (mPromiseCx) {
    if (mResolveFn) {
      ::JS_RemoveRoot(mPromiseCx, &mResolveFn);
      mResolveFn = nsnull;
    }
    if (mRejectFn) {
      ::JS_RemoveRoot(mPromiseCx, &mRejectFn);
      mRejectFn = nsnull;
    }
  }
}


// The nsScriptLoadRequest is passed as the context to necko, and thus
// it needs to be threadsafe. Necko won't do anything with this
// context, but it will AddRef and Release it on other threads.

NS_IMPL_THREADSAFE_ISUPPORTS0(nsScriptLoadRequest)

void
nsScriptLoadRequest::FireScriptAvailable(nsresult aResult,
                                         const nsAFlatString& aScript)
{
  if (mObserver) {
    mObserver->ScriptAvailable(aResult, mElement, mIsInline, mWasPending,
                               mURI, mLineNo,
                               aScript);
  }
}

void
nsScriptLoadRequest::FireScriptEvaluated(nsresult aResult)
{
  if (mObserver) {
    mObserver->ScriptEvaluated(aResult, mElement, mIsInline, mWasPending);
  }
}

//////////////////////////////////////////////////////////////
// PLEvent for delayed running of scripts
//////////////////////////////////////////////////////////////

class nsScriptLoaderEvent : public PLEvent
{
public:
  nsScriptLoaderEvent(nsScriptLoader* aScriptLoader)
    : mScriptLoader(aScriptLoader)
  {
    PL_InitEvent(this, aScriptLoader, Handle, Destroy);
  }
  
  PR_STATIC_CALLBACK(void*) Handle(PLEvent* aEvent);
  PR_STATIC_CALLBACK(void) Destroy(PLEvent* aEvent);

  nsRefPtr<nsScriptLoader> mScriptLoader;
};

/* static */ void * PR_CALLBACK
nsScriptLoaderEvent::Handle(PLEvent* aEvent)
{
  NS_STATIC_CAST(nsScriptLoaderEvent*, aEvent)->mScriptLoader->ProcessPendingReqests();

  return nsnull;
}

/* static */ void PR_CALLBACK
nsScriptLoaderEvent::Destroy(PLEvent* aEvent)
{
  delete NS_STATIC_CAST(nsScriptLoaderEvent*, aEvent);
}

//////////////////////////////////////////////////////////////
//
//////////////////////////////////////////////////////////////

nsScriptLoader::nsScriptLoader()
  : mDocument(nsnull),
    mEnabled(PR_TRUE),
    mHadPendingScripts(PR_FALSE),
    mParsingDone(PR_FALSE),
    mContentLoadedPending(PR_FALSE),
    mRunningDeferred(PR_FALSE),
    mBlockerCount(0),
    mCurrentModuleNamespace(nsnull),
    mModuleJSContext(nsnull)
{
}

nsScriptLoader::~nsScriptLoader()
{
  mObservers.Clear();

  PRInt32 count = mPendingRequests.Count();
  PRInt32 i;
  for (i = 0; i < count; i++) {
    nsScriptLoadRequest* req = mPendingRequests[i];
    if (req) {
      req->FireScriptAvailable(NS_ERROR_ABORT, EmptyString());
    }
  }

  mPendingRequests.Clear();

  count = mModuleRequests.Count();
  for (i = 0; i < count; i++) {
    nsScriptLoadRequest* req = mModuleRequests[i];
    if (req) {
      req->FireScriptAvailable(NS_ERROR_ABORT, EmptyString());
    }
  }

  mModuleRequests.Clear();

  count = mAsyncRequests.Count();
  for (i = 0; i < count; i++) {
    nsScriptLoadRequest* req = mAsyncRequests[i];
    if (req) {
      req->FireScriptAvailable(NS_ERROR_ABORT, EmptyString());
    }
  }

  mAsyncRequests.Clear();

  count = mDeferredRequests.Count();
  for (i = 0; i < count; i++) {
    nsScriptLoadRequest* req = mDeferredRequests[i];
    if (req) {
      req->FireScriptAvailable(NS_ERROR_ABORT, EmptyString());
    }
  }

  mDeferredRequests.Clear();

  for (i = 0; i < mImportMapKeys.Count(); i++) {
    delete NS_STATIC_CAST(nsCString*, mImportMapKeys[i]);
    delete NS_STATIC_CAST(nsCString*, mImportMapTargets[i]);
  }
  mImportMapKeys.Clear();
  mImportMapTargets.Clear();

  for (i = 0; i < mModuleCache.Count(); i++) {
    RZModuleEntry* entry = NS_STATIC_CAST(RZModuleEntry*, mModuleCache[i]);
    if (entry) {
      if (mModuleJSContext && entry->mNamespace) {
        ::JS_RemoveRoot(mModuleJSContext, &entry->mNamespace);
      }
      delete entry;
    }
  }
  mModuleCache.Clear();
}

NS_INTERFACE_MAP_BEGIN(nsScriptLoader)
  NS_INTERFACE_MAP_ENTRY_AMBIGUOUS(nsISupports, nsIScriptLoader)
  NS_INTERFACE_MAP_ENTRY(nsIScriptLoader)
  NS_INTERFACE_MAP_ENTRY(nsIStreamLoaderObserver)
NS_INTERFACE_MAP_END

NS_IMPL_ADDREF(nsScriptLoader)
NS_IMPL_RELEASE(nsScriptLoader)

/* void init (in nsIDocument aDocument); */
NS_IMETHODIMP
nsScriptLoader::Init(nsIDocument *aDocument)
{
  mDocument = aDocument;

  return NS_OK;
}

/* void dropDocumentReference (); */
NS_IMETHODIMP
nsScriptLoader::DropDocumentReference()
{
  mDocument = nsnull;

  return NS_OK;
}

/* void addObserver (in nsIScriptLoaderObserver aObserver); */
NS_IMETHODIMP
nsScriptLoader::AddObserver(nsIScriptLoaderObserver *aObserver)
{
  NS_ENSURE_ARG(aObserver);

  mObservers.AppendObject(aObserver);

  return NS_OK;
}

/* void removeObserver (in nsIScriptLoaderObserver aObserver); */
NS_IMETHODIMP
nsScriptLoader::RemoveObserver(nsIScriptLoaderObserver *aObserver)
{
  NS_ENSURE_ARG(aObserver);

  mObservers.RemoveObject(aObserver);

  return NS_OK;
}

PRBool
nsScriptLoader::InNonScriptingContainer(nsIScriptElement* aScriptElement)
{
  nsCOMPtr<nsIDOMNode> node(do_QueryInterface(aScriptElement));
  nsCOMPtr<nsIDOMNode> parent;

  node->GetParentNode(getter_AddRefs(parent));
  while (parent) {
    nsCOMPtr<nsIContent> content(do_QueryInterface(parent));
    if (!content) {
      break;
    }

    nsINodeInfo *nodeInfo = content->GetNodeInfo();
    NS_ASSERTION(nodeInfo, "element without node info");

    if (nodeInfo) {
      nsIAtom *localName = nodeInfo->NameAtom();

      // XXX noframes and noembed are currently unconditionally not
      // displayed and processed. This might change if we support either
      // prefs or per-document container settings for not allowing
      // frames or plugins.
      if (content->IsContentOfType(nsIContent::eHTML) &&
          ((localName == nsHTMLAtoms::iframe) ||
           (localName == nsHTMLAtoms::noframes) ||
           (localName == nsHTMLAtoms::noembed))) {
        return PR_TRUE;
      }
    }

    node = parent;
    node->GetParentNode(getter_AddRefs(parent));
  }

  return PR_FALSE;
}

// Helper method for checking if the script element is an event-handler
// This means that it has both a for-attribute and a event-attribute.
// Also, if the for-attribute has a value that matches "\s*window\s*",
// and the event-attribute matches "\s*onload([ \(].*)?" then it isn't an
// eventhandler. (both matches are case insensitive).
// This is how IE seems to filter out a window's onload handler from a
// <script for=... event=...> element.

PRBool
nsScriptLoader::IsScriptEventHandler(nsIScriptElement *aScriptElement)
{
  nsCOMPtr<nsIContent> contElement = do_QueryInterface(aScriptElement);
  if (!contElement ||
      !contElement->HasAttr(kNameSpaceID_None, nsHTMLAtoms::_event) ||
      !contElement->HasAttr(kNameSpaceID_None, nsHTMLAtoms::_for)) {
      return PR_FALSE;
  }

  nsAutoString str;
  nsresult rv = contElement->GetAttr(kNameSpaceID_None, nsHTMLAtoms::_for,
                                     str);
  NS_ENSURE_SUCCESS(rv, PR_FALSE);

  const nsAString& for_str = nsContentUtils::TrimWhitespace(str);

  if (!for_str.LowerCaseEqualsLiteral("window")) {
    return PR_TRUE;
  }

  // We found for="window", now check for event="onload".

  rv = contElement->GetAttr(kNameSpaceID_None, nsHTMLAtoms::_event, str);
  NS_ENSURE_SUCCESS(rv, PR_FALSE);

  const nsAString& event_str = nsContentUtils::TrimWhitespace(str, PR_FALSE);

  if (event_str.Length() < 6) {
    // String too short, can't be "onload".

    return PR_TRUE;
  }

  if (!StringBeginsWith(event_str, NS_LITERAL_STRING("onload"),
                        nsCaseInsensitiveStringComparator())) {
    // It ain't "onload.*".

    return PR_TRUE;
  }

  nsAutoString::const_iterator start, end;
  event_str.BeginReading(start);
  event_str.EndReading(end);

  start.advance(6); // advance past "onload"

  if (start != end && *start != '(' && *start != ' ') {
    // We got onload followed by something other than space or
    // '('. Not good enough.

    return PR_TRUE;
  }

  return PR_FALSE;
}

/* void processScriptElement (in nsIScriptElement aElement, in nsIScriptLoaderObserver aObserver); */
NS_IMETHODIMP
nsScriptLoader::ProcessScriptElement(nsIScriptElement *aElement,
                                     nsIScriptLoaderObserver *aObserver)
{
  PRBool fireErrorNotification;
  nsresult rv = DoProcessScriptElement(aElement, aObserver,
                                       &fireErrorNotification);
  if (fireErrorNotification) {
    // Note that rv _can_ be a success code here.  It just can't be NS_OK.
    NS_ASSERTION(rv != NS_OK, "Firing error notification for NS_OK?");
    FireErrorNotification(rv, aElement, aObserver);
  }

  return rv;  
}

nsresult
nsScriptLoader::DoProcessScriptElement(nsIScriptElement *aElement,
                                       nsIScriptLoaderObserver *aObserver,
                                       PRBool* aFireErrorNotification)
{
  // Default to firing the error notification until we've actually gotten to
  // loading or running the script.
  *aFireErrorNotification = PR_TRUE;
  
  NS_ENSURE_ARG(aElement);

  // We need a document to evaluate scripts.
  NS_ENSURE_TRUE(mDocument, NS_ERROR_FAILURE);

  // Check to see that the element is not in a container that
  // suppresses script evaluation within it and that we should be
  // evaluating scripts for this document in the first place.
  if (!mEnabled || !mDocument->IsScriptEnabled() ||
      InNonScriptingContainer(aElement)) {
    return NS_ERROR_NOT_AVAILABLE;
  }

  // Check that the script is not an eventhandler
  if (IsScriptEventHandler(aElement)) {
    return NS_CONTENT_SCRIPT_IS_EVENTHANDLER;
  }

  // Script evaluation can also be disabled in the current script
  // context even though it's enabled in the document.
  nsIScriptGlobalObject *globalObject = mDocument->GetScriptGlobalObject();
  if (globalObject)
  {
    nsIScriptContext *context = globalObject->GetContext();

    // If scripts aren't enabled in the current context, there's no
    // point in going on.
    if (context && !context->GetScriptsEnabled()) {
      return NS_ERROR_NOT_AVAILABLE;
    }
  }

  PRBool isJavaScript = PR_TRUE;
  PRBool hasE4XOption = PR_FALSE;
  const char* jsVersionString = nsnull;
  nsAutoString language, type, src;

  // "language" is a deprecated attribute of HTML, so we check it only for
  // HTML script elements.
  nsCOMPtr<nsIDOMHTMLScriptElement> htmlScriptElement =
    do_QueryInterface(aElement);
  if (htmlScriptElement) {
    // Check the language attribute first, so type can trump language.
    htmlScriptElement->GetAttribute(NS_LITERAL_STRING("language"), language);
    if (!language.IsEmpty()) {
      isJavaScript = nsParserUtils::IsJavaScriptLanguage(language,
                                                         &jsVersionString);

      // IE, Opera, etc. do not respect language version, so neither should
      // we at this late date in the browser wars saga.  Note that this change
      // affects HTML but not XUL or SVG (but note also that XUL has its own
      // code to check nsParserUtils::IsJavaScriptLanguage -- that's probably
      // a separate bug, one we may not be able to fix short of XUL2).  See
      // bug 255895 (https://bugzilla.mozilla.org/show_bug.cgi?id=255895).
      jsVersionString = ::JS_VersionToString(JSVERSION_DEFAULT);
    }
  }

  nsresult rv = NS_OK;
  PRBool isModule = PR_FALSE;

  // Skip classic scripts marked with nomodule
  {
    nsCOMPtr<nsIDOMElement> domElem(do_QueryInterface(aElement));
    PRBool hasNoModule = PR_FALSE;
    if (domElem && NS_SUCCEEDED(domElem->HasAttribute(NS_LITERAL_STRING("nomodule"), &hasNoModule)) && hasNoModule) {
      return NS_OK;
    }
  }

  // Check the type attribute to determine language and version.
  aElement->GetScriptType(type);
  if (!type.IsEmpty()) {
    nsCOMPtr<nsIMIMEHeaderParam> mimeHdrParser =
      do_GetService("@mozilla.org/network/mime-hdrparam;1");
    NS_ENSURE_TRUE(mimeHdrParser, NS_ERROR_FAILURE);

    NS_ConvertUTF16toUTF8 typeAndParams(type);

    nsAutoString mimeType;
    rv = mimeHdrParser->GetParameter(typeAndParams, nsnull,
                                     EmptyCString(), PR_FALSE, nsnull,
                                     mimeType);
    NS_ENSURE_SUCCESS(rv, rv);

    if (mimeType.LowerCaseEqualsASCII("importmap")) {
      nsCOMPtr<nsIURI> srcURI = aElement->GetScriptURI();
      if (!srcURI && mDocument) {
        nsAutoString mapText;
        aElement->GetScriptText(mapText);
        ParseImportMap(mapText, mDocument->GetDocumentURI());
      }
      return NS_OK;
    }

    if (mimeType.LowerCaseEqualsASCII("module")) {
      isModule = PR_TRUE;
      isJavaScript = PR_TRUE;
      jsVersionString = ::JS_VersionToString(JSVERSION_DEFAULT);
    } else {
      // Table ordered from most to least likely JS MIME types.
      // See bug 62485, feel free to add <script type="..."> survey data to it,
      // or to a new bug once 62485 is closed.
      static const char *jsTypes[] = {
        "text/javascript",
        "text/ecmascript",
        "application/javascript",
        "application/ecmascript",
        "application/x-javascript",
        nsnull
      };

      isJavaScript = PR_FALSE;
      for (PRInt32 i = 0; jsTypes[i]; i++) {
        if (mimeType.LowerCaseEqualsASCII(jsTypes[i])) {
          isJavaScript = PR_TRUE;
          break;
        }
      }
    }

    if (isJavaScript && !isModule) {
      JSVersion jsVersion = JSVERSION_DEFAULT;
      nsAutoString value;
      rv = mimeHdrParser->GetParameter(typeAndParams, "version",
                                       EmptyCString(), PR_FALSE, nsnull,
                                       value);
      if (NS_FAILED(rv)) {
        if (rv != NS_ERROR_INVALID_ARG)
          return rv;
      } else {
        if (value.Length() != 3 || value[0] != '1' || value[1] != '.')
          jsVersion = JSVERSION_UNKNOWN;
        else switch (value[2]) {
          case '0': jsVersion = JSVERSION_1_0; break;
          case '1': jsVersion = JSVERSION_1_1; break;
          case '2': jsVersion = JSVERSION_1_2; break;
          case '3': jsVersion = JSVERSION_1_3; break;
          case '4': jsVersion = JSVERSION_1_4; break;
          case '5': jsVersion = JSVERSION_1_5; break;
          case '6': jsVersion = JSVERSION_1_6; break;
          case '7': jsVersion = JSVERSION_1_7; break;
          default:  jsVersion = JSVERSION_UNKNOWN;
        }
      }
      jsVersionString = ::JS_VersionToString(jsVersion);

      rv = mimeHdrParser->GetParameter(typeAndParams, "e4x",
                                       EmptyCString(), PR_FALSE, nsnull,
                                       value);
      if (NS_FAILED(rv)) {
        if (rv != NS_ERROR_INVALID_ARG)
          return rv;
      } else {
        if (value.Length() == 1 && value[0] == '1')
          hasE4XOption = PR_TRUE;
      }
    }
  }

  // If this isn't JavaScript, we don't know how to evaluate.
  // XXX How and where should we deal with other scripting languages?
  //     See bug 255942 (https://bugzilla.mozilla.org/show_bug.cgi?id=255942).
  if (!isJavaScript) {
    return NS_ERROR_NOT_AVAILABLE;
  }

  // Create a request object for this script
  nsRefPtr<nsScriptLoadRequest> request = new nsScriptLoadRequest(aElement, aObserver, jsVersionString, hasE4XOption);
  NS_ENSURE_TRUE(request, NS_ERROR_OUT_OF_MEMORY);
  request->mIsModule = isModule;
  if (!isModule && aElement->GetScriptAsync() &&
      nsContentUtils::GetBoolPref("content.script.async_enabled", PR_TRUE)) {
    request->mIsAsync = PR_TRUE;
  }

  // First check to see if this is an external script
  nsCOMPtr<nsIURI> scriptURI = aElement->GetScriptURI();
  if (scriptURI) {
    // Check that the containing page is allowed to load this URI.
    nsIPrincipal *docPrincipal = mDocument->GetPrincipal();
    NS_ENSURE_TRUE(docPrincipal, NS_ERROR_UNEXPECTED);
    rv = nsContentUtils::GetSecurityManager()->
      CheckLoadURIWithPrincipal(docPrincipal, scriptURI,
                                nsIScriptSecurityManager::ALLOW_CHROME);

    NS_ENSURE_SUCCESS(rv, rv);

    // After the security manager, the content-policy stuff gets a veto
    if (globalObject) {
      PRInt16 shouldLoad = nsIContentPolicy::ACCEPT;
      nsIURI *docURI = mDocument->GetDocumentURI();
      rv = NS_CheckContentLoadPolicy(nsIContentPolicy::TYPE_SCRIPT,
                                     scriptURI,
                                     docURI,
                                     aElement,
                                     NS_LossyConvertUCS2toASCII(type),
                                     nsnull,    //extra
                                     &shouldLoad);
      if (NS_FAILED(rv) || NS_CP_REJECTED(shouldLoad)) {
        if (NS_FAILED(rv) || shouldLoad != nsIContentPolicy::REJECT_TYPE) {
          return NS_ERROR_CONTENT_BLOCKED;
        }
        return NS_ERROR_CONTENT_BLOCKED_SHOW_ALT;
      }

      request->mURI = scriptURI;
      request->mIsInline = PR_FALSE;
      request->mWasPending = PR_TRUE;
      request->mLoading = PR_TRUE;
      if (!isModule && !request->mIsAsync && aElement->GetScriptDeferred() &&
          nsContentUtils::GetBoolPref("content.script.defer_enabled", PR_TRUE)) {
        request->mIsDeferred = PR_TRUE;
        mParsingDone = PR_FALSE;
      }

      nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);

      // Add the request to our pending requests list
      queue.AppendObject(request);

      nsCOMPtr<nsILoadGroup> loadGroup = mDocument->GetDocumentLoadGroup();
      nsCOMPtr<nsIStreamLoader> loader;

      nsIDocShell *docshell = globalObject->GetDocShell();

      nsCOMPtr<nsIInterfaceRequestor> prompter(do_QueryInterface(docshell));

      nsCOMPtr<nsIChannel> channel;
      rv = NS_NewChannel(getter_AddRefs(channel),
                         scriptURI, nsnull, loadGroup,
                         prompter, nsIRequest::LOAD_NORMAL);
      if (NS_SUCCEEDED(rv)) {
        nsCOMPtr<nsIHttpChannel> httpChannel(do_QueryInterface(channel));
        if (httpChannel) {
          // HTTP content negotation has little value in this context.
          httpChannel->SetRequestHeader(NS_LITERAL_CSTRING("Accept"),
                                        NS_LITERAL_CSTRING("*/*"),
                                        PR_FALSE);
          httpChannel->SetReferrer(mDocument->GetDocumentURI());
        }
        rv = NS_NewStreamLoader(getter_AddRefs(loader), channel, this, request);
      }
      if (NS_FAILED(rv)) {
        queue.RemoveObject(request);
        return rv;
      }

      // At this point we've successfully started the load, so we need not call
      // FireErrorNotification anymore.
      *aFireErrorNotification = PR_FALSE;
    }
  } else {
    request->mLoading = PR_FALSE;
    request->mIsInline = PR_TRUE;
    request->mURI = mDocument->GetDocumentURI();

    request->mLineNo = aElement->GetScriptLineNumber();

    nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);

    // If we've got existing pending requests, add ourselves
    // to this list. Inline async scripts only wait on execute blockers.
    PRBool shouldQueue = request->mIsAsync ? (mBlockerCount > 0)
                                           : (queue.Count() > 0 || mBlockerCount > 0);
    if (shouldQueue) {
      request->mWasPending = PR_TRUE;
      NS_ENSURE_TRUE(queue.AppendObject(request),
                     NS_ERROR_OUT_OF_MEMORY);
    }
    else {
      request->mWasPending = PR_FALSE;
      rv = ProcessRequest(request);
    }

    // We're either going to, or have run this inline script, so we shouldn't
    // call FireErrorNotification for it.
    *aFireErrorNotification = PR_FALSE;
  }

  return rv;
}

nsresult
nsScriptLoader::GetCurrentScript(nsIScriptElement **aElement)
{
  NS_ENSURE_ARG_POINTER(aElement);
  *aElement = mCurrentScript;

  NS_IF_ADDREF(*aElement);

  return NS_OK;
}

void
nsScriptLoader::FireErrorNotification(nsresult aResult,
                                      nsIScriptElement* aElement,
                                      nsIScriptLoaderObserver* aObserver)
{
  PRInt32 count = mObservers.Count();
  for (PRInt32 i = 0; i < count; i++) {
    nsCOMPtr<nsIScriptLoaderObserver> observer = mObservers[i];

    if (observer) {
      observer->ScriptAvailable(aResult, aElement,
                                PR_TRUE, PR_FALSE,
                                nsnull, 0,
                                EmptyString());
    }
  }

  if (aObserver) {
    aObserver->ScriptAvailable(aResult, aElement,
                               PR_TRUE, PR_FALSE,
                               nsnull, 0,
                               EmptyString());
  }
}

nsresult
nsScriptLoader::ProcessRequest(nsScriptLoadRequest* aRequest)
{
  NS_ENSURE_ARG(aRequest);
  nsAFlatString* script;
  nsAutoString textData;

  if (aRequest->mIsModule) {
    if (!aRequest->mDepsFetched) {
      if (aRequest->mIsInline && aRequest->mElement) {
        aRequest->mElement->GetScriptText(textData);
        aRequest->mModuleScriptText = textData;
      } else {
        aRequest->mModuleScriptText = aRequest->mScriptText;
      }
      aRequest->mDepsFetched = PR_TRUE;
      FetchModuleDependencies(aRequest, aRequest->mModuleScriptText);
      if (aRequest->mPendingDeps > 0) {
        return NS_OK;
      }
    }

    if (!aRequest->mIsModuleDep && !aRequest->mIsDynamicImport) {
      FireScriptAvailable(NS_OK, aRequest, aRequest->mModuleScriptText);
    }
    nsresult rv = EvaluateScript(aRequest, aRequest->mModuleScriptText);
    if (!aRequest->mIsModuleDep && !aRequest->mIsDynamicImport) {
      FireScriptEvaluated(rv, aRequest);
    }
    if (aRequest->mParentModule) {
      MaybeCompleteParentModule(aRequest, rv);
    }
    return rv;
  }

  // If there's no script text, we try to get it from the element
  if (aRequest->mIsInline) {
    // XXX This is inefficient - GetText makes multiple
    // copies.
    aRequest->mElement->GetScriptText(textData);

    script = &textData;
  }
  else {
    script = &aRequest->mScriptText;
  }

  FireScriptAvailable(NS_OK, aRequest, *script);
  nsresult rv = EvaluateScript(aRequest, *script);
  FireScriptEvaluated(rv, aRequest);

  return rv;
}

void
nsScriptLoader::FireScriptAvailable(nsresult aResult,
                                    nsScriptLoadRequest* aRequest,
                                    const nsAFlatString& aScript)
{
  PRInt32 count = mObservers.Count();
  for (PRInt32 i = 0; i < count; i++) {
    nsCOMPtr<nsIScriptLoaderObserver> observer = mObservers[i];

    if (observer) {
      observer->ScriptAvailable(aResult, aRequest->mElement,
                                aRequest->mIsInline, aRequest->mWasPending,
                                aRequest->mURI, aRequest->mLineNo,
                                aScript);
    }
  }

  aRequest->FireScriptAvailable(aResult, aScript);
}

void
nsScriptLoader::FireScriptEvaluated(nsresult aResult,
                                    nsScriptLoadRequest* aRequest)
{
  PRInt32 count = mObservers.Count();
  for (PRInt32 i = 0; i < count; i++) {
    nsCOMPtr<nsIScriptLoaderObserver> observer = mObservers[i];

    if (observer) {
      observer->ScriptEvaluated(aResult, aRequest->mElement,
                                aRequest->mIsInline, aRequest->mWasPending);
    }
  }

  aRequest->FireScriptEvaluated(aResult);
}

nsresult
nsScriptLoader::EvaluateScript(nsScriptLoadRequest* aRequest,
                               const nsAFlatString& aScript)
{
  nsresult rv = NS_OK;

  // We need a document to evaluate scripts.
  if (!mDocument) {
    return NS_ERROR_FAILURE;
  }

  nsIScriptGlobalObject *globalObject = mDocument->GetScriptGlobalObject();

  nsCOMPtr<nsPIDOMWindow> pwin(do_QueryInterface(globalObject));
  NS_ENSURE_TRUE(pwin && pwin->IsInnerWindow(), NS_ERROR_FAILURE);

  // Make sure context is a strong reference since we access it after
  // we've executed a script, which may cause all other references to
  // the context to go away.
  nsCOMPtr<nsIScriptContext> context = globalObject->GetContext();
  if (!context) {
    return NS_ERROR_FAILURE;
  }

  nsIPrincipal *principal = mDocument->GetPrincipal();
  // We can survive without a principal, but we really should
  // have one.
  NS_ASSERTION(principal, "principal required for document");

  nsCAutoString url;

  nsIURI* uri = aRequest->mFinalURI ? aRequest->mFinalURI : aRequest->mURI;
  rv = uri->GetSpec(url);
  if (NS_FAILED(rv)) {
    return rv;
  }

  PRBool oldProcessingScriptTag = context->GetProcessingScriptTag();
  context->SetProcessingScriptTag(PR_TRUE);

  JSContext *cx = (JSContext *)context->GetNativeContext();
  uint32 options = ::JS_GetOptions(cx);
  JSBool changed = (aRequest->mHasE4XOption ^ !!(options & JSOPTION_XML));
  if (changed) {
    ::JS_SetOptions(cx,
                    aRequest->mHasE4XOption
                    ? options | JSOPTION_XML
                    : options & ~JSOPTION_XML);
  }

  // Update our current script.
  nsCOMPtr<nsIScriptElement> oldCurrent = mCurrentScript;
  mCurrentScript = aRequest->mElement;

  if (aRequest->mIsModule) {
    JSObject* modNs = nsnull;
    rv = EvaluateModuleCode(cx, aRequest, aScript, &modNs);
    if (aRequest->mIsDynamicImport) {
      FinishDynamicImport(aRequest, rv, modNs);
    }
  } else {
    PRBool isUndefined;
    rv = context->EvaluateString(aScript, globalObject->GetGlobalJSObject(),
                                 principal, url.get(), aRequest->mLineNo,
                                 aRequest->mJSVersion, nsnull, &isUndefined);
  }

  // Put the old script back in case it wants to do anything else.
  mCurrentScript = oldCurrent;

  ::JS_ReportPendingException(cx);
  if (changed) {
    ::JS_SetOptions(cx, options);
  }

  context->SetProcessingScriptTag(oldProcessingScriptTag);

  nsCOMPtr<nsIXPCNativeCallContext> ncc;
  nsContentUtils::XPConnect()->
    GetCurrentNativeCallContext(getter_AddRefs(ncc));

  if (ncc) {
    ncc->SetExceptionWasThrown(PR_FALSE);
  }

  return rv;
}

void
nsScriptLoader::ProcessPendingRequestsAsync()
{
  if (mPendingRequests.Count() || mModuleRequests.Count() ||
      mAsyncRequests.Count() || mDeferredRequests.Count()) {
    nsCOMPtr<nsIEventQueue> uiThreadQueue;
    NS_GetMainEventQ(getter_AddRefs(uiThreadQueue));
    if (!uiThreadQueue) {
      return;
    }

    PLEvent *evt = new nsScriptLoaderEvent(this);
    if (!evt) {
      return;
    }

    nsresult rv = uiThreadQueue->PostEvent(evt);
    if (NS_FAILED(rv)) {
      PL_DestroyEvent(evt);
    }
  }
}

PRBool
nsScriptLoader::UseModuleQueue(nsScriptLoadRequest* aRequest)
{
  return aRequest && aRequest->mIsModule &&
         nsContentUtils::GetBoolPref("content.script.module_nonblocking", PR_TRUE);
}

nsCOMArray<nsScriptLoadRequest>&
nsScriptLoader::QueueForRequest(nsScriptLoadRequest* aRequest)
{
  if (UseModuleQueue(aRequest)) {
    return mModuleRequests;
  }
  if (aRequest && aRequest->mIsAsync) {
    return mAsyncRequests;
  }
  if (aRequest && aRequest->mIsDeferred) {
    return mDeferredRequests;
  }
  return mPendingRequests;
}

void
nsScriptLoader::ProcessPendingReqests()
{
  nsRefPtr<nsScriptLoadRequest> request = mPendingRequests.SafeObjectAt(0);
  while (request && !request->mLoading && mBlockerCount == 0) {
    mPendingRequests.RemoveObjectAt(0);
    ProcessRequest(request);
    request = mPendingRequests.SafeObjectAt(0);
  }

  request = mModuleRequests.SafeObjectAt(0);
  while (request && !request->mLoading && mBlockerCount == 0) {
    mModuleRequests.RemoveObjectAt(0);
    ProcessRequest(request);
    request = mModuleRequests.SafeObjectAt(0);
  }

  PRInt32 idx = 0;
  while (mBlockerCount == 0 && idx < mAsyncRequests.Count()) {
    nsRefPtr<nsScriptLoadRequest> asyncReq = mAsyncRequests.SafeObjectAt(idx);
    if (asyncReq && !asyncReq->mLoading) {
      mAsyncRequests.RemoveObjectAt(idx);
      ProcessRequest(asyncReq);
      idx = 0;
    } else {
      idx++;
    }
  }

  ProcessDeferredRequests();
}

PRBool
nsScriptLoader::RunDeferredScripts()
{
  if (mDeferredRequests.Count() == 0) {
    return PR_FALSE;
  }
  mParsingDone = PR_TRUE;
  mContentLoadedPending = PR_TRUE;
  ProcessDeferredRequests();
  return PR_TRUE;
}

void
nsScriptLoader::ProcessDeferredRequests()
{
  // A running script can re-enter here (DOM updates, synchronous XHR); the
  // flag keeps the queue in order and DOMContentLoaded after the last script.
  if (!mParsingDone || mRunningDeferred) {
    return;
  }

  nsCOMPtr<nsIScriptLoader> kungFuDeathGrip(this);
  nsCOMPtr<nsIDocument> doc = mDocument;

  while (mBlockerCount == 0) {
    nsRefPtr<nsScriptLoadRequest> request = mDeferredRequests.SafeObjectAt(0);
    if (!request || request->mLoading) {
      break;
    }
    mDeferredRequests.RemoveObjectAt(0);
    mRunningDeferred = PR_TRUE;
    ProcessRequest(request);
    mRunningDeferred = PR_FALSE;
  }

  if (mContentLoadedPending && mDeferredRequests.Count() == 0 && doc) {
    mContentLoadedPending = PR_FALSE;
    NS_STATIC_CAST(nsDocument*,
                   NS_STATIC_CAST(nsIDocument*, doc))->FinishDeferredScripts();
  }
}


// This function was copied from nsParser.cpp. It was simplified a bit.
static PRBool
DetectByteOrderMark(const unsigned char* aBytes, PRInt32 aLen, nsCString& oCharset)
{
  if (aLen < 2)
    return PR_FALSE;

  switch(aBytes[0]) {
  case 0xEF:
    if (aLen >= 3 && 0xBB == aBytes[1] && 0xBF == aBytes[2]) {
      // EF BB BF
      // Win2K UTF-8 BOM
      oCharset.Assign("UTF-8");
    }
    break;
  case 0xFE:
    if (0xFF == aBytes[1]) {
      // FE FF
      // UTF-16, big-endian
      oCharset.Assign("UTF-16BE");
    }
    break;
  case 0xFF:
    if (0xFE == aBytes[1]) {
      // FF FE
      // UTF-16, little-endian
      oCharset.Assign("UTF-16LE");
    }
    break;
  }
  return !oCharset.IsEmpty();
}

/* static */ nsresult
nsScriptLoader::ConvertToUTF16(nsIChannel* aChannel, const PRUint8* aData,
                               PRUint32 aLength, const nsString& aHintCharset,
                               nsIDocument* aDocument, nsString& aString)
{
  if (!aLength) {
    aString.Truncate();
    return NS_OK;
  }

  nsCAutoString characterSet;

  nsresult rv = NS_OK;
  if (aChannel) {
    rv = aChannel->GetContentCharset(characterSet);
  }

  if (!aHintCharset.IsEmpty() && (NS_FAILED(rv) || characterSet.IsEmpty())) {
    // charset name is always ASCII.
    LossyCopyUTF16toASCII(aHintCharset, characterSet);
  }

  if (NS_FAILED(rv) || characterSet.IsEmpty()) {
    DetectByteOrderMark(aData, aLength, characterSet);
  }

  if (characterSet.IsEmpty()) {
    // charset from document default
    characterSet = aDocument->GetDocumentCharacterSet();
  }

  if (characterSet.IsEmpty()) {
    // fall back to ISO-8859-1, see bug 118404
    characterSet.AssignLiteral("ISO-8859-1");
  }

  nsCOMPtr<nsICharsetConverterManager> charsetConv =
    do_GetService(kCharsetConverterManagerCID, &rv);

  nsCOMPtr<nsIUnicodeDecoder> unicodeDecoder;

  if (NS_SUCCEEDED(rv) && charsetConv) {
    rv = charsetConv->GetUnicodeDecoder(characterSet.get(),
                                        getter_AddRefs(unicodeDecoder));
    if (NS_FAILED(rv)) {
      // fall back to ISO-8859-1 if charset is not supported. (bug 230104)
      rv = charsetConv->GetUnicodeDecoderRaw("ISO-8859-1",
                                             getter_AddRefs(unicodeDecoder));
    }
  }

  // converts from the charset to unicode
  if (NS_SUCCEEDED(rv)) {
    PRInt32 unicodeLength = 0;

    rv = unicodeDecoder->GetMaxLength(NS_REINTERPRET_CAST(const char*, aData),
                                      aLength, &unicodeLength);
    if (NS_SUCCEEDED(rv)) {
      if (!EnsureStringLength(aString, unicodeLength))
        return NS_ERROR_OUT_OF_MEMORY;

      PRUnichar *ustr = aString.BeginWriting();

      PRInt32 consumedLength = 0;
      PRInt32 originalLength = aLength;
      PRInt32 convertedLength = 0;
      PRInt32 bufferLength = unicodeLength;
      do {
        rv = unicodeDecoder->Convert(NS_REINTERPRET_CAST(const char*, aData),
                                     (PRInt32 *) &aLength, ustr,
                                     &unicodeLength);
        if (NS_FAILED(rv)) {
          // if we failed, we consume one byte, replace it with U+FFFD
          // and try the conversion again.
          ustr[unicodeLength++] = (PRUnichar)0xFFFD;
          ustr += unicodeLength;

          unicodeDecoder->Reset();
        }
        aData += ++aLength;
        consumedLength += aLength;
        aLength = originalLength - consumedLength;
        convertedLength += unicodeLength;
        unicodeLength = bufferLength - convertedLength;
      } while (NS_FAILED(rv) && (originalLength > consumedLength) && (bufferLength > convertedLength));
      aString.SetLength(convertedLength);
    }
  }
  return rv;
}

/**
 * Get the "final" URI for a channel.  This is either the same as GetURI or
 * GetOriginalURI, depending on whether this channel has
 * nsIChanel::LOAD_REPLACE set.  For channels without that flag set, the final
 * URI is the original URI, while for ones with the flag the final URI is the
 * channel URI.
 */
static nsresult
NS_GetFinalChannelURI(nsIChannel* channel, nsIURI** uri)
{
    *uri = nsnull;
    nsLoadFlags loadFlags = 0;
    nsresult rv = channel->GetLoadFlags(&loadFlags);
    NS_ENSURE_SUCCESS(rv, rv);
    
    if (loadFlags & nsIChannel::LOAD_REPLACE) {
        return channel->GetURI(uri);
    }
    
    return channel->GetOriginalURI(uri);
}

NS_IMETHODIMP
nsScriptLoader::OnStreamComplete(nsIStreamLoader* aLoader,
                                 nsISupports* aContext,
                                 nsresult aStatus,
                                 PRUint32 stringLen,
                                 const PRUint8* string)
{
  nsresult rv;
  nsScriptLoadRequest* request = NS_STATIC_CAST(nsScriptLoadRequest*, aContext);
  NS_ASSERTION(request, "null request in stream complete handler");
  if (!request) {
    return NS_ERROR_FAILURE;
  }

  if (NS_FAILED(aStatus)) {
    if (request->mIsModuleDep || request->mIsDynamicImport) {
      if (request->mIsDynamicImport) {
        FinishDynamicImport(request, aStatus, nsnull);
      }
      if (request->mParentModule) {
        MaybeCompleteParentModule(request, aStatus);
      }
      return NS_OK;
    }
    nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);
    queue.RemoveObject(request);
    FireScriptAvailable(aStatus, request, EmptyString());
    ProcessPendingReqests();
    return NS_OK;
  }

  // If we don't have a document, then we need to abort further
  // evaluation.
  if (!mDocument) {
    if (request->mIsModuleDep || request->mIsDynamicImport) {
      if (request->mIsDynamicImport) {
        FinishDynamicImport(request, NS_ERROR_NOT_AVAILABLE, nsnull);
      }
      if (request->mParentModule) {
        MaybeCompleteParentModule(request, NS_ERROR_NOT_AVAILABLE);
      }
      return NS_OK;
    }
    nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);
    queue.RemoveObject(request);
    FireScriptAvailable(NS_ERROR_NOT_AVAILABLE, request,
                        EmptyString());
    ProcessPendingReqests();
    return NS_OK;
  }

  // If the load returned an error page, then we need to abort
  nsCOMPtr<nsIRequest> req;
  rv = aLoader->GetRequest(getter_AddRefs(req));
  NS_ASSERTION(req, "StreamLoader's request went away prematurely");
  if (NS_FAILED(rv)) return rv;  // XXX Should this remove the pending request?
  nsCOMPtr<nsIHttpChannel> httpChannel(do_QueryInterface(req));
  if (httpChannel) {
    PRBool requestSucceeded;
    rv = httpChannel->GetRequestSucceeded(&requestSucceeded);
    if (NS_SUCCEEDED(rv) && !requestSucceeded) {
      if (request->mIsModuleDep || request->mIsDynamicImport) {
        if (request->mIsDynamicImport) {
          FinishDynamicImport(request, NS_ERROR_NOT_AVAILABLE, nsnull);
        }
        if (request->mParentModule) {
          MaybeCompleteParentModule(request, NS_ERROR_NOT_AVAILABLE);
        }
        return NS_OK;
      }
      nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);
      queue.RemoveObject(request);
      FireScriptAvailable(NS_ERROR_NOT_AVAILABLE, request,
                          EmptyString());
      ProcessPendingReqests();
      return NS_OK;
    }
  }

  nsCOMPtr<nsIChannel> channel = do_QueryInterface(req);
  NS_GetFinalChannelURI(channel, getter_AddRefs(request->mFinalURI));
  if (stringLen) {
    // Check the charset attribute to determine script charset.
    nsAutoString hintCharset;
    if (request->mElement) {
      request->mElement->GetScriptCharset(hintCharset);
    }
    rv = ConvertToUTF16(channel, string, stringLen, hintCharset, mDocument,
                        request->mScriptText);

    NS_ASSERTION(NS_SUCCEEDED(rv),
                 "Could not convert external JavaScript to Unicode!");
    if (NS_FAILED(rv)) {
      if (request->mIsModuleDep || request->mIsDynamicImport) {
        if (request->mIsDynamicImport) {
          FinishDynamicImport(request, rv, nsnull);
        }
        if (request->mParentModule) {
          MaybeCompleteParentModule(request, rv);
        }
        return NS_OK;
      }
      nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);
      queue.RemoveObject(request);
      FireScriptAvailable(rv, request, EmptyString());
      ProcessPendingReqests();
      return NS_OK;
    }

    if (!ShouldExecuteScript(mDocument, channel)) {
      if (request->mIsDeferred) {
        // Leaving it queued would hold back DOMContentLoaded for good.
        nsRefPtr<nsScriptLoadRequest> kungFuDeathGrip(request);
        mDeferredRequests.RemoveObject(request);
        ProcessPendingReqests();
      }
      if (request->mIsDynamicImport) {
        FinishDynamicImport(request, NS_ERROR_NOT_AVAILABLE, nsnull);
      }
      if (request->mParentModule) {
        MaybeCompleteParentModule(request, NS_ERROR_NOT_AVAILABLE);
      }
      return NS_ERROR_NOT_AVAILABLE;
    }
  }

  if (request->mIsModuleDep || request->mIsDynamicImport) {
    ProcessRequest(request);
    return NS_OK;
  }


  if (request->mIsDeferred) {
    // Runs from the deferred queue, after parsing and in document order.
    request->mLoading = PR_FALSE;
    ProcessPendingReqests();
    return NS_OK;
  }

  nsCOMArray<nsScriptLoadRequest>& queue = QueueForRequest(request);
  if (request->mIsAsync) {
    // Async classic scripts execute as soon as fetched (no ordering
    // requirement among async scripts), unless an execute blocker is active.
    if (mBlockerCount > 0) {
      request->mLoading = PR_FALSE;
      return NS_OK;
    }
    nsRefPtr<nsScriptLoadRequest> kungFuDeathGrip(request);
    queue.RemoveObject(request);
    ProcessRequest(request);
    ProcessPendingReqests();
    return NS_OK;
  }

  // If we're not the first in the pending list, we mark ourselves
  // as loaded and just stay on the list.
  NS_ASSERTION(queue.Count() > 0, "aContext is a pending request!");
  if (queue[0] != request) {
    request->mLoading = PR_FALSE;
    return NS_OK;
  }

  nsRefPtr<nsScriptLoadRequest> kungFuDeathGrip(request);
  queue.RemoveObject(request);
  ProcessRequest(request);

  // Process any pending requests
  ProcessPendingReqests();

  return NS_OK;
}

static nsresult
GetChannelPrincipal(nsIChannel* aChannel, nsIPrincipal** aPrincipal)
{
  NS_PRECONDITION(aChannel, "Must have channel!");
  nsCOMPtr<nsISupports> owner;
  aChannel->GetOwner(getter_AddRefs(owner));
  if (owner) {
    CallQueryInterface(owner, aPrincipal);
    if (*aPrincipal) {
      return NS_OK;
    }
  }

  // OK, get the principal from the URI.  Make sure this does the same thing
  // as nsDocument::Reset and nsXULDocument::StartDocumentLoad.
  nsCOMPtr<nsIURI> uri;
  nsresult rv = NS_GetFinalChannelURI(aChannel, getter_AddRefs(uri));
  NS_ENSURE_SUCCESS(rv, rv);

  return nsContentUtils::GetSecurityManager()->
    GetCodebasePrincipal(uri, aPrincipal);
}

/* static */
PRBool
nsScriptLoader::ShouldExecuteScript(nsIDocument* aDocument,
                                    nsIChannel* aChannel)
{
  if (!aChannel) {
    return PR_FALSE;
  }

  PRBool hasCert;
  nsIPrincipal *docPrincipal = aDocument->GetPrincipal();
  docPrincipal->GetHasCertificate(&hasCert);
  if (!hasCert) {
    return PR_TRUE;
  }

  nsCOMPtr<nsIPrincipal> channelPrincipal;
  nsresult rv = GetChannelPrincipal(aChannel,
                                    getter_AddRefs(channelPrincipal));
  NS_ENSURE_SUCCESS(rv, PR_FALSE);

  NS_ASSERTION(channelPrincipal, "Gotta have a principal here!");

  // If the document principal is a cert principal and is not the same
  // as the channel principal, then we don't execute the script.
  PRBool equal;
  rv = docPrincipal->Equals(channelPrincipal, &equal);
  return NS_SUCCEEDED(rv) && equal;
}

NS_IMETHODIMP
nsScriptLoader::GetEnabled(PRBool *aEnabled)
{
  NS_ENSURE_ARG_POINTER(aEnabled);
  *aEnabled = mEnabled;
  return NS_OK;
}

NS_IMETHODIMP
nsScriptLoader::SetEnabled(PRBool aEnabled)
{
  mEnabled = aEnabled;
  return NS_OK;
}

//////////////////////////////////////////////////////////////
// ES Modules, Import Maps, and Dynamic import()
//////////////////////////////////////////////////////////////

static JSClass rz_module_loader_class = {
  "RZModuleLoader", JSCLASS_HAS_PRIVATE,
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, JS_FinalizeStub,
  JSCLASS_NO_OPTIONAL_MEMBERS
};

static nsScriptLoader*
GetLoaderFromGlobal(JSContext* cx)
{
  JSObject* global = ::JS_GetGlobalObject(cx);
  if (!global) {
    return nsnull;
  }
  jsval v = JSVAL_VOID;
  if (!::JS_GetProperty(cx, global, "__rzModuleLoader", &v) ||
      !JSVAL_IS_OBJECT(v) || JSVAL_IS_NULL(v)) {
    return nsnull;
  }
  return NS_STATIC_CAST(nsScriptLoader*, ::JS_GetPrivate(cx, JSVAL_TO_OBJECT(v)));
}

static JSBool
RZImportNative(JSContext* cx, JSObject* obj, uintN argc, jsval* argv, jsval* rval)
{
  nsScriptLoader* loader = GetLoaderFromGlobal(cx);
  if (!loader || argc < 1) {
    *rval = JSVAL_VOID;
    return JS_TRUE;
  }
  JSString* str = ::JS_ValueToString(cx, argv[0]);
  if (!str) {
    return JS_FALSE;
  }
  const char* bytes = ::JS_GetStringBytes(str);
  nsCAutoString spec(bytes ? bytes : "");
  nsCOMPtr<nsIURI> resolved;
  nsCAutoString key;
  nsIURI* baseURI = loader->mCurrentModuleURI ?
                    loader->mCurrentModuleURI.get() : nsnull;
  if (NS_SUCCEEDED(loader->ResolveModuleSpecifier(spec, baseURI,
                                                  getter_AddRefs(resolved),
                                                  key))) {
    PRBool evaluated = PR_FALSE;
    JSObject* nsObj = loader->LookupModuleNamespace(key, &evaluated);
    if (nsObj) {
      *rval = OBJECT_TO_JSVAL(nsObj);
      return JS_TRUE;
    }
  }
  JSObject* empty = ::JS_NewObject(cx, nsnull, nsnull, nsnull);
  *rval = empty ? OBJECT_TO_JSVAL(empty) : JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
RZExportNative(JSContext* cx, JSObject* obj, uintN argc, jsval* argv, jsval* rval)
{
  nsScriptLoader* loader = GetLoaderFromGlobal(cx);
  if (loader && loader->mCurrentModuleNamespace && argc >= 2) {
    JSString* nameStr = ::JS_ValueToString(cx, argv[0]);
    if (!nameStr) {
      return JS_FALSE;
    }
    const char* name = ::JS_GetStringBytes(nameStr);
    if (name) {
      ::JS_SetProperty(cx, loader->mCurrentModuleNamespace, name, &argv[1]);
    }
  }
  *rval = (argc >= 2) ? argv[1] : JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
RZExportAllNative(JSContext* cx, JSObject* obj, uintN argc, jsval* argv, jsval* rval)
{
  nsScriptLoader* loader = GetLoaderFromGlobal(cx);
  if (loader && loader->mCurrentModuleNamespace && argc >= 1 &&
      JSVAL_IS_OBJECT(argv[0]) && !JSVAL_IS_NULL(argv[0])) {
    JSObject* src = JSVAL_TO_OBJECT(argv[0]);
    JSIdArray* ids = ::JS_Enumerate(cx, src);
    if (ids) {
      for (jsint i = 0; i < ids->length; i++) {
        jsval idval = JSVAL_VOID;
        if (::JS_IdToValue(cx, ids->vector[i], &idval) && JSVAL_IS_STRING(idval)) {
          const char* prop = ::JS_GetStringBytes(JSVAL_TO_STRING(idval));
          if (prop && strcmp(prop, "default") != 0) {
            jsval v = JSVAL_VOID;
            if (::JS_GetProperty(cx, src, prop, &v)) {
              ::JS_SetProperty(cx, loader->mCurrentModuleNamespace, prop, &v);
            }
          }
        }
      }
      ::JS_DestroyIdArray(cx, ids);
    }
  }
  *rval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
RZDynamicImportNative(JSContext* cx, JSObject* obj, uintN argc, jsval* argv, jsval* rval)
{
  nsScriptLoader* loader = GetLoaderFromGlobal(cx);
  JSObject* global = ::JS_GetGlobalObject(cx);
  if (!loader || !global || argc < 1) {
    *rval = JSVAL_VOID;
    return JS_TRUE;
  }

  JSString* specStr = ::JS_ValueToString(cx, argv[0]);
  if (!specStr) {
    return JS_FALSE;
  }
  const char* bytes = ::JS_GetStringBytes(specStr);
  nsCAutoString spec(bytes ? bytes : "");

  // Create a native Promise and capture its resolve/reject callbacks via
  // the principal-authorized __rzMakeDynPromise helper.
  jsval boxVal = JSVAL_VOID;
  if (!::JS_CallFunctionName(cx, global, "__rzMakeDynPromise",
                             0, nsnull, &boxVal) ||
      !JSVAL_IS_OBJECT(boxVal) || JSVAL_IS_NULL(boxVal)) {
    return JS_FALSE;
  }

  JSObject* boxObj = JSVAL_TO_OBJECT(boxVal);
  jsval promiseVal = JSVAL_VOID, resVal = JSVAL_VOID, rejVal = JSVAL_VOID;
  ::JS_GetProperty(cx, boxObj, "p", &promiseVal);
  ::JS_GetProperty(cx, boxObj, "res", &resVal);
  ::JS_GetProperty(cx, boxObj, "rej", &rejVal);

  JSObject* resolveFn = (JSVAL_IS_OBJECT(resVal) && !JSVAL_IS_NULL(resVal)) ? JSVAL_TO_OBJECT(resVal) : nsnull;
  JSObject* rejectFn = (JSVAL_IS_OBJECT(rejVal) && !JSVAL_IS_NULL(rejVal)) ? JSVAL_TO_OBJECT(rejVal) : nsnull;

  loader->StartDynamicImport(cx, spec, resolveFn, rejectFn);
  *rval = promiseVal;
  return JS_TRUE;
}

static void
EnsureModuleHelpers(JSContext* cx, JSObject* global, nsScriptLoader* loader)
{
  jsval existing = JSVAL_VOID;
  if (::JS_GetProperty(cx, global, "__rzModuleLoader", &existing) &&
      JSVAL_IS_OBJECT(existing) && !JSVAL_IS_NULL(existing)) {
    ::JS_SetPrivate(cx, JSVAL_TO_OBJECT(existing), loader);
    return;
  }

  JSObject* loaderObj = ::JS_NewObject(cx, &rz_module_loader_class, nsnull, nsnull);
  if (loaderObj) {
    ::JS_SetPrivate(cx, loaderObj, loader);
    jsval lv = OBJECT_TO_JSVAL(loaderObj);
    ::JS_DefineProperty(cx, global, "__rzModuleLoader", lv, nsnull, nsnull, 0);
  }

  ::JS_DefineFunction(cx, global, "__rzImport", RZImportNative, 1, 0);
  ::JS_DefineFunction(cx, global, "__rzExport", RZExportNative, 2, 0);
  ::JS_DefineFunction(cx, global, "__rzExportAll", RZExportAllNative, 1, 0);
  ::JS_DefineFunction(cx, global, "__rzDynamicImport", RZDynamicImportNative, 1, 0);
}

nsScriptLoader*
nsScriptLoader::GetLoaderFromJS(JSContext* cx)
{
  return GetLoaderFromGlobal(cx);
}

JSObject*
nsScriptLoader::LookupModuleNamespace(const nsACString& aSpec,
                                      PRBool* aEvaluated)
{
  for (PRInt32 i = 0; i < mModuleCache.Count(); i++) {
    RZModuleEntry* entry = NS_STATIC_CAST(RZModuleEntry*, mModuleCache[i]);
    if (entry && entry->mSpec.Equals(aSpec)) {
      if (aEvaluated) {
        *aEvaluated = entry->mEvaluated;
      }
      return entry->mNamespace;
    }
  }
  if (aEvaluated) {
    *aEvaluated = PR_FALSE;
  }
  return nsnull;
}

JSObject*
nsScriptLoader::GetOrCreateModuleNamespace(JSContext* cx,
                                           const nsACString& aSpec,
                                           PRBool* aAlreadyEvaluated)
{
  JSObject* existing = LookupModuleNamespace(aSpec, aAlreadyEvaluated);
  if (existing) {
    return existing;
  }

  JSObject* nsObj = ::JS_NewObject(cx, nsnull, nsnull, nsnull);
  if (!nsObj) {
    return nsnull;
  }

  RZModuleEntry* entry = new RZModuleEntry();
  if (!entry) {
    return nsnull;
  }
  entry->mSpec = aSpec;
  entry->mNamespace = nsObj;
  entry->mEvaluated = PR_FALSE;
  mModuleJSContext = cx;
  ::JS_AddNamedRoot(cx, &entry->mNamespace, "RZModuleNamespace");
  mModuleCache.AppendElement(entry);

  if (aAlreadyEvaluated) {
    *aAlreadyEvaluated = PR_FALSE;
  }
  return nsObj;
}

nsresult
nsScriptLoader::ParseImportMap(const nsAString& aJson, nsIURI* aBaseURI)
{
  NS_ConvertUTF16toUTF8 utf8(aJson);
  const char* p = utf8.get();
  if (!p) {
    return NS_OK;
  }

  // Locate "imports" object in JSON
  const char* importsPos = strstr(p, "\"imports\"");
  if (!importsPos) {
    return NS_OK;
  }
  const char* brace = strchr(importsPos + 9, '{');
  if (!brace) {
    return NS_OK;
  }
  brace++;

  while (*brace && *brace != '}') {
    while (*brace && (*brace == ' ' || *brace == '\t' || *brace == '\n' ||
           *brace == '\r' || *brace == ',')) {
      brace++;
    }
    if (*brace == '}' || !*brace) {
      break;
    }
    if (*brace != '"') {
      brace++;
      continue;
    }
    brace++;
    const char* keyStart = brace;
    while (*brace && *brace != '"') {
      if (*brace == '\\' && brace[1]) {
        brace += 2;
      } else {
        brace++;
      }
    }
    if (!*brace) {
      break;
    }
    nsCString* key = new nsCString(keyStart, brace - keyStart);
    brace++;

    while (*brace && *brace != ':') {
      brace++;
    }
    if (*brace != ':') {
      delete key;
      break;
    }
    brace++;
    while (*brace && (*brace == ' ' || *brace == '\t' || *brace == '\n' || *brace == '\r')) {
      brace++;
    }
    if (*brace != '"') {
      delete key;
      continue;
    }
    brace++;
    const char* valStart = brace;
    while (*brace && *brace != '"') {
      if (*brace == '\\' && brace[1]) {
        brace += 2;
      } else {
        brace++;
      }
    }
    if (!*brace) {
      delete key;
      break;
    }
    nsCAutoString rawTarget(valStart, brace - valStart);
    brace++;

    nsCString* resolvedTarget = new nsCString(rawTarget);
    if (aBaseURI) {
      nsCOMPtr<nsIURI> uri;
      if (NS_SUCCEEDED(NS_NewURI(getter_AddRefs(uri), rawTarget, nsnull, aBaseURI))) {
        nsCAutoString spec;
        if (NS_SUCCEEDED(uri->GetSpec(spec))) {
          *resolvedTarget = spec;
        }
      }
    }
    mImportMapKeys.AppendElement(key);
    mImportMapTargets.AppendElement(resolvedTarget);
  }
  return NS_OK;
}

nsresult
nsScriptLoader::ResolveModuleSpecifier(const nsACString& aSpec,
                                       nsIURI* aBaseURI,
                                       nsIURI** aResolvedURI,
                                       nsACString& aOutKey)
{
  nsCAutoString spec(aSpec);
  nsCAutoString mapped(spec);

  // Check exact importmap match first, then prefix match ending with '/'
  PRInt32 i;
  PRBool matched = PR_FALSE;
  for (i = 0; i < mImportMapKeys.Count(); i++) {
    nsCString* k = NS_STATIC_CAST(nsCString*, mImportMapKeys[i]);
    nsCString* t = NS_STATIC_CAST(nsCString*, mImportMapTargets[i]);
    if (k && t && spec.Equals(*k)) {
      mapped = *t;
      matched = PR_TRUE;
      break;
    }
  }
  if (!matched) {
    for (i = 0; i < mImportMapKeys.Count(); i++) {
      nsCString* k = NS_STATIC_CAST(nsCString*, mImportMapKeys[i]);
      nsCString* t = NS_STATIC_CAST(nsCString*, mImportMapTargets[i]);
      if (k && t && k->Length() > 0 && (*k)[k->Length() - 1] == '/' &&
          StringBeginsWith(spec, *k)) {
        mapped = *t;
        mapped.Append(Substring(spec, k->Length()));
        matched = PR_TRUE;
        break;
      }
    }
  }

  nsIURI* base = aBaseURI;
  if (!base && mDocument) {
    base = mDocument->GetDocumentURI();
  }

  nsCOMPtr<nsIURI> uri;
  nsresult rv = NS_NewURI(getter_AddRefs(uri), mapped, nsnull, base);
  if (NS_FAILED(rv)) {
    return rv;
  }

  rv = uri->GetSpec(aOutKey);
  if (NS_FAILED(rv)) {
    return rv;
  }

  NS_ADDREF(*aResolvedURI = uri);
  return NS_OK;
}

void
nsScriptLoader::ExtractModuleSpecifiers(const nsAString& aScript,
                                        nsVoidArray& aOutSpecs)
{
  NS_ConvertUTF16toUTF8 src(aScript);
  const char* p = src.get();
  if (!p) {
    return;
  }

  while (*p) {
    // Skip whitespace
    while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ';')) {
      p++;
    }
    if (!*p) {
      break;
    }

    // Skip // and /* */ comments
    if (p[0] == '/' && p[1] == '/') {
      p += 2;
      while (*p && *p != '\n') p++;
      continue;
    }
    if (p[0] == '/' && p[1] == '*') {
      p += 2;
      while (*p && !(p[0] == '*' && p[1] == '/')) p++;
      if (*p) p += 2;
      continue;
    }

    PRBool isImport = (strncmp(p, "import", 6) == 0 &&
                       (p[6] == ' ' || p[6] == '\t' || p[6] == '\'' || p[6] == '"' || p[6] == '{' || p[6] == '*'));
    PRBool isExport = (strncmp(p, "export", 6) == 0 &&
                       (p[6] == ' ' || p[6] == '\t' || p[6] == '{' || p[6] == '*'));

    if (isImport || isExport) {
      p += 6;
      // Scan until ';' or newline (or after `from "..."` / `import "..."`)
      PRBool sawFrom = PR_FALSE;
      while (*p && *p != ';' && *p != '\n' && *p != '\r') {
        if (strncmp(p, "from", 4) == 0 &&
            (p[4] == ' ' || p[4] == '\t' || p[4] == '\'' || p[4] == '"')) {
          sawFrom = PR_TRUE;
          p += 4;
          continue;
        }
        if ((*p == '"' || *p == '\'') && (isImport || sawFrom)) {
          char quote = *p++;
          const char* start = p;
          while (*p && *p != quote && *p != '\n') {
            if (*p == '\\' && p[1]) p += 2;
            else p++;
          }
          if (*p == quote) {
            nsCString* spec = new nsCString(start, p - start);
            aOutSpecs.AppendElement(spec);
            p++;
            break;
          }
          break;
        }
        if (*p == '{') {
          while (*p && *p != '}') p++;
          if (*p == '}') p++;
          continue;
        }
        p++;
      }
      continue;
    }

    // Skip to next statement boundary or keyword
    while (*p && *p != ';' && *p != '\n' && *p != '\r') {
      if (*p == '"' || *p == '\'') {
        char q = *p++;
        while (*p && *p != q) {
          if (*p == '\\' && p[1]) p += 2;
          else p++;
        }
        if (*p) p++;
      } else {
        p++;
      }
    }
  }
}

nsresult
nsScriptLoader::FetchModuleDependencies(nsScriptLoadRequest* aRequest,
                                        const nsAString& aScript)
{
  if (!mDocument) {
    return NS_ERROR_FAILURE;
  }

  nsVoidArray specs;
  ExtractModuleSpecifiers(aScript, specs);

  nsIURI* baseURI = aRequest->mFinalURI ? aRequest->mFinalURI.get()
                                        : aRequest->mURI.get();
  if (!baseURI) {
    baseURI = mDocument->GetDocumentURI();
  }

  nsCOMPtr<nsILoadGroup> loadGroup = mDocument->GetDocumentLoadGroup();
  nsIScriptGlobalObject* globalObject = mDocument->GetScriptGlobalObject();
  nsCOMPtr<nsIInterfaceRequestor> prompter;
  if (globalObject) {
    nsIDocShell* docshell = globalObject->GetDocShell();
    prompter = do_QueryInterface(docshell);
  }

  nsVoidArray seenKeys;
  PRInt32 i;
  for (i = 0; i < specs.Count(); i++) {
    nsCString* rawSpec = NS_STATIC_CAST(nsCString*, specs[i]);
    if (!rawSpec) {
      continue;
    }

    nsCOMPtr<nsIURI> depURI;
    nsCAutoString key;
    if (NS_SUCCEEDED(ResolveModuleSpecifier(*rawSpec, baseURI,
                                            getter_AddRefs(depURI), key))) {
      PRBool alreadySeen = PR_FALSE;
      PRInt32 j;
      for (j = 0; j < seenKeys.Count(); j++) {
        nsCString* seen = NS_STATIC_CAST(nsCString*, seenKeys[j]);
        if (seen && seen->Equals(key)) {
          alreadySeen = PR_TRUE;
          break;
        }
      }
      PRBool evaluated = PR_FALSE;
      if (!alreadySeen &&
          !LookupModuleNamespace(key, &evaluated) &&
          !aRequest->IsModuleInAncestorChain(key)) {
        nsCString* seenCopy = new nsCString(key);
        if (seenCopy) {
          seenKeys.AppendElement(seenCopy);
        }
        nsRefPtr<nsScriptLoadRequest> depReq =
          new nsScriptLoadRequest(nsnull, nsnull, aRequest->mJSVersion, PR_FALSE);
        if (depReq) {
          depReq->mIsModule = PR_TRUE;
          depReq->mIsModuleDep = PR_TRUE;
          depReq->mIsInline = PR_FALSE;
          depReq->mURI = depURI;
          depReq->mModuleSpec = key;
          depReq->mParentModule = aRequest;

          nsCOMPtr<nsIChannel> channel;
          nsresult rv = NS_NewChannel(getter_AddRefs(channel), depURI, nsnull,
                                      loadGroup, prompter, nsIRequest::LOAD_NORMAL);
          if (NS_SUCCEEDED(rv) && channel) {
            nsCOMPtr<nsIStreamLoader> loader;
            rv = NS_NewStreamLoader(getter_AddRefs(loader), channel, this, depReq);
            if (NS_SUCCEEDED(rv)) {
              aRequest->mPendingDeps++;
            }
          }
        }
      }
    }
    delete rawSpec;
  }
  specs.Clear();
  for (i = 0; i < seenKeys.Count(); i++) {
    delete NS_STATIC_CAST(nsCString*, seenKeys[i]);
  }
  seenKeys.Clear();
  return NS_OK;
}

void
nsScriptLoader::MaybeCompleteParentModule(nsScriptLoadRequest* aDepRequest,
                                          nsresult aStatus)
{
  nsRefPtr<nsScriptLoadRequest> parent = aDepRequest->mParentModule;
  aDepRequest->mParentModule = nsnull;
  if (!parent) {
    return;
  }
  if (parent->mPendingDeps > 0) {
    parent->mPendingDeps--;
  }
  if (parent->mPendingDeps == 0) {
    ProcessRequest(parent);
  }
}

nsresult
nsScriptLoader::EvaluateModuleCode(JSContext* cx,
                                     nsScriptLoadRequest* aRequest,
                                     const nsAString& aScript,
                                     JSObject** aOutNamespace)
{
  if (!mDocument) {
    return NS_ERROR_FAILURE;
  }
  nsIScriptGlobalObject* globalObject = mDocument->GetScriptGlobalObject();
  if (!globalObject) {
    return NS_ERROR_FAILURE;
  }
  nsCOMPtr<nsIScriptContext> context = globalObject->GetContext();
  if (!context) {
    return NS_ERROR_FAILURE;
  }
  JSObject* global = globalObject->GetGlobalJSObject();
  if (!global) {
    return NS_ERROR_FAILURE;
  }

  EnsureModuleHelpers(cx, global, this);

  nsIPrincipal* principal = mDocument->GetPrincipal();
  jsval mkVal = JSVAL_VOID;
  if (!::JS_GetProperty(cx, global, "__rzMakeDynPromise", &mkVal) ||
      JSVAL_IS_VOID(mkVal)) {
    PRBool mkUndef = PR_FALSE;
    context->EvaluateString(
      NS_LITERAL_STRING("function __rzMakeDynPromise(){var r,j;var p=new Promise(function(a,b){r=a;j=b;});return {p:p,res:r,rej:j};}"),
      global, principal, "module-helper", 1, aRequest->mJSVersion, nsnull, &mkUndef);
  }

  nsIURI* uri = aRequest->mFinalURI ? aRequest->mFinalURI.get()
                                    : aRequest->mURI.get();
  nsCAutoString spec(aRequest->mModuleSpec);
  if (spec.IsEmpty() && uri) {
    uri->GetSpec(spec);
  }

  JSObject* nsObj = nsnull;
  if (aRequest->mIsModuleDep || !aRequest->mIsInline || aRequest->mIsDynamicImport) {
    PRBool alreadyEvaluated = PR_FALSE;
    nsObj = GetOrCreateModuleNamespace(cx, spec, &alreadyEvaluated);
    if (alreadyEvaluated) {
      if (aOutNamespace) {
        *aOutNamespace = nsObj;
      }
      return NS_OK;
    }
  } else {
    nsObj = ::JS_NewObject(cx, nsnull, nsnull, nsnull);
  }

  nsCAutoString savedSpec(mCurrentModuleSpec);
  nsCOMPtr<nsIURI> savedURI(mCurrentModuleURI);
  JSObject* savedNs = mCurrentModuleNamespace;

  mCurrentModuleSpec = spec;
  mCurrentModuleURI = uri;
  mCurrentModuleNamespace = nsObj;

  PRBool isUndefined;
  nsresult rv = context->EvaluateString(aScript, global, principal,
                                        spec.get(), aRequest->mLineNo,
                                        aRequest->mJSVersion, nsnull,
                                        &isUndefined);

  if (aRequest->mIsModuleDep || !aRequest->mIsInline || aRequest->mIsDynamicImport) {
    for (PRInt32 i = 0; i < mModuleCache.Count(); i++) {
      RZModuleEntry* entry = NS_STATIC_CAST(RZModuleEntry*, mModuleCache[i]);
      if (entry && entry->mSpec.Equals(spec)) {
        entry->mEvaluated = PR_TRUE;
        break;
      }
    }
  }

  mCurrentModuleSpec = savedSpec;
  mCurrentModuleURI = savedURI;
  mCurrentModuleNamespace = savedNs;

  if (aOutNamespace) {
    *aOutNamespace = nsObj;
  }
  return rv;
}

nsresult
nsScriptLoader::StartDynamicImport(JSContext* cx,
                                     const nsACString& aSpec,
                                     JSObject* aResolveFn,
                                     JSObject* aRejectFn)
{
  nsIURI* baseURI = mCurrentModuleURI ? mCurrentModuleURI.get()
                                      : (mDocument ? mDocument->GetDocumentURI() : nsnull);
  nsCOMPtr<nsIURI> targetURI;
  nsCAutoString key;
  nsresult rv = ResolveModuleSpecifier(aSpec, baseURI, getter_AddRefs(targetURI), key);
  if (NS_FAILED(rv)) {
    if (aRejectFn) {
      jsval errVal = STRING_TO_JSVAL(::JS_NewStringCopyZ(cx, "Module resolution failed"));
      jsval rval;
      ::JS_CallFunctionValue(cx, ::JS_GetGlobalObject(cx),
                             OBJECT_TO_JSVAL(aRejectFn), 1, &errVal, &rval);
    }
    return rv;
  }

  PRBool evaluated = PR_FALSE;
  JSObject* cachedNs = LookupModuleNamespace(key, &evaluated);
  if (cachedNs && evaluated) {
    if (aResolveFn) {
      jsval nsVal = OBJECT_TO_JSVAL(cachedNs);
      jsval rval;
      ::JS_CallFunctionValue(cx, ::JS_GetGlobalObject(cx),
                             OBJECT_TO_JSVAL(aResolveFn), 1, &nsVal, &rval);
    }
    return NS_OK;
  }

  nsRefPtr<nsScriptLoadRequest> req =
    new nsScriptLoadRequest(nsnull, nsnull, ::JS_VersionToString(JSVERSION_DEFAULT), PR_FALSE);
  if (!req) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  req->mIsModule = PR_TRUE;
  req->mIsDynamicImport = PR_TRUE;
  req->mIsInline = PR_FALSE;
  req->mURI = targetURI;
  req->mModuleSpec = key;
  req->mPromiseCx = cx;
  req->mResolveFn = aResolveFn;
  req->mRejectFn = aRejectFn;
  if (req->mResolveFn) {
    ::JS_AddNamedRoot(cx, &req->mResolveFn, "RZDynImportResolve");
  }
  if (req->mRejectFn) {
    ::JS_AddNamedRoot(cx, &req->mRejectFn, "RZDynImportReject");
  }

  nsCOMPtr<nsILoadGroup> loadGroup = mDocument ? mDocument->GetDocumentLoadGroup() : nsnull;
  nsCOMPtr<nsIInterfaceRequestor> prompter;
  if (mDocument && mDocument->GetScriptGlobalObject()) {
    nsIDocShell* docshell = mDocument->GetScriptGlobalObject()->GetDocShell();
    prompter = do_QueryInterface(docshell);
  }

  nsCOMPtr<nsIChannel> channel;
  rv = NS_NewChannel(getter_AddRefs(channel), targetURI, nsnull,
                     loadGroup, prompter, nsIRequest::LOAD_NORMAL);
  if (NS_SUCCEEDED(rv) && channel) {
    nsCOMPtr<nsIStreamLoader> loader;
    rv = NS_NewStreamLoader(getter_AddRefs(loader), channel, this, req);
  }
  if (NS_FAILED(rv)) {
    FinishDynamicImport(req, rv, nsnull);
  }
  return rv;
}

void
nsScriptLoader::FinishDynamicImport(nsScriptLoadRequest* aRequest,
                                    nsresult aStatus,
                                    JSObject* aNamespace)
{
  if (!aRequest || !aRequest->mPromiseCx) {
    return;
  }
  JSContext* cx = aRequest->mPromiseCx;
  JSObject* global = ::JS_GetGlobalObject(cx);
  nsCOMPtr<nsIJSContextStack> stack =
    do_GetService("@mozilla.org/js/xpc/ContextStack;1");
  PRBool pushed = PR_FALSE;
  if (stack && NS_SUCCEEDED(stack->Push(cx))) {
    pushed = PR_TRUE;
  }
  jsval rval = JSVAL_VOID;
  if (NS_SUCCEEDED(aStatus) && aNamespace && aRequest->mResolveFn) {
    jsval nsVal = OBJECT_TO_JSVAL(aNamespace);
    ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(aRequest->mResolveFn),
                           1, &nsVal, &rval);
  } else if (aRequest->mRejectFn) {
    jsval errVal = STRING_TO_JSVAL(::JS_NewStringCopyZ(cx, "Failed to load module"));
    ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(aRequest->mRejectFn),
                           1, &errVal, &rval);
  }
  ::JS_DrainMicrotasks(cx);
  if (pushed) {
    stack->Pop(nsnull);
  }
}
