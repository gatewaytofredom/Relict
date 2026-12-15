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
 * ***** END LICENSE BLOCK ***** */

/* RetroZilla (card 202): native C++98 ResizeObserver and IntersectionObserver
 * registered on nsPresShell (DidDoReflow / ScrollPositionDidChange / Destroy).
 * Zero polling timers on idle pages. Strict VC6-safe C++98. */

#include "nsDOMObservers.h"
#include "nsIScriptContext.h"
#include "nsIScriptGlobalObject.h"
#include "nsCOMPtr.h"
#include "nsServiceManagerUtils.h"
#include "nsVoidArray.h"
#include "nsIDocument.h"
#include "nsIContent.h"
#include "nsIPresShell.h"
#include "nsPresContext.h"
#include "nsIFrame.h"
#include "nsIScrollableFrame.h"
#include "nsIXPConnect.h"
#include "nsIJSContextStack.h"
#include "nsIEventQueueService.h"
#include "nsIEventQueue.h"
#include "plevent.h"
#include "prtime.h"
#include "jsapi.h"
#include <math.h>

enum RZObserverKind {
  RZ_OBS_RESIZE = 1,
  RZ_OBS_INTERSECTION = 2
};

struct RZRectD {
  double x;
  double y;
  double w;
  double h;
};

struct RZObservedTarget {
  JSObject* targetObj;
  PRBool hasLast;
  /* ResizeObserver state */
  double lastWidth;
  double lastHeight;
  /* IntersectionObserver state */
  PRBool lastIntersecting;
  double lastRatio;
};

struct RZPendingEntry {
  JSObject* targetObj;
  double timeMs;
  RZRectD rect;
  RZRectD rootRect;
  RZRectD interRect;
  double ratio;
  PRBool isIntersecting;
};

class RZObserver;
static nsVoidArray sAllObservers;

class RZObserver {
public:
  RZObserverKind kind;
  JSObject* selfObj;
  jsval callback;
  JSObject* rootObj;
  nsIPresShell* shell;
  nsVoidArray targets;       /* RZObservedTarget* */
  nsVoidArray thresholds;    /* double* (for IntersectionObserver) */
  nsVoidArray pending;       /* RZPendingEntry* */
  PRBool disconnected;
  PRBool eventPending;
  PRBool selfRooted;

  RZObserver(RZObserverKind aKind, JSObject* aSelf, jsval aCb)
    : kind(aKind),
      selfObj(aSelf),
      callback(aCb),
      rootObj(nsnull),
      shell(nsnull),
      disconnected(PR_FALSE),
      eventPending(PR_FALSE),
      selfRooted(PR_FALSE)
  {
  }

  ~RZObserver() {
    ClearTargets();
    ClearThresholds();
    ClearPending();
  }

  void ClearTargets() {
    PRInt32 i;
    for (i = 0; i < targets.Count(); i++) {
      delete (RZObservedTarget*)targets.ElementAt(i);
    }
    targets.Clear();
  }

  void ClearThresholds() {
    PRInt32 i;
    for (i = 0; i < thresholds.Count(); i++) {
      delete (double*)thresholds.ElementAt(i);
    }
    thresholds.Clear();
  }

  void ClearPending() {
    PRInt32 i;
    for (i = 0; i < pending.Count(); i++) {
      delete (RZPendingEntry*)pending.ElementAt(i);
    }
    pending.Clear();
  }

  void Unregister() {
    PRInt32 idx = sAllObservers.IndexOf(this);
    if (idx >= 0) {
      sAllObservers.RemoveElementAt(idx);
    }
  }
};

