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

/*
 * RetroZilla: native ArrayBuffer, DataView, and the nine TypedArray classes
 * (Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array,
 * Int32Array, Uint32Array, Float32Array, Float64Array).
 *
 * Strict C89, zero SSE/SSE2.  Multi-byte element access uses memcpy so the
 * code is endian-safe on any host; DataView's explicit big/little endian
 * accessors assemble bytes with shifts.
 */

#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "jstypedarray.h"
#include "jsobj.h"
#include "jscntxt.h"
#include "jsgc.h"
#include "jsscope.h"
#include "jsarray.h"
#include "jsexn.h"
#include "jsfun.h"
#include "jsstr.h"

/* Dummy scope property returned by the typed array lookupProperty op for
   in-bounds indices (elements live in the backing buffer, not the scope).
   Only its attrs/slot fields are ever read by callers. */
static JSScopeProperty ta_index_sprop;

/* ------------------------------------------------------------------ */
/* Errors                                                              */
/* ------------------------------------------------------------------ */

/* Raise a RangeError/TypeError without a js.msg entry: build an Error
   object with the matching prototype so instanceof and .name hold. */
static JSBool
ta_throwError(JSContext *cx, JSProtoKey key, const char *message)
{
    JSObject *global, *ctor, *errObj;
    jsval pv;
    JSString *str;

    global = JS_GetGlobalObject(cx);
    if (!global || !JS_GetClassObject(cx, global, key, &ctor) || !ctor) {
        JS_ReportError(cx, "%s", message);
        return JS_FALSE;
    }
    if (!JS_GetProperty(cx, ctor, "prototype", &pv) || !JSVAL_IS_OBJECT(pv)) {
        JS_ReportError(cx, "%s", message);
        return JS_FALSE;
    }
    errObj = js_NewObject(cx, &js_ErrorClass, JSVAL_TO_OBJECT(pv), NULL);
    if (!errObj)
        return JS_FALSE;
    str = JS_NewStringCopyZ(cx, message);
    if (!str)
        return JS_FALSE;
    if (!JS_DefineProperty(cx, errObj, "message", STRING_TO_JSVAL(str),
                           NULL, NULL, JSPROP_ENUMERATE))
        return JS_FALSE;
    JS_SetPendingException(cx, OBJECT_TO_JSVAL(errObj));
    return JS_FALSE;
}

static JSBool
ta_rangeError(JSContext *cx, const char *message)
{
    return ta_throwError(cx, JSProto_RangeError, message);
}

static JSBool
ta_typeError(JSContext *cx, const char *message)
{
    return ta_throwError(cx, JSProto_TypeError, message);
}

/* ------------------------------------------------------------------ */
/* Element conversion (endian-safe, no SSE)                            */
/* ------------------------------------------------------------------ */

/* ToUint8Clamp: round to nearest, ties to even, NaN -> 0. */
static PRUint8
ta_clampToUint8(jsdouble d)
{
    jsdouble r, frac;

    if (d != d)
        return 0;
    if (d <= 0.0)
        return 0;
    if (d >= 255.0)
        return 255;
    r = floor(d);
    frac = d - r;
    if (frac > 0.5)
        r += 1.0;
    else if (frac == 0.5 && (((PRInt32) r) & 1))
        r += 1.0;
    if (r >= 255.0)
        return 255;
    return (PRUint8) r;
}

/* Store one element of the given type at p (platform byte order). */
static JSBool
ta_storeElem(JSContext *cx, int type, PRUint8 *p, jsval v)
{
    jsdouble d;
    int32 i32;
    PRUint16 u16;
    PRUint32 u32;
    PRUint64 u64;
    float f;

    switch (type) {
      case RZ_TA_INT8:
        if (!JS_ValueToECMAInt32(cx, v, &i32))
            return JS_FALSE;
        p[0] = (PRUint8) (i32 & 0xFF);
        return JS_TRUE;
      case RZ_TA_UINT8:
        if (!JS_ValueToECMAInt32(cx, v, &i32))
            return JS_FALSE;
        p[0] = (PRUint8) (i32 & 0xFF);
        return JS_TRUE;
      case RZ_TA_UINT8_CLAMPED:
        if (!JS_ValueToNumber(cx, v, &d))
            return JS_FALSE;
        p[0] = ta_clampToUint8(d);
        return JS_TRUE;
      case RZ_TA_INT16:
      case RZ_TA_UINT16:
        if (!JS_ValueToECMAInt32(cx, v, &i32))
            return JS_FALSE;
        u16 = (PRUint16) (i32 & 0xFFFF);
        memcpy(p, &u16, 2);
        return JS_TRUE;
      case RZ_TA_INT32:
      case RZ_TA_UINT32:
        if (!JS_ValueToECMAInt32(cx, v, &i32))
            return JS_FALSE;
        u32 = (PRUint32) i32;
        memcpy(p, &u32, 4);
        return JS_TRUE;
      case RZ_TA_FLOAT32:
        if (!JS_ValueToNumber(cx, v, &d))
            return JS_FALSE;
        f = (float) d;
        memcpy(&u32, &f, 4);
        memcpy(p, &u32, 4);
        return JS_TRUE;
      case RZ_TA_FLOAT64:
        if (!JS_ValueToNumber(cx, v, &d))
            return JS_FALSE;
        memcpy(&u64, &d, 8);
        memcpy(p, &u64, 8);
        return JS_TRUE;
    }
    return JS_TRUE;
}

/* Load one element of the given type from p (platform byte order). */
static JSBool
ta_loadElem(JSContext *cx, int type, const PRUint8 *p, jsval *vp)
{
    jsdouble d;
    PRInt32 i32;
    PRUint16 u16;
    PRUint32 u32;
    PRUint64 u64;
    float f;

    switch (type) {
      case RZ_TA_INT8:
        i32 = (PRInt32) p[0];
        if (i32 > 127)
            i32 -= 256;
        return JS_NewNumberValue(cx, (jsdouble) i32, vp);
      case RZ_TA_UINT8:
        return JS_NewNumberValue(cx, (jsdouble) p[0], vp);
      case RZ_TA_UINT8_CLAMPED:
        return JS_NewNumberValue(cx, (jsdouble) p[0], vp);
      case RZ_TA_INT16:
        memcpy(&u16, p, 2);
        i32 = (PRInt32) u16;
        if (i32 > 32767)
            i32 -= 65536;
        return JS_NewNumberValue(cx, (jsdouble) i32, vp);
      case RZ_TA_UINT16:
        memcpy(&u16, p, 2);
        return JS_NewNumberValue(cx, (jsdouble) u16, vp);
      case RZ_TA_INT32:
        memcpy(&u32, p, 4);
        i32 = (PRInt32) u32;
        return JS_NewNumberValue(cx, (jsdouble) i32, vp);
      case RZ_TA_UINT32:
        memcpy(&u32, p, 4);
        return JS_NewNumberValue(cx, (jsdouble) u32, vp);
      case RZ_TA_FLOAT32:
        memcpy(&u32, p, 4);
        memcpy(&f, &u32, 4);
        d = (jsdouble) f;
        return JS_NewNumberValue(cx, d, vp);
      case RZ_TA_FLOAT64:
        memcpy(&u64, p, 8);
        memcpy(&d, &u64, 8);
        return JS_NewNumberValue(cx, d, vp);
    }
    *vp = JSVAL_VOID;
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* Shared helpers                                                      */
/* ------------------------------------------------------------------ */

/* Clamp a slice/subarray/fill index pair per ES6 ToInteger + clamping. */
static void
ta_clampRange(jsdouble dbegin, jsdouble dend, JSBool hasEnd, jsuint len,
              jsint *beginp, jsint *endp)
{
    jsint b, e;
    jsint ilen = (jsint) len;

    if (dbegin != dbegin) {
        b = 0;
    } else {
        dbegin = (dbegin < 0.0) ? -floor(-dbegin) : floor(dbegin);
        if (dbegin < 0.0) {
            if (dbegin < -(jsdouble) ilen)
                b = 0;
            else
                b = ilen + (jsint) dbegin;
        } else if (dbegin > (jsdouble) ilen) {
            b = ilen;
        } else {
            b = (jsint) dbegin;
        }
    }

    if (!hasEnd) {
        e = ilen;
    } else if (dend != dend) {
        e = 0;
    } else {
        dend = (dend < 0.0) ? -floor(-dend) : floor(dend);
        if (dend < 0.0) {
            if (dend < -(jsdouble) ilen)
                e = 0;
            else
                e = ilen + (jsint) dend;
        } else if (dend > (jsdouble) ilen) {
            e = ilen;
        } else {
            e = (jsint) dend;
        }
    }

    if (e < b)
        e = b;
    *beginp = b;
    *endp = e;
}

static JSBool
ta_toRelIndex(JSContext *cx, jsval v, jsuint len, jsint *outp)
{
    jsdouble d;
    jsint ilen = (jsint) len;

    if (!JS_ValueToNumber(cx, v, &d))
        return JS_FALSE;
    if (d != d) {
        *outp = 0;
        return JS_TRUE;
    }
    d = (d < 0.0) ? -floor(-d) : floor(d);
    if (d < 0.0) {
        if (d < -(jsdouble) ilen)
            *outp = 0;
        else
            *outp = ilen + (jsint) d;
    } else if (d > (jsdouble) ilen) {
        *outp = ilen;
    } else {
        *outp = (jsint) d;
    }
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* ArrayBuffer                                                         */
/* ------------------------------------------------------------------ */

static void
ab_finalize(JSContext *cx, JSObject *obj)
{
    RZBufferData *bd = (RZBufferData *) JS_GetPrivate(cx, obj);

    if (bd) {
        if (bd->bytes)
            JS_free(cx, bd->bytes);
        JS_free(cx, bd);
        JS_SetPrivate(cx, obj, NULL);
    }
}

JSClass js_ArrayBufferClass = {
    "ArrayBuffer",
    JSCLASS_HAS_PRIVATE,
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   ab_finalize,
    JSCLASS_NO_OPTIONAL_MEMBERS
};

static RZBufferData *
ab_getData(JSContext *cx, JSObject *obj)
{
    if (!obj || OBJ_GET_CLASS(cx, obj) != &js_ArrayBufferClass)
        return NULL;
    return (RZBufferData *) JS_GetPrivate(cx, obj);
}

/* Create a zero-filled ArrayBuffer object with its prototype. */
static JSObject *
ab_new(JSContext *cx, jsuint byteLength)
{
    JSObject *global, *ctor, *obj;
    RZBufferData *bd;
    jsval pv, v;
    JSTempValueRooter tvr;

    global = JS_GetGlobalObject(cx);
    if (!global || !JS_GetProperty(cx, global, "ArrayBuffer", &pv) ||
        !JSVAL_IS_OBJECT(pv))
        return NULL;
    ctor = JSVAL_TO_OBJECT(pv);
    if (!JS_GetProperty(cx, ctor, "prototype", &pv) || !JSVAL_IS_OBJECT(pv))
        return NULL;

    bd = (RZBufferData *) JS_malloc(cx, sizeof(RZBufferData));
    if (!bd) {
        JS_ReportOutOfMemory(cx);
        return NULL;
    }
    bd->bytes = NULL;
    bd->byteLength = byteLength;
    if (byteLength > 0) {
        bd->bytes = (PRUint8 *) JS_malloc(cx, byteLength);
        if (!bd->bytes) {
            JS_free(cx, bd);
            JS_ReportOutOfMemory(cx);
            return NULL;
        }
        memset(bd->bytes, 0, byteLength);
    }

    obj = js_NewObject(cx, &js_ArrayBufferClass, JSVAL_TO_OBJECT(pv), NULL);
    if (!obj) {
        JS_free(cx, bd->bytes);
        JS_free(cx, bd);
        return NULL;
    }
    JS_SetPrivate(cx, obj, bd);
    JS_PUSH_TEMP_ROOT_OBJECT(cx, obj, &tvr);
    if (!JS_NewNumberValue(cx, (jsdouble) byteLength, &v)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return NULL;
    }
    if (!JS_DefineProperty(cx, obj, "byteLength", v, NULL, NULL,
                           JSPROP_READONLY | JSPROP_PERMANENT)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return NULL;
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return obj;
}

static JSBool
ab_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    uint32 len;
    JSObject *buf;

    if (argc < 1 || !JS_ValueToECMAUint32(cx, argv[0], &len))
        return JS_FALSE;
    buf = ab_new(cx, (jsuint) len);
    if (!buf)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(buf);
    return JS_TRUE;
}

/* ArrayBuffer.prototype.slice(begin, end) -> new ArrayBuffer */
static JSBool
ab_slice(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZBufferData *bd;
    jsdouble db, de;
    jsint begin, end, clen;
    JSObject *out;
    RZBufferData *obd;

    bd = ab_getData(cx, obj);
    if (!bd)
        return ta_typeError(cx, "ArrayBuffer.slice called on non-ArrayBuffer");

    db = 0.0;
    de = 0.0;
    if (argc > 0 && !JSVAL_IS_VOID(argv[0]) &&
        !JS_ValueToNumber(cx, argv[0], &db))
        return JS_FALSE;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1]) &&
        !JS_ValueToNumber(cx, argv[1], &de))
        return JS_FALSE;
    ta_clampRange(db, de, argc > 1 && !JSVAL_IS_VOID(argv[1]),
                  bd->byteLength, &begin, &end);
    clen = end - begin;

    out = ab_new(cx, (jsuint) clen);
    if (!out)
        return JS_FALSE;
    obd = ab_getData(cx, out);
    if (clen > 0 && obd && bd->bytes)
        memcpy(obd->bytes, bd->bytes + begin, (size_t) clen);
    *rval = OBJECT_TO_JSVAL(out);
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* Views (DataView + typed arrays)                                     */
/* ------------------------------------------------------------------ */

