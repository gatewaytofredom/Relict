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

/* RetroZilla (card 193): CSS color parsing translation unit
   (ParseColor, ParseColorComponent, ParseColorOpacity, CSS Color 4/5:
   rgb()/hsl() space syntax, hex4/hex8, color-mix(), light-dark(),
   oklab()/oklch()).  Compiled as its own TU (listed in Makefile.in). */

#include "nsCSSParserInternal.h"

// The types to pass to ParseColorComponent.  These correspond to the
// various datatypes that can go within rgb().
#define COLOR_TYPE_UNKNOWN 0
#define COLOR_TYPE_INTEGERS 1
#define COLOR_TYPE_PERCENTAGES 2
#define COLOR_TYPE_NONE 3

/* RetroZilla (card 166): CSS Color 4 4-digit (#RGBA) and 8-digit
   (#RRGGBBAA) hex colors. The 4-digit form replicates each digit, matching
   the expansion rule of the 3-digit form. Returns PR_FALSE for any other
   length or non-hex digit. */
static PRBool
RZParseHex4Or8Color(const nsString& aHex, nscolor& aResult)
{
  PRUint32 len = aHex.Length();
  PRUint32 digits[8];
  PRUint32 i;
  if (len != 4 && len != 8) {
    return PR_FALSE;
  }
  for (i = 0; i < len; i++) {
    PRUnichar ch = aHex.CharAt(i);
    if (ch >= PRUnichar('0') && ch <= PRUnichar('9')) {
      digits[i] = (PRUint32)(ch - PRUnichar('0'));
    } else if (ch >= PRUnichar('a') && ch <= PRUnichar('f')) {
      digits[i] = (PRUint32)(ch - PRUnichar('a')) + 10;
    } else if (ch >= PRUnichar('A') && ch <= PRUnichar('F')) {
      digits[i] = (PRUint32)(ch - PRUnichar('A')) + 10;
    } else {
      return PR_FALSE;
    }
  }
  PRUint8 r, g, b, a;
  if (len == 4) {
    r = (PRUint8)((digits[0] << 4) | digits[0]);
    g = (PRUint8)((digits[1] << 4) | digits[1]);
    b = (PRUint8)((digits[2] << 4) | digits[2]);
    a = (PRUint8)((digits[3] << 4) | digits[3]);
  } else {
    r = (PRUint8)((digits[0] << 4) | digits[1]);
    g = (PRUint8)((digits[2] << 4) | digits[3]);
    b = (PRUint8)((digits[4] << 4) | digits[5]);
    a = (PRUint8)((digits[6] << 4) | digits[7]);
  }
  aResult = NS_RGBA(r, g, b, a);
  return PR_TRUE;
}

/* RetroZilla (card 166): CSS Color 4 oklab() to linear-light sRGB
   (Bjorn Ottosson's reference matrices). */
static void
RZOkLabToLinearSRGB(double aL, double aA, double aB,
                    double& aR, double& aG, double& aBl)
{
  double l_ = aL + 0.3963377774 * aA + 0.2158037573 * aB;
  double m_ = aL - 0.1055613458 * aA - 0.0638541728 * aB;
  double s_ = aL - 0.0894841775 * aA - 1.2914855480 * aB;
  double l = l_ * l_ * l_;
  double m = m_ * m_ * m_;
  double s = s_ * s_ * s_;
  aR  = +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
  aG  = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
  aBl = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
}

/* RetroZilla (card 166): linear-light sRGB channel to an 8-bit sRGB channel
   (IEC 61966-2-1 transfer function, clamped to the sRGB gamut). */
static PRUint8
RZLinearSRGBTo8(double aC)
{
  double v;
  if (aC <= 0.0031308) {
    v = 12.92 * aC;
  } else {
    v = 1.055 * pow(aC, 1.0 / 2.4) - 0.055;
  }
  if (v < 0.0) v = 0.0;
  if (v > 1.0) v = 1.0;
  return (PRUint8)(v * 255.0 + 0.5);
}

/* RetroZilla (card 166): oklch(L C H) / oklab(L a b) with alpha in [0,1]
   converted to an nscolor in sRGB. */
static nscolor
RZOkColorToNSColor(double aL, double aX, double aY, PRBool aIsLch, double aAlpha)
{
  double a, b;
  if (aIsLch) {
    double hRad = aY * 3.14159265358979323846 / 180.0;
    a = aX * cos(hRad);
    b = aX * sin(hRad);
  } else {
    a = aX;
    b = aY;
  }
  double r, g, bl;
  RZOkLabToLinearSRGB(aL, a, b, r, g, bl);
  if (aAlpha < 0.0) aAlpha = 0.0;
  if (aAlpha > 1.0) aAlpha = 1.0;
  PRUint8 alpha8 = (PRUint8)(aAlpha * 255.0 + 0.5);
  return NS_RGBA(RZLinearSRGBTo8(r), RZLinearSRGBTo8(g), RZLinearSRGBTo8(bl),
                 alpha8);
}

static double
RZ8ToLinearSRGB(PRUint8 aChannel)
{
  double c = (double)aChannel / 255.0;
  if (c <= 0.04045) {
    return c / 12.92;
  }
  return pow((c + 0.055) / 1.055, 2.4);
}

static double
RZCbrt(double aVal)
{
  if (aVal < 0.0) {
    return -pow(-aVal, 1.0 / 3.0);
  }
  if (aVal > 0.0) {
    return pow(aVal, 1.0 / 3.0);
  }
  return 0.0;
}

static void
RZSRGBToOkLab(nscolor aColor, double& aL, double& aA, double& aB)
{
  double r = RZ8ToLinearSRGB(NS_GET_R(aColor));
  double g = RZ8ToLinearSRGB(NS_GET_G(aColor));
  double b = RZ8ToLinearSRGB(NS_GET_B(aColor));
  double l = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b;
  double m = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b;
  double s = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b;
  double l_ = RZCbrt(l);
  double m_ = RZCbrt(m);
  double s_ = RZCbrt(s);
  aL = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_;
  aA = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
  aB = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
}

static void
RZSRGBToHSL(nscolor aColor, double& aH, double& aS, double& aL)
{
  double r = NS_GET_R(aColor) / 255.0;
  double g = NS_GET_G(aColor) / 255.0;
  double b = NS_GET_B(aColor) / 255.0;
  double mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
  double mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
  double d = mx - mn;
  aL = (mx + mn) * 0.5;
  if (d <= 0.0) {
    aH = 0.0;
    aS = 0.0;
    return;
  }
  aS = (aL > 0.5) ? d / (2.0 - mx - mn) : d / (mx + mn);
  if (mx == r) {
    aH = (g - b) / d + (g < b ? 6.0 : 0.0);
  } else if (mx == g) {
    aH = (b - r) / d + 2.0;
  } else {
    aH = (r - g) / d + 4.0;
  }
  aH *= 60.0;
}

static double
RZHueToRGB(double p, double q, double t)
{
  if (t < 0.0) t += 1.0;
  if (t > 1.0) t -= 1.0;
  if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
  if (t < 1.0 / 2.0) return q;
  if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
  return p;
}

static double
RZInterpolateHue(double aH1, double aH2, double aW1, double aW2,
                 PRInt32 aHueMethod)
{
  double diff = aH2 - aH1;
  if (aHueMethod == NS_CSS_HUE_SHORTER) {
    if (diff > 180.0) {
      aH1 += 360.0;
    } else if (diff < -180.0) {
      aH2 += 360.0;
    }
  } else if (aHueMethod == NS_CSS_HUE_LONGER) {
    if (diff > 0.0 && diff < 180.0) {
      aH1 += 360.0;
    } else if (diff > -180.0 && diff <= 0.0) {
      aH2 += 360.0;
    }
  } else if (aHueMethod == NS_CSS_HUE_INCREASING) {
    if (aH2 < aH1) {
      aH2 += 360.0;
    }
  } else if (aHueMethod == NS_CSS_HUE_DECREASING) {
    if (aH1 < aH2) {
      aH1 += 360.0;
    }
  }
  double h = aH1 * aW1 + aH2 * aW2;
  h = h - 360.0 * floor(h / 360.0);
  if (h < 0.0) {
    h += 360.0;
  }
  return h;
}

