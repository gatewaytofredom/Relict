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
 * The Original Code is RetroZilla CSS selector modernization code.
 *
 * The Initial Developer of the Original Code is
 * RetroZilla Contributors.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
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

#include "nsCSSParserInternal.h"
#include "nsCSSSelectorModern.h"
#include "nsContentUtils.h"
#include "nsIContent.h"
#include "nsIStyledContent.h"
#include "nsIPresShell.h"
#include "nsPresContext.h"
#include "nsVoidArray.h"
#include "nsIStyleRuleProcessor.h"

#define RZ_HAS_MAX_DEPTH 256
#define RZ_HAS_MAX_PARSE_DEPTH 32

static PRBool gHasAnyHasSelectorParsed = PR_FALSE;

PRBool
RZIsHasSelectorEnabled()
{
  return nsContentUtils::GetBoolPref("layout.css.has-selector.enabled", PR_TRUE);
}

PRBool
RZIsModernPseudosEnabled()
{
  return nsContentUtils::GetBoolPref("layout.css.modern-pseudos.enabled", PR_TRUE);
}

PRBool
RZIsModernPseudoClass(nsIAtom* aAtom)
{
  return aAtom == nsCSSPseudoClasses::anyLink ||
         aAtom == nsCSSPseudoClasses::focusVisible ||
         aAtom == nsCSSPseudoClasses::firstOfType ||
         aAtom == nsCSSPseudoClasses::lastOfType ||
         aAtom == nsCSSPseudoClasses::onlyOfType ||
         aAtom == nsCSSPseudoClasses::readOnly ||
         aAtom == nsCSSPseudoClasses::readWrite ||
         aAtom == nsCSSPseudoClasses::indeterminate ||
         aAtom == nsCSSPseudoClasses::placeholderShown;
}

static PRBool
IsPseudoElementTagAtom(nsIAtom* aAtom)
{
  if (!aAtom) {
    return PR_FALSE;
  }
  const char* str = nsnull;
  aAtom->GetUTF8String(&str);
  return (str && *str == ':') ? PR_TRUE : PR_FALSE;
}

static PRBool
SelectorChainHasPseudoElement(nsCSSSelector* aSel)
{
  nsCSSSelector* cur = aSel;
  while (cur) {
    if (IsPseudoElementTagAtom(cur->mTag)) {
      return PR_TRUE;
    }
    cur = cur->mNext;
  }
  return PR_FALSE;
}

CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseInnerSelectorList(nsresult&           aErrorCode,
                                      nsCSSSelectorList*& aOutList,
                                      PRBool              aAllowRelative)
{
  aOutList = nsnull;
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelNonFunc);
    return eSelectorParsingStatus_Error;
  }

  nsCSSSelectorList* head = nsnull;
  nsCSSSelectorList* tail = nsnull;

  for (;;) {
    PRUnichar leadOp = PRUnichar(0);
    if (aAllowRelative) {
      if (!GetToken(aErrorCode, PR_TRUE)) {
        REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
        delete head;
        return eSelectorParsingStatus_Error;
      }
      if (eCSSToken_Symbol == mToken.mType &&
          ('>' == mToken.mSymbol ||
           '+' == mToken.mSymbol ||
           '~' == mToken.mSymbol)) {
        leadOp = mToken.mSymbol;
      } else {
        UngetToken();
      }
    }

    nsCSSSelectorList* group = nsnull;
    if (!ParseSelectorGroup(aErrorCode, group) || !group || !group->mSelectors) {
      delete group;
      delete head;
      return eSelectorParsingStatus_Error;
    }

    if (SelectorChainHasPseudoElement(group->mSelectors)) {
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelPEInNot);
      delete group;
      delete head;
      return eSelectorParsingStatus_Error;
    }

    if (aAllowRelative && PRUnichar(0) != leadOp) {
      nsCSSSelector* chainTail = group->mSelectors;
      while (chainTail->mNext) {
        chainTail = chainTail->mNext;
      }
      chainTail->mOperator = leadOp;
    }

    if (!head) {
      head = group;
      tail = group;
    } else {
      tail->mNext = group;
      tail = group;
    }

    if (!GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
      delete head;
      return eSelectorParsingStatus_Error;
    }
    if (mToken.IsSymbol(',')) {
      continue;
    }
    if (mToken.IsSymbol(')')) {
      break;
    }
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
    UngetToken();
    delete head;
    return eSelectorParsingStatus_Error;
  }

  aOutList = head;
  return eSelectorParsingStatus_Continue;
}

CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseNotSelectorList(PRInt32&       aDataMask,
                                    nsCSSSelector& aSelector,
                                    nsresult&      aErrorCode)
{
  nsCSSSelectorList* parsed = nsnull;
  nsSelectorParsingStatus status =
    ParseInnerSelectorList(aErrorCode, parsed, PR_FALSE);
  if (eSelectorParsingStatus_Continue != status) {
    return status;
  }

  if (!aSelector.mNotList) {
    aSelector.mNotList = parsed;
  } else {
    nsCSSSelectorList* tail = aSelector.mNotList;
    while (tail->mNext) {
      tail = tail->mNext;
    }
    tail->mNext = parsed;
  }
  return eSelectorParsingStatus_Continue;
}

static void
FreeHasItemStrings(nsVoidArray& aItems)
{
  PRInt32 i;
  PRInt32 count = aItems.Count();
  for (i = 0; i < count; ++i) {
    delete NS_STATIC_CAST(nsString*, aItems.ElementAt(i));
  }
  aItems.Clear();
}

CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseHasSelectorList(PRInt32&       aDataMask,
                                    nsCSSSelector& aSelector,
                                    nsresult&      aErrorCode)
{
  static PRInt32 sHasParseDepth = 0;
  if (!RZIsHasSelectorEnabled() || sHasParseDepth >= RZ_HAS_MAX_PARSE_DEPTH) {
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
    return eSelectorParsingStatus_Error;
  }

  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelNonFunc);
    return eSelectorParsingStatus_Error;
  }

  nsVoidArray items;
  nsString* curItem = new nsString();
  if (!curItem) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return eSelectorParsingStatus_Error;
  }
  PRInt32 parenDepth = 0;
  PRInt32 bracketDepth = 0;
  PRInt32 braceDepth = 0;
  for (;;) {
    if (!GetToken(aErrorCode, PR_FALSE)) {
      REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
      delete curItem;
      FreeHasItemStrings(items);
      return eSelectorParsingStatus_Error;
    }
    if (eCSSToken_Symbol == mToken.mType) {
      PRUnichar sym = mToken.mSymbol;
      if (PRUnichar(')') == sym &&
          0 == parenDepth && 0 == bracketDepth && 0 == braceDepth) {
        items.AppendElement(curItem);
        curItem = nsnull;
        break;
      }
      if (PRUnichar(',') == sym &&
          0 == parenDepth && 0 == bracketDepth && 0 == braceDepth) {
        items.AppendElement(curItem);
        curItem = new nsString();
        if (!curItem) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          FreeHasItemStrings(items);
          return eSelectorParsingStatus_Error;
        }
        continue;
      }
      if (PRUnichar('(') == sym) {
        ++parenDepth;
      } else if (PRUnichar(')') == sym && parenDepth > 0) {
        --parenDepth;
      } else if (PRUnichar('[') == sym) {
        ++bracketDepth;
      } else if (PRUnichar(']') == sym && bracketDepth > 0) {
        --bracketDepth;
      } else if (PRUnichar('{') == sym) {
        ++braceDepth;
      } else if (PRUnichar('}') == sym && braceDepth > 0) {
        --braceDepth;
      }
    }
    if (eCSSToken_WhiteSpace == mToken.mType) {
      curItem->Append(PRUnichar(' '));
    } else {
      mToken.AppendToString(*curItem);
    }
  }

  ++sHasParseDepth;
  nsCSSSelectorList* head = nsnull;
  nsCSSSelectorList* tail = nsnull;

  PRInt32 idx;
  for (idx = 0; idx < items.Count(); ++idx) {
    nsString* itemStr = NS_STATIC_CAST(nsString*, items.ElementAt(idx));
    nsICSSParser* rawSub = nsnull;
    if (NS_SUCCEEDED(NS_NewCSSParser(&rawSub)) && rawSub) {
      CSSParserImpl* sub = NS_STATIC_CAST(CSSParserImpl*, rawSub);
      sub->SetCaseSensitive(mCaseSensitive);
      sub->SetQuirkMode(mNavQuirkMode);
      sub->mUnsafeRulesEnabled = mUnsafeRulesEnabled;
      sub->mSection = mSection;
      sub->mNameSpaceMap = mNameSpaceMap;
      sub->mSheet = mSheet;
#ifdef MOZ_SVG
      sub->mSVGMode = mSVGMode;
#endif
      nsAutoString buf(*itemStr);
      buf.Append(PRUnichar('{'));
      nsresult subErr = NS_OK;
      if (NS_SUCCEEDED(sub->InitScanner(buf, mSheetURL, 0, mBaseURL))) {
        PRUnichar leadOp = PRUnichar(0);
        PRBool ok = sub->GetToken(subErr, PR_TRUE);
        if (ok && eCSSToken_Symbol == sub->mToken.mType &&
            ('>' == sub->mToken.mSymbol ||
             '+' == sub->mToken.mSymbol ||
             '~' == sub->mToken.mSymbol)) {
          leadOp = sub->mToken.mSymbol;
        } else if (ok) {
          sub->UngetToken();
        }
        nsCSSSelectorList* group = nsnull;
        if (ok && sub->ParseSelectorGroup(subErr, group) &&
            group && group->mSelectors &&
            !SelectorChainHasPseudoElement(group->mSelectors) &&
            sub->GetToken(subErr, PR_TRUE) &&
            sub->mToken.IsSymbol('{')) {
          if (PRUnichar(0) != leadOp) {
            nsCSSSelector* chainTail = group->mSelectors;
            while (chainTail->mNext) {
              chainTail = chainTail->mNext;
            }
            chainTail->mOperator = leadOp;
          }
          if (!head) {
            head = group;
            tail = group;
          } else {
            tail->mNext = group;
            tail = group;
          }
        } else {
          delete group;
        }
        sub->ReleaseScanner();
      }
      rawSub->Release();
    }
  }
  --sHasParseDepth;
  FreeHasItemStrings(items);

  if (!head) {
    // All items were invalid (or list was empty): keep a non-matching
    // placeholder so SelectorMatches does not treat :has() as absent.
    head = new nsCSSSelectorList();
    if (!head) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return eSelectorParsingStatus_Error;
    }
    nsCSSSelector* neverSel = new nsCSSSelector();
    if (!neverSel) {
      delete head;
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return eSelectorParsingStatus_Error;
    }
    neverSel->mNameSpace = kNameSpaceID_None;
    neverSel->mTag = nsCSSPseudoClasses::has;
    head->mSelectors = neverSel;
  }

  if (!aSelector.mHasList) {
    aSelector.mHasList = head;
  } else {
    nsCSSSelectorList* hasTail = aSelector.mHasList;
    while (hasTail->mNext) {
      hasTail = hasTail->mNext;
    }
    hasTail->mNext = head;
  }
  gHasAnyHasSelectorParsed = PR_TRUE;
  return eSelectorParsingStatus_Continue;
}

