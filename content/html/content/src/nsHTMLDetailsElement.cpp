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

/* RetroZilla (card 174): HTML5 <details> disclosure element. A closed
   <details> (without the "open" attribute) hides its non-<summary> children
   via the UA stylesheet (layout/style/html.css); clicking the first
   <summary> child toggles the "open" attribute and fires a "toggle" event.
   The JS-visible details.open property is provided by the DOM shim in
   nsGenericHTMLElement.cpp and reflects the "open" boolean attribute. */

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
#include "nsHTMLAtoms.h"
#include "nsPresContext.h"
#include "nsIEventStateManager.h"
#include "nsGUIEvent.h"


class nsHTMLDetailsElement : public nsGenericHTMLElement,
                             public nsIDOMHTMLElement
{
public:
  nsHTMLDetailsElement(nsINodeInfo *aNodeInfo);
  virtual ~nsHTMLDetailsElement();

  // nsISupports
  NS_DECL_ISUPPORTS_INHERITED

  // nsIDOMNode
  NS_FORWARD_NSIDOMNODE_NO_CLONENODE(nsGenericHTMLElement::)

  // nsIDOMElement
  NS_FORWARD_NSIDOMELEMENT(nsGenericHTMLElement::)

  // nsIDOMHTMLElement
  NS_FORWARD_NSIDOMHTMLELEMENT(nsGenericHTMLElement::)

  // nsIContent
  virtual nsresult SetAttr(PRInt32 aNameSpaceID, nsIAtom* aName,
                           nsIAtom* aPrefix, const nsAString& aValue,
                           PRBool aNotify);
  virtual nsresult UnsetAttr(PRInt32 aNameSpaceID, nsIAtom* aAttr,
                             PRBool aNotify);
  virtual nsresult HandleDOMEvent(nsPresContext* aPresContext,
                                  nsEvent* aEvent, nsIDOMEvent** aDOMEvent,
                                  PRUint32 aFlags,
                                  nsEventStatus* aEventStatus);

protected:
  // First <summary> element child (the toggle handle), or nsnull.
  nsIContent* GetFirstSummaryChild();

  // PR_TRUE if aTarget is the first <summary> child or inside it.
  PRBool IsSummaryTarget(nsIContent* aTarget);

  // Flip the "open" attribute, updating rendering via attribute notification.
  void ToggleOpen();

  // Fire a trusted, bubbling "toggle" event on this element.
  void DispatchToggleEvent();
};


NS_IMPL_NS_NEW_HTML_ELEMENT(Details)


nsHTMLDetailsElement::nsHTMLDetailsElement(nsINodeInfo *aNodeInfo)
  : nsGenericHTMLElement(aNodeInfo)
{
}

nsHTMLDetailsElement::~nsHTMLDetailsElement()
{
}


NS_IMPL_ADDREF_INHERITED(nsHTMLDetailsElement, nsGenericElement)
NS_IMPL_RELEASE_INHERITED(nsHTMLDetailsElement, nsGenericElement)


NS_HTML_CONTENT_INTERFACE_MAP_BEGIN(nsHTMLDetailsElement, nsGenericHTMLElement)
  NS_INTERFACE_MAP_ENTRY(nsIDOMHTMLElement)
  /* HTMLSpanElement's classinfo is based on nsIDOMHTMLElement, so it wraps
     any nsGenericHTMLElement-derived content (same trick as <template>). */
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(HTMLSpanElement)
NS_HTML_CONTENT_INTERFACE_MAP_END


NS_IMPL_DOM_CLONENODE(nsHTMLDetailsElement)


nsIContent*
nsHTMLDetailsElement::GetFirstSummaryChild()
{
  PRUint32 count = GetChildCount();
  PRUint32 i;
  for (i = 0; i < count; i++) {
    nsIContent* child = GetChildAt(i);
    nsINodeInfo* ni = child ? child->GetNodeInfo() : nsnull;
    if (ni && ni->Equals(nsHTMLAtoms::summary)) {
      return child;
    }
  }
  return nsnull;
}

PRBool
nsHTMLDetailsElement::IsSummaryTarget(nsIContent* aTarget)
{
  nsIContent* summary = GetFirstSummaryChild();
  if (!summary) {
    return PR_FALSE;
  }
  nsIContent* node = aTarget;
  while (node && node != this) {
    if (node == summary) {
      return PR_TRUE;
    }
    node = node->GetParent();
  }
  return PR_FALSE;
}

void
nsHTMLDetailsElement::ToggleOpen()
{
  nsCOMPtr<nsIAtom> openAtom = do_GetAtom("open");
  if (!openAtom) {
    return;
  }
  if (HasAttr(kNameSpaceID_None, openAtom)) {
    UnsetAttr(kNameSpaceID_None, openAtom, PR_TRUE);
  }
  else {
    SetAttr(kNameSpaceID_None, openAtom, nsnull, EmptyString(), PR_TRUE);
  }
}