static PRUint8
RZClampUnitTo8(double aVal)
{
  if (aVal < 0.0) aVal = 0.0;
  if (aVal > 1.0) aVal = 1.0;
  return (PRUint8)(aVal * 255.0 + 0.5);
}

PRBool
RZComputeColorMix(nscolor aC1, nscolor aC2,
                  double aW1, double aW2, double aAlphaMult,
                  PRInt32 aSpace, PRInt32 aHueMethod,
                  nscolor& aOut)
{
  double a1 = NS_GET_A(aC1) / 255.0;
  double a2 = NS_GET_A(aC2) / 255.0;
  double aoInterp = a1 * aW1 + a2 * aW2;
  double ao = aoInterp * aAlphaMult;
  if (ao < 0.0) ao = 0.0;
  if (ao > 1.0) ao = 1.0;

  if (aSpace == NS_CSS_COLORSPACE_OKLCH) {
    double l1, labA1, labB1, l2, labA2, labB2;
    RZSRGBToOkLab(aC1, l1, labA1, labB1);
    RZSRGBToOkLab(aC2, l2, labA2, labB2);
    double c1 = sqrt(labA1 * labA1 + labB1 * labB1);
    double c2 = sqrt(labA2 * labA2 + labB2 * labB2);
    double h1 = (c1 >= 1e-4) ? atan2(labB1, labA1) * 180.0 / 3.14159265358979323846 : 0.0;
    double h2 = (c2 >= 1e-4) ? atan2(labB2, labA2) * 180.0 / 3.14159265358979323846 : 0.0;
    if (h1 < 0.0) h1 += 360.0;
    if (h2 < 0.0) h2 += 360.0;
    PRBool p1 = (c1 < 1e-4 || a1 <= 0.0);
    PRBool p2 = (c2 < 1e-4 || a2 <= 0.0);
    if (p1 && !p2) h1 = h2;
    else if (p2 && !p1) h2 = h1;
    double L = 0.0, C = 0.0;
    if (aoInterp > 0.0) {
      L = (l1 * a1 * aW1 + l2 * a2 * aW2) / aoInterp;
      C = (c1 * a1 * aW1 + c2 * a2 * aW2) / aoInterp;
    }
    double H = RZInterpolateHue(h1, h2, aW1, aW2, aHueMethod);
    aOut = RZOkColorToNSColor(L, C, H, PR_TRUE, ao);
    return PR_TRUE;
  }

  if (aSpace == NS_CSS_COLORSPACE_OKLAB) {
    double l1, labA1, labB1, l2, labA2, labB2;
    RZSRGBToOkLab(aC1, l1, labA1, labB1);
    RZSRGBToOkLab(aC2, l2, labA2, labB2);
    double L = 0.0, A = 0.0, B = 0.0;
    if (aoInterp > 0.0) {
      L = (l1 * a1 * aW1 + l2 * a2 * aW2) / aoInterp;
      A = (labA1 * a1 * aW1 + labA2 * a2 * aW2) / aoInterp;
      B = (labB1 * a1 * aW1 + labB2 * a2 * aW2) / aoInterp;
    }
    aOut = RZOkColorToNSColor(L, A, B, PR_FALSE, ao);
    return PR_TRUE;
  }

  if (aSpace == NS_CSS_COLORSPACE_HSL) {
    double h1, s1, l1, h2, s2, l2;
    RZSRGBToHSL(aC1, h1, s1, l1);
    RZSRGBToHSL(aC2, h2, s2, l2);
    PRBool p1 = (s1 < 1e-4 || a1 <= 0.0);
    PRBool p2 = (s2 < 1e-4 || a2 <= 0.0);
    if (p1 && !p2) h1 = h2;
    else if (p2 && !p1) h2 = h1;
    double S = 0.0, L = 0.0;
    if (aoInterp > 0.0) {
      S = (s1 * a1 * aW1 + s2 * a2 * aW2) / aoInterp;
      L = (l1 * a1 * aW1 + l2 * a2 * aW2) / aoInterp;
    }
    double H = RZInterpolateHue(h1, h2, aW1, aW2, aHueMethod);
    double r, g, b;
    if (S <= 0.0) {
      r = g = b = L;
    } else {
      double q = (L < 0.5) ? L * (1.0 + S) : L + S - L * S;
      double p = 2.0 * L - q;
      double hk = H / 360.0;
      r = RZHueToRGB(p, q, hk + 1.0 / 3.0);
      g = RZHueToRGB(p, q, hk);
      b = RZHueToRGB(p, q, hk - 1.0 / 3.0);
    }
    aOut = NS_RGBA(RZClampUnitTo8(r), RZClampUnitTo8(g), RZClampUnitTo8(b),
                   RZClampUnitTo8(ao));
    return PR_TRUE;
  }

  if (aSpace == NS_CSS_COLORSPACE_SRGB_LINEAR) {
    double r = 0.0, g = 0.0, b = 0.0;
    if (aoInterp > 0.0) {
      r = (RZ8ToLinearSRGB(NS_GET_R(aC1)) * a1 * aW1 +
           RZ8ToLinearSRGB(NS_GET_R(aC2)) * a2 * aW2) / aoInterp;
      g = (RZ8ToLinearSRGB(NS_GET_G(aC1)) * a1 * aW1 +
           RZ8ToLinearSRGB(NS_GET_G(aC2)) * a2 * aW2) / aoInterp;
      b = (RZ8ToLinearSRGB(NS_GET_B(aC1)) * a1 * aW1 +
           RZ8ToLinearSRGB(NS_GET_B(aC2)) * a2 * aW2) / aoInterp;
    }
    aOut = NS_RGBA(RZLinearSRGBTo8(r), RZLinearSRGBTo8(g), RZLinearSRGBTo8(b),
                   RZClampUnitTo8(ao));
    return PR_TRUE;
  }

  /* NS_CSS_COLORSPACE_SRGB (default) */
  double r = 0.0, g = 0.0, b = 0.0;
  if (aoInterp > 0.0) {
    r = (NS_GET_R(aC1) / 255.0 * a1 * aW1 +
         NS_GET_R(aC2) / 255.0 * a2 * aW2) / aoInterp;
    g = (NS_GET_G(aC1) / 255.0 * a1 * aW1 +
         NS_GET_G(aC2) / 255.0 * a2 * aW2) / aoInterp;
    b = (NS_GET_B(aC1) / 255.0 * a1 * aW1 +
         NS_GET_B(aC2) / 255.0 * a2 * aW2) / aoInterp;
  }
  aOut = NS_RGBA(RZClampUnitTo8(r), RZClampUnitTo8(g), RZClampUnitTo8(b),
                 RZClampUnitTo8(ao));
  return PR_TRUE;
}

static double
RZSRGBComponentToLinear(double aC)
{
  double sign = (aC < 0.0) ? -1.0 : 1.0;
  double absC = fabs(aC);
  if (absC <= 0.04045) {
    return aC / 12.92;
  }
  return sign * pow((absC + 0.055) / 1.055, 2.4);
}

static nscolor
RZDisplayP3ToNSColor(double aR, double aG, double aB, double aAlpha)
{
  double lr = RZSRGBComponentToLinear(aR);
  double lg = RZSRGBComponentToLinear(aG);
  double lb = RZSRGBComponentToLinear(aB);
  double sr =  1.2249401710 * lr - 0.2249401710 * lg;
  double sg = -0.0420569650 * lr + 1.0420569650 * lg;
  double sb = -0.0196375548 * lr - 0.0786360436 * lg + 1.0982735984 * lb;
  return NS_RGBA(RZLinearSRGBTo8(sr), RZLinearSRGBTo8(sg), RZLinearSRGBTo8(sb),
                 RZClampUnitTo8(aAlpha));
}

