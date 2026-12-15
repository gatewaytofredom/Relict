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
 * RetroZilla Contributors.
 * Portions created by the Initial Developer are Copyright (C) 2026
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of the files may be used under the terms of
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

/* RetroZilla: CSS parser for border-image shorthand/longhands, mix-blend-mode,
   and RTL-aware logical inline pair shorthands (margin-inline, padding-inline). */

#include "nsCSSParserInternal.h"
#include "nsContentUtils.h"
#include "nsStyleStruct.h"
#include "nsReadableUtils.h"

static inline PRBool
RZBorderImageBlendPrefEnabled()
{
  return nsContentUtils::GetBoolPref("layout.css.blend-borderimage-rtl.enabled",
                                     PR_TRUE);
}

PRBool
CSSParserImpl::ParseDirectionalLogicalPair(nsresult& aErrorCode,
                                           nsCSSProperty aStartShorthand,
                                           nsCSSProperty aEndShorthand)
{
  const nsCSSProperty* startSub = nsCSSProps::SubpropertyEntryFor(aStartShorthand);
  const nsCSSProperty* endSub = nsCSSProps::SubpropertyEntryFor(aEndShorthand);
  NS_ASSERTION(startSub[3] == eCSSProperty_UNKNOWN &&
               endSub[3] == eCSSProperty_UNKNOWN,
               "expected directional box subprop tables");

  nsCSSValue startVal, endVal;
  if (!ParseSingleValueProperty(aErrorCode, startVal, startSub[0])) {
    return PR_FALSE;
  }
  if (eCSSUnit_Inherit == startVal.GetUnit()) {
    if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    nsCSSValue typeVal(NS_BOXPROP_SOURCE_LOGICAL, eCSSUnit_Enumerated);
    AppendValue(startSub[0], startVal);
    AppendValue(startSub[1], typeVal);
    AppendValue(startSub[2], typeVal);
    AppendValue(endSub[0], startVal);
    AppendValue(endSub[1], typeVal);
    AppendValue(endSub[2], typeVal);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  if (!ParseSingleValueProperty(aErrorCode, endVal, endSub[0])) {
    endVal = startVal;
  }
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSValue typeVal(NS_BOXPROP_SOURCE_LOGICAL, eCSSUnit_Enumerated);
  AppendValue(startSub[0], startVal);
  AppendValue(startSub[1], typeVal);
  AppendValue(startSub[2], typeVal);
  AppendValue(endSub[0], endVal);
  AppendValue(endSub[1], typeVal);
  AppendValue(endSub[2], typeVal);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseMixBlendMode(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }
  return ParseVariant(aErrorCode, aValue, VARIANT_HK,
                      nsCSSProps::kMixBlendModeKTable);
}

PRBool
CSSParserImpl::ParseBorderImageSourceValue(nsresult& aErrorCode,
                                           nsCSSValue& aValue)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }
  return ParseSingleBackgroundImage(aErrorCode, aValue);
}

