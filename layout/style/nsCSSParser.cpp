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
 *   emk <VYV03354@nifty.ne.jp>
 *   Daniel Glazman <glazman@netscape.com>
 *   L. David Baron <dbaron@dbaron.org>
 *   Boris Zbarsky <bzbarsky@mit.edu>
 *   Mats Palmgren <mats.palmgren@bredband.net>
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

#include "nsCSSParserInternal.h"
#include "nsCSSSelectorModern.h"
#include "nsContentUtils.h"

/* RetroZilla (card 193): the CSSParserImpl class declaration, shared
   scanner macros and inline helpers now live in nsCSSParserInternal.h.
   Modern parser subsystems are split into their own translation units:
   nsCSSParserColor.cpp, nsCSSParserAtRules.cpp, nsCSSParserValues.cpp
   (and nsCSSParserGrid.cpp from card 145).  This file keeps the scanner,
   rule-set/selector core and the remaining property parsers. */

#ifndef RZ_CSS_PARSER_GRID_TU

void AppendRuleToArray(nsICSSRule* aRule, void* aArray)
{
  nsISupportsArray* arr = (nsISupportsArray*) aArray;
  arr->AppendElement(aRule);
}

void AppendRuleToCOMArray(nsICSSRule* aRule, void* aArray)
{
  nsCOMArray<nsICSSRule>* arr = NS_STATIC_CAST(nsCOMArray<nsICSSRule>*, aArray);
  if (arr && aRule) {
    arr->AppendObject(aRule);
  }
}

void AppendRuleToSheet(nsICSSRule* aRule, void* aParser)
{
  CSSParserImpl* parser = (CSSParserImpl*) aParser;
  parser->AppendRule(aRule);
}

nsresult
NS_NewCSSParser(nsICSSParser** aInstancePtrResult)
{
  CSSParserImpl *it = new CSSParserImpl();

  if (it == nsnull) {
    return NS_ERROR_OUT_OF_MEMORY;
  }

  return it->QueryInterface(NS_GET_IID(nsICSSParser), (void **) aInstancePtrResult);
}

// Parse a standalone CSS selector list (as used by querySelector /
// querySelectorAll).  On success *aSelectorList receives a newly
// allocated nsCSSSelectorList (to be freed with RZFreeSelectorList)
// and NS_OK is returned; on a syntax error NS_ERROR_DOM_SYNTAX_ERR
// is returned and *aSelectorList is set to nsnull.
nsresult
CSSParserImpl::ParseSelectorStringImpl(const nsAString& aSelectorString,
                                       PRBool aCaseSensitive,
                                       PRBool aQuirkMode,
                                       void** aSelectorList)
{
  *aSelectorList = nsnull;

  SetCaseSensitive(aCaseSensitive);
  SetQuirkMode(aQuirkMode);

  // Parse the selector list followed by a synthetic '{' so that the
  // regular ParseSelectorList (which expects a rule terminator) drives
  // the token stream; this avoids stale pushed-back tokens at EOF.
  nsAutoString buf(aSelectorString);
  buf.Append(PRUnichar('{'));

  nsresult rv = InitScanner(buf, nsnull, 0, nsnull);
  if (NS_FAILED(rv)) {
    return rv;
  }

  mSection = eCSSSection_General;

  nsresult errorCode = NS_OK;
  nsCSSSelectorList* list = nsnull;
  if (!ParseSelectorList(errorCode, list) || !list) {
    ReleaseScanner();
    return NS_ERROR_DOM_SYNTAX_ERR;
  }

  ReleaseScanner();
  *aSelectorList = list;
  return NS_OK;
}

nsresult
RZParseSelectorString(const nsAString& aSelectorString,
                      PRBool aCaseSensitive,
                      PRBool aQuirkMode,
                      void** aSelectorList)
{
  nsICSSParser* raw = nsnull;
  nsresult rv = NS_NewCSSParser(&raw);
  if (NS_FAILED(rv) || !raw) {
    *aSelectorList = nsnull;
    return NS_FAILED(rv) ? rv : NS_ERROR_OUT_OF_MEMORY;
  }
  CSSParserImpl* impl = NS_STATIC_CAST(CSSParserImpl*, raw);
  rv = impl->ParseSelectorStringImpl(aSelectorString, aCaseSensitive,
                                     aQuirkMode, aSelectorList);
  raw->Release();
  return rv;
}

#ifdef CSS_REPORT_PARSE_ERRORS

