/* RetroZilla: native ES6 Proxy and Reflect.
 *
 * Strict C89: all declarations at the top of a block, block comments only.
 *
 * A Proxy instance is a non-native object (its map uses js_ProxyObjectOps)
 * with three reserved slots: target, handler, and a revoked flag.  Every
 * JSObjectOps entry point dispatches to the matching handler trap when one
 * is present and forwards to the target otherwise, so the interpreter's
 * OBJ_GET_PROPERTY / OBJ_SET_PROPERTY / OBJ_LOOKUP_PROPERTY / OBJ_ENUMERATE
 * / ops->call / ops->construct fast paths all reach the traps without any
 * change to the VM hot loops.
 */
#include "jsstddef.h"
#include <stdlib.h>
#include <string.h>
#include "jstypes.h"
#include "jsutil.h"
#include "jsapi.h"
#include "jsatom.h"
#include "jscntxt.h"
#include "jsfun.h"
#include "jsarray.h"
#include "jsobj.h"
#include "jsscope.h"
#include "jsstr.h"
#include "jsinterp.h"
#include "jsproxy.h"

#define JSSLOT_PROXY_TARGET     3
#define JSSLOT_PROXY_HANDLER    4
#define JSSLOT_PROXY_REVOKED    5
#define JSSLOT_REVOKE_PROXY     3

static JSBool
proxy_default_gopd(JSContext *cx, JSObject *target, jsid id, jsval *resp);

/* ------------------------------------------------------------------ */
/* small helpers                                                       */

static JSObject *
proxy_target(JSContext *cx, JSObject *proxy)
{
    return JSVAL_TO_OBJECT(OBJ_GET_SLOT(cx, proxy, JSSLOT_PROXY_TARGET));
}

static JSBool
proxy_is_revoked(JSContext *cx, JSObject *proxy)
{
    return JSVAL_TO_BOOLEAN(OBJ_GET_SLOT(cx, proxy, JSSLOT_PROXY_REVOKED));
}

static JSBool
proxy_report_revoked(JSContext *cx)
{
    JS_ReportError(cx, "proxy has been revoked");
    return JS_FALSE;
}

JSBool
js_IsProxyObject(JSContext *cx, JSObject *obj)
{
    return obj != NULL && OBJ_GET_CLASS(cx, obj) == &js_ProxyClass;
}

static JSBool
jsval_is_callable(JSContext *cx, jsval v)
{
    JSObject *obj;
    JSObjectOps *ops;

    if (!JSVAL_IS_OBJECT(v))
        return JS_FALSE;
    if (VALUE_IS_FUNCTION(cx, v))
        return JS_TRUE;
    obj = JSVAL_TO_OBJECT(v);
    ops = obj->map->ops;
    /* For native objects callability comes from the class hook, since
       js_ObjectOps.call (js_Call) is non-null for every native object. */
    return (ops == &js_ObjectOps)
           ? OBJ_GET_CLASS(cx, obj)->call != NULL
           : ops->call != NULL;
}

/* Call the named handler trap.  On success *handled says whether a trap
   existed (when not, the caller applies the default forwarding to the
   target).  argv must already be rooted by the caller. */
static JSBool
proxy_call_trap(JSContext *cx, JSObject *proxy, const char *name,
                uintN argc, jsval *argv, jsval *rval, JSBool *handled)
{
    JSObject *handler;
    jsval trap;
    JSBool ok;

    *handled = JS_FALSE;
    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    handler = JSVAL_TO_OBJECT(OBJ_GET_SLOT(cx, proxy, JSSLOT_PROXY_HANDLER));
    if (!JS_GetProperty(cx, handler, name, &trap))
        return JS_FALSE;
    if (JSVAL_IS_VOID(trap))
        return JS_TRUE;
    if (!jsval_is_callable(cx, trap)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_NOT_FUNCTION, name);
        return JS_FALSE;
    }
    ok = JS_CallFunctionValue(cx, handler, trap, argc, argv, rval);
    if (ok)
        *handled = JS_TRUE;
    return ok;
}

/* ------------------------------------------------------------------ */
/* descriptor conversion                                               */

static JSObject *
proxy_make_descriptor(JSContext *cx, jsval value, JSPropertyOp getter,
                      JSPropertyOp setter, uintN attrs)
{
    JSObject *desc;
    jsval v;

    desc = JS_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!desc)
        return NULL;
    if (attrs & JSPROP_GETTER) {
        v = getter ? OBJECT_TO_JSVAL((JSObject *)getter) : JSVAL_VOID;
        if (!JS_SetProperty(cx, desc, "get", &v))
            return NULL;
    }
    if (attrs & JSPROP_SETTER) {
        v = setter ? OBJECT_TO_JSVAL((JSObject *)setter) : JSVAL_VOID;
        if (!JS_SetProperty(cx, desc, "set", &v))
            return NULL;
    }
    if (!(attrs & (JSPROP_GETTER | JSPROP_SETTER))) {
        if (!JS_SetProperty(cx, desc, "value", &value))
            return NULL;
        v = BOOLEAN_TO_JSVAL((attrs & JSPROP_READONLY) == 0);
        if (!JS_SetProperty(cx, desc, "writable", &v))
            return NULL;
    }
    v = BOOLEAN_TO_JSVAL((attrs & JSPROP_ENUMERATE) != 0);
    if (!JS_SetProperty(cx, desc, "enumerable", &v))
        return NULL;
    v = BOOLEAN_TO_JSVAL((attrs & JSPROP_PERMANENT) == 0);
    if (!JS_SetProperty(cx, desc, "configurable", &v))
        return NULL;
    return desc;
}

/* Parse a descriptor object into native defineProperty arguments.
   Defaults follow ES6: absent fields are false. */
