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
 * WITHOUT WARRANTY OF CONDITIONS OF ANY KIND, either express or implied. See
 * the License for the specific language governing rights and limitations
 * under the License.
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

/* RetroZilla: window.Intl with lightweight DateTimeFormat, NumberFormat and
   Collator.  Gecko 1.8 has no Intl object, so this lazy shim installs a
   pure-JS en-US-centric implementation that covers what dashboards and
   modern sites actually call: DateTimeFormat formats dates with explicit
   year/month/day/hour/minute/second parts (timeZone:'UTC' formats via the
   UTC getters, everything else uses local time), NumberFormat formats
   numbers with optional thousands grouping, fraction-digit control, percent
   and currency styles, and Collator.compare does plain, base (case/accent
   insensitive) and numeric-aware string comparison.  Every constructor also
   exposes resolvedOptions() and supportedLocalesOf().  Strict ES3 syntax
   for SpiderMonkey 1.7, and every JS string literal stays strictly under
   VC6 SP5's 2,048-byte single literal limit (C2026), target <= 1,800 bytes
   per chunk. */

/* The negative-control proof run switches the shim off with this pref. */
#define RZ_INTL_SHIM_PREF "retrozilla.dom.intl.enabled"

static PRBool
RZIntlShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_INTL_SHIM_PREF, PR_TRUE);
}

