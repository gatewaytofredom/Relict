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
 * Portions created by the Initial Developer are Copyright (C) 2001
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *   RetroZilla team
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either the GNU General Public License Version 2 or later (the "GPL"),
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

/* RetroZilla (card 173): gfx-side glue for @font-face loading.
   The actual download/WOFF-decode/platform-registration lives in the
   header nsRZUserFontSet.h (shared with layout/style, which cannot link
   against gfxshared_s.a).  This translation unit additionally registers an
   observer for the "retrozilla-user-font-face" topic so that gfx consumers
   (e.g. toolkit/XUL builds where gfxshared_s is linked wholesale) can also
   receive @font-face notifications: the subject is an nsISupportsString
   holding the absolute src URL and the observer data is the family name. */

#include "nsRZUserFontSet.h"

#include "nsIServiceManager.h"
#include "nsIObserverService.h"
#include "nsISupportsPrimitives.h"
#include "nsIObserver.h"

#define RZ_USER_FONT_FACE_TOPIC "retrozilla-user-font-face"

class nsRZUserFontObserver : public nsIObserver
{
public:
  NS_DECL_ISUPPORTS

  NS_IMETHOD Observe(nsISupports* aSubject, const char* aTopic,
                     const PRUnichar* aData)
  {
    if (!aSubject || !aTopic || !aData) {
      return NS_OK;
    }
    if (strcmp(aTopic, RZ_USER_FONT_FACE_TOPIC) != 0) {
      return NS_OK;
    }
    nsCOMPtr<nsISupportsString> urlStr = do_QueryInterface(aSubject);
    if (!urlStr) {
      return NS_OK;
    }
    nsAutoString url;
    urlStr->GetData(url);
    if (url.IsEmpty()) {
      return NS_OK;
    }
    RZLoadUserFontFace(nsDependentString(aData), EmptyString(), EmptyString(),
                       url);
    return NS_OK;
  }
};

NS_IMPL_ADDREF(nsRZUserFontObserver)
NS_IMPL_RELEASE(nsRZUserFontObserver)

NS_INTERFACE_MAP_BEGIN(nsRZUserFontObserver)
  NS_INTERFACE_MAP_ENTRY(nsIObserver)
  NS_INTERFACE_MAP_ENTRY(nsISupports)
NS_INTERFACE_MAP_END

/* Registered when this library is loaded. */
static void RZRegisterUserFontObserver()
{
  nsCOMPtr<nsIObserverService> obsServ =
    do_GetService("@mozilla.org/observer-service;1");
  if (!obsServ) {
    return;
  }
  nsRZUserFontObserver* obs = new nsRZUserFontObserver();
  if (obs) {
    /* ownsWeak = PR_FALSE: the observer service holds a strong reference
       for the process lifetime. */
    obsServ->AddObserver(obs, RZ_USER_FONT_FACE_TOPIC, PR_FALSE);
  }
}

static struct RZUserFontObserverInit {
  RZUserFontObserverInit() { RZRegisterUserFontObserver(); }
} sRZUserFontObserverInit;