PRBool CSSParserImpl::ParseColor(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }

  nsCSSToken* tk = &mToken;
  nscolor rgba;
  switch (tk->mType) {
    case eCSSToken_ID:
    case eCSSToken_Ref:
      // #xxyyzz, plus CSS Color 4 #rgba / #rrggbbaa (card 166)
      if (NS_HexToRGB(tk->mIdent, &rgba)) {
        aValue.SetColorValue(rgba);
        return PR_TRUE;
      }
      if (RZParseHex4Or8Color(tk->mIdent, rgba)) {
        aValue.SetColorValue(rgba);
        return PR_TRUE;
      }
      break;

    case eCSSToken_Ident:
      if (tk->mIdent.LowerCaseEqualsLiteral("transparent")) {
        aValue.SetColorValue(NS_RGBA(0, 0, 0, 0));
        return PR_TRUE;
      }
      if (NS_ColorNameToRGB(tk->mIdent, &rgba)) {
        aValue.SetStringValue(tk->mIdent, eCSSUnit_String);
        return PR_TRUE;
      }
      else {
        nsCSSKeyword keyword = nsCSSKeywords::LookupKeyword(tk->mIdent);
        if (eCSSKeyword_UNKNOWN < keyword) { // known keyword
          PRInt32 value;
          if (nsCSSProps::FindKeyword(keyword, nsCSSProps::kColorKTable, value)) {
            aValue.SetIntValue(value, eCSSUnit_Integer);
            return PR_TRUE;
          }
        }
      }
      break;
    case eCSSToken_Function:
      if (mToken.mIdent.LowerCaseEqualsLiteral("rgb") ||
          mToken.mIdent.LowerCaseEqualsLiteral("-moz-rgba") ||
          (mHandleAlphaColors && mToken.mIdent.LowerCaseEqualsLiteral("rgba"))) {
        PRBool isRgba = !mToken.mIdent.LowerCaseEqualsLiteral("rgb");
        PRUint8 r, g, b, a = 255;
        PRInt32 type = COLOR_TYPE_UNKNOWN;
        if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
          return PR_FALSE;
        }
        if (GetToken(aErrorCode, PR_TRUE)) {
          if (eCSSToken_Ident == mToken.mType &&
              mToken.mIdent.LowerCaseEqualsLiteral("from")) {
            return ParseRelativeColor(aErrorCode, 0, aValue);
          }
          UngetToken();
        } else {
          REPORT_UNEXPECTED_EOF(PEColorEOF);
          return PR_FALSE;
        }
        if (!ParseColorComponent(aErrorCode, r, type, 0)) {
          return PR_FALSE;
        }
        if (ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
          // Legacy comma-separated syntax does not allow CSS Color 4 'none'.
          if (type == COLOR_TYPE_NONE) {
            return PR_FALSE;
          }
          // Comma-separated: rgb(r, g, b) or rgba(r, g, b, a). CSS Color 4
          // makes rgb() and rgba() aliases, so either takes an optional alpha.
          if (!ParseColorComponent(aErrorCode, g, type, ',') ||
              !ParseColorComponent(aErrorCode, b, type, 0)) {
            return PR_FALSE;
          }
          if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
            aValue.SetColorValue(NS_RGB(r, g, b));
            return PR_TRUE;
          }
          if ((isRgba || mHandleAlphaColors) &&
              ExpectSymbol(aErrorCode, ',', PR_TRUE) &&
              ParseColorOpacity(aErrorCode, a)) {
            aValue.SetColorValue(NS_RGBA(r, g, b, a));
            return PR_TRUE;
          }
          return PR_FALSE;
        }
        // Space-separated CSS Color 4: rgb(r g b) or rgb(r g b / a). This
        // syntax may mix numbers, percentages, and 'none', so reset the type.
        type = COLOR_TYPE_UNKNOWN;
        if (!ParseColorComponent(aErrorCode, g, type, 0)) {
          return PR_FALSE;
        }
        type = COLOR_TYPE_UNKNOWN;
        if (!ParseColorComponent(aErrorCode, b, type, 0)) {
          return PR_FALSE;
        }
        if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
          aValue.SetColorValue(NS_RGB(r, g, b));
          return PR_TRUE;
        }
        if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
          if (GetToken(aErrorCode, PR_TRUE)) {
            if (eCSSToken_Ident == mToken.mType &&
                mToken.mIdent.LowerCaseEqualsLiteral("none")) {
              if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
                REPORT_UNEXPECTED_TOKEN(PEExpectedCloseParen);
                return PR_FALSE;
              }
              aValue.SetColorValue(NS_RGBA(r, g, b, 0));
              return PR_TRUE;
            }
            UngetToken();
          }
          if (ParseColorOpacity(aErrorCode, a)) {
            aValue.SetColorValue(NS_RGBA(r, g, b, a));
            return PR_TRUE;
          }
        }
        return PR_FALSE;
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("hsl")) {
        // hsl ( hue , saturation , lightness ) or hsl(h s l [/ a]) or hsl(from ...)
        if (ParseHSLColor(aErrorCode, rgba, ')')) {
          aValue.SetColorValue(rgba);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("-moz-hsla") ||
               (mHandleAlphaColors && mToken.mIdent.LowerCaseEqualsLiteral("hsla"))) {
        // hsla ( hue , saturation , lightness , opacity ) or hsla(h s l [/ a])
        // CSS Color 4 makes hsl() and hsla() aliases: ParseHSLColor takes
        // the optional alpha in both syntaxes and consumes the ')'.
        if (ParseHSLColor(aErrorCode, rgba, ')')) {
          aValue.SetColorValue(rgba);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("hwb")) {
        if (ParseHWBColor(aErrorCode, rgba)) {
          aValue.SetColorValue(rgba);
          return PR_TRUE;
        }
        return PR_FALSE;
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("light-dark")) {
        return ParseLightDarkColor(aErrorCode, aValue);
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("color-mix")) {
        // RetroZilla (card 166): color-mix(in <space>, c1 p1, c2 p2)
        return ParseColorMix(aErrorCode, aValue);
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("color")) {
        // CSS Color 4: color(display-p3|srgb|srgb-linear r g b [/ a])
        return ParseColorFunction(aErrorCode, aValue);
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("oklch")) {
        // RetroZilla (card 166): oklch(L C H [/ A])
        return ParseOkColor(aErrorCode, aValue, PR_TRUE);
      }
      else if (mToken.mIdent.LowerCaseEqualsLiteral("oklab")) {
        // RetroZilla (card 166): oklab(L a b [/ A])
        return ParseOkColor(aErrorCode, aValue, PR_FALSE);
      }
      break;
    default:
      break;
  }

  // try 'xxyyzz' without '#' prefix for compatibility with IE and Nav4x (bug 23236 and 45804)
  if (mNavQuirkMode && !IsParsingCompoundProperty()) {
    // - If the string starts with 'a-f', the nsCSSScanner builds the
    //   token as a eCSSToken_Ident and we can parse the string as a
    //   'xxyyzz' RGB color.
    // - If it only contains '0-9' digits, the token is a
    //   eCSSToken_Number and it must be converted back to a 6
    //   characters string to be parsed as a RGB color.
    // - If it starts with '0-9' and contains any 'a-f', the token is a
    //   eCSSToken_Dimension, the mNumber part must be converted back to
    //   a string and the mIdent part must be appended to that string so
    //   that the resulting string has 6 characters.
    // Note: This is a hack for Nav compatibility.  Do not attempt to
    // simplify it by hacking into the ncCSSScanner.  This would be very
    // bad.
    nsAutoString str;
    char buffer[20];
    switch (tk->mType) {
      case eCSSToken_Ident:
        str.Assign(tk->mIdent);
        break;

      case eCSSToken_Number:
        if (tk->mIntegerValid) {
          PR_snprintf(buffer, sizeof(buffer), "%06d", tk->mInteger);
          str.AssignWithConversion(buffer);
        }
        break;

      case eCSSToken_Dimension:
        if (tk->mIdent.Length() <= 6) {
          PR_snprintf(buffer, sizeof(buffer), "%06.0f", tk->mNumber);
          nsAutoString temp;
          temp.AssignWithConversion(buffer);
          temp.Right(str, 6 - tk->mIdent.Length());
          str.Append(tk->mIdent);
        }
        break;
      default:
        // There is a whole bunch of cases that are
        // not handled by this switch.  Ignore them.
        break;
    }
    if (NS_HexToRGB(str, &rgba)) {
      aValue.SetColorValue(rgba);
      return PR_TRUE;
    }
  }

  // It's not a color
  REPORT_UNEXPECTED_TOKEN(PEColorNotColor);
  UngetToken();
  return PR_FALSE;
}

