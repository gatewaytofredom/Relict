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
 * The Original Code is RetroZilla code.
 *
 * The Initial Developer of the Original Code is
 * the RetroZilla project.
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

/* RetroZilla (card 176): HTML5 <dialog> element.

   A closed <dialog> (without the "open" attribute) is hidden by the UA
   stylesheet (layout/style/html.css: "dialog:not([open]) { display: none; }"),
   so closed modals never leak onto the page.

   The JS API (show(), showModal(), close(returnValue), the open boolean
   property and the returnValue property, plus the Escape-key "cancel"
   dismissal) is installed per window by RZInstallDialogShim() below, called
   from RZInstallDOMShims() in nsGenericHTMLElement.cpp. The shim drives the
   "open" attribute, so this C++ class only fires the trusted, non-bubbling
   "close" event whenever the "open" attribute is removed (UnsetAttr hook):
   Gecko 1.8 does not deliver script-dispatched "close" events to listeners,
   so the event must be created and marked trusted here, like the card-174
   "toggle" event on <details>. */

#include "nsCOMPtr.h"
#include "nsReadableUtils.h"
#include "nsGenericHTMLElement.h"
#include "nsIDOMHTMLElement.h"
#include "nsIDOMEventReceiver.h"
#include "nsIDOMNode.h"
#include "nsIDOMEvent.h"
#include "nsIDOMEventTarget.h"
#include "nsIDOMDocumentEvent.h"
#include "nsIPrivateDOMEvent.h"
#include "nsIDocument.h"
#include "nsINodeInfo.h"
#include "nsIAtom.h"
#include "nsINameSpaceManager.h"
#include "nsIPresShell.h"
#include "nsPresContext.h"
#include "nsGUIEvent.h"
#include "nsIScriptGlobalObject.h"
#include "nsIScriptContext.h"
#include "nsIXPConnect.h"
#include "jsapi.h"

class nsGlobalWindow;
/* Defined in dom/src/base/shims/nsRZShimRegistry.cpp; declared here so this
   file can evaluate its shim on a window without new headers. */
PRBool RZShimEvalOnWindow(nsGlobalWindow* aWin, JSObject* aGlobal,
                          const char* aScript, const char* aFileName);


class nsHTMLDialogElement : public nsGenericHTMLElement,
                            public nsIDOMHTMLElement
{
public:
  nsHTMLDialogElement(nsINodeInfo *aNodeInfo);
  virtual ~nsHTMLDialogElement();

  // nsISupports
  NS_DECL_ISUPPORTS_INHERITED

  // nsIDOMNode
  NS_FORWARD_NSIDOMNODE_NO_CLONENODE(nsGenericHTMLElement::)

  // nsIDOMElement
  NS_FORWARD_NSIDOMELEMENT(nsGenericHTMLElement::)

  // nsIDOMHTMLElement
  NS_FORWARD_NSIDOMHTMLELEMENT(nsGenericHTMLElement::)

  // nsIContent: fire a trusted "close" event when the "open" attribute is
  // removed (that is what close() / Escape dismissal do), and handle
  // Escape keydown events dispatched via the KeyboardEvent constructor shim.
  virtual nsresult UnsetAttr(PRInt32 aNameSpaceID, nsIAtom* aAttr,
                             PRBool aNotify);
  virtual nsresult HandleDOMEvent(nsPresContext* aPresContext,
                                  nsEvent* aEvent, nsIDOMEvent** aDOMEvent,
                                  PRUint32 aFlags,
                                  nsEventStatus* aEventStatus);

protected:
  // Fire a trusted, non-bubbling event of the given type on this element.
  void DispatchSimpleEvent(const nsAString& aType, PRBool aCancelable);
  // Fire a trusted, non-bubbling, cancelable "cancel" event; returns PR_TRUE
  // if not preventDefault()ed.
  PRBool DispatchCancelEvent();
};


NS_IMPL_NS_NEW_HTML_ELEMENT(Dialog)


nsHTMLDialogElement::nsHTMLDialogElement(nsINodeInfo *aNodeInfo)
  : nsGenericHTMLElement(aNodeInfo)
{
}

