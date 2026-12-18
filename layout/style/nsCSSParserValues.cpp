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

/* RetroZilla (card 193): modern CSS value parsing translation unit
   (ParseTransformList/ParseTransformOrigin/individual transforms,
   ParseGradientValue/background-image, mask shorthand/position,
   background/background-position, border shorthands, flex shorthands,
   and the calc()/min()/max()/clamp() math functions).  Compiled as its
   own TU (listed in Makefile.in). */

#include "nsCSSParserInternal.h"
#include "nsContentUtils.h"

PRBool CSSParserImpl::ParseAzimuth(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ParseVariant(aErrorCode, aValue, VARIANT_HK | VARIANT_ANGLE, 
                   nsCSSProps::kAzimuthKTable)) {
    if (eCSSUnit_Enumerated == aValue.GetUnit()) {
      PRInt32 intValue = aValue.GetIntValue();
      if ((NS_STYLE_AZIMUTH_LEFT_SIDE <= intValue) && 
          (intValue <= NS_STYLE_AZIMUTH_BEHIND)) {  // look for optional modifier
        nsCSSValue  modifier;
        if (ParseEnum(aErrorCode, modifier, nsCSSProps::kAzimuthKTable)) {
          PRInt32 enumValue = modifier.GetIntValue();
          if (((intValue == NS_STYLE_AZIMUTH_BEHIND) && 
               (NS_STYLE_AZIMUTH_LEFT_SIDE <= enumValue) && (enumValue <= NS_STYLE_AZIMUTH_RIGHT_SIDE)) ||
              ((enumValue == NS_STYLE_AZIMUTH_BEHIND) && 
               (NS_STYLE_AZIMUTH_LEFT_SIDE <= intValue) && (intValue <= NS_STYLE_AZIMUTH_RIGHT_SIDE))) {
            aValue.SetIntValue(intValue | enumValue, eCSSUnit_Enumerated);
            return PR_TRUE;
          }
          // Put the unknown identifier back and return
          UngetToken();
          return PR_FALSE;
        }
      }
    }
    return PR_TRUE;
  }
  return PR_FALSE;
}

/* calc(100% - L) is the same position as "right L" or "bottom L", which
   painting already understands, so store it that way.  Returns PR_FALSE for
   the other calc() forms, which positions do not support.  Plain values are
   left alone. */
PRBool
RZCalcToEdgeOffset(nsCSSValue& aValue)
{
  if (eCSSUnit_Array != aValue.GetUnit()) {
    return PR_TRUE;
  }
  nsCSSValue::Array* calc = aValue.GetArrayValue();
  if (!calc || 2 != calc->Count() ||
      eCSSUnit_Enumerated != calc->Item(0).GetUnit() ||
      NS_CSS_MATH_CALC != calc->Item(0).GetIntValue() ||
      eCSSUnit_Array != calc->Item(1).GetUnit()) {
    return PR_FALSE;
  }
  nsCSSValue::Array* sub = calc->Item(1).GetArrayValue();
  if (!sub || 3 != sub->Count() ||
      eCSSUnit_Enumerated != sub->Item(0).GetUnit() ||
      NS_CSS_MATH_SUB != sub->Item(0).GetIntValue() ||
      eCSSUnit_Percent != sub->Item(1).GetUnit() ||
      1.0f != sub->Item(1).GetPercentValue() ||
      !sub->Item(2).IsLengthUnit()) {
    return PR_FALSE;
  }
  nsCSSValue::Array* edge = nsCSSValue::Array::Create(2);
  if (!edge) {
    return PR_FALSE;
  }
  edge->Item(0).SetIntValue(100, eCSSUnit_Enumerated);
  edge->Item(1) = sub->Item(2);
  aValue.SetArrayValue(edge, eCSSUnit_Array);
  return PR_TRUE;
}

static nsCSSValue
BackgroundPositionMaskToCSSValue(PRInt32 aMask, PRBool isX)
{
  PRInt32 pct = 50;
  if (isX) {
    if (aMask & BG_LEFT) {
      pct = 0;
    }
    else if (aMask & BG_RIGHT) {
      pct = 100;
    }
  }
  else {
    if (aMask & BG_TOP) {
      pct = 0;
    }
    else if (aMask & BG_BOTTOM) {
      pct = 100;
    }
  }

  return nsCSSValue(pct, eCSSUnit_Enumerated);
}

/* RetroZilla: feature gate for the modern background syntax: '/'
   background-size in the shorthand, comma-separated multi-layer
   backgrounds, and 3/4-value edge-offset background-position.  When the
   pref is off the parsers below fall back to the legacy single-layer,
   two-value behavior. */
static PRBool
RZBackgroundModernEnabled()
{
  return nsContentUtils::GetBoolPref("layout.css.background-modern.enabled",
                                     PR_TRUE);
}

/* RetroZilla: free a list of per-layer value arrays built by
   ParseBackground. */
static void
RZFreeBackgroundLayers(nsVoidArray& aLayers)
{
  PRInt32 i;
  for (i = 0; i < aLayers.Count(); i++) {
    delete[] NS_STATIC_CAST(nsCSSValue*, aLayers.ElementAt(i));
  }
  aLayers.Clear();
}

/* RetroZilla: parse one background-size value list (one or two of
   cover/contain/auto/length/percent) as it appears after '/' inside the
   background shorthand.  Unlike ParseSizeValue this does not require the
   end of the property after each component. */
