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

/* RetroZilla (card 193): at-rule and CSS nesting parsing translation
   unit (ParseAtRule, @media/@supports/@layer/@container/@font-face,
   @import/@namespace/@charset/@-moz-document/@page and the CSS
   nesting helpers).  Compiled as its own TU (listed in Makefile.in);
   it sees the CSSParserImpl class declaration via
   nsCSSParserInternal.h. */

#include "nsCSSParserInternal.h"

PRBool CSSParserImpl::SkipAtRule(nsresult& aErrorCode)
{
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PESkipAtRuleEOF);
      return PR_FALSE;
    }
    if (eCSSToken_Symbol == mToken.mType) {
      PRUnichar symbol = mToken.mSymbol;
      if (symbol == ';') {
        break;
      }
      if (symbol == '{') {
        SkipUntil(aErrorCode, '}');
        break;
      } else if (symbol == '}') {
        if (mGroupStack.Count() > 0) {
          UngetToken();
        }
        break;
      } else if (symbol == '(') {
        SkipUntil(aErrorCode, ')');
      } else if (symbol == '[') {
        SkipUntil(aErrorCode, ']');
      }
    }
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseAtRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc,
                                  void* aData)
{
  if ((mSection <= eCSSSection_Charset) && 
      (mToken.mIdent.LowerCaseEqualsLiteral("charset"))) {
    if (ParseCharsetRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_Import;  // only one charset allowed
      return PR_TRUE;
    }
  }
  if ((mSection <= eCSSSection_Import) && 
      mToken.mIdent.LowerCaseEqualsLiteral("import")) {
    if (ParseImportRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_Import;
      return PR_TRUE;
    }
  }
  if ((mSection <= eCSSSection_NameSpace) && 
      mToken.mIdent.LowerCaseEqualsLiteral("namespace")) {
    if (ParseNameSpaceRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_NameSpace;
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("media")) {
    if (ParseMediaRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  /* RetroZilla (card 170): basic @container size queries */
  if (mToken.mIdent.LowerCaseEqualsLiteral("container")) {
    if (ParseContainerRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("-moz-document")) {
    if (ParseMozDocumentRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("supports")) {
    if (ParseSupportsRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("layer")) {
    if (ParseLayerRule(aErrorCode, aAppendFunc, aData)) {
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("font-face")) {
    if (ParseFontFaceRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("page")) {
    if (ParsePageRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  if (mToken.mIdent.LowerCaseEqualsLiteral("keyframes") ||
      mToken.mIdent.LowerCaseEqualsLiteral("-webkit-keyframes")) {
    if (ParseKeyframesRule(aErrorCode, aAppendFunc, aData)) {
      mSection = eCSSSection_General;
      return PR_TRUE;
    }
  }
  REPORT_UNEXPECTED_TOKEN(PEUnknownAtRule);
  OUTPUT_ERROR();

  // Skip over unsupported at rule, don't advance section
  return SkipAtRule(aErrorCode);
}

PRBool CSSParserImpl::ParseCharsetRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc,
                                       void* aData)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PECharsetRuleEOF);
    return PR_FALSE;
  }

  if (eCSSToken_String != mToken.mType) {
    REPORT_UNEXPECTED_TOKEN(PECharsetRuleNotString);
    return PR_FALSE;
  }

  nsAutoString charset = mToken.mIdent;
  
  if (!ExpectSymbol(aErrorCode, ';', PR_TRUE)) {
    return PR_FALSE;
  }

  nsCOMPtr<nsICSSRule> rule;
  NS_NewCSSCharsetRule(getter_AddRefs(rule), charset);

  if (rule) {
    (*aAppendFunc)(rule, aData);
  }

  return PR_TRUE;
}

PRBool CSSParserImpl::GatherURL(nsresult& aErrorCode, nsString& aURL)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_String == mToken.mType) {
    aURL = mToken.mIdent;
    return PR_TRUE;
  }
  else if (eCSSToken_Function == mToken.mType && 
           mToken.mIdent.LowerCaseEqualsLiteral("url") &&
           ExpectSymbol(aErrorCode, '(', PR_FALSE) &&
           GetURLToken(aErrorCode, PR_TRUE) &&
           (eCSSToken_String == mToken.mType ||
            eCSSToken_URL == mToken.mType)) {
    aURL = mToken.mIdent;
    if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

static nsMediaQuery*
RZEnsureMediaQuery(nsMediaList* aMedia, nsMediaQuery*& aCur)
{
  if (!aCur) {
    aCur = new nsMediaQuery();
    if (!aCur)
      return nsnull;
    if (NS_FAILED(aMedia->AppendQuery(aCur))) {
      delete aCur;
      aCur = nsnull;
      return nsnull;
    }
  }
  return aCur;
}

PRBool CSSParserImpl::GatherMedia(nsresult& aErrorCode,
                                  nsMediaList* aMedia,
                                  PRUnichar aStopSymbol)
{
  nsMediaQuery* curQuery = nsnull;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PEGatherMediaEOF);
      break;
    }
    if (eCSSToken_Ident != mToken.mType) {
      /* Handle media query expressions starting with '(' */
      if (eCSSToken_Symbol == mToken.mType && mToken.mSymbol == '(') {
        /* Gather the full expression text up to matching ')' */
        nsAutoString expr;
        expr.Assign(PRUnichar('('));
        PRInt32 depth = 1;
        PRBool done = PR_FALSE;
        while (!done) {
          if (!GetToken(aErrorCode, PR_TRUE)) {
            REPORT_UNEXPECTED_EOF(PEGatherMediaEOF);
            break;
          }
          if (eCSSToken_Symbol == mToken.mType) {
            if (mToken.mSymbol == '{' || mToken.mSymbol == '}' ||
                mToken.mSymbol == ';') {
              UngetToken();
              return PR_FALSE;
            }
            if (mToken.mSymbol == '(') depth++;
            else if (mToken.mSymbol == ')') {
              depth--;
              if (depth == 0) {
                expr.Append(PRUnichar(')'));
                done = PR_TRUE;
                break;
              }
            }
            expr.Append(PRUnichar(mToken.mSymbol));
          } else if (eCSSToken_Ident == mToken.mType) {
            expr.Append(mToken.mIdent);
          } else if (eCSSToken_Number == mToken.mType ||
                     eCSSToken_Dimension == mToken.mType) {
            /* RetroZilla (card 170): mNumber is a float; nsString::Append has
               no float overload, so appending it directly wrote a control
               character and made every media/container query value
               "malformed" (never matched).  Format it as text instead. */
            char numbuf[32];
            PR_snprintf(numbuf, sizeof(numbuf), "%g", (double)mToken.mNumber);
            expr.AppendASCII(numbuf);
            if (!mToken.mIdent.IsEmpty())
              expr.Append(mToken.mIdent);
          } else if (eCSSToken_Function == mToken.mType) {
            expr.Append(mToken.mIdent);
          } else if (eCSSToken_WhiteSpace == mToken.mType) {
            expr.Append(PRUnichar(' '));
          } else if (eCSSToken_String == mToken.mType) {
            expr.Append(mToken.mIdent);
          } else {
            expr.Append(PRUnichar('?'));
          }
        }
        if (done) {
          nsMediaQuery* q = RZEnsureMediaQuery(aMedia, curQuery);
          if (!q || NS_FAILED(q->AppendExpression(expr))) {
            aErrorCode = NS_ERROR_OUT_OF_MEMORY;
            return PR_FALSE;
          }
        }
        /* After expression, expect ',' or stop */
        if (!GetToken(aErrorCode, PR_TRUE)) {
          if (aStopSymbol == PRUnichar(0))
            return PR_TRUE;
          break;
        }
        if (eCSSToken_Symbol == mToken.mType &&
            mToken.mSymbol == aStopSymbol) {
          UngetToken();
          return PR_TRUE;
        } else if (eCSSToken_Symbol == mToken.mType &&
                   mToken.mSymbol == ',') {
          curQuery = nsnull;
          continue;
        } else if (eCSSToken_Ident == mToken.mType) {
          nsAutoString lowerIdent(mToken.mIdent);
          ToLowerCase(lowerIdent);
          if (lowerIdent.EqualsLiteral("and")) {
            /* "and" keyword between media query expressions */
            continue;
          }
          UngetToken();
          return PR_TRUE;
        } else {
          UngetToken();
          return PR_TRUE;
        }
      }
      REPORT_UNEXPECTED_TOKEN(PEGatherMediaNotIdent);
      UngetToken();
      break;
    }
    ToLowerCase(mToken.mIdent);  // case insensitive from CSS - must be lower cased
    if (mToken.mIdent.EqualsLiteral("and") ||
        mToken.mIdent.EqualsLiteral("not") ||
        mToken.mIdent.EqualsLiteral("only")) {
      nsMediaQuery* q = RZEnsureMediaQuery(aMedia, curQuery);
      if (!q) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      if (mToken.mIdent.EqualsLiteral("not")) {
        q->mNegated = PR_TRUE;
      } else if (mToken.mIdent.EqualsLiteral("only")) {
        q->mOnly = PR_TRUE;
      }
      if (!GetToken(aErrorCode, PR_TRUE)) {
        if (aStopSymbol == PRUnichar(0))
          return PR_TRUE;
        break;
      }
      if (eCSSToken_Symbol == mToken.mType &&
          mToken.mSymbol == aStopSymbol) {
        UngetToken();
        return PR_TRUE;
      }
      if (eCSSToken_Symbol == mToken.mType && mToken.mSymbol == ',') {
        curQuery = nsnull;
        continue;
      }
      UngetToken();
      continue;
    }
    nsCOMPtr<nsIAtom> medium = do_GetAtom(mToken.mIdent);
    aMedia->AppendAtom(medium);
    nsMediaQuery* q = RZEnsureMediaQuery(aMedia, curQuery);
    if (!q) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    q->mMediaType = medium;

    if (!GetToken(aErrorCode, PR_TRUE)) {
      if (aStopSymbol == PRUnichar(0))
        return PR_TRUE;
      REPORT_UNEXPECTED_EOF(PEGatherMediaEOF);
      break;
    }

    if (eCSSToken_Symbol == mToken.mType &&
        mToken.mSymbol == aStopSymbol) {
      UngetToken();
      return PR_TRUE;
    } else if (eCSSToken_Symbol != mToken.mType ||
               mToken.mSymbol != ',') {
      /* Could be "and" or an expression */
      if (eCSSToken_Ident == mToken.mType) {
        nsAutoString lowerIdent(mToken.mIdent);
        ToLowerCase(lowerIdent);
        if (lowerIdent.EqualsLiteral("and")) {
          continue;
        }
      }
      if (eCSSToken_Symbol == mToken.mType && mToken.mSymbol == '(') {
        UngetToken();
        continue;
      }
      REPORT_UNEXPECTED_TOKEN(PEGatherMediaNotComma);
      UngetToken();
      break;
    } else {
      curQuery = nsnull;
    }
  }
  return PR_FALSE;
}

// Parse a CSS2 import rule: "@import STRING | URL [medium [, medium]]"
PRBool CSSParserImpl::ParseImportRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData)
{
  nsCOMPtr<nsMediaList> media = new nsMediaList();
  if (!media) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }

  nsAutoString url;
  if (!GatherURL(aErrorCode, url)) {
    REPORT_UNEXPECTED_TOKEN(PEImportNotURI);
    return PR_FALSE;
  }
  
  if (!ExpectSymbol(aErrorCode, ';', PR_TRUE)) {
    if (!GatherMedia(aErrorCode, media, ';') ||
        !ExpectSymbol(aErrorCode, ';', PR_TRUE)) {
      REPORT_UNEXPECTED_TOKEN(PEImportUnexpected);
      // don't advance section, simply ignore invalid @import
      return PR_FALSE;
    }
    NS_ASSERTION(media->Count() != 0, "media list must be nonempty");
  }

  ProcessImport(aErrorCode, url, media, aAppendFunc, aData);
  return PR_TRUE;
}


PRBool CSSParserImpl::ProcessImport(nsresult& aErrorCode,
                                    const nsString& aURLSpec,
                                    nsMediaList* aMedia,
                                    RuleAppendFunc aAppendFunc,
                                    void* aData)
{
  nsCOMPtr<nsICSSImportRule> rule;
  aErrorCode = NS_NewCSSImportRule(getter_AddRefs(rule), aURLSpec, aMedia);
  if (NS_FAILED(aErrorCode)) {
    return PR_FALSE;
  }
  (*aAppendFunc)(rule, aData);

  if (mChildLoader) {
    nsCOMPtr<nsIURI> url;
    // XXX should pass a charset!
    aErrorCode = NS_NewURI(getter_AddRefs(url), aURLSpec, nsnull, mBaseURL);

    if (NS_FAILED(aErrorCode)) {
      // import url is bad
      // XXX log this somewhere for easier web page debugging
      return PR_FALSE;
    }

    mChildLoader->LoadChildSheet(mSheet, url, aMedia, rule);
  }
  
  return PR_TRUE;
}

// Parse the {} part of an @media or @-moz-document rule.
PRBool CSSParserImpl::ParseGroupRule(nsresult& aErrorCode,
                                     nsICSSGroupRule* aRule,
                                     RuleAppendFunc aAppendFunc,
                                     void* aData)
{
  // XXXbz this could use better error reporting throughout the method
  if (!ExpectSymbol(aErrorCode, '{', PR_TRUE)) {
    return PR_FALSE;
  }

  // push rule on stack, loop over children
  if (!PushGroup(aRule)) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  nsCSSSection holdSection = mSection;
  mSection = eCSSSection_General;

  PRBool atEOF = PR_FALSE;
  for (;;) {
    // Get next non-whitespace token
    if (! GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PEGroupRuleEOF);
      atEOF = PR_TRUE;
      break;
    }
    if (mToken.IsSymbol('}')) { // done!
      UngetToken();
      break;
    }
    if (mToken.IsSymbol(')') || mToken.IsSymbol(']')) {
      continue;
    }
    if (eCSSToken_AtKeyword == mToken.mType) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("media") ||
          mToken.mIdent.LowerCaseEqualsLiteral("supports") ||
          mToken.mIdent.LowerCaseEqualsLiteral("layer") ||
          mToken.mIdent.LowerCaseEqualsLiteral("-moz-document") ||
          /* RetroZilla (card 170): nested @container rules */
          mToken.mIdent.LowerCaseEqualsLiteral("container")) {
        ParseAtRule(aErrorCode, AppendRuleToSheet, this);
      } else {
        SkipAtRule(aErrorCode);
      }
      continue;
    }
    UngetToken();
    ParseRuleSet(aErrorCode, AppendRuleToSheet, this);
  }
  PopGroup();

  if (!atEOF && !ExpectSymbol(aErrorCode, '}', PR_TRUE)) {
    mSection = holdSection;
    return PR_FALSE;
  }
  (*aAppendFunc)(aRule, aData);
  return PR_TRUE;
}