#define REPORT_UNEXPECTED(msg_) \
  mScanner.ReportUnexpected(#msg_)

#define REPORT_UNEXPECTED_P(msg_, params_) \
  mScanner.ReportUnexpectedParams(#msg_, params_, NS_ARRAY_LENGTH(params_))

#define REPORT_UNEXPECTED_EOF(lf_) \
  mScanner.ReportUnexpectedEOF(#lf_)

#define REPORT_UNEXPECTED_TOKEN(msg_) \
  mScanner.ReportUnexpectedToken(mToken, #msg_)

#define REPORT_UNEXPECTED_TOKEN_P(msg_, params_) \
  mScanner.ReportUnexpectedTokenParams(mToken, #msg_, \
                                       params_, NS_ARRAY_LENGTH(params_))


#define OUTPUT_ERROR() \
  mScanner.OutputError()

#define CLEAR_ERROR() \
  mScanner.ClearError()

#else

#define REPORT_UNEXPECTED(msg_)
#define REPORT_UNEXPECTED_P(msg_, params_)
#define REPORT_UNEXPECTED_EOF(lf_)
#define REPORT_UNEXPECTED_TOKEN(msg_)
#define REPORT_UNEXPECTED_TOKEN_P(msg_, params_)
#define OUTPUT_ERROR()
#define CLEAR_ERROR()

#endif

CSSParserImpl::CSSParserImpl()
  : mToken(),
    mScanner(),
    mChildLoader(nsnull),
    mSection(eCSSSection_Charset),
    mNameSpaceMap(nsnull),
    mHavePushBack(PR_FALSE),
    mNavQuirkMode(PR_FALSE),
    mUnsafeRulesEnabled(PR_FALSE),
#ifdef MOZ_SVG
    mSVGMode(PR_FALSE),
#endif
    mHTMLMediaMode(PR_FALSE),
    mHandleAlphaColors(PR_TRUE),
    mCaseSensitive(PR_FALSE),
    mParsingCompoundProperty(PR_FALSE),
    mRecordingDeclTokens(PR_FALSE),
    mSawVarFunction(PR_FALSE),
    mCurrentLayerIndex(-1),
    mNestingDepth(0),
    mLightDarkDepth(0),
    mColorFuncDepth(0),
    mDeclParenDepth(0),
    mDeclBracketDepth(0),
    mParsingHas(PR_FALSE),
    mSawTokenError(PR_FALSE)
#ifdef DEBUG
    , mScannerInited(PR_FALSE)
#endif
{
}

NS_IMPL_ISUPPORTS2(CSSParserImpl, nsICSSParser, nsICSSParser_MOZILLA_1_8_BRANCH)

CSSParserImpl::~CSSParserImpl()
{
  mData.AssertInitialState();
  mTempData.AssertInitialState();
  mSawTokenError = PR_FALSE;
  mDeclParenDepth = 0;
  mDeclBracketDepth = 0;
  ClearLayers();
}

void
CSSParserImpl::ClearLayers()
{
  PRInt32 count = mLayers.Count();
  PRInt32 i;
  for (i = 0; i < count; ++i) {
    delete NS_STATIC_CAST(nsString*, mLayers.ElementAt(i));
  }
  mLayers.Clear();
  mCurrentLayerIndex = -1;
}

extern PRInt32 RZSheetRegisterLayer(nsICSSStyleSheet* aSheet,
                                    const nsAString& aName);
extern PRBool RZSheetGetLayerName(nsICSSStyleSheet* aSheet,
                                  PRInt32 aIndex,
                                  nsAString& aOutName);

PRInt32
CSSParserImpl::RegisterLayer(const nsAString& aName)
{
  if (mSheet) {
    return RZSheetRegisterLayer(mSheet, aName);
  }
  if (!aName.IsEmpty()) {
    PRInt32 count = mLayers.Count();
    PRInt32 i;
    for (i = 0; i < count; ++i) {
      nsString* existing = NS_STATIC_CAST(nsString*, mLayers.ElementAt(i));
      if (existing && existing->Equals(aName)) {
        return i;
      }
    }
  }
  nsString* entry = new nsString(aName);
  if (!entry) return -1;
  mLayers.AppendElement(entry);
  return mLayers.Count() - 1;
}

PRBool
CSSParserImpl::GetLayerName(PRInt32 aIndex, nsAString& aOutName)
{
  if (mSheet) {
    return RZSheetGetLayerName(mSheet, aIndex, aOutName);
  }
  aOutName.Truncate();
  if (aIndex >= 0 && aIndex < mLayers.Count()) {
    nsString* nm = NS_STATIC_CAST(nsString*, mLayers.ElementAt(aIndex));
    if (nm && !nm->IsEmpty()) {
      aOutName.Assign(*nm);
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

NS_IMETHODIMP
CSSParserImpl::SetStyleSheet(nsICSSStyleSheet* aSheet)
{
  NS_PRECONDITION(nsnull != aSheet, "null ptr");
  if (nsnull == aSheet) {
    return NS_ERROR_NULL_POINTER;
  }

  if (aSheet != mSheet) {
    // Switch to using the new sheet
    mGroupStack.Clear();
    ClearLayers();
    mSheet = aSheet;
    mNameSpaceMap = mSheet->GetNameSpaceMap();
  }

  return NS_OK;
}

NS_IMETHODIMP
CSSParserImpl::SetCaseSensitive(PRBool aCaseSensitive)
{
  NS_ASSERTION(aCaseSensitive == PR_TRUE || aCaseSensitive == PR_FALSE, "bad PRBool value");
  mCaseSensitive = aCaseSensitive;
  return NS_OK;
}

NS_IMETHODIMP
CSSParserImpl::SetQuirkMode(PRBool aQuirkMode)
{
  NS_ASSERTION(aQuirkMode == PR_TRUE || aQuirkMode == PR_FALSE, "bad PRBool value");
  mNavQuirkMode = aQuirkMode;
  return NS_OK;
}

#ifdef MOZ_SVG
NS_IMETHODIMP
CSSParserImpl::SetSVGMode(PRBool aSVGMode)
{
  NS_ASSERTION(aSVGMode == PR_TRUE || aSVGMode == PR_FALSE, "bad PRBool value");
  mSVGMode = aSVGMode;
  return NS_OK;
}
#endif

NS_IMETHODIMP
CSSParserImpl::SetChildLoader(nsICSSLoader* aChildLoader)
{
  mChildLoader = aChildLoader;  // not ref counted, it owns us
  return NS_OK;
}

nsresult
CSSParserImpl::InitScanner(nsIUnicharInputStream* aInput, nsIURI* aSheetURI,
                           PRUint32 aLineNumber, nsIURI* aBaseURI)
{
  NS_ASSERTION(! mScannerInited, "already have scanner");

  mScanner.Init(aInput, aSheetURI, aLineNumber);
#ifdef DEBUG
  mScannerInited = PR_TRUE;
#endif
  mBaseURL = aBaseURI;
  mSheetURL = aSheetURI;

  mHavePushBack = PR_FALSE;

  return NS_OK;
}

nsresult
CSSParserImpl::InitScanner(const nsAString& aBuffer, nsIURI* aSheetURI,
                           PRUint32 aLineNumber, nsIURI* aBaseURI)
{
  // Having it not own the string is OK since the caller will hold on to
  // the stream until we're done parsing.
  nsCOMPtr<nsIUnicharInputStream> input;
  nsresult rv = NS_NewStringUnicharInputStream(getter_AddRefs(input),
                                               &aBuffer, PR_FALSE);
  if (NS_FAILED(rv)) {
    return rv;
  }

  return InitScanner(input, aSheetURI, aLineNumber, aBaseURI);
}

nsresult
CSSParserImpl::ReleaseScanner(void)
{
  mScanner.Close();
#ifdef DEBUG
  mScannerInited = PR_FALSE;
#endif
  mBaseURL = nsnull;
  mSheetURL = nsnull;
  return NS_OK;
}


NS_IMETHODIMP
CSSParserImpl::Parse(nsIUnicharInputStream* aInput,
                     nsIURI*                aSheetURI,
                     nsIURI*                aBaseURI,
                     PRUint32               aLineNumber,
                     nsICSSStyleSheet*&     aResult)
{
  return Parse(aInput, aSheetURI, aBaseURI, aLineNumber, PR_FALSE, aResult);
}

NS_IMETHODIMP
CSSParserImpl::Parse(nsIUnicharInputStream* aInput,
                     nsIURI*                aSheetURI,
                     nsIURI*                aBaseURI,
                     PRUint32               aLineNumber,
                     PRBool                 aAllowUnsafeRules,
                     nsICSSStyleSheet*&     aResult)
{
  NS_ASSERTION(nsnull != aBaseURI, "need base URL");
  NS_ASSERTION(nsnull != aSheetURI, "need sheet URL");

  if (! mSheet) {
    NS_NewCSSStyleSheet(getter_AddRefs(mSheet));
    NS_ENSURE_TRUE(mSheet, NS_ERROR_OUT_OF_MEMORY);

    nsCOMPtr<nsICSSStyleSheet_MOZILLA_1_8_BRANCH> sheet =
      do_QueryInterface(mSheet);
    sheet->SetURIs18(aSheetURI, aSheetURI, aBaseURI);
    mNameSpaceMap = nsnull;
  }
#ifdef DEBUG
  else {
    nsCOMPtr<nsIURI> uri;
    mSheet->GetSheetURI(getter_AddRefs(uri));
    PRBool equal;
    aSheetURI->Equals(uri, &equal);
    NS_ASSERTION(equal, "Sheet URI does not match passed URI");
  }
#endif
  
  nsresult errorCode = NS_OK;

  nsresult result = InitScanner(aInput, aSheetURI, aLineNumber, aBaseURI);
  if (! NS_SUCCEEDED(result)) {
    return result;
  }

  PRInt32 ruleCount = 0;
  mSheet->StyleRuleCount(ruleCount);
  if (0 < ruleCount) {
    nsICSSRule* lastRule = nsnull;
    mSheet->GetStyleRuleAt(ruleCount - 1, lastRule);
    if (lastRule) {
      PRInt32 type;
      lastRule->GetType(type);
      switch (type) {
        case nsICSSRule::CHARSET_RULE:
        case nsICSSRule::IMPORT_RULE:     
          mSection = eCSSSection_Import;    
          break;
        case nsICSSRule::NAMESPACE_RULE:  
          mSection = eCSSSection_NameSpace; 
          break;
        default:  
          mSection = eCSSSection_General; 
          break;
      }
      NS_RELEASE(lastRule);
    }
  }
  else {
    mSection = eCSSSection_Charset; // sheet is empty, any rules are fair
  }

  mUnsafeRulesEnabled = aAllowUnsafeRules;

  nsCSSToken* tk = &mToken;
  for (;;) {
    // Get next non-whitespace token
    if (!GetToken(errorCode, PR_TRUE)) {
      OUTPUT_ERROR();
      break;
    }
    if (eCSSToken_HTMLComment == tk->mType) {
      continue; // legal here only
    }
    if (eCSSToken_Symbol == tk->mType &&
        ('}' == tk->mSymbol || ')' == tk->mSymbol || ']' == tk->mSymbol)) {
      continue; // ignore stray closing delimiters at top level
    }
    if (eCSSToken_AtKeyword == tk->mType) {
      ParseAtRule(errorCode, AppendRuleToSheet, this);
      continue;
    }
    UngetToken();
    if (ParseRuleSet(errorCode, AppendRuleToSheet, this)) {
      mSection = eCSSSection_General;
    }
  }
  ReleaseScanner();

  mUnsafeRulesEnabled = PR_FALSE;

  aResult = mSheet;
  NS_ADDREF(aResult);

  return NS_OK;
}

NS_IMETHODIMP
CSSParserImpl::ParseStyleAttribute(const nsAString& aAttributeValue,
                                   nsIURI*                  aDocURL,
                                   nsIURI*                  aBaseURL,
                                   nsICSSStyleRule**        aResult)
{
  NS_ASSERTION(nsnull != aBaseURL, "need base URL");

  nsresult rv =
    InitScanner(aAttributeValue, aDocURL, 0, aBaseURL); // XXX line number
  if (! NS_SUCCEEDED(rv)) {
    return rv;
  }

  mSection = eCSSSection_General;
  nsresult errorCode = NS_OK;

  // In quirks mode, allow style declarations to have braces or not
  // (bug 99554).
  PRBool haveBraces;
  if (mNavQuirkMode) {
    GetToken(errorCode, PR_TRUE);
    haveBraces = eCSSToken_Symbol == mToken.mType &&
                 '{' == mToken.mSymbol;
    UngetToken();
  }
  else {
    haveBraces = PR_FALSE;
  }

  nsCSSDeclaration* declaration = ParseDeclarationBlock(errorCode, haveBraces);
  if (declaration) {
    // Create a style rule for the delcaration
    nsICSSStyleRule* rule = nsnull;
    rv = NS_NewCSSStyleRule(&rule, nsnull, declaration);
    if (NS_FAILED(rv)) {
      declaration->RuleAbort();
      ReleaseScanner();
      return rv;
    }
    *aResult = rule;
  }
  else {
    *aResult = nsnull;
  }

  ReleaseScanner();

  return NS_OK;
}

NS_IMETHODIMP
CSSParserImpl::ParseAndAppendDeclaration(const nsAString&  aBuffer,
                                         nsIURI*           aSheetURL,
                                         nsIURI*           aBaseURL,
                                         nsCSSDeclaration* aDeclaration,
                                         PRBool            aParseOnlyOneDecl,
                                         PRBool*           aChanged,
                                         PRBool            aClearOldDecl)
{
//  NS_ASSERTION(nsnull != aBaseURL, "need base URL");
  *aChanged = PR_FALSE;

  nsresult rv = InitScanner(aBuffer, aSheetURL, 0, aBaseURL);
  if (! NS_SUCCEEDED(rv)) {
    return rv;
  }

  mSection = eCSSSection_General;
  nsresult errorCode = NS_OK;

  if (aClearOldDecl) {
    mData.AssertInitialState();
    aDeclaration->ClearData();
    // We could check if it was already empty, but...
    *aChanged = PR_TRUE;
  } else {
    aDeclaration->ExpandTo(&mData);
  }

  do {
    // If we cleared the old decl, then we want to be calling
    // ValueAppended as we parse.
    if (!ParseDeclaration(errorCode, aDeclaration, PR_FALSE,
                          aClearOldDecl, aChanged)) {
      NS_ASSERTION(errorCode != nsresult(-1), "-1 is no longer used for EOF");
      rv = errorCode;

      if (NS_FAILED(errorCode))
        break;

      if (!SkipDeclaration(errorCode, PR_FALSE)) {
        NS_ASSERTION(errorCode != nsresult(-1), "-1 is no longer used for EOF");
        rv = errorCode;
        break;
      }
    }
  } while (!aParseOnlyOneDecl);
  aDeclaration->CompressFrom(&mData);

  ReleaseScanner();
  return rv;
}

NS_IMETHODIMP
CSSParserImpl::ParseRule(const nsAString& aRule,
                         nsIURI*            aSheetURL,
                         nsIURI*            aBaseURL,
                         nsISupportsArray** aResult)
{
  NS_ASSERTION(nsnull != aBaseURL, "need base URL");
  NS_ENSURE_ARG_POINTER(aResult);

  nsresult rv = InitScanner(aRule, aSheetURL, 0, aBaseURL);
  if (NS_FAILED(rv)) {
    return rv;
  }

  rv = NS_NewISupportsArray(aResult);
  if (NS_FAILED(rv)) {
    ReleaseScanner();
    return rv;
  }
  
  mSection = eCSSSection_Charset; // callers are responsible for rejecting invalid rules.
  nsresult errorCode = NS_OK;

  nsCSSToken* tk = &mToken;
  // Get first non-whitespace token
  if (!GetToken(errorCode, PR_TRUE)) {
    REPORT_UNEXPECTED(PEParseRuleWSOnly);
    OUTPUT_ERROR();
  } else if (eCSSToken_AtKeyword == tk->mType) {
    ParseAtRule(errorCode, AppendRuleToArray, *aResult);    
  }
  else {
    UngetToken();
    ParseRuleSet(errorCode, AppendRuleToArray, *aResult);
  }
  OUTPUT_ERROR();
  ReleaseScanner();
  return NS_OK;
}

//XXXbz this function does not deal well with something like "foo
//!important" as the aPropValue.  It will parse the "foo" and set it
//in the decl, then ignore the !important.  It should either fail to
//parse this or do !important correctly....
NS_IMETHODIMP
CSSParserImpl::ParseProperty(const nsCSSProperty aPropID,
                             const nsAString& aPropValue,
                             nsIURI* aSheetURL,
                             nsIURI* aBaseURL,
                             nsCSSDeclaration* aDeclaration,
                             PRBool* aChanged)
{
  NS_ASSERTION(nsnull != aBaseURL, "need base URL");
  NS_ASSERTION(nsnull != aDeclaration, "Need declaration to parse into!");
  *aChanged = PR_FALSE;

  nsresult rv = InitScanner(aPropValue, aSheetURL, 0, aBaseURL);
  if (NS_FAILED(rv)) {
    return rv;
  }

  mSection = eCSSSection_General;
  nsresult errorCode = NS_OK;

  if (eCSSProperty_UNKNOWN == aPropID) { // unknown property
    NS_ConvertASCIItoUTF16 propName(nsCSSProps::GetStringValue(aPropID));
    const PRUnichar *params[] = {
      propName.get()
    };
    REPORT_UNEXPECTED_P(PEUnknownProperty, params);
    REPORT_UNEXPECTED(PEDeclDropped);
    OUTPUT_ERROR();
    ReleaseScanner();
    return NS_OK;
  }
  
  mData.AssertInitialState();
  mTempData.AssertInitialState();
  mSawTokenError = PR_FALSE;
  mDeclParenDepth = 0;
  mDeclBracketDepth = 0;
  aDeclaration->ExpandTo(&mData);
  nsresult result = NS_OK;
  if (ParseProperty(errorCode, aPropID)) {
    TransferTempData(aDeclaration, aPropID, PR_FALSE, PR_FALSE, aChanged);
  } else {
    NS_ConvertASCIItoUTF16 propName(nsCSSProps::GetStringValue(aPropID));
    const PRUnichar *params[] = {
      propName.get()
    };
    REPORT_UNEXPECTED_P(PEPropertyParsingError, params);
    REPORT_UNEXPECTED(PEDeclDropped);
    OUTPUT_ERROR();
    ClearTempData(aPropID);
    NS_ASSERTION(errorCode != nsresult(-1), "-1 is no longer used for EOF");
    result = errorCode;
  }
  CLEAR_ERROR();
  
  aDeclaration->CompressFrom(&mData);
  
  ReleaseScanner();
  return result;
}

NS_IMETHODIMP
CSSParserImpl::ParseMediaList(const nsSubstring& aBuffer,
                              nsIURI* aURL, // for error reporting
                              PRUint32 aLineNumber, // for error reporting
                              nsMediaList* aMediaList,
                              PRBool aHTMLMode)
{
  aMediaList->Clear();
  nsresult rv = NS_OK;

  if (aHTMLMode) {
    mHTMLMediaMode = PR_TRUE;

    // XXXldb We need to make the scanner not skip CSS comments!  (Or
    // should we?)

    // Follow the parsing rules in 
    // http://www.w3.org/TR/1999/REC-html401-19991224/types.html#type-media-descriptors

    for (PRUint32 sub = 0, sub_end; sub < aBuffer.Length(); sub = sub_end + 1) {
      sub_end = aBuffer.FindChar(PRUnichar(','), sub);
      if (sub_end == PRUint32(kNotFound))
        sub_end = aBuffer.Length();

      PRUint32 parse_start, parse_end;
      for (parse_start = sub;
           parse_start < sub_end && nsCRT::IsAsciiSpace(aBuffer[parse_start]);
           ++parse_start)
        ;

      for (parse_end = parse_start;
           parse_end < sub_end &&
           (nsCRT::IsAsciiAlpha(aBuffer[parse_end]) ||
            nsCRT::IsAsciiDigit(aBuffer[parse_end]) ||
            aBuffer[parse_end] == PRUnichar('-'));
           ++parse_end)
        ;

      DoParseMediaList(Substring(aBuffer, parse_start, parse_end - parse_start),
                       aURL, aLineNumber, aMediaList);
    }

    mHTMLMediaMode = PR_FALSE;
  } else {
    rv = DoParseMediaList(aBuffer, aURL, aLineNumber, aMediaList);
  }

  return rv;
}

// All parameters but the first are the same as for |ParseMediaList|,
// but for HTML we get the buffer in chunks according to the HTML spec's
// parsing rules instead of in one piece.
nsresult
CSSParserImpl::DoParseMediaList(const nsSubstring& aBuffer,
                                nsIURI* aURL, // for error reporting
                                PRUint32 aLineNumber, // for error reporting
                                nsMediaList* aMediaList)
{
  // fake base URL since media lists don't have URLs in them
  nsresult rv = InitScanner(aBuffer, aURL, aLineNumber, aURL);
  if (NS_FAILED(rv)) {
    return rv;
  }

  if (!GatherMedia(rv, aMediaList, PRUnichar(0)) && !mHTMLMediaMode) {
    OUTPUT_ERROR();
  }
  CLEAR_ERROR();
  ReleaseScanner();
  return rv;
}

NS_IMETHODIMP
CSSParserImpl::ParseColorString(const nsSubstring& aBuffer,
                                nsIURI* aURL, // for error reporting
                                PRUint32 aLineNumber, // for error reporting
                                PRBool aHandleAlphaColors,
                                nscolor* aColor)
{
  NS_ASSERTION(aHandleAlphaColors == PR_TRUE || aHandleAlphaColors == PR_FALSE, "bad PRBool value");

  nsresult rv = NS_ERROR_FAILURE;

  rv = InitScanner(aBuffer, aURL, aLineNumber, aURL);
  if (NS_FAILED(rv))
    return rv;

  PRBool origHandleAlphaColors = mHandleAlphaColors;
  mHandleAlphaColors = aHandleAlphaColors;

  nsCSSValue value;
  PRBool colorParsed = ParseColor(rv, value);

  CLEAR_ERROR();
  ReleaseScanner();

  mHandleAlphaColors = origHandleAlphaColors;

  if (!colorParsed) {
    return NS_ERROR_FAILURE;
  }

  if (value.GetUnit() == eCSSUnit_String) {
    nsAutoString s;
    nscolor rgba;
    if (NS_ColorNameToRGB(value.GetStringValue(s), &rgba)) {
      (*aColor) = rgba;
      rv = NS_OK;
    }
  } else if (value.GetUnit() == eCSSUnit_Color) {
    (*aColor) = value.GetColorValue();
    rv = NS_OK;
  } else if (value.GetUnit() == eCSSUnit_Integer) {
    PRInt32 intValue = value.GetIntValue();
    if (intValue >= 0) {
      nsCOMPtr<nsILookAndFeel> lfSvc = do_GetService("@mozilla.org/widget/lookandfeel;1");
      if (lfSvc) {
        nscolor rgba;
        rv = lfSvc->GetColor((nsILookAndFeel::nsColorID) value.GetIntValue(), rgba);
        if (NS_SUCCEEDED(rv))
          (*aColor) = rgba;
      }
    } else {
      // XXX - this is NS_COLOR_CURRENTCOLOR, NS_COLOR_MOZ_HYPERLINKTEXT, etc.
      // which we don't handle as per the ParseColorString definition.  Should
      // remove this limitation at some point.
      rv = NS_ERROR_FAILURE;
    }
  }

  return rv;
}

//----------------------------------------------------------------------

PRBool CSSParserImpl::GetToken(nsresult& aErrorCode, PRBool aSkipWS)
{
  for (;;) {
    if (!mHavePushBack) {
      if (!mScanner.Next(aErrorCode, mToken)) {
        break;
      }
      if (mRecordingDeclTokens) {
        if (eCSSToken_Error == mToken.mType) {
          mSawTokenError = PR_TRUE;
        } else if (eCSSToken_Symbol == mToken.mType) {
          if ('(' == mToken.mSymbol) {
            ++mDeclParenDepth;
          } else if (')' == mToken.mSymbol && mDeclParenDepth > 0) {
            --mDeclParenDepth;
          } else if ('[' == mToken.mSymbol) {
            ++mDeclBracketDepth;
          } else if (']' == mToken.mSymbol && mDeclBracketDepth > 0) {
            --mDeclBracketDepth;
          }
        }
      }
      if (mRecordingDeclTokens &&
          !(mToken.IsSymbol(';') || mToken.IsSymbol('}'))) {
        if (eCSSToken_Function == mToken.mType &&
            mToken.mIdent.LowerCaseEqualsLiteral("var")) {
          mSawVarFunction = PR_TRUE;
        }
        if (eCSSToken_WhiteSpace == mToken.mType) {
          mDeclRawValue.Append(PRUnichar(' '));
        } else {
          mToken.AppendToString(mDeclRawValue);
        }
      }
    }
    mHavePushBack = PR_FALSE;
    if (aSkipWS && (eCSSToken_WhiteSpace == mToken.mType)) {
      continue;
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::GetURLToken(nsresult& aErrorCode, PRBool aSkipWS)
{
  for (;;) {
    // XXXldb This pushback code doesn't make sense.
    if (! mHavePushBack) {
      if (! mScanner.NextURL(aErrorCode, mToken)) {
        break;
      }
    }
    mHavePushBack = PR_FALSE;
    if (aSkipWS && (eCSSToken_WhiteSpace == mToken.mType)) {
      continue;
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

void CSSParserImpl::UngetToken()
{
  NS_PRECONDITION(mHavePushBack == PR_FALSE, "double pushback");
  mHavePushBack = PR_TRUE;
}

PRBool CSSParserImpl::ExpectSymbol(nsresult& aErrorCode,
                                   PRUnichar aSymbol,
                                   PRBool aSkipWS)
{
  if (!GetToken(aErrorCode, aSkipWS)) {
    return PR_FALSE;
  }
  if (mToken.IsSymbol(aSymbol)) {
    return PR_TRUE;
  }
  UngetToken();
  return PR_FALSE;
}

PRBool CSSParserImpl::ExpectEndProperty(nsresult& aErrorCode, PRBool aSkipWS)
{
  if (!GetToken(aErrorCode, aSkipWS)) {
    return PR_TRUE; // properties may end with eof
  }
  if ((eCSSToken_Symbol == mToken.mType) &&
      ((';' == mToken.mSymbol) || ('!' == mToken.mSymbol) || ('}' == mToken.mSymbol))) {
    // XXX need to verify that ! is only followed by "important [;|}]
    // XXX this requires a multi-token pushback buffer
    UngetToken();
    return PR_TRUE;
  }
  REPORT_UNEXPECTED_TOKEN(PEExpectEndProperty);
  UngetToken();
  return PR_FALSE;
}


nsString* CSSParserImpl::NextIdent(nsresult& aErrorCode)
{
  // XXX Error reporting?
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return nsnull;
  }
  if (eCSSToken_Ident != mToken.mType) {
    UngetToken();
    return nsnull;
  }
  return &mToken.mIdent;
}


void CSSParserImpl::SkipUntil(nsresult& aErrorCode, PRUnichar aStopSymbol)
{
  nsCSSToken* tk = &mToken;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Symbol == tk->mType) {
      PRUnichar symbol = tk->mSymbol;
      if (symbol == aStopSymbol) {
        break;
      } else if (aStopSymbol != '}' && '}' == symbol) {
        // Stop at unmatched '}' so an unclosed '(' or '[' does not eat
        // past the enclosing block.
        UngetToken();
        break;
      } else if ('{' == symbol) {
        SkipUntil(aErrorCode, '}');
      } else if ('[' == symbol) {
        SkipUntil(aErrorCode, ']');
      } else if ('(' == symbol) {
        SkipUntil(aErrorCode, ')');
      }
    }
  }
}

PRBool CSSParserImpl::GetNonCloseParenToken(nsresult& aErrorCode, PRBool aSkipWS)
{
  if (!GetToken(aErrorCode, aSkipWS))
    return PR_FALSE;
  if (mToken.mType == eCSSToken_Symbol && mToken.mSymbol == ')') {
    UngetToken();
    return PR_FALSE;
  }
  return PR_TRUE;
}

PRBool
CSSParserImpl::SkipDeclaration(nsresult& aErrorCode, PRBool aCheckForBraces)
{
  if (mSawTokenError) {
    // An unclosed string terminates at newline (eCSSToken_Error) so the
    // following line can still be parsed as the next declaration.
    mSawTokenError = PR_FALSE;
    mDeclParenDepth = 0;
    mDeclBracketDepth = 0;
    if (mHavePushBack && eCSSToken_Error == mToken.mType) {
      mHavePushBack = PR_FALSE;
    }
    return PR_TRUE;
  }
  PRInt32 parenDepth = mDeclParenDepth;
  PRInt32 bracketDepth = mDeclBracketDepth;
  mDeclParenDepth = 0;
  mDeclBracketDepth = 0;
  nsCSSToken* tk = &mToken;
  for (;;) {
    PRBool wasPushBack = mHavePushBack;
    if (!GetToken(aErrorCode, PR_TRUE)) {
      if (aCheckForBraces) {
        REPORT_UNEXPECTED_EOF(PESkipDeclBraceEOF);
      }
      return PR_FALSE;
    }
    if (eCSSToken_Symbol == tk->mType) {
      PRUnichar symbol = tk->mSymbol;
      if (aCheckForBraces && '}' == symbol) {
        UngetToken();
        break;
      }
      if (';' == symbol && parenDepth == 0 && bracketDepth == 0) {
        break;
      }
      if ('{' == symbol) {
        SkipUntil(aErrorCode, '}');
      } else if (!wasPushBack) {
        if ('(' == symbol) {
          ++parenDepth;
        } else if (')' == symbol && parenDepth > 0) {
          --parenDepth;
        } else if ('[' == symbol) {
          ++bracketDepth;
        } else if (']' == symbol && bracketDepth > 0) {
          --bracketDepth;
        }
      }
    }
  }
  return PR_TRUE;
}

void CSSParserImpl::SkipRuleSet(nsresult& aErrorCode)
{
  nsCSSToken* tk = &mToken;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PESkipRSBraceEOF);
      break;
    }
    if (eCSSToken_Symbol == tk->mType) {
      PRUnichar symbol = tk->mSymbol;
      if ('{' == symbol) {
        SkipUntil(aErrorCode, '}');
        break;
      }
      if ('}' == symbol) {
        if (mGroupStack.Count() > 0) {
          UngetToken();
        }
        break;
      }
      if ('(' == symbol) {
        SkipUntil(aErrorCode, ')');
      } else if ('[' == symbol) {
        SkipUntil(aErrorCode, ']');
      }
    }
  }
}

PRBool CSSParserImpl::PushGroup(nsICSSGroupRule* aRule)
{
  if (mGroupStack.AppendObject(aRule))
    return PR_TRUE;

  return PR_FALSE;
}

void CSSParserImpl::PopGroup(void)
{
  PRInt32 count = mGroupStack.Count();
  if (0 < count) {
    mGroupStack.RemoveObjectAt(count - 1);
  }
}

void CSSParserImpl::AppendRule(nsICSSRule* aRule)
{
  PRInt32 count = mGroupStack.Count();
  if (0 < count) {
    mGroupStack[count - 1]->AppendStyleRule(aRule);
  }
  else {
    mSheet->AppendStyleRule(aRule);
  }
}

PRBool CSSParserImpl::ParseRuleSet(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData)
{
  // First get the list of selectors for the rule
  nsCSSSelectorList* slist = nsnull;
  PRUint32 linenum = mScanner.GetLineNumber();
  if (! ParseSelectorList(aErrorCode, slist)) {
    REPORT_UNEXPECTED(PEBadSelectorRSIgnored);
    OUTPUT_ERROR();
    SkipRuleSet(aErrorCode);
    return PR_FALSE;
  }
  NS_ASSERTION(nsnull != slist, "null selector list");
  CLEAR_ERROR();

  // Next parse the declaration block (supporting CSS nesting via & and nested rules)
  nsVoidArray parentSels;
  nsCOMArray<nsICSSRule> nestedRules;
  if (aAppendFunc && mNestingDepth < 16) {
    nsCSSSelectorList* p = slist;
    PRBool allCompound = PR_TRUE;
    PRInt32 selCount = 0;
    while (p) {
      if (p->mSelectors) {
        ++selCount;
        if (p->mSelectors->mNext ||
            (p->mSelectors->mTag &&
             nsCSSPseudoElements::IsPseudoElement(p->mSelectors->mTag))) {
          allCompound = PR_FALSE;
        }
      }
      p = p->mNext;
    }
    if (selCount > 1 && allCompound) {
      // Per CSS Nesting 2.1, & takes the specificity of :is(parent list).
      nsAutoString isSel;
      isSel.AssignLiteral(":is(");
      PRBool first = PR_TRUE;
      p = slist;
      while (p) {
        if (p->mSelectors) {
          nsAutoString selStr;
          p->mSelectors->ToString(selStr, mSheet, PR_FALSE);
          if (!selStr.IsEmpty()) {
            if (!first) {
              isSel.AppendLiteral(", ");
            }
            isSel.Append(selStr);
            first = PR_FALSE;
          }
        }
        p = p->mNext;
      }
      if (!first) {
        isSel.Append(PRUnichar(')'));
        nsString* copy = new nsString(isSel);
        if (copy) {
          parentSels.AppendElement(copy);
        }
      }
    } else {
      p = slist;
      while (p) {
        if (p->mSelectors) {
          nsAutoString selStr;
          p->mSelectors->ToString(selStr, mSheet, PR_FALSE);
          if (!selStr.IsEmpty()) {
            nsString* copy = new nsString(selStr);
            if (copy) {
              parentSels.AppendElement(copy);
            }
          }
        }
        p = p->mNext;
      }
    }
  }
  nsCSSDeclaration* declaration =
    ParseDeclarationBlock(aErrorCode, PR_TRUE,
                          (parentSels.Count() > 0) ? &parentSels : nsnull,
                          (parentSels.Count() > 0) ? &nestedRules : nsnull);
  RZFreeStringArray(parentSels);
  if (nsnull == declaration) {
    // XXX skip something here
    delete slist;
    return PR_FALSE;
  }

#if 0
  slist->Dump();
  fputs("{\n", stdout);
  declaration->List();
  fputs("}\n", stdout);
#endif

  // Translate the selector list and declaration block into style data

  nsCOMPtr<nsICSSStyleRule> rule;
  NS_NewCSSStyleRule(getter_AddRefs(rule), slist, declaration);
  if (!rule) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    delete slist;
    return PR_FALSE;
  }
  rule->SetLineNumber(linenum);
  (*aAppendFunc)(rule, aData);

  if (aAppendFunc) {
    PRInt32 nrCount = nestedRules.Count();
    PRInt32 ni;
    for (ni = 0; ni < nrCount; ++ni) {
      (*aAppendFunc)(nestedRules[ni], aData);
    }
  }

  return PR_TRUE;
}

PRBool CSSParserImpl::ParseSelectorList(nsresult& aErrorCode,
                                        nsCSSSelectorList*& aListHead)
{
  nsCSSSelectorList* list = nsnull;
  if (! ParseSelectorGroup(aErrorCode, list)) {
    // must have at least one selector group
    aListHead = nsnull;
    return PR_FALSE;
  }
  NS_ASSERTION(nsnull != list, "no selector list");
  aListHead = list;

  // After that there must either be a "," or a "{"
  nsCSSToken* tk = &mToken;
  for (;;) {
    if (! GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PESelectorListExtraEOF);
      break;
    }

    if (eCSSToken_Symbol == tk->mType) {
      if (',' == tk->mSymbol) {
        nsCSSSelectorList* newList = nsnull;
        // Another selector group must follow
        if (! ParseSelectorGroup(aErrorCode, newList)) {
          break;
        }
        // add new list to the end of the selector list
        list->mNext = newList;
        list = newList;
        continue;
      } else if ('{' == tk->mSymbol) {
        UngetToken();
        return PR_TRUE;
      }
    }
    REPORT_UNEXPECTED_TOKEN(PESelectorListExtra);
    UngetToken();
    break;
  }

  delete aListHead;
  aListHead = nsnull;
  return PR_FALSE;
}

static void FreeSelectorItemStrings(nsVoidArray& aItems)
{
  PRInt32 i;
  PRInt32 count = aItems.Count();
  for (i = 0; i < count; ++i) {
    delete NS_STATIC_CAST(nsString*, aItems.ElementAt(i));
  }
  aItems.Clear();
}

static PRBool IsSinglePseudoClass(const nsCSSSelector& aSelector)
{
  return PRBool((aSelector.mNameSpace == kNameSpaceID_Unknown) && 
                (aSelector.mTag == nsnull) && 
                (aSelector.mIDList == nsnull) &&
                (aSelector.mClassList == nsnull) &&
                (aSelector.mAttrList == nsnull) &&
                (aSelector.mNegations == nsnull) &&
                (aSelector.mNotList == nsnull) &&
                (aSelector.mHasList == nsnull) &&
                (aSelector.mPseudoClassList != nsnull) &&
                (aSelector.mPseudoClassList->mNext == nsnull));
}

#ifdef MOZ_XUL
static PRBool IsTreePseudoElement(nsIAtom* aPseudo)
{
  const char* str;
  aPseudo->GetUTF8String(&str);
  static const char moz_tree[] = ":-moz-tree-";
  return nsCRT::strncmp(str, moz_tree, PRInt32(sizeof(moz_tree)-1)) == 0;
}
#endif

PRBool CSSParserImpl::ParseSelectorGroup(nsresult& aErrorCode,
                                         nsCSSSelectorList*& aList)
{
  nsCSSSelectorList* list = nsnull;
  PRUnichar     combinator = PRUnichar(0);
  PRInt32       weight = 0;
  PRBool        havePseudoElement = PR_FALSE;
  PRBool        done = PR_FALSE;
  while (!done) {
    nsCSSSelector selector;
    nsSelectorParsingStatus parsingStatus = ParseSelector(aErrorCode, selector);
    if (parsingStatus == eSelectorParsingStatus_Empty) {
      if (!list) {
        REPORT_UNEXPECTED(PESelectorGroupNoSelector);
      }
      break;
    }
    if (parsingStatus == eSelectorParsingStatus_Error) {
      if (list) {
        delete list;
        list = nsnull;
      }
      break;
    }
    if (nsnull == list) {
      list = new nsCSSSelectorList();
      if (nsnull == list) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
    }
    list->AddSelector(selector);
    nsCSSSelector* listSel = list->mSelectors;

    // pull out pseudo elements here
    nsAtomStringList* prevList = nsnull;
    nsAtomStringList* pseudoClassList = listSel->mPseudoClassList;
    while (nsnull != pseudoClassList) {
      if (! nsCSSPseudoClasses::IsPseudoClass(pseudoClassList->mAtom) &&
          nsCSSPseudoElements::slotted != pseudoClassList->mAtom) {
        havePseudoElement = PR_TRUE;
        if (IsSinglePseudoClass(*listSel)) {  // convert to pseudo element selector
          nsIAtom* pseudoElement = pseudoClassList->mAtom;  // steal ref count
          pseudoClassList->mAtom = nsnull;
          listSel->Reset();
          if (listSel->mNext) {// more to the selector
            listSel->mOperator = PRUnichar('>');
            nsCSSSelector empty;
            list->AddSelector(empty); // leave a blank (universal) selector in the middle
            listSel = list->mSelectors; // use the new one for the pseudo
          }
          listSel->mTag = pseudoElement;
        }
        else {  // append new pseudo element selector
          selector.Reset();
          selector.mTag = pseudoClassList->mAtom; // steal ref count
#ifdef MOZ_XUL
          if (IsTreePseudoElement(selector.mTag)) {
            // Take the remaining "pseudoclasses" that we parsed
            // inside the tree pseudoelement's ()-list, and
            // make our new selector have these pseudoclasses
            // in its pseudoclass list.
            selector.mPseudoClassList = pseudoClassList->mNext;
            pseudoClassList->mNext = nsnull;
          }
#endif
          list->AddSelector(selector);
          pseudoClassList->mAtom = nsnull;
          listSel->mOperator = PRUnichar('>');
          if (nsnull == prevList) { // delete list entry
            listSel->mPseudoClassList = pseudoClassList->mNext;
          }
          else {
            prevList->mNext = pseudoClassList->mNext;
          }
          pseudoClassList->mNext = nsnull;
          delete pseudoClassList;
          weight += listSel->CalcWeight(); // capture weight from remainder
        }
        break;  // only one pseudo element per selector
      }
      prevList = pseudoClassList;
      pseudoClassList = pseudoClassList->mNext;
    }

    combinator = PRUnichar(0);
    if (!GetToken(aErrorCode, PR_FALSE)) {
      break;
    }

    // Assume we are done unless we find a combinator here.
    done = PR_TRUE;
    if (eCSSToken_WhiteSpace == mToken.mType) {
      if (!GetToken(aErrorCode, PR_TRUE)) {
        break;
      }
      done = PR_FALSE;
    }

    if (eCSSToken_Symbol == mToken.mType && 
        ('+' == mToken.mSymbol ||
         '>' == mToken.mSymbol ||
         '~' == mToken.mSymbol)) {
      done = PR_FALSE;
      combinator = mToken.mSymbol;
      list->mSelectors->SetOperator(combinator);
    }
    else {
      UngetToken(); // give it back to selector
    }

    if (havePseudoElement) {
      break;
    }
    else {
      weight += selector.CalcWeight();
    }
  }

  if (PRUnichar(0) != combinator) { // no dangling combinators
    if (list) {
      delete list;
      list = nsnull;
    }
    // This should report the problematic combinator
    REPORT_UNEXPECTED(PESelectorGroupExtraCombinator);
  }
  aList = list;
  if (nsnull != list) {
    PRInt32 clampedWeight = weight;
    if ((clampedWeight & 0xFF0000) > 0x0F0000) {
      clampedWeight = 0x0F0000 | (clampedWeight & 0xFFFF);
    }
    clampedWeight &= 0xFFFFF;
    if (mCurrentLayerIndex >= 0 && mCurrentLayerIndex < 0x3FF) {
      list->mWeight = (mCurrentLayerIndex << 20) | clampedWeight;
    } else {
      list->mWeight = (0x3FF << 20) | clampedWeight;
    }
  }
  return PRBool(nsnull != aList);
}

#define SEL_MASK_NSPACE   0x01
#define SEL_MASK_ELEM     0x02
#define SEL_MASK_ID       0x04
#define SEL_MASK_CLASS    0x08
#define SEL_MASK_ATTRIB   0x10
#define SEL_MASK_PCLASS   0x20
#define SEL_MASK_PELEM    0x40

//
// Parses an ID selector #name
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseIDSelector(PRInt32&       aDataMask,
                               nsCSSSelector& aSelector,
                               nsresult&      aErrorCode)
{
  NS_ASSERTION(!mToken.mIdent.IsEmpty(),
               "Empty mIdent in eCSSToken_ID token?");
  aDataMask |= SEL_MASK_ID;
  aSelector.AddID(mToken.mIdent);
  return eSelectorParsingStatus_Continue;
}

//
// Parses a class selector .name
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseClassSelector(PRInt32&       aDataMask,
                                  nsCSSSelector& aSelector,
                                  nsresult&      aErrorCode)
{
  if (! GetToken(aErrorCode, PR_FALSE)) { // get ident
    REPORT_UNEXPECTED_EOF(PEClassSelEOF);
    return eSelectorParsingStatus_Error;
  }
  if (eCSSToken_Ident != mToken.mType) {  // malformed selector
    REPORT_UNEXPECTED_TOKEN(PEClassSelNotIdent);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }
  aDataMask |= SEL_MASK_CLASS;

  aSelector.AddClass(mToken.mIdent);

  return eSelectorParsingStatus_Continue;
}

//
// Parse a type element selector or a universal selector
// namespace|type or namespace|* or *|* or *
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseTypeOrUniversalSelector(PRInt32&       aDataMask,
                                            nsCSSSelector& aSelector,
                                            nsresult&      aErrorCode,
                                            PRBool         aIsNegated)
{
  nsAutoString buffer;
  if (mToken.IsSymbol('*')) {  // universal element selector, or universal namespace
    if (ExpectSymbol(aErrorCode, '|', PR_FALSE)) {  // was namespace
      aDataMask |= SEL_MASK_NSPACE;
      aSelector.SetNameSpace(kNameSpaceID_Unknown); // namespace wildcard

      if (! GetToken(aErrorCode, PR_FALSE)) {
        REPORT_UNEXPECTED_EOF(PETypeSelEOF);
        return eSelectorParsingStatus_Error;
      }
      if (eCSSToken_Ident == mToken.mType) {  // element name
        aDataMask |= SEL_MASK_ELEM;
        if (mCaseSensitive) {
          aSelector.SetTag(mToken.mIdent);
        }
        else {
          ToLowerCase(mToken.mIdent, buffer);
          aSelector.SetTag(buffer);
        }
      }
      else if (mToken.IsSymbol('*')) {  // universal selector
        aDataMask |= SEL_MASK_ELEM;
        // don't set tag
      }
      else {
        REPORT_UNEXPECTED_TOKEN(PETypeSelNotType);
        UngetToken();
        return eSelectorParsingStatus_Error;
      }
    }
    else {  // was universal element selector
      aSelector.SetNameSpace(kNameSpaceID_Unknown); // wildcard
      if (mNameSpaceMap) { // look for default namespace
        PRInt32 defaultID = mNameSpaceMap->FindNameSpaceID(nsnull);
        if (defaultID != kNameSpaceID_None) {
          aSelector.SetNameSpace(defaultID);
        }
      }
      aDataMask |= SEL_MASK_ELEM;
      // don't set any tag in the selector
    }
    if (! GetToken(aErrorCode, PR_FALSE)) {   // premature eof is ok (here!)
      return eSelectorParsingStatus_Done;
    }
  }
  else if (eCSSToken_Ident == mToken.mType) {    // element name or namespace name
    buffer = mToken.mIdent; // hang on to ident

    if (ExpectSymbol(aErrorCode, '|', PR_FALSE)) {  // was namespace
      aDataMask |= SEL_MASK_NSPACE;
      PRInt32 nameSpaceID = kNameSpaceID_Unknown;
      if (mNameSpaceMap) {
        ToLowerCase(buffer); // always case insensitive, since stays within CSS
        nsCOMPtr<nsIAtom> prefix = do_GetAtom(buffer);
        nameSpaceID = mNameSpaceMap->FindNameSpaceID(prefix);
      } // else, no declared namespaces
      if (kNameSpaceID_Unknown == nameSpaceID) {  // unknown prefix, dump it
        const PRUnichar *params[] = {
          buffer.get()
        };
        REPORT_UNEXPECTED_P(PEUnknownNamespacePrefix, params);
        return eSelectorParsingStatus_Error;
      }
      aSelector.SetNameSpace(nameSpaceID);

      if (! GetToken(aErrorCode, PR_FALSE)) {
        REPORT_UNEXPECTED_EOF(PETypeSelEOF);
        return eSelectorParsingStatus_Error;
      }
      if (eCSSToken_Ident == mToken.mType) {  // element name
        aDataMask |= SEL_MASK_ELEM;
        if (mCaseSensitive) {
          aSelector.SetTag(mToken.mIdent);
        }
        else {
          ToLowerCase(mToken.mIdent, buffer);
          aSelector.SetTag(buffer);
        }
      }
      else if (mToken.IsSymbol('*')) {  // universal selector
        aDataMask |= SEL_MASK_ELEM;
        // don't set tag
      }
      else {
        REPORT_UNEXPECTED_TOKEN(PETypeSelNotType);
        UngetToken();
        return eSelectorParsingStatus_Error;
      }
    }
    else {  // was element name
      aSelector.SetNameSpace(kNameSpaceID_Unknown); // wildcard
      if (mNameSpaceMap) { // look for default namespace
        PRInt32 defaultID = mNameSpaceMap->FindNameSpaceID(nsnull);
        if (defaultID != kNameSpaceID_None) {
          aSelector.SetNameSpace(defaultID);
        }
      }
      if (mCaseSensitive) {
        aSelector.SetTag(buffer);
      }
      else {
        ToLowerCase(buffer);
        aSelector.SetTag(buffer);
      }
      aDataMask |= SEL_MASK_ELEM;
    }
    if (! GetToken(aErrorCode, PR_FALSE)) {   // premature eof is ok (here!)
      return eSelectorParsingStatus_Done;
    }
  }
  else if (mToken.IsSymbol('|')) {  // No namespace
    aDataMask |= SEL_MASK_NSPACE;
    aSelector.SetNameSpace(kNameSpaceID_None);  // explicit NO namespace

    // get mandatory tag
    if (! GetToken(aErrorCode, PR_FALSE)) {
      REPORT_UNEXPECTED_EOF(PETypeSelEOF);
      return eSelectorParsingStatus_Error;
    }
    if (eCSSToken_Ident == mToken.mType) {  // element name
      aDataMask |= SEL_MASK_ELEM;
      if (mCaseSensitive) {
        aSelector.SetTag(mToken.mIdent);
      }
      else {
        ToLowerCase(mToken.mIdent, buffer);
        aSelector.SetTag(buffer);
      }
    }
    else if (mToken.IsSymbol('*')) {  // universal selector
      aDataMask |= SEL_MASK_ELEM;
      // don't set tag
    }
    else {
      REPORT_UNEXPECTED_TOKEN(PETypeSelNotType);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }
    if (! GetToken(aErrorCode, PR_FALSE)) {   // premature eof is ok (here!)
      return eSelectorParsingStatus_Done;
    }
  }
  else {
    // no tag or namespace: implied universal selector
    // set namespace to unknown since it is not specified
    aSelector.SetNameSpace(kNameSpaceID_Unknown); // wildcard
    if (mNameSpaceMap) { // look for default namespace
      PRInt32 defaultID = mNameSpaceMap->FindNameSpaceID(nsnull);
      if (defaultID != kNameSpaceID_None) {
        aSelector.SetNameSpace(defaultID);
      }
    }
  }

  if (aIsNegated) {
    // restore last token read in case of a negated type selector
    UngetToken();
  }
  return eSelectorParsingStatus_Continue;
}

//
// Parse attribute selectors [attr], [attr=value], [attr|=value],
// [attr~=value], [attr^=value], [attr$=value] and [attr*=value]
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseAttributeSelector(PRInt32&       aDataMask,
                                      nsCSSSelector& aSelector,
                                      nsresult&      aErrorCode)
{
  if (! GetToken(aErrorCode, PR_TRUE)) { // premature EOF
    REPORT_UNEXPECTED_EOF(PEAttributeNameEOF);
    return eSelectorParsingStatus_Error;
  }

  PRInt32 nameSpaceID = kNameSpaceID_None;
  nsAutoString  attr;
  if (mToken.IsSymbol('*')) { // wildcard namespace
    nameSpaceID = kNameSpaceID_Unknown;
    if (ExpectSymbol(aErrorCode, '|', PR_FALSE)) {
      if (! GetToken(aErrorCode, PR_FALSE)) { // premature EOF
        REPORT_UNEXPECTED_EOF(PEAttributeNameEOF);
        return eSelectorParsingStatus_Error;
      }
      if (eCSSToken_Ident == mToken.mType) { // attr name
        attr = mToken.mIdent;
      }
      else {
        REPORT_UNEXPECTED_TOKEN(PEAttributeNameExpected);
        UngetToken();
        return eSelectorParsingStatus_Error;
       }
    }
    else {
      REPORT_UNEXPECTED_TOKEN(PEAttSelNoBar);
      return eSelectorParsingStatus_Error;
    }
  }
  else if (mToken.IsSymbol('|')) { // NO namespace
    if (! GetToken(aErrorCode, PR_FALSE)) { // premature EOF
      REPORT_UNEXPECTED_EOF(PEAttributeNameEOF);
      return eSelectorParsingStatus_Error;
    }
    if (eCSSToken_Ident == mToken.mType) { // attr name
      attr = mToken.mIdent;
    }
    else {
      REPORT_UNEXPECTED_TOKEN(PEAttributeNameExpected);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }
  }
  else if (eCSSToken_Ident == mToken.mType) { // attr name or namespace
    attr = mToken.mIdent; // hang on to it
    if (ExpectSymbol(aErrorCode, '|', PR_FALSE)) {  // was a namespace
      nameSpaceID = kNameSpaceID_Unknown;
      if (mNameSpaceMap) {
        ToLowerCase(attr); // always case insensitive, since stays within CSS
        nsCOMPtr<nsIAtom> prefix = do_GetAtom(attr);
        nameSpaceID = mNameSpaceMap->FindNameSpaceID(prefix);
      } // else, no declared namespaces
      if (kNameSpaceID_Unknown == nameSpaceID) {  // unknown prefix, dump it
        const PRUnichar *params[] = {
          attr.get()
        };
        REPORT_UNEXPECTED_P(PEUnknownNamespacePrefix, params);
        return eSelectorParsingStatus_Error;
      }
      if (! GetToken(aErrorCode, PR_FALSE)) { // premature EOF
        REPORT_UNEXPECTED_EOF(PEAttributeNameEOF);
        return eSelectorParsingStatus_Error;
      }
      if (eCSSToken_Ident == mToken.mType) { // attr name
        attr = mToken.mIdent;
      }
      else {
        REPORT_UNEXPECTED_TOKEN(PEAttributeNameExpected);
        UngetToken();
        return eSelectorParsingStatus_Error;
      }
    }
  }
  else {  // malformed
    REPORT_UNEXPECTED_TOKEN(PEAttributeNameOrNamespaceExpected);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }

  if (! mCaseSensitive) {
    ToLowerCase(attr);
  }
  if (! GetToken(aErrorCode, PR_TRUE)) { // premature EOF
    REPORT_UNEXPECTED_EOF(PEAttSelInnerEOF);
    return eSelectorParsingStatus_Error;
  }
  if ((eCSSToken_Symbol == mToken.mType) ||
      (eCSSToken_Includes == mToken.mType) ||
      (eCSSToken_Dashmatch == mToken.mType) ||
      (eCSSToken_Beginsmatch == mToken.mType) ||
      (eCSSToken_Endsmatch == mToken.mType) ||
      (eCSSToken_Containsmatch == mToken.mType)) {
    PRUint8 func;
    if (eCSSToken_Includes == mToken.mType) {
      func = NS_ATTR_FUNC_INCLUDES;
    }
    else if (eCSSToken_Dashmatch == mToken.mType) {
      func = NS_ATTR_FUNC_DASHMATCH;
    }
    else if (eCSSToken_Beginsmatch == mToken.mType) {
      func = NS_ATTR_FUNC_BEGINSMATCH;
    }
    else if (eCSSToken_Endsmatch == mToken.mType) {
      func = NS_ATTR_FUNC_ENDSMATCH;
    }
    else if (eCSSToken_Containsmatch == mToken.mType) {
      func = NS_ATTR_FUNC_CONTAINSMATCH;
    }
    else if (']' == mToken.mSymbol) {
      aDataMask |= SEL_MASK_ATTRIB;
      aSelector.AddAttribute(nameSpaceID, attr);
      func = NS_ATTR_FUNC_SET;
    }
    else if ('=' == mToken.mSymbol) {
      func = NS_ATTR_FUNC_EQUALS;
    }
    else {
      REPORT_UNEXPECTED_TOKEN(PEAttSelUnexpected);
      UngetToken(); // bad function
      return eSelectorParsingStatus_Error;
    }
    if (NS_ATTR_FUNC_SET != func) { // get value
      if (! GetToken(aErrorCode, PR_TRUE)) { // premature EOF
        REPORT_UNEXPECTED_EOF(PEAttSelValueEOF);
        return eSelectorParsingStatus_Error;
      }
      if ((eCSSToken_Ident == mToken.mType) || (eCSSToken_String == mToken.mType)) {
        nsAutoString  value(mToken.mIdent);
        if (! GetToken(aErrorCode, PR_TRUE)) { // premature EOF
          REPORT_UNEXPECTED_EOF(PEAttSelCloseEOF);
          return eSelectorParsingStatus_Error;
        }
        if (mToken.IsSymbol(']')) {
          PRBool isCaseSensitive = mCaseSensitive;
          if (nameSpaceID == kNameSpaceID_None ||
              nameSpaceID == kNameSpaceID_XHTML) {
            static const char* caseSensitiveHTMLAttribute[] = {
              // list based on http://www.w3.org/TR/REC-html40/index/attributes.html
              "abbr",          "alt",        "label",
              "prompt",        "standby",    "summary",
              "title",         "class",      "archive",
              "cite",          "datetime",   "href",
              "name",          nsnull
            };
            short i = 0;
            const char* htmlAttr;
            while ((htmlAttr = caseSensitiveHTMLAttribute[i++])) {
              if (attr.EqualsIgnoreCase(htmlAttr)) {
                isCaseSensitive = PR_TRUE;
                break;
              }
            }
          }
          aDataMask |= SEL_MASK_ATTRIB;
          aSelector.AddAttribute(nameSpaceID, attr, func, value, isCaseSensitive);
        }
        else {
          REPORT_UNEXPECTED_TOKEN(PEAttSelNoClose);
          UngetToken();
          return eSelectorParsingStatus_Error;
        }
      }
      else {
        REPORT_UNEXPECTED_TOKEN(PEAttSelBadValue);
        UngetToken();
        return eSelectorParsingStatus_Error;
      }
    }
  }
  else {
    REPORT_UNEXPECTED_TOKEN(PEAttSelUnexpected);
    UngetToken(); // bad dog, no biscut!
    return eSelectorParsingStatus_Error;
   }
   return eSelectorParsingStatus_Continue;
}

//
// Parse an "An+B" micro-syntax argument (e.g. "2n+1", "-n+3", "odd", "5")
// into its A and B coefficients.  Used by :nth-child() and friends.
//
static PRBool RZParseAnB(const nsAString& aArg, PRInt32& aA, PRInt32& aB)
{
  nsAutoString arg(aArg);
  ToLowerCase(arg);
  arg.StripWhitespace();
  if (arg.Equals(NS_LITERAL_STRING("odd"))) {
    aA = 2; aB = 1;
    return PR_TRUE;
  }
  if (arg.Equals(NS_LITERAL_STRING("even"))) {
    aA = 2; aB = 0;
    return PR_TRUE;
  }
  PRInt32 nPos = arg.FindChar(PRUnichar('n'));
  nsCAutoString aPart, bPart;
  PRInt32 err;
  if (kNotFound == nPos) {
    // plain integer: "5" means 0n+5
    aPart = NS_ConvertUTF16toUTF8(arg);
    aB = aPart.ToInteger(&err);
    if (NS_OK != err) return PR_FALSE;
    aA = 0;
    return PR_TRUE;
  }
  aPart = NS_ConvertUTF16toUTF8(Substring(arg, 0, nPos));
  bPart = NS_ConvertUTF16toUTF8(Substring(arg, nPos + 1));
  if (aPart.IsEmpty() || aPart.EqualsLiteral("+")) {
    aA = 1;
  }
  else if (aPart.EqualsLiteral("-")) {
    aA = -1;
  }
  else {
    aA = aPart.ToInteger(&err);
    if (NS_OK != err) return PR_FALSE;
  }
  if (bPart.IsEmpty()) {
    aB = 0;
  }
  else {
    // B must be a signed integer: "+3" or "-2"
    if (bPart.Length() < 2) return PR_FALSE;
    char sign = bPart.CharAt(0);
    if ('+' != sign && '-' != sign) return PR_FALSE;
    nsCAutoString digits(Substring(bPart, 1));
    aB = digits.ToInteger(&err);
    if (NS_OK != err) return PR_FALSE;
    if ('-' == sign) aB = -aB;
  }
  return PR_TRUE;
}

//
// Parse pseudo-classes and pseudo-elements
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParsePseudoSelector(PRInt32&       aDataMask,
                                   nsCSSSelector& aSelector,
                                   nsresult&      aErrorCode,
                                   PRBool         aIsNegated)
{
  if (! GetToken(aErrorCode, PR_FALSE)) { // premature eof
    REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
    return eSelectorParsingStatus_Error;
  }

  // First, find out whether we are parsing a CSS3 pseudo-element
  PRBool parsingPseudoElement = PR_FALSE;
  if (mToken.IsSymbol(':')) {
    parsingPseudoElement = PR_TRUE;
    if (! GetToken(aErrorCode, PR_FALSE)) { // premature eof
      REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
      return eSelectorParsingStatus_Error;
    }
  }

  // Do some sanity-checking on the token
  if (eCSSToken_Ident != mToken.mType && eCSSToken_Function != mToken.mType) {
    // malformed selector
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }

  // OK, now we know we have an mIdent.  Atomize it.  All the atoms, for
  // pseudo-classes as well as pseudo-elements, start with a single ':'.
  nsAutoString buffer;
  buffer.Append(PRUnichar(':'));
  buffer.Append(mToken.mIdent);
  ToLowerCase(buffer);
  nsCOMPtr<nsIAtom> pseudo = do_GetAtom(buffer);

  // stash away some info about this pseudo so we only have to get it once.
  PRBool isTreePseudo = PR_FALSE;
#ifdef MOZ_XUL
  isTreePseudo = IsTreePseudoElement(pseudo);
  // If a tree pseudo-element is using the function syntax, it will
  // get isTree set here and will pass the check below that only
  // allows functions if they are in our list of things allowed to be
  // functions.  If it is _not_ using the function syntax, isTree will
  // be false, and it will still pass that check.  So the tree
  // pseudo-elements are allowed to be either functions or not, as
  // desired.
  PRBool isTree = (eCSSToken_Function == mToken.mType) &&
                  IsTreePseudoElement(pseudo);
#endif
  PRBool isPseudoElement = nsCSSPseudoElements::IsPseudoElement(pseudo);
  // anonymous boxes are only allowed if they're the tree boxes or we have
  // enabled unsafe rules
  PRBool isAnonBox = nsCSSAnonBoxes::IsAnonBox(pseudo) &&
    (mUnsafeRulesEnabled || isTreePseudo);

  // If it's a function token, it better be on our "ok" list, and if the name
  // is that of a function pseudo it better be a function token.
  // :host is valid both as bare :host and as functional :host(...).
  if (nsCSSPseudoClasses::host != pseudo &&
      (eCSSToken_Function == mToken.mType) !=
      (
#ifdef MOZ_XUL
       isTree ||
#endif
       nsCSSPseudoClasses::notPseudo == pseudo ||
       nsCSSPseudoClasses::lang == pseudo ||
       nsCSSPseudoClasses::nthChild == pseudo ||
       nsCSSPseudoClasses::nthLastChild == pseudo ||
       nsCSSPseudoClasses::nthOfType == pseudo ||
       nsCSSPseudoClasses::nthLastOfType == pseudo ||
       nsCSSPseudoClasses::is == pseudo ||
       nsCSSPseudoClasses::where == pseudo ||
       nsCSSPseudoClasses::has == pseudo ||
       nsCSSPseudoClasses::hostContext == pseudo ||
       nsCSSPseudoElements::slotted == pseudo)) { // There are no other function pseudos
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelNonFunc);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }
  
  // If it starts with "::", it better be a pseudo-element
  if (parsingPseudoElement &&
      !isPseudoElement &&
      !isAnonBox) {
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelNotPE);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }

  if (nsCSSPseudoClasses::notPseudo == pseudo) {
    if (aIsNegated) { // :not() can't be itself negated
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelDoubleNot);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }
    // CSS 3 Negation pseudo-class takes one simple selector as argument
    aDataMask |= SEL_MASK_PCLASS;
    nsSelectorParsingStatus parsingStatus =
      ParseNotSelectorList(aDataMask, aSelector, aErrorCode);
    if (eSelectorParsingStatus_Continue != parsingStatus) {
      return parsingStatus;
    }
  }    
  else if ((!parsingPseudoElement &&
            nsCSSPseudoClasses::IsPseudoClass(pseudo)) ||
           (parsingPseudoElement &&
            nsCSSPseudoElements::slotted == pseudo)) {
    if (RZIsModernPseudoClass(pseudo) && !RZIsModernPseudosEnabled()) {
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelUnknown);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }
    aDataMask |= SEL_MASK_PCLASS;
    if (nsCSSPseudoClasses::lang == pseudo) {
      nsSelectorParsingStatus parsingStatus = ParseLangSelector(aSelector, aErrorCode);
      if (eSelectorParsingStatus_Continue != parsingStatus) {
        return parsingStatus;
      }
    }
    else if (nsCSSPseudoClasses::nthChild == pseudo ||
             nsCSSPseudoClasses::nthLastChild == pseudo ||
             nsCSSPseudoClasses::nthOfType == pseudo ||
             nsCSSPseudoClasses::nthLastOfType == pseudo) {
      // :nth-*() takes an An+B argument; store it canonically as "A,B"
      if (! ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
        REPORT_UNEXPECTED_TOKEN(PEPseudoSelNonFunc);
        return eSelectorParsingStatus_Error;
      }
      nsAutoString arg;
      for (;;) {
        if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
          REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
          return eSelectorParsingStatus_Error;
        }
        if (mToken.IsSymbol(')')) {
          break;
        }
        if (eCSSToken_Ident == mToken.mType) {
          arg.Append(mToken.mIdent);
        }
        else if (eCSSToken_Number == mToken.mType) {
          if (mToken.mIntegerValid) {
            if (!arg.IsEmpty() &&
                (arg.Last() == PRUnichar('n') || arg.Last() == PRUnichar('N')) &&
                mToken.mInteger >= 0) {
              arg.Append(PRUnichar('+'));
            }
            arg.AppendInt(mToken.mInteger);
          }
          else {
            REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
            return eSelectorParsingStatus_Error;
          }
        }
        else if (eCSSToken_Dimension == mToken.mType) {
          if (mToken.mIntegerValid) {
            arg.AppendInt(mToken.mInteger);
          }
          else if ((float)(PRInt32)mToken.mNumber == mToken.mNumber) {
            arg.AppendInt((PRInt32)mToken.mNumber);
          }
          else {
            REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
            return eSelectorParsingStatus_Error;
          }
          arg.Append(mToken.mIdent);
        }
        else if (mToken.IsSymbol('+') || mToken.IsSymbol('-')) {
          arg.Append(mToken.mSymbol);
        }
        else {
          REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
          UngetToken();
          return eSelectorParsingStatus_Error;
        }
      }
      PRInt32 anA = 0, anB = 0;
      if (! RZParseAnB(arg, anA, anB)) {
        REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
        return eSelectorParsingStatus_Error;
      }
      char buf[40];
      PR_snprintf(buf, sizeof(buf), "%ld,%ld", (long)anA, (long)anB);
      aSelector.AddPseudoClass(pseudo, NS_ConvertASCIItoUTF16(buf).get());
    }
    else if (nsCSSPseudoClasses::is == pseudo ||
             nsCSSPseudoClasses::where == pseudo) {
      // Selectors Level 4: :is() and :where() use a forgiving selector list.
      // Invalid items are ignored rather than dropping the entire rule.
      if (! ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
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
        if (! GetToken(aErrorCode, PR_FALSE)) {
          REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
          delete curItem;
          FreeSelectorItemStrings(items);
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
              FreeSelectorItemStrings(items);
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
          sub->mParsingHas = mParsingHas;
#ifdef MOZ_SVG
          sub->mSVGMode = mSVGMode;
#endif
          nsAutoString buf(*itemStr);
          buf.Append(PRUnichar('{'));
          nsresult subErr = NS_OK;
          if (NS_SUCCEEDED(sub->InitScanner(buf, mSheetURL, 0, mBaseURL))) {
            nsCSSSelector* newSel = new nsCSSSelector();
            if (newSel) {
              nsSelectorParsingStatus st = sub->ParseSelector(subErr, *newSel);
              PRBool valid = (eSelectorParsingStatus_Done == st) &&
                             sub->mToken.IsSymbol('{');
              if (valid) {
                nsAtomStringList* plist = newSel->mPseudoClassList;
                while (plist) {
                  if (!nsCSSPseudoClasses::IsPseudoClass(plist->mAtom)) {
                    valid = PR_FALSE;
                    break;
                  }
                  plist = plist->mNext;
                }
              }
              if (valid) {
                if (!aSelector.mNegations) {
                  aSelector.mNegations = newSel;
                } else {
                  nsCSSSelector* tail = aSelector.mNegations;
                  while (nsnull != tail->mNext) {
                    tail = tail->mNext;
                  }
                  tail->mNext = newSel;
                }
              } else {
                delete newSel;
              }
            }
            sub->ReleaseScanner();
          }
          rawSub->Release();
        }
      }
      FreeSelectorItemStrings(items);
      aSelector.AddPseudoClass(pseudo);
    }
    else if ((nsCSSPseudoClasses::host == pseudo &&
              eCSSToken_Function == mToken.mType) ||
             nsCSSPseudoClasses::hostContext == pseudo ||
             nsCSSPseudoElements::slotted == pseudo) {
      // :is() / :where() take a comma-separated list of compound selectors.
      // The list is stored in mNegations (chained through mNext) and matched
      // positively (match if ANY item matches); :where() is identical except
      // for zero specificity, which is handled at rule level.
      if (! ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
        REPORT_UNEXPECTED_TOKEN(PEPseudoSelNonFunc);
        return eSelectorParsingStatus_Error;
      }
      for (;;) {
        if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
          REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
          return eSelectorParsingStatus_Error;
        }
        nsCSSSelector* newSel = new nsCSSSelector();
        if (! newSel) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          return eSelectorParsingStatus_Error;
        }
        if (! aSelector.mNegations) {
          aSelector.mNegations = newSel;
        }
        else {
          nsCSSSelector* tail = aSelector.mNegations;
          while (nsnull != tail->mNext) {
            tail = tail->mNext;
          }
          tail->mNext = newSel;
        }
        // parse a compound selector (sequence of simple selectors)
        PRBool gotAny = PR_FALSE;
        for (;;) {
          nsSelectorParsingStatus parsingStatus = eSelectorParsingStatus_Continue;
          PRBool needNextToken = PR_TRUE;
          if (eCSSToken_ID == mToken.mType) { // #id
            parsingStatus = ParseIDSelector(aDataMask, *newSel, aErrorCode);
            gotAny = PR_TRUE;
          }
          else if (mToken.IsSymbol('.')) { // .class
            parsingStatus = ParseClassSelector(aDataMask, *newSel, aErrorCode);
            gotAny = PR_TRUE;
          }
          else if (mToken.IsSymbol('[')) { // [attribute]
            parsingStatus = ParseAttributeSelector(aDataMask, *newSel, aErrorCode);
            gotAny = PR_TRUE;
          }
          else if (mToken.IsSymbol(':')) { // :pseudo
            parsingStatus = ParsePseudoSelector(aDataMask, *newSel, aErrorCode, aIsNegated);
            gotAny = PR_TRUE;
          }
          else if (eCSSToken_Ident == mToken.mType || mToken.IsSymbol('*')) {
            // type element or universal selector
            parsingStatus = ParseTypeOrUniversalSelector(aDataMask, *newSel, aErrorCode, PR_TRUE);
            gotAny = PR_TRUE;
          }
          else {
            break;
          }
          if (eSelectorParsingStatus_Error == parsingStatus) {
            return parsingStatus;
          }
          if (eSelectorParsingStatus_Done == parsingStatus) {
            break;
          }
          if (needNextToken && ! GetToken(aErrorCode, PR_TRUE)) { // premature eof
            REPORT_UNEXPECTED_EOF(PEPseudoSelEOF);
            return eSelectorParsingStatus_Error;
          }
        }
        if (! gotAny) {
          REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
          return eSelectorParsingStatus_Error;
        }
        if (mToken.IsSymbol(',')) {
          continue;
        }
        if (mToken.IsSymbol(')')) {
          break;
        }
        REPORT_UNEXPECTED_TOKEN(PEPseudoSelBadName);
        return eSelectorParsingStatus_Error;
      }
      aSelector.AddPseudoClass(pseudo);
    }
    else if (nsCSSPseudoClasses::has == pseudo) {
      nsSelectorParsingStatus parsingStatus =
        ParseHasSelectorList(aDataMask, aSelector, aErrorCode);
      if (eSelectorParsingStatus_Continue != parsingStatus) {
        return parsingStatus;
      }
    }
    // XXX are there more pseudo classes which accept arguments ?
    else {
      aSelector.AddPseudoClass(pseudo);
    }
  }
  else if (isPseudoElement || isAnonBox) {
    // Pseudo-element.  Make some more sanity checks.
    
    if (aIsNegated) { // pseudo-elements can't be negated
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelPEInNot);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }
    // CSS2 pseudo-elements and -moz-tree-* pseudo-elements are allowed
    // to have a single ':' on them.  Others (CSS3+ pseudo-elements and
    // various -moz-* pseudo-elements) must have |parsingPseudoElement|
    // set.
    if (!parsingPseudoElement &&
        !nsCSSPseudoElements::IsCSS2PseudoElement(pseudo)
#ifdef MOZ_XUL
        && !isTreePseudo
#endif
        ) {
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelNewStyleOnly);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }

    if (nsCSSPseudoElements::selection == pseudo && !RZIsModernPseudosEnabled()) {
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelNotPE);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }

    if (0 == (aDataMask & SEL_MASK_PELEM)) {
      aDataMask |= SEL_MASK_PELEM;
      aSelector.AddPseudoClass(pseudo); // store it here, it gets pulled later

#ifdef MOZ_XUL
      if (isTree) {
        // We have encountered a pseudoelement of the form
        // -moz-tree-xxxx(a,b,c).  We parse (a,b,c) and add each
        // item in the list to the pseudoclass list.  They will be pulled
        // from the list later along with the pseudo-element.
        if (!ParseTreePseudoElement(aErrorCode, aSelector)) {
          return eSelectorParsingStatus_Error;
        }
      }
#endif

      // ensure selector ends here, must be followed by EOF, space, '{' or ','
      if (GetToken(aErrorCode, PR_FALSE)) { // premature eof is ok (here!)
        if ((eCSSToken_WhiteSpace == mToken.mType) || 
            (mToken.IsSymbol('{') || mToken.IsSymbol(','))) {
          UngetToken();
          return eSelectorParsingStatus_Done;
        }
        REPORT_UNEXPECTED_TOKEN(PEPseudoSelTrailing);
        UngetToken();
        return eSelectorParsingStatus_Error;
      }
    }
    else {  // multiple pseudo elements, not legal
      REPORT_UNEXPECTED_TOKEN(PEPseudoSelMultiplePE);
      UngetToken();
      return eSelectorParsingStatus_Error;
    }
  } else {
    // Not a pseudo-class, not a pseudo-element.... forget it
    REPORT_UNEXPECTED_TOKEN(PEPseudoSelUnknown);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }
  return eSelectorParsingStatus_Continue;
}