static JSObject*
MakeDOMRect(JSContext* aCx, const RZRectD& aR)
{
  if (!JS_EnterLocalRootScope(aCx)) return nsnull;
  JSObject* o = JS_NewObject(aCx, nsnull, nsnull, nsnull);
  if (!o) { JS_LeaveLocalRootScope(aCx); return nsnull; }
  jsval v;
  if (!JS_NewNumberValue(aCx, aR.x, &v) || !JS_SetProperty(aCx, o, "x", &v) ||
      !JS_SetProperty(aCx, o, "left", &v) ||
      !JS_NewNumberValue(aCx, aR.y, &v) || !JS_SetProperty(aCx, o, "y", &v) ||
      !JS_SetProperty(aCx, o, "top", &v) ||
      !JS_NewNumberValue(aCx, aR.w, &v) || !JS_SetProperty(aCx, o, "width", &v) ||
      !JS_NewNumberValue(aCx, aR.h, &v) || !JS_SetProperty(aCx, o, "height", &v) ||
      !JS_NewNumberValue(aCx, aR.x + aR.w, &v) || !JS_SetProperty(aCx, o, "right", &v) ||
      !JS_NewNumberValue(aCx, aR.y + aR.h, &v) || !JS_SetProperty(aCx, o, "bottom", &v)) {
    JS_LeaveLocalRootScope(aCx);
    return nsnull;
  }
  JS_LeaveLocalRootScopeWithResult(aCx, OBJECT_TO_JSVAL(o));
  return o;
}

static nsIContent*
UnwrapContent(JSContext* aCx, JSObject* aObj)
{
  if (!aCx || !aObj) return nsnull;
  nsCOMPtr<nsIXPConnect> xpc = do_GetService(nsIXPConnect::GetCID());
  if (!xpc) return nsnull;
  nsCOMPtr<nsIXPConnectWrappedNative> wn;
  if (NS_FAILED(xpc->GetWrappedNativeOfJSObject(aCx, aObj, getter_AddRefs(wn))) || !wn) {
    return nsnull;
  }
  nsISupports* native = wn->Native();
  nsIContent* content = nsnull;
  if (native) {
    CallQueryInterface(native, &content);
  }
  return content; /* caller releases */
}

static JSContext*
GetContextFromShell(nsIPresShell* aShell)
{
  if (!aShell) return nsnull;
  nsIDocument* doc = aShell->GetDocument();
  if (!doc) return nsnull;
  nsIScriptGlobalObject* sgo = doc->GetScriptGlobalObject();
  if (!sgo) return nsnull;
  nsIScriptContext* scx = sgo->GetContext();
  return scx ? (JSContext*)scx->GetNativeContext() : nsnull;
}

static void
UnrootObserverSelf(JSContext* aCx, RZObserver* aObs)
{
  if (aObs->selfRooted && aCx) {
    JS_RemoveRoot(aCx, &aObs->selfObj);
    aObs->selfRooted = PR_FALSE;
  }
}

static void
DeliverObserver(RZObserver* aObs)
{
  aObs->eventPending = PR_FALSE;
  if (aObs->disconnected || !aObs->shell || aObs->pending.Count() == 0) {
    JSContext* cx = GetContextFromShell(aObs->shell);
    if (cx) {
      if (inScope) {
    JS_LeaveLocalRootScope(cx);
  }
  UnrootObserverSelf(cx, aObs);
    }
    aObs->ClearPending();
    return;
  }

  JSContext* cx = GetContextFromShell(aObs->shell);
  if (!cx) {
    aObs->ClearPending();
    return;
  }

  nsCOMPtr<nsIJSContextStack> stack =
    do_GetService("@mozilla.org/js/xpc/ContextStack;1");
  PRBool pushed = PR_FALSE;
  if (stack && NS_SUCCEEDED(stack->Push(cx))) {
    pushed = PR_TRUE;
  }

  PRBool inScope = JS_EnterLocalRootScope(cx);
  JSObject* arr = inScope ? JS_NewArrayObject(cx, 0, nsnull) : nsnull;
  if (arr) {
    PRInt32 i;
    for (i = 0; i < aObs->pending.Count(); i++) {
      RZPendingEntry* pe = (RZPendingEntry*)aObs->pending.ElementAt(i);
      JSObject* entry = JS_NewObject(cx, nsnull, nsnull, nsnull);
      if (!entry) break;
      jsval tv = OBJECT_TO_JSVAL(pe->targetObj);
      JS_SetProperty(cx, entry, "target", &tv);
      if (aObs->kind == RZ_OBS_RESIZE) {
        JSObject* cr = MakeDOMRect(cx, pe->rect);
        if (cr) {
          jsval crv = OBJECT_TO_JSVAL(cr);
          JS_SetProperty(cx, entry, "contentRect", &crv);
        }
      } else {
        jsval tmv;
        if (JS_NewNumberValue(cx, pe->timeMs, &tmv)) {
          JS_SetProperty(cx, entry, "time", &tmv);
        }
        JSObject* br = MakeDOMRect(cx, pe->rect);
        JSObject* rb = MakeDOMRect(cx, pe->rootRect);
        JSObject* ir = MakeDOMRect(cx, pe->interRect);
        if (br) {
          jsval v = OBJECT_TO_JSVAL(br);
          JS_SetProperty(cx, entry, "boundingClientRect", &v);
        }
        if (rb) {
          jsval v = OBJECT_TO_JSVAL(rb);
          JS_SetProperty(cx, entry, "rootBounds", &v);
        }
        if (ir) {
          jsval v = OBJECT_TO_JSVAL(ir);
          JS_SetProperty(cx, entry, "intersectionRect", &v);
        }
        jsval rv;
        if (JS_NewNumberValue(cx, pe->ratio, &rv)) {
          JS_SetProperty(cx, entry, "intersectionRatio", &rv);
        }
        jsval iv = pe->isIntersecting ? JSVAL_TRUE : JSVAL_FALSE;
        JS_SetProperty(cx, entry, "isIntersecting", &iv);
      }
      jsval ev = OBJECT_TO_JSVAL(entry);
      JS_SetElement(cx, arr, (jsint)i, &ev);
    }
    aObs->ClearPending();

    jsval args[2];
    args[0] = OBJECT_TO_JSVAL(arr);
    args[1] = OBJECT_TO_JSVAL(aObs->selfObj);
    jsval rval = JSVAL_VOID;
    JS_CallFunctionValue(cx, aObs->selfObj, aObs->callback, 2, args, &rval);
  } else {
    aObs->ClearPending();
  }

  if (inScope) {
    JS_LeaveLocalRootScope(cx);
  }
  UnrootObserverSelf(cx, aObs);
  if (pushed) {
    JSContext* popped = nsnull;
    stack->Pop(&popped);
  }
}

