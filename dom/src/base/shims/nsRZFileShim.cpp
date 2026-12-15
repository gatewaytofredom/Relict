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

/* RetroZilla: window.File, window.FileList, and HTMLInputElement.prototype.files.
   Gecko 1.8 lacks the W3C File API.  This file provides two descriptors:
   1. Eager HTMLInputElement.prototype.files getter/setter, which returns null
      for non-file inputs and a FileList for <input type="file"> (triggering
      the lazy File/FileList shim on first access).
   2. Lazy File (extending Blob, with name, lastModified, size, type, text(),
      arrayBuffer(), slice()) and FileList (length, item(i), indexed access,
      Symbol.iterator), resolved on first access of window.File or
      window.FileList.
   Strict ES3 syntax for SpiderMonkey 1.7, and every JS string literal stays
   strictly under VC6 SP5's 2,048-byte single literal limit (C2026), target
   <= 1,800 bytes per chunk. */

/* Both install entry points honor this pref so the negative-control proof
   run can switch the shims off. */
#define RZ_FILE_SHIM_PREF "retrozilla.dom.file.enabled"

static PRBool
RZFileShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_FILE_SHIM_PREF, PR_TRUE);
}

/* ------------------------------------------------------------------ */
/* Eager HTMLInputElement.prototype.files getter/setter               */
/* ------------------------------------------------------------------ */

static const char* const kRZFileInputShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzFileInputInstalled) return;\n",
  "  win.__rzFileInputInstalled = true;\n",
  "  if (!win.HTMLInputElement || !win.HTMLInputElement.prototype) return;\n",
  "  var proto = win.HTMLInputElement.prototype;\n",
  "  if (!proto.__defineGetter__) return;\n",
  "  if (proto.__lookupGetter__ && proto.__lookupGetter__('files')) return;\n",
  "  proto.__defineGetter__('files', function(){\n",
  "    var t = '';\n",
  "    try { t = String(this.type || '').toLowerCase(); } catch (e) {}\n",
  "    if (t !== 'file') return null;\n",
  "    if (!win.FileList || !win.__rzCreateFileList) return null;\n",
  "    if (this.__rzFiles) return this.__rzFiles;\n",
  "    var val = '';\n",
  "    try { val = String(this.value || ''); } catch (e2) {}\n",
  "    if (!val) return win.__rzCreateFileList([]);\n",
  "    var parts = val.split(/[\\/\\\\]/);\n",
  "    var name = parts[parts.length - 1] || val;\n",
  "    return win.__rzCreateFileList([new win.File([], name, { type: '' })]);\n",
  "  });\n",
  "  if (proto.__defineSetter__) {\n",
  "    proto.__defineSetter__('files', function(val){\n",
  "      var t = '';\n",
  "      try { t = String(this.type || '').toLowerCase(); } catch (e) {}\n",
  "      if (t !== 'file') return;\n",
  "      if (win.FileList && (val instanceof win.FileList)) {\n",
  "        this.__rzFiles = val;\n",
  "      }\n",
  "    });\n",
  "  }\n",
  "})(this);\n"
};

const RZShimDescriptor gRZFileInputShimDescriptor = {
  "rz-dom-file-input-shim",
  "rz-dom-file-input-shim.js",
  kRZFileInputShimChunks,
  NS_ARRAY_LENGTH(kRZFileInputShimChunks),
  nsnull,
  0,
  0
};

/* ------------------------------------------------------------------ */
/* Lazy File and FileList constructors                                */
/* ------------------------------------------------------------------ */

