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

/* RetroZilla: window.TextEncoder / window.TextDecoder.  Gecko 1.8 has no
   encoding API, so this lazy shim installs pure-JS UTF-8 codecs on top of
   the native Uint8Array class (jstypedarray.c): TextEncoder().encode(str)
   returns a Uint8Array of UTF-8 bytes (lone surrogates become U+FFFD) and
   TextDecoder().decode(bytes[, {stream:true}]) turns bytes back into a
   string (invalid sequences become U+FFFD, or throw when {fatal:true}).
   Only the UTF-8 label is supported, matching the WHATWG encoding standard
   for the encodings every modern site actually uses.  Strict ES3 syntax
   for SpiderMonkey 1.7, and every JS string literal stays strictly under
   VC6 SP5's 2,048-byte single literal limit (C2026), target <= 1,800 bytes
   per chunk. */

/* The negative-control proof run switches the shim off with this pref. */
#define RZ_ENCODING_SHIM_PREF "retrozilla.dom.encoding.enabled"

static PRBool
RZEncodingShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_ENCODING_SHIM_PREF, PR_TRUE);
}

static const char* const kRZEncodingShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzEncodingInstalled) return;\n",
  "  win.__rzEncodingInstalled = true;\n",
  "  function rzNormLabel(label){\n",
  "    var s = String(label).toLowerCase(), out = '', i, ch;\n",
  "    for (i = 0; i < s.length; i++){ ch = s.charAt(i); out += (ch === '_') ? '-' : ch; }\n",
  "    return out;\n",
  "  }\n",
  "  function rzCheckUtf8(label, ctorName){\n",
  "    var l = rzNormLabel(label);\n",
  "    if (l !== 'utf-8' && l !== 'utf8'){\n",
  "      throw new Error(ctorName + ': encoding not supported: ' + label);\n",
  "    }\n",
  "  }\n",
  "  function RZTextEncoder(encoding){\n",
  "    if (encoding !== undefined) rzCheckUtf8(encoding, 'TextEncoder');\n",
  "    this.encoding = 'utf-8';\n",
  "  }\n",
  "  RZTextEncoder.prototype.encode = function(input){\n",
  "    var str = (input === undefined) ? '' : String(input);\n",
  "    var n = 0, p = 0, i, c, c2, cp;\n",
  "    for (i = 0; i < str.length; i++){\n",
  "      c = str.charCodeAt(i);\n",
  "      if (c < 0x80) n += 1;\n",
  "      else if (c < 0x800) n += 2;\n",
  "      else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < str.length &&\n",
  "               (c2 = str.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){ n += 4; i++; }\n",
  "      else n += 3;\n",
  "    }\n",
  "    var out = new Uint8Array(n);\n",
  "    for (i = 0; i < str.length; i++){\n",
  "      c = str.charCodeAt(i);\n",
  "      if (c < 0x80){ out[p++] = c; }\n",
  "      else if (c < 0x800){\n",
  "        out[p++] = 0xC0 | (c >> 6); out[p++] = 0x80 | (c & 0x3F);\n",
  "      } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < str.length &&\n",
  "                 (c2 = str.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){\n",
  "        cp = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00);\n",
  "        out[p++] = 0xF0 | (cp >> 18);\n",
  "        out[p++] = 0x80 | ((cp >> 12) & 0x3F);\n",
  "        out[p++] = 0x80 | ((cp >> 6) & 0x3F);\n",
  "        out[p++] = 0x80 | (cp & 0x3F);\n",
  "        i++;\n",
  "      } else if (c >= 0xD800 && c <= 0xDFFF){\n",
  "        out[p++] = 0xEF; out[p++] = 0xBF; out[p++] = 0xBD;\n",
  "      } else {\n",
  "        out[p++] = 0xE0 | (c >> 12);\n",
  "        out[p++] = 0x80 | ((c >> 6) & 0x3F);\n",
  "        out[p++] = 0x80 | (c & 0x3F);\n",
  "      }\n",
  "    }\n",
  "    return out;\n",
  "  };\n",
  "  function RZTextDecoder(label, options){\n",
  "    if (label !== undefined) rzCheckUtf8(label, 'TextDecoder');\n",
  "    this.encoding = 'utf-8';\n",
  "    this.fatal = !!(options && options.fatal);\n",
  "    this.ignoreBOM = !!(options && options.ignoreBOM);\n",
  "    this.__rzHold = [];\n",
  "    this.__rzStarted = false;\n",
  "  }\n",
  "  RZTextDecoder.prototype.__rzErr = function(){\n",
  "    if (this.fatal){\n",
  "      var e = new Error('TextDecoder: The encoded data was not valid.');\n",
  "      e.name = 'TypeError';\n",
  "      throw e;\n",
  "    }\n",
  "    return '\\uFFFD';\n",
  "  };\n",
  "  RZTextDecoder.prototype.decode = function(input, opts){\n",
  "    var stream = !!(opts && opts.stream);\n",
  "    var src = [], all, out = '', p = 0, L, b, need, cp, minCp, k, cc, ok, len, i;\n",
  "    if (input !== undefined && input !== null){\n",
  "      len = input.length;\n",
  "      for (i = 0; i < len; i++) src.push(input[i] & 0xFF);\n",
  "    }\n",
  "    if (!stream) this.__rzHold = [];\n",
  "    all = this.__rzHold.concat(src);\n",
  "    this.__rzHold = [];\n",
  "    L = all.length;\n",
  "    if (!this.__rzStarted && !this.ignoreBOM && L >= 3 &&\n",
  "        all[0] === 0xEF && all[1] === 0xBB && all[2] === 0xBF) p = 3;\n",
  "    this.__rzStarted = true;\n",
  "    while (p < L){\n",
  "      b = all[p];\n",
  "      if (b < 0x80){ out += String.fromCharCode(b); p++; continue; }\n",
  "      need = 0; cp = 0; minCp = 0;\n",
  "      if (b >= 0xC2 && b <= 0xDF){ need = 1; cp = b & 0x1F; minCp = 0x80; }\n",
  "      else if (b >= 0xE0 && b <= 0xEF){ need = 2; cp = b & 0x0F; minCp = 0x800; }\n",
  "      else if (b >= 0xF0 && b <= 0xF4){ need = 3; cp = b & 0x07; minCp = 0x10000; }\n",
  "      else { out += this.__rzErr(); p++; continue; }\n",
  "      if (p + need >= L){\n",
  "        if (stream){ this.__rzHold = all.slice(p); break; }\n",
  "        out += this.__rzErr(); p++; continue;\n",
  "      }\n",
  "      ok = true;\n",
  "      for (k = 1; k <= need; k++){\n",
  "        cc = all[p + k];\n",
  "        if (cc < 0x80 || cc > 0xBF){ ok = false; break; }\n",
  "        cp = (cp << 6) | (cc & 0x3F);\n",
  "      }\n",
  "      if (!ok || cp < minCp || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF){\n",
  "        out += this.__rzErr(); p++; continue;\n",
  "      }\n",
  "      if (cp > 0xFFFF){\n",
  "        cp -= 0x10000;\n",
  "        out += String.fromCharCode(0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));\n",
  "      } else {\n",
  "        out += String.fromCharCode(cp);\n",
  "      }\n",
  "      p += need + 1;\n",
  "    }\n",
  "    return out;\n",
  "  };\n",
  "  win.TextEncoder = RZTextEncoder;\n",
  "  win.TextDecoder = RZTextDecoder;\n",
  "})(this);\n"
};

static const char* const kRZEncodingShimGlobals[] = {
  "TextEncoder",
  "TextDecoder",
  nsnull
};

const RZShimDescriptor gRZEncodingShimDescriptor = {
  "rz-dom-encoding-shim",
  "rz-dom-encoding-shim.js",
  kRZEncodingShimChunks,
  NS_ARRAY_LENGTH(kRZEncodingShimChunks),
  kRZEncodingShimGlobals,
  NS_ARRAY_LENGTH(kRZEncodingShimGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

/* Lazy entry point: install window.TextEncoder / TextDecoder on first
   access of either global. */
PRBool
RZInstallEncodingShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZEncodingShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZEncodingShimDescriptor);
}
