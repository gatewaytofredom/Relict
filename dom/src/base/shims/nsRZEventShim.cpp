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

/* Modern DOM event shims for the window global:
   - the EAGER patch (rz-dom-event-target) wraps addEventListener /
     removeEventListener / dispatchEvent on window, document and the
     DOM prototypes so the DOM-standard third argument (boolean capture
     or an options object {capture, once, passive}) works on every fresh
     page, without the page touching any constructor first;
   - the LAZY builtins (rz-dom-event-builtins) install the Event,
     CustomEvent, MouseEvent, KeyboardEvent, UIEvent, FocusEvent,
     InputEvent, MessageEvent constructors and a pure-JS EventTarget,
     resolved on first access of any of those globals.
   Gecko 1.8's XPConnect interface objects (window.Event etc.) are not
   real constructors ("Object cannot be created in this context"), so
   the constructors build real nsIDOMEvent objects via
   document.createEvent and return them (a returned object overrides
   |this| in JS).  Strict ES3 syntax for SpiderMonkey 1.7, and every JS
   string literal stays strictly under VC6 SP5's 2,048-byte single
   literal limit (C2026), target <= 1,800 bytes per chunk. */

/* Both install entry points honor this pref so the negative-control
   proof run can switch the shims off. */
#define RZ_EVENT_SHIM_PREF "retrozilla.dom.events.enabled"

static PRBool
RZEventShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_EVENT_SHIM_PREF, PR_TRUE);
}

/* ------------------------------------------------------------------ */
/* Eager addEventListener/removeEventListener/dispatchEvent options  */
/* ------------------------------------------------------------------ */