static nsIContent*
NextElementSibling(nsIContent* aContent)
{
  if (!aContent) {
    return nsnull;
  }
  nsIContent* parent = aContent->GetParent();
  if (!parent) {
    return nsnull;
  }
  PRInt32 idx = parent->IndexOf(aContent);
  if (idx < 0) {
    return nsnull;
  }
  PRUint32 count = parent->GetChildCount();
  PRUint32 i;
  for (i = PRUint32(idx) + 1; i < count; ++i) {
    nsIContent* sib = parent->GetChildAt(i);
    if (sib && sib->IsContentOfType(nsIContent::eELEMENT)) {
      return sib;
    }
  }
  return nsnull;
}

static nsIContent*
PrevElementSibling(nsIContent* aContent)
{
  if (!aContent) {
    return nsnull;
  }
  nsIContent* parent = aContent->GetParent();
  if (!parent) {
    return nsnull;
  }
  PRInt32 idx = parent->IndexOf(aContent);
  while (--idx >= 0) {
    nsIContent* sib = parent->GetChildAt(PRUint32(idx));
    if (sib && sib->IsContentOfType(nsIContent::eELEMENT)) {
      return sib;
    }
  }
  return nsnull;
}

static PRBool
IsStrictDescendantOf(nsIContent* aNode, nsIContent* aAncestor)
{
  if (!aNode || !aAncestor) {
    return PR_FALSE;
  }
  nsIContent* cur = aNode->GetParent();
  PRInt32 depth = 0;
  while (cur && depth < RZ_HAS_MAX_DEPTH) {
    if (cur == aAncestor) {
      return PR_TRUE;
    }
    cur = cur->GetParent();
    ++depth;
  }
  return PR_FALSE;
}

