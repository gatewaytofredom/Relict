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
   encoding API, so this lazy shim installs pure-JS UTF-8 / UTF-16LE /
   UTF-16BE codecs on top of native Uint8Array (jstypedarray.c):
   TextEncoder().encode(str) returns a Uint8Array of UTF-8 bytes (lone
   surrogates become U+FFFD), encodeInto(str, u8) writes UTF-8 into a
   destination Uint8Array returning {read, written}, and
   TextDecoder(label[, {fatal, ignoreBOM}]).decode(bytes[, {stream}])
   decodes bytes back into a string (invalid sequences become U+FFFD, or
   throw TypeError when {fatal:true}).  Strict ES3 syntax for SpiderMonkey
   1.7, and every JS string literal stays strictly under VC6 SP5's
   2,048-byte single literal limit (C2026), target <= 1,800 bytes per
   chunk. */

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
  "    var s = String(label).replace(/^[\\t\\n\\f\\r ]+|[\\t\\n\\f\\r ]+$/g, '').toLowerCase();\n",
  "    var out = '', i, ch;\n",
  "    for (i = 0; i < s.length; i++){ ch = s.charAt(i); out += (ch === '_') ? '-' : ch; }\n",
  "    return out;\n",
  "  }\n",
  "  function rzCheckUtf8(label, ctorName){\n",
  "    var l = rzNormLabel(label);\n",
  "    if (l !== 'utf-8' && l !== 'utf8'){\n",
  "      throw new RangeError(ctorName + ': encoding not supported: ' + label);\n",
  "    }\n",
  "  }\n",
  "  function rzResolveDecoderEncoding(label){\n",
  "    var l = rzNormLabel(label);\n",
  "    if (l === 'utf-8' || l === 'utf8') return 'utf-8';\n",
  "    if (l === 'utf-16le' || l === 'utf16le') return 'utf-16le';\n",
  "    if (l === 'utf-16be' || l === 'utf16be') return 'utf-16be';\n",
  "    throw new RangeError('TextDecoder: encoding not supported: ' + label);\n",
  "  }\n",
  "  function rzEncodeToBuf(str, out, limit){\n",
  "    var p = 0, read = 0, i, c, c2, cp, need, units;\n",
  "    for (i = 0; i < str.length; i++){\n",
  "      c = str.charCodeAt(i);\n",
  "      if (c < 0x80){ need = 1; units = 1; }\n",
  "      else if (c < 0x800){ need = 2; units = 1; }\n",
  "      else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < str.length &&\n",
  "               (c2 = str.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){ need = 4; units = 2; }\n",
  "      else { need = 3; units = 1; }\n",
  "      if (p + need > limit) break;\n",
  "      if (need === 1){ out[p++] = c; }\n",
  "      else if (need === 2){\n",
  "        out[p++] = 0xC0 | (c >> 6); out[p++] = 0x80 | (c & 0x3F);\n",
  "      } else if (need === 4){\n",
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
  "      read += units;\n",
  "    }\n",
  "    return { read: read, written: p };\n",
  "  }\n",
  "  function RZTextEncoder(encoding){\n",
  "    if (encoding !== undefined) rzCheckUtf8(encoding, 'TextEncoder');\n",
  "    this.encoding = 'utf-8';\n",
  "  }\n",
  "  RZTextEncoder.prototype.encode = function(input){\n",
  "    var str = (input === undefined) ? '' : String(input);\n",
  "    var n = 0, i, c, c2;\n",
  "    for (i = 0; i < str.length; i++){\n",
  "      c = str.charCodeAt(i);\n",
  "      if (c < 0x80) n += 1;\n",
  "      else if (c < 0x800) n += 2;\n",
  "      else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < str.length &&\n",
  "               (c2 = str.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){ n += 4; i++; }\n",
  "      else n += 3;\n",
  "    }\n",
  "    var out = new Uint8Array(n);\n",
  "    rzEncodeToBuf(str, out, n);\n",
  "    return out;\n",
  "  };\n",
  "  RZTextEncoder.prototype.encodeInto = function(source, destination){\n",
  "    if (!destination || !(destination instanceof Uint8Array)){\n",
  "      throw new TypeError('TextEncoder.encodeInto: destination must be a Uint8Array');\n",
  "    }\n",
  "    return rzEncodeToBuf(String(source), destination, destination.length);\n",
  "  };\n",
  "  function rzToBytes(input){\n",
  "    var src = [], view = input, len, i;\n",
  "    if (input === undefined || input === null) return src;\n",
  "    if (typeof ArrayBuffer === 'function'){\n",
  "      if (input instanceof ArrayBuffer) view = new Uint8Array(input);\n",
  "      else if (input.buffer && input.buffer instanceof ArrayBuffer &&\n",
  "               typeof input.byteLength === 'number'){\n",
  "        view = new Uint8Array(input.buffer, input.byteOffset || 0, input.byteLength);\n",
  "      }\n",
  "    }\n",
  "    len = view.length;\n",
  "    for (i = 0; i < len; i++) src.push(view[i] & 0xFF);\n",
  "    return src;\n",
  "  }\n",
  "  function RZTextDecoder(label, options){\n",
  "    this.encoding = (label === undefined) ? 'utf-8' : rzResolveDecoderEncoding(label);\n",
  "    this.fatal = !!(options && options.fatal);\n",
  "    this.ignoreBOM = !!(options && options.ignoreBOM);\n",
  "    this.__rzHold = [];\n",
  "    this.__rzStarted = false;\n",
  "  }\n",
  "  RZTextDecoder.prototype.__rzErr = function(){\n",
  "    if (this.fatal){\n",
  "      throw new TypeError('TextDecoder: The encoded data was not valid.');\n",
  "    }\n",
  "    return '\\uFFFD';\n",
  "  };\n",
  "  RZTextDecoder.prototype.__rzDecodeUtf16 = function(all, stream, isBE, started){\n",
  "    var out = '', p = 0, L = all.length, b0, b1, cu, cu2;\n",
  "    if (!started && !this.ignoreBOM){\n",
  "      b0 = isBE ? 0xFE : 0xFF; b1 = isBE ? 0xFF : 0xFE;\n",
  "      if (L >= 2){ if (all[0] === b0 && all[1] === b1) p = 2; }\n",
  "      else if (stream && L === 1 && all[0] === b0){\n",
  "        this.__rzHold = all; this.__rzStarted = false; return '';\n",
  "      }\n",
  "    }\n",
  "    while (p < L){\n",
  "      if (p + 1 >= L){\n",
  "        if (stream){ this.__rzHold = all.slice(p); break; }\n",
  "        out += this.__rzErr(); break;\n",
  "      }\n",
  "      cu = isBE ? ((all[p] << 8) | all[p + 1]) : (all[p] | (all[p + 1] << 8));\n",
  "      if (cu >= 0xD800 && cu <= 0xDBFF){\n",
  "        if (p + 3 >= L){\n",
  "          if (stream){ this.__rzHold = all.slice(p); break; }\n",
  "          out += this.__rzErr(); p += 2; continue;\n",
  "        }\n",
  "        cu2 = isBE ? ((all[p + 2] << 8) | all[p + 3]) : (all[p + 2] | (all[p + 3] << 8));\n",
  "        if (cu2 >= 0xDC00 && cu2 <= 0xDFFF){\n",
  "          out += String.fromCharCode(cu, cu2); p += 4;\n",
  "        } else {\n",
  "          out += this.__rzErr(); p += 2;\n",
  "        }\n",
  "      } else if (cu >= 0xDC00 && cu <= 0xDFFF){\n",
  "        out += this.__rzErr(); p += 2;\n",
  "      } else {\n",
  "        out += String.fromCharCode(cu); p += 2;\n",
  "      }\n",
  "    }\n",
  "    return out;\n",
  "  };\n",
  "  RZTextDecoder.prototype.decode = function(input, opts){\n",
  "    var stream = !!(opts && opts.stream);\n",
  "    var all = this.__rzHold.concat(rzToBytes(input));\n",
  "    var started = this.__rzStarted;\n",
  "    var out = '', p = 0, L = all.length, b, need, cp, b1min, b1max, avail, k, cc, lo, hi, ok;\n",
  "    this.__rzHold = [];\n",
  "    this.__rzStarted = stream;\n",
  "    if (this.encoding !== 'utf-8'){\n",
  "      return this.__rzDecodeUtf16(all, stream, this.encoding === 'utf-16be', started);\n",
  "    }\n",
  "    if (!started && !this.ignoreBOM){\n",
  "      if (L >= 3){ if (all[0] === 0xEF && all[1] === 0xBB && all[2] === 0xBF) p = 3; }\n",
  "      else if (stream && ((L === 1 && all[0] === 0xEF) ||\n",
  "                          (L === 2 && all[0] === 0xEF && all[1] === 0xBB))){\n",
  "        this.__rzHold = all; this.__rzStarted = false; return '';\n",
  "      }\n",
  "    }\n",
  "    while (p < L){\n",
  "      b = all[p];\n",
  "      if (b < 0x80){ out += String.fromCharCode(b); p++; continue; }\n",
  "      need = 0; cp = 0; b1min = 0x80; b1max = 0xBF;\n",
  "      if (b >= 0xC2 && b <= 0xDF){ need = 1; cp = b & 0x1F; }\n",
  "      else if (b >= 0xE0 && b <= 0xEF){\n",
  "        need = 2; cp = b & 0x0F;\n",
  "        if (b === 0xE0) b1min = 0xA0; else if (b === 0xED) b1max = 0x9F;\n",
  "      } else if (b >= 0xF0 && b <= 0xF4){\n",
  "        need = 3; cp = b & 0x07;\n",
  "        if (b === 0xF0) b1min = 0x90; else if (b === 0xF4) b1max = 0x8F;\n",
  "      } else { out += this.__rzErr(); p++; continue; }\n",
  "      avail = L - 1 - p;\n",
  "      if (avail > need) avail = need;\n",
  "      ok = true;\n",
  "      for (k = 1; k <= avail; k++){\n",
  "        cc = all[p + k];\n",
  "        lo = (k === 1) ? b1min : 0x80;\n",
  "        hi = (k === 1) ? b1max : 0xBF;\n",
  "        if (cc < lo || cc > hi){ ok = false; break; }\n",
  "        cp = (cp << 6) | (cc & 0x3F);\n",
  "      }\n",
  "      if (!ok){ out += this.__rzErr(); p++; continue; }\n",
  "      if (avail < need){\n",
  "        if (stream){ this.__rzHold = all.slice(p); break; }\n",
  "        out += this.__rzErr(); break;\n",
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