static const char* const kRZEventTargetChunks[] = {
  "(function(){",
  "  var w = window;",
  "  if (!w || w.__rzEventTargetPatched) return;",
  "  w.__rzEventTargetPatched = true;",
  "  var doc = w.document;",
  "  var hasOwn = Object.prototype.hasOwnProperty;",
  "  function parseOpts(opts){",
  "    if (typeof opts === 'boolean')",
  "      return { capture: opts, once: false, passive: false, signal: null };",
  "    if (opts)",
  "      return { capture: !!opts.capture, once: !!opts.once,",
  "               passive: !!opts.passive, signal: opts.signal || null };",
  "    return { capture: false, once: false, passive: false, signal: null };",
  "  }",
  "  function passiveWrap(fn){",
  "    return function(ev){",
  "      var pp = null, hadOwn = false, swapped = false;",
  "      try { hadOwn = hasOwn.call(ev, 'preventDefault'); pp = ev.preventDefault;",
  "            ev.__rzPassive = true;",
  "            ev.preventDefault = function(){}; swapped = true; } catch (e) {}",
  "      try { return fn.call(this, ev); }",
  "      finally { if (swapped) { try {",
  "        delete ev.__rzPassive;",
  "        if (hadOwn) ev.preventDefault = pp; else delete ev.preventDefault;",
  "      } catch (e2) {} } }",
  "    };",
  "  }",
  "  function patch(host){",
  "    if (!host || typeof host.addEventListener !== 'function') return;",
  "    if (hasOwn.call(host, '__rzAddEL')) return;",
  "    var addEL = host.addEventListener;",
  "    if (addEL.__rzOrig) addEL = addEL.__rzOrig;",
  "    var remEL = host.removeEventListener;",
  "    if (remEL && remEL.__rzOrig) remEL = remEL.__rzOrig;",
  "    var disp = host.dispatchEvent;",
  "    if (disp && disp.__rzOrig) disp = disp.__rzOrig;",
  "    host.__rzAddEL = addEL;",
  "    host.__rzRemoveEL = remEL;",
  "    host.__rzDispatch = disp;",
  "    var wrappedAdd = function(type, fn, opts){",
  "      var o = parseOpts(opts);",
  "      if (!fn) return addEL.call(this, type, fn, o.capture);",
  "      if (o.signal && o.signal.aborted) return;",
  "      var self = this;",
  "      var real = fn;",
  "      if (o.passive) real = passiveWrap(real);",
  "      var regFn = real;",
  "      var onAbort = null;",
  "      if (o.once || o.signal){",
  "        regFn = function(ev){",
  "          if (o.once) remEL.call(self, type, regFn, o.capture);",
  "          if (onAbort && o.signal && o.signal.removeEventListener){",
  "            try { o.signal.removeEventListener('abort', onAbort); } catch (e) {}",
  "          }",
  "          if (o.signal && o.signal.aborted) return;",
  "          return real.call(self, ev);",
  "        };",
  "      }",
  "      if (o.signal && o.signal.addEventListener){",
  "        onAbort = function(){ remEL.call(self, type, regFn, o.capture); };",
  "        o.signal.addEventListener('abort', onAbort, { once: true });",
  "      }",
  "      return addEL.call(this, type, regFn, o.capture);",
  "    };",
  "    wrappedAdd.__rzIsWrapper = true;",
  "    wrappedAdd.__rzOrig = addEL;",
  "    host.addEventListener = wrappedAdd;",
  "    if (typeof remEL === 'function'){",
  "      var wrappedRem = function(type, fn, opts){",
  "        var o = parseOpts(opts);",
  "        return remEL.call(this, type, fn, o.capture);",
  "      };",
  "      wrappedRem.__rzIsWrapper = true;",
  "      wrappedRem.__rzOrig = remEL;",
  "      host.removeEventListener = wrappedRem;",
  "    }",
  "    if (typeof disp === 'function'){",
  "      var wrappedDisp = function(evt){",
  "        try { return disp.call(this, evt); }",
  "        catch (ex){",
  "          var msg = String(ex);",
  "          if (msg.indexOf('ILLEGAL_VALUE') < 0 &&",
  "              msg.indexOf('0x80070057') < 0) throw ex;",
  "          var c = doc.createEvent('Events');",
  "          c.initEvent(String(evt.type), !!evt.bubbles, !!evt.cancelable);",
  "          var origCPD = c.preventDefault;",
  "          if (typeof origCPD === 'function'){",
  "            c.preventDefault = function(){",
  "              if (!c.__rzPassive && c.cancelable) try { c.__rzDefPrev = true; } catch (x) {}",
  "              return origCPD.call(c);",
  "            };",
  "          }",
  "          try { c.detail = evt.detail; } catch (x) {}",
  "          return disp.call(this, c);",
  "        }",
  "      };",
  "      wrappedDisp.__rzIsWrapper = true;",
  "      wrappedDisp.__rzOrig = disp;",
  "      host.dispatchEvent = wrappedDisp;",
  "    }",
  "  }",
  "  patch(w);",
  "  if (doc) patch(doc);",
  "  var names = (",
  "    'Node,Element,HTMLElement,Document,HTMLDocument,XMLDocument,' +",
  "    'DocumentFragment,DocumentType,Text,Comment,CDATASection,' +",
  "    'HTMLAnchorElement,HTMLAppletElement,HTMLAreaElement,HTMLAudioElement,' +",
  "    'HTMLBRElement,HTMLBaseElement,HTMLBaseFontElement,HTMLBodyElement,' +",
  "    'HTMLButtonElement,HTMLCanvasElement,HTMLDListElement,HTMLDelElement,' +",
  "    'HTMLDirectoryElement,HTMLDivElement,HTMLEmbedElement,HTMLFieldSetElement,' +",
  "    'HTMLFontElement,HTMLFormElement,HTMLFrameElement,HTMLFrameSetElement,' +",
  "    'HTMLHRElement,HTMLHeadElement,HTMLHeadingElement,HTMLHtmlElement,' +",
  "    'HTMLIFrameElement,HTMLImageElement,HTMLInputElement,HTMLInsElement,' +",
  "    'HTMLIsIndexElement,HTMLLIElement,HTMLLabelElement,HTMLLegendElement,' +",
  "    'HTMLLinkElement,HTMLMapElement,HTMLMediaElement,HTMLMenuElement,' +",
  "    'HTMLMetaElement,HTMLModElement,HTMLOListElement,HTMLObjectElement,' +",
  "    'HTMLOptGroupElement,HTMLOptionElement,HTMLParagraphElement,HTMLParamElement,' +",
  "    'HTMLPreElement,HTMLQuoteElement,HTMLScriptElement,HTMLSelectElement,' +",
  "    'HTMLSpacerElement,HTMLSpanElement,HTMLStyleElement,HTMLTableCaptionElement,' +",
  "    'HTMLTableCellElement,HTMLTableColElement,HTMLTableColGroupElement,' +",
  "    'HTMLTableElement,HTMLTableRowElement,HTMLTableSectionElement,' +",
  "    'HTMLTextAreaElement,HTMLTitleElement,HTMLUListElement,HTMLUnknownElement,' +",
  "    'HTMLVideoElement,HTMLWBRElement,SVGElement,SVGDocument,SVGSVGElement,' +",
  "    'SVGCircleElement,SVGDefsElement,SVGEllipseElement,SVGGElement,' +",
  "    'SVGImageElement,SVGLineElement,SVGPathElement,SVGPolygonElement,' +",
  "    'SVGPolylineElement,SVGRectElement,SVGSymbolElement,SVGTextElement,' +",
  "    'SVGTSpanElement,SVGUseElement,SVGTextPathElement,SVGForeignObjectElement,' +",
  "    'XMLHttpRequest'",
  "  ).split(',');",
  "  for (var i = 0; i < names.length; i++){",
  "    try { var C = w[names[i]]; if (C && C.prototype) patch(C.prototype); } catch (e) {}",
  "  }",
  "})();",
};

