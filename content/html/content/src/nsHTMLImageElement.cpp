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
 * The Original Code is Mozilla Communicator client code.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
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
#include "nsIDOMHTMLImageElement.h"
#include "nsIDOMNSHTMLImageElement.h"
#include "nsIDOMEventReceiver.h"
#include "nsGenericHTMLElement.h"
#include "nsImageLoadingContent.h"
#include "nsHTMLAtoms.h"
#include "nsStyleConsts.h"
#include "nsPresContext.h"
#include "nsIPresShell.h"
#include "nsMappedAttributes.h"
#include "nsIJSNativeInitializer.h"
#include "nsSize.h"
#include "nsIDocument.h"
#include "nsIDOMWindowInternal.h"
#include "nsIDOMDocument.h"
#include "nsIScriptContext.h"
#include "nsIScriptGlobalObject.h"
#include "nsIURL.h"
#include "nsIIOService.h"
#include "nsIURL.h"
#include "nsIServiceManager.h"
#include "nsNetUtil.h"
#include "nsContentUtils.h"
#include "nsIFrame.h"
#include "nsIImageFrame.h"
#include "nsLayoutAtoms.h"
#include "nsNodeInfoManager.h"
#include "nsGUIEvent.h"
#include "nsContentPolicyUtils.h"
#include "nsIDOMWindow.h"

#include "imgIContainer.h"
#include "imgILoader.h"
#include "imgIRequest.h"
#include "imgIDecoderObserver.h"

#include "nsILoadGroup.h"

#include "nsRuleData.h"

#include "nsIJSContextStack.h"
#include "nsIXPConnect.h"
#include "nsIEventQueue.h"
#include "nsIEventQueueService.h"
#include "nsIDOMEventListener.h"
#include "nsIDOMEventTarget.h"
#include "nsIDOMEvent.h"
#include "nsVoidArray.h"
#include "jspromise.h"
#include "nsIView.h"
#include "nsImageMapUtils.h"
#include "nsIDOMHTMLMapElement.h"

// XXX nav attrs: suppress

/* RetroZilla (card 058): responsive image selection helpers. */

/* Evaluate a <source media> attribute against the viewport width in CSS px.
   Supports "all", "screen", and min-width/max-width px expressions (possibly
   comma-separated lists and "screen and (...)" forms). */
static PRBool
RZMediaMatches(const nsAString& aMedia, PRInt32 aViewportPx)
{
  if (aMedia.IsEmpty())
    return PR_TRUE;
  nsAutoString media(aMedia);
  media.StripWhitespace();
  // comma-separated list: any match wins
  PRInt32 start = 0;
  while (start <= (PRInt32)media.Length()) {
    PRInt32 comma = media.FindChar(',', start);
    nsAutoString term;
    if (comma < 0) {
      term = Substring(media, start);
      start = media.Length() + 1;
    } else {
      term = Substring(media, start, comma - start);
      start = comma + 1;
    }
    term.StripWhitespace();
    {
      PRInt32 li;
      for (li = 0; li < (PRInt32)term.Length(); li++) {
        PRUnichar c = term.CharAt(li);
        if (c >= 'A' && c <= 'Z')
          term.SetCharAt(c + ('a' - 'A'), li);
      }
    }
    if (term.IsEmpty() || term.EqualsLiteral("all") || term.EqualsLiteral("screen"))
      return PR_TRUE;
    // look for min-width: Npx / max-width: Npx
    PRBool ok = PR_TRUE;
    PRInt32 idx = term.Find("min-width:");
    if (idx >= 0) {
      PRInt32 v = 0;
      nsAutoString num;
      PRInt32 p = idx + 10;
      while (p < (PRInt32)term.Length() && (term.CharAt(p) == ' ' || (term.CharAt(p) >= '0' && term.CharAt(p) <= '9')))
        num.Append(term.CharAt(p++));
      v = num.ToInteger(&ok);
      if (!ok || aViewportPx < v)
        continue;
    }
    idx = term.Find("max-width:");
    if (idx >= 0) {
      PRInt32 v = 0;
      nsAutoString num;
      PRInt32 p = idx + 10;
      while (p < (PRInt32)term.Length() && (term.CharAt(p) == ' ' || (term.CharAt(p) >= '0' && term.CharAt(p) <= '9')))
        num.Append(term.CharAt(p++));
      v = num.ToInteger(&ok);
      if (!ok || aViewportPx > v)
        continue;
    }
    // plain "screen and ..." with no width constraints matches
    if (term.Find("screen") >= 0 || term.Find("only screen") >= 0)
      return PR_TRUE;
  }
  return PR_FALSE;
}