//
// Parse the argument of a negation pseudo-class :not()
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseNegatedSimpleSelector(PRInt32&       aDataMask,
                                          nsCSSSelector& aSelector,
                                          nsresult&      aErrorCode)
{
  // Check if we have the first parenthesis
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    REPORT_UNEXPECTED_TOKEN(PENegationBadArg);
    return eSelectorParsingStatus_Error;
  }

  // CSS Selectors Level 4 allows a comma-separated selector list inside
  // :not(); each item is appended to the nested mNegations chain and all of
  // them must fail to match for the negation to succeed.
  PRBool firstItem = PR_TRUE;
  for (;;) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      REPORT_UNEXPECTED_EOF(PENegationEOF);
      return eSelectorParsingStatus_Error;
    }
    if (!aSelector.mNegations) {
      aSelector.mNegations = new nsCSSSelector();
      if (!aSelector.mNegations) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return eSelectorParsingStatus_Error;
      }
    }
    // ID, class and attribute selectors and pseudo-classes are stored in
    // the first mNegations attached to a selector; subsequent items of a
    // comma-separated list each get their own nested mNegations node
    nsCSSSelector* target = aSelector.mNegations;
    if (! firstItem) {
      nsCSSSelector* newSel = new nsCSSSelector();
      if (!newSel) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return eSelectorParsingStatus_Error;
      }
      nsCSSSelector* negations = aSelector.mNegations;
      while (nsnull != negations->mNegations) {
        negations = negations->mNegations;
      }
      negations->mNegations = newSel;
      target = newSel;
    }
    firstItem = PR_FALSE;
    nsSelectorParsingStatus parsingStatus;
    if (eCSSToken_ID == mToken.mType) { // #id
      parsingStatus = ParseIDSelector(aDataMask, *target, aErrorCode);
    }
    else if (mToken.IsSymbol('.')) {    // .class
      parsingStatus = ParseClassSelector(aDataMask, *target, aErrorCode);
    }
    else if (mToken.IsSymbol(':')) {    // :pseudo
      parsingStatus = ParsePseudoSelector(aDataMask, *target, aErrorCode, PR_TRUE);
    }
    else if (mToken.IsSymbol('[')) {    // [attribute
      parsingStatus = ParseAttributeSelector(aDataMask, *target, aErrorCode);
    }
    else {
      // then it should be a type element or universal selector
      parsingStatus = ParseTypeOrUniversalSelector(aDataMask, *target, aErrorCode, PR_TRUE);
    }
    if (eSelectorParsingStatus_Error == parsingStatus) {
      REPORT_UNEXPECTED_TOKEN(PENegationBadInner);
      return parsingStatus;
    }
    // either a comma (another selector in the list) or the close parenthesis
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      REPORT_UNEXPECTED_EOF(PENegationEOF);
      return eSelectorParsingStatus_Error;
    }
    if (mToken.IsSymbol(',')) {
      continue;
    }
    if (mToken.IsSymbol(')')) {
      break;
    }
    REPORT_UNEXPECTED_TOKEN(PENegationNoClose);
    return eSelectorParsingStatus_Error;
  }

  return eSelectorParsingStatus_Continue;
}