// Parse a CSS2 media rule: "@media medium [, medium] { ... }"
PRBool CSSParserImpl::ParseMediaRule(nsresult& aErrorCode,
                                     RuleAppendFunc aAppendFunc,
                                     void* aData)
{
  nsCOMPtr<nsMediaList> media = new nsMediaList();
  if (!media) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }

  if (GatherMedia(aErrorCode, media, '{')) {
    NS_ASSERTION(media->Count() != 0, "media list must be nonempty");
    // XXXbz this could use better error reporting throughout the method
    nsRefPtr<nsCSSMediaRule> rule(new nsCSSMediaRule());
    // Append first, so when we do SetMedia() the rule
    // knows what its stylesheet is.
    if (rule && ParseGroupRule(aErrorCode, rule, aAppendFunc, aData)) {
      rule->SetMedia(media);
      return PR_TRUE;
    }
  }

  return PR_FALSE;
}

/* RetroZilla (card 170): parse a basic @container rule:
     @container <name>? ( <size-query> ) { ... }
   The optional leading container name is skipped; the size queries are
   gathered into an nsMediaList (shared with @media) and evaluated by
   nsMediaList::Matches against the viewport (the pres context visible
   area) when the cascade is built, so matching inner rules are kept and
   non-matching ones are dropped.  Reuses nsCSSMediaRule so no new rule
   class is needed. */
