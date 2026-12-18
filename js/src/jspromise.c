/* -*- Mode: C; tab-width: 8; indent-tabs-mode: nil; c-basic-offset: 4 -*-
 *
 * ***** BEGIN LICENSE BLOCK *****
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

/* RetroZilla (card 089): Native ES6 Promise and FIFO microtask queue. */

#include <stdlib.h>
#include "jspromise.h"
#include "jscntxt.h"
#include "jsgc.h"
#include "jsfun.h"
#include "jsobj.h"
#include "jsarray.h"
#include "jsatom.h"
#include "jsiter.h"
#include "jsexn.h"
#include "jsstr.h"

#define PROMISE_PENDING   0
#define PROMISE_FULFILLED 1
#define PROMISE_REJECTED  2

typedef struct JSPromiseReaction {
    jsval onFulfilled;
    jsval onRejected;
    jsval childPromise;
    struct JSPromiseReaction *next;
} JSPromiseReaction;

typedef struct JSPromiseData {
    int state;
    jsval result;
    JSPromiseReaction *reactionsHead;
    JSPromiseReaction *reactionsTail;
} JSPromiseData;

static JSBool PromiseResolve(JSContext *cx, JSObject *promiseObj, jsval value);
static JSBool PromiseReject(JSContext *cx, JSObject *promiseObj, jsval reason);

/* ------------------------------------------------------------------ */
/* Microtask Queue                                                     */
/* ------------------------------------------------------------------ */

JS_PUBLIC_API(JSBool)
JS_EnqueueMicrotask(JSContext *cx, jsval callback, jsval arg0, jsval arg1)
{
    JSRuntime *rt;
    JSMicrotask *task;

    if (!cx || JSVAL_IS_PRIMITIVE(callback))
        return JS_FALSE;
    rt = cx->runtime;
    task = (JSMicrotask *) malloc(sizeof(JSMicrotask));
    if (!task) {
        JS_ReportOutOfMemory(cx);
        return JS_FALSE;
    }
    task->callback = callback;
    task->arg0 = arg0;
    task->arg1 = arg1;
    task->next = NULL;

    if (rt->microtaskTail) {
        rt->microtaskTail->next = task;
    } else {
        rt->microtaskHead = task;
    }
    rt->microtaskTail = task;
    return JS_TRUE;
}

JS_PUBLIC_API(void)
JS_DrainMicrotasks(JSContext *cx)
{
    JSRuntime *rt;
    JSMicrotask *task;
    jsval argv[2];
    jsval rval;
    uintN argc;

    if (!cx)
        return;
    rt = cx->runtime;
    if (rt->drainingMicrotasks)
        return;

    rt->drainingMicrotasks = JS_TRUE;
    while (rt->microtaskHead) {
        task = rt->microtaskHead;
        rt->microtaskHead = task->next;
        if (!rt->microtaskHead)
            rt->microtaskTail = NULL;

        argv[0] = task->arg0;
        argv[1] = task->arg1;
        if (task->arg0 == JSVAL_VOID && task->arg1 == JSVAL_VOID) {
            argc = 0;
        } else if (task->arg1 == JSVAL_VOID) {
            argc = 1;
        } else {
            argc = 2;
        }
        rval = JSVAL_VOID;
        if (!JS_CallFunctionValue(cx, JS_GetGlobalObject(cx), task->callback, argc, argv, &rval)) {
            if (JS_IsExceptionPending(cx))
                JS_ClearPendingException(cx);
        }
        free(task);
    }
    rt->drainingMicrotasks = JS_FALSE;
}

void
js_MarkMicrotaskQueue(JSContext *cx)
{
    JSRuntime *rt;
    JSMicrotask *task;

    if (!cx || !cx->runtime)
        return;
    rt = cx->runtime;
    for (task = rt->microtaskHead; task; task = task->next) {
        if (JSVAL_IS_GCTHING(task->callback))
            js_MarkGCThing(cx, JSVAL_TO_GCTHING(task->callback));
        if (JSVAL_IS_GCTHING(task->arg0))
            js_MarkGCThing(cx, JSVAL_TO_GCTHING(task->arg0));
        if (JSVAL_IS_GCTHING(task->arg1))
            js_MarkGCThing(cx, JSVAL_TO_GCTHING(task->arg1));
    }
}

static JSBool
global_queueMicrotask(JSContext *cx, JSObject *obj, uintN argc,
                      jsval *argv, jsval *rval)
{
    if (argc < 1 || JS_TypeOfValue(cx, argv[0]) != JSTYPE_FUNCTION) {
        JS_ReportError(cx, "queueMicrotask requires a function argument");
        return JS_FALSE;
    }
    *rval = JSVAL_VOID;
    return JS_EnqueueMicrotask(cx, argv[0], JSVAL_VOID, JSVAL_VOID);
}

/* ------------------------------------------------------------------ */
/* Promise GC & Private Data                                           */
/* ------------------------------------------------------------------ */

static uint32
promise_mark(JSContext *cx, JSObject *obj, void *arg)
{
    JSPromiseData *data;
    JSPromiseReaction *r;

    data = (JSPromiseData *) JS_GetPrivate(cx, obj);
    if (data) {
        if (JSVAL_IS_GCTHING(data->result))
            js_MarkGCThing(cx, JSVAL_TO_GCTHING(data->result));
        for (r = data->reactionsHead; r; r = r->next) {
            if (JSVAL_IS_GCTHING(r->onFulfilled))
                js_MarkGCThing(cx, JSVAL_TO_GCTHING(r->onFulfilled));
            if (JSVAL_IS_GCTHING(r->onRejected))
                js_MarkGCThing(cx, JSVAL_TO_GCTHING(r->onRejected));
            if (JSVAL_IS_GCTHING(r->childPromise))
                js_MarkGCThing(cx, JSVAL_TO_GCTHING(r->childPromise));
        }
    }
    return 0;
}

static void
promise_finalize(JSContext *cx, JSObject *obj)
{
    JSPromiseData *data;
    JSPromiseReaction *r;
    JSPromiseReaction *next;

    data = (JSPromiseData *) JS_GetPrivate(cx, obj);
    if (data) {
        for (r = data->reactionsHead; r; r = next) {
            next = r->next;
            free(r);
        }
        free(data);
        JS_SetPrivate(cx, obj, NULL);
    }
}

