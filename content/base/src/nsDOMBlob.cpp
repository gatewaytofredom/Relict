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

/* RetroZilla: Blob / FileReader / AbortController / AbortSignal window
   builtins, installed via JS_EvaluateScript.  Blob supports binary
   BufferSource parts, slice(), text(), and arrayBuffer() returning
   native Promises; FileReader supports readAsText / readAsDataURL /
   readAsArrayBuffer (fired asynchronously via setTimeout). */

#include "nsDOMBlob.h"
#include "shims/nsRZShimRegistry.h"

class nsGlobalWindow;


/* JS source chunks, each strictly under the VC6 2,048-byte single
   string literal limit (target <= 1,800 bytes). */
static const char* const kRZBlobShimsJSChunks[] = {
  "(function(){",
  "  var w = window;",
  "  if (!w || w.__rzBlobShimsInstalled) return;",
  "  w.__rzBlobShimsInstalled = true;",
  /* UTF-8 & BlobPart helpers */
  "  function normType(t){",
  "    if (t === undefined || t === null) return '';",
  "    var s = String(t), i, c;",
  "    for (i = 0; i < s.length; i++){",
  "      c = s.charCodeAt(i);",
  "      if (c < 0x20 || c > 0x7E) return '';",
  "    }",
  "    return s.toLowerCase();",
  "  }",
  "  function strToBytes(str){",
  "    var s = String(str), n = 0, p = 0, i, c, c2, cp;",
  "    for (i = 0; i < s.length; i++){",
  "      c = s.charCodeAt(i);",
  "      if (c < 0x80) n += 1;",
  "      else if (c < 0x800) n += 2;",
  "      else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length &&",
  "               (c2 = s.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){ n += 4; i++; }",
  "      else n += 3;",
  "    }",
  "    var out = new w.Uint8Array(n);",
  "    for (i = 0; i < s.length; i++){",
  "      c = s.charCodeAt(i);",
  "      if (c < 0x80){ out[p++] = c; }",
  "      else if (c < 0x800){",
  "        out[p++] = 0xC0 | (c >> 6); out[p++] = 0x80 | (c & 0x3F);",
  "      } else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length &&",
  "                 (c2 = s.charCodeAt(i + 1)) >= 0xDC00 && c2 <= 0xDFFF){",
  "        cp = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00);",
  "        out[p++] = 0xF0 | (cp >> 18);",
  "        out[p++] = 0x80 | ((cp >> 12) & 0x3F);",
  "        out[p++] = 0x80 | ((cp >> 6) & 0x3F);",
  "        out[p++] = 0x80 | (cp & 0x3F);",
  "        i++;",
  "      } else if (c >= 0xD800 && c <= 0xDFFF){",
  "        out[p++] = 0xEF; out[p++] = 0xBF; out[p++] = 0xBD;",
  "      } else {",
  "        out[p++] = 0xE0 | (c >> 12);",
  "        out[p++] = 0x80 | ((c >> 6) & 0x3F);",
  "        out[p++] = 0x80 | (c & 0x3F);",
  "      }",
  "    }",
  "    return out;",
  "  }",
  "  function bytesToStr(bytes){",
  "    var out = '', p = 0, L = bytes.length, b, need, cp, minCp, k, cc, ok;",
  "    while (p < L){",
  "      b = bytes[p];",
  "      if (b < 0x80){ out += String.fromCharCode(b); p++; continue; }",
  "      need = 0; cp = 0; minCp = 0;",
  "      if (b >= 0xC2 && b <= 0xDF){ need = 1; cp = b & 0x1F; minCp = 0x80; }",
  "      else if (b >= 0xE0 && b <= 0xEF){ need = 2; cp = b & 0x0F; minCp = 0x800; }",
  "      else if (b >= 0xF0 && b <= 0xF4){ need = 3; cp = b & 0x07; minCp = 0x10000; }",
  "      else { out += '\\uFFFD'; p++; continue; }",
  "      if (p + need >= L){ out += '\\uFFFD'; p++; continue; }",
  "      ok = true;",
  "      for (k = 1; k <= need; k++){",
  "        cc = bytes[p + k];",
  "        if (cc < 0x80 || cc > 0xBF){ ok = false; break; }",
  "        cp = (cp << 6) | (cc & 0x3F);",
  "      }",
  "      if (!ok || cp < minCp || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF){",
  "        out += '\\uFFFD'; p++; continue;",
  "      }",
  "      if (cp > 0xFFFF){",
  "        cp -= 0x10000;",
  "        out += String.fromCharCode(0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));",
  "      } else {",
  "        out += String.fromCharCode(cp);",
  "      }",
  "      p += need + 1;",
  "    }",
  "    return out;",
  "  }",
  "  function collectParts(parts){",
  "    var chunks = [], total = 0, i, p, u8, k, out, pos = 0;",
  "    if (parts && typeof parts.length === 'number'){",
  "      for (i = 0; i < parts.length; i++){",
  "        p = parts[i];",
  "        if (p && typeof p === 'object'){",
  "          if (p.__bytes){",
  "            u8 = p.__bytes;",
  "          } else if (p.__data !== undefined){",
  "            u8 = strToBytes(p.__data);",
  "          } else if (w.ArrayBuffer && (p instanceof w.ArrayBuffer)){",
  "            u8 = new w.Uint8Array(p);",
  "          } else if (w.ArrayBuffer && p.buffer &&",
  "                     ((p.buffer instanceof w.ArrayBuffer) ||",
  "                      typeof p.buffer.byteLength === 'number') &&",
  "                     typeof p.byteLength === 'number'){",
  "            u8 = new w.Uint8Array(p.buffer, p.byteOffset || 0, p.byteLength);",
  "          } else {",
  "            u8 = strToBytes(p);",
  "          }",
  "        } else {",
  "          u8 = strToBytes(p);",
  "        }",
  "        chunks.push(u8);",
  "        total += u8.length;",
  "      }",
  "    }",
  "    out = new w.Uint8Array(total);",
  "    for (i = 0; i < chunks.length; i++){",
  "      u8 = chunks[i];",
  "      for (k = 0; k < u8.length; k++) out[pos++] = u8[k];",
  "    }",
  "    return out;",
  "  }",
  "  function blobBytes(blob){",
  "    if (blob && blob.__bytes) return blob.__bytes;",
  "    if (blob && blob.__data !== undefined) return strToBytes(blob.__data);",
  "    return strToBytes(blob == null ? '' : String(blob));",
  "  }",
  /* Blob */
  "  function RZBlob(parts, opts){",
  "    var bytes = collectParts(parts);",
  "    this.__bytes = bytes;",
  "    this.__data = bytesToStr(bytes);",
  "    this.type = (opts && opts.type !== undefined && opts.type !== null) ? normType(opts.type) : '';",
  "    this.size = bytes.length;",
  "  }",
  "  RZBlob.prototype.slice = function(start, end, type){",
  "    var src = blobBytes(this);",
  "    var len = src.length;",
  "    var a = (start === undefined) ? 0 : Number(start);",
  "    var b = (end === undefined) ? len : Number(end);",
  "    if (isNaN(a)) a = 0;",
  "    if (isNaN(b)) b = len;",
  "    if (a < 0) a = len + a;",
  "    if (b < 0) b = len + b;",
  "    if (a < 0) a = 0;",
  "    if (b > len) b = len;",
  "    if (b < a) b = a;",
  "    var n = b - a;",
  "    var sub = new w.Uint8Array(n);",
  "    for (var i = 0; i < n; i++) sub[i] = src[a + i];",
  "    var out = new RZBlob([], { type: normType(type) });",
  "    out.__bytes = sub;",
  "    out.__data = bytesToStr(sub);",
  "    out.size = n;",
  "    return out;",
  "  };",
  "  RZBlob.prototype.text = function(){",
  "    var s = this.__bytes ? bytesToStr(this.__bytes) : (this.__data || '');",
  "    return w.Promise.resolve(s);",
  "  };",
  "  RZBlob.prototype.arrayBuffer = function(){",
  "    var src = blobBytes(this);",
  "    var copy = new w.Uint8Array(src.length);",
  "    for (var i = 0; i < src.length; i++) copy[i] = src[i];",
  "    return w.Promise.resolve(copy.buffer);",
  "  };",
  "  w.Blob = RZBlob;",
  /* used by XMLHttpRequest responseType='blob' to build a Blob from a string */
  "  w.__rzBlobFromString = function(s, type){ return new RZBlob([s], { type: type || '' }); };",
  /* FileReader (async via setTimeout) */
  "  function RZFileReader(){",
  "    this.result = null;",
  "    this.error = null;",
  "    this.onload = null;",
  "    this.onerror = null;",
  "    this.onloadend = null;",
  "  }",
  "  RZFileReader.prototype.__finish = function(result){",
  "    var self = this;",
  "    self.result = result;",
  "    w.setTimeout(function(){",
  "      if (self.onload) self.onload({ target: self });",
  "      if (self.onloadend) self.onloadend({ target: self });",
  "    }, 0);",
  "  };",
  "  RZFileReader.prototype.readAsText = function(blob){",
  "    var data = (blob && blob.__bytes) ? bytesToStr(blob.__bytes)",
  "             : ((blob && blob.__data !== undefined) ? blob.__data : String(blob));",
  "    this.__finish(data);",
  "  };",
  "  RZFileReader.prototype.readAsDataURL = function(blob){",
  "    var bytes = blobBytes(blob);",
  "    var bin = '';",
  "    for (var i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);",
  "    var type = (blob && blob.type) ? blob.type : '';",
  "    var url = 'data:' + type + ';base64,' + w.btoa(bin);",
  "    this.__finish(url);",
  "  };",
  "  RZFileReader.prototype.readAsArrayBuffer = function(blob){",
  "    var src = blobBytes(blob);",
  "    var copy = new w.Uint8Array(src.length);",
  "    for (var i = 0; i < src.length; i++) copy[i] = src[i];",
  "    this.__finish(copy.buffer);",
  "  };",
  "  w.FileReader = RZFileReader;",
  /* AbortController / AbortSignal */
  "  function RZAbortSignal(){",
  "    this.aborted = false;",
  "    this.onabort = null;",
  "    this.__listeners = [];",
  "  }",
  "  RZAbortSignal.prototype.addEventListener = function(type, fn){",
  "    if (type == 'abort') this.__listeners.push(fn);",
  "  };",
  "  RZAbortSignal.prototype.removeEventListener = function(type, fn){",
  "    if (type != 'abort') return;",
  "    for (var i = 0; i < this.__listeners.length; i++){",
  "      if (this.__listeners[i] === fn) this.__listeners.splice(i, 1);",
  "    }",
  "  };",
  "  RZAbortSignal.prototype.__fire = function(){",
  "    var self = this;",
  "    if (self.onabort) self.onabort({ target: self });",
  "    for (var i = 0; i < self.__listeners.length; i++){",
  "      self.__listeners[i].call(self, { target: self });",
  "    }",
  "    if (self.__xhrs){",
  "      for (var j = 0; j < self.__xhrs.length; j++){",
  "        try { self.__xhrs[j].abort(); } catch (ex) {}",
  "      }",
  "    }",
  "  };",
  "  function RZAbortController(){",
  "    this.signal = new RZAbortSignal();",
  "  }",
  "  RZAbortController.prototype.abort = function(){",
  "    if (!this.signal.aborted){",
  "      this.signal.aborted = true;",
  "      this.signal.__fire();",
  "    }",
  "  };",
  "  w.AbortController = RZAbortController;",
  "  w.AbortSignal = RZAbortSignal;",
  /* wrap XMLHttpRequest so xhr.signal = signal cancels the request on abort */
  "  if (w.XMLHttpRequest && !w.__rzXHRWrapped){",
  "    w.__rzXHRWrapped = true;",
  "    var RZXHR = w.XMLHttpRequest;",
  "    w.XMLHttpRequest = function(){",
  "      var x = new RZXHR();",
  "      x.__defineSetter__('signal', function(sig){",
  "        if (sig && sig.__xhrs) sig.__xhrs.push(x);",
  "        x.__signal = sig;",
  "      });",
  "      x.__defineGetter__('signal', function(){ return x.__signal; });",
  /* XHR Level 2: upgrade response per responseType (json -> parsed
     object, blob -> Blob).  The native getter returns the response
     text for these types because this engine cannot pass arbitrary JS
     objects through nsIVariant to content. */
  "      try {",
  "        var origResponse = x.__lookupGetter__('response');",
  "        if (origResponse) {",
  "          x.__defineGetter__('response', function(){",
  "            var rt = x.responseType;",
  "            var v = origResponse.call(x);",
  "            if (rt == 'json') {",
  "              if (typeof v == 'string') {",
  "                try { return JSON.parse(v); } catch (e) { return null; }",
  "              }",
  "              return v;",
  "            }",
  "            if (rt == 'blob') {",
  "              if (v && typeof v == 'object' && v.__data !== undefined) return v;",
  "              var ct = '';",
  "              try { ct = x.getResponseHeader('Content-Type') || ''; } catch (e) {}",
  "              return w.__rzBlobFromString(typeof v == 'string' ? v : '', ct);",
  "            }",
  "            return v;",
  "          });",
  "        }",
  "      } catch (e) {}",
  "      return x;",
  "    };",
  "    w.XMLHttpRequest.prototype = RZXHR.prototype;",
  "  }",
  "})();",
};

static const char* const kRZBlobShimDGlobals[] = {
  "Blob",
  "FileReader",
  "AbortController",
  "AbortSignal",
  nsnull
};

const RZShimDescriptor gRZBlobShimDescriptor = {
  "rz-dom-blob-shims",
  "rz-dom-blob-shims",
  kRZBlobShimsJSChunks,
  NS_ARRAY_LENGTH(kRZBlobShimsJSChunks),
  kRZBlobShimDGlobals,
  NS_ARRAY_LENGTH(kRZBlobShimDGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

PRBool
RZInstallBlobShims(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  return RZRunShimDescriptor(aWin, aGlobal, &gRZBlobShimDescriptor);
}