static PRBool
IsFollowingElementSiblingOf(nsIContent* aNode, nsIContent* aAnchor)
{
  if (!aNode || !aAnchor) {
    return PR_FALSE;
  }
  nsIContent* parent = aAnchor->GetParent();
  if (!parent || aNode->GetParent() != parent) {
    return PR_FALSE;
  }
  return parent->IndexOf(aNode) > parent->IndexOf(aAnchor);
}

static PRBool
MatchRelativeChain(nsPresContext* aPresContext,
                   nsIContent* aCand,
                   nsCSSSelector* aSel,
                   nsIContent* aAnchor,
                   PRUnichar aLeadOp,
                   PRInt32 aDepth)
{
  if (!aCand || !aSel || aDepth > RZ_HAS_MAX_DEPTH) {
    return PR_FALSE;
  }

  RuleProcessorData data(aPresContext, aCand, nsnull);
  if (!RZSelectorMatchesSingle(data, aSel, 0, nsnull)) {
    return PR_FALSE;
  }

  if (!aSel->mNext) {
    if (PRUnichar('>') == aLeadOp) {
      return aCand->GetParent() == aAnchor;
    }
    if (PRUnichar('+') == aLeadOp) {
      return NextElementSibling(aAnchor) == aCand;
    }
    if (PRUnichar('~') == aLeadOp) {
      return IsFollowingElementSiblingOf(aCand, aAnchor);
    }
    return IsStrictDescendantOf(aCand, aAnchor);
  }

  PRUnichar op = aSel->mOperator;
  if (PRUnichar('>') == op) {
    nsIContent* parent = aCand->GetParent();
    if (!parent || !parent->IsContentOfType(nsIContent::eELEMENT)) {
      return PR_FALSE;
    }
    return MatchRelativeChain(aPresContext, parent, aSel->mNext,
                              aAnchor, aLeadOp, aDepth + 1);
  }
  if (PRUnichar('+') == op) {
    nsIContent* prev = PrevElementSibling(aCand);
    return MatchRelativeChain(aPresContext, prev, aSel->mNext,
                              aAnchor, aLeadOp, aDepth + 1);
  }
  if (PRUnichar('~') == op) {
    nsIContent* prev = PrevElementSibling(aCand);
    while (prev) {
      if (MatchRelativeChain(aPresContext, prev, aSel->mNext,
                             aAnchor, aLeadOp, aDepth + 1)) {
        return PR_TRUE;
      }
      prev = PrevElementSibling(prev);
    }
    return PR_FALSE;
  }

  /* Descendant combinator (PRUnichar(0)) */
  nsIContent* anc = aCand->GetParent();
  nsIContent* stopAt = (PRUnichar(0) == aLeadOp || PRUnichar('>') == aLeadOp)
                       ? aAnchor : aAnchor->GetParent();
  PRInt32 steps = 0;
  while (anc && anc != stopAt && steps < RZ_HAS_MAX_DEPTH) {
    if (anc->IsContentOfType(nsIContent::eELEMENT) &&
        MatchRelativeChain(aPresContext, anc, aSel->mNext,
                           aAnchor, aLeadOp, aDepth + 1)) {
      return PR_TRUE;
    }
    anc = anc->GetParent();
    ++steps;
  }
  return PR_FALSE;
}