JSClass js_PromiseClass = {
    "Promise",
    JSCLASS_HAS_PRIVATE,
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   promise_finalize,
    NULL,             NULL,             NULL,             NULL,
    NULL,             NULL,             promise_mark,     NULL
};

/* Helper class for internal bound callbacks (resolve/reject/reactions) */
static JSClass promise_helper_class = {
    "PromiseHelper",
    JSCLASS_HAS_RESERVED_SLOTS(4),
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   JS_FinalizeStub,
    JSCLASS_NO_OPTIONAL_MEMBERS
};

static JSObject *
CreatePromiseObject(JSContext *cx, JSObject *proto)
{
    JSObject *obj;
    JSPromiseData *data;

    if (!proto) {
        jsval pval;
        JSObject *global = JS_GetGlobalObject(cx);
        if (global && JS_GetProperty(cx, global, "Promise", &pval) &&
            !JSVAL_IS_PRIMITIVE(pval)) {
            jsval protoVal;
            if (JS_GetProperty(cx, JSVAL_TO_OBJECT(pval), "prototype", &protoVal) &&
                !JSVAL_IS_PRIMITIVE(protoVal)) {
                proto = JSVAL_TO_OBJECT(protoVal);
            }
        }
    }
    obj = JS_NewObject(cx, &js_PromiseClass, proto, NULL);
    if (!obj)
        return NULL;
    data = (JSPromiseData *) malloc(sizeof(JSPromiseData));
    if (!data) {
        JS_ReportOutOfMemory(cx);
        return NULL;
    }
    data->state = PROMISE_PENDING;
    data->result = JSVAL_VOID;
    data->reactionsHead = NULL;
    data->reactionsTail = NULL;
    JS_SetPrivate(cx, obj, data);
    return obj;
}

static JSBool
SettledFlagCheck(JSContext *cx, JSObject *guardObj)
{
    jsval settled;
    if (!JS_GetReservedSlot(cx, guardObj, 1, &settled))
        return JS_FALSE;
    if (settled == JSVAL_TRUE)
        return JS_FALSE;
    JS_SetReservedSlot(cx, guardObj, 1, JSVAL_TRUE);
    return JS_TRUE;
}

static JSBool
ResolveFnWrapper(JSContext *cx, JSObject *obj, uintN argc,
                 jsval *argv, jsval *rval)
{
    JSObject *callee;
    JSObject *guardObj;
    jsval guardVal, promVal;
    jsval val;

    callee = JSVAL_TO_OBJECT(argv[-2]);
    guardVal = JS_GetFunctionObject(JS_ValueToFunction(cx, argv[-2]))
               ? JSVAL_VOID : JSVAL_VOID;
    (void)guardVal;
    guardObj = JS_GetParent(cx, callee);
    if (!guardObj || !SettledFlagCheck(cx, guardObj)) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    if (!JS_GetReservedSlot(cx, guardObj, 0, &promVal) ||
        JSVAL_IS_PRIMITIVE(promVal)) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    val = (argc > 0) ? argv[0] : JSVAL_VOID;
    *rval = JSVAL_VOID;
    return PromiseResolve(cx, JSVAL_TO_OBJECT(promVal), val);
}

static JSBool
RejectFnWrapper(JSContext *cx, JSObject *obj, uintN argc,
                jsval *argv, jsval *rval)
{
    JSObject *callee;
    JSObject *guardObj;
    jsval promVal;
    jsval reason;

    callee = JSVAL_TO_OBJECT(argv[-2]);
    guardObj = JS_GetParent(cx, callee);
    if (!guardObj || !SettledFlagCheck(cx, guardObj)) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    if (!JS_GetReservedSlot(cx, guardObj, 0, &promVal) ||
        JSVAL_IS_PRIMITIVE(promVal)) {
        *rval = JSVAL_VOID;
        return JS_TRUE;
    }
    reason = (argc > 0) ? argv[0] : JSVAL_VOID;
    *rval = JSVAL_VOID;
    return PromiseReject(cx, JSVAL_TO_OBJECT(promVal), reason);
}