PRBool
CSSParserImpl::ParseBackgroundLayerSize(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok && items.Count() < 2) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      ok = PR_FALSE;
      break;
    }
    nsCSSValue* v = new nsCSSValue();
    if (! v) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Ident == mToken.mType) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("cover") ||
          mToken.mIdent.LowerCaseEqualsLiteral("contain")) {
        v->SetStringValue(mToken.mIdent, eCSSUnit_String);
      }
      else {
        nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
        if (eCSSKeyword_auto == kw) {
          v->SetIntValue(kw, eCSSUnit_Enumerated);
        }
        else {
          delete v;
          UngetToken();
          break;
        }
      }
    }
    else if (eCSSToken_Number == mToken.mType ||
             eCSSToken_Percentage == mToken.mType ||
             eCSSToken_Dimension == mToken.mType) {
      UngetToken();
      if (! ParseVariant(aErrorCode, *v, VARIANT_LP, nsnull)) {
        delete v;
        ok = PR_FALSE;
        break;
      }
    }
    else {
      delete v;
      UngetToken();
      break;
    }
    items.AppendElement(v);
  }
  if (! ok || 0 == items.Count()) {
    PRInt32 j;
    for (j = 0; j < items.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 count = items.Count();
  if (1 == count) {
    nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
    aValue = *v;
    delete v;
  }
  else {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      PRInt32 j;
      for (j = 0; j < count; j++) {
        delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
      }
      return PR_FALSE;
    }
    PRInt32 i;
    for (i = 0; i < count; i++) {
      arr->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    }
    aValue.SetArrayValue(arr, eCSSUnit_Array);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla: parse a background-position value sequence of 1-4 components
   (keywords left/center/right/top/bottom or lengths/percentages) into the
   x/y subproperty values.  With the modern pref enabled, 3- and 4-value
   forms encode edge offsets ("right 10px bottom 20px") as an
   eCSSUnit_Array pair { Enumerated(0 or 100 edge keyword), offset } per
   axis; 0/100 match kBackgroundXPositionKTable / kBackgroundYPositionKTable
   so the value still serializes as "right 10px" etc. */
PRBool
CSSParserImpl::ParseBackgroundLayerPosition(nsresult& aErrorCode,
                                            nsCSSValue& aX, nsCSSValue& aY)
{
  PRBool modern = RZBackgroundModernEnabled();
  nsCSSValue comps[4];
  PRInt32 masks[4] = { 0, 0, 0, 0 };
  PRBool isKw[4] = { PR_FALSE, PR_FALSE, PR_FALSE, PR_FALSE };
  PRInt32 count = 0;
  while (count < 4) {
    if (! GetToken(aErrorCode, PR_TRUE)) {
      break; // eof ends the sequence
    }
    if (eCSSToken_Ident == mToken.mType) {
      nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
      PRInt32 mask = 0;
      if (eCSSKeyword_left == kw) mask = BG_LEFT;
      else if (eCSSKeyword_right == kw) mask = BG_RIGHT;
      else if (eCSSKeyword_top == kw) mask = BG_TOP;
      else if (eCSSKeyword_bottom == kw) mask = BG_BOTTOM;
      else if (eCSSKeyword_center == kw) mask = BG_CENTER;
      if (0 == mask) {
        UngetToken();
        break;
      }
      masks[count] = mask;
      isKw[count] = PR_TRUE;
      count++;
    }
    else if (eCSSToken_Number == mToken.mType ||
             eCSSToken_Percentage == mToken.mType ||
             eCSSToken_Dimension == mToken.mType ||
             (eCSSToken_Function == mToken.mType &&
              mToken.mIdent.LowerCaseEqualsLiteral("calc"))) {
      UngetToken();
      if (! ParseVariant(aErrorCode, comps[count], VARIANT_LP, nsnull) ||
          ! RZCalcToEdgeOffset(comps[count])) {
        return PR_FALSE;
      }
      isKw[count] = PR_FALSE;
      count++;
    }
    else {
      UngetToken();
      break;
    }
  }
  if (count < 1) {
    return PR_FALSE;
  }
  if (! modern && count > 2) {
    return PR_FALSE;
  }

  if (count <= 2) {
    /* legacy 1-2 value forms */
    if (1 == count && ! isKw[0]) {
      // one length/percent: horizontal only, vertical defaults to 50%
      aX = comps[0];
      aY.SetPercentValue(0.5f);
      return PR_TRUE;
    }
    if (isKw[0] && (1 == count || isKw[1])) {
      PRInt32 mask = masks[0] | (2 == count ? masks[1] : 0);
      if (2 == count) {
        if ((mask & BG_LEFT) && (mask & BG_RIGHT)) return PR_FALSE;
        if ((mask & BG_TOP) && (mask & BG_BOTTOM)) return PR_FALSE;
      }
      aX = BackgroundPositionMaskToCSSValue(mask, PR_TRUE);
      aY = BackgroundPositionMaskToCSSValue(mask, PR_FALSE);
      return PR_TRUE;
    }
    if (! isKw[0] && 2 == count && ! isKw[1]) {
      aX = comps[0];
      aY = comps[1];
      return PR_TRUE;
    }
    if (isKw[0] && ! isKw[1]) {
      // The keyword can only be 'center', 'left', or 'right'
      if (! (masks[0] & BG_CLR)) return PR_FALSE;
      aX = BackgroundPositionMaskToCSSValue(masks[0], PR_TRUE);
      aY = comps[1];
      return PR_TRUE;
    }
    // length/percentage followed by a keyword
    if (! (masks[1] & BG_CTB)) return PR_FALSE;
    aX = comps[0];
    aY = BackgroundPositionMaskToCSSValue(masks[1], PR_FALSE);
    return PR_TRUE;
  }

  /* modern 3-4 value forms with edge offsets */
  PRInt32 xKw = 0, yKw = 0;        // plain keyword masks per axis
  PRInt32 xEdge = -1, yEdge = -1;   // 0 = left/top edge, 1 = right/bottom edge
  nsCSSValue xOff, yOff;
  nsCSSValue xVal, yVal;
  PRBool xValSet = PR_FALSE, yValSet = PR_FALSE;
  PRInt32 i = 0;
  while (i < count) {
    if (isKw[i]) {
      PRInt32 m = masks[i];
      if (BG_CENTER == m) {
        // 'center' applies to whichever axis is still free
        if (! xKw && xEdge < 0 && ! xValSet) { xKw = m; }
        else if (! yKw && yEdge < 0 && ! yValSet) { yKw = m; }
        else return PR_FALSE;
        i++;
      }
      else if (m & (BG_LEFT | BG_RIGHT)) {
        if (xKw || xEdge >= 0 || xValSet) return PR_FALSE;
        if ((i + 1 < count) && ! isKw[i + 1]) {
          xEdge = (m & BG_RIGHT) ? 1 : 0;
          xOff = comps[i + 1];
          i += 2;
        }
        else {
          xKw = m;
          i++;
        }
      }
      else {
        if (yKw || yEdge >= 0 || yValSet) return PR_FALSE;
        if ((i + 1 < count) && ! isKw[i + 1]) {
          yEdge = (m & BG_BOTTOM) ? 1 : 0;
          yOff = comps[i + 1];
          i += 2;
        }
        else {
          yKw = m;
          i++;
        }
      }
    }
    else {
      if (! xValSet && ! xKw && xEdge < 0) {
        xVal = comps[i];
        xValSet = PR_TRUE;
      }
      else if (! yValSet && ! yKw && yEdge < 0) {
        yVal = comps[i];
        yValSet = PR_TRUE;
      }
      else {
        return PR_FALSE;
      }
      i++;
    }
  }

  if (xEdge >= 0) {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    arr->Item(0).SetIntValue(xEdge ? 100 : 0, eCSSUnit_Enumerated);
    arr->Item(1) = xOff;
    aX.SetArrayValue(arr, eCSSUnit_Array);
  }
  else if (xKw) {
    aX = BackgroundPositionMaskToCSSValue(xKw, PR_TRUE);
  }
  else if (xValSet) {
    aX = xVal;
  }
  else {
    aX.SetIntValue(50, eCSSUnit_Enumerated); // center
  }

  if (yEdge >= 0) {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    arr->Item(0).SetIntValue(yEdge ? 100 : 0, eCSSUnit_Enumerated);
    arr->Item(1) = yOff;
    aY.SetArrayValue(arr, eCSSUnit_Array);
  }
  else if (yKw) {
    aY = BackgroundPositionMaskToCSSValue(yKw, PR_FALSE);
  }
  else if (yValSet) {
    aY = yVal;
  }
  else {
    aY.SetIntValue(50, eCSSUnit_Enumerated); // center
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseBackground(nsresult& aErrorCode)
{
  const PRInt32 numProps = 9;
  static const nsCSSProperty kBackgroundIDs[numProps] = {
    eCSSProperty_background_color,
    eCSSProperty_background_image,
    eCSSProperty_background_repeat,
    eCSSProperty_background_attachment,
    eCSSProperty_background_x_position,
    eCSSProperty_background_y_position,
    eCSSProperty_background_size,
    eCSSProperty__moz_background_origin,
    eCSSProperty__moz_background_clip
  };

  PRBool modern = RZBackgroundModernEnabled();

  /* css-wide keywords apply to every subproperty */
  {
    nsresult kwErr = NS_OK;
    if (GetToken(kwErr, PR_TRUE)) {
      if (eCSSToken_Ident == mToken.mType) {
        nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
        if (eCSSKeyword_inherit == kw || eCSSKeyword_initial == kw ||
            eCSSKeyword__moz_initial == kw) {
          if (eCSSKeyword_initial == kw) {
            kw = eCSSKeyword__moz_initial;
          }
          if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
            nsCSSValue wide;
            wide.SetIntValue(kw, eCSSUnit_Enumerated);
            PRInt32 wi;
            for (wi = 0; wi < numProps; wi++) {
              AppendValue(kBackgroundIDs[wi], wide);
            }
            nsCSSValue initial;
            initial.SetInitialValue();
            AppendValue(eCSSProperty__moz_background_inline_policy, initial);
            aErrorCode = NS_OK;
            return PR_TRUE;
          }
          return PR_FALSE;
        }
      }
      UngetToken();
    }
    aErrorCode = NS_OK;
  }

  nsVoidArray layers;   // nsCSSValue[numProps] per layer
  nsVoidArray founds;   // PRInt32 found-mask per layer
  PRBool ok = PR_TRUE;
  for (;;) {
    nsCSSValue* vals = new nsCSSValue[numProps];
    if (! vals) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    PRInt32 found = 0;
    PRBool layerDone = PR_FALSE;
    SetParsingCompoundProperty(PR_TRUE);
    while (! layerDone) {
      if (! GetToken(aErrorCode, PR_TRUE)) {
        layerDone = PR_TRUE; // eof ends the layer
        break;
      }
      if (eCSSToken_Symbol == mToken.mType) {
        if (',' == mToken.mSymbol) {
          UngetToken();
          layerDone = PR_TRUE;
          break;
        }
        if (';' == mToken.mSymbol || '}' == mToken.mSymbol ||
            '!' == mToken.mSymbol) {
          /* end of the declaration: let ExpectEndProperty see it */
          UngetToken();
          layerDone = PR_TRUE;
          break;
        }
        if ('/' == mToken.mSymbol && modern) {
          if (found & 0x40) { // size may only appear once per layer
            ok = PR_FALSE;
            layerDone = PR_TRUE;
            break;
          }
          if (! ParseBackgroundLayerSize(aErrorCode, vals[6])) {
            ok = PR_FALSE;
            layerDone = PR_TRUE;
            break;
          }
          found |= 0x40;
          continue;
        }
        ok = PR_FALSE;
        layerDone = PR_TRUE;
        break;
      }
      if (eCSSToken_Ident == mToken.mType) {
        nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
        if (eCSSKeyword_left == kw || eCSSKeyword_right == kw ||
            eCSSKeyword_top == kw || eCSSKeyword_bottom == kw ||
            eCSSKeyword_center == kw) {
          if (found & 0x30) { // position may only appear once per layer
            ok = PR_FALSE;
            layerDone = PR_TRUE;
            break;
          }
          UngetToken();
          if (! ParseBackgroundLayerPosition(aErrorCode, vals[4], vals[5])) {
            ok = PR_FALSE;
            layerDone = PR_TRUE;
            break;
          }
          found |= 0x30;
          continue;
        }
      }
      if (eCSSToken_Number == mToken.mType ||
          eCSSToken_Percentage == mToken.mType ||
          eCSSToken_Dimension == mToken.mType) {
        if (found & 0x30) {
          ok = PR_FALSE;
          layerDone = PR_TRUE;
          break;
        }
        UngetToken();
        if (! ParseBackgroundLayerPosition(aErrorCode, vals[4], vals[5])) {
          ok = PR_FALSE;
          layerDone = PR_TRUE;
          break;
        }
        found |= 0x30;
        continue;
      }
      /* everything else: try the remaining single-value subproperties */
      UngetToken();
      if (! (found & 0x02) &&
          ParseSingleBackgroundImage(aErrorCode, vals[1])) {
        found |= 0x02;
        continue;
      }
      if (! (found & 0x04) &&
          ParseSingleValueProperty(aErrorCode, vals[2],
                                   eCSSProperty_background_repeat)) {
        found |= 0x04;
        continue;
      }
      if (! (found & 0x08) &&
          ParseSingleValueProperty(aErrorCode, vals[3],
                                   eCSSProperty_background_attachment)) {
        found |= 0x08;
        continue;
      }
      if (modern && ! (found & 0x80) &&
          ParseSingleValueProperty(aErrorCode, vals[7],
                                   eCSSProperty__moz_background_origin)) {
        found |= 0x80;
        /* the first <box> value also sets clip, but a second <box> value
           may still override the clip (bit 0x200 marks a copied clip) */
        if (! (found & 0x100)) {
          vals[8] = vals[7];
          found |= 0x100 | 0x200;
        }
        continue;
      }
      if (modern && ! (found & 0x100) &&
          ParseSingleValueProperty(aErrorCode, vals[8],
                                   eCSSProperty__moz_background_clip)) {
        found |= 0x100;
        continue;
      }
      if (modern && (found & 0x200) &&
          ParseSingleValueProperty(aErrorCode, vals[8],
                                   eCSSProperty__moz_background_clip)) {
        /* second <box> value: overrides the copied clip with origin's */
        found |= 0x100;
        found &= ~0x200;
        continue;
      }
      if (! (found & 0x01) &&
          ParseSingleValueProperty(aErrorCode, vals[0],
                                   eCSSProperty_background_color)) {
        found |= 0x01;
        continue;
      }
      ok = PR_FALSE;
      layerDone = PR_TRUE;
      break;
    }
    SetParsingCompoundProperty(PR_FALSE);
    /* reject css-wide keywords mixed into a layer */
    if (ok) {
      PRInt32 ci;
      for (ci = 0; ci < numProps; ci++) {
        nsCSSUnit u = vals[ci].GetUnit();
        if (eCSSUnit_Inherit == u || eCSSUnit_Initial == u) {
          ok = PR_FALSE;
          break;
        }
      }
    }
    if (! ok || found < 1) {
      delete[] vals;
      if (found < 1) ok = PR_FALSE;
      break;
    }
    layers.AppendElement(vals);
    founds.AppendElement((void*)(long)found);
    if (! ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
      break;
    }
    if (! modern) {
      ok = PR_FALSE; // comma-separated layers need the modern pref
      break;
    }
  }

  PRInt32 nLayers = layers.Count();
  if (! ok || nLayers < 1) {
    RZFreeBackgroundLayers(layers);
    return PR_FALSE;
  }

  /* fill in per-layer defaults; background-color is only allowed in the
     final (bottom-most) layer */
  PRInt32 li;
  for (li = 0; li < nLayers; li++) {
    nsCSSValue* vals = NS_STATIC_CAST(nsCSSValue*, layers.ElementAt(li));
    PRInt32 found = (PRInt32)(long)founds.ElementAt(li);
    if ((found & 0x01) && li < nLayers - 1) {
      RZFreeBackgroundLayers(layers);
      return PR_FALSE;
    }
    if (0 == (found & 0x01)) {
      vals[0].SetIntValue(NS_STYLE_BG_COLOR_TRANSPARENT, eCSSUnit_Enumerated);
    }
    if (0 == (found & 0x02)) {
      vals[1].SetNoneValue();
    }
    if (0 == (found & 0x04)) {
      vals[2].SetIntValue(NS_STYLE_BG_REPEAT_XY, eCSSUnit_Enumerated);
    }
    if (0 == (found & 0x08)) {
      vals[3].SetIntValue(NS_STYLE_BG_ATTACHMENT_SCROLL, eCSSUnit_Enumerated);
    }
    if (0 == (found & 0x30)) {
      vals[4].SetPercentValue(0.0f);
      vals[5].SetPercentValue(0.0f);
    }
    if (0 == (found & 0x40)) {
      vals[6].SetIntValue(eCSSKeyword_auto, eCSSUnit_Enumerated);
    }
    if (0 == (found & 0x80)) {
      vals[7].SetIntValue(NS_STYLE_BG_ORIGIN_PADDING, eCSSUnit_Enumerated);
    }
    if (0 == (found & 0x100)) {
      vals[8].SetIntValue(NS_STYLE_BG_CLIP_BORDER, eCSSUnit_Enumerated);
    }
  }

  if (1 == nLayers) {
    nsCSSValue* vals = NS_STATIC_CAST(nsCSSValue*, layers.ElementAt(0));
    PRInt32 pi;
    for (pi = 0; pi < numProps; pi++) {
      AppendValue(kBackgroundIDs[pi], vals[pi]);
    }
  }
  else {
    /* multi-layer: each subproperty becomes a tagged "layer-list" array
       with one item per layer */
    PRInt32 pi;
    for (pi = 0; pi < numProps; pi++) {
      nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)(nLayers + 1));
      if (! arr) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        RZFreeBackgroundLayers(layers);
        return PR_FALSE;
      }
      arr->Item(0).SetStringValue(NS_LITERAL_STRING("layer-list"), eCSSUnit_String);
      for (li = 0; li < nLayers; li++) {
        arr->Item((PRUint16)(li + 1)) =
          NS_STATIC_CAST(nsCSSValue*, layers.ElementAt(li))[pi];
      }
      nsCSSValue listValue;
      listValue.SetArrayValue(arr, eCSSUnit_Array);
      AppendValue(kBackgroundIDs[pi], listValue);
    }
  }
  RZFreeBackgroundLayers(layers);

  /* background-inline-policy is not settable from the shorthand: reset it */
  nsCSSValue initial;
  initial.SetInitialValue();
  AppendValue(eCSSProperty__moz_background_inline_policy, initial);

  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 169): mask-position longhand: 1-2 values, each a
   left/center/right/top/bottom keyword or a length/percent.  Stored as an
   eCSSUnit_Array (or a single plain value for the 1-value form). */