static void
view_finalize(JSContext *cx, JSObject *obj)
{
    RZViewData *vd = (RZViewData *) JS_GetPrivate(cx, obj);

    if (vd) {
        JS_free(cx, vd);
        JS_SetPrivate(cx, obj, NULL);
    }
}

static uint32
view_mark(JSContext *cx, JSObject *obj, void *arg)
{
    RZViewData *vd = (RZViewData *) JS_GetPrivate(cx, obj);

    (void) arg;
    if (vd && vd->buffer)
        js_MarkGCThing(cx, vd->buffer);
    return 0;
}

static RZViewData *
view_getData(JSContext *cx, JSObject *obj)
{
    JSClass *clasp;

    if (!obj)
        return NULL;
    clasp = OBJ_GET_CLASS(cx, obj);
    if (clasp == &js_DataViewClass ||
        clasp == &js_Int8ArrayClass || clasp == &js_Uint8ArrayClass ||
        clasp == &js_Uint8ClampedArrayClass || clasp == &js_Int16ArrayClass ||
        clasp == &js_Uint16ArrayClass || clasp == &js_Int32ArrayClass ||
        clasp == &js_Uint32ArrayClass || clasp == &js_Float32ArrayClass ||
        clasp == &js_Float64ArrayClass)
        return (RZViewData *) JS_GetPrivate(cx, obj);
    return NULL;
}

/* ArrayBuffer.isView(arg) */
static JSBool
ab_isView(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    JSObject *argObj;

    (void) obj;
    if (argc < 1 || !JSVAL_IS_OBJECT(argv[0]) || JSVAL_IS_NULL(argv[0])) {
        *rval = JSVAL_FALSE;
        return JS_TRUE;
    }
    argObj = JSVAL_TO_OBJECT(argv[0]);
    *rval = BOOLEAN_TO_JSVAL(view_getData(cx, argObj) != NULL);
    return JS_TRUE;
}

/* Create a view object over buffer.  elemType RZ_TA_DATAVIEW marks a
   DataView (no indexed elements). */