static PRBool
RZIsAsciiWhitespace(PRUnichar c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

/* Parse a srcset attribute and pick the best candidate for the viewport.
   Candidates are comma-separated "url [Nw|Nx]". Width descriptors: choose the
   smallest width >= viewport, else the largest. Density descriptors: choose
   the smallest density >= 1, else the largest, treating non-empty
   aImplicit1xSrc as an implicit 1x candidate if no explicit 1x is present. */
#define RZ_MAX_SRCSET 64
static void
RZSelectSrcsetCandidate(const nsAString& aSrcset, PRInt32 aViewportPx,
                        const nsAString& aImplicit1xSrc, nsAString& aOut)
{
  aOut.Truncate();
  nsAutoString list(aSrcset);
  nsAutoString urls[RZ_MAX_SRCSET];
  PRInt32 widths[RZ_MAX_SRCSET];
  float dens[RZ_MAX_SRCSET];
  PRInt32 n = 0;
  PRInt32 pos = 0;
  PRInt32 len = (PRInt32)list.Length();
  PRInt32 i;
  while (pos < len && n < RZ_MAX_SRCSET) {
    while (pos < len &&
           (RZIsAsciiWhitespace(list.CharAt(pos)) || list.CharAt(pos) == ',')) {
      pos++;
    }
    if (pos >= len)
      break;

    PRInt32 urlStart = pos;
    while (pos < len && !RZIsAsciiWhitespace(list.CharAt(pos)))
      pos++;
    PRInt32 urlEnd = pos;

    PRBool hasTrailingComma = PR_FALSE;
    while (urlEnd > urlStart && list.CharAt(urlEnd - 1) == ',') {
      urlEnd--;
      hasTrailingComma = PR_TRUE;
    }
    if (urlEnd == urlStart)
      continue;

    nsAutoString url(Substring(list, urlStart, urlEnd - urlStart));
    nsAutoString desc;
    if (!hasTrailingComma) {
      while (pos < len && RZIsAsciiWhitespace(list.CharAt(pos)))
        pos++;
      if (pos < len) {
        if (list.CharAt(pos) == ',') {
          pos++;
        } else {
          PRInt32 descStart = pos;
          while (pos < len && list.CharAt(pos) != ',')
            pos++;
          desc = Substring(list, descStart, pos - descStart);
          desc.Trim(" \t\r\n\f");
          if (pos < len && list.CharAt(pos) == ',')
            pos++;
        }
      }
    }

    PRInt32 w = -1;
    float d = 1.0f;
    if (!desc.IsEmpty()) {
      PRInt32 dl = desc.Length();
      PRBool ok = PR_TRUE;
      if (desc.CharAt(dl - 1) == 'w' || desc.CharAt(dl - 1) == 'W') {
        nsAutoString num(Substring(desc, 0, dl - 1));
        w = num.ToInteger(&ok);
        if (!ok) w = -1;
      } else if (desc.CharAt(dl - 1) == 'x' || desc.CharAt(dl - 1) == 'X') {
        nsAutoString num(Substring(desc, 0, dl - 1));
        PRInt32 ferr = NS_OK;
        d = num.ToFloat(&ferr);
        if (NS_FAILED(ferr) || d <= 0.0f)
          d = 1.0f;
      }
    }
    urls[n] = url;
    widths[n] = w;
    dens[n] = d;
    n++;
  }
  if (n == 0)
    return;
  PRBool anyW = PR_FALSE;
  for (i = 0; i < n; i++) {
    if (widths[i] > 0)
      anyW = PR_TRUE;
  }
  if (anyW) {
    PRInt32 best = -1;
    for (i = 0; i < n; i++) {
      if (widths[i] <= 0)
        continue;
      if (best < 0) {
        best = i;
        continue;
      }
      PRInt32 bw = widths[best];
      PRInt32 w = widths[i];
      if (w >= aViewportPx && bw < aViewportPx)
        best = i;
      else if (w >= aViewportPx && bw >= aViewportPx && w < bw)
        best = i;
      else if (w < aViewportPx && bw < aViewportPx && w > bw)
        best = i;
    }
    if (best >= 0) {
      aOut = urls[best];
    }
    return;
  }
  if (!aImplicit1xSrc.IsEmpty() && n < RZ_MAX_SRCSET) {
    PRBool has1x = PR_FALSE;
    for (i = 0; i < n; i++) {
      if (dens[i] == 1.0f) {
        has1x = PR_TRUE;
        break;
      }
    }
    if (!has1x) {
      urls[n] = aImplicit1xSrc;
      widths[n] = -1;
      dens[n] = 1.0f;
      n++;
    }
  }
  PRInt32 best = 0;
  for (i = 1; i < n; i++) {
    if (dens[i] >= 1.0f && (dens[best] < 1.0f || dens[i] < dens[best]))
      best = i;
    else if (dens[best] < 1.0f && dens[i] > dens[best])
      best = i;
  }
  aOut = urls[best];
}

class nsHTMLImageElement;

/* RetroZilla (card 307): rooted pending decode() promise entry */
struct RZImgDecodeEntry {
  nsCOMPtr<nsIScriptContext> mScriptContext;
  JSContext* mCx;
  JSObject* mResolveFn;
  JSObject* mRejectFn;

  RZImgDecodeEntry(nsIScriptContext* aScriptCtx, JSContext* aCx,
                   JSObject* aResolveFn, JSObject* aRejectFn)
    : mScriptContext(aScriptCtx),
      mCx(aCx),
      mResolveFn(aResolveFn),
      mRejectFn(aRejectFn)
  {
    if (mResolveFn) {
      nsContentUtils::AddJSGCRoot(&mResolveFn, "RZImgDecodeResolve");
    }
    if (mRejectFn) {
      nsContentUtils::AddJSGCRoot(&mRejectFn, "RZImgDecodeReject");
    }
  }

  ~RZImgDecodeEntry()
  {
    if (mResolveFn) {
      nsContentUtils::RemoveJSGCRoot(&mResolveFn);
      mResolveFn = nsnull;
    }
    if (mRejectFn) {
      nsContentUtils::RemoveJSGCRoot(&mRejectFn);
      mRejectFn = nsnull;
    }
  }
};

/* RetroZilla (card 307): scroll listener for loading="lazy" images */
class RZLazyScrollListener : public nsIDOMEventListener
{
public:
  RZLazyScrollListener(nsHTMLImageElement* aTarget)
    : mTarget(aTarget)
  {
  }
  virtual ~RZLazyScrollListener() {}

  NS_DECL_ISUPPORTS
  NS_DECL_NSIDOMEVENTLISTENER

  void Detach() { mTarget = nsnull; }

private:
  nsHTMLImageElement* mTarget;
};

NS_IMPL_ISUPPORTS1(RZLazyScrollListener, nsIDOMEventListener)

class nsHTMLImageElement : public nsGenericHTMLElement,
                           public nsImageLoadingContent,
                           public nsIDOMHTMLImageElement,
                           public nsIDOMNSHTMLImageElement,
                           public nsIJSNativeInitializer
{
public:
  nsHTMLImageElement(nsINodeInfo *aNodeInfo);
  virtual ~nsHTMLImageElement();

  // nsISupports
  NS_DECL_ISUPPORTS_INHERITED

  // nsIDOMNode
  NS_FORWARD_NSIDOMNODE_NO_CLONENODE(nsGenericHTMLElement::)

  // nsIDOMElement
  NS_FORWARD_NSIDOMELEMENT(nsGenericHTMLElement::)

  // nsIDOMHTMLElement
  NS_FORWARD_NSIDOMHTMLELEMENT(nsGenericHTMLElement::)

  // nsIDOMHTMLImageElement
  NS_DECL_NSIDOMHTMLIMAGEELEMENT

  // nsIDOMNSHTMLImageElement
  NS_DECL_NSIDOMNSHTMLIMAGEELEMENT

  // nsIJSNativeInitializer
  NS_IMETHOD Initialize(JSContext* aContext, JSObject *aObj,
                        PRUint32 argc, jsval *argv);

  // nsIContent
  virtual PRBool ParseAttribute(nsIAtom* aAttribute,
                                const nsAString& aValue,
                                nsAttrValue& aResult);
  virtual nsChangeHint GetAttributeChangeHint(const nsIAtom* aAttribute,
                                              PRInt32 aModType) const;
  NS_IMETHOD_(PRBool) IsAttributeMapped(const nsIAtom* aAttribute) const;
  virtual nsMapRuleToAttributesFunc GetAttributeMappingFunction() const;
  virtual nsresult HandleDOMEvent(nsPresContext* aPresContext,
                                  nsEvent* aEvent, nsIDOMEvent** aDOMEvent,
                                  PRUint32 aFlags,
                                  nsEventStatus* aEventStatus);
  PRBool IsFocusable(PRInt32 *aTabIndex = nsnull);

  // SetAttr override.  C++ is stupid, so have to override both
  // overloaded methods.
  nsresult SetAttr(PRInt32 aNameSpaceID, nsIAtom* aName,
                   const nsAString& aValue, PRBool aNotify)
  {
    return SetAttr(aNameSpaceID, aName, nsnull, aValue, aNotify);
  }
  virtual nsresult SetAttr(PRInt32 aNameSpaceID, nsIAtom* aName,
                           nsIAtom* aPrefix, const nsAString& aValue,
                           PRBool aNotify);
  virtual nsresult UnsetAttr(PRInt32 aNameSpaceID, nsIAtom* aAttribute,
                             PRBool aNotify);

  virtual nsresult BindToTree(nsIDocument* aDocument, nsIContent* aParent,
                              nsIContent* aBindingParent,
                              PRBool aCompileEventHandlers);
  virtual void UnbindFromTree(PRBool aDeep = PR_TRUE,
                              PRBool aNullParent = PR_TRUE);

  // imgIDecoderObserver override for decode() promises
  NS_IMETHOD OnStopDecode(imgIRequest* aRequest, nsresult aStatus,
                          const PRUnichar* aStatusArg);
  NS_IMETHOD OnStopRequest(imgIRequest* aRequest, PRBool aLastPart);

  void CheckLazyLoad();

protected:
  void GetImageFrame(nsIImageFrame** aImageFrame);
  nsPoint GetXY();
  nsSize GetWidthHeight();

  /* RetroZilla (card 058): responsive image URI selection (picture/source/srcset) */
  nsresult SelectImageURI(nsAString& aOut);

  /* RetroZilla (card 307): lazy loading and decode() promise helpers */
  PRBool IsLazyLoading() const;
  void LoadSelectedImage(PRBool aForce);
  void ScheduleLazyLoadCheck();
  void AttachLazyScrollListener();
  void DetachLazyScrollListener();
  void SettlePendingDecodes(PRBool aSuccess, const char* aErrorMsg);
  void ClearPendingDecodes();

  nsAutoString mCurrentSrc;
  nsVoidArray mPendingDecodes;
  nsRefPtr<RZLazyScrollListener> mLazyScrollListener;
  nsCOMPtr<nsIDOMEventTarget> mLazyScrollTarget;
  PRPackedBool mDeferredLazyLoad;
  PRPackedBool mLazyCheckScheduled;
};

nsGenericHTMLElement*
NS_NewHTMLImageElement(nsINodeInfo *aNodeInfo, PRBool aFromParser)
{
  /*
   * nsHTMLImageElement's will be created without a nsINodeInfo passed in
   * if someone says "var img = new Image();" in JavaScript, in a case like
   * that we request the nsINodeInfo from the document's nodeinfo list.
   */
  nsresult rv;
  nsCOMPtr<nsINodeInfo> nodeInfo(aNodeInfo);
  if (!nodeInfo) {
    nsCOMPtr<nsIDocument> doc =
      do_QueryInterface(nsContentUtils::GetDocumentFromCaller());
    NS_ENSURE_TRUE(doc, nsnull);

    rv = doc->NodeInfoManager()->GetNodeInfo(nsHTMLAtoms::img, nsnull,
                                             kNameSpaceID_None,
                                             getter_AddRefs(nodeInfo));
    NS_ENSURE_SUCCESS(rv, nsnull);
  }

  return new nsHTMLImageElement(nodeInfo);
}

nsHTMLImageElement::nsHTMLImageElement(nsINodeInfo *aNodeInfo)
  : nsGenericHTMLElement(aNodeInfo),
    mDeferredLazyLoad(PR_FALSE),
    mLazyCheckScheduled(PR_FALSE)
{
}

nsHTMLImageElement::~nsHTMLImageElement()
{
  DetachLazyScrollListener();
  ClearPendingDecodes();
  DestroyImageLoadingContent();
}


NS_IMPL_ADDREF_INHERITED(nsHTMLImageElement, nsGenericElement)
NS_IMPL_RELEASE_INHERITED(nsHTMLImageElement, nsGenericElement)


// QueryInterface implementation for nsHTMLImageElement
NS_HTML_CONTENT_INTERFACE_MAP_BEGIN(nsHTMLImageElement, nsGenericHTMLElement)
  NS_INTERFACE_MAP_ENTRY(nsIDOMHTMLImageElement)
  NS_INTERFACE_MAP_ENTRY(nsIDOMNSHTMLImageElement)
  NS_INTERFACE_MAP_ENTRY(nsIJSNativeInitializer)
  NS_INTERFACE_MAP_ENTRY(imgIDecoderObserver)
  NS_INTERFACE_MAP_ENTRY(imgIDecoderObserver_MOZILLA_1_8_BRANCH)
  NS_INTERFACE_MAP_ENTRY(nsIImageLoadingContent)
  NS_INTERFACE_MAP_ENTRY_CONTENT_CLASSINFO(HTMLImageElement)
NS_HTML_CONTENT_INTERFACE_MAP_END


NS_IMPL_DOM_CLONENODE(nsHTMLImageElement)


NS_IMPL_STRING_ATTR(nsHTMLImageElement, Name, name)
NS_IMPL_STRING_ATTR(nsHTMLImageElement, Align, align)
NS_IMPL_STRING_ATTR(nsHTMLImageElement, Alt, alt)
NS_IMPL_STRING_ATTR(nsHTMLImageElement, Border, border)
NS_IMPL_INT_ATTR(nsHTMLImageElement, Hspace, hspace)
NS_IMPL_BOOL_ATTR(nsHTMLImageElement, IsMap, ismap)
NS_IMPL_URI_ATTR(nsHTMLImageElement, LongDesc, longdesc)
NS_IMPL_STRING_ATTR(nsHTMLImageElement, Lowsrc, lowsrc)
NS_IMPL_URI_ATTR(nsHTMLImageElement, Src, src)
NS_IMPL_STRING_ATTR(nsHTMLImageElement, UseMap, usemap)
NS_IMPL_INT_ATTR(nsHTMLImageElement, Vspace, vspace)

void
nsHTMLImageElement::GetImageFrame(nsIImageFrame** aImageFrame)
{
  *aImageFrame = nsnull;
  // If we have no parent, then we won't have a frame yet
  if (!GetParent())
    return;

  nsIFrame* frame = GetPrimaryFrame(PR_TRUE);

  if (frame) {
    CallQueryInterface(frame, aImageFrame);
  }
}

NS_IMETHODIMP
nsHTMLImageElement::GetComplete(PRBool* aComplete)
{
  NS_PRECONDITION(aComplete, "Null out param!");
  *aComplete = PR_TRUE;

  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    *aComplete = PR_FALSE;
    return NS_OK;
  }

  if (mDeferredLazyLoad) {
    *aComplete = PR_FALSE;
    return NS_OK;
  }

  if (mPendingRequest) {
    PRUint32 pendingStatus = 0;
    mPendingRequest->GetImageStatus(&pendingStatus);
    *aComplete =
      (pendingStatus &
       (imgIRequest::STATUS_LOAD_COMPLETE | imgIRequest::STATUS_ERROR)) != 0;
    return NS_OK;
  }

  if (!mCurrentRequest) {
    return NS_OK;
  }

  PRUint32 status;
  mCurrentRequest->GetImageStatus(&status);
  *aComplete =
    (status &
     (imgIRequest::STATUS_LOAD_COMPLETE | imgIRequest::STATUS_ERROR)) != 0;

  return NS_OK;
}

