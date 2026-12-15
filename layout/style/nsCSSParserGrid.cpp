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
 * under the terms of either the MPL, the GPL or the LGPL, and not to allow
 * others to use your version of this file under the terms of the MPL, indicate
 * your decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

/* RetroZilla (card 030/145): CSS Grid parsing translation unit.
   This file is compiled as its own TU (listed in Makefile.in).  It defines
   RZ_CSS_PARSER_GRID_TU and includes nsCSSParser.cpp so that it sees the
   common includes and the CSSParserImpl class declaration; the parser
   bodies below that declaration are skipped in this TU by the guard in
   nsCSSParser.cpp, so nothing is compiled twice. */

#define RZ_CSS_PARSER_GRID_TU
#include "nsCSSParser.cpp"

/* The VARIANT_* ParseVariant flag macros are defined in the body of
   nsCSSParser.cpp, which the guard above skips in this TU; redefine the
   ones the grid parser needs (identical values, guarded for safety). */
#ifndef VARIANT_KEYWORD
#define VARIANT_KEYWORD         0x000001  /* K */
#define VARIANT_LENGTH          0x000002  /* L */
#define VARIANT_PERCENT         0x000004  /* P */
#define VARIANT_NUMBER          0x000020  /* N */
#define VARIANT_INTEGER         0x000040  /* I */
#define VARIANT_AUTO            0x010000  /* A */
#define VARIANT_INHERIT         0x020000  /* H */
#define VARIANT_NONE            0x040000  /* O */
#define VARIANT_NORMAL          0x080000  /* M */
#define VARIANT_LP   (VARIANT_LENGTH | VARIANT_PERCENT)
#define VARIANT_HL   (VARIANT_INHERIT | VARIANT_LENGTH)
#define VARIANT_HLP  (VARIANT_HL | VARIANT_PERCENT)
#endif

/* Build an eCSSUnit_Array nsCSSValue from a list of heap-allocated
   nsCSSValue items, taking ownership of the items.  Returns nsnull on
   allocation failure (items are deleted). */
static nsCSSValue::Array*
RZGridBuildArray(nsVoidArray& aItems)
{
  PRInt32 count = aItems.Count();
  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
  if (! arr) {
    PRInt32 i;
    for (i = 0; i < count; i++) {
      delete NS_STATIC_CAST(nsCSSValue*, aItems.ElementAt(i));
    }
    return nsnull;
  }
  PRInt32 i;
  for (i = 0; i < count; i++) {
    nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, aItems.ElementAt(i));
    arr->Item((PRUint16)i) = *v;
    delete v;
  }
  return arr;
}

static void
RZGridFreeItems(nsVoidArray& aItems)
{
  PRInt32 i;
  for (i = 0; i < aItems.Count(); i++) {
    delete NS_STATIC_CAST(nsCSSValue*, aItems.ElementAt(i));
  }
}

/* RetroZilla (card 032): parse repeat(N, ...) / repeat(auto-fill|auto-fit,
   ...).  On entry mToken is the 'repeat' function token; the call consumes
   through the closing ')'.  Fixed counts are expanded inline; auto-fill /
   auto-fit append a marker string plus one copy of the pattern (the grid
   frame expands the marker against the available size). */