static JSObject *
view_new(JSContext *cx, JSClass *clasp, JSObject *proto, JSObject *buffer,
         jsuint byteOffset, jsuint byteLength, jsuint elemSize, int elemType)
{
    RZBufferData *bd;
    RZViewData *vd;
    JSObject *obj;
    jsval v;
    JSTempValueRooter tvr;

    bd = ab_getData(cx, buffer);
    if (!bd)
        return NULL;
    if ((jsuint) byteOffset + byteLength > bd->byteLength)
        return NULL;

    vd = (RZViewData *) JS_malloc(cx, sizeof(RZViewData));
    if (!vd) {
        JS_ReportOutOfMemory(cx);
        return NULL;
    }
    vd->buffer = buffer;
    vd->data = bd->bytes ? bd->bytes + byteOffset : NULL;
    vd->byteOffset = byteOffset;
    vd->byteLength = byteLength;
    vd->elemSize = elemSize;
    vd->length = elemSize > 0 ? byteLength / elemSize : 0;
    vd->elemType = elemType;

    obj = js_NewObject(cx, clasp, proto, NULL);
    if (!obj) {
        JS_free(cx, vd);
        return NULL;
    }
    JS_SetPrivate(cx, obj, vd);
    JS_PUSH_TEMP_ROOT_OBJECT(cx, obj, &tvr);
    if (!JS_DefineProperty(cx, obj, "buffer", OBJECT_TO_JSVAL(buffer),
                           NULL, NULL, JSPROP_READONLY | JSPROP_PERMANENT) ||
        !JS_NewNumberValue(cx, (jsdouble) byteOffset, &v) ||
        !JS_DefineProperty(cx, obj, "byteOffset", v,
                           NULL, NULL, JSPROP_READONLY | JSPROP_PERMANENT) ||
        !JS_NewNumberValue(cx, (jsdouble) byteLength, &v) ||
        !JS_DefineProperty(cx, obj, "byteLength", v,
                           NULL, NULL, JSPROP_READONLY | JSPROP_PERMANENT) ||
        !JS_NewNumberValue(cx, (jsdouble) vd->length, &v) ||
        !JS_DefineProperty(cx, obj, "length", v,
                           NULL, NULL, JSPROP_READONLY | JSPROP_PERMANENT)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return NULL;
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    return obj;
}

/* ------------------------------------------------------------------ */
/* Typed array custom object ops (indexed element access)               */
/* ------------------------------------------------------------------ */

static JSBool
ta_elemGet(JSContext *cx, JSObject *obj, jsint idx, jsval *vp)
{
    RZViewData *vd = view_getData(cx, obj);

    if (!vd || idx < 0 || (jsuint) idx >= vd->length) {
        *vp = JSVAL_VOID;
        return JS_TRUE;
    }
    if (!vd->data) {
        *vp = JSVAL_VOID;
        return JS_TRUE;
    }
    return ta_loadElem(cx, vd->elemType,
                       vd->data + (jsuint) idx * vd->elemSize, vp);
}

static JSBool
ta_elemSet(JSContext *cx, JSObject *obj, jsint idx, jsval v)
{
    RZViewData *vd = view_getData(cx, obj);

    if (!vd || idx < 0 || (jsuint) idx >= vd->length || !vd->data)
        return JS_TRUE; /* out of bounds writes are ignored */
    return ta_storeElem(cx, vd->elemType,
                        vd->data + (jsuint) idx * vd->elemSize, v);
}

/* Class-member getter: for integer ids read the backing buffer; for named
   ids behave like JS_PropertyStub (js_NativeGet preloads *vp with the slot
   value, so just return success). */
static JSBool
ta_class_getProperty(JSContext *cx, JSObject *obj, jsval id, jsval *vp)
{
    if (JSVAL_IS_INT(id))
        return ta_elemGet(cx, obj, JSVAL_TO_INT(id), vp);
    return JS_TRUE;
}

static JSBool
ta_class_addProperty(JSContext *cx, JSObject *obj, jsval id, jsval *vp)
{
    if (JSVAL_IS_INT(id))
        return ta_elemSet(cx, obj, JSVAL_TO_INT(id), *vp);
    return JS_PropertyStub(cx, obj, id, vp);
}

static JSBool
ta_ops_lookupProperty(JSContext *cx, JSObject *obj, jsid id, JSObject **objp,
                      JSProperty **propp)
{
    RZViewData *vd;

    if (JSVAL_IS_INT(id)) {
        vd = view_getData(cx, obj);
        if (vd && JSVAL_TO_INT(id) >= 0 &&
            (jsuint) JSVAL_TO_INT(id) < vd->length) {
            *objp = obj;
            *propp = (JSProperty *) &ta_index_sprop;
            return JS_TRUE;
        }
    }
    return js_ObjectOps.lookupProperty(cx, obj, id, objp, propp);
}

static JSBool
ta_ops_defineProperty(JSContext *cx, JSObject *obj, jsid id, jsval value,
                      JSPropertyOp getter, JSPropertyOp setter, uintN attrs,
                      JSProperty **propp)
{
    if (JSVAL_IS_INT(id)) {
        if (propp)
            *propp = NULL;
        return ta_elemSet(cx, obj, JSVAL_TO_INT(id), value);
    }
    return js_ObjectOps.defineProperty(cx, obj, id, value, getter, setter,
                                       attrs, propp);
}

static JSBool
ta_ops_getProperty(JSContext *cx, JSObject *obj, jsval id, jsval *vp)
{
    if (JSVAL_IS_INT(id))
        return ta_elemGet(cx, obj, JSVAL_TO_INT(id), vp);
    return js_ObjectOps.getProperty(cx, obj, id, vp);
}

static JSBool
ta_ops_setProperty(JSContext *cx, JSObject *obj, jsval id, jsval *vp)
{
    if (JSVAL_IS_INT(id))
        return ta_elemSet(cx, obj, JSVAL_TO_INT(id), *vp);
    return js_ObjectOps.setProperty(cx, obj, id, vp);
}

static JSBool
ta_ops_getAttributes(JSContext *cx, JSObject *obj, jsid id, JSProperty *prop,
                     uintN *attrsp)
{
    RZViewData *vd;

    if (JSVAL_IS_INT(id)) {
        vd = view_getData(cx, obj);
        if (vd && JSVAL_TO_INT(id) >= 0 &&
            (jsuint) JSVAL_TO_INT(id) < vd->length)
            *attrsp = JSPROP_ENUMERATE | JSPROP_PERMANENT;
        else
            *attrsp = 0;
        return JS_TRUE;
    }
    return js_ObjectOps.getAttributes(cx, obj, id, prop, attrsp);
}

static JSBool
ta_ops_setAttributes(JSContext *cx, JSObject *obj, jsid id, JSProperty *prop,
                     uintN *attrsp)
{
    if (JSVAL_IS_INT(id))
        return JS_TRUE;
    return js_ObjectOps.setAttributes(cx, obj, id, prop, attrsp);
}

static JSBool
ta_ops_deleteProperty(JSContext *cx, JSObject *obj, jsval id, jsval *rval)
{
    if (JSVAL_IS_INT(id)) {
        *rval = JSVAL_FALSE; /* indexed elements are non-configurable */
        return JS_TRUE;
    }
    return js_ObjectOps.deleteProperty(cx, obj, id, rval);
}

static JSBool
ta_ops_defaultValue(JSContext *cx, JSObject *obj, JSType hint, jsval *vp)
{
    return js_ObjectOps.defaultValue(cx, obj, hint, vp);
}

static JSBool
ta_ops_enumerate(JSContext *cx, JSObject *obj, JSIterateOp enum_op,
                 jsval *statep, jsid *idp)
{
    return js_ObjectOps.enumerate(cx, obj, enum_op, statep, idp);
}

static JSBool
ta_ops_checkAccess(JSContext *cx, JSObject *obj, jsid id, JSAccessMode mode,
                   jsval *vp, uintN *attrsp)
{
    return js_ObjectOps.checkAccess(cx, obj, id, mode, vp, attrsp);
}

static JSObjectMap *
ta_ops_newObjectMap(JSContext *cx, jsrefcount nrefs, JSObjectOps *ops,
                    JSClass *clasp, JSObject *obj)
{
    return js_ObjectOps.newObjectMap(cx, nrefs, ops, clasp, obj);
}

static void
ta_ops_destroyObjectMap(JSContext *cx, JSObjectMap *map)
{
    js_ObjectOps.destroyObjectMap(cx, map);
}

static uint32
ta_ops_mark(JSContext *cx, JSObject *obj, void *arg)
{
    return js_ObjectOps.mark(cx, obj, arg);
}

static void
ta_ops_clear(JSContext *cx, JSObject *obj)
{
    js_ObjectOps.clear(cx, obj);
}

static JSBool
ta_ops_setProto(JSContext *cx, JSObject *obj, uint32 slot, JSObject *pobj)
{
    return js_ObjectOps.setProto(cx, obj, slot, pobj);
}

static JSBool
ta_ops_setParent(JSContext *cx, JSObject *obj, uint32 slot, JSObject *pobj)
{
    return js_ObjectOps.setParent(cx, obj, slot, pobj);
}

static JSObjectOps rz_ta_ops = {
    ta_ops_newObjectMap,    ta_ops_destroyObjectMap,
    ta_ops_lookupProperty,  ta_ops_defineProperty,
    ta_ops_getProperty,     ta_ops_setProperty,
    ta_ops_getAttributes,   ta_ops_setAttributes,
    ta_ops_deleteProperty,  ta_ops_defaultValue,
    ta_ops_enumerate,       ta_ops_checkAccess,
    NULL,                   NULL,
    NULL,                   NULL,
    NULL,                   NULL,
    ta_ops_setProto,        ta_ops_setParent,
    ta_ops_mark,            ta_ops_clear,
    NULL,                   NULL
};

static JSObjectOps *
ta_getObjectOps(JSContext *cx, JSClass *clasp)
{
    (void) cx;
    (void) clasp;
    return &rz_ta_ops;
}

/* for-in over a typed array yields its indices. */
static JSBool
ta_newEnumerate(JSContext *cx, JSObject *obj, JSIterateOp enum_op,
                jsval *statep, jsid *idp)
{
    RZViewData *vd = view_getData(cx, obj);
    jsuint len = vd ? vd->length : 0;
    jsint i;

    switch (enum_op) {
      case JSENUMERATE_INIT:
        *statep = JSVAL_ZERO;
        if (idp) {
            if (len > (jsuint) 0x3FFFFFFF)
                *idp = INT_TO_JSVAL(0x3FFFFFFF);
            else
                *idp = INT_TO_JSVAL((jsint) len);
        }
        return JS_TRUE;
      case JSENUMERATE_NEXT:
        i = JSVAL_IS_INT(*statep) ? JSVAL_TO_INT(*statep) : 0;
        if ((jsuint) i < len && i >= 0) {
            *idp = INT_TO_JSID(i);
            *statep = INT_TO_JSVAL(i + 1);
        } else {
            *statep = JSVAL_NULL;
        }
        return JS_TRUE;
      case JSENUMERATE_DESTROY:
        *statep = JSVAL_NULL;
        return JS_TRUE;
    }
    return JS_TRUE;
}

/* ------------------------------------------------------------------ */
/* Typed array classes                                                 */
/* ------------------------------------------------------------------ */

#define TA_CLASS_DEF(varname, strname, etype)                                  \
JSClass varname = {                                                            \
    strname,                                                                   \
    JSCLASS_HAS_PRIVATE | JSCLASS_NEW_ENUMERATE,                               \
    ta_class_addProperty, JS_PropertyStub,                                     \
    ta_class_getProperty, JS_PropertyStub,                                     \
    (JSEnumerateOp) ta_newEnumerate, JS_ResolveStub, JS_ConvertStub,          \
    view_finalize,                                                             \
    ta_getObjectOps, NULL, NULL, NULL, NULL, NULL,                             \
    view_mark, NULL                                                            \
}

TA_CLASS_DEF(js_Int8ArrayClass,           "Int8Array",           RZ_TA_INT8);
TA_CLASS_DEF(js_Uint8ArrayClass,          "Uint8Array",          RZ_TA_UINT8);
TA_CLASS_DEF(js_Uint8ClampedArrayClass,   "Uint8ClampedArray",   RZ_TA_UINT8_CLAMPED);
TA_CLASS_DEF(js_Int16ArrayClass,          "Int16Array",          RZ_TA_INT16);
TA_CLASS_DEF(js_Uint16ArrayClass,         "Uint16Array",         RZ_TA_UINT16);
TA_CLASS_DEF(js_Int32ArrayClass,          "Int32Array",          RZ_TA_INT32);
TA_CLASS_DEF(js_Uint32ArrayClass,         "Uint32Array",         RZ_TA_UINT32);
TA_CLASS_DEF(js_Float32ArrayClass,        "Float32Array",        RZ_TA_FLOAT32);
TA_CLASS_DEF(js_Float64ArrayClass,        "Float64Array",        RZ_TA_FLOAT64);

JSClass js_DataViewClass = {
    "DataView",
    JSCLASS_HAS_PRIVATE,
    JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,  JS_PropertyStub,
    JS_EnumerateStub, JS_ResolveStub,   JS_ConvertStub,   view_finalize,
    NULL,             NULL,             NULL,             NULL,
    NULL,             NULL,             view_mark,        NULL
};

/* ------------------------------------------------------------------ */
/* Typed array constructor                                             */
/* ------------------------------------------------------------------ */

static JSObject *
ta_ctorProto(JSContext *cx)
{
    jsval pv;

    if (cx->fp && cx->fp->fun) {
        JSObject *fo = JS_GetFunctionObject(cx->fp->fun);
        if (fo && JS_GetProperty(cx, fo, "prototype", &pv) &&
            JSVAL_IS_OBJECT(pv))
            return JSVAL_TO_OBJECT(pv);
    }
    return NULL;
}

static JSBool
ta_construct(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
             jsval *rval, JSClass *clasp, int elemType, jsuint elemSize)
{
    JSObject *proto, *buf, *view, *src;
    RZBufferData *bd;
    RZViewData *svd, *vd;
    jsval v;
    jsuint i, len, byteOffset, length;
    uint32 u;
    JSBool ok = JS_FALSE;
    JSTempValueRooter tvrSrc, tvrBuf;

    proto = ta_ctorProto(cx);
    buf = NULL;
    view = NULL;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, JSVAL_NULL, &tvrSrc);
    JS_PUSH_TEMP_ROOT_OBJECT(cx, JSVAL_NULL, &tvrBuf);

    if (argc == 0 || JSVAL_IS_VOID(argv[0])) {
        buf = ab_new(cx, 0);
        if (!buf)
            goto out;
        tvrBuf.u.value = OBJECT_TO_JSVAL(buf);
        view = view_new(cx, clasp, proto, buf, 0, 0, elemSize, elemType);
        if (!view)
            goto out;
        *rval = OBJECT_TO_JSVAL(view);
        ok = JS_TRUE;
        goto out;
    }

    v = argv[0];
    if (JSVAL_IS_NUMBER(v)) {
        if (!JS_ValueToECMAUint32(cx, v, &u))
            goto fail;
        buf = ab_new(cx, (jsuint) u * elemSize);
        if (!buf)
            goto out;
        tvrBuf.u.value = OBJECT_TO_JSVAL(buf);
        view = view_new(cx, clasp, proto, buf, 0, (jsuint) u * elemSize,
                        elemSize, elemType);
        if (!view)
            goto out;
        *rval = OBJECT_TO_JSVAL(view);
        ok = JS_TRUE;
        goto out;
    }

    if (!JSVAL_IS_OBJECT(v)) {
        ta_typeError(cx, "TypedArray argument must be a number, array, buffer, or view");
        goto fail;
    }
    src = JSVAL_TO_OBJECT(v);
    tvrSrc.u.value = OBJECT_TO_JSVAL(src);

    if ((bd = ab_getData(cx, src))) {
        /* new TA(buffer [, byteOffset [, length]]) */
        byteOffset = 0;
        if (argc > 1 && !JSVAL_IS_VOID(argv[1])) {
            if (!JS_ValueToECMAUint32(cx, argv[1], &u))
                goto fail;
            byteOffset = (jsuint) u;
        }
        if (byteOffset > bd->byteLength) {
            ta_rangeError(cx, "TypedArray view out of buffer bounds");
            goto fail;
        }
        length = (bd->byteLength - byteOffset) / elemSize;
        if (argc > 2 && !JSVAL_IS_VOID(argv[2])) {
            if (!JS_ValueToECMAUint32(cx, argv[2], &u))
                goto fail;
            length = (jsuint) u;
        }
        if (byteOffset > bd->byteLength ||
            length > (bd->byteLength - byteOffset) / elemSize) {
            ta_rangeError(cx, "TypedArray view out of buffer bounds");
            goto fail;
        }
        view = view_new(cx, clasp, proto, src, byteOffset, length * elemSize,
                        elemSize, elemType);
        if (!view)
            goto out;
        *rval = OBJECT_TO_JSVAL(view);
        ok = JS_TRUE;
        goto out;
    }

    svd = view_getData(cx, src);
    if (svd && svd->elemType != RZ_TA_DATAVIEW) {
        /* new TA(otherTypedArray): copy with conversion */
        len = svd->length;
        buf = ab_new(cx, len * elemSize);
        if (!buf)
            goto out;
        tvrBuf.u.value = OBJECT_TO_JSVAL(buf);
        view = view_new(cx, clasp, proto, buf, 0, len * elemSize, elemSize,
                        elemType);
        if (!view)
            goto out;
        vd = view_getData(cx, view);
        for (i = 0; i < len; i++) {
            if (!ta_loadElem(cx, svd->elemType,
                             svd->data + i * svd->elemSize, &v) ||
                !ta_storeElem(cx, elemType, vd->data + i * elemSize, v))
                goto fail;
        }
        *rval = OBJECT_TO_JSVAL(view);
        ok = JS_TRUE;
        goto out;
    }

    /* array-like: new TA({length: n, ...}) */
    if (!js_GetLengthProperty(cx, src, &len))
        goto fail;
    buf = ab_new(cx, len * elemSize);
    if (!buf)
        goto out;
    tvrBuf.u.value = OBJECT_TO_JSVAL(buf);
    view = view_new(cx, clasp, proto, buf, 0, len * elemSize, elemSize,
                    elemType);
    if (!view)
        goto out;
    vd = view_getData(cx, view);
    for (i = 0; i < len; i++) {
        if (!OBJ_GET_PROPERTY(cx, src, INT_TO_JSID((jsint) i), &v) ||
            !ta_storeElem(cx, elemType, vd->data + i * elemSize, v))
            goto fail;
    }
    *rval = OBJECT_TO_JSVAL(view);
    ok = JS_TRUE;
    goto out;

  fail:
    ok = JS_FALSE;
  out:
    JS_POP_TEMP_ROOT(cx, &tvrBuf);
    JS_POP_TEMP_ROOT(cx, &tvrSrc);
    return ok;
}