static JSBool
CreateResolveRejectPair(JSContext *cx, JSObject *promiseObj,
                        jsval *outResolve, jsval *outReject)
{
    JSObject *guardObj;
    JSFunction *resFun;
    JSFunction *rejFun;
    jsval roots[2];
    JSTempValueRooter tvr;
    JSBool ok;

    guardObj = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    if (!guardObj)
        return JS_FALSE;
    JS_SetReservedSlot(cx, guardObj, 0, OBJECT_TO_JSVAL(promiseObj));
    JS_SetReservedSlot(cx, guardObj, 1, JSVAL_FALSE);

    roots[0] = OBJECT_TO_JSVAL(guardObj);
    roots[1] = JSVAL_VOID;
    ok = JS_FALSE;
    JS_PUSH_TEMP_ROOT(cx, 2, roots, &tvr);

    resFun = JS_NewFunction(cx, ResolveFnWrapper, 1, JSFUN_BOUND_METHOD, guardObj, NULL);
    if (!resFun)
        goto out;
    roots[1] = OBJECT_TO_JSVAL(JS_GetFunctionObject(resFun));
    rejFun = JS_NewFunction(cx, RejectFnWrapper, 1, JSFUN_BOUND_METHOD, guardObj, NULL);
    if (!rejFun)
        goto out;

    *outResolve = roots[1];
    *outReject = OBJECT_TO_JSVAL(JS_GetFunctionObject(rejFun));
    ok = JS_TRUE;
out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
ReactionRunner(JSContext *cx, JSObject *obj, uintN argc,
               jsval *argv, jsval *rval)
{
    JSObject *callee;
    JSObject *box;
    jsval stateVal, resultVal, onFul, onRej, childVal, handler, cbRes, exn;
    JSBool isFulfilled;

    callee = JSVAL_TO_OBJECT(argv[-2]);
    box = JS_GetParent(cx, callee);
    if (!box)
        return JS_TRUE;

    JS_GetReservedSlot(cx, box, 0, &childVal);
    JS_GetReservedSlot(cx, box, 1, &onFul);
    JS_GetReservedSlot(cx, box, 2, &onRej);
    JS_GetReservedSlot(cx, box, 3, &stateVal);
    resultVal = (argc > 0) ? argv[0] : JSVAL_VOID;

    isFulfilled = (stateVal == INT_TO_JSVAL(PROMISE_FULFILLED));
    handler = isFulfilled ? onFul : onRej;

    *rval = JSVAL_VOID;
    if (JSVAL_IS_PRIMITIVE(handler) ||
        JS_TypeOfValue(cx, handler) != JSTYPE_FUNCTION) {
        if (isFulfilled) {
            return PromiseResolve(cx, JSVAL_TO_OBJECT(childVal), resultVal);
        } else {
            return PromiseReject(cx, JSVAL_TO_OBJECT(childVal), resultVal);
        }
    }

    cbRes = JSVAL_VOID;
    if (!JS_CallFunctionValue(cx, JS_GetGlobalObject(cx), handler, 1, &resultVal, &cbRes)) {
        if (JS_IsExceptionPending(cx) && JS_GetPendingException(cx, &exn)) {
            JS_ClearPendingException(cx);
            return PromiseReject(cx, JSVAL_TO_OBJECT(childVal), exn);
        }
        return PromiseReject(cx, JSVAL_TO_OBJECT(childVal), JSVAL_VOID);
    }
    return PromiseResolve(cx, JSVAL_TO_OBJECT(childVal), cbRes);
}

static JSBool
ScheduleReaction(JSContext *cx, int state, jsval result,
                 jsval childPromise, jsval onFulfilled, jsval onRejected)
{
    JSObject *box;
    JSFunction *runner;

    box = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    if (!box)
        return JS_FALSE;
    JS_SetReservedSlot(cx, box, 0, childPromise);
    JS_SetReservedSlot(cx, box, 1, onFulfilled);
    JS_SetReservedSlot(cx, box, 2, onRejected);
    JS_SetReservedSlot(cx, box, 3, INT_TO_JSVAL(state));

    runner = JS_NewFunction(cx, ReactionRunner, 1, JSFUN_BOUND_METHOD, box, NULL);
    if (!runner)
        return JS_FALSE;
    return JS_EnqueueMicrotask(cx, OBJECT_TO_JSVAL(JS_GetFunctionObject(runner)),
                               result, JSVAL_VOID);
}

static void
TriggerReactions(JSContext *cx, JSPromiseData *data)
{
    JSPromiseReaction *r;
    JSPromiseReaction *next;

    r = data->reactionsHead;
    data->reactionsHead = NULL;
    data->reactionsTail = NULL;
    while (r) {
        next = r->next;
        ScheduleReaction(cx, data->state, data->result,
                         r->childPromise, r->onFulfilled, r->onRejected);
        free(r);
        r = next;
    }
}

static JSBool
ThenableJobRunner(JSContext *cx, JSObject *obj, uintN argc,
                  jsval *argv, jsval *rval)
{
    JSObject *callee;
    JSObject *box;
    jsval thenable, thenFn, promVal, resFn, rejFn, callArgs[2], callRet, exn;

    callee = JSVAL_TO_OBJECT(argv[-2]);
    box = JS_GetParent(cx, callee);
    if (!box)
        return JS_TRUE;

    JS_GetReservedSlot(cx, box, 0, &promVal);
    JS_GetReservedSlot(cx, box, 1, &thenable);
    JS_GetReservedSlot(cx, box, 2, &thenFn);

    *rval = JSVAL_VOID;
    if (!CreateResolveRejectPair(cx, JSVAL_TO_OBJECT(promVal), &resFn, &rejFn))
        return JS_FALSE;

    callArgs[0] = resFn;
    callArgs[1] = rejFn;
    callRet = JSVAL_VOID;
    if (!JS_CallFunctionValue(cx, JSVAL_TO_OBJECT(thenable), thenFn,
                              2, callArgs, &callRet)) {
        if (JS_IsExceptionPending(cx) && JS_GetPendingException(cx, &exn)) {
            JS_ClearPendingException(cx);
            JS_CallFunctionValue(cx, JS_GetGlobalObject(cx), rejFn, 1, &exn, &callRet);
        }
    }
    return JS_TRUE;
}

static JSBool
PromiseResolve(JSContext *cx, JSObject *promiseObj, jsval value)
{
    JSPromiseData *data;
    jsval thenVal, exn;

    data = (JSPromiseData *) JS_GetPrivate(cx, promiseObj);
    if (!data || data->state != PROMISE_PENDING)
        return JS_TRUE;

    if (value == OBJECT_TO_JSVAL(promiseObj)) {
        JS_ReportError(cx, "Chaining cycle detected for promise");
        if (JS_GetPendingException(cx, &exn)) {
            JS_ClearPendingException(cx);
            return PromiseReject(cx, promiseObj, exn);
        }
        return PromiseReject(cx, promiseObj, JSVAL_VOID);
    }

    if (JSVAL_IS_OBJECT(value) && !JSVAL_IS_NULL(value)) {
        if (!JS_GetProperty(cx, JSVAL_TO_OBJECT(value), "then", &thenVal)) {
            if (JS_IsExceptionPending(cx) && JS_GetPendingException(cx, &exn)) {
                JS_ClearPendingException(cx);
                return PromiseReject(cx, promiseObj, exn);
            }
            return PromiseReject(cx, promiseObj, JSVAL_VOID);
        }
        if (JS_TypeOfValue(cx, thenVal) == JSTYPE_FUNCTION) {
            JSObject *box;
            JSFunction *job;

            box = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
            if (!box)
                return JS_FALSE;
            JS_SetReservedSlot(cx, box, 0, OBJECT_TO_JSVAL(promiseObj));
            JS_SetReservedSlot(cx, box, 1, value);
            JS_SetReservedSlot(cx, box, 2, thenVal);
            job = JS_NewFunction(cx, ThenableJobRunner, 0, JSFUN_BOUND_METHOD, box, NULL);
            if (!job)
                return JS_FALSE;
            return JS_EnqueueMicrotask(cx,
                                       OBJECT_TO_JSVAL(JS_GetFunctionObject(job)),
                                       JSVAL_VOID, JSVAL_VOID);
        }
    }

    data->state = PROMISE_FULFILLED;
    data->result = value;
    TriggerReactions(cx, data);
    return JS_TRUE;
}

static JSBool
PromiseReject(JSContext *cx, JSObject *promiseObj, jsval reason)
{
    JSPromiseData *data;

    data = (JSPromiseData *) JS_GetPrivate(cx, promiseObj);
    if (!data || data->state != PROMISE_PENDING)
        return JS_TRUE;

    data->state = PROMISE_REJECTED;
    data->result = reason;
    TriggerReactions(cx, data);
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* Promise Constructor & Prototype Methods                             */
/* ------------------------------------------------------------------ */

static JSBool
Promise_ctor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *promObj;
    JSPromiseData *data;
    jsval resFn, rejFn, callArgs[2], callRet, exn;

    if (!(cx->fp && (cx->fp->flags & JSFRAME_CONSTRUCTING))) {
        JS_ReportError(cx, "Promise constructor must be called with new");
        return JS_FALSE;
    }
    if (argc < 1 || JS_TypeOfValue(cx, argv[0]) != JSTYPE_FUNCTION) {
        JS_ReportError(cx, "Promise resolver is not a function");
        return JS_FALSE;
    }

    promObj = obj;
    data = (JSPromiseData *) malloc(sizeof(JSPromiseData));
    if (!data) {
        JS_ReportOutOfMemory(cx);
        return JS_FALSE;
    }
    data->state = PROMISE_PENDING;
    data->result = JSVAL_VOID;
    data->reactionsHead = NULL;
    data->reactionsTail = NULL;
    JS_SetPrivate(cx, promObj, data);

    if (!CreateResolveRejectPair(cx, promObj, &resFn, &rejFn))
        return JS_FALSE;

    callArgs[0] = resFn;
    callArgs[1] = rejFn;
    callRet = JSVAL_VOID;
    if (!JS_CallFunctionValue(cx, JS_GetGlobalObject(cx), argv[0], 2, callArgs, &callRet)) {
        if (JS_IsExceptionPending(cx) && JS_GetPendingException(cx, &exn)) {
            JS_ClearPendingException(cx);
            JS_CallFunctionValue(cx, JS_GetGlobalObject(cx), rejFn, 1, &exn, &callRet);
        }
    }

    *rval = OBJECT_TO_JSVAL(promObj);
    return JS_TRUE;
}

static JSBool
promise_then(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSPromiseData *data;
    JSObject *childObj;
    jsval onFulfilled, onRejected;
    JSPromiseReaction *reaction;

    if (!JS_InstanceOf(cx, obj, &js_PromiseClass, argv)) {
        JS_ReportError(cx, "Promise.prototype.then called on incompatible receiver");
        return JS_FALSE;
    }
    data = (JSPromiseData *) JS_GetPrivate(cx, obj);
    if (!data)
        return JS_FALSE;

    onFulfilled = (argc > 0) ? argv[0] : JSVAL_VOID;
    onRejected = (argc > 1) ? argv[1] : JSVAL_VOID;

    childObj = CreatePromiseObject(cx, NULL);
    if (!childObj)
        return JS_FALSE;

    if (data->state == PROMISE_PENDING) {
        reaction = (JSPromiseReaction *) malloc(sizeof(JSPromiseReaction));
        if (!reaction) {
            JS_ReportOutOfMemory(cx);
            return JS_FALSE;
        }
        reaction->onFulfilled = onFulfilled;
        reaction->onRejected = onRejected;
        reaction->childPromise = OBJECT_TO_JSVAL(childObj);
        reaction->next = NULL;
        if (data->reactionsTail) {
            data->reactionsTail->next = reaction;
        } else {
            data->reactionsHead = reaction;
        }
        data->reactionsTail = reaction;
    } else {
        if (!ScheduleReaction(cx, data->state, data->result,
                              OBJECT_TO_JSVAL(childObj), onFulfilled, onRejected)) {
            return JS_FALSE;
        }
    }

    *rval = OBJECT_TO_JSVAL(childObj);
    return JS_TRUE;
}

static JSBool
promise_catch(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    jsval thenArgs[2];
    thenArgs[0] = JSVAL_VOID;
    thenArgs[1] = (argc > 0) ? argv[0] : JSVAL_VOID;
    return JS_CallFunctionName(cx, obj, "then", 2, thenArgs, rval);
}

static JSBool
FinallyValueThunk(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *callee = JSVAL_TO_OBJECT(argv[-2]);
    JSObject *box = JS_GetParent(cx, callee);
    jsval val, isThrow;
    JS_GetReservedSlot(cx, box, 0, &val);
    JS_GetReservedSlot(cx, box, 1, &isThrow);
    if (isThrow == JSVAL_TRUE) {
        JS_SetPendingException(cx, val);
        return JS_FALSE;
    }
    *rval = val;
    return JS_TRUE;
}

static JSBool
FinallyWrapper(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *callee = JSVAL_TO_OBJECT(argv[-2]);
    JSObject *box = JS_GetParent(cx, callee);
    jsval onFinally, isThrow, finRes, promVal, thunkVal;
    JSObject *p, *thunkBox;
    JSFunction *thunkFun;
    jsval val;

    JS_GetReservedSlot(cx, box, 0, &onFinally);
    JS_GetReservedSlot(cx, box, 1, &isThrow);
    val = (argc > 0) ? argv[0] : JSVAL_VOID;

    finRes = JSVAL_VOID;
    if (!JS_CallFunctionValue(cx, JS_GetGlobalObject(cx), onFinally, 0, NULL, &finRes))
        return JS_FALSE;

    p = CreatePromiseObject(cx, NULL);
    if (!p) return JS_FALSE;
    if (!PromiseResolve(cx, p, finRes)) return JS_FALSE;
    promVal = OBJECT_TO_JSVAL(p);

    thunkBox = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    if (!thunkBox) return JS_FALSE;
    JS_SetReservedSlot(cx, thunkBox, 0, val);
    JS_SetReservedSlot(cx, thunkBox, 1, isThrow);
    thunkFun = JS_NewFunction(cx, FinallyValueThunk, 0, 0, thunkBox, NULL);
    if (!thunkFun) return JS_FALSE;
    thunkVal = OBJECT_TO_JSVAL(JS_GetFunctionObject(thunkFun));
    return JS_CallFunctionName(cx, JSVAL_TO_OBJECT(promVal), "then", 1, &thunkVal, rval);
}

static JSBool
promise_finally(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    jsval onFinally, thenArgs[2];
    JSObject *box1, *box2;
    JSFunction *f1, *f2;
    JSBool ok;

    *rval = JSVAL_VOID;
    onFinally = (argc > 0) ? argv[0] : JSVAL_VOID;
    if (JS_TypeOfValue(cx, onFinally) != JSTYPE_FUNCTION) {
        thenArgs[0] = onFinally;
        thenArgs[1] = onFinally;
        return JS_CallFunctionName(cx, obj, "then", 2, thenArgs, rval);
    }

    if (!JS_EnterLocalRootScope(cx))
        return JS_FALSE;
    ok = JS_FALSE;
    box1 = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    box2 = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    if (!box1 || !box2) goto out;
    JS_SetReservedSlot(cx, box1, 0, onFinally);
    JS_SetReservedSlot(cx, box1, 1, JSVAL_FALSE);
    JS_SetReservedSlot(cx, box2, 0, onFinally);
    JS_SetReservedSlot(cx, box2, 1, JSVAL_TRUE);

    f1 = JS_NewFunction(cx, FinallyWrapper, 1, 0, box1, NULL);
    f2 = JS_NewFunction(cx, FinallyWrapper, 1, 0, box2, NULL);
    if (!f1 || !f2) goto out;

    thenArgs[0] = OBJECT_TO_JSVAL(JS_GetFunctionObject(f1));
    thenArgs[1] = OBJECT_TO_JSVAL(JS_GetFunctionObject(f2));
    ok = JS_CallFunctionName(cx, obj, "then", 2, thenArgs, rval);
out:
    JS_LeaveLocalRootScopeWithResult(cx, *rval);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Static Combinators                                                  */
/* ------------------------------------------------------------------ */

static JSBool
promise_resolve_static(JSContext *cx, JSObject *obj, uintN argc,
                       jsval *argv, jsval *rval)
{
    jsval val;
    JSObject *p;

    val = (argc > 0) ? argv[0] : JSVAL_VOID;
    if (!JSVAL_IS_PRIMITIVE(val) &&
        JS_GET_CLASS(cx, JSVAL_TO_OBJECT(val)) == &js_PromiseClass) {
        *rval = val;
        return JS_TRUE;
    }
    p = CreatePromiseObject(cx, NULL);
    if (!p) return JS_FALSE;
    if (!PromiseResolve(cx, p, val)) return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(p);
    return JS_TRUE;
}

static JSBool
promise_reject_static(JSContext *cx, JSObject *obj, uintN argc,
                      jsval *argv, jsval *rval)
{
    jsval reason;
    JSObject *p;

    reason = (argc > 0) ? argv[0] : JSVAL_VOID;
    p = CreatePromiseObject(cx, NULL);
    if (!p) return JS_FALSE;
    if (!PromiseReject(cx, p, reason)) return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(p);
    return JS_TRUE;
}

/* Combinator modes: 0=all, 1=allSettled, 2=any */
static JSBool
RejectWithAggregateError(JSContext *cx, JSObject *outProm, jsval errorsArrVal)
{
    JSObject *global;
    jsval ctorVal, args[2], errVal;
    JSString *msgStr;
    jsval tv[4];
    JSTempValueRooter tvr;
    JSBool ok;

    global = JS_GetGlobalObject(cx);
    if (!global)
        return PromiseReject(cx, outProm, errorsArrVal);

    memset(tv, 0, sizeof tv);
    tv[0] = OBJECT_TO_JSVAL(outProm);
    tv[1] = errorsArrVal;
    JS_PUSH_TEMP_ROOT(cx, 4, tv, &tvr);

    ctorVal = JSVAL_VOID;
    if (!JS_GetProperty(cx, global, "AggregateError", &ctorVal) ||
        JSVAL_IS_PRIMITIVE(ctorVal)) {
        if (!js_InitExceptionClasses(cx, global)) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }
        if (!JS_GetProperty(cx, global, "AggregateError", &ctorVal) ||
            JSVAL_IS_PRIMITIVE(ctorVal)) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return PromiseReject(cx, outProm, errorsArrVal);
        }
    }
    tv[2] = ctorVal;

    msgStr = JS_NewStringCopyZ(cx, "All promises were rejected");
    if (!msgStr) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    tv[3] = STRING_TO_JSVAL(msgStr);

    args[0] = errorsArrVal;
    args[1] = tv[3];
    errVal = JSVAL_VOID;
    ok = JS_CallFunctionValue(cx, global, ctorVal, 2, args, &errVal);
    JS_POP_TEMP_ROOT(cx, &tvr);
    if (!ok) {
        if (JS_GetPendingException(cx, &errVal)) {
            JS_ClearPendingException(cx);
            return PromiseReject(cx, outProm, errVal);
        }
        return JS_FALSE;
    }
    return PromiseReject(cx, outProm, errVal);
}