nsPoint
nsHTMLImageElement::GetXY()
{
  nsPoint point(0, 0);

  nsIDocument *document = GetCurrentDoc();

  if (!document) {
    return point;
  }

  // Get Presentation shell 0
  nsIPresShell *presShell = document->GetShellAt(0);
  if (!presShell) {
    return point;
  }

  // Get the Presentation Context from the Shell
  nsPresContext *context = presShell->GetPresContext();
  if (!context) {
    return point;
  }

  // Flush all pending notifications so that our frames are laid out correctly
  document->FlushPendingNotifications(Flush_Layout);

  // Get the Frame for this image
  nsIFrame* frame = nsnull;
  presShell->GetPrimaryFrameFor(this, &frame);

  if (!frame) {
    return point;
  }

  nsPoint origin(0, 0);
  nsIView* parentView;
  nsresult rv = frame->GetOffsetFromView(origin, &parentView);
  if (NS_FAILED(rv)) {
    return point;
  }

  // Get the scale from that Presentation Context
  float scale;
  scale = context->TwipsToPixels();

  // Convert to pixels using that scale
  point.x = NSTwipsToIntPixels(origin.x, scale);
  point.y = NSTwipsToIntPixels(origin.y, scale);

  return point;
}

NS_IMETHODIMP
nsHTMLImageElement::GetX(PRInt32* aX)
{
  *aX = GetXY().x;

  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::GetY(PRInt32* aY)
{
  *aY = GetXY().y;

  return NS_OK;
}

nsSize
nsHTMLImageElement::GetWidthHeight()
{
  nsSize size(0,0);

  nsIDocument* doc = GetCurrentDoc();
  if (doc) {
    // Flush all pending notifications so that our frames are up to date.
    // If we're not in a document, we don't have a frame anyway, so we
    // don't care.
    doc->FlushPendingNotifications(Flush_Layout);
  }

  nsIImageFrame* imageFrame;
  GetImageFrame(&imageFrame);

  nsIFrame* frame = nsnull;

  if (imageFrame) {
    CallQueryInterface(imageFrame, &frame);
    NS_WARN_IF_FALSE(frame,"Should not happen - image frame is not frame");
  }

  if (frame) {
    // XXX we could put an accessor on nsIImageFrame to return its
    // mComputedSize.....
    size = frame->GetSize();

    nsMargin margin;
    frame->CalcBorderPadding(margin);

    size.height -= margin.top + margin.bottom;
    size.width -= margin.left + margin.right;

    nsPresContext *context = GetPresContext();
    if (context) {
      float t2p;
      t2p = context->TwipsToPixels();

      size.width = NSTwipsToIntPixels(size.width, t2p);
      size.height = NSTwipsToIntPixels(size.height, t2p);
    }
  } else {
    const nsAttrValue* value;
    nsCOMPtr<imgIContainer> image;
    if (mCurrentRequest) {
      mCurrentRequest->GetImage(getter_AddRefs(image));
    }

    if ((value = GetParsedAttr(nsHTMLAtoms::width)) &&
        value->Type() == nsAttrValue::eInteger) {
      size.width = value->GetIntegerValue();
    } else if (image) {
      image->GetWidth(&size.width);
    }

    if ((value = GetParsedAttr(nsHTMLAtoms::height)) &&
        value->Type() == nsAttrValue::eInteger) {
      size.height = value->GetIntegerValue();
    } else if (image) {
      image->GetHeight(&size.height);
    }
  }

  return size;
}

NS_IMETHODIMP
nsHTMLImageElement::GetHeight(PRInt32* aHeight)
{
  *aHeight = GetWidthHeight().height;

  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::SetHeight(PRInt32 aHeight)
{
  nsAutoString val;
  val.AppendInt(aHeight);

  return nsGenericHTMLElement::SetAttr(kNameSpaceID_None, nsHTMLAtoms::height,
                                       val, PR_TRUE);
}

NS_IMETHODIMP
nsHTMLImageElement::GetWidth(PRInt32* aWidth)
{
  *aWidth = GetWidthHeight().width;

  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::SetWidth(PRInt32 aWidth)
{
  nsAutoString val;
  val.AppendInt(aWidth);

  return nsGenericHTMLElement::SetAttr(kNameSpaceID_None, nsHTMLAtoms::width,
                                       val, PR_TRUE);
}

PRBool
nsHTMLImageElement::ParseAttribute(nsIAtom* aAttribute,
                                   const nsAString& aValue,
                                   nsAttrValue& aResult)
{
  if (aAttribute == nsHTMLAtoms::align) {
    return ParseAlignValue(aValue, aResult);
  }
  if (aAttribute == nsHTMLAtoms::src) {
    static const char* kWhitespace = " \n\r\t\b";
    aResult.SetTo(nsContentUtils::TrimCharsInSet(kWhitespace, aValue));
    return PR_TRUE;
  }
  if (ParseImageAttribute(aAttribute, aValue, aResult)) {
    return PR_TRUE;
  }

  return nsGenericHTMLElement::ParseAttribute(aAttribute, aValue, aResult);
}

static void
MapAttributesIntoRule(const nsMappedAttributes* aAttributes,
                      nsRuleData* aData)
{
  nsGenericHTMLElement::MapImageAlignAttributeInto(aAttributes, aData);
  nsGenericHTMLElement::MapImageBorderAttributeInto(aAttributes, aData);
  nsGenericHTMLElement::MapImageMarginAttributeInto(aAttributes, aData);
  nsGenericHTMLElement::MapImageSizeAttributesInto(aAttributes, aData);
  nsGenericHTMLElement::MapCommonAttributesInto(aAttributes, aData);
}

nsChangeHint
nsHTMLImageElement::GetAttributeChangeHint(const nsIAtom* aAttribute,
                                           PRInt32 aModType) const
{
  nsChangeHint retval =
    nsGenericHTMLElement::GetAttributeChangeHint(aAttribute, aModType);
  if (aAttribute == nsHTMLAtoms::usemap ||
      aAttribute == nsHTMLAtoms::ismap) {
    NS_UpdateHint(retval, NS_STYLE_HINT_FRAMECHANGE);
  }
  return retval;
}

NS_IMETHODIMP_(PRBool)
nsHTMLImageElement::IsAttributeMapped(const nsIAtom* aAttribute) const
{
  static const MappedAttributeEntry* const map[] = {
    sCommonAttributeMap,
    sImageMarginSizeAttributeMap,
    sImageBorderAttributeMap,
    sImageAlignAttributeMap
  };

  return FindAttributeDependence(aAttribute, map, NS_ARRAY_LENGTH(map));
}


nsMapRuleToAttributesFunc
nsHTMLImageElement::GetAttributeMappingFunction() const
{
  return &MapAttributesIntoRule;
}


nsresult
nsHTMLImageElement::HandleDOMEvent(nsPresContext* aPresContext,
                                   nsEvent* aEvent, nsIDOMEvent** aDOMEvent,
                                   PRUint32 aFlags,
                                   nsEventStatus* aEventStatus)
{
  // If we are a map and get a mouse click, don't let it be handled by
  // the Generic Element as this could cause a click event to fire
  // twice, once by the image frame for the map and once by the Anchor
  // element. (bug 39723)
  if (NS_MOUSE_LEFT_CLICK == aEvent->message) {
    PRBool isMap = PR_FALSE;
    GetIsMap(&isMap);
    if (isMap) {
      *aEventStatus = nsEventStatus_eConsumeNoDefault;
    }
  }

  return nsGenericHTMLElement::HandleDOMEvent(aPresContext, aEvent, aDOMEvent,
                                              aFlags, aEventStatus);
}

PRBool
nsHTMLImageElement::IsFocusable(PRInt32 *aTabIndex)
{
  PRInt32 tabIndex;
  GetTabIndex(&tabIndex);

  if (IsInDoc()) {
    nsAutoString usemap;
    GetUseMap(usemap);
    // XXXbz which document should this be using?  sXBL/XBL2 issue!  I
    // think that GetOwnerDoc() is right, since we don't want to
    // assume stuff about the document we're bound to.
    nsCOMPtr<nsIDOMHTMLMapElement> imageMap =
      nsImageMapUtils::FindImageMap(GetOwnerDoc(), usemap);
    if (imageMap) {
      if (aTabIndex) {
        // Use tab index on individual map areas
        *aTabIndex = (sTabFocusModel & eTabFocus_linksMask)? 0 : -1;
      }
      // Image map is not focusable itself, but flag as tabbable
      // so that image map areas get walked into.
      return PR_FALSE;
    }
  }

  if (aTabIndex) {
    // Can be in tab order if tabindex >=0 and form controls are tabbable.
    *aTabIndex = (sTabFocusModel & eTabFocus_formElementsMask)? tabIndex : -1;
  }

  return tabIndex >= 0;
}

/* RetroZilla (card 058): choose the image URI honoring <picture>/<source>
   and srcset/sizes. Falls back to the plain src attribute. */
nsresult
nsHTMLImageElement::SelectImageURI(nsAString& aOut)
{
  aOut.Truncate();

  PRInt32 viewportPx = 800;
  nsPresContext* pc = GetPresContext();
  if (pc) {
    nsRect vis = pc->GetVisibleArea();
    if (vis.width > 0)
      viewportPx = NSToIntRound((float)vis.width / 60.0f); /* 60 app units per CSS px */
  }

  /* <picture>: evaluate <source> children first */
  nsIContent* parent = GetParent();
  if (parent && parent->Tag() == nsHTMLAtoms::picture) {
    PRInt32 count = parent->GetChildCount();
    PRInt32 i;
    for (i = 0; i < count; i++) {
      nsIContent* kid = parent->GetChildAt(i);
      if (!kid || kid->Tag() != nsHTMLAtoms::source)
        continue;
      nsAutoString media;
      kid->GetAttr(kNameSpaceID_None, nsHTMLAtoms::media, media);
      if (!RZMediaMatches(media, viewportPx))
        continue;
      nsAutoString srcset;
      if (kid->GetAttr(kNameSpaceID_None, nsHTMLAtoms::srcset, srcset) == NS_CONTENT_ATTR_HAS_VALUE &&
          !srcset.IsEmpty()) {
        RZSelectSrcsetCandidate(srcset, viewportPx, EmptyString(), aOut);
        if (!aOut.IsEmpty())
          return NS_OK;
      }
      nsAutoString src;
      if (kid->GetAttr(kNameSpaceID_None, nsHTMLAtoms::src, src) == NS_CONTENT_ATTR_HAS_VALUE &&
          !src.IsEmpty()) {
        aOut = src;
        return NS_OK;
      }
    }
  }

  /* own srcset */
  nsAutoString src;
  GetAttr(kNameSpaceID_None, nsHTMLAtoms::src, src);
  nsAutoString srcset;
  if (GetAttr(kNameSpaceID_None, nsHTMLAtoms::srcset, srcset) == NS_CONTENT_ATTR_HAS_VALUE &&
      !srcset.IsEmpty()) {
    RZSelectSrcsetCandidate(srcset, viewportPx, src, aOut);
  }
  if (aOut.IsEmpty())
    aOut = src;
  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::GetSrcset(nsAString& aSrcset)
{
  return GetAttr(kNameSpaceID_None, nsHTMLAtoms::srcset, aSrcset);
}

NS_IMETHODIMP
nsHTMLImageElement::SetSrcset(const nsAString& aSrcset)
{
  return SetAttr(kNameSpaceID_None, nsHTMLAtoms::srcset, nsnull, aSrcset, PR_TRUE);
}

NS_IMETHODIMP
nsHTMLImageElement::GetSizes(nsAString& aSizes)
{
  return GetAttr(kNameSpaceID_None, nsHTMLAtoms::sizes, aSizes);
}

NS_IMETHODIMP
nsHTMLImageElement::SetSizes(const nsAString& aSizes)
{
  return SetAttr(kNameSpaceID_None, nsHTMLAtoms::sizes, nsnull, aSizes, PR_TRUE);
}

NS_IMETHODIMP
nsHTMLImageElement::GetCurrentSrc(nsAString& aCurrentSrc)
{
  aCurrentSrc = mCurrentSrc;
  return NS_OK;
}

nsresult
nsHTMLImageElement::SetAttr(PRInt32 aNameSpaceID, nsIAtom* aName,
                            nsIAtom* aPrefix, const nsAString& aValue,
                            PRBool aNotify)
{
  // If we plan to call ImageURIChanged, we want to do it first so that the
  // image load kicks off _before_ the reflow triggered by the SetAttr.  But if
  // aNotify is false, we are coming from the parser or some such place; we'll
  // get bound after all the attributes have been set, so we'll do the
  // image load from BindToTree.  Skip the ImageURIChanged call in that case.
  if (aNotify &&
      aNameSpaceID == kNameSpaceID_None &&
      (aName == nsHTMLAtoms::src || aName == nsHTMLAtoms::srcset ||
       aName == nsHTMLAtoms::sizes)) {

    // If caller is not chrome and dom.disable_image_src_set is true,
    // prevent setting image.src by exiting early
    if (aName == nsHTMLAtoms::src &&
        nsContentUtils::GetBoolPref("dom.disable_image_src_set") &&
        !nsContentUtils::IsCallerChrome()) {
      return NS_OK;
    }

    SettlePendingDecodes(PR_FALSE, "Image source changed");

    nsresult rv = nsGenericHTMLElement::SetAttr(aNameSpaceID, aName, aPrefix,
                                                aValue, aNotify);
    NS_ENSURE_SUCCESS(rv, rv);

    if (IsLazyLoading()) {
      mDeferredLazyLoad = PR_TRUE;
      ScheduleLazyLoadCheck();
      return NS_OK;
    }

    mDeferredLazyLoad = PR_FALSE;
    LoadSelectedImage(PR_TRUE);
    return NS_OK;
  }

  nsresult rv = nsGenericHTMLElement::SetAttr(aNameSpaceID, aName, aPrefix,
                                              aValue, aNotify);
  NS_ENSURE_SUCCESS(rv, rv);

  if (aNotify && aNameSpaceID == kNameSpaceID_None &&
      aName == nsHTMLAtoms::loading &&
      mDeferredLazyLoad && !IsLazyLoading()) {
    mDeferredLazyLoad = PR_FALSE;
    DetachLazyScrollListener();
    LoadSelectedImage(PR_FALSE);
  }

  return rv;
}

nsresult
nsHTMLImageElement::UnsetAttr(PRInt32 aNameSpaceID, nsIAtom* aAttribute,
                              PRBool aNotify)
{
  nsresult rv = nsGenericHTMLElement::UnsetAttr(aNameSpaceID, aAttribute, aNotify);
  NS_ENSURE_SUCCESS(rv, rv);

  if (aNameSpaceID == kNameSpaceID_None &&
      aAttribute == nsHTMLAtoms::loading &&
      mDeferredLazyLoad) {
    mDeferredLazyLoad = PR_FALSE;
    DetachLazyScrollListener();
    LoadSelectedImage(PR_FALSE);
  }

  return rv;
}

nsresult
nsHTMLImageElement::BindToTree(nsIDocument* aDocument, nsIContent* aParent,
                               nsIContent* aBindingParent,
                               PRBool aCompileEventHandlers)
{
  nsresult rv = nsGenericHTMLElement::BindToTree(aDocument, aParent,
                                                 aBindingParent,
                                                 aCompileEventHandlers);
  NS_ENSURE_SUCCESS(rv, rv);

  /* RetroZilla (card 149): do not trigger image fetches when bound to a
     disconnected tree (such as an inert <template> DocumentFragment). */
  if (!aDocument) {
    return rv;
  }

  if (IsLazyLoading()) {
    nsAutoString uri;
    SelectImageURI(uri);
    if (!uri.IsEmpty()) {
      mDeferredLazyLoad = PR_TRUE;
      ScheduleLazyLoadCheck();
    }
    return rv;
  }

  // Our base URI may have changed; claim that our URI changed, and the
  // nsImageLoadingContent will decide whether a new image load is warranted.
  // RetroZilla (card 058): honor srcset / <picture><source> selection.
  mDeferredLazyLoad = PR_FALSE;
  LoadSelectedImage(PR_FALSE);

  return rv;
}

void
nsHTMLImageElement::UnbindFromTree(PRBool aDeep, PRBool aNullParent)
{
  DetachLazyScrollListener();
  nsGenericHTMLElement::UnbindFromTree(aDeep, aNullParent);
}

NS_IMETHODIMP
nsHTMLImageElement::Initialize(JSContext* aContext, JSObject *aObj,
                               PRUint32 argc, jsval *argv)
{
  if (argc <= 0) {
    // Nothing to do here if we don't get any arguments.

    return NS_OK;
  }

  // The first (optional) argument is the width of the image
  int32 width;
  JSBool ret = JS_ValueToInt32(aContext, argv[0], &width);
  NS_ENSURE_TRUE(ret, NS_ERROR_INVALID_ARG);

  nsresult rv = SetIntAttr(nsHTMLAtoms::width, NS_STATIC_CAST(PRInt32, width));

  if (NS_SUCCEEDED(rv) && (argc > 1)) {
    // The second (optional) argument is the height of the image
    int32 height;
    ret = JS_ValueToInt32(aContext, argv[1], &height);
    NS_ENSURE_TRUE(ret, NS_ERROR_INVALID_ARG);

    rv = SetIntAttr(nsHTMLAtoms::height, NS_STATIC_CAST(PRInt32, height));
  }

  return rv;
}

NS_IMETHODIMP
nsHTMLImageElement::GetNaturalHeight(PRInt32* aNaturalHeight)
{
  NS_ENSURE_ARG_POINTER(aNaturalHeight);

  *aNaturalHeight = 0;

  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    return NS_OK;
  }

  if (!mCurrentRequest) {
    return NS_OK;
  }

  PRUint32 status = 0;
  mCurrentRequest->GetImageStatus(&status);
  if ((status & imgIRequest::STATUS_ERROR) ||
      !(status & imgIRequest::STATUS_SIZE_AVAILABLE)) {
    return NS_OK;
  }

  nsCOMPtr<imgIContainer> image;
  mCurrentRequest->GetImage(getter_AddRefs(image));
  if (!image) {
    return NS_OK;
  }

  PRInt32 height = 0;
  if (NS_SUCCEEDED(image->GetHeight(&height)) && height > 0) {
    *aNaturalHeight = height;
  }
  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::GetNaturalWidth(PRInt32* aNaturalWidth)
{
  NS_ENSURE_ARG_POINTER(aNaturalWidth);

  *aNaturalWidth = 0;

  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    return NS_OK;
  }

  if (!mCurrentRequest) {
    return NS_OK;
  }

  PRUint32 status = 0;
  mCurrentRequest->GetImageStatus(&status);
  if ((status & imgIRequest::STATUS_ERROR) ||
      !(status & imgIRequest::STATUS_SIZE_AVAILABLE)) {
    return NS_OK;
  }

  nsCOMPtr<imgIContainer> image;
  mCurrentRequest->GetImage(getter_AddRefs(image));
  if (!image) {
    return NS_OK;
  }

  PRInt32 width = 0;
  if (NS_SUCCEEDED(image->GetWidth(&width)) && width > 0) {
    *aNaturalWidth = width;
  }
  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::GetDecoding(nsAString& aDecoding)
{
  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    aDecoding.Truncate();
    return NS_OK;
  }

  nsAutoString val;
  GetAttr(kNameSpaceID_None, nsHTMLAtoms::decoding, val);
  if (val.LowerCaseEqualsLiteral("sync")) {
    aDecoding.AssignLiteral("sync");
  } else if (val.LowerCaseEqualsLiteral("async")) {
    aDecoding.AssignLiteral("async");
  } else {
    aDecoding.AssignLiteral("auto");
  }
  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::SetDecoding(const nsAString& aDecoding)
{
  return SetAttr(kNameSpaceID_None, nsHTMLAtoms::decoding, nsnull,
                 aDecoding, PR_TRUE);
}

NS_IMETHODIMP
nsHTMLImageElement::GetLoading(nsAString& aLoading)
{
  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    aLoading.Truncate();
    return NS_OK;
  }

  nsAutoString val;
  GetAttr(kNameSpaceID_None, nsHTMLAtoms::loading, val);
  if (val.LowerCaseEqualsLiteral("lazy")) {
    aLoading.AssignLiteral("lazy");
  } else {
    aLoading.AssignLiteral("eager");
  }
  return NS_OK;
}

NS_IMETHODIMP
nsHTMLImageElement::SetLoading(const nsAString& aLoading)
{
  return SetAttr(kNameSpaceID_None, nsHTMLAtoms::loading, nsnull,
                 aLoading, PR_TRUE);
}

PRBool
nsHTMLImageElement::IsLazyLoading() const
{
  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    return PR_FALSE;
  }
  nsAutoString val;
  GetAttr(kNameSpaceID_None, nsHTMLAtoms::loading, val);
  return val.LowerCaseEqualsLiteral("lazy");
}

void
nsHTMLImageElement::LoadSelectedImage(PRBool aForce)
{
  nsCOMPtr<imgIRequest> oldCurrentRequest = mCurrentRequest;

  nsAutoString uri;
  SelectImageURI(uri);
  if (uri.IsEmpty()) {
    GetAttr(kNameSpaceID_None, nsHTMLAtoms::src, uri);
  }
  if (!aForce && uri.IsEmpty()) {
    return;
  }
  mCurrentSrc = uri;
  ImageURIChanged(uri, aForce);

  if (aForce && mCurrentRequest && !mPendingRequest &&
      oldCurrentRequest != mCurrentRequest) {
    nsCOMPtr<imgIContainer> container;
    mCurrentRequest->GetImage(getter_AddRefs(container));
    if (container) {
      container->ResetAnimation();
    }
  }
}

class RZLazyLoadEvent : public PLEvent
{
public:
  RZLazyLoadEvent(nsHTMLImageElement* aElement)
    : mElement(aElement)
  {
    PL_InitEvent(this, aElement, Handle, Destroy);
  }

  PR_STATIC_CALLBACK(void*) Handle(PLEvent* aEvent)
  {
    RZLazyLoadEvent* evt = NS_STATIC_CAST(RZLazyLoadEvent*, aEvent);
    if (evt->mElement) {
      evt->mElement->CheckLazyLoad();
    }
    return nsnull;
  }

  PR_STATIC_CALLBACK(void) Destroy(PLEvent* aEvent)
  {
    RZLazyLoadEvent* evt = NS_STATIC_CAST(RZLazyLoadEvent*, aEvent);
    delete evt;
  }

  nsRefPtr<nsHTMLImageElement> mElement;
};

void
nsHTMLImageElement::ScheduleLazyLoadCheck()
{
  if (mLazyCheckScheduled || !mDeferredLazyLoad) {
    return;
  }

  nsCOMPtr<nsIEventQueueService> eventQService =
    do_GetService("@mozilla.org/event-queue-service;1");
  if (!eventQService) {
    return;
  }

  nsCOMPtr<nsIEventQueue> eventQ;
  eventQService->GetSpecialEventQueue(nsIEventQueueService::UI_THREAD_EVENT_QUEUE,
                                      getter_AddRefs(eventQ));
  if (!eventQ) {
    return;
  }

  RZLazyLoadEvent* evt = new RZLazyLoadEvent(this);
  if (!evt) {
    return;
  }

  mLazyCheckScheduled = PR_TRUE;
  if (NS_FAILED(eventQ->PostEvent(evt))) {
    mLazyCheckScheduled = PR_FALSE;
    PL_DestroyEvent(evt);
  }
}

void
nsHTMLImageElement::CheckLazyLoad()
{
  mLazyCheckScheduled = PR_FALSE;

  if (!mDeferredLazyLoad) {
    DetachLazyScrollListener();
    return;
  }

  if (!IsLazyLoading()) {
    mDeferredLazyLoad = PR_FALSE;
    DetachLazyScrollListener();
    LoadSelectedImage(PR_FALSE);
    return;
  }

  nsIDocument* doc = GetCurrentDoc();
  if (!doc) {
    return;
  }

  nsIPresShell* shell = doc->GetShellAt(0);
  if (!shell) {
    AttachLazyScrollListener();
    return;
  }

  doc->FlushPendingNotifications(Flush_Layout);
  nsIFrame* frame = nsnull;
  shell->GetPrimaryFrameFor(this, &frame);
  if (!frame) {
    AttachLazyScrollListener();
    return;
  }

  nsPoint pt = GetXY();
  nsSize sz = GetWidthHeight();

  PRInt32 scrollY = 0;
  PRInt32 innerH = 0;
  nsCOMPtr<nsIDOMWindowInternal> win =
    do_QueryInterface(doc->GetScriptGlobalObject());
  if (win) {
    win->GetScrollY(&scrollY);
    win->GetInnerHeight(&innerH);
  }
  PRInt32 margin = innerH > 0 ? innerH : 600;

  if (pt.y + sz.height >= scrollY - margin &&
      pt.y <= scrollY + innerH + margin) {
    mDeferredLazyLoad = PR_FALSE;
    DetachLazyScrollListener();
    LoadSelectedImage(PR_FALSE);
  } else {
    AttachLazyScrollListener();
  }
}

void
nsHTMLImageElement::AttachLazyScrollListener()
{
  if (mLazyScrollListener) {
    return;
  }
  nsIDocument* doc = GetCurrentDoc();
  if (!doc) {
    return;
  }
  nsCOMPtr<nsIDOMEventTarget> target =
    do_QueryInterface(doc->GetScriptGlobalObject());
  if (!target) {
    return;
  }
  mLazyScrollListener = new RZLazyScrollListener(this);
  if (!mLazyScrollListener) {
    return;
  }
  if (NS_SUCCEEDED(target->AddEventListener(NS_LITERAL_STRING("scroll"),
                                            mLazyScrollListener, PR_FALSE))) {
    mLazyScrollTarget = target;
  } else {
    mLazyScrollListener->Detach();
    mLazyScrollListener = nsnull;
  }
}

void
nsHTMLImageElement::DetachLazyScrollListener()
{
  if (mLazyScrollListener) {
    mLazyScrollListener->Detach();
    if (mLazyScrollTarget) {
      mLazyScrollTarget->RemoveEventListener(NS_LITERAL_STRING("scroll"),
                                             mLazyScrollListener, PR_FALSE);
      mLazyScrollTarget = nsnull;
    }
    mLazyScrollListener = nsnull;
  }
}

NS_IMETHODIMP
RZLazyScrollListener::HandleEvent(nsIDOMEvent* aEvent)
{
  if (mTarget) {
    mTarget->CheckLazyLoad();
  }
  return NS_OK;
}

void
nsHTMLImageElement::ClearPendingDecodes()
{
  PRInt32 count = mPendingDecodes.Count();
  PRInt32 i;
  for (i = 0; i < count; i++) {
    RZImgDecodeEntry* entry =
      NS_STATIC_CAST(RZImgDecodeEntry*, mPendingDecodes.ElementAt(i));
    delete entry;
  }
  mPendingDecodes.Clear();
}

void
nsHTMLImageElement::SettlePendingDecodes(PRBool aSuccess, const char* aErrorMsg)
{
  PRInt32 count = mPendingDecodes.Count();
  if (count == 0) {
    return;
  }

  nsVoidArray entries;
  PRInt32 i;
  for (i = 0; i < count; i++) {
    entries.AppendElement(mPendingDecodes.ElementAt(i));
  }
  mPendingDecodes.Clear();

  nsCOMPtr<nsIJSContextStack> stack =
    do_GetService("@mozilla.org/js/xpc/ContextStack;1");

  for (i = 0; i < entries.Count(); i++) {
    RZImgDecodeEntry* entry =
      NS_STATIC_CAST(RZImgDecodeEntry*, entries.ElementAt(i));
    if (!entry) {
      continue;
    }

    JSContext* cx = entry->mCx;
    if (cx && entry->mScriptContext) {
      JSObject* global = ::JS_GetGlobalObject(cx);
      PRBool pushed = PR_FALSE;
      if (stack && NS_SUCCEEDED(stack->Push(cx))) {
        pushed = PR_TRUE;
      }
      jsval rval = JSVAL_VOID;
      if (aSuccess && entry->mResolveFn) {
        jsval undef = JSVAL_VOID;
        ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(entry->mResolveFn),
                               1, &undef, &rval);
      } else if (!aSuccess && entry->mRejectFn) {
        JSString* msg = ::JS_NewStringCopyZ(cx, aErrorMsg ? aErrorMsg : "Failed to decode image");
        jsval errVal = msg ? STRING_TO_JSVAL(msg) : JSVAL_VOID;
        ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(entry->mRejectFn),
                               1, &errVal, &rval);
      }
      ::JS_DrainMicrotasks(cx);
      if (pushed) {
        stack->Pop(nsnull);
      }
    }

    delete entry;
  }
}