#define TA_CTOR(name, clasp, etype, esize)                                     \
static JSBool                                                                  \
name(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)       \
{                                                                              \
    return ta_construct(cx, obj, argc, argv, rval, clasp, etype, esize);       \
}

TA_CTOR(ta_ctor_int8,   &js_Int8ArrayClass,           RZ_TA_INT8,          1)
TA_CTOR(ta_ctor_uint8,  &js_Uint8ArrayClass,          RZ_TA_UINT8,         1)
TA_CTOR(ta_ctor_u8c,    &js_Uint8ClampedArrayClass,   RZ_TA_UINT8_CLAMPED, 1)
TA_CTOR(ta_ctor_int16,  &js_Int16ArrayClass,          RZ_TA_INT16,         2)
TA_CTOR(ta_ctor_uint16, &js_Uint16ArrayClass,         RZ_TA_UINT16,        2)
TA_CTOR(ta_ctor_int32,  &js_Int32ArrayClass,          RZ_TA_INT32,         4)
TA_CTOR(ta_ctor_uint32, &js_Uint32ArrayClass,         RZ_TA_UINT32,        4)
TA_CTOR(ta_ctor_f32,    &js_Float32ArrayClass,        RZ_TA_FLOAT32,       4)
TA_CTOR(ta_ctor_f64,    &js_Float64ArrayClass,        RZ_TA_FLOAT64,       8)

typedef struct RZTypedArrayInfo {
    JSClass    *clasp;
    const char *name;
    JSNative    ctor;
    int         elemType;
    jsuint      elemSize;
} RZTypedArrayInfo;

static const RZTypedArrayInfo ta_infos[9] = {
    { &js_Int8ArrayClass,         "Int8Array",         ta_ctor_int8,   RZ_TA_INT8,          1 },
    { &js_Uint8ArrayClass,        "Uint8Array",        ta_ctor_uint8,  RZ_TA_UINT8,         1 },
    { &js_Uint8ClampedArrayClass, "Uint8ClampedArray", ta_ctor_u8c,    RZ_TA_UINT8_CLAMPED, 1 },
    { &js_Int16ArrayClass,        "Int16Array",        ta_ctor_int16,  RZ_TA_INT16,         2 },
    { &js_Uint16ArrayClass,       "Uint16Array",       ta_ctor_uint16, RZ_TA_UINT16,        2 },
    { &js_Int32ArrayClass,        "Int32Array",        ta_ctor_int32,  RZ_TA_INT32,         4 },
    { &js_Uint32ArrayClass,       "Uint32Array",       ta_ctor_uint32, RZ_TA_UINT32,        4 },
    { &js_Float32ArrayClass,      "Float32Array",      ta_ctor_f32,    RZ_TA_FLOAT32,       4 },
    { &js_Float64ArrayClass,      "Float64Array",      ta_ctor_f64,    RZ_TA_FLOAT64,       8 }
};

static const RZTypedArrayInfo *
ta_infoFromCtor(JSContext *cx, JSObject *ctor, JSObject **protop)
{
    JSFunction *fun;
    JSNative nat;
    jsval pv;
    int i;

    if (!ctor || !JS_ObjectIsFunction(cx, ctor))
        return NULL;
    fun = JS_ValueToFunction(cx, OBJECT_TO_JSVAL(ctor));
    if (!fun)
        return NULL;
    nat = FUN_NATIVE(fun);
    if (!nat)
        return NULL;
    for (i = 0; i < 9; i++) {
        if (ta_infos[i].ctor == nat) {
            if (protop) {
                *protop = NULL;
                if (JS_GetProperty(cx, ctor, "prototype", &pv) &&
                    JSVAL_IS_OBJECT(pv))
                    *protop = JSVAL_TO_OBJECT(pv);
            }
            return &ta_infos[i];
        }
    }
    return NULL;
}

static JSObject *
ta_allocView(JSContext *cx, JSClass *clasp, JSObject *proto, int elemType,
             jsuint elemSize, jsuint len, RZViewData **vdp)
{
    JSObject *buf, *out;
    JSTempValueRooter tvr;

    if (elemSize > 1 && len > ((jsuint) -1) / elemSize) {
        ta_rangeError(cx, "TypedArray length out of range");
        return NULL;
    }
    buf = ab_new(cx, len * elemSize);
    if (!buf)
        return NULL;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, buf, &tvr);
    out = view_new(cx, clasp, proto, buf, 0, len * elemSize, elemSize,
                   elemType);
    JS_POP_TEMP_ROOT(cx, &tvr);
    if (out && vdp)
        *vdp = view_getData(cx, out);
    return out;
}

/* TypedArray.of(...items) */
static JSBool
ta_of(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    const RZTypedArrayInfo *info;
    JSObject *proto, *out;
    RZViewData *ovd;
    uintN i;
    JSTempValueRooter tvr;

    info = ta_infoFromCtor(cx, obj, &proto);
    if (!info)
        return ta_typeError(cx, "TypedArray.of called on non-TypedArray constructor");

    out = ta_allocView(cx, info->clasp, proto, info->elemType,
                       info->elemSize, (jsuint) argc, &ovd);
    if (!out)
        return JS_FALSE;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, out, &tvr);
    for (i = 0; i < argc; i++) {
        if (!ta_storeElem(cx, info->elemType,
                          ovd->data + (jsuint) i * info->elemSize, argv[i])) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    *rval = OBJECT_TO_JSVAL(out);
    return JS_TRUE;
}

