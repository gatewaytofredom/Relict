/* -*- Mode: C++; tab-width: 2; indent-tabs-mode: nil; c-basic-offset: 2 -*-
 *
 * ***** BEGIN LICENSE BLOCK *****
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
 * Portions created by the Initial Developer are Copyright (C) 2001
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

/*
 * nsSVGRenderer: minimal scalar SVG rasterizer (RetroZilla card 172).
 * Pure C++98, no STL, no external libraries; rasterizes the basic SVG
 * shape vocabulary into a packed 32-bit RGBA buffer.
 */

#include "nsSVGRenderer.h"

#include "nsMemory.h"
#include "nsVoidArray.h"
#include "nsString.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SVG_MAX_DIMENSION 8192
#define SVG_MAX_PIXELS    8388608  /* 8M pixels = 32MB RGBA */
#define SVG_PI            3.14159265358979323846

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */

static PRBool svgIsSpace(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static PRBool svgIsDigit(char c)
{
  return c >= '0' && c <= '9';
}

static double svgClamp(double v, double lo, double hi)
{
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

/* Parse a double starting at s[*i]; advances *i past the number. */
static PRBool svgParseNum(const char *s, PRUint32 len, PRUint32 *i, double *out)
{
  PRUint32 start;
  PRUint32 j;
  char buf[64];
  PRUint32 n;
  PRBool seenDot = PR_FALSE;
  PRBool seenDigit = PR_FALSE;
  while (*i < len && (svgIsSpace(s[*i]) || s[*i] == ',')) (*i)++;
  start = *i;
  if (*i < len && (s[*i] == '-' || s[*i] == '+')) (*i)++;
  while (*i < len) {
    char c = s[*i];
    if (svgIsDigit(c)) {
      seenDigit = PR_TRUE;
      (*i)++;
    } else if (c == '.' && !seenDot) {
      seenDot = PR_TRUE;
      (*i)++;
    } else {
      break;
    }
  }
  if (!seenDigit) {
    *i = start;
    return PR_FALSE;
  }
  if (*i < len && (s[*i] == 'e' || s[*i] == 'E')) {
    j = *i + 1;
    if (j < len && (s[j] == '-' || s[j] == '+')) j++;
    if (j < len && svgIsDigit(s[j])) {
      *i = j;
      while (*i < len && svgIsDigit(s[*i])) (*i)++;
    }
  }
  n = *i - start;
  if (n == 0 || n >= sizeof(buf)) {
    *i = start;
    return PR_FALSE;
  }
  memcpy(buf, s + start, n);
  buf[n] = '\0';
  *out = strtod(buf, nsnull);
  return PR_TRUE;
}

static PRBool svgParseFlag(const char *s, PRUint32 len, PRUint32 *i, double *out)
{
  while (*i < len && (svgIsSpace(s[*i]) || s[*i] == ',')) (*i)++;
  if (*i < len && (s[*i] == '0' || s[*i] == '1')) {
    *out = (s[*i] == '1') ? 1.0 : 0.0;
    (*i)++;
    return PR_TRUE;
  }
  return PR_FALSE;
}

static void svgSkipWS(const char *s, PRUint32 len, PRUint32 *i)
{
  while (*i < len && svgIsSpace(s[*i])) (*i)++;
}

static PRBool svgMatch(const char *s, PRUint32 len, PRUint32 *i, const char *word)
{
  PRUint32 wl = (PRUint32)strlen(word);
  if (*i + wl <= len && strncmp(s + *i, word, wl) == 0) {
    *i += wl;
    return PR_TRUE;
  }
  return PR_FALSE;
}

/* case-insensitive compare of a counted string with a C string */
static PRBool svgIEqual(const char *s, PRUint32 n, const char *word)
{
  PRUint32 wl = (PRUint32)strlen(word);
  PRUint32 k;
  if (n != wl) return PR_FALSE;
  for (k = 0; k < n; k++) {
    char a = s[k];
    char b = word[k];
    if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
    if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
    if (a != b) return PR_FALSE;
  }
  return PR_TRUE;
}

/* ------------------------------------------------------------------ */
/* colors                                                              */
/* ------------------------------------------------------------------ */

struct SVGColor {
  PRUint8 r, g, b;
  PRPackedBool isNone;
};

static const struct { const char *name; PRUint32 rgb; } kNamedColors[] = {
  { "black",   0x000000 }, { "white",   0xffffff }, { "red",     0xff0000 },
  { "green",   0x008000 }, { "lime",    0x00ff00 }, { "blue",    0x0000ff },
  { "yellow",  0xffff00 }, { "cyan",    0x00ffff }, { "aqua",    0x00ffff },
  { "magenta", 0xff00ff }, { "fuchsia", 0xff00ff }, { "gray",    0x808080 },
  { "grey",    0x808080 }, { "silver",  0xc0c0c0 }, { "maroon",  0x800000 },
  { "olive",   0x808000 }, { "navy",    0x000080 }, { "teal",    0x008080 },
  { "purple",  0x800080 }, { "orange",  0xffa500 }, { "brown",   0xa52a2a },
  { "pink",    0xffc0cb }, { "gold",    0xffd700 }, { "violet",  0xee82ee },
  { "indigo",  0x4b0082 }, { "coral",   0xff7f50 }, { "salmon",  0xfa8072 },
  { "khaki",   0xf0e68c }, { "crimson", 0xdc143c }, { "turquoise", 0x40e0d0 },
  { "tan",     0xd2b48c }, { "beige",   0xf5f5dc }, { "ivory",   0xfffff0 },
  { "lavender",0xe6e6fa }, { "linen",   0xfaf0e6 }, { "wheat",   0xf5deb3 }
};

static PRBool svgHexVal(char c, PRUint32 *v)
{
  if (c >= '0' && c <= '9') { *v = (PRUint32)(c - '0'); return PR_TRUE; }
  if (c >= 'a' && c <= 'f') { *v = (PRUint32)(c - 'a' + 10); return PR_TRUE; }
  if (c >= 'A' && c <= 'F') { *v = (PRUint32)(c - 'A' + 10); return PR_TRUE; }
  return PR_FALSE;
}

static PRBool svgParseColor(const char *str, SVGColor *col)
{
  char buf[64];
  PRUint32 len;
  PRUint32 k;
  PRUint32 h1, h2;

  if (!str) return PR_FALSE;
  len = (PRUint32)strlen(str);
  while (len > 0 && svgIsSpace(str[len - 1])) len--;
  {
    PRUint32 s0 = 0;
    while (s0 < len && svgIsSpace(str[s0])) s0++;
    len -= s0;
    if (len >= sizeof(buf)) return PR_FALSE;
    memcpy(buf, str + s0, len);
  }
  buf[len] = '\0';

  if (svgIEqual(buf, len, "none") || svgIEqual(buf, len, "transparent")) {
    col->isNone = PR_TRUE;
    col->r = col->g = col->b = 0;
    return PR_TRUE;
  }

  if (len == 4 && buf[0] == '#') {
    if (!svgHexVal(buf[1], &h1) || !svgHexVal(buf[2], &h2)) return PR_FALSE;
    col->r = (PRUint8)(h1 * 17);
    if (!svgHexVal(buf[2], &h1) || !svgHexVal(buf[3], &h2)) return PR_FALSE;
    col->g = (PRUint8)(h1 * 17);
    if (!svgHexVal(buf[3], &h1)) return PR_FALSE;
    col->b = (PRUint8)(h1 * 17);
    col->isNone = PR_FALSE;
    return PR_TRUE;
  }

  if (len == 7 && buf[0] == '#') {
    if (!svgHexVal(buf[1], &h1) || !svgHexVal(buf[2], &h2)) return PR_FALSE;
    col->r = (PRUint8)(h1 * 16 + h2);
    if (!svgHexVal(buf[3], &h1) || !svgHexVal(buf[4], &h2)) return PR_FALSE;
    col->g = (PRUint8)(h1 * 16 + h2);
    if (!svgHexVal(buf[5], &h1) || !svgHexVal(buf[6], &h2)) return PR_FALSE;
    col->b = (PRUint8)(h1 * 16 + h2);
    col->isNone = PR_FALSE;
    return PR_TRUE;
  }

  if (len > 5 && svgIEqual(buf, 3, "rgb") && buf[3] == '(' && buf[len - 1] == ')') {
    PRUint32 i = 4;
    PRUint32 end = len - 1;
    double pr, pg, pb;
    PRBool pct = PR_FALSE;
    if (!svgParseNum(buf, end, &i, &pr)) return PR_FALSE;
    if (!svgParseNum(buf, end, &i, &pg)) return PR_FALSE;
    if (!svgParseNum(buf, end, &i, &pb)) return PR_FALSE;
    for (k = 4; k < end; k++) if (buf[k] == '%') pct = PR_TRUE;
    if (pct) {
      col->r = (PRUint8)svgClamp(pr * 2.55, 0, 255);
      col->g = (PRUint8)svgClamp(pg * 2.55, 0, 255);
      col->b = (PRUint8)svgClamp(pb * 2.55, 0, 255);
    } else {
      col->r = (PRUint8)svgClamp(pr, 0, 255);
      col->g = (PRUint8)svgClamp(pg, 0, 255);
      col->b = (PRUint8)svgClamp(pb, 0, 255);
    }
    col->isNone = PR_FALSE;
    return PR_TRUE;
  }

  for (k = 0; k < sizeof(kNamedColors) / sizeof(kNamedColors[0]); k++) {
    if (svgIEqual(buf, len, kNamedColors[k].name)) {
      PRUint32 rgb = kNamedColors[k].rgb;
      col->r = (PRUint8)((rgb >> 16) & 0xff);
      col->g = (PRUint8)((rgb >> 8) & 0xff);
      col->b = (PRUint8)(rgb & 0xff);
      col->isNone = PR_FALSE;
      return PR_TRUE;
    }
  }
  return PR_FALSE;
}

/* ------------------------------------------------------------------ */
/* 2D matrix                                                           */
/* ------------------------------------------------------------------ */

struct SVGMatrix {
  double a, b, c, d, e, f;
};

static SVGMatrix svgMatrixIdentity()
{
  SVGMatrix m;
  m.a = 1; m.b = 0; m.c = 0; m.d = 1; m.e = 0; m.f = 0;
  return m;
}

/* result = m1 * m2 (m2 applied to points first) */
static SVGMatrix svgMatrixMul(const SVGMatrix &m1, const SVGMatrix &m2)
{
  SVGMatrix r;
  r.a = m1.a * m2.a + m1.c * m2.b;
  r.b = m1.b * m2.a + m1.d * m2.b;
  r.c = m1.a * m2.c + m1.c * m2.d;
  r.d = m1.b * m2.c + m1.d * m2.d;
  r.e = m1.a * m2.e + m1.c * m2.f + m1.e;
  r.f = m1.b * m2.e + m1.d * m2.f + m1.f;
  return r;
}

static void svgMatrixApply(const SVGMatrix &m, double x, double y,
                           double *ox, double *oy)
{
  *ox = m.a * x + m.c * y + m.e;
  *oy = m.b * x + m.d * y + m.f;
}

static PRBool svgMatrixInvert(const SVGMatrix &m, SVGMatrix *out)
{
  double det = m.a * m.d - m.b * m.c;
  if (fabs(det) < 1e-12) return PR_FALSE;
  out->a =  m.d / det;
  out->b = -m.b / det;
  out->c = -m.c / det;
  out->d =  m.a / det;
  out->e = (m.c * m.f - m.d * m.e) / det;
  out->f = (m.b * m.e - m.a * m.f) / det;
  return PR_TRUE;
}

static SVGMatrix svgMatrixTranslate(double tx, double ty)
{
  SVGMatrix m = svgMatrixIdentity();
  m.e = tx; m.f = ty;
  return m;
}

static SVGMatrix svgMatrixScale(double sx, double sy)
{
  SVGMatrix m = svgMatrixIdentity();
  m.a = sx; m.d = sy;
  return m;
}

static SVGMatrix svgMatrixRotate(double deg, double cx, double cy)
{
  double rad = deg * SVG_PI / 180.0;
  double co = cos(rad);
  double si = sin(rad);
  SVGMatrix m = svgMatrixIdentity();
  m.a = co; m.b = si; m.c = -si; m.d = co;
  if (cx != 0.0 || cy != 0.0) {
    SVGMatrix t1 = svgMatrixTranslate(-cx, -cy);
    SVGMatrix t2 = svgMatrixTranslate(cx, cy);
    m = svgMatrixMul(t2, svgMatrixMul(m, t1));
  }
  return m;
}

/* parse a transform list: matrix(...) translate(...) scale(...)
 * rotate(...) skewX(...) skewY(...) concatenated left to right */
static SVGMatrix svgParseTransformList(const char *s)
{
  SVGMatrix result = svgMatrixIdentity();
  PRUint32 len;
  PRUint32 i = 0;
  double v[6];
  PRInt32 k;

  if (!s) return result;
  len = (PRUint32)strlen(s);

  while (i < len) {
    char op = 0;
    PRInt32 want;
    PRBool ok = PR_TRUE;
    svgSkipWS(s, len, &i);
    if (i >= len) break;
    if (svgMatch(s, len, &i, "matrix") && i < len && s[i] == '(') op = 'M';
    else if (svgMatch(s, len, &i, "translate") && i < len && s[i] == '(') op = 'T';
    else if (svgMatch(s, len, &i, "scale") && i < len && s[i] == '(') op = 'S';
    else if (svgMatch(s, len, &i, "rotate") && i < len && s[i] == '(') op = 'R';
    else if (svgMatch(s, len, &i, "skewX") && i < len && s[i] == '(') op = 'X';
    else if (svgMatch(s, len, &i, "skewY") && i < len && s[i] == '(') op = 'Y';
    if (op == 0) { i++; continue; }
    i++; /* skip '(' */
    /* required argument counts; extra arguments are optional */
    want = (op == 'M') ? 6 : 1;
    for (k = 0; k < want; k++) {
      if (!svgParseNum(s, len, &i, &v[k])) { ok = PR_FALSE; break; }
    }
    if (ok && op != 'M') {
      /* up to two more optional arguments (translate/scale: 1, rotate: 2) */
      PRInt32 maxExtra = (op == 'R') ? 2 : 1;
      PRInt32 gotExtra = 0;
      for (k = 1; k <= maxExtra; k++) {
        PRUint32 save = i;
        double tmp;
        if (svgParseNum(s, len, &i, &tmp)) {
          v[k] = tmp;
          gotExtra = k;
        } else {
          i = save;
          break;
        }
      }
      want = 1 + gotExtra;
    }
    while (i < len && s[i] != ')') i++;
    if (i < len) i++;
    if (!ok) continue;
    {
      SVGMatrix m = svgMatrixIdentity();
      switch (op) {
      case 'M':
        m.a = v[0]; m.b = v[1]; m.c = v[2]; m.d = v[3]; m.e = v[4]; m.f = v[5];
        break;
      case 'T':
        m = svgMatrixTranslate(v[0], (want > 1) ? v[1] : 0.0);
        break;
      case 'S':
        m = svgMatrixScale(v[0], (want > 1) ? v[1] : v[0]);
        break;
      case 'R':
        m = svgMatrixRotate(v[0], (want > 1) ? v[1] : 0.0,
                            (want > 2) ? v[2] : 0.0);
        break;
      case 'X':
        m.c = tan(v[0] * SVG_PI / 180.0);
        break;
      case 'Y':
        m.b = tan(v[0] * SVG_PI / 180.0);
        break;
      }
      result = svgMatrixMul(result, m);
    }
  }
  return result;
}

/* ------------------------------------------------------------------ */
/* flattened path (polygon soup)                                       */
/* ------------------------------------------------------------------ */

#define SVG_MAX_VERTICES 65536
#define SVG_MAX_DEPTH    256

class SVGPath {
public:
  SVGPath() : mX(nsnull), mY(nsnull), mF(nsnull), mCount(0), mCap(0) {}
  ~SVGPath() { nsMemory::Free(mX); nsMemory::Free(mY); nsMemory::Free(mF); }

  void Clear() { mCount = 0; }

  void MoveTo(double x, double y)
  {
    if (!Ensure(1)) return;
    mX[mCount] = x; mY[mCount] = y; mF[mCount] = 1;
    mCount++;
  }

  void LineTo(double x, double y)
  {
    if (!Ensure(1)) return;
    mX[mCount] = x; mY[mCount] = y; mF[mCount] = (mCount == 0) ? 1 : 0;
    mCount++;
  }

  void CloseSub()
  {
    if (mCount > 0) mF[mCount - 1] |= 2;
  }

  void Transform(const SVGMatrix &m)
  {
    PRInt32 i;
    for (i = 0; i < mCount; i++)
      svgMatrixApply(m, mX[i], mY[i], &mX[i], &mY[i]);
  }

  PRBool Bounds(double *minX, double *minY, double *maxX, double *maxY) const
  {
    PRInt32 i;
    double x0, y0, x1, y1;
    if (mCount <= 0) return PR_FALSE;
    x0 = x1 = mX[0];
    y0 = y1 = mY[0];
    for (i = 1; i < mCount; i++) {
      if (mX[i] < x0) x0 = mX[i];
      if (mX[i] > x1) x1 = mX[i];
      if (mY[i] < y0) y0 = mY[i];
      if (mY[i] > y1) y1 = mY[i];
    }
    *minX = x0;
    *minY = y0;
    *maxX = x1;
    *maxY = y1;
    return PR_TRUE;
  }

  PRInt32 Count() const { return mCount; }
  const double *X() const { return mX; }
  const double *Y() const { return mY; }
  const PRUint8 *F() const { return mF; }

private:
  PRBool Ensure(PRInt32 extra)
  {
    PRInt32 ncap;
    double *nx;
    double *ny;
    PRUint8 *nf;
    if (extra <= 0 || mCount > SVG_MAX_VERTICES - extra) return PR_FALSE;
    if (mCount + extra <= mCap) return PR_TRUE;
    ncap = mCap ? mCap * 2 : 64;
    while (ncap < mCount + extra) {
      if (ncap > SVG_MAX_VERTICES / 2) {
        ncap = SVG_MAX_VERTICES;
        break;
      }
      ncap *= 2;
    }
    if (ncap > SVG_MAX_VERTICES) ncap = SVG_MAX_VERTICES;
    nx = (double *)nsMemory::Alloc(sizeof(double) * (size_t)ncap);
    ny = (double *)nsMemory::Alloc(sizeof(double) * (size_t)ncap);
    nf = (PRUint8 *)nsMemory::Alloc(sizeof(PRUint8) * (size_t)ncap);
    if (!nx || !ny || !nf) {
      if (nx) nsMemory::Free(nx);
      if (ny) nsMemory::Free(ny);
      if (nf) nsMemory::Free(nf);
      return PR_FALSE;
    }
    if (mCount > 0) {
      memcpy(nx, mX, sizeof(double) * (size_t)mCount);
      memcpy(ny, mY, sizeof(double) * (size_t)mCount);
      memcpy(nf, mF, sizeof(PRUint8) * (size_t)mCount);
    }
    nsMemory::Free(mX); nsMemory::Free(mY); nsMemory::Free(mF);
    mX = nx; mY = ny; mF = nf; mCap = ncap;
    return PR_TRUE;
  }

  double *mX;
  double *mY;
  PRUint8 *mF;
  PRInt32 mCount;
  PRInt32 mCap;
};

/* ------------------------------------------------------------------ */
/* shape builders (local user-space coordinates)                       */
/* ------------------------------------------------------------------ */

static void svgAddEllipse(SVGPath *path, double cx, double cy,
                          double rx, double ry)
{
  PRInt32 n = 72;
  PRInt32 i;
  double k;
  if (rx <= 0 || ry <= 0) return;
  for (i = 0; i < n; i++) {
    k = 2.0 * SVG_PI * i / n;
    if (i == 0) path->MoveTo(cx + rx * cos(k), cy + ry * sin(k));
    else        path->LineTo(cx + rx * cos(k), cy + ry * sin(k));
  }
  path->CloseSub();
}

static void svgAddRoundCorner(SVGPath *path, double cx, double cy,
                              double rx, double ry, double a0)
{
  PRInt32 seg = 8;
  PRInt32 i;
  for (i = 0; i <= seg; i++) {
    double k = a0 + (SVG_PI / 2) * i / seg;
    path->LineTo(cx + rx * cos(k), cy + ry * sin(k));
  }
}

static void svgAddRect(SVGPath *path, double x, double y, double w, double h,
                       double rx, double ry)
{
  if (w <= 0 || h <= 0) return;
  if (rx > 0 || ry > 0) {
    if (rx > w / 2) rx = w / 2;
    if (ry > h / 2) ry = h / 2;
    if (rx <= 0) rx = ry;
    if (ry <= 0) ry = rx;
    path->MoveTo(x + rx, y);
    path->LineTo(x + w - rx, y);
    svgAddRoundCorner(path, x + w - rx, y + ry, rx, ry, -SVG_PI / 2);
    path->LineTo(x + w, y + h - ry);
    svgAddRoundCorner(path, x + w - rx, y + h - ry, rx, ry, 0);
    path->LineTo(x + rx, y + h);
    svgAddRoundCorner(path, x + rx, y + h - ry, rx, ry, SVG_PI / 2);
    path->LineTo(x, y + ry);
    svgAddRoundCorner(path, x + rx, y + ry, rx, ry, SVG_PI);
    path->CloseSub();
    return;
  }
  path->MoveTo(x, y);
  path->LineTo(x + w, y);
  path->LineTo(x + w, y + h);
  path->LineTo(x, y + h);
  path->CloseSub();
}

/* flatten a cubic bezier */
static void svgAddCubic(SVGPath *path, double x0, double y0,
                        double x1, double y1, double x2, double y2,
                        double x3, double y3)
{
  PRInt32 n = 24;
  PRInt32 i;
  double t, mt, a, b, c, d;
  for (i = 1; i <= n; i++) {
    t = (double)i / n;
    mt = 1 - t;
    a = mt * mt * mt;
    b = 3 * mt * mt * t;
    c = 3 * mt * t * t;
    d = t * t * t;
    path->LineTo(a * x0 + b * x1 + c * x2 + d * x3,
                 a * y0 + b * y1 + c * y2 + d * y3);
  }
}

static void svgAddQuad(SVGPath *path, double x0, double y0,
                       double x1, double y1, double x2, double y2)
{
  PRInt32 n = 16;
  PRInt32 i;
  double t, mt, a, b;
  for (i = 1; i <= n; i++) {
    t = (double)i / n;
    mt = 1 - t;
    a = mt * mt;
    b = 2 * mt * t;
    path->LineTo(a * x0 + b * x1 + t * t * x2,
                 a * y0 + b * y1 + t * t * y2);
  }
}

/* SVG arc: endpoint to center parameterization, then sample */
static void svgAddArc(SVGPath *path, double x0, double y0,
                      double rx, double ry, double phiDeg,
                      PRBool largeArc, PRBool sweep,
                      double x1, double y1)
{
  double phi = phiDeg * SVG_PI / 180.0;
  double dx = (x0 - x1) / 2.0;
  double dy = (y0 - y1) / 2.0;
  double x1p = cos(phi) * dx + sin(phi) * dy;
  double y1p = -sin(phi) * dx + cos(phi) * dy;
  double rxsq, rysq, x1psq, y1psq, num, den, coef;
  double cxp, cyp, cx, cy, theta, dtheta;
  PRInt32 n, i;
  double t;

  if (rx == 0 || ry == 0) {
    path->LineTo(x1, y1);
    return;
  }
  rx = fabs(rx);
  ry = fabs(ry);
  rxsq = rx * rx;
  rysq = ry * ry;
  x1psq = x1p * x1p;
  y1psq = y1p * y1p;
  num = rxsq * rysq - rxsq * y1psq - rysq * x1psq;
  den = rxsq * y1psq + rysq * x1psq;
  if (den == 0) return;
  coef = sqrt(fabs(num / den));
  if (largeArc == sweep) coef = -coef;
  cxp = coef * rx * y1p / ry;
  cyp = -coef * ry * x1p / rx;
  cx = cos(phi) * cxp - sin(phi) * cyp + (x0 + x1) / 2.0;
  cy = sin(phi) * cxp + cos(phi) * cyp + (y0 + y1) / 2.0;

  {
    double ux = (x1p - cxp) / rx;
    double uy = (y1p - cyp) / ry;
    double vx = (-x1p - cxp) / rx;
    double vy = (-y1p - cyp) / ry;
    double cross = ux * vy - uy * vx;
    double dot = ux * vx + uy * vy;
    double lu = sqrt(ux * ux + uy * uy);
    double lv = sqrt(vx * vx + vy * vy);
    theta = atan2(uy, ux);
    dtheta = acos(svgClamp(dot / (lu * lv), -1, 1));
    if (cross < 0) dtheta = -dtheta;
    if (!sweep && dtheta > 0) dtheta -= 2 * SVG_PI;
    if (sweep && dtheta < 0) dtheta += 2 * SVG_PI;
  }

  n = (PRInt32)(fabs(dtheta) / (2 * SVG_PI) * 72) + 8;
  if (n > 256) n = 256;
  for (i = 1; i <= n; i++) {
    t = theta + dtheta * i / n;
    path->LineTo(cx + rx * cos(t) * cos(phi) - ry * sin(t) * sin(phi),
                 cy + rx * cos(t) * sin(phi) + ry * sin(t) * cos(phi));
  }
}

/* parse SVG path data into the path (local coordinates) */
static PRBool svgParsePathData(SVGPath *path, const char *s)
{
  PRUint32 len;
  PRUint32 i = 0;
  char cmd = 0;
  double x = 0, y = 0;        /* current point */
  double sx = 0, sy = 0;      /* subpath start */
  double cpx = 0, cpy = 0;    /* last cubic control */
  double qpx = 0, qpy = 0;    /* last quad control */
  PRBool haveC = PR_FALSE, haveQ = PR_FALSE;
  double a[7];
  PRBool ok;

  if (!s) return PR_FALSE;
  len = (PRUint32)strlen(s);

  while (i < len) {
    svgSkipWS(s, len, &i);
    if (i >= len) break;
    if (svgIsDigit(s[i]) || s[i] == '-' || s[i] == '+' || s[i] == '.') {
      if (cmd == 0) return PR_FALSE;
    } else {
      cmd = s[i];
      i++;
      if (cmd == 'z' || cmd == 'Z') {
        path->CloseSub();
        x = sx; y = sy;
        haveC = haveQ = PR_FALSE;
        continue;
      }
    }
    switch (cmd) {
    case 'M': case 'm': {
      ok = svgParseNum(s, len, &i, &a[0]) && svgParseNum(s, len, &i, &a[1]);
      if (!ok) return PR_FALSE;
      if (cmd == 'm') { x += a[0]; y += a[1]; } else { x = a[0]; y = a[1]; }
      path->MoveTo(x, y);
      sx = x; sy = y;
      cmd = (cmd == 'M') ? 'L' : 'l'; /* subsequent pairs are implicit lineto */
      haveC = haveQ = PR_FALSE;
      break;
    }
    case 'L': case 'l': {
      ok = svgParseNum(s, len, &i, &a[0]) && svgParseNum(s, len, &i, &a[1]);
      if (!ok) return PR_FALSE;
      if (cmd == 'l') { x += a[0]; y += a[1]; } else { x = a[0]; y = a[1]; }
      path->LineTo(x, y);
      haveC = haveQ = PR_FALSE;
      break;
    }
    case 'H': case 'h': {
      ok = svgParseNum(s, len, &i, &a[0]);
      if (!ok) return PR_FALSE;
      x = (cmd == 'h') ? x + a[0] : a[0];
      path->LineTo(x, y);
      haveC = haveQ = PR_FALSE;
      break;
    }
    case 'V': case 'v': {
      ok = svgParseNum(s, len, &i, &a[0]);
      if (!ok) return PR_FALSE;
      y = (cmd == 'v') ? y + a[0] : a[0];
      path->LineTo(x, y);
      haveC = haveQ = PR_FALSE;
      break;
    }
    case 'C': case 'c': {
      double x1, y1, x2, y2, x3, y3;
      ok = svgParseNum(s, len, &i, &a[0]) && svgParseNum(s, len, &i, &a[1]) &&
           svgParseNum(s, len, &i, &a[2]) && svgParseNum(s, len, &i, &a[3]) &&
           svgParseNum(s, len, &i, &a[4]) && svgParseNum(s, len, &i, &a[5]);
      if (!ok) return PR_FALSE;
      x1 = a[0]; y1 = a[1]; x2 = a[2]; y2 = a[3]; x3 = a[4]; y3 = a[5];
      if (cmd == 'c') {
        x1 += x; y1 += y; x2 += x; y2 += y; x3 += x; y3 += y;
      }
      svgAddCubic(path, x, y, x1, y1, x2, y2, x3, y3);
      cpx = x2; cpy = y2;
      x = x3; y = y3;
      haveC = PR_TRUE; haveQ = PR_FALSE;
      break;
    }
    case 'S': case 's': {
      double x1, y1, x2, y2, x3, y3;
      ok = svgParseNum(s, len, &i, &a[2]) && svgParseNum(s, len, &i, &a[3]) &&
           svgParseNum(s, len, &i, &a[4]) && svgParseNum(s, len, &i, &a[5]);
      if (!ok) return PR_FALSE;
      x2 = a[2]; y2 = a[3]; x3 = a[4]; y3 = a[5];
      if (cmd == 's') { x2 += x; y2 += y; x3 += x; y3 += y; }
      if (haveC) { x1 = 2 * x - cpx; y1 = 2 * y - cpy; }
      else { x1 = x; y1 = y; }
      svgAddCubic(path, x, y, x1, y1, x2, y2, x3, y3);
      cpx = x2; cpy = y2;
      x = x3; y = y3;
      haveC = PR_TRUE; haveQ = PR_FALSE;
      break;
    }
    case 'Q': case 'q': {
      double x1, y1, x2, y2;
      ok = svgParseNum(s, len, &i, &a[0]) && svgParseNum(s, len, &i, &a[1]) &&
           svgParseNum(s, len, &i, &a[2]) && svgParseNum(s, len, &i, &a[3]);
      if (!ok) return PR_FALSE;
      x1 = a[0]; y1 = a[1]; x2 = a[2]; y2 = a[3];
      if (cmd == 'q') { x1 += x; y1 += y; x2 += x; y2 += y; }
      svgAddQuad(path, x, y, x1, y1, x2, y2);
      qpx = x1; qpy = y1;
      x = x2; y = y2;
      haveQ = PR_TRUE; haveC = PR_FALSE;
      break;
    }
    case 'T': case 't': {
      double x1, y1, x2, y2;
      ok = svgParseNum(s, len, &i, &a[0]) && svgParseNum(s, len, &i, &a[1]);
      if (!ok) return PR_FALSE;
      x2 = a[0]; y2 = a[1];
      if (cmd == 't') { x2 += x; y2 += y; }
      if (haveQ) { x1 = 2 * x - qpx; y1 = 2 * y - qpy; }
      else { x1 = x; y1 = y; }
      svgAddQuad(path, x, y, x1, y1, x2, y2);
      qpx = x1; qpy = y1;
      x = x2; y = y2;
      haveQ = PR_TRUE; haveC = PR_FALSE;
      break;
    }
    case 'A': case 'a': {
      double la, sw, x2, y2;
      ok = svgParseNum(s, len, &i, &a[0]) && svgParseNum(s, len, &i, &a[1]) &&
           svgParseNum(s, len, &i, &a[2]) &&
           svgParseFlag(s, len, &i, &la) && svgParseFlag(s, len, &i, &sw) &&
           svgParseNum(s, len, &i, &a[5]) && svgParseNum(s, len, &i, &a[6]);
      if (!ok) return PR_FALSE;
      x2 = a[5]; y2 = a[6];
      if (cmd == 'a') { x2 += x; y2 += y; }
      svgAddArc(path, x, y, a[0], a[1], a[2], la != 0, sw != 0, x2, y2);
      x = x2; y = y2;
      haveC = haveQ = PR_FALSE;
      break;
    }
    default:
      return PR_FALSE;
    }
  }
  return PR_TRUE;
}

/* ------------------------------------------------------------------ */
/* minimal XML parser                                                  */
/* ------------------------------------------------------------------ */

struct SVGAttr {
  nsCString name;
  nsCString value;
};

class SVGNode {
public:
  SVGNode() {}
  ~SVGNode()
  {
    PRInt32 i;
    for (i = 0; i < mAttrs.Count(); i++) delete (SVGAttr *)mAttrs.ElementAt(i);
    for (i = 0; i < mChildren.Count(); i++) delete (SVGNode *)mChildren.ElementAt(i);
  }

  const char *Attr(const char *name) const
  {
    PRInt32 i;
    for (i = 0; i < mAttrs.Count(); i++) {
      SVGAttr *a = (SVGAttr *)mAttrs.ElementAt(i);
      if (svgIEqual(a->name.get(), a->name.Length(), name))
        return a->value.get();
    }
    return nsnull;
  }

  /* local name (prefix stripped), lowercased into buf */
  void LocalName(char *buf, PRUint32 buflen) const
  {
    const char *t = mTag.get();
    const char *colon = strchr(t, ':');
    PRUint32 n;
    PRUint32 k;
    if (colon) t = colon + 1;
    n = (PRUint32)strlen(t);
    if (n >= buflen) n = buflen - 1;
    for (k = 0; k < n; k++) {
      char c = t[k];
      if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
      buf[k] = c;
    }
    buf[n] = '\0';
  }

  nsCString mTag;
  nsCString mText;   /* concatenated character data (used by <style>) */
  nsVoidArray mAttrs;
  nsVoidArray mChildren;
};

static void svgDecodeEntities(const char *s, PRUint32 len, nsCString &out)
{
  PRUint32 i = 0;
  while (i < len) {
    if (s[i] == '&') {
      if (i + 5 <= len && strncmp(s + i, "&amp;", 5) == 0) { out.Append('&'); i += 5; continue; }
      if (i + 4 <= len && strncmp(s + i, "&lt;", 4) == 0) { out.Append('<'); i += 4; continue; }
      if (i + 4 <= len && strncmp(s + i, "&gt;", 4) == 0) { out.Append('>'); i += 4; continue; }
      if (i + 6 <= len && strncmp(s + i, "&quot;", 6) == 0) { out.Append('"'); i += 6; continue; }
      if (i + 6 <= len && strncmp(s + i, "&apos;", 6) == 0) { out.Append('\''); i += 6; continue; }
      if (i + 2 < len && s[i + 1] == '#') {
        PRUint32 j = i + 2;
        PRBool hex = PR_FALSE;
        unsigned long code = 0;
        if (j < len && (s[j] == 'x' || s[j] == 'X')) { hex = PR_TRUE; j++; }
        while (j < len && s[j] != ';') {
          char c = s[j];
          unsigned long d;
          if (c >= '0' && c <= '9') d = (unsigned long)(c - '0');
          else if (hex && c >= 'a' && c <= 'f') d = (unsigned long)(c - 'a' + 10);
          else if (hex && c >= 'A' && c <= 'F') d = (unsigned long)(c - 'A' + 10);
          else break;
          code = code * (hex ? 16ul : 10ul) + d;
          j++;
        }
        if (j < len && s[j] == ';') {
          if (code < 128) out.Append((char)code);
          else if (code < 0x800) {
            out.Append((char)(0xC0 | (code >> 6)));
            out.Append((char)(0x80 | (code & 0x3F)));
          } else {
            out.Append((char)(0xE0 | (code >> 12)));
            out.Append((char)(0x80 | ((code >> 6) & 0x3F)));
            out.Append((char)(0x80 | (code & 0x3F)));
          }
          i = j + 1;
          continue;
        }
      }
      out.Append('&');
      i++;
      continue;
    }
    out.Append(s[i]);
    i++;
  }
}

class SVGXMLParser {
public:
  SVGXMLParser(const char *d, PRUint32 l) : mD(d), mLen(l), mPos(0) {}

  SVGNode *ParseDocument()
  {
    SkipMisc();
    if (mPos >= mLen || mD[mPos] != '<') return nsnull;
    return ParseElement(0);
  }

private:
  const char *mD;
  PRUint32 mLen;
  PRUint32 mPos;

  void SkipWS()
  {
    while (mPos < mLen && svgIsSpace(mD[mPos])) mPos++;
  }

  /* skip whitespace, PIs, comments, doctype declarations */
  void SkipMisc()
  {
    for (;;) {
      SkipWS();
      if (mPos + 1 < mLen && mD[mPos] == '<' && mD[mPos + 1] == '?') {
        mPos += 2;
        while (mPos + 1 < mLen && !(mD[mPos] == '?' && mD[mPos + 1] == '>')) mPos++;
        if (mPos + 1 < mLen) mPos += 2;
        continue;
      }
      if (mPos + 3 < mLen && strncmp(mD + mPos, "<!--", 4) == 0) {
        mPos += 4;
        while (mPos + 2 < mLen &&
               !(mD[mPos] == '-' && mD[mPos + 1] == '-' && mD[mPos + 2] == '>')) mPos++;
        if (mPos + 2 < mLen) mPos += 3;
        continue;
      }
      if (mPos + 1 < mLen && mD[mPos] == '<' && mD[mPos + 1] == '!') {
        /* DOCTYPE (possibly with an internal subset) or CDATA start */
        PRBool inSubset = PR_FALSE;
        mPos += 2;
        while (mPos < mLen) {
          if (mD[mPos] == '[') inSubset = PR_TRUE;
          else if (mD[mPos] == ']') inSubset = PR_FALSE;
          else if (mD[mPos] == '>' && !inSubset) { mPos++; break; }
          mPos++;
        }
        continue;
      }
      break;
    }
  }

  PRBool ReadName(nsCString &name)
  {
    PRUint32 start = mPos;
    name.Truncate();
    while (mPos < mLen) {
      char c = mD[mPos];
      if (svgIsSpace(c) || c == '>' || c == '/' || c == '=' || c == '<' || c == '?')
        break;
      name.Append(c);
      mPos++;
    }
    return mPos > start;
  }

  SVGNode *ParseElement(PRInt32 depth)
  {
    /* mPos at '<' of an open tag */
    SVGNode *node;
    nsCString name;
    PRBool selfClose = PR_FALSE;

    if (depth >= SVG_MAX_DEPTH) return nsnull;
    if (mPos >= mLen || mD[mPos] != '<') return nsnull;
    mPos++;
    if (!ReadName(name)) return nsnull;
    node = new SVGNode();
    node->mTag = name;

    /* attributes */
    for (;;) {
      SkipWS();
      if (mPos >= mLen) break;
      if (mD[mPos] == '>') { mPos++; break; }
      if (mD[mPos] == '/' && mPos + 1 < mLen && mD[mPos + 1] == '>') {
        mPos += 2;
        selfClose = PR_TRUE;
        break;
      }
      {
        SVGAttr *a = new SVGAttr();
        if (!ReadName(a->name)) { delete a; mPos++; continue; }
        SkipWS();
        if (mPos < mLen && mD[mPos] == '=') {
          char q;
          mPos++;
          SkipWS();
          if (mPos < mLen && (mD[mPos] == '"' || mD[mPos] == '\'')) {
            PRUint32 vstart;
            q = mD[mPos];
            mPos++;
            vstart = mPos;
            while (mPos < mLen && mD[mPos] != q) mPos++;
            svgDecodeEntities(mD + vstart, mPos - vstart, a->value);
            if (mPos < mLen) mPos++;
          }
        }
        node->mAttrs.AppendElement(a);
      }
    }

    if (selfClose) return node;

    /* children */
    for (;;) {
      if (mPos < mLen && mD[mPos] != '<') {
        PRUint32 tstart = mPos;
        while (mPos < mLen && mD[mPos] != '<') mPos++;
        svgDecodeEntities(mD + tstart, mPos - tstart, node->mText);
      }
      if (mPos >= mLen) break;
      if (mPos + 8 < mLen && strncmp(mD + mPos, "<![CDATA[", 9) == 0) {
        mPos += 9;
        while (mPos + 2 < mLen &&
               !(mD[mPos] == ']' && mD[mPos + 1] == ']' && mD[mPos + 2] == '>')) mPos++;
        if (mPos + 2 < mLen) mPos += 3;
        continue;
      }
      if (mPos + 1 < mLen && mD[mPos + 1] == '/') {
        mPos += 2;
        while (mPos < mLen && mD[mPos] != '>') mPos++;
        if (mPos < mLen) mPos++;
        break;
      }
      if (mPos + 1 < mLen && (mD[mPos + 1] == '?' || mD[mPos + 1] == '!')) {
        SkipMisc();
        continue;
      }
      {
        SVGNode *child = ParseElement(depth + 1);
        if (child) node->mChildren.AppendElement(child);
        else { mPos++; }
      }
    }
    return node;
  }
};

/* ------------------------------------------------------------------ */
/* rasterizer                                                          */
/* ------------------------------------------------------------------ */

struct SVGXEdge {
  double x;
  PRInt32 dir;
};

static int svgCmpEdge(const void *pa, const void *pb)
{
  const SVGXEdge *a = (const SVGXEdge *)pa;
  const SVGXEdge *b = (const SVGXEdge *)pb;
  if (a->x < b->x) return -1;
  if (a->x > b->x) return 1;
  return 0;
}

/* ------------------------------------------------------------------ */
/* gradients                                                           */
/* ------------------------------------------------------------------ */

enum SVGGradType {
  SVG_GRAD_LINEAR = 0,
  SVG_GRAD_RADIAL = 1
};

enum SVGGradSpread {
  SVG_SPREAD_PAD = 0,
  SVG_SPREAD_REFLECT = 1,
  SVG_SPREAD_REPEAT = 2
};

struct SVGGradStop {
  double offset;
  PRUint8 r, g, b;
  double opacity;
};

struct SVGGradient {
  nsCString id;
  SVGGradType type;
  PRBool userSpaceOnUse;
  SVGGradSpread spread;
  SVGMatrix gradTransform;
  double x1, y1, x2, y2;
  double cx, cy, r, fx, fy;
  nsVoidArray stops; /* SVGGradStop* */

  SVGGradient()
    : type(SVG_GRAD_LINEAR), userSpaceOnUse(PR_FALSE), spread(SVG_SPREAD_PAD),
      x1(0.0), y1(0.0), x2(1.0), y2(0.0),
      cx(0.5), cy(0.5), r(0.5), fx(0.5), fy(0.5)
  {
    gradTransform = svgMatrixIdentity();
  }

  ~SVGGradient()
  {
    PRInt32 i;
    for (i = 0; i < stops.Count(); i++)
      delete (SVGGradStop *)stops.ElementAt(i);
  }
};

struct SVGPaint {
  PRUint8 r, g, b;
  double alpha;
  const SVGGradient *grad;
  SVGMatrix deviceToGrad;
  PRBool validGrad;
  PRBool valid;
};

static void svgEvalGradient(const SVGGradient *grad, const SVGMatrix &inv,
                            double px, double py,
                            PRUint8 *outR, PRUint8 *outG, PRUint8 *outB,
                            double *outA)
{
  double gx, gy;
  double t = 0.0;
  PRInt32 nStops = grad->stops.Count();
  PRInt32 k;

  if (nStops <= 0) {
    *outR = 0; *outG = 0; *outB = 0; *outA = 0.0;
    return;
  }

  svgMatrixApply(inv, px, py, &gx, &gy);

  if (grad->type == SVG_GRAD_LINEAR) {
    double dx = grad->x2 - grad->x1;
    double dy = grad->y2 - grad->y1;
    double len2 = dx * dx + dy * dy;
    if (len2 < 1e-12) {
      const SVGGradStop *last = (const SVGGradStop *)grad->stops.ElementAt(nStops - 1);
      *outR = last->r; *outG = last->g; *outB = last->b; *outA = last->opacity;
      return;
    }
    t = ((gx - grad->x1) * dx + (gy - grad->y1) * dy) / len2;
  } else {
    double rad = grad->r;
    if (rad <= 1e-12) {
      const SVGGradStop *last = (const SVGGradStop *)grad->stops.ElementAt(nStops - 1);
      *outR = last->r; *outG = last->g; *outB = last->b; *outA = last->opacity;
      return;
    }
    {
      double cdx = grad->cx - grad->fx;
      double cdy = grad->cy - grad->fy;
      if (fabs(cdx) < 1e-12 && fabs(cdy) < 1e-12) {
        double dx = gx - grad->cx;
        double dy = gy - grad->cy;
        t = sqrt(dx * dx + dy * dy) / rad;
      } else {
        double ox = gx - grad->fx;
        double oy = gy - grad->fy;
        double qa = cdx * cdx + cdy * cdy - rad * rad;
        double qb = ox * cdx + oy * cdy;
        double qc = ox * ox + oy * oy;
        if (fabs(qa) < 1e-12) {
          t = (fabs(qb) > 1e-12) ? (qc / (2.0 * qb)) : 0.0;
        } else {
          double disc = qb * qb - qa * qc;
          if (disc < 0.0) {
            t = 1.0;
          } else {
            double sq = sqrt(disc);
            if (qa < 0.0) {
              t = (qb - sq) / qa;
            } else {
              double t1 = (qb + sq) / qa;
              double t2 = (qb - sq) / qa;
              t = (t1 >= t2) ? t1 : t2;
            }
          }
        }
        if (t < 0.0) t = 0.0;
      }
    }
  }

  if (grad->spread == SVG_SPREAD_REPEAT) {
    t = t - floor(t);
  } else if (grad->spread == SVG_SPREAD_REFLECT) {
    t = fmod(fabs(t), 2.0);
    if (t > 1.0) t = 2.0 - t;
  } else {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
  }

  {
    const SVGGradStop *s0 = (const SVGGradStop *)grad->stops.ElementAt(0);
    const SVGGradStop *sLast = (const SVGGradStop *)grad->stops.ElementAt(nStops - 1);
    if (t <= s0->offset) {
      *outR = s0->r; *outG = s0->g; *outB = s0->b; *outA = s0->opacity;
      return;
    }
    if (t >= sLast->offset) {
      *outR = sLast->r; *outG = sLast->g; *outB = sLast->b; *outA = sLast->opacity;
      return;
    }
    for (k = 0; k < nStops - 1; k++) {
      const SVGGradStop *a = (const SVGGradStop *)grad->stops.ElementAt(k);
      const SVGGradStop *b = (const SVGGradStop *)grad->stops.ElementAt(k + 1);
      if (t <= b->offset) {
        double span = b->offset - a->offset;
        double u;
        if (span <= 1e-12) {
          *outR = b->r; *outG = b->g; *outB = b->b; *outA = b->opacity;
          return;
        }
        u = (t - a->offset) / span;
        *outR = (PRUint8)(a->r + (b->r - a->r) * u + 0.5);
        *outG = (PRUint8)(a->g + (b->g - a->g) * u + 0.5);
        *outB = (PRUint8)(a->b + (b->b - a->b) * u + 0.5);
        *outA = a->opacity + (b->opacity - a->opacity) * u;
        return;
      }
    }
    *outR = sLast->r; *outG = sLast->g; *outB = sLast->b; *outA = sLast->opacity;
  }
}

class SVGRaster {
public:
  SVGRaster(PRInt32 w, PRInt32 h) : mW(w), mH(h), mBuf(nsnull)
  {
    if (w > 0 && h > 0) {
      mBuf = (PRUint8 *)nsMemory::Alloc((size_t)w * (size_t)h * 4);
      if (mBuf) memset(mBuf, 0, (size_t)w * (size_t)h * 4);
    }
  }
  ~SVGRaster()
  {
    if (mBuf) nsMemory::Free(mBuf);
  }

  PRUint8 *Buf() { return mBuf; }
  PRUint8 *Detach() { PRUint8 *b = mBuf; mBuf = nsnull; return b; }

  /* fill a polygon soup (already in device space); open subpaths are
   * implicitly closed for filling, per the SVG spec */
  void Fill(const SVGPath &path, const SVGPaint &paint,
            double opacity, PRBool evenOdd)
  {
    PRInt32 n = path.Count();
    const double *xs = path.X();
    const double *ys = path.Y();
    const PRUint8 *fl = path.F();
    PRInt32 py;
    SVGXEdge *edges;
    double *cov;
    double miny = 0, maxy = 0;
    PRInt32 i;

    if (n < 2 || opacity <= 0 || !mBuf || !paint.valid) return;

    miny = ys[0]; maxy = ys[0];
    for (i = 1; i < n; i++) {
      if (ys[i] < miny) miny = ys[i];
      if (ys[i] > maxy) maxy = ys[i];
    }
    if (maxy < 0 || miny >= mH) return;

    edges = (SVGXEdge *)nsMemory::Alloc(sizeof(SVGXEdge) * (size_t)(n + 1));
    if (!edges) return;
    cov = (double *)nsMemory::Alloc(sizeof(double) * (size_t)mW);
    if (!cov) { nsMemory::Free(edges); return; }

    PRInt32 pyStart = (PRInt32)floor(miny);
    PRInt32 pyEnd = (PRInt32)ceil(maxy);
    if (pyStart < 0) pyStart = 0;
    if (pyEnd >= mH) pyEnd = mH - 1;

    for (py = pyStart; py <= pyEnd; py++) {
      PRInt32 sy;
      PRBool rowAnyEdges = PR_FALSE;
      memset(cov, 0, sizeof(double) * (size_t)mW);
      for (sy = 0; sy < 2; sy++) {
        double y = py + (sy + 0.5) / 2.0;
        PRInt32 ne = 0;
        PRInt32 winding = 0;
        PRBool inside = PR_FALSE;
        double spanStart = 0;
        if (y < miny || y > maxy) continue;
        for (i = 0; i < n; i++) {
          PRInt32 j = i + 1;
          double x0, y0, x1, y1;
          if (j >= n || (fl[j] & 1)) {
            /* last point of a subpath: close it for filling */
            PRInt32 k;
            for (k = i; k >= 0; k--) if (fl[k] & 1) break;
            j = k;
            if (j < 0 || j == i) continue;
          }
          x0 = xs[i]; y0 = ys[i];
          x1 = xs[j]; y1 = ys[j];
          if ((y0 <= y) == (y1 <= y)) continue;
          edges[ne].x = x0 + (y - y0) / (y1 - y0) * (x1 - x0);
          edges[ne].dir = (y1 > y0) ? 1 : -1;
          ne++;
        }
        if (ne == 0) continue;
        rowAnyEdges = PR_TRUE;
        qsort(edges, (size_t)ne, sizeof(SVGXEdge), svgCmpEdge);
        winding = 0;
        inside = PR_FALSE;
        spanStart = 0;
        for (i = 0; i < ne; i++) {
          if (evenOdd) {
            inside = !inside;
            if (inside) spanStart = edges[i].x;
            else AddCoverage(cov, spanStart, edges[i].x, 0.5);
          } else {
            PRInt32 before = winding;
            winding += edges[i].dir;
            if (before == 0 && winding != 0) spanStart = edges[i].x;
            else if (before != 0 && winding == 0)
              AddCoverage(cov, spanStart, edges[i].x, 0.5);
          }
        }
      }
      if (!rowAnyEdges) continue;
      /* blend the row once with the accumulated coverage (2x2 supersampling) */
      for (i = 0; i < mW; i++) {
        if (cov[i] > 0) {
          double c = (cov[i] > 1.0) ? 1.0 : cov[i];
          if (paint.validGrad) {
            PRUint8 gr, gg, gb;
            double ga;
            svgEvalGradient(paint.grad, paint.deviceToGrad,
                            (double)i + 0.5, (double)py + 0.5,
                            &gr, &gg, &gb, &ga);
            BlendPixel(py, i, gr, gg, gb, opacity * ga * c);
          } else {
            BlendPixel(py, i, paint.r, paint.g, paint.b,
                       opacity * paint.alpha * c);
          }
        }
      }
    }
    nsMemory::Free(cov);
    nsMemory::Free(edges);
  }

  void Fill(const SVGPath &path, PRUint8 r, PRUint8 g, PRUint8 b,
            double opacity, PRBool evenOdd)
  {
    SVGPaint p;
    p.r = r; p.g = g; p.b = b; p.alpha = 1.0;
    p.grad = nsnull; p.validGrad = PR_FALSE; p.valid = PR_TRUE;
    Fill(path, p, opacity, evenOdd);
  }

  /* stroke: build a coverage mask from a quad per segment plus a round
   * disc at every vertex (union semantics), then composite the paint once */
  void Stroke(const SVGPath &path, const SVGPaint &paint,
              double width, double opacity)
  {
    PRInt32 n = path.Count();
    const double *xs = path.X();
    const double *ys = path.Y();
    const PRUint8 *fl = path.F();
    double hw = width / 2.0;
    SVGRaster mask(mW, mH);
    SVGPath prim;
    PRInt32 i;

    if (n < 1 || width <= 0 || opacity <= 0 || !mBuf || !mask.Buf() ||
        !paint.valid)
      return;

    for (i = 0; i < n; i++) {
      PRInt32 j = i + 1;
      double x0, y0, x1, y1, dx, dy, len, nx, ny;
      PRBool lastOfSub = PR_FALSE;
      if (j >= n || (fl[j] & 1)) {
        PRInt32 k;
        for (k = i; k >= 0; k--) if (fl[k] & 1) break;
        if (!(fl[i] & 2)) {
          /* open subpath end: no closing segment */
          lastOfSub = PR_TRUE;
          j = -1;
        } else {
          j = k;
          if (j == i) {
            svgAddEllipse(&prim, xs[i], ys[i], hw, hw);
            mask.Fill(prim, 255, 255, 255, 1.0, PR_FALSE);
            prim.Clear();
            continue;
          }
        }
      }
      x0 = xs[i]; y0 = ys[i];
      if (j >= 0) {
        x1 = xs[j]; y1 = ys[j];
        dx = x1 - x0; dy = y1 - y0;
        len = sqrt(dx * dx + dy * dy);
        if (len > 0) {
          nx = -dy / len * hw;
          ny = dx / len * hw;
          prim.MoveTo(x0 + nx, y0 + ny);
          prim.LineTo(x1 + nx, y1 + ny);
          prim.LineTo(x1 - nx, y1 - ny);
          prim.LineTo(x0 - nx, y0 - ny);
          prim.CloseSub();
          mask.Fill(prim, 255, 255, 255, 1.0, PR_FALSE);
          prim.Clear();
        }
      }
      svgAddEllipse(&prim, x0, y0, hw, hw);
      mask.Fill(prim, 255, 255, 255, 1.0, PR_FALSE);
      prim.Clear();
      if (lastOfSub) break;
    }

    /* composite the stroke paint through the coverage mask */
    {
      const PRUint8 *mb = mask.Buf();
      PRInt32 total = mW * mH;
      PRInt32 p;
      for (p = 0; p < total; p++) {
        PRUint8 ma = mb[p * 4 + 3];
        PRInt32 py, px;
        if (ma == 0) continue;
        py = p / mW;
        px = p % mW;
        if (paint.validGrad) {
          PRUint8 gr, gg, gb;
          double ga;
          svgEvalGradient(paint.grad, paint.deviceToGrad,
                          (double)px + 0.5, (double)py + 0.5,
                          &gr, &gg, &gb, &ga);
          BlendPixel(py, px, gr, gg, gb, opacity * ga * (ma / 255.0));
        } else {
          BlendPixel(py, px, paint.r, paint.g, paint.b,
                     opacity * paint.alpha * (ma / 255.0));
        }
      }
    }
  }

private:
  /* accumulate horizontal span coverage into a per-row coverage buffer */
  void AddCoverage(double *cov, double xa, double xb, double weight)
  {
    PRInt32 px0, px1, px;
    if (xb < xa) { double t = xa; xa = xb; xb = t; }
    if (xa < 0) xa = 0;
    if (xb > mW) xb = (double)mW;
    if (xb <= xa) return;
    px0 = (PRInt32)floor(xa);
    px1 = (PRInt32)ceil(xb);
    if (px0 < 0) px0 = 0;
    if (px1 > mW) px1 = mW;
    for (px = px0; px < px1; px++) {
      double c = ((xb < px + 1) ? xb : (px + 1)) - ((xa > px) ? xa : px);
      if (c > 0) cov[px] += weight * c;
    }
  }

  /* source-over blend of one pixel with the given source alpha */
  void BlendPixel(PRInt32 py, PRInt32 px, PRUint8 r, PRUint8 g, PRUint8 b,
                  double alpha)
  {
    double sa, da, oa;
    PRUint8 *p;
    if (alpha <= 0) return;
    sa = alpha;
    if (sa > 1) sa = 1;
    p = mBuf + ((size_t)py * (size_t)mW + (size_t)px) * 4;
    da = p[3] / 255.0;
    oa = sa + da * (1 - sa);
    if (oa <= 0) return;
    p[0] = (PRUint8)((r * sa + p[0] * da * (1 - sa)) / oa);
    p[1] = (PRUint8)((g * sa + p[1] * da * (1 - sa)) / oa);
    p[2] = (PRUint8)((b * sa + p[2] * da * (1 - sa)) / oa);
    p[3] = (PRUint8)(oa * 255);
  }

  PRInt32 mW, mH;
  PRUint8 *mBuf;
};

/* ------------------------------------------------------------------ */
/* style + document walk                                               */
/* ------------------------------------------------------------------ */

struct SVGStyle {
  SVGColor fill;
  nsCString fillUrl;
  double fillOpacity;
  SVGColor stroke;
  nsCString strokeUrl;
  double strokeWidth;
  double strokeOpacity;
  double opacity;
  PRPackedBool evenOdd;
};

static void svgDefaultStyle(SVGStyle *st)
{
  st->fill.r = 0; st->fill.g = 0; st->fill.b = 0; st->fill.isNone = PR_FALSE;
  st->fillUrl.Truncate();
  st->fillOpacity = 1.0;
  st->stroke.isNone = PR_TRUE;
  st->stroke.r = st->stroke.g = st->stroke.b = 0;
  st->strokeUrl.Truncate();
  st->strokeWidth = 1.0;
  st->strokeOpacity = 1.0;
  st->opacity = 1.0;
  st->evenOdd = PR_FALSE;
}

static double svgParseOpacity(const char *s)
{
  double v;
  if (!s) return 1.0;
  v = strtod(s, nsnull);
  return svgClamp(v, 0.0, 1.0);
}

/* parse a length; returns PR_FALSE if absent/invalid.  Percent values are
 * returned with *isPercent set (value kept as the raw number). */
static PRBool svgParseLength(const char *s, double *out, PRBool *isPercent)
{
  PRUint32 len;
  PRUint32 i = 0;
  double v;
  if (isPercent) *isPercent = PR_FALSE;
  if (!s) return PR_FALSE;
  len = (PRUint32)strlen(s);
  if (!svgParseNum(s, len, &i, &v)) return PR_FALSE;
  while (i < len && svgIsSpace(s[i])) i++;
  if (i < len && s[i] == '%') {
    if (isPercent) *isPercent = PR_TRUE;
  }
  *out = v;
  return PR_TRUE;
}

static PRBool svgParsePaint(const char *str, SVGColor *col, nsCString *urlId)
{
  PRUint32 len;
  PRUint32 i = 0;
  if (!str) return PR_FALSE;
  len = (PRUint32)strlen(str);
  while (i < len && svgIsSpace(str[i])) i++;
  if (i + 4 <= len && svgIEqual(str + i, 3, "url") && str[i + 3] == '(') {
    PRUint32 p = i + 4;
    PRUint32 closeParen;
    PRUint32 hashPos;
    while (p < len && (svgIsSpace(str[p]) || str[p] == '"' || str[p] == '\'')) p++;
    closeParen = p;
    while (closeParen < len && str[closeParen] != ')') closeParen++;
    hashPos = p;
    while (hashPos < closeParen && str[hashPos] != '#') hashPos++;
    if (hashPos < closeParen) {
      PRUint32 idStart = hashPos + 1;
      PRUint32 idEnd = idStart;
      while (idEnd < closeParen && !svgIsSpace(str[idEnd]) &&
             str[idEnd] != '"' && str[idEnd] != '\'') {
        idEnd++;
      }
      if (idEnd > idStart) {
        urlId->Assign(str + idStart, idEnd - idStart);
        col->isNone = PR_TRUE;
        col->r = col->g = col->b = 0;
        if (closeParen + 1 < len) {
          svgParseColor(str + closeParen + 1, col);
        }
        return PR_TRUE;
      }
    }
  }
  if (svgParseColor(str, col)) {
    urlId->Truncate();
    return PR_TRUE;
  }
  return PR_FALSE;
}

static void svgApplyStyleDecl(SVGStyle *st, const nsCString &name,
                              const char *vp)
{
  if (name.EqualsLiteral("fill")) {
    svgParsePaint(vp, &st->fill, &st->fillUrl);
  } else if (name.EqualsLiteral("fill-opacity")) {
    st->fillOpacity = svgParseOpacity(vp);
  } else if (name.EqualsLiteral("stroke")) {
    svgParsePaint(vp, &st->stroke, &st->strokeUrl);
  } else if (name.EqualsLiteral("stroke-width")) {
    double w;
    if (svgParseLength(vp, &w, nsnull) && w > 0) st->strokeWidth = w;
  } else if (name.EqualsLiteral("stroke-opacity")) {
    st->strokeOpacity = svgParseOpacity(vp);
  } else if (name.EqualsLiteral("opacity")) {
    st->opacity = svgParseOpacity(vp);
  } else if (name.EqualsLiteral("fill-rule")) {
    st->evenOdd = (strcmp(vp, "evenodd") == 0);
  }
}

static void svgApplyStyleAttr(SVGNode *node, SVGStyle *st)
{
  const char *s;

  /* presentation attributes */
  if ((s = node->Attr("fill"))) svgParsePaint(s, &st->fill, &st->fillUrl);
  if ((s = node->Attr("fill-opacity"))) st->fillOpacity = svgParseOpacity(s);
  if ((s = node->Attr("stroke"))) svgParsePaint(s, &st->stroke, &st->strokeUrl);
  if ((s = node->Attr("stroke-width"))) {
    double w;
    if (svgParseLength(s, &w, nsnull) && w > 0) st->strokeWidth = w;
  }
  if ((s = node->Attr("stroke-opacity"))) st->strokeOpacity = svgParseOpacity(s);
  if ((s = node->Attr("opacity"))) st->opacity = svgParseOpacity(s);
  if ((s = node->Attr("fill-rule"))) st->evenOdd = (strcmp(s, "evenodd") == 0);

  /* style="..." attribute overrides presentation attributes */
  s = node->Attr("style");
  if (!s) return;
  {
    PRUint32 len = (PRUint32)strlen(s);
    PRUint32 i = 0;
    while (i < len) {
      PRUint32 nstart, nend, vstart, vend;
      nsCString name;
      nsCString val;
      PRUint32 k;
      while (i < len && (svgIsSpace(s[i]) || s[i] == ';')) i++;
      if (i >= len) break;
      nstart = i;
      while (i < len && s[i] != ':' && s[i] != ';') i++;
      nend = i;
      if (i < len && s[i] == ':') i++;
      vstart = i;
      while (i < len && s[i] != ';') i++;
      vend = i;
      for (k = nstart; k < nend; k++) {
        char c = s[k];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (!svgIsSpace(c)) name.Append(c);
      }
      {
        PRUint32 vs = vstart, ve = vend;
        while (vs < ve && svgIsSpace(s[vs])) vs++;
        while (ve > vs && svgIsSpace(s[ve - 1])) ve--;
        svgDecodeEntities(s + vs, ve - vs, val);
      }
      svgApplyStyleDecl(st, name, val.get());
      if (i < len) i++;
    }
  }
}

/* ------------------------------------------------------------------ */
/* minimal <style> stylesheet: compound tag/#id/.class selectors        */
/* ------------------------------------------------------------------ */

struct SVGStyleDecl {
  nsCString name;
  nsCString value;
};

struct SVGStyleRule {
  nsVoidArray sels;    /* nsCString* compound selectors (comma groups) */
  PRInt32 specificity; /* max over selectors: ids*100 + classes*10 + tag */
  nsVoidArray decls;   /* SVGStyleDecl* */

  ~SVGStyleRule()
  {
    PRInt32 i;
    for (i = 0; i < sels.Count(); i++) delete (nsCString *)sels.ElementAt(i);
    for (i = 0; i < decls.Count(); i++) delete (SVGStyleDecl *)decls.ElementAt(i);
  }
};

class SVGStyleSheet {
public:
  nsVoidArray rules; /* SVGStyleRule* */

  ~SVGStyleSheet()
  {
    PRInt32 i;
    for (i = 0; i < rules.Count(); i++) delete (SVGStyleRule *)rules.ElementAt(i);
    rules.Clear();
  }
};

/* does one compound selector (tag#id.cls.cls or *) match the node? */
static PRBool svgSelectorMatches(SVGNode *node, const nsCString &sel)
{
  const char *s = sel.get();
  PRUint32 len = sel.Length();
  PRUint32 i = 0;
  char tag[32];
  PRUint32 tn = 0;
  PRBool match = PR_TRUE;

  if (!node || len == 0) return PR_FALSE;

  /* leading tag name or '*' */
  while (i < len && s[i] != '#' && s[i] != '.') {
    if (tn + 1 < sizeof(tag)) {
      char c = s[i];
      if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
      tag[tn++] = c;
    }
    i++;
  }
  tag[tn] = '\0';
  if (tn > 0 && tag[0] != '*') {
    char lname[32];
    node->LocalName(lname, sizeof(lname));
    if (strcmp(lname, tag) != 0) return PR_FALSE;
  }

  while (i < len && match) {
    char kind = s[i];
    PRUint32 start;
    nsCString token;
    i++;
    start = i;
    while (i < len && s[i] != '#' && s[i] != '.') i++;
    token.Assign(s + start, i - start);
    if (token.IsEmpty()) continue;
    if (kind == '#') {
      const char *id = node->Attr("id");
      if (!id || !token.Equals(id)) match = PR_FALSE;
    } else {
      /* class: whitespace-separated word match on the class attribute */
      const char *cls = node->Attr("class");
      PRBool found = PR_FALSE;
      if (cls) {
        PRUint32 cl = (PRUint32)strlen(cls);
        PRUint32 p = 0;
        while (p < cl) {
          PRUint32 ws;
          while (p < cl && svgIsSpace(cls[p])) p++;
          ws = p;
          while (p < cl && !svgIsSpace(cls[p])) p++;
          if (p > ws && (PRUint32)(p - ws) == token.Length() &&
              strncmp(cls + ws, token.get(), p - ws) == 0) {
            found = PR_TRUE;
            break;
          }
        }
      }
      if (!found) match = PR_FALSE;
    }
  }
  return match;
}

static PRInt32 svgSelectorSpecificity(const nsCString &sel)
{
  const char *s = sel.get();
  PRUint32 len = sel.Length();
  PRInt32 spec = 0;
  PRUint32 i;
  for (i = 0; i < len; i++) {
    if (s[i] == '#') spec += 100;
    else if (s[i] == '.') spec += 10;
  }
  /* a leading tag (or *) adds 1 unless it is just '*' */
  if (len > 0 && s[0] != '#' && s[0] != '.' && s[0] != '*') spec += 1;
  return spec;
}

/* parse CSS text into rules; tolerates comments and @-rules (skipped) */
static void svgParseStyleSheet(const char *css, SVGStyleSheet *out)
{
  nsCString text;
  PRUint32 len;
  PRUint32 i = 0;

  if (!css) return;
  /* strip block comments */
  len = (PRUint32)strlen(css);
  while (i < len) {
    if (i + 1 < len && css[i] == '/' && css[i + 1] == '*') {
      PRUint32 j = i + 2;
      while (j + 1 < len && !(css[j] == '*' && css[j + 1] == '/')) j++;
      i = (j + 1 < len) ? j + 2 : len;
      text.Append(' ');
      continue;
    }
    text.Append(css[i]);
    i++;
  }

  len = text.Length();
  i = 0;
  while (i < len) {
    PRUint32 rstart, brace, rend;
    nsCString selPart;
    SVGStyleRule *rule;
    PRBool skip = PR_FALSE;

    while (i < len && svgIsSpace(text[i])) i++;
    rstart = i;
    while (i < len && text[i] != '{') i++;
    if (i >= len) break;
    brace = i;
    selPart.Assign(text.get() + rstart, brace - rstart);
    /* trim */
    {
      const char *sp = selPart.get();
      PRUint32 sl = selPart.Length();
      PRUint32 a = 0, b = sl;
      while (a < b && svgIsSpace(sp[a])) a++;
      while (b > a && svgIsSpace(sp[b - 1])) b--;
      selPart.Assign(sp + a, b - a);
    }
    if (selPart.IsEmpty() || selPart.get()[0] == '@') skip = PR_TRUE;
    while (i < len && text[i] != '}') i++;
    rend = i;
    if (i < len) i++; /* skip '}' */
    if (skip) continue;

    rule = new SVGStyleRule();
    rule->specificity = 0;
    /* comma-separated selector group */
    {
      PRUint32 a = 0;
      PRUint32 sl = selPart.Length();
      const char *sp = selPart.get();
      while (a <= sl) {
        PRUint32 b = a;
        nsCString *one;
        while (b < sl && sp[b] != ',') b++;
        {
          PRUint32 x = a, y = b;
          while (x < y && svgIsSpace(sp[x])) x++;
          while (y > x && svgIsSpace(sp[y - 1])) y--;
          if (y > x) {
            PRInt32 spec;
            one = new nsCString();
            one->Assign(sp + x, y - x);
            spec = svgSelectorSpecificity(*one);
            if (spec > rule->specificity) rule->specificity = spec;
            rule->sels.AppendElement(one);
          }
        }
        a = b + 1;
      }
    }
    /* declarations */
    {
      PRUint32 a = brace + 1;
      PRUint32 b;
      while (a < rend) {
        b = a;
        while (b < rend && text[b] != ';') b++;
        {
          PRUint32 x = a, y = b;
          const char *dp;
          PRUint32 dl;
          while (x < y && svgIsSpace(text[x])) x++;
          while (y > x && svgIsSpace(text[y - 1])) y--;
          dp = text.get() + x;
          dl = y - x;
          if (dl > 0) {
            PRUint32 colon = 0;
            PRBool hasColon = PR_FALSE;
            PRUint32 q;
            for (q = 0; q < dl; q++) {
              if (dp[q] == ':') { colon = q; hasColon = PR_TRUE; break; }
            }
            if (hasColon) {
              SVGStyleDecl *d = new SVGStyleDecl();
              PRUint32 nx = 0, ny = colon;
              PRUint32 vx = colon + 1, vy = dl;
              while (nx < ny && svgIsSpace(dp[nx])) nx++;
              while (ny > nx && svgIsSpace(dp[ny - 1])) ny--;
              while (vx < vy && svgIsSpace(dp[vx])) vx++;
              while (vy > vx && svgIsSpace(dp[vy - 1])) vy--;
              {
                PRUint32 q2;
                for (q2 = nx; q2 < ny; q2++) {
                  char c = dp[q2];
                  if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
                  d->name.Append(c);
                }
              }
              d->value.Assign(dp + vx, vy - vx);
              rule->decls.AppendElement(d);
            }
          }
        }
        a = b + 1;
      }
    }
    if (rule->sels.Count() > 0 && rule->decls.Count() > 0)
      out->rules.AppendElement(rule);
    else
      delete rule;
  }
}

/* apply all matching rules to st, lowest specificity first (stable) */
static void svgApplyStyleSheet(SVGNode *node, const SVGStyleSheet &css,
                               SVGStyle *st)
{
  PRInt32 nr = css.rules.Count();
  PRInt32 *order;
  PRInt32 i;
  PRInt32 j;

  if (nr <= 0 || !node) return;
  order = (PRInt32 *)nsMemory::Alloc(sizeof(PRInt32) * (size_t)nr);
  if (!order) return;
  for (i = 0; i < nr; i++) order[i] = i;
  /* insertion sort by specificity, stable (source order preserved) */
  for (i = 1; i < nr; i++) {
    PRInt32 v = order[i];
    PRInt32 vspec = ((SVGStyleRule *)css.rules.ElementAt(v))->specificity;
    j = i - 1;
    while (j >= 0 &&
           ((SVGStyleRule *)css.rules.ElementAt(order[j]))->specificity > vspec) {
      order[j + 1] = order[j];
      j--;
    }
    order[j + 1] = v;
  }
  for (i = 0; i < nr; i++) {
    SVGStyleRule *rule = (SVGStyleRule *)css.rules.ElementAt(order[i]);
    PRBool matched = PR_FALSE;
    PRInt32 s;
    for (s = 0; s < rule->sels.Count(); s++) {
      if (svgSelectorMatches(node, *(nsCString *)rule->sels.ElementAt(s))) {
        matched = PR_TRUE;
        break;
      }
    }
    if (!matched) continue;
    for (j = 0; j < rule->decls.Count(); j++) {
      SVGStyleDecl *d = (SVGStyleDecl *)rule->decls.ElementAt(j);
      svgApplyStyleDecl(st, d->name, d->value.get());
    }
  }
  nsMemory::Free(order);
}

static void svgCollectStyleText(SVGNode *node, nsCString *out)
{
  char tag[32];
  PRInt32 i;
  if (!node) return;
  node->LocalName(tag, sizeof(tag));
  if (strcmp(tag, "style") == 0 && node->mText.Length() > 0) {
    out->Append(node->mText);
    out->Append('\n');
  }
  for (i = 0; i < node->mChildren.Count(); i++)
    svgCollectStyleText((SVGNode *)node->mChildren.ElementAt(i), out);
}

static SVGNode *svgFindById(SVGNode *node, const char *id)
{
  char tag[32];
  PRInt32 i;
  const char *nid;
  if (!node || !id || !*id) return nsnull;
  nid = node->Attr("id");
  if (nid && strcmp(nid, id) == 0) return node;
  node->LocalName(tag, sizeof(tag));
  (void)tag;
  for (i = 0; i < node->mChildren.Count(); i++) {
    SVGNode *r = svgFindById((SVGNode *)node->mChildren.ElementAt(i), id);
    if (r) return r;
  }
  return nsnull;
}

static void svgCollectGradNodes(SVGNode *node, nsVoidArray *gradNodes)
{
  char tag[32];
  PRInt32 i;
  if (!node) return;
  node->LocalName(tag, sizeof(tag));
  if ((strcmp(tag, "lineargradient") == 0 ||
       strcmp(tag, "radialgradient") == 0) &&
      node->Attr("id")) {
    gradNodes->AppendElement(node);
  }
  for (i = 0; i < node->mChildren.Count(); i++)
    svgCollectGradNodes((SVGNode *)node->mChildren.ElementAt(i), gradNodes);
}

static SVGNode *svgFindGradNode(const nsVoidArray &gradNodes, const char *id)
{
  PRInt32 i;
  if (!id || !*id) return nsnull;
  for (i = 0; i < gradNodes.Count(); i++) {
    SVGNode *n = (SVGNode *)gradNodes.ElementAt(i);
    const char *nid = n->Attr("id");
    if (nid && strcmp(nid, id) == 0) return n;
  }
  return nsnull;
}

static void svgParseStop(SVGNode *stopNode, SVGGradStop *out, double prevOff)
{
  const char *s;
  double off = 0.0;
  PRBool isPct = PR_FALSE;
  SVGColor col;
  double op = 1.0;

  col.r = 0; col.g = 0; col.b = 0; col.isNone = PR_FALSE;
  if ((s = stopNode->Attr("offset"))) {
    if (svgParseLength(s, &off, &isPct)) {
      if (isPct) off /= 100.0;
    }
  }
  off = svgClamp(off, prevOff, 1.0);
  if ((s = stopNode->Attr("stop-color"))) {
    svgParseColor(s, &col);
  }
  if ((s = stopNode->Attr("stop-opacity"))) {
    op = svgParseOpacity(s);
  }
  if ((s = stopNode->Attr("style"))) {
    PRUint32 len = (PRUint32)strlen(s);
    PRUint32 i = 0;
    while (i < len) {
      PRUint32 nstart, nend, vstart, vend;
      nsCString name;
      nsCString val;
      PRUint32 k;
      while (i < len && (svgIsSpace(s[i]) || s[i] == ';')) i++;
      if (i >= len) break;
      nstart = i;
      while (i < len && s[i] != ':' && s[i] != ';') i++;
      nend = i;
      if (i < len && s[i] == ':') i++;
      vstart = i;
      while (i < len && s[i] != ';') i++;
      vend = i;
      for (k = nstart; k < nend; k++) {
        char c = s[k];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (!svgIsSpace(c)) name.Append(c);
      }
      {
        PRUint32 vs = vstart, ve = vend;
        while (vs < ve && svgIsSpace(s[vs])) vs++;
        while (ve > vs && svgIsSpace(s[ve - 1])) ve--;
        svgDecodeEntities(s + vs, ve - vs, val);
      }
      if (name.EqualsLiteral("stop-color")) {
        svgParseColor(val.get(), &col);
      } else if (name.EqualsLiteral("stop-opacity")) {
        op = svgParseOpacity(val.get());
      }
      if (i < len) i++;
    }
  }
  if (col.isNone) op = 0.0;
  out->offset = off;
  out->r = col.r;
  out->g = col.g;
  out->b = col.b;
  out->opacity = op;
}

static void svgParseGradCoord(const char *s, PRBool userSpace, double vpDim,
                              double *out)
{
  double v;
  PRBool isPct = PR_FALSE;
  if (!s || !svgParseLength(s, &v, &isPct)) return;
  if (userSpace) {
    *out = isPct ? (v / 100.0 * vpDim) : v;
  } else {
    *out = isPct ? (v / 100.0) : v;
  }
}

static const char *svgGradAttrChain(SVGNode *const *chain, PRInt32 depth,
                                    const char *name)
{
  PRInt32 k;
  for (k = 0; k < depth; k++) {
    const char *v = chain[k]->Attr(name);
    if (v) return v;
  }
  return nsnull;
}

static void svgResolveGradients(SVGNode *doc, double vpW, double vpH,
                                nsVoidArray *outGrads)
{
  nsVoidArray gradNodes;
  PRInt32 i;
  svgCollectGradNodes(doc, &gradNodes);
  for (i = 0; i < gradNodes.Count(); i++) {
    SVGNode *node = (SVGNode *)gradNodes.ElementAt(i);
    SVGNode *chain[16];
    PRInt32 depth = 0;
    SVGNode *cur = node;
    SVGGradient *grad = new SVGGradient();
    char tag[32];
    const char *s;
    PRInt32 k;
    SVGNode *stopParent = nsnull;

    grad->id.Assign(node->Attr("id"));
    node->LocalName(tag, sizeof(tag));
    grad->type = (strcmp(tag, "radialgradient") == 0)
                   ? SVG_GRAD_RADIAL : SVG_GRAD_LINEAR;

    while (cur && depth < 16) {
      PRBool seen = PR_FALSE;
      const char *href;
      chain[depth++] = cur;
      href = cur->Attr("href");
      if (!href) href = cur->Attr("xlink:href");
      if (!href || href[0] != '#') break;
      cur = svgFindGradNode(gradNodes, href + 1);
      for (k = 0; k < depth; k++) {
        if (chain[k] == cur) { seen = PR_TRUE; break; }
      }
      if (seen) break;
    }

    if ((s = svgGradAttrChain(chain, depth, "gradientUnits"))) {
      grad->userSpaceOnUse = svgIEqual(s, (PRUint32)strlen(s), "userSpaceOnUse");
    }
    if ((s = svgGradAttrChain(chain, depth, "spreadMethod"))) {
      PRUint32 sl = (PRUint32)strlen(s);
      if (svgIEqual(s, sl, "reflect")) grad->spread = SVG_SPREAD_REFLECT;
      else if (svgIEqual(s, sl, "repeat")) grad->spread = SVG_SPREAD_REPEAT;
      else grad->spread = SVG_SPREAD_PAD;
    }
    if ((s = svgGradAttrChain(chain, depth, "gradientTransform"))) {
      grad->gradTransform = svgParseTransformList(s);
    }

    if (grad->type == SVG_GRAD_LINEAR) {
      grad->x1 = 0.0;
      grad->y1 = 0.0;
      grad->x2 = grad->userSpaceOnUse ? vpW : 1.0;
      grad->y2 = 0.0;
      svgParseGradCoord(svgGradAttrChain(chain, depth, "x1"),
                        grad->userSpaceOnUse, vpW, &grad->x1);
      svgParseGradCoord(svgGradAttrChain(chain, depth, "y1"),
                        grad->userSpaceOnUse, vpH, &grad->y1);
      svgParseGradCoord(svgGradAttrChain(chain, depth, "x2"),
                        grad->userSpaceOnUse, vpW, &grad->x2);
      svgParseGradCoord(svgGradAttrChain(chain, depth, "y2"),
                        grad->userSpaceOnUse, vpH, &grad->y2);
    } else {
      double vpDiag = sqrt((vpW * vpW + vpH * vpH) / 2.0);
      grad->cx = grad->userSpaceOnUse ? (0.5 * vpW) : 0.5;
      grad->cy = grad->userSpaceOnUse ? (0.5 * vpH) : 0.5;
      grad->r  = grad->userSpaceOnUse ? (0.5 * vpDiag) : 0.5;
      svgParseGradCoord(svgGradAttrChain(chain, depth, "cx"),
                        grad->userSpaceOnUse, vpW, &grad->cx);
      svgParseGradCoord(svgGradAttrChain(chain, depth, "cy"),
                        grad->userSpaceOnUse, vpH, &grad->cy);
      svgParseGradCoord(svgGradAttrChain(chain, depth, "r"),
                        grad->userSpaceOnUse, vpDiag, &grad->r);
      grad->fx = grad->cx;
      grad->fy = grad->cy;
      svgParseGradCoord(svgGradAttrChain(chain, depth, "fx"),
                        grad->userSpaceOnUse, vpW, &grad->fx);
      svgParseGradCoord(svgGradAttrChain(chain, depth, "fy"),
                        grad->userSpaceOnUse, vpH, &grad->fy);
    }

    for (k = 0; k < depth && !stopParent; k++) {
      PRInt32 c;
      for (c = 0; c < chain[k]->mChildren.Count(); c++) {
        SVGNode *ch = (SVGNode *)chain[k]->mChildren.ElementAt(c);
        char ctag[32];
        ch->LocalName(ctag, sizeof(ctag));
        if (strcmp(ctag, "stop") == 0) {
          stopParent = chain[k];
          break;
        }
      }
    }
    if (stopParent) {
      double prevOff = 0.0;
      PRInt32 c;
      for (c = 0; c < stopParent->mChildren.Count(); c++) {
        SVGNode *ch = (SVGNode *)stopParent->mChildren.ElementAt(c);
        char ctag[32];
        ch->LocalName(ctag, sizeof(ctag));
        if (strcmp(ctag, "stop") == 0) {
          SVGGradStop *st = new SVGGradStop();
          svgParseStop(ch, st, prevOff);
          prevOff = st->offset;
          grad->stops.AppendElement(st);
        }
      }
    }

    outGrads->AppendElement(grad);
  }
}

static void svgFreeGradients(nsVoidArray *grads)
{
  PRInt32 i;
  for (i = 0; i < grads->Count(); i++)
    delete (SVGGradient *)grads->ElementAt(i);
  grads->Clear();
}

static const SVGGradient *svgFindGradient(const nsVoidArray &grads,
                                          const nsCString &id)
{
  PRInt32 i;
  if (id.IsEmpty()) return nsnull;
  for (i = 0; i < grads.Count(); i++) {
    const SVGGradient *g = (const SVGGradient *)grads.ElementAt(i);
    if (g->id.Equals(id)) return g;
  }
  return nsnull;
}

static void svgResolvePaint(const SVGColor &col, const nsCString &urlId,
                            const nsVoidArray &grads, const SVGMatrix &ctm,
                            PRBool haveBounds, double minX, double minY,
                            double maxX, double maxY, SVGPaint *out)
{
  out->r = 0; out->g = 0; out->b = 0; out->alpha = 1.0;
  out->grad = nsnull; out->validGrad = PR_FALSE; out->valid = PR_FALSE;

  if (!urlId.IsEmpty()) {
    const SVGGradient *grad = svgFindGradient(grads, urlId);
    if (grad && grad->stops.Count() > 0) {
      const SVGGradStop *first = (const SVGGradStop *)grad->stops.ElementAt(0);
      SVGMatrix gradToDev;
      PRBool canEval = PR_FALSE;
      out->r = first->r;
      out->g = first->g;
      out->b = first->b;
      out->alpha = first->opacity;
      out->grad = grad;
      out->valid = PR_TRUE;

      if (grad->userSpaceOnUse) {
        gradToDev = svgMatrixMul(ctm, grad->gradTransform);
        canEval = svgMatrixInvert(gradToDev, &out->deviceToGrad);
      } else if (haveBounds) {
        double bw = maxX - minX;
        double bh = maxY - minY;
        if (bw > 1e-9 && bh > 1e-9) {
          SVGMatrix bbox = svgMatrixMul(svgMatrixTranslate(minX, minY),
                                        svgMatrixScale(bw, bh));
          gradToDev = svgMatrixMul(ctm, svgMatrixMul(bbox, grad->gradTransform));
          canEval = svgMatrixInvert(gradToDev, &out->deviceToGrad);
        }
      }
      if (canEval) {
        out->validGrad = PR_TRUE;
      }
      return;
    }
  }

  if (!col.isNone) {
    out->r = col.r;
    out->g = col.g;
    out->b = col.b;
    out->alpha = 1.0;
    out->valid = PR_TRUE;
  }
}

#define SVG_MAX_USE_DEPTH 8

static void svgRenderChildren(SVGNode *node, const SVGMatrix &ctm,
                              const SVGStyle &parent,
                              const nsVoidArray &grads, SVGRaster &rast,
                              SVGNode *doc, const SVGStyleSheet *css,
                              SVGNode **useChain, PRInt32 useDepth);

static void svgRenderNode(SVGNode *node, const SVGMatrix &ctm,
                          const SVGStyle &parent,
                          const nsVoidArray &grads, SVGRaster &rast,
                          SVGNode *doc, const SVGStyleSheet *css,
                          SVGNode **useChain, PRInt32 useDepth)
{
  char tag[32];
  SVGStyle st = parent;
  SVGMatrix m = ctm;
  const char *tr;
  SVGPath path;
  PRBool isShape = PR_FALSE;
  PRBool isContainer = PR_FALSE;

  node->LocalName(tag, sizeof(tag));

  if (strcmp(tag, "defs") == 0 || strcmp(tag, "symbol") == 0 ||
      strcmp(tag, "metadata") == 0 || strcmp(tag, "title") == 0 ||
      strcmp(tag, "desc") == 0 || strcmp(tag, "style") == 0 ||
      strcmp(tag, "mask") == 0 || strcmp(tag, "pattern") == 0)
    return;

  /* st.opacity starts as the element's own opacity (1.0 unless overridden),
   * then the inherited group opacity is folded in */
  st.opacity = 1.0;
  /* cascade order: inherited <style> rules < presentation attributes <
   * style="..." attribute */
  if (css) svgApplyStyleSheet(node, *css, &st);
  svgApplyStyleAttr(node, &st);
  st.opacity = parent.opacity * st.opacity;

  if ((tr = node->Attr("transform")))
    m = svgMatrixMul(ctm, svgParseTransformList(tr));

  if (strcmp(tag, "use") == 0) {
    /* <use href="#id"> instantiates the referenced element (or the children
     * of a <symbol>) at x/y; recursion is capped by depth and cycle chain */
    const char *href = node->Attr("href");
    const char *s;
    double ux = 0, uy = 0;
    SVGNode *target;
    PRInt32 k;
    if (!href) href = node->Attr("xlink:href");
    if (!href || href[0] != '#') return;
    if (useDepth >= SVG_MAX_USE_DEPTH) return;
    target = svgFindById(doc, href + 1);
    if (!target) return;
    for (k = 0; k < useDepth; k++) {
      if (useChain[k] == target) return; /* <use> cycle */
    }
    if ((s = node->Attr("x"))) svgParseLength(s, &ux, nsnull);
    if ((s = node->Attr("y"))) svgParseLength(s, &uy, nsnull);
    m = svgMatrixMul(m, svgMatrixTranslate(ux, uy));
    useChain[useDepth] = target;
    {
      char ttag[32];
      target->LocalName(ttag, sizeof(ttag));
      if (strcmp(ttag, "symbol") == 0)
        svgRenderChildren(target, m, st, grads, rast, doc, css,
                          useChain, useDepth + 1);
      else
        svgRenderNode(target, m, st, grads, rast, doc, css,
                      useChain, useDepth + 1);
    }
    return;
  }

  if (strcmp(tag, "g") == 0 || strcmp(tag, "svg") == 0 ||
      strcmp(tag, "a") == 0 || strcmp(tag, "switch") == 0) {
    isContainer = PR_TRUE;
  } else if (strcmp(tag, "rect") == 0) {
    double x = 0, y = 0, w = 0, h = 0, rx = 0, ry = 0;
    const char *s;
    if ((s = node->Attr("x"))) svgParseLength(s, &x, nsnull);
    if ((s = node->Attr("y"))) svgParseLength(s, &y, nsnull);
    if ((s = node->Attr("width"))) svgParseLength(s, &w, nsnull);
    if ((s = node->Attr("height"))) svgParseLength(s, &h, nsnull);
    if ((s = node->Attr("rx"))) svgParseLength(s, &rx, nsnull);
    if ((s = node->Attr("ry"))) svgParseLength(s, &ry, nsnull);
    svgAddRect(&path, x, y, w, h, rx, ry);
    isShape = PR_TRUE;
  } else if (strcmp(tag, "circle") == 0) {
    double cx = 0, cy = 0, r = 0;
    const char *s;
    if ((s = node->Attr("cx"))) svgParseLength(s, &cx, nsnull);
    if ((s = node->Attr("cy"))) svgParseLength(s, &cy, nsnull);
    if ((s = node->Attr("r"))) svgParseLength(s, &r, nsnull);
    svgAddEllipse(&path, cx, cy, r, r);
    isShape = PR_TRUE;
  } else if (strcmp(tag, "ellipse") == 0) {
    double cx = 0, cy = 0, rx = 0, ry = 0;
    const char *s;
    if ((s = node->Attr("cx"))) svgParseLength(s, &cx, nsnull);
    if ((s = node->Attr("cy"))) svgParseLength(s, &cy, nsnull);
    if ((s = node->Attr("rx"))) svgParseLength(s, &rx, nsnull);
    if ((s = node->Attr("ry"))) svgParseLength(s, &ry, nsnull);
    svgAddEllipse(&path, cx, cy, rx, ry);
    isShape = PR_TRUE;
  } else if (strcmp(tag, "line") == 0) {
    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    const char *s;
    if ((s = node->Attr("x1"))) svgParseLength(s, &x1, nsnull);
    if ((s = node->Attr("y1"))) svgParseLength(s, &y1, nsnull);
    if ((s = node->Attr("x2"))) svgParseLength(s, &x2, nsnull);
    if ((s = node->Attr("y2"))) svgParseLength(s, &y2, nsnull);
    path.MoveTo(x1, y1);
    path.LineTo(x2, y2);
    isShape = PR_TRUE;
  } else if (strcmp(tag, "polygon") == 0 || strcmp(tag, "polyline") == 0) {
    const char *s = node->Attr("points");
    PRBool close = (strcmp(tag, "polygon") == 0);
    if (s) {
      PRUint32 len = (PRUint32)strlen(s);
      PRUint32 i = 0;
      double px, py;
      PRBool first = PR_TRUE;
      while (i < len) {
        if (!svgParseNum(s, len, &i, &px)) break;
        if (!svgParseNum(s, len, &i, &py)) break;
        if (first) { path.MoveTo(px, py); first = PR_FALSE; }
        else path.LineTo(px, py);
      }
      if (close && !first) path.CloseSub();
    }
    isShape = PR_TRUE;
  } else if (strcmp(tag, "path") == 0) {
    const char *s = node->Attr("d");
    if (s) svgParsePathData(&path, s);
    isShape = PR_TRUE;
  }

  if (isShape) {
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    PRBool haveBounds = path.Bounds(&minX, &minY, &maxX, &maxY);
    path.Transform(m);
    if (!st.fill.isNone || !st.fillUrl.IsEmpty()) {
      SVGPaint paint;
      svgResolvePaint(st.fill, st.fillUrl, grads, m,
                      haveBounds, minX, minY, maxX, maxY, &paint);
      if (paint.valid)
        rast.Fill(path, paint, st.fillOpacity * st.opacity, st.evenOdd);
    }
    if ((!st.stroke.isNone || !st.strokeUrl.IsEmpty()) && st.strokeWidth > 0) {
      SVGPaint paint;
      svgResolvePaint(st.stroke, st.strokeUrl, grads, m,
                      haveBounds, minX, minY, maxX, maxY, &paint);
      if (paint.valid)
        rast.Stroke(path, paint, st.strokeWidth, st.strokeOpacity * st.opacity);
    }
    return;
  }

  if (isContainer)
    svgRenderChildren(node, m, st, grads, rast, doc, css, useChain, useDepth);
}

static void svgRenderChildren(SVGNode *node, const SVGMatrix &ctm,
                              const SVGStyle &parent,
                              const nsVoidArray &grads, SVGRaster &rast,
                              SVGNode *doc, const SVGStyleSheet *css,
                              SVGNode **useChain, PRInt32 useDepth)
{
  PRInt32 i;
  for (i = 0; i < node->mChildren.Count(); i++)
    svgRenderNode((SVGNode *)node->mChildren.ElementAt(i), ctm, parent,
                  grads, rast, doc, css, useChain, useDepth);
}

static SVGNode *svgFindRoot(SVGNode *node)
{
  char tag[32];
  PRInt32 i;
  if (!node) return nsnull;
  node->LocalName(tag, sizeof(tag));
  if (strcmp(tag, "svg") == 0) return node;
  for (i = 0; i < node->mChildren.Count(); i++) {
    SVGNode *r = svgFindRoot((SVGNode *)node->mChildren.ElementAt(i));
    if (r) return r;
  }
  return nsnull;
}

/* ------------------------------------------------------------------ */
/* entry point                                                         */
/* ------------------------------------------------------------------ */

nsresult nsSVGRenderer::Rasterize(const char *aData, PRUint32 aLength,
                                  PRUint8 **aPixels,
                                  PRInt32 *aWidth, PRInt32 *aHeight)
{
  SVGXMLParser parser(aData, aLength);
  SVGNode *doc;
  SVGNode *root;
  const char *s;
  double w = -1, h = -1;
  PRBool wPct = PR_FALSE, hPct = PR_FALSE;
  double vbx = 0, vby = 0, vbw = 0, vbh = 0;
  PRBool haveVB = PR_FALSE;
  PRInt32 pw, ph;
  SVGRaster *rast;
  SVGMatrix rootM;
  SVGStyle st;

  *aPixels = nsnull;
  *aWidth = 0;
  *aHeight = 0;

  if (!aData || aLength == 0) return NS_ERROR_FAILURE;

  doc = parser.ParseDocument();
  if (!doc) return NS_ERROR_FAILURE;

  root = svgFindRoot(doc);
  if (!root) {
    delete doc;
    return NS_ERROR_FAILURE;
  }

  if ((s = root->Attr("width"))) svgParseLength(s, &w, &wPct);
  if ((s = root->Attr("height"))) svgParseLength(s, &h, &hPct);

  if ((s = root->Attr("viewBox"))) {
    PRUint32 len = (PRUint32)strlen(s);
    PRUint32 i = 0;
    if (svgParseNum(s, len, &i, &vbx) && svgParseNum(s, len, &i, &vby) &&
        svgParseNum(s, len, &i, &vbw) && svgParseNum(s, len, &i, &vbh) &&
        vbw > 0 && vbh > 0) {
      haveVB = PR_TRUE;
    }
  }

  if (w <= 0 || wPct) w = haveVB ? vbw : 300;
  if (h <= 0 || hPct) h = haveVB ? vbh : 150;

  pw = (PRInt32)floor(w + 0.5);
  ph = (PRInt32)floor(h + 0.5);
  if (pw < 1) pw = 1;
  if (ph < 1) ph = 1;
  if (pw > SVG_MAX_DIMENSION) pw = SVG_MAX_DIMENSION;
  if (ph > SVG_MAX_DIMENSION) ph = SVG_MAX_DIMENSION;
  if ((double)pw * (double)ph > (double)SVG_MAX_PIXELS) {
    double scale = sqrt((double)SVG_MAX_PIXELS / ((double)pw * (double)ph));
    pw = (PRInt32)(pw * scale);
    ph = (PRInt32)(ph * scale);
    if (pw < 1) pw = 1;
    if (ph < 1) ph = 1;
  }

  rast = new SVGRaster(pw, ph);
  if (!rast || !rast->Buf()) {
    delete rast;
    delete doc;
    return NS_ERROR_OUT_OF_MEMORY;
  }

  /* root CTM: map the viewBox into the pixel viewport */
  rootM = svgMatrixIdentity();
  if (haveVB) {
    double sx = (double)pw / vbw;
    double sy = (double)ph / vbh;
    double tx = 0, ty = 0;
    const char *par = root->Attr("preserveAspectRatio");
    PRBool stretch = PR_FALSE;
    PRBool xMid = PR_TRUE, yMid = PR_TRUE;
    PRBool xMin = PR_FALSE, xMax = PR_FALSE;
    PRBool yMin = PR_FALSE, yMax = PR_FALSE;
    if (par) {
      if (strstr(par, "none")) stretch = PR_TRUE;
      if (strstr(par, "xMin")) { xMid = PR_FALSE; xMin = PR_TRUE; }
      if (strstr(par, "xMax")) { xMid = PR_FALSE; xMax = PR_TRUE; }
      if (strstr(par, "YMin")) { yMid = PR_FALSE; yMin = PR_TRUE; }
      if (strstr(par, "YMax")) { yMid = PR_FALSE; yMax = PR_TRUE; }
    }
    if (stretch) {
      sx = (double)pw / vbw;
      sy = (double)ph / vbh;
    } else {
      double smin = (sx < sy) ? sx : sy;
      sx = smin;
      sy = smin;
      if (xMid) tx = ((double)pw - vbw * sx) / 2.0;
      else if (xMax) tx = (double)pw - vbw * sx;
      if (yMid) ty = ((double)ph - vbh * sy) / 2.0;
      else if (yMax) ty = (double)ph - vbh * sy;
    }
    rootM = svgMatrixMul(svgMatrixTranslate(tx - vbx * sx, ty - vby * sy),
                         svgMatrixScale(sx, sy));
  }

  {
    nsVoidArray grads;
    SVGStyleSheet css;
    nsCString cssText;
    SVGNode *useChain[SVG_MAX_USE_DEPTH];
    double vpW = haveVB ? vbw : (double)pw;
    double vpH = haveVB ? vbh : (double)ph;
    svgCollectStyleText(doc, &cssText);
    if (cssText.Length() > 0) svgParseStyleSheet(cssText.get(), &css);
    svgResolveGradients(doc, vpW, vpH, &grads);
    svgDefaultStyle(&st);
    svgApplyStyleSheet(root, css, &st);
    svgApplyStyleAttr(root, &st);
    svgRenderChildren(root, rootM, st, grads, *rast, doc, &css, useChain, 0);
    svgFreeGradients(&grads);
  }

  *aPixels = rast->Detach();
  *aWidth = pw;
  *aHeight = ph;
  delete rast;
  delete doc;
  return NS_OK;
}
