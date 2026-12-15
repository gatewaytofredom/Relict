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

/* RetroZilla (card 061): fetch() implemented in JS over XMLHttpRequest, with
   Headers / Request / Response classes, a minimal Promise implementation,
   and a CORS OPTIONS preflight for cross-origin non-simple requests. */

#include "nsDOMFetchTypes.h"
#include "shims/nsRZShimRegistry.h"

class nsGlobalWindow;


/* RetroZilla (card 192): JS source chunks, each strictly under the
   VC6 2,048-byte single string literal limit (target <= 1,800 bytes). */
static const char* const kRZFetchShimsJSChunks[] = {
  "(function(){",
  "  var w = window;",
  "  if (!w || w.__rzFetchInstalled) return;",
  "  w.__rzFetchInstalled = true;",
  /* --- minimal Promise (setTimeout-based async) --- */
  "  function RZPromise(exec){",
  "    this.__state = 0; this.__value = undefined;",
  "    this.__thens = []; this.__catches = [];",
  "    var self = this;",
  "    function resolve(v){",
  "      if (self.__state) return;",
  "      if (v && typeof v.then === 'function'){",
  "        v.then(function(v2){ resolve(v2); }, function(e){ reject(e); });",
  "        return;",
  "      }",
  "      self.__state = 1; self.__value = v;",
  "      w.setTimeout(function(){ self.__flush(); }, 0);",
  "    }",
  "    function reject(e){",
  "      if (self.__state) return;",
  "      self.__state = 2; self.__value = e;",
  "      w.setTimeout(function(){ self.__flush(); }, 0);",
  "    }",
  "    try { exec(resolve, reject); } catch (ex) { reject(ex); }",
  "  }",
  "  RZPromise.prototype.__flush = function(){",
  "    var i, cbs = this.__state == 1 ? this.__thens : this.__catches;",
  "    var v = this.__value;",
  "    for (i = 0; i < cbs.length; i++){",
  "      try { cbs[i](v); } catch (ex) {}",
  "    }",
  "    this.__thens = []; this.__catches = [];",
  "  };",
  "  RZPromise.prototype.then = function(onOk, onErr){",
  "    var self = this;",
  "    return new RZPromise(function(res, rej){",
  "      var ok = function(v){",
  "        try { res(onOk ? onOk(v) : v); } catch (ex) { rej(ex); }",
  "      };",
  "      var err = function(e){",
  "        try { if (onErr) res(onErr(e)); else rej(e); } catch (ex2) { rej(ex2); }",
  "      };",
  "      if (self.__state == 1) w.setTimeout(function(){ ok(self.__value); }, 0);",
  "      else if (self.__state == 2) w.setTimeout(function(){ err(self.__value); }, 0);",
  "      else { self.__thens.push(ok); self.__catches.push(err); }",
  "    });",
  "  };",
  "  RZPromise.prototype['catch'] = function(onErr){ return this.then(null, onErr); };",
  "  RZPromise.resolve = function(v){ return new RZPromise(function(res){ res(v); }); };",
  "  RZPromise.reject = function(e){ return new RZPromise(function(res, rej){ rej(e); }); };",
  "  if (typeof w.Promise !== 'function') w.Promise = RZPromise; else RZPromise = w.Promise;",
  /* --- Headers --- */
  "  function RZHeaders(init){",
  "    this.__map = {};",
  "    if (init){",
  "      if (init.__isHeaders) { var k; for (k in init.__map) this.__map[k.toLowerCase()] = init.__map[k]; }",
  "      else if (typeof init.length == 'number'){",
  "        for (var i = 0; i < init.length; i++) this.append(init[i][0], init[i][1]);",
  "      } else { var k2; for (k2 in init) this.append(k2, init[k2]); }",
  "    }",
  "  }",
  "  RZHeaders.prototype.__isHeaders = true;",
  "  RZHeaders.prototype.append = function(n, v){",
  "    var key = String(n).toLowerCase();",
  "    if (this.__map[key]) this.__map[key] += ', ' + v;",
  "    else this.__map[key] = String(v);",
  "  };",
  "  RZHeaders.prototype.get = function(n){ var v = this.__map[String(n).toLowerCase()]; return v === undefined ? null : v; };",
  "  RZHeaders.prototype.has = function(n){ return this.__map[String(n).toLowerCase()] !== undefined; };",
  "  RZHeaders.prototype['set'] = function(n, v){ this.__map[String(n).toLowerCase()] = String(v); };",
  "  RZHeaders.prototype['delete'] = function(n){ delete this.__map[String(n).toLowerCase()]; };",
  "  RZHeaders.prototype.forEach = function(cb){",
  "    for (var k in this.__map) cb(this.__map[k], k);",
  "  };",
  "  w.Headers = RZHeaders;",
  /* --- Request --- */
  "  function RZRequest(input, init){",
  "    init = init || {};",
  "    this.url = (input && input.url) ? input.url : String(input);",
  "    this.method = String(init.method || (input && input.method) || 'GET').toUpperCase();",
  "    this.headers = new RZHeaders(init.headers || (input && input.headers));",
  "    this.body = init.body !== undefined ? init.body : (input && input.body) || null;",
  "    this.__signal = init.signal || (input && input.signal) || null;",
  "    this.signal = this.__signal;",
  "  }",
  "  w.Request = RZRequest;",
  /* --- Response --- */
  "  function RZResponse(body, init){",
  "    init = init || {};",
  "    this.__body = body === undefined || body === null ? '' :",
  "      (body.__data !== undefined ? body.__data : String(body));",
  "    this.status = init.status === undefined ? 200 : init.status;",
  "    this.statusText = init.statusText || '';",
  "    this.headers = new RZHeaders(init.headers);",
  "    this.ok = this.status >= 200 && this.status < 300;",
  "    this.url = init.url || '';",
  "  }",
  "  RZResponse.prototype.text = function(){ return RZPromise.resolve(this.__body); };",
  "  RZResponse.prototype.json = function(){",
  "    var s = this.__body;",
  "    return new RZPromise(function(res, rej){",
  "      try { res(JSON.parse(s)); } catch (ex) { rej(ex); }",
  "    });",
  "  };",
  "  w.Response = RZResponse;",
  /* --- fetch --- */
  "  var SIMPLE_METHODS = { GET: 1, HEAD: 1, POST: 1 };",
  "  function RZIsCrossOrigin(url){",
  "    try {",
  "      var u = new URL(url, w.location.href);",
  "      var loc = new URL(w.location.href);",
  "      return u.host != loc.host;",
  "    } catch (ex) { return false; }",
  "  }",
  "  function RZAbortError(){",
  "    var e = new Error('The operation was aborted.');",
  "    e.name = 'AbortError';",
  "    return e;",
  "  }",
  "  function RZAbortReason(signal){",
  "    return (signal && typeof signal.reason !== 'undefined') ? signal.reason : RZAbortError();",
  "  }",
  "  function RZDoXHR(method, url, headers, body, signal, setXhr, resolve, reject){",
  "    var xhr = new w.XMLHttpRequest();",
  "    if (setXhr) setXhr(xhr);",
  "    if (signal) signal.__xhrs = signal.__xhrs || [], signal.__xhrs.push(xhr);",
  "    try { xhr.open(method, url, true); } catch (ex) { reject(ex); return; }",
  "    headers.forEach(function(v, k){ try { xhr.setRequestHeader(k, v); } catch (ex) {} });",
  "    xhr.onload = function(){",
  "      if (signal && signal.aborted){ reject(RZAbortReason(signal)); return; }",
  "      var hdrs = {};",
  "      try {",
  "        var all = xhr.getAllResponseHeaders();",
  "        if (all){",
  "          var lines = all.split('\\n');",
  "          for (var i = 0; i < lines.length; i++){",
  "            var c = lines[i].indexOf(':');",
  "            if (c > 0) hdrs[lines[i].substring(0, c).replace(/^\\s+|\\s+$/g, '')] = lines[i].substring(c + 1).replace(/^\\s+|\\s+$/g, '');",
  "          }",
  "        }",
  "      } catch (ex) {}",
  "      resolve(new RZResponse(xhr.responseText, {",
  "        status: xhr.status, statusText: xhr.statusText,",
  "        headers: hdrs, url: url }));",
  "    };",
  "    xhr.onerror = function(){",
  "      if (signal && signal.aborted){ reject(RZAbortReason(signal)); return; }",
  "      reject(new TypeError('Failed to fetch'));",
  "    };",
  "    xhr.onabort = function(){",
  "      reject(RZAbortReason(signal));",
  "    };",
  "    xhr.onreadystatechange = function(){",
  "      if (xhr.readyState != 4) return;",
  "      if (signal && signal.aborted){",
  "        reject(RZAbortReason(signal));",
  "        return;",
  "      }",
  "      if (xhr.status === 0 && !/^file:/i.test(url)){",
  "        reject(new TypeError('Failed to fetch'));",
  "      }",
  "    };",
  "    try { xhr.send(body); } catch (ex) { reject(ex); }",
  "  }",
  "  w.fetch = function(input, init){",
  "    var req = (input && input.url !== undefined && typeof input != 'string') ? input : new RZRequest(input, init);",
  "    init = init || {};",
  "    var method = String(init.method || req.method || 'GET').toUpperCase();",
  "    var headers = new RZHeaders(init.headers || req.headers);",
  "    var url = req.url;",
  "    var signal = init.signal || req.__signal || null;",
  "    if (signal && signal.aborted){",
  "      return RZPromise.reject(RZAbortReason(signal));",
  "    }",
  "    return new RZPromise(function(resolve, reject){",
  "      var settled = false;",
  "      var activeXhr = null;",
  "      var onAbort = null;",
  "      function cleanup(){",
  "        if (signal && onAbort && typeof signal.removeEventListener === 'function'){",
  "          signal.removeEventListener('abort', onAbort);",
  "        }",
  "        onAbort = null;",
  "        activeXhr = null;",
  "      }",
  "      function finishResolve(val){",
  "        if (settled) return;",
  "        settled = true;",
  "        cleanup();",
  "        resolve(val);",
  "      }",
  "      function finishReject(err){",
  "        if (settled) return;",
  "        settled = true;",
  "        cleanup();",
  "        reject(err);",
  "      }",
  "      if (signal){",
  "        onAbort = function(){",
  "          var x = activeXhr;",
  "          activeXhr = null;",
  "          onAbort = null;",
  "          if (x){ try { x.abort(); } catch (ex) {} }",
  "          finishReject(RZAbortReason(signal));",
  "        };",
  "        if (typeof signal.addEventListener === 'function'){",
  "          signal.addEventListener('abort', onAbort);",
  "        }",
  "      }",
  "      var doSend = function(){",
  "        if (settled) return;",
  "        if (signal && signal.aborted){",
  "          finishReject(RZAbortReason(signal));",
  "          return;",
  "        }",
  "        RZDoXHR(method, url, headers, req.body, signal,",
  "                function(x){ activeXhr = x; }, finishResolve, finishReject);",
  "      };",
  "      if (RZIsCrossOrigin(url) && !SIMPLE_METHODS[method]){",
  "        /* CORS preflight */",
  "        var p = new w.XMLHttpRequest();",
  "        activeXhr = p;",
  "        try {",
  "          p.open('OPTIONS', url, true);",
  "          p.setRequestHeader('Access-Control-Request-Method', method);",
  "          headers.forEach(function(v, k){ p.setRequestHeader('Access-Control-Request-Headers', k); });",
  "          p.onreadystatechange = function(){",
  "            if (p.readyState != 4 || settled) return;",
  "            if (signal && signal.aborted){ finishReject(RZAbortReason(signal)); return; }",
  "            if (p.status >= 200 && p.status < 300) doSend();",
  "            else finishReject(new TypeError('CORS preflight failed: ' + p.status));",
  "          };",
  "          p.onerror = function(){ finishReject(new TypeError('CORS preflight network error')); };",
  "          p.send(null);",
  "        } catch (ex) { finishReject(ex); }",
  "      } else {",
  "        doSend();",
  "      }",
  "    });",
  "  };",
  "})();",
};

static const char* const kRZFetchShimDGlobals[] = {
  "fetch",
  "Headers",
  "Request",
  "Response",
  nsnull
};

const RZShimDescriptor gRZFetchShimDescriptor = {
  "rz-net-fetch-shims",
  "rz-net-fetch-shims",
  kRZFetchShimsJSChunks,
  NS_ARRAY_LENGTH(kRZFetchShimsJSChunks),
  kRZFetchShimDGlobals,
  NS_ARRAY_LENGTH(kRZFetchShimDGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

PRBool
RZInstallFetchShims(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  return RZRunShimDescriptor(aWin, aGlobal, &gRZFetchShimDescriptor);
}
