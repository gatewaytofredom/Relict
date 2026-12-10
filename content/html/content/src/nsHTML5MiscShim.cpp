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
 * The Original Code is RetroZilla code.
 *
 * The Initial Developer of the Original Code is
 * the RetroZilla project.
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

/* RetroZilla: DOM property reflection shim for HTML5 <progress>, <meter>,
   and <output> elements (value, max, min, position), plus <a download>
   reflection and a lightweight HTMLMediaElement stub (canPlayType, play,
   pause, paused, duration, currentTime) for <video>/<audio>. Uses a chunked
   RZShimDescriptor so each string literal stays under VC6's 2048-byte
   limit and compiles at most once per JSRuntime. */

#include "nsContentUtils.h"
#include "../../../../dom/src/base/shims/nsRZShimRegistry.h"

static const char kRZHTML5MiscShimJS1[] =
  "if (!window || window.__rzHTML5MiscShimInstalled) return;"
  "window.__rzHTML5MiscShimInstalled = true;"
  "if (!window.HTMLElement || !window.HTMLElement.prototype) return;"
  "var p = window.HTMLElement.prototype;"
  "function tag(el){"
  "  return el && el.tagName ? el.tagName.toLowerCase() : '';"
  "}"
  "function numAttr(el, name, def){"
  "  if (!el.hasAttribute(name)) return def;"
  "  var n = parseFloat(el.getAttribute(name));"
  "  return isNaN(n) ? def : n;"
  "}"
  "p.__defineGetter__('min', function(){"
  "  if (tag(this) == 'meter') return numAttr(this, 'min', 0);"
  "  return undefined;"
  "});"
  "p.__defineSetter__('min', function(v){"
  "  if (tag(this) == 'meter'){"
  "    var n = Number(v);"
  "    if (!isNaN(n) && isFinite(n)) this.setAttribute('min', String(n));"
  "  }"
  "});"
  "p.__defineGetter__('max', function(){"
  "  var t = tag(this);"
  "  if (t == 'progress'){"
  "    var n = numAttr(this, 'max', 1);"
  "    return n > 0 ? n : 1;"
  "  }"
  "  if (t == 'meter'){"
  "    var mn = this.min;"
  "    var mx = numAttr(this, 'max', 1);"
  "    return mx < mn ? mn : mx;"
  "  }"
  "  return undefined;"
  "});"
  "p.__defineSetter__('max', function(v){"
  "  var t = tag(this);"
  "  if (t == 'progress' || t == 'meter'){"
  "    var n = Number(v);"
  "    if (!isNaN(n) && isFinite(n)){"
  "      if (t == 'progress' && n <= 0) n = 1;"
  "      this.setAttribute('max', String(n));"
  "    }"
  "  }"
  "});";

static const char kRZHTML5MiscShimJS2[] =
  "p.__defineGetter__('value', function(){"
  "  var t = tag(this);"
  "  if (t == 'progress'){"
  "    if (!this.hasAttribute('value')) return 0;"
  "    var v = numAttr(this, 'value', 0);"
  "    if (v < 0) v = 0;"
  "    var m = this.max;"
  "    return v > m ? m : v;"
  "  }"
  "  if (t == 'meter'){"
  "    var mn = this.min, mx = this.max;"
  "    var v = numAttr(this, 'value', 0);"
  "    if (v < mn) return mn;"
  "    if (v > mx) return mx;"
  "    return v;"
  "  }"
  "  if (t == 'output'){"
  "    return this.textContent;"
  "  }"
  "  return undefined;"
  "});"
  "p.__defineSetter__('value', function(v){"
  "  var t = tag(this);"
  "  if (t == 'progress' || t == 'meter'){"
  "    var n = Number(v);"
  "    if (!isNaN(n) && isFinite(n)) this.setAttribute('value', String(n));"
  "  } else if (t == 'output'){"
  "    this.textContent = String(v);"
  "  }"
  "});"
  "p.__defineGetter__('position', function(){"
  "  if (tag(this) != 'progress') return undefined;"
  "  if (!this.hasAttribute('value')) return -1;"
  "  var v = parseFloat(this.getAttribute('value'));"
  "  if (isNaN(v) || v < 0) return -1;"
  "  var m = this.max;"
  "  return (v > m ? m : v) / m;"
  "});";

/* RetroZilla: <a download> reflection.  The download content attribute maps
   to the IDL property of the same name; absent attribute reflects as ''. */
static const char kRZHTML5MiscShimJS3[] =
  "p.__defineGetter__('download', function(){"
  "  if (tag(this) == 'a'){"
  "    var v = this.getAttribute('download');"
  "    return v === null ? '' : v;"
  "  }"
  "  return undefined;"
  "});"
  "p.__defineSetter__('download', function(v){"
  "  if (tag(this) == 'a') this.setAttribute('download', String(v));"
  "});";

/* RetroZilla: lightweight HTMLMediaElement stub so sites probing <video> and
   <audio> do not throw.  There is no playback engine; canPlayType reports
   "maybe nothing" (''), play() returns a rejected Promise, and the element
   stays paused at currentTime 0 with NaN duration. */
static const char kRZHTML5MiscShimJS4[] =
  "function isMedia(el){"
  "  var t = tag(el);"
  "  return t == 'video' || t == 'audio';"
  "}"
  "p.__defineGetter__('paused', function(){"
  "  return isMedia(this) ? true : undefined;"
  "});"
  "p.__defineGetter__('duration', function(){"
  "  return isMedia(this) ? NaN : undefined;"
  "});"
  "p.__defineGetter__('currentTime', function(){"
  "  return isMedia(this) ? 0 : undefined;"
  "});"
  "p.__defineSetter__('currentTime', function(v){"
  "  if (isMedia(this)) { /* no playback engine: stays at 0 */ }"
  "});"
  "p.canPlayType = function(type){"
  "  return isMedia(this) ? '' : undefined;"
  "};"
  "p.pause = function(){"
  "  /* no-op: the stub is always paused */"
  "};"
  "p.play = function(){"
  "  if (!isMedia(this)) return undefined;"
  "  var err = new Error('HTMLMediaElement playback is not supported');"
  "  if (window.Promise && typeof window.Promise.reject == 'function'){"
  "    return window.Promise.reject(err);"
  "  }"
  "  return { then: function(onOk, onErr){ if (onErr) onErr(err); } };"
  "};";

static const char* const kRZHTML5MiscShimChunks[] = {
  kRZHTML5MiscShimJS1,
  kRZHTML5MiscShimJS2,
  kRZHTML5MiscShimJS3,
  kRZHTML5MiscShimJS4
};

static const RZShimDescriptor gRZHTML5MiscShimDescriptor = {
  "rz-html5-misc-shim",
  "rz-html5-misc-shim",
  kRZHTML5MiscShimChunks,
  NS_ARRAY_LENGTH(kRZHTML5MiscShimChunks),
  nsnull,
  0,
  0
};

PRBool
RZInstallHTML5MiscShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!aWin || !aGlobal) {
    return PR_FALSE;
  }
  if (!nsContentUtils::GetBoolPref("html5.parser.modern_elements.enabled", PR_TRUE)) {
    return PR_TRUE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZHTML5MiscShimDescriptor);
}