// RetroZilla (card 144): CSS Color 5 light-dark(<color>, <color>)
PRBool CSSParserImpl::ParseLightDarkArg(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("transparent")) {
    aValue.SetColorValue(NS_RGBA(0, 0, 0, 0));
    return PR_TRUE;
  }
  UngetToken();
  return ParseColor(aErrorCode, aValue);
}

PRBool CSSParserImpl::ParseLightDarkColor(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (mLightDarkDepth >= 16) {
    return PR_FALSE;
  }
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    return PR_FALSE;
  }
  ++mLightDarkDepth;
  nsCSSValue lightVal, darkVal;
  PRBool ok = ParseLightDarkArg(aErrorCode, lightVal) &&
              ExpectSymbol(aErrorCode, ',', PR_TRUE) &&
              ParseLightDarkArg(aErrorCode, darkVal) &&
              ExpectSymbol(aErrorCode, ')', PR_TRUE);
  --mLightDarkDepth;
  if (!ok) {
    return PR_FALSE;
  }
  nsCSSValue::Array* arr = nsCSSValue::Array::Create(3);
  if (!arr) {
    return PR_FALSE;
  }
  arr->Item(0).SetIntValue(NS_CSS_FUNC_LIGHT_DARK, eCSSUnit_Enumerated);
  arr->Item(1) = lightVal;
  arr->Item(2) = darkVal;
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

static PRBool
RZExtractFallbackColor(const nsCSSValue& aVal, nscolor& aOut)
{
  if (aVal.GetUnit() == eCSSUnit_Color) {
    aOut = aVal.GetColorValue();
    return PR_TRUE;
  }
  if (aVal.GetUnit() == eCSSUnit_String) {
    nsAutoString s;
    aVal.GetStringValue(s);
    return NS_ColorNameToRGB(s, &aOut);
  }
  if (aVal.GetUnit() == eCSSUnit_Integer &&
      aVal.GetIntValue() == NS_STYLE_COLOR_TRANSPARENT) {
    aOut = NS_RGBA(0, 0, 0, 0);
    return PR_TRUE;
  }
  if (aVal.GetUnit() == eCSSUnit_Array) {
    nsCSSValue::Array* arr = aVal.GetArrayValue();
    if (arr && arr->Count() == 3 &&
        eCSSUnit_Enumerated == arr->Item(0).GetUnit() &&
        NS_CSS_FUNC_LIGHT_DARK == arr->Item(0).GetIntValue()) {
      return RZExtractFallbackColor(arr->Item(1), aOut);
    }
  }
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseColorScheme(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (ParseVariant(aErrorCode, aValue, VARIANT_INHERIT, nsnull)) {
    return PR_TRUE;
  }

  PRBool hasNormal = PR_FALSE;
  PRBool hasLight = PR_FALSE;
  PRBool hasDark = PR_FALSE;
  PRBool hasOnly = PR_FALSE;
  PRBool onlyAfterScheme = PR_FALSE;
  PRBool hasScheme = PR_FALSE;
  PRInt32 count = 0;

  for (;;) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      break;
    }
    if (eCSSToken_Ident != mToken.mType) {
      UngetToken();
      break;
    }
    if (mToken.mIdent.LowerCaseEqualsLiteral("normal")) {
      if (count > 0) {
        return PR_FALSE;
      }
      hasNormal = PR_TRUE;
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("only")) {
      if (hasOnly || hasNormal) {
        return PR_FALSE;
      }
      hasOnly = PR_TRUE;
      if (hasScheme) {
        onlyAfterScheme = PR_TRUE;
      }
    } else if (mToken.mIdent.LowerCaseEqualsLiteral("inherit") ||
               mToken.mIdent.LowerCaseEqualsLiteral("initial") ||
               mToken.mIdent.LowerCaseEqualsLiteral("unset") ||
               mToken.mIdent.LowerCaseEqualsLiteral("revert") ||
               mToken.mIdent.LowerCaseEqualsLiteral("revert-layer") ||
               mToken.mIdent.LowerCaseEqualsLiteral("default")) {
      return PR_FALSE;
    } else {
      if (hasNormal || onlyAfterScheme) {
        return PR_FALSE;
      }
      if (mToken.mIdent.LowerCaseEqualsLiteral("light")) {
        hasLight = PR_TRUE;
      } else if (mToken.mIdent.LowerCaseEqualsLiteral("dark")) {
        hasDark = PR_TRUE;
      }
      hasScheme = PR_TRUE;
    }
    ++count;
  }

  if (hasNormal) {
    aValue.SetIntValue(NS_STYLE_COLOR_SCHEME_NORMAL, eCSSUnit_Enumerated);
    return PR_TRUE;
  }
  if (!hasScheme) {
    return PR_FALSE;
  }
  if (hasDark && !hasLight) {
    aValue.SetIntValue(NS_STYLE_COLOR_SCHEME_DARK, eCSSUnit_Enumerated);
  } else if (hasLight && hasDark) {
    aValue.SetIntValue(NS_STYLE_COLOR_SCHEME_LIGHT_DARK, eCSSUnit_Enumerated);
  } else {
    aValue.SetIntValue(NS_STYLE_COLOR_SCHEME_LIGHT, eCSSUnit_Enumerated);
  }
  return PR_TRUE;
}

/* RetroZilla (card 166): parse one number-or-percentage argument of
   oklch()/oklab(). Percentages are scaled by aPctScale (1.0 for lightness,
   0.4 for chroma/a/b per the CSS Color 4 reference ranges, 360 for hue). */
PRBool CSSParserImpl::ParseOkNumber(nsresult& aErrorCode, double& aValue,
                                    double aPctScale)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Percentage == mToken.mType) {
    aValue = (double)mToken.mNumber * aPctScale;
    return PR_TRUE;
  }
  if (eCSSToken_Number == mToken.mType) {
    aValue = (double)mToken.mNumber;
    return PR_TRUE;
  }
  if (eCSSToken_Dimension == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("deg")) {
    aValue = (double)mToken.mNumber;
    return PR_TRUE;
  }
  if (eCSSToken_Dimension == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("rad")) {
    aValue = (double)mToken.mNumber * 180.0 / 3.14159265358979323846;
    return PR_TRUE;
  }
  if (eCSSToken_Dimension == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("grad")) {
    aValue = (double)mToken.mNumber * 0.9;
    return PR_TRUE;
  }
  if (eCSSToken_Dimension == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("turn")) {
    aValue = (double)mToken.mNumber * 360.0;
    return PR_TRUE;
  }
  REPORT_UNEXPECTED_TOKEN(PEExpectedNumber);
  UngetToken();
  return PR_FALSE;
}

/* RetroZilla (card 166): parse oklch(L C H [/ A]) (aIsLch) or
   oklab(L a b [/ A]) and convert to an sRGB color. */