PRBool
CSSParserImpl::ParseBorderImageSliceValue(nsresult& aErrorCode,
                                          nsCSSValue& aValue,
                                          PRBool aAllowInherit)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }
  PRBool hasFill = PR_FALSE;
  nsCSSValue vals[4];
  PRInt32 count = 0;

  if (GetToken(aErrorCode, PR_TRUE)) {
    if (eCSSToken_Ident == mToken.mType) {
      nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
      if (aAllowInherit && eCSSKeyword_inherit == kw) {
        aValue.SetInheritValue();
        return PR_TRUE;
      }
      if (eCSSKeyword_fill == kw) {
        hasFill = PR_TRUE;
      } else {
        UngetToken();
      }
    } else {
      UngetToken();
    }
  } else {
    return PR_FALSE;
  }

  while (count < 4) {
    nsCSSValue v;
    if (!ParsePositiveVariant(aErrorCode, v,
                              VARIANT_NUMBER | VARIANT_PERCENT, nsnull)) {
      break;
    }
    vals[count++] = v;
  }

  if (count == 0) {
    return PR_FALSE;
  }

  if (!hasFill && GetToken(aErrorCode, PR_TRUE)) {
    if (eCSSToken_Ident == mToken.mType &&
        eCSSKeyword_fill == nsCSSKeywords::LookupKeyword(mToken.mIdent)) {
      hasFill = PR_TRUE;
    } else {
      UngetToken();
    }
  }

  /* Expand 1-4 box values: top, right, bottom, left */
  if (count == 1) {
    vals[1] = vals[0];
    vals[2] = vals[0];
    vals[3] = vals[0];
  } else if (count == 2) {
    vals[2] = vals[0];
    vals[3] = vals[1];
  } else if (count == 3) {
    vals[3] = vals[1];
  }

  nsCSSValue::Array* arr = nsCSSValue::Array::Create(5);
  if (!arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < 4; ++i) {
    arr->Item((PRUint16)i) = vals[i];
  }
  arr->Item(4).SetIntValue(hasFill ? 1 : 0, eCSSUnit_Integer);
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseBorderImageWidthValue(nsresult& aErrorCode,
                                          nsCSSValue& aValue,
                                          PRBool aAllowInherit)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }
  nsCSSValue vals[4];
  PRInt32 count = 0;
  while (count < 4) {
    nsCSSValue v;
    PRInt32 mask = VARIANT_AUTO | VARIANT_LENGTH | VARIANT_NUMBER |
                   VARIANT_PERCENT |
                   (aAllowInherit && count == 0 ? VARIANT_INHERIT : 0);
    if (!ParsePositiveVariant(aErrorCode, v, mask, nsnull)) {
      break;
    }
    if (eCSSUnit_Inherit == v.GetUnit()) {
      aValue.SetInheritValue();
      return PR_TRUE;
    }
    vals[count++] = v;
  }
  if (count == 0) {
    return PR_FALSE;
  }
  if (count == 1) {
    vals[1] = vals[0];
    vals[2] = vals[0];
    vals[3] = vals[0];
  } else if (count == 2) {
    vals[2] = vals[0];
    vals[3] = vals[1];
  } else if (count == 3) {
    vals[3] = vals[1];
  }

  nsCSSValue::Array* arr = nsCSSValue::Array::Create(4);
  if (!arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < 4; ++i) {
    arr->Item((PRUint16)i) = vals[i];
  }
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseBorderImageOutsetValue(nsresult& aErrorCode,
                                           nsCSSValue& aValue,
                                           PRBool aAllowInherit)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }
  nsCSSValue vals[4];
  PRInt32 count = 0;
  while (count < 4) {
    nsCSSValue v;
    PRInt32 mask = VARIANT_LENGTH | VARIANT_NUMBER |
                   (aAllowInherit && count == 0 ? VARIANT_INHERIT : 0);
    if (!ParsePositiveVariant(aErrorCode, v, mask, nsnull)) {
      break;
    }
    if (eCSSUnit_Inherit == v.GetUnit()) {
      aValue.SetInheritValue();
      return PR_TRUE;
    }
    vals[count++] = v;
  }
  if (count == 0) {
    return PR_FALSE;
  }
  if (count == 1) {
    vals[1] = vals[0];
    vals[2] = vals[0];
    vals[3] = vals[0];
  } else if (count == 2) {
    vals[2] = vals[0];
    vals[3] = vals[1];
  } else if (count == 3) {
    vals[3] = vals[1];
  }

  nsCSSValue::Array* arr = nsCSSValue::Array::Create(4);
  if (!arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < 4; ++i) {
    arr->Item((PRUint16)i) = vals[i];
  }
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseBorderImageRepeatValue(nsresult& aErrorCode,
                                           nsCSSValue& aValue,
                                           PRBool aAllowInherit)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }
  nsCSSValue first;
  PRInt32 mask = VARIANT_KEYWORD | (aAllowInherit ? VARIANT_INHERIT : 0);
  if (!ParseVariant(aErrorCode, first, mask,
                    nsCSSProps::kBorderImageRepeatKTable)) {
    return PR_FALSE;
  }
  if (eCSSUnit_Inherit == first.GetUnit()) {
    aValue.SetInheritValue();
    return PR_TRUE;
  }
  nsCSSValue second;
  if (!ParseVariant(aErrorCode, second, VARIANT_KEYWORD,
                    nsCSSProps::kBorderImageRepeatKTable)) {
    second = first;
  }
  nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
  if (!arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  arr->Item(0) = first;
  arr->Item(1) = second;
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseBorderImageLonghand(nsresult& aErrorCode,
                                        nsCSSProperty aPropID)
{
  nsCSSValue val;
  PRBool ok = PR_FALSE;
  switch (aPropID) {
    case eCSSProperty_border_image_source:
      ok = ParseBorderImageSourceValue(aErrorCode, val);
      break;
    case eCSSProperty_border_image_slice:
      ok = ParseBorderImageSliceValue(aErrorCode, val, PR_TRUE);
      break;
    case eCSSProperty_border_image_width:
      ok = ParseBorderImageWidthValue(aErrorCode, val, PR_TRUE);
      break;
    case eCSSProperty_border_image_outset:
      ok = ParseBorderImageOutsetValue(aErrorCode, val, PR_TRUE);
      break;
    case eCSSProperty_border_image_repeat:
      ok = ParseBorderImageRepeatValue(aErrorCode, val, PR_TRUE);
      break;
    default:
      return PR_FALSE;
  }
  if (!ok || !ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  AppendValue(aPropID, val);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseBorderImage(nsresult& aErrorCode)
{
  if (!RZBorderImageBlendPrefEnabled()) {
    return PR_FALSE;
  }

  nsCSSValue sourceVal;
  nsCSSValue sliceVal;
  nsCSSValue widthVal;
  nsCSSValue outsetVal;
  nsCSSValue repeatVal;
  PRBool gotSource = PR_FALSE;
  PRBool gotSlice = PR_FALSE;
  PRBool gotWidth = PR_FALSE;
  PRBool gotOutset = PR_FALSE;
  PRBool gotRepeat = PR_FALSE;

  /* Check for standalone 'inherit' */
  if (GetToken(aErrorCode, PR_TRUE)) {
    if (eCSSToken_Ident == mToken.mType &&
        eCSSKeyword_inherit == nsCSSKeywords::LookupKeyword(mToken.mIdent)) {
      if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      nsCSSValue inh;
      inh.SetInheritValue();
      AppendValue(eCSSProperty_border_image_source, inh);
      AppendValue(eCSSProperty_border_image_slice, inh);
      AppendValue(eCSSProperty_border_image_width, inh);
      AppendValue(eCSSProperty_border_image_outset, inh);
      AppendValue(eCSSProperty_border_image_repeat, inh);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    UngetToken();
  } else {
    return PR_FALSE;
  }

  PRInt32 iter;
  for (iter = 0; iter < 3; ++iter) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    UngetToken();
    if (!gotSlice && ParseBorderImageSliceValue(aErrorCode, sliceVal, PR_FALSE)) {
      gotSlice = PR_TRUE;
      if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
        if (ParseBorderImageWidthValue(aErrorCode, widthVal, PR_FALSE)) {
          gotWidth = PR_TRUE;
        }
        if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
          if (!ParseBorderImageOutsetValue(aErrorCode, outsetVal, PR_FALSE)) {
            return PR_FALSE;
          }
          gotOutset = PR_TRUE;
        } else if (!gotWidth) {
          return PR_FALSE;
        }
      }
      continue;
    }
    if (!gotRepeat && ParseBorderImageRepeatValue(aErrorCode, repeatVal, PR_FALSE)) {
      gotRepeat = PR_TRUE;
      continue;
    }
    if (!gotSource && ParseBorderImageSourceValue(aErrorCode, sourceVal)) {
      if (eCSSUnit_Inherit == sourceVal.GetUnit()) {
        return PR_FALSE;
      }
      gotSource = PR_TRUE;
      continue;
    }
    break;
  }

  if ((!gotSource && !gotSlice && !gotRepeat) ||
      !ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }

  /* Supply CSS initial values for omitted subproperties */
  if (!gotSource) {
    sourceVal.SetNoneValue();
  }
  if (!gotSlice) {
    sliceVal.SetInitialValue();
  }
  if (!gotWidth) {
    widthVal.SetInitialValue();
  }
  if (!gotOutset) {
    outsetVal.SetInitialValue();
  }
  if (!gotRepeat) {
    repeatVal.SetInitialValue();
  }

  AppendValue(eCSSProperty_border_image_source, sourceVal);
  AppendValue(eCSSProperty_border_image_slice, sliceVal);
  AppendValue(eCSSProperty_border_image_width, widthVal);
  AppendValue(eCSSProperty_border_image_outset, outsetVal);
  AppendValue(eCSSProperty_border_image_repeat, repeatVal);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla: format computed border-image-* values for nsComputedDOMStyle */

static void
RZAppendBIScalar(const nsCSSValue& aVal, nsCSSProperty aProp, nsAString& aOut)
{
  nsCSSUnit u = aVal.GetUnit();
  if (eCSSUnit_Auto == u) {
    aOut.AppendLiteral("auto");
  } else if (eCSSUnit_None == u) {
    aOut.AppendLiteral("none");
  } else if (eCSSUnit_Enumerated == u) {
    AppendASCIItoUTF16(
      nsCSSProps::ValueToKeyword(aVal.GetIntValue(),
                                 nsCSSProps::kBorderImageRepeatKTable),
      aOut);
  } else if (eCSSUnit_URL == u || eCSSUnit_Image == u) {
    aOut.AppendLiteral("url(\"");
    const PRUnichar* urlStr = aVal.GetOriginalURLValue();
    if (urlStr) {
      aOut.Append(urlStr);
    }
    aOut.AppendLiteral("\")");
  } else if (eCSSUnit_Array == u && eCSSProperty_border_image_source == aProp) {
    nsCSSValue::Array* arr = aVal.GetArrayValue();
    if (arr && arr->Count() >= 1 && eCSSUnit_String == arr->Item(0).GetUnit()) {
      nsAutoString name;
      arr->Item(0).GetStringValue(name);
      aOut.Append(name);
      aOut.AppendLiteral("(...)");
    }
  } else if (eCSSUnit_Percent == u) {
    char buf[32];
    PR_snprintf(buf, sizeof(buf), "%g%%", aVal.GetPercentValue() * 100.0f);
    aOut.AppendASCII(buf);
  } else if (eCSSUnit_Number == u) {
    char buf[32];
    PR_snprintf(buf, sizeof(buf), "%g", aVal.GetFloatValue());
    aOut.AppendASCII(buf);
  } else if (aVal.IsLengthUnit()) {
    char buf[32];
    PR_snprintf(buf, sizeof(buf), "%g", aVal.GetFloatValue());
    aOut.AppendASCII(buf);
    switch (u) {
      case eCSSUnit_Pixel: aOut.AppendLiteral("px"); break;
      case eCSSUnit_EM:    aOut.AppendLiteral("em"); break;
      case eCSSUnit_XHeight: aOut.AppendLiteral("ex"); break;
      case eCSSUnit_Inch:  aOut.AppendLiteral("in"); break;
      case eCSSUnit_Millimeter: aOut.AppendLiteral("mm"); break;
      case eCSSUnit_Centimeter: aOut.AppendLiteral("cm"); break;
      case eCSSUnit_Point: aOut.AppendLiteral("pt"); break;
      case eCSSUnit_Pica:  aOut.AppendLiteral("pc"); break;
      default: break;
    }
  }
}

void
RZFormatBorderImageProperty(const nsStyleBorder* aBorder,
                            nsCSSProperty aProp,
                            nsAString& aOut)
{
  const nsRZBorderImageData* bi = aBorder ? aBorder->mBorderImage : nsnull;
  if (eCSSProperty_border_image_source == aProp) {
    if (bi && eCSSUnit_Null != bi->mSource.GetUnit() &&
        eCSSUnit_None != bi->mSource.GetUnit()) {
      RZAppendBIScalar(bi->mSource, aProp, aOut);
    } else {
      aOut.AssignLiteral("none");
    }
    return;
  }
  if (eCSSProperty_border_image_slice == aProp) {
    if (bi && eCSSUnit_Array == bi->mSlice.GetUnit()) {
      nsCSSValue::Array* arr = bi->mSlice.GetArrayValue();
      if (arr && arr->Count() == 5) {
        PRUint16 i;
        for (i = 0; i < 4; ++i) {
          if (i > 0) aOut.Append(PRUnichar(' '));
          RZAppendBIScalar(arr->Item(i), aProp, aOut);
        }
        if (eCSSUnit_Integer == arr->Item(4).GetUnit() &&
            arr->Item(4).GetIntValue() != 0) {
          aOut.AppendLiteral(" fill");
        }
        return;
      }
    }
    aOut.AssignLiteral("100%");
    return;
  }
  if (eCSSProperty_border_image_width == aProp) {
    if (bi && eCSSUnit_Array == bi->mWidth.GetUnit()) {
      nsCSSValue::Array* arr = bi->mWidth.GetArrayValue();
      if (arr && arr->Count() == 4) {
        PRUint16 i;
        for (i = 0; i < 4; ++i) {
          if (i > 0) aOut.Append(PRUnichar(' '));
          RZAppendBIScalar(arr->Item(i), aProp, aOut);
        }
        return;
      }
    }
    aOut.AssignLiteral("1");
    return;
  }
  if (eCSSProperty_border_image_outset == aProp) {
    if (bi && eCSSUnit_Array == bi->mOutset.GetUnit()) {
      nsCSSValue::Array* arr = bi->mOutset.GetArrayValue();
      if (arr && arr->Count() == 4) {
        PRUint16 i;
        for (i = 0; i < 4; ++i) {
          if (i > 0) aOut.Append(PRUnichar(' '));
          RZAppendBIScalar(arr->Item(i), aProp, aOut);
        }
        return;
      }
    }
    aOut.AssignLiteral("0");
    return;
  }
  if (eCSSProperty_border_image_repeat == aProp) {
    if (bi && eCSSUnit_Array == bi->mRepeat.GetUnit()) {
      nsCSSValue::Array* arr = bi->mRepeat.GetArrayValue();
      if (arr && arr->Count() == 2) {
        RZAppendBIScalar(arr->Item(0), aProp, aOut);
        if (!(arr->Item(0) == arr->Item(1))) {
          aOut.Append(PRUnichar(' '));
          RZAppendBIScalar(arr->Item(1), aProp, aOut);
        }
        return;
      }
    }
    aOut.AssignLiteral("stretch");
    return;
  }
}