PRBool
CSSParserImpl::ParseMaskPosition(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok && items.Count() < 2) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      ok = PR_FALSE;
      break;
    }
    /* inside the mask shorthand, '/' starts the mask-size part */
    if (IsParsingCompoundProperty() &&
        eCSSToken_Symbol == mToken.mType && mToken.mSymbol == '/') {
      UngetToken();
      break;
    }
    nsCSSValue* v = new nsCSSValue();
    if (! v) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Ident == mToken.mType) {
      nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
      if (eCSSKeyword_left == kw || eCSSKeyword_right == kw ||
          eCSSKeyword_top == kw || eCSSKeyword_bottom == kw ||
          eCSSKeyword_center == kw || eCSSKeyword_inherit == kw ||
          eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
        if (eCSSKeyword_initial == kw) {
          kw = eCSSKeyword__moz_initial;
        }
        v->SetIntValue(kw, eCSSUnit_Enumerated);
      }
      else {
        delete v;
        ok = PR_FALSE;
        break;
      }
    }
    else {
      UngetToken();
      if (! ParseVariant(aErrorCode, *v, VARIANT_LP, nsnull)) {
        delete v;
        ok = PR_FALSE;
        break;
      }
    }
    items.AppendElement(v);
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
  }
  if (! ok || 0 == items.Count()) {
    PRInt32 j;
    for (j = 0; j < items.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 count = items.Count();
  if (1 == count) {
    aValue = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
    delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
  }
  else {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      PRInt32 j;
      for (j = 0; j < count; j++) {
        delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
      }
      return PR_FALSE;
    }
    PRInt32 i;
    for (i = 0; i < count; i++) {
      arr->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    }
    aValue.SetArrayValue(arr, eCSSUnit_Array);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 169): mask shorthand:
   mask: <mask-image> || <mask-repeat> || <mask-position> [ / <mask-size> ] */
PRBool CSSParserImpl::ParseMask(nsresult& aErrorCode)
{
  const PRInt32 numProps = 4;
  static const nsCSSProperty kMaskIDs[numProps] = {
    eCSSProperty_mask_image,
    eCSSProperty_mask_repeat,
    eCSSProperty_mask_position,
    eCSSProperty_mask_size
  };

  nsCSSValue values[numProps];
  PRInt32 found = ParseChoice(aErrorCode, values, kMaskIDs, numProps);
  if ((found < 1) || (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE))) {
    return PR_FALSE;
  }

  // Provide missing values
  if ((found & 0x01) == 0) {
    values[0].SetNoneValue();
  }
  if ((found & 0x02) == 0) {
    values[1].SetIntValue(NS_STYLE_BG_REPEAT_XY, eCSSUnit_Enumerated);
  }
  if ((found & 0x04) == 0) {
    // default mask-position: 0% 0%
    nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    arr->Item(0).SetPercentValue(0.0f);
    arr->Item(1).SetPercentValue(0.0f);
    values[2].SetArrayValue(arr, eCSSUnit_Array);
  }
  if ((found & 0x08) == 0) {
    values[3].SetIntValue(eCSSKeyword_auto, eCSSUnit_Enumerated);
  }

  PRInt32 index;
  for (index = 0; index < numProps; ++index) {
    AppendValue(kMaskIDs[index], values[index]);
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseBackgroundPosition(nsresult& aErrorCode)
{
  /* RetroZilla: css-wide keywords apply to both position subproperties */
  nsresult kwErr = NS_OK;
  if (GetToken(kwErr, PR_TRUE)) {
    if (eCSSToken_Ident == mToken.mType) {
      nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
      if (eCSSKeyword_inherit == kw || eCSSKeyword_initial == kw ||
          eCSSKeyword__moz_initial == kw) {
        if (eCSSKeyword_initial == kw) {
          kw = eCSSKeyword__moz_initial;
        }
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          nsCSSValue wide;
          wide.SetIntValue(kw, eCSSUnit_Enumerated);
          AppendValue(eCSSProperty_background_x_position, wide);
          AppendValue(eCSSProperty_background_y_position, wide);
          aErrorCode = NS_OK;
          return PR_TRUE;
        }
        return PR_FALSE;
      }
    }
    UngetToken();
  }
  aErrorCode = NS_OK;

  /* RetroZilla: 1-4 value sequences, including 3/4-value edge offsets
     ("right 10px bottom 20px") when the modern pref is enabled */
  nsCSSValue xValue, yValue;
  if (! ParseBackgroundLayerPosition(aErrorCode, xValue, yValue)) {
    return PR_FALSE;
  }
  if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
    AppendValue(eCSSProperty_background_x_position, xValue);
    AppendValue(eCSSProperty_background_y_position, yValue);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  return PR_FALSE;
}

// These must be in CSS order (top,right,bottom,left) for indexing to work

static const nsCSSProperty kBorderStyleIDs[] = {
  eCSSProperty_border_top_style,
  eCSSProperty_border_right_style,
  eCSSProperty_border_bottom_style,
  eCSSProperty_border_left_style
};
static const nsCSSProperty kBorderWidthIDs[] = {
  eCSSProperty_border_top_width,
  eCSSProperty_border_right_width,
  eCSSProperty_border_bottom_width,
  eCSSProperty_border_left_width
};
static const nsCSSProperty kBorderColorIDs[] = {
  eCSSProperty_border_top_color,
  eCSSProperty_border_right_color,
  eCSSProperty_border_bottom_color,
  eCSSProperty_border_left_color
};
static const nsCSSProperty kBorderRadiusIDs[] = {
  eCSSProperty__moz_border_radius_topLeft,
  eCSSProperty__moz_border_radius_topRight,
  eCSSProperty__moz_border_radius_bottomRight,
  eCSSProperty__moz_border_radius_bottomLeft
};
static const nsCSSProperty kOutlineRadiusIDs[] = {
  eCSSProperty__moz_outline_radius_topLeft,
  eCSSProperty__moz_outline_radius_topRight,
  eCSSProperty__moz_outline_radius_bottomRight,
  eCSSProperty__moz_outline_radius_bottomLeft
};

PRBool CSSParserImpl::ParseBorderColor(nsresult& aErrorCode)
{
  return ParseBoxProperties(aErrorCode, mTempData.mMargin.mBorderColor,
                            kBorderColorIDs);
}

PRBool CSSParserImpl::ParseBorderSpacing(nsresult& aErrorCode)
{
  nsCSSValue  xValue;
  if (ParsePositiveVariant(aErrorCode, xValue, VARIANT_HL, nsnull)) {
    if (xValue.IsLengthUnit()) {
      // We have one length. Get the optional second length.
      nsCSSValue yValue;
      if (ParsePositiveVariant(aErrorCode, yValue, VARIANT_LENGTH, nsnull)) {
        // We have two numbers
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          mTempData.mTable.mBorderSpacing.mXValue = xValue;
          mTempData.mTable.mBorderSpacing.mYValue = yValue;
          mTempData.SetPropertyBit(eCSSProperty_border_spacing);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
    }

    // We have one length which is the horizontal spacing. Create a value for
    // the vertical spacing which is equal
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      mTempData.mTable.mBorderSpacing.SetBothValuesTo(xValue);
      mTempData.SetPropertyBit(eCSSProperty_border_spacing);
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseBorderSide(nsresult& aErrorCode,
                                      const nsCSSProperty aPropIDs[],
                                      PRBool aSetAllSides)
{
  const PRInt32 numProps = 3;
  nsCSSValue  values[numProps];

  PRInt32 found = ParseChoice(aErrorCode, values, aPropIDs, numProps);
  if ((found < 1) || (PR_FALSE == ExpectEndProperty(aErrorCode, PR_TRUE))) {
    return PR_FALSE;
  }

  if ((found & 1) == 0) { // Provide default border-width
    values[0].SetIntValue(NS_STYLE_BORDER_WIDTH_MEDIUM, eCSSUnit_Enumerated);
  }
  if ((found & 2) == 0) { // Provide default border-style
    values[1].SetNoneValue();
  }
  if ((found & 4) == 0) { // text color will be used
    values[2].SetIntValue(NS_STYLE_COLOR_MOZ_USE_TEXT_COLOR, eCSSUnit_Enumerated);
  }

  if (aSetAllSides) {
    // Parsing "border" shorthand; set all four sides to the same thing
    for (PRInt32 index = 0; index < 4; index++) {
      NS_ASSERTION(numProps == 3, "This code needs updating");
      AppendValue(kBorderWidthIDs[index], values[0]);
      AppendValue(kBorderStyleIDs[index], values[1]);
      AppendValue(kBorderColorIDs[index], values[2]);
    }   
  }
  else {
    // Just set our one side
    for (PRInt32 index = 0; index < numProps; index++) {
      AppendValue(aPropIDs[index], values[index]);
    }
  }
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseBorderStyle(nsresult& aErrorCode)
{
  return ParseBoxProperties(aErrorCode, mTempData.mMargin.mBorderStyle,
                            kBorderStyleIDs);
}

PRBool CSSParserImpl::ParseBorderWidth(nsresult& aErrorCode)
{
  return ParseBoxProperties(aErrorCode, mTempData.mMargin.mBorderWidth,
                            kBorderWidthIDs);
}

/* RetroZilla: master pref for the border-radius clip / filter extension /
   -webkit-line-clamp feature set (used by the rzTests negative control). */
static PRBool
RZClipFilterClampEnabled(void)
{
  return nsContentUtils::GetBoolPref("layout.css.clip-filter-clamp.enabled",
                                     PR_TRUE);
}

PRBool CSSParserImpl::ParseBorderRadius(nsresult& aErrorCode)
{
  /* RetroZilla: accept the elliptical syntax
     border-radius: <1-4 horizontal radii> [ / <1-4 vertical radii> ]
     The horizontal radii are stored in the four corner subproperties.
     The vertical radii are validated so the declaration is kept; the
     paint-time clip uses the stored radii for both axes (a circle for
     equal radii, which is what "border-radius: 50%" on a square box
     produces). */
  PRInt32 count = 0;
  PRInt32 index;
  nsCSSRect result;
  for (index = 0; index < 4; index++) {
    if (!ParseSingleValueProperty(aErrorCode,
                                  result.*(nsCSSRect::sides[index]),
                                  kBorderRadiusIDs[index])) {
      break;
    }
    count++;
  }
  if (0 == count) {
    return PR_FALSE;
  }

  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    /* Not the end of the property: must be the elliptical '/' part. */
    if (!RZClipFilterClampEnabled() ||
        !ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
      return PR_FALSE;
    }
    PRInt32 vcount = 0;
    nsCSSRect vresult;
    for (index = 0; index < 4; index++) {
      if (!ParseSingleValueProperty(aErrorCode,
                                    vresult.*(nsCSSRect::sides[index]),
                                    kBorderRadiusIDs[index])) {
        break;
      }
      vcount++;
    }
    if (0 == vcount || !ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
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
    mTempData.SetPropertyBit(kBorderRadiusIDs[index]);
  }
  mTempData.mMargin.mBorderRadius = result;
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseOutlineRadius(nsresult& aErrorCode)
{
  return ParseBoxProperties(aErrorCode, mTempData.mMargin.mOutlineRadius,
                            kOutlineRadiusIDs);
}

PRBool CSSParserImpl::ParseBorderColors(nsresult& aErrorCode,
                                        nsCSSValueList** aResult,
                                        nsCSSProperty aProperty)
{
  nsCSSValue value;
  if (ParseVariant(aErrorCode, value, VARIANT_HCK|VARIANT_NONE, nsCSSProps::kBorderColorKTable)) {
    nsCSSValueList* listHead = new nsCSSValueList();
    nsCSSValueList* list = listHead;
    if (!list) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    list->mValue = value;

    while (list) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        mTempData.SetPropertyBit(aProperty);
        *aResult = listHead;
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
      if (ParseVariant(aErrorCode, value, VARIANT_HCK|VARIANT_NONE, nsCSSProps::kBorderColorKTable)) {
        list->mNext = new nsCSSValueList();
        list = list->mNext;
        if (list)
          list->mValue = value;
        else
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      }
      else
        break;
    }
    delete listHead;
  }
  return PR_FALSE;
}


/* RetroZilla (card 030/145): the CSS Grid parsing routines
   (ParseGridListItem, ParseGridList, ParseGridTrackList, ParseGridLineList,
   ParseGridGap, ParseGridTemplateAreas, ParseGridArea, ParseGridTemplate)
   live in nsCSSParserGrid.cpp. */

/* RetroZilla (card 035): parse the transform property.  A whitespace-
   separated list of transform functions; each function is stored as a
   nested eCSSUnit_Array whose Item(0) is the function name (String) and
   Items 1..n are its arguments (Number / length / percent / angle).
   "none" is stored as an Enumerated keyword. */
PRBool
CSSParserImpl::ParseTransformList(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue first;
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
        eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        if (eCSSKeyword_initial == kw) {
          kw = eCSSKeyword__moz_initial;
        }
        first.SetIntValue(kw, eCSSUnit_Enumerated);
        AppendValue(aPropID, first);
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  }
  UngetToken();

  nsVoidArray fns;
  PRBool ok = PR_TRUE;
  while (ok) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Function != mToken.mType) {
      ok = PR_FALSE;
      break;
    }
    nsVoidArray fnItems;
    nsCSSValue* name = new nsCSSValue();
    if (! name) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    name->SetStringValue(mToken.mIdent, eCSSUnit_String);
    fnItems.AppendElement(name);
    if (! ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }
    PRBool firstArg = PR_TRUE;
    for (;;) {
      if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
        ok = PR_FALSE;
        break;
      }
      if (mToken.IsSymbol(')')) {
        break;
      }
      if (! firstArg) {
        if (! mToken.IsSymbol(',')) {
          ok = PR_FALSE;
          break;
        }
        if (! GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
        if (mToken.IsSymbol(')')) {
          break;
        }
      }
      UngetToken();
      nsCSSValue* arg = new nsCSSValue();
      if (! arg ||
          ! ParseVariant(aErrorCode, *arg,
                         VARIANT_NUMBER | VARIANT_LENGTH | VARIANT_PERCENT |
                         VARIANT_ANGLE, nsnull)) {
        delete arg;
        ok = PR_FALSE;
        break;
      }
      fnItems.AppendElement(arg);
      firstArg = PR_FALSE;
    }
    if (ok) {
      PRInt32 nArgs = fnItems.Count();
      nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)nArgs);
      if (! arr) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
      }
      else {
        PRInt32 j;
        for (j = 0; j < nArgs; j++) {
          arr->Item((PRUint16)j) = *NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(j));
        }
        nsCSSValue* fnVal = new nsCSSValue();
        if (fnVal) {
          fnVal->SetArrayValue(arr, eCSSUnit_Array);
          fns.AppendElement(fnVal);
        }
        else {
          ok = PR_FALSE;
        }
      }
    }
    PRInt32 j;
    for (j = 0; j < fnItems.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(j));
    }
    if (! ok) {
      break;
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
  }
  if (! ok) {
    PRInt32 j;
    for (j = 0; j < fns.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 count = fns.Count();
  if (0 == count) {
    return PR_FALSE;
  }
  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    PRInt32 j;
    for (j = 0; j < count; j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < count; i++) {
    arr->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(i));
    delete NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(i));
  }
  nsCSSValue listValue;
  listValue.SetArrayValue(arr, eCSSUnit_Array);
  AppendValue(aPropID, listValue);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 035): parse transform-origin: one to three keywords
   (left/center/right/top/bottom) or length/percent values. */