PRBool CSSParserImpl::ParseContainerRule(nsresult& aErrorCode,
                                         RuleAppendFunc aAppendFunc,
                                         void* aData)
{
  nsCOMPtr<nsMediaList> media = new nsMediaList();
  if (!media) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }

  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsAutoString lower(mToken.mIdent);
    ToLowerCase(lower);
    if (!lower.EqualsLiteral("and") && !lower.EqualsLiteral("not") &&
        !lower.EqualsLiteral("only")) {
      /* Leading container name: skip it, then gather the query list. */
      if (! GetToken(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (mToken.IsSymbol('{')) {
        UngetToken(); /* @container name { ... }: no size query */
      } else {
        UngetToken();
        if (! GatherMedia(aErrorCode, media, '{')) {
          return PR_FALSE;
        }
      }
    } else {
      UngetToken();
      if (! GatherMedia(aErrorCode, media, '{')) {
        return PR_FALSE;
      }
    }
  } else if (mToken.IsSymbol('{')) {
    UngetToken(); /* @container { ... }: always matches */
  } else {
    UngetToken();
    if (! GatherMedia(aErrorCode, media, '{')) {
      return PR_FALSE;
    }
  }

  nsRefPtr<nsCSSMediaRule> rule(new nsCSSMediaRule());
  if (rule && ParseGroupRule(aErrorCode, rule, aAppendFunc, aData)) {
    rule->SetMedia(media);
    return PR_TRUE;
  }

  return PR_FALSE;
}

// Parse a @-moz-document rule.  This is like an @media rule, but instead
// of a medium it has a nonempty list of items where each item is either
// url(), url-prefix(), or domain().
PRBool CSSParserImpl::ParseMozDocumentRule(nsresult& aErrorCode,
                                           RuleAppendFunc aAppendFunc,
                                           void* aData)
{
  nsCSSDocumentRule::URL *urls = nsnull;
  nsCSSDocumentRule::URL **next = &urls;
  do {
    if (!GetToken(aErrorCode, PR_TRUE) ||
        eCSSToken_Function != mToken.mType ||
        !(mToken.mIdent.LowerCaseEqualsLiteral("url") ||
          mToken.mIdent.LowerCaseEqualsLiteral("url-prefix") ||
          mToken.mIdent.LowerCaseEqualsLiteral("domain"))) {
      REPORT_UNEXPECTED_TOKEN(PEMozDocRuleBadFunc);
      delete urls;
      return PR_FALSE;
    }
    nsCSSDocumentRule::URL *cur = *next = new nsCSSDocumentRule::URL;
    if (!cur) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      delete urls;
      return PR_FALSE;
    }
    next = &cur->next;
    if (mToken.mIdent.LowerCaseEqualsLiteral("url")) {
      cur->func = nsCSSDocumentRule::eURL;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("url-prefix")) {
      cur->func = nsCSSDocumentRule::eURLPrefix;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("domain")) {
      cur->func = nsCSSDocumentRule::eDomain;
    }

    if (!ExpectSymbol(aErrorCode, '(', PR_FALSE) ||
        !GetURLToken(aErrorCode, PR_TRUE) ||
        (eCSSToken_String != mToken.mType &&
         eCSSToken_URL != mToken.mType)) {
      REPORT_UNEXPECTED_TOKEN(PEMozDocRuleNotURI);
      delete urls;
      return PR_FALSE;
    }
    if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      delete urls;
      return PR_FALSE;
    }

    // We could try to make the URL (as long as it's not domain())
    // canonical and absolute with NS_NewURI and GetSpec, but I'm
    // inclined to think we shouldn't.
    CopyUTF16toUTF8(mToken.mIdent, cur->url);
  } while (ExpectSymbol(aErrorCode, ',', PR_TRUE));

  nsRefPtr<nsCSSDocumentRule> rule(new nsCSSDocumentRule());
  if (!rule) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    delete urls;
    return PR_FALSE;
  }
  rule->SetURLs(urls);

  return ParseGroupRule(aErrorCode, rule, aAppendFunc, aData);
}

// Parse a CSS3 namespace rule: "@namespace [prefix] STRING | URL;"
PRBool CSSParserImpl::ParseNameSpaceRule(nsresult& aErrorCode,
                                         RuleAppendFunc aAppendFunc,
                                         void* aData)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEAtNSPrefixEOF);
    return PR_FALSE;
  }

  nsAutoString  prefix;
  nsAutoString  url;

  if (eCSSToken_Ident == mToken.mType) {
    prefix = mToken.mIdent;
    ToLowerCase(prefix); // always case insensitive, since stays within CSS
    if (! GetToken(aErrorCode, PR_TRUE)) {
      REPORT_UNEXPECTED_EOF(PEAtNSURIEOF);
      return PR_FALSE;
    }
  }

  if (eCSSToken_String == mToken.mType) {
    url = mToken.mIdent;
    if (ExpectSymbol(aErrorCode, ';', PR_TRUE)) {
      ProcessNameSpace(aErrorCode, prefix, url, aAppendFunc, aData);
      return PR_TRUE;
    }
  }
  else if ((eCSSToken_Function == mToken.mType) && 
           (mToken.mIdent.LowerCaseEqualsLiteral("url"))) {
    if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
      if (GetURLToken(aErrorCode, PR_TRUE)) {
        if ((eCSSToken_String == mToken.mType) || (eCSSToken_URL == mToken.mType)) {
          url = mToken.mIdent;
          if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
            if (ExpectSymbol(aErrorCode, ';', PR_TRUE)) {
              ProcessNameSpace(aErrorCode, prefix, url, aAppendFunc, aData);
              return PR_TRUE;
            }
          }
        }
      }
    }
  }
  REPORT_UNEXPECTED_TOKEN(PEAtNSUnexpected);

  return PR_FALSE;
}

PRBool CSSParserImpl::ProcessNameSpace(nsresult& aErrorCode, const nsString& aPrefix, 
                                       const nsString& aURLSpec, RuleAppendFunc aAppendFunc,
                                       void* aData)
{
  PRBool result = PR_FALSE;

  nsCOMPtr<nsICSSNameSpaceRule> rule;
  nsCOMPtr<nsIAtom> prefix;

  if (!aPrefix.IsEmpty()) {
    prefix = do_GetAtom(aPrefix);
  }

  NS_NewCSSNameSpaceRule(getter_AddRefs(rule), prefix, aURLSpec);
  if (rule) {
    (*aAppendFunc)(rule, aData);

    // If this was the first namespace rule encountered, it will trigger
    // creation of a namespace map.
    if (!mNameSpaceMap) {
      mNameSpaceMap = mSheet->GetNameSpaceMap();
    }
  }

  return result;
}