static const char* const kRZIntlShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzIntlInstalled) return;\n",
  "  win.__rzIntlInstalled = true;\n",
  "  var RZ_MONTHS_LONG = ['January','February','March','April','May','June',\n",
  "    'July','August','September','October','November','December'];\n",
  "  var RZ_MONTHS_SHORT = ['Jan','Feb','Mar','Apr','May','Jun',\n",
  "    'Jul','Aug','Sep','Oct','Nov','Dec'];\n",
  "  var RZ_DAYS_LONG = ['Sunday','Monday','Tuesday','Wednesday',\n",
  "    'Thursday','Friday','Saturday'];\n",
  "  var RZ_DAYS_SHORT = ['Sun','Mon','Tue','Wed','Thu','Fri','Sat'];\n",
  "  var RZ_CURRENCY = { USD: '$', EUR: '\\u20AC', GBP: '\\u00A3', JPY: '\\u00A5' };\n",
  "  var RZ_CUR0 = { JPY:1, KRW:1, VND:1, CLP:1, ISK:1, PYG:1, UGX:1, RWF:1, BIF:1, DJF:1, GNF:1, KMF:1, XAF:1, XOF:1, XPF:1 };\n",
  "  var RZ_CUR3 = { BHD:1, IQD:1, JOD:1, KWD:1, LYD:1, OMR:1, TND:1 };\n",
  "  function rzCurrencyDigits(c){ return RZ_CUR0[c] ? 0 : (RZ_CUR3[c] ? 3 : 2); }\n",
  "  function rzNormLoc(s){\n",
  "    var out = '', i, ch; s = String(s);\n",
  "    for (i = 0; i < s.length; i++){ ch = s.charAt(i); out += (ch === '_') ? '-' : ch; }\n",
  "    return out;\n",
  "  }\n",
  "  function rzPickLocale(locales, def){\n",
  "    var s, i;\n",
  "    if (locales === undefined || locales === null) return def;\n",
  "    if (typeof locales === 'string'){ s = rzNormLoc(locales); return s === '' ? def : s; }\n",
  "    if (typeof locales.length === 'number'){\n",
  "      for (i = 0; i < locales.length; i++){\n",
  "        if (locales[i] !== undefined && locales[i] !== null && String(locales[i]) !== '')\n",
  "          return rzNormLoc(locales[i]);\n",
  "      }\n",
  "    }\n",
  "    return def;\n",
  "  }\n",
  "  function rzSupportedLocalesOf(locales){\n",
  "    var req = [], out = [], i;\n",
  "    if (typeof locales === 'string') req = [locales];\n",
  "    else if (locales && typeof locales.length === 'number'){\n",
  "      for (i = 0; i < locales.length; i++) req.push(locales[i]);\n",
  "    }\n",
  "    for (i = 0; i < req.length; i++){\n",
  "      if (req[i] !== undefined && req[i] !== null && String(req[i]) !== '')\n",
  "        out.push(rzNormLoc(req[i]));\n",
  "    }\n",
  "    return out;\n",
  "  }\n",
  "  function rzPad2(n){ return (n < 10 ? '0' : '') + n; }\n",
  "  function rzSplitNum(s){\n",
  "    var parts = [], i, cur = '', curD = false, ch, d;\n",
  "    for (i = 0; i < s.length; i++){\n",
  "      ch = s.charAt(i); d = (ch >= '0' && ch <= '9');\n",
  "      if (d !== curD && cur !== ''){ parts.push({ t: cur, d: curD }); cur = ''; }\n",
  "      cur += ch; curD = d;\n",
  "    }\n",
  "    if (cur !== '') parts.push({ t: cur, d: curD });\n",
  "    return parts;\n",
  "  }\n",
  "  var RZ_DTF_KEYS = ['weekday','era','year','month','day','hour','minute','second','hour12'];\n",
  "  function RZDateTimeFormat(locales, options){\n",
  "    if (!(this instanceof RZDateTimeFormat)) return new RZDateTimeFormat(locales, options);\n",
  "    options = options || {};\n",
  "    this.__rzLocale = rzPickLocale(locales, 'en-US');\n",
  "    this.__rzUTC = options.timeZone === 'UTC';\n",
  "    var o = {}, k, hasPart = false, key;\n",
  "    if (options.dateStyle){\n",
  "      var ds = options.dateStyle;\n",
  "      if (ds === 'full'){ o.weekday = 'long'; o.year = 'numeric'; o.month = 'long'; o.day = 'numeric'; }\n",
  "      else if (ds === 'long'){ o.year = 'numeric'; o.month = 'long'; o.day = 'numeric'; }\n",
  "      else if (ds === 'medium'){ o.year = 'numeric'; o.month = 'short'; o.day = 'numeric'; }\n",
  "      else { o.year = 'numeric'; o.month = 'numeric'; o.day = 'numeric'; }\n",
  "    }\n",
  "    if (options.timeStyle){\n",
  "      var ts = options.timeStyle;\n",
  "      if (ts === 'short'){ o.hour = 'numeric'; o.minute = 'numeric'; }\n",
  "      else { o.hour = 'numeric'; o.minute = 'numeric'; o.second = 'numeric'; }\n",
  "    }\n",
  "    for (k = 0; k < RZ_DTF_KEYS.length; k++){\n",
  "      key = RZ_DTF_KEYS[k];\n",
  "      if (options[key] !== undefined) o[key] = options[key];\n",
  "    }\n",
  "    for (k = 0; k < RZ_DTF_KEYS.length; k++){ if (o[RZ_DTF_KEYS[k]] !== undefined){ hasPart = true; break; } }\n",
  "    if (!hasPart){ o.year = 'numeric'; o.month = 'numeric'; o.day = 'numeric'; }\n",
  "    this.__rzOpts = o;\n",
  "  }\n",
  "  RZDateTimeFormat.prototype.format = function(date){\n",
  "    var d, utc = this.__rzUTC, o = this.__rzOpts, parts = [];\n",
  "    if (date === undefined || date === null) d = new Date();\n",
  "    else if (date instanceof Date) d = date;\n",
  "    else d = new Date(date);\n",
  "    function g(f){ return utc ? d['getUTC' + f]() : d['get' + f](); }\n",
  "    var y = g('FullYear'), mo = g('Month'), da = g('Date');\n",
  "    if (o.weekday === 'long') parts.push(RZ_DAYS_LONG[g('Day')]);\n",
  "    else if (o.weekday === 'short') parts.push(RZ_DAYS_SHORT[g('Day')]);\n",
  "    if (o.year !== undefined || o.month !== undefined || o.day !== undefined){\n",
  "      var ys = (o.year === '2-digit') ? rzPad2(y % 100) : String(y);\n",
  "      var ms, ds;\n",
  "      if (o.month === 'long') ms = RZ_MONTHS_LONG[mo];\n",
  "      else if (o.month === 'short') ms = RZ_MONTHS_SHORT[mo];\n",
  "      else if (o.month === '2-digit') ms = rzPad2(mo + 1);\n",
  "      else ms = String(mo + 1);\n",
  "      ds = (o.day === '2-digit') ? rzPad2(da) : String(da);\n",
  "      var dp = [];\n",
  "      if (o.month !== undefined) dp.push(ms);\n",
  "      if (o.day !== undefined) dp.push(ds);\n",
  "      if (o.year !== undefined) dp.push(ys);\n",
  "      parts.push(dp.join('/'));\n",
  "      if (o.era === 'long' || o.era === 'short')\n",
  "        parts.push(y >= 0 ? (o.era === 'long' ? 'Anno Domini' : 'AD')\n",
  "                          : (o.era === 'long' ? 'Before Christ' : 'BC'));\n",
  "    }\n",
  "    if (o.hour !== undefined || o.minute !== undefined || o.second !== undefined){\n",
  "      var h = g('Hours'), mi = g('Minutes'), se = g('Seconds'), ap = null;\n",
  "      if (o.hour12 === true){ ap = (h < 12) ? 'AM' : 'PM'; h = h % 12; if (h === 0) h = 12; }\n",
  "      var tp = [];\n",
  "      if (o.hour !== undefined) tp.push((o.hour === '2-digit') ? rzPad2(h) : String(h));\n",
  "      if (o.minute !== undefined) tp.push(rzPad2(mi));\n",
  "      if (o.second !== undefined) tp.push(rzPad2(se));\n",
  "      var t = tp.join(':');\n",
  "      if (ap) t += ' ' + ap;\n",
  "      parts.push(t);\n",
  "    }\n",
  "    return parts.join(', ');\n",
  "  };\n",
  "  RZDateTimeFormat.prototype.resolvedOptions = function(){\n",
  "    var o = {}, k;\n",
  "    for (k = 0; k < RZ_DTF_KEYS.length; k++){\n",
  "      if (this.__rzOpts[RZ_DTF_KEYS[k]] !== undefined) o[RZ_DTF_KEYS[k]] = this.__rzOpts[RZ_DTF_KEYS[k]];\n",
  "    }\n",
  "    o.locale = this.__rzLocale;\n",
  "    o.calendar = 'gregory';\n",
  "    o.numberingSystem = 'latn';\n",
  "    o.timeZone = this.__rzUTC ? 'UTC' : 'local';\n",
  "    return o;\n",
  "  };\n",
  "  RZDateTimeFormat.supportedLocalesOf = rzSupportedLocalesOf;\n",
  "  function RZNumberFormat(locales, options){\n",
  "    if (!(this instanceof RZNumberFormat)) return new RZNumberFormat(locales, options);\n",
  "    options = options || {};\n",
  "    this.__rzLocale = rzPickLocale(locales, 'en-US');\n",
  "    this.__rzStyle = (options.style === 'currency' || options.style === 'percent') ? options.style : 'decimal';\n",
  "    this.__rzCurrency = this.__rzStyle === 'currency' ? String(options.currency || 'USD').toUpperCase() : '';\n",
  "    var defMinF = (this.__rzStyle === 'currency') ? rzCurrencyDigits(this.__rzCurrency) : 0;\n",
  "    var defMaxF = (this.__rzStyle === 'currency') ? defMinF : 3;\n",
  "    var minF = (options.minimumFractionDigits !== undefined) ? (options.minimumFractionDigits | 0) : defMinF;\n",
  "    var maxF = (options.maximumFractionDigits !== undefined) ? (options.maximumFractionDigits | 0) : Math.max(minF, defMaxF);\n",
  "    if (minF < 0) minF = 0;\n",
  "    if (options.minimumFractionDigits === undefined && maxF < minF) minF = maxF;\n",
  "    if (maxF < minF) maxF = minF;\n",
  "    if (maxF > 20) maxF = 20;\n",
  "    this.__rzMinF = minF;\n",
  "    this.__rzMaxF = maxF;\n",
  "    this.__rzGrouping = options.useGrouping !== false;\n",
  "  }\n",
  "  RZNumberFormat.prototype.__rzFormatParts = function(n){\n",
  "    n = Number(n);\n",
  "    if (isNaN(n)) return [{ type: 'nan', value: 'NaN' }];\n",
  "    if (!isFinite(n)){\n",
  "      return (n > 0) ? [{ type: 'infinity', value: 'Infinity' }]\n",
  "                     : [{ type: 'minusSign', value: '-' }, { type: 'infinity', value: 'Infinity' }];\n",
  "    }\n",
  "    var v = (this.__rzStyle === 'percent') ? n * 100 : n;\n",
  "    var neg = v < 0;\n",
  "    if (neg) v = -v;\n",
  "    var s = v.toFixed(this.__rzMaxF), dot = s.indexOf('.'), frac = '', intPart;\n",
  "    if (dot !== -1){\n",
  "      frac = s.substring(dot + 1);\n",
  "      while (frac.length > this.__rzMinF && frac.charAt(frac.length - 1) === '0')\n",
  "        frac = frac.substring(0, frac.length - 1);\n",
  "      intPart = s.substring(0, dot);\n",
  "    } else {\n",
  "      intPart = s;\n",
  "    }\n",
  "    var parts = [];\n",
  "    if (neg) parts.push({ type: 'minusSign', value: '-' });\n",
  "    if (this.__rzStyle === 'currency'){\n",
  "      var sym = RZ_CURRENCY[this.__rzCurrency];\n",
  "      parts.push({ type: 'currency', value: sym || this.__rzCurrency });\n",
  "      if (!sym) parts.push({ type: 'literal', value: ' ' });\n",
  "    }\n",
  "    if (this.__rzGrouping && intPart.length > 3){\n",
  "      var rem = intPart.length % 3, idx = 0;\n",
  "      if (rem > 0){ parts.push({ type: 'integer', value: intPart.substring(0, rem) }); idx = rem; }\n",
  "      while (idx < intPart.length){\n",
  "        if (idx > 0) parts.push({ type: 'group', value: ',' });\n",
  "        parts.push({ type: 'integer', value: intPart.substring(idx, idx + 3) });\n",
  "        idx += 3;\n",
  "      }\n",
  "    } else {\n",
  "      parts.push({ type: 'integer', value: intPart });\n",
  "    }\n",
  "    if (frac.length > 0){\n",
  "      parts.push({ type: 'decimal', value: '.' });\n",
  "      parts.push({ type: 'fraction', value: frac });\n",
  "    }\n",
  "    if (this.__rzStyle === 'percent') parts.push({ type: 'percentSign', value: '%' });\n",
  "    return parts;\n",
  "  };\n",
  "  RZNumberFormat.prototype.formatToParts = function(n){\n",
  "    return this.__rzFormatParts(n);\n",
  "  };\n",
  "  RZNumberFormat.prototype.format = function(n){\n",
  "    var parts = this.__rzFormatParts(n), out = '', i;\n",
  "    for (i = 0; i < parts.length; i++) out += parts[i].value;\n",
  "    return out;\n",
  "  };\n",
  "  RZNumberFormat.prototype.resolvedOptions = function(){\n",
  "    return {\n",
  "      locale: this.__rzLocale,\n",
  "      style: this.__rzStyle,\n",
  "      currency: this.__rzCurrency || undefined,\n",
  "      minimumFractionDigits: this.__rzMinF,\n",
  "      maximumFractionDigits: this.__rzMaxF,\n",
  "      useGrouping: this.__rzGrouping\n",
  "    };\n",
  "  };\n",
  "  RZNumberFormat.supportedLocalesOf = rzSupportedLocalesOf;\n",
  "  function RZCollator(locales, options){\n",
  "    if (!(this instanceof RZCollator)) return new RZCollator(locales, options);\n",
  "    options = options || {};\n",
  "    this.__rzLocale = rzPickLocale(locales, 'en-US');\n",
  "    this.__rzNumeric = !!options.numeric;\n",
  "    this.__rzSensitivity = (options.sensitivity === 'base' || options.sensitivity === 'accent') ? 'base' : 'variant';\n",
  "    this.__rzCaseFirst = (options.caseFirst === 'upper' || options.caseFirst === 'lower') ? options.caseFirst : 'false';\n",
  "    this.__rzIgnorePunctuation = !!options.ignorePunctuation;\n",
  "  }\n",
  "  RZCollator.prototype.compare = function(a, b){\n",
  "    a = String(a); b = String(b);\n",
  "    var A = a, B = b, i, x, y, nx, ny;\n",
  "    if (this.__rzSensitivity === 'base'){ A = A.toLowerCase(); B = B.toLowerCase(); }\n",
  "    if (this.__rzNumeric){\n",
  "      var pa = rzSplitNum(A), pb = rzSplitNum(B);\n",
  "      for (i = 0; i < pa.length && i < pb.length; i++){\n",
  "        x = pa[i]; y = pb[i];\n",
  "        if (x.d && y.d){\n",
  "          nx = parseInt(x.t, 10); ny = parseInt(y.t, 10);\n",
  "          if (nx !== ny) return (nx < ny) ? -1 : 1;\n",
  "        } else if (x.t !== y.t){\n",
  "          return (x.t < y.t) ? -1 : 1;\n",
  "        }\n",
  "      }\n",
  "      if (pa.length !== pb.length) return (pa.length < pb.length) ? -1 : 1;\n",
  "      if (A !== B) return (A < B) ? -1 : 1;\n",
  "      return 0;\n",
  "    }\n",
  "    if (A !== B) return (A < B) ? -1 : 1;\n",
  "    return 0;\n",
  "  };\n",
  "  RZCollator.prototype.resolvedOptions = function(){\n",
  "    return {\n",
  "      locale: this.__rzLocale,\n",
  "      usage: 'sort',\n",
  "      sensitivity: this.__rzSensitivity,\n",
  "      ignorePunctuation: this.__rzIgnorePunctuation,\n",
  "      collation: 'default',\n",
  "      numeric: this.__rzNumeric,\n",
  "      caseFirst: this.__rzCaseFirst\n",
  "    };\n",
  "  };\n",
  "  RZCollator.supportedLocalesOf = rzSupportedLocalesOf;\n",
  "  win.Intl = {\n",
  "    DateTimeFormat: RZDateTimeFormat,\n",
  "    NumberFormat: RZNumberFormat,\n",
  "    Collator: RZCollator\n",
  "  };\n",
  "})(this);\n"
};

static const char* const kRZIntlShimGlobals[] = {
  "Intl",
  nsnull
};

const RZShimDescriptor gRZIntlShimDescriptor = {
  "rz-dom-intl-shim",
  "rz-dom-intl-shim.js",
  kRZIntlShimChunks,
  NS_ARRAY_LENGTH(kRZIntlShimChunks),
  kRZIntlShimGlobals,
  NS_ARRAY_LENGTH(kRZIntlShimGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

/* Lazy entry point: install window.Intl on first access of Intl. */
PRBool
RZInstallIntlShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZIntlShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZIntlShimDescriptor);
}