static JSBool
CombinatorCallback(JSContext *cx, JSObject *obj, uintN argc,
                   jsval *argv, jsval *rval)
{
    JSObject *callee = JSVAL_TO_OBJECT(argv[-2]);
    JSObject *box = JS_GetParent(cx, callee);
    jsval outPromVal, arrVal, stateVal, idxAndMode, remVal, val;
    jsint packed, idx, mode, rem;
    JSObject *arrObj, *stateObj, *entry;

    JS_GetReservedSlot(cx, box, 0, &outPromVal);
    JS_GetReservedSlot(cx, box, 1, &arrVal);
    JS_GetReservedSlot(cx, box, 2, &stateVal);
    JS_GetReservedSlot(cx, box, 3, &idxAndMode);

    packed = JSVAL_TO_INT(idxAndMode);
    idx = packed >> 4;
    mode = packed & 0x0F;
    val = (argc > 0) ? argv[0] : JSVAL_VOID;
    arrObj = JSVAL_TO_OBJECT(arrVal);
    stateObj = JSVAL_TO_OBJECT(stateVal);

    *rval = JSVAL_VOID;
    if (mode == 0) {
        /* Promise.all fulfillment */
        JS_SetElement(cx, arrObj, idx, &val);
    } else if (mode == 1 || mode == 3) {
        /* Promise.allSettled (1=fulfilled, 3=rejected) */
        jsval sVal;
        JSString *statusStr;
        JSTempValueRooter etvr;
        entry = JS_NewObject(cx, NULL, NULL, NULL);
        if (!entry) return JS_FALSE;
        JS_PUSH_TEMP_ROOT_OBJECT(cx, entry, &etvr);
        statusStr = JS_NewStringCopyZ(cx, (mode == 1) ? "fulfilled" : "rejected");
        if (!statusStr) {
            JS_POP_TEMP_ROOT(cx, &etvr);
            return JS_FALSE;
        }
        sVal = STRING_TO_JSVAL(statusStr);
        JS_SetProperty(cx, entry, "status", &sVal);
        JS_SetProperty(cx, entry, (mode == 1) ? "value" : "reason", &val);
        {
            jsval ev = OBJECT_TO_JSVAL(entry);
            JS_SetElement(cx, arrObj, idx, &ev);
        }
        JS_POP_TEMP_ROOT(cx, &etvr);
    } else if (mode == 2) {
        /* Promise.any rejection */
        JS_SetElement(cx, arrObj, idx, &val);
    }

    JS_GetReservedSlot(cx, stateObj, 0, &remVal);
    rem = JSVAL_TO_INT(remVal) - 1;
    JS_SetReservedSlot(cx, stateObj, 0, INT_TO_JSVAL(rem));
    if (rem == 0) {
        if (mode == 2) {
            return RejectWithAggregateError(cx, JSVAL_TO_OBJECT(outPromVal),
                                            arrVal);
        }
        return PromiseResolve(cx, JSVAL_TO_OBJECT(outPromVal), arrVal);
    }
    return JS_TRUE;
}