//
// Parse the argument of a pseudo-class :lang()
//
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseLangSelector(nsCSSSelector& aSelector, nsresult& aErrorCode)
{
  // Check if we have the first parenthesis
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    REPORT_UNEXPECTED_TOKEN(PELangNoArg);
    return eSelectorParsingStatus_Error;
  }

  if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
    REPORT_UNEXPECTED_EOF(PELangArgEOF);
    return eSelectorParsingStatus_Error;
  }
  // We expect an identifier with a language abbreviation
  if (eCSSToken_Ident != mToken.mType) {
    REPORT_UNEXPECTED_TOKEN(PELangArgNotIdent);
    UngetToken();
    return eSelectorParsingStatus_Error;
  }

  // Add the pseudo with the language parameter
  aSelector.AddPseudoClass(nsCSSPseudoClasses::lang, mToken.mIdent.get());

  // close the parenthesis
  if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    REPORT_UNEXPECTED_TOKEN(PELangNoClose);
    return eSelectorParsingStatus_Error;
  }

  return eSelectorParsingStatus_Continue;
}

/**
 * This is the format for selectors:
 * operator? [[namespace |]? element_name]? [ ID | class | attrib | pseudo ]*
 */
CSSParserImpl::nsSelectorParsingStatus
CSSParserImpl::ParseSelector(nsresult& aErrorCode, nsCSSSelector& aSelector)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PESelectorEOF);
    return eSelectorParsingStatus_Error;
  }

  PRInt32 dataMask = 0;
  nsSelectorParsingStatus parsingStatus =
    ParseTypeOrUniversalSelector(dataMask, aSelector, aErrorCode, PR_FALSE);
  if (parsingStatus != eSelectorParsingStatus_Continue) {
    return parsingStatus;
  }

  for (;;) {
    if (eCSSToken_ID == mToken.mType) { // #id
      parsingStatus = ParseIDSelector(dataMask, aSelector, aErrorCode);
    }
    else if (mToken.IsSymbol('.')) {    // .class
      parsingStatus = ParseClassSelector(dataMask, aSelector, aErrorCode);
    }
    else if (mToken.IsSymbol(':')) {    // :pseudo
      parsingStatus = ParsePseudoSelector(dataMask, aSelector, aErrorCode, PR_FALSE);
    }
    else if (mToken.IsSymbol('[')) {    // [attribute
      parsingStatus = ParseAttributeSelector(dataMask, aSelector, aErrorCode);
    }
    else {  // not a selector token, we're done
      parsingStatus = eSelectorParsingStatus_Done;
      break;
    }

    if (parsingStatus != eSelectorParsingStatus_Continue) {
      return parsingStatus;
    }

    if (! GetToken(aErrorCode, PR_FALSE)) { // premature eof is ok (here!)
      return eSelectorParsingStatus_Done;
    }
  }
  UngetToken();
  return dataMask ? parsingStatus : eSelectorParsingStatus_Empty;
}


nsCSSDeclaration*
CSSParserImpl::ParseDeclarationBlock(nsresult& aErrorCode,
                                     PRBool aCheckForBraces,
                                     const nsVoidArray* aParentSels,
                                     nsCOMArray<nsICSSRule>* aNestedRules)
{
  if (aCheckForBraces) {
    if (!ExpectSymbol(aErrorCode, '{', PR_TRUE)) {
      REPORT_UNEXPECTED_TOKEN(PEBadDeclBlockStart);
      OUTPUT_ERROR();
      return nsnull;
    }
  }
  nsCSSDeclaration* declaration = new nsCSSDeclaration();
  mData.AssertInitialState();
  if (declaration) {
    for (;;) {
      if (aCheckForBraces && aParentSels && aParentSels->Count() > 0 && aNestedRules) {
        if (!GetToken(aErrorCode, PR_TRUE)) {
          break;
        }
        if (eCSSToken_Symbol == mToken.mType && '}' == mToken.mSymbol) {
          break;
        }
        if (eCSSToken_Symbol == mToken.mType && ';' == mToken.mSymbol) {
          continue;
        }
        if (eCSSToken_AtKeyword == mToken.mType) {
          PRUint32 atLine = mScanner.GetLineNumber();
          PRBool isCondGroup =
            mToken.mIdent.LowerCaseEqualsLiteral("media") ||
            mToken.mIdent.LowerCaseEqualsLiteral("supports");
          nsAutoString atPrelude;
          RZAppendTokenToString(mToken, atPrelude);
          PRInt32 atParen = 0;
          PRInt32 atBracket = 0;
          PRBool atFoundBrace = PR_FALSE;
          PRBool atAborted = PR_FALSE;
          for (;;) {
            if (!GetToken(aErrorCode, PR_FALSE)) {
              atAborted = PR_TRUE;
              break;
            }
            if (eCSSToken_Symbol == mToken.mType && atParen == 0 && atBracket == 0) {
              if ('{' == mToken.mSymbol) {
                atFoundBrace = PR_TRUE;
                break;
              }
              if (';' == mToken.mSymbol) {
                break;
              }
              if ('}' == mToken.mSymbol) {
                UngetToken();
                break;
              }
            }
            if (eCSSToken_Symbol == mToken.mType) {
              if ('(' == mToken.mSymbol) {
                ++atParen;
              } else if (')' == mToken.mSymbol && atParen > 0) {
                --atParen;
              } else if ('[' == mToken.mSymbol) {
                ++atBracket;
              } else if (']' == mToken.mSymbol && atBracket > 0) {
                --atBracket;
              }
            }
            RZAppendTokenToString(mToken, atPrelude);
          }
          if (atAborted) {
            break;
          }
          if (atFoundBrace) {
            nsAutoString atBody;
            atBody.Assign(PRUnichar('{'));
            PRInt32 atBraceDepth = 1;
            while (atBraceDepth > 0 && GetToken(aErrorCode, PR_FALSE)) {
              if (eCSSToken_Symbol == mToken.mType) {
                if ('{' == mToken.mSymbol) {
                  ++atBraceDepth;
                } else if ('}' == mToken.mSymbol) {
                  --atBraceDepth;
                }
              }
              RZAppendTokenToString(mToken, atBody);
            }
            if (isCondGroup && atBraceDepth == 0) {
              nsAutoString wrapped(atPrelude);
              wrapped.AppendLiteral(" { ");
              PRInt32 api;
              for (api = 0; api < aParentSels->Count(); ++api) {
                if (api > 0) {
                  wrapped.AppendLiteral(", ");
                }
                wrapped.Append(*NS_STATIC_CAST(nsString*, aParentSels->ElementAt(api)));
              }
              wrapped.Append(PRUnichar(' '));
              wrapped.Append(atBody);
              wrapped.AppendLiteral(" }");
              ParseNestedRuleString(wrapped, atLine, PR_TRUE,
                                    AppendRuleToCOMArray, aNestedRules);
            }
          }
          continue;
        }
        PRBool maybeNested = RZIsNestedRuleStart(mToken);
        if (!maybeNested && eCSSToken_Ident == mToken.mType &&
            nsCSSProps::LookupProperty(mToken.mIdent) == eCSSProperty_UNKNOWN) {
          maybeNested = PR_TRUE;
        }
        if (maybeNested) {
          PRUint32 nestedLine = mScanner.GetLineNumber();
          nsAutoString selBuf;
          RZAppendTokenToString(mToken, selBuf);
          PRInt32 parenDepth = (mToken.mType == eCSSToken_Symbol && mToken.mSymbol == '(') ? 1 : 0;
          PRInt32 bracketDepth = (mToken.mType == eCSSToken_Symbol && mToken.mSymbol == '[') ? 1 : 0;
          PRBool foundBrace = PR_FALSE;
          PRBool aborted = PR_FALSE;
          for (;;) {
            if (!GetToken(aErrorCode, PR_FALSE)) {
              aborted = PR_TRUE;
              break;
            }
            if (eCSSToken_Symbol == mToken.mType && parenDepth == 0 && bracketDepth == 0) {
              if ('{' == mToken.mSymbol) {
                foundBrace = PR_TRUE;
                break;
              }
              if (';' == mToken.mSymbol || '}' == mToken.mSymbol) {
                if ('}' == mToken.mSymbol) {
                  UngetToken();
                }
                break;
              }
            }
            if (eCSSToken_Symbol == mToken.mType) {
              if ('(' == mToken.mSymbol) {
                ++parenDepth;
              } else if (')' == mToken.mSymbol && parenDepth > 0) {
                --parenDepth;
              } else if ('[' == mToken.mSymbol) {
                ++bracketDepth;
              } else if (']' == mToken.mSymbol && bracketDepth > 0) {
                --bracketDepth;
              }
            }
            RZAppendTokenToString(mToken, selBuf);
          }
          if (aborted) {
            break;
          }
          if (foundBrace) {
            nsAutoString bodyBuf;
            bodyBuf.Assign(PRUnichar('{'));
            PRInt32 braceDepth = 1;
            while (braceDepth > 0 && GetToken(aErrorCode, PR_FALSE)) {
              if (eCSSToken_Symbol == mToken.mType) {
                if ('{' == mToken.mSymbol) {
                  ++braceDepth;
                } else if ('}' == mToken.mSymbol) {
                  --braceDepth;
                }
              }
              RZAppendTokenToString(mToken, bodyBuf);
            }
            if (braceDepth == 0) {
              nsAutoString expandedSel;
              RZExpandNestedSelector(*aParentSels, selBuf, expandedSel);
              if (!expandedSel.IsEmpty()) {
                expandedSel.Append(PRUnichar(' '));
                expandedSel.Append(bodyBuf);
                ParseNestedRuleString(expandedSel, nestedLine, PR_FALSE,
                                      AppendRuleToCOMArray, aNestedRules);
              }
            }
          }
          continue;
        }
        UngetToken();
      }
      PRBool changed;
      if (!ParseDeclaration(aErrorCode, declaration, aCheckForBraces,
                            PR_TRUE, &changed)) {
        if (!SkipDeclaration(aErrorCode, aCheckForBraces)) {
          break;
        }
        if (aCheckForBraces) {
          if (ExpectSymbol(aErrorCode, '}', PR_TRUE)) {
            break;
          }
        }
        // Since the skipped declaration didn't end the block we parse
        // the next declaration.
      }
    }
    declaration->CompressFrom(&mData);
  }
  return declaration;
}


#ifdef MOZ_XUL
PRBool CSSParserImpl::ParseTreePseudoElement(nsresult& aErrorCode,
                                                 nsCSSSelector& aSelector)
{
  if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    while (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      if (!GetToken(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      else if (eCSSToken_Ident == mToken.mType) {
        nsCOMPtr<nsIAtom> pseudo = do_GetAtom(mToken.mIdent);
        aSelector.AddPseudoClass(pseudo);
      }
      else if (eCSSToken_Symbol == mToken.mType) {
        if (!mToken.IsSymbol(','))
          return PR_FALSE;
      }
      else return PR_FALSE;
    }
    return PR_TRUE;
  }
  return PR_FALSE; 
}
#endif

//----------------------------------------------------------------------

PRBool
CSSParserImpl::ReadRawDeclarationValue(nsresult& aErrorCode,
                                       PRBool aCheckForBraces,
                                       nsAString& aOutValue,
                                       PRBool& aOutImportant)
{
  aOutValue.Truncate();
  aOutImportant = PR_FALSE;

  if (!mHavePushBack && (mToken.IsSymbol(';') || mToken.IsSymbol('}'))) {
    if (mToken.IsSymbol('}')) {
      if (!aCheckForBraces) {
        return PR_FALSE;
      }
      UngetToken();
    }
    return PR_TRUE;
  }

  PRInt32 depth = 0;
  PRBool needSpace = PR_FALSE;
  PRBool skipFirstAppend = mHavePushBack;
  nsCSSToken* tk = &mToken;
  for (;;) {
    PRBool wasPushBack = mHavePushBack;
    if (!GetToken(aErrorCode, PR_FALSE)) {
      if (aCheckForBraces) {
        return PR_FALSE;
      }
      break;
    }
    if (depth == 0 && eCSSToken_Symbol == tk->mType) {
      if (';' == tk->mSymbol) {
        break;
      }
      if ('}' == tk->mSymbol) {
        if (!aCheckForBraces) {
          return PR_FALSE;
        }
        UngetToken();
        break;
      }
    }
    if (eCSSToken_Symbol == tk->mType) {
      if ('(' == tk->mSymbol || '[' == tk->mSymbol || '{' == tk->mSymbol) {
        ++depth;
      } else if (')' == tk->mSymbol || ']' == tk->mSymbol || '}' == tk->mSymbol) {
        if (depth > 0) --depth;
      }
    }
    if (skipFirstAppend && wasPushBack) {
      skipFirstAppend = PR_FALSE;
      continue;
    }
    skipFirstAppend = PR_FALSE;
    if (eCSSToken_WhiteSpace == tk->mType) {
      if (!aOutValue.IsEmpty()) {
        needSpace = PR_TRUE;
      }
      continue;
    }
    if (needSpace) {
      aOutValue.Append(PRUnichar(' '));
      needSpace = PR_FALSE;
    }
    nsAutoString tokStr;
    tk->AppendToString(tokStr);
    aOutValue.Append(tokStr);
  }

  // Trim trailing whitespace
  nsAutoString val(aOutValue);
  while (!val.IsEmpty() &&
         (val[val.Length() - 1] == ' ' ||
          val[val.Length() - 1] == '\t' ||
          val[val.Length() - 1] == '\n' ||
          val[val.Length() - 1] == '\r')) {
    val.Truncate(val.Length() - 1);
  }

  // Check for trailing !important
  PRInt32 bangPos = val.RFindChar(PRUnichar('!'));
  if (bangPos >= 0) {
    nsAutoString tail(Substring(val, bangPos + 1,
                                val.Length() - bangPos - 1));
    while (!tail.IsEmpty() && (tail[0] == ' ' || tail[0] == '\t')) {
      tail.Cut(0, 1);
    }
    if (tail.LowerCaseEqualsLiteral("important")) {
      aOutImportant = PR_TRUE;
      val.Truncate(bangPos);
      while (!val.IsEmpty() &&
             (val[val.Length() - 1] == ' ' ||
              val[val.Length() - 1] == '\t')) {
        val.Truncate(val.Length() - 1);
      }
    }
  }

  // Trim leading whitespace
  while (!val.IsEmpty() &&
         (val[0] == ' ' || val[0] == '\t' ||
          val[0] == '\n' || val[0] == '\r')) {
    val.Cut(0, 1);
  }

  aOutValue.Assign(val);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseDeclaration(nsresult& aErrorCode,
                                nsCSSDeclaration* aDeclaration,
                                PRBool aCheckForBraces,
                                PRBool aMustCallValueAppended,
                                PRBool* aChanged)
{
  mTempData.AssertInitialState();
  mSawTokenError = PR_FALSE;
  mDeclParenDepth = 0;
  mDeclBracketDepth = 0;

  // Get property name
  nsCSSToken* tk = &mToken;
  nsAutoString propertyName;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      if (aCheckForBraces) {
        REPORT_UNEXPECTED_EOF(PEDeclEndEOF);
      }
      return PR_FALSE;
    }
    if (eCSSToken_Ident == tk->mType) {
      propertyName = tk->mIdent;
      // grab the ident before the ExpectSymbol trashes the token
      if (!ExpectSymbol(aErrorCode, ':', PR_TRUE)) {
        REPORT_UNEXPECTED_TOKEN(PEParseDeclarationNoColon);
        REPORT_UNEXPECTED(PEDeclDropped);
        OUTPUT_ERROR();
        return PR_FALSE;
      }
      break;
    }
    if (tk->IsSymbol('-')) {
      if (GetToken(aErrorCode, PR_FALSE) &&
          eCSSToken_Ident == tk->mType &&
          tk->mIdent.Length() > 1 &&
          tk->mIdent[0] == PRUnichar('-')) {
        propertyName.Assign(PRUnichar('-'));
        propertyName.Append(tk->mIdent);
        if (!ExpectSymbol(aErrorCode, ':', PR_TRUE)) {
          REPORT_UNEXPECTED_TOKEN(PEParseDeclarationNoColon);
          REPORT_UNEXPECTED(PEDeclDropped);
          OUTPUT_ERROR();
          return PR_FALSE;
        }
        break;
      }
      REPORT_UNEXPECTED_TOKEN(PEParseDeclarationDeclExpected);
      REPORT_UNEXPECTED(PEDeclSkipped);
      OUTPUT_ERROR();
      return PR_FALSE;
    }
    if (tk->IsSymbol(';')) {
      // dangling semicolons are skipped
      continue;
    }

    if (!tk->IsSymbol('}')) {
      REPORT_UNEXPECTED_TOKEN(PEParseDeclarationDeclExpected);
      REPORT_UNEXPECTED(PEDeclSkipped);
      OUTPUT_ERROR();
    }
    // Not a declaration...
    UngetToken();
    return PR_FALSE;
  }

  // Custom properties (--*)
  if (propertyName.Length() > 2 &&
      propertyName[0] == PRUnichar('-') &&
      propertyName[1] == PRUnichar('-')) {
    nsAutoString rawVal;
    PRBool isImportant = PR_FALSE;
    if (!ReadRawDeclarationValue(aErrorCode, aCheckForBraces,
                                 rawVal, isImportant)) {
      return PR_FALSE;
    }
    if (aDeclaration) {
      aDeclaration->SetCustomProperty(propertyName, rawVal, isImportant);
    }
    if (aChanged) {
      *aChanged = PR_TRUE;
    }
    CLEAR_ERROR();
    return PR_TRUE;
  }

  // Map property name to it's ID and then parse the property
  nsCSSProperty propID = nsCSSProps::LookupProperty(propertyName);
  if (eCSSProperty_UNKNOWN == propID) { // unknown property
    const PRUnichar *params[] = {
      propertyName.get()
    };
    REPORT_UNEXPECTED_P(PEUnknownProperty, params);
    REPORT_UNEXPECTED(PEDeclDropped);
    OUTPUT_ERROR();
    return PR_FALSE;
  }
  mRecordingDeclTokens = PR_TRUE;
  mSawVarFunction = PR_FALSE;
  mDeclRawValue.Truncate();
  PRBool parsed = ParseProperty(aErrorCode, propID);
  mRecordingDeclTokens = PR_FALSE;
  if (!parsed) {
    if (mSawVarFunction) {
      nsAutoString restVal;
      PRBool isImportant = PR_FALSE;
      if (ReadRawDeclarationValue(aErrorCode, aCheckForBraces,
                                   restVal, isImportant)) {
        nsAutoString fullVal(mDeclRawValue);
        fullVal.Append(restVal);
        // Trim whitespace
        while (!fullVal.IsEmpty() &&
               (fullVal[0] == ' ' || fullVal[0] == '\t' ||
                fullVal[0] == '\n' || fullVal[0] == '\r')) {
          fullVal.Cut(0, 1);
        }
        while (!fullVal.IsEmpty() &&
               (fullVal[fullVal.Length() - 1] == ' ' ||
                fullVal[fullVal.Length() - 1] == '\t' ||
                fullVal[fullVal.Length() - 1] == '\n' ||
                fullVal[fullVal.Length() - 1] == '\r')) {
          fullVal.Truncate(fullVal.Length() - 1);
        }
        if (aDeclaration) {
          aDeclaration->AddPendingVar(propID, propertyName, fullVal, isImportant);
        }
        if (aChanged) {
          *aChanged = PR_TRUE;
        }
        CLEAR_ERROR();
        ClearTempData(propID);
        return PR_TRUE;
      }
    }
    // XXX Much better to put stuff in the value parsers instead...
    const PRUnichar *params[] = {
      propertyName.get()
    };
    REPORT_UNEXPECTED_P(PEPropertyParsingError, params);
    REPORT_UNEXPECTED(PEDeclDropped);
    OUTPUT_ERROR();
    ClearTempData(propID);
    return PR_FALSE;
  }
  if (aDeclaration) {
    aDeclaration->RemovePendingVar(propID);
  }
  CLEAR_ERROR();

  // See if the declaration is followed by a "!important" declaration
  PRBool isImportant = PR_FALSE;
  if (!GetToken(aErrorCode, PR_TRUE)) {
    // CSS Syntax 3: EOF auto-closes open blocks and commits valid decls.
    TransferTempData(aDeclaration, propID, isImportant,
                     aMustCallValueAppended, aChanged);
    return PR_TRUE;
  }
  else {
    if (eCSSToken_Symbol == tk->mType) {
      if ('!' == tk->mSymbol) {
        // Look for important ident
        if (!GetToken(aErrorCode, PR_TRUE)) {
          // Premature eof is not ok
          REPORT_UNEXPECTED_EOF(PEImportantEOF);
          ClearTempData(propID);
          return PR_FALSE;
        }
        if ((eCSSToken_Ident != tk->mType) ||
            !tk->mIdent.LowerCaseEqualsLiteral("important")) {
          REPORT_UNEXPECTED_TOKEN(PEExpectedImportant);
          OUTPUT_ERROR();
          UngetToken();
          ClearTempData(propID);
          return PR_FALSE;
        }
        isImportant = PR_TRUE;
      }
      else {
        // Not a !important declaration
        UngetToken();
      }
    }
    else {
      // Not a !important declaration
      UngetToken();
    }
  }

  // Make sure valid property declaration is terminated with either a
  // semicolon or a right-curly-brace (when aCheckForBraces is true).
  // When aCheckForBraces is false, proper termination is either
  // semicolon or EOF.
  if (!GetToken(aErrorCode, PR_TRUE)) {
    // CSS Syntax 3: EOF auto-closes open blocks and commits valid decls.
    TransferTempData(aDeclaration, propID, isImportant,
                     aMustCallValueAppended, aChanged);
    return PR_TRUE;
  } 
  if (eCSSToken_Symbol == tk->mType) {
    if (';' == tk->mSymbol) {
      TransferTempData(aDeclaration, propID, isImportant,
                       aMustCallValueAppended, aChanged);
      return PR_TRUE;
    }
    if (!aCheckForBraces) {
      // If we didn't hit eof and we didn't see a semicolon then the
      // declaration is not properly terminated.
      REPORT_UNEXPECTED_TOKEN(PEBadDeclEnd);
      REPORT_UNEXPECTED(PEDeclDropped);
      OUTPUT_ERROR();
      ClearTempData(propID);
      return PR_FALSE;
    }
    if ('}' == tk->mSymbol) {
      UngetToken();
      TransferTempData(aDeclaration, propID, isImportant,
                       aMustCallValueAppended, aChanged);
      return PR_TRUE;
    }
  }
  if (aCheckForBraces)
    REPORT_UNEXPECTED_TOKEN(PEBadDeclOrRuleEnd);
  else
    REPORT_UNEXPECTED_TOKEN(PEBadDeclEnd);
  REPORT_UNEXPECTED(PEDeclDropped);
  OUTPUT_ERROR();
  ClearTempData(propID);
  return PR_FALSE;
}

void
CSSParserImpl::ClearTempData(nsCSSProperty aPropID)
{
  if (nsCSSProps::IsShorthand(aPropID)) {
    CSSPROPS_FOR_SHORTHAND_SUBPROPERTIES(p, aPropID) {
      mTempData.ClearProperty(*p);
    }
  } else {
    mTempData.ClearProperty(aPropID);
  }
  mTempData.AssertInitialState();
  mSawTokenError = PR_FALSE;
  mDeclParenDepth = 0;
  mDeclBracketDepth = 0;
}