PRBool
CSSParserImpl::ParseTransformOrigin(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok && items.Count() < 3) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      ok = PR_FALSE;
      break;
    }
    nsCSSValue* v = new nsCSSValue();
    if (! v) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Ident == mToken.mType) {
      nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
      if (eCSSKeyword_UNKNOWN == kw) {
        delete v;
        ok = PR_FALSE;
        break;
      }
      v->SetIntValue(kw, eCSSUnit_Enumerated);
    }
    else {
      UngetToken();
      if (! ParseVariant(aErrorCode, *v, VARIANT_LP, nsnull)) {
        delete v;
        ok = PR_FALSE;
        break;
      }
    }
    items.AppendElement(v);
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
  }
  if (! ok || 0 == items.Count()) {
    PRInt32 j;
    for (j = 0; j < items.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 count = items.Count();
  if (1 == count) {
    nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
    AppendValue(aPropID, *v);
    delete v;
  }
  else {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      PRInt32 j;
      for (j = 0; j < count; j++) {
        delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
      }
      return PR_FALSE;
    }
    PRInt32 i;
    for (i = 0; i < count; i++) {
      arr->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    }
    nsCSSValue listValue;
    listValue.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(aPropID, listValue);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 170): parse an individual transform property:
     translate: none | <length-percentage>{1,2}
     rotate:    none | <angle>
     scale:     none | <number>{1,2}
   The value is stored as an eCSSUnit_Array holding a single transform
   function array (Item(0) = function name string, then the arguments), the
   same shape as one entry of the 'transform' list, so that
   nsRuleNode::ComputeDisplayData can compose translate -> rotate -> scale
   ahead of 'transform' (spec order) into nsStyleDisplay::mTransform. */
PRBool
CSSParserImpl::ParseIndividualTransform(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsAutoString lower(mToken.mIdent);
    ToLowerCase(lower);
    if (lower.EqualsLiteral("none") || lower.EqualsLiteral("inherit")) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        nsCSSValue kw;
        if (lower.EqualsLiteral("none")) {
          kw.SetNoneValue();
        } else {
          kw.SetInheritValue();
        }
        AppendValue(aPropID, kw);
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  }
  UngetToken();

  const char* fnName = nsnull;
  PRInt32 variantMask = 0;
  PRInt32 maxArgs = 0;
  switch (aPropID) {
    case eCSSProperty_translate:
      fnName = "translate"; variantMask = VARIANT_LP;     maxArgs = 2; break;
    case eCSSProperty_rotate:
      fnName = "rotate";    variantMask = VARIANT_ANGLE;  maxArgs = 1; break;
    case eCSSProperty_scale:
      fnName = "scale";     variantMask = VARIANT_NUMBER; maxArgs = 2; break;
    default:
      return PR_FALSE;
  }

  nsVoidArray fnItems;
  nsCSSValue* name = new nsCSSValue();
  if (! name) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  name->SetStringValue(NS_ConvertASCIItoUTF16(fnName), eCSSUnit_String);
  fnItems.AppendElement(name);

  PRBool ok = PR_TRUE;
  PRInt32 nArgs = 0;
  while (ok && nArgs < maxArgs) {
    if (nArgs > 0) {
      /* Arguments are whitespace separated (translate/scale) or may use a
         comma (transform-function style); ParseVariant fetches the value
         token itself, so only peek at the separator here. */
      if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
        ok = PR_FALSE;
        break;
      }
      if (mToken.IsSymbol(',')) {
        // comma separator: ParseVariant will fetch the next token
      } else {
        UngetToken();
      }
    }
    nsCSSValue* arg = new nsCSSValue();
    if (! arg) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (! ParseVariant(aErrorCode, *arg, variantMask, nsnull)) {
      delete arg;
      ok = PR_FALSE;
      break;
    }
    fnItems.AppendElement(arg);
    nArgs++;
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
  }
  if (! ok || 0 == nArgs) {
    PRInt32 j;
    for (j = 0; j < fnItems.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(j));
    }
    return PR_FALSE;
  }
  if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
    PRInt32 j;
    for (j = 0; j < fnItems.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(j));
    }
    return PR_FALSE;
  }
  nsCSSValue::Array* fn = nsCSSValue::Array::Create((PRUint16)fnItems.Count());
  if (! fn) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    PRInt32 j;
    for (j = 0; j < fnItems.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < fnItems.Count(); i++) {
    fn->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(i));
    delete NS_STATIC_CAST(nsCSSValue*, fnItems.ElementAt(i));
  }
  nsCSSValue::Array* outer = nsCSSValue::Array::Create(1);
  if (! outer) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    fn->Release();
    return PR_FALSE;
  }
  outer->Item(0).SetArrayValue(fn, eCSSUnit_Array);
  nsCSSValue listValue;
  listValue.SetArrayValue(outer, eCSSUnit_Array);
  AppendValue(aPropID, listValue);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 170): parse the container-type / container-name
   longhands.  container-type accepts normal | size | inline-size (none
   behaves as normal); container-name accepts none | <custom-ident>.
   Values are stored as strings so they serialize cleanly through
   nsCSSDeclaration::GetValue without new keyword table entries. */
PRBool
CSSParserImpl::ParseContainerTypeOrName(nsresult& aErrorCode, nsCSSProperty aPropID,
                                        nsCSSValue& aValue)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType) {
    UngetToken();
    return PR_FALSE;
  }
  nsAutoString lower(mToken.mIdent);
  ToLowerCase(lower);
  if (lower.EqualsLiteral("inherit")) {
    aValue.SetIntValue(eCSSKeyword_inherit, eCSSUnit_Enumerated);
    return PR_TRUE;
  }
  if (aPropID == eCSSProperty_container_name) {
    if (lower.EqualsLiteral("none")) {
      aValue.SetNoneValue();
    } else {
      aValue.SetStringValue(mToken.mIdent, eCSSUnit_String);
    }
    return PR_TRUE;
  }
  /* container-type */
  if (lower.EqualsLiteral("normal") || lower.EqualsLiteral("none") ||
      lower.EqualsLiteral("size") || lower.EqualsLiteral("inline-size")) {
    aValue.SetStringValue(lower, eCSSUnit_String);
    return PR_TRUE;
  }
  UngetToken();
  return PR_FALSE;
}

/* RetroZilla (card 170): parse the container shorthand:
     container: none | <container-name> | <container-type> |
                <container-name> / <container-type> */