nsHTMLDialogElement::~nsHTMLDialogElement()
{
}


NS_IMPL_ADDREF_INHERITED(nsHTMLDialogElement, nsGenericElement)
NS_IMPL_RELEASE_INHERITED(nsHTMLDialogElement, nsGenericElement)


NS_HTML_CONTENT_INTERFACE_MAP_BEGIN(nsHTMLDialogElement, nsGenericHTMLElement)
  NS_INTERFACE_MAP_ENTRY(nsIDOMHTMLElement)
  /* HTMLSpanElement's classinfo is based on nsIDOMHTMLElement, so it wraps
     any nsGenericHTMLElement-derived content (same trick as <details>). */
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(HTMLSpanElement)
NS_HTML_CONTENT_INTERFACE_MAP_END


NS_IMPL_DOM_CLONENODE(nsHTMLDialogElement)


nsresult
nsHTMLDialogElement::UnsetAttr(PRInt32 aNameSpaceID, nsIAtom* aAttr,
                               PRBool aNotify)
{
  nsresult rv = nsGenericHTMLElement::UnsetAttr(aNameSpaceID, aAttr, aNotify);
  NS_ENSURE_SUCCESS(rv, rv);

  /* When the "open" attribute is removed the dialog is closed: fire the
     trusted, non-bubbling "close" event (script-dispatched "close" events
     are not delivered by this Gecko, so this must be done here). */
  nsCOMPtr<nsIAtom> openAtom = do_GetAtom("open");
  if (aNotify && aNameSpaceID == kNameSpaceID_None && aAttr && openAtom &&
      aAttr == openAtom && GetOwnerDoc() &&
      !HasAttr(kNameSpaceID_None, aAttr)) {
    DispatchSimpleEvent(NS_LITERAL_STRING("close"), PR_FALSE);
  }
  return rv;
}

void
nsHTMLDialogElement::DispatchSimpleEvent(const nsAString& aType,
                                         PRBool aCancelable)
{
  /* Gecko 1.8 registers addEventListener("close") under the XUL close
     message (NS_XUL_CLOSE), not under the user-defined hash, so a generic
     "Events" event named "close" never reaches the listener. Dispatch the
     real XUL close message through the pres shell instead, exactly the way
     content dispatches other trusted events (e.g. DOMActivate); the event
     is marked non-bubbling so it stays on the dialog and cannot close the
     browser window. */
  nsPresContext* presContext = GetPresContext();
  if (!presContext) {
    return;
  }
  nsCOMPtr<nsIPresShell> shell = presContext->GetPresShell();
  if (!shell) {
    return;
  }
  nsEvent event(PR_TRUE, NS_XUL_CLOSE);
  event.flags |= NS_EVENT_FLAG_CANT_BUBBLE;
  if (!aCancelable) {
    event.flags |= NS_EVENT_FLAG_CANT_CANCEL;
  }
  nsEventStatus status = nsEventStatus_eIgnore;
  shell->HandleDOMEventWithTarget(this, &event, &status);
}

PRBool
nsHTMLDialogElement::DispatchCancelEvent()
{
  nsCOMPtr<nsIDOMDocumentEvent> domDoc = do_QueryInterface(GetOwnerDoc());
  if (!domDoc) {
    return PR_TRUE;
  }
  nsCOMPtr<nsIDOMEvent> cancelEvent;
  domDoc->CreateEvent(NS_LITERAL_STRING("Events"),
                      getter_AddRefs(cancelEvent));
  if (!cancelEvent) {
    return PR_TRUE;
  }
  nsCOMPtr<nsIPrivateDOMEvent> privateEvent(do_QueryInterface(cancelEvent));
  if (!privateEvent) {
    return PR_TRUE;
  }
  cancelEvent->InitEvent(NS_LITERAL_STRING("cancel"), PR_FALSE, PR_TRUE);
  privateEvent->SetTrusted(PR_TRUE);

  nsCOMPtr<nsIDOMEventTarget> target =
    do_QueryInterface(NS_STATIC_CAST(nsIDOMNode*, this));
  PRBool defaultActionEnabled = PR_TRUE;
  if (target) {
    target->DispatchEvent(cancelEvent, &defaultActionEnabled);
  }
  return defaultActionEnabled;
}