struct RZObserverEvent : public PLEvent {
  RZObserver* obs;
};

static void* PR_CALLBACK
HandleObserverPLEvent(PLEvent* aEvent)
{
  RZObserverEvent* ev = (RZObserverEvent*)aEvent;
  if (ev->obs) {
    DeliverObserver(ev->obs);
  }
  return nsnull;
}

static void PR_CALLBACK
DestroyObserverPLEvent(PLEvent* aEvent)
{
  delete (RZObserverEvent*)aEvent;
}

static void
ScheduleObserverDelivery(RZObserver* aObs)
{
  if (aObs->eventPending || aObs->disconnected || !aObs->shell) {
    return;
  }
  JSContext* cx = GetContextFromShell(aObs->shell);
  if (!cx) return;

  nsCOMPtr<nsIEventQueueService> eqs =
    do_GetService("@mozilla.org/event-queue-service;1");
  if (!eqs) return;
  nsCOMPtr<nsIEventQueue> eq;
  if (NS_FAILED(eqs->GetSpecialEventQueue(
        nsIEventQueueService::UI_THREAD_EVENT_QUEUE, getter_AddRefs(eq))) || !eq) {
    return;
  }

  RZObserverEvent* ev = new RZObserverEvent();
  if (!ev) return;
  ev->obs = aObs;
  if (!aObs->selfRooted) {
    if (JS_AddNamedRoot(cx, &aObs->selfObj, "RZObserver")) {
      aObs->selfRooted = PR_TRUE;
    }
  }
  aObs->eventPending = PR_TRUE;
  PL_InitEvent(ev, nsnull, HandleObserverPLEvent, DestroyObserverPLEvent);
  if (NS_FAILED(eq->PostEvent(ev))) {
    aObs->eventPending = PR_FALSE;
    if (inScope) {
    JS_LeaveLocalRootScope(cx);
  }
  UnrootObserverSelf(cx, aObs);
    delete ev;
  }
}