void
CSSParserImpl::TransferTempData(nsCSSDeclaration* aDeclaration,
                                nsCSSProperty aPropID, PRBool aIsImportant,
                                PRBool aMustCallValueAppended,
                                PRBool* aChanged)
{
  if (nsCSSProps::IsShorthand(aPropID)) {
    CSSPROPS_FOR_SHORTHAND_SUBPROPERTIES(p, aPropID) {
      DoTransferTempData(aDeclaration, *p, aIsImportant,
                         aMustCallValueAppended, aChanged);
    }
  } else {
    DoTransferTempData(aDeclaration, aPropID, aIsImportant,
                       aMustCallValueAppended, aChanged);
  }
  mTempData.AssertInitialState();
  mSawTokenError = PR_FALSE;
  mDeclParenDepth = 0;
  mDeclBracketDepth = 0;
}

// Perhaps the transferring code should be in nsCSSExpandedDataBlock, in
// case some other caller wants to use it in the future (although I
// can't think of why).
void
CSSParserImpl::DoTransferTempData(nsCSSDeclaration* aDeclaration,
                                  nsCSSProperty aPropID, PRBool aIsImportant,
                                  PRBool aMustCallValueAppended,
                                  PRBool* aChanged)
{
  NS_ASSERTION(mTempData.HasPropertyBit(aPropID), "oops");
  if (aIsImportant) {
    if (!mData.HasImportantBit(aPropID))
      *aChanged = PR_TRUE;
    mData.SetImportantBit(aPropID);
  } else {
    if (mData.HasImportantBit(aPropID)) {
      mTempData.ClearProperty(aPropID);
      return;
    }
  }

  if (aMustCallValueAppended || !mData.HasPropertyBit(aPropID)) {
    aDeclaration->ValueAppended(aPropID);
  }

  mData.SetPropertyBit(aPropID);
  mTempData.ClearPropertyBit(aPropID);

  /*
   * Save needless copying and allocation by calling the destructor in
   * the destination, copying memory directly, and then using placement
   * new.
   */
  void *v_source = mTempData.PropertyAt(aPropID);
  void *v_dest = mData.PropertyAt(aPropID);
  switch (nsCSSProps::kTypeTable[aPropID]) {
    case eCSSType_Value: {
      nsCSSValue *source = NS_STATIC_CAST(nsCSSValue*, v_source);
      nsCSSValue *dest = NS_STATIC_CAST(nsCSSValue*, v_dest);
      if (*source != *dest)
        *aChanged = PR_TRUE;
      dest->~nsCSSValue();
      memcpy(dest, source, sizeof(nsCSSValue));
      new (source) nsCSSValue();
      if (dest->GetUnit() == eCSSUnit_Null) {
        // Some of our property parsers actually want to _clear_ properties in
        // mData (eg the "font" shorthand parser does for system fonts).  We've
        // cleared the data; now clear the bit too.
        mData.ClearPropertyBit(aPropID);
      }
    } break;

    case eCSSType_Rect: {
      nsCSSRect *source = NS_STATIC_CAST(nsCSSRect*, v_source);
      nsCSSRect *dest = NS_STATIC_CAST(nsCSSRect*, v_dest);
      if (*source != *dest)
        *aChanged = PR_TRUE;
      dest->~nsCSSRect();
      memcpy(dest, source, sizeof(nsCSSRect));
      new (source) nsCSSRect();
    } break;

    case eCSSType_ValuePair: {
      nsCSSValuePair *source = NS_STATIC_CAST(nsCSSValuePair*, v_source);
      nsCSSValuePair *dest = NS_STATIC_CAST(nsCSSValuePair*, v_dest);
      if (*source != *dest)
        *aChanged = PR_TRUE;
      dest->~nsCSSValuePair();
      memcpy(dest, source, sizeof(nsCSSValuePair));
      new (source) nsCSSValuePair();
    } break;

    case eCSSType_ValueList: {
      nsCSSValueList **source = NS_STATIC_CAST(nsCSSValueList**, v_source);
      nsCSSValueList **dest = NS_STATIC_CAST(nsCSSValueList**, v_dest);
      if (!nsCSSValueList::Equal(*source, *dest))
        *aChanged = PR_TRUE;
      delete *dest;
      *dest = *source;
      *source = nsnull;
    } break;

    case eCSSType_CounterData: {
      nsCSSCounterData **source = NS_STATIC_CAST(nsCSSCounterData**, v_source);
      nsCSSCounterData **dest = NS_STATIC_CAST(nsCSSCounterData**, v_dest);
      if (!nsCSSCounterData::Equal(*source, *dest))
        *aChanged = PR_TRUE;
      delete *dest;
      *dest = *source;
      *source = nsnull;
    } break;

    case eCSSType_Quotes: {
      nsCSSQuotes **source = NS_STATIC_CAST(nsCSSQuotes**, v_source);
      nsCSSQuotes **dest = NS_STATIC_CAST(nsCSSQuotes**, v_dest);
      if (!nsCSSQuotes::Equal(*source, *dest))
        *aChanged = PR_TRUE;
      delete *dest;
      *dest = *source;
      *source = nsnull;
    } break;

    case eCSSType_Shadow: {
      nsCSSShadow **source = NS_STATIC_CAST(nsCSSShadow**, v_source);
      nsCSSShadow **dest = NS_STATIC_CAST(nsCSSShadow**, v_dest);
      if (!nsCSSShadow::Equal(*source, *dest))
        *aChanged = PR_TRUE;
      delete *dest;
      *dest = *source;
      *source = nsnull;
    } break;
  }
}


static const nsCSSProperty kBorderTopIDs[] = {
  eCSSProperty_border_top_width,
  eCSSProperty_border_top_style,
  eCSSProperty_border_top_color
};
static const nsCSSProperty kBorderRightIDs[] = {
  eCSSProperty_border_right_width,
  eCSSProperty_border_right_style,
  eCSSProperty_border_right_color
};
static const nsCSSProperty kBorderBottomIDs[] = {
  eCSSProperty_border_bottom_width,
  eCSSProperty_border_bottom_style,
  eCSSProperty_border_bottom_color
};
static const nsCSSProperty kBorderLeftIDs[] = {
  eCSSProperty_border_left_width,
  eCSSProperty_border_left_style,
  eCSSProperty_border_left_color
};

PRBool CSSParserImpl::ParseEnum(nsresult& aErrorCode, nsCSSValue& aValue,
                                const PRInt32 aKeywordTable[])
{
  nsString* ident = NextIdent(aErrorCode);
  if (nsnull == ident) {
    return PR_FALSE;
  }
  nsCSSKeyword keyword = nsCSSKeywords::LookupKeyword(*ident);
  if (eCSSKeyword_UNKNOWN < keyword) {
    PRInt32 value;
    if (nsCSSProps::FindKeyword(keyword, aKeywordTable, value)) {
      aValue.SetIntValue(value, eCSSUnit_Enumerated);
      return PR_TRUE;
    }
  }

  // Put the unknown identifier back and return
  UngetToken();
  return PR_FALSE;
}

PRBool CSSParserImpl::TranslateDimension(nsresult& aErrorCode,
                                         nsCSSValue& aValue,
                                         PRInt32 aVariantMask,
                                         float aNumber,
                                         const nsString& aUnit)
{
  nsCSSUnit units;
  PRInt32   type = 0;
  if (!aUnit.IsEmpty()) {
    /* RetroZilla (card 170): dynamic / small / large viewport units
       (dvh, svh, lvh, dvw, svw, lvw, dvmin, svmin, lvmin, dvmax, svmax,
       lvmax).  There is no dynamic toolbar UI on desktop, so svh == lvh ==
       dvh == vh etc.; map them onto the classic viewport units.  The new
       unit names are matched as literal strings because nsCSSKeywordList.h
       is outside this card's file lane. */
    if (aUnit.LowerCaseEqualsLiteral("dvh") ||
        aUnit.LowerCaseEqualsLiteral("svh") ||
        aUnit.LowerCaseEqualsLiteral("lvh")) {
      units = eCSSUnit_ViewportHeight; type = VARIANT_LENGTH;
    }
    else if (aUnit.LowerCaseEqualsLiteral("dvw") ||
             aUnit.LowerCaseEqualsLiteral("svw") ||
             aUnit.LowerCaseEqualsLiteral("lvw")) {
      units = eCSSUnit_ViewportWidth;  type = VARIANT_LENGTH;
    }
    else if (aUnit.LowerCaseEqualsLiteral("dvmin") ||
             aUnit.LowerCaseEqualsLiteral("svmin") ||
             aUnit.LowerCaseEqualsLiteral("lvmin")) {
      units = eCSSUnit_ViewportMin;    type = VARIANT_LENGTH;
    }
    else if (aUnit.LowerCaseEqualsLiteral("dvmax") ||
             aUnit.LowerCaseEqualsLiteral("svmax") ||
             aUnit.LowerCaseEqualsLiteral("lvmax")) {
      units = eCSSUnit_ViewportMax;    type = VARIANT_LENGTH;
    }
    else {
    nsCSSKeyword id = nsCSSKeywords::LookupKeyword(aUnit);
    switch (id) {
      case eCSSKeyword_em:    units = eCSSUnit_EM;              type = VARIANT_LENGTH;  break;
      case eCSSKeyword_ex:    units = eCSSUnit_XHeight;         type = VARIANT_LENGTH;  break;
      case eCSSKeyword_ch:    units = eCSSUnit_Char;            type = VARIANT_LENGTH;  break;
      case eCSSKeyword_rem:   units = eCSSUnit_RootEM;          type = VARIANT_LENGTH;  break;
      case eCSSKeyword_vw:    units = eCSSUnit_ViewportWidth;   type = VARIANT_LENGTH;  break;
      case eCSSKeyword_vh:    units = eCSSUnit_ViewportHeight;  type = VARIANT_LENGTH;  break;
      case eCSSKeyword_vmin:  units = eCSSUnit_ViewportMin;     type = VARIANT_LENGTH;  break;
      case eCSSKeyword_vmax:  units = eCSSUnit_ViewportMax;     type = VARIANT_LENGTH;  break;
      case eCSSKeyword_px:    units = eCSSUnit_Pixel;       type = VARIANT_LENGTH;  break;
      case eCSSKeyword_in:    units = eCSSUnit_Inch;        type = VARIANT_LENGTH;  break;
      case eCSSKeyword_cm:    units = eCSSUnit_Centimeter;  type = VARIANT_LENGTH;  break;
      case eCSSKeyword_mm:    units = eCSSUnit_Millimeter;  type = VARIANT_LENGTH;  break;
      case eCSSKeyword_pt:    units = eCSSUnit_Point;       type = VARIANT_LENGTH;  break;
      case eCSSKeyword_pc:    units = eCSSUnit_Pica;        type = VARIANT_LENGTH;  break;

      case eCSSKeyword_deg:   units = eCSSUnit_Degree;      type = VARIANT_ANGLE;   break;
      case eCSSKeyword_grad:  units = eCSSUnit_Grad;        type = VARIANT_ANGLE;   break;
      case eCSSKeyword_rad:   units = eCSSUnit_Radian;      type = VARIANT_ANGLE;   break;
      case eCSSKeyword_turn:  units = eCSSUnit_Turn;        type = VARIANT_ANGLE;   break;

      case eCSSKeyword_hz:    units = eCSSUnit_Hertz;       type = VARIANT_FREQUENCY; break;
      case eCSSKeyword_khz:   units = eCSSUnit_Kilohertz;   type = VARIANT_FREQUENCY; break;

      case eCSSKeyword_s:     units = eCSSUnit_Seconds;       type = VARIANT_TIME;  break;
      case eCSSKeyword_ms:    units = eCSSUnit_Milliseconds;  type = VARIANT_TIME;  break;
      default:
        // unknown unit
        return PR_FALSE;
    }
    } /* end else: keyword unit lookup (card 170 viewport units handled above) */
  } else {
    // Must be a zero number...
    NS_ASSERTION(0 == aNumber, "numbers without units must be 0");
    if ((VARIANT_LENGTH & aVariantMask) != 0) {
      units = eCSSUnit_Point;
      type = VARIANT_LENGTH;
    }
    else if ((VARIANT_ANGLE & aVariantMask) != 0) {
      units = eCSSUnit_Degree;
      type = VARIANT_ANGLE;
    }
    else if ((VARIANT_FREQUENCY & aVariantMask) != 0) {
      units = eCSSUnit_Hertz;
      type = VARIANT_FREQUENCY;
    }
    else if ((VARIANT_TIME & aVariantMask) != 0) {
      units = eCSSUnit_Seconds;
      type = VARIANT_TIME;
    }
    else {
      NS_ERROR("Variant mask does not include dimension; why were we called?");
      return PR_FALSE;
    }
  }
  if ((type & aVariantMask) != 0) {
    aValue.SetFloatValue(aNumber, units);
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParsePositiveVariant(nsresult& aErrorCode, 
                                           nsCSSValue& aValue, 
                                           PRInt32 aVariantMask, 
                                           const PRInt32 aKeywordTable[]) 
{ 
  if (ParseVariant(aErrorCode, aValue, aVariantMask, aKeywordTable)) { 
    if (eCSSUnit_Number == aValue.GetUnit() || 
        aValue.IsLengthUnit()){ 
      if (aValue.GetFloatValue() < 0) { 
        UngetToken();
        return PR_FALSE; 
      } 
    } 
    else if(aValue.GetUnit() == eCSSUnit_Percent) { 
      if (aValue.GetPercentValue() < 0) { 
        UngetToken();
        return PR_FALSE; 
      } 
    } 
    return PR_TRUE; 
  } 
  return PR_FALSE; 
}

PRBool CSSParserImpl::ParseIntrinsicSize(nsresult& aErrorCode,
                                           nsCSSValue& aValue,
                                           PRInt32 aVariantMask)
{
  if (!nsContentUtils::GetBoolPref("layout.css.intrinsic-sizing.enabled", PR_TRUE)) {
    return ParsePositiveVariant(aErrorCode, aValue, aVariantMask, nsnull);
  }
  if (GetToken(aErrorCode, PR_TRUE)) {
    if (eCSSToken_Function == mToken.mType &&
        mToken.mIdent.LowerCaseEqualsLiteral("fit-content")) {
      if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
        return PR_FALSE;
      }
      nsCSSValue innerVal;
      if (!ParsePositiveVariant(aErrorCode, innerVal, VARIANT_LP, nsnull)) {
        SkipUntil(aErrorCode, ')');
        return PR_FALSE;
      }
      if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
        SkipUntil(aErrorCode, ')');
        return PR_FALSE;
      }
      nsRefPtr<nsCSSValue::Array> arr = nsCSSValue::Array::Create(2);
      if (!arr) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      arr->Item(0).SetIntValue(NS_CSS_FUNC_FIT_CONTENT, eCSSUnit_Enumerated);
      arr->Item(1) = innerVal;
      aValue.SetArrayValue(arr, eCSSUnit_Array);
      return PR_TRUE;
    }
    UngetToken();
  }
  return ParsePositiveVariant(aErrorCode, aValue, aVariantMask | VARIANT_KEYWORD,
                              nsCSSProps::kIntrinsicSizeKTable);
} 

// Assigns to aValue iff it returns PR_TRUE.
PRBool CSSParserImpl::ParseVariant(nsresult& aErrorCode, nsCSSValue& aValue,
                                   PRInt32 aVariantMask,
                                   const PRInt32 aKeywordTable[])
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSToken* tk = &mToken;
  if (((aVariantMask & (VARIANT_AHK | VARIANT_NORMAL | VARIANT_NONE)) != 0) &&
      (eCSSToken_Ident == tk->mType)) {
    nsCSSKeyword keyword = nsCSSKeywords::LookupKeyword(tk->mIdent);
    if (eCSSKeyword_UNKNOWN < keyword) { // known keyword
      if ((aVariantMask & VARIANT_AUTO) != 0) {
        if (eCSSKeyword_auto == keyword) {
          aValue.SetAutoValue();
          return PR_TRUE;
        }
      }
      if ((aVariantMask & VARIANT_INHERIT) != 0) {
        if (eCSSKeyword_inherit == keyword) {
          aValue.SetInheritValue();
          return PR_TRUE;
        }
        else if (eCSSKeyword__moz_initial == keyword ||
                 eCSSKeyword_initial == keyword) { // anything that can inherit can also take an initial val.
          aValue.SetInitialValue();
          return PR_TRUE;
        }
      }
      if ((aVariantMask & VARIANT_NONE) != 0) {
        if (eCSSKeyword_none == keyword) {
          aValue.SetNoneValue();
          return PR_TRUE;
        }
      }
      if ((aVariantMask & VARIANT_NORMAL) != 0) {
        if (eCSSKeyword_normal == keyword) {
          aValue.SetNormalValue();
          return PR_TRUE;
        }
      }
      if ((aVariantMask & VARIANT_KEYWORD) != 0) {
        PRInt32 value;
        if (nsCSSProps::FindKeyword(keyword, aKeywordTable, value)) {
          aValue.SetIntValue(value, eCSSUnit_Enumerated);
          return PR_TRUE;
        }
      }
    }
  }
  if (((aVariantMask & (VARIANT_LENGTH | VARIANT_ANGLE | VARIANT_FREQUENCY | VARIANT_TIME)) != 0) && 
      tk->IsDimension()) {
    if (TranslateDimension(aErrorCode, aValue, aVariantMask, tk->mNumber, tk->mIdent)) {
      return PR_TRUE;
    }
    // Put the token back; we didn't parse it, so we shouldn't consume it
    UngetToken();
    return PR_FALSE;
  }
  if (((aVariantMask & VARIANT_PERCENT) != 0) &&
      (eCSSToken_Percentage == tk->mType)) {
    aValue.SetPercentValue(tk->mNumber);
    return PR_TRUE;
  }
  if (((aVariantMask & VARIANT_NUMBER) != 0) &&
      (eCSSToken_Number == tk->mType)) {
    aValue.SetFloatValue(tk->mNumber, eCSSUnit_Number);
    return PR_TRUE;
  }
  if (((aVariantMask & VARIANT_INTEGER) != 0) &&
      (eCSSToken_Number == tk->mType) && tk->mIntegerValid) {
    aValue.SetIntValue(tk->mInteger, eCSSUnit_Integer);
    return PR_TRUE;
  }
  if (mNavQuirkMode && !IsParsingCompoundProperty()) { // NONSTANDARD: Nav interprets unitless numbers as px
    if (((aVariantMask & VARIANT_LENGTH) != 0) &&
        (eCSSToken_Number == tk->mType)) {
      aValue.SetFloatValue(tk->mNumber, eCSSUnit_Pixel);
      return PR_TRUE;
    }
  }

#ifdef  MOZ_SVG
  if (mSVGMode && !IsParsingCompoundProperty()) {
    // STANDARD: SVG Spec states that lengths and coordinates can be unitless
    // in which case they default to user-units (1 px = 1 user unit)
    if (((aVariantMask & VARIANT_LENGTH) != 0) &&
        (eCSSToken_Number == tk->mType)) {
      aValue.SetFloatValue(tk->mNumber, eCSSUnit_Pixel);
      return PR_TRUE;
    }
  }