static JSBool
reflect_desc_to_native(JSContext *cx, JSObject *desc, jsval *valuep,
                      JSPropertyOp *getterp, JSPropertyOp *setterp,
                      uintN *attrsp)
{
    jsval v;
    JSBool has;
    uintN attrs;

    *valuep = JSVAL_VOID;
    *getterp = NULL;
    *setterp = NULL;
    attrs = JSPROP_PERMANENT;       /* configurable defaults to false */

    if (!JS_HasProperty(cx, desc, "get", &has))
        return JS_FALSE;
    if (has) {
        if (!JS_GetProperty(cx, desc, "get", &v))
            return JS_FALSE;
        if (JSVAL_IS_OBJECT(v))
            *getterp = (JSPropertyOp)JSVAL_TO_OBJECT(v);
        attrs |= JSPROP_GETTER;
    }
    if (!JS_HasProperty(cx, desc, "set", &has))
        return JS_FALSE;
    if (has) {
        if (!JS_GetProperty(cx, desc, "set", &v))
            return JS_FALSE;
        if (JSVAL_IS_OBJECT(v))
            *setterp = (JSPropertyOp)JSVAL_TO_OBJECT(v);
        attrs |= JSPROP_SETTER;
    }
    if (*getterp || *setterp) {
        /* accessor descriptor: value/writable do not apply */
    } else {
        if (!JS_HasProperty(cx, desc, "value", &has))
            return JS_FALSE;
        if (has) {
            if (!JS_GetProperty(cx, desc, "value", &v))
                return JS_FALSE;
            *valuep = v;
        }
        if (!JS_HasProperty(cx, desc, "writable", &has))
            return JS_FALSE;
        if (has) {
            if (!JS_GetProperty(cx, desc, "writable", &v))
                return JS_FALSE;
            if (!JSVAL_TO_BOOLEAN(v))
                attrs |= JSPROP_READONLY;
        } else {
            attrs |= JSPROP_READONLY;  /* writable defaults to false */
        }
    }
    if (!JS_HasProperty(cx, desc, "enumerable", &has))
        return JS_FALSE;
    if (has) {
        if (!JS_GetProperty(cx, desc, "enumerable", &v))
            return JS_FALSE;
        if (JSVAL_TO_BOOLEAN(v))
            attrs |= JSPROP_ENUMERATE;
    }
    if (!JS_HasProperty(cx, desc, "configurable", &has))
        return JS_FALSE;
    if (has) {
        if (!JS_GetProperty(cx, desc, "configurable", &v))
            return JS_FALSE;
        if (JSVAL_TO_BOOLEAN(v))
            attrs &= ~JSPROP_PERMANENT;
    }
    *attrsp = attrs;
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* JSObjectOps for proxies                                             */

static JSObjectMap *
proxy_newObjectMap(JSContext *cx, jsrefcount nrefs, JSObjectOps *ops,
                   JSClass *clasp, JSObject *obj)
{
    JSObjectMap *map;

    (void)ops;
    (void)obj;
    /* Pass NULL as the owning object so jsobj.c's scope walker treats the
       proxy map as foreign and never consults its (empty) property table. */
    map = js_NewObjectMap(cx, nrefs, &js_ProxyObjectOps, clasp, NULL);
    if (map)
        map->nslots = JSSLOT_FREE(clasp);
    return map;
}

static JSBool
proxy_lookupProperty(JSContext *cx, JSObject *obj, jsid id, JSObject **objp,
                     JSProperty **propp)
{
    JSObject *target, *obj2;
    JSProperty *prop;
    jsval argv[2], key, res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    *objp = NULL;
    *propp = NULL;
    if (proxy_is_revoked(cx, obj))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, obj);
    if (!JS_IdToValue(cx, id, &key))
        return JS_FALSE;
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = key;
    JS_PUSH_TEMP_ROOT(cx, 2, argv, &tvr);
    ok = proxy_call_trap(cx, obj, "has", 2, argv, &res, &handled);
    if (ok) {
        if (handled) {
            if (JSVAL_TO_BOOLEAN(res)) {
                /* Non-null dummy prop; objp is the proxy itself so callers
                   (for-in, js_GetProperty) re-dispatch through the ops. */
                *objp = obj;
                *propp = (JSProperty *)obj;
            }
        } else {
            ok = OBJ_LOOKUP_PROPERTY(cx, target, id, &obj2, &prop);
            if (ok && prop) {
                OBJ_DROP_PROPERTY(cx, obj2, prop);
                *objp = obj;
                *propp = (JSProperty *)obj;
            }
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/* Shared get-trap dispatch; receiver is passed to the trap (ES6). */
static JSBool
proxy_get_dispatch(JSContext *cx, JSObject *proxy, jsid id, jsval receiver,
                   jsval *vp)
{
    JSObject *target;
    jsval argv[3], key, res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, proxy);
    if (!JS_IdToValue(cx, id, &key))
        return JS_FALSE;
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = key;
    argv[2] = receiver;
    JS_PUSH_TEMP_ROOT(cx, 3, argv, &tvr);
    ok = proxy_call_trap(cx, proxy, "get", 3, argv, &res, &handled);
    if (ok) {
        if (handled)
            *vp = res;
        else
            ok = OBJ_GET_PROPERTY(cx, target, id, vp);
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
proxy_getProperty(JSContext *cx, JSObject *obj, jsid id, jsval *vp)
{
    return proxy_get_dispatch(cx, obj, id, OBJECT_TO_JSVAL(obj), vp);
}

static JSBool
proxy_setProperty(JSContext *cx, JSObject *obj, jsid id, jsval *vp)
{
    JSObject *target;
    jsval argv[4], key, res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    if (proxy_is_revoked(cx, obj))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, obj);
    if (!JS_IdToValue(cx, id, &key))
        return JS_FALSE;
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = key;
    argv[2] = *vp;
    argv[3] = OBJECT_TO_JSVAL(obj);
    JS_PUSH_TEMP_ROOT(cx, 4, argv, &tvr);
    ok = proxy_call_trap(cx, obj, "set", 4, argv, &res, &handled);
    if (ok) {
        if (handled) {
            if (!JSVAL_TO_BOOLEAN(res)) {
                JS_ReportError(cx, "proxy set trap returned false");
                ok = JS_FALSE;
            }
        } else {
            ok = OBJ_SET_PROPERTY(cx, target, id, vp);
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
proxy_deleteProperty(JSContext *cx, JSObject *obj, jsid id, jsval *rval)
{
    JSObject *target;
    jsval argv[2], key, res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    if (proxy_is_revoked(cx, obj))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, obj);
    if (!JS_IdToValue(cx, id, &key))
        return JS_FALSE;
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = key;
    JS_PUSH_TEMP_ROOT(cx, 2, argv, &tvr);
    ok = proxy_call_trap(cx, obj, "deleteProperty", 2, argv, &res, &handled);
    if (ok) {
        if (handled)
            *rval = BOOLEAN_TO_JSVAL(JSVAL_TO_BOOLEAN(res));
        else
            ok = OBJ_DELETE_PROPERTY(cx, target, id, rval);
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/* Shared defineProperty core: invokes the trap when present (reporting the
   trap's boolean in *trapok), otherwise forwards to the target. */
static JSBool
proxy_define_common(JSContext *cx, JSObject *proxy, jsid id, jsval value,
                    JSPropertyOp getter, JSPropertyOp setter, uintN attrs,
                    JSBool *trapok)
{
    JSObject *target, *desc;
    jsval argv[3], key, res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    *trapok = JS_TRUE;
    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, proxy);
    if (!JS_IdToValue(cx, id, &key))
        return JS_FALSE;
    desc = proxy_make_descriptor(cx, value, getter, setter, attrs);
    if (!desc)
        return JS_FALSE;
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = key;
    argv[2] = OBJECT_TO_JSVAL(desc);
    JS_PUSH_TEMP_ROOT(cx, 3, argv, &tvr);
    ok = proxy_call_trap(cx, proxy, "defineProperty", 3, argv, &res, &handled);
    if (ok) {
        if (handled)
            *trapok = JSVAL_TO_BOOLEAN(res);
        else
            ok = OBJ_DEFINE_PROPERTY(cx, target, id, value, getter, setter,
                                     attrs, NULL);
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
proxy_defineProperty(JSContext *cx, JSObject *obj, jsid id, jsval value,
                     JSPropertyOp getter, JSPropertyOp setter, uintN attrs,
                     JSProperty **propp)
{
    JSBool trapok, ok;

    (void)propp;
    ok = proxy_define_common(cx, obj, id, value, getter, setter, attrs,
                             &trapok);
    if (ok && !trapok) {
        JS_ReportError(cx, "proxy defineProperty trap returned false");
        ok = JS_FALSE;
    }
    return ok;
}

/* Shared getOwnPropertyDescriptor dispatch: trap result (descriptor object
   or undefined) in *resp. */
static JSBool
proxy_gopd_dispatch(JSContext *cx, JSObject *proxy, jsid id, jsval *resp)
{
    JSObject *target;
    jsval argv[2], key, res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, proxy);
    if (!JS_IdToValue(cx, id, &key))
        return JS_FALSE;
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = key;
    JS_PUSH_TEMP_ROOT(cx, 2, argv, &tvr);
    ok = proxy_call_trap(cx, proxy, "getOwnPropertyDescriptor", 2, argv, &res,
                         &handled);
    if (ok) {
        if (handled)
            *resp = res;
        else
            ok = proxy_default_gopd(cx, target, id, resp);
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
proxy_getAttributes(JSContext *cx, JSObject *obj, jsid id, JSProperty *prop,
                    uintN *attrsp)
{
    JSObject *target, *obj2, *desc;
    JSProperty *prop2;
    jsval res, v;
    JSBool ok;
    uintN attrs;

    (void)prop;
    if (proxy_is_revoked(cx, obj))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, obj);
    res = JSVAL_VOID;
    ok = proxy_gopd_dispatch(cx, obj, id, &res);
    if (!ok)
        return JS_FALSE;
    if (JSVAL_IS_VOID(res) || JSVAL_IS_NULL(res)) {
        *attrsp = 0;
        return JS_TRUE;
    }
    if (!JSVAL_IS_OBJECT(res)) {
        JS_ReportError(cx, "proxy getOwnPropertyDescriptor trap must return "
                         "an object or undefined");
        return JS_FALSE;
    }
    desc = JSVAL_TO_OBJECT(res);
    attrs = 0;
    if (JS_GetProperty(cx, desc, "enumerable", &v) && JSVAL_TO_BOOLEAN(v))
        attrs |= JSPROP_ENUMERATE;
    if (JS_GetProperty(cx, desc, "configurable", &v) && !JSVAL_TO_BOOLEAN(v))
        attrs |= JSPROP_PERMANENT;
    if (JS_GetProperty(cx, desc, "get", &v) && !JSVAL_IS_VOID(v))
        attrs |= JSPROP_GETTER;
    else if (JS_GetProperty(cx, desc, "writable", &v) && !JSVAL_TO_BOOLEAN(v))
        attrs |= JSPROP_READONLY;
    *attrsp = attrs;
    return JS_TRUE;
}

static JSBool
proxy_setAttributes(JSContext *cx, JSObject *obj, jsid id, JSProperty *prop,
                    uintN *attrsp)
{
    JSObject *target, *obj2;
    JSProperty *prop2;
    JSBool ok;

    (void)prop;
    if (proxy_is_revoked(cx, obj))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, obj);
    ok = OBJ_LOOKUP_PROPERTY(cx, target, id, &obj2, &prop2);
    if (ok) {
        if (prop2) {
            ok = OBJ_SET_ATTRIBUTES(cx, obj2, id, prop2, attrsp);
            OBJ_DROP_PROPERTY(cx, obj2, prop2);
        }
    }
    return ok;
}

static JSBool
proxy_defaultValue(JSContext *cx, JSObject *obj, JSType hint, jsval *vp)
{
    if (hint == JSTYPE_OBJECT) {
        /* ToObject on a proxy is the identity; do not unwrap to target. */
        *vp = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }
    return js_DefaultValue(cx, proxy_target(cx, obj), hint, vp);
}

typedef struct ProxyEnumState {
    JSIdArray *ida;
    jsint      index;
} ProxyEnumState;

static JSBool
proxy_enumerate(JSContext *cx, JSObject *obj, JSIterateOp enum_op,
                jsval *statep, jsid *idp)
{
    ProxyEnumState *st;
    JSObject *target, *arr;
    jsval res, v;
    JSBool handled, ok;
    jsuint len;
    jsint i;
    JSIdArray *ida;
    JSTempValueRooter tvr;

    if (enum_op == JSENUMERATE_INIT) {
        if (proxy_is_revoked(cx, obj))
            return proxy_report_revoked(cx);
        target = proxy_target(cx, obj);
        res = JSVAL_VOID;
        {
            jsval argv[1];
            argv[0] = OBJECT_TO_JSVAL(target);
            JS_PUSH_TEMP_ROOT(cx, 1, argv, &tvr);
            ok = proxy_call_trap(cx, obj, "ownKeys", 1, argv, &res, &handled);
            JS_POP_TEMP_ROOT(cx, &tvr);
        }
        if (!ok)
            return JS_FALSE;
        if (!handled) {
            /* Always wrap target's ids in ProxyEnumState so NEXT/DESTROY
               never cast target's private iterator state to ProxyEnumState. */
            ida = JS_Enumerate(cx, target);
            if (!ida)
                return JS_FALSE;
            len = (jsuint)ida->length;
        } else {
            if (JSVAL_IS_PRIMITIVE(res)) {
                JS_ReportError(cx, "proxy ownKeys trap must return an array");
                return JS_FALSE;
            }
            arr = JSVAL_TO_OBJECT(res);
            JS_PUSH_TEMP_ROOT(cx, 1, &res, &tvr);
            if (!js_GetLengthProperty(cx, arr, &len)) {
                JS_POP_TEMP_ROOT(cx, &tvr);
                return JS_FALSE;
            }
            ida = js_NewIdArray(cx, len > 0 ? (jsint)len : 1);
            if (!ida) {
                JS_POP_TEMP_ROOT(cx, &tvr);
                return JS_FALSE;
            }
            for (i = 0; i < (jsint)len; i++) {
                if (!JS_GetElement(cx, arr, i, &v) ||
                    !JS_ValueToId(cx, v, &ida->vector[i])) {
                    JS_POP_TEMP_ROOT(cx, &tvr);
                    JS_DestroyIdArray(cx, ida);
                    return JS_FALSE;
                }
            }
            JS_POP_TEMP_ROOT(cx, &tvr);
            ida = js_SetIdArrayLength(cx, ida, (jsint)len);
            if (!ida)
                return JS_FALSE;
        }
        st = (ProxyEnumState *)JS_malloc(cx, sizeof(ProxyEnumState));
        if (!st) {
            JS_DestroyIdArray(cx, ida);
            return JS_FALSE;
        }
        st->ida = ida;
        st->index = 0;
        *statep = PRIVATE_TO_JSVAL(st);
        if (idp)
            *idp = INT_TO_JSVAL((jsint)len);
        return JS_TRUE;
    }
    if (enum_op == JSENUMERATE_NEXT) {
        if (*statep == JSVAL_NULL) {
            if (idp)
                *idp = JSVAL_VOID;
            return JS_TRUE;
        }
        st = (ProxyEnumState *)JSVAL_TO_PRIVATE(*statep);
        if (st->index < st->ida->length) {
            *idp = st->ida->vector[st->index];
            st->index++;
            return JS_TRUE;
        }
        /* Fall through to JSENUMERATE_DESTROY when exhausted. */
    }
    /* JSENUMERATE_DESTROY */
    if (*statep != JSVAL_NULL) {
        st = (ProxyEnumState *)JSVAL_TO_PRIVATE(*statep);
        JS_DestroyIdArray(cx, st->ida);
        JS_free(cx, st);
        *statep = JSVAL_NULL;
    }
    if (idp)
        *idp = JSVAL_VOID;
    return JS_TRUE;
}

static JSBool
proxy_checkAccess(JSContext *cx, JSObject *obj, jsid id, JSAccessMode mode,
                  jsval *vp, uintN *attrsp)
{
    uintN attrs;

    (void)mode;
    if (!proxy_getAttributes(cx, obj, id, NULL, &attrs))
        return JS_FALSE;
    *attrsp = attrs;
    *vp = JSVAL_VOID;
    return JS_TRUE;
}

static JSBool
proxy_call(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *proxy, *target, *args, *thisObj;
    jsval argv2[3], res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    /* The callee is argv[-2]; obj is the this value. */
    proxy = JSVAL_TO_OBJECT(argv[-2]);
    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, proxy);
    args = JS_NewArrayObject(cx, (jsint)argc, argv);
    if (!args)
        return JS_FALSE;
    argv2[0] = OBJECT_TO_JSVAL(target);
    argv2[1] = argv[-1];               /* this */
    argv2[2] = OBJECT_TO_JSVAL(args);
    JS_PUSH_TEMP_ROOT(cx, 3, argv2, &tvr);
    ok = proxy_call_trap(cx, proxy, "apply", 3, argv2, &res, &handled);
    if (ok) {
        if (handled) {
            *rval = res;
        } else {
            if (JSVAL_IS_OBJECT(argv2[1]))
                thisObj = JSVAL_TO_OBJECT(argv2[1]);
            else if (JSVAL_IS_NULL(argv2[1]) || JSVAL_IS_VOID(argv2[1]))
                thisObj = JS_GetGlobalObject(cx);
            else if (!js_ValueToObject(cx, argv2[1], &thisObj))
                ok = JS_FALSE;
            if (ok)
                ok = js_InternalCall(cx, thisObj, OBJECT_TO_JSVAL(target),
                                     argc, argv, rval);
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    (void)obj;
    return ok;
}

static JSBool
proxy_construct(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    JSObject *proxy, *target, *args;
    jsval argv2[3], res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    /* The callee is argv[-2]; obj is the this value. */
    proxy = JSVAL_TO_OBJECT(argv[-2]);
    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, proxy);
    args = JS_NewArrayObject(cx, (jsint)argc, argv);
    if (!args)
        return JS_FALSE;
    argv2[0] = OBJECT_TO_JSVAL(target);
    argv2[1] = OBJECT_TO_JSVAL(args);
    argv2[2] = OBJECT_TO_JSVAL(proxy); /* newTarget */
    JS_PUSH_TEMP_ROOT(cx, 3, argv2, &tvr);
    ok = proxy_call_trap(cx, proxy, "construct", 3, argv2, &res, &handled);
    if (ok) {
        if (handled) {
            if (!JSVAL_IS_OBJECT(res)) {
                JS_ReportError(cx, "proxy construct trap must return an "
                                 "object");
                ok = JS_FALSE;
            } else {
                *rval = res;
            }
        } else {
            ok = js_InternalConstruct(cx, target, OBJECT_TO_JSVAL(target),
                                      argc, argv, rval);
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    (void)obj;
    return ok;
}

static JSBool
proxy_setProto(JSContext *cx, JSObject *obj, uintN slot, JSObject *proto)
{
    JSObject *target;
    jsval argv[2], res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    (void)slot;
    if (proxy_is_revoked(cx, obj))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, obj);
    argv[0] = OBJECT_TO_JSVAL(target);
    argv[1] = proto ? OBJECT_TO_JSVAL(proto) : JSVAL_NULL;
    JS_PUSH_TEMP_ROOT(cx, 2, argv, &tvr);
    ok = proxy_call_trap(cx, obj, "setPrototypeOf", 2, argv, &res, &handled);
    if (ok) {
        if (handled) {
            if (JSVAL_TO_BOOLEAN(res))
                ok = JS_TRUE;
            else {
                JS_ReportError(cx, "proxy setPrototypeOf trap returned false");
                ok = JS_FALSE;
            }
        } else {
            ok = JS_SetPrototype(cx, target, proto);
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static JSBool
proxy_convert(JSContext *cx, JSObject *obj, JSType type, jsval *vp)
{
    if (type == JSTYPE_FUNCTION) {
        /* Never report a proxy as a function during js_Invoke's conversion
           attempt; the apply trap is reached via ops->call instead. */
        *vp = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }
    return JS_ConvertStub(cx, obj, type, vp);
}

static JSObjectOps *
proxy_getObjectOps(JSContext *cx, JSClass *clasp)
{
    (void)cx;
    (void)clasp;
    return &js_ProxyObjectOps;
}

/* With JS_THREADSAFE, OBJ_GET_SLOT/OBJ_SET_SLOT on a non-native object go
   through these ops; serve the reserved slots directly (single context). */
static jsval
proxy_getRequiredSlot(JSContext *cx, JSObject *obj, uintN slot)
{
    (void)cx;
    if (!obj->slots || slot >= obj->map->freeslot)
        return JSVAL_VOID;
    return obj->slots[slot];
}

static JSBool
proxy_setRequiredSlot(JSContext *cx, JSObject *obj, uintN slot, jsval v)
{
    (void)cx;
    if (!obj->slots || slot >= obj->map->freeslot)
        return JS_FALSE;
    obj->slots[slot] = v;
    return JS_TRUE;
}

JSObjectOps js_ProxyObjectOps = {
    proxy_newObjectMap,     js_DestroyObjectMap,
    proxy_lookupProperty,   proxy_defineProperty,
    proxy_getProperty,      proxy_setProperty,
    proxy_getAttributes,    proxy_setAttributes,
    proxy_deleteProperty,   proxy_defaultValue,
    proxy_enumerate,        proxy_checkAccess,
    NULL,                   /* thisObject */
    NULL,                   /* dropProperty */
    proxy_call,             /* call -> apply trap */
    proxy_construct,        /* construct -> construct trap */
    NULL,                   /* xdrObject */
    NULL,                   /* hasInstance */
    proxy_setProto,         /* setProto -> setPrototypeOf trap */
    NULL,                   /* setParent */
    NULL,                   /* mark: reserved slots are auto-marked */
    NULL,                   /* clear */
    proxy_getRequiredSlot,  /* getRequiredSlot */
    proxy_setRequiredSlot   /* setRequiredSlot */
};

JSClass js_ProxyClass = {
    "Proxy",
    JSCLASS_HAS_RESERVED_SLOTS(3),
    JS_PropertyStub,        /* addProperty */
    JS_PropertyStub,        /* delProperty */
    JS_PropertyStub,        /* getProperty */
    JS_PropertyStub,        /* setProperty */
    JS_EnumerateStub,       /* enumerate */
    JS_ResolveStub,         /* resolve */
    proxy_convert,          /* convert */
    JS_FinalizeStub,        /* finalize */
    proxy_getObjectOps,     /* getObjectOps */
    NULL,                   /* checkAccess */
    NULL,                   /* call (ops->call is used) */
    NULL,                   /* construct */
    NULL,                   /* xdrObject */
    NULL,                   /* hasInstance */
    NULL,                   /* mark */
    NULL                    /* reserveSlots */
};

/* ------------------------------------------------------------------ */
/* default getOwnPropertyDescriptor for non-trap targets               */

static JSBool
proxy_default_gopd(JSContext *cx, JSObject *target, jsid id, jsval *resp)
{
    JSObject *obj2, *desc;
    JSProperty *prop;
    jsval val, bval;
    uintN attrs;
    JSTempValueRooter tvr;

    *resp = JSVAL_VOID;
    if (!OBJ_LOOKUP_PROPERTY(cx, target, id, &obj2, &prop))
        return JS_FALSE;
    if (!prop || obj2 != target) {
        if (prop)
            OBJ_DROP_PROPERTY(cx, obj2, prop);
        return JS_TRUE;
    }
    if (!OBJ_GET_ATTRIBUTES(cx, target, id, prop, &attrs)) {
        OBJ_DROP_PROPERTY(cx, obj2, prop);
        return JS_FALSE;
    }
    desc = JS_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!desc) {
        OBJ_DROP_PROPERTY(cx, obj2, prop);
        return JS_FALSE;
    }
    JS_PUSH_TEMP_ROOT_OBJECT(cx, desc, &tvr);
    OBJ_DROP_PROPERTY(cx, obj2, prop);
    val = JSVAL_VOID;
    if (!js_GetProperty(cx, target, id, &val) ||
        !JS_SetProperty(cx, desc, "value", &val))
        goto bad;
    bval = BOOLEAN_TO_JSVAL((attrs & JSPROP_READONLY) == 0);
    if (!JS_SetProperty(cx, desc, "writable", &bval))
        goto bad;
    bval = BOOLEAN_TO_JSVAL((attrs & JSPROP_ENUMERATE) != 0);
    if (!JS_SetProperty(cx, desc, "enumerable", &bval))
        goto bad;
    bval = BOOLEAN_TO_JSVAL((attrs & JSPROP_PERMANENT) == 0);
    if (!JS_SetProperty(cx, desc, "configurable", &bval))
        goto bad;
    JS_POP_TEMP_ROOT(cx, &tvr);
    *resp = OBJECT_TO_JSVAL(desc);
    return JS_TRUE;
  bad:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return JS_FALSE;
}

/* ------------------------------------------------------------------ */
/* exported getPrototypeOf / setPrototypeOf trap entry points          */

JSBool
js_ProxyGetPrototypeOf(JSContext *cx, JSObject *proxy, JSObject **protop)
{
    JSObject *target;
    jsval argv[1], res;
    JSBool handled, ok;
    JSTempValueRooter tvr;

    *protop = NULL;
    if (proxy_is_revoked(cx, proxy))
        return proxy_report_revoked(cx);
    target = proxy_target(cx, proxy);
    argv[0] = OBJECT_TO_JSVAL(target);
    JS_PUSH_TEMP_ROOT(cx, 1, argv, &tvr);
    ok = proxy_call_trap(cx, proxy, "getPrototypeOf", 1, argv, &res, &handled);
    if (ok) {
        if (handled) {
            if (JSVAL_IS_NULL(res) || JSVAL_IS_VOID(res)) {
                *protop = NULL;
            } else if (JSVAL_IS_OBJECT(res)) {
                *protop = JSVAL_TO_OBJECT(res);
            } else {
                JS_ReportError(cx, "proxy getPrototypeOf trap must return "
                                 "an object or null");
                ok = JS_FALSE;
            }
        } else {
            *protop = JS_GetPrototype(cx, target);
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

JSBool
js_ProxySetPrototypeOf(JSContext *cx, JSObject *proxy, JSObject *proto)
{
    return proxy_setProto(cx, proxy, JSSLOT_PROTO, proto);
}

JSBool
js_ProxyGetOwnPropertyDescriptor(JSContext *cx, JSObject *proxy, jsid id,
                                 jsval *rval)
{
    return proxy_gopd_dispatch(cx, proxy, id, rval);
}

JSType
js_ProxyTypeOf(JSContext *cx, JSObject *proxy)
{
    jsval tv;

    tv = OBJ_GET_SLOT(cx, proxy, JSSLOT_PROXY_TARGET);
    if (JSVAL_IS_OBJECT(tv) && jsval_is_callable(cx, tv))
        return JSTYPE_FUNCTION;
    return JSTYPE_OBJECT;
}

/* ------------------------------------------------------------------ */
/* Proxy constructor, Proxy.revocable                                  */

static JSObject *
proxy_create(JSContext *cx, JSObject *parent, uintN argc, jsval *argv)
{
    JSObject *proxy;

    if (argc < 2 || !JSVAL_IS_OBJECT(argv[0]) || JSVAL_IS_NULL(argv[0]) ||
        !JSVAL_IS_OBJECT(argv[1]) || JSVAL_IS_NULL(argv[1])) {
        JS_ReportError(cx, "Proxy requires (target, handler) objects");
        return NULL;
    }
    proxy = js_NewObject(cx, &js_ProxyClass, NULL, parent);
    if (!proxy)
        return NULL;
    /* ES6 proxies have a null internal [[Prototype]]; the getPrototypeOf
       trap is consulted instead. */
    OBJ_SET_SLOT(cx, proxy, JSSLOT_PROTO, JSVAL_NULL);
    OBJ_SET_SLOT(cx, proxy, JSSLOT_PROXY_TARGET, argv[0]);
    OBJ_SET_SLOT(cx, proxy, JSSLOT_PROXY_HANDLER, argv[1]);
    OBJ_SET_SLOT(cx, proxy, JSSLOT_PROXY_REVOKED, JSVAL_FALSE);
    return proxy;
}

static JSBool
proxy_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    JSObject *proxy;

    (void)obj;
    proxy = proxy_create(cx, JS_GetGlobalObject(cx), argc, argv);
    if (!proxy)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(proxy);
    return JS_TRUE;
}

static JSBool
revoke_call(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *proxy;

    (void)argc;
    (void)argv;
    proxy = JSVAL_TO_OBJECT(OBJ_GET_SLOT(cx, obj, JSSLOT_REVOKE_PROXY));
    OBJ_SET_SLOT(cx, proxy, JSSLOT_PROXY_REVOKED, JSVAL_TRUE);
    *rval = JSVAL_VOID;
    return JS_TRUE;
}

static JSClass js_RevokeClass = {
    "ProxyRevoke",
    JSCLASS_HAS_RESERVED_SLOTS(1),
    JS_PropertyStub,        /* addProperty */
    JS_PropertyStub,        /* delProperty */
    JS_PropertyStub,        /* getProperty */
    JS_PropertyStub,        /* setProperty */
    JS_EnumerateStub,       /* enumerate */
    JS_ResolveStub,         /* resolve */
    JS_ConvertStub,         /* convert */
    JS_FinalizeStub,        /* finalize */
    NULL,                   /* getObjectOps (native map) */
    NULL,                   /* checkAccess */
    revoke_call,            /* call */
    NULL,                   /* construct */
    NULL,                   /* xdrObject */
    NULL,                   /* hasInstance */
    NULL,                   /* mark */
    NULL                    /* reserveSlots */
};

static JSBool
proxy_revocable(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    JSObject *proxy, *result, *revoke;
    jsval pv, rv;

    (void)obj;
    proxy = proxy_create(cx, JS_GetGlobalObject(cx), argc, argv);
    if (!proxy)
        return JS_FALSE;
    result = js_NewObject(cx, &js_ObjectClass, NULL, NULL);
    if (!result)
        return JS_FALSE;
    revoke = js_NewObject(cx, &js_RevokeClass, NULL, NULL);
    if (!revoke)
        return JS_FALSE;
    OBJ_SET_SLOT(cx, revoke, JSSLOT_REVOKE_PROXY, OBJECT_TO_JSVAL(proxy));
    pv = OBJECT_TO_JSVAL(proxy);
    rv = OBJECT_TO_JSVAL(revoke);
    if (!JS_SetProperty(cx, result, "proxy", &pv) ||
        !JS_SetProperty(cx, result, "revoke", &rv))
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(result);
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* Reflect                                                             */

static JSBool
reflect_require_target(JSContext *cx, uintN argc, jsval *argv,
                       JSObject **targetp, const char *method)
{
    if (argc < 1 || !JSVAL_IS_OBJECT(argv[0])) {
        JS_ReportError(cx, "%s target must be an object", method);
        return JS_FALSE;
    }
    *targetp = JSVAL_TO_OBJECT(argv[0]);
    return JS_TRUE;
}

static JSBool
reflect_get(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *target;
    jsid id;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target, "Reflect.get"))
        return JS_FALSE;
    if (argc < 2 || !JS_ValueToId(cx, argv[1], &id))
        return JS_FALSE;
    if (js_IsProxyObject(cx, target) && argc >= 3)
        return proxy_get_dispatch(cx, target, id, argv[2], rval);
    return js_GetProperty(cx, target, id, rval);
}

static JSBool
reflect_set(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *target;
    jsid id;
    jsval v;
    JSBool ok;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target, "Reflect.set"))
        return JS_FALSE;
    if (!JS_ValueToId(cx, argc >= 2 ? argv[1] : JSVAL_VOID, &id))
        return JS_FALSE;
    v = argc >= 3 ? argv[2] : JSVAL_VOID;
    ok = OBJ_SET_PROPERTY(cx, target, id, &v);
    if (ok)
        *rval = JSVAL_TRUE;
    return ok;
}

static JSBool
reflect_has(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *target, *obj2;
    JSProperty *prop;
    jsid id;
    JSBool ok;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target, "Reflect.has"))
        return JS_FALSE;
    if (!JS_ValueToId(cx, argc >= 2 ? argv[1] : JSVAL_VOID, &id))
        return JS_FALSE;
    ok = OBJ_LOOKUP_PROPERTY(cx, target, id, &obj2, &prop);
    if (ok) {
        *rval = BOOLEAN_TO_JSVAL(prop != NULL);
        if (prop)
            OBJ_DROP_PROPERTY(cx, obj2, prop);
    }
    return ok;
}

/* Build a C argv vector from an array-like JS value.  Returns NULL on
   error; the caller must JS_free the vector on success. */
static JSBool
reflect_build_args(JSContext *cx, jsval argsv, jsval **argvp, uintN *argcp)
{
    JSObject *arr;
    jsval *argv;
    jsval v;
    jsuint len;
    uintN i;

    *argvp = NULL;
    *argcp = 0;
    if (JSVAL_IS_VOID(argsv) || JSVAL_IS_NULL(argsv))
        return JS_TRUE;
    if (!JSVAL_IS_OBJECT(argsv)) {
        JS_ReportError(cx, "Reflect arguments list must be an object");
        return JS_FALSE;
    }
    arr = JSVAL_TO_OBJECT(argsv);
    if (!js_GetLengthProperty(cx, arr, &len))
        return JS_FALSE;
    if (len == 0)
        return JS_TRUE;
    argv = (jsval *)JS_malloc(cx, len * sizeof(jsval));
    if (!argv)
        return JS_FALSE;
    for (i = 0; i < len; i++) {
        if (!JS_GetElement(cx, arr, (jsint)i, &v)) {
            JS_free(cx, argv);
            return JS_FALSE;
        }
        argv[i] = v;
    }
    *argvp = argv;
    *argcp = len;
    return JS_TRUE;
}

static JSBool
reflect_apply(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *target, *thisObj;
    jsval *cargv, fval, thisv;
    uintN cargc;
    JSBool ok;
    JSTempValueRooter tvr;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target, "Reflect.apply"))
        return JS_FALSE;
    fval = OBJECT_TO_JSVAL(target);
    if (!jsval_is_callable(cx, fval)) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_NOT_FUNCTION, "Reflect.apply target");
        return JS_FALSE;
    }
    thisv = argc >= 2 ? argv[1] : JSVAL_VOID;
    if (JSVAL_IS_OBJECT(thisv))
        thisObj = JSVAL_TO_OBJECT(thisv);
    else if (JSVAL_IS_NULL(thisv) || JSVAL_IS_VOID(thisv))
        thisObj = JS_GetGlobalObject(cx);
    else if (!js_ValueToObject(cx, thisv, &thisObj))
        return JS_FALSE;
    if (!reflect_build_args(cx, argc >= 3 ? argv[2] : JSVAL_VOID, &cargv,
                            &cargc))
        return JS_FALSE;
    if (cargv)
        JS_PUSH_TEMP_ROOT(cx, cargc, cargv, &tvr);
    ok = js_InternalCall(cx, thisObj, fval, cargc, cargv, rval);
    if (cargv) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        JS_free(cx, cargv);
    }
    return ok;
}

static JSBool
reflect_construct(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                  jsval *rval)
{
    JSObject *target, *newobj, *proto;
    jsval *cargv, fval, protov;
    uintN cargc;
    JSBool ok;
    JSTempValueRooter tvr;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target, "Reflect.construct"))
        return JS_FALSE;
    fval = OBJECT_TO_JSVAL(target);
    if (!(VALUE_IS_FUNCTION(cx, fval) ||
          ((target->map->ops == &js_ObjectOps)
           ? OBJ_GET_CLASS(cx, target)->construct != NULL
           : target->map->ops->construct != NULL))) {
        JS_ReportErrorNumber(cx, js_GetErrorMessage, NULL,
                             JSMSG_NOT_CONSTRUCTOR, "Reflect.construct target");
        return JS_FALSE;
    }
    if (!reflect_build_args(cx, argc >= 2 ? argv[1] : JSVAL_VOID, &cargv,
                            &cargc))
        return JS_FALSE;
    if (cargv)
        JS_PUSH_TEMP_ROOT(cx, cargc, cargv, &tvr);
    if (js_IsProxyObject(cx, target)) {
        /* The construct trap receives the arguments and returns the result. */
        ok = js_InternalConstruct(cx, target, fval, cargc, cargv, rval);
    } else {
        /* Like js_InvokeConstructor: create the new object with the
           constructor's "prototype" property as its [[Prototype]]. */
        proto = NULL;
        if (!JS_GetProperty(cx, target, "prototype", &protov))
            ok = JS_FALSE;
        else {
            if (JSVAL_IS_OBJECT(protov))
                proto = JSVAL_TO_OBJECT(protov);
            newobj = js_NewObject(cx, &js_ObjectClass, proto,
                                  JS_GetGlobalObject(cx));
            if (!newobj) {
                ok = JS_FALSE;
            } else {
                ok = js_InternalConstruct(cx, newobj, fval, cargc, cargv,
                                          rval);
                if (ok && JSVAL_IS_PRIMITIVE(*rval))
                    *rval = OBJECT_TO_JSVAL(newobj);
            }
        }
    }
    if (cargv) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        JS_free(cx, cargv);
    }
    return ok;
}

