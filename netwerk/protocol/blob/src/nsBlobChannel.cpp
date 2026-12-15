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

#include "nsBlobChannel.h"
#include "nsBlobRegistry.h"
#include "nsIStringStream.h"
#include "nsIInputStream.h"
#include "nsNetUtil.h"
#include "nsCRT.h"
#include "prprf.h"

nsBlobChannel::nsBlobChannel()
  : mContentLength(-1),
    mLoadFlags(nsIRequest::LOAD_NORMAL),
    mStatus(NS_OK),
    mOpened(PR_FALSE),
    mPending(PR_FALSE)
{
  mContentCharset.AssignLiteral("UTF-8");
}

nsBlobChannel::~nsBlobChannel()
{
}

NS_INTERFACE_MAP_BEGIN(nsBlobChannel)
  NS_INTERFACE_MAP_ENTRY(nsIRequest)
  NS_INTERFACE_MAP_ENTRY(nsIChannel)
  NS_INTERFACE_MAP_ENTRY(nsIBlobChannel)
  NS_INTERFACE_MAP_ENTRY_AMBIGUOUS(nsISupports, nsIChannel)
NS_INTERFACE_MAP_END

NS_IMPL_ADDREF(nsBlobChannel)
NS_IMPL_RELEASE(nsBlobChannel)

NS_METHOD
nsBlobChannel::Create(nsISupports* aOuter, const nsIID& aIID, void* *aResult)
{
  nsBlobChannel* channel = new nsBlobChannel();
  if (!channel) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  NS_ADDREF(channel);
  nsresult rv = channel->QueryInterface(aIID, aResult);
  NS_RELEASE(channel);
  return rv;
}

nsresult
nsBlobChannel::Init(nsIURI* uri)
{
  NS_ENSURE_ARG(uri);

  mURI = uri;
  mOriginalURI = uri;

  nsCAutoString spec;
  nsresult rv = uri->GetSpec(spec);
  NS_ENSURE_SUCCESS(rv, rv);

  /* The registry key is the spec without the "blob:" scheme prefix. */
  if (spec.Length() > 5 && nsCRT::strncmp(spec.get(), "blob:", 5) == 0) {
    mKey = Substring(spec, 5);
  } else {
    mKey = spec;
  }

  return NS_OK;
}

////////////////////////////////////////////////////////////////////////////////
// nsIRequest methods:

NS_IMETHODIMP
nsBlobChannel::GetName(nsACString& aName)
{
  return mURI->GetSpec(aName);
}