/* TypedArray.from(source [, mapfn [, thisArg]]) */
static JSBool
ta_from(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    const RZTypedArrayInfo *info;
    JSObject *proto, *src, *thisp, *out, *tmpArr, *iterObj, *stepObj;
    RZViewData *ovd;
    jsval mapfn, iterMethod, iterVal, stepVal, doneVal, val, mapped;
    jsval callargs[2];
    JSBool mapping, done, ok;
    jsuint len, i;
    JSTempValueRooter tvr;
    jsval roots[6]; /* 0: src, 1: thisp, 2: tmpArr, 3: out, 4: val, 5: iterObj */

    info = ta_infoFromCtor(cx, obj, &proto);
    if (!info)
        return ta_typeError(cx, "TypedArray.from called on non-TypedArray constructor");

    if (argc < 1 || JSVAL_IS_VOID(argv[0]) || JSVAL_IS_NULL(argv[0]))
        return ta_typeError(cx, "TypedArray.from requires an array-like or iterable object");

    mapping = JS_FALSE;
    mapfn = JSVAL_VOID;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1])) {
        if (!JSVAL_IS_OBJECT(argv[1]) || JSVAL_IS_NULL(argv[1]) ||
            !JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(argv[1])))
            return ta_typeError(cx, "TypedArray.from mapfn is not a function");
        mapping = JS_TRUE;
        mapfn = argv[1];
    }

    thisp = NULL;
    if (argc > 2 && !JSVAL_IS_VOID(argv[2]) && !JSVAL_IS_NULL(argv[2])) {
        if (!js_ValueToObject(cx, argv[2], &thisp))
            return JS_FALSE;
    }

    for (i = 0; i < 6; i++)
        roots[i] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 6, roots, &tvr);

    if (!js_ValueToObject(cx, argv[0], &src)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    roots[0] = OBJECT_TO_JSVAL(src);
    if (thisp)
        roots[1] = OBJECT_TO_JSVAL(thisp);

    out = NULL;
    ok = JS_FALSE;
    iterMethod = JSVAL_VOID;
    if (!JS_GetProperty(cx, src, "@@iterator", &iterMethod))
        goto done_out;

    if (!JSVAL_IS_VOID(iterMethod) && !JSVAL_IS_NULL(iterMethod)) {
        if (!JSVAL_IS_OBJECT(iterMethod) ||
            !JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(iterMethod))) {
            ta_typeError(cx, "TypedArray.from @@iterator is not a function");
            goto done_out;
        }
        tmpArr = JS_NewArrayObject(cx, 0, NULL);
        if (!tmpArr)
            goto done_out;
        roots[2] = OBJECT_TO_JSVAL(tmpArr);

        iterVal = JSVAL_VOID;
        if (!JS_CallFunctionValue(cx, src, iterMethod, 0, NULL, &iterVal) ||
            JSVAL_IS_PRIMITIVE(iterVal)) {
            if (!JS_IsExceptionPending(cx))
                ta_typeError(cx, "TypedArray.from iterator did not return an object");
            goto done_out;
        }
        roots[5] = iterVal;
        iterObj = JSVAL_TO_OBJECT(iterVal);
        len = 0;
        for (;;) {
            stepVal = JSVAL_VOID;
            if (!JS_CallFunctionName(cx, iterObj, "next", 0, NULL, &stepVal) ||
                JSVAL_IS_PRIMITIVE(stepVal)) {
                if (!JS_IsExceptionPending(cx))
                    ta_typeError(cx, "TypedArray.from iterator.next() did not return an object");
                goto done_out;
            }
            roots[4] = stepVal;
            stepObj = JSVAL_TO_OBJECT(stepVal);
            doneVal = JSVAL_FALSE;
            if (!JS_GetProperty(cx, stepObj, "done", &doneVal) ||
                !JS_ValueToBoolean(cx, doneVal, &done))
                goto done_out;
            if (done)
                break;
            if (!JS_GetProperty(cx, stepObj, "value", &val))
                goto done_out;
            roots[4] = val;
            if (!JS_SetElement(cx, tmpArr, (jsint) len, &val))
                goto done_out;
            len++;
        }

        out = ta_allocView(cx, info->clasp, proto, info->elemType,
                           info->elemSize, len, &ovd);
        if (!out)
            goto done_out;
        roots[3] = OBJECT_TO_JSVAL(out);

        for (i = 0; i < len; i++) {
            if (!JS_GetElement(cx, tmpArr, (jsint) i, &val))
                goto done_out;
            roots[4] = val;
            if (mapping) {
                callargs[0] = val;
                callargs[1] = INT_TO_JSVAL((jsint) i);
                mapped = JSVAL_VOID;
                if (!JS_CallFunctionValue(cx, thisp, mapfn, 2, callargs, &mapped))
                    goto done_out;
                val = mapped;
                roots[4] = val;
            }
            if (!ta_storeElem(cx, info->elemType,
                              ovd->data + i * info->elemSize, val))
                goto done_out;
        }
    } else {
        if (!js_GetLengthProperty(cx, src, &len))
            goto done_out;
        out = ta_allocView(cx, info->clasp, proto, info->elemType,
                           info->elemSize, len, &ovd);
        if (!out)
            goto done_out;
        roots[3] = OBJECT_TO_JSVAL(out);

        for (i = 0; i < len; i++) {
            if (!OBJ_GET_PROPERTY(cx, src, INT_TO_JSID((jsint) i), &val))
                goto done_out;
            roots[4] = val;
            if (mapping) {
                callargs[0] = val;
                callargs[1] = INT_TO_JSVAL((jsint) i);
                mapped = JSVAL_VOID;
                if (!JS_CallFunctionValue(cx, thisp, mapfn, 2, callargs, &mapped))
                    goto done_out;
                val = mapped;
                roots[4] = val;
            }
            if (!ta_storeElem(cx, info->elemType,
                              ovd->data + i * info->elemSize, val))
                goto done_out;
        }
    }

    *rval = OBJECT_TO_JSVAL(out);
    ok = JS_TRUE;

  done_out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Typed array prototype methods                                       */
/* ------------------------------------------------------------------ */

static RZViewData *
ta_requireView(JSContext *cx, JSObject *obj, const char *method)
{
    RZViewData *vd = view_getData(cx, obj);

    if (!vd || vd->elemType == RZ_TA_DATAVIEW) {
        ta_typeError(cx, method);
        return NULL;
    }
    return vd;
}

/* TA.prototype.slice(begin, end) -> new TA of same class, copied data */
static JSBool
ta_slice(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZViewData *vd;
    JSObject *proto, *buf, *out;
    RZViewData *ovd;
    jsdouble db, de;
    jsint begin, end, i;
    jsval v;
    JSTempValueRooter tvr;

    vd = ta_requireView(cx, obj, "TypedArray.prototype.slice");
    if (!vd)
        return JS_FALSE;

    db = 0.0;
    de = 0.0;
    if (argc > 0 && !JSVAL_IS_VOID(argv[0]) &&
        !JS_ValueToNumber(cx, argv[0], &db))
        return JS_FALSE;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1]) &&
        !JS_ValueToNumber(cx, argv[1], &de))
        return JS_FALSE;
    ta_clampRange(db, de, argc > 1 && !JSVAL_IS_VOID(argv[1]), vd->length,
                  &begin, &end);

    proto = OBJ_GET_PROTO(cx, obj);
    buf = ab_new(cx, (jsuint) (end - begin) * vd->elemSize);
    if (!buf)
        return JS_FALSE;
    JS_PUSH_TEMP_ROOT_OBJECT(cx, buf, &tvr);
    out = view_new(cx, OBJ_GET_CLASS(cx, obj), proto, buf, 0,
                   (jsuint) (end - begin) * vd->elemSize, vd->elemSize,
                   vd->elemType);
    if (out) {
        ovd = view_getData(cx, out);
        for (i = begin; i < end; i++) {
            if (!ta_loadElem(cx, vd->elemType,
                             vd->data + (jsuint) i * vd->elemSize, &v) ||
                !ta_storeElem(cx, vd->elemType,
                              ovd->data + (jsuint) (i - begin) * vd->elemSize,
                              v)) {
                JS_POP_TEMP_ROOT(cx, &tvr);
                return JS_FALSE;
            }
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    if (!out)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(out);
    return JS_TRUE;
}

/* TA.prototype.subarray(begin, end) -> new view on the same buffer */
static JSBool
ta_subarray(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
            jsval *rval)
{
    RZViewData *vd;
    JSObject *out;
    jsdouble db, de;
    jsint begin, end;

    vd = ta_requireView(cx, obj, "TypedArray.prototype.subarray");
    if (!vd)
        return JS_FALSE;

    db = 0.0;
    de = 0.0;
    if (argc > 0 && !JSVAL_IS_VOID(argv[0]) &&
        !JS_ValueToNumber(cx, argv[0], &db))
        return JS_FALSE;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1]) &&
        !JS_ValueToNumber(cx, argv[1], &de))
        return JS_FALSE;
    ta_clampRange(db, de, argc > 1 && !JSVAL_IS_VOID(argv[1]), vd->length,
                  &begin, &end);

    out = view_new(cx, OBJ_GET_CLASS(cx, obj), OBJ_GET_PROTO(cx, obj),
                   vd->buffer, vd->byteOffset + (jsuint) begin * vd->elemSize,
                   (jsuint) (end - begin) * vd->elemSize, vd->elemSize,
                   vd->elemType);
    if (!out)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(out);
    return JS_TRUE;
}

/* TA.prototype.set(arrayLike [, offset]) */
static JSBool
ta_set(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZViewData *vd, *svd;
    JSObject *src;
    jsval v;
    jsuint i, len, offset;
    int32 i32;

    vd = ta_requireView(cx, obj, "TypedArray.prototype.set");
    if (!vd)
        return JS_FALSE;
    if (argc < 1)
        return ta_typeError(cx, "TypedArray.set requires an argument");

    offset = 0;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1])) {
        if (!JS_ValueToInt32(cx, argv[1], &i32))
            return JS_FALSE;
        if (i32 < 0)
            return ta_rangeError(cx, "TypedArray.set offset must be >= 0");
        offset = (jsuint) i32;
    }

    if (JSVAL_IS_OBJECT(argv[0])) {
        src = JSVAL_TO_OBJECT(argv[0]);
        svd = view_getData(cx, src);
        if (svd && svd->elemType != RZ_TA_DATAVIEW) {
            len = svd->length;
            if (offset + len > vd->length)
                return ta_rangeError(cx, "TypedArray.set source too large");
            for (i = 0; i < len; i++) {
                if (!ta_loadElem(cx, svd->elemType,
                                 svd->data + i * svd->elemSize, &v) ||
                    !ta_storeElem(cx, vd->elemType,
                                  vd->data + (offset + i) * vd->elemSize, v))
                    return JS_FALSE;
            }
            *rval = OBJECT_TO_JSVAL(obj);
            return JS_TRUE;
        }
        if (!js_GetLengthProperty(cx, src, &len))
            return JS_FALSE;
        if (offset + len > vd->length)
            return ta_rangeError(cx, "TypedArray.set source too large");
        for (i = 0; i < len; i++) {
            if (!OBJ_GET_PROPERTY(cx, src, INT_TO_JSID((jsint) i), &v) ||
                !ta_storeElem(cx, vd->elemType,
                              vd->data + (offset + i) * vd->elemSize, v))
                return JS_FALSE;
        }
        *rval = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }
    return ta_typeError(cx, "TypedArray.set requires an array-like");
}

/* TA.prototype.fill(value [, start [, end]]) */
static JSBool
ta_fill(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZViewData *vd;
    jsdouble db, de, dval;
    jsint begin, end, i;
    jsval val, numVal;
    JSTempValueRooter tvr;

    vd = ta_requireView(cx, obj, "TypedArray.prototype.fill");
    if (!vd)
        return JS_FALSE;

    val = (argc > 0) ? argv[0] : JSVAL_VOID;
    if (!JS_ValueToNumber(cx, val, &dval))
        return JS_FALSE;

    db = 0.0;
    de = 0.0;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1]) &&
        !JS_ValueToNumber(cx, argv[1], &db))
        return JS_FALSE;
    if (argc > 2 && !JSVAL_IS_VOID(argv[2]) &&
        !JS_ValueToNumber(cx, argv[2], &de))
        return JS_FALSE;
    ta_clampRange(db, de, argc > 2 && !JSVAL_IS_VOID(argv[2]), vd->length,
                  &begin, &end);

    numVal = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 1, &numVal, &tvr);
    if (!JS_NewNumberValue(cx, dval, &numVal)) {
        JS_POP_TEMP_ROOT(cx, &tvr);
        return JS_FALSE;
    }
    tvr.u.value = numVal;
    for (i = begin; i < end; i++) {
        if (!ta_storeElem(cx, vd->elemType,
                          vd->data + (jsuint) i * vd->elemSize, numVal)) {
            JS_POP_TEMP_ROOT(cx, &tvr);
            return JS_FALSE;
        }
    }
    JS_POP_TEMP_ROOT(cx, &tvr);
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

/* TA.prototype.copyWithin(target, start [, end]) */
static JSBool
ta_copyWithin(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
              jsval *rval)
{
    RZViewData *vd;
    jsint to, from, fin, count;

    vd = ta_requireView(cx, obj, "TypedArray.prototype.copyWithin");
    if (!vd)
        return JS_FALSE;

    if (!ta_toRelIndex(cx, argc > 0 ? argv[0] : JSVAL_VOID, vd->length, &to))
        return JS_FALSE;
    if (!ta_toRelIndex(cx, argc > 1 ? argv[1] : JSVAL_VOID, vd->length, &from))
        return JS_FALSE;
    if (argc > 2 && !JSVAL_IS_VOID(argv[2])) {
        if (!ta_toRelIndex(cx, argv[2], vd->length, &fin))
            return JS_FALSE;
    } else {
        fin = (jsint) vd->length;
    }

    count = fin - from;
    if ((jsint) vd->length - to < count)
        count = (jsint) vd->length - to;
    if (count > 0 && vd->data) {
        memmove(vd->data + (jsuint) to * vd->elemSize,
                vd->data + (jsuint) from * vd->elemSize,
                (size_t) count * vd->elemSize);
    }
    *rval = OBJECT_TO_JSVAL(obj);
    return JS_TRUE;
}