NS_IMETHODIMP
nsHTMLImageElement::OnStopDecode(imgIRequest* aRequest,
                                 nsresult aStatus,
                                 const PRUnichar* aStatusArg)
{
  nsresult rv = nsImageLoadingContent::OnStopDecode(aRequest, aStatus, aStatusArg);
  if (aRequest == mCurrentRequest) {
    if (NS_FAILED(aStatus)) {
      SettlePendingDecodes(PR_FALSE, "Failed to decode image");
    } else {
      PRUint32 status = 0;
      mCurrentRequest->GetImageStatus(&status);
      if (status & imgIRequest::STATUS_ERROR) {
        SettlePendingDecodes(PR_FALSE, "Failed to decode image");
      } else if (status & imgIRequest::STATUS_LOAD_COMPLETE) {
        SettlePendingDecodes(PR_TRUE, nsnull);
      }
    }
  }
  return rv;
}

NS_IMETHODIMP
nsHTMLImageElement::OnStopRequest(imgIRequest* aRequest, PRBool aLastPart)
{
  nsresult rv = nsImageLoadingContent::OnStopRequest(aRequest, aLastPart);
  if (aLastPart && aRequest == mCurrentRequest && mCurrentRequest) {
    PRUint32 status = 0;
    mCurrentRequest->GetImageStatus(&status);
    if (status & imgIRequest::STATUS_ERROR) {
      SettlePendingDecodes(PR_FALSE, "Failed to decode image");
    } else if (status & imgIRequest::STATUS_LOAD_COMPLETE) {
      SettlePendingDecodes(PR_TRUE, nsnull);
    }
  }
  return rv;
}