static PRBool
SearchSubtreeForRelative(nsPresContext* aPresContext,
                         nsIContent* aRoot,
                         nsCSSSelector* aRootSel,
                         nsIContent* aAnchor,
                         PRUnichar aLeadOp,
                         PRInt32 aDepth)
{
  if (!aRoot || aDepth > RZ_HAS_MAX_DEPTH) {
    return PR_FALSE;
  }
  if (aRoot->IsContentOfType(nsIContent::eELEMENT)) {
    if (MatchRelativeChain(aPresContext, aRoot, aRootSel,
                           aAnchor, aLeadOp, 0)) {
      return PR_TRUE;
    }
  }
  PRUint32 count = aRoot->GetChildCount();
  PRUint32 i;
  for (i = 0; i < count; ++i) {
    nsIContent* child = aRoot->GetChildAt(i);
    if (child && child->IsContentOfType(nsIContent::eELEMENT)) {
      if (SearchSubtreeForRelative(aPresContext, child, aRootSel,
                                   aAnchor, aLeadOp, aDepth + 1)) {
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

static PRBool
MatchSingleRelativeItem(nsPresContext* aPresContext,
                        nsIContent* aAnchor,
                        nsCSSSelector* aRootSel)
{
  nsCSSSelector* tail = aRootSel;
  while (tail->mNext) {
    tail = tail->mNext;
  }
  PRUnichar leadOp = tail->mOperator;

  /* Fast path for single-compound relative selectors */
  if (aRootSel == tail) {
    if (PRUnichar('>') == leadOp) {
      PRUint32 count = aAnchor->GetChildCount();
      PRUint32 i;
      for (i = 0; i < count; ++i) {
        nsIContent* child = aAnchor->GetChildAt(i);
        if (child && child->IsContentOfType(nsIContent::eELEMENT)) {
          RuleProcessorData cdata(aPresContext, child, nsnull);
          if (RZSelectorMatchesSingle(cdata, aRootSel, 0, nsnull)) {
            return PR_TRUE;
          }
        }
      }
      return PR_FALSE;
    }
    if (PRUnichar('+') == leadOp) {
      nsIContent* sib = NextElementSibling(aAnchor);
      if (!sib) {
        return PR_FALSE;
      }
      RuleProcessorData sdata(aPresContext, sib, nsnull);
      return RZSelectorMatchesSingle(sdata, aRootSel, 0, nsnull);
    }
    if (PRUnichar('~') == leadOp) {
      nsIContent* sib = NextElementSibling(aAnchor);
      while (sib) {
        RuleProcessorData sdata(aPresContext, sib, nsnull);
        if (RZSelectorMatchesSingle(sdata, aRootSel, 0, nsnull)) {
          return PR_TRUE;
        }
        sib = NextElementSibling(sib);
      }
      return PR_FALSE;
    }
  }

  if (PRUnichar('+') == leadOp) {
    nsIContent* sib = NextElementSibling(aAnchor);
    return SearchSubtreeForRelative(aPresContext, sib, aRootSel,
                                    aAnchor, leadOp, 0);
  }
  if (PRUnichar('~') == leadOp) {
    nsIContent* sib = NextElementSibling(aAnchor);
    while (sib) {
      if (SearchSubtreeForRelative(aPresContext, sib, aRootSel,
                                   aAnchor, leadOp, 0)) {
        return PR_TRUE;
      }
      sib = NextElementSibling(sib);
    }
    return PR_FALSE;
  }

  /* Descendant or child relative selector: search element children subtrees */
  PRUint32 count = aAnchor->GetChildCount();
  PRUint32 i;
  for (i = 0; i < count; ++i) {
    nsIContent* child = aAnchor->GetChildAt(i);
    if (child && child->IsContentOfType(nsIContent::eELEMENT)) {
      if (SearchSubtreeForRelative(aPresContext, child, aRootSel,
                                   aAnchor, leadOp, 0)) {
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

PRBool
RZHasSelectorMatches(nsPresContext* aPresContext,
                     nsIContent* aAnchor,
                     nsCSSSelectorList* aHasList)
{
  if (!RZIsHasSelectorEnabled() || !aPresContext || !aAnchor || !aHasList) {
    return PR_FALSE;
  }
  if (!aAnchor->IsContentOfType(nsIContent::eELEMENT)) {
    return PR_FALSE;
  }

  for (nsCSSSelectorList* item = aHasList; item; item = item->mNext) {
    if (item->mSelectors &&
        MatchSingleRelativeItem(aPresContext, aAnchor, item->mSelectors)) {
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

static PRBool
SelectorDependsOnChange(nsCSSSelector* aSel,
                        nsIContent* aContent,
                        nsIAtom* aIDAttr,
                        nsIAtom* aClassAttr,
                        PRInt32 aStateMask,
                        nsIAtom* aAttribute)
{
  for (nsCSSSelector* cur = aSel; cur; cur = cur->mNext) {
    if (aStateMask != 0 && cur->mPseudoClassList) {
      return PR_TRUE;
    }
    if (aAttribute) {
      if (aAttribute == aIDAttr && cur->mIDList) {
        return PR_TRUE;
      }
      if (aAttribute == aClassAttr && cur->mClassList) {
        return PR_TRUE;
      }
      for (nsAttrSelector* attr = cur->mAttrList; attr; attr = attr->mNext) {
        if (attr->mAttr == aAttribute) {
          return PR_TRUE;
        }
      }
    }
    for (nsCSSSelectorList* notItem = cur->mNotList; notItem;
         notItem = notItem->mNext) {
      if (SelectorDependsOnChange(notItem->mSelectors, aContent, aIDAttr,
                                  aClassAttr, aStateMask, aAttribute)) {
        return PR_TRUE;
      }
    }
    for (nsCSSSelectorList* hasItem = cur->mHasList; hasItem;
         hasItem = hasItem->mNext) {
      if (SelectorDependsOnChange(hasItem->mSelectors, aContent, aIDAttr,
                                  aClassAttr, aStateMask, aAttribute)) {
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

void
RZCheckHasInvalidation(nsPresContext* aPresContext,
                       nsIContent* aContent,
                       PRInt32 aStateMask,
                       nsIAtom* aAttribute,
                       const nsVoidArray& aHasSelectors)
{
  if (!aPresContext || !aContent || aHasSelectors.Count() == 0) {
    return;
  }
  if (!RZIsHasSelectorEnabled()) {
    return;
  }

  nsIAtom* idAttr = aContent->GetIDAttributeName();
  nsIAtom* classAttr = nsnull;
  nsCOMPtr<nsIStyledContent> styled = do_QueryInterface(aContent);
  if (styled) {
    classAttr = styled->GetClassAttributeName();
  }

  PRInt32 count = aHasSelectors.Count();
  PRInt32 i;
  for (i = 0; i < count; ++i) {
    nsCSSSelector* owner =
      NS_STATIC_CAST(nsCSSSelector*, aHasSelectors.ElementAt(i));
    if (!owner || !owner->mHasList) {
      continue;
    }
    for (nsCSSSelectorList* item = owner->mHasList; item; item = item->mNext) {
      if (SelectorDependsOnChange(item->mSelectors, aContent, idAttr,
                                  classAttr, aStateMask, aAttribute)) {
        nsIPresShell* shell = aPresContext->PresShell();
        if (shell) {
          shell->ReconstructStyleData();
        }
        return;
      }
    }
  }
}

void
RZInvalidateHasOnChildMutation(nsIPresShell* aPresShell,
                               nsIContent* aContainer,
                               nsIContent* aChild,
                               PRInt32 aNewIndexInContainer)
{
  if (!aPresShell || !aContainer || !gHasAnyHasSelectorParsed ||
      !RZIsHasSelectorEnabled()) {
    return;
  }

  if (aChild) {
    if (!aChild->IsContentOfType(nsIContent::eELEMENT)) {
      return;
    }
  } else if (aNewIndexInContainer >= 0) {
    PRBool hasElement = PR_FALSE;
    PRUint32 count = aContainer->GetChildCount();
    PRUint32 i;
    for (i = PRUint32(aNewIndexInContainer); i < count; ++i) {
      nsIContent* child = aContainer->GetChildAt(i);
      if (child && child->IsContentOfType(nsIContent::eELEMENT)) {
        hasElement = PR_TRUE;
        break;
      }
    }
    if (!hasElement) {
      return;
    }
  }

  aPresShell->ReconstructStyleData();
}
