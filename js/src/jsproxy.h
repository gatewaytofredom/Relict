#ifndef jsproxy_h___
#define jsproxy_h___
/*
 * RetroZilla: native ES6 Proxy and Reflect.
 *
 * Proxy objects are non-native objects whose JSObjectOps vtable dispatches
 * every internal operation (get/set/has/delete/define/enumerate/call/
 * construct/getPrototypeOf/setPrototypeOf) to the matching handler trap.
 */
#include "jstypes.h"
#include "jspubtd.h"

JS_BEGIN_EXTERN_C

extern JSClass     js_ProxyClass;
extern JSObjectOps js_ProxyObjectOps;

/* Install the Proxy constructor (with revocable) and the Reflect object on
   the global object obj. */
extern JSBool
js_InitProxyClass(JSContext *cx, JSObject *obj);

/* True when obj is a Proxy instance. */
extern JSBool
js_IsProxyObject(JSContext *cx, JSObject *obj);

/* Unwrap a proxy to its target (throws TypeError if revoked). */
extern JSBool
js_ProxyGetTarget(JSContext *cx, JSObject *proxy, JSObject **targetp);

/* isExtensible / preventExtensions trap entry points. */
extern JSBool
js_ProxyIsExtensible(JSContext *cx, JSObject *proxy, JSBool *extensiblep);

extern JSBool
js_ProxyPreventExtensions(JSContext *cx, JSObject *proxy, JSBool *okp);

/* getPrototypeOf / setPrototypeOf trap entry points used by jsobj.c and
   jsapi.c where the engine reads the proto slot directly. */
extern JSBool
js_ProxyGetPrototypeOf(JSContext *cx, JSObject *proxy, JSObject **protop);

extern JSBool
js_ProxySetPrototypeOf(JSContext *cx, JSObject *proxy, JSObject *proto);

/* getOwnPropertyDescriptor trap entry point (descriptor object or
   JSVAL_VOID in *rval). */
extern JSBool
js_ProxyGetOwnPropertyDescriptor(JSContext *cx, JSObject *proxy, jsid id,
                                 jsval *rval);

/* ES6 typeof semantics: a proxy is of type "function" only when its target
   is callable. */
extern JSType
js_ProxyTypeOf(JSContext *cx, JSObject *proxy);

JS_END_EXTERN_C

#endif /* jsproxy_h___ */