static PRBool
IsEscapeJSKeyboardEvent(JSContext* aCx, JSObject* aEvObj)
{
  if (!aCx || !aEvObj) {
    return PR_FALSE;
  }
  jsval v = JSVAL_VOID;
  if (JS_GetProperty(aCx, aEvObj, "keyCode", &v) &&
      !JSVAL_IS_VOID(v) && !JSVAL_IS_NULL(v)) {
    jsint kc = 0;
    if (JS_ValueToECMAInt32(aCx, v, &kc) && kc == 27) {
      return PR_TRUE;
    }
  }
  v = JSVAL_VOID;
  if (JS_GetProperty(aCx, aEvObj, "which", &v) &&
      !JSVAL_IS_VOID(v) && !JSVAL_IS_NULL(v)) {
    jsint w = 0;
    if (JS_ValueToECMAInt32(aCx, v, &w) && w == 27) {
      return PR_TRUE;
    }
  }
  v = JSVAL_VOID;
  if (JS_GetProperty(aCx, aEvObj, "key", &v) && JSVAL_IS_STRING(v)) {
    JSString* ks = JSVAL_TO_STRING(v);
    if (ks) {
      const PRUnichar* ch =
        NS_REINTERPRET_CAST(const PRUnichar*, JS_GetStringChars(ks));
      size_t len = JS_GetStringLength(ks);
      if (ch) {
        nsDependentString keyStr(ch, NS_STATIC_CAST(PRUint32, len));
        if (keyStr.EqualsLiteral("Escape") || keyStr.EqualsLiteral("Esc")) {
          return PR_TRUE;
        }
      }
    }
  }
  v = JSVAL_VOID;
  if (JS_GetProperty(aCx, aEvObj, "__rzEscape", &v) && v == JSVAL_TRUE) {
    return PR_TRUE;
  }
  return PR_FALSE;
}