PRBool
CSSParserImpl::ParseContainer(nsresult& aErrorCode)
{
  nsCSSValue nameVal, typeVal;
  PRBool haveName = PR_FALSE, haveType = PR_FALSE;

  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType) {
    UngetToken();
    return PR_FALSE;
  }
  nsAutoString lower(mToken.mIdent);
  ToLowerCase(lower);
  if (lower.EqualsLiteral("inherit")) {
    if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    nameVal.SetIntValue(eCSSKeyword_inherit, eCSSUnit_Enumerated);
    typeVal.SetIntValue(eCSSKeyword_inherit, eCSSUnit_Enumerated);
    AppendValue(eCSSProperty_container_name, nameVal);
    AppendValue(eCSSProperty_container_type, typeVal);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  if (lower.EqualsLiteral("none")) {
    if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    nameVal.SetNoneValue();
    typeVal.SetStringValue(NS_LITERAL_STRING("normal"), eCSSUnit_String);
    AppendValue(eCSSProperty_container_name, nameVal);
    AppendValue(eCSSProperty_container_type, typeVal);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  if (lower.EqualsLiteral("normal") || lower.EqualsLiteral("size") ||
      lower.EqualsLiteral("inline-size")) {
    typeVal.SetStringValue(lower, eCSSUnit_String);
    haveType = PR_TRUE;
  } else {
    nameVal.SetStringValue(mToken.mIdent, eCSSUnit_String);
    haveName = PR_TRUE;
  }
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (mToken.IsSymbol('/')) {
    if (! GetToken(aErrorCode, PR_TRUE) || eCSSToken_Ident != mToken.mType) {
      return PR_FALSE;
    }
    nsAutoString lower2(mToken.mIdent);
    ToLowerCase(lower2);
    if (haveType) {
      nameVal.SetStringValue(mToken.mIdent, eCSSUnit_String);
      haveName = PR_TRUE;
    } else {
      if (!lower2.EqualsLiteral("normal") && !lower2.EqualsLiteral("size") &&
          !lower2.EqualsLiteral("inline-size") && !lower2.EqualsLiteral("none")) {
        return PR_FALSE;
      }
      typeVal.SetStringValue(lower2, eCSSUnit_String);
      haveType = PR_TRUE;
    }
    if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
  } else {
    UngetToken();
    if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
  }
  if (haveName) {
    AppendValue(eCSSProperty_container_name, nameVal);
  }
  if (haveType) {
    AppendValue(eCSSProperty_container_type, typeVal);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

static void RZFreeCSSValueArray(nsVoidArray& aItems)
{
  PRInt32 k;
  for (k = 0; k < aItems.Count(); k++) {
    delete NS_STATIC_CAST(nsCSSValue*, aItems.ElementAt(k));
  }
  aItems.Clear();
}

static nsCSSValue RZPositionKeywordToPercent(nsCSSKeyword aKw)
{
  nsCSSValue v;
  if (eCSSKeyword_left == aKw || eCSSKeyword_top == aKw) {
    v.SetPercentValue(0.0f);
  } else if (eCSSKeyword_right == aKw || eCSSKeyword_bottom == aKw) {
    v.SetPercentValue(1.0f);
  } else {
    v.SetPercentValue(0.5f);
  }
  return v;
}

/* RetroZilla (card 036, 331): gradient function value parser.
   Stored as an eCSSUnit_Array: Item(0) = function name (String), then
   optional direction/origin items (String "to <side>...", angle, or
   ["at", posX, posY] for conic-gradient), then one nested Array per
   color stop: [color, optional position]. */
PRBool
CSSParserImpl::ParseGradientValue(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsVoidArray items;
  nsCSSValue* name = new nsCSSValue();
  if (! name) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  PRBool isConic = mToken.mIdent.LowerCaseEqualsLiteral("conic-gradient") ||
                   mToken.mIdent.LowerCaseEqualsLiteral("repeating-conic-gradient");
  name->SetStringValue(mToken.mIdent, eCSSUnit_String);
  items.AppendElement(name);
  if (! ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
    delete name;
    return PR_FALSE;
  }
  PRBool ok = PR_TRUE;
  PRBool firstArg = PR_TRUE;
  PRBool parsedHeader = PR_FALSE;
  for (;;) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      ok = PR_FALSE;
      break;
    }
    if (mToken.IsSymbol(')')) {
      break;
    }
    if (! firstArg) {
      if (! mToken.IsSymbol(',')) {
        ok = PR_FALSE;
        break;
      }
      if (! GetToken(aErrorCode, PR_TRUE)) {
        ok = PR_FALSE;
        break;
      }
      if (mToken.IsSymbol(')')) {
        break;
      }
      UngetToken();
    }
    firstArg = PR_FALSE;

    /* conic-gradient header: [ from <angle> ]? [ at <position> ]? , */
    if (isConic && !parsedHeader && items.Count() == 1) {
      PRBool gotConicHeader = PR_FALSE;
      if (eCSSToken_Ident == mToken.mType &&
          mToken.mIdent.LowerCaseEqualsLiteral("from")) {
        nsCSSValue angleVal;
        if (! ParseVariant(aErrorCode, angleVal, VARIANT_ANGLE, nsnull)) {
          ok = PR_FALSE;
          break;
        }
        nsCSSValue* dir = new nsCSSValue(angleVal);
        if (! dir) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          ok = PR_FALSE;
          break;
        }
        items.AppendElement(dir);
        gotConicHeader = PR_TRUE;
        if (! GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
      }
      if (eCSSToken_Ident == mToken.mType &&
          mToken.mIdent.LowerCaseEqualsLiteral("at")) {
        nsCSSValue posX, posY;
        posX.SetPercentValue(0.5f);
        posY.SetPercentValue(0.5f);
        nsCSSKeyword kw1 = eCSSKeyword_UNKNOWN, kw2 = eCSSKeyword_UNKNOWN;
        PRBool hasPos1 = PR_FALSE, hasPos2 = PR_FALSE;
        if (! GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
        if (eCSSToken_Ident == mToken.mType) {
          kw1 = nsCSSKeywords::LookupKeyword(mToken.mIdent);
          if (kw1 == eCSSKeyword_left || kw1 == eCSSKeyword_right ||
              kw1 == eCSSKeyword_top || kw1 == eCSSKeyword_bottom ||
              kw1 == eCSSKeyword_center) {
            hasPos1 = PR_TRUE;
          } else {
            ok = PR_FALSE;
            break;
          }
        } else {
          UngetToken();
          if (ParseVariant(aErrorCode, posX, VARIANT_LP, nsnull)) {
            hasPos1 = PR_TRUE;
          } else {
            ok = PR_FALSE;
            break;
          }
        }
        if (! GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
        if (! mToken.IsSymbol(',')) {
          if (eCSSToken_Ident == mToken.mType) {
            kw2 = nsCSSKeywords::LookupKeyword(mToken.mIdent);
            if (kw2 == eCSSKeyword_left || kw2 == eCSSKeyword_right ||
                kw2 == eCSSKeyword_top || kw2 == eCSSKeyword_bottom ||
                kw2 == eCSSKeyword_center) {
              hasPos2 = PR_TRUE;
            } else {
              ok = PR_FALSE;
              break;
            }
          } else {
            UngetToken();
            if (ParseVariant(aErrorCode, posY, VARIANT_LP, nsnull)) {
              hasPos2 = PR_TRUE;
            } else {
              ok = PR_FALSE;
              break;
            }
          }
        } else {
          UngetToken();
        }
        if (hasPos1 && !hasPos2 &&
            (kw1 == eCSSKeyword_top || kw1 == eCSSKeyword_bottom)) {
          posY = RZPositionKeywordToPercent(kw1);
        } else {
          if (kw1 != eCSSKeyword_UNKNOWN) {
            if (kw1 == eCSSKeyword_top || kw1 == eCSSKeyword_bottom) {
              posY = RZPositionKeywordToPercent(kw1);
              if (kw2 != eCSSKeyword_UNKNOWN) {
                posX = RZPositionKeywordToPercent(kw2);
              }
            } else {
              posX = RZPositionKeywordToPercent(kw1);
              if (kw2 != eCSSKeyword_UNKNOWN) {
                posY = RZPositionKeywordToPercent(kw2);
              }
            }
          } else if (kw2 != eCSSKeyword_UNKNOWN) {
            posY = RZPositionKeywordToPercent(kw2);
          }
        }
        nsCSSValue::Array* atArr = nsCSSValue::Array::Create(3);
        if (! atArr) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          ok = PR_FALSE;
          break;
        }
        atArr->Item(0).SetStringValue(NS_LITERAL_STRING("at"), eCSSUnit_String);
        atArr->Item(1) = posX;
        atArr->Item(2) = posY;
        nsCSSValue* atVal = new nsCSSValue();
        if (! atVal) {
          atArr->Release();
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          ok = PR_FALSE;
          break;
        }
        atVal->SetArrayValue(atArr, eCSSUnit_Array);
        items.AppendElement(atVal);
        gotConicHeader = PR_TRUE;
      } else if (gotConicHeader) {
        UngetToken();
      }
      if (gotConicHeader) {
        parsedHeader = PR_TRUE;
        continue;
      }
      parsedHeader = PR_TRUE;
    }

    /* direction? "to <side>+" or an angle, only as the first argument */
    if (!isConic && items.Count() == 1 && eCSSToken_Ident == mToken.mType &&
        mToken.mIdent.LowerCaseEqualsLiteral("to")) {
      nsCSSValue* dir = new nsCSSValue();
      nsAutoString dirStr(NS_LITERAL_STRING("to"));
      if (! dir) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      for (;;) {
        if (! GetToken(aErrorCode, PR_TRUE)) {
          delete dir;
          ok = PR_FALSE;
          break;
        }
        if (eCSSToken_Ident != mToken.mType) {
          UngetToken();
          break;
        }
        nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
        if (eCSSKeyword_top != kw && eCSSKeyword_right != kw &&
            eCSSKeyword_bottom != kw && eCSSKeyword_left != kw) {
          UngetToken();
          break;
        }
        dirStr.Append(PRUnichar(' '));
        dirStr.Append(mToken.mIdent);
        /* peek: another side keyword or ',' / ')' */
        if (! GetToken(aErrorCode, PR_TRUE)) {
          delete dir;
          ok = PR_FALSE;
          break;
        }
        if (mToken.IsSymbol(',') || mToken.IsSymbol(')')) {
          UngetToken();
          break;
        }
        UngetToken();
      }
      if (! ok) {
        break;
      }
      dir->SetStringValue(dirStr, eCSSUnit_String);
      items.AppendElement(dir);
      continue;
    }
    if (!isConic && items.Count() == 1) {
      /* maybe an angle direction */
      nsCSSValue probe;
      if (eCSSToken_Number == mToken.mType || eCSSToken_Dimension == mToken.mType) {
        UngetToken();
        if (ParseVariant(aErrorCode, probe, VARIANT_ANGLE, nsnull)) {
          nsCSSValue* dir = new nsCSSValue(probe);
          if (! dir) {
            aErrorCode = NS_ERROR_OUT_OF_MEMORY;
            ok = PR_FALSE;
            break;
          }
          items.AppendElement(dir);
          continue;
        }
        /* not an angle: fall through to color stop parsing */
        if (! GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
      }
      else {
        UngetToken();
      }
    }
    if (isConic) {
      UngetToken();
    }
    /* color stop: color [position [position2]] */
    nsVoidArray stopItems;
    nsCSSValue* color = new nsCSSValue();
    if (! color || ! ParseVariant(aErrorCode, *color, VARIANT_COLOR, nsnull)) {
      delete color;
      ok = PR_FALSE;
      break;
    }
    stopItems.AppendElement(color);
    PRInt32 posMask = isConic ? (VARIANT_ANGLE | VARIANT_PERCENT) : VARIANT_LP;
    if (! GetToken(aErrorCode, PR_TRUE)) {
      RZFreeCSSValueArray(stopItems);
      ok = PR_FALSE;
      break;
    }
    if (! mToken.IsSymbol(',') && ! mToken.IsSymbol(')')) {
      UngetToken();
      nsCSSValue* pos = new nsCSSValue();
      if (! pos || ! ParseVariant(aErrorCode, *pos, posMask, nsnull) ||
          (eCSSUnit_Array == pos->GetUnit() &&
           !nsContentUtils::GetBoolPref("layout.css.calc-layout-time.enabled",
                                        PR_TRUE))) {
        delete pos;
        RZFreeCSSValueArray(stopItems);
        ok = PR_FALSE;
        break;
      }
      stopItems.AppendElement(pos);
      if (! GetToken(aErrorCode, PR_TRUE)) {
        RZFreeCSSValueArray(stopItems);
        ok = PR_FALSE;
        break;
      }
      /* optional second stop position (hard stop range: color pos1 pos2) */
      if (! mToken.IsSymbol(',') && ! mToken.IsSymbol(')')) {
        UngetToken();
        nsCSSValue* pos2 = new nsCSSValue();
        if (! pos2 || ! ParseVariant(aErrorCode, *pos2, posMask, nsnull) ||
            (eCSSUnit_Array == pos2->GetUnit() &&
             !nsContentUtils::GetBoolPref("layout.css.calc-layout-time.enabled",
                                          PR_TRUE))) {
          delete pos2;
          RZFreeCSSValueArray(stopItems);
          ok = PR_FALSE;
          break;
        }
        stopItems.AppendElement(pos2);
        if (! GetToken(aErrorCode, PR_TRUE)) {
          RZFreeCSSValueArray(stopItems);
          ok = PR_FALSE;
          break;
        }
      }
    }
    if (! mToken.IsSymbol(',') && ! mToken.IsSymbol(')')) {
      RZFreeCSSValueArray(stopItems);
      ok = PR_FALSE;
      break;
    }
    UngetToken();
    PRInt32 nStop = stopItems.Count();
    if (nStop == 3) {
      /* Expand 2-position stop [color, pos1, pos2] into two stops */
      nsCSSValue cVal = *NS_STATIC_CAST(nsCSSValue*, stopItems.ElementAt(0));
      nsCSSValue p1 = *NS_STATIC_CAST(nsCSSValue*, stopItems.ElementAt(1));
      nsCSSValue p2 = *NS_STATIC_CAST(nsCSSValue*, stopItems.ElementAt(2));
      RZFreeCSSValueArray(stopItems);
      nsCSSValue::Array* arr1 = nsCSSValue::Array::Create(2);
      nsCSSValue::Array* arr2 = nsCSSValue::Array::Create(2);
      nsCSSValue* s1 = new nsCSSValue();
      nsCSSValue* s2 = new nsCSSValue();
      if (!arr1 || !arr2 || !s1 || !s2) {
        if (arr1) arr1->Release();
        if (arr2) arr2->Release();
        delete s1;
        delete s2;
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      arr1->Item(0) = cVal;
      arr1->Item(1) = p1;
      arr2->Item(0) = cVal;
      arr2->Item(1) = p2;
      s1->SetArrayValue(arr1, eCSSUnit_Array);
      s2->SetArrayValue(arr2, eCSSUnit_Array);
      items.AppendElement(s1);
      items.AppendElement(s2);
    } else {
      nsCSSValue::Array* stopArr = nsCSSValue::Array::Create((PRUint16)nStop);
      if (! stopArr) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        RZFreeCSSValueArray(stopItems);
        ok = PR_FALSE;
        break;
      }
      PRInt32 j;
      for (j = 0; j < nStop; j++) {
        stopArr->Item((PRUint16)j) = *NS_STATIC_CAST(nsCSSValue*, stopItems.ElementAt(j));
      }
      RZFreeCSSValueArray(stopItems);
      nsCSSValue* stop = new nsCSSValue();
      if (! stop) {
        stopArr->Release();
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      stop->SetArrayValue(stopArr, eCSSUnit_Array);
      items.AppendElement(stop);
    }
  }
  if (! ok) {
    RZFreeCSSValueArray(items);
    return PR_FALSE;
  }
  PRInt32 count = items.Count();
  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    RZFreeCSSValueArray(items);
    return PR_FALSE;
  }
  PRInt32 i;
  for (i = 0; i < count; i++) {
    arr->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
  }
  RZFreeCSSValueArray(items);
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseSingleBackgroundImage(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Function == mToken.mType &&
      (mToken.mIdent.LowerCaseEqualsLiteral("linear-gradient") ||
       mToken.mIdent.LowerCaseEqualsLiteral("radial-gradient") ||
       mToken.mIdent.LowerCaseEqualsLiteral("repeating-linear-gradient") ||
       mToken.mIdent.LowerCaseEqualsLiteral("repeating-radial-gradient") ||
       ((mToken.mIdent.LowerCaseEqualsLiteral("conic-gradient") ||
         mToken.mIdent.LowerCaseEqualsLiteral("repeating-conic-gradient")) &&
        nsContentUtils::GetBoolPref("layout.css.conic-gradient.enabled", PR_TRUE)))) {
    return ParseGradientValue(aErrorCode, aValue);
  }
  UngetToken();
  return ParseVariant(aErrorCode, aValue, VARIANT_HUO, nsnull);
}

/* RetroZilla (card 036, 331): background-image accepts url()/none/inherit,
   gradient functions, and comma-separated multiple layers. */
PRBool
CSSParserImpl::ParseBackgroundImage(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsCSSValue first;
  if (! ParseSingleBackgroundImage(aErrorCode, first)) {
    return PR_FALSE;
  }
  if (! ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    aValue = first;
    return PR_TRUE;
  }
  if (eCSSUnit_Inherit == first.GetUnit()) {
    return PR_FALSE;
  }
  nsVoidArray layers;
  nsCSSValue* firstCopy = new nsCSSValue(first);
  if (! firstCopy) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  layers.AppendElement(firstCopy);
  for (;;) {
    nsCSSValue* next = new nsCSSValue();
    if (! next) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      RZFreeCSSValueArray(layers);
      return PR_FALSE;
    }
    if (! ParseSingleBackgroundImage(aErrorCode, *next) ||
        eCSSUnit_Inherit == next->GetUnit()) {
      delete next;
      RZFreeCSSValueArray(layers);
      return PR_FALSE;
    }
    layers.AppendElement(next);
    if (! ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
      break;
    }
  }
  PRInt32 n = layers.Count();
  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)(1 + n));
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    RZFreeCSSValueArray(layers);
    return PR_FALSE;
  }
  arr->Item(0).SetStringValue(NS_LITERAL_STRING("layer-list"), eCSSUnit_String);
  PRInt32 i;
  for (i = 0; i < n; i++) {
    arr->Item((PRUint16)(1 + i)) = *NS_STATIC_CAST(nsCSSValue*, layers.ElementAt(i));
  }
  RZFreeCSSValueArray(layers);
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

/* RetroZilla (card 036): background-size: one or two of auto / cover /
   contain / length / percent.  cover and contain have no keywords in this
   tree, so they are stored as String markers. */
PRBool
CSSParserImpl::ParseBackgroundSize(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue value;
  if (! ParseSizeValue(aErrorCode, value)) {
    return PR_FALSE;
  }
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 169): shared size-value parser used by background-size
   and mask-size; fills aValue with a single value or an eCSSUnit_Array. */
PRBool
CSSParserImpl::ParseSizeValue(nsresult& aErrorCode, nsCSSValue& aValue)
{
  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok && items.Count() < 2) {
    if (! GetToken(aErrorCode, PR_TRUE)) { // premature eof
      ok = PR_FALSE;
      break;
    }
    nsCSSValue* v = new nsCSSValue();
    if (! v) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Ident == mToken.mType) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("cover") ||
          mToken.mIdent.LowerCaseEqualsLiteral("contain")) {
        v->SetStringValue(mToken.mIdent, eCSSUnit_String);
      }
      else {
        nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
        if (eCSSKeyword_auto == kw || eCSSKeyword_inherit == kw ||
            eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
          if (eCSSKeyword_initial == kw) {
            kw = eCSSKeyword__moz_initial;
          }
          v->SetIntValue(kw, eCSSUnit_Enumerated);
        }
        else {
          delete v;
          ok = PR_FALSE;
          break;
        }
      }
    }
    else {
      UngetToken();
      if (! ParseVariant(aErrorCode, *v, VARIANT_LP, nsnull)) {
        delete v;
        ok = PR_FALSE;
        break;
      }
    }
    items.AppendElement(v);
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
  }
  if (! ok || 0 == items.Count()) {
    PRInt32 j;
    for (j = 0; j < items.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
    }
    return PR_FALSE;
  }
  PRInt32 count = items.Count();
  if (1 == count) {
    nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(0));
    aValue = *v;
    delete v;
  }
  else {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      PRInt32 j;
      for (j = 0; j < count; j++) {
        delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(j));
      }
      return PR_FALSE;
    }
    PRInt32 i;
    for (i = 0; i < count; i++) {
      arr->Item((PRUint16)i) = *NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    }
    aValue.SetArrayValue(arr, eCSSUnit_Array);
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 036): object-fit: fill / contain / cover / none /
   scale-down.  fill and none are real keywords; the rest are stored as
   String markers. */