static const char* const kRZFileShimChunks[] = {
  "(function(win){\n",
  "  if (!win || win.__rzFileShimInstalled) return;\n",
  "  win.__rzFileShimInstalled = true;\n",
  "  var rzInternal = {};\n",
  "  function rzNormType(t){\n",
  "    if (t === undefined || t === null) return '';\n",
  "    var s = String(t), i, c;\n",
  "    for (i = 0; i < s.length; i++){\n",
  "      c = s.charCodeAt(i);\n",
  "      if (c < 0x20 || c > 0x7E) return '';\n",
  "    }\n",
  "    return s.toLowerCase();\n",
  "  }\n",
  "  function rzStrToBytes(str){\n",
  "    var s = String(str), n = 0, p = 0, i, c, c2, cp;\n",
  "    for (i = 0; i < s.length; i++){\n",
  "      c = s.charCodeAt(i);\n",
  "      if (c < 0x80) n += 1;\n",
  "      else if (c < 0x800) n += 2;\n",
  "      else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length &&\n",
  "               (c2 = s.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){ n += 4; i++; }\n",
  "      else n += 3;\n",
  "    }\n",
  "    var out = new Uint8Array(n);\n",
  "    for (i = 0; i < s.length; i++){\n",
  "      c = s.charCodeAt(i);\n",
  "      if (c < 0x80){ out[p++] = c; }\n",
  "      else if (c < 0x800){\n",
  "        out[p++] = 0xC0 | (c >> 6); out[p++] = 0x80 | (c & 0x3F);\n",
  "      } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length &&\n",
  "                 (c2 = s.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){\n",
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
  "  }\n",
  "  function rzBytesToStr(bytes){\n",
  "    var out = '', p = 0, L = bytes.length, b, need, cp, minCp, k, cc, ok;\n",
  "    while (p < L){\n",
  "      b = bytes[p];\n",
  "      if (b < 0x80){ out += String.fromCharCode(b); p++; continue; }\n",
  "      need = 0; cp = 0; minCp = 0;\n",
  "      if (b >= 0xC2 && b <= 0xDF){ need = 1; cp = b & 0x1F; minCp = 0x80; }\n",
  "      else if (b >= 0xE0 && b <= 0xEF){ need = 2; cp = b & 0x0F; minCp = 0x800; }\n",
  "      else if (b >= 0xF0 && b <= 0xF4){ need = 3; cp = b & 0x07; minCp = 0x10000; }\n",
  "      else { out += '\\uFFFD'; p++; continue; }\n",
  "      if (p + need >= L){ out += '\\uFFFD'; p++; continue; }\n",
  "      ok = true;\n",
  "      for (k = 1; k <= need; k++){\n",
  "        cc = bytes[p + k];\n",
  "        if (cc < 0x80 || cc > 0xBF){ ok = false; break; }\n",
  "        cp = (cp << 6) | (cc & 0x3F);\n",
  "      }\n",
  "      if (!ok || cp < minCp || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF){\n",
  "        out += '\\uFFFD'; p++; continue;\n",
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
  "  }\n",
  "  function rzCollectParts(parts){\n",
  "    var chunks = [], total = 0, i, p, u8, k, out, pos = 0;\n",
  "    if (parts && typeof parts.length === 'number'){\n",
  "      for (i = 0; i < parts.length; i++){\n",
  "        p = parts[i];\n",
  "        if (p && p.__bytes){\n",
  "          u8 = p.__bytes;\n",
  "        } else if (p && p.__data !== undefined){\n",
  "          u8 = rzStrToBytes(p.__data);\n",
  "        } else if (win.ArrayBuffer && (p instanceof win.ArrayBuffer)){\n",
  "          u8 = new Uint8Array(p);\n",
  "        } else if (p && typeof p === 'object' && win.ArrayBuffer &&\n",
  "                   (p.buffer instanceof win.ArrayBuffer) &&\n",
  "                   typeof p.byteLength === 'number'){\n",
  "          u8 = new Uint8Array(p.buffer, p.byteOffset || 0, p.byteLength);\n",
  "        } else {\n",
  "          u8 = rzStrToBytes(p);\n",
  "        }\n",
  "        chunks.push(u8);\n",
  "        total += u8.length;\n",
  "      }\n",
  "    }\n",
  "    out = new Uint8Array(total);\n",
  "    for (i = 0; i < chunks.length; i++){\n",
  "      u8 = chunks[i];\n",
  "      for (k = 0; k < u8.length; k++) out[pos++] = u8[k];\n",
  "    }\n",
  "    return out;\n",
  "  }\n",
  "  if (win.Blob && win.Blob.prototype &&\n",
  "      typeof win.Blob.prototype.arrayBuffer !== 'function'){\n",
  "    win.Blob.prototype.arrayBuffer = function(){\n",
  "      var src = this.__bytes ? this.__bytes : rzStrToBytes(this.__data || '');\n",
  "      var copy = new Uint8Array(src.length), i;\n",
  "      for (i = 0; i < src.length; i++) copy[i] = src[i];\n",
  "      return win.Promise.resolve(copy.buffer);\n",
  "    };\n",
  "  }\n",
  "  function RZFile(fileBits, fileName, options){\n",
  "    if (arguments.length < 2){\n",
  "      throw new TypeError('File constructor requires at least 2 arguments');\n",
  "    }\n",
  "    var bytes = rzCollectParts(fileBits);\n",
  "    this.__bytes = bytes;\n",
  "    this.__data = rzBytesToStr(bytes);\n",
  "    this.size = bytes.length;\n",
  "    this.type = (options && options.type !== undefined) ? rzNormType(options.type) : '';\n",
  "    this.name = String(fileName);\n",
  "    if (options && options.lastModified !== undefined){\n",
  "      var lm = Number(options.lastModified);\n",
  "      this.lastModified = isNaN(lm) ? 0 : (lm < 0 ? Math.ceil(lm) : Math.floor(lm));\n",
  "    } else {\n",
  "      this.lastModified = Date.now ? Date.now() : (new Date()).getTime();\n",
  "    }\n",
  "    this.lastModifiedDate = new Date(this.lastModified);\n",
  "  }\n",
  "  function RZFileProto(){}\n",
  "  if (win.Blob && win.Blob.prototype) RZFileProto.prototype = win.Blob.prototype;\n",
  "  RZFile.prototype = new RZFileProto();\n",
  "  RZFile.prototype.constructor = RZFile;\n",
  "  RZFile.prototype.text = function(){\n",
  "    return win.Promise.resolve(rzBytesToStr(this.__bytes));\n",
  "  };\n",
  "  RZFile.prototype.arrayBuffer = function(){\n",
  "    var src = this.__bytes;\n",
  "    var copy = new Uint8Array(src.length), i;\n",
  "    for (i = 0; i < src.length; i++) copy[i] = src[i];\n",
  "    return win.Promise.resolve(copy.buffer);\n",
  "  };\n",
  "  RZFile.prototype.slice = function(start, end, contentType){\n",
  "    var src = this.__bytes, len = src.length;\n",
  "    var a = (start === undefined) ? 0 : Number(start);\n",
  "    var b = (end === undefined) ? len : Number(end);\n",
  "    if (isNaN(a)) a = 0;\n",
  "    if (isNaN(b)) b = len;\n",
  "    if (a < 0) a = len + a;\n",
  "    if (b < 0) b = len + b;\n",
  "    if (a < 0) a = 0;\n",
  "    if (b > len) b = len;\n",
  "    if (b < a) b = a;\n",
  "    var n = b - a, sub = new Uint8Array(n), i;\n",
  "    for (i = 0; i < n; i++) sub[i] = src[a + i];\n",
  "    var blob = new win.Blob([], { type: rzNormType(contentType) });\n",
  "    blob.__bytes = sub;\n",
  "    blob.__data = rzBytesToStr(sub);\n",
  "    blob.size = n;\n",
  "    return blob;\n",
  "  };\n",
  "  function RZFileList(items, token){\n",
  "    if (token !== rzInternal){\n",
  "      throw new TypeError('Illegal constructor');\n",
  "    }\n",
  "    var arr = items || [], i;\n",
  "    this.length = arr.length;\n",
  "    for (i = 0; i < arr.length; i++){\n",
  "      this[i] = arr[i];\n",
  "    }\n",
  "  }\n",
  "  RZFileList.prototype.item = function(index){\n",
  "    var idx = Number(index);\n",
  "    if (isNaN(idx) || idx < 0) return null;\n",
  "    idx = Math.floor(idx);\n",
  "    return idx < this.length ? this[idx] : null;\n",
  "  };\n",
  "  if (typeof Symbol !== 'undefined' && Symbol.iterator){\n",
  "    RZFileList.prototype[Symbol.iterator] = function(){\n",
  "      var list = this, i = 0;\n",
  "      return {\n",
  "        next: function(){\n",
  "          if (i < list.length){\n",
  "            var v = list.item(i);\n",
  "            i++;\n",
  "            return { value: v, done: false };\n",
  "          }\n",
  "          return { value: undefined, done: true };\n",
  "        }\n",
  "      };\n",
  "    };\n",
  "  }\n",
  "  win.File = RZFile;\n",
  "  win.FileList = RZFileList;\n",
  "  win.__rzCreateFileList = function(items){\n",
  "    return new RZFileList(items, rzInternal);\n",
  "  };\n",
  "})(this);\n"
};

static const char* const kRZFileShimGlobals[] = {
  "File",
  "FileList",
  nsnull
};

const RZShimDescriptor gRZFileShimDescriptor = {
  "rz-dom-file-shim",
  "rz-dom-file-shim.js",
  kRZFileShimChunks,
  NS_ARRAY_LENGTH(kRZFileShimChunks),
  kRZFileShimGlobals,
  NS_ARRAY_LENGTH(kRZFileShimGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

/* Eager entry point: install HTMLInputElement.prototype.files on a fresh
   window (called from RZInstallWindowShims on SetNewDocument). */
PRBool
RZInstallFileInputShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZFileShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZFileInputShimDescriptor);
}

/* Lazy entry point: install window.File and window.FileList on first access
   of either global.  Ensures Blob is installed first so File.prototype
   inherits from Blob.prototype cleanly without re-entrant shim execution. */
PRBool
RZInstallFileShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZFileShimPrefEnabled()) {
    return PR_FALSE;
  }
  RZInstallBlobShims(aWin, aGlobal);
  return RZRunShimDescriptor(aWin, aGlobal, &gRZFileShimDescriptor);
}