PRBool CSSParserImpl::ParseOkColor(nsresult& aErrorCode, nsCSSValue& aValue,
                                   PRBool aIsLch)
{
  if (mColorFuncDepth >= 16) {
    return PR_FALSE;
  }
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    return PR_FALSE;
  }
  ++mColorFuncDepth;
  double l, x, y;
  PRBool ok = ParseOkNumber(aErrorCode, l, 1.0);
  if (ok) ok = ParseOkNumber(aErrorCode, x, 0.4);
  if (ok) ok = ParseOkNumber(aErrorCode, y, aIsLch ? 360.0 : 0.4);
  double alpha = 1.0;
  if (ok) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      ok = PR_FALSE;
    } else if (mToken.IsSymbol('/')) {
      if (!ParseOkNumber(aErrorCode, alpha, 1.0)) {
        ok = PR_FALSE;
      } else if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
        ok = PR_FALSE;
      }
    } else if (!mToken.IsSymbol(')')) {
      /* not the closing paren: put it back and fail the expect below */
      UngetToken();
      ok = ExpectSymbol(aErrorCode, ')', PR_TRUE);
    }
  }
  --mColorFuncDepth;
  if (!ok) {
    return PR_FALSE;
  }
  if (alpha < 0.0) alpha = 0.0;
  if (alpha > 1.0) alpha = 1.0;
  aValue.SetColorValue(RZOkColorToNSColor(l, x, y, aIsLch, alpha));
  return PR_TRUE;
}

/* CSS Color 4: parse one channel or alpha of color(...): number, percentage,
   or 'none' (treated as 0.0). */
PRBool CSSParserImpl::ParseColorFunctionComponent(nsresult& aErrorCode,
                                                  double& aValue)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Number == mToken.mType ||
      eCSSToken_Percentage == mToken.mType) {
    aValue = (double)mToken.mNumber;
    return PR_TRUE;
  }
  if (eCSSToken_Ident == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("none")) {
    aValue = 0.0;
    return PR_TRUE;
  }
  REPORT_UNEXPECTED_TOKEN(PEExpectedNumber);
  UngetToken();
  return PR_FALSE;
}

/* CSS Color 4: color( <predefined-rgb> r g b [/ a] ) */
PRBool CSSParserImpl::ParseColorFunction(nsresult& aErrorCode,
                                         nsCSSValue& aValue)
{
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType) {
    UngetToken();
    return PR_FALSE;
  }
  PRBool isDisplayP3 = PR_FALSE;
  PRBool isSrgbLinear = PR_FALSE;
  if (mToken.mIdent.LowerCaseEqualsLiteral("display-p3")) {
    isDisplayP3 = PR_TRUE;
  } else if (mToken.mIdent.LowerCaseEqualsLiteral("srgb-linear")) {
    isSrgbLinear = PR_TRUE;
  } else if (!mToken.mIdent.LowerCaseEqualsLiteral("srgb")) {
    UngetToken();
    return PR_FALSE;
  }

  double r = 0.0, g = 0.0, b = 0.0;
  if (!ParseColorFunctionComponent(aErrorCode, r) ||
      !ParseColorFunctionComponent(aErrorCode, g) ||
      !ParseColorFunctionComponent(aErrorCode, b)) {
    return PR_FALSE;
  }
  double alpha = 1.0;
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (mToken.IsSymbol('/')) {
    if (!ParseColorFunctionComponent(aErrorCode, alpha)) {
      return PR_FALSE;
    }
    if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      return PR_FALSE;
    }
  } else if (!mToken.IsSymbol(')')) {
    UngetToken();
    if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      return PR_FALSE;
    }
  }

  if (isDisplayP3) {
    aValue.SetColorValue(RZDisplayP3ToNSColor(r, g, b, alpha));
  } else if (isSrgbLinear) {
    aValue.SetColorValue(NS_RGBA(RZLinearSRGBTo8(r), RZLinearSRGBTo8(g),
                                 RZLinearSRGBTo8(b), RZClampUnitTo8(alpha)));
  } else {
    aValue.SetColorValue(NS_RGBA(RZClampUnitTo8(r), RZClampUnitTo8(g),
                                 RZClampUnitTo8(b), RZClampUnitTo8(alpha)));
  }
  return PR_TRUE;
}

/* RetroZilla (card 166): one color-mix() argument: <color> <pct>? or
   <pct> <color>. */
PRBool CSSParserImpl::ParseColorMixArg(nsresult& aErrorCode,
                                       nsCSSValue& aColorVal,
                                       float& aPercent, PRBool& aHasPercent)
{
  aHasPercent = PR_FALSE;
  aPercent = 0.0f;
  if (mColorFuncDepth >= 16) {
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Percentage == mToken.mType) {
    aPercent = mToken.mNumber;
    aHasPercent = PR_TRUE;
  } else {
    UngetToken();
  }
  ++mColorFuncDepth;
  PRBool ok = ParseColor(aErrorCode, aColorVal);
  --mColorFuncDepth;
  if (!ok) {
    return PR_FALSE;
  }
  if (!aHasPercent) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    if (eCSSToken_Percentage == mToken.mType) {
      aPercent = mToken.mNumber;
      aHasPercent = PR_TRUE;
      return PR_TRUE;
    }
    UngetToken();
  }
  return PR_TRUE;
}

/* RetroZilla (card 166): color-mix(in <colorspace> [<hue-method> hue]?,
   <color> <p1>?, <color> <p2>?). */
PRBool CSSParserImpl::ParseColorMix(nsresult& aErrorCode, nsCSSValue& aValue)
{
  if (mColorFuncDepth >= 16) {
    return PR_FALSE;
  }
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType ||
      !mToken.mIdent.LowerCaseEqualsLiteral("in")) {
    UngetToken();
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    return PR_FALSE;
  }
  if (eCSSToken_Ident != mToken.mType) {
    UngetToken();
    return PR_FALSE;
  }
  PRInt32 space = NS_CSS_COLORSPACE_SRGB;
  PRBool isPolar = PR_FALSE;
  if (mToken.mIdent.LowerCaseEqualsLiteral("srgb")) {
    space = NS_CSS_COLORSPACE_SRGB;
  } else if (mToken.mIdent.LowerCaseEqualsLiteral("srgb-linear")) {
    space = NS_CSS_COLORSPACE_SRGB_LINEAR;
  } else if (mToken.mIdent.LowerCaseEqualsLiteral("oklab")) {
    space = NS_CSS_COLORSPACE_OKLAB;
  } else if (mToken.mIdent.LowerCaseEqualsLiteral("oklch")) {
    space = NS_CSS_COLORSPACE_OKLCH;
    isPolar = PR_TRUE;
  } else if (mToken.mIdent.LowerCaseEqualsLiteral("hsl")) {
    space = NS_CSS_COLORSPACE_HSL;
    isPolar = PR_TRUE;
  } else {
    UngetToken();
    return PR_FALSE;
  }

  PRInt32 hueMethod = NS_CSS_HUE_SHORTER;
  if (isPolar) {
    if (!GetToken(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    if (eCSSToken_Ident == mToken.mType) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("shorter")) {
        hueMethod = NS_CSS_HUE_SHORTER;
      } else if (mToken.mIdent.LowerCaseEqualsLiteral("longer")) {
        hueMethod = NS_CSS_HUE_LONGER;
      } else if (mToken.mIdent.LowerCaseEqualsLiteral("increasing")) {
        hueMethod = NS_CSS_HUE_INCREASING;
      } else if (mToken.mIdent.LowerCaseEqualsLiteral("decreasing")) {
        hueMethod = NS_CSS_HUE_DECREASING;
      } else {
        UngetToken();
        return PR_FALSE;
      }
      if (!GetToken(aErrorCode, PR_TRUE)) {
        return PR_FALSE;
      }
      if (eCSSToken_Ident != mToken.mType ||
          !mToken.mIdent.LowerCaseEqualsLiteral("hue")) {
        UngetToken();
        return PR_FALSE;
      }
    } else {
      UngetToken();
    }
  }

  if (!ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    return PR_FALSE;
  }
  nsCSSValue c1Val, c2Val;
  float p1 = 0.0f, p2 = 0.0f;
  PRBool has1 = PR_FALSE, has2 = PR_FALSE;
  if (!ParseColorMixArg(aErrorCode, c1Val, p1, has1)) {
    return PR_FALSE;
  }
  if (!ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    return PR_FALSE;
  }
  if (!ParseColorMixArg(aErrorCode, c2Val, p2, has2)) {
    return PR_FALSE;
  }
  if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    return PR_FALSE;
  }
  if ((has1 && (p1 < 0.0f || p1 > 1.0f)) ||
      (has2 && (p2 < 0.0f || p2 > 1.0f))) {
    return PR_FALSE;
  }
  if (!has1 && !has2) {
    p1 = 0.5f;
    p2 = 0.5f;
  } else if (!has1) {
    p1 = 1.0f - p2;
  } else if (!has2) {
    p2 = 1.0f - p1;
  }
  double total = (double)p1 + (double)p2;
  if (total <= 0.0) {
    return PR_FALSE;
  }

  nscolor c1, c2;
  if (c1Val.GetUnit() != eCSSUnit_Array &&
      c2Val.GetUnit() != eCSSUnit_Array &&
      RZExtractFallbackColor(c1Val, c1) &&
      RZExtractFallbackColor(c2Val, c2)) {
    double alphaMult = (total < 1.0) ? total : 1.0;
    double w1 = (double)p1 / total;
    double w2 = (double)p2 / total;
    nscolor mixed = 0;
    if (RZComputeColorMix(c1, c2, w1, w2, alphaMult, space, hueMethod, mixed)) {
      aValue.SetColorValue(mixed);
      return PR_TRUE;
    }
    return PR_FALSE;
  }

  nsCSSValue::Array* arr = nsCSSValue::Array::Create(7);
  if (!arr) {
    return PR_FALSE;
  }
  arr->Item(0).SetIntValue(NS_CSS_FUNC_COLOR_MIX, eCSSUnit_Enumerated);
  arr->Item(1).SetIntValue(space, eCSSUnit_Enumerated);
  arr->Item(2).SetIntValue(hueMethod, eCSSUnit_Enumerated);
  arr->Item(3) = c1Val;
  arr->Item(4).SetPercentValue(p1);
  arr->Item(5) = c2Val;
  arr->Item(6).SetPercentValue(p2);
  aValue.SetArrayValue(arr, eCSSUnit_Array);
  return PR_TRUE;
}

