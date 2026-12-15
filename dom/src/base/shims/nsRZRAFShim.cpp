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
 * use your version of this file under the MPL, indicate your decision by
 * deleting the provisions above and replace them with the notice and other
 * provisions required by the GPL or the LGPL. If you do not delete the
 * provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 * ***** END LICENSE BLOCK ***** */

#include "nsRZShimRegistry.h"
#include "nsString.h"
#include "nsContentUtils.h"

/* RetroZilla: window.requestAnimationFrame / window.cancelAnimationFrame.
   Gecko 1.8 has no animation-frame hook, so the shim drives callbacks
   from a single bounded 16 ms timeout per pending frame.  Every pending
   frame is tracked in per-window maps keyed by a monotonically increasing
   handle; cancelAnimationFrame (and the window "unload" listener) clears
   the timeout and drops the callback, so no timer or callback leaks past
   the window's lifetime.  The callback receives a monotonic timestamp in
   milliseconds (performance.now() when the performance shim is available,
   Date.now() otherwise).  Strict ES3 syntax for SpiderMonkey, and every
   JS string literal stays strictly under VC6 SP5's 2,048-byte single
   literal limit (C2026), target <= 1,800 bytes per chunk. */

/* The negative-control proof run switches the shim off with this pref. */
#define RZ_RAF_SHIM_PREF "retrozilla.dom.raf.enabled"

static PRBool
RZRAFShimPrefEnabled(void)
{
  return nsContentUtils::GetBoolPref(RZ_RAF_SHIM_PREF, PR_TRUE);
}

/* One frame slot per animation frame request; 16 ms is the classic
   vsync-aligned budget, and pending ids are bounded by the number of
   outstanding requests (each is removed on fire, cancel or unload). */
static const char* const kRAFShimChunks[] = {
  "(function(win) {\n",
  "  if (!win) return;\n",
  "  if (win.__rzRAFInstalled) return;\n",
  "  win.__rzRAFInstalled = true;\n",
  "  var RZ_RAF_DELAY_MS = 16;\n",
  "  var pending = {};\n",
  "  var timers = {};\n",
  "  var callbacks = {};\n",
  "  var nextId = 1;\n",
  "  /* Monotonic timestamp: performance.now() is PR_Now based, so it never\n",
  "     goes backwards; fall back to Date.now() if the shim is off. */\n",
  "  function rzNow() {\n",
  "    var p = win.performance;\n",
  "    if (p && typeof p.now === 'function') return p.now();\n",
  "    return (new Date()).getTime();\n",
  "  }\n",
  "  function rzCancelAll() {\n",
  "    var k;\n",
  "    for (k in pending) {\n",
  "      if (timers[k] != null) {\n",
  "        try { win.clearTimeout(timers[k]); } catch (ex) {}\n",
  "      }\n",
  "    }\n",
  "    pending = {};\n",
  "    timers = {};\n",
  "    callbacks = {};\n",
  "  }\n",
  "  if (typeof win.requestAnimationFrame !== 'function') {\n",
  "    win.requestAnimationFrame = function(cb) {\n",
  "      if (typeof cb !== 'function') {\n",
  "        throw new Error('TypeError: requestAnimationFrame requires a callback function');\n",
  "      }\n",
  "      var id = nextId++;\n",
  "      pending[id] = true;\n",
  "      callbacks[id] = cb;\n",
  "      timers[id] = win.setTimeout(function() {\n",
  "        if (!pending[id]) return;\n",
  "        delete pending[id];\n",
  "        delete timers[id];\n",
  "        var fn = callbacks[id];\n",
  "        delete callbacks[id];\n",
  "        fn.call(win, rzNow());\n",
  "      }, RZ_RAF_DELAY_MS);\n",
  "      return id;\n",
  "    };\n",
  "  }\n",
  "  if (typeof win.cancelAnimationFrame !== 'function') {\n",
  "    win.cancelAnimationFrame = function(id) {\n",
  "      id = Number(id);\n",
  "      if (pending[id]) {\n",
  "        delete pending[id];\n",
  "        delete callbacks[id];\n",
  "        var t = timers[id];\n",
  "        delete timers[id];\n",
  "        if (t != null) {\n",
  "          try { win.clearTimeout(t); } catch (ex) {}\n",
  "        }\n",
  "      }\n",
  "    };\n",
  "  }\n",
  "  /* Clean up every pending frame when the window goes away so no\n",
  "     timeout fires into a dead window. */\n",
  "  if (typeof win.addEventListener === 'function') {\n",
  "    win.addEventListener('unload', rzCancelAll, false);\n",
  "  }\n",
  "})(this);\n",
};

const RZShimDescriptor gRZRAFShimDescriptor = {
  "rz-dom-raf-shim",
  "rz-dom-raf-shim.js",
  kRAFShimChunks,
  NS_ARRAY_LENGTH(kRAFShimChunks),
  nsnull,
  0,
  0
};

/* Eager entry point: install requestAnimationFrame / cancelAnimationFrame
   on a fresh window (called from RZInstallWindowShims on SetNewDocument).
   Disabled by the retrozilla.dom.raf.enabled pref for the proof run. */
PRBool RZInstallRAFShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  if (!RZRAFShimPrefEnabled()) {
    return PR_FALSE;
  }
  return RZRunShimDescriptor(aWin, aGlobal, &gRZRAFShimDescriptor);
}