static PRBool
GetElementRectInViewport(nsIPresShell* aShell, nsIContent* aContent,
                         RZRectD& aOutRect, RZRectD& aOutViewport)
{
  if (!aShell || !aContent) return PR_FALSE;
  nsIFrame* frame = nsnull;
  aShell->GetPrimaryFrameFor(aContent, &frame);
  if (!frame) return PR_FALSE;
  nsIFrame* root = aShell->GetRootFrame();
  nsPoint off = root ? frame->GetOffsetTo(root) : frame->GetPosition();
  nsSize size = frame->GetSize();
  nsSize rootSize = root ? root->GetSize() : nsSize(0, 0);

  double x = (double)off.x;
  double y = (double)off.y;
  double w = (double)size.width;
  double h = (double)size.height;
  double vw = (double)rootSize.width;
  double vh = (double)rootSize.height;

  if (root) {
    nsIScrollableFrame* scroll = nsnull;
    if (NS_SUCCEEDED(root->QueryInterface(NS_GET_IID(nsIScrollableFrame),
                                          (void**)&scroll)) && scroll) {
      nsPoint scrollPos = scroll->GetScrollPosition();
      x -= (double)scrollPos.x;
      y -= (double)scrollPos.y;
      NS_RELEASE(scroll);
    }
  }

  nsPresContext* pc = aShell->GetPresContext();
  double tw2px = pc ? (double)pc->TwipsToPixels() : (1.0 / 15.0);
  aOutRect.x = x * tw2px;
  aOutRect.y = y * tw2px;
  aOutRect.w = w * tw2px;
  aOutRect.h = h * tw2px;
  aOutViewport.x = 0.0;
  aOutViewport.y = 0.0;
  aOutViewport.w = vw * tw2px;
  aOutViewport.h = vh * tw2px;
  return PR_TRUE;
}

static void
EvaluateResizeObserver(RZObserver* aObs, nsIPresShell* aShell)
{
  JSContext* cx = GetContextFromShell(aShell);
  if (!cx) return;
  nsPresContext* pc = aShell->GetPresContext();
  double tw2px = pc ? (double)pc->TwipsToPixels() : (1.0 / 15.0);

  PRInt32 i;
  for (i = 0; i < aObs->targets.Count(); i++) {
    RZObservedTarget* t = (RZObservedTarget*)aObs->targets.ElementAt(i);
    nsCOMPtr<nsIContent> content = dont_AddRef(UnwrapContent(cx, t->targetObj));
    if (!content || content->GetCurrentDoc() != aShell->GetDocument()) {
      continue;
    }
    nsIFrame* frame = nsnull;
    aShell->GetPrimaryFrameFor(content, &frame);
    if (!frame) continue;
    nsRect mRect = frame->GetRect();
    double w = floor((double)mRect.width * tw2px + 0.5);
    double h = floor((double)mRect.height * tw2px + 0.5);
    if (!t->hasLast || fabs(t->lastWidth - w) > 0.5 || fabs(t->lastHeight - h) > 0.5) {
      t->hasLast = PR_TRUE;
      t->lastWidth = w;
      t->lastHeight = h;
      RZPendingEntry* pe = new RZPendingEntry();
      if (pe) {
        pe->targetObj = t->targetObj;
        pe->rect.x = 0.0;
        pe->rect.y = 0.0;
        pe->rect.w = w;
        pe->rect.h = h;
        aObs->pending.AppendElement(pe);
      }
    }
  }
  if (aObs->pending.Count() > 0) {
    ScheduleObserverDelivery(aObs);
  }
}