static JSBool
reflect_ownKeys(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                jsval *rval)
{
    JSObject *target, *arr;
    JSIdArray *ida;
    jsval v;
    jsint i;
    JSTempValueRooter tvr;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target, "Reflect.ownKeys"))
        return JS_FALSE;
    ida = JS_Enumerate(cx, target);
    if (!ida)
        return JS_FALSE;
    arr = JS_NewArrayObject(cx, 0, NULL);
    if (!arr) {
        JS_DestroyIdArray(cx, ida);
        return JS_FALSE;
    }
    JS_PUSH_TEMP_ROOT_OBJECT(cx, arr, &tvr);
    for (i = 0; i < ida->length; i++) {
        if (!JS_IdToValue(cx, ida->vector[i], &v) ||
            !JS_SetElement(cx, arr, i, &v)) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            JS_DestroyIdArray(cx, ida);
            return JS_FALSE;
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    JS_DestroyIdArray(cx, ida);
    *rval = OBJECT_TO_JSVAL(arr);
    return JS_TRUE;
}

static JSBool
reflect_defineProperty(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                       jsval *rval)
{
    JSObject *target, *desc;
    jsid id;
    jsval value;
    JSPropertyOp getter, setter;
    uintN attrs;
    JSBool trapok, ok;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target,
                                "Reflect.defineProperty"))
        return JS_FALSE;
    if (argc < 3 || !JSVAL_IS_OBJECT(argv[2])) {
        JS_ReportError(cx, "Reflect.defineProperty descriptor must be an "
                     "object");
        return JS_FALSE;
    }
    desc = JSVAL_TO_OBJECT(argv[2]);
    if (!JS_ValueToId(cx, argc >= 2 ? argv[1] : JSVAL_VOID, &id))
        return JS_FALSE;
    if (!reflect_desc_to_native(cx, desc, &value, &getter, &setter, &attrs))
        return JS_FALSE;
    if (js_IsProxyObject(cx, target)) {
        ok = proxy_define_common(cx, target, id, value, getter, setter, attrs,
                                 &trapok);
        if (ok)
            *rval = BOOLEAN_TO_JSVAL(trapok);
        return ok;
    }
    ok = js_DefineProperty(cx, target, id, value, getter, setter, attrs, NULL);
    if (ok)
        *rval = JSVAL_TRUE;
    return ok;
}