/* TA.prototype.map(callbackfn [, thisArg]) */
static JSBool
ta_map(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZViewData *vd, *ovd;
    JSObject *thisp, *out;
    jsval callargs[3];
    jsval mapped;
    jsuint i, len;
    JSBool ok;
    JSTempValueRooter tvr;
    jsval roots[6]; /* 0: thisp, 1: out, 2-4: callargs, 5: mapped */

    vd = ta_requireView(cx, obj, "TypedArray.prototype.map");
    if (!vd)
        return JS_FALSE;
    if (argc < 1 || !JSVAL_IS_OBJECT(argv[0]) || JSVAL_IS_NULL(argv[0]) ||
        !JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(argv[0])))
        return ta_typeError(cx, "TypedArray.prototype.map callback is not a function");

    thisp = NULL;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1]) && !JSVAL_IS_NULL(argv[1])) {
        if (!js_ValueToObject(cx, argv[1], &thisp))
            return JS_FALSE;
    }

    len = vd->length;
    for (i = 0; i < 6; i++)
        roots[i] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 6, roots, &tvr);
    if (thisp)
        roots[0] = OBJECT_TO_JSVAL(thisp);

    ok = JS_FALSE;
    out = ta_allocView(cx, OBJ_GET_CLASS(cx, obj), OBJ_GET_PROTO(cx, obj),
                       vd->elemType, vd->elemSize, len, &ovd);
    if (!out)
        goto done_out;
    roots[1] = OBJECT_TO_JSVAL(out);

    for (i = 0; i < len; i++) {
        if (!ta_loadElem(cx, vd->elemType, vd->data + i * vd->elemSize,
                         &callargs[0]))
            goto done_out;
        callargs[1] = INT_TO_JSVAL((jsint) i);
        callargs[2] = OBJECT_TO_JSVAL(obj);
        roots[2] = callargs[0];
        roots[3] = callargs[1];
        roots[4] = callargs[2];
        mapped = JSVAL_VOID;
        if (!JS_CallFunctionValue(cx, thisp, argv[0], 3, callargs, &mapped))
            goto done_out;
        roots[5] = mapped;
        if (!ta_storeElem(cx, vd->elemType, ovd->data + i * vd->elemSize,
                          mapped))
            goto done_out;
    }

    *rval = OBJECT_TO_JSVAL(out);
    ok = JS_TRUE;

  done_out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

/* TA.prototype.filter(callbackfn [, thisArg]) */
static JSBool
ta_filter(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZViewData *vd, *ovd;
    JSObject *thisp, *kept, *out;
    jsval callargs[3];
    jsval res, elem;
    jsuint i, len, keptCount;
    JSBool selected, ok;
    JSTempValueRooter tvr;
    jsval roots[6]; /* 0: thisp, 1: kept, 2-4: callargs, 5: res */

    vd = ta_requireView(cx, obj, "TypedArray.prototype.filter");
    if (!vd)
        return JS_FALSE;
    if (argc < 1 || !JSVAL_IS_OBJECT(argv[0]) || JSVAL_IS_NULL(argv[0]) ||
        !JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(argv[0])))
        return ta_typeError(cx, "TypedArray.prototype.filter callback is not a function");

    thisp = NULL;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1]) && !JSVAL_IS_NULL(argv[1])) {
        if (!js_ValueToObject(cx, argv[1], &thisp))
            return JS_FALSE;
    }

    len = vd->length;
    for (i = 0; i < 6; i++)
        roots[i] = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 6, roots, &tvr);
    if (thisp)
        roots[0] = OBJECT_TO_JSVAL(thisp);

    ok = JS_FALSE;
    kept = JS_NewArrayObject(cx, 0, NULL);
    if (!kept)
        goto done_out;
    roots[1] = OBJECT_TO_JSVAL(kept);

    keptCount = 0;
    for (i = 0; i < len; i++) {
        if (!ta_loadElem(cx, vd->elemType, vd->data + i * vd->elemSize,
                         &callargs[0]))
            goto done_out;
        callargs[1] = INT_TO_JSVAL((jsint) i);
        callargs[2] = OBJECT_TO_JSVAL(obj);
        roots[2] = callargs[0];
        roots[3] = callargs[1];
        roots[4] = callargs[2];
        res = JSVAL_VOID;
        if (!JS_CallFunctionValue(cx, thisp, argv[0], 3, callargs, &res))
            goto done_out;
        roots[5] = res;
        if (!JS_ValueToBoolean(cx, res, &selected))
            goto done_out;
        if (selected) {
            if (!JS_SetElement(cx, kept, (jsint) keptCount, &callargs[0]))
                goto done_out;
            keptCount++;
        }
    }

    out = ta_allocView(cx, OBJ_GET_CLASS(cx, obj), OBJ_GET_PROTO(cx, obj),
                       vd->elemType, vd->elemSize, keptCount, &ovd);
    if (!out)
        goto done_out;
    roots[5] = OBJECT_TO_JSVAL(out);

    for (i = 0; i < keptCount; i++) {
        if (!JS_GetElement(cx, kept, (jsint) i, &elem) ||
            !ta_storeElem(cx, vd->elemType, ovd->data + i * vd->elemSize,
                          elem))
            goto done_out;
    }

    *rval = OBJECT_TO_JSVAL(out);
    ok = JS_TRUE;

  done_out:
    JS_POP_TEMP_ROOT(cx, &tvr);
    return ok;
}

static int
ta_isNegZero(jsdouble d)
{
    PRUint64 u64;

    if (d != 0.0)
        return 0;
    memcpy(&u64, &d, 8);
    return u64 != 0;
}

static jsdouble
ta_loadDouble(int type, const PRUint8 *p)
{
    PRInt32 i32;
    PRUint16 u16;
    PRUint32 u32;
    PRUint64 u64;
    float f;
    jsdouble d;

    switch (type) {
      case RZ_TA_INT8:
        i32 = (PRInt32) p[0];
        if (i32 > 127)
            i32 -= 256;
        return (jsdouble) i32;
      case RZ_TA_UINT8:
      case RZ_TA_UINT8_CLAMPED:
        return (jsdouble) p[0];
      case RZ_TA_INT16:
        memcpy(&u16, p, 2);
        i32 = (PRInt32) u16;
        if (i32 > 32767)
            i32 -= 65536;
        return (jsdouble) i32;
      case RZ_TA_UINT16:
        memcpy(&u16, p, 2);
        return (jsdouble) u16;
      case RZ_TA_INT32:
        memcpy(&u32, p, 4);
        return (jsdouble) (PRInt32) u32;
      case RZ_TA_UINT32:
        memcpy(&u32, p, 4);
        return (jsdouble) u32;
      case RZ_TA_FLOAT32:
        memcpy(&u32, p, 4);
        memcpy(&f, &u32, 4);
        return (jsdouble) f;
      case RZ_TA_FLOAT64:
        memcpy(&u64, p, 8);
        memcpy(&d, &u64, 8);
        return d;
    }
    return 0.0;
}

static void
ta_storeDouble(int type, PRUint8 *p, jsdouble d)
{
    PRUint16 u16;
    PRUint32 u32;
    PRUint64 u64;
    float f;

    switch (type) {
      case RZ_TA_INT8:
      case RZ_TA_UINT8:
      case RZ_TA_UINT8_CLAMPED:
        p[0] = (PRUint8) ((PRInt32) d & 0xFF);
        break;
      case RZ_TA_INT16:
      case RZ_TA_UINT16:
        u16 = (PRUint16) ((PRInt32) d & 0xFFFF);
        memcpy(p, &u16, 2);
        break;
      case RZ_TA_INT32:
        u32 = (PRUint32) (PRInt32) d;
        memcpy(p, &u32, 4);
        break;
      case RZ_TA_UINT32:
        u32 = (PRUint32) d;
        memcpy(p, &u32, 4);
        break;
      case RZ_TA_FLOAT32:
        f = (float) d;
        memcpy(&u32, &f, 4);
        memcpy(p, &u32, 4);
        break;
      case RZ_TA_FLOAT64:
        memcpy(&u64, &d, 8);
        memcpy(p, &u64, 8);
        break;
    }
}

/* ES6 22.2.3.25 SortCompare when comparefn is undefined. */
static int
ta_cmpNumeric(jsdouble x, jsdouble y)
{
    int xnan, ynan;

    xnan = (x != x);
    ynan = (y != y);
    if (xnan && ynan)
        return 0;
    if (xnan)
        return 1;
    if (ynan)
        return -1;
    if (x < y)
        return -1;
    if (x > y)
        return 1;
    if (x == 0.0 && y == 0.0) {
        int xnz = ta_isNegZero(x);
        int ynz = ta_isNegZero(y);
        if (xnz && !ynz)
            return -1;
        if (!xnz && ynz)
            return 1;
    }
    return 0;
}

static void
ta_mergeSortDoubles(jsdouble *arr, jsdouble *tmp, jsuint left, jsuint right)
{
    jsuint mid, i, j, k;

    if (right - left <= 1)
        return;
    mid = left + (right - left) / 2;
    ta_mergeSortDoubles(arr, tmp, left, mid);
    ta_mergeSortDoubles(arr, tmp, mid, right);

    i = left;
    j = mid;
    k = left;
    while (i < mid && j < right) {
        if (ta_cmpNumeric(arr[i], arr[j]) <= 0)
            tmp[k++] = arr[i++];
        else
            tmp[k++] = arr[j++];
    }
    while (i < mid)
        tmp[k++] = arr[i++];
    while (j < right)
        tmp[k++] = arr[j++];
    for (i = left; i < right; i++)
        arr[i] = tmp[i];
}