/* RetroZilla: @supports condition evaluation.  UA capabilities are static
   for a given build, so the condition is evaluated once at parse time; the
   nested rules are only kept when the condition holds.  The gathered
   condition text is evaluated by a small recursive-descent parser over the
   UTF-8 condition string:
     condition := or-expr
     or-expr   := and-expr ( 'or' and-expr )*
     and-expr  := not-expr ( 'and' not-expr )*
     not-expr  := 'not' not-expr | primary
     primary   := '(' condition-or-decl ')' | 'selector' '(' selector-text ')'
   A parenthesized group is first tried as a nested condition and, when that
   does not consume the whole group, as a ( property : value ) declaration.
   Declarations are validated by a trial parse of the value with a throwaway
   CSS parser, so unsupported values on known properties (e.g.
   display: subgrid) evaluate to false instead of true. */

/* Implemented in nsCSSParser.cpp / nsCSSStyleSheet.cpp (declared in
   content/base/src/nsRZSelectorUtils.h); used here for selector() queries. */
extern nsresult RZParseSelectorString(const nsAString& aSelectorString,
                                      PRBool aCaseSensitive,
                                      PRBool aQuirkMode,
                                      void** aSelectorList);
extern void RZFreeSelectorList(void* aSelectorList);

static PRBool RZSupIsIdentChar(char aC)
{
  return (aC >= 'a' && aC <= 'z') || (aC >= 'A' && aC <= 'Z') ||
         (aC >= '0' && aC <= '9') || aC == '-' || aC == '_' ||
         (unsigned char)aC >= 0x80;
}

static PRBool RZSupIsWS(char aC)
{
  return aC == ' ' || aC == '\t' || aC == '\n' || aC == '\r' || aC == '\f';
}

static void RZSupSkipWS(const char* aS, PRInt32 aLen, PRInt32* aPos)
{
  while (*aPos < aLen && RZSupIsWS(aS[*aPos]))
    (*aPos)++;
}

/* Match a case-insensitive keyword; the keyword must not be immediately
   followed by another identifier character. */
static PRBool RZSupMatchKw(const char* aS, PRInt32 aLen, PRInt32* aPos,
                           const char* aKw)
{
  PRInt32 p = *aPos;
  PRInt32 k = 0;
  while (aKw[k] != '\0') {
    if (p >= aLen)
      return PR_FALSE;
    char c = aS[p];
    if (c >= 'A' && c <= 'Z')
      c = (char)(c - 'A' + 'a');
    if (c != aKw[k])
      return PR_FALSE;
    p++;
    k++;
  }
  if (p < aLen && RZSupIsIdentChar(aS[p]))
    return PR_FALSE;
  *aPos = p;
  return PR_TRUE;
}

/* Given aS[aPos] == '(', return the index just past the matching ')', or
   -1 when the parens are unbalanced. */
static PRInt32 RZSupFindCloseParen(const char* aS, PRInt32 aLen, PRInt32 aPos)
{
  PRInt32 depth = 0;
  PRInt32 i;
  for (i = aPos; i < aLen; i++) {
    if (aS[i] == '(') {
      depth++;
    } else if (aS[i] == ')') {
      depth--;
      if (depth == 0)
        return i + 1;
    }
  }
  return -1;
}

static PRBool RZSupEvalCondition(const char* aS, PRInt32 aLen,
                                 PRInt32* aPos, PRBool* aResult);

/* Trial-parse a property value with a throwaway parser so that unsupported
   values are rejected.  The scratch declaration and parser are destroyed
   on return, so no CSS values leak out of the trial parse. */
static PRBool RZTrialParseDeclValue(nsCSSProperty aProp, const nsAString& aValue)
{
  nsICSSParser* rawParser = nsnull;
  nsresult rv = NS_NewCSSParser(&rawParser);
  if (NS_FAILED(rv) || !rawParser)
    return PR_FALSE;
  nsCOMPtr<nsICSSParser> parser(rawParser);
  nsCSSDeclaration* decl = new nsCSSDeclaration();
  if (!decl || !decl->InitializeEmpty()) {
    if (decl)
      decl->RuleAbort();
    return PR_FALSE;
  }
  PRBool changed = PR_FALSE;
  rv = parser->ParseProperty(aProp, aValue, nsnull, nsnull, decl, &changed);
  /* RuleAbort frees the declaration and every CSS value parsed into it */
  decl->RuleAbort();
  if (NS_FAILED(rv) || !changed)
    return PR_FALSE;
  return PR_TRUE;
}

/* Validate the text of a selector() query by parsing it as a selector
   list; the parsed list is freed again before returning. */
static PRBool RZEvalSupportsSelector(const char* aS, PRInt32 aB, PRInt32 aE)
{
  while (aB < aE && RZSupIsWS(aS[aB]))
    aB++;
  while (aE > aB && RZSupIsWS(aS[aE-1]))
    aE--;
  if (aE <= aB)
    return PR_FALSE;
  nsCAutoString sel8;
  sel8.Append(aS + aB, aE - aB);
  nsAutoString sel16 = NS_ConvertUTF8toUTF16(sel8);
  void* list = nsnull;
  nsresult rv = RZParseSelectorString(sel16, PR_FALSE, PR_FALSE, &list);
  if (list)
    RZFreeSelectorList(list);
  return (NS_SUCCEEDED(rv) && list) ? PR_TRUE : PR_FALSE;
}

/* Evaluate a ( property : value ) declaration over aS[aB..aE). */
static PRBool RZEvalSupportsDecl(const char* aS, PRInt32 aB, PRInt32 aE)
{
  /* find the top-level ':' (colons inside parens do not count) */
  PRInt32 i, colon = -1, depth = 0;
  for (i = aB; i < aE; i++) {
    if (aS[i] == '(') {
      depth++;
    } else if (aS[i] == ')') {
      if (depth > 0)
        depth--;
    } else if (aS[i] == ':' && depth == 0) {
      colon = i;
      break;
    }
  }
  if (colon < 0)
    return PR_FALSE;
  PRInt32 pb = aB, pe = colon, vb = colon + 1, ve = aE;
  while (pb < pe && RZSupIsWS(aS[pb])) pb++;
  while (pe > pb && RZSupIsWS(aS[pe-1])) pe--;
  while (vb < ve && RZSupIsWS(aS[vb])) vb++;
  while (ve > vb && RZSupIsWS(aS[ve-1])) ve--;
  if (pe <= pb || ve <= vb)
    return PR_FALSE;
  nsCAutoString prop;
  prop.Append(aS + pb, pe - pb);
  /* custom properties accept any value, so they are always supported */
  if (prop.Length() > 2 && prop[0] == '-' && prop[1] == '-')
    return PR_TRUE;
  nsCSSProperty id = nsCSSProps::LookupProperty(prop);
  if (id == eCSSProperty_UNKNOWN)
    return PR_FALSE;
  nsCAutoString val8;
  val8.Append(aS + vb, ve - vb);
  nsAutoString val16 = NS_ConvertUTF8toUTF16(val8);
  return RZTrialParseDeclValue(id, val16);
}

static PRBool RZSupEvalPrimary(const char* aS, PRInt32 aLen,
                               PRInt32* aPos, PRBool* aResult)
{
  PRInt32 pos = *aPos;
  RZSupSkipWS(aS, aLen, &pos);
  if (pos >= aLen)
    return PR_FALSE;
  if (aS[pos] == '(') {
    PRInt32 close = RZSupFindCloseParen(aS, aLen, pos);
    if (close < 0)
      return PR_FALSE;
    /* first try the group as a nested condition */
    PRInt32 ipos = pos + 1;
    PRBool inner = PR_FALSE;
    if (RZSupEvalCondition(aS, close - 1, &ipos, &inner)) {
      RZSupSkipWS(aS, close - 1, &ipos);
      if (ipos == close - 1) {
        *aResult = inner;
        *aPos = close;
        return PR_TRUE;
      }
    }
    /* otherwise it must be a ( property : value ) declaration */
    *aResult = RZEvalSupportsDecl(aS, pos + 1, close - 1);
    *aPos = close;
    return PR_TRUE;
  }
  /* selector( <selector> ) feature */
  {
    PRInt32 spos = pos;
    if (RZSupMatchKw(aS, aLen, &spos, "selector")) {
      PRInt32 p2 = spos;
      RZSupSkipWS(aS, aLen, &p2);
      if (p2 < aLen && aS[p2] == '(') {
        PRInt32 close = RZSupFindCloseParen(aS, aLen, p2);
        if (close < 0)
          return PR_FALSE;
        *aResult = RZEvalSupportsSelector(aS, p2 + 1, close - 1);
        *aPos = close;
        return PR_TRUE;
      }
    }
  }
  return PR_FALSE;
}