#endif

  if (((aVariantMask & VARIANT_URL) != 0) &&
      (eCSSToken_Function == tk->mType) && 
      tk->mIdent.LowerCaseEqualsLiteral("url")) {
    if (ParseURL(aErrorCode, aValue)) {
      return PR_TRUE;
    }
    return PR_FALSE;
  }
  if ((aVariantMask & VARIANT_COLOR) != 0) {
    if ((mNavQuirkMode && !IsParsingCompoundProperty()) || // NONSTANDARD: Nav interprets 'xxyyzz' values even without '#' prefix
    		(eCSSToken_ID == tk->mType) || 
    		(eCSSToken_Ref == tk->mType) || 
        (eCSSToken_Ident == tk->mType) ||
        ((eCSSToken_Function == tk->mType) && 
         (tk->mIdent.LowerCaseEqualsLiteral("rgb") ||
          tk->mIdent.LowerCaseEqualsLiteral("hsl") ||
          tk->mIdent.LowerCaseEqualsLiteral("hwb") ||
          tk->mIdent.LowerCaseEqualsLiteral("-moz-rgba") ||
          tk->mIdent.LowerCaseEqualsLiteral("-moz-hsla") ||
          tk->mIdent.LowerCaseEqualsLiteral("light-dark") ||
          tk->mIdent.LowerCaseEqualsLiteral("color-mix") ||
          tk->mIdent.LowerCaseEqualsLiteral("color") ||
          tk->mIdent.LowerCaseEqualsLiteral("oklch") ||
          tk->mIdent.LowerCaseEqualsLiteral("oklab") ||
          (mHandleAlphaColors && (tk->mIdent.LowerCaseEqualsLiteral("rgba") ||
                                  tk->mIdent.LowerCaseEqualsLiteral("hsla"))))))
    {
      // Put token back so that parse color can get it
      UngetToken();
      if (ParseColor(aErrorCode, aValue)) {
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  }
  if (((aVariantMask & VARIANT_STRING) != 0) && 
      (eCSSToken_String == tk->mType)) {
    nsAutoString  buffer;
    buffer.Append(tk->mSymbol);
    buffer.Append(tk->mIdent);
    buffer.Append(tk->mSymbol);
    aValue.SetStringValue(buffer, eCSSUnit_String);
    return PR_TRUE;
  }
  if (((aVariantMask & VARIANT_IDENTIFIER) != 0) && 
      (eCSSToken_Ident == tk->mType)) {
    aValue.SetStringValue(tk->mIdent, eCSSUnit_String);
    return PR_TRUE;
  }
  if (((aVariantMask & VARIANT_COUNTER) != 0) &&
      (eCSSToken_Function == tk->mType) &&
      (tk->mIdent.LowerCaseEqualsLiteral("counter") || 
       tk->mIdent.LowerCaseEqualsLiteral("counters"))) {
    return ParseCounter(aErrorCode, aValue);
  }
  if (((aVariantMask & VARIANT_ATTR) != 0) &&
      (eCSSToken_Function == tk->mType) &&
      tk->mIdent.LowerCaseEqualsLiteral("attr")) {
    return ParseAttr(aErrorCode, aValue);
  }
  /* RetroZilla (card 034 / 144): min()/max()/clamp()/calc()/round()/abs() math functions */
  if (((aVariantMask & (VARIANT_LENGTH | VARIANT_PERCENT)) != 0) &&
      (eCSSToken_Function == tk->mType) &&
      (tk->mIdent.LowerCaseEqualsLiteral("min") ||
       tk->mIdent.LowerCaseEqualsLiteral("max") ||
       tk->mIdent.LowerCaseEqualsLiteral("clamp") ||
       tk->mIdent.LowerCaseEqualsLiteral("calc") ||
       tk->mIdent.LowerCaseEqualsLiteral("round") ||
       tk->mIdent.LowerCaseEqualsLiteral("abs"))) {
    return ParseMathFunction(aErrorCode, aValue, 0);
  }

  UngetToken();
  return PR_FALSE;
}


PRBool CSSParserImpl::ParseCounter(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsCSSUnit unit = (mToken.mIdent.LowerCaseEqualsLiteral("counter") ? 
                    eCSSUnit_Counter : eCSSUnit_Counters);

  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE))
    return PR_FALSE;

  if (!GetNonCloseParenToken(aErrorCode, PR_TRUE) ||
      eCSSToken_Ident != mToken.mType) {
    SkipUntil(aErrorCode, ')');
    return PR_FALSE;
  }

  nsRefPtr<nsCSSValue::Array> val =
    nsCSSValue::Array::Create(unit == eCSSUnit_Counter ? 2 : 3);
  if (!val) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }

  val->Item(0).SetStringValue(mToken.mIdent, eCSSUnit_String);

  if (eCSSUnit_Counters == unit) {
    // get mandatory separator string
    if (!ExpectSymbol(aErrorCode, ',', PR_TRUE) ||
        !(GetNonCloseParenToken(aErrorCode, PR_TRUE) &&
          eCSSToken_String == mToken.mType)) {
      SkipUntil(aErrorCode, ')');
      return PR_FALSE;
    }
    val->Item(1).SetStringValue(mToken.mIdent, eCSSUnit_String);
  }

  // get optional type
  PRInt32 type = NS_STYLE_LIST_STYLE_DECIMAL;
  if (ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    nsCSSKeyword keyword;
    PRBool success = GetNonCloseParenToken(aErrorCode, PR_TRUE) &&
                     eCSSToken_Ident == mToken.mType &&
                     (keyword = nsCSSKeywords::LookupKeyword(mToken.mIdent)) !=
                      eCSSKeyword_UNKNOWN;
    if (success) {
      if (keyword == eCSSKeyword_none) {
        type = NS_STYLE_LIST_STYLE_NONE;
      } else {
        success = nsCSSProps::FindKeyword(keyword,
                                          nsCSSProps::kListStyleKTable, type);
      }
    }
    if (!success) {
      SkipUntil(aErrorCode, ')');
      return PR_FALSE;
    }
  }
  PRInt32 typeItem = eCSSUnit_Counters == unit ? 2 : 1;
  val->Item(typeItem).SetIntValue(type, eCSSUnit_Enumerated);

  if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    SkipUntil(aErrorCode, ')');
    return PR_FALSE;
  }

  aValue.SetArrayValue(val, unit);
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseAttr(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    if (GetToken(aErrorCode, PR_TRUE)) {
      nsAutoString attr;
      if (eCSSToken_Ident == mToken.mType) {  // attr name or namespace
        nsAutoString  holdIdent(mToken.mIdent);
        if (ExpectSymbol(aErrorCode, '|', PR_FALSE)) {  // namespace
          PRInt32 nameSpaceID = kNameSpaceID_Unknown;
          if (mNameSpaceMap) {
            ToLowerCase(holdIdent); // always case insensitive, since stays within CSS
            nsCOMPtr<nsIAtom> prefix = do_GetAtom(holdIdent);
            nameSpaceID = mNameSpaceMap->FindNameSpaceID(prefix);
          } // else, no declared namespaces
          if (kNameSpaceID_Unknown == nameSpaceID) {  // unknown prefix, dump it
            const PRUnichar *params[] = {
              holdIdent.get()
            };
            REPORT_UNEXPECTED_P(PEUnknownNamespacePrefix, params);
            return PR_FALSE;
          }
          attr.AppendInt(nameSpaceID, 10);
          attr.Append(PRUnichar('|'));
          if (! GetToken(aErrorCode, PR_FALSE)) {
            REPORT_UNEXPECTED_EOF(PEAttributeNameEOF);
            return PR_FALSE;
          }
          if (eCSSToken_Ident == mToken.mType) {
            if (mCaseSensitive) {
              attr.Append(mToken.mIdent);
            } else {
              nsAutoString buffer;
              ToLowerCase(mToken.mIdent, buffer);
              attr.Append(buffer);
            }
          }
          else {
            REPORT_UNEXPECTED_TOKEN(PEAttributeNameExpected);
            UngetToken();
            return PR_FALSE;
          }
        }
        else {  // no namespace
          if (mCaseSensitive) {
            attr = holdIdent;
          }
          else {
            ToLowerCase(holdIdent, attr);
          }
        }
      }
      else if (mToken.IsSymbol('*')) {  // namespace wildcard
        // Wildcard namespace makes no sense here and is not allowed
        REPORT_UNEXPECTED_TOKEN(PEAttributeNameExpected);
        UngetToken();
        return PR_FALSE;
      }
      else if (mToken.IsSymbol('|')) {  // explicit NO namespace
        if (! GetToken(aErrorCode, PR_FALSE)) {
          REPORT_UNEXPECTED_EOF(PEAttributeNameEOF);
          return PR_FALSE;
        }
        if (eCSSToken_Ident == mToken.mType) {
          if (mCaseSensitive) {
            attr.Append(mToken.mIdent);
          } else {
            nsAutoString buffer;
            ToLowerCase(mToken.mIdent, buffer);
            attr.Append(buffer);
          }
        }
        else {
          REPORT_UNEXPECTED_TOKEN(PEAttributeNameExpected);
          UngetToken();
          return PR_FALSE;
        }
      }
      else {
        REPORT_UNEXPECTED_TOKEN(PEAttributeNameOrNamespaceExpected);
        UngetToken();
        return PR_FALSE;
      }
      if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
        aValue.SetStringValue(attr, eCSSUnit_Attr);
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseURL(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    if (! GetURLToken(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    nsCSSToken* tk = &mToken;
    if ((eCSSToken_String == tk->mType) || (eCSSToken_URL == tk->mType)) {
      // Translate url into an absolute url if the url is relative to
      // the style sheet.
      nsCOMPtr<nsIURI> uri;
      NS_NewURI(getter_AddRefs(uri), tk->mIdent, nsnull, mBaseURL);
      if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
        // Set a null value on failure.  Most failure cases should be
        // NS_ERROR_MALFORMED_URI.
        nsCSSValue::URL *url =
          new nsCSSValue::URL(uri, tk->mIdent.get(), mSheetURL);
        if (!url || !url->mString) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          delete url;
          return PR_FALSE;
        }
        aValue.SetURLValue(url);
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

PRInt32 CSSParserImpl::ParseChoice(nsresult& aErrorCode, nsCSSValue aValues[],
                                   const nsCSSProperty aPropIDs[], PRInt32 aNumIDs)
{
  PRInt32 found = 0;
  SetParsingCompoundProperty(PR_TRUE);

  PRInt32 loop;
  for (loop = 0; loop < aNumIDs; loop++) {
    // Try each property parser in order
    PRInt32 hadFound = found;
    PRInt32 index;
    for (index = 0; index < aNumIDs; index++) {
      PRInt32 bit = 1 << index;
      if ((found & bit) == 0) {
        if (ParseSingleValueProperty(aErrorCode, aValues[index], aPropIDs[index])) {
          found |= bit;
        }
      }
    }
    if (found == hadFound) {  // found nothing new
      break;
    }
  }
  if (0 < found) {
    if (1 == found) { // only first property
      if (eCSSUnit_Inherit == aValues[0].GetUnit()) { // one inherit, all inherit
        for (loop = 1; loop < aNumIDs; loop++) {
          aValues[loop].SetInheritValue();
        }
        found = ((1 << aNumIDs) - 1);
      }
      else if (eCSSUnit_Initial == aValues[0].GetUnit()) { // one initial, all initial
        for (loop = 1; loop < aNumIDs; loop++) {
          aValues[loop].SetInitialValue();
        }
        found = ((1 << aNumIDs) - 1);
      }
    }
    else {  // more than one value, verify no inherits or initials
      for (loop = 0; loop < aNumIDs; loop++) {
        if (eCSSUnit_Inherit == aValues[loop].GetUnit()) {
          found = -1;
          break;
        }
        else if (eCSSUnit_Initial == aValues[loop].GetUnit()) {
          found = -1;
          break;
        }
      }
    }
  }
  SetParsingCompoundProperty(PR_FALSE);
  return found;
}

void
CSSParserImpl::AppendValue(nsCSSProperty aPropID,
                           const nsCSSValue& aValue)
{
  NS_ASSERTION(0 <= aPropID && aPropID < eCSSProperty_COUNT_no_shorthands,
               "property out of range");
  NS_ASSERTION(nsCSSProps::kTypeTable[aPropID] == eCSSType_Value,
               nsPrintfCString(64, "type error (property=\'%s\')",
                             nsCSSProps::GetStringValue(aPropID).get()).get());
  nsCSSValue& storage =
      *NS_STATIC_CAST(nsCSSValue*, mTempData.PropertyAt(aPropID));
  storage = aValue;
  mTempData.SetPropertyBit(aPropID);
}

/**
 * Parse a "box" property. Box properties have 1 to 4 values. When less
 * than 4 values are provided a standard mapping is used to replicate
 * existing values. 
 */
PRBool CSSParserImpl::ParseBoxProperties(nsresult& aErrorCode,
                                         nsCSSRect& aResult,
                                         const nsCSSProperty aPropIDs[])
{
  // Get up to four values for the property
  PRInt32 count = 0;
  PRInt32 index;
  nsCSSRect result;
  for (index = 0; index < 4; index++) {
    if (! ParseSingleValueProperty(aErrorCode,
                                   result.*(nsCSSRect::sides[index]),
                                   aPropIDs[index])) {
      break;
    }
    count++;
  }
  if ((count == 0) || (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE))) {
    return PR_FALSE;
  }

  if (1 < count) { // verify no more than single inherit or initial
    for (index = 0; index < 4; index++) {
      nsCSSUnit unit = (result.*(nsCSSRect::sides[index])).GetUnit();
      if (eCSSUnit_Inherit == unit || eCSSUnit_Initial == unit) {
        return PR_FALSE;
      }
    }
  }

  // Provide missing values by replicating some of the values found
  switch (count) {
    case 1: // Make right == top
      result.mRight = result.mTop;
    case 2: // Make bottom == top
      result.mBottom = result.mTop;
    case 3: // Make left == right
      result.mLeft = result.mRight;
  }

  for (index = 0; index < 4; index++) {
    mTempData.SetPropertyBit(aPropIDs[index]);
  }
  aResult = result;
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseDirectionalBoxProperty(nsresult& aErrorCode,
                                                  nsCSSProperty aProperty,
                                                  PRInt32 aSourceType)
{
  const nsCSSProperty* subprops = nsCSSProps::SubpropertyEntryFor(aProperty);
  NS_ASSERTION(subprops[3] == eCSSProperty_UNKNOWN,
               "not box property with physical vs. logical cascading");
  nsCSSValue value;
  if (!ParseSingleValueProperty(aErrorCode, value, subprops[0]) ||
      !ExpectEndProperty(aErrorCode, PR_TRUE))
    return PR_FALSE;

  AppendValue(subprops[0], value);
  nsCSSValue typeVal(aSourceType, eCSSUnit_Enumerated);
  AppendValue(subprops[1], typeVal);
  AppendValue(subprops[2], typeVal);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseProperty(nsresult& aErrorCode,
                                    nsCSSProperty aPropID)
{
  PRBool handledCSSWide = PR_FALSE;
  PRBool wideOK = ParseCSSWideKeyword(aErrorCode, aPropID, &handledCSSWide);
  if (handledCSSWide) {
    return wideOK;
  }

  switch (aPropID) {  // handle shorthand or multiple properties
  case eCSSProperty_background:
    return ParseBackground(aErrorCode);
  case eCSSProperty_background_position:
    return ParseBackgroundPosition(aErrorCode);
  /* RetroZilla (card 169): mask shorthand */
  case eCSSProperty_mask:
    return ParseMask(aErrorCode);
  case eCSSProperty_border:
    return ParseBorderSide(aErrorCode, kBorderTopIDs, PR_TRUE);
  case eCSSProperty_border_color:
    return ParseBorderColor(aErrorCode);
  case eCSSProperty_border_spacing:
    return ParseBorderSpacing(aErrorCode);
  case eCSSProperty_border_style:
    return ParseBorderStyle(aErrorCode);
  case eCSSProperty_border_bottom:
    return ParseBorderSide(aErrorCode, kBorderBottomIDs, PR_FALSE);
  case eCSSProperty_border_left:
    return ParseBorderSide(aErrorCode, kBorderLeftIDs, PR_FALSE);
  case eCSSProperty_border_right:
    return ParseBorderSide(aErrorCode, kBorderRightIDs, PR_FALSE);
  case eCSSProperty_border_top:
    return ParseBorderSide(aErrorCode, kBorderTopIDs, PR_FALSE);
  case eCSSProperty_border_bottom_colors:
    return ParseBorderColors(aErrorCode,
                             &mTempData.mMargin.mBorderColors.mBottom,
                             aPropID);
  case eCSSProperty_border_left_colors:
    return ParseBorderColors(aErrorCode,
                             &mTempData.mMargin.mBorderColors.mLeft,
                             aPropID);
  case eCSSProperty_border_right_colors:
    return ParseBorderColors(aErrorCode,
                             &mTempData.mMargin.mBorderColors.mRight,
                             aPropID);
  case eCSSProperty_border_top_colors:
    return ParseBorderColors(aErrorCode,
                             &mTempData.mMargin.mBorderColors.mTop,
                             aPropID);
  case eCSSProperty_border_width:
    return ParseBorderWidth(aErrorCode);
  case eCSSProperty__moz_border_radius:
    return ParseBorderRadius(aErrorCode);
  case eCSSProperty__moz_outline_radius:
    return ParseOutlineRadius(aErrorCode);
  case eCSSProperty_clip:
    return ParseRect(mTempData.mDisplay.mClip, aErrorCode,
                     eCSSProperty_clip);
  case eCSSProperty_content:
    return ParseContent(aErrorCode);
  case eCSSProperty_counter_increment:
    return ParseCounterData(aErrorCode, &mTempData.mContent.mCounterIncrement,
                            aPropID);
  case eCSSProperty_counter_reset:
    return ParseCounterData(aErrorCode, &mTempData.mContent.mCounterReset,
                            aPropID);
  case eCSSProperty_cue:
    return ParseCue(aErrorCode);
  case eCSSProperty_cursor:
    return ParseCursor(aErrorCode);
  case eCSSProperty_font:
    return ParseFont(aErrorCode);
  case eCSSProperty_image_region:
    return ParseRect(mTempData.mList.mImageRegion, aErrorCode,
                     eCSSProperty_image_region);
  case eCSSProperty_list_style:
    return ParseListStyle(aErrorCode);
  case eCSSProperty_margin:
    return ParseMargin(aErrorCode);
  case eCSSProperty_margin_end:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_margin_end,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_margin_left:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_margin_left,
                                       NS_BOXPROP_SOURCE_PHYSICAL);
  case eCSSProperty_margin_right:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_margin_right,
                                       NS_BOXPROP_SOURCE_PHYSICAL);
  case eCSSProperty_margin_start:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_margin_start,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_outline:
    return ParseOutline(aErrorCode);
  case eCSSProperty_overflow:
    return ParseOverflow(aErrorCode);
  case eCSSProperty_padding:
    return ParsePadding(aErrorCode);
  case eCSSProperty_padding_end:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_padding_end,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_padding_left:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_padding_left,
                                       NS_BOXPROP_SOURCE_PHYSICAL);
  case eCSSProperty_padding_right:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_padding_right,
                                       NS_BOXPROP_SOURCE_PHYSICAL);
  case eCSSProperty_padding_start:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_padding_start,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_pause:
    return ParsePause(aErrorCode);
  case eCSSProperty_quotes:
    return ParseQuotes(aErrorCode);
  case eCSSProperty_size:
    return ParseSize(aErrorCode);
  case eCSSProperty_text_shadow:
    return ParseTextShadow(aErrorCode);

  /* RetroZilla: CSS Grid properties (card 030) */
  case eCSSProperty_grid_template_columns:
  case eCSSProperty_grid_template_rows:
  case eCSSProperty_grid_auto_rows:
  case eCSSProperty_grid_auto_columns:
    return ParseGridTrackList(aErrorCode, aPropID);
  case eCSSProperty_grid_auto_flow:
    return ParseGridAutoFlow(aErrorCode, aPropID);
  case eCSSProperty_grid_column:
  case eCSSProperty_grid_row:
    return ParseGridLineList(aErrorCode, aPropID);
  /* RetroZilla: grid placement longhands (pref-gated) */
  case eCSSProperty_grid_column_start:
  case eCSSProperty_grid_column_end:
  case eCSSProperty_grid_row_start:
  case eCSSProperty_grid_row_end:
    return ParseGridLineLonghand(aErrorCode, aPropID);
  case eCSSProperty_gap:
  case eCSSProperty_grid_gap:
    return ParseGridGap(aErrorCode, aPropID);
  /* RetroZilla (card 145): grid-template-areas / grid-area / grid-template */
  case eCSSProperty_grid_template_areas:
    return ParseGridTemplateAreas(aErrorCode, aPropID);
  case eCSSProperty_grid_area:
    return ParseGridArea(aErrorCode, aPropID);
  case eCSSProperty_grid_template:
    return ParseGridTemplate(aErrorCode);
  /* RetroZilla: CSS transform properties (card 035) */
  case eCSSProperty_transform:
    return ParseTransformList(aErrorCode, aPropID);
  case eCSSProperty_transform_origin:
    return ParseTransformOrigin(aErrorCode, aPropID);
  /* RetroZilla (card 170): individual transform properties + container
     shorthand are multi-token values, parsed by dedicated routines */
  case eCSSProperty_translate:
  case eCSSProperty_rotate:
  case eCSSProperty_scale:
    return ParseIndividualTransform(aErrorCode, aPropID);
  case eCSSProperty_container:
    return ParseContainer(aErrorCode);
  /* RetroZilla (card 211): box-shadow */
  case eCSSProperty_box_shadow:
    return ParseBoxShadow(aErrorCode, aPropID);
  /* RetroZilla (card 214): CSS filter */
  case eCSSProperty_filter:
    return ParseFilterList(aErrorCode, aPropID);
  /* RetroZilla: -webkit-line-clamp */
  case eCSSProperty__webkit_line_clamp:
    return ParseWebkitLineClamp(aErrorCode, aPropID);
  /* CSS Animations & Transitions */
  case eCSSProperty_animation_name:
  case eCSSProperty_animation_duration:
  case eCSSProperty_animation_timing_function:
  case eCSSProperty_animation_delay:
  case eCSSProperty_animation_iteration_count:
  case eCSSProperty_animation_direction:
  case eCSSProperty_animation_fill_mode:
  case eCSSProperty_animation_play_state:
  case eCSSProperty_transition_property:
  case eCSSProperty_transition_duration:
  case eCSSProperty_transition_timing_function:
  case eCSSProperty_transition_delay:
    return ParseAnimationOrTransitionList(aErrorCode, aPropID);
  case eCSSProperty_animation:
    return ParseAnimationShorthand(aErrorCode);
  case eCSSProperty_transition:
    return ParseTransitionShorthand(aErrorCode);
  /* RetroZilla (card 036) */
  case eCSSProperty_background_size:
    return ParseBackgroundSize(aErrorCode, aPropID);
  case eCSSProperty_object_fit:
    return ParseObjectFit(aErrorCode, aPropID);
  case eCSSProperty_object_position:
    return ParseObjectPosition(aErrorCode, aPropID);
  /* RetroZilla (card 086): CSS Flexbox shorthands */
  case eCSSProperty_flex:
    return ParseFlex(aErrorCode);
  case eCSSProperty_flex_flow:
    return ParseFlexFlow(aErrorCode);
  case eCSSProperty_columns:
    return ParseColumns(aErrorCode);
  case eCSSProperty_row_gap:
  case eCSSProperty_column_gap:
    {
      nsCSSValue value;
      if (ParseVariant(aErrorCode, value, VARIANT_HLP | VARIANT_NORMAL, nsnull) &&
          ExpectEndProperty(aErrorCode, PR_TRUE)) {
        AppendValue(aPropID, value);
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
    }
    return PR_FALSE;
  /* RetroZilla (card 034): aspect-ratio */
  case eCSSProperty_aspect_ratio:
    return ParseAspectRatio(aErrorCode, aPropID);
  /* RetroZilla: RTL-aware CSS logical properties and border-image. */
  case eCSSProperty_margin_inline_start:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_margin_inline_start,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_margin_inline_end:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_margin_inline_end,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_margin_inline:
    return ParseDirectionalLogicalPair(aErrorCode,
                                       eCSSProperty_margin_inline_start,
                                       eCSSProperty_margin_inline_end);
  case eCSSProperty_margin_block:
    return ParseLogicalBoxPair(aErrorCode, eCSSProperty_margin_block_start,
                               eCSSProperty_margin_block_end);
  case eCSSProperty_padding_inline_start:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_padding_inline_start,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_padding_inline_end:
    return ParseDirectionalBoxProperty(aErrorCode, eCSSProperty_padding_inline_end,
                                       NS_BOXPROP_SOURCE_LOGICAL);
  case eCSSProperty_padding_inline:
    return ParseDirectionalLogicalPair(aErrorCode,
                                       eCSSProperty_padding_inline_start,
                                       eCSSProperty_padding_inline_end);
  case eCSSProperty_padding_block:
    return ParseLogicalBoxPair(aErrorCode, eCSSProperty_padding_block_start,
                               eCSSProperty_padding_block_end);
  case eCSSProperty_inset:
    {
      // top-right-bottom-left order, like the 'margin' shorthand
      static const nsCSSProperty kInsetIDs[] = {
        eCSSProperty_inset_block_start,
        eCSSProperty_inset_inline_end,
        eCSSProperty_inset_block_end,
        eCSSProperty_inset_inline_start
      };
      if (!ParseBoxProperties(aErrorCode, mTempData.mPosition.mOffset,
                              kInsetIDs)) {
        return PR_FALSE;
      }
      mTempData.mPosition.mOffsetEnd = mTempData.mPosition.mOffset.mRight;
      mTempData.mPosition.mOffsetStart = mTempData.mPosition.mOffset.mLeft;
      mTempData.mPosition.mOffset.mRight.Reset();
      mTempData.mPosition.mOffset.mLeft.Reset();
      return PR_TRUE;
    }
  case eCSSProperty_inset_inline:
    return ParseLogicalBoxPair(aErrorCode, eCSSProperty_inset_inline_start,
                               eCSSProperty_inset_inline_end);
  case eCSSProperty_inset_block:
    return ParseLogicalBoxPair(aErrorCode, eCSSProperty_inset_block_start,
                               eCSSProperty_inset_block_end);
  /* RetroZilla: RTL-aware logical border shorthands */
  case eCSSProperty_border_inline_start:
    {
      static const nsCSSProperty kBorderInlineStartIDs[] = {
        eCSSProperty_border_inline_start_width,
        eCSSProperty_border_inline_start_style,
        eCSSProperty_border_inline_start_color
      };
      return ParseBorderSide(aErrorCode, kBorderInlineStartIDs, PR_FALSE);
    }
  case eCSSProperty_border_inline_end:
    {
      static const nsCSSProperty kBorderInlineEndIDs[] = {
        eCSSProperty_border_inline_end_width,
        eCSSProperty_border_inline_end_style,
        eCSSProperty_border_inline_end_color
      };
      return ParseBorderSide(aErrorCode, kBorderInlineEndIDs, PR_FALSE);
    }
  case eCSSProperty_border_image:
    return ParseBorderImage(aErrorCode);
  case eCSSProperty_border_image_source:
  case eCSSProperty_border_image_slice:
  case eCSSProperty_border_image_width:
  case eCSSProperty_border_image_outset:
  case eCSSProperty_border_image_repeat:
    return ParseBorderImageLonghand(aErrorCode, aPropID);
  case eCSSProperty_border_block_start:
    return ParseBorderSide(aErrorCode, kBorderTopIDs, PR_FALSE);
  case eCSSProperty_border_block_end:
    return ParseBorderSide(aErrorCode, kBorderBottomIDs, PR_FALSE);
  case eCSSProperty_border_inline:
    return ParseBorderSidePair(aErrorCode, kBorderLeftIDs, kBorderRightIDs);
  case eCSSProperty_border_block:
    return ParseBorderSidePair(aErrorCode, kBorderTopIDs, kBorderBottomIDs);
  /* RetroZilla: place-items / place-content / place-self. */
  case eCSSProperty_place_items:
    return ParsePlace(aErrorCode, eCSSProperty_align_items,
                      nsCSSProps::kAlignItemsKTable,
                      eCSSProperty_justify_items,
                      nsCSSProps::kJustifyItemsKTable);
  case eCSSProperty_place_content:
    return ParsePlace(aErrorCode, eCSSProperty_align_content,
                      nsCSSProps::kAlignContentKTable,
                      eCSSProperty_justify_content,
                      nsCSSProps::kJustifyContentKTable);
  case eCSSProperty_place_self:
    return ParsePlace(aErrorCode, eCSSProperty_align_self,
                      nsCSSProps::kAlignSelfKTable,
                      eCSSProperty_justify_self,
                      nsCSSProps::kJustifySelfKTable);

#ifdef MOZ_SVG
  case eCSSProperty_stroke_dasharray:
    return ParseDasharray(aErrorCode);
  case eCSSProperty_marker:
    return ParseMarker(aErrorCode);
  /* RetroZilla: clip-path url()/none plus inset() for HTML elements */
  case eCSSProperty_clip_path:
    return ParseClipPath(aErrorCode, aPropID);
#endif

  // Strip out properties we use internally. These properties are used
  // by compound property parsing routines (e.g. "background-position").
  case eCSSProperty_background_x_position:
  case eCSSProperty_background_y_position:
  case eCSSProperty_margin_end_value:
  case eCSSProperty_margin_left_value:
  case eCSSProperty_margin_right_value:
  case eCSSProperty_margin_start_value:
  case eCSSProperty_margin_left_ltr_source:
  case eCSSProperty_margin_left_rtl_source:
  case eCSSProperty_margin_right_ltr_source:
  case eCSSProperty_margin_right_rtl_source:
  case eCSSProperty_padding_end_value:
  case eCSSProperty_padding_left_value:
  case eCSSProperty_padding_right_value:
  case eCSSProperty_padding_start_value:
  case eCSSProperty_padding_left_ltr_source:
  case eCSSProperty_padding_left_rtl_source:
  case eCSSProperty_padding_right_ltr_source:
  case eCSSProperty_padding_right_rtl_source:
    // The user can't use these
    REPORT_UNEXPECTED(PEInaccessibleProperty);
    return PR_FALSE;

  default:  // must be single property
    {
      nsCSSValue value;
      if (ParseSingleValueProperty(aErrorCode, value, aPropID)) {
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          AppendValue(aPropID, value);
          aErrorCode = NS_OK;
          return PR_TRUE;
        }
        // XXX Report errors?
      }
      // XXX Report errors?
    }
  }
  return PR_FALSE;
}



PRBool CSSParserImpl::ParseSingleValueProperty(nsresult& aErrorCode,
                                               nsCSSValue& aValue,
                                               nsCSSProperty aPropID)
{
  switch (aPropID) {
  case eCSSProperty_UNKNOWN:
  case eCSSProperty_background:
  case eCSSProperty_background_position:
  case eCSSProperty_border:
  case eCSSProperty_border_color:
  case eCSSProperty_border_bottom_colors:
  case eCSSProperty_border_left_colors:
  case eCSSProperty_border_right_colors:
  case eCSSProperty_border_top_colors:
  case eCSSProperty_border_spacing:
  case eCSSProperty_border_style:
  case eCSSProperty_border_bottom:
  case eCSSProperty_border_left:
  case eCSSProperty_border_right:
  case eCSSProperty_border_top:
  case eCSSProperty_border_width:
  case eCSSProperty__moz_border_radius:
  case eCSSProperty_clip:
  case eCSSProperty_content:
  case eCSSProperty_counter_increment:
  case eCSSProperty_counter_reset:
  case eCSSProperty_cue:
  case eCSSProperty_cursor:
  case eCSSProperty_font:
  case eCSSProperty_image_region:
  case eCSSProperty_list_style:
  case eCSSProperty_margin:
  case eCSSProperty_margin_end:
  case eCSSProperty_margin_left:
  case eCSSProperty_margin_right:
  case eCSSProperty_margin_start:
  case eCSSProperty_outline:
  case eCSSProperty__moz_outline_radius:
  case eCSSProperty_overflow:
  case eCSSProperty_padding:
  case eCSSProperty_padding_end:
  case eCSSProperty_padding_left:
  case eCSSProperty_padding_right:
  case eCSSProperty_padding_start:
  case eCSSProperty_pause:
  case eCSSProperty_quotes:
  case eCSSProperty_size:
  case eCSSProperty_text_shadow:
  /* RetroZilla: grid list properties are parsed by ParseProperty directly */
  case eCSSProperty_grid_template_columns:
  case eCSSProperty_grid_template_rows:
  case eCSSProperty_grid_auto_rows:
  case eCSSProperty_grid_auto_columns:
  case eCSSProperty_grid_auto_flow:
  case eCSSProperty_grid_column:
  case eCSSProperty_grid_row:
  case eCSSProperty_grid_column_start:
  case eCSSProperty_grid_column_end:
  case eCSSProperty_grid_row_start:
  case eCSSProperty_grid_row_end:
  case eCSSProperty_object_position:
  case eCSSProperty_gap:
  case eCSSProperty_grid_gap:
  case eCSSProperty_grid_template_areas:
  case eCSSProperty_grid_area:
  case eCSSProperty_grid_template:
  case eCSSProperty_aspect_ratio:
  case eCSSProperty_transform:
  case eCSSProperty_transform_origin:
  case eCSSProperty_filter:
  case eCSSProperty__webkit_line_clamp:
  /* RetroZilla (card 170): individual transforms + container shorthand are
     not single value properties */
  case eCSSProperty_translate:
  case eCSSProperty_rotate:
  case eCSSProperty_scale:
  case eCSSProperty_container:
  case eCSSProperty_flex:
  case eCSSProperty_flex_flow:
  case eCSSProperty_columns:
  /* RetroZilla (card 167): logical/place shorthands are not single-value */
  case eCSSProperty_margin_inline_start:
  case eCSSProperty_margin_inline_end:
  case eCSSProperty_margin_inline:
  case eCSSProperty_margin_block:
  case eCSSProperty_padding_inline_start:
  case eCSSProperty_padding_inline_end:
  case eCSSProperty_padding_inline:
  case eCSSProperty_padding_block:
  case eCSSProperty_inset:
  case eCSSProperty_inset_inline:
  case eCSSProperty_inset_block:
  case eCSSProperty_border_inline_start:
  case eCSSProperty_border_inline_end:
  case eCSSProperty_border_block_start:
  case eCSSProperty_border_block_end:
  case eCSSProperty_border_inline:
  case eCSSProperty_border_block:
  case eCSSProperty_border_image:
  case eCSSProperty_border_image_source:
  case eCSSProperty_border_image_slice:
  case eCSSProperty_border_image_width:
  case eCSSProperty_border_image_outset:
  case eCSSProperty_border_image_repeat:
  case eCSSProperty_place_items:
  case eCSSProperty_place_content:
  case eCSSProperty_place_self:
  case eCSSProperty_box_shadow:
  case eCSSProperty_animation_name:
  case eCSSProperty_animation_duration:
  case eCSSProperty_animation_timing_function:
  case eCSSProperty_animation_delay:
  case eCSSProperty_animation_iteration_count:
  case eCSSProperty_animation_direction:
  case eCSSProperty_animation_fill_mode:
  case eCSSProperty_animation_play_state:
  case eCSSProperty_animation:
  case eCSSProperty_transition_property:
  case eCSSProperty_transition_duration:
  case eCSSProperty_transition_timing_function:
  case eCSSProperty_transition_delay:
  case eCSSProperty_transition:
  case eCSSProperty_COUNT:
#ifdef MOZ_SVG
  case eCSSProperty_stroke_dasharray:
  case eCSSProperty_marker:
  case eCSSProperty_clip_path:
#endif
    NS_ERROR("not a single value property");
    return PR_FALSE;

  /* RetroZilla (card 030): row-gap / column-gap are single values */
  case eCSSProperty_row_gap:
  case eCSSProperty_column_gap:
    return ParseVariant(aErrorCode, aValue, VARIANT_HLP | VARIANT_NORMAL, nsnull);

  case eCSSProperty_margin_left_ltr_source:
  case eCSSProperty_margin_left_rtl_source:
  case eCSSProperty_margin_right_ltr_source:
  case eCSSProperty_margin_right_rtl_source:
  case eCSSProperty_padding_left_ltr_source:
  case eCSSProperty_padding_left_rtl_source:
  case eCSSProperty_padding_right_ltr_source:
  case eCSSProperty_padding_right_rtl_source:
    NS_ERROR("not currently parsed here");
    return PR_FALSE;

  case eCSSProperty_appearance:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kAppearanceKTable);
  case eCSSProperty_azimuth:
    return ParseAzimuth(aErrorCode, aValue);
  case eCSSProperty_background_attachment:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBackgroundAttachmentKTable);
  case eCSSProperty__moz_background_clip:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBackgroundClipKTable);
  case eCSSProperty_background_color:
    return ParseVariant(aErrorCode, aValue, VARIANT_HCK,
                        nsCSSProps::kBackgroundColorKTable);
  case eCSSProperty_background_image:
    return ParseBackgroundImage(aErrorCode, aValue);
  /* RetroZilla (card 169): mask-* longhands */
  case eCSSProperty_mask_image:
    return ParseVariant(aErrorCode, aValue, VARIANT_HUO, nsnull);
  case eCSSProperty_mask_repeat:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBackgroundRepeatKTable);
  case eCSSProperty_mask_position:
    return ParseMaskPosition(aErrorCode, aValue);
  case eCSSProperty_mask_size:
    /* inside the mask shorthand a '/' separates position from size */
    if (IsParsingCompoundProperty()) {
      nsresult sepError = NS_OK;
      if (GetToken(sepError, PR_TRUE) &&
          eCSSToken_Symbol == mToken.mType && mToken.mSymbol == '/') {
        aErrorCode = sepError;
      }
      else {
        UngetToken();
        aErrorCode = sepError;
      }
    }
    return ParseSizeValue(aErrorCode, aValue);
  /* RetroZilla (card 170): container-type / container-name longhands */
  case eCSSProperty_container_type:
  case eCSSProperty_container_name:
    return ParseContainerTypeOrName(aErrorCode, aPropID, aValue);
  case eCSSProperty__moz_background_inline_policy:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBackgroundInlinePolicyKTable);
  case eCSSProperty__moz_background_origin:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBackgroundOriginKTable);
  case eCSSProperty_background_repeat:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBackgroundRepeatKTable);
  case eCSSProperty_background_x_position: // for internal use
  case eCSSProperty_background_y_position: // for internal use
    return ParseVariant(aErrorCode, aValue, VARIANT_HKLP,
                        kBackgroundXYPositionKTable);
  case eCSSProperty_binding:
    return ParseVariant(aErrorCode, aValue, VARIANT_HUO, nsnull);
  case eCSSProperty_border_collapse:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBorderCollapseKTable);
  case eCSSProperty_border_bottom_color:
  case eCSSProperty_border_left_color:
  case eCSSProperty_border_right_color:
  case eCSSProperty_border_top_color:
  case eCSSProperty_border_inline_start_color:
  case eCSSProperty_border_inline_end_color:
    return ParseVariant(aErrorCode, aValue, VARIANT_HCK, 
                        nsCSSProps::kBorderColorKTable);
  case eCSSProperty_border_bottom_style:
  case eCSSProperty_border_left_style:
  case eCSSProperty_border_right_style:
  case eCSSProperty_border_top_style:
  case eCSSProperty_border_inline_start_style:
  case eCSSProperty_border_inline_end_style:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK,
                        nsCSSProps::kBorderStyleKTable);
  case eCSSProperty_border_bottom_width:
  case eCSSProperty_border_left_width:
  case eCSSProperty_border_right_width:
  case eCSSProperty_border_top_width:
  case eCSSProperty_border_inline_start_width:
  case eCSSProperty_border_inline_end_width:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HKL,
                                nsCSSProps::kBorderWidthKTable);
  case eCSSProperty__moz_border_radius_topLeft:
  case eCSSProperty__moz_border_radius_topRight:
  case eCSSProperty__moz_border_radius_bottomRight:
  case eCSSProperty__moz_border_radius_bottomLeft:
    return ParseVariant(aErrorCode, aValue, VARIANT_HLP, nsnull);
  case eCSSProperty__moz_column_count:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_AHI, nsnull);
  case eCSSProperty__moz_column_width:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHL, nsnull);
  case eCSSProperty__moz_column_gap:
    return ParseVariant(aErrorCode, aValue, VARIANT_HLP, nsnull);
  case eCSSProperty__moz_outline_radius_topLeft:
  case eCSSProperty__moz_outline_radius_topRight:
  case eCSSProperty__moz_outline_radius_bottomRight:
  case eCSSProperty__moz_outline_radius_bottomLeft:
    return ParseVariant(aErrorCode, aValue, VARIANT_HLP, nsnull);
  case eCSSProperty_bottom:
  case eCSSProperty_top:
  case eCSSProperty_left:
  case eCSSProperty_right:
  /* RetroZilla (card 167): logical inset longhands (LTR physical mapping) */
  case eCSSProperty_inset_inline_start:
  case eCSSProperty_inset_inline_end:
  case eCSSProperty_inset_block_start:
  case eCSSProperty_inset_block_end:
	  return ParseVariant(aErrorCode, aValue, VARIANT_AHLP, nsnull);
  case eCSSProperty_box_align:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBoxAlignKTable);
  case eCSSProperty_box_direction:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBoxDirectionKTable);
  case eCSSProperty_box_flex:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HN, nsnull);
  case eCSSProperty_box_orient:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBoxOrientKTable);
  case eCSSProperty_box_pack:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBoxPackKTable);
  case eCSSProperty_box_ordinal_group:
    return ParseVariant(aErrorCode, aValue, VARIANT_INTEGER, nsnull);