nsresult
nsHTMLDetailsElement::SetAttr(PRInt32 aNameSpaceID, nsIAtom* aName,
                              nsIAtom* aPrefix, const nsAString& aValue,
                              PRBool aNotify)
{
  nsCOMPtr<nsIAtom> openAtom = do_GetAtom("open");
  PRBool trackToggle = (aNotify && aNameSpaceID == kNameSpaceID_None &&
                        aName && openAtom && aName == openAtom &&
                        GetOwnerDoc() != nsnull);
  PRBool wasOpen = trackToggle ? HasAttr(kNameSpaceID_None, aName) : PR_FALSE;

  nsresult rv = nsGenericHTMLElement::SetAttr(aNameSpaceID, aName, aPrefix,
                                              aValue, aNotify);
  NS_ENSURE_SUCCESS(rv, rv);

  if (trackToggle && !wasOpen && HasAttr(kNameSpaceID_None, aName)) {
    DispatchToggleEvent();
  }
  return rv;
}

nsresult
nsHTMLDetailsElement::UnsetAttr(PRInt32 aNameSpaceID, nsIAtom* aAttr,
                                PRBool aNotify)
{
  nsCOMPtr<nsIAtom> openAtom = do_GetAtom("open");
  PRBool trackToggle = (aNotify && aNameSpaceID == kNameSpaceID_None &&
                        aAttr && openAtom && aAttr == openAtom &&
                        GetOwnerDoc() != nsnull);
  PRBool wasOpen = trackToggle ? HasAttr(kNameSpaceID_None, aAttr) : PR_FALSE;

  nsresult rv = nsGenericHTMLElement::UnsetAttr(aNameSpaceID, aAttr, aNotify);
  NS_ENSURE_SUCCESS(rv, rv);

  if (trackToggle && wasOpen && !HasAttr(kNameSpaceID_None, aAttr)) {
    DispatchToggleEvent();
  }
  return rv;
}

void
nsHTMLDetailsElement::DispatchToggleEvent()
{
  nsCOMPtr<nsIDOMDocumentEvent> domDoc = do_QueryInterface(GetOwnerDoc());
  if (!domDoc) {
    return;
  }
  nsCOMPtr<nsIDOMEvent> toggleEvent;
  domDoc->CreateEvent(NS_LITERAL_STRING("Events"),
                      getter_AddRefs(toggleEvent));
  if (!toggleEvent) {
    return;
  }
  nsCOMPtr<nsIPrivateDOMEvent> privateEvent(do_QueryInterface(toggleEvent));
  if (!privateEvent) {
    return;
  }
  toggleEvent->InitEvent(NS_LITERAL_STRING("toggle"), PR_TRUE, PR_FALSE);
  privateEvent->SetTrusted(PR_TRUE);

  nsCOMPtr<nsIDOMEventTarget> target =
    do_QueryInterface(NS_STATIC_CAST(nsIDOMNode*, this));
  if (target) {
    PRBool defaultActionEnabled;
    target->DispatchEvent(toggleEvent, &defaultActionEnabled);
  }
}

nsresult
nsHTMLDetailsElement::HandleDOMEvent(nsPresContext* aPresContext,
                                     nsEvent* aEvent, nsIDOMEvent** aDOMEvent,
                                     PRUint32 aFlags,
                                     nsEventStatus* aEventStatus)
{
  nsresult rv = nsGenericHTMLElement::HandleDOMEvent(aPresContext, aEvent,
                                                     aDOMEvent, aFlags,
                                                     aEventStatus);
  NS_ENSURE_SUCCESS(rv, rv);

  if (!aPresContext || !aEvent || !aEventStatus) {
    return NS_OK;
  }
  /* Only a plain bubble-phase left click toggles; skip the capture pass and
     the system-event pass so the toggle happens exactly once. */
  if (aEvent->message != NS_MOUSE_LEFT_CLICK) {
    return NS_OK;
  }
  if (aFlags & (NS_EVENT_FLAG_CAPTURE | NS_EVENT_FLAG_SYSTEM_EVENT)) {
    return NS_OK;
  }
  if (*aEventStatus == nsEventStatus_eConsumeNoDefault) {
    return NS_OK;
  }

  /* Determine what was clicked: prefer the DOM event's target (works for
     script-dispatched events), fall back to the event state manager's
     current target (real mouse clicks). */
  nsCOMPtr<nsIContent> target;
  if (aDOMEvent && *aDOMEvent) {
    nsCOMPtr<nsIDOMEventTarget> domTarget;
    (*aDOMEvent)->GetTarget(getter_AddRefs(domTarget));
    target = do_QueryInterface(domTarget);
  }
  if (!target) {
    aPresContext->EventStateManager()->GetEventTargetContent(aEvent,
                                                              getter_AddRefs(target));
  }
  if (!target || !IsSummaryTarget(target)) {
    return NS_OK;
  }

  ToggleOpen();
  *aEventStatus = nsEventStatus_eConsumeNoDefault;
  return NS_OK;
}