// aType will be set if we have already parsed other color components
// in this color spec
PRBool CSSParserImpl::ParseColorComponent(nsresult& aErrorCode,
                                          PRUint8& aComponent,
                                          PRInt32& aType,
                                          char aStop)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorComponentEOF);
    return PR_FALSE;
  }
  float value;
  nsCSSToken* tk = &mToken;
  switch (tk->mType) {
  case eCSSToken_Number:
    switch (aType) {
      case COLOR_TYPE_UNKNOWN:
        aType = COLOR_TYPE_INTEGERS;
        break;
      case COLOR_TYPE_INTEGERS:
        break;
      case COLOR_TYPE_PERCENTAGES:
        REPORT_UNEXPECTED_TOKEN(PEExpectedPercent);
        UngetToken();
        return PR_FALSE;
      default:
        NS_NOTREACHED("Someone forgot to add the new color component type in here");
    }

    // CSS Color 4 allows non-integer numbers in every rgb() syntax.
    value = tk->mNumber;
    break;
  case eCSSToken_Percentage:
    switch (aType) {
      case COLOR_TYPE_UNKNOWN:
        aType = COLOR_TYPE_PERCENTAGES;
        break;
      case COLOR_TYPE_INTEGERS:
        REPORT_UNEXPECTED_TOKEN(PEExpectedInt);
        UngetToken();
        return PR_FALSE;
      case COLOR_TYPE_PERCENTAGES:
        break;
      default:
        NS_NOTREACHED("Someone forgot to add the new color component type in here");
    }
    value = tk->mNumber * 255.0f;
    break;
  case eCSSToken_Ident:
    if (aType == COLOR_TYPE_UNKNOWN &&
        tk->mIdent.LowerCaseEqualsLiteral("none")) {
      aType = COLOR_TYPE_NONE;
      value = 0.0f;
      break;
    }
    REPORT_UNEXPECTED_TOKEN(PEColorBadRGBContents);
    UngetToken();
    return PR_FALSE;
  default:
    REPORT_UNEXPECTED_TOKEN(PEColorBadRGBContents);
    UngetToken();
    return PR_FALSE;
  }
  if (aStop == 0 || ExpectSymbol(aErrorCode, aStop, PR_TRUE)) {
    if (value < 0.0f) value = 0.0f;
    if (value > 255.0f) value = 255.0f;
    aComponent = (PRUint8) NSToIntRound(value);
    return PR_TRUE;
  }
  const PRUnichar stopString[] = { PRUnichar(aStop), PRUnichar(0) };
  const PRUnichar *params[] = {
    nsnull,
    stopString
  };
  REPORT_UNEXPECTED_TOKEN_P(PEColorComponentBadTerm, params);
  return PR_FALSE;
}


static PRBool RZTokenToHue01(const nsCSSToken& aToken, float& aHue01)
{
  if (aToken.mType == eCSSToken_Number) {
    aHue01 = aToken.mNumber / 360.0f;
  } else if (aToken.mType == eCSSToken_Percentage) {
    aHue01 = aToken.mNumber;
  } else if (aToken.mType == eCSSToken_Dimension) {
    if (aToken.mIdent.LowerCaseEqualsLiteral("deg")) {
      aHue01 = aToken.mNumber / 360.0f;
    } else if (aToken.mIdent.LowerCaseEqualsLiteral("grad")) {
      aHue01 = aToken.mNumber / 400.0f;
    } else if (aToken.mIdent.LowerCaseEqualsLiteral("rad")) {
      aHue01 = aToken.mNumber / (float)(2.0 * 3.14159265358979323846);
    } else if (aToken.mIdent.LowerCaseEqualsLiteral("turn")) {
      aHue01 = aToken.mNumber;
    } else {
      return PR_FALSE;
    }
  } else if (aToken.mType == eCSSToken_Ident &&
             aToken.mIdent.LowerCaseEqualsLiteral("none")) {
    aHue01 = 0.0f;
  } else {
    return PR_FALSE;
  }
  aHue01 = aHue01 - (float)floor(aHue01);
  return PR_TRUE;
}

static nscolor RZHWBToRGB(float aHue01, float aWhite, float aBlack)
{
  if (aWhite < 0.0f) aWhite = 0.0f;
  if (aBlack < 0.0f) aBlack = 0.0f;
  if (aWhite + aBlack >= 1.0f) {
    float sum = aWhite + aBlack;
    float g = sum > 0.0f ? (aWhite / sum) : 0.0f;
    PRUint8 gv = (PRUint8)NSToIntRound(g * 255.0f);
    return NS_RGB(gv, gv, gv);
  }
  nscolor pure = NS_HSL2RGB(aHue01, 1.0f, 0.5f);
  float scale = 1.0f - aWhite - aBlack;
  float rf = ((float)NS_GET_R(pure) / 255.0f) * scale + aWhite;
  float gf = ((float)NS_GET_G(pure) / 255.0f) * scale + aWhite;
  float bf = ((float)NS_GET_B(pure) / 255.0f) * scale + aWhite;
  PRInt32 r = NSToIntRound(rf * 255.0f);
  PRInt32 g = NSToIntRound(gf * 255.0f);
  PRInt32 b = NSToIntRound(bf * 255.0f);
  if (r < 0) r = 0; if (r > 255) r = 255;
  if (g < 0) g = 0; if (g > 255) g = 255;
  if (b < 0) b = 0; if (b > 255) b = 255;
  return NS_RGB((PRUint8)r, (PRUint8)g, (PRUint8)b);
}

static void RZRGBToHSL(nscolor aColor, float& aH, float& aS, float& aL)
{
  float r = (float)NS_GET_R(aColor) / 255.0f;
  float g = (float)NS_GET_G(aColor) / 255.0f;
  float b = (float)NS_GET_B(aColor) / 255.0f;
  float maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
  float minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
  float d = maxc - minc;
  aL = (maxc + minc) * 0.5f;
  if (d <= 0.0f) {
    aH = 0.0f;
    aS = 0.0f;
  } else {
    aS = aL > 0.5f ? d / (2.0f - maxc - minc) : d / (maxc + minc);
    if (maxc == r) {
      aH = (g - b) / d + (g < b ? 6.0f : 0.0f);
    } else if (maxc == g) {
      aH = (b - r) / d + 2.0f;
    } else {
      aH = (r - g) / d + 4.0f;
    }
    aH *= 60.0f;
  }
  aS *= 100.0f;
  aL *= 100.0f;
}