static PRBool RZSupEvalNot(const char* aS, PRInt32 aLen,
                           PRInt32* aPos, PRBool* aResult)
{
  PRInt32 pos = *aPos;
  RZSupSkipWS(aS, aLen, &pos);
  if (RZSupMatchKw(aS, aLen, &pos, "not")) {
    PRBool inner = PR_FALSE;
    if (!RZSupEvalNot(aS, aLen, &pos, &inner))
      return PR_FALSE;
    *aResult = !inner;
    *aPos = pos;
    return PR_TRUE;
  }
  if (!RZSupEvalPrimary(aS, aLen, &pos, aResult))
    return PR_FALSE;
  *aPos = pos;
  return PR_TRUE;
}

static PRBool RZSupEvalAnd(const char* aS, PRInt32 aLen,
                           PRInt32* aPos, PRBool* aResult)
{
  PRInt32 pos = *aPos;
  PRBool result = PR_FALSE;
  if (!RZSupEvalNot(aS, aLen, &pos, &result))
    return PR_FALSE;
  for (;;) {
    PRInt32 save = pos;
    RZSupSkipWS(aS, aLen, &pos);
    if (!RZSupMatchKw(aS, aLen, &pos, "and")) {
      pos = save;
      break;
    }
    PRBool rhs = PR_FALSE;
    if (!RZSupEvalNot(aS, aLen, &pos, &rhs))
      return PR_FALSE;
    result = (result && rhs) ? PR_TRUE : PR_FALSE;
  }
  *aPos = pos;
  *aResult = result;
  return PR_TRUE;
}

static PRBool RZSupEvalCondition(const char* aS, PRInt32 aLen,
                                 PRInt32* aPos, PRBool* aResult)
{
  PRInt32 pos = *aPos;
  PRBool result = PR_FALSE;
  if (!RZSupEvalAnd(aS, aLen, &pos, &result))
    return PR_FALSE;
  for (;;) {
    PRInt32 save = pos;
    RZSupSkipWS(aS, aLen, &pos);
    if (!RZSupMatchKw(aS, aLen, &pos, "or")) {
      pos = save;
      break;
    }
    PRBool rhs = PR_FALSE;
    if (!RZSupEvalAnd(aS, aLen, &pos, &rhs))
      return PR_FALSE;
    result = (result || rhs) ? PR_TRUE : PR_FALSE;
  }
  *aPos = pos;
  *aResult = result;
  return PR_TRUE;
}

static PRBool RZEvalSupportsCond(const char* aCond, PRInt32 aLen)
{
  PRInt32 pos = 0;
  PRBool result = PR_FALSE;
  if (!RZSupEvalCondition(aCond, aLen, &pos, &result))
    return PR_FALSE;
  RZSupSkipWS(aCond, aLen, &pos);
  if (pos != aLen)
    return PR_FALSE;
  return result;
}