nsresult
nsHTMLDialogElement::HandleDOMEvent(nsPresContext* aPresContext,
                                    nsEvent* aEvent, nsIDOMEvent** aDOMEvent,
                                    PRUint32 aFlags,
                                    nsEventStatus* aEventStatus)
{
  nsresult rv = nsGenericHTMLElement::HandleDOMEvent(aPresContext, aEvent,
                                                     aDOMEvent, aFlags,
                                                     aEventStatus);
  NS_ENSURE_SUCCESS(rv, rv);

  if (!aEvent || !aEventStatus) {
    return NS_OK;
  }
  if (aFlags & (NS_EVENT_FLAG_CAPTURE | NS_EVENT_FLAG_SYSTEM_EVENT)) {
    return NS_OK;
  }
  if (*aEventStatus == nsEventStatus_eConsumeNoDefault) {
    return NS_OK;
  }
  /* KeyboardEvent constructor shim creates doc.createEvent('Events') with
     type 'keydown' (NS_USER_DEFINED_EVENT), which Gecko 1.8 does not route
     to addEventListener('keydown', ...). Intercept it here for open modals. */
  if (aEvent->message != NS_USER_DEFINED_EVENT || !aDOMEvent || !*aDOMEvent) {
    return NS_OK;
  }

  nsAutoString evType;
  (*aDOMEvent)->GetType(evType);
  if (!evType.EqualsLiteral("keydown")) {
    return NS_OK;
  }

  nsCOMPtr<nsIAtom> openAtom = do_GetAtom("open");
  if (!openAtom || !HasAttr(kNameSpaceID_None, openAtom)) {
    return NS_OK;
  }

  nsIDocument* doc = GetOwnerDoc();
  if (!doc) {
    return NS_OK;
  }
  nsIScriptGlobalObject* sgo = doc->GetScriptGlobalObject();
  if (!sgo) {
    return NS_OK;
  }
  nsIScriptContext* scx = sgo->GetContext();
  JSContext* cx = scx ? NS_STATIC_CAST(JSContext*, scx->GetNativeContext())
                      : nsnull;
  JSObject* global = sgo->GetGlobalJSObject();
  if (!cx || !global) {
    return NS_OK;
  }

  nsCOMPtr<nsIXPConnect> xpc = do_GetService(nsIXPConnect::GetCID());
  if (!xpc) {
    return NS_OK;
  }

  nsCOMPtr<nsIXPConnectJSObjectHolder> evHolder;
  if (NS_FAILED(xpc->WrapNative(cx, global, *aDOMEvent,
                                NS_GET_IID(nsIDOMEvent),
                                getter_AddRefs(evHolder))) || !evHolder) {
    return NS_OK;
  }
  JSObject* evObj = nsnull;
  evHolder->GetJSObject(&evObj);
  if (!IsEscapeJSKeyboardEvent(cx, evObj)) {
    return NS_OK;
  }

  nsCOMPtr<nsIXPConnectJSObjectHolder> dlgHolder;
  if (NS_FAILED(xpc->WrapNative(cx, global,
                                NS_STATIC_CAST(nsIDOMNode*, this),
                                NS_GET_IID(nsIDOMNode),
                                getter_AddRefs(dlgHolder))) || !dlgHolder) {
    return NS_OK;
  }
  JSObject* dlgObj = nsnull;
  dlgHolder->GetJSObject(&dlgObj);
  if (!dlgObj) {
    return NS_OK;
  }

  jsval modalVal = JSVAL_VOID;
  JSBool isModal = JS_FALSE;
  if (JS_GetProperty(cx, dlgObj, "__rzModal", &modalVal) &&
      !JSVAL_IS_VOID(modalVal)) {
    JS_ValueToBoolean(cx, modalVal, &isModal);
  }
  if (!isModal) {
    return NS_OK;
  }

  PRBool proceed = DispatchCancelEvent();
  if (proceed) {
    jsval fval = JSVAL_FALSE;
    JS_SetProperty(cx, dlgObj, "__rzModal", &fval);
    UnsetAttr(kNameSpaceID_None, openAtom, PR_TRUE);
  }
  *aEventStatus = nsEventStatus_eConsumeNoDefault;
  return NS_OK;
}


/* RetroZilla (card 176): JS API shim for <dialog>. Installed per window by
   RZInstallDialogShim(), called from RZInstallDOMShims() in
   nsGenericHTMLElement.cpp. Each chunk is a separate string literal to stay
   under the VC6 2048-byte string literal limit. The shim only acts on
   elements whose tag is "dialog"; the "open" getter/setter also keeps the
   <details> behavior intact so it can safely replace the card-174
   details-only shim. Note: the shim never dispatches "close" itself (this
   Gecko does not deliver script-dispatched "close" events); removing the
   "open" attribute triggers the C++ UnsetAttr hook above, which fires the
   trusted "close" event. "cancel" IS deliverable from script, so the Escape
   handler below dispatches it directly. */
static const char kRZDialogShimJS1[] =
  "(function(){"
  "  var w = window;"
  "  if (!w || w.__rzDialogShimInstalled) return;"
  "  w.__rzDialogShimInstalled = true;"
  "  if (!w.HTMLElement || !w.HTMLElement.prototype) return;"
  "  var p = w.HTMLElement.prototype;"
  "  p.__defineGetter__('open', function(){"
  "    var tn = this.tagName;"
  "    if (tn && (tn.toLowerCase() == 'dialog' || tn.toLowerCase() == 'details')){"
  "      return this.hasAttribute('open');"
  "    }"
  "    return undefined;"
  "  });"
  "  p.__defineSetter__('open', function(v){"
  "    var tn = this.tagName;"
  "    if (tn && (tn.toLowerCase() == 'dialog' || tn.toLowerCase() == 'details')){"
  "      if (v) { this.setAttribute('open', ''); }"
  "      else { this.removeAttribute('open'); }"
  "    }"
  "  });"
  "  p.__defineGetter__('returnValue', function(){"
  "    var tn = this.tagName;"
  "    if (tn && tn.toLowerCase() == 'dialog'){"
  "      return this.__rzReturnValue ? this.__rzReturnValue : '';"
  "    }"
  "    return undefined;"
  "  });"
  "  p.__defineSetter__('returnValue', function(v){"
  "    var tn = this.tagName;"
  "    if (tn && tn.toLowerCase() == 'dialog'){"
  "      this.__rzReturnValue = String(v);"
  "    }"
  "  });"
  "  w.__rzIsDialog = function(el){"
  "    return el && el.tagName && el.tagName.toLowerCase() == 'dialog';"
  "  };"
  "  w.__rzFireDialogEvent = function(el, type, cancelable){"
  "    var evt = document.createEvent('Events');"
  "    evt.initEvent(type, false, cancelable);"
  "    return el.dispatchEvent(evt);"
  "  };"
  "})();";

