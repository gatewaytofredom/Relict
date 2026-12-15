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
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

#include "nsRZShimRegistry.h"

#include "nsGlobalWindow.h"
#include "nsContentUtils.h"

/* RetroZilla: window.matchMedia / MediaQueryList.  Gecko 1.8 has no
   matchMedia, so this lazy shim installs a MediaQueryList implementation
   whose evaluation mirrors the layout media query evaluator in
   layout/style/nsCSSStyleSheet.cpp (RZEvaluateMediaExpression): the
   viewport width/height come from the same place the pres context reads
   them (window.innerWidth / innerHeight), the same feature set is
   supported (width/height/min-/max-, aspect-ratio, orientation,
   prefers-color-scheme, prefers-reduced-motion, hover, pointer and the
   Level 4 range syntax), and the same length units are accepted.  Live
   MediaQueryList objects are re-evaluated on every window "resize" event;
   when the match result flips, a "change" event is fired to the listeners
   registered through addListener / addEventListener('change') / onchange.
   Strict ES3 syntax for SpiderMonkey 1.7, and every JS string literal
   stays strictly under VC6 SP5's 2,048-byte single literal limit (C2026),
   target <= 1,800 bytes per chunk. */

/* The negative-control proof run switches the shim off with this pref. */
#define RZ_MATCHMEDIA_SHIM_PREF "retrozilla.dom.matchmedia.enabled"

static PRBool
RZMatchMediaShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_MATCHMEDIA_SHIM_PREF, PR_TRUE);
}