static void
EvaluateIntersectionObserver(RZObserver* aObs, nsIPresShell* aShell)
{
  JSContext* cx = GetContextFromShell(aShell);
  if (!cx) return;

  RZRectD customRoot = { 0, 0, 0, 0 };
  PRBool hasCustomRoot = PR_FALSE;
  if (aObs->rootObj) {
    nsCOMPtr<nsIContent> rootContent = dont_AddRef(UnwrapContent(cx, aObs->rootObj));
    RZRectD dummyVp;
    if (rootContent && GetElementRectInViewport(aShell, rootContent, customRoot, dummyVp)) {
      hasCustomRoot = PR_TRUE;
    }
  }

  PRInt32 i;
  for (i = 0; i < aObs->targets.Count(); i++) {
    RZObservedTarget* t = (RZObservedTarget*)aObs->targets.ElementAt(i);
    nsCOMPtr<nsIContent> content = dont_AddRef(UnwrapContent(cx, t->targetObj));
    if (!content || content->GetCurrentDoc() != aShell->GetDocument()) {
      continue;
    }
    RZRectD targetRect, vpRect;
    if (!GetElementRectInViewport(aShell, content, targetRect, vpRect)) {
      continue;
    }
    RZRectD rootRect = hasCustomRoot ? customRoot : vpRect;
    double x1 = targetRect.x > rootRect.x ? targetRect.x : rootRect.x;
    double y1 = targetRect.y > rootRect.y ? targetRect.y : rootRect.y;
    double x2 = (targetRect.x + targetRect.w) < (rootRect.x + rootRect.w)
              ? (targetRect.x + targetRect.w) : (rootRect.x + rootRect.w);
    double y2 = (targetRect.y + targetRect.h) < (rootRect.y + rootRect.h)
              ? (targetRect.y + targetRect.h) : (rootRect.y + rootRect.h);
    RZRectD inter = { 0, 0, 0, 0 };
    if (x2 > x1 && y2 > y1) {
      inter.x = x1;
      inter.y = y1;
      inter.w = x2 - x1;
      inter.h = y2 - y1;
    }
    double area = targetRect.w * targetRect.h;
    double ratio = (area > 0.0) ? ((inter.w * inter.h) / area) : 0.0;
    PRBool isIntersecting = (inter.w > 0.0 && inter.h > 0.0) ? PR_TRUE : PR_FALSE;

    PRBool changed = PR_FALSE;
    if (!t->hasLast || t->lastIntersecting != isIntersecting) {
      changed = PR_TRUE;
    } else {
      PRInt32 k;
      for (k = 0; k < aObs->thresholds.Count(); k++) {
        double th = *(double*)aObs->thresholds.ElementAt(k);
        PRBool wasAbove = (t->lastRatio >= th && (th > 0.0 || t->lastIntersecting));
        PRBool nowAbove = (ratio >= th && (th > 0.0 || isIntersecting));
        if (wasAbove != nowAbove) {
          changed = PR_TRUE;
          break;
        }
      }
      if (!changed && fabs(t->lastRatio - ratio) > 0.001) {
        changed = PR_TRUE;
      }
    }

    if (changed) {
      t->hasLast = PR_TRUE;
      t->lastIntersecting = isIntersecting;
      t->lastRatio = ratio;
      RZPendingEntry* pe = new RZPendingEntry();
      if (pe) {
        pe->targetObj = t->targetObj;
        pe->timeMs = (double)(PR_Now() / 1000);
        pe->rect = targetRect;
        pe->rootRect = rootRect;
        pe->interRect = inter;
        pe->ratio = ratio;
        pe->isIntersecting = isIntersecting;
        aObs->pending.AppendElement(pe);
      }
    }
  }
  if (aObs->pending.Count() > 0) {
    ScheduleObserverDelivery(aObs);
  }
}

/* ---- PresShell hooks (called from layout/base/nsPresShell.cpp) ---- */

void
RZNotifyPresShellReflow(nsIPresShell* aShell)
{
  if (!aShell || sAllObservers.Count() == 0) {
    return;
  }
  PRInt32 i;
  for (i = 0; i < sAllObservers.Count(); i++) {
    RZObserver* obs = (RZObserver*)sAllObservers.ElementAt(i);
    if (!obs || obs->disconnected || obs->shell != aShell) {
      continue;
    }
    if (obs->kind == RZ_OBS_RESIZE) {
      EvaluateResizeObserver(obs, aShell);
    } else {
      EvaluateIntersectionObserver(obs, aShell);
    }
  }
}

void
RZNotifyPresShellScroll(nsIPresShell* aShell)
{
  if (!aShell || sAllObservers.Count() == 0) {
    return;
  }
  PRInt32 i;
  for (i = 0; i < sAllObservers.Count(); i++) {
    RZObserver* obs = (RZObserver*)sAllObservers.ElementAt(i);
    if (!obs || obs->disconnected || obs->shell != aShell) {
      continue;
    }
    if (obs->kind == RZ_OBS_INTERSECTION) {
      EvaluateIntersectionObserver(obs, aShell);
    }
  }
}

void
RZNotifyPresShellDestroy(nsIPresShell* aShell)
{
  if (!aShell || sAllObservers.Count() == 0) {
    return;
  }
  JSContext* cx = GetContextFromShell(aShell);
  PRInt32 i;
  for (i = sAllObservers.Count() - 1; i >= 0; i--) {
    RZObserver* obs = (RZObserver*)sAllObservers.ElementAt(i);
    if (obs && obs->shell == aShell) {
      obs->disconnected = PR_TRUE;
      obs->shell = nsnull;
      obs->callback = JSVAL_VOID;
      obs->rootObj = nsnull;
      obs->ClearTargets();
      obs->ClearPending();
      if (cx) {
        UnrootObserverSelf(cx, obs);
      }
      sAllObservers.RemoveElementAt(i);
    }
  }
}