static JSBool
ta_mergeSortVals(JSContext *cx, jsval cmpfn, jsval *arr, jsval *tmp,
                 jsuint left, jsuint right)
{
    jsuint mid, i, j, k;
    jsval callargs[2];
    jsval res;
    jsdouble d;

    if (right - left <= 1)
        return JS_TRUE;
    mid = left + (right - left) / 2;
    if (!ta_mergeSortVals(cx, cmpfn, arr, tmp, left, mid) ||
        !ta_mergeSortVals(cx, cmpfn, arr, tmp, mid, right))
        return JS_FALSE;

    i = left;
    j = mid;
    k = left;
    while (i < mid && j < right) {
        callargs[0] = arr[i];
        callargs[1] = arr[j];
        res = JSVAL_VOID;
        if (!JS_CallFunctionValue(cx, NULL, cmpfn, 2, callargs, &res) ||
            !JS_ValueToNumber(cx, res, &d))
            return JS_FALSE;
        if (d != d || d <= 0.0)
            tmp[k++] = arr[i++];
        else
            tmp[k++] = arr[j++];
    }
    while (i < mid)
        tmp[k++] = arr[i++];
    while (j < right)
        tmp[k++] = arr[j++];
    for (i = left; i < right; i++)
        arr[i] = tmp[i];
    return JS_TRUE;
}

/* TA.prototype.sort([comparefn]) */
static JSBool
ta_sort(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)
{
    RZViewData *vd;
    jsuint len, i;
    JSBool hasCmp, ok;
    jsdouble *dvals, *dtmp;
    jsval *vals, *vtmp;
    JSTempValueRooter tvrVals, tvrTmp;

    vd = ta_requireView(cx, obj, "TypedArray.prototype.sort");
    if (!vd)
        return JS_FALSE;

    hasCmp = JS_FALSE;
    if (argc > 0 && !JSVAL_IS_VOID(argv[0])) {
        if (!JSVAL_IS_OBJECT(argv[0]) || JSVAL_IS_NULL(argv[0]) ||
            !JS_ObjectIsFunction(cx, JSVAL_TO_OBJECT(argv[0])))
            return ta_typeError(cx, "TypedArray.prototype.sort comparefn is not a function");
        hasCmp = JS_TRUE;
    }

    len = vd->length;
    if (len <= 1) {
        *rval = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }

    if (!hasCmp) {
        dvals = (jsdouble *) JS_malloc(cx, len * sizeof(jsdouble));
        dtmp = (jsdouble *) JS_malloc(cx, len * sizeof(jsdouble));
        if (!dvals || !dtmp) {
            JS_free(cx, dvals);
            JS_free(cx, dtmp);
            JS_ReportOutOfMemory(cx);
            return JS_FALSE;
        }
        for (i = 0; i < len; i++)
            dvals[i] = ta_loadDouble(vd->elemType, vd->data + i * vd->elemSize);
        ta_mergeSortDoubles(dvals, dtmp, 0, len);
        for (i = 0; i < len; i++)
            ta_storeDouble(vd->elemType, vd->data + i * vd->elemSize, dvals[i]);
        JS_free(cx, dvals);
        JS_free(cx, dtmp);
        *rval = OBJECT_TO_JSVAL(obj);
        return JS_TRUE;
    }

    vals = (jsval *) JS_malloc(cx, len * sizeof(jsval));
    vtmp = (jsval *) JS_malloc(cx, len * sizeof(jsval));
    if (!vals || !vtmp) {
        JS_free(cx, vals);
        JS_free(cx, vtmp);
        JS_ReportOutOfMemory(cx);
        return JS_FALSE;
    }
    for (i = 0; i < len; i++) {
        vals[i] = JSVAL_VOID;
        vtmp[i] = JSVAL_VOID;
    }
    JS_PUSH_TEMP_ROOT(cx, len, vals, &tvrVals);
    JS_PUSH_TEMP_ROOT(cx, len, vtmp, &tvrTmp);

    ok = JS_FALSE;
    for (i = 0; i < len; i++) {
        if (!ta_loadElem(cx, vd->elemType, vd->data + i * vd->elemSize,
                         &vals[i]))
            goto sort_out;
    }
    if (!ta_mergeSortVals(cx, argv[0], vals, vtmp, 0, len))
        goto sort_out;
    for (i = 0; i < len; i++) {
        if (!ta_storeElem(cx, vd->elemType, vd->data + i * vd->elemSize,
                          vals[i]))
            goto sort_out;
    }
    *rval = OBJECT_TO_JSVAL(obj);
    ok = JS_TRUE;

  sort_out:
    JS_POP_TEMP_ROOT(cx, &tvrTmp);
    JS_POP_TEMP_ROOT(cx, &tvrVals);
    JS_free(cx, vals);
    JS_free(cx, vtmp);
    return ok;
}

/* ------------------------------------------------------------------ */
/* DataView                                                            */
/* ------------------------------------------------------------------ */

static JSBool
dv_constructor(JSContext *cx, JSObject *obj, uintN argc, jsval *argv,
               jsval *rval)
{
    JSObject *proto, *buf, *view;
    RZBufferData *bd;
    jsuint byteOffset, byteLength;
    uint32 u;

    if (argc < 1 || !JSVAL_IS_OBJECT(argv[0]) ||
        !(bd = ab_getData(cx, JSVAL_TO_OBJECT(argv[0]))))
        return ta_typeError(cx, "DataView requires an ArrayBuffer");
    buf = JSVAL_TO_OBJECT(argv[0]);

    proto = ta_ctorProto(cx);
    byteOffset = 0;
    byteLength = bd->byteLength;
    if (argc > 1 && !JSVAL_IS_VOID(argv[1])) {
        if (!JS_ValueToECMAUint32(cx, argv[1], &u))
            return JS_FALSE;
        byteOffset = (jsuint) u;
    }
    if (argc > 2 && !JSVAL_IS_VOID(argv[2])) {
        if (!JS_ValueToECMAUint32(cx, argv[2], &u))
            return JS_FALSE;
        byteLength = (jsuint) u;
    } else {
        if (byteOffset > bd->byteLength)
            return ta_rangeError(cx, "DataView offset out of bounds");
        byteLength = bd->byteLength - byteOffset;
    }
    if (byteOffset > bd->byteLength || byteLength > bd->byteLength - byteOffset)
        return ta_rangeError(cx, "DataView view out of buffer bounds");

    view = view_new(cx, &js_DataViewClass, proto, buf, byteOffset, byteLength,
                    1, RZ_TA_DATAVIEW);
    if (!view)
        return JS_FALSE;
    *rval = OBJECT_TO_JSVAL(view);
    return JS_TRUE;
}

static RZViewData *
dv_require(JSContext *cx, JSObject *obj, const char *method)
{
    RZViewData *vd = view_getData(cx, obj);

    if (!vd || vd->elemType != RZ_TA_DATAVIEW) {
        ta_typeError(cx, method);
        return NULL;
    }
    return vd;
}

/* Read an offset and bounds-check size bytes. */
static JSBool
dv_offset(JSContext *cx, RZViewData *vd, jsval v, jsuint size,
          jsuint *offsetp)
{
    uint32 u;

    if (!JS_ValueToECMAUint32(cx, v, &u))
        return JS_FALSE;
    if ((jsuint) u > vd->byteLength || size > vd->byteLength - (jsuint) u)
        return ta_rangeError(cx, "DataView access out of bounds");
    *offsetp = (jsuint) u;
    return JS_TRUE;
}

static PRUint16
dv_readU16(const PRUint8 *p, JSBool le)
{
    if (le)
        return (PRUint16) (p[0] | ((PRUint16) p[1] << 8));
    return (PRUint16) (((PRUint16) p[0] << 8) | p[1]);
}

static PRUint32
dv_readU32(const PRUint8 *p, JSBool le)
{
    if (le)
        return (PRUint32) p[0] | ((PRUint32) p[1] << 8) |
               ((PRUint32) p[2] << 16) | ((PRUint32) p[3] << 24);
    return ((PRUint32) p[0] << 24) | ((PRUint32) p[1] << 16) |
           ((PRUint32) p[2] << 8) | (PRUint32) p[3];
}

static PRUint64
dv_readU64(const PRUint8 *p, JSBool le)
{
    PRUint64 v;
    int i;

    v = 0;
    if (le) {
        for (i = 7; i >= 0; i--)
            v = (v << 8) | p[i];
    } else {
        for (i = 0; i < 8; i++)
            v = (v << 8) | p[i];
    }
    return v;
}

static void
dv_writeU16(PRUint8 *p, PRUint16 v, JSBool le)
{
    if (le) {
        p[0] = (PRUint8) (v & 0xFF);
        p[1] = (PRUint8) (v >> 8);
    } else {
        p[0] = (PRUint8) (v >> 8);
        p[1] = (PRUint8) (v & 0xFF);
    }
}

static void
dv_writeU32(PRUint8 *p, PRUint32 v, JSBool le)
{
    if (le) {
        p[0] = (PRUint8) (v & 0xFF);
        p[1] = (PRUint8) ((v >> 8) & 0xFF);
        p[2] = (PRUint8) ((v >> 16) & 0xFF);
        p[3] = (PRUint8) ((v >> 24) & 0xFF);
    } else {
        p[0] = (PRUint8) ((v >> 24) & 0xFF);
        p[1] = (PRUint8) ((v >> 16) & 0xFF);
        p[2] = (PRUint8) ((v >> 8) & 0xFF);
        p[3] = (PRUint8) (v & 0xFF);
    }
}

static void
dv_writeU64(PRUint8 *p, PRUint64 v, JSBool le)
{
    int i;

    if (le) {
        for (i = 0; i < 8; i++) {
            p[i] = (PRUint8) (v & 0xFF);
            v >>= 8;
        }
    } else {
        for (i = 7; i >= 0; i--) {
            p[i] = (PRUint8) (v & 0xFF);
            v >>= 8;
        }
    }
}

/* DataView getters: (offset [, littleEndian]).  The body must assign the
   result to d (a jsdouble declared by the macro). */
