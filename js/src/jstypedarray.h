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

#ifndef jstypedarray_h___
#define jstypedarray_h___

#include "prtypes.h"
#include "jsapi.h"
#include "jspubtd.h"

JS_BEGIN_EXTERN_C

/* Element type tags for the nine typed array flavors. */
#define RZ_TA_INT8            0
#define RZ_TA_UINT8           1
#define RZ_TA_UINT8_CLAMPED   2
#define RZ_TA_INT16           3
#define RZ_TA_UINT16          4
#define RZ_TA_INT32           5
#define RZ_TA_UINT32          6
#define RZ_TA_FLOAT32         7
#define RZ_TA_FLOAT64         8
#define RZ_TA_DATAVIEW       -1

/* Backing store owned by an ArrayBuffer object (private slot). */
typedef struct RZBufferData {
    PRUint8 *bytes;         /* malloc'd, zero-filled at allocation */
    jsuint   byteLength;
} RZBufferData;

/* View state shared by DataView and all typed arrays (private slot). */
typedef struct RZViewData {
    JSObject *buffer;       /* owning ArrayBuffer object, GC-marked */
    PRUint8  *data;         /* buffer bytes + byteOffset */
    jsuint    byteOffset;
    jsuint    byteLength;   /* view length in bytes */
    jsuint    length;       /* view length in elements */
    jsuint    elemSize;     /* bytes per element */
    int       elemType;     /* RZ_TA_* */
} RZViewData;

extern JSClass js_ArrayBufferClass;
extern JSClass js_DataViewClass;
extern JSClass js_Int8ArrayClass;
extern JSClass js_Uint8ArrayClass;
extern JSClass js_Uint8ClampedArrayClass;
extern JSClass js_Int16ArrayClass;
extern JSClass js_Uint16ArrayClass;
extern JSClass js_Int32ArrayClass;
extern JSClass js_Uint32ArrayClass;
extern JSClass js_Float32ArrayClass;
extern JSClass js_Float64ArrayClass;

/* Installs ArrayBuffer, DataView, and the nine TypedArray constructors,
   their prototypes, and all methods on the global object. */
extern JSObject *
js_InitTypedArrayClass(JSContext *cx, JSObject *obj);

/* Type checks for embedding code (e.g. crypto.getRandomValues). */
extern JS_PUBLIC_API(JSBool)
JS_IsArrayBufferObject(JSContext *cx, JSObject *obj);

extern JS_PUBLIC_API(JSBool)
JS_IsTypedArrayObject(JSContext *cx, JSObject *obj);

extern JS_PUBLIC_API(JSBool)
JS_IsDataViewObject(JSContext *cx, JSObject *obj);

/* Raw accessors used by embedding code that fills views in place. */
extern JS_PUBLIC_API(PRUint8 *)
JS_GetArrayBufferData(JSContext *cx, JSObject *obj, jsuint *byteLengthp);

extern JS_PUBLIC_API(PRUint8 *)
JS_GetViewData(JSContext *cx, JSObject *obj, jsuint *byteOffsetp,
               jsuint *byteLengthp);

JS_END_EXTERN_C

#endif /* jstypedarray_h___ */
