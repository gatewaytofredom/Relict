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

/* RetroZilla (card 053, blob: URL work): Blob / FileReader /
   AbortController / AbortSignal window builtins, installed via
   JS_EvaluateScript.  Blob.text() returns a native Promise (the engine
   provides Promise since card 089); FileReader supports readAsText /
   readAsDataURL (fired asynchronously via setTimeout so the UI thread
   is not blocked). */

#include "nsDOMBlob.h"
#include "shims/nsRZShimRegistry.h"

class nsGlobalWindow;


/* RetroZilla (card 192): JS source chunks, each strictly under the
   VC6 2,048-byte single string literal limit (target <= 1,800 bytes). */
static const char* const kRZBlobShimsJSChunks[] = {
  "(function(){",
  "  var w = window;",
  "  if (!w || w.__rzBlobShimsInstalled) return;",
  "  w.__rzBlobShimsInstalled = true;",
  /* Blob */
  "  function RZBlob(parts, opts){",
  "    this.__data = '';",
  "    this.type = (opts && opts.type) ? String(opts.type) : '';",
  "    if (parts){",
  "      for (var i = 0; i < parts.length; i++){",
  "        var p = parts[i];",
  "        if (p == null) continue;",
  "        if (p.__data !== undefined) this.__data += p.__data;",
  "        else this.__data += String(p);",
  "      }",
  "    }",
  "    this.size = this.__data.length;",
  "  }",
  "  RZBlob.prototype.slice = function(start, end, type){",
  "    var s = this.__data;",
  "    var len = s.length;",
  "    var a = start === undefined ? 0 : start;",
  "    var b = end === undefined ? len : end;",
  "    if (a < 0) a = len + a;",
  "    if (b < 0) b = len + b;",
  "    if (a < 0) a = 0;",
  "    if (b > len) b = len;",
  "    if (b < a) b = a;",
  "    return new RZBlob([s.substring(a, b)], { type: type || '' });",
  "  };",
  "  RZBlob.prototype.text = function(){ return w.Promise.resolve(this.__data); };",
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
  "    var data = (blob && blob.__data !== undefined) ? blob.__data : String(blob);",
  "    this.__finish(data);",
  "  };",
  "  RZFileReader.prototype.readAsDataURL = function(blob){",
  "    var data = (blob && blob.__data !== undefined) ? blob.__data : String(blob);",
  "    var type = (blob && blob.type) ? blob.type : '';",
  "    var url = 'data:' + type + ';base64,' + w.btoa(data);",
  "    this.__finish(url);",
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