/* ---- JSClass & Methods ---- */

static void
Obs_Finalize(JSContext* aCx, JSObject* aObj)
{
  RZObserver* obs = (RZObserver*)JS_GetPrivate(aCx, aObj);
  if (obs) {
    obs->Unregister();
    delete obs;
  }
}

static uint32
Obs_Mark(JSContext* aCx, JSObject* aObj, void* aArg)
{
  RZObserver* obs = (RZObserver*)JS_GetPrivate(aCx, aObj);
  if (obs && !obs->disconnected) {
    if (!JSVAL_IS_PRIMITIVE(obs->callback)) {
      JS_MarkGCThing(aCx, JSVAL_TO_GCTHING(obs->callback), "RZObsCallback", aArg);
    }
    if (obs->rootObj) {
      JS_MarkGCThing(aCx, obs->rootObj, "RZObsRoot", aArg);
    }
    PRInt32 i;
    for (i = 0; i < obs->targets.Count(); i++) {
      RZObservedTarget* t = (RZObservedTarget*)obs->targets.ElementAt(i);
      if (t && t->targetObj) {
        JS_MarkGCThing(aCx, t->targetObj, "RZObsTarget", aArg);
      }
    }
  }
  return 0;
}

static JSClass sResizeObserverClass = {
  "ResizeObserver",
  JSCLASS_HAS_PRIVATE,
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, Obs_Finalize,
  nsnull, nsnull, nsnull, nsnull, nsnull, nsnull,
  Obs_Mark, nsnull
};

static JSClass sIntersectionObserverClass = {
  "IntersectionObserver",
  JSCLASS_HAS_PRIVATE,
  JS_PropertyStub, JS_PropertyStub, JS_PropertyStub, JS_PropertyStub,
  JS_EnumerateStub, JS_ResolveStub, JS_ConvertStub, Obs_Finalize,
  nsnull, nsnull, nsnull, nsnull, nsnull, nsnull,
  Obs_Mark, nsnull
};

static RZObserver*
GetObserver(JSContext* aCx, JSObject* aObj, JSClass* aCls)
{
  RZObserver* obs = (RZObserver*)JS_GetInstancePrivate(aCx, aObj, aCls, nsnull);
  if (!obs) {
    JS_ReportError(aCx, "TypeError: illegal invocation on Observer");
  }
  return obs;
}