static void RZRGBToHWB(nscolor aColor, float& aH, float& aW, float& aB)
{
  float r = (float)NS_GET_R(aColor) / 255.0f;
  float g = (float)NS_GET_G(aColor) / 255.0f;
  float b = (float)NS_GET_B(aColor) / 255.0f;
  float maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
  float minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
  float s, l;
  RZRGBToHSL(aColor, aH, s, l);
  aW = minc * 100.0f;
  aB = (1.0f - maxc) * 100.0f;
}

PRBool CSSParserImpl::ParseRelativeColorTerm(nsresult& aErrorCode, PRInt32 aSpace,
                                             float aC0, float aC1, float aC2,
                                             float aCA, float aPctScale,
                                             PRBool aIsAngle, float& aOut)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType) {
    if (mToken.mIdent.LowerCaseEqualsLiteral("none")) {
      aOut = 0.0f;
      return PR_TRUE;
    }
    if (mToken.mIdent.LowerCaseEqualsLiteral("alpha")) {
      aOut = aCA;
      return PR_TRUE;
    }
    if (0 == aSpace) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("r")) { aOut = aC0; return PR_TRUE; }
      if (mToken.mIdent.LowerCaseEqualsLiteral("g")) { aOut = aC1; return PR_TRUE; }
      if (mToken.mIdent.LowerCaseEqualsLiteral("b")) { aOut = aC2; return PR_TRUE; }
    } else if (1 == aSpace) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("h")) { aOut = aC0; return PR_TRUE; }
      if (mToken.mIdent.LowerCaseEqualsLiteral("s")) { aOut = aC1; return PR_TRUE; }
      if (mToken.mIdent.LowerCaseEqualsLiteral("l")) { aOut = aC2; return PR_TRUE; }
    } else if (2 == aSpace) {
      if (mToken.mIdent.LowerCaseEqualsLiteral("h")) { aOut = aC0; return PR_TRUE; }
      if (mToken.mIdent.LowerCaseEqualsLiteral("w")) { aOut = aC1; return PR_TRUE; }
      if (mToken.mIdent.LowerCaseEqualsLiteral("b")) { aOut = aC2; return PR_TRUE; }
    }
  } else if (eCSSToken_Number == mToken.mType) {
    aOut = mToken.mNumber;
    return PR_TRUE;
  } else if (eCSSToken_Percentage == mToken.mType) {
    aOut = mToken.mNumber * aPctScale;
    return PR_TRUE;
  } else if (aIsAngle && eCSSToken_Dimension == mToken.mType) {
    float h01 = 0.0f;
    if (RZTokenToHue01(mToken, h01)) {
      aOut = h01 * 360.0f;
      return PR_TRUE;
    }
  } else if (eCSSToken_Function == mToken.mType &&
             mToken.mIdent.LowerCaseEqualsLiteral("calc")) {
    if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
      return PR_FALSE;
    }
    float lhs = 0.0f;
    if (!ParseRelativeColorTerm(aErrorCode, aSpace, aC0, aC1, aC2, aCA,
                                aPctScale, aIsAngle, lhs)) {
      return PR_FALSE;
    }
    if (!GetToken(aErrorCode, PR_TRUE)) {
      return PR_FALSE;
    }
    if (mToken.IsSymbol(')')) {
      aOut = lhs;
      return PR_TRUE;
    }
    PRUnichar op = (eCSSToken_Symbol == mToken.mType) ? mToken.mSymbol : 0;
    if (op != '+' && op != '-' && op != '*' && op != '/') {
      return PR_FALSE;
    }
    float rhs = 0.0f;
    if (!ParseRelativeColorTerm(aErrorCode, aSpace, aC0, aC1, aC2, aCA,
                                aPctScale, aIsAngle, rhs)) {
      return PR_FALSE;
    }
    if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      return PR_FALSE;
    }
    if (op == '+') aOut = lhs + rhs;
    else if (op == '-') aOut = lhs - rhs;
    else if (op == '*') aOut = lhs * rhs;
    else aOut = (rhs != 0.0f) ? (lhs / rhs) : 0.0f;
    return PR_TRUE;
  }
  UngetToken();
  return PR_FALSE;
}

PRBool CSSParserImpl::ParseRelativeColor(nsresult& aErrorCode, PRInt32 aSpace,
                                         nsCSSValue& aValue)
{
  if (mColorFuncDepth >= 16) {
    return PR_FALSE;
  }
  ++mColorFuncDepth;
  nsCSSValue originVal;
  PRBool ok = ParseColor(aErrorCode, originVal);
  --mColorFuncDepth;
  if (!ok) {
    return PR_FALSE;
  }
  nscolor origin = NS_RGB(0, 0, 0);
  if (!RZExtractFallbackColor(originVal, origin)) {
    return PR_FALSE;
  }

  float c0 = 0.0f, c1 = 0.0f, c2 = 0.0f;
  float ca = (float)NS_GET_A(origin) / 255.0f;
  if (0 == aSpace) {
    c0 = (float)NS_GET_R(origin);
    c1 = (float)NS_GET_G(origin);
    c2 = (float)NS_GET_B(origin);
  } else if (1 == aSpace) {
    RZRGBToHSL(origin, c0, c1, c2);
  } else {
    RZRGBToHWB(origin, c0, c1, c2);
  }

  float out0 = 0.0f, out1 = 0.0f, out2 = 0.0f, outA = ca;
  float pct0 = (0 == aSpace) ? 255.0f : 360.0f;
  float pct12 = (0 == aSpace) ? 255.0f : 100.0f;
  if (!ParseRelativeColorTerm(aErrorCode, aSpace, c0, c1, c2, ca,
                              pct0, (aSpace != 0), out0) ||
      !ParseRelativeColorTerm(aErrorCode, aSpace, c0, c1, c2, ca,
                              pct12, PR_FALSE, out1) ||
      !ParseRelativeColorTerm(aErrorCode, aSpace, c0, c1, c2, ca,
                              pct12, PR_FALSE, out2)) {
    return PR_FALSE;
  }

  if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
    if (!ParseRelativeColorTerm(aErrorCode, aSpace, c0, c1, c2, ca,
                                1.0f, PR_FALSE, outA)) {
      return PR_FALSE;
    }
  }
  if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    return PR_FALSE;
  }

  if (outA < 0.0f) outA = 0.0f;
  if (outA > 1.0f) outA = 1.0f;
  PRUint8 alpha = (PRUint8)NSToIntRound(outA * 255.0f);
  nscolor rgb = NS_RGB(0, 0, 0);
  if (0 == aSpace) {
    PRInt32 r = NSToIntRound(out0);
    PRInt32 g = NSToIntRound(out1);
    PRInt32 b = NSToIntRound(out2);
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    rgb = NS_RGB((PRUint8)r, (PRUint8)g, (PRUint8)b);
  } else if (1 == aSpace) {
    float h = out0 / 360.0f;
    h = h - (float)floor(h);
    float s = out1 / 100.0f;
    float l = out2 / 100.0f;
    if (s < 0.0f) s = 0.0f; if (s > 1.0f) s = 1.0f;
    if (l < 0.0f) l = 0.0f; if (l > 1.0f) l = 1.0f;
    rgb = NS_HSL2RGB(h, s, l);
  } else {
    float h = out0 / 360.0f;
    h = h - (float)floor(h);
    rgb = RZHWBToRGB(h, out1 / 100.0f, out2 / 100.0f);
  }
  aValue.SetColorValue(NS_RGBA(NS_GET_R(rgb), NS_GET_G(rgb),
                               NS_GET_B(rgb), alpha));
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseHWBColor(nsresult& aErrorCode, nscolor& aColor)
{
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    return PR_FALSE;
  }
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorHueEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("from")) {
    nsCSSValue relVal;
    if (!ParseRelativeColor(aErrorCode, 2, relVal)) {
      return PR_FALSE;
    }
    aColor = relVal.GetColorValue();
    return PR_TRUE;
  }
  float h = 0.0f;
  if (!RZTokenToHue01(mToken, h)) {
    REPORT_UNEXPECTED_TOKEN(PEExpectedNumber);
    UngetToken();
    return PR_FALSE;
  }

  float w = 0.0f, b = 0.0f;
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Percentage == mToken.mType) {
    w = mToken.mNumber;
  } else if (eCSSToken_Number == mToken.mType) {
    w = mToken.mNumber / 100.0f;
  } else if (eCSSToken_Ident == mToken.mType &&
             mToken.mIdent.LowerCaseEqualsLiteral("none")) {
    w = 0.0f;
  } else {
    REPORT_UNEXPECTED_TOKEN(PEExpectedPercent);
    UngetToken();
    return PR_FALSE;
  }

  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Percentage == mToken.mType) {
    b = mToken.mNumber;
  } else if (eCSSToken_Number == mToken.mType) {
    b = mToken.mNumber / 100.0f;
  } else if (eCSSToken_Ident == mToken.mType &&
             mToken.mIdent.LowerCaseEqualsLiteral("none")) {
    b = 0.0f;
  } else {
    REPORT_UNEXPECTED_TOKEN(PEExpectedPercent);
    UngetToken();
    return PR_FALSE;
  }

  PRUint8 alpha = 255;
  if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
    PRBool gotNone = PR_FALSE;
    if (GetToken(aErrorCode, PR_TRUE)) {
      if (eCSSToken_Ident == mToken.mType &&
          mToken.mIdent.LowerCaseEqualsLiteral("none")) {
        if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
          REPORT_UNEXPECTED_TOKEN(PEExpectedCloseParen);
          return PR_FALSE;
        }
        alpha = 0;
        gotNone = PR_TRUE;
      } else {
        UngetToken();
      }
    }
    if (!gotNone && !ParseColorOpacity(aErrorCode, alpha)) {
      return PR_FALSE;
    }
  } else if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    return PR_FALSE;
  }

  nscolor rgb = RZHWBToRGB(h, w, b);
  aColor = NS_RGBA(NS_GET_R(rgb), NS_GET_G(rgb), NS_GET_B(rgb), alpha);
  return PR_TRUE;
}