PRBool
CSSParserImpl::ParseObjectFit(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType) {
    REPORT_UNEXPECTED_TOKEN(PEValueSyntaxError);
    UngetToken();
    return PR_FALSE;
  }
  nsCSSValue value;
  if (mToken.mIdent.LowerCaseEqualsLiteral("cover") ||
      mToken.mIdent.LowerCaseEqualsLiteral("contain") ||
      mToken.mIdent.LowerCaseEqualsLiteral("scale-down")) {
    value.SetStringValue(mToken.mIdent, eCSSUnit_String);
  }
  else {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_fill == kw || eCSSKeyword_none == kw ||
        eCSSKeyword_inherit == kw || eCSSKeyword__moz_initial == kw ||
        eCSSKeyword_initial == kw) {
      if (eCSSKeyword_initial == kw) {
        kw = eCSSKeyword__moz_initial;
      }
      value.SetIntValue(kw, eCSSUnit_Enumerated);
    }
    else {
      REPORT_UNEXPECTED_TOKEN(PEValueSyntaxError);
      UngetToken();
      return PR_FALSE;
    }
  }
  if (! ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 034 / 144): recursive-descent CSS Values 4 math parser
   for min()/max()/clamp()/calc() and nested arithmetic expressions.
   Stored as eCSSUnit_Array with Item(0) = NS_CSS_MATH_* sentinel. */