PRBool CSSParserImpl::ParseSupportsRule(nsresult& aErrorCode,
                                        RuleAppendFunc aAppendFunc,
                                        void* aData)
{
  /* gather the condition text up to '{' */
  nsAutoString cond16;
  PRInt32 depth = 0;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE))
      return PR_FALSE;
    if (eCSSToken_Symbol == mToken.mType) {
      if (mToken.mSymbol == '{') {
        if (depth == 0) {
          UngetToken();
          break;
        }
        cond16.Append(PRUnichar('{'));
        cond16.Append(PRUnichar(' '));
        depth++;
      } else if (mToken.mSymbol == '}') {
        if (depth > 0) { cond16.Append(PRUnichar('}')); cond16.Append(PRUnichar(' ')); depth--; }
      } else if (mToken.mSymbol == '(') {
        cond16.Append(PRUnichar('('));
        cond16.Append(PRUnichar(' '));
        depth++;
      } else if (mToken.mSymbol == ')') {
        cond16.Append(PRUnichar(')'));
        cond16.Append(PRUnichar(' '));
        if (depth > 0) depth--;
      } else if (mToken.mSymbol == ':' || mToken.mSymbol == '.' ||
                 mToken.mSymbol == '#') {
        /* ':', '.' and '#' must stay glued to a following pseudo-class,
           class or id name (:has, .foo, #bar), so no trailing space */
        cond16.Append(PRUnichar(mToken.mSymbol));
      } else {
        /* other symbols get a trailing space so operator-sensitive values
           such as calc(100% - 10px) survive the round trip */
        cond16.Append(PRUnichar(mToken.mSymbol));
        cond16.Append(PRUnichar(' '));
      }
      continue;
    }
    if (eCSSToken_Ident == mToken.mType || eCSSToken_AtKeyword == mToken.mType) {
      cond16.Append(mToken.mIdent);
      cond16.Append(PRUnichar(' '));
      continue;
    }
    if (eCSSToken_ID == mToken.mType || eCSSToken_Ref == mToken.mType) {
      /* Preserve hash tokens such as hex colors (#fff, #123456) and ID
         selectors (#foo) inside @supports conditions. */
      cond16.Append(PRUnichar('#'));
      cond16.Append(mToken.mIdent);
      cond16.Append(PRUnichar(' '));
      continue;
    }
    if (eCSSToken_Function == mToken.mType) {
      /* function token: the scanner does not consume the '(', so only
         keep the name here; the '(' arrives as its own symbol token and
         is handled (with depth tracking) above */
      cond16.Append(mToken.mIdent);
      continue;
    }
    if (eCSSToken_String == mToken.mType) {
      /* string token: mSymbol + mIdent + mSymbol reconstructs the quotes */
      cond16.Append(mToken.mSymbol);
      cond16.Append(mToken.mIdent);
      cond16.Append(mToken.mSymbol);
      continue;
    }
    if (eCSSToken_URL == mToken.mType) {
      /* url token: mSymbol is "url(" (or "url(" plus whitespace) and the
         url text is in mIdent; the closing ')' arrives as a symbol token */
      cond16.Append(mToken.mSymbol);
      cond16.Append(mToken.mIdent);
      continue;
    }
    if (eCSSToken_Number == mToken.mType || eCSSToken_Dimension == mToken.mType ||
        eCSSToken_Percentage == mToken.mType) {
      /* mNumber is a float; nsString::Append has no float overload, so
         format it as text instead of appending the raw value.  Percentage
         tokens store the scaled value and drop the '%', so scale back
         and re-append the sign. */
      char numbuf[32];
      double numval = (double)mToken.mNumber;
      if (eCSSToken_Percentage == mToken.mType)
        numval = numval * 100.0;
      PR_snprintf(numbuf, sizeof(numbuf), "%g", numval);
      cond16.AppendASCII(numbuf);
      if (eCSSToken_Percentage == mToken.mType)
        cond16.Append(PRUnichar('%'));
      if (!mToken.mIdent.IsEmpty())
        cond16.Append(mToken.mIdent);
      cond16.Append(PRUnichar(' '));
      continue;
    }
    cond16.Append(PRUnichar(' '));
  }

  nsCAutoString condUTF8 = NS_ConvertUTF16toUTF8(cond16);
  PRBool supported = RZEvalSupportsCond(condUTF8.get(), condUTF8.Length());

  if (!supported) {
    /* consume '{' first, then skip until matching '}' */
    ExpectSymbol(aErrorCode, '{', PR_TRUE);
    SkipUntil(aErrorCode, '}');
    return PR_TRUE;
  }

  /* parse nested rules into a group rule that matches everything */
  nsRefPtr<nsCSSMediaRule> rule(new nsCSSMediaRule());
  if (rule && ParseGroupRule(aErrorCode, rule, aAppendFunc, aData)) {
    nsCOMPtr<nsMediaList> all(new nsMediaList());
    if (all) {
      all->SetText(NS_LITERAL_STRING("all"));
      rule->SetMedia(all);
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

void
RZFreeStringArray(nsVoidArray& aArr)
{
  PRInt32 count = aArr.Count();
  PRInt32 i;
  for (i = 0; i < count; ++i) {
    delete NS_STATIC_CAST(nsString*, aArr.ElementAt(i));
  }
  aArr.Clear();
}

PRBool CSSParserImpl::ParseLayerRule(nsresult& aErrorCode,
                                     RuleAppendFunc aAppendFunc,
                                     void* aData)
{
  nsAutoString parentLayerPrefix;
  if (mCurrentLayerIndex >= 0) {
    nsAutoString curName;
    if (GetLayerName(mCurrentLayerIndex, curName) && !curName.IsEmpty()) {
      parentLayerPrefix.Assign(curName);
      parentLayerPrefix.Append(PRUnichar('.'));
    }
  }

  nsVoidArray pendingNames;
  nsAutoString layerName;
  PRBool isBlock = PR_FALSE;
  PRBool havePart = PR_FALSE;
  PRBool needIdentAfterDot = PR_FALSE;
  PRBool sawComma = PR_FALSE;
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      RZFreeStringArray(pendingNames);
      return PR_FALSE;
    }
    if (eCSSToken_Symbol == mToken.mType) {
      if (';' == mToken.mSymbol) {
        if (!havePart || needIdentAfterDot) {
          UngetToken();
          RZFreeStringArray(pendingNames);
          return PR_FALSE;
        }
        nsString* lastCopy = new nsString(layerName);
        if (lastCopy) {
          pendingNames.AppendElement(lastCopy);
        }
        PRInt32 ni;
        for (ni = 0; ni < pendingNames.Count(); ++ni) {
          nsString* nm = NS_STATIC_CAST(nsString*, pendingNames.ElementAt(ni));
          if (nm && !nm->IsEmpty()) {
            if (!parentLayerPrefix.IsEmpty()) {
              nsAutoString fullName(parentLayerPrefix);
              fullName.Append(*nm);
              RegisterLayer(fullName);
            } else {
              RegisterLayer(*nm);
            }
          }
        }
        RZFreeStringArray(pendingNames);
        return PR_TRUE;
      }
      if ('{' == mToken.mSymbol) {
        UngetToken();
        if (sawComma || needIdentAfterDot) {
          RZFreeStringArray(pendingNames);
          return PR_FALSE;
        }
        isBlock = PR_TRUE;
        break;
      }
      if (',' == mToken.mSymbol) {
        if (!havePart || needIdentAfterDot) {
          UngetToken();
          RZFreeStringArray(pendingNames);
          return PR_FALSE;
        }
        nsString* copy = new nsString(layerName);
        if (copy) {
          pendingNames.AppendElement(copy);
        }
        layerName.Truncate();
        havePart = PR_FALSE;
        needIdentAfterDot = PR_FALSE;
        sawComma = PR_TRUE;
        continue;
      }
      if ('.' == mToken.mSymbol) {
        if (!havePart || needIdentAfterDot) {
          UngetToken();
          RZFreeStringArray(pendingNames);
          return PR_FALSE;
        }
        layerName.Append(PRUnichar('.'));
        needIdentAfterDot = PR_TRUE;
        continue;
      }
    }
    if (eCSSToken_Ident == mToken.mType) {
      if (havePart && !needIdentAfterDot) {
        UngetToken();
        RZFreeStringArray(pendingNames);
        return PR_FALSE;
      }
      layerName.Append(mToken.mIdent);
      havePart = PR_TRUE;
      needIdentAfterDot = PR_FALSE;
      continue;
    }
    UngetToken();
    RZFreeStringArray(pendingNames);
    return PR_FALSE;
  }

  RZFreeStringArray(pendingNames);
  if (!isBlock) {
    return PR_TRUE;
  }

  mSection = eCSSSection_General;

  nsAutoString fullLayerName(layerName);
  if (!parentLayerPrefix.IsEmpty()) {
    if (!fullLayerName.IsEmpty()) {
      fullLayerName.Insert(parentLayerPrefix, 0);
    } else {
      // Anonymous sub-layer nested inside a parent layer (trailing '.'
      // signals RZSheetRegisterLayer to append a unique anon segment).
      fullLayerName.Assign(parentLayerPrefix);
    }
  }
  PRInt32 layerIdx = RegisterLayer(fullLayerName);
  PRInt32 savedLayerIdx = mCurrentLayerIndex;
  if (layerIdx >= 0) {
    mCurrentLayerIndex = layerIdx;
  }

  nsRefPtr<nsCSSMediaRule> rule(new nsCSSMediaRule());
  PRBool ok = PR_FALSE;
  if (rule && ParseGroupRule(aErrorCode, rule, aAppendFunc, aData)) {
    nsCOMPtr<nsMediaList> all(new nsMediaList());
    if (all) {
      all->SetText(NS_LITERAL_STRING("all"));
      rule->SetMedia(all);
    }
    ok = PR_TRUE;
  }

  mCurrentLayerIndex = savedLayerIdx;
  return ok;
}

/* WOFF2 containers are decoded with the vendored Brotli decoder
   (modules/brotli); the pref allows turning the support off (used by the
   negative-control proof run). */
static PRBool RZWoff2Enabled()
{
  nsCOMPtr<nsIPrefBranch> prefs =
    do_GetService("@mozilla.org/preferences-service;1");
  PRBool val = PR_TRUE;
  if (!prefs) {
    return PR_TRUE;
  }
  if (NS_FAILED(prefs->GetBoolPref("retrozilla.font-face.woff2", &val))) {
    return PR_TRUE;
  }
  return val;
}

static PRBool RZIsFontFormatSupported(const nsAString& aFormat)
{
  if (aFormat.LowerCaseEqualsLiteral("woff") ||
      aFormat.LowerCaseEqualsLiteral("truetype") ||
      aFormat.LowerCaseEqualsLiteral("opentype") ||
      aFormat.LowerCaseEqualsLiteral("truetype-aat")) {
    return PR_TRUE;
  }
  if (aFormat.LowerCaseEqualsLiteral("woff2")) {
    return RZWoff2Enabled();
  }
  return PR_FALSE;
}