#define DV_GETTER(name, size, body)                                            \
static JSBool                                                                  \
name(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)       \
{                                                                              \
    RZViewData *vd;                                                            \
    jsuint off = 0;                                                            \
    JSBool le;                                                                 \
    jsdouble d;                                                                \
    if (!(vd = dv_require(cx, obj, "DataView." #name)))                        \
        return JS_FALSE;                                                       \
    if (argc < 1 || !dv_offset(cx, vd, argv[0], size, &off))                  \
        return JS_FALSE;                                                       \
    le = JS_FALSE;                                                             \
    if (argc > 1 && !JS_ValueToBoolean(cx, argv[1], &le))                      \
        return JS_FALSE;                                                       \
    body                                                                       \
    return JS_NewNumberValue(cx, d, rval);                                     \
}

/* DataView setters: (offset, value [, littleEndian]).  The body uses val
   (the converted value) and le. */
#define DV_SETTER(name, ctype, size, body)                                     \
static JSBool                                                                  \
name(JSContext *cx, JSObject *obj, uintN argc, jsval *argv, jsval *rval)       \
{                                                                              \
    RZViewData *vd;                                                            \
    jsuint off = 0;                                                            \
    JSBool le;                                                                 \
    jsdouble d;                                                                \
    ctype val;                                                                 \
    if (!(vd = dv_require(cx, obj, "DataView." #name)))                        \
        return JS_FALSE;                                                       \
    if (argc < 2 || !dv_offset(cx, vd, argv[0], size, &off))                   \
        return JS_FALSE;                                                       \
    if (!JS_ValueToNumber(cx, argv[1], &d))                                    \
        return JS_FALSE;                                                       \
    val = (ctype) d;                                                           \
    le = JS_FALSE;                                                             \
    if (argc > 2 && !JS_ValueToBoolean(cx, argv[2], &le))                      \
        return JS_FALSE;                                                       \
    body                                                                       \
    *rval = JSVAL_VOID;                                                        \
    return JS_TRUE;                                                            \
}

DV_GETTER(dv_getInt8,   1, { PRInt32 x = (PRInt32) vd->data[off];
                             if (x > 127) x -= 256; d = (jsdouble) x; })
DV_GETTER(dv_getUint8,  1, { d = (jsdouble) vd->data[off]; })
DV_GETTER(dv_getInt16,  2, { PRInt32 x = (PRInt32) dv_readU16(vd->data + off, le);
                             if (x > 32767) x -= 65536; d = (jsdouble) x; })
DV_GETTER(dv_getUint16, 2, { d = (jsdouble) dv_readU16(vd->data + off, le); })
DV_GETTER(dv_getInt32,  4, { d = (jsdouble) (PRInt32) dv_readU32(vd->data + off, le); })
DV_GETTER(dv_getUint32, 4, { d = (jsdouble) dv_readU32(vd->data + off, le); })
DV_GETTER(dv_getFloat32, 4, { PRUint32 b = dv_readU32(vd->data + off, le);
                              float f; memcpy(&f, &b, 4); d = (jsdouble) f; })
DV_GETTER(dv_getFloat64, 8, { PRUint64 b = dv_readU64(vd->data + off, le);
                              jsdouble dd; memcpy(&dd, &b, 8); d = dd; })

DV_SETTER(dv_setInt8,   PRInt8,   1, { vd->data[off] = (PRUint8) (val & 0xFF); })
DV_SETTER(dv_setUint8,  PRUint8,  1, { vd->data[off] = (PRUint8) val; })
DV_SETTER(dv_setInt16,  PRInt16,  2, { dv_writeU16(vd->data + off, (PRUint16) (val & 0xFFFF), le); })
DV_SETTER(dv_setUint16, PRUint16, 2, { dv_writeU16(vd->data + off, (PRUint16) val, le); })
DV_SETTER(dv_setInt32,  PRInt32,  4, { dv_writeU32(vd->data + off, (PRUint32) val, le); })
DV_SETTER(dv_setUint32, PRUint32, 4, { dv_writeU32(vd->data + off, (PRUint32) val, le); })
DV_SETTER(dv_setFloat32, float,   4, { PRUint32 b; memcpy(&b, &val, 4);
                                       dv_writeU32(vd->data + off, b, le); })
DV_SETTER(dv_setFloat64, jsdouble, 8, { PRUint64 b; memcpy(&b, &val, 8);
                                        dv_writeU64(vd->data + off, b, le); })

/* ------------------------------------------------------------------ */
/* Public embedding accessors                                          */
/* ------------------------------------------------------------------ */

JS_PUBLIC_API(JSBool)
JS_IsArrayBufferObject(JSContext *cx, JSObject *obj)
{
    return obj && OBJ_GET_CLASS(cx, obj) == &js_ArrayBufferClass;
}

JS_PUBLIC_API(JSBool)
JS_IsTypedArrayObject(JSContext *cx, JSObject *obj)
{
    RZViewData *vd = view_getData(cx, obj);

    return vd && vd->elemType != RZ_TA_DATAVIEW;
}

JS_PUBLIC_API(JSBool)
JS_IsDataViewObject(JSContext *cx, JSObject *obj)
{
    RZViewData *vd = view_getData(cx, obj);

    return vd && vd->elemType == RZ_TA_DATAVIEW;
}

JS_PUBLIC_API(PRUint8 *)
JS_GetArrayBufferData(JSContext *cx, JSObject *obj, jsuint *byteLengthp)
{
    RZBufferData *bd = ab_getData(cx, obj);

    if (!bd)
        return NULL;
    if (byteLengthp)
        *byteLengthp = bd->byteLength;
    return bd->bytes;
}

JS_PUBLIC_API(PRUint8 *)
JS_GetViewData(JSContext *cx, JSObject *obj, jsuint *byteOffsetp,
               jsuint *byteLengthp)
{
    RZViewData *vd = view_getData(cx, obj);

    if (!vd)
        return NULL;
    if (byteOffsetp)
        *byteOffsetp = vd->byteOffset;
    if (byteLengthp)
        *byteLengthp = vd->byteLength;
    return vd->data;
}

/* ------------------------------------------------------------------ */
/* Class installation                                                  */
/* ------------------------------------------------------------------ */

static JSBool
ta_defineCtor(JSContext *cx, JSObject *obj, const char *name, JSNative ctor,
              jsuint elemSize)
{
    JSObject *fnObj, *proto;
    jsval pv;

    if (!JS_DefineFunction(cx, obj, name, ctor, 1, 0))
        return JS_FALSE;
    if (!JS_GetProperty(cx, obj, name, &pv) || !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    fnObj = JSVAL_TO_OBJECT(pv);
    if (!JS_GetProperty(cx, fnObj, "prototype", &pv) || !JSVAL_IS_OBJECT(pv))
        return JS_FALSE;
    proto = JSVAL_TO_OBJECT(pv);

    if (elemSize > 0) {
        if (!JS_DefineProperty(cx, proto, "BYTES_PER_ELEMENT",
                               INT_TO_JSVAL((jsint) elemSize), NULL, NULL,
                               JSPROP_READONLY | JSPROP_PERMANENT) ||
            !JS_DefineProperty(cx, fnObj, "BYTES_PER_ELEMENT",
                               INT_TO_JSVAL((jsint) elemSize), NULL, NULL,
                               JSPROP_READONLY | JSPROP_PERMANENT))
            return JS_FALSE;
    }
    if (!JS_DefineFunction(cx, fnObj, "from", ta_from, 1, 0) ||
        !JS_DefineFunction(cx, fnObj, "of", ta_of, 0, 0) ||
        !JS_DefineFunction(cx, proto, "subarray", ta_subarray, 2, 0) ||
        !JS_DefineFunction(cx, proto, "slice", ta_slice, 2, 0) ||
        !JS_DefineFunction(cx, proto, "set", ta_set, 2, 0) ||
        !JS_DefineFunction(cx, proto, "fill", ta_fill, 3, 0) ||
        !JS_DefineFunction(cx, proto, "copyWithin", ta_copyWithin, 2, 0) ||
        !JS_DefineFunction(cx, proto, "map", ta_map, 1, 0) ||
        !JS_DefineFunction(cx, proto, "filter", ta_filter, 1, 0) ||
        !JS_DefineFunction(cx, proto, "sort", ta_sort, 1, 0))
        return JS_FALSE;
    return JS_TRUE;
}

JSObject *
js_InitTypedArrayClass(JSContext *cx, JSObject *obj)
{
    JSObject *fnObj, *proto;
    jsval pv;

    /* OBJ_IS_NATIVE() tests ops->newObjectMap against js_ObjectOps, so the
       typed array ops vtable must share the default newObjectMap pointer. */
    rz_ta_ops.newObjectMap = js_ObjectOps.newObjectMap;

    /* Backing store for the dummy index property used by lookupProperty. */
    ta_index_sprop.id = INT_TO_JSID(0);
    ta_index_sprop.slot = SPROP_INVALID_SLOT;
    ta_index_sprop.attrs = JSPROP_ENUMERATE | JSPROP_PERMANENT;
    ta_index_sprop.getter = NULL;
    ta_index_sprop.setter = NULL;

    /* ArrayBuffer */
    if (!JS_DefineFunction(cx, obj, "ArrayBuffer", ab_constructor, 1, 0))
        return NULL;
    if (!JS_GetProperty(cx, obj, "ArrayBuffer", &pv) || !JSVAL_IS_OBJECT(pv))
        return NULL;
    fnObj = JSVAL_TO_OBJECT(pv);
    if (!JS_DefineFunction(cx, fnObj, "isView", ab_isView, 1, 0))
        return NULL;
    if (!JS_GetProperty(cx, fnObj, "prototype", &pv) || !JSVAL_IS_OBJECT(pv))
        return NULL;
    proto = JSVAL_TO_OBJECT(pv);
    if (!JS_DefineFunction(cx, proto, "slice", ab_slice, 2, 0))
        return NULL;

    /* DataView */
    if (!JS_DefineFunction(cx, obj, "DataView", dv_constructor, 3, 0))
        return NULL;
    if (!JS_GetProperty(cx, obj, "DataView", &pv) || !JSVAL_IS_OBJECT(pv))
        return NULL;
    fnObj = JSVAL_TO_OBJECT(pv);
    if (!JS_GetProperty(cx, fnObj, "prototype", &pv) || !JSVAL_IS_OBJECT(pv))
        return NULL;
    proto = JSVAL_TO_OBJECT(pv);
    if (!JS_DefineFunction(cx, proto, "getInt8", dv_getInt8, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getUint8", dv_getUint8, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getInt16", dv_getInt16, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getUint16", dv_getUint16, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getInt32", dv_getInt32, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getUint32", dv_getUint32, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getFloat32", dv_getFloat32, 2, 0) ||
        !JS_DefineFunction(cx, proto, "getFloat64", dv_getFloat64, 2, 0) ||
        !JS_DefineFunction(cx, proto, "setInt8", dv_setInt8, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setUint8", dv_setUint8, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setInt16", dv_setInt16, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setUint16", dv_setUint16, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setInt32", dv_setInt32, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setUint32", dv_setUint32, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setFloat32", dv_setFloat32, 3, 0) ||
        !JS_DefineFunction(cx, proto, "setFloat64", dv_setFloat64, 3, 0))
        return NULL;

    /* The nine typed arrays */
    if (!ta_defineCtor(cx, obj, "Int8Array", ta_ctor_int8, 1) ||
        !ta_defineCtor(cx, obj, "Uint8Array", ta_ctor_uint8, 1) ||
        !ta_defineCtor(cx, obj, "Uint8ClampedArray", ta_ctor_u8c, 1) ||
        !ta_defineCtor(cx, obj, "Int16Array", ta_ctor_int16, 2) ||
        !ta_defineCtor(cx, obj, "Uint16Array", ta_ctor_uint16, 2) ||
        !ta_defineCtor(cx, obj, "Int32Array", ta_ctor_int32, 4) ||
        !ta_defineCtor(cx, obj, "Uint32Array", ta_ctor_uint32, 4) ||
        !ta_defineCtor(cx, obj, "Float32Array", ta_ctor_f32, 4) ||
        !ta_defineCtor(cx, obj, "Float64Array", ta_ctor_f64, 8))
        return NULL;

    return obj;
}