static PRBool
RZMakeBinaryMathNode(PRInt32 aOp, const nsCSSValue& aLeft,
                     const nsCSSValue& aRight, nsCSSValue& aOut)
{
  nsCSSValue::Array* arr = nsCSSValue::Array::Create(3);
  if (!arr) {
    return PR_FALSE;
  }
  arr->Item(0).SetIntValue(aOp, eCSSUnit_Enumerated);
  arr->Item(1) = aLeft;
  arr->Item(2) = aRight;
  aOut.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseMathValue(nsresult& aErrorCode, nsCSSValue& aValue,
                              PRInt32 aDepth)
{
  if (aDepth > 32) {
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Symbol == mToken.mType) {
    if ('(' == mToken.mSymbol) {
      if (!ParseMathSum(aErrorCode, aValue, aDepth + 1)) {
        return PR_FALSE;
      }
      return ExpectSymbol(aErrorCode, ')', PR_TRUE);
    }
    if ('+' == mToken.mSymbol || '-' == mToken.mSymbol) {
      PRBool isNeg = ('-' == mToken.mSymbol);
      nsCSSValue inner;
      if (!ParseMathValue(aErrorCode, inner, aDepth + 1)) {
        return PR_FALSE;
      }
      if (!isNeg) {
        aValue = inner;
        return PR_TRUE;
      }
      nsCSSValue negOne(-1.0f, eCSSUnit_Number);
      if (!RZMakeBinaryMathNode(NS_CSS_MATH_MUL, negOne, inner, aValue)) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      return PR_TRUE;
    }
  }
  if (eCSSToken_Function == mToken.mType &&
      (mToken.mIdent.LowerCaseEqualsLiteral("min") ||
       mToken.mIdent.LowerCaseEqualsLiteral("max") ||
       mToken.mIdent.LowerCaseEqualsLiteral("clamp") ||
       mToken.mIdent.LowerCaseEqualsLiteral("calc") ||
       mToken.mIdent.LowerCaseEqualsLiteral("round") ||
       mToken.mIdent.LowerCaseEqualsLiteral("abs"))) {
    return ParseMathFunction(aErrorCode, aValue, aDepth + 1);
  }
  UngetToken();
  return ParseVariant(aErrorCode, aValue, VARIANT_LP | VARIANT_NUMBER, nsnull);
}

PRBool
CSSParserImpl::ParseMathProduct(nsresult& aErrorCode, nsCSSValue& aValue,
                                PRInt32 aDepth)
{
  if (aDepth > 32) {
    return PR_FALSE;
  }
  if (!ParseMathValue(aErrorCode, aValue, aDepth)) {
    return PR_FALSE;
  }
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Symbol == mToken.mType &&
        ('*' == mToken.mSymbol || '/' == mToken.mSymbol)) {
      PRInt32 op = ('*' == mToken.mSymbol) ? NS_CSS_MATH_MUL : NS_CSS_MATH_DIV;
      nsCSSValue rhs;
      if (!ParseMathValue(aErrorCode, rhs, aDepth)) {
        return PR_FALSE;
      }
      nsCSSValue combined;
      if (!RZMakeBinaryMathNode(op, aValue, rhs, combined)) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      aValue = combined;
      continue;
    }
    UngetToken();
    break;
  }
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseMathSum(nsresult& aErrorCode, nsCSSValue& aValue,
                            PRInt32 aDepth)
{
  if (aDepth > 32) {
    return PR_FALSE;
  }
  if (!ParseMathProduct(aErrorCode, aValue, aDepth)) {
    return PR_FALSE;
  }
  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Symbol == mToken.mType &&
        ('+' == mToken.mSymbol || '-' == mToken.mSymbol)) {
      PRInt32 op = ('+' == mToken.mSymbol) ? NS_CSS_MATH_ADD : NS_CSS_MATH_SUB;
      nsCSSValue rhs;
      if (!ParseMathProduct(aErrorCode, rhs, aDepth)) {
        return PR_FALSE;
      }
      nsCSSValue combined;
      if (!RZMakeBinaryMathNode(op, aValue, rhs, combined)) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      aValue = combined;
      continue;
    }
    UngetToken();
    break;
  }
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseMathFunction(nsresult& aErrorCode, nsCSSValue& aValue,
                                 PRInt32 aDepth)
{
  if (aDepth > 32) {
    return PR_FALSE;
  }
  PRInt32 fn;
  if (mToken.mIdent.LowerCaseEqualsLiteral("min"))
    fn = NS_CSS_MATH_MIN;
  else if (mToken.mIdent.LowerCaseEqualsLiteral("max"))
    fn = NS_CSS_MATH_MAX;
  else if (mToken.mIdent.LowerCaseEqualsLiteral("clamp"))
    fn = NS_CSS_MATH_CLAMP;
  else if (mToken.mIdent.LowerCaseEqualsLiteral("calc"))
    fn = NS_CSS_MATH_CALC;
  else if (mToken.mIdent.LowerCaseEqualsLiteral("round"))
    fn = NS_CSS_MATH_ROUND;
  else if (mToken.mIdent.LowerCaseEqualsLiteral("abs"))
    fn = NS_CSS_MATH_ABS;
  else
    return PR_FALSE;

  if (! ExpectSymbol(aErrorCode, '(', PR_FALSE))
    return PR_FALSE;

  if (fn == NS_CSS_MATH_ROUND) {
    PRInt32 strategy = NS_CSS_ROUND_NEAREST;
    if (! GetToken(aErrorCode, PR_TRUE))
      return PR_FALSE;
    if (eCSSToken_Ident == mToken.mType &&
        (mToken.mIdent.LowerCaseEqualsLiteral("nearest") ||
         mToken.mIdent.LowerCaseEqualsLiteral("up") ||
         mToken.mIdent.LowerCaseEqualsLiteral("down") ||
         mToken.mIdent.LowerCaseEqualsLiteral("to-zero"))) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("up"))
        strategy = NS_CSS_ROUND_UP;
      else if (mToken.mIdent.LowerCaseEqualsLiteral("down"))
        strategy = NS_CSS_ROUND_DOWN;
      else if (mToken.mIdent.LowerCaseEqualsLiteral("to-zero"))
        strategy = NS_CSS_ROUND_TO_ZERO;
      if (! ExpectSymbol(aErrorCode, ',', PR_TRUE))
        return PR_FALSE;
    } else {
      UngetToken();
    }

    nsCSSValue argA;
    if (! ParseMathSum(aErrorCode, argA, aDepth + 1))
      return PR_FALSE;

    nsCSSValue argB(1.0f, eCSSUnit_Number);
    if (! GetToken(aErrorCode, PR_TRUE))
      return PR_FALSE;
    if (eCSSToken_Symbol == mToken.mType && ',' == mToken.mSymbol) {
      if (! ParseMathSum(aErrorCode, argB, aDepth + 1))
        return PR_FALSE;
      if (! ExpectSymbol(aErrorCode, ')', PR_TRUE))
        return PR_FALSE;
      if ((argB.IsLengthUnit() || argB.GetUnit() == eCSSUnit_Number ||
           argB.GetUnit() == eCSSUnit_Percent) &&
          argB.GetFloatValue() == 0.0f) {
        return PR_FALSE;
      }
    } else if (eCSSToken_Symbol != mToken.mType || ')' != mToken.mSymbol) {
      return PR_FALSE;
    }

    nsCSSValue::Array* roundArr = nsCSSValue::Array::Create(4);
    if (! roundArr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    roundArr->Item(0).SetIntValue(NS_CSS_MATH_ROUND, eCSSUnit_Enumerated);
    roundArr->Item(1).SetIntValue(strategy, eCSSUnit_Enumerated);
    roundArr->Item(2) = argA;
    roundArr->Item(3) = argB;
    aValue.SetArrayValue(roundArr, eCSSUnit_Array);
    return PR_TRUE;
  }

  nsVoidArray items;
  PRBool ok = PR_TRUE;
  while (ok) {
    nsCSSValue* v = new nsCSSValue();
    if (! v) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (! ParseMathSum(aErrorCode, *v, aDepth + 1)) {
      delete v;
      ok = PR_FALSE;
      break;
    }
    items.AppendElement(v);
    if (! GetToken(aErrorCode, PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Symbol == mToken.mType && ',' == mToken.mSymbol) {
      if (fn == NS_CSS_MATH_CALC || fn == NS_CSS_MATH_ABS) {
        ok = PR_FALSE;
        break;
      }
      continue;
    }
    if (eCSSToken_Symbol == mToken.mType && ')' == mToken.mSymbol)
      break;
    ok = PR_FALSE;
    break;
  }

  PRBool validCount = PR_FALSE;
  if (ok) {
    if (fn == NS_CSS_MATH_CLAMP)
      validCount = (items.Count() == 3);
    else if (fn == NS_CSS_MATH_CALC || fn == NS_CSS_MATH_ABS)
      validCount = (items.Count() == 1);
    else
      validCount = (items.Count() >= 1);
  }
  if (! validCount) {
    PRInt32 i;
    for (i = 0; i < items.Count(); i++)
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    return PR_FALSE;
  }

  PRInt32 count = items.Count() + 1;
  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
  if (! arr) {
    PRInt32 i;
    for (i = 0; i < items.Count(); i++)
      delete NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  arr->Item(0).SetIntValue(fn, eCSSUnit_Enumerated);
  PRInt32 i;
  for (i = 0; i < items.Count(); i++) {
    nsCSSValue* v = NS_STATIC_CAST(nsCSSValue*, items.ElementAt(i));
    arr->Item((PRUint16)(i + 1)) = *v;
    delete v;
  }
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

/* RetroZilla (card 034): aspect-ratio: <number> [ / <number> ]? stored as an
   eCSSUnit_Array of 1-2 numbers. */
PRBool
CSSParserImpl::ParseAspectRatio(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue num, den;
  if (! ParseVariant(aErrorCode, num, VARIANT_NUMBER, nsnull))
    return PR_FALSE;
  if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
    nsCSSValue::Array* arr = nsCSSValue::Array::Create(1);
    if (! arr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      return PR_FALSE;
    }
    arr->Item(0) = num;
    nsCSSValue value;
    value.SetArrayValue(arr, eCSSUnit_Array);
    AppendValue(aPropID, value);
    aErrorCode = NS_OK;
    return PR_TRUE;
  }
  if (! GetToken(aErrorCode, PR_TRUE) ||
      ! (eCSSToken_Symbol == mToken.mType && '/' == mToken.mSymbol))
    return PR_FALSE;
  if (! ParseVariant(aErrorCode, den, VARIANT_NUMBER, nsnull))
    return PR_FALSE;
  if (! ExpectEndProperty(aErrorCode, PR_TRUE))
    return PR_FALSE;
  nsCSSValue::Array* arr = nsCSSValue::Array::Create(2);
  if (! arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    return PR_FALSE;
  }
  arr->Item(0) = num;
  arr->Item(1) = den;
  nsCSSValue value;
  value.SetArrayValue(arr, eCSSUnit_Array);
  AppendValue(aPropID, value);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseRect(nsCSSRect& aRect, nsresult& aErrorCode,
                         nsCSSProperty aPropID)
{
  nsCSSRect rect;
  PRBool result;
  if ((result = DoParseRect(rect, aErrorCode)) &&
      rect != aRect) {
    aRect = rect;
    mTempData.SetPropertyBit(aPropID);
  }
  return result;
}

PRBool
CSSParserImpl::DoParseRect(nsCSSRect& aRect, nsresult& aErrorCode)
{
  if (! GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword keyword = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    switch (keyword) {
      case eCSSKeyword_auto:
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          aRect.SetAllSidesTo(nsCSSValue(eCSSUnit_Auto));
          return PR_TRUE;
        }
        break;
      case eCSSKeyword_inherit:
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          aRect.SetAllSidesTo(nsCSSValue(eCSSUnit_Inherit));
          return PR_TRUE;
        }
        break;
      case eCSSKeyword__moz_initial:
      case eCSSKeyword_initial:
        if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
          aRect.SetAllSidesTo(nsCSSValue(eCSSUnit_Initial));
          return PR_TRUE;
        }
        break;
      default:
        UngetToken();
        break;
    }
  } else if ((eCSSToken_Function == mToken.mType) && 
             mToken.mIdent.LowerCaseEqualsLiteral("rect")) {
    if (!ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
      return PR_FALSE;
    }
    NS_FOR_CSS_SIDES(side) {
      if (! ParseVariant(aErrorCode, aRect.*(nsCSSRect::sides[side]),
                         VARIANT_AL, nsnull)) {
        return PR_FALSE;
      }
      if (3 != side) {
        // skip optional commas between elements
        ExpectSymbol(aErrorCode, ',', PR_TRUE);
      }
    }
    if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      return PR_FALSE;
    }
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      return PR_TRUE;
    }
  } else {
    UngetToken();
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseFlex(nsresult& aErrorCode)
{
  nsCSSValue grow, shrink, basis;
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    if (mToken.mIdent.LowerCaseEqualsLiteral("inherit")) {
      if (!ExpectEndProperty(aErrorCode, PR_TRUE)) return PR_FALSE;
      grow.SetInheritValue();
      shrink.SetInheritValue();
      basis.SetInheritValue();
      AppendValue(eCSSProperty_flex_grow, grow);
      AppendValue(eCSSProperty_flex_shrink, shrink);
      AppendValue(eCSSProperty_flex_basis, basis);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    if (mToken.mIdent.LowerCaseEqualsLiteral("none")) {
      if (!ExpectEndProperty(aErrorCode, PR_TRUE)) return PR_FALSE;
      grow.SetFloatValue(0.0f, eCSSUnit_Number);
      shrink.SetFloatValue(0.0f, eCSSUnit_Number);
      basis.SetAutoValue();
      AppendValue(eCSSProperty_flex_grow, grow);
      AppendValue(eCSSProperty_flex_shrink, shrink);
      AppendValue(eCSSProperty_flex_basis, basis);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
  }
  UngetToken();

  PRBool haveGrow = PR_FALSE;
  PRBool haveShrink = PR_FALSE;
  PRBool haveBasis = PR_FALSE;

  for (PRInt32 pass = 0; pass < 3; ++pass) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Symbol == mToken.mType ||
        (eCSSToken_Ident == mToken.mType &&
         !mToken.mIdent.LowerCaseEqualsLiteral("auto") &&
         !mToken.mIdent.LowerCaseEqualsLiteral("min-content") &&
         !mToken.mIdent.LowerCaseEqualsLiteral("max-content") &&
         !mToken.mIdent.LowerCaseEqualsLiteral("fit-content"))) {
      UngetToken();
      break;
    }
    if (!haveGrow && eCSSToken_Number == mToken.mType && mToken.mNumber >= 0.0f) {
      grow.SetFloatValue(mToken.mNumber, eCSSUnit_Number);
      haveGrow = PR_TRUE;
      if (GetToken(aErrorCode, PR_TRUE)) {
        if (eCSSToken_Number == mToken.mType && mToken.mNumber >= 0.0f) {
          shrink.SetFloatValue(mToken.mNumber, eCSSUnit_Number);
          haveShrink = PR_TRUE;
        } else {
          UngetToken();
        }
      }
    } else if (!haveBasis) {
      UngetToken();
      if (!ParseIntrinsicSize(aErrorCode, basis, VARIANT_AUTO | VARIANT_LP)) {
        return PR_FALSE;
      }
      haveBasis = PR_TRUE;
    } else {
      UngetToken();
      break;
    }
  }

  if (!haveGrow && !haveBasis) {
    return PR_FALSE;
  }
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }

  if (!haveGrow) {
    grow.SetFloatValue(1.0f, eCSSUnit_Number);
  }
  if (!haveShrink) {
    shrink.SetFloatValue(1.0f, eCSSUnit_Number);
  }
  if (!haveBasis) {
    basis.SetPercentValue(0.0f);
  }

  AppendValue(eCSSProperty_flex_grow, grow);
  AppendValue(eCSSProperty_flex_shrink, shrink);
  AppendValue(eCSSProperty_flex_basis, basis);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseFlexFlow(nsresult& aErrorCode)
{
  nsCSSValue dir, wrap;
  PRBool haveDir = PR_FALSE;
  PRBool haveWrap = PR_FALSE;

  for (PRInt32 pass = 0; pass < 2; ++pass) {
    nsCSSValue val;
    if (!haveDir && ParseVariant(aErrorCode, val, VARIANT_HK,
                                 nsCSSProps::kFlexDirectionKTable)) {
      if (val.GetUnit() == eCSSUnit_Inherit) {
        if (pass != 0 || !ExpectEndProperty(aErrorCode, PR_TRUE)) return PR_FALSE;
        AppendValue(eCSSProperty_flex_direction, val);
        AppendValue(eCSSProperty_flex_wrap, val);
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
      dir = val;
      haveDir = PR_TRUE;
    } else if (!haveWrap && ParseVariant(aErrorCode, val, VARIANT_HK,
                                         nsCSSProps::kFlexWrapKTable)) {
      wrap = val;
      haveWrap = PR_TRUE;
    } else {
      break;
    }
  }

  if (!haveDir && !haveWrap) {
    return PR_FALSE;
  }
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }

  if (!haveDir) {
    dir.SetIntValue(NS_STYLE_FLEX_DIRECTION_ROW, eCSSUnit_Enumerated);
  }
  if (!haveWrap) {
    wrap.SetIntValue(NS_STYLE_FLEX_WRAP_NOWRAP, eCSSUnit_Enumerated);
  }

  AppendValue(eCSSProperty_flex_direction, dir);
  AppendValue(eCSSProperty_flex_wrap, wrap);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseColumns(nsresult& aErrorCode)
{
  if (!nsContentUtils::GetBoolPref("layout.css.unprefixed-modern.enabled", PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSValue width, count;
  PRBool haveWidth = PR_FALSE;
  PRBool haveCount = PR_FALSE;
  PRInt32 autoCount = 0;

  for (PRInt32 pass = 0; pass < 2; ++pass) {
    nsCSSValue val;
    if (ParseVariant(aErrorCode, val, VARIANT_AUTO, nsnull)) {
      if (autoCount >= 2 || (haveWidth && haveCount)) {
        UngetToken();
        return PR_FALSE;
      }
      ++autoCount;
    } else if (!haveCount && ParseVariant(aErrorCode, val, VARIANT_INTEGER, nsnull)) {
      if (val.GetIntValue() < 1) {
        UngetToken();
        return PR_FALSE;
      }
      count = val;
      haveCount = PR_TRUE;
    } else if (!haveWidth && ParsePositiveVariant(aErrorCode, val, VARIANT_LENGTH, nsnull)) {
      width = val;
      haveWidth = PR_TRUE;
    } else {
      break;
    }
  }

  if (!haveWidth && !haveCount && autoCount == 0) {
    return PR_FALSE;
  }
  if ((haveWidth ? 1 : 0) + (haveCount ? 1 : 0) + autoCount > 2) {
    return PR_FALSE;
  }
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }

  if (!haveWidth) {
    width.SetAutoValue();
  }
  if (!haveCount) {
    count.SetAutoValue();
  }

  AppendValue(eCSSProperty__moz_column_width, width);
  AppendValue(eCSSProperty__moz_column_count, count);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 211): parse box-shadow:
   none | <shadow> [ , <shadow> ]*
   where <shadow> = inset? && <length>{2,4} && <color>? */
PRBool
CSSParserImpl::ParseBoxShadow(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue singleVal;
  if (ParseVariant(aErrorCode, singleVal, VARIANT_NONE | VARIANT_INHERIT,
                   nsnull)) {
    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      AppendValue(aPropID, singleVal);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    return PR_FALSE;
  }

  nsVoidArray shadows;
  PRBool ok = PR_TRUE;
  for (;;) {
    PRBool haveInset = PR_FALSE;
    PRBool haveColor = PR_FALSE;
    PRBool haveLengths = PR_FALSE;
    nsCSSValue lengths[4];
    PRInt32 numLengths = 0;
    nsCSSValue colorVal;

    for (;;) {
      if (!haveInset) {
        if (!GetToken(aErrorCode, PR_TRUE)) {
          break;
        }
        if (mToken.mType == eCSSToken_Ident &&
            mToken.mIdent.LowerCaseEqualsLiteral("inset")) {
          haveInset = PR_TRUE;
          continue;
        }
        UngetToken();
      }
      if (!haveLengths) {
        nsCSSValue firstLen;
        if (ParseVariant(aErrorCode, firstLen, VARIANT_LENGTH, nsnull)) {
          lengths[0] = firstLen;
          numLengths = 1;
          while (numLengths < 4) {
            nsCSSValue nextLen;
            if (!ParseVariant(aErrorCode, nextLen, VARIANT_LENGTH, nsnull)) {
              break;
            }
            lengths[numLengths++] = nextLen;
          }
          if (numLengths < 2) {
            ok = PR_FALSE;
            break;
          }
          /* blur-radius (3rd length) must be >= 0 */
          if (numLengths >= 3 && lengths[2].IsLengthUnit()) {
            if ((lengths[2].IsFixedLengthUnit() &&
                 lengths[2].GetLengthTwips() < 0) ||
                (!lengths[2].IsFixedLengthUnit() &&
                 lengths[2].GetFloatValue() < 0.0f)) {
              ok = PR_FALSE;
              break;
            }
          }
          haveLengths = PR_TRUE;
          continue;
        }
      }
      if (!haveColor) {
        if (ParseVariant(aErrorCode, colorVal, VARIANT_COLOR, nsnull)) {
          haveColor = PR_TRUE;
          continue;
        }
      }
      break;
    }

    if (!ok || !haveLengths) {
      ok = PR_FALSE;
      break;
    }

    nsCSSValue::Array* itemArr = nsCSSValue::Array::Create(6);
    if (!itemArr) {
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    if (haveInset) {
      itemArr->Item(0).SetStringValue(NS_LITERAL_STRING("inset"),
                                      eCSSUnit_String);
    }
    itemArr->Item(1) = lengths[0];
    itemArr->Item(2) = lengths[1];
    if (numLengths >= 3) {
      itemArr->Item(3) = lengths[2];
    }
    if (numLengths >= 4) {
      itemArr->Item(4) = lengths[3];
    }
    if (haveColor) {
      itemArr->Item(5) = colorVal;
    }

    nsCSSValue* itemVal = new nsCSSValue();
    if (!itemVal) {
      itemArr->AddRef();
      itemArr->Release();
      aErrorCode = NS_ERROR_OUT_OF_MEMORY;
      ok = PR_FALSE;
      break;
    }
    itemVal->SetArrayValue(itemArr, eCSSUnit_Array);
    shadows.AppendElement(itemVal);

    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Symbol == mToken.mType && ',' == mToken.mSymbol) {
      continue;
    }
    UngetToken();
    break;
  }

  if (ok && !ExpectEndProperty(aErrorCode, PR_TRUE)) {
    ok = PR_FALSE;
  }

  PRInt32 count = shadows.Count();
  if (!ok || 0 == count) {
    PRInt32 j;
    for (j = 0; j < count; j++) {
      delete NS_STATIC_CAST(nsCSSValue*, shadows.ElementAt(j));
    }
    return PR_FALSE;
  }

  nsCSSValue::Array* outerArr = nsCSSValue::Array::Create((PRUint16)count);
  if (!outerArr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    PRInt32 j;
    for (j = 0; j < count; j++) {
      delete NS_STATIC_CAST(nsCSSValue*, shadows.ElementAt(j));
    }
    return PR_FALSE;
  }

  PRInt32 i;
  for (i = 0; i < count; i++) {
    nsCSSValue* elem = NS_STATIC_CAST(nsCSSValue*, shadows.ElementAt(i));
    outerArr->Item((PRUint16)i) = *elem;
    delete elem;
  }

  nsCSSValue listValue;
  listValue.SetArrayValue(outerArr, eCSSUnit_Array);
  AppendValue(aPropID, listValue);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla (card 214): parse CSS filter function list:
   none | inherit | -moz-initial |
   [ brightness(...) | contrast(...) | grayscale(...) | opacity(...) ]+
   RetroZilla extension: blur(...), drop-shadow(...), saturate(...),
   sepia(...), invert(...) and hue-rotate(...) are accepted as well. */
PRBool
CSSParserImpl::ParseFilterList(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  nsCSSValue first;
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
        eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
      if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
        if (eCSSKeyword_initial == kw) {
          kw = eCSSKeyword__moz_initial;
        }
        first.SetIntValue(kw, eCSSUnit_Enumerated);
        AppendValue(aPropID, first);
        aErrorCode = NS_OK;
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  }
  UngetToken();

  nsVoidArray fns;
  PRBool ok = PR_TRUE;
  while (ok) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }
    if (eCSSToken_Function != mToken.mType) {
      ok = PR_FALSE;
      break;
    }

    nsAutoString fnName;
    PRInt32 fnKind = 0; /* 1 = number|percent >= 0, 2 = length >= 0,
                           3 = angle, 4 = drop-shadow */
    if (mToken.mIdent.LowerCaseEqualsLiteral("brightness")) {
      fnName.AssignLiteral("brightness");
      fnKind = 1;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("contrast")) {
      fnName.AssignLiteral("contrast");
      fnKind = 1;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("grayscale")) {
      fnName.AssignLiteral("grayscale");
      fnKind = 1;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("opacity")) {
      fnName.AssignLiteral("opacity");
      fnKind = 1;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("saturate")) {
      fnName.AssignLiteral("saturate");
      fnKind = 5; /* extended: number|percent >= 0 */
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("sepia")) {
      fnName.AssignLiteral("sepia");
      fnKind = 5;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("invert")) {
      fnName.AssignLiteral("invert");
      fnKind = 5;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("blur")) {
      fnName.AssignLiteral("blur");
      fnKind = 2;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("hue-rotate")) {
      fnName.AssignLiteral("hue-rotate");
      fnKind = 3;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("drop-shadow")) {
      fnName.AssignLiteral("drop-shadow");
      fnKind = 4;
    } else {
      ok = PR_FALSE;
      break;
    }
    if (fnKind >= 2 && !RZClipFilterClampEnabled()) {
      /* extended filter functions are behind a pref for negative control */
      ok = PR_FALSE;
      break;
    }

    if (!ExpectSymbol(aErrorCode, '(', PR_TRUE)) {
      ok = PR_FALSE;
      break;
    }

    nsVoidArray fnArgs;
    if (4 == fnKind) {
      /* drop-shadow(<x> <y> [<blur>] [<color>]) */
      PRInt32 nargs = 0;
      while (nargs < 4) {
        if (!GetToken(aErrorCode, PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
        if (mToken.IsSymbol(')')) {
          UngetToken();
          break;
        }
        nsCSSValue* argVal = new nsCSSValue();
        if (!argVal) {
          aErrorCode = NS_ERROR_OUT_OF_MEMORY;
          ok = PR_FALSE;
          break;
        }
        if (nargs < 3) {
          UngetToken();
          if (!ParseVariant(aErrorCode, *argVal, VARIANT_LENGTH, nsnull)) {
            delete argVal;
            ok = PR_FALSE;
            break;
          }
        } else {
          UngetToken();
          if (!ParseColor(aErrorCode, *argVal)) {
            delete argVal;
            ok = PR_FALSE;
            break;
          }
        }
        fnArgs.AppendElement(argVal);
        nargs++;
      }
      if (ok && (nargs < 2 || !ExpectSymbol(aErrorCode, ')', PR_TRUE))) {
        ok = PR_FALSE;
      }
      if (!ok) {
        PRInt32 j;
        for (j = 0; j < fnArgs.Count(); j++) {
          delete NS_STATIC_CAST(nsCSSValue*, fnArgs.ElementAt(j));
        }
        break;
      }
      nsCSSValue::Array* fnArr =
        nsCSSValue::Array::Create((PRUint16)(fnArgs.Count() + 1));
      if (!fnArr) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        PRInt32 j;
        for (j = 0; j < fnArgs.Count(); j++) {
          delete NS_STATIC_CAST(nsCSSValue*, fnArgs.ElementAt(j));
        }
        break;
      }
      fnArr->Item(0).SetStringValue(fnName, eCSSUnit_String);
      PRInt32 k;
      for (k = 0; k < fnArgs.Count(); k++) {
        fnArr->Item((PRUint16)(k + 1)) =
          *NS_STATIC_CAST(nsCSSValue*, fnArgs.ElementAt(k));
        delete NS_STATIC_CAST(nsCSSValue*, fnArgs.ElementAt(k));
      }
      nsCSSValue* fnVal = new nsCSSValue();
      if (!fnVal) {
        fnArr->Release();
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      fnVal->SetArrayValue(fnArr, eCSSUnit_Array);
      fns.AppendElement(fnVal);
    } else {
      nsCSSValue arg;
      if (!GetToken(aErrorCode, PR_TRUE)) {
        ok = PR_FALSE;
        break;
      }
      if (mToken.IsSymbol(')')) {
        if (2 == fnKind) {
          arg.SetFloatValue(0.0f, eCSSUnit_Pixel);
        } else if (3 == fnKind) {
          arg.SetFloatValue(0.0f, eCSSUnit_Degree);
        } else {
          arg.SetFloatValue(1.0f, eCSSUnit_Number);
        }
      } else {
        UngetToken();
        if (1 == fnKind || 5 == fnKind) {
          if (!ParseVariant(aErrorCode, arg, VARIANT_NUMBER | VARIANT_PERCENT, nsnull)) {
            ok = PR_FALSE;
            break;
          }
          if (eCSSUnit_Number == arg.GetUnit()) {
            if (arg.GetFloatValue() < 0.0f) {
              ok = PR_FALSE;
              break;
            }
          } else if (eCSSUnit_Percent == arg.GetUnit()) {
            if (arg.GetPercentValue() < 0.0f) {
              ok = PR_FALSE;
              break;
            }
          } else {
            ok = PR_FALSE;
            break;
          }
        } else if (2 == fnKind) {
          if (!ParseVariant(aErrorCode, arg, VARIANT_LENGTH, nsnull)) {
            ok = PR_FALSE;
            break;
          }
          if (arg.GetFloatValue() < 0.0f) {
            ok = PR_FALSE;
            break;
          }
        } else {
          if (!ParseVariant(aErrorCode, arg, VARIANT_ANGLE, nsnull)) {
            ok = PR_FALSE;
            break;
          }
        }
        if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
          ok = PR_FALSE;
          break;
        }
      }

      nsCSSValue::Array* fnArr = nsCSSValue::Array::Create(2);
      if (!fnArr) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      fnArr->Item(0).SetStringValue(fnName, eCSSUnit_String);
      fnArr->Item(1) = arg;

      nsCSSValue* fnVal = new nsCSSValue();
      if (!fnVal) {
        fnArr->Release();
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        ok = PR_FALSE;
        break;
      }
      fnVal->SetArrayValue(fnArr, eCSSUnit_Array);
      fns.AppendElement(fnVal);
    }

    if (ExpectEndProperty(aErrorCode, PR_TRUE)) {
      break;
    }
  }

  if (!ok) {
    PRInt32 j;
    for (j = 0; j < fns.Count(); j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(j));
    }
    return PR_FALSE;
  }

  PRInt32 count = fns.Count();
  if (0 == count) {
    return PR_FALSE;
  }

  nsCSSValue::Array* arr = nsCSSValue::Array::Create((PRUint16)count);
  if (!arr) {
    aErrorCode = NS_ERROR_OUT_OF_MEMORY;
    PRInt32 j;
    for (j = 0; j < count; j++) {
      delete NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(j));
    }
    return PR_FALSE;
  }

  PRInt32 i;
  for (i = 0; i < count; i++) {
    nsCSSValue* elem = NS_STATIC_CAST(nsCSSValue*, fns.ElementAt(i));
    arr->Item((PRUint16)i) = *elem;
    delete elem;
  }

  nsCSSValue listValue;
  listValue.SetArrayValue(arr, eCSSUnit_Array);
  AppendValue(aPropID, listValue);
  aErrorCode = NS_OK;
  return PR_TRUE;
}