static JSBool
CollectIterableItems(JSContext *cx, jsval iterable, JSObject **outArray,
                     jsuint *outLen)
{
    JSObject *arr;
    JSObject *iterObj;
    jsval v;
    jsuint len;
    JSTempValueRooter tvr;
    JSBool ok;

    arr = JS_NewArrayObject(cx, 0, NULL);
    if (!arr)
        return JS_FALSE;
    len = 0;
    ok = JS_TRUE;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, arr, &tvr);

    if (!JSVAL_IS_PRIMITIVE(iterable) &&
        JS_IsArrayObject(cx, JSVAL_TO_OBJECT(iterable))) {
        JSObject *src = JSVAL_TO_OBJECT(iterable);
        jsuint i;
        if (!JS_GetArrayLength(cx, src, &len)) {
            ok = JS_FALSE;
            goto out;
        }
        for (i = 0; i < len; i++) {
            if (!JS_GetElement(cx, src, (jsint)i, &v) ||
                !JS_SetElement(cx, arr, (jsint)i, &v)) {
                ok = JS_FALSE;
                goto out;
            }
        }
        *outArray = arr;
        *outLen = len;
        goto out;
    }

    if (!JSVAL_IS_PRIMITIVE(iterable)) {
        iterObj = JSVAL_TO_OBJECT(iterable);
        if (JS_GetProperty(cx, iterObj, "length", &v) && JSVAL_IS_INT(v)) {
            jsuint i;
            len = (jsuint)JSVAL_TO_INT(v);
            for (i = 0; i < len; i++) {
                if (!JS_GetElement(cx, iterObj, (jsint)i, &v) ||
                    !JS_SetElement(cx, arr, (jsint)i, &v)) {
                    ok = JS_FALSE;
                    goto out;
                }
            }
            *outArray = arr;
            *outLen = len;
            goto out;
        }
    }

    *outArray = arr;
    *outLen = 0;