static JSBool
reflect_deleteProperty(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                       jsval *rval)
{
    JSObject *target;
    jsid id;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target,
                                "Reflect.deleteProperty"))
        return JS_FALSE;
    if (!JS_ValueToId(cx, argc >= 2 ? argv[1] : JSVAL_VOID, &id))
        return JS_FALSE;
    return OBJ_DELETE_PROPERTY(cx, target, id, rval);
}

static JSBool
reflect_getOwnPropertyDescriptor(JSContext *cx, JSObject *obj, uintN argc,
                                 jsval *argv, jsval *rval)
{
    JSObject *target;
    jsid id;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target,
                                "Reflect.getOwnPropertyDescriptor"))
        return JS_FALSE;
    if (!JS_ValueToId(cx, argc >= 2 ? argv[1] : JSVAL_VOID, &id))
        return JS_FALSE;
    if (js_IsProxyObject(cx, target))
        return proxy_gopd_dispatch(cx, target, id, rval);
    return proxy_default_gopd(cx, target, id, rval);
}

static JSBool
reflect_getPrototypeOf(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                       jsval *rval)
{
    JSObject *target, *proto;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target,
                                "Reflect.getPrototypeOf"))
        return JS_FALSE;
    proto = JS_GetPrototype(cx, target);
    *rval = proto ? OBJECT_TO_JSVAL(proto) : JSVAL_NULL;
    return JS_TRUE;
}