#ifdef MOZ_SVG
  case eCSSProperty_clip_rule:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kFillRuleKTable);
  case eCSSProperty_dominant_baseline:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK,
                        nsCSSProps::kDominantBaselineKTable);
  case eCSSProperty_fill:
    return ParseVariant(aErrorCode, aValue, VARIANT_HC | VARIANT_NONE | VARIANT_URL,
                        nsnull);
  case eCSSProperty_fill_opacity:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN,
                        nsnull);
  case eCSSProperty_fill_rule:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kFillRuleKTable);
  case eCSSProperty_marker_end:
  case eCSSProperty_marker_mid:
  case eCSSProperty_marker_start:
    return ParseVariant(aErrorCode, aValue, VARIANT_HUO, nsnull);
  case eCSSProperty_pointer_events:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK | VARIANT_AUTO,
                        nsCSSProps::kPointerEventsKTable);
  case eCSSProperty_shape_rendering:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK,
                        nsCSSProps::kShapeRenderingKTable);
  case eCSSProperty_stop_color:
    return ParseVariant(aErrorCode, aValue, VARIANT_HC | VARIANT_NONE,
                        nsnull);
  case eCSSProperty_stop_opacity:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN,
                        nsnull);
  case eCSSProperty_stroke:
    return ParseVariant(aErrorCode, aValue, VARIANT_HC | VARIANT_NONE | VARIANT_URL,
                        nsnull);
  case eCSSProperty_stroke_dashoffset:
    return ParseVariant(aErrorCode, aValue, VARIANT_HLPN,
                        nsnull);
  case eCSSProperty_stroke_linecap:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kStrokeLinecapKTable);
  case eCSSProperty_stroke_linejoin:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kStrokeLinejoinKTable);
  case eCSSProperty_stroke_miterlimit:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HN,
                                nsnull);
  case eCSSProperty_stroke_opacity:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN,
                        nsnull);
  case eCSSProperty_stroke_width:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HLPN,
                        nsnull);
  case eCSSProperty_text_anchor:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kTextAnchorKTable);
  case eCSSProperty_text_rendering:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK,
                        nsCSSProps::kTextRenderingKTable);
#endif
  case eCSSProperty_box_sizing:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kBoxSizingKTable);
  case eCSSProperty_flex_direction:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kFlexDirectionKTable);
  case eCSSProperty_flex_wrap:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kFlexWrapKTable);
  case eCSSProperty_justify_content:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kJustifyContentKTable);
  case eCSSProperty_justify_items:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kJustifyItemsKTable);
  case eCSSProperty_justify_self:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kJustifySelfKTable);
  case eCSSProperty_align_items:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kAlignItemsKTable);
  case eCSSProperty_align_self:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kAlignSelfKTable);
  case eCSSProperty_align_content:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kAlignContentKTable);
  case eCSSProperty_flex_grow:
  case eCSSProperty_flex_shrink:
    return ParsePositiveVariant(aErrorCode, aValue,
                                VARIANT_INHERIT | VARIANT_NUMBER, nsnull);
  case eCSSProperty_flex_basis:
    return ParseIntrinsicSize(aErrorCode, aValue, VARIANT_AHLP);
  case eCSSProperty_order:
    return ParseVariant(aErrorCode, aValue,
                        VARIANT_INHERIT | VARIANT_INTEGER, nsnull);
  case eCSSProperty_height:
  case eCSSProperty_width:
  /* RetroZilla (card 167): logical sizes (LTR physical mapping) */
  case eCSSProperty_inline_size:
  case eCSSProperty_block_size:
    return ParseIntrinsicSize(aErrorCode, aValue, VARIANT_AHLP);
  case eCSSProperty_force_broken_image_icon:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_INTEGER, nsnull);
  case eCSSProperty_caption_side:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK, 
                        nsCSSProps::kCaptionSideKTable);
  case eCSSProperty_clear:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK,
                        nsCSSProps::kClearKTable);
  case eCSSProperty_color:
    return ParseVariant(aErrorCode, aValue, VARIANT_HC, nsnull);
  case eCSSProperty_color_scheme:
    return ParseColorScheme(aErrorCode, aValue);
  case eCSSProperty__webkit_text_fill_color:
    return ParseVariant(aErrorCode, aValue, VARIANT_HCK,
                        nsCSSProps::kBackgroundColorKTable);
  case eCSSProperty_cue_after:
  case eCSSProperty_cue_before:
    return ParseVariant(aErrorCode, aValue, VARIANT_HUO, nsnull);
  case eCSSProperty_direction:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kDirectionKTable);
  case eCSSProperty_display:
    if (ParseVariant(aErrorCode, aValue, VARIANT_HOK, nsCSSProps::kDisplayKTable)) {
			if (aValue.GetUnit() == eCSSUnit_Enumerated) {
				switch (aValue.GetIntValue()) {
					case NS_STYLE_DISPLAY_MARKER:        // bug 2055
					case NS_STYLE_DISPLAY_RUN_IN:		 // bug 2056
					case NS_STYLE_DISPLAY_COMPACT:       // bug 14983
						return PR_FALSE;
					case NS_STYLE_DISPLAY_FLOW_ROOT:
					case NS_STYLE_DISPLAY_INLINE_TABLE:
						if (!nsContentUtils::GetBoolPref("layout.css.unprefixed-modern.enabled", PR_TRUE)) {
							return PR_FALSE;
						}
						break;
				}
			}
      return PR_TRUE;
		}
    return PR_FALSE;
  case eCSSProperty_elevation:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK | VARIANT_ANGLE,
                        nsCSSProps::kElevationKTable);
  case eCSSProperty_empty_cells:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kEmptyCellsKTable);
  case eCSSProperty_float:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK,
                        nsCSSProps::kFloatKTable);
  case eCSSProperty_float_edge:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kFloatEdgeKTable);
  case eCSSProperty_font_family:
    return ParseFamily(aErrorCode, aValue);
  case eCSSProperty_font_size: 
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HKLP,
                                nsCSSProps::kFontSizeKTable);
  case eCSSProperty_font_size_adjust:
    return ParseVariant(aErrorCode, aValue, VARIANT_HON,
                        nsnull);
  case eCSSProperty_font_stretch:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK,
                        nsCSSProps::kFontStretchKTable);
  case eCSSProperty_font_style:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK,
                        nsCSSProps::kFontStyleKTable);
  case eCSSProperty_font_variant:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK,
                        nsCSSProps::kFontVariantKTable);
  case eCSSProperty_font_weight:
    return ParseFontWeight(aErrorCode, aValue);
  case eCSSProperty_letter_spacing:
  case eCSSProperty_word_spacing:
    return ParseVariant(aErrorCode, aValue, VARIANT_HL | VARIANT_NORMAL, nsnull);
  case eCSSProperty_line_height:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HLPN | VARIANT_NORMAL, nsnull);
  case eCSSProperty_list_style_image:
    return ParseVariant(aErrorCode, aValue, VARIANT_HUO, nsnull);
  case eCSSProperty_list_style_position:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK, nsCSSProps::kListStylePositionKTable);
  case eCSSProperty_list_style_type:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK, nsCSSProps::kListStyleKTable);
  case eCSSProperty_margin_bottom:
  case eCSSProperty_margin_end_value: // for internal use
  case eCSSProperty_margin_left_value: // for internal use
  case eCSSProperty_margin_right_value: // for internal use
  case eCSSProperty_margin_start_value: // for internal use
  case eCSSProperty_margin_top:
  case eCSSProperty_margin_block_start:
  case eCSSProperty_margin_block_end:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHLP, nsnull);
  case eCSSProperty_mix_blend_mode:
    return ParseMixBlendMode(aErrorCode, aValue);
  case eCSSProperty_marker_offset:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHL, nsnull);
  case eCSSProperty_marks:
    return ParseMarks(aErrorCode, aValue);
  case eCSSProperty_max_height:
  case eCSSProperty_max_width:
  /* RetroZilla (card 167): logical max sizes (LTR physical mapping) */
  case eCSSProperty_max_inline_size:
  case eCSSProperty_max_block_size:
    return ParseIntrinsicSize(aErrorCode, aValue, VARIANT_HLPO);
  case eCSSProperty_min_height:
  case eCSSProperty_min_width:
  /* RetroZilla (card 167): logical min sizes (LTR physical mapping) */
  case eCSSProperty_min_inline_size:
  case eCSSProperty_min_block_size:
    return ParseIntrinsicSize(aErrorCode, aValue, VARIANT_AHLP);
  case eCSSProperty_opacity:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN, nsnull);
  case eCSSProperty_orphans:
  case eCSSProperty_widows:
    return ParseVariant(aErrorCode, aValue, VARIANT_HI, nsnull);
  case eCSSProperty_outline_color:
    return ParseVariant(aErrorCode, aValue, VARIANT_HCK, 
                        nsCSSProps::kOutlineColorKTable);
  case eCSSProperty_outline_style:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK | VARIANT_AUTO, 
                        nsCSSProps::kOutlineStyleKTable);
  case eCSSProperty_outline_width:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HKL,
                                nsCSSProps::kBorderWidthKTable);
  case eCSSProperty_outline_offset:
    return ParseVariant(aErrorCode, aValue, VARIANT_HL, nsnull);
  case eCSSProperty_overflow_x:
  case eCSSProperty_overflow_y:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK,
                        nsCSSProps::kOverflowSubKTable);
  case eCSSProperty_padding_bottom:
  case eCSSProperty_padding_end_value: // for internal use
  case eCSSProperty_padding_left_value: // for internal use
  case eCSSProperty_padding_right_value: // for internal use
  case eCSSProperty_padding_start_value: // for internal use
  case eCSSProperty_padding_top:
  case eCSSProperty_padding_block_start:
  case eCSSProperty_padding_block_end:
    return ParsePositiveVariant(aErrorCode, aValue, VARIANT_HLP, nsnull);
  case eCSSProperty_page:
    return ParseVariant(aErrorCode, aValue, VARIANT_AUTO | VARIANT_IDENTIFIER, nsnull);
  case eCSSProperty_page_break_after:
  case eCSSProperty_page_break_before:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK, 
                        nsCSSProps::kPageBreakKTable);
  case eCSSProperty_page_break_inside:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK, 
                        nsCSSProps::kPageBreakInsideKTable);
  case eCSSProperty_pause_after:
  case eCSSProperty_pause_before:
    return ParseVariant(aErrorCode, aValue, VARIANT_HTP, nsnull);
  case eCSSProperty_pitch:
    return ParseVariant(aErrorCode, aValue, VARIANT_HKF, nsCSSProps::kPitchKTable);
  case eCSSProperty_pitch_range:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN, nsnull);
  case eCSSProperty_position:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK, nsCSSProps::kPositionKTable);
  case eCSSProperty_richness:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN, nsnull);
  case eCSSProperty_speak:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK | VARIANT_NONE,
                        nsCSSProps::kSpeakKTable);
  case eCSSProperty_speak_header:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kSpeakHeaderKTable);
  case eCSSProperty_speak_numeral:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kSpeakNumeralKTable);
  case eCSSProperty_speak_punctuation:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kSpeakPunctuationKTable);
  case eCSSProperty_speech_rate:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN | VARIANT_KEYWORD,
                        nsCSSProps::kSpeechRateKTable);
  case eCSSProperty_stress:
    return ParseVariant(aErrorCode, aValue, VARIANT_HN, nsnull);
  case eCSSProperty_table_layout:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK,
                        nsCSSProps::kTableLayoutKTable);
  case eCSSProperty_text_align:
    // When we support aligning on a string, we can parse text-align
    // as a string....
    return ParseVariant(aErrorCode, aValue, VARIANT_HK /* | VARIANT_STRING */,
                        nsCSSProps::kTextAlignKTable);
  case eCSSProperty_text_decoration:
    return ParseTextDecoration(aErrorCode, aValue);
  case eCSSProperty_text_indent:
    return ParseVariant(aErrorCode, aValue, VARIANT_HLP, nsnull);
  case eCSSProperty_text_transform:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK,
                        nsCSSProps::kTextTransformKTable);
  case eCSSProperty_unicode_bidi:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK,
                        nsCSSProps::kUnicodeBidiKTable);
  case eCSSProperty_user_focus:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK | VARIANT_NONE,
                        nsCSSProps::kUserFocusKTable);
  case eCSSProperty_user_input:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHK | VARIANT_NONE,
                        nsCSSProps::kUserInputKTable);
  case eCSSProperty_user_modify:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kUserModifyKTable);
  case eCSSProperty_user_select:
    return ParseVariant(aErrorCode, aValue, VARIANT_HOK,
                        nsCSSProps::kUserSelectKTable);
  case eCSSProperty_vertical_align:
    return ParseVariant(aErrorCode, aValue, VARIANT_HKLP,
                        nsCSSProps::kVerticalAlignKTable);
  case eCSSProperty_visibility:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK, 
                        nsCSSProps::kVisibilityKTable);
  case eCSSProperty_voice_family:
    return ParseFamily(aErrorCode, aValue);
  case eCSSProperty_volume:
    return ParseVariant(aErrorCode, aValue, VARIANT_HPN | VARIANT_KEYWORD,
                        nsCSSProps::kVolumeKTable);
  case eCSSProperty_white_space:
    return ParseVariant(aErrorCode, aValue, VARIANT_HMK,
                        nsCSSProps::kWhitespaceKTable);
  case eCSSProperty_word_break:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kWordBreakKTable);
  case eCSSProperty_overflow_wrap:
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kOverflowWrapKTable);
  case eCSSProperty_text_overflow:
    if (!nsContentUtils::GetBoolPref("layout.css.text-overflow.enabled", PR_TRUE)) {
      return PR_FALSE;
    }
    return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                        nsCSSProps::kTextOverflowKTable);
  case eCSSProperty_z_index:
    return ParseVariant(aErrorCode, aValue, VARIANT_AHI, nsnull);
  }
  // explicitly do NOT have a default case to let the compiler
  // help find missing properties
  return PR_FALSE;
}





#define VARIANT_CONTENT (VARIANT_STRING | VARIANT_URL | VARIANT_COUNTER | VARIANT_ATTR | \
                         VARIANT_KEYWORD)
PRBool CSSParserImpl::ParseContent(nsresult& aErrorCode)
{
  // XXX Rewrite to make it look more like ParseCursor or ParseCounterData?
  nsCSSValue  value;
  if (ParseVariant(aErrorCode, value,
                   VARIANT_CONTENT | VARIANT_INHERIT | VARIANT_NORMAL |
                     VARIANT_NONE, 
                   nsCSSProps::kContentKTable)) {
    nsCSSValueList* listHead = new nsCSSValueList();
    nsCSSValueList* list = listHead;
    if (nsnull == list) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    list->mValue = value;

    while (nsnull != list) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        mTempData.SetPropertyBit(eCSSProperty_content);
        mTempData.mContent.mContent = listHead;
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
      if (eCSSUnit_Inherit == value.GetUnit() ||
          eCSSUnit_Initial == value.GetUnit() ||
          eCSSUnit_Normal == value.GetUnit() ||
          eCSSUnit_None == value.GetUnit()) {
        // This only matters the first time through the loop.
        return PR_FALSE;
      }
      if (ParseVariant(aErrorCode, value, VARIANT_CONTENT, nsCSSProps::kContentKTable)) {
        list->mNext = new nsCSSValueList();
        list = list->mNext;
        if (nsnull != list) {
          list->mValue = value;
        }
        else {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        }
      }
      else {
        break;
      }
    }
    delete listHead;
  }
  return PR_FALSE;
}

struct SingleCounterPropValue {
  char str[13];
  nsCSSUnit unit;
};