PRBool
CSSParserImpl::ParseGridRepeat(nsresult& aErrorCode, nsVoidArray& aItems)
{
  if (! ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
    return PR_FALSE;
  }
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  PRInt32 repeatCount = -1;
  PRBool autoFill = PR_FALSE, autoFit = PR_FALSE;
  if (eCSSToken_Number == mToken.mType && mToken.mIntegerValid) {
    repeatCount = mToken.mInteger;
  }
  else if (eCSSToken_Ident == mToken.mType) {
    if (mToken.mIdent.LowerCaseEqualsLiteral("auto-fill")) {
      autoFill = PR_TRUE;
    }
    else if (mToken.mIdent.LowerCaseEqualsLiteral("auto-fit")) {
      autoFit = PR_TRUE;
    }
  }
  if (repeatCount < 0 && !autoFill && !autoFit) {
    return PR_FALSE;
  }
  if (! ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    return PR_FALSE;
  }
  /* parse the inner comma-separated track list up to ')' */
  nsVoidArray inner;
  PRBool innerOk = PR_TRUE;
  for (;;) {
    if (! GetToken(aErrorCode, PR_TRUE)) {
      innerOk = PR_FALSE;
      break;
    }
    if (eCSSToken_Function == mToken.mType &&
        mToken.mIdent.LowerCaseEqualsLiteral("minmax")) {
      if (! ParseGridMinmax(aErrorCode, inner)) {
        innerOk = PR_FALSE;
        break;
      }
    } else {
      UngetToken();
      nsCSSValue* iv = new nsCSSValue();
      if (! iv || ! ParseGridListItem(aErrorCode, *iv, PR_FALSE)) {
        delete iv;
        innerOk = PR_FALSE;
        break;
      }
      inner.AppendElement(iv);
    }
    if (! GetToken(aErrorCode, PR_TRUE)) {
      innerOk = PR_FALSE;
      break;
    }
    if (mToken.IsSymbol(',')) {
      continue;
    }
    if (mToken.IsSymbol(')')) {
      break;
    }
    innerOk = PR_FALSE;
    break;
  }
  if (innerOk) {
    PRInt32 innerCount = inner.Count();
    if (autoFill || autoFit) {
      /* store a marker plus one copy of the pattern; the frame
         expands it against the available size */
      nsCSSValue* marker = new nsCSSValue();
      if (marker) {
        marker->SetStringValue(autoFill ? NS_LITERAL_STRING("rz-auto-fill")
                                        : NS_LITERAL_STRING("rz-auto-fit"),
                               eCSSUnit_String);
        aItems.AppendElement(marker);
      }
      PRInt32 j;
      for (j = 0; j < innerCount; j++) {
        nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, inner.ElementAt(j));
        aItems.AppendElement(new nsCSSValue(*v));
      }
    }
    else {
      PRInt32 r, j;
      for (r = 0; r < repeatCount; r++) {
        for (j = 0; j < innerCount; j++) {
          nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, inner.ElementAt(j));
          aItems.AppendElement(new nsCSSValue(*v));
        }
      }
    }
  }
  RZGridFreeItems(inner);
  return innerOk;
}

/* RetroZilla (card 145): parse minmax(min, max).  On entry mToken is the
   'minmax' function token; the call consumes through the closing ')'.
   The track list stores a "rz-minmax" marker string followed by the two
   bound values; the grid frame resolves the pair into a floor/cap (or an
   fr weight) at layout time. */