static PRBool RZIsFontURLSupported(const nsAString& aURL)
{
  nsAutoString lower(aURL);
  ToLowerCase(lower);

  if (StringBeginsWith(lower, NS_LITERAL_STRING("data:"))) {
    if (lower.Find("font/eot") != kNotFound ||
        lower.Find("vnd.ms-fontobject") != kNotFound ||
        (RZWoff2Enabled() ? PR_FALSE : lower.Find("font/woff2") != kNotFound) ||
        lower.Find("image/svg+xml") != kNotFound) {
      return PR_FALSE;
    }
    return PR_TRUE;
  }

  PRInt32 qIdx = lower.FindChar(PRUnichar('?'));
  PRInt32 hIdx = lower.FindChar(PRUnichar('#'));
  PRInt32 endIdx = lower.Length();
  if (qIdx != kNotFound && qIdx < endIdx) {
    endIdx = qIdx;
  }
  if (hIdx != kNotFound && hIdx < endIdx) {
    endIdx = hIdx;
  }

  nsAutoString path(Substring(lower, 0, endIdx));
  if (StringEndsWith(path, NS_LITERAL_STRING(".eot")) ||
      (!RZWoff2Enabled() && StringEndsWith(path, NS_LITERAL_STRING(".woff2"))) ||
      StringEndsWith(path, NS_LITERAL_STRING(".svg")) ||
      StringEndsWith(path, NS_LITERAL_STRING(".svgz"))) {
    return PR_FALSE;
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseFontFaceRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData)
{
  /* RetroZilla (card 173): @font-face rules are parsed into a real
     nsCSSFontFaceRule stored on the sheet, and the src font file is handed
     to the gfx user font set (download + WOFF1 decode + platform font
     registration).  Parsing never fails because of a font download. */
  nsAutoString family;
  nsStringArray srcURLs;
  nsAutoString weight;
  nsAutoString style;
  PRBool haveFamily = PR_FALSE;
  PRBool haveSrc = PR_FALSE;

  if (!ExpectSymbol(aErrorCode, '{', PR_TRUE))
    return PR_FALSE;

  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE))
      return PR_FALSE;
    nsCSSToken* tk = &mToken;
    if (eCSSToken_Symbol == tk->mType) {
      if ('}' == tk->mSymbol)
        break;
      if (';' == tk->mSymbol)
        continue;
      /* Unexpected symbol: skip the rest of this declaration. */
      SkipDeclaration(aErrorCode, PR_TRUE);
      continue;
    }
    if (eCSSToken_Ident != tk->mType) {
      SkipDeclaration(aErrorCode, PR_TRUE);
      continue;
    }

    nsAutoString prop(tk->mIdent);
    if (!ExpectSymbol(aErrorCode, ':', PR_TRUE)) {
      SkipDeclaration(aErrorCode, PR_TRUE);
      continue;
    }

    if (prop.LowerCaseEqualsLiteral("font-family")) {
      if (!GetToken(aErrorCode, PR_TRUE))
        return PR_FALSE;
      if (eCSSToken_String == mToken.mType || eCSSToken_Ident == mToken.mType) {
        family = mToken.mIdent;
        haveFamily = PR_TRUE;
      }
      SkipDeclaration(aErrorCode, PR_TRUE);
    } else if (prop.LowerCaseEqualsLiteral("src")) {
      /* src: [ url(...) [format("...")]? | local(...) ] [, ...]
         Per CSS Fonts cascade, a later valid src: overrides an earlier one.
         Within a single src:, collect every supported candidate in order
         (skipping embedded-opentype, svg, .eot, and woff2 when disabled by
         pref) so RZLoadUserFontFace can fall back to the next entry if a
         fetch or decode fails. */
      nsStringArray declSrcURLs;
      nsAutoString candURL;
      PRBool haveCand = PR_FALSE;
      PRBool candRejected = PR_FALSE;

      for (;;) {
        if (!GetToken(aErrorCode, PR_TRUE))
          return PR_FALSE;
        if (eCSSToken_Symbol == mToken.mType) {
          if (';' == mToken.mSymbol || '}' == mToken.mSymbol) {
            if (haveCand && !candRejected &&
                !candURL.IsEmpty() && RZIsFontURLSupported(candURL)) {
              declSrcURLs.AppendString(candURL);
            }
            if ('}' == mToken.mSymbol) {
              UngetToken();
            }
            break;
          }
          if (',' == mToken.mSymbol) {
            if (haveCand && !candRejected &&
                !candURL.IsEmpty() && RZIsFontURLSupported(candURL)) {
              declSrcURLs.AppendString(candURL);
            }
            candURL.Truncate();
            haveCand = PR_FALSE;
            candRejected = PR_FALSE;
            continue;
          }
          continue; /* other separators */
        }
        if (eCSSToken_Function == mToken.mType) {
          if (mToken.mIdent.LowerCaseEqualsLiteral("url")) {
            if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
              if (GetURLToken(aErrorCode, PR_TRUE) &&
                  (eCSSToken_String == mToken.mType ||
                   eCSSToken_URL == mToken.mType)) {
                candURL = mToken.mIdent;
                haveCand = PR_TRUE;
                candRejected = PR_FALSE;
                ExpectSymbol(aErrorCode, ')', PR_TRUE);
              } else {
                /* We are inside the parens: skip to their close. */
                SkipUntil(aErrorCode, ')');
              }
            }
          } else if (haveCand &&
                     mToken.mIdent.LowerCaseEqualsLiteral("format")) {
            if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
              if (GetToken(aErrorCode, PR_TRUE) &&
                  (eCSSToken_String == mToken.mType ||
                   eCSSToken_Ident == mToken.mType)) {
                if (!RZIsFontFormatSupported(mToken.mIdent)) {
                  candRejected = PR_TRUE;
                }
              } else {
                candRejected = PR_TRUE;
              }
              SkipUntil(aErrorCode, ')');
            }
          } else {
            /* local(...), tech(...), or unknown function:
               consume the '(' first so SkipUntil stops at the right ')'. */
            if (ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
              SkipUntil(aErrorCode, ')');
            }
          }
        }
      }
      if (declSrcURLs.Count() > 0) {
        srcURLs.Clear();
        srcURLs = declSrcURLs;
        haveSrc = PR_TRUE;
      }
    } else if (prop.LowerCaseEqualsLiteral("font-weight")) {
      if (!GetToken(aErrorCode, PR_TRUE))
        return PR_FALSE;
      if (eCSSToken_Ident == mToken.mType || eCSSToken_Number == mToken.mType) {
        weight = mToken.mIdent;
      }
      SkipDeclaration(aErrorCode, PR_TRUE);
    } else if (prop.LowerCaseEqualsLiteral("font-style")) {
      if (!GetToken(aErrorCode, PR_TRUE))
        return PR_FALSE;
      if (eCSSToken_Ident == mToken.mType) {
        style = mToken.mIdent;
      }
      SkipDeclaration(aErrorCode, PR_TRUE);
    } else {
      /* font-stretch, unicode-range, font-display, ... : accepted, ignored */
      SkipDeclaration(aErrorCode, PR_TRUE);
    }
  }

  if (haveFamily && haveSrc && !family.IsEmpty() && srcURLs.Count() > 0) {
    /* Resolve each candidate src URL against the style sheet base URL. */
    nsStringArray absURLs;
    PRInt32 i;
    PRInt32 srcCount = srcURLs.Count();
    for (i = 0; i < srcCount; ++i) {
      nsAutoString rawURL;
      srcURLs.StringAt(i, rawURL);
      if (rawURL.IsEmpty()) {
        continue;
      }
      nsCOMPtr<nsIURI> uri;
      nsresult rv = NS_NewURI(getter_AddRefs(uri), rawURL, nsnull, mBaseURL);
      nsAutoString absURL(rawURL);
      if (NS_SUCCEEDED(rv) && uri) {
        nsCAutoString spec;
        rv = uri->GetSpec(spec);
        if (NS_SUCCEEDED(rv) && !spec.IsEmpty()) {
          absURL = NS_ConvertUTF8toUCS2(spec);
        }
      }
      absURLs.AppendString(absURL);
    }

    if (absURLs.Count() > 0) {
      nsAutoString firstURL;
      absURLs.StringAt(0, firstURL);
      nsCOMPtr<nsICSSRule> rule;
      nsresult rv = NS_NewCSSFontFaceRule(getter_AddRefs(rule), family, firstURL, weight, style);
      if (NS_SUCCEEDED(rv) && rule) {
        (*aAppendFunc)(rule, aData);
      }
      /* Download + register the font with the platform, asynchronously so the
         CSS parser never blocks on the network.  The font-family alias and the
         font-weight/font-style descriptors are applied to the decoded sfnt.
         Non-fatal.  RZLoadUserFontFace comes from
         gfx/src/shared/nsRZUserFontSet.h (header-only, exported to
         dist/include/gfx) so libgklayout.so needs no link-time dependency on
         gfxshared_s.a. */
      RZLoadUserFontFace(family, weight, style, absURLs);
    }
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParsePageRule(nsresult& aErrorCode, RuleAppendFunc aAppendFunc, void* aData)
{
  // XXX not yet implemented
  return PR_FALSE;
}


void
RZAppendTokenToString(nsCSSToken& aTok, nsString& aBuf)
{
  switch (aTok.mType) {
    case eCSSToken_WhiteSpace:
      aBuf.Append(PRUnichar(' '));
      break;
    case eCSSToken_Beginsmatch:
      aBuf.AppendLiteral("^=");
      break;
    case eCSSToken_Endsmatch:
      aBuf.AppendLiteral("$=");
      break;
    case eCSSToken_Containsmatch:
      aBuf.AppendLiteral("*=");
      break;
    default:
      aTok.AppendToString(aBuf);
      break;
  }
}

void
RZTrimASCIIWhitespace(nsString& aStr)
{
  while (!aStr.IsEmpty()) {
    PRUnichar ch = aStr.CharAt(0);
    if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f') {
      aStr.Cut(0, 1);
    } else {
      break;
    }
  }
  while (!aStr.IsEmpty()) {
    PRUint32 len = aStr.Length();
    PRUnichar ch = aStr.CharAt(len - 1);
    if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f') {
      aStr.Truncate(len - 1);
    } else {
      break;
    }
  }
}

