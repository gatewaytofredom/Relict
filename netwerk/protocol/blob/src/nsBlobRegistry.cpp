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

#include "nsBlobRegistry.h"
#include "nsCRT.h"
#include "nsCOMPtr.h"
#include "nsServiceManagerUtils.h"
#include <string.h>
#include <stdio.h>

NS_IMPL_ISUPPORTS1(nsBlobURLRegistry, nsISupports)

nsBlobURLRegistry* nsBlobURLRegistry::sInstance = nsnull;

nsBlobURLRegistry::nsBlobURLRegistry()
{
}

nsBlobURLRegistry::~nsBlobURLRegistry()
{
  PRInt32 i;
  for (i = 0; i < mEntries.Count(); i++) {
    delete (nsBlobURLRegistryEntry*)mEntries.ElementAt(i);
  }
  mEntries.Clear();
}

nsBlobURLRegistry*
nsBlobURLRegistry::GetInstance()
{
  if (!sInstance) {
    /* Prefer the shared XPCOM service (single instance across all
       libraries); fall back to a library-local instance if the
       component is not registered. */
    nsCOMPtr<nsISupports> svc = do_GetService(NS_BLOBURLREGISTRY_CONTRACTID);
    if (svc) {
      /* The contract has exactly one implementation (this class), so
         the nsISupports pointer is the registry itself. */
      sInstance = (nsBlobURLRegistry*)(nsISupports*)svc.get();
      NS_ADDREF(sInstance);
      return sInstance;
    }
    sInstance = new nsBlobURLRegistry();
  }
  return sInstance;
}

static void
StripBlobFragment(const nsACString& aURL, nsCString& aOut)
{
  aOut = aURL;
  const char* p = aOut.get();
  const char* hash = strchr(p, '#');
  if (hash) {
    aOut.Truncate((PRUint32)(hash - p));
  }
}

nsresult
nsBlobURLRegistry::Register(const nsACString& aURL, const nsACString& aData,
                            const nsACString& aType)
{
  nsCAutoString cleanURL;
  StripBlobFragment(aURL, cleanURL);

  /* Replace an existing entry for the same URL, if any. */
  Unregister(cleanURL);

  nsBlobURLRegistryEntry* entry = new nsBlobURLRegistryEntry();
  if (!entry) {
    return NS_ERROR_OUT_OF_MEMORY;
  }
  entry->mURL = cleanURL;
  entry->mData = aData;
  entry->mType = aType;
  if (!mEntries.AppendElement(entry)) {
    delete entry;
    return NS_ERROR_OUT_OF_MEMORY;
  }
  return NS_OK;
}

nsresult
nsBlobURLRegistry::Unregister(const nsACString& aURL)
{
  nsCAutoString cleanURL;
  StripBlobFragment(aURL, cleanURL);
  if (cleanURL.IsEmpty()) {
    return NS_ERROR_FILE_NOT_FOUND;
  }

  nsCAutoString withScheme;
  if (cleanURL.Length() < 5 ||
      nsCRT::strncmp(cleanURL.get(), "blob:", 5) != 0) {
    withScheme.AssignLiteral("blob:");
    withScheme.Append(cleanURL);
  }

  PRBool removed = PR_FALSE;
  PRInt32 i;
  for (i = mEntries.Count() - 1; i >= 0; i--) {
    nsBlobURLRegistryEntry* entry =
      (nsBlobURLRegistryEntry*)mEntries.ElementAt(i);
    if (entry &&
        (entry->mURL.Equals(cleanURL) ||
         (!withScheme.IsEmpty() && entry->mURL.Equals(withScheme)))) {
      mEntries.RemoveElementAt(i);
      delete entry;
      removed = PR_TRUE;
    }
  }
  return removed ? NS_OK : NS_ERROR_FILE_NOT_FOUND;
}

nsresult
nsBlobURLRegistry::Lookup(const nsACString& aURL, nsCString& aData,
                          nsCString& aType)
{
  aData.Truncate();
  aType.Truncate();

  nsCAutoString cleanURL;
  StripBlobFragment(aURL, cleanURL);

  PRInt32 i;
  for (i = 0; i < mEntries.Count(); i++) {
    nsBlobURLRegistryEntry* entry =
      (nsBlobURLRegistryEntry*)mEntries.ElementAt(i);
    if (entry && entry->mURL.Equals(cleanURL)) {
      aData = entry->mData;
      aType = entry->mType;
      return NS_OK;
    }
  }

  /* Fall back to matching the UUID (last path segment), so a blob URL
     with a different embedded origin still resolves to the same blob
     (the CORS check in nsXMLHttpRequest decides whether the response
     may be read). */
  const char* slash = strrchr(cleanURL.get(), '/');
  if (slash && slash[1]) {
    nsCAutoString uuid;
    uuid = slash + 1;
    for (i = 0; i < mEntries.Count(); i++) {
      nsBlobURLRegistryEntry* entry =
        (nsBlobURLRegistryEntry*)mEntries.ElementAt(i);
      if (!entry) {
        continue;
      }
      nsCAutoString entryCopy;
      entryCopy = entry->mURL;
      const char* eslash = strrchr(entryCopy.get(), '/');
      if (eslash && eslash[1] && uuid.Equals(eslash + 1)) {
        aData = entry->mData;
        aType = entry->mType;
        return NS_OK;
      }
    }
  }

  return NS_ERROR_FILE_NOT_FOUND;
}

void
nsBlobURLRegistry::ClearForOrigin(const nsACString& aOrigin)
{
  if (aOrigin.IsEmpty()) {
    return;
  }
  /* Entries look like blob:<origin>/<uuid>. */
  nsCAutoString prefix;
  prefix.AssignLiteral("blob:");
  prefix.Append(aOrigin);
  prefix.AppendLiteral("/");

  PRInt32 i;
  for (i = mEntries.Count() - 1; i >= 0; i--) {
    nsBlobURLRegistryEntry* entry =
      (nsBlobURLRegistryEntry*)mEntries.ElementAt(i);
    if (entry && entry->mURL.BeginReading() &&
        entry->mURL.Length() > prefix.Length() &&
        nsCRT::strncmp(entry->mURL.BeginReading(), prefix.get(),
                       prefix.Length()) == 0) {
      mEntries.RemoveElementAt(i);
      delete entry;
    }
  }
}