static JSBool
Obs_CtorCommon(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
               jsval* aRval, RZObserverKind aKind)
{
  if (!JS_IsConstructing(aCx)) {
    JS_ReportError(aCx, "TypeError: Observer constructor requires new");
    return JS_FALSE;
  }
  if (aArgc < 1 || !JSVAL_IS_OBJECT(aArgv[0]) || JSVAL_IS_NULL(aArgv[0]) ||
      !JS_ObjectIsFunction(aCx, JSVAL_TO_OBJECT(aArgv[0]))) {
    JS_ReportError(aCx, "TypeError: Observer callback must be a function");
    return JS_FALSE;
  }

  RZObserver* obs = new RZObserver(aKind, aObj, aArgv[0]);
  if (!obs) {
    JS_ReportOutOfMemory(aCx);
    return JS_FALSE;
  }

  if (aKind == RZ_OBS_INTERSECTION) {
    JSObject* opts = (aArgc >= 2 && JSVAL_IS_OBJECT(aArgv[1]) && !JSVAL_IS_NULL(aArgv[1]))
                   ? JSVAL_TO_OBJECT(aArgv[1]) : nsnull;
    jsval rootVal = JSVAL_NULL;
    if (opts && JS_GetProperty(aCx, opts, "root", &rootVal) &&
        JSVAL_IS_OBJECT(rootVal) && !JSVAL_IS_NULL(rootVal)) {
      obs->rootObj = JSVAL_TO_OBJECT(rootVal);
    }
    JS_SetProperty(aCx, aObj, "root", &rootVal);

    jsval thVal = JSVAL_VOID;
    if (opts && JS_GetProperty(aCx, opts, "threshold", &thVal) &&
        !JSVAL_IS_VOID(thVal) && !JSVAL_IS_NULL(thVal)) {
      if (JSVAL_IS_NUMBER(thVal)) {
        jsdouble d = 0.0;
        if (JS_ValueToNumber(aCx, thVal, &d)) {
          double* p = new double(d);
          if (p) obs->thresholds.AppendElement(p);
        }
      } else if (JSVAL_IS_OBJECT(thVal)) {
        JSObject* thObj = JSVAL_TO_OBJECT(thVal);
        jsuint len = 0;
        if (JS_GetArrayLength(aCx, thObj, &len)) {
          jsuint i;
          for (i = 0; i < len; i++) {
            jsval elem = JSVAL_VOID;
            jsdouble d = 0.0;
            if (JS_GetElement(aCx, thObj, (jsint)i, &elem) &&
                JS_ValueToNumber(aCx, elem, &d)) {
              double* p = new double(d);
              if (p) obs->thresholds.AppendElement(p);
            }
          }
        }
      }
    }
    if (obs->thresholds.Count() == 0) {
      double* p = new double(0.0);
      if (p) obs->thresholds.AppendElement(p);
    }
    if (JS_EnterLocalRootScope(aCx)) {
      JSObject* thArr = JS_NewArrayObject(aCx, 0, nsnull);
      if (thArr) {
        PRInt32 i;
        for (i = 0; i < obs->thresholds.Count(); i++) {
          jsval nv;
          if (JS_NewNumberValue(aCx, *(double*)obs->thresholds.ElementAt(i), &nv)) {
            JS_SetElement(aCx, thArr, (jsint)i, &nv);
          }
        }
        jsval thArrVal = OBJECT_TO_JSVAL(thArr);
        JS_SetProperty(aCx, aObj, "thresholds", &thArrVal);
      }
      JS_LeaveLocalRootScope(aCx);
    }
  }

  JS_SetPrivate(aCx, aObj, obs);
  sAllObservers.AppendElement(obs);
  *aRval = OBJECT_TO_JSVAL(aObj);
  return JS_TRUE;
}

static JSBool
RO_Ctor(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_CtorCommon(aCx, aObj, aArgc, aArgv, aRval, RZ_OBS_RESIZE);
}

static JSBool
IO_Ctor(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_CtorCommon(aCx, aObj, aArgc, aArgv, aRval, RZ_OBS_INTERSECTION);
}

