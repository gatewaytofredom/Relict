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
#ifndef nsCSSParserInternal_h___
#define nsCSSParserInternal_h___

#include "nsICSSParser.h"
#include "nsDOMError.h"
#include "nsCSSProps.h"
#include "nsCSSKeywords.h"
#include "nsCSSScanner.h"
#include "nsICSSLoader.h"
#include "nsICSSStyleRule.h"
#include "nsICSSImportRule.h"
#include "nsCSSRules.h"
#include "nsICSSNameSpaceRule.h"
#include "nsIUnicharInputStream.h"
#include "nsICSSStyleSheet.h"
#include "nsCSSDeclaration.h"
#include "nsStyleConsts.h"
#include "nsIURL.h"
#include "nsNetUtil.h"
#include "nsCOMPtr.h"
#include "nsString.h"
#include "nsReadableUtils.h"
#include "nsUnicharUtils.h"
#include "nsIAtom.h"
#include "nsVoidArray.h"
#include "nsISupportsArray.h"
#include "nsCOMArray.h"
#include "nsColor.h"
#include "nsStyleConsts.h"
#include "nsLayoutAtoms.h"
#include "nsCSSPseudoClasses.h"
#include "nsCSSPseudoElements.h"
#include "nsCSSAnonBoxes.h"
#include "nsINameSpaceManager.h"
#include "nsXMLNameSpaceMap.h"
#include "nsThemeConstants.h"
#include "nsContentErrors.h"
#include "nsUnitConversion.h"
#include "nsPrintfCString.h"
#include "nsIMediaList.h"
#include "nsILookAndFeel.h"
#include "nsRZUserFontSet.h"

#include "prprf.h"
#include "math.h"

//----------------------------------------------------------------------

/* RetroZilla (card 173): implemented in nsCSSRules.cpp */
nsresult NS_NewCSSFontFaceRule(nsICSSRule** aInstancePtrResult,
                               const nsAString& aFamily,
                               const nsAString& aSrc,
                               const nsAString& aWeight,
                               const nsAString& aStyle);