out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
RunCombinator(JSContext *cx, JSObject *ctorObj, jsval iterable, int kind,
              jsval *rval)
{
    /* kind: 0=all, 1=allSettled, 2=race, 3=any */
    JSObject *outProm, *itemsArr, *resArr, *stateObj;
    jsuint len, i;
    jsval item, itemProm, resFn, rejFn, thenArgs[2], dummy;
    JSBool ok;

    *rval = JSVAL_VOID;
    if (!JS_EnterLocalRootScope(cx))
        return JS_FALSE;
    ok = JS_FALSE;

    outProm = CreatePromiseObject(cx, NULL);
    if (!outProm) goto out;
    *rval = OBJECT_TO_JSVAL(outProm);

    if (!CollectIterableItems(cx, iterable, &itemsArr, &len))
        goto out;

    resArr = JS_NewArrayObject(cx, (jsint)len, NULL);
    stateObj = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    if (!resArr || !stateObj) goto out;
    JS_SetReservedSlot(cx, stateObj, 0, INT_TO_JSVAL((jsint)len));

    if (len == 0) {
        if (kind == 0 || kind == 1) {
            ok = PromiseResolve(cx, outProm, OBJECT_TO_JSVAL(resArr));
            goto out;
        }
        if (kind == 3) {
            ok = RejectWithAggregateError(cx, outProm,
                                          OBJECT_TO_JSVAL(resArr));
            goto out;
        }
        ok = JS_TRUE; /* race([]) stays pending */
        goto out;
    }

    resFn = JSVAL_VOID;
    rejFn = JSVAL_VOID;
    if (!CreateResolveRejectPair(cx, outProm, &resFn, &rejFn))
        goto out;

    for (i = 0; i < len; i++) {
        item = JSVAL_VOID;
        itemProm = JSVAL_VOID;
        dummy = JSVAL_VOID;
        if (!JS_GetElement(cx, itemsArr, (jsint)i, &item))
            goto out;
        if (!promise_resolve_static(cx, ctorObj, 1, &item, &itemProm))
            goto out;

        if (kind == 2) {
            /* race */
            thenArgs[0] = resFn;
            thenArgs[1] = rejFn;
        } else if (kind == 0) {
            /* all */
            JSObject *box = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
            JSFunction *cb;
            if (!box) goto out;
            JS_SetReservedSlot(cx, box, 0, OBJECT_TO_JSVAL(outProm));
            JS_SetReservedSlot(cx, box, 1, OBJECT_TO_JSVAL(resArr));
            JS_SetReservedSlot(cx, box, 2, OBJECT_TO_JSVAL(stateObj));
            JS_SetReservedSlot(cx, box, 3, INT_TO_JSVAL(((jsint)i << 4) | 0));
            cb = JS_NewFunction(cx, CombinatorCallback, 1, 0, box, NULL);
            if (!cb) goto out;
            thenArgs[0] = OBJECT_TO_JSVAL(JS_GetFunctionObject(cb));
            thenArgs[1] = rejFn;
        } else if (kind == 1) {
            /* allSettled */
            JSObject *b1 = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
            JSObject *b2 = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
            JSFunction *c1, *c2;
            if (!b1 || !b2) goto out;
            JS_SetReservedSlot(cx, b1, 0, OBJECT_TO_JSVAL(outProm));
            JS_SetReservedSlot(cx, b1, 1, OBJECT_TO_JSVAL(resArr));
            JS_SetReservedSlot(cx, b1, 2, OBJECT_TO_JSVAL(stateObj));
            JS_SetReservedSlot(cx, b1, 3, INT_TO_JSVAL(((jsint)i << 4) | 1));
            JS_SetReservedSlot(cx, b2, 0, OBJECT_TO_JSVAL(outProm));
            JS_SetReservedSlot(cx, b2, 1, OBJECT_TO_JSVAL(resArr));
            JS_SetReservedSlot(cx, b2, 2, OBJECT_TO_JSVAL(stateObj));
            JS_SetReservedSlot(cx, b2, 3, INT_TO_JSVAL(((jsint)i << 4) | 3));
            c1 = JS_NewFunction(cx, CombinatorCallback, 1, 0, b1, NULL);
            c2 = JS_NewFunction(cx, CombinatorCallback, 1, 0, b2, NULL);
            if (!c1 || !c2) goto out;
            thenArgs[0] = OBJECT_TO_JSVAL(JS_GetFunctionObject(c1));
            thenArgs[1] = OBJECT_TO_JSVAL(JS_GetFunctionObject(c2));
        } else {
            /* any */
            JSObject *box = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
            JSFunction *cb;
            if (!box) goto out;
            JS_SetReservedSlot(cx, box, 0, OBJECT_TO_JSVAL(outProm));
            JS_SetReservedSlot(cx, box, 1, OBJECT_TO_JSVAL(resArr));
            JS_SetReservedSlot(cx, box, 2, OBJECT_TO_JSVAL(stateObj));
            JS_SetReservedSlot(cx, box, 3, INT_TO_JSVAL(((jsint)i << 4) | 2));
            cb = JS_NewFunction(cx, CombinatorCallback, 1, 0, box, NULL);
            if (!cb) goto out;
            thenArgs[0] = resFn;
            thenArgs[1] = OBJECT_TO_JSVAL(JS_GetFunctionObject(cb));
        }
        if (!JS_CallFunctionName(cx, JSVAL_TO_OBJECT(itemProm), "then",
                                 2, thenArgs, &dummy)) {
            goto out;
        }
    }
    ok = JS_TRUE;
out:
    JS_LeaveLocalRootScopeWithResult(cx, *rval);
    return ok;
}