static const char* const kRZEventTargetGlobals[] = {
  "__rzEventTargetPatched",
  nsnull
};

const RZShimDescriptor gRZEventTargetShimDescriptor = {
  "rz-dom-event-target",
  "rz-dom-event-target.js",
  kRZEventTargetChunks,
  NS_ARRAY_LENGTH(kRZEventTargetChunks),
  kRZEventTargetGlobals,
  NS_ARRAY_LENGTH(kRZEventTargetGlobals) - 1,
  0
};

/* ------------------------------------------------------------------ */
/* Lazy event constructors + EventTarget                              */
/* ------------------------------------------------------------------ */

static const char* const kRZEventBuiltinsChunks[] = {
  "(function(){",
  "  var w = window;",
  "  if (!w || w.__rzEventsInstalled) return;",
  "  w.__rzEventsInstalled = true;",
  "  var doc = w.document;",
  "  if (!doc || !doc.createEvent) return;",
  "  (function(){",
  "    var hasOwn = Object.prototype.hasOwnProperty;",
  "    var kinds = ['Events', 'UIEvents', 'MouseEvents'];",
  "    for (var k = 0; k < kinds.length; k++){",
  "      try {",
  "        var sample = doc.createEvent(kinds[k]);",
  "        var ep = sample && sample.__proto__;",
  "        if (ep && !hasOwn.call(ep, '__rzDefPrev')){",
  "          ep.__rzDefPrev = true;",
  "          if (!('composed' in ep)) ep.composed = false;",
  "          if (!('defaultPrevented' in ep) && ep.__defineGetter__){",
  "            ep.__defineGetter__('defaultPrevented', function(){",
  "              if (this.__rzPassive) return false;",
  "              return !!this.__rzDefPrev ||",
  "                     (this.getPreventDefault ? !!this.getPreventDefault() : false);",
  "            });",
  "          }",
  "        }",
  "      } catch (e) {}",
  "    }",
  "  })();",
  "  function baseOpts(opts){",
  "    var b = false, c = false, cmp = false;",
  "    if (opts) { b = !!opts.bubbles; c = !!opts.cancelable; cmp = !!opts.composed; }",
  "    return { bubbles: b, cancelable: c, composed: cmp };",
  "  }",
  "  function setExpando(e, name, value){",
  "    try { e[name] = value; } catch (ex) {}",
  "  }",
  "  function RZEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('Events');",
  "    e.initEvent(String(type), o.bubbles, o.cancelable);",
  "    setExpando(e, 'composed', o.composed);",
  "    return e;",
  "  }",
  "  function RZCustomEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var d = null;",
  "    if (opts) d = opts.detail;",
  "    var e = doc.createEvent('Events');",
  "    e.initEvent(String(type), o.bubbles, o.cancelable);",
  "    setExpando(e, 'composed', o.composed);",
  "    setExpando(e, 'detail', d);",
  "    return e;",
  "  }",
  "  function RZMouseEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('MouseEvents');",
  "    var view = w, detail = 0, sx = 0, sy = 0, cx = 0, cy = 0;",
  "    var ctrl = false, alt = false, shift = false, meta = false;",
  "    var btn = 0, rel = null;",
  "    if (opts){",
  "      if (opts.view) view = opts.view;",
  "      if (opts.detail) detail = opts.detail;",
  "      sx = opts.screenX || 0; sy = opts.screenY || 0;",
  "      cx = opts.clientX || 0; cy = opts.clientY || 0;",
  "      ctrl = !!opts.ctrlKey; alt = !!opts.altKey;",
  "      shift = !!opts.shiftKey; meta = !!opts.metaKey;",
  "      btn = opts.button || 0; rel = opts.relatedTarget || null;",
  "    }",
  "    e.initMouseEvent(String(type), o.bubbles, o.cancelable, view, detail,",
  "      sx, sy, cx, cy, ctrl, alt, shift, meta, btn, rel);",
  "    setExpando(e, 'composed', o.composed);",
  "    return e;",
  "  }",
  "  function RZPointerEvent(type, opts){",
  "    var e = RZMouseEvent(type, opts);",
  "    setExpando(e, 'pointerId', opts && opts.pointerId !== undefined ? +opts.pointerId : 0);",
  "    setExpando(e, 'width', opts && opts.width !== undefined ? +opts.width : 1);",
  "    setExpando(e, 'height', opts && opts.height !== undefined ? +opts.height : 1);",
  "    setExpando(e, 'pressure', opts && opts.pressure !== undefined ? +opts.pressure : 0);",
  "    setExpando(e, 'tangentialPressure', opts && opts.tangentialPressure !== undefined ? +opts.tangentialPressure : 0);",
  "    setExpando(e, 'tiltX', opts && opts.tiltX !== undefined ? (opts.tiltX | 0) : 0);",
  "    setExpando(e, 'tiltY', opts && opts.tiltY !== undefined ? (opts.tiltY | 0) : 0);",
  "    setExpando(e, 'twist', opts && opts.twist !== undefined ? (opts.twist | 0) : 0);",
  "    setExpando(e, 'pointerType', opts && opts.pointerType != null ? String(opts.pointerType) : '');",
  "    setExpando(e, 'isPrimary', opts ? !!opts.isPrimary : false);",
  "    setExpando(e, 'getCoalescedEvents', function(){ return []; });",
  "    setExpando(e, 'getPredictedEvents', function(){ return []; });",
  "    return e;",
  "  }",
  "  function RZUIEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('UIEvents');",
  "    var view = w, detail = 0;",
  "    if (opts){ if (opts.view) view = opts.view;",
  "               if (opts.detail) detail = opts.detail; }",
  "    e.initUIEvent(String(type), o.bubbles, o.cancelable, view, detail);",
  "    setExpando(e, 'composed', o.composed);",
  "    return e;",
  "  }",
  "  /* Gecko 1.8 cannot createEvent('KeyboardEvents'), so build a plain",
  "     event and carry the keyboard fields as expandos. */",
  "  function RZKeyboardEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('Events');",
  "    e.initEvent(String(type), o.bubbles, o.cancelable);",
  "    setExpando(e, 'composed', o.composed);",
  "    if (opts){",
  "      setExpando(e, 'key', opts.key != null ? opts.key : '');",
  "      setExpando(e, 'code', opts.code != null ? opts.code : '');",
  "      setExpando(e, 'keyCode', opts.keyCode || 0);",
  "      setExpando(e, 'charCode', opts.charCode || 0);",
  "      setExpando(e, 'which', opts.which || opts.keyCode || 0);",
  "      setExpando(e, 'ctrlKey', !!opts.ctrlKey);",
  "      setExpando(e, 'altKey', !!opts.altKey);",
  "      setExpando(e, 'shiftKey', !!opts.shiftKey);",
  "      setExpando(e, 'metaKey', !!opts.metaKey);",
  "      setExpando(e, 'repeat', !!opts.repeat);",
  "    } else {",
  "      setExpando(e, 'keyCode', 0); setExpando(e, 'which', 0);",
  "    }",
  "    return e;",
  "  }",
  "  function RZFocusEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('Events');",
  "    e.initEvent(String(type), o.bubbles, o.cancelable);",
  "    setExpando(e, 'composed', o.composed);",
  "    if (opts) setExpando(e, 'relatedTarget', opts.relatedTarget || null);",
  "    return e;",
  "  }",
  "  function RZInputEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('Events');",
  "    e.initEvent(String(type), o.bubbles, o.cancelable);",
  "    setExpando(e, 'composed', o.composed);",
  "    if (opts){",
  "      setExpando(e, 'data', opts.data != null ? opts.data : null);",
  "      setExpando(e, 'inputType', opts.inputType || '');",
  "      setExpando(e, 'isComposing', !!opts.isComposing);",
  "    }",
  "    return e;",
  "  }",
  "  function RZMessageEvent(type, opts){",
  "    var o = baseOpts(opts);",
  "    var e = doc.createEvent('Events');",
  "    e.initEvent(String(type), o.bubbles, o.cancelable);",
  "    setExpando(e, 'composed', o.composed);",
  "    if (opts){",
  "      setExpando(e, 'data', opts.data != null ? opts.data : null);",
  "      setExpando(e, 'origin', opts.origin || '');",
  "      setExpando(e, 'lastEventId', opts.lastEventId || '');",
  "      setExpando(e, 'source', opts.source || null);",
  "    }",
  "    return e;",
  "  }",
  /* Pure-JS EventTarget: XPConnect's window.EventTarget is an interface
     object with no usable prototype, so give pages a real constructor
     whose instances dispatch synchronously to their listeners. */
  "  function RZEventTarget(){",
  "    this.__rzListeners = {};",
  "  }",
  "  RZEventTarget.prototype.addEventListener = function(type, fn, opts){",
  "    if (!fn) return;",
  "    var capture = false, once = false, passive = false, sig = null;",
  "    if (typeof opts === 'boolean') capture = opts;",
  "    else if (opts){ capture = !!opts.capture; once = !!opts.once;",
  "                    passive = !!opts.passive; sig = opts.signal || null; }",
  "    if (sig && sig.aborted) return;",
  "    var list = this.__rzListeners[type];",
  "    if (!list){ list = []; this.__rzListeners[type] = list; }",
  "    for (var i = 0; i < list.length; i++){",
  "      if (list[i].fn === fn && list[i].capture === capture) return;",
  "    }",
  "    var self = this;",
  "    var entry = { fn: fn, capture: capture, once: once, passive: passive,",
  "                  signal: sig, onAbort: null };",
  "    if (sig && sig.addEventListener){",
  "      entry.onAbort = function(){ self.removeEventListener(type, fn, capture); };",
  "      sig.addEventListener('abort', entry.onAbort, { once: true });",
  "    }",
  "    list.push(entry);",
  "  };",
  "  RZEventTarget.prototype.removeEventListener = function(type, fn, opts){",
  "    var capture = false;",
  "    if (typeof opts === 'boolean') capture = opts;",
  "    else if (opts) capture = !!opts.capture;",
  "    var list = this.__rzListeners[type];",
  "    if (!list) return;",
  "    for (var i = 0; i < list.length; i++){",
  "      if (list[i].fn === fn && list[i].capture === capture){",
  "        var rem = list.splice(i, 1)[0];",
  "        if (rem && rem.onAbort && rem.signal && rem.signal.removeEventListener){",
  "          try { rem.signal.removeEventListener('abort', rem.onAbort); } catch (e) {}",
  "        }",
  "        return;",
  "      }",
  "    }",
  "  };",
  "  RZEventTarget.prototype.dispatchEvent = function(evt){",
  "    if (!evt || !evt.type) return false;",
  "    var list = this.__rzListeners[evt.type];",
  "    if (!list || !list.length) return true;",
  "    var copy = [];",
  "    for (var i = 0; i < list.length; i++) copy.push(list[i]);",
  "    try { evt.target = this; } catch (ex) {}",
  "    try { evt.currentTarget = this; } catch (ex2) {}",
  "    for (var j = 0; j < copy.length; j++){",
  "      var L = copy[j];",
  "      var still = false;",
  "      for (var k = 0; k < list.length; k++){",
  "        if (list[k] === L){ still = true; break; }",
  "      }",
  "      if (!still) continue;",
  "      if (L.signal && L.signal.aborted) continue;",
  "      if (L.once) this.removeEventListener(evt.type, L.fn, L.capture);",
  "      var fn = L.fn;",
  "      if (L.passive){",
  "        var pp = null, had = false;",
  "        try { pp = evt.preventDefault; had = true;",
  "              evt.preventDefault = function(){}; } catch (e3) {}",
  "        try { if (fn.call(this, evt) === false)",
  "                try { evt.preventDefault(); } catch (e4) {} }",
  "        finally { if (had) { try { evt.preventDefault = pp; } catch (e5) {} } }",
  "      } else if (fn.call(this, evt) === false){",
  "        try { evt.preventDefault(); } catch (e6) {}",
  "      }",
  "    }",
  "    return !evt.defaultPrevented;",
  "  };",
  "  w.Event = RZEvent;",
  "  w.CustomEvent = RZCustomEvent;",
  "  w.MouseEvent = RZMouseEvent;",
  "  w.PointerEvent = RZPointerEvent;",
  "  w.KeyboardEvent = RZKeyboardEvent;",
  "  w.UIEvent = RZUIEvent;",
  "  w.FocusEvent = RZFocusEvent;",
  "  w.InputEvent = RZInputEvent;",
  "  w.MessageEvent = RZMessageEvent;",
  "  w.EventTarget = RZEventTarget;",
  "})();",
};