static const char kRZDialogShimJS2[] =
  "(function(){"
  "  var w = window;"
  "  if (!w || !w.__rzDialogShimInstalled || !w.HTMLElement) return;"
  "  var p = w.HTMLElement.prototype;"
  "  p.show = function(){"
  "    if (w.__rzIsDialog(this) && !this.hasAttribute('open')){"
  "      this.__rzModal = false;"
  "      this.setAttribute('open', '');"
  "    }"
  "  };"
  "  p.showModal = function(){"
  "    if (w.__rzIsDialog(this) && !this.hasAttribute('open')){"
  "      this.setAttribute('open', '');"
  "      this.__rzModal = true;"
  "    }"
  "  };"
  "  p.close = function(rv){"
  "    if (!w.__rzIsDialog(this)) return;"
  "    if (rv !== undefined) { this.returnValue = rv; }"
  "    if (this.hasAttribute('open')){"
  "      this.__rzModal = false;"
  "      this.removeAttribute('open');"
  "    }"
  "  };"
  "})();";

static const char kRZDialogShimJS3[] =
  "(function(){"
  "  var w = window;"
  "  if (!w || !w.__rzDialogShimInstalled || !w.document) return;"
  "  function isEscape(e){"
  "    return e && (e.keyCode == 27 || e.which == 27 ||"
  "                 e.key === 'Escape' || e.key === 'Esc' ||"
  "                 e.__rzEscape === true);"
  "  }"
  "  function findModal(start){"
  "    var node = start;"
  "    while (node && node.nodeType == 1){"
  "      if (w.__rzIsDialog(node) && node.hasAttribute('open') && node.__rzModal){"
  "        return node;"
  "      }"
  "      node = node.parentNode;"
  "    }"
  "    var all = document.getElementsByTagName('dialog');"
  "    var found = null;"
  "    for (var i = 0; i < all.length; i++){"
  "      var d = all[i];"
  "      if (d.hasAttribute('open') && d.__rzModal) { found = d; }"
  "    }"
  "    return found;"
  "  }"
  "  w.document.addEventListener('keydown', function(e){"
  "    if (!isEscape(e)) return;"
  "    var dlg = findModal(e.target);"
  "    if (dlg){"
  "      var proceed = w.__rzFireDialogEvent(dlg, 'cancel', true);"
  "      if (proceed) { dlg.close(); }"
  "    }"
  "  }, false);"
  "})();";

/* RetroZilla (card 176): install the <dialog> JS API on a window global.
   Called from RZInstallDOMShims() in nsGenericHTMLElement.cpp. */
PRBool
RZInstallDialogShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!aWin || !aGlobal) {
    return PR_FALSE;
  }
  if (!RZShimEvalOnWindow(aWin, aGlobal, kRZDialogShimJS1, "rz-dialog-shim-1")) {
    return PR_FALSE;
  }
  if (!RZShimEvalOnWindow(aWin, aGlobal, kRZDialogShimJS2, "rz-dialog-shim-2")) {
    return PR_FALSE;
  }
  return RZShimEvalOnWindow(aWin, aGlobal, kRZDialogShimJS3, "rz-dialog-shim-3");
}