static JSBool
promise_all(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    return RunCombinator(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID, 0, rval);
}

static JSBool
promise_allSettled(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    return RunCombinator(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID, 1, rval);
}

static JSBool
promise_race(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    return RunCombinator(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID, 2, rval);
}

static JSBool
promise_any(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    return RunCombinator(cx, obj, argc > 0 ? argv[0] : JSVAL_VOID, 3, rval);
}

static JSBool
promise_withResolvers(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                      jsval *rval)
{
    JSObject *promObj, *outObj;
    jsval resFn, rejFn;
    jsval roots[4];
    JSTempValueRooter tvr;

    if (!obj || !JS_ObjectIsFunction(cx, obj)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_NOT_CONSTRUCTOR, "this");
        return JS_FALSE;
    }

    promObj = CreatePromiseObject(cx, NULL);
    if (!promObj)
        return JS_FALSE;

    roots[0] = OBJECT_TO_JSVAL(promObj);
    roots[1] = JSVAL_VOID;
    roots[2] = JSVAL_VOID;
    roots[3] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 4, roots, &tvr);

    if (!CreateResolveRejectPair(cx, promObj, &resFn, &rejFn)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    roots[1] = resFn;
    roots[2] = rejFn;

    outObj = JS_NewObject(cx, NULL, NULL, NULL);
    if (!outObj) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    roots[3] = OBJECT_TO_JSVAL(outObj);

    if (!JS_DefineProperty(cx, outObj, "promise", roots[0],
                           NULL, NULL, JSPROP_ENUMERATE) ||
        !JS_DefineProperty(cx, outObj, "resolve", resFn,
                           NULL, NULL, JSPROP_ENUMERATE) ||
        !JS_DefineProperty(cx, outObj, "reject", rejFn,
                           NULL, NULL, JSPROP_ENUMERATE)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }

    JS_POP_TEMP_ROOT(cx, &tvr);
    *rval = OBJECT_TO_JSVAL(outObj);
    return JS_TRUE;
}

static JSFunctionSpec promise_methods[] = {
    {"then",    promise_then,    2, 0, 0},
    {"catch",   promise_catch,   1, 0, 0},
    {"finally", promise_finally, 1, 0, 0},
    {0, 0, 0, 0, 0}
};

static JSFunctionSpec promise_static_methods[] = {
    {"resolve",    promise_resolve_static, 1, 0, 0},
    {"reject",     promise_reject_static,  1, 0, 0},
    {"all",        promise_all,            1, 0, 0},
    {"race",       promise_race,           1, 0, 0},
    {"allSettled",    promise_allSettled,     1, 0, 0},
    {"any",           promise_any,            1, 0, 0},
    {"withResolvers", promise_withResolvers,  0, 0, 0},
    {0, 0, 0, 0, 0}
};

static JSBool
AsyncStep(JSContext *cx, JSObject *box, JSBool isThrow, jsval arg);

