/*
 * Static audit canary: DELIBERATELY VULNERABLE CODE. Never built into
 * RetroZilla (no Makefile.in lists it). See README.md in this directory.
 * Each planted bug is marked RELICT-CANARY:<id> on the line analyzers report.
 */
#include "jsapi.h"
#include "jscntxt.h"

/*
 * `left` is only protected by the context's newborn string root, which the
 * second string allocation replaces; a GC there frees `left` before use.
 */
JSString *relict_canary_unrooted(JSContext *cx)
{
    JSString *left;
    JSString *right;
    left = JS_NewStringCopyZ(cx, "left");
    right = JS_NewStringCopyZ(cx, "right"); /* RELICT-CANARY:js-unrooted */
    if (!left || !right)
        return NULL;
    return JS_ConcatStrings(cx, left, right);
}

/*
 * The early return leaves `tvr` linked into cx->tempValueRooters after this
 * frame is gone; every later GC walks a dead stack slot.
 */
JSBool relict_canary_root_leak(JSContext *cx, JSObject *obj, jsval *rval)
{
    jsval v;
    JSTempValueRooter tvr;
    v = JSVAL_VOID;
    JS_PUSH_TEMP_ROOT(cx, 1, &v, &tvr);
    if (!JS_GetElement(cx, obj, 0, &v))
        return JS_FALSE; /* RELICT-CANARY:js-root-leak */
    *rval = v;
    JS_POP_TEMP_ROOT(cx, &tvr);
    return JS_TRUE;
}