/* RetroZilla: parse -webkit-line-clamp: none | inherit | -moz-initial |
   <positive integer>.  "none" is stored as integer 0. */
PRBool
CSSParserImpl::ParseWebkitLineClamp(nsresult& aErrorCode, nsCSSProperty aPropID)
{
  if (!RZClipFilterClampEnabled()) {
    return PR_FALSE;
  }
  nsCSSValue value;
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
    if (eCSSKeyword_none == kw || eCSSKeyword_inherit == kw ||
        eCSSKeyword__moz_initial == kw || eCSSKeyword_initial == kw) {
      if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSKeyword_none == kw) {
        value.SetIntValue(0, eCSSUnit_Integer);
      } else {
        if (eCSSKeyword_initial == kw) {
          kw = eCSSKeyword__moz_initial;
        }
        value.SetIntValue(kw, eCSSUnit_Enumerated);
      }
      AppendValue(aPropID, value);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    UngetToken();
  } else if (eCSSToken_Number == mToken.mType && mToken.mIntegerValid) {
    if (mToken.mInteger > 0 && ExpectEndProperty(aErrorCode, PR_TRUE)) {
      value.SetIntValue(mToken.mInteger, eCSSUnit_Integer);
      AppendValue(aPropID, value);
      aErrorCode = NS_OK;
      return PR_TRUE;
    }
    return PR_FALSE;
  }
  return PR_FALSE;
}

static PRBool
IsInternalOnlyCSSProperty(nsCSSProperty aPropID)
{
  switch (aPropID) {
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
      return PR_TRUE;
    default:
      return PR_FALSE;
  }
}

PRBool
CSSParserImpl::SetSinglePropertyCSSWideValue(nsresult& aErrorCode,
                                             nsCSSProperty aPropID,
                                             nsCSSUnit aUnit)
{
  NS_ASSERTION(0 <= aPropID && aPropID < eCSSProperty_COUNT_no_shorthands,
               "property out of range");
  void* storage = mTempData.PropertyAt(aPropID);
  switch (nsCSSProps::kTypeTable[aPropID]) {
    case eCSSType_Value: {
      nsCSSValue* val = NS_STATIC_CAST(nsCSSValue*, storage);
      *val = nsCSSValue(aUnit);
      break;
    }
    case eCSSType_Rect: {
      nsCSSRect* rect = NS_STATIC_CAST(nsCSSRect*, storage);
      rect->SetAllSidesTo(nsCSSValue(aUnit));
      break;
    }
    case eCSSType_ValuePair: {
      nsCSSValuePair* pair = NS_STATIC_CAST(nsCSSValuePair*, storage);
      pair->mXValue = nsCSSValue(aUnit);
      pair->mYValue = nsCSSValue(aUnit);
      break;
    }
    case eCSSType_ValueList: {
      nsCSSValueList** list = NS_STATIC_CAST(nsCSSValueList**, storage);
      delete *list;
      *list = new nsCSSValueList();
      if (!*list) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      (*list)->mValue = nsCSSValue(aUnit);
      break;
    }
    case eCSSType_CounterData: {
      nsCSSCounterData** data = NS_STATIC_CAST(nsCSSCounterData**, storage);
      delete *data;
      *data = new nsCSSCounterData();
      if (!*data) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      (*data)->mCounter = nsCSSValue(aUnit);
      break;
    }
    case eCSSType_Quotes: {
      nsCSSQuotes** quotes = NS_STATIC_CAST(nsCSSQuotes**, storage);
      delete *quotes;
      *quotes = new nsCSSQuotes();
      if (!*quotes) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      (*quotes)->mOpen = nsCSSValue(aUnit);
      break;
    }
    case eCSSType_Shadow: {
      nsCSSShadow** shadow = NS_STATIC_CAST(nsCSSShadow**, storage);
      delete *shadow;
      *shadow = new nsCSSShadow();
      if (!*shadow) {
        aErrorCode = NS_ERROR_OUT_OF_MEMORY;
        return PR_FALSE;
      }
      (*shadow)->mXOffset = nsCSSValue(aUnit);
      break;
    }
    default:
      NS_NOTREACHED("unknown property type");
      return PR_FALSE;
  }
  mTempData.SetPropertyBit(aPropID);
  return PR_TRUE;
}

PRBool
CSSParserImpl::ParseCSSWideKeyword(nsresult& aErrorCode,
                                   nsCSSProperty aPropID,
                                   PRBool* aHandled)
{
  *aHandled = PR_FALSE;
  if (IsInternalOnlyCSSProperty(aPropID)) {
    return PR_FALSE;
  }
  if (!nsContentUtils::GetBoolPref("layout.css.unset-revert.enabled", PR_TRUE)) {
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType) {
    UngetToken();
    return PR_FALSE;
  }
  nsCSSKeyword kw = nsCSSKeywords::LookupKeyword(mToken.mIdent);
  nsCSSUnit unit = eCSSUnit_Null;
  if (eCSSKeyword_unset == kw) {
    unit = eCSSUnit_Unset;
  } else if (eCSSKeyword_revert == kw) {
    unit = eCSSUnit_Revert;
  } else if (eCSSKeyword_revert_layer == kw) {
    unit = eCSSUnit_RevertLayer;
  } else if (eCSSProperty_all == aPropID) {
    if (eCSSKeyword_inherit == kw) {
      unit = eCSSUnit_Inherit;
    } else if (eCSSKeyword_initial == kw || eCSSKeyword__moz_initial == kw) {
      unit = eCSSUnit_Initial;
    }
  }
  if (eCSSUnit_Null == unit) {
    if (eCSSProperty_all == aPropID) {
      *aHandled = PR_TRUE;
      return PR_FALSE;
    }
    UngetToken();
    return PR_FALSE;
  }
  *aHandled = PR_TRUE;
  if (!ExpectEndProperty(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (nsCSSProps::IsShorthand(aPropID)) {
    CSSPROPS_FOR_SHORTHAND_SUBPROPERTIES(p, aPropID) {
      if (!SetSinglePropertyCSSWideValue(aErrorCode, *p, unit)) {
        return PR_FALSE;
      }
    }
  } else {
    if (!SetSinglePropertyCSSWideValue(aErrorCode, aPropID, unit)) {
      return PR_FALSE;
    }
  }
  aErrorCode = NS_OK;
  return PR_TRUE;
}