NS_IMETHODIMP
nsHTMLImageElement::Decode()
{
  if (!nsContentUtils::GetBoolPref("dom.html5.img_modern_props.enabled", PR_TRUE)) {
    return NS_ERROR_NOT_IMPLEMENTED;
  }

  nsIXPConnect* xpc = nsContentUtils::XPConnect();
  if (!xpc) {
    return NS_ERROR_FAILURE;
  }

  nsCOMPtr<nsIXPCNativeCallContext> ncc;
  nsresult rv = xpc->GetCurrentNativeCallContext(getter_AddRefs(ncc));
  NS_ENSURE_SUCCESS(rv, rv);
  if (!ncc) {
    return NS_ERROR_FAILURE;
  }

  JSContext* cx = nsnull;
  rv = ncc->GetJSContext(&cx);
  NS_ENSURE_SUCCESS(rv, rv);
  if (!cx) {
    return NS_ERROR_FAILURE;
  }

  nsCOMPtr<nsIDocument> callerDoc =
    do_QueryInterface(nsContentUtils::GetDocumentFromCaller());
  nsIDocument* doc = callerDoc ? callerDoc.get() : GetCurrentDoc();
  nsIScriptGlobalObject* sgo = doc ? doc->GetScriptGlobalObject() : nsnull;
  nsIScriptContext* sctx = sgo ? sgo->GetContext() : nsnull;

  JSObject* global = sgo ? sgo->GetGlobalJSObject() : ::JS_GetGlobalObject(cx);
  if (!global) {
    return NS_ERROR_FAILURE;
  }

  if (!::JS_EnterLocalRootScope(cx)) {
    return NS_ERROR_OUT_OF_MEMORY;
  }

  jsval mkVal = JSVAL_VOID;
  if (!::JS_GetProperty(cx, global, "__rzMakeImgPromise", &mkVal) ||
      JSVAL_IS_VOID(mkVal) || JSVAL_IS_NULL(mkVal)) {
    PRBool mkUndef = PR_FALSE;
    if (sctx && doc) {
      sctx->EvaluateString(
        NS_LITERAL_STRING("function __rzMakeImgPromise(){var r,j;var p=new Promise(function(a,b){r=a;j=b;});return {p:p,res:r,rej:j};}"),
        global, doc->GetPrincipal(), "img-decode-helper", 1, nsnull,
        nsnull, &mkUndef);
    }
    if (!::JS_GetProperty(cx, global, "__rzMakeImgPromise", &mkVal) ||
        JSVAL_IS_VOID(mkVal) || JSVAL_IS_NULL(mkVal)) {
      ::JS_LeaveLocalRootScope(cx);
      return NS_ERROR_FAILURE;
    }
  }

  jsval boxVal = JSVAL_VOID;
  if (!::JS_CallFunctionName(cx, global, "__rzMakeImgPromise",
                             0, nsnull, &boxVal) ||
      !JSVAL_IS_OBJECT(boxVal) || JSVAL_IS_NULL(boxVal)) {
    ::JS_LeaveLocalRootScope(cx);
    return NS_ERROR_FAILURE;
  }

  JSObject* boxObj = JSVAL_TO_OBJECT(boxVal);
  jsval promiseVal = JSVAL_VOID;
  jsval resVal = JSVAL_VOID;
  jsval rejVal = JSVAL_VOID;
  ::JS_GetProperty(cx, boxObj, "p", &promiseVal);
  ::JS_GetProperty(cx, boxObj, "res", &resVal);
  ::JS_GetProperty(cx, boxObj, "rej", &rejVal);

  JSObject* resolveFn = (JSVAL_IS_OBJECT(resVal) && !JSVAL_IS_NULL(resVal))
                        ? JSVAL_TO_OBJECT(resVal) : nsnull;
  JSObject* rejectFn = (JSVAL_IS_OBJECT(rejVal) && !JSVAL_IS_NULL(rejVal))
                       ? JSVAL_TO_OBJECT(rejVal) : nsnull;

  if (mDeferredLazyLoad) {
    mDeferredLazyLoad = PR_FALSE;
    DetachLazyScrollListener();
    LoadSelectedImage(PR_FALSE);
  }

  PRBool needQueue = PR_FALSE;
  if (mPendingRequest) {
    needQueue = PR_TRUE;
  } else if (!mCurrentRequest) {
    if (rejectFn) {
      jsval rval = JSVAL_VOID;
      JSString* msg = ::JS_NewStringCopyZ(cx, "Invalid image request");
      jsval errVal = msg ? STRING_TO_JSVAL(msg) : JSVAL_VOID;
      ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(rejectFn),
                             1, &errVal, &rval);
    }
  } else {
    PRUint32 status = 0;
    mCurrentRequest->GetImageStatus(&status);
    if (status & imgIRequest::STATUS_ERROR) {
      if (rejectFn) {
        jsval rval = JSVAL_VOID;
        JSString* msg = ::JS_NewStringCopyZ(cx, "Failed to decode image");
        jsval errVal = msg ? STRING_TO_JSVAL(msg) : JSVAL_VOID;
        ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(rejectFn),
                               1, &errVal, &rval);
      }
    } else if (status & imgIRequest::STATUS_LOAD_COMPLETE) {
      if (resolveFn) {
        jsval rval = JSVAL_VOID;
        jsval undef = JSVAL_VOID;
        ::JS_CallFunctionValue(cx, global, OBJECT_TO_JSVAL(resolveFn),
                               1, &undef, &rval);
      }
    } else {
      needQueue = PR_TRUE;
    }
  }

  if (needQueue) {
    RZImgDecodeEntry* entry = new RZImgDecodeEntry(sctx, cx, resolveFn, rejectFn);
    if (entry) {
      mPendingDecodes.AppendElement(entry);
    }
  }

  jsval* retvalPtr = nsnull;
  if (NS_SUCCEEDED(ncc->GetRetValPtr(&retvalPtr)) && retvalPtr) {
    *retvalPtr = promiseVal;
    ncc->SetReturnValueWasSet(PR_TRUE);
  }
  ::JS_LeaveLocalRootScope(cx);
  return NS_OK;
}


