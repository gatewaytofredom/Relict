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

/* RetroZilla (card 053): FormData window builtin.  Entries are stored in a
   JS array; __body() serializes multipart/form-data and __contentType()
   returns the matching Content-Type.  nsXMLHttpRequest::Send() detects the
   __rzFormData marker and calls these. */

#include "nsDOMFormData.h"
#include "shims/nsRZShimRegistry.h"

class nsGlobalWindow;


/* RetroZilla (card 192): JS source chunks, each strictly under the
   VC6 2,048-byte single string literal limit (target <= 1,800 bytes). */
static const char* const kRZFormDataShimJSChunks[] = {
  "(function(){",
  "  var w = window;",
  "  if (!w || w.__rzFormDataInstalled) return;",
  "  w.__rzFormDataInstalled = true;",
  "  function isBlobLike(v){",
  "    return v && typeof v === 'object' &&",
  "      ((w.Blob && (v instanceof w.Blob)) ||",
  "       (w.File && (v instanceof w.File)) ||",
  "       v.__data !== undefined || v.__bytes !== undefined);",
  "  }",
  "  function makeEntry(name, value, filename){",
  "    var n = String(name);",
  "    if (isBlobLike(value)){",
  "      var fn = filename !== undefined ? String(filename)",
  "        : (typeof value.name === 'string' ? value.name : 'blob');",
  "      return { name: n, value: value, filename: fn, isFile: true };",
  "    }",
  "    return { name: n, value: String(value), filename: undefined, isFile: false };",
  "  }",
  "  function RZFormData(form){",
  "    this.__rzFormData = true;",
  "    this.__entries = [];",
  "    this.__boundary = '----RetroZillaFormBoundary' + Math.floor(Math.random() * 1000000000);",
  "    if (form && form.elements){",
  "      for (var i = 0; i < form.elements.length; i++){",
  "        var el = form.elements[i];",
  "        if (!el || !el.name || el.disabled) continue;",
  "        var t = el.type ? String(el.type).toLowerCase() : '';",
  "        if ((t === 'checkbox' || t === 'radio') && !el.checked) continue;",
  "        if (t === 'submit' || t === 'button' || t === 'reset' || t === 'image') continue;",
  "        if (t === 'file'){",
  "          if (el.files && el.files.length){",
  "            for (var j = 0; j < el.files.length; j++){",
  "              this.append(el.name, el.files[j]);",
  "            }",
  "          }",
  "        } else {",
  "          this.append(el.name, el.value !== undefined ? el.value : '');",
  "        }",
  "      }",
  "    }",
  "  }",
  "  RZFormData.prototype.append = function(name, value, filename){",
  "    this.__entries.push(makeEntry(name, value, filename));",
  "  };",
  "  RZFormData.prototype['delete'] = function(name){",
  "    var key = String(name);",
  "    var out = [];",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      if (this.__entries[i].name !== key) out.push(this.__entries[i]);",
  "    }",
  "    this.__entries = out;",
  "  };",
  "  RZFormData.prototype.get = function(name){",
  "    var key = String(name);",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      if (this.__entries[i].name === key) return this.__entries[i].value;",
  "    }",
  "    return null;",
  "  };",
  "  RZFormData.prototype.getAll = function(name){",
  "    var key = String(name);",
  "    var out = [];",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      if (this.__entries[i].name === key) out.push(this.__entries[i].value);",
  "    }",
  "    return out;",
  "  };",
  "  RZFormData.prototype.has = function(name){",
  "    var key = String(name);",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      if (this.__entries[i].name === key) return true;",
  "    }",
  "    return false;",
  "  };",
  "  RZFormData.prototype['set'] = function(name, value, filename){",
  "    var entry = makeEntry(name, value, filename);",
  "    var out = [];",
  "    var replaced = false;",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      if (this.__entries[i].name === entry.name){",
  "        if (!replaced){",
  "          out.push(entry);",
  "          replaced = true;",
  "        }",
  "      } else {",
  "        out.push(this.__entries[i]);",
  "      }",
  "    }",
  "    if (!replaced) out.push(entry);",
  "    this.__entries = out;",
  "  };",
  "  function makeIterator(self, kind){",
  "    var idx = 0;",
  "    var it = {",
  "      next: function(){",
  "        if (idx >= self.__entries.length) return { value: undefined, done: true };",
  "        var e = self.__entries[idx++];",
  "        var val = kind === 0 ? e.name : (kind === 1 ? e.value : [e.name, e.value]);",
  "        return { value: val, done: false };",
  "      }",
  "    };",
  "    if (typeof w.Symbol !== 'undefined' && w.Symbol.iterator){",
  "      it[w.Symbol.iterator] = function(){ return it; };",
  "    }",
  "    return it;",
  "  }",
  "  RZFormData.prototype.keys = function(){ return makeIterator(this, 0); };",
  "  RZFormData.prototype.values = function(){ return makeIterator(this, 1); };",
  "  RZFormData.prototype.entries = function(){ return makeIterator(this, 2); };",
  "  if (typeof w.Symbol !== 'undefined' && w.Symbol.iterator){",
  "    RZFormData.prototype[w.Symbol.iterator] = RZFormData.prototype.entries;",
  "  }",
  "  RZFormData.prototype.forEach = function(cb, thisArg){",
  "    if (typeof cb !== 'function') throw new TypeError('FormData.forEach callback is not a function');",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      var e = this.__entries[i];",
  "      cb.call(thisArg, e.value, e.name, this);",
  "    }",
  "  };",
  "  RZFormData.prototype.__body = function(){",
  "    var b = this.__boundary;",
  "    var body = '';",
  "    for (var i = 0; i < this.__entries.length; i++){",
  "      var e = this.__entries[i];",
  "      var v = (e.value && e.value.__data !== undefined) ? e.value.__data : String(e.value);",
  "      body += '--' + b + '\\r\\n';",
  "      body += 'Content-Disposition: form-data; name=\"' + e.name + '\"';",
  "      if (e.filename !== undefined) body += '; filename=\"' + e.filename + '\"';",
  "      body += '\\r\\n';",
  "      if (e.isFile && e.value && e.value.type){",
  "        body += 'Content-Type: ' + e.value.type + '\\r\\n';",
  "      }",
  "      body += '\\r\\n';",
  "      body += v + '\\r\\n';",
  "    }",
  "    body += '--' + b + '--\\r\\n';",
  "    return body;",
  "  };",
  "  RZFormData.prototype.__contentType = function(){",
  "    return 'multipart/form-data; boundary=' + this.__boundary;",
  "  };",
  "  w.FormData = RZFormData;",
  "})();",
};

static const char* const kRZFormDataShimDGlobals[] = {
  "FormData",
  nsnull
};

const RZShimDescriptor gRZFormDataShimDescriptor = {
  "rz-dom-formdata-shim",
  "rz-dom-formdata-shim",
  kRZFormDataShimJSChunks,
  NS_ARRAY_LENGTH(kRZFormDataShimJSChunks),
  kRZFormDataShimDGlobals,
  NS_ARRAY_LENGTH(kRZFormDataShimDGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

PRBool
RZInstallFormDataShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  return RZRunShimDescriptor(aWin, aGlobal, &gRZFormDataShimDescriptor);
}