static const char* const kRZEventBuiltinsGlobals[] = {
  "Event",
  "CustomEvent",
  "MouseEvent",
  "PointerEvent",
  "KeyboardEvent",
  "UIEvent",
  "FocusEvent",
  "InputEvent",
  "MessageEvent",
  "EventTarget",
  nsnull
};

const RZShimDescriptor gRZEventBuiltinsShimDescriptor = {
  "rz-dom-event-builtins",
  "rz-dom-event-builtins.js",
  kRZEventBuiltinsChunks,
  NS_ARRAY_LENGTH(kRZEventBuiltinsChunks),
  kRZEventBuiltinsGlobals,
  NS_ARRAY_LENGTH(kRZEventBuiltinsGlobals) - 1,
  RZ_SHIM_FLAG_LAZY
};

/* Eager entry point: install the addEventListener options wrapper on a
   fresh window (called from RZInstallWindowShims on SetNewDocument). */
PRBool
RZInstallEventShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZEventShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZEventTargetShimDescriptor);
}

/* Lazy entry point: install the event constructors on first access of
   Event / CustomEvent / MouseEvent / KeyboardEvent / UIEvent /
   FocusEvent / InputEvent / MessageEvent / EventTarget. */
PRBool
RZInstallEventBuiltins(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZEventShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZEventBuiltinsShimDescriptor);
}