static JSBool
reflect_setPrototypeOf(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
                       jsval *rval)
{
    JSObject *target, *proto;
    JSBool ok;

    (void)obj;
    if (!reflect_require_target(cx, argc, argv, &target,
                                "Reflect.setPrototypeOf"))
        return JS_FALSE;
    if (argc < 2 || (!JSVAL_IS_NULL(argv[1]) && !JSVAL_IS_OBJECT(argv[1]))) {
        JS_ReportError(cx, "Reflect.setPrototypeOf prototype must be an "
                     "object or null");
        return JS_FALSE;
    }
    proto = JSVAL_IS_NULL(argv[1]) ? NULL : JSVAL_TO_OBJECT(argv[1]);
    ok = JS_SetPrototype(cx, target, proto);
    if (ok)
        *rval = JSVAL_TRUE;
    return ok;
}

static JSFunctionSpec reflect_functions[] = {
    {"get",                     reflect_get,                      2, 0, 0},
    {"set",                     reflect_set,                      3, 0, 0},
    {"has",                     reflect_has,                      2, 0, 0},
    {"apply",                   reflect_apply,                    3, 0, 0},
    {"construct",               reflect_construct,                2, 0, 0},
    {"ownKeys",                 reflect_ownKeys,                  1, 0, 0},
    {"defineProperty",          reflect_defineProperty,           3, 0, 0},
    {"deleteProperty",          reflect_deleteProperty,           2, 0, 0},
    {"getOwnPropertyDescriptor", reflect_getOwnPropertyDescriptor, 2, 0, 0},
    {"getPrototypeOf",          reflect_getPrototypeOf,           1, 0, 0},
    {"setPrototypeOf",          reflect_setPrototypeOf,           2, 0, 0},
    {0, 0, 0, 0, 0}
};

/* ------------------------------------------------------------------ */
/* init                                                                */

JSBool
js_InitProxyClass(JSContext *cx, JSObject *obj)
{
    JSFunction *fn;
    JSObject *reflect;
    jsval rv;

    fn = JS_DefineFunction(cx, obj, "Proxy", proxy_constructor, 2, 0);
    if (!fn)
        return JS_FALSE;
    if (!JS_DefineFunction(cx, JS_GetFunctionObject(fn), "revocable",
                           proxy_revocable, 2, 0))
        return JS_FALSE;
    reflect = js_NewObject(cx, &js_ObjectClass, NULL, obj);
    if (!reflect)
        return JS_FALSE;
    if (!JS_DefineFunctions(cx, reflect, reflect_functions))
        return JS_FALSE;
    rv = OBJECT_TO_JSVAL(reflect);
    return JS_DefineProperty(cx, obj, "Reflect", rv, NULL, NULL,
                             JSPROP_PERMANENT);
}