void
RZExpandNestedSelector(const nsVoidArray& aParentSels,
                       const nsAString& aChildSelList,
                       nsAString& aOut)
{
  aOut.Truncate();
  nsAutoString childList(aChildSelList);
  nsVoidArray childParts;
  nsAutoString cur;
  PRUnichar inQuote = 0;
  PRBool escaped = PR_FALSE;
  PRInt32 parenDepth = 0;
  PRInt32 bracketDepth = 0;
  PRUint32 i;
  for (i = 0; i < childList.Length(); ++i) {
    PRUnichar ch = childList.CharAt(i);
    if (escaped) {
      cur.Append(ch);
      escaped = PR_FALSE;
      continue;
    }
    if (ch == '\\') {
      cur.Append(ch);
      escaped = PR_TRUE;
      continue;
    }
    if (inQuote) {
      cur.Append(ch);
      if (ch == inQuote) {
        inQuote = 0;
      }
      continue;
    }
    if (ch == '\'' || ch == '"') {
      inQuote = ch;
      cur.Append(ch);
      continue;
    }
    if (ch == '(') {
      ++parenDepth;
    } else if (ch == ')' && parenDepth > 0) {
      --parenDepth;
    } else if (ch == '[') {
      ++bracketDepth;
    } else if (ch == ']' && bracketDepth > 0) {
      --bracketDepth;
    } else if (ch == ',' && parenDepth == 0 && bracketDepth == 0) {
      RZTrimASCIIWhitespace(cur);
      if (!cur.IsEmpty()) {
        nsString* copy = new nsString(cur);
        if (copy) {
          childParts.AppendElement(copy);
        }
      }
      cur.Truncate();
      continue;
    }
    cur.Append(ch);
  }
  RZTrimASCIIWhitespace(cur);
  if (!cur.IsEmpty()) {
    nsString* copy = new nsString(cur);
    if (copy) {
      childParts.AppendElement(copy);
    }
  }

  PRInt32 totalExpanded = 0;
  PRInt32 ci;
  for (ci = 0; ci < childParts.Count() && totalExpanded < 64; ++ci) {
    nsString* child = NS_STATIC_CAST(nsString*, childParts.ElementAt(ci));
    if (!child || child->IsEmpty()) {
      continue;
    }
    PRInt32 pi;
    for (pi = 0; pi < aParentSels.Count() && totalExpanded < 64; ++pi) {
      nsString* parent = NS_STATIC_CAST(nsString*, aParentSels.ElementAt(pi));
      if (!parent || parent->IsEmpty()) {
        continue;
      }
      nsAutoString expanded;
      PRBool hasAmp = PR_FALSE;
      PRUnichar q = 0;
      PRBool esc = PR_FALSE;
      PRInt32 brk = 0;
      PRUint32 si;
      for (si = 0; si < child->Length(); ++si) {
        PRUnichar ch = child->CharAt(si);
        if (esc) {
          expanded.Append(ch);
          esc = PR_FALSE;
          continue;
        }
        if (ch == '\\') {
          expanded.Append(ch);
          esc = PR_TRUE;
          continue;
        }
        if (q) {
          expanded.Append(ch);
          if (ch == q) {
            q = 0;
          }
          continue;
        }
        if (ch == '\'' || ch == '"') {
          q = ch;
          expanded.Append(ch);
          continue;
        }
        if (ch == '[') {
          ++brk;
          expanded.Append(ch);
          continue;
        }
        if (ch == ']' && brk > 0) {
          --brk;
          expanded.Append(ch);
          continue;
        }
        if (ch == '&' && brk == 0) {
          expanded.Append(*parent);
          hasAmp = PR_TRUE;
        } else {
          expanded.Append(ch);
        }
      }
      if (!hasAmp) {
        nsAutoString prefixed(*parent);
        prefixed.Append(PRUnichar(' '));
        prefixed.Append(expanded);
        expanded.Assign(prefixed);
      }
      if (!aOut.IsEmpty()) {
        aOut.AppendLiteral(", ");
      }
      aOut.Append(expanded);
      ++totalExpanded;
    }
  }

  RZFreeStringArray(childParts);
}

void
CSSParserImpl::ParseNestedRuleString(const nsAString& aRuleText,
                                     PRUint32 aLineNum,
                                     PRBool aIsAtRule,
                                     RuleAppendFunc aAppendFunc,
                                     void* aData)
{
  if (mNestingDepth >= 16) {
    return;
  }
  CSSParserImpl subParser;
  subParser.mSheet = mSheet;
  subParser.mNameSpaceMap = mNameSpaceMap;
  subParser.mNavQuirkMode = mNavQuirkMode;
  subParser.mUnsafeRulesEnabled = mUnsafeRulesEnabled;
#ifdef MOZ_SVG
  subParser.mSVGMode = mSVGMode;
#endif
  subParser.mHandleAlphaColors = mHandleAlphaColors;
  subParser.mCaseSensitive = mCaseSensitive;
  subParser.mSection = eCSSSection_General;
  subParser.mCurrentLayerIndex = mCurrentLayerIndex;
  subParser.mNestingDepth = mNestingDepth + 1;
  if (NS_SUCCEEDED(subParser.InitScanner(aRuleText, mSheetURL, aLineNum, mBaseURL))) {
    nsresult parseRv = NS_OK;
    if (aIsAtRule) {
      if (subParser.GetToken(parseRv, PR_TRUE) &&
          eCSSToken_AtKeyword == subParser.mToken.mType) {
        subParser.ParseAtRule(parseRv, aAppendFunc, aData);
      }
    } else {
      subParser.ParseRuleSet(parseRv, aAppendFunc, aData);
    }
    subParser.ReleaseScanner();
  }
}

PRBool
RZIsNestedRuleStart(const nsCSSToken& aTok)
{
  if (aTok.mType == eCSSToken_ID || aTok.mType == eCSSToken_Ref) {
    return PR_TRUE;
  }
  if (aTok.mType == eCSSToken_Symbol) {
    PRUnichar c = aTok.mSymbol;
    return (c == '&' || c == '.' || c == '[' || c == '>' ||
            c == '+' || c == '~' || c == '*' || c == ':');
  }
  return PR_FALSE;
}