NS_IMETHODIMP
nsBlobChannel::IsPending(PRBool* aPending)
{
  NS_ENSURE_ARG_POINTER(aPending);
  *aPending = mPending;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetStatus(nsresult* aStatus)
{
  NS_ENSURE_ARG_POINTER(aStatus);
  *aStatus = mStatus;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::Cancel(nsresult aStatus)
{
  mStatus = aStatus;
  mPending = PR_FALSE;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::Suspend()
{
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::Resume()
{
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetLoadGroup(nsILoadGroup** aLoadGroup)
{
  NS_ENSURE_ARG_POINTER(aLoadGroup);
  *aLoadGroup = mLoadGroup;
  NS_IF_ADDREF(*aLoadGroup);
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetLoadGroup(nsILoadGroup* aLoadGroup)
{
  mLoadGroup = aLoadGroup;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetLoadFlags(nsLoadFlags* aLoadFlags)
{
  NS_ENSURE_ARG_POINTER(aLoadFlags);
  *aLoadFlags = mLoadFlags;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetLoadFlags(nsLoadFlags aLoadFlags)
{
  mLoadFlags = aLoadFlags;
  return NS_OK;
}

////////////////////////////////////////////////////////////////////////////////
// nsIChannel methods:

NS_IMETHODIMP
nsBlobChannel::GetOriginalURI(nsIURI** aOriginalURI)
{
  NS_ENSURE_ARG_POINTER(aOriginalURI);
  *aOriginalURI = mOriginalURI;
  NS_IF_ADDREF(*aOriginalURI);
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetOriginalURI(nsIURI* aOriginalURI)
{
  mOriginalURI = aOriginalURI;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetURI(nsIURI** aURI)
{
  NS_ENSURE_ARG_POINTER(aURI);
  *aURI = mURI;
  NS_IF_ADDREF(*aURI);
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::Open(nsIInputStream** aStream)
{
  NS_ENSURE_ARG_POINTER(aStream);
  *aStream = nsnull;

  nsCAutoString data, type;
  nsresult rv = nsBlobURLRegistry::GetInstance()->Lookup(mKey, data, type);
  if (NS_FAILED(rv)) {
    return rv;
  }
  return NS_NewCStringInputStream(aStream, data);
}

NS_IMETHODIMP
nsBlobChannel::AsyncOpen(nsIStreamListener* aListener, nsISupports* aContext)
{
  NS_ENSURE_ARG_POINTER(aListener);

  nsCOMPtr<nsIChannel> kungFuDeathGrip(this);

  mListener = aListener;
  mListenerContext = aContext;

  nsCAutoString data, type;
  nsresult rv = nsBlobURLRegistry::GetInstance()->Lookup(mKey, data, type);
  if (NS_FAILED(rv)) {
    /* Revoked or unknown blob URL: report an async failure so that
       consumers (e.g. XHR) get a normal error notification. */
    mStatus = rv;
    mPending = PR_TRUE;
    nsresult rv2 = mListener->OnStartRequest(this, mListenerContext);
    mPending = PR_FALSE;
    mListener->OnStopRequest(this, mListenerContext, rv);
    mListener = nsnull;
    mListenerContext = nsnull;
    return rv2;
  }

  if (!type.IsEmpty()) {
    mContentType = type;
  } else {
    mContentType.AssignLiteral("text/plain");
  }
  mContentLength = data.Length();

  mStatus = NS_OK;
  mOpened = PR_TRUE;
  mPending = PR_TRUE;

  rv = mListener->OnStartRequest(this, mListenerContext);
  if (NS_SUCCEEDED(rv)) {
    nsCOMPtr<nsIInputStream> stream;
    rv = NS_NewCStringInputStream(getter_AddRefs(stream), data);
    if (NS_SUCCEEDED(rv)) {
      PRUint32 count = 0;
      rv = stream->Available(&count);
      if (NS_SUCCEEDED(rv)) {
        rv = mListener->OnDataAvailable(this, mListenerContext, stream, 0,
                                         count);
      }
    }
  }
  mPending = PR_FALSE;
  mListener->OnStopRequest(this, mListenerContext, rv);
  mListener = nsnull;
  mListenerContext = nsnull;

  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetOwner(nsISupports** aOwner)
{
  NS_ENSURE_ARG_POINTER(aOwner);
  *aOwner = mOwner;
  NS_IF_ADDREF(*aOwner);
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetOwner(nsISupports* aOwner)
{
  mOwner = aOwner;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetNotificationCallbacks(nsIInterfaceRequestor** aCallbacks)
{
  NS_ENSURE_ARG_POINTER(aCallbacks);
  *aCallbacks = mCallbacks;
  NS_IF_ADDREF(*aCallbacks);
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetNotificationCallbacks(nsIInterfaceRequestor* aCallbacks)
{
  mCallbacks = aCallbacks;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetSecurityInfo(nsISupports** aSecurityInfo)
{
  NS_ENSURE_ARG_POINTER(aSecurityInfo);
  *aSecurityInfo = nsnull;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetContentType(nsACString& aContentType)
{
  aContentType = mContentType;
  if (aContentType.IsEmpty()) {
    aContentType.AssignLiteral("text/plain");
  }
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetContentType(const nsACString& aContentType)
{
  mContentType = aContentType;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetContentCharset(nsACString& aContentCharset)
{
  aContentCharset = mContentCharset;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetContentCharset(const nsACString& aContentCharset)
{
  mContentCharset = aContentCharset;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::GetContentLength(PRInt32* aContentLength)
{
  NS_ENSURE_ARG_POINTER(aContentLength);
  *aContentLength = mContentLength;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobChannel::SetContentLength(PRInt32 aContentLength)
{
  mContentLength = aContentLength;
  return NS_OK;
}

////////////////////////////////////////////////////////////////////////////////
// nsIBlobChannel methods:

NS_IMETHODIMP
nsBlobChannel::GetHeader(const nsACString& aName, nsACString& aValue)
{
  aValue.Truncate();

  nsCAutoString lower(aName);
  PRInt32 li;
  for (li = 0; li < lower.Length(); li++) {
    char c = lower[li];
    if (c >= 'A' && c <= 'Z') {
      lower.SetCharAt((char)(c - 'A' + 'a'), li);
    }
  }

  if (lower.EqualsLiteral("content-type")) {
    GetContentType(aValue);
  } else if (lower.EqualsLiteral("content-length")) {
    char buf[32];
    PR_snprintf(buf, sizeof(buf), "%d", mContentLength);
    aValue = buf;
  } else if (lower.EqualsLiteral("content-charset")) {
    aValue = mContentCharset;
  } else if (lower.EqualsLiteral("access-control-allow-origin")) {
    /* blob: responses are CORS-readable from any origin with the
       wildcard, which credentialed requests must not match (enforced
       client-side in nsXMLHttpRequest). */
    aValue.AssignLiteral("*");
  }
  return NS_OK;
}