static JSBool
AsyncNextWrapper(JSContext *cx, JSObject *obj, uintN argc,
                 jsval *argv, jsval *rval)
{
    JSObject *callee = JSVAL_TO_OBJECT(argv[-2]);
    JSObject *box = JS_GetParent(cx, callee);
    *rval = JSVAL_VOID;
    if (!box) return JS_TRUE;
    return AsyncStep(cx, box, JS_FALSE, argc > 0 ? argv[0] : JSVAL_VOID);
}

static JSBool
AsyncThrowWrapper(JSContext *cx, JSObject *obj, uintN argc,
                  jsval *argv, jsval *rval)
{
    JSObject *callee = JSVAL_TO_OBJECT(argv[-2]);
    JSObject *box = JS_GetParent(cx, callee);
    *rval = JSVAL_VOID;
    if (!box) return JS_TRUE;
    return AsyncStep(cx, box, JS_TRUE, argc > 0 ? argv[0] : JSVAL_VOID);
}

static JSBool
AsyncStep(JSContext *cx, JSObject *box, JSBool isThrow, jsval arg)
{
    jsval genVal, outPromVal, doneVal, exn, thenArgs[2], dummy;
    jsval roots[4]; /* 0: box, 1: stepRes, 2: val, 3: valProm */
    JSObject *genObj, *outProm, *stepObj;
    JSFunction *fNext, *fThrow;
    JSTempValueRooter tvr;
    JSBool ok = JS_FALSE;

    roots[0] = OBJECT_TO_JSVAL(box);
    roots[1] = JSVAL_VOID;
    roots[2] = JSVAL_VOID;
    roots[3] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 4, roots, &tvr);

    JS_GetReservedSlot(cx, box, 0, &genVal);
    JS_GetReservedSlot(cx, box, 1, &outPromVal);
    genObj = JSVAL_TO_OBJECT(genVal);
    outProm = JSVAL_TO_OBJECT(outPromVal);

    if (!JS_CallFunctionName(cx, genObj, isThrow ? "throw" : "next",
                             1, &arg, &roots[1])) {
        if (JS_IsExceptionPending(cx) && JS_GetPendingException(cx, &exn)) {
            JS_ClearPendingException(cx);
            ok = PromiseReject(cx, outProm, exn);
            goto out;
        }
        ok = PromiseReject(cx, outProm, JSVAL_VOID);
        goto out;
    }

    if (JSVAL_IS_PRIMITIVE(roots[1])) {
        ok = PromiseResolve(cx, outProm, roots[1]);
        goto out;
    }

    stepObj = JSVAL_TO_OBJECT(roots[1]);
    doneVal = JSVAL_FALSE;
    JS_GetProperty(cx, stepObj, "done", &doneVal);
    JS_GetProperty(cx, stepObj, "value", &roots[2]);

    if (doneVal == JSVAL_TRUE) {
        ok = PromiseResolve(cx, outProm, roots[2]);
        goto out;
    }

    if (!JS_EnterLocalRootScope(cx))
        goto out;
    if (!promise_resolve_static(cx, NULL, 1, &roots[2], &roots[3])) {
        JS_LeaveLocalRootScope(cx);
        goto out;
    }

    fNext = JS_NewFunction(cx, AsyncNextWrapper, 1, JSFUN_BOUND_METHOD, box, NULL);
    fThrow = JS_NewFunction(cx, AsyncThrowWrapper, 1, JSFUN_BOUND_METHOD, box, NULL);
    if (!fNext || !fThrow) {
        JS_LeaveLocalRootScope(cx);
        goto out;
    }

    thenArgs[0] = OBJECT_TO_JSVAL(JS_GetFunctionObject(fNext));
    thenArgs[1] = OBJECT_TO_JSVAL(JS_GetFunctionObject(fThrow));
    ok = JS_CallFunctionName(cx, JSVAL_TO_OBJECT(roots[3]), "then",
                             2, thenArgs, &dummy);
    JS_LeaveLocalRootScope(cx);

out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
rz_AsyncRunner(JSContext *cx, JSObject *obj, uintN argc,
               jsval *argv, jsval *rval)
{
    JSObject *outProm, *box;
    jsval boxVal;
    JSTempValueRooter tvr;
    JSBool ok;

    if (argc < 1 || JSVAL_IS_PRIMITIVE(argv[0])) {
        JS_ReportError(cx, "__rzAsync requires a generator");
        return JS_FALSE;
    }
    outProm = CreatePromiseObject(cx, NULL);
    if (!outProm)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(outProm);

    box = JS_NewObject(cx, &promise_helper_class, NULL, NULL);
    if (!box)
        return JS_FALSE;
    boxVal = OBJECT_TO_JSVAL(box);
    JS_PUSH_SINGLE_TEMP_ROOT(cx, boxVal, &tvr);
    JS_SetReservedSlot(cx, box, 0, argv[0]);
    JS_SetReservedSlot(cx, box, 1, OBJECT_TO_JSVAL(outProm));

    ok = AsyncStep(cx, box, JS_FALSE, JSVAL_VOID);
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

JSObject *
js_InitPromiseClass(JSContext *cx, JSObject *obj)
{
    JSObject *proto;
    JSObject *ctor;
    static const char kAsyncHelper[] =
        "function __rzAsync(g) {"
        "  return new Promise(function(resolve, reject) {"
        "    function step(m, a) {"
        "      var r;"
        "      try { r = g[m](a); } catch (e) { reject(e); return; }"
        "      if (r.done) { resolve(r.value); }"
        "      else { Promise.resolve(r.value).then("
        "        function(v) { step('next', v); },"
        "        function(e) { step('throw', e); }); }"
        "    }"
        "    step('next', void 0);"
        "  });"
        "}";
    jsval rval;

    proto = JS_InitClass(cx, obj, NULL, &js_PromiseClass, Promise_ctor, 1,
                         NULL, promise_methods, NULL, promise_static_methods);
    if (!proto)
        return NULL;

    ctor = JS_GetConstructor(cx, proto);
    (void)ctor;

    JS_DefineFunction(cx, obj, "queueMicrotask", global_queueMicrotask, 1, 0);
    JS_DefineFunction(cx, obj, "__rzAsync", rz_AsyncRunner, 1, 0);
    (void)kAsyncHelper;
    (void)rval;
    return proto;
}