static JSBool
Obs_Observe(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
            jsval* aRval, JSClass* aCls)
{
  RZObserver* obs = GetObserver(aCx, aObj, aCls);
  if (!obs) return JS_FALSE;
  if (aArgc < 1 || !JSVAL_IS_OBJECT(aArgv[0]) || JSVAL_IS_NULL(aArgv[0])) {
    *aRval = JSVAL_VOID;
    return JS_TRUE;
  }
  JSObject* targetObj = JSVAL_TO_OBJECT(aArgv[0]);
  PRInt32 i;
  for (i = 0; i < obs->targets.Count(); i++) {
    RZObservedTarget* t = (RZObservedTarget*)obs->targets.ElementAt(i);
    if (t->targetObj == targetObj) {
      *aRval = JSVAL_VOID;
      return JS_TRUE;
    }
  }

  nsCOMPtr<nsIContent> content = dont_AddRef(UnwrapContent(aCx, targetObj));
  if (content) {
    nsIDocument* doc = content->GetCurrentDoc();
    if (doc && !obs->shell) {
      obs->shell = doc->GetShellAt(0);
    }
  }

  obs->disconnected = PR_FALSE;
  if (sAllObservers.IndexOf(obs) < 0) {
    sAllObservers.AppendElement(obs);
  }

  RZObservedTarget* t = new RZObservedTarget();
  if (t) {
    t->targetObj = targetObj;
    t->hasLast = PR_FALSE;
    t->lastWidth = 0.0;
    t->lastHeight = 0.0;
    t->lastIntersecting = PR_FALSE;
    t->lastRatio = 0.0;
    obs->targets.AppendElement(t);
  }
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
Obs_Unobserve(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
              jsval* aRval, JSClass* aCls)
{
  RZObserver* obs = GetObserver(aCx, aObj, aCls);
  if (!obs) return JS_FALSE;
  if (aArgc >= 1 && JSVAL_IS_OBJECT(aArgv[0]) && !JSVAL_IS_NULL(aArgv[0])) {
    JSObject* targetObj = JSVAL_TO_OBJECT(aArgv[0]);
    PRInt32 i;
    for (i = 0; i < obs->targets.Count(); i++) {
      RZObservedTarget* t = (RZObservedTarget*)obs->targets.ElementAt(i);
      if (t->targetObj == targetObj) {
        obs->targets.RemoveElementAt(i);
        delete t;
        break;
      }
    }
  }
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
Obs_Disconnect(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv,
               jsval* aRval, JSClass* aCls)
{
  RZObserver* obs = GetObserver(aCx, aObj, aCls);
  if (!obs) return JS_FALSE;
  obs->disconnected = PR_TRUE;
  obs->ClearTargets();
  obs->ClearPending();
  obs->Unregister();
  *aRval = JSVAL_VOID;
  return JS_TRUE;
}

static JSBool
RO_Observe(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_Observe(aCx, aObj, aArgc, aArgv, aRval, &sResizeObserverClass);
}

static JSBool
RO_Unobserve(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_Unobserve(aCx, aObj, aArgc, aArgv, aRval, &sResizeObserverClass);
}

static JSBool
RO_Disconnect(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_Disconnect(aCx, aObj, aArgc, aArgv, aRval, &sResizeObserverClass);
}

static JSBool
IO_Observe(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_Observe(aCx, aObj, aArgc, aArgv, aRval, &sIntersectionObserverClass);
}

static JSBool
IO_Unobserve(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_Unobserve(aCx, aObj, aArgc, aArgv, aRval, &sIntersectionObserverClass);
}

static JSBool
IO_Disconnect(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  return Obs_Disconnect(aCx, aObj, aArgc, aArgv, aRval, &sIntersectionObserverClass);
}

static JSBool
IO_TakeRecords(JSContext* aCx, JSObject* aObj, uintN aArgc, jsval* aArgv, jsval* aRval)
{
  RZObserver* obs = GetObserver(aCx, aObj, &sIntersectionObserverClass);
  if (!obs) return JS_FALSE;
  JSObject* arr = JS_NewArrayObject(aCx, 0, nsnull);
  if (!arr) return JS_FALSE;
  obs->ClearPending();
  *aRval = OBJECT_TO_JSVAL(arr);
  return JS_TRUE;
}

static JSFunctionSpec sROFuncs[] = {
  { "observe",    RO_Observe,    1, 0, 0 },
  { "unobserve",  RO_Unobserve,  1, 0, 0 },
  { "disconnect", RO_Disconnect, 0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

static JSFunctionSpec sIOFuncs[] = {
  { "observe",     IO_Observe,     1, 0, 0 },
  { "unobserve",   IO_Unobserve,   1, 0, 0 },
  { "disconnect",  IO_Disconnect,  0, 0, 0 },
  { "takeRecords", IO_TakeRecords, 0, 0, 0 },
  { nsnull, nsnull, 0, 0, 0 }
};

PRBool
RZInstallObserversShim(nsGlobalWindow* aWin, JSObject* aGlobal)
{
  JSContext* cx = nsnull;
  nsCOMPtr<nsIJSContextStack> stack =
    do_GetService("@mozilla.org/js/xpc/ContextStack;1");
  if (stack) {
    stack->Peek(&cx);
  }
  if (!cx || !aGlobal) {
    return PR_FALSE;
  }

  jsval existing = JSVAL_VOID;
  if (JS_GetProperty(cx, aGlobal, "IntersectionObserver", &existing) &&
      JSVAL_IS_OBJECT(existing) && !JSVAL_IS_NULL(existing)) {
    return PR_TRUE;
  }

  if (!JS_InitClass(cx, aGlobal, nsnull, &sIntersectionObserverClass,
                    IO_Ctor, 1, nsnull, sIOFuncs, nsnull, nsnull)) {
    return PR_FALSE;
  }
  if (!JS_InitClass(cx, aGlobal, nsnull, &sResizeObserverClass,
                    RO_Ctor, 1, nsnull, sROFuncs, nsnull, nsnull)) {
    return PR_FALSE;
  }
  return PR_TRUE;
}