PRBool
CSSParserImpl::ParseGridMinmax(nsresult& aErrorCode, nsVoidArray& aItems)
{
  if (! ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSValue minVal, maxVal;
  if (! ParseGridListItem(aErrorCode, minVal, PR_FALSE)) {
    return PR_FALSE;
  }
  if (! ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    return PR_FALSE;
  }
  if (! ParseGridListItem(aErrorCode, maxVal, PR_FALSE)) {
    return PR_FALSE;
  }
  if (! ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSValue* marker = new nsCSSValue();
  nsCSSValue* minItem = new nsCSSValue(minVal);
  nsCSSValue* maxItem = new nsCSSValue(maxVal);
  if (! marker || ! minItem || ! maxItem) {
    delete marker;
    delete minItem;
    delete maxItem;
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  marker->SetStringValue(NS_LITERAL_STRING("rz-minmax"), eCSSUnit_String);
  aItems.AppendElement(marker);
  aItems.AppendElement(minItem);
  aItems.AppendElement(maxItem);
  return PR_TRUE;
}

static void
RZAppendFitContentUnit(nsCSSUnit aUnit, nsAString& aOut)
{
  switch (aUnit) {
    case eCSSUnit_Percent:        aOut.AppendLiteral("%"); break;
    case eCSSUnit_Pixel:          aOut.AppendLiteral("px"); break;
    case eCSSUnit_EM:             aOut.AppendLiteral("em"); break;
    case eCSSUnit_EN:             aOut.AppendLiteral("en"); break;
    case eCSSUnit_XHeight:        aOut.AppendLiteral("ex"); break;
    case eCSSUnit_CapHeight:      aOut.AppendLiteral("cap"); break;
    case eCSSUnit_Char:           aOut.AppendLiteral("ch"); break;
    case eCSSUnit_RootEM:         aOut.AppendLiteral("rem"); break;
    case eCSSUnit_ViewportWidth:  aOut.AppendLiteral("vw"); break;
    case eCSSUnit_ViewportHeight: aOut.AppendLiteral("vh"); break;
    case eCSSUnit_ViewportMin:    aOut.AppendLiteral("vmin"); break;
    case eCSSUnit_ViewportMax:    aOut.AppendLiteral("vmax"); break;
    case eCSSUnit_Inch:           aOut.AppendLiteral("in"); break;
    case eCSSUnit_Foot:           aOut.AppendLiteral("ft"); break;
    case eCSSUnit_Mile:           aOut.AppendLiteral("mi"); break;
    case eCSSUnit_Millimeter:     aOut.AppendLiteral("mm"); break;
    case eCSSUnit_Centimeter:     aOut.AppendLiteral("cm"); break;
    case eCSSUnit_Meter:          aOut.AppendLiteral("m"); break;
    case eCSSUnit_Kilometer:      aOut.AppendLiteral("km"); break;
    case eCSSUnit_Point:          aOut.AppendLiteral("pt"); break;
    case eCSSUnit_Pica:           aOut.AppendLiteral("pc"); break;
    case eCSSUnit_Didot:          aOut.AppendLiteral("dt"); break;
    case eCSSUnit_Cicero:         aOut.AppendLiteral("cc"); break;
    default: break;
  }
}

/* RetroZilla (card 030): parse one grid track / grid line item.
   aLineMode selects grid-column/grid-row line syntax (integers, idents,
   'span', and the '/' separator) over track sizes (lengths, percents, fr,
   auto, min-content, max-content, fit-content(...)). fr units are stored as
   eCSSUnit_Proportional; min-content/max-content/fit-content(...) are stored
   as eCSSUnit_String so CSSOM serialization preserves them cleanly. */
PRBool
CSSParserImpl::ParseGridListItem(nsresult& aErrorCode, nsCSSValue& aValue,
                                 PRBool aLineMode)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (aLineMode && eCSSToken_Symbol == mToken.mType && '/' == mToken.mSymbol) {
    aValue.SetIntValue(NS_GRID_LINE_SEP, eCSSUnit_Enumerated);
    return PR_TRUE;
  }
  if (!aLineMode && eCSSToken_Function == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("fit-content")) {
    if (! ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
      return PR_FALSE;
    }
    nsCSSValue arg;
    if (! ParseVariant(aErrorCode, arg, VARIANT_LP, nsnull)) {
      return PR_FALSE;
    }
    if (! ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      return PR_FALSE;
    }
    nsAutoString str(NS_LITERAL_STRING("fit-content("));
    nsAutoString numStr;
    if (eCSSUnit_Percent == arg.GetUnit()) {
      numStr.AppendFloat(arg.GetPercentValue() * 100.0f);
    } else {
      numStr.AppendFloat(arg.GetFloatValue());
    }
    str.Append(numStr);
    RZAppendFitContentUnit(arg.GetUnit(), str);
    str.Append(PRUnichar(')'));
    aValue.SetStringValue(str, eCSSUnit_String);
    return PR_TRUE;
  }
  if (eCSSToken_Dimension == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("fr")) {
    aValue.SetFloatValue(mToken.mNumber, eCSSUnit_Proportional);
    return PR_TRUE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword keyword = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (!aLineMode) {
      if (eCSSKeyword_min_content == keyword) {
        aValue.SetStringValue(NS_LITERAL_STRING("min-content"), eCSSUnit_String);
        return PR_TRUE;
      }
      if (eCSSKeyword_max_content == keyword) {
        aValue.SetStringValue(NS_LITERAL_STRING("max-content"), eCSSUnit_String);
        return PR_TRUE;
      }
      if (eCSSKeyword_auto == keyword) {
        aValue.SetAutoValue();
        return PR_TRUE;
      }
    }
    if (eCSSKeyword_UNKNOWN != keyword) {
      aValue.SetIntValue(keyword, eCSSUnit_Enumerated);
    } else {
      /* custom-ident (e.g. named grid line) */
      aValue.SetStringValue(mToken.mIdent, eCSSUnit_String);
    }
    return PR_TRUE;
  }
  UngetToken();
  if (aLineMode) {
    return ParseVariant(aErrorCode, aValue, VARIANT_INTEGER, nsnull);
  }
  return ParseVariant(aErrorCode, aValue, VARIANT_LP | VARIANT_NUMBER, nsnull);
}

/* RetroZilla (card 030): parse a whitespace-separated grid list into an
   eCSSUnit_Array nsCSSValue. Single none/inherit/initial/auto keywords are
   stored directly without an array wrapper. */
PRBool
CSSParserImpl::ParseGridList(nsresult& aErrorCode, nsCSSValue& aValue,
                             PRBool aLineMode)
{
  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok) {
    if (items.Count() > 0 && ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
    /* RetroZilla (card 032/145): expand repeat(...) and parse minmax(...)
       in track lists. */
    if (!aLineMode) {
      if (! GetToken(aErrorCode, PR_TRUE)) {
        ok = PR_FALSE;
        break;
      }
      /* RetroZilla: named grid line in a track list: [name].  Stored as a
         "rz-line:<name>" string marker; the grid frame records the name at
         the current line position and does not create a track for it. */
      if (eCSSToken_Symbol == mToken.mType && '[' == mToken.mSymbol) {
        if (! GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
        if (eCSSToken_Ident != mToken.mType) {
          ok = PR_FALSE;
          break;
        }
        nsAutoString lname(NS_LITERAL_STRING("rz-line:"));
        lname.Append(mToken.mIdent);
        if (! ExpectSymbol(aErrorCode, ']', PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
        nsCSSValue* lv = new nsCSSValue();
        if (! lv) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          ok = PR_FALSE;
          break;
        }
        lv->SetStringValue(lname, eCSSUnit_String);
        items.AppendElement(lv);
        continue;
      }
      if (eCSSToken_Function == mToken.mType) {
        if (mToken.mIdent.LowerCaseEqualsLiteral("repeat")) {
          if (! ParseGridRepeat(aErrorCode, items)) {
            ok = PR_FALSE;
            break;
          }
          continue;
        }
        if (mToken.mIdent.LowerCaseEqualsLiteral("minmax")) {
          if (! ParseGridMinmax(aErrorCode, items)) {
            ok = PR_FALSE;
            break;
          }
          continue;
        }
        if (! mToken.mIdent.LowerCaseEqualsLiteral("fit-content")) {
          PRBool isMathFn =
            (mToken.mIdent.LowerCaseEqualsLiteral("calc") ||
             mToken.mIdent.LowerCaseEqualsLiteral("min") ||
             mToken.mIdent.LowerCaseEqualsLiteral("max") ||
             mToken.mIdent.LowerCaseEqualsLiteral("clamp")) &&
            nsContentUtils::GetBoolPref("layout.css.calc-layout-time.enabled",
                                        PR_TRUE);
          if (! isMathFn) {
            ok = PR_FALSE;
            break;
          }
        }
      }
      UngetToken();
    }
    nsCSSValue* item = new nsCSSValue();
    if (! item) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (! ParseGridListItem(aErrorCode, *item, aLineMode)) {
      delete item;
      ok = PR_FALSE;
      break;
    }
    items.AppendElement(item);
    if (1 == items.Count()) {
      if (!aLineMode && eCSSUnit_Auto == item->GetUnit()) {
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          aValue = *item;
          delete item;
          return PR_TRUE;
        }
      } else if (eCSSUnit_Enumerated == item->GetUnit()) {
        PRInt32 kw = item->GetIntValue();
        if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
            eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
          if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
            aValue = *item;
            if (eCSSKeyword_initial == kw) {
              aValue.SetIntValue(eCSSKeyword__moz_initial, eCSSUnit_Enumerated);
            }
            delete item;
            return PR_TRUE;
          }
          ok = PR_FALSE;
          break;
        }
      }
    }
  }
  if (! ok || 0 == items.Count()) {
    RZGridFreeItems(items);
    return PR_FALSE;
  }

  nsCSSValue::Array* arr = RZGridBuildArray(items);
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseGridTrackList(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue value;
  if (! ParseGridList(aErrorCode, value, PR_FALSE)) {
    return PR_FALSE;
  }
  /* ParseGridList consumed the end-of-property token on success, but only
     when it returned via the single-keyword path; the list path leaves the
     end consumed by ExpectEndProperty. Both paths are at end here. */
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseGridLineList(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue value;
  if (! ParseGridList(aErrorCode, value, PR_TRUE)) {
    return PR_FALSE;
  }
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 030): gap / grid-gap shorthand. Accepts one or two
   length/percent values; expands into row-gap and column-gap as well. */
PRBool
CSSParserImpl::ParseGridGap(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue value;
  if (! ParseVariant(aErrorCode, value, VARIANT_HLP | VARIANT_NORMAL, nsnull)) {
    return PR_FALSE;
  }
  if (eCSSUnit_Enumerated == value.GetUnit()) {
    /* inherit / initial / normal: single keyword only */
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      AppendValue(aPropID, value);
      if (eCSSKeyword_inherit == value.GetIntValue() ||
          eCSSKeyword__moz_initial == value.GetIntValue() ||
          eCSSKeyword_initial == value.GetIntValue()) {
        AppendValue(eCSSProperty_row_gap, value);
        AppendValue(eCSSProperty_column_gap, value);
      }
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    return PR_FALSE;
  }
  if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
    /* one value: sets both row-gap and column-gap */
    AppendValue(aPropID, value);
    AppendValue(eCSSProperty_row_gap, value);
    AppendValue(eCSSProperty_column_gap, value);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  nsCSSValue value2;
  if (! ParseVariant(aErrorCode, value2, VARIANT_LP | VARIANT_NORMAL, nsnull)) {
    return PR_FALSE;
  }
  if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  arr->Item(0) = value;
  arr->Item(1) = value2;
  nsCSSValue listValue;
  listValue.SetArrayValue(arr, eCSSUnit_Array);
  AppendValue(aPropID, listValue);
  AppendValue(eCSSProperty_row_gap, value);
  AppendValue(eCSSProperty_column_gap, value2);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 145): grid-template-areas.  Accepts 'none' (plus the
   global inherit/initial keywords) or a whitespace-separated list of quoted
   row strings.  The row strings are stored as an eCSSUnit_Array of
   eCSSUnit_String items; the grid frame splits each row into cell names. */
PRBool
CSSParserImpl::ParseGridTemplateAreas(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
        eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
      if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSKeyword_initial == kw) {
        kw = eCSSKeyword__moz_initial;
      }
      nsCSSValue v;
      v.SetIntValue(kw, eCSSUnit_Enumerated);
      AppendValue(aPropID, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    return PR_FALSE;
  }
  UngetToken();
  nsVoidArray rows;
  PRBool ok = PR_TRUE;
  while (ok) {
    if (rows.Count() > 0 && ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
    if (! GetToken(aErrorCode, PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_String != mToken.mType) {
      ok = PR_FALSE;
      break;
    }
    nsCSSValue* row = new nsCSSValue();
    if (! row) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    row->SetStringValue(mToken.mIdent, eCSSUnit_String);
    rows.AppendElement(row);
  }
  if (! ok || 0 == rows.Count()) {
    RZGridFreeItems(rows);
    return PR_FALSE;
  }
  nsCSSValue::Array* arr = RZGridBuildArray(rows);
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  nsCSSValue value;
  value.SetArrayValue(arr, eCSSUnit_Array);
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 145): grid-area.  Accepts a single custom-ident (a named
   grid area, stored as eCSSUnit_String), the global keywords, or the
   row-start / column-start / row-end / column-end line syntax (stored as
   the same eCSSUnit_Array line list that grid-row / grid-column use). */
PRBool
CSSParserImpl::ParseGridArea(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_inherit == kw || eCSSKeyword__moz_initial == kw ||
        eCSSKeyword_initial == kw || eCSSKeyword_auto == kw) {
      if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSKeyword_initial == kw) {
        kw = eCSSKeyword__moz_initial;
      }
      nsCSSValue v;
      v.SetIntValue(kw, eCSSUnit_Enumerated);
      AppendValue(aPropID, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    /* custom-ident: named grid area */
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      nsCSSValue v;
      v.SetStringValue(mToken.mIdent, eCSSUnit_String);
      AppendValue(aPropID, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    return PR_FALSE;
  }
  UngetToken();
  nsCSSValue value;
  if (! ParseGridList(aErrorCode, value, PR_TRUE)) {
    return PR_FALSE;
  }
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 145): grid-template shorthand.
   Accepted forms:
     none | inherit | initial
     <'grid-template-rows'> / <'grid-template-columns'>
     [ <string> <track-size>? ]+ [ / <'grid-template-columns'> ]
   Row strings collect into grid-template-areas, other track items (before
   '/') into grid-template-rows, and items after '/' into
   grid-template-columns.  repeat() and minmax() work in the track lists. */
PRBool
CSSParserImpl::ParseGridTemplate(nsresult& aErrorCode)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
        eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
      if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSKeyword_initial == kw) {
        kw = eCSSKeyword__moz_initial;
      }
      nsCSSValue v;
      v.SetIntValue(kw, eCSSUnit_Enumerated);
      AppendValue(eCSSProperty_grid_template_rows, v);
      AppendValue(eCSSProperty_grid_template_columns, v);
      AppendValue(eCSSProperty_grid_template_areas, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
  }
  UngetToken();

  nsVoidArray rows, areas, cols;
  PRBool inCols = PR_FALSE;
  PRBool ok = PR_TRUE;
  while (ok) {
    if ((rows.Count() + areas.Count() + cols.Count()) > 0 &&
        ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
    if (! GetToken(aErrorCode, PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Symbol == mToken.mType && '/' == mToken.mSymbol) {
      inCols = PR_TRUE;
      continue;
    }
    /* RetroZilla: named grid line [name] in a grid-template track list */
    if (eCSSToken_Symbol == mToken.mType && '[' == mToken.mSymbol) {
      if (! GetToken(aErrorCode, PR_TRUE)) {
        ok = PR_FALSE;
        break;
      }
      if (eCSSToken_Ident != mToken.mType) {
        ok = PR_FALSE;
        break;
      }
      nsAutoString lname(NS_LITERAL_STRING("rz-line:"));
      lname.Append(mToken.mIdent);
      if (! ExpectSymbol(aErrorCode, ']', PR_TRUE)) {
        ok = PR_FALSE;
        break;
      }
      nsCSSValue* lv = new nsCSSValue();
      if (! lv) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      lv->SetStringValue(lname, eCSSUnit_String);
      (inCols ? &cols : &rows)->AppendElement(lv);
      continue;
    }
    if (eCSSToken_String == mToken.mType) {
      if (inCols) {
        /* area rows are only valid before the '/' */
        ok = PR_FALSE;
        break;
      }
      nsCSSValue* s = new nsCSSValue();
      if (! s) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      s->SetStringValue(mToken.mIdent, eCSSUnit_String);
      areas.AppendElement(s);
      continue;
    }
    nsVoidArray* bucket = inCols ? &cols : &rows;
    if (eCSSToken_Function == mToken.mType) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("repeat")) {
        if (! ParseGridRepeat(aErrorCode, *bucket)) {
          ok = PR_FALSE;
          break;
        }
        continue;
      }
      if (mToken.mIdent.LowerCaseEqualsLiteral("minmax")) {
        if (! ParseGridMinmax(aErrorCode, *bucket)) {
          ok = PR_FALSE;
          break;
        }
        continue;
      }
      if (! mToken.mIdent.LowerCaseEqualsLiteral("fit-content")) {
        ok = PR_FALSE;
        break;
      }
    }
    UngetToken();
    nsCSSValue* item = new nsCSSValue();
    if (! item) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (! ParseGridListItem(aErrorCode, *item, PR_FALSE)) {
      delete item;
      ok = PR_FALSE;
      break;
    }
    bucket->AppendElement(item);
  }
  if (! ok || (0 == rows.Count() && 0 == areas.Count() && 0 == cols.Count())) {
    RZGridFreeItems(rows);
    RZGridFreeItems(areas);
    RZGridFreeItems(cols);
    return PR_FALSE;
  }
  if (areas.Count() > 0) {
    nsCSSValue::Array* arr = RZGridBuildArray(areas);
    if (! arr) {
      RZGridFreeItems(rows);
      RZGridFreeItems(cols);
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    nsCSSValue v;
    v.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(eCSSProperty_grid_template_areas, v);
  }
  if (rows.Count() > 0) {
    nsCSSValue::Array* arr = RZGridBuildArray(rows);
    if (! arr) {
      RZGridFreeItems(cols);
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    nsCSSValue v;
    v.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(eCSSProperty_grid_template_rows, v);
  }
  if (cols.Count() > 0) {
    nsCSSValue::Array* arr = RZGridBuildArray(cols);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    nsCSSValue v;
    v.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(eCSSProperty_grid_template_columns, v);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla: grid-auto-flow: [ row | column ] || dense | inherit | initial.
   Stored as an eCSSUnit_Enumerated bitmask using NS_STYLE_GRID_AUTO_FLOW_*. */
PRBool
CSSParserImpl::ParseGridAutoFlow(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_inherit == kw || eCSSKeyword__moz_initial == kw ||
        eCSSKeyword_initial == kw) {
      if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      nsCSSValue v;
      if (eCSSKeyword_inherit == kw) {
        v.SetInheritValue();
      } else {
        v.SetInitialValue();
      }
      AppendValue(aPropID, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
  }
  UngetToken();

  PRBool haveDir = PR_FALSE;
  PRBool isColumn = PR_FALSE;
  PRBool haveDense = PR_FALSE;
  PRInt32 count = 0;
  while (count < 2) {
    if (count > 0 && ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
    if (! GetToken(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    if (eCSSToken_Ident != mToken.mType) {
      return PR_FALSE;
    }
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_row == kw) {
      if (haveDir) return PR_FALSE;
      haveDir = PR_TRUE;
      isColumn = PR_FALSE;
    } else if (eCSSKeyword_column == kw) {
      if (haveDir) return PR_FALSE;
      haveDir = PR_TRUE;
      isColumn = PR_TRUE;
    } else if (eCSSKeyword_dense == kw) {
      if (haveDense) return PR_FALSE;
      haveDense = PR_TRUE;
    } else {
      return PR_FALSE;
    }
    count++;
  }
  if (0 == count || ! ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  PRInt32 flowVal = isColumn ? NS_STYLE_GRID_AUTO_FLOW_COLUMN
                             : NS_STYLE_GRID_AUTO_FLOW_ROW;
  if (haveDense) {
    flowVal |= NS_STYLE_GRID_AUTO_FLOW_DENSE;
  }
  nsCSSValue v;
  v.SetIntValue(flowVal, eCSSUnit_Enumerated);
  AppendValue(aPropID, v);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla: grid placement longhands (grid-column-start/end,
   grid-row-start/end).  Parsed exactly like the grid-column/grid-row line
   lists; gated by a pref so the feature can be disabled wholesale (used by
   the negative-control proof runs). */
PRBool
CSSParserImpl::ParseGridLineLonghand(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (!nsContentUtils::GetBoolPref("layout.css.grid-placement-longhands.enabled",
                                   PR_TRUE)) {
    return PR_FALSE;
  }
  return ParseGridLineList(aErrorCode, aPropID);
}

/* RetroZilla: object-position: [left|center|right|top|bottom|<length>|<percentage>]{1,2}.
   Stored as an eCSSUnit_Array of 1-2 components (Enumerated keyword or
   Percent/length value); a single value sets the horizontal component and
   defaults the vertical to center.  Gated by a pref for proof runs. */
PRBool
CSSParserImpl::ParseObjectPosition(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (!nsContentUtils::GetBoolPref("layout.css.object-position.enabled", PR_TRUE)) {
    return PR_FALSE;
  }
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_inherit == kw || eCSSKeyword__moz_initial == kw ||
        eCSSKeyword_initial == kw) {
      if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSKeyword_initial == kw) {
        kw = eCSSKeyword__moz_initial;
      }
      nsCSSValue v;
      v.SetIntValue(kw, eCSSUnit_Enumerated);
      AppendValue(aPropID, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
  }
  UngetToken();

  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok) {
    if (items.Count() > 0 && ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
    if (items.Count() >= 2) {
      ok = PR_FALSE;
      break;
    }
    if (! GetToken(aErrorCode, PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }
    nsCSSValue* item = new nsCSSValue();
    if (! item) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Ident == mToken.mType) {
      nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
      if (eCSSKeyword_left == kw || eCSSKeyword_center == kw ||
          eCSSKeyword_right == kw || eCSSKeyword_top == kw ||
          eCSSKeyword_bottom == kw) {
        item->SetIntValue(kw, eCSSUnit_Enumerated);
      } else {
        delete item;
        ok = PR_FALSE;
        break;
      }
    } else {
      UngetToken();
      if (! ParseVariant(aErrorCode, *item, VARIANT_LP, nsnull)) {
        delete item;
        ok = PR_FALSE;
        break;
      }
    }
    items.AppendElement(item);
  }
  if (! ok || 0 == items.Count()) {
    RZGridFreeItems(items);
    return PR_FALSE;
  }
  /* reject two horizontal-only or two vertical-only keywords */
  if (2 == items.Count()) {
    nsCSSValue* a = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
    nsCSSValue* b = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(1));
    if (eCSSUnit_Enumerated == a->GetUnit() && eCSSUnit_Enumerated == b->GetUnit()) {
      PRInt32 ka = a->GetIntValue();
      PRInt32 kb = b->GetIntValue();
      PRBool aX = (eCSSKeyword_left == ka || eCSSKeyword_right == ka || eCSSKeyword_center == ka);
      PRBool bX = (eCSSKeyword_left == kb || eCSSKeyword_right == kb || eCSSKeyword_center == kb);
      PRBool aY = (eCSSKeyword_top == ka || eCSSKeyword_bottom == ka || eCSSKeyword_center == ka);
      PRBool bY = (eCSSKeyword_top == kb || eCSSKeyword_bottom == kb || eCSSKeyword_center == kb);
      if ((aX && bX && eCSSKeyword_center != ka && eCSSKeyword_center != kb) ||
          (aY && bY && eCSSKeyword_center != ka && eCSSKeyword_center != kb)) {
        RZGridFreeItems(items);
        return PR_FALSE;
      }
    }
  }
  if (1 == items.Count()) {
    /* single component: horizontal position, vertical defaults to center */
    nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
    if (! arr) {
      RZGridFreeItems(items);
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    arr->Item(0) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
    arr->Item(1).SetIntValue(eCSSKeyword_center, eCSSUnit_Enumerated);
    RZGridFreeItems(items);
    nsCSSValue v;
    v.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(aPropID, v);
  } else {
    nsCSSValue::Array* arr = RZGridBuildArray(items);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    nsCSSValue v;
    v.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(aPropID, v);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla: clip-path.  Accepts the legacy url()/none/inherit keywords
   (SVG) plus inset(<length>|<percentage>){1,4} for HTML elements (Tailwind
   .sr-only).  inset() expands to 4 values in top/right/bottom/left order and
   is stored as an eCSSUnit_Array; the inset form is pref-gated for proof
   runs. */
PRBool
CSSParserImpl::ParseClipPath(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
        eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
      if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSKeyword_initial == kw) {
        kw = eCSSKeyword__moz_initial;
      }
      nsCSSValue v;
      v.SetIntValue(kw, eCSSUnit_Enumerated);
      AppendValue(aPropID, v);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    UngetToken();
  }
  else if (eCSSToken_Function == mToken.mType &&
           mToken.mIdent.LowerCaseEqualsLiteral("inset")) {
    if (!nsContentUtils::GetBoolPref("layout.css.clip-path.enabled", PR_TRUE)) {
      return PR_FALSE;
    }
    if (! ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
      return PR_FALSE;
    }
    nsVoidArray items;
    PRBool ok = PR_TRUE;
    while (ok) {
      if (items.Count() > 0 && ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
        break;
      }
      if (items.Count() >= 4) {
        ok = PR_FALSE;
        break;
      }
      nsCSSValue* item = new nsCSSValue();
      if (! item) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      if (! ParseVariant(aErrorCode, *item, VARIANT_LP, nsnull)) {
        delete item;
        ok = PR_FALSE;
        break;
      }
      items.AppendElement(item);
    }
    if (! ok || 0 == items.Count()) {
      RZGridFreeItems(items);
      return PR_FALSE;
    }
    /* expand 1-4 values to top right bottom left (like margin) */
    PRInt32 n = items.Count();
    nsCSSValue::Array* arr = nsCSSValue::Array::Create(4);
    if (! arr) {
      RZGridFreeItems(items);
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    if (1 == n) {
      arr->Item(0) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
      arr->Item(1) = arr->Item(0);
      arr->Item(2) = arr->Item(0);
      arr->Item(3) = arr->Item(0);
    }
    else if (2 == n) {
      arr->Item(0) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
      arr->Item(1) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(1));
      arr->Item(2) = arr->Item(0);
      arr->Item(3) = arr->Item(1);
    }
    else if (3 == n) {
      arr->Item(0) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
      arr->Item(1) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(1));
      arr->Item(2) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(2));
      arr->Item(3) = arr->Item(1);
    }
    else {
      PRInt32 k;
      for (k = 0; k < 4; k++) {
        arr->Item((PRUint16)k) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(k));
      }
    }
    RZGridFreeItems(items);
    if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
      arr->Release();
      return PR_FALSE;
    }
    nsCSSValue v;
    v.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(aPropID, v);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  else {
    UngetToken();
  }
  /* legacy url(...) form (SVG clip-path) */
  nsCSSValue value;
  if (ParseVariant(aErrorCode, value, VARIANT_HUO, nsnull) &&
      ExpectEndProperty(aErrorCode, PR_TRUE)) {
    AppendValue(aPropID, value);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  return PR_FALSE;
}