// Your basic top-down recursive descent style parser
class CSSParserImpl : public nsICSSParser,
                      public nsICSSParser_MOZILLA_1_8_BRANCH {
public:
  CSSParserImpl();
  virtual ~CSSParserImpl();

  NS_DECL_ISUPPORTS

  NS_IMETHOD SetStyleSheet(nsICSSStyleSheet* aSheet);

  NS_IMETHOD SetCaseSensitive(PRBool aCaseSensitive);

  NS_IMETHOD SetQuirkMode(PRBool aQuirkMode);

#ifdef  MOZ_SVG
  NS_IMETHOD SetSVGMode(PRBool aSVGMode);
#endif

  NS_IMETHOD SetChildLoader(nsICSSLoader* aChildLoader);

  // RetroZilla: parse a standalone selector list (querySelector support)
  nsresult ParseSelectorStringImpl(const nsAString& aSelectorString,
                                   PRBool aCaseSensitive,
                                   PRBool aQuirkMode,
                                   void** aSelectorList);

  // nsICSSParser_MOZILLA_1_8_BRANCH
  NS_IMETHOD Parse(nsIUnicharInputStream* aInput,
                   nsIURI*                aSheetURI,
                   nsIURI*                aBaseURI,
                   PRUint32               aLineNumber,
                   PRBool                 aAllowUnsafeRules,
                   nsICSSStyleSheet*&     aResult);

  NS_IMETHOD Parse(nsIUnicharInputStream* aInput,
                   nsIURI*                aSheetURI,
                   nsIURI*                aBaseURI,
                   PRUint32               aLineNumber,
                   nsICSSStyleSheet*&     aResult);

  NS_IMETHOD ParseStyleAttribute(const nsAString&  aAttributeValue,
                                 nsIURI*           aDocURL,
                                 nsIURI*           aBaseURL,
                                 nsICSSStyleRule** aResult);
  
  NS_IMETHOD ParseAndAppendDeclaration(const nsAString&  aBuffer,
                                       nsIURI*           aSheetURL,
                                       nsIURI*           aBaseURL,
                                       nsCSSDeclaration* aDeclaration,
                                       PRBool            aParseOnlyOneDecl,
                                       PRBool*           aChanged,
                                       PRBool            aClearOldDecl);

  NS_IMETHOD ParseRule(const nsAString&   aRule,
                       nsIURI*            aSheetURL,
                       nsIURI*            aBaseURL,
                       nsISupportsArray** aResult);

  NS_IMETHOD ParseProperty(const nsCSSProperty aPropID,
                           const nsAString& aPropValue,
                           nsIURI* aSheetURL,
                           nsIURI* aBaseURL,
                           nsCSSDeclaration* aDeclaration,
                           PRBool* aChanged);

  NS_IMETHOD ParseMediaList(const nsSubstring& aBuffer,
                            nsIURI* aURL, // for error reporting
                            PRUint32 aLineNumber, // for error reporting
                            nsMediaList* aMediaList,
                            PRBool aHTMLMode);

  NS_IMETHOD ParseColorString(const nsSubstring& aBuffer,
                              nsIURI* aURL, // for error reporting
                              PRUint32 aLineNumber, // for error reporting
                              PRBool aHandleAlphaColors,
                              nscolor* aColor);

  void AppendRule(nsICSSRule* aRule);

protected:
  nsresult InitScanner(nsIUnicharInputStream* aInput, nsIURI* aSheetURI,
                       PRUint32 aLineNumber, nsIURI* aBaseURI);
  // the caller must hold on to aBuffer until parsing is done
  nsresult InitScanner(const nsAString& aBuffer, nsIURI* aSheetURI,
                       PRUint32 aLineNumber, nsIURI* aBaseURI);
  nsresult ReleaseScanner(void);

  nsresult DoParseMediaList(const nsSubstring& aBuffer,
                            nsIURI* aURL, // for error reporting
                            PRUint32 aLineNumber, // for error reporting
                            nsMediaList* aMediaList);

  PRBool GetToken(nsresult& aErrorCode, PRBool aSkipWS);
  PRBool GetURLToken(nsresult& aErrorCode, PRBool aSkipWS);
  void UngetToken();

  PRBool ExpectSymbol(nsresult& aErrorCode, PRUnichar aSymbol, PRBool aSkipWS);
  PRBool ExpectEndProperty(nsresult& aErrorCode, PRBool aSkipWS);
  nsString* NextIdent(nsresult& aErrorCode);
  void SkipUntil(nsresult& aErrorCode, PRUnichar aStopSymbol);
  void SkipRuleSet(nsresult& aErrorCode);
  PRBool SkipAtRule(nsresult& aErrorCode);
  PRBool SkipDeclaration(nsresult& aErrorCode, PRBool aCheckForBraces);
  PRBool GetNonCloseParenToken(nsresult& aErrorCode, PRBool aSkipWS);

  PRBool PushGroup(nsICSSGroupRule* aRule);
  void PopGroup(void);

  PRBool ParseRuleSet(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseAtRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseCharsetRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseImportRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool GatherURL(nsresult& aErrorCode, nsString& aURL);
  PRBool GatherMedia(nsresult& aErrorCode, nsMediaList* aMedia,
                     PRUnichar aStopSymbol);
  PRBool ProcessImport(nsresult& aErrorCode,
                       const nsString& aURLSpec,
                       nsMediaList* aMedia,
                       RuleAppendFunc aAppendFunc,
                       void* aProcessData);
  PRBool ParseGroupRule(nsresult& aErrorCode, nsICSSGroupRule* aRule, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseMediaRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseMozDocumentRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseNameSpaceRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ProcessNameSpace(nsresult& aErrorCode, const nsString& aPrefix, 
                          const nsString& aURLSpec, RuleAppendFunc aAppendFunc,
                          void* aProcessData);
  PRBool ParseFontFaceRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseSupportsRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData);
  PRBool ParseLayerRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData);
  PRBool ParsePageRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aProcessData);
  PRBool ParseKeyframesRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData);

  enum nsSelectorParsingStatus {
    // we have parsed a selector and we saw a token that cannot be part of a selector:
    eSelectorParsingStatus_Done,
    // we should continue parsing the selector:
    eSelectorParsingStatus_Continue,
    // same as "Done" but we did not find a selector:
    eSelectorParsingStatus_Empty,
    // we saw an unexpected token or token value,
    // or we saw end-of-file with an unfinished selector:
    eSelectorParsingStatus_Error 
  };
  nsSelectorParsingStatus ParseIDSelector(PRInt32&       aDataMask,
                                          nsCSSSelector& aSelector,
                                          nsresult&      aErrorCode);

  nsSelectorParsingStatus ParseClassSelector(PRInt32&       aDataMask,
                                             nsCSSSelector& aSelector,
                                             nsresult&      aErrorCode);

  nsSelectorParsingStatus ParsePseudoSelector(PRInt32&       aDataMask,
                                              nsCSSSelector& aSelector,
                                              nsresult&      aErrorCode,
                                              PRBool         aIsNegated);

  nsSelectorParsingStatus ParseAttributeSelector(PRInt32&       aDataMask,
                                                 nsCSSSelector& aSelector,
                                                 nsresult&      aErrorCode);

  nsSelectorParsingStatus ParseTypeOrUniversalSelector(PRInt32&       aDataMask,
                                                       nsCSSSelector& aSelector,
                                                       nsresult&      aErrorCode,
                                                       PRBool         aIsNegated);

  nsSelectorParsingStatus ParseLangSelector(nsCSSSelector& aSelector,
                                            nsresult&      aErrorCode);

  nsSelectorParsingStatus ParseNegatedSimpleSelector(PRInt32&       aDataMask,
                                                     nsCSSSelector& aSelector,
                                                     nsresult&      aErrorCode);

  nsSelectorParsingStatus ParseInnerSelectorList(nsresult&           aErrorCode,
                                                 nsCSSSelectorList*& aOutList,
                                                 PRBool              aAllowRelative);

  nsSelectorParsingStatus ParseNotSelectorList(PRInt32&       aDataMask,
                                               nsCSSSelector& aSelector,
                                               nsresult&      aErrorCode);

  nsSelectorParsingStatus ParseHasSelectorList(PRInt32&       aDataMask,
                                               nsCSSSelector& aSelector,
                                               nsresult&      aErrorCode);

  nsSelectorParsingStatus ParseSelector(nsresult&      aErrorCode,
                                        nsCSSSelector& aSelectorResult);

  PRBool ParseSelectorList(nsresult& aErrorCode, nsCSSSelectorList*& aListHead);
  PRBool ParseSelectorGroup(nsresult& aErrorCode, nsCSSSelectorList*& aListHead);
  nsCSSDeclaration* ParseDeclarationBlock(nsresult& aErrorCode,
                                           PRBool aCheckForBraces,
                                           const nsVoidArray* aParentSels = nsnull,
                                           nsCOMArray<nsICSSRule>* aNestedRules = nsnull);
  void ParseNestedRuleString(const nsAString& aRuleText,
                             PRUint32 aLineNum,
                             PRBool aIsAtRule,
                             RuleAppendFunc aAppendFunc,
                             void* aData);
  PRBool ParseDeclaration(nsresult& aErrorCode,
                          nsCSSDeclaration* aDeclaration,
                          PRBool aCheckForBraces,
                          PRBool aMustCallValueAppended,
                          PRBool* aChanged);
  // After a parse error parsing |aPropID|, clear the data in
  // |mTempData|.
  void ClearTempData(nsCSSProperty aPropID);
  // After a successful parse of |aPropID|, transfer data from
  // |mTempData| to |mData|.  Set |*aChanged| to true if something
  // changed, but leave it unmodified otherwise.  If aMustCallValueAppended
  // is false, will not call ValueAppended on aDeclaration if the property
  // is already set in it.
  void TransferTempData(nsCSSDeclaration* aDeclaration,
                        nsCSSProperty aPropID, PRBool aIsImportant,
                        PRBool aMustCallValueAppended,
                        PRBool* aChanged);
  void DoTransferTempData(nsCSSDeclaration* aDeclaration,
                          nsCSSProperty aPropID, PRBool aIsImportant,
                          PRBool aMustCallValueAppended,
                          PRBool* aChanged);
  PRBool ParseProperty(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseSingleValueProperty(nsresult& aErrorCode, nsCSSValue& aValue, 
                                  nsCSSProperty aPropID);

#ifdef MOZ_XUL
  PRBool ParseTreePseudoElement(nsresult& aErrorCode, nsCSSSelector& aSelector);
#endif

  // Property specific parsing routines
  PRBool ParseAzimuth(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseFlex(nsresult& aErrorCode);
  PRBool ParseFlexFlow(nsresult& aErrorCode);
  PRBool ParseColumns(nsresult& aErrorCode);
  PRBool ParseBackground(nsresult& aErrorCode);
  PRBool ParseBackgroundPosition(nsresult& aErrorCode);
  /* RetroZilla: modern background syntax helpers (slash size, multi-layer
     comma lists, 3/4-value edge-offset positions) */
  PRBool ParseBackgroundLayerPosition(nsresult& aErrorCode,
                                      nsCSSValue& aX, nsCSSValue& aY);
  PRBool ParseBackgroundLayerSize(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseBorderColor(nsresult& aErrorCode);
  PRBool ParseBorderColors(nsresult& aErrorCode,
                           nsCSSValueList** aResult,
                           nsCSSProperty aProperty);
  PRBool ParseBorderSpacing(nsresult& aErrorCode);
  PRBool ParseBorderSide(nsresult& aErrorCode,
                         const nsCSSProperty aPropIDs[],
                         PRBool aSetAllSides);
  PRBool ParseBorderStyle(nsresult& aErrorCode);
  PRBool ParseBorderWidth(nsresult& aErrorCode);
  PRBool ParseBorderRadius(nsresult& aErrorCode);
  PRBool ParseOutlineRadius(nsresult& aErrorCode);
  // for 'clip' and '-moz-image-region'
  PRBool ParseRect(nsCSSRect& aRect, nsresult& aErrorCode,
                   nsCSSProperty aPropID);
  PRBool DoParseRect(nsCSSRect& aRect, nsresult& aErrorCode);
  PRBool ParseContent(nsresult& aErrorCode);
  PRBool ParseCounterData(nsresult& aErrorCode,
                          nsCSSCounterData** aResult,
                          nsCSSProperty aPropID);
  PRBool ParseCue(nsresult& aErrorCode);
  PRBool ParseCursor(nsresult& aErrorCode);
  PRBool ParseFont(nsresult& aErrorCode);
  PRBool ParseFontWeight(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseFamily(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseListStyle(nsresult& aErrorCode);
  PRBool ParseMargin(nsresult& aErrorCode);
  PRBool ParseMarks(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseOutline(nsresult& aErrorCode);
  PRBool ParseOverflow(nsresult& aErrorCode);
  PRBool ParsePadding(nsresult& aErrorCode);
  PRBool ParsePause(nsresult& aErrorCode);
  PRBool ParseQuotes(nsresult& aErrorCode);
  PRBool ParseSize(nsresult& aErrorCode);
  PRBool ParseTextDecoration(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseTextShadow(nsresult& aErrorCode);

#ifdef MOZ_SVG
  PRBool ParseDasharray(nsresult& aErrorCode);
  PRBool ParseMarker(nsresult& aErrorCode);
#endif

  // Reused utility parsing routines
  void AppendValue(nsCSSProperty aPropID, const nsCSSValue& aValue);
  /* RetroZilla: CSS Grid parsing (card 030; implementations live in
     nsCSSParserGrid.cpp) */
  PRBool ParseGridListItem(nsresult& aErrorCode, nsCSSValue& aValue,
                           PRBool aLineMode);
  PRBool ParseGridList(nsresult& aErrorCode, nsCSSValue& aValue,
                       PRBool aLineMode);
  PRBool ParseGridTrackList(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseGridLineList(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseGridGap(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla (card 145): minmax() / grid-template-areas / grid-area /
     grid-template shorthand */
  PRBool ParseGridRepeat(nsresult& aErrorCode, nsVoidArray& aItems);
  PRBool ParseGridMinmax(nsresult& aErrorCode, nsVoidArray& aItems);
  PRBool ParseGridTemplateAreas(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseGridArea(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseGridTemplate(nsresult& aErrorCode);
  PRBool ParseGridAutoFlow(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla: grid placement longhands (grid-column/row-start/end);
     pref-gated, implemented in nsCSSParserGrid.cpp */
  PRBool ParseGridLineLonghand(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla: object-position (aligns object-fit images); pref-gated */
  PRBool ParseObjectPosition(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla: clip-path, extended with inset() for HTML elements */
  PRBool ParseClipPath(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla (card 035): transform / transform-origin */
  PRBool ParseTransformList(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseTransformOrigin(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla (card 036): gradients, background-size, object-fit */
  PRBool ParseBackgroundImage(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseSingleBackgroundImage(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseGradientValue(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseBackgroundSize(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseObjectFit(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla (card 169): mask shorthand + mask-position longhand */
  PRBool ParseMask(nsresult& aErrorCode);
  PRBool ParseMaskPosition(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseSizeValue(nsresult& aErrorCode, nsCSSValue& aValue);
  /* RetroZilla (card 170): individual transforms (translate/rotate/scale),
     container-type / container-name / container, @container rules */
  PRBool ParseIndividualTransform(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseBoxShadow(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseTimingFunctionValue(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseSingleAnimItem(nsresult& aErrorCode, nsCSSProperty aPropID, nsCSSValue& aVal);
  PRBool ParseAnimationOrTransitionList(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseAnimationShorthand(nsresult& aErrorCode);
  PRBool ParseTransitionShorthand(nsresult& aErrorCode);
  /* RetroZilla (card 214): CSS filter */
  PRBool ParseFilterList(nsresult& aErrorCode, nsCSSProperty aPropID);
  /* RetroZilla: -webkit-line-clamp */
  PRBool ParseWebkitLineClamp(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseContainerTypeOrName(nsresult& aErrorCode, nsCSSProperty aPropID,
                                  nsCSSValue& aValue);
  PRBool ParseContainer(nsresult& aErrorCode);
  PRBool ParseContainerRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc,
                            void* aProcessData);
  /* RetroZilla (card 034 / 144): min()/max()/clamp()/calc() and aspect-ratio */
  PRBool ParseMathFunction(nsresult& aErrorCode, nsCSSValue& aValue,
                           PRInt32 aDepth = 0);
  PRBool ParseMathSum(nsresult& aErrorCode, nsCSSValue& aValue, PRInt32 aDepth);
  PRBool ParseMathProduct(nsresult& aErrorCode, nsCSSValue& aValue, PRInt32 aDepth);
  PRBool ParseMathValue(nsresult& aErrorCode, nsCSSValue& aValue, PRInt32 aDepth);
  PRBool ParseAspectRatio(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseBoxProperties(nsresult& aErrorCode, nsCSSRect& aResult,
                            const nsCSSProperty aPropIDs[]);
  PRBool ParseDirectionalBoxProperty(nsresult& aErrorCode,
                                     nsCSSProperty aProperty,
                                     PRInt32 aSourceType);
  /* RetroZilla (card 167): CSS logical properties + place-* shorthands */
  PRBool ParseLogicalBoxPair(nsresult& aErrorCode,
                             nsCSSProperty aStartProp, nsCSSProperty aEndProp);
  PRBool ParseDirectionalLogicalPair(nsresult& aErrorCode,
                                     nsCSSProperty aStartShorthand,
                                     nsCSSProperty aEndShorthand);
  PRBool ParseMixBlendMode(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseBorderImageSourceValue(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseBorderImageSliceValue(nsresult& aErrorCode, nsCSSValue& aValue,
                                    PRBool aAllowInherit);
  PRBool ParseBorderImageWidthValue(nsresult& aErrorCode, nsCSSValue& aValue,
                                    PRBool aAllowInherit);
  PRBool ParseBorderImageOutsetValue(nsresult& aErrorCode, nsCSSValue& aValue,
                                     PRBool aAllowInherit);
  PRBool ParseBorderImageRepeatValue(nsresult& aErrorCode, nsCSSValue& aValue,
                                     PRBool aAllowInherit);
  PRBool ParseBorderImageLonghand(nsresult& aErrorCode, nsCSSProperty aPropID);
  PRBool ParseBorderImage(nsresult& aErrorCode);
  PRBool ParseBorderSidePair(nsresult& aErrorCode,
                             const nsCSSProperty aPropIDsA[],
                             const nsCSSProperty aPropIDsB[]);
  PRBool SetSinglePropertyCSSWideValue(nsresult& aErrorCode,
                                       nsCSSProperty aPropID,
                                       nsCSSUnit aUnit);
  PRBool ParseCSSWideKeyword(nsresult& aErrorCode,
                             nsCSSProperty aPropID,
                             PRBool* aHandled);
  PRBool ParsePlace(nsresult& aErrorCode,
                    nsCSSProperty aAlignProp, const PRInt32 aAlignKTable[],
                    nsCSSProperty aJustifyProp, const PRInt32 aJustifyKTable[]);
  PRInt32 ParseChoice(nsresult& aErrorCode, nsCSSValue aValues[],
                      const nsCSSProperty aPropIDs[], PRInt32 aNumIDs);
  PRBool ParseColor(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseColorScheme(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseLightDarkColor(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseLightDarkArg(nsresult& aErrorCode, nsCSSValue& aValue);
  // RetroZilla (card 166): color-mix()/oklch()/oklab()/color() (CSS Color 4/5)
  PRBool ParseColorMix(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseColorMixArg(nsresult& aErrorCode, nsCSSValue& aColorVal,
                          float& aPercent, PRBool& aHasPercent);
  PRBool ParseColorFunction(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseColorFunctionComponent(nsresult& aErrorCode, double& aValue);
  PRBool ParseOkColor(nsresult& aErrorCode, nsCSSValue& aValue, PRBool aIsLch);
  PRBool ParseOkNumber(nsresult& aErrorCode, double& aValue, double aPctScale);
  PRBool ParseColorComponent(nsresult& aErrorCode, PRUint8& aComponent,
                             PRInt32& aType, char aStop);
  // ParseHSLColor parses everything starting with the opening '(' up through
  // and including the aStop char.
  PRBool ParseHSLColor(nsresult& aErrorCode, nscolor& aColor, char aStop);
  PRBool ParseHWBColor(nsresult& aErrorCode, nscolor& aColor);
  PRBool ParseRelativeColor(nsresult& aErrorCode, PRInt32 aSpace,
                            nsCSSValue& aValue);
  PRBool ParseRelativeColorTerm(nsresult& aErrorCode, PRInt32 aSpace,
                                float aC0, float aC1, float aC2, float aCA,
                                float aPctScale, PRBool aIsAngle,
                                float& aOut);
  // ParseColorOpacity will enforce that the color ends with a ')' after the opacity
  PRBool ParseColorOpacity(nsresult& aErrorCode, PRUint8& aOpacity);
  PRBool ParseEnum(nsresult& aErrorCode, nsCSSValue& aValue, const PRInt32 aKeywordTable[]);
  PRBool ParseVariant(nsresult& aErrorCode, nsCSSValue& aValue,
                      PRInt32 aVariantMask,
                      const PRInt32 aKeywordTable[]);
  PRBool ParsePositiveVariant(nsresult& aErrorCode, nsCSSValue& aValue, 
                              PRInt32 aVariantMask, 
                              const PRInt32 aKeywordTable[]); 
  PRBool ParseIntrinsicSize(nsresult& aErrorCode, nsCSSValue& aValue,
                            PRInt32 aVariantMask);
  PRBool ParseCounter(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseAttr(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool ParseURL(nsresult& aErrorCode, nsCSSValue& aValue);
  PRBool TranslateDimension(nsresult& aErrorCode, nsCSSValue& aValue, PRInt32 aVariantMask,
                            float aNumber, const nsString& aUnit);

  void SetParsingCompoundProperty(PRBool aBool) {
    NS_ASSERTION(aBool == PR_TRUE || aBool == PR_FALSE, "bad PRBool value");
    mParsingCompoundProperty = aBool;
  }
  PRBool IsParsingCompoundProperty(void) {
    return mParsingCompoundProperty;
  }

  // Current token. The value is valid after calling GetToken
  nsCSSToken mToken;

  // Our scanner.
  nsCSSScanner mScanner;

  // The URI to be used as a base for relative URIs.
  nsCOMPtr<nsIURI> mBaseURL;

  // The URI to be used as an HTTP "Referer" and for error reporting.
  nsCOMPtr<nsIURI> mSheetURL;

  // The sheet we're parsing into
  nsCOMPtr<nsICSSStyleSheet> mSheet;

  // Used for @import rules
  nsICSSLoader* mChildLoader; // not ref counted, it owns us

  // Sheet section we're in.  This is used to enforce correct ordering of the
  // various rule types (eg the fact that a @charset rule must come before
  // anything else).
  enum nsCSSSection { 
    eCSSSection_Charset, 
    eCSSSection_Import, 
    eCSSSection_NameSpace,
    eCSSSection_General 
  };
  nsCSSSection  mSection;

  nsXMLNameSpaceMap *mNameSpaceMap;  // weak, mSheet owns it

  // After an UngetToken is done this flag is true. The next call to
  // GetToken clears the flag.
  PRPackedBool mHavePushBack : 1;

  // True if we are in quirks mode; false in standards or almost standards mode
  PRPackedBool  mNavQuirkMode : 1;
  
  // True if unsafe rules should be allowed
  PRPackedBool mUnsafeRulesEnabled : 1;

#ifdef MOZ_SVG
  // True if we are in SVG mode; false in "normal" CSS
  PRPackedBool  mSVGMode : 1;
#endif

  // True for parsing media lists for HTML attributes, where we have to
  // ignore CSS comments.
  PRPackedBool mHTMLMediaMode : 1;

  // True if ParseColor should handle rgba() and hsla(), which most of
  // Gecko currently doesn't understand.
  PRPackedBool mHandleAlphaColors : 1;

  // True if tagnames and attributes are case-sensitive
  PRPackedBool  mCaseSensitive : 1;

  // This flag is set when parsing a non-box shorthand; it's used to not apply
  // some quirks during shorthand parsing
  PRPackedBool  mParsingCompoundProperty : 1;
  PRPackedBool  mRecordingDeclTokens : 1;
  PRPackedBool  mSawVarFunction : 1;
  PRPackedBool  mParsingHas : 1;
  PRPackedBool  mSawTokenError : 1;

  nsAutoString  mDeclRawValue;
  nsVoidArray   mLayers;
  PRInt32       mCurrentLayerIndex;
  PRInt32       mNestingDepth;
  PRInt32       mLightDarkDepth;
  PRInt32       mColorFuncDepth;
  PRInt32       mDeclParenDepth;
  PRInt32       mDeclBracketDepth;

  PRInt32 RegisterLayer(const nsAString& aName);
  PRBool  GetLayerName(PRInt32 aIndex, nsAString& aOutName);
  void ClearLayers();
  PRBool ReadRawDeclarationValue(nsresult& aErrorCode, PRBool aCheckForBraces,
                                 nsAString& aOutValue, PRBool& aOutImportant);

  // Stack of rule groups; used for @media and such.
  nsCOMArray<nsICSSGroupRule> mGroupStack;

  // During the parsing of a property (which may be a shorthand), the data
  // are stored in |mTempData|.  (It is needed to ensure that parser
  // errors cause the data to be ignored, and to ensure that a
  // non-'!important' declaration does not override an '!important'
  // one.)
  nsCSSExpandedDataBlock mTempData;

  // All data from successfully parsed properties are placed into |mData|.
  nsCSSExpandedDataBlock mData;

#ifdef DEBUG
  PRPackedBool mScannerInited;
#endif
};

/* RetroZilla (card 145): nsCSSParserGrid.cpp is compiled as its own
   translation unit; it defines RZ_CSS_PARSER_GRID_TU and includes this file
   so that it sees the includes and the CSSParserImpl class declaration
   above without recompiling the parser bodies below. */

#ifndef RZ_CSS_PARSER_INTERNAL_SHARED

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

// Flags for ParseVariant method
#define VARIANT_KEYWORD         0x000001  // K
#define VARIANT_LENGTH          0x000002  // L
#define VARIANT_PERCENT         0x000004  // P
#define VARIANT_COLOR           0x000008  // C
#define VARIANT_URL             0x000010  // U
#define VARIANT_NUMBER          0x000020  // N
#define VARIANT_INTEGER         0x000040  // I
#define VARIANT_ANGLE           0x000080  // G
#define VARIANT_FREQUENCY       0x000100  // F
#define VARIANT_TIME            0x000200  // T
#define VARIANT_STRING          0x000400  // S
#define VARIANT_COUNTER         0x000800  // 
#define VARIANT_ATTR            0x001000  //
#define VARIANT_IDENTIFIER      0x002000  // D
#define VARIANT_AUTO            0x010000  // A
#define VARIANT_INHERIT         0x020000  // H
#define VARIANT_NONE            0x040000  // O
#define VARIANT_NORMAL          0x080000  // M

// Common combinations of variants
#define VARIANT_AL   (VARIANT_AUTO | VARIANT_LENGTH)
#define VARIANT_LP   (VARIANT_LENGTH | VARIANT_PERCENT)
#define VARIANT_AH   (VARIANT_AUTO | VARIANT_INHERIT)
#define VARIANT_AHLP (VARIANT_AH | VARIANT_LP)
#define VARIANT_AHI  (VARIANT_AH | VARIANT_INTEGER)
#define VARIANT_AHK  (VARIANT_AH | VARIANT_KEYWORD)
#define VARIANT_AUK  (VARIANT_AUTO | VARIANT_URL | VARIANT_KEYWORD)
#define VARIANT_AHUK (VARIANT_AH | VARIANT_URL | VARIANT_KEYWORD)
#define VARIANT_AHL  (VARIANT_AH | VARIANT_LENGTH)
#define VARIANT_AHKL (VARIANT_AHK | VARIANT_LENGTH)
#define VARIANT_HK   (VARIANT_INHERIT | VARIANT_KEYWORD)
#define VARIANT_HKF  (VARIANT_HK | VARIANT_FREQUENCY)
#define VARIANT_HKL  (VARIANT_HK | VARIANT_LENGTH)
#define VARIANT_HKLP (VARIANT_HK | VARIANT_LP)
#define VARIANT_HL   (VARIANT_INHERIT | VARIANT_LENGTH)
#define VARIANT_HI   (VARIANT_INHERIT | VARIANT_INTEGER)
#define VARIANT_HLP  (VARIANT_HL | VARIANT_PERCENT)
#define VARIANT_HLPN (VARIANT_HLP | VARIANT_NUMBER)
#define VARIANT_HLPO (VARIANT_HLP | VARIANT_NONE)
#define VARIANT_HTP  (VARIANT_INHERIT | VARIANT_TIME | VARIANT_PERCENT)
#define VARIANT_HMK  (VARIANT_HK | VARIANT_NORMAL)
#define VARIANT_HMKI (VARIANT_HMK | VARIANT_INTEGER)
#define VARIANT_HC   (VARIANT_INHERIT | VARIANT_COLOR)
#define VARIANT_HCK  (VARIANT_HK | VARIANT_COLOR)
#define VARIANT_HUO  (VARIANT_INHERIT | VARIANT_URL | VARIANT_NONE)
#define VARIANT_AHUO (VARIANT_AUTO | VARIANT_HUO)
#define VARIANT_HPN  (VARIANT_INHERIT | VARIANT_PERCENT | VARIANT_NUMBER)
#define VARIANT_HOK  (VARIANT_HK | VARIANT_NONE)
#define VARIANT_HN   (VARIANT_INHERIT | VARIANT_NUMBER)
#define VARIANT_HON  (VARIANT_HN | VARIANT_NONE)
#define VARIANT_HOS  (VARIANT_INHERIT | VARIANT_NONE | VARIANT_STRING)

// Bits used in determining which background position info we have
#define BG_CENTER  0x01
#define BG_TOP     0x02
#define BG_BOTTOM  0x04
#define BG_LEFT    0x08
#define BG_RIGHT   0x10
#define BG_CTB    (BG_CENTER | BG_TOP | BG_BOTTOM)
#define BG_CLR    (BG_CENTER | BG_LEFT | BG_RIGHT)

// Note: Don't change this table unless you update
// parseBackgroundPosition!

static const PRInt32 kBackgroundXYPositionKTable[] = {
  eCSSKeyword_center, BG_CENTER,
  eCSSKeyword_top, BG_TOP,
  eCSSKeyword_bottom, BG_BOTTOM,
  eCSSKeyword_left, BG_LEFT,
  eCSSKeyword_right, BG_RIGHT,
  -1,
};

/* RetroZilla (card 193): shared scanner/nesting helpers.  Implemented in
   nsCSSParserAtRules.cpp; declared here so the parser TUs can use them. */
void RZAppendTokenToString(nsCSSToken& aTok, nsString& aBuf);
void RZTrimASCIIWhitespace(nsString& aStr);
void RZExpandNestedSelector(const nsVoidArray& aParentSels,
                            const nsAString& aChildSelList,
                            nsAString& aOut);
PRBool RZIsNestedRuleStart(const nsCSSToken& aTok);
void RZFreeStringArray(nsVoidArray& aArr);

/* RetroZilla (card 193): rule-append callbacks shared by the parser TUs
   (defined in nsCSSParser.cpp). */
void AppendRuleToArray(nsICSSRule* aRule, void* aArray);
void AppendRuleToCOMArray(nsICSSRule* aRule, void* aArray);
void AppendRuleToSheet(nsICSSRule* aRule, void* aParser);

#endif /* RZ_CSS_PARSER_INTERNAL_SHARED */
#endif /* nsCSSParserInternal_h___ */