PRBool CSSParserImpl::ParseHSLColor(nsresult& aErrorCode, nscolor& aColor,
                                    char aStop)
{
  PRBool isHsla = !mToken.mIdent.LowerCaseEqualsLiteral("hsl");
  float h, s, l;
  if (!ExpectSymbol(aErrorCode, '(', PR_FALSE)) {
    NS_ERROR("How did this get to be a function token?");
    return PR_FALSE;
  }

  // Get the hue (or 'from' for CSS Color 5 relative color syntax)
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorHueEOF);
    return PR_FALSE;
  }
  if (eCSSToken_Ident == mToken.mType &&
      mToken.mIdent.LowerCaseEqualsLiteral("from")) {
    nsCSSValue relVal;
    if (!ParseRelativeColor(aErrorCode, 1, relVal)) {
      return PR_FALSE;
    }
    aColor = relVal.GetColorValue();
    return PR_TRUE;
  }
  if (!RZTokenToHue01(mToken, h)) {
    REPORT_UNEXPECTED_TOKEN(PEExpectedNumber);
    UngetToken();
    return PR_FALSE;
  }
  
  PRBool commaSep = ExpectSymbol(aErrorCode, ',', PR_TRUE);
  
  // Get the saturation
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorSaturationEOF);
    return PR_FALSE;
  }
  if (mToken.mType == eCSSToken_Percentage) {
    s = mToken.mNumber;
  } else if (!commaSep && mToken.mType == eCSSToken_Number) {
    s = mToken.mNumber / 100.0f;
  } else if (!commaSep && mToken.mType == eCSSToken_Ident &&
             mToken.mIdent.LowerCaseEqualsLiteral("none")) {
    s = 0.0f;
  } else {
    REPORT_UNEXPECTED_TOKEN(PEExpectedPercent);
    UngetToken();
    return PR_FALSE;
  }
  if (s < 0.0f) s = 0.0f;
  if (s > 1.0f) s = 1.0f;
  
  if (commaSep && !ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
    REPORT_UNEXPECTED_TOKEN(PEExpectedComma);
    return PR_FALSE;
  }

  // Get the lightness
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorLightnessEOF);
    return PR_FALSE;
  }
  if (mToken.mType == eCSSToken_Percentage) {
    l = mToken.mNumber;
  } else if (!commaSep && mToken.mType == eCSSToken_Number) {
    l = mToken.mNumber / 100.0f;
  } else if (!commaSep && mToken.mType == eCSSToken_Ident &&
             mToken.mIdent.LowerCaseEqualsLiteral("none")) {
    l = 0.0f;
  } else {
    REPORT_UNEXPECTED_TOKEN(PEExpectedPercent);
    UngetToken();
    return PR_FALSE;
  }
  if (l < 0.0f) l = 0.0f;
  if (l > 1.0f) l = 1.0f;
        
  if (commaSep) {
    if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      aColor = NS_HSL2RGB(h, s, l);
      return PR_TRUE;
    }
    if ((isHsla || mHandleAlphaColors) &&
        ExpectSymbol(aErrorCode, ',', PR_TRUE)) {
      PRUint8 a = 255;
      if (ParseColorOpacity(aErrorCode, a)) {
        nscolor rgb = NS_HSL2RGB(h, s, l);
        aColor = NS_RGBA(NS_GET_R(rgb), NS_GET_G(rgb), NS_GET_B(rgb), a);
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  } else {
    if (ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
      aColor = NS_HSL2RGB(h, s, l);
      return PR_TRUE;
    }
    if (ExpectSymbol(aErrorCode, '/', PR_TRUE)) {
      PRUint8 a = 255;
      if (GetToken(aErrorCode, PR_TRUE)) {
        if (eCSSToken_Ident == mToken.mType &&
            mToken.mIdent.LowerCaseEqualsLiteral("none")) {
          if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
            REPORT_UNEXPECTED_TOKEN(PEExpectedCloseParen);
            return PR_FALSE;
          }
          nscolor rgb = NS_HSL2RGB(h, s, l);
          aColor = NS_RGBA(NS_GET_R(rgb), NS_GET_G(rgb), NS_GET_B(rgb), 0);
          return PR_TRUE;
        }
        UngetToken();
      }
      if (ParseColorOpacity(aErrorCode, a)) {
        nscolor rgb = NS_HSL2RGB(h, s, l);
        aColor = NS_RGBA(NS_GET_R(rgb), NS_GET_G(rgb), NS_GET_B(rgb), a);
        return PR_TRUE;
      }
      return PR_FALSE;
    }
  }
  
  const PRUnichar stopString[] = { PRUnichar(aStop), PRUnichar(0) };
  const PRUnichar *params[] = {
    nsnull,
    stopString
  };
  REPORT_UNEXPECTED_TOKEN_P(PEColorComponentBadTerm, params);
  return PR_FALSE;
}
 
 
PRBool CSSParserImpl::ParseColorOpacity(nsresult& aErrorCode, PRUint8& aOpacity)
{
  if (!GetToken(aErrorCode, PR_TRUE)) {
    REPORT_UNEXPECTED_EOF(PEColorOpacityEOF);
    return PR_FALSE;
  }

  if (mToken.mType != eCSSToken_Number &&
      mToken.mType != eCSSToken_Percentage) {
    REPORT_UNEXPECTED_TOKEN(PEExpectedNumber);
    UngetToken();
    return PR_FALSE;
  }

  PRInt32 value = NSToIntRound(mToken.mNumber*255);

  if (!ExpectSymbol(aErrorCode, ')', PR_TRUE)) {
    REPORT_UNEXPECTED_TOKEN(PEExpectedCloseParen);
    return PR_FALSE;
  }
  
  if (value < 0) value = 0;
  if (value > 255) value = 255;
  aOpacity = (PRUint8)value;

  return PR_TRUE;
}

