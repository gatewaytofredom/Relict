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

#include "nspr.h"
#include "nsBlobHandler.h"
#include "nsBlobChannel.h"
#include "nsIURL.h"
#include "nsIComponentManager.h"
#include "nsIServiceManager.h"
#include "nsNetCID.h"

static NS_DEFINE_CID(kSimpleURICID, NS_SIMPLEURI_CID);

nsBlobHandler::nsBlobHandler()
{
}

nsBlobHandler::~nsBlobHandler()
{
}

NS_IMPL_ISUPPORTS1(nsBlobHandler, nsIProtocolHandler)

NS_METHOD
nsBlobHandler::Create(nsISupports* aOuter, const nsIID& aIID, void* *aResult)
{
  nsBlobHandler* ph = new nsBlobHandler();
  if (!ph) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  NS_ADDREF(ph);
  nsresult rv = ph->QueryInterface(aIID, aResult);
  NS_RELEASE(ph);
  return rv;
}

NS_IMETHODIMP
nsBlobHandler::GetScheme(nsACString& aResult)
{
  aResult.AssignLiteral("blob");
  return NS_OK;
}

NS_IMETHODIMP
nsBlobHandler::GetDefaultPort(PRInt32* aResult)
{
  *aResult = -1;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobHandler::GetProtocolFlags(PRUint32* aResult)
{
  *aResult = URI_NORELATIVE | URI_NOAUTH;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobHandler::NewURI(const nsACString& aSpec, const char* aCharset,
                      nsIURI* aBaseURI, nsIURI** aResult)
{
  nsresult rv;

  nsIURI* url;
  rv = CallCreateInstance(kSimpleURICID, &url);
  if (NS_FAILED(rv)) {
    return rv;
  }

  rv = url->SetSpec(aSpec);
  if (NS_FAILED(rv)) {
    NS_RELEASE(url);
    return rv;
  }

  *aResult = url;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobHandler::NewChannel(nsIURI* aURI, nsIChannel** aResult)
{
  NS_ENSURE_ARG_POINTER(aURI);
  NS_ENSURE_ARG_POINTER(aResult);

  nsresult rv;
  nsBlobChannel* channel;
  rv = nsBlobChannel::Create(nsnull, NS_GET_IID(nsIBlobChannel),
                             (void**)&channel);
  if (NS_FAILED(rv)) {
    return rv;
  }

  rv = channel->Init(aURI);
  if (NS_FAILED(rv)) {
    NS_RELEASE(channel);
    return rv;
  }

  *aResult = channel;
  return NS_OK;
}

NS_IMETHODIMP
nsBlobHandler::AllowPort(PRInt32 aPort, const char* aScheme, PRBool* aResult)
{
  *aResult = PR_FALSE;
  return NS_OK;
}
