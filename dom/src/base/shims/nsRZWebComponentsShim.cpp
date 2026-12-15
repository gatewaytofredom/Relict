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
#include "nsIScriptContext.h"
#include "nsString.h"

extern PRBool RZ_InstallShadowDOM(JSContext* cx, JSObject* aGlobal);

/* RetroZilla (card 091, thinned card 204): Custom Elements registry wrapper.
   ShadowRoot, attachShadow, and CSS scoping are native in C++
   (nsGenericElement + nsStyleSet + nsCSSStyleSheet).
   Each literal chunk is strictly under the VC6 2,048-byte limit. */
static const char* const kWebComponentsShimChunks[] = {
  "(function(win) {\n",
  "  if (win.__rzWebComponentsInstalled) return;\n",
  "  win.__rzWebComponentsInstalled = true;\n",
  "  var registry = {};\n",
  "  var pending = {};\n",
  "  var reserved = {\n",
  "    'annotation-xml': 1, 'color-profile': 1, 'font-face': 1,\n",
  "    'font-face-src': 1, 'font-face-uri': 1, 'font-face-format': 1,\n",
  "    'font-face-name': 1, 'missing-glyph': 1\n",
  "  };\n",
  "  function isArr(v) {\n",
  "    return Object.prototype.toString.call(v) === '[object Array]';\n",
  "  }\n",
  "  function validateName(name) {\n",
  "    if (typeof name !== 'string' || name.indexOf('-') <= 0 ||\n",
  "        name.toLowerCase() !== name || reserved[name]) {\n",
  "      throw new Error('Invalid custom element name: ' + name);\n",
  "    }\n",
  "  }\n",
  "  function isNativeProto(obj) {\n",
  "    if (!obj || obj === Object.prototype) return true;\n",
  "    if (win.HTMLElement && obj === win.HTMLElement.prototype) return true;\n",
  "    if (win.Element && obj === win.Element.prototype) return true;\n",
  "    if (win.Node && obj === win.Node.prototype) return true;\n",
  "    return Object.prototype.toString.call(obj) !== '[object Object]';\n",
  "  }\n",
  "  function copyProto(el, ctor) {\n",
  "    var cur = ctor.prototype;\n",
  "    while (cur && !isNativeProto(cur)) {\n",
  "      for (var k in cur) {\n",
  "        if (k === 'constructor') continue;\n",
  "        if (!Object.prototype.hasOwnProperty.call(cur, k)) continue;\n",
  "        try {\n",
  "          if (Object.prototype.hasOwnProperty.call(el, k)) continue;\n",
  "          var g = cur.__lookupGetter__ ? cur.__lookupGetter__(k) : null;\n",
  "          var s = cur.__lookupSetter__ ? cur.__lookupSetter__(k) : null;\n",
  "          if (g || s) {\n",
  "            if (g && el.__defineGetter__) el.__defineGetter__(k, g);\n",
  "            if (s && el.__defineSetter__) el.__defineSetter__(k, s);\n",
  "          } else {\n",
  "            el[k] = cur[k];\n",
  "          }\n",
  "        } catch (e) {}\n",
  "      }\n",
  "      cur = cur.__proto__;\n",
  "    }\n",
  "  }\n",
  "  function hookAttrs(el) {\n",
  "    if (el.__rzAttrWrapped) return;\n",
  "    el.__rzAttrWrapped = true;\n",
  "    if (typeof el.setAttribute === 'function') {\n",
  "      var origSet = el.setAttribute;\n",
  "      el.setAttribute = function(name, value) {\n",
  "        var attrName = String(name).toLowerCase();\n",
  "        var hadOld = this.hasAttribute ? this.hasAttribute(attrName) : false;\n",
  "        var oldVal = (hadOld && this.getAttribute) ? this.getAttribute(attrName) : null;\n",
  "        var newVal = String(value);\n",
  "        this.__rzAttrNotified = false;\n",
  "        var res = origSet.call(this, name, value);\n",
  "        if (!this.__rzAttrNotified) {\n",
  "          win.__rzLifecycle(this, 'attributeChanged', attrName, oldVal, newVal);\n",
  "        }\n",
  "        this.__rzAttrNotified = false;\n",
  "        return res;\n",
  "      };\n",
  "    }\n",
  "    if (typeof el.removeAttribute === 'function') {\n",
  "      var origRem = el.removeAttribute;\n",
  "      el.removeAttribute = function(name) {\n",
  "        var attrName = String(name).toLowerCase();\n",
  "        var hadOld = this.hasAttribute ? this.hasAttribute(attrName) : false;\n",
  "        var oldVal = (hadOld && this.getAttribute) ? this.getAttribute(attrName) : null;\n",
  "        this.__rzAttrNotified = false;\n",
  "        var res = origRem.call(this, name);\n",
  "        if (hadOld && !this.__rzAttrNotified) {\n",
  "          win.__rzLifecycle(this, 'attributeChanged', attrName, oldVal, null);\n",
  "        }\n",
  "        this.__rzAttrNotified = false;\n",
  "        return res;\n",
  "      };\n",
  "    }\n",
  "  }\n",
  "  function upgradeEl(el) {\n",
  "    if (!el || el.__rzUpgraded || !el.tagName) return;\n",
  "    var tag = String(el.tagName).toLowerCase();\n",
  "    var entry = registry[tag];\n",
  "    if (!entry) return;\n",
  "    el.__rzUpgraded = true;\n",
  "    el.__rzObserved = entry.observed;\n",
  "    copyProto(el, entry.ctor);\n",
  "    hookAttrs(el);\n",
  "    try { entry.ctor.call(el); } catch (e) {}\n",
  "    if (entry.observed && entry.observed.length && typeof el.attributeChangedCallback === 'function') {\n",
  "      for (var i = 0; i < entry.observed.length; i++) {\n",
  "        var attr = entry.observed[i];\n",
  "        if (el.hasAttribute && el.hasAttribute(attr)) {\n",
  "          el.attributeChangedCallback(attr, null, el.getAttribute(attr));\n",
  "        }\n",
  "      }\n",
  "    }\n",
  "  }\n",
  "  function isInDoc(el) {\n",
  "    var cur = el;\n",
  "    while (cur) {\n",
  "      if (cur === win.document) return true;\n",
  "      cur = cur.parentNode;\n",
  "    }\n",
  "    return false;\n",
  "  }\n",
  "  function upgradeSubtree(root) {\n",
  "    if (!root) return;\n",
  "    if (root.tagName) {\n",
  "      upgradeEl(root);\n",
  "      if (root.__rzUpgraded && !root.__rzConnected && isInDoc(root)) {\n",
  "        root.__rzConnected = true;\n",
  "        if (typeof root.connectedCallback === 'function') root.connectedCallback();\n",
  "      }\n",
  "    }\n",
  "    if (root.getElementsByTagName) {\n",
  "      var all = root.getElementsByTagName('*');\n",
  "      for (var i = 0; i < all.length; i++) {\n",
  "        var node = all[i];\n",
  "        upgradeEl(node);\n",
  "        if (node.__rzUpgraded && !node.__rzConnected && isInDoc(node)) {\n",
  "          node.__rzConnected = true;\n",
  "          if (typeof node.connectedCallback === 'function') node.connectedCallback();\n",
  "        }\n",
  "      }\n",
  "    }\n",
  "  }\n",
  "  win.__rzLifecycle = function(el, type, attrName, oldVal, newVal) {\n",
  "    if (!el) return;\n",
  "    if (type === 'connected') {\n",
  "      upgradeEl(el);\n",
  "      if (el.__rzUpgraded && !el.__rzConnected) {\n",
  "        el.__rzConnected = true;\n",
  "        if (typeof el.connectedCallback === 'function') el.connectedCallback();\n",
  "      }\n",
  "    } else if (type === 'disconnected') {\n",
  "      if (el.__rzUpgraded && el.__rzConnected) {\n",
  "        el.__rzConnected = false;\n",
  "        if (typeof el.disconnectedCallback === 'function') el.disconnectedCallback();\n",
  "      }\n",
  "    } else if (type === 'attributeChanged') {\n",
  "      el.__rzAttrNotified = true;\n",
  "      if (el.__rzUpgraded && el.__rzObserved && el.__rzObserved.indexOf(attrName) !== -1) {\n",
  "        if (typeof el.attributeChangedCallback === 'function') {\n",
  "          el.attributeChangedCallback(attrName, oldVal, newVal);\n",
  "        }\n",
  "      }\n",
  "    }\n",
  "  };\n",
  "  win.customElements = {\n",
  "    define: function(name, ctor) {\n",
  "      validateName(name);\n",
  "      if (registry[name]) throw new Error('Already defined: ' + name);\n",
  "      if (typeof ctor !== 'function') throw new TypeError('Constructor must be a function');\n",
  "      var obs = isArr(ctor.observedAttributes) ? ctor.observedAttributes.slice() : [];\n",
  "      registry[name] = { ctor: ctor, observed: obs };\n",
  "      if (win.document) upgradeSubtree(win.document);\n",
  "      if (pending[name]) {\n",
  "        var list = pending[name];\n",
  "        delete pending[name];\n",
  "        for (var i = 0; i < list.length; i++) list[i](ctor);\n",
  "      }\n",
  "    },\n",
  "    get: function(name) {\n",
  "      return registry[name] ? registry[name].ctor : undefined;\n",
  "    },\n",
  "    whenDefined: function(name) {\n",
  "      validateName(name);\n",
  "      if (registry[name]) return win.Promise.resolve(registry[name].ctor);\n",
  "      return new win.Promise(function(res) {\n",
  "        if (!pending[name]) pending[name] = [];\n",
  "        pending[name].push(res);\n",
  "      });\n",
  "    },\n",
  "    upgrade: function(root) {\n",
  "      upgradeSubtree(root);\n",
  "    }\n",
  "  };\n",
  "  if (win.document && win.document.createElement) {\n",
  "    var origCE = win.document.createElement;\n",
  "    win.document.createElement = function(tag) {\n",
  "      var el = origCE.call(this, tag);\n",
  "      upgradeEl(el);\n",
  "      return el;\n",
  "    };\n",
  "  }\n",
  "})(this);\n",
};

static const char* const kRZWebComponentsShimGlobals[] = {
  "customElements",
  nsnull
};

const RZShimDescriptor gRZWebComponentsShimDescriptor = {
  "web-components-shim",
  "web-components-shim",
  kWebComponentsShimChunks,
  NS_ARRAY_LENGTH(kWebComponentsShimChunks),
  kRZWebComponentsShimGlobals,
  NS_ARRAY_LENGTH(kRZWebComponentsShimGlobals) - 1,
  0
};

PRBool RZInstallWebComponentsShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  nsIScriptContext* scx = aWin ? aWin->GetContextInternal() : nsnull;
  JSContext* cx = scx ? (JSContext*)scx->GetNativeContext() : nsnull;
  if (cx && aGlobal) {
    RZ_InstallShadowDOM(cx, aGlobal);
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZWebComponentsShimDescriptor);
}