static const char* const kRZMatchMediaShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzMatchMediaInstalled) return;\n",
  "  win.__rzMatchMediaInstalled = true;\n",
  "  var doc = win.document;\n",
  "  var liveMQLs = [];\n",
  "  function trim(s){ return String(s).replace(/^\\s+|\\s+$/g, ''); }\n",
  "  function vp(){\n",
  "    var w = 0, h = 0;\n",
  "    try { w = win.innerWidth || 0; h = win.innerHeight || 0; } catch (e) {}\n",
  "    if ((!w || !h) && doc && doc.documentElement){\n",
  "      if (!w) w = doc.documentElement.clientWidth || 0;\n",
  "      if (!h) h = doc.documentElement.clientHeight || 0;\n",
  "    }\n",
  "    return { w: w, h: h };\n",
  "  }\n",
  "  function splitTop(s, sep){\n",
  "    var out = [], depth = 0, cur = '', i, ch;\n",
  "    for (i = 0; i < s.length; i++){\n",
  "      ch = s.charAt(i);\n",
  "      if (ch === '(') depth++;\n",
  "      else if (ch === ')') { if (depth > 0) depth--; }\n",
  "      if (ch === sep && depth === 0){ out.push(cur); cur = ''; }\n",
  "      else cur += ch;\n",
  "    }\n",
  "    out.push(cur);\n",
  "    return out;\n",
  "  }\n",
  "  function tokenize(q){\n",
  "    var out = [], depth = 0, cur = '', i, ch;\n",
  "    for (i = 0; i < q.length; i++){\n",
  "      ch = q.charAt(i);\n",
  "      if (ch === '(') { depth++; cur += ch; }\n",
  "      else if (ch === ')') { if (depth > 0) depth--; cur += ch; }\n",
  "      else if ((ch === ' ' || ch === '\\t' || ch === '\\n' || ch === '\\r') &&\n",
  "               depth === 0){\n",
  "        if (cur){ out.push(cur); cur = ''; }\n",
  "      } else cur += ch;\n",
  "    }\n",
  "    if (cur) out.push(cur);\n",
  "    return out;\n",
  "  }\n",
  "  function parseLenPx(s){\n",
  "    s = trim(s).toLowerCase();\n",
  "    var m = /^([+-]?[0-9]*\\.?[0-9]+)(px|em|rem|in|pt|pc|cm|mm)?$/.exec(s);\n",
  "    if (!m) return null;\n",
  "    var v = parseFloat(m[1]);\n",
  "    var u = m[2] || '';\n",
  "    if (!u) return v === 0 ? 0 : null;\n",
  "    if (u === 'px') return v;\n",
  "    if (u === 'em' || u === 'rem' || u === 'pc') return v * 16;\n",
  "    if (u === 'in') return v * 96;\n",
  "    if (u === 'pt') return v * 96 / 72;\n",
  "    if (u === 'cm') return v * 96 / 2.54;\n",
  "    if (u === 'mm') return v * 96 / 25.4;\n",
  "    return null;\n",
  "  }\n",
  "  function parseRatio(s){\n",
  "    s = trim(s);\n",
  "    var parts = s.split('/');\n",
  "    if (parts.length === 2){\n",
  "      var a = parseFloat(parts[0]), b = parseFloat(parts[1]);\n",
  "      if (isNaN(a) || isNaN(b) || b === 0) return null;\n",
  "      return a / b;\n",
  "    }\n",
  "    var v = parseFloat(s);\n",
  "    return isNaN(v) ? null : v;\n",
  "  }\n",
  "  function cmp(l, op, r){\n",
  "    if (op === '<') return l < r;\n",
  "    if (op === '<=') return l <= r;\n",
  "    if (op === '>') return l > r;\n",
  "    return l >= r;\n",
  "  }\n",
  "  /* Mirrors RZEvaluateMediaExpression in layout/style/nsCSSStyleSheet.cpp. */\n",
  "  function evalExpr(raw){\n",
  "    var e = trim(raw).toLowerCase();\n",
  "    if (e.length >= 2 && e.charAt(0) === '(' && e.charAt(e.length - 1) === ')')\n",
  "      e = trim(e.substring(1, e.length - 1));\n",
  "    if (!e) return false;\n",
  "    var vpz = vp();\n",
  "    var w = vpz.w, h = vpz.h;\n",
  "    var ci = e.indexOf(':');\n",
  "    if (ci >= 0){\n",
  "      var feat = trim(e.substring(0, ci));\n",
  "      var val = trim(e.substring(ci + 1));\n",
  "      if (feat === 'prefers-color-scheme') return val === 'light';\n",
  "      if (feat === 'prefers-reduced-motion') return val === 'no-preference';\n",
  "      if (feat === 'hover' || feat === 'any-hover') return val === 'hover';\n",
  "      if (feat === 'pointer' || feat === 'any-pointer') return val === 'fine';\n",
  "      if (feat === 'orientation'){\n",
  "        if (val === 'landscape') return w > h;\n",
  "        if (val === 'portrait') return h >= w;\n",
  "        return false;\n",
  "      }\n",
  "      if (feat === 'aspect-ratio' || feat === 'min-aspect-ratio' ||\n",
  "          feat === 'max-aspect-ratio'){\n",
  "        var r = parseRatio(val);\n",
  "        if (r == null || r <= 0 || h <= 0) return false;\n",
  "        var ar = w / h;\n",
  "        if (feat === 'min-aspect-ratio') return ar + 1e-9 >= r;\n",
  "        if (feat === 'max-aspect-ratio') return ar - 1e-9 <= r;\n",
  "        var d = ar - r;\n",
  "        return d >= -1e-9 && d <= 1e-9;\n",
  "      }\n",
  "      var isMin = false, isMax = false, isExact = false;\n",
  "      var isW = false, isH = false;\n",
  "      if (feat === 'min-width'){ isMin = true; isW = true; }\n",
  "      else if (feat === 'max-width'){ isMax = true; isW = true; }\n",
  "      else if (feat === 'min-height'){ isMin = true; isH = true; }\n",
  "      else if (feat === 'max-height'){ isMax = true; isH = true; }\n",
  "      else if (feat === 'width'){ isExact = true; isW = true; }\n",
  "      else if (feat === 'height'){ isExact = true; isH = true; }\n",
  "      else return false;\n",
  "      var pv = parseLenPx(val);\n",
  "      if (pv == null) return false;\n",
  "      var actual = isW ? w : h;\n",
  "      if (isMin) return actual >= pv;\n",
  "      if (isMax) return actual <= pv;\n",
  "      return !isExact || actual === pv;\n",
  "    }\n",
  "    var m1 = />=|<=|>|</.exec(e);\n",
  "    if (!m1){\n",
  "      if (e === 'hover' || e === 'any-hover' || e === 'pointer' ||\n",
  "          e === 'any-pointer' || e === 'orientation' ||\n",
  "          e === 'prefers-color-scheme') return true;\n",
  "      if (e === 'width') return w > 0;\n",
  "      if (e === 'height') return h > 0;\n",
  "      if (e === 'aspect-ratio') return w > 0 && h > 0;\n",
  "      return false;\n",
  "    }\n",
  "    var op1 = m1[0], op1Pos = m1.index, op1End = op1Pos + op1.length;\n",
  "    var rest = e.substring(op1End);\n",
  "    var m2 = />=|<=|>|</.exec(rest);\n",
  "    if (!m2){\n",
  "      var left = trim(e.substring(0, op1Pos));\n",
  "      var right = trim(rest);\n",
  "      var lf = (left === 'width' || left === 'height');\n",
  "      var rf = (right === 'width' || right === 'height');\n",
  "      if (lf === rf) return false;\n",
  "      var pv2 = parseLenPx(lf ? right : left);\n",
  "      if (pv2 == null) return false;\n",
  "      if (lf){ var a1 = left === 'width' ? w : h; return cmp(a1, op1, pv2); }\n",
  "      var a2 = right === 'width' ? w : h;\n",
  "      return cmp(pv2, op1, a2);\n",
  "    }\n",
  "    var mid = trim(rest.substring(0, m2.index));\n",
  "    var right2 = trim(rest.substring(m2.index + m2[0].length));\n",
  "    if (mid !== 'width' && mid !== 'height') return false;\n",
  "    var bothLess = (op1 === '<' || op1 === '<=') &&\n",
  "                   (m2[0] === '<' || m2[0] === '<=');\n",
  "    var bothGreater = (op1 === '>' || op1 === '>=') &&\n",
  "                      (m2[0] === '>' || m2[0] === '>=');\n",
  "    if (!bothLess && !bothGreater) return false;\n",
  "    var v1 = parseLenPx(trim(e.substring(0, op1Pos)));\n",
  "    var v2 = parseLenPx(right2);\n",
  "    if (v1 == null || v2 == null) return false;\n",
  "    var actual = mid === 'width' ? w : h;\n",
  "    return cmp(v1, op1, actual) && cmp(actual, m2[0], v2);\n",
  "  }\n",
  "  function evalQuery(q){\n",
  "    var toks = tokenize(trim(q).toLowerCase());\n",
  "    if (!toks.length) return true;\n",
  "    var negate = false, i = 0, result = true;\n",
  "    if (toks[0] === 'not'){ negate = true; i = 1; }\n",
  "    else if (toks[0] === 'only'){ i = 1; }\n",
  "    if (i < toks.length && toks[i].charAt(0) !== '('){\n",
  "      var mt = toks[i];\n",
  "      if (mt !== 'all' && mt !== 'screen') result = false;\n",
  "      i++;\n",
  "      if (i < toks.length && toks[i] === 'and') i++;\n",
  "    }\n",
  "    for (; i < toks.length; i++){\n",
  "      if (toks[i] === 'and') continue;\n",
  "      if (!evalExpr(toks[i])){ result = false; break; }\n",
  "    }\n",
  "    return negate ? !result : result;\n",
  "  }\n",
  "  function evalQueryList(media){\n",
  "    var qs = splitTop(String(media), ',');\n",
  "    for (var i = 0; i < qs.length; i++){\n",
  "      if (evalQuery(trim(qs[i]))) return true;\n",
  "    }\n",
  "    return false;\n",
  "  }\n",
  "  function RZMediaQueryList(media){\n",
  "    this.media = String(media);\n",
  "    this.__rzListeners = [];\n",
  "    this.__rzLast = evalQueryList(this.media);\n",
  "    this.onchange = null;\n",
  "    liveMQLs.push(this);\n",
  "  }\n",
  "  RZMediaQueryList.prototype.__defineGetter__('matches', function(){\n",
  "    return evalQueryList(this.media);\n",
  "  });\n",
  "  RZMediaQueryList.prototype.__rzHas = function(cb){\n",
  "    var L = this.__rzListeners;\n",
  "    for (var i = 0; i < L.length; i++){ if (L[i] === cb) return true; }\n",
  "    return false;\n",
  "  };\n",
  "  RZMediaQueryList.prototype.addListener = function(cb){\n",
  "    if (typeof cb === 'function' && !this.__rzHas(cb))\n",
  "      this.__rzListeners.push(cb);\n",
  "  };\n",
  "  RZMediaQueryList.prototype.removeListener = function(cb){\n",
  "    var L = this.__rzListeners;\n",
  "    for (var i = 0; i < L.length; i++){\n",
  "      if (L[i] === cb){ L.splice(i, 1); return; }\n",
  "    }\n",
  "  };\n",
  "  RZMediaQueryList.prototype.addEventListener = function(type, cb){\n",
  "    if (type === 'change') this.addListener(cb);\n",
  "  };\n",
  "  RZMediaQueryList.prototype.removeEventListener = function(type, cb){\n",
  "    if (type === 'change') this.removeListener(cb);\n",
  "  };\n",
  "  RZMediaQueryList.prototype.__rzFire = function(ev){\n",
  "    var L = this.__rzListeners.slice(0);\n",
  "    for (var i = 0; i < L.length; i++){\n",
  "      try { L[i].call(this, ev); } catch (ex) {}\n",
  "    }\n",
  "    if (typeof this.onchange === 'function'){\n",
  "      try { this.onchange.call(this, ev); } catch (ex2) {}\n",
  "    }\n",
  "  };\n",
  "  RZMediaQueryList.prototype.dispatchEvent = function(ev){\n",
  "    this.__rzFire(ev);\n",
  "    return true;\n",
  "  };\n",
  "  function fireChange(mql, nowMatches){\n",
  "    var ev;\n",
  "    try {\n",
  "      ev = doc.createEvent('Events');\n",
  "      ev.initEvent('change', false, false);\n",
  "      try { ev.matches = nowMatches; } catch (x) {}\n",
  "      try { ev.media = mql.media; } catch (x2) {}\n",
  "    } catch (ex) {\n",
  "      ev = { type: 'change', matches: nowMatches, media: mql.media };\n",
  "    }\n",
  "    mql.__rzFire(ev);\n",
  "  }\n",
  "  function reevaluate(){\n",
  "    for (var i = 0; i < liveMQLs.length; i++){\n",
  "      var mql = liveMQLs[i];\n",
  "      var now = evalQueryList(mql.media);\n",
  "      if (now !== mql.__rzLast){\n",
  "        mql.__rzLast = now;\n",
  "        fireChange(mql, now);\n",
  "      }\n",
  "    }\n",
  "  }\n",
  "  if (typeof win.addEventListener === 'function'){\n",
  "    win.addEventListener('resize', reevaluate, false);\n",
  "    win.addEventListener('unload', function(){ liveMQLs = []; }, false);\n",
  "  }\n",
  "  win.matchMedia = function(media){ return new RZMediaQueryList(media); };\n",
  "  win.MediaQueryList = RZMediaQueryList;\n",
  "})(this);\n",
};

static const char* const kRZMatchMediaShimGlobals[] = {
  "matchMedia",
  "MediaQueryList",
  nsnull
};

const RZShimDescriptor gRZMatchMediaShimDescriptor = {
  "rz-dom-matchmedia-shim",
  "rz-dom-matchmedia-shim.js",
  kRZMatchMediaShimChunks,
  NS_ARRAY_LENGTH(kRZMatchMediaShimChunks),
  kRZMatchMediaShimGlobals,
  NS_ARRAY_LENGTH(kRZMatchMediaShimGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

/* Lazy entry point: install window.matchMedia on first access of
   matchMedia / MediaQueryList. */
PRBool
RZInstallMatchMediaShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZMatchMediaShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZMatchMediaShimDescriptor);
}