PRBool CSSParserImpl::ParseCounterData(nsresult& aErrorCode,
                                       nsCSSCounterData** aResult,
                                       nsCSSProperty aPropID)
{
  nsString* ident = NextIdent(aErrorCode);
  if (nsnull == ident) {
    return PR_FALSE;
  }
  static const SingleCounterPropValue singleValues[] = {
    { "none", eCSSUnit_None },
    { "inherit", eCSSUnit_Inherit },
    { "-moz-initial", eCSSUnit_Initial }
  };
  for (const SingleCounterPropValue *sv = singleValues,
           *sv_end = singleValues + NS_ARRAY_LENGTH(singleValues);
       sv != sv_end; ++sv) {
    if (ident->LowerCaseEqualsLiteral(sv->str)) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        nsCSSCounterData* dataHead = new nsCSSCounterData();
        if (!dataHead) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          return PR_FALSE;
        }
        dataHead->mCounter = nsCSSValue(sv->unit);
        *aResult = dataHead;
        mTempData.SetPropertyBit(aPropID);
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  }
  UngetToken(); // undo NextIdent

  nsCSSCounterData* dataHead = nsnull;
  nsCSSCounterData **next = &dataHead;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE) || mToken.mType != eCSSToken_Ident) {
      break;
    }
    nsCSSCounterData *data = *next = new nsCSSCounterData();
    if (!data) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      break;
    }
    next = &data->mNext;
    data->mCounter.SetStringValue(mToken.mIdent, eCSSUnit_String);
    if (GetToken(aErrorCode, PR_TRUE)) {
      if (eCSSToken_Number == mToken.mType && mToken.mIntegerValid) {
        data->mValue.SetIntValue(mToken.mInteger, eCSSUnit_Integer);
      } else {
        UngetToken();
      }
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      mTempData.SetPropertyBit(aPropID);
      *aResult = dataHead;
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
  }
  delete dataHead;
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseCue(nsresult& aErrorCode)
{
  nsCSSValue before;
  if (ParseSingleValueProperty(aErrorCode, before, eCSSProperty_cue_before)) {
    if (eCSSUnit_URL == before.GetUnit()) {
      nsCSSValue after;
      if (ParseSingleValueProperty(aErrorCode, after, eCSSProperty_cue_after)) {
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          AppendValue(eCSSProperty_cue_before, before);
          AppendValue(eCSSProperty_cue_after, after);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      AppendValue(eCSSProperty_cue_before, before);
      AppendValue(eCSSProperty_cue_after, before);
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseCursor(nsresult& aErrorCode)
{
  nsCSSValueList *list = nsnull;
  for (nsCSSValueList **curp = &list, *cur; ; curp = &cur->mNext) {
    cur = *curp = new nsCSSValueList();
    if (!cur) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      break;
    }
    if (!ParseVariant(aErrorCode, cur->mValue,
                      (cur == list) ? VARIANT_AHUK : VARIANT_AUK,
                      nsCSSProps::kCursorKTable)) {
      break;
    }
    /* RetroZilla: the unprefixed CSS3 UI cursors (grab, grabbing, zoom-in,
       zoom-out) are gated by a pref so they can be disabled wholesale.
       ParseVariant stores the mapped style value, not the keyword enum. */
    if (eCSSUnit_Enumerated == cur->mValue.GetUnit() &&
        !nsContentUtils::GetBoolPref("layout.css.unprefixed-cursors.enabled",
                                     PR_TRUE)) {
      PRInt32 kw = cur->mValue.GetIntValue();
      if (NS_STYLE_CURSOR_GRAB == kw || NS_STYLE_CURSOR_GRABBING == kw ||
          NS_STYLE_CURSOR_MOZ_ZOOM_IN == kw ||
          NS_STYLE_CURSOR_MOZ_ZOOM_OUT == kw) {
        break;
      }
    }
    if (cur->mValue.GetUnit() != eCSSUnit_URL) {
      if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
        break;
      }
      // Only success case here, since having the failure case at the
      // end allows more sharing of code.
      mTempData.SetPropertyBit(eCSSProperty_cursor);
      mTempData.mUserInterface.mCursor = list;
      aErrorCode = NS_OK;
      return PR_TRUE;
    } 
    // We have a URL, so make a value array with three values.
    nsRefPtr<nsCSSValue::Array> val = nsCSSValue::Array::Create(3);
    if (!val) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      break;
    }
    val->Item(0) = cur->mValue;
    cur->mValue.SetArrayValue(val, eCSSUnit_Array);

    // Parse optional x and y position of cursor hotspot (css3-ui).
    if (ParseVariant(aErrorCode, val->Item(1), VARIANT_NUMBER, nsnull)) {
      // If we have one number, we must have two.
      if (!ParseVariant(aErrorCode, val->Item(2), VARIANT_NUMBER, nsnull)) {
        break;
      }
    }

    if (!ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
      break;
    }
  }
  // Have failure case at the end so we can |break| to get to it.
  delete list;
  return PR_FALSE;
}


PRBool CSSParserImpl::ParseFont(nsresult& aErrorCode)
{
  static const nsCSSProperty fontIDs[] = {
    eCSSProperty_font_style,
    eCSSProperty_font_variant,
    eCSSProperty_font_weight
  };

  nsCSSValue  family;
  if (ParseVariant(aErrorCode, family, VARIANT_HK, nsCSSProps::kFontKTable)) {
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      if (eCSSUnit_Inherit == family.GetUnit()) {
        AppendValue(eCSSProperty_font_family, family);
        AppendValue(eCSSProperty_font_style, family);
        AppendValue(eCSSProperty_font_variant, family);
        AppendValue(eCSSProperty_font_weight, family);
        AppendValue(eCSSProperty_font_size, family);
        AppendValue(eCSSProperty_line_height, family);
        AppendValue(eCSSProperty_font_stretch, family);
        AppendValue(eCSSProperty_font_size_adjust, family);
      }
      else {
        AppendValue(eCSSProperty_font_family, family);  // keyword value overrides everything else
        nsCSSValue empty;
        // XXXbz this is actually _clearing_ the values for the following
        // properties in mTempData, but setting the bit for them.  We need that
        // because we want to clear out the values in mData when all is said
        // and done.  See the code in TransferTempData that handles this.  The
        // end result is that mData always has its property bits set like it
        // should, but mTempData can, in fact, have bits set for properties
        // that are not set...
        AppendValue(eCSSProperty_font_style, empty);
        AppendValue(eCSSProperty_font_variant, empty);
        AppendValue(eCSSProperty_font_weight, empty);
        AppendValue(eCSSProperty_font_size, empty);
        AppendValue(eCSSProperty_line_height, empty);
        AppendValue(eCSSProperty_font_stretch, empty);
        AppendValue(eCSSProperty_font_size_adjust, empty);
      }
      return PR_TRUE;
    }
    return PR_FALSE;
  }

  // Get optional font-style, font-variant and font-weight (in any order)
  const PRInt32 numProps = 3;
  nsCSSValue  values[numProps];
  PRInt32 found = ParseChoice(aErrorCode, values, fontIDs, numProps);
  if ((found < 0) || (eCSSUnit_Inherit == values[0].GetUnit()) || 
      (eCSSUnit_Initial == values[0].GetUnit())) { // illegal data
    return PR_FALSE;
  }
  if ((found & 1) == 0) {
    // Provide default font-style
    values[0].SetNormalValue();
  }
  if ((found & 2) == 0) {
    // Provide default font-variant
    values[1].SetNormalValue();
  }
  if ((found & 4) == 0) {
    // Provide default font-weight
    values[2].SetNormalValue();
  }

  // Get mandatory font-size
  nsCSSValue  size;
  if (! ParseVariant(aErrorCode, size, VARIANT_KEYWORD | VARIANT_LP, nsCSSProps::kFontSizeKTable)) {
    return PR_FALSE;
  }

  // Get optional "/" line-height
  nsCSSValue  lineHeight;
  if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
    if (! ParsePositiveVariant(aErrorCode, lineHeight,
                               VARIANT_NUMBER | VARIANT_LP | VARIANT_NORMAL,
                               nsnull)) {
      return PR_FALSE;
    }
  }
  else {
    lineHeight.SetNormalValue();
  }

  // Get final mandatory font-family
  if (ParseFamily(aErrorCode, family)) {
    if ((eCSSUnit_Inherit != family.GetUnit()) && (eCSSUnit_Initial != family.GetUnit()) &&
        ExpectEndProperty(aErrorCode, PR_TRUE)) {
      AppendValue(eCSSProperty_font_family, family);
      AppendValue(eCSSProperty_font_style, values[0]);
      AppendValue(eCSSProperty_font_variant, values[1]);
      AppendValue(eCSSProperty_font_weight, values[2]);
      AppendValue(eCSSProperty_font_size, size);
      AppendValue(eCSSProperty_line_height, lineHeight);
      AppendValue(eCSSProperty_font_stretch, nsCSSValue(eCSSUnit_Normal));
      AppendValue(eCSSProperty_font_size_adjust, nsCSSValue(eCSSUnit_None));
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseFontWeight(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ParseVariant(aErrorCode, aValue, VARIANT_HMKI, nsCSSProps::kFontWeightKTable)) {
    if (eCSSUnit_Integer == aValue.GetUnit()) { // ensure unit value
      PRInt32 intValue = aValue.GetIntValue();
      if ((100 <= intValue) &&
          (intValue <= 900) &&
          (0 == (intValue % 100))) {
        return PR_TRUE;
      } else {
        UngetToken();
        return PR_FALSE;
      }
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseFamily(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsCSSToken* tk = &mToken;
  nsAutoString family;
  PRBool firstOne = PR_TRUE;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Ident == tk->mType) {
      if (firstOne) {
        nsCSSKeyword keyword = nsCSSKeywords::LookupKeyword(tk->mIdent);
        if (keyword == eCSSKeyword_inherit) {
          aValue.SetInheritValue();
          return PR_TRUE;
        }
        else if (keyword == eCSSKeyword__moz_initial ||
                 keyword == eCSSKeyword_initial) {
          aValue.SetInitialValue();
          return PR_TRUE;
        }
      }
      else {
        family.Append(PRUnichar(','));
      }
      family.Append(tk->mIdent);
      for (;;) {
        if (!GetToken(aErrorCode, PR_FALSE)) {
          break;
        }
        if (eCSSToken_Ident == tk->mType) {
          family.Append(tk->mIdent);
        } else if (eCSSToken_WhiteSpace == tk->mType) {
          // Lookahead one token and drop whitespace if we ending the
          // font name.
          if (!GetToken(aErrorCode, PR_TRUE)) {
            break;
          }
          if (eCSSToken_Ident != tk->mType) {
            UngetToken();
            break;
          }
          UngetToken();
          family.Append(PRUnichar(' '));
        } else {
          UngetToken();
          break;
        }
      }
      firstOne = PR_FALSE;
    } else if (eCSSToken_String == tk->mType) {
      if (!firstOne) {
        family.Append(PRUnichar(','));
      }
      family.Append(tk->mSymbol); // replace the quotes
      family.Append(tk->mIdent); // XXX What if it had escaped quotes?
      family.Append(tk->mSymbol);
      firstOne = PR_FALSE;
    } else if (eCSSToken_Symbol == tk->mType) {
      if (',' != tk->mSymbol) {
        UngetToken();
        break;
      }
    } else {
      UngetToken();
      break;
    }
  }
  if (family.IsEmpty()) {
    return PR_FALSE;
  }
  aValue.SetStringValue(family, eCSSUnit_String);
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseListStyle(nsresult& aErrorCode)
{
  const PRInt32 numProps = 3;
  static const nsCSSProperty listStyleIDs[] = {
    eCSSProperty_list_style_type,
    eCSSProperty_list_style_position,
    eCSSProperty_list_style_image
  };

  nsCSSValue  values[numProps];
  PRInt32 index;
  PRInt32 found = ParseChoice(aErrorCode, values, listStyleIDs, numProps);
  if ((found < 1) || (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE))) {
    return PR_FALSE;
  }

  // Provide default values
  if ((found & 1) == 0) {
    values[0].SetIntValue(NS_STYLE_LIST_STYLE_DISC, eCSSUnit_Enumerated);
  }
  if ((found & 2) == 0) {
    values[1].SetIntValue(NS_STYLE_LIST_STYLE_POSITION_OUTSIDE, eCSSUnit_Enumerated);
  }
  if ((found & 4) == 0) {
    values[2].SetNoneValue();
  }

  for (index = 0; index < numProps; index++) {
    AppendValue(listStyleIDs[index], values[index]);
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseMargin(nsresult& aErrorCode)
{
  static const nsCSSProperty kMarginSideIDs[] = {
    eCSSProperty_margin_top,
    eCSSProperty_margin_right_value,
    eCSSProperty_margin_bottom,
    eCSSProperty_margin_left_value
  };
  // do this now, in case 4 values weren't specified
  mTempData.SetPropertyBit(eCSSProperty_margin_left_ltr_source);
  mTempData.SetPropertyBit(eCSSProperty_margin_left_rtl_source);
  mTempData.SetPropertyBit(eCSSProperty_margin_right_ltr_source);
  mTempData.SetPropertyBit(eCSSProperty_margin_right_rtl_source);
  mTempData.mMargin.mMarginLeftLTRSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  mTempData.mMargin.mMarginLeftRTLSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  mTempData.mMargin.mMarginRightLTRSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  mTempData.mMargin.mMarginRightRTLSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  return ParseBoxProperties(aErrorCode, mTempData.mMargin.mMargin,
                            kMarginSideIDs);
}

PRBool CSSParserImpl::ParseMarks(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ParseVariant(aErrorCode, aValue, VARIANT_HOK, nsCSSProps::kPageMarksKTable)) {
    if (eCSSUnit_Enumerated == aValue.GetUnit()) {
      if (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE)) {
        nsCSSValue  second;
        if (ParseEnum(aErrorCode, second, nsCSSProps::kPageMarksKTable)) {
          aValue.SetIntValue(aValue.GetIntValue() | second.GetIntValue(), eCSSUnit_Enumerated);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseOutline(nsresult& aErrorCode)
{
  const PRInt32 numProps = 3;
  static const nsCSSProperty kOutlineIDs[] = {
    eCSSProperty_outline_color,
    eCSSProperty_outline_style,
    eCSSProperty_outline_width
  };

  nsCSSValue  values[numProps];
  PRInt32 found = ParseChoice(aErrorCode, values, kOutlineIDs, numProps);
  if ((found < 1) || (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE))) {
    return PR_FALSE;
  }

  // Provide default values
  if ((found & 1) == 0) {
    values[0].SetIntValue(NS_STYLE_COLOR_INVERT, eCSSUnit_Enumerated);
  }
  if ((found & 2) == 0) {
    values[1].SetNoneValue();
  }
  if ((found & 4) == 0) {
    values[2].SetIntValue(NS_STYLE_BORDER_WIDTH_MEDIUM, eCSSUnit_Enumerated);
  }

  PRInt32 index;
  for (index = 0; index < numProps; index++) {
    AppendValue(kOutlineIDs[index], values[index]);
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseOverflow(nsresult& aErrorCode)
{
  nsCSSValue overflow;
  if (!ParseVariant(aErrorCode, overflow, VARIANT_AHK,
                   nsCSSProps::kOverflowKTable) ||
      !ExpectEndProperty(aErrorCode, PR_TRUE))
    return PR_FALSE;

  nsCSSValue overflowX(overflow);
  nsCSSValue overflowY(overflow);
  if (eCSSUnit_Enumerated == overflow.GetUnit())
    switch(overflow.GetIntValue()) {
      case NS_STYLE_OVERFLOW_SCROLLBARS_HORIZONTAL:
        overflowX.SetIntValue(NS_STYLE_OVERFLOW_SCROLL, eCSSUnit_Enumerated);
        overflowY.SetIntValue(NS_STYLE_OVERFLOW_HIDDEN, eCSSUnit_Enumerated);
        break;
      case NS_STYLE_OVERFLOW_SCROLLBARS_VERTICAL:
        overflowX.SetIntValue(NS_STYLE_OVERFLOW_HIDDEN, eCSSUnit_Enumerated);
        overflowY.SetIntValue(NS_STYLE_OVERFLOW_SCROLL, eCSSUnit_Enumerated);
        break;
    }
  AppendValue(eCSSProperty_overflow_x, overflowX);
  AppendValue(eCSSProperty_overflow_y, overflowY);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool CSSParserImpl::ParsePadding(nsresult& aErrorCode)
{
  static const nsCSSProperty kPaddingSideIDs[] = {
    eCSSProperty_padding_top,
    eCSSProperty_padding_right_value,
    eCSSProperty_padding_bottom,
    eCSSProperty_padding_left_value
  };
  // do this now, in case 4 values weren't specified
  mTempData.SetPropertyBit(eCSSProperty_padding_left_ltr_source);
  mTempData.SetPropertyBit(eCSSProperty_padding_left_rtl_source);
  mTempData.SetPropertyBit(eCSSProperty_padding_right_ltr_source);
  mTempData.SetPropertyBit(eCSSProperty_padding_right_rtl_source);
  mTempData.mMargin.mPaddingLeftLTRSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  mTempData.mMargin.mPaddingLeftRTLSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  mTempData.mMargin.mPaddingRightLTRSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  mTempData.mMargin.mPaddingRightRTLSource.SetIntValue(NS_BOXPROP_SOURCE_PHYSICAL, eCSSUnit_Enumerated);
  return ParseBoxProperties(aErrorCode, mTempData.mMargin.mPadding,
                            kPaddingSideIDs);
}

PRBool CSSParserImpl::ParsePause(nsresult& aErrorCode)
{
  nsCSSValue  before;
  if (ParseSingleValueProperty(aErrorCode, before, eCSSProperty_pause_before)) {
    if (eCSSUnit_Inherit != before.GetUnit() && eCSSUnit_Initial != before.GetUnit()) {
      nsCSSValue after;
      if (ParseSingleValueProperty(aErrorCode, after, eCSSProperty_pause_after)) {
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          AppendValue(eCSSProperty_pause_before, before);
          AppendValue(eCSSProperty_pause_after, after);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      AppendValue(eCSSProperty_pause_before, before);
      AppendValue(eCSSProperty_pause_after, before);
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseQuotes(nsresult& aErrorCode)
{
  nsCSSValue  open;
  if (ParseVariant(aErrorCode, open, VARIANT_HOS, nsnull)) {
    if (eCSSUnit_String == open.GetUnit()) {
      nsCSSQuotes* quotesHead = new nsCSSQuotes();
      nsCSSQuotes* quotes = quotesHead;
      if (nsnull == quotes) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      quotes->mOpen = open;
      while (nsnull != quotes) {
        // get mandatory close
        if (ParseVariant(aErrorCode, quotes->mClose, VARIANT_STRING, nsnull)) {
          if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
            mTempData.SetPropertyBit(eCSSProperty_quotes);
            mTempData.mContent.mQuotes = quotesHead;
            aErrorCode = NS_OK;
            return PR_TRUE;
          }
          // look for another open
          if (ParseVariant(aErrorCode, open, VARIANT_STRING, nsnull)) {
            quotes->mNext = new nsCSSQuotes();
            quotes = quotes->mNext;
            if (nsnull != quotes) {
              quotes->mOpen = open;
              continue;
            }
            aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          }
        }
        break;
      }
      delete quotesHead;
      return PR_FALSE;
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      nsCSSQuotes* quotesHead = new nsCSSQuotes();
      quotesHead->mOpen = open;
      mTempData.mContent.mQuotes = quotesHead;
      mTempData.SetPropertyBit(eCSSProperty_quotes);
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseSize(nsresult& aErrorCode)
{
  nsCSSValue width;
  if (ParseVariant(aErrorCode, width, VARIANT_AHKL, nsCSSProps::kPageSizeKTable)) {
    if (width.IsLengthUnit()) {
      nsCSSValue  height;
      if (ParseVariant(aErrorCode, height, VARIANT_LENGTH, nsnull)) {
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          mTempData.mPage.mSize.mXValue = width;
          mTempData.mPage.mSize.mYValue = height;
          mTempData.SetPropertyBit(eCSSProperty_size);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      mTempData.mPage.mSize.SetBothValuesTo(width);
      mTempData.SetPropertyBit(eCSSProperty_size);
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseTextDecoration(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ParseVariant(aErrorCode, aValue, VARIANT_HOK, nsCSSProps::kTextDecorationKTable)) {
    if (eCSSUnit_Enumerated == aValue.GetUnit()) {  // look for more keywords
      PRInt32 intValue = aValue.GetIntValue();
      nsCSSValue  keyword;
      PRInt32 index;
      for (index = 0; index < 3; index++) {
        if (ParseEnum(aErrorCode, keyword, nsCSSProps::kTextDecorationKTable)) {
          intValue |= keyword.GetIntValue();
        }
        else {
          break;
        }
      }
      aValue.SetIntValue(intValue, eCSSUnit_Enumerated);
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseTextShadow(nsresult& aErrorCode)
{
  nsCSSValue  value;
  if (ParseVariant(aErrorCode, value, VARIANT_HC | VARIANT_LENGTH | VARIANT_NONE, nsnull)) {
    nsCSSUnit unit = value.GetUnit();
    if ((eCSSUnit_Color == unit) || (eCSSUnit_String == unit) || value.IsLengthUnit()) {
      nsCSSShadow*  shadowHead = new nsCSSShadow();
      nsCSSShadow*  shadow = shadowHead;
      if (nsnull == shadow) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      while (nsnull != shadow) {
        PRBool  haveColor = PR_FALSE;
        if (value.IsLengthUnit()) {
          shadow->mXOffset = value;
        }
        else {
          haveColor = PR_TRUE;
          shadow->mColor = value;
          if (ParseVariant(aErrorCode, value, VARIANT_LENGTH, nsnull)) {
            shadow->mXOffset = value;
          }
          else {
            break;
          }
        }
        if (ParseVariant(aErrorCode, value, VARIANT_LENGTH, nsnull)) {
          shadow->mYOffset = value;
        }
        else {
          break;
        }
        if (ParseVariant(aErrorCode, value, VARIANT_LENGTH, nsnull)) {
          shadow->mRadius = value;
        } // optional
        if (PR_FALSE == haveColor) {
          if (ParseVariant(aErrorCode, value, VARIANT_COLOR, nsnull)) {
            shadow->mColor = value;
          }
        }
        if (ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
          shadow->mNext = new nsCSSShadow();
          shadow = shadow->mNext;
          if (nsnull == shadow) {
            aErrorCode = NS_ERROR_OUT_OF_MEMORY;
            break;
          }
          if (PR_FALSE == ParseVariant(aErrorCode, value, VARIANT_COLOR | VARIANT_LENGTH, nsnull)) {
            break;
          }
        }
        else {
          if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
            mTempData.SetPropertyBit(eCSSProperty_text_shadow);
            mTempData.mText.mTextShadow = shadowHead;
            aErrorCode = NS_OK;
            return PR_TRUE;
          }
          break;
        }
      }
      delete shadowHead;
      return PR_FALSE;
    }
    // value is inherit or none
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      nsCSSShadow* shadowHead = new nsCSSShadow();
      shadowHead->mXOffset = value;
      mTempData.SetPropertyBit(eCSSProperty_text_shadow);
      mTempData.mText.mTextShadow = shadowHead;
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

#ifdef MOZ_SVG
PRBool CSSParserImpl::ParseDasharray(nsresult& aErrorCode)
{
  nsCSSValue value;
  if (ParseVariant(aErrorCode, value, VARIANT_HLPN | VARIANT_NONE, nsnull)) {
    nsCSSValueList *listHead = new nsCSSValueList;
    nsCSSValueList *list = listHead;
    if (!list) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }

    list->mValue = value;

    for (;;) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        mTempData.SetPropertyBit(eCSSProperty_stroke_dasharray);
        mTempData.mSVG.mStrokeDasharray = listHead;
        aErrorCode = NS_OK;
        return PR_TRUE;
      }

      if (eCSSUnit_Inherit == value.GetUnit() ||
          eCSSUnit_Initial == value.GetUnit() ||
          eCSSUnit_None    == value.GetUnit())
        break;

      if (!ExpectSymbol(aErrorCode, ',', PR_TRUE))
        break;

      if (!ParseVariant(aErrorCode, value,
                        VARIANT_LENGTH | VARIANT_PERCENT | VARIANT_NUMBER,
                        nsnull))
        break;

      list->mNext = new nsCSSValueList;
      list = list->mNext;
      if (list)
        list->mValue = value;
      else {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        break;
      }
    }
    delete listHead;
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseMarker(nsresult& aErrorCode)
{
  nsCSSValue marker;
  if (ParseSingleValueProperty(aErrorCode, marker, eCSSProperty_marker_end)) {
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      AppendValue(eCSSProperty_marker_end, marker);
      AppendValue(eCSSProperty_marker_mid, marker);
      AppendValue(eCSSProperty_marker_start, marker);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}
#endif


/* RetroZilla (card 167): parse a 1-2 value logical box-pair shorthand
   (margin-inline, margin-block, padding-inline, padding-block,
   inset-inline, inset-block).  One value sets both edges; 'inherit'
   applies to both edges and may not be combined with a second value. */
PRBool CSSParserImpl::ParseLogicalBoxPair(nsresult& aErrorCode,
                                           nsCSSProperty aStartProp,
                                           nsCSSProperty aEndProp)
{
  nsCSSValue start, end;
  if (!ParseSingleValueProperty(aErrorCode, start, aStartProp)) {
    return PR_FALSE;
  }
  if (eCSSUnit_Inherit == start.GetUnit()) {
    if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    AppendValue(aStartProp, start);
    AppendValue(aEndProp, start);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  if (!ParseSingleValueProperty(aErrorCode, end, aEndProp)) {
    end = start;
  }
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  AppendValue(aStartProp, start);
  AppendValue(aEndProp, end);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 167): parse a logical border pair shorthand
   (border-inline, border-block) which sets both physical sides to the
   same width/style/color values, like ParseBorderSide but for two sides. */
PRBool CSSParserImpl::ParseBorderSidePair(nsresult& aErrorCode,
                                           const nsCSSProperty aPropIDsA[],
                                           const nsCSSProperty aPropIDsB[])
{
  const PRInt32 numProps = 3;
  nsCSSValue values[numProps];

  PRInt32 found = ParseChoice(aErrorCode, values, aPropIDsA, numProps);
  if ((found < 1) || (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE))) {
    return PR_FALSE;
  }

  // Provide default values, same defaults as ParseBorderSide
  if ((found & 1) == 0) { // Provide default border-width
    values[0].SetIntValue(NS_STYLE_BORDER_WIDTH_MEDIUM, eCSSUnit_Enumerated);
  }
  if ((found & 2) == 0) { // Provide default border-style
    values[1].SetNoneValue();
  }
  if ((found & 4) == 0) { // text color will be used
    values[2].SetIntValue(NS_STYLE_COLOR_MOZ_USE_TEXT_COLOR, eCSSUnit_Enumerated);
  }

  PRInt32 index;
  for (index = 0; index < numProps; index++) {
    AppendValue(aPropIDsA[index], values[index]);
    AppendValue(aPropIDsB[index], values[index]);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 167): parse the place-items / place-content / place-self
   shorthands.  Two values set align-* then justify-*; a single value sets
   align-* and copies to justify-* (translated through the keyword, since the
   align and justify keyword tables use different enum values); 'inherit'
   applies to both. */
PRBool CSSParserImpl::ParsePlace(nsresult& aErrorCode,
                                 nsCSSProperty aAlignProp,
                                 const PRInt32 aAlignKTable[],
                                 nsCSSProperty aJustifyProp,
                                 const PRInt32 aJustifyKTable[])
{
  nsCSSValue alignVal, justifyVal;
  PRBool haveJustify = PR_FALSE;
  if (!ParseVariant(aErrorCode, alignVal, VARIANT_HK, aAlignKTable)) {
    return PR_FALSE;
  }
  if (eCSSUnit_Inherit == alignVal.GetUnit()) {
    if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    AppendValue(aAlignProp, alignVal);
    AppendValue(aJustifyProp, alignVal);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  if (ParseVariant(aErrorCode, justifyVal, VARIANT_HK, aJustifyKTable)) {
    haveJustify = PR_TRUE;
  } else if (eCSSUnit_Enumerated == alignVal.GetUnit()) {
    /* one-value form: copy the align value across, but translate it through
       the keyword so the stored enum is valid in the justify keyword table */
    nsCSSKeyword kw = nsCSSProps::ValueToKeywordEnum(alignVal.GetIntValue(),
                                                     aAlignKTable);
    PRInt32 jval = 0;
    if (kw != eCSSKeyword_UNKNOWN &&
        nsCSSProps::FindKeyword(kw, aJustifyKTable, jval)) {
      justifyVal.SetIntValue(jval, eCSSUnit_Enumerated);
      haveJustify = PR_TRUE;
    }
  }
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  AppendValue(aAlignProp, alignVal);
  if (haveJustify) {
    AppendValue(aJustifyProp, justifyVal);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}


#endif /* RZ_CSS_PARSER_GRID_TU */
